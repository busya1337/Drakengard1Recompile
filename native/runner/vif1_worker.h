#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <source_location>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <immintrin.h>
#endif
#endif

namespace drakengard {

// Snapshot a normal-mode VIF1 DMA source at kick time, wrapping exactly like
// the synchronous processPendingTransfers path does.
inline std::vector<uint8_t> vif1SnapshotTransfer(const uint8_t *base, uint32_t limit,
                                                 uint32_t srcPhys, uint32_t sizeBytes) {
    std::vector<uint8_t> data;
    if (!base || limit == 0u || sizeBytes == 0u)
        return data;
    data.reserve(sizeBytes);
    uint32_t src = srcPhys;
    uint32_t bytesLeft = sizeBytes;
    while (bytesLeft > 0u) {
        if (src >= limit)
            src = 0u;
        const uint32_t chunk = std::min(bytesLeft, limit - src);
        if (chunk == 0u)
            break;
        data.insert(data.end(), base + src, base + src + chunk);
        bytesLeft -= chunk;
        src += chunk;
    }
    return data;
}

// Tracks the jobs queued for the current VIF1 kick. The worker reports each
// finished job; the last one completes the DMA channel once.
class Vif1CompletionTracker {
public:
    void addJobs(uint32_t count) {
        m_inFlight.fetch_add(count, std::memory_order_release);
    }

    // Returns true when this was the last outstanding job of the kick.
    bool jobFinished() {
        const uint32_t previous = m_inFlight.fetch_sub(1u, std::memory_order_acq_rel);
        if (previous == 0u) {
            m_inFlight.store(0u, std::memory_order_release);
            return false;
        }
        if (previous == 1u) {
            m_completedKicks.fetch_add(1u, std::memory_order_release);
            return true;
        }
        return false;
    }

    uint32_t takeCompletedKicks() {
        return m_completedKicks.exchange(0u, std::memory_order_acq_rel);
    }

    uint32_t inFlight() const { return m_inFlight.load(std::memory_order_acquire); }
    uint32_t completedPending() const { return m_completedKicks.load(std::memory_order_acquire); }

    void reset() {
        m_inFlight.store(0u, std::memory_order_release);
        m_completedKicks.store(0u, std::memory_order_release);
    }

private:
    std::atomic<uint32_t> m_inFlight{0};
    std::atomic<uint32_t> m_completedKicks{0};
};

// Single-consumer ordered job queue with one persistent worker thread.
// The owner submits snapshots; the worker runs them in FIFO order. A job
// exception is saved and rethrown by waitIdle() on the owner thread.
class Vif1Worker {
public:
    using Job = std::function<void()>;
    using Clock = std::chrono::steady_clock;

    struct Stats {
        uint64_t jobsQueued{};
        uint64_t jobsExecuted{};
        uint64_t maxQueueDepth{};
        uint64_t busyNs{};
        uint64_t waitIdleCalls{};
        uint64_t waitIdleNs{};
        bool enabled{};
    };

    struct WaitSiteStats {
        std::atomic<uint64_t> key{};
        std::atomic<uint64_t> calls{};
        std::atomic<uint64_t> ns{};
        const char* file{};
        const char* function{};
        uint_least32_t line{};
    };

    Vif1Worker() = default;
    Vif1Worker(const Vif1Worker &) = delete;
    Vif1Worker &operator=(const Vif1Worker &) = delete;

    ~Vif1Worker() { stop(); }

