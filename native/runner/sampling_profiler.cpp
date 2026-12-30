// Opt-in in-process sampling profiler. See sampling_profiler.h for the environment
// variables and output formats. Does nothing when DRAKENGARD_PROFILE_SAMPLES is unset.
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>

#include "sampling_profiler.h"

namespace
{
    bool envIsOne(const char *name) noexcept
    {
        const char *value = std::getenv(name);
        return value && std::strcmp(value, "1") == 0;
    }

    bool parseDoubleEnv(const char *name, bool allowZero, double &out) noexcept
    {
        const char *text = std::getenv(name);
        if (!text || !*text)
            return false;
        char *end = nullptr;
        const double value = std::strtod(text, &end);
        while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n'))
            ++end;
        if (end == text || !end || *end != '\0' || !std::isfinite(value) ||
            (allowZero ? value < 0.0 : value <= 0.0))
        {
            std::fprintf(stderr, "[profiler] ignoring invalid %s=%s\n", name, text);
            return false;
        }
        out = value;
        return true;
    }

    std::wstring widenPath(const std::string &path)
    {
        if (path.empty())
            return {};
        const int size = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
        if (size <= 0)
            return {};
        std::wstring wide(static_cast<size_t>(size - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), size);
        return wide;
    }

    // Write to a sibling temporary file and replace the destination in one step so
    // readers never observe a half-written histogram.
    bool publishFile(const std::string &path, const std::string &content)
    {
        const std::string temporary = path + ".tmp." + std::to_string(GetCurrentProcessId());
        FILE *file = std::fopen(temporary.c_str(), "wb");
        if (!file)
            return false;
        const bool wrote = std::fwrite(content.data(), 1, content.size(), file) == content.size() &&
                           std::fflush(file) == 0;
        const bool closed = std::fclose(file) == 0;
        if (!wrote || !closed)
        {
            DeleteFileA(temporary.c_str());
            return false;
        }
        const std::wstring wideTemp = widenPath(temporary);
        const std::wstring wideOut = widenPath(path);
        if (wideTemp.empty() || wideOut.empty() ||
            !MoveFileExW(wideTemp.c_str(), wideOut.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            DeleteFileA(temporary.c_str());
            return false;
        }
        return true;
    }

    using TimeBeginPeriodFn = UINT(WINAPI *)(UINT);
    using TimeEndPeriodFn = UINT(WINAPI *)(UINT);

    struct TimerResolution
    {
        HMODULE module = nullptr;
        TimeBeginPeriodFn begin = nullptr;
        TimeEndPeriodFn end = nullptr;
        bool active = false;

        TimerResolution()
        {
            module = LoadLibraryW(L"winmm.dll");
            if (!module)
                return;
            begin = reinterpret_cast<TimeBeginPeriodFn>(reinterpret_cast<void *>(GetProcAddress(module, "timeBeginPeriod")));
            end = reinterpret_cast<TimeEndPeriodFn>(reinterpret_cast<void *>(GetProcAddress(module, "timeEndPeriod")));
            if (begin && end && begin(1u) == 0u)
                active = true;
        }
        ~TimerResolution()
        {
            if (active && end)
                end(1u);
            if (module)
                FreeLibrary(module);
        }
        TimerResolution(const TimerResolution &) = delete;
        TimerResolution &operator=(const TimerResolution &) = delete;
    };

    void runSamplingProfiler(double delaySeconds, double durationSeconds, std::string outPath, bool gated)
    {
        if (delaySeconds > 0.0)
            std::this_thread::sleep_for(std::chrono::duration<double>(delaySeconds));
        const DWORD self = GetCurrentThreadId();
        const DWORD pid = GetCurrentProcessId();
        const auto moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        uintptr_t moduleEnd = moduleBase;
        if (moduleBase != 0u)
        {
            const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(moduleBase);
            if (dos->e_magic == IMAGE_DOS_SIGNATURE)
            {
                const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(moduleBase + static_cast<uintptr_t>(dos->e_lfanew));
                if (nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.SizeOfImage != 0u)
                    moduleEnd = moduleBase + nt->OptionalHeader.SizeOfImage;
            }
        }
        auto inExe = [&](uintptr_t address) { return moduleBase != 0u && address >= moduleBase && address < moduleEnd; };

        std::map<std::tuple<DWORD, uintptr_t, uintptr_t>, uint64_t> histogram;
        std::map<DWORD, HANDLE> threads;
        uint64_t samples = 0u;

        auto refreshThreads = [&]()
        {
            HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snapshot == INVALID_HANDLE_VALUE)
                return;
            THREADENTRY32 entry{};
            entry.dwSize = sizeof(entry);
            if (Thread32First(snapshot, &entry))
            {
                do
                {
                    if (entry.th32OwnerProcessID == pid && entry.th32ThreadID != self &&
                        threads.find(entry.th32ThreadID) == threads.end())
                    {
                        HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                                   FALSE, entry.th32ThreadID);
                        if (handle)
                            threads[entry.th32ThreadID] = handle;
                    }
                } while (Thread32Next(snapshot, &entry));
            }
            CloseHandle(snapshot);
        };