    void start() {
        std::lock_guard<std::mutex> lock(m_controlMutex);
        if (m_running.load(std::memory_order_acquire))
            return;
        {
            std::lock_guard<std::mutex> state(m_mutex);
            m_stopping = false;
            m_failure = nullptr;
            m_hasFailure.store(false, std::memory_order_release);
            m_jobs.clear();
        }
        m_queued.store(0u, std::memory_order_release);
        m_done.store(0u, std::memory_order_release);
        m_collectStats = [] {
            const char* value = std::getenv("DRAKENGARD_WORKER_STATS");
            return value && std::strcmp(value, "1") == 0;
        }();
        resetStats();
        m_running.store(true, std::memory_order_release);
        m_thread = std::thread([this] { workerLoop(); });
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(m_controlMutex);
            if (!m_running.load(std::memory_order_acquire))
                return;
            if (m_thread.get_id() == std::this_thread::get_id())
                throw std::logic_error("VIF1 worker cannot stop itself");
            {
                std::lock_guard<std::mutex> state(m_mutex);
                m_stopping = true;
            }
            m_workCv.notify_all();
            m_thread.join();
            m_running.store(false, std::memory_order_release);
            std::lock_guard<std::mutex> state(m_mutex);
            m_jobs.clear();
            m_failure = nullptr;
            m_hasFailure.store(false, std::memory_order_release);
            m_stopping = false;
        }
        m_queued.store(m_done.load(std::memory_order_acquire), std::memory_order_release);
        reportStats();
    }

    bool running() const { return m_running.load(std::memory_order_acquire); }
    uint64_t queuedCount() const { return m_queued.load(std::memory_order_acquire); }
    uint64_t doneCount() const { return m_done.load(std::memory_order_acquire); }
    Stats stats() const {
        Stats result;
        result.jobsQueued = m_statsJobsQueued.load(std::memory_order_relaxed);
        result.jobsExecuted = m_statsJobsExecuted.load(std::memory_order_relaxed);
        result.maxQueueDepth = m_statsMaxQueueDepth.load(std::memory_order_relaxed);
        result.busyNs = m_statsBusyNs.load(std::memory_order_relaxed);
        result.waitIdleCalls = m_statsWaitIdleCalls.load(std::memory_order_relaxed);
        result.waitIdleNs = m_statsWaitIdleNs.load(std::memory_order_relaxed);
        result.enabled = m_collectStats;
        return result;
    }
    bool onWorkerThread() const noexcept { return t_currentWorker == this; }

    void submit(Job job) {
        if (!job)
            throw std::invalid_argument("empty VIF1 worker job");
        if (!running())
            throw std::logic_error("VIF1 worker is not running");
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopping)
                throw std::runtime_error("VIF1 worker is stopping");
            m_jobs.push_back(std::move(job));
            m_queued.fetch_add(1u, std::memory_order_release);
            if (m_collectStats) {
                m_statsJobsQueued.fetch_add(1u, std::memory_order_relaxed);
                updateMax(m_statsMaxQueueDepth, m_jobs.size());
            }
        }
        m_workCv.notify_one();
    }

    // Waits for every job submitted before this call. Does not wait for jobs
    // submitted concurrently afterwards.
    void waitIdle(std::source_location location = std::source_location::current()) const {
        if (onWorkerThread())
            throw std::logic_error("VIF1 worker cannot wait on itself");
        const auto started = m_collectStats ? Clock::now() : Clock::time_point{};
        auto finish = [&] {
            if (!m_collectStats)
                return;
            m_statsWaitIdleCalls.fetch_add(1u, std::memory_order_relaxed);
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now() - started).count();
            m_statsWaitIdleNs.fetch_add(static_cast<uint64_t>(elapsed), std::memory_order_relaxed);
            recordWaitSite(location, static_cast<uint64_t>(elapsed));
        };
        try {
            const uint64_t target = m_queued.load(std::memory_order_acquire);
            if (m_done.load(std::memory_order_acquire) >= target) {
                throwFailureIfAny();
            } else {
                for (unsigned spin = 0; spin < 4096u; ++spin) {
                    if (m_done.load(std::memory_order_acquire) >= target)
                        break;
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
                    _mm_pause();
#else
                    std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
                }
                if (m_done.load(std::memory_order_acquire) < target) {
                    std::unique_lock<std::mutex> lock(m_mutex);
                    m_idleCv.wait(lock, [&] {
                        return m_done.load(std::memory_order_acquire) >= target;
                    });
                }
                throwFailureIfAny();
            }
        } catch (...) {
            finish();
            throw;
        }
        finish();
    }

private:
    static void updateMax(std::atomic<uint64_t>& value, uint64_t candidate) {
        uint64_t current = value.load(std::memory_order_relaxed);
        while (current < candidate &&
               !value.compare_exchange_weak(current, candidate, std::memory_order_relaxed)) {}
    }

    void recordWaitSite(std::source_location location, uint64_t elapsed) const {
        constexpr uint64_t busy = UINT64_MAX;
        const auto file = reinterpret_cast<uintptr_t>(location.file_name());
        uint64_t key = (static_cast<uint64_t>(file) >> 4u) ^
            (static_cast<uint64_t>(location.line()) * 0x9E3779B185EBCA87ull);
        if (key == 0 || key == busy)
            key ^= 0xA0761D6478BD642Full;
        const size_t first = static_cast<size_t>(key % m_statsWaitSites.size());
        for (size_t probe = 0; probe < m_statsWaitSites.size(); ++probe) {
            auto& site = m_statsWaitSites[(first + probe) % m_statsWaitSites.size()];
            uint64_t current = site.key.load(std::memory_order_acquire);
            if (current == busy) {
                do {
                    current = site.key.load(std::memory_order_acquire);
                } while (current == busy);
            }
            if (current == key) {
                site.calls.fetch_add(1, std::memory_order_relaxed);
                site.ns.fetch_add(elapsed, std::memory_order_relaxed);
                return;
            }
            if (current == 0 &&
                site.key.compare_exchange_strong(current, busy, std::memory_order_acq_rel)) {
                site.file = location.file_name();
                site.function = location.function_name();
                site.line = location.line();
                site.calls.store(1, std::memory_order_relaxed);
                site.ns.store(elapsed, std::memory_order_relaxed);
                site.key.store(key, std::memory_order_release);
                return;
            }
        }
    }

    void resetStats() {
        m_statsJobsQueued.store(0, std::memory_order_relaxed);
        m_statsJobsExecuted.store(0, std::memory_order_relaxed);
        m_statsMaxQueueDepth.store(0, std::memory_order_relaxed);
        m_statsBusyNs.store(0, std::memory_order_relaxed);
        m_statsWaitIdleCalls.store(0, std::memory_order_relaxed);
        m_statsWaitIdleNs.store(0, std::memory_order_relaxed);
        for (auto& site : m_statsWaitSites) {
            site.key.store(0, std::memory_order_relaxed);
            site.calls.store(0, std::memory_order_relaxed);
            site.ns.store(0, std::memory_order_relaxed);
            site.file = nullptr;
            site.function = nullptr;
            site.line = 0;
        }
    }

    void reportStats() const {
        if (!m_collectStats)
            return;
        const auto s = stats();
        std::fprintf(stderr,
            "[vif1-worker-stats] jobs_queued=%llu jobs_executed=%llu max_queue_depth=%llu "
            "busy_ms=%.3f wait_idle_calls=%llu wait_idle_ms=%.3f\n",
            static_cast<unsigned long long>(s.jobsQueued),
            static_cast<unsigned long long>(s.jobsExecuted),
            static_cast<unsigned long long>(s.maxQueueDepth),
            static_cast<double>(s.busyNs) / 1'000'000.0,
            static_cast<unsigned long long>(s.waitIdleCalls),
            static_cast<double>(s.waitIdleNs) / 1'000'000.0);
        for (const auto& site : m_statsWaitSites) {
            const uint64_t key = site.key.load(std::memory_order_acquire);
            if (key == 0 || key == UINT64_MAX)
                continue;
            std::fprintf(stderr, "[vif1-worker-sync] site=%s:%u:%s calls=%llu wait_ms=%.3f\n",
                site.file, static_cast<unsigned>(site.line), site.function,
                static_cast<unsigned long long>(site.calls.load(std::memory_order_relaxed)),
                static_cast<double>(site.ns.load(std::memory_order_relaxed)) / 1'000'000.0);
        }
    }

    void throwFailureIfAny() const {
        if (!m_hasFailure.load(std::memory_order_acquire))
            return;
        std::exception_ptr failure;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            failure = std::exchange(m_failure, nullptr);
            m_hasFailure.store(false, std::memory_order_release);
        }
        if (failure)
            std::rethrow_exception(failure);
    }

    void workerLoop() {
        t_currentWorker = this;
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                for (unsigned spin = 0; spin < 2048u; ++spin) {
                    if (m_stopping || !m_jobs.empty())
                        break;
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
                    _mm_pause();
#else
                    std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
                }
                m_workCv.wait(lock, [&] { return m_stopping || !m_jobs.empty(); });
                if (m_jobs.empty()) {
                    if (m_stopping)
                        break;
                    continue;
                }
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
            }
            std::exception_ptr failure;
            const auto started = m_collectStats ? Clock::now() : Clock::time_point{};
            try {
                job();
            } catch (...) {
                failure = std::current_exception();
            }
            const uint64_t busyNs = m_collectStats
                ? static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now() - started).count())
                : 0u;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (failure && !m_failure) {
                    m_failure = failure;
                    m_hasFailure.store(true, std::memory_order_release);
                }
                m_done.fetch_add(1u, std::memory_order_release);
            }
            if (m_collectStats) {
                m_statsJobsExecuted.fetch_add(1u, std::memory_order_relaxed);
                m_statsBusyNs.fetch_add(busyNs, std::memory_order_relaxed);
            }
            m_idleCv.notify_all();
        }
        t_currentWorker = nullptr;
    }

    static inline thread_local const Vif1Worker *t_currentWorker = nullptr;

    std::mutex m_controlMutex;
    mutable std::mutex m_mutex;
    mutable std::condition_variable m_idleCv;
    std::condition_variable m_workCv;
    std::deque<Job> m_jobs;
    mutable std::exception_ptr m_failure;
    mutable std::atomic<bool> m_hasFailure{false};
    bool m_stopping = false;
    std::atomic<bool> m_running{false};
    std::atomic<uint64_t> m_queued{0};
    std::atomic<uint64_t> m_done{0};
    bool m_collectStats = false;
    std::atomic<uint64_t> m_statsJobsQueued{};
    std::atomic<uint64_t> m_statsJobsExecuted{};
    std::atomic<uint64_t> m_statsMaxQueueDepth{};
    std::atomic<uint64_t> m_statsBusyNs{};
    mutable std::atomic<uint64_t> m_statsWaitIdleCalls{};
    mutable std::atomic<uint64_t> m_statsWaitIdleNs{};
    // shortcut: the first 128 sync call sites are named; raise this if overlays exceed that.
    mutable std::array<WaitSiteStats, 128> m_statsWaitSites{};
    std::thread m_thread;
};