        const TimerResolution resolution;
        refreshThreads();
        const auto start = std::chrono::steady_clock::now();
        const auto end = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                    std::chrono::duration<double>(durationSeconds));
        auto nextRefresh = start;
        while (std::chrono::steady_clock::now() < end)
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= nextRefresh)
            {
                refreshThreads();
                nextRefresh = now + std::chrono::milliseconds(500);
            }
            if (gated && !drakengard::profiling::g_sampleGate.load(std::memory_order_relaxed))
            {
                Sleep(1);
                continue;
            }
            for (const auto &[tid, handle] : threads)
            {
                if (SuspendThread(handle) == static_cast<DWORD>(-1))
                    continue;
                CONTEXT context{};
                context.ContextFlags = CONTEXT_FULL;
                uintptr_t leafRva = 0u;
                uintptr_t callerRva = 0u;
                bool sampled = false;
                if (GetThreadContext(handle, &context))
                {
                    sampled = true;
                    const uintptr_t leaf = static_cast<uintptr_t>(context.Rip);
                    uintptr_t caller = inExe(leaf) ? leaf : 0u;
                    leafRva = inExe(leaf) ? leaf - moduleBase : 0u;
                    // Unwind until the first frame inside the executable (what a blocked thread is waiting in).
                    for (int depth = 0; depth < 48 && caller == 0u; ++depth)
                    {
                        DWORD64 imageBase = 0;
                        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
                        if (function)
                        {
                            PVOID handlerData = nullptr;
                            DWORD64 establisherFrame = 0;
                            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context,
                                             &handlerData, &establisherFrame, nullptr);
                        }
                        else
                        {
                            context.Rip = *reinterpret_cast<DWORD64 *>(context.Rsp);
                            context.Rsp += 8;
                        }
                        if (context.Rip == 0)
                            break;
                        if (inExe(static_cast<uintptr_t>(context.Rip)))
                            caller = static_cast<uintptr_t>(context.Rip);
                    }
                    callerRva = caller ? caller - moduleBase : 0u;
                }
                ResumeThread(handle);
                if (sampled)
                {
                    // Histogram insertion happens after the target thread resumes so a
                    // suspended thread holding the process heap can never block us.
                    ++histogram[{tid, leafRva, callerRva}];
                    ++samples;
                }
            }
            Sleep(1);
        }

        std::string output;
        output.reserve(histogram.size() * 48u);
        char line[128];
        for (const auto &[key, count] : histogram)
        {
            std::snprintf(line, sizeof(line), "%lu %llx %llx %llu\n",
                          static_cast<unsigned long>(std::get<0>(key)),
                          static_cast<unsigned long long>(std::get<1>(key)),
                          static_cast<unsigned long long>(std::get<2>(key)),
                          static_cast<unsigned long long>(count));
            output += line;
        }
        if (publishFile(outPath, output))
            std::fprintf(stderr, "[profiler] wrote %llu samples to %s\n",
                         static_cast<unsigned long long>(samples), outPath.c_str());
        else
            std::fprintf(stderr, "[profiler] failed to write %s\n", outPath.c_str());
        for (const auto &[tid, handle] : threads)
            CloseHandle(handle);
    }
}
#elif defined(__linux__)
#include <dirent.h>
#include <dlfcn.h>
#include <link.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>