// VPU_STAT read hook: lets the EE wait for queued VIF1/VU1 work and observe
// the stop bits of the last worker-run microprogram without touching the
// executor's R5900Context from the worker thread.
using Vif1VpuStatReadFn = uint32_t (*)(void *context, uint32_t value);

inline std::atomic<Vif1VpuStatReadFn> &vif1VpuStatReadHookStorage() {
    static std::atomic<Vif1VpuStatReadFn> hook{nullptr};
    return hook;
}

inline std::atomic<void *> &vif1VpuStatReadContextStorage() {
    static std::atomic<void *> context{nullptr};
    return context;
}

inline void setVif1VpuStatReadHook(void *context, Vif1VpuStatReadFn hook) {
    if (hook) {
        vif1VpuStatReadContextStorage().store(context, std::memory_order_release);
        vif1VpuStatReadHookStorage().store(hook, std::memory_order_release);
    } else {
        vif1VpuStatReadHookStorage().store(nullptr, std::memory_order_release);
        vif1VpuStatReadContextStorage().store(nullptr, std::memory_order_release);
    }
}

inline uint32_t vif1ReadVpuStat(uint32_t value) {
    const auto hook = vif1VpuStatReadHookStorage().load(std::memory_order_acquire);
    if (!hook)
        return value;
    void *const context = vif1VpuStatReadContextStorage().load(std::memory_order_acquire);
    return context ? hook(context, value) : value;
}

struct Vif1VpuStat {
    uint32_t value{};

    operator uint32_t() const { return vif1ReadVpuStat(value); }
    Vif1VpuStat &operator=(uint32_t v) {
        value = v;
        return *this;
    }
};

} // namespace drakengard