#include "sampling_profiler.h"

namespace
{
    bool envIsOne(const char *name) noexcept
    {
        const char *value = std::getenv(name);
        return value && std::strcmp(value, "1") == 0;
    }

    bool parseDoubleEnv(const char *name, bool allowZero, double &out) noexcept
    {
        const char *text = std::getenv(name);
        if (!text || !*text)
            return false;
        char *end = nullptr;
        const double value = std::strtod(text, &end);
        while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n'))
            ++end;
        if (end == text || !end || *end != '\0' || !std::isfinite(value) ||
            (allowZero ? value < 0.0 : value <= 0.0))
        {
            std::fprintf(stderr, "[profiler] ignoring invalid %s=%s\n", name, text);
            return false;
        }
        out = value;
        return true;
    }

    bool publishFile(const std::string &path, const std::string &content)
    {
        const std::string temporary = path + ".tmp." + std::to_string(static_cast<long>(getpid()));
        FILE *file = std::fopen(temporary.c_str(), "wb");
        if (!file)
            return false;
        const bool wrote = std::fwrite(content.data(), 1, content.size(), file) == content.size() &&
                           std::fflush(file) == 0;
        const bool closed = std::fclose(file) == 0;
        if (!wrote || !closed || std::rename(temporary.c_str(), path.c_str()) != 0)
        {
            std::remove(temporary.c_str());
            return false;
        }
        return true;
    }

    struct Sample
    {
        uint32_t tid;
        uintptr_t pc;
    };

    constexpr size_t kSampleCapacity = 1u << 22;
    Sample *g_samples = nullptr;
    std::atomic<size_t> g_sampleCount{0};
    std::atomic<bool> g_sampling{false};
    bool g_gated = false;

    void onProfileSignal(int, siginfo_t *, void *raw)
    {
        if (!g_sampling.load(std::memory_order_relaxed))
            return;
        if (g_gated && !drakengard::profiling::g_sampleGate.load(std::memory_order_relaxed))
            return;
        const size_t index = g_sampleCount.fetch_add(1u, std::memory_order_relaxed);
        if (index >= kSampleCapacity)
            return;
        const auto *context = static_cast<const ucontext_t *>(raw);
#if defined(__x86_64__)
        const auto pc = static_cast<uintptr_t>(context->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
        const auto pc = static_cast<uintptr_t>(context->uc_mcontext.pc);
#else
        const uintptr_t pc = 0u;
#endif
        g_samples[index] = Sample{static_cast<uint32_t>(syscall(SYS_gettid)), pc};
    }

    struct ExeRange
    {
        uintptr_t base = 0u;
        uintptr_t begin = ~uintptr_t{0};
        uintptr_t end = 0u;
    };

    ExeRange findExecutableRange()
    {
        ExeRange range;
        dl_iterate_phdr([](dl_phdr_info *info, size_t, void *data)
                        {
                            auto *out = static_cast<ExeRange *>(data);
                            if (info->dlpi_name && info->dlpi_name[0] != '\0')
                                return 0;
                            out->base = info->dlpi_addr;
                            for (int i = 0; i < info->dlpi_phnum; ++i)
                            {
                                const ElfW(Phdr) &header = info->dlpi_phdr[i];
                                if (header.p_type != PT_LOAD || (header.p_flags & PF_X) == 0)
                                    continue;
                                const uintptr_t begin = info->dlpi_addr + header.p_vaddr;
                                out->begin = std::min(out->begin, begin);
                                out->end = std::max(out->end, static_cast<uintptr_t>(begin + header.p_memsz));
                            }
                            return 1;
                        },
                        &range);
        return range;
    }

    std::string threadName(pid_t tid)
    {
        char path[64];
        std::snprintf(path, sizeof(path), "/proc/self/task/%d/comm", static_cast<int>(tid));
        std::string name = "?";
        if (FILE *file = std::fopen(path, "r"))
        {
            char buffer[64] = {};
            if (std::fgets(buffer, sizeof(buffer), file))
            {
                name = buffer;
                while (!name.empty() && (name.back() == '\n' || name.back() == ' '))
                    name.pop_back();
                for (char &c : name)
                    if (c == ' ')
                        c = '_';
            }
            std::fclose(file);
        }
        return name;
    }

    void runSamplingProfiler(double delaySeconds, double durationSeconds, long periodMicroseconds,
                             std::string outPath, bool gated)
    {
        if (delaySeconds > 0.0)
            std::this_thread::sleep_for(std::chrono::duration<double>(delaySeconds));
        const pid_t self = static_cast<pid_t>(syscall(SYS_gettid));
        std::unique_ptr<Sample[]> storage(new Sample[kSampleCapacity]);
        g_samples = storage.get();
        g_gated = gated;

        struct sigaction action{};
        action.sa_sigaction = onProfileSignal;
        action.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&action.sa_mask);
        sigaction(SIGPROF, &action, nullptr);

        std::map<pid_t, timer_t> timers;
        std::map<pid_t, std::string> names;
        auto refreshThreads = [&]()
        {
            DIR *dir = opendir("/proc/self/task");
            if (!dir)
                return;
            while (const dirent *entry = readdir(dir))
            {
                const pid_t tid = static_cast<pid_t>(std::atoi(entry->d_name));
                if (tid <= 0 || tid == self || timers.count(tid) != 0u)
                    continue;
                const clockid_t clock = static_cast<clockid_t>((~static_cast<clockid_t>(tid) << 3) | 6);
                sigevent event{};
                event.sigev_notify = SIGEV_THREAD_ID;
                event.sigev_signo = SIGPROF;
                event._sigev_un._tid = tid;
                timer_t timer{};
                if (timer_create(clock, &event, &timer) != 0)
                    continue;
                itimerspec spec{};
                spec.it_interval.tv_nsec = periodMicroseconds * 1000;
                spec.it_value.tv_nsec = periodMicroseconds * 1000;
                timer_settime(timer, 0, &spec, nullptr);
                timers[tid] = timer;
                names[tid] = threadName(tid);
            }
            closedir(dir);
        };

        g_sampling.store(true, std::memory_order_release);
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(durationSeconds);
        while (std::chrono::steady_clock::now() < end)
        {
            refreshThreads();
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        for (auto &[tid, timer] : timers)
            timer_delete(timer);
        g_sampling.store(false, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        const ExeRange exe = findExecutableRange();
        const size_t count = std::min(g_sampleCount.load(std::memory_order_acquire), kSampleCapacity);
        std::map<uintptr_t, std::string> outsideNames;
        auto outsideName = [&](uintptr_t pc) -> const std::string &
        {
            auto [it, inserted] = outsideNames.try_emplace(pc);
            if (inserted)
            {
                Dl_info info{};
                if (dladdr(reinterpret_cast<void *>(pc), &info) != 0 && info.dli_fname)
                {
                    const char *slash = std::strrchr(info.dli_fname, '/');
                    it->second = std::string(slash ? slash + 1 : info.dli_fname) + ":" +
                                 (info.dli_sname ? info.dli_sname : "?");
                }
                else
                {
                    it->second = "?:?";
                }
            }
            return it->second;
        };
        std::map<std::tuple<uint32_t, uintptr_t, std::string>, uint64_t> histogram;
        for (size_t i = 0; i < count; ++i)
        {
            const Sample &sample = g_samples[i];
            if (sample.pc >= exe.begin && sample.pc < exe.end)
                ++histogram[{sample.tid, sample.pc - exe.base, std::string()}];
            else
                ++histogram[{sample.tid, 0u, outsideName(sample.pc)}];
        }
        std::string output;
        char line[256];
        for (const auto &[key, samples] : histogram)
        {
            const auto name = names.find(static_cast<pid_t>(std::get<0>(key)));
            std::snprintf(line, sizeof(line), "%u %s %llx %llu%s%s\n", std::get<0>(key),
                          name != names.end() ? name->second.c_str() : "?",
                          static_cast<unsigned long long>(std::get<1>(key)),
                          static_cast<unsigned long long>(samples),
                          std::get<2>(key).empty() ? "" : " ", std::get<2>(key).c_str());
            output += line;
        }
        if (publishFile(outPath, output))
            std::fprintf(stderr, "[profiler] wrote %zu samples to %s\n", count, outPath.c_str());
        else
            std::fprintf(stderr, "[profiler] failed to write %s\n", outPath.c_str());
        g_samples = nullptr;
    }
}
#else
#include "sampling_profiler.h"
#endif

#if defined(_WIN32) || defined(__linux__)
namespace drakengard::profiling
{
    void startSamplingProfilerFromEnv() noexcept
    {
        static std::once_flag once;
        std::call_once(once, []()
        {
            double duration = 0.0;
            if (!std::getenv("DRAKENGARD_PROFILE_SAMPLES"))
                return;
            if (!parseDoubleEnv("DRAKENGARD_PROFILE_SAMPLES", false, duration))
                return;
            double delay = 0.0;
            if (std::getenv("DRAKENGARD_PROFILE_SAMPLES_DELAY"))
                parseDoubleEnv("DRAKENGARD_PROFILE_SAMPLES_DELAY", true, delay);
            const char *out = std::getenv("DRAKENGARD_PROFILE_SAMPLES_OUT");
            std::string outPath = (out && *out) ? out : "drakengard_profile.txt";
            const bool gated = envIsOne("DRAKENGARD_PROFILE_SAMPLES_GATED");
#if defined(__linux__)
            long periodMicroseconds = 1000;
            if (const char *period = std::getenv("DRAKENGARD_PROFILE_SAMPLES_PERIOD_US"))
            {
                const long parsed = std::atol(period);
                if (parsed > 0)
                    periodMicroseconds = parsed < 999999L ? parsed : 999999L;
            }
#endif
            try
            {
                std::thread(
#if defined(_WIN32)
                    [delay, duration, outPath, gated]()
#else
                    [delay, duration, periodMicroseconds, outPath, gated]()
#endif
                    {
                        try
                        {
#if defined(_WIN32)
                            runSamplingProfiler(delay, duration, outPath, gated);
#else
                            runSamplingProfiler(delay, duration, periodMicroseconds, outPath, gated);
#endif
                        }
                        catch (const std::exception &error)
                        {
                            std::fprintf(stderr, "[profiler] aborted: %s\n", error.what());
                        }
                        catch (...)
                        {
                            std::fprintf(stderr, "[profiler] aborted: unknown error\n");
                        }
                    })
                    .detach();
            }
            catch (const std::exception &error)
            {
                std::fprintf(stderr, "[profiler] failed to start: %s\n", error.what());
            }
        });
    }
}

namespace
{
    struct SamplingProfilerStarter
    {
        SamplingProfilerStarter() { drakengard::profiling::startSamplingProfilerFromEnv(); }
    };

    const SamplingProfilerStarter g_samplingProfilerStarter;
}
#else
namespace drakengard::profiling
{
    void startSamplingProfilerFromEnv() noexcept {}
}
#endif
