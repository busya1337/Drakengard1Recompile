#include "scheduler_test_support.h"

#include "runtime/ee_scheduler.h"
#include "System.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif
#else
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef DRAKENGARD_SCHEDULER_TEST_HOOKS
#define DRAKENGARD_SCHEDULER_TEST_HOOKS 0
#endif

struct SchedulerTestDeadlineSnapshot {
    uint64_t cycle;
    int64_t hostNanoseconds;
};

struct SchedulerTestAccess {
    static SchedulerTestDeadlineSnapshot pendingVBlankStart(const EeScheduler &scheduler) {
        std::lock_guard lock(scheduler.m_eventMutex);
        const EeScheduler::ScheduledEvent *pending = nullptr;
        for (const auto &event : scheduler.m_deadlines) {
            if (event.event.type != EeEventType::VBlankStart) continue;
            if (pending) throw std::runtime_error("More than one VBlank start is pending");
            pending = &event;
        }
        if (!pending) throw std::runtime_error("No VBlank start is pending");
        return {pending->deadlineCycle,
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    pending->hostDeadline.time_since_epoch()).count()};
    }

    static void setPendingVBlankStartHostDeadline(
        EeScheduler &scheduler, std::chrono::steady_clock::time_point hostDeadline) {
        std::lock_guard lock(scheduler.m_eventMutex);
        for (auto &event : scheduler.m_deadlines) {
            if (event.event.type == EeEventType::VBlankStart) {
                event.hostDeadline = hostDeadline;
                return;
            }
        }
        throw std::runtime_error("No VBlank start is pending");
    }

    static void setAllPendingHostDeadlines(
        EeScheduler &scheduler, std::chrono::steady_clock::time_point hostDeadline) {
        std::lock_guard lock(scheduler.m_eventMutex);
        for (auto &event : scheduler.m_deadlines) {
            event.hostDeadline = hostDeadline;
        }
    }

    static uint64_t pendingDeadlineCycle(const EeScheduler &scheduler, EeEventType type) {
        std::lock_guard lock(scheduler.m_eventMutex);
        for (const auto &event : scheduler.m_deadlines) {
            if (event.event.type == type) return event.deadlineCycle;
        }
        throw std::runtime_error("Pending deadline type not found");
    }

    static std::optional<bool> guestFrameWaiting(EeScheduler &scheduler) {
        return scheduler.guestFrameWaiting();
    }
};

namespace {

constexpr uint32_t kWaitPc = 0x00110000u;
constexpr uint32_t kResumePc = 0x00110010u;
constexpr uint32_t kVSyncCallbackPc = 0x00110100u;
constexpr uint32_t kVBlankStartIrqPc = 0x00110200u;
constexpr uint32_t kVBlankEndIrqPc = 0x00110300u;
constexpr uint32_t kSpinPc = 0x00110400u;
constexpr uint32_t kAlarmPc = 0x00110500u;
constexpr uint32_t kWaitLoopBegin = 0x00110800u;
constexpr uint32_t kWaitLoopEnd = 0x00110810u;
constexpr uint32_t kVSyncFlagAddress = 0x1000u;
constexpr uint32_t kVSyncTickAddress = 0x1010u;
constexpr uint64_t kDefaultPeriodCycles = 4915299u;
constexpr uint64_t kPalPeriodCycles = 5898240u;

struct RunState {
    uint32_t starts = 0;
    uint32_t irq2 = 0;
    uint32_t irq3 = 0;
    uint32_t stopAfterEnds = 50;
    uint32_t stopAfterStarts = 0;
    uint32_t alarms = 0;
    bool changeVideoMode = false;
    bool palOnly = false;
    std::vector<uint32_t> irqOrder;
    std::array<std::chrono::steady_clock::time_point, 53> startTimes{};
    std::array<uint32_t, 53> waitResults{};
    std::array<uint32_t, 53> guestFlags{};
    std::array<uint64_t, 53> guestTicks{};
    std::array<bool, 53> fieldBits{};
    uint32_t spinDispatches = 0;
    uint32_t spinDispatchLimit = 0;
    bool spinStopAtLimit = false;
    bool spinFastPoll = true;
    bool spinEnterWaitLoop = false;
    bool spinWaitLoopEntered = false;
    bool spinCatchUpObserved = false;
    uint64_t spinCatchUpBefore = 0;
    uint64_t spinCatchUpAfter = 0;
    uint64_t spinCatchUpCyclesFirst = 0;
    uint64_t catchUpBaseline = 0;
    uint64_t vblanksHeldBaseline = 0;
    std::chrono::steady_clock::time_point spinCatchUpTime{};
    std::chrono::steady_clock::time_point spinWaitLoopAt{};
};

RunState *g_run = nullptr;

void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

void waitForNextVBlank(uint8_t *, R5900Context *ctx, PS2Runtime *runtime) {
    auto &scheduler = runtime->eeScheduler();
    scheduler.setVSyncFlag(kVSyncFlagAddress, kVSyncTickAddress);
    ctx->pc = kResumePc;
    scheduler.waitVSync(scheduler.currentVSyncTick());
}

void resumeAfterVBlank(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) {
    const uint64_t tick = runtime->eeScheduler().currentVSyncTick();
    uint32_t guestFlag = 0u;
    uint64_t guestTick = 0u;
    std::memcpy(&guestFlag, rdram + kVSyncFlagAddress, sizeof(guestFlag));
    std::memcpy(&guestTick, rdram + kVSyncTickAddress, sizeof(guestTick));
    g_run->waitResults.at(tick) = getRegU32(ctx, 2);
    g_run->guestFlags.at(tick) = guestFlag;
    g_run->guestTicks.at(tick) = guestTick;
    g_run->fieldBits.at(tick) =
        (runtime->memory().gs().csr.load(std::memory_order_acquire) & 0x2000ull) != 0u;
    ctx->pc = kWaitPc;
}

void setGsMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int32_t mode) {
    SET_GPR_U32(ctx, 4, 1u);
    SET_GPR_U32(ctx, 5, static_cast<uint32_t>(mode));
    SET_GPR_U32(ctx, 6, 0u);
    ps2_syscalls::GsSetCrt(rdram, ctx, runtime);
    require(runtime->eeScheduler().rawGsVideoMode() == mode,
            "GsSetCrt did not update the owning scheduler's raw mode");
}

void vblankCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) {
    const uint32_t tick = getRegU32(ctx, 4);
    require(tick == g_run->starts + 1u, "VBlank callback tick duplicated or skipped");
    g_run->startTimes.at(tick) = std::chrono::steady_clock::now();
    ++g_run->starts;
    if (g_run->stopAfterStarts != 0u && g_run->starts >= g_run->stopAfterStarts) {
        runtime->requestStop();
    }
    if (g_run->palOnly && tick == 1u) {
        setGsMode(rdram, ctx, runtime, 3);
    } else if (g_run->changeVideoMode) {
        switch (tick) {
        case 1u:
        case 2u:
        case 15u:
            setGsMode(rdram, ctx, runtime, 3);
            break;
        case 8u:
        case 9u:
            setGsMode(rdram, ctx, runtime, 99);
            break;
        default:
            break;
        }
    }
    ctx->pc = 0u;
}

void vblankStartIrq(uint8_t *, R5900Context *ctx, PS2Runtime *) {
    ++g_run->irq2;
    g_run->irqOrder.push_back(2u);
    ctx->pc = 0u;
}

void vblankEndIrq(uint8_t *, R5900Context *ctx, PS2Runtime *runtime) {
    ++g_run->irq3;
    g_run->irqOrder.push_back(3u);
    ctx->pc = 0u;
    if (g_run->irq3 == g_run->stopAfterEnds) runtime->requestStop();
}

void runScheduler(PS2Runtime &runtime, std::vector<uint8_t> &rdram, RunState &state,
                  bool setPalModeBeforeRun = false,
                  SchedulerTestDeadlineSnapshot *pendingAfterReset = nullptr,
                  SchedulerTestDeadlineSnapshot *pendingAfterRun = nullptr,
                  bool makeInitialVBlankLate = false) {
    R5900Context mainContext{};
    mainContext.pc = kWaitPc;
    runtime.registerFunction(kWaitPc, waitForNextVBlank);
    runtime.registerFunction(kResumePc, resumeAfterVBlank);
    runtime.registerFunction(kVSyncCallbackPc, vblankCallback);
    runtime.registerFunction(kVBlankStartIrqPc, vblankStartIrq);
    runtime.registerFunction(kVBlankEndIrqPc, vblankEndIrq);

    EeScheduler &scheduler = runtime.eeScheduler();
    scheduler.reset(rdram.data(), mainContext);
    require(scheduler.rawGsVideoMode() == -1, "Scheduler reset did not clear its raw GS mode");
    scheduler.addIrqHandler(false, 2u, kVBlankStartIrqPc, true, 0u, 0u, 0u);
    scheduler.addIrqHandler(false, 3u, kVBlankEndIrqPc, true, 0u, 0u, 0u);
    scheduler.setGsVSyncCallback(kVSyncCallbackPc, 0u, 0u);
    if (setPalModeBeforeRun) {
        if (pendingAfterReset) {
            *pendingAfterReset = SchedulerTestAccess::pendingVBlankStart(scheduler);
        }
        setGsMode(rdram.data(), &mainContext, &runtime, 3);
    }
    if (makeInitialVBlankLate) {
        SchedulerTestAccess::setPendingVBlankStartHostDeadline(
            scheduler, std::chrono::steady_clock::now() - std::chrono::seconds(1));
        if (pendingAfterReset) {
            *pendingAfterReset = SchedulerTestAccess::pendingVBlankStart(scheduler);
        }
    }
    g_run = &state;
    scheduler.run();
    g_run = nullptr;
    if (pendingAfterRun) {
        *pendingAfterRun = SchedulerTestAccess::pendingVBlankStart(scheduler);
    }
}

void alarmHandler(uint8_t *, R5900Context *ctx, PS2Runtime *) {
    ++g_run->alarms;
    ctx->pc = 0u;
}

void waitLoopGuest(uint8_t *, R5900Context *ctx, PS2Runtime *runtime) {
    ctx->pc = kWaitLoopBegin;
    (void)runtime->eeScheduler().checkpointDue(1024u);
}

void spinGuest(uint8_t *, R5900Context *ctx, PS2Runtime *runtime) {
    RunState &state = *g_run;
    EeScheduler &scheduler = runtime->eeScheduler();
    ++state.spinDispatches;
    if (!state.spinCatchUpObserved && scheduler.catchUpCycles() != state.catchUpBaseline) {
        // The catch-up happened in the dispatcher's own checkpoint before this dispatch.
        state.spinCatchUpObserved = true;
        state.spinCatchUpBefore = scheduler.currentCycle() > EeScheduler::kGuestDispatchCycles
                                      ? scheduler.currentCycle() - EeScheduler::kGuestDispatchCycles
                                      : 0u;
        state.spinCatchUpAfter = scheduler.currentCycle();
        state.spinCatchUpCyclesFirst = scheduler.catchUpCycles() - state.catchUpBaseline;
        state.spinCatchUpTime = std::chrono::steady_clock::now();
    }
    if (state.spinEnterWaitLoop && !state.spinWaitLoopEntered && state.spinCatchUpObserved) {
        const auto now = std::chrono::steady_clock::now();
        if (state.spinWaitLoopAt.time_since_epoch().count() == 0) state.spinWaitLoopAt = now;
        if (now - state.spinWaitLoopAt >= std::chrono::microseconds(800)) {
            ctx->pc = kWaitLoopBegin;
            state.spinWaitLoopEntered = true;
            return;
        }
    }
    if (state.starts > 0u) {
        // The VBlank under test already fired; advance quickly to its VBlankEnd.
        (void)scheduler.checkpointDue(65536u);
        return;
    }
    if (!state.spinFastPoll) {
        if (state.spinStopAtLimit && state.spinDispatches >= state.spinDispatchLimit) runtime->requestStop();
        return;
    }
    // 255 explicit checkpoints per dispatch plus the dispatcher's own checkpoint make
    // the catch-up poll wrap exactly once per dispatch, on this function's last call.
    for (int i = 0; i < 255; ++i) {
        const uint64_t cycleBefore = scheduler.currentCycle();
        const uint64_t catchUpBefore = scheduler.catchUpCycles();
        const bool due = scheduler.checkpointDue(1u);
        if (scheduler.catchUpCycles() != catchUpBefore && !state.spinCatchUpObserved) {
            state.spinCatchUpObserved = true;
            state.spinCatchUpBefore = cycleBefore;
            state.spinCatchUpAfter = scheduler.currentCycle();
            state.spinCatchUpCyclesFirst = scheduler.catchUpCycles() - state.catchUpBaseline;
            state.spinCatchUpTime = std::chrono::steady_clock::now();
        }
        if (due) {
            if (state.spinStopAtLimit && state.spinDispatches >= state.spinDispatchLimit) runtime->requestStop();
            return;
        }
    }
    if (state.spinStopAtLimit && state.spinDispatches >= state.spinDispatchLimit) runtime->requestStop();
}

struct SpinRunOptions {
    EeScheduler::WallClockCatchUp mode = EeScheduler::WallClockCatchUp::Full;
    bool withAlarm = false;
    std::chrono::microseconds hostDeadlineOffset{0};
    bool palMode = false;
    bool fastPoll = true;
    bool enterWaitLoop = false;
    bool configureFrameWait = false;
    bool holdVBlank = false;
    uint32_t dispatchLimit = 0;
    bool stopAtLimit = false;
};

void runSpinScenario(PS2Runtime &runtime, std::vector<uint8_t> &rdram, RunState &state,
                     const SpinRunOptions &options, uint64_t *initialVBlankCycle = nullptr) {
    R5900Context mainContext{};
    mainContext.pc = kSpinPc;
    runtime.registerFunction(kSpinPc, spinGuest);
    runtime.registerFunction(kAlarmPc, alarmHandler);
    runtime.registerFunction(kWaitLoopBegin, waitLoopGuest);
    runtime.registerFunction(kVSyncCallbackPc, vblankCallback);
    runtime.registerFunction(kVBlankStartIrqPc, vblankStartIrq);
    runtime.registerFunction(kVBlankEndIrqPc, vblankEndIrq);
    EeScheduler &scheduler = runtime.eeScheduler();
    scheduler.reset(rdram.data(), mainContext);
    scheduler.addIrqHandler(false, 2u, kVBlankStartIrqPc, true, 0u, 0u, 0u);
    scheduler.addIrqHandler(false, 3u, kVBlankEndIrqPc, true, 0u, 0u, 0u);
    scheduler.setGsVSyncCallback(kVSyncCallbackPc, 0u, 0u);
    scheduler.setWallClockCatchUp(options.mode);
    if (options.palMode) setGsMode(rdram.data(), &mainContext, &runtime, 3);
    if (options.configureFrameWait) {
        scheduler.setGuestFrameWait(1, kWaitLoopBegin, kWaitLoopEnd, options.holdVBlank);
    }
    if (options.withAlarm) scheduler.setAlarm(1, kAlarmPc, 0, 0, 0);
    SchedulerTestAccess::setAllPendingHostDeadlines(
        scheduler, std::chrono::steady_clock::now() + options.hostDeadlineOffset);
    if (initialVBlankCycle) {
        *initialVBlankCycle = SchedulerTestAccess::pendingDeadlineCycle(scheduler, EeEventType::VBlankStart);
    }
    state.spinFastPoll = options.fastPoll;
    state.spinStopAtLimit = options.stopAtLimit;
    state.spinDispatchLimit = options.dispatchLimit;
    state.spinEnterWaitLoop = options.enterWaitLoop;
    state.catchUpBaseline = scheduler.catchUpCycles();
    state.vblanksHeldBaseline = scheduler.vblanksHeld();
    g_run = &state;
    scheduler.run();
    g_run = nullptr;
}

#if DRAKENGARD_SCHEDULER_TEST_HOOKS
void checkInsertionsMatchDeliveries(size_t expectedInsertions, size_t expectedDeliveries) {
    const auto &insertions = drakengard::schedulerTestDeadlines;
    const auto &deliveries = drakengard::schedulerTestDeliveries;
    require(insertions.size() == expectedInsertions, "VBlank start insertion count changed");
    require(deliveries.size() == expectedDeliveries, "VBlank start delivery count changed");
    for (const auto sequence : deliveries) {
        require(std::count_if(insertions.begin(), insertions.end(),
                              [sequence](const auto &item) { return item.sequence == sequence; }) == 1,
                "Delivered VBlank start has no unique actual queue insertion");
    }
    size_t pending = 0u;
    for (const auto &item : insertions) {
        const auto count = std::count(deliveries.begin(), deliveries.end(), item.sequence);
        require(count <= 1, "An inserted VBlank start was delivered more than once");
        pending += count == 0 ? 1u : 0u;
    }
    require(pending == 1u, "Expected exactly one inserted VBlank start to remain pending when the run stops");
}

void checkTransitionIntervals() {
    const auto &items = drakengard::schedulerTestDeadlines;
    require(items.size() == 51u, "Expected initial plus one queued start per delivered VBlank");
    for (size_t i = 0; i + 1u < items.size(); ++i) {
        const bool pal = (i >= 1u && i < 8u) || i >= 15u;
        const uint64_t expectedCycles = pal ? kPalPeriodCycles : kDefaultPeriodCycles;
        const int64_t expectedNanoseconds = pal ? 20'000'000 : 16'667'000;
        require(items[i + 1u].cycle - items[i].cycle == expectedCycles,
                "Actual queued VBlank start used the wrong EE-cycle interval");
        require(items[i + 1u].hostNanoseconds - items[i].hostNanoseconds == expectedNanoseconds,
                "Actual queued VBlank start used the wrong host interval");
    }
}

void checkFiftyPalIntervals() {
    const auto &items = drakengard::schedulerTestDeadlines;
    require(items.size() == 51u, "Expected initial plus 50 queued PAL-run VBlank starts");
    uint64_t cycleTotal = 0u;
    int64_t hostTotal = 0;
    for (size_t i = 0u; i < 50u; ++i) {
        cycleTotal += items[i + 1u].cycle - items[i].cycle;
        hostTotal += items[i + 1u].hostNanoseconds - items[i].hostNanoseconds;
    }
    require(cycleTotal == 294'912'000u && hostTotal == 1'000'000'000,
            "50 actual queued PAL intervals did not total 1,000,000 us / 294,912,000 EE cycles");
}
#endif

void setTestErrorMode() {
#ifdef _WIN32
    SetErrorMode(0x8003u);
    _set_error_mode(_OUT_TO_STDERR);
#endif
}

void configureAssertionReporting() {
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#ifdef _WIN32
    std::signal(SIGABRT, [](int) { std::_Exit(86); });
#endif
}

int runWrongThreadAssertionChild(const char *markerPath) {
    setTestErrorMode();
    configureAssertionReporting();
    PS2Runtime runtime;
    std::vector<uint8_t> rdram(PS2_RAM_SIZE, 0u);
    R5900Context context{};
    runtime.eeScheduler().reset(rdram.data(), context);
    std::thread wrongThread([&runtime, markerPath] {
        std::ofstream marker(markerPath, std::ios::binary);
        marker << "setter-ready";
        marker.close();
        if (marker) runtime.eeScheduler().setRawGsVideoMode(3);
    });
    wrongThread.join();
    return 0;
}

int checkWrongThreadAssertion(const char *executablePath) {
    const auto marker = std::filesystem::current_path() /
        ("pal-vblank-assert-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".marker");
    const auto markerPath = marker.string();
    const auto diagnostics = marker.string() + ".stderr";
    const auto executable = std::filesystem::absolute(executablePath).string();
    {
        std::ofstream output(diagnostics, std::ios::binary);
        require(static_cast<bool>(output), "Could not create assertion diagnostic file");
    }
#ifdef _WIN32
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE diagnosticHandle = CreateFileA(diagnostics.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                          &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(diagnosticHandle != INVALID_HANDLE_VALUE,
            "Could not create child assertion diagnostic file");
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = diagnosticHandle;
    PROCESS_INFORMATION process{};
    std::string command = "\"" + executable + "\" --assert-wrong-thread \"" + markerPath + "\"";
    const BOOL created = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    CloseHandle(diagnosticHandle);
    require(created != 0, "Could not start wrong-thread assertion child");
    const DWORD waitResult = WaitForSingleObject(process.hProcess, 5000u);
    const bool timedOut = waitResult != WAIT_OBJECT_0;
    if (timedOut) {
        TerminateProcess(process.hProcess, 124u);
        WaitForSingleObject(process.hProcess, 1000u);
    }
    DWORD childStatus = 0u;
    const BOOL gotStatus = GetExitCodeProcess(process.hProcess, &childStatus);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    const bool expectedTermination = !timedOut && waitResult == WAIT_OBJECT_0 &&
        gotStatus != 0 && childStatus == 86u;
#else
    const pid_t child = fork();
    require(child >= 0, "Could not fork assertion child");
    if (child == 0) {
        const rlimit noCoreDump{0u, 0u};
        setrlimit(RLIMIT_CORE, &noCoreDump);
        const int diagnosticFd = open(diagnostics.c_str(), O_WRONLY | O_TRUNC);
        if (diagnosticFd < 0 || dup2(diagnosticFd, STDERR_FILENO) < 0) _exit(125);
        close(diagnosticFd);
        char *const childArgs[] = {const_cast<char *>(executable.c_str()),
                                   const_cast<char *>("--assert-wrong-thread"),
                                   const_cast<char *>(markerPath.c_str()), nullptr};
        execv(executable.c_str(), childArgs);
        _exit(127);
    }
    int childStatus = 0;
    bool timedOut = false;
    bool waitFailed = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (;;) {
        const pid_t waitResult = waitpid(child, &childStatus, WNOHANG);
        if (waitResult == child) break;
        if (waitResult < 0) {
            waitFailed = true;
            kill(child, SIGKILL);
            waitpid(child, &childStatus, 0);
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true;
            kill(child, SIGKILL);
            waitpid(child, &childStatus, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const bool expectedTermination =
        !timedOut && !waitFailed && WIFSIGNALED(childStatus) &&
        WTERMSIG(childStatus) == SIGABRT;
#endif
    std::string markerContents;
    {
        std::ifstream markerFile(marker, std::ios::binary);
        std::getline(markerFile, markerContents);
    }
    std::string diagnosticContents;
    {
        std::ifstream diagnosticFile(diagnostics, std::ios::binary);
        diagnosticContents.assign(std::istreambuf_iterator<char>(diagnosticFile), {});
    }
    std::error_code markerError;
    const bool markerRemoved = std::filesystem::remove(marker, markerError);
    bool markerClean = !markerError && markerRemoved;
    if (!markerRemoved && !markerError) {
        markerClean = !std::filesystem::exists(marker, markerError) && !markerError;
    }
    std::error_code diagnosticError;
    const bool diagnosticsRemoved = std::filesystem::remove(diagnostics, diagnosticError);
    require(markerClean && diagnosticsRemoved && !diagnosticError,
            "Could not remove temporary assertion test files");
    require(markerContents == "setter-ready" &&
                diagnosticContents.find("m_executorThread == std::this_thread::get_id()") !=
                    std::string::npos &&
                expectedTermination,
            "Wrong-thread setter did not produce the expected executor assertion and abort status");
    return 0;
}

struct EnvRestore {
    std::optional<std::string> drakengardCatchUp;
    std::optional<std::string> ps2xCatchUp;
    EnvRestore() {
        if (const char *value = std::getenv("DRAKENGARD_EE_CATCHUP")) drakengardCatchUp = value;
        if (const char *value = std::getenv("PS2X_EE_CATCHUP")) ps2xCatchUp = value;
    }
    ~EnvRestore() {
        set("DRAKENGARD_EE_CATCHUP", drakengardCatchUp ? drakengardCatchUp->c_str() : nullptr);
        set("PS2X_EE_CATCHUP", ps2xCatchUp ? ps2xCatchUp->c_str() : nullptr);
    }
    static void set(const char *name, const char *value) {
#ifdef _WIN32
        _putenv_s(name, value ? value : "");
#else
        if (value) setenv(name, value, 1);
        else unsetenv(name);
#endif
    }
};

void runCatchUpAndFrameWaitTests() {
    EnvRestore envGuard;
    EnvRestore::set("DRAKENGARD_EE_CATCHUP", nullptr);
    EnvRestore::set("PS2X_EE_CATCHUP", nullptr);

    auto runtime = std::make_unique<PS2Runtime>();
    {
        require(runtime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::Full,
                "Default EE catch-up mode is not Full");
        runtime->eeScheduler().setWallClockCatchUp(false);
        require(runtime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::Off,
                "setWallClockCatchUp(bool) did not turn catch-up off");
        runtime->eeScheduler().setWallClockCatchUp(true);
        require(runtime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::Full,
                "setWallClockCatchUp(bool) did not turn catch-up on");
        runtime->eeScheduler().setWallClockCatchUp(EeScheduler::WallClockCatchUp::OncePerField);
        require(runtime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::OncePerField,
                "setWallClockCatchUp(mode) did not select OncePerField");
    }
    {
        EnvRestore::set("DRAKENGARD_EE_CATCHUP", "field");
        auto envRuntime = std::make_unique<PS2Runtime>();
        require(envRuntime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::OncePerField,
                "DRAKENGARD_EE_CATCHUP=field was not honored");
        envRuntime->eeScheduler().setWallClockCatchUp(EeScheduler::WallClockCatchUp::Full);
        require(envRuntime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::OncePerField,
                "DRAKENGARD_EE_CATCHUP did not override setWallClockCatchUp");
    }
    {
        EnvRestore::set("DRAKENGARD_EE_CATCHUP", nullptr);
        EnvRestore::set("PS2X_EE_CATCHUP", "0");
        auto envRuntime = std::make_unique<PS2Runtime>();
        require(envRuntime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::Off,
                "PS2X_EE_CATCHUP=0 alias was not honored");
    }
    {
        EnvRestore::set("DRAKENGARD_EE_CATCHUP", "1");
        EnvRestore::set("PS2X_EE_CATCHUP", "field");
        auto envRuntime = std::make_unique<PS2Runtime>();
        require(envRuntime->eeScheduler().wallClockCatchUp() == EeScheduler::WallClockCatchUp::Full,
                "DRAKENGARD_EE_CATCHUP did not take precedence over PS2X_EE_CATCHUP");
    }
    EnvRestore::set("DRAKENGARD_EE_CATCHUP", nullptr);
    EnvRestore::set("PS2X_EE_CATCHUP", nullptr);

    std::vector<uint8_t> rdram(PS2_RAM_SIZE, 0u);
    {
        RunState state;
        state.stopAfterStarts = 1u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Full;
        options.hostDeadlineOffset = std::chrono::microseconds(-1'000'000);
        uint64_t initialVBlankCycle = 0u;
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        require(state.spinCatchUpObserved, "Full catch-up never fired for an overdue VBlankStart");
        require(state.spinCatchUpAfter == initialVBlankCycle,
                "Full catch-up did not advance the EE cycle to the next event cycle");
        require(state.spinCatchUpCyclesFirst == initialVBlankCycle - (state.spinCatchUpBefore + 1u) &&
                    runtime->eeScheduler().catchUpCycles() - state.catchUpBaseline ==
                        state.spinCatchUpCyclesFirst,
                "Full catch-up skipped a different cycle count or fired twice");
        require(state.starts == 1u, "Overdue VBlankStart did not fire exactly once");
        const auto pending = SchedulerTestAccess::pendingVBlankStart(runtime->eeScheduler());
        require(pending.cycle == initialVBlankCycle + kDefaultPeriodCycles,
                "Catch-up changed the successor VBlank interval");
    }

    {
        RunState state;
        state.stopAfterEnds = 0u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Off;
        options.hostDeadlineOffset = std::chrono::microseconds(-1'000'000);
        options.dispatchLimit = 100u;
        options.stopAtLimit = true;
        uint64_t initialVBlankCycle = 0u;
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        require(!state.spinCatchUpObserved &&
                    runtime->eeScheduler().catchUpCycles() == state.catchUpBaseline,
                "Wall-clock catch-up ran while Off");
        require(state.starts == 0u && state.irq2 == 0u,
                "Off catch-up delivered an overdue event");
        require(runtime->eeScheduler().currentCycle() < initialVBlankCycle,
                "Off catch-up advanced cycles to the overdue event");
    }

    {
        RunState state;
        state.stopAfterEnds = 0u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::OncePerField;
        options.withAlarm = true;
        options.hostDeadlineOffset = std::chrono::microseconds(-1'000);
        options.dispatchLimit = 80u;
        options.stopAtLimit = true;
        uint64_t initialVBlankCycle = 0u;
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        require(state.spinCatchUpObserved && state.alarms == 1u,
                "OncePerField did not catch up to the first overdue event");
        require(state.spinCatchUpAfter < initialVBlankCycle,
                "Fixture catch-up did not stop at the alarm");
        require(state.starts == 0u && state.irq2 == 0u,
                "OncePerField caught up to a second event in the same field");
        require(runtime->eeScheduler().catchUpCycles() - state.catchUpBaseline ==
                        state.spinCatchUpCyclesFirst &&
                    state.spinCatchUpCyclesFirst > 0u,
                "OncePerField caught up more than once in the same field");
        require(SchedulerTestAccess::pendingDeadlineCycle(
                    runtime->eeScheduler(), EeEventType::VBlankStart) == initialVBlankCycle,
                "OncePerField moved the pending VBlank deadline");
    }

    {
        RunState state;
        state.stopAfterEnds = 1u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Full;
        options.withAlarm = true;
        options.hostDeadlineOffset = std::chrono::microseconds(-1'000);
        uint64_t initialVBlankCycle = 0u;
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        require(state.alarms == 1u && state.starts == 1u,
                "Full catch-up did not catch up both overdue events in one field");
        require(state.irq2 == 1u && state.irq3 == 1u && state.irqOrder == std::vector<uint32_t>{2u, 3u},
                "Full catch-up changed VBlank IRQ order");
        require(runtime->eeScheduler().catchUpCycles() - state.catchUpBaseline >
                    state.spinCatchUpCyclesFirst,
                "Full catch-up did not skip the second overdue event");
    }

    {
        RunState state;
        state.stopAfterEnds = 1u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Full;
        options.palMode = true;
        options.hostDeadlineOffset = std::chrono::microseconds(-1'000'000);
        uint64_t initialVBlankCycle = 0u;
        const auto runStarted = std::chrono::steady_clock::now();
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        const auto runFinished = std::chrono::steady_clock::now();
        require(state.spinCatchUpObserved && state.spinCatchUpAfter == initialVBlankCycle,
                "PAL catch-up did not advance to the overdue VBlank");
        require(state.starts == 1u && state.irq2 == 1u && state.irq3 == 1u &&
                    state.irqOrder == std::vector<uint32_t>{2u, 3u},
                "PAL catch-up changed VBlank IRQ order or counts");
        const auto pending = SchedulerTestAccess::pendingVBlankStart(runtime->eeScheduler());
        require(pending.cycle - initialVBlankCycle == kPalPeriodCycles,
                "PAL catch-up changed the 50 Hz successor cycle interval");
        const int64_t startedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            runStarted.time_since_epoch()).count();
        const int64_t finishedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            runFinished.time_since_epoch()).count();
        require(pending.hostNanoseconds >= startedNs + 20'000'000 &&
                    pending.hostNanoseconds <= finishedNs + 20'000'000,
                "PAL catch-up broke the rebased 20 ms host successor deadline");
    }

    {
        R5900Context mainContext{};
        mainContext.pc = kWaitLoopBegin;
        EeScheduler &scheduler = runtime->eeScheduler();
        scheduler.reset(rdram.data(), mainContext);
        require(!SchedulerTestAccess::guestFrameWaiting(scheduler).has_value(),
                "Guest frame wait was configured before setGuestFrameWait");
        scheduler.setGuestFrameWait(1, kWaitLoopBegin, kWaitLoopEnd, false);
        require(SchedulerTestAccess::guestFrameWaiting(scheduler) == true,
                "Guest frame wait did not report the loop start as waiting");
        scheduler.thread(1)->context.pc = kWaitLoopEnd - 4u;
        require(SchedulerTestAccess::guestFrameWaiting(scheduler) == true,
                "Guest frame wait did not include the last loop address");
        scheduler.thread(1)->context.pc = kWaitLoopEnd;
        require(SchedulerTestAccess::guestFrameWaiting(scheduler) == false,
                "Guest frame wait included the exclusive end address");
        scheduler.thread(1)->context.pc = kWaitLoopBegin - 4u;
        require(SchedulerTestAccess::guestFrameWaiting(scheduler) == false,
                "Guest frame wait included an address before the loop");
        scheduler.thread(1)->context.pc = kWaitLoopBegin;
        scheduler.thread(1)->status = EeThreadStatus::Waiting;
        require(!SchedulerTestAccess::guestFrameWaiting(scheduler).has_value(),
                "Guest frame wait reported a blocked thread as drawing");
        scheduler.thread(1)->status = EeThreadStatus::Ready;
        scheduler.setGuestFrameWait(2, kWaitLoopBegin, kWaitLoopEnd, false);
        require(!SchedulerTestAccess::guestFrameWaiting(scheduler).has_value(),
                "Guest frame wait reported a missing thread");
        scheduler.setGuestFrameWait(1, kWaitLoopBegin, 0u, false);
        require(!SchedulerTestAccess::guestFrameWaiting(scheduler).has_value(),
                "Guest frame wait did not disable on end == 0");
    }

    {
        RunState state;
        state.stopAfterEnds = 1u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Full;
        options.hostDeadlineOffset = std::chrono::microseconds(500);
        options.configureFrameWait = true;
        options.holdVBlank = true;
        options.enterWaitLoop = true;
        uint64_t initialVBlankCycle = 0u;
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        require(state.spinCatchUpObserved && state.spinWaitLoopEntered,
                "Frame-wait hold fixture never reached the wait loop");
        require(state.starts == 1u && state.irq2 == 1u && state.irq3 == 1u &&
                    state.irqOrder == std::vector<uint32_t>{2u, 3u},
                "Released frame-wait hold lost or reordered the VBlank");
        require(runtime->eeScheduler().vblanksHeld() - state.vblanksHeldBaseline >= 1u,
                "Frame-wait hold was not counted as released in time");
        const auto pending = SchedulerTestAccess::pendingVBlankStart(runtime->eeScheduler());
        require(pending.cycle > initialVBlankCycle + kDefaultPeriodCycles,
                "Frame-wait hold did not delay the field");
    }

    {
        RunState state;
        state.stopAfterEnds = 1u;
        SpinRunOptions options;
        options.mode = EeScheduler::WallClockCatchUp::Full;
        options.hostDeadlineOffset = std::chrono::microseconds(500);
        options.configureFrameWait = true;
        options.holdVBlank = true;
        options.enterWaitLoop = false;
        uint64_t initialVBlankCycle = 0u;
        const auto runStarted = std::chrono::steady_clock::now();
        runSpinScenario(*runtime, rdram, state, options, &initialVBlankCycle);
        const auto elapsed = std::chrono::steady_clock::now() - runStarted;
        require(state.starts == 1u && state.irq2 == 1u && state.irq3 == 1u &&
                    state.irqOrder == std::vector<uint32_t>{2u, 3u},
                "Frame-wait hold limit lost or reordered the VBlank");
        require(runtime->eeScheduler().vblanksHeld() == state.vblanksHeldBaseline,
                "Frame-wait hold counted a limit expiry as held");
        require(elapsed >= std::chrono::milliseconds(5),
                "Frame-wait hold did not wait for its 6 ms limit");
        const auto pending = SchedulerTestAccess::pendingVBlankStart(runtime->eeScheduler());
        require(pending.cycle == initialVBlankCycle + kDefaultPeriodCycles,
                "Frame-wait hold limit did not keep the original field timeline");
    }
}
} // namespace

int main(int argc, char **argv) {
    setTestErrorMode();
    if (argc == 3 && std::string(argv[1]) == "--assert-wrong-thread") {
        return runWrongThreadAssertionChild(argv[2]);
    }
    if (argc == 2 && std::string(argv[1]) == "--check-wrong-thread-assert") {
        try {
            return checkWrongThreadAssertion(argv[0]);
        } catch (const std::exception &error) {
            std::cerr << "PAL wrong-thread assertion test failed: " << error.what() << '\n';
            return 1;
        }
    }
    try {
        auto runtime = std::make_unique<PS2Runtime>();
        std::vector<uint8_t> rdram(PS2_RAM_SIZE, 0u);
        R5900Context preResetContext{};
        setGsMode(rdram.data(), &preResetContext, runtime.get(), 3);
        require(runtime->eeScheduler().rawGsVideoMode() == 3,
                "Pre-reset GsSetCrt did not retain the raw mode");
        RunState first;
        first.changeVideoMode = true;
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        drakengard::schedulerTestDeadlines.clear();
        drakengard::schedulerTestDeliveries.clear();
#endif
        const auto firstStart = std::chrono::steady_clock::now();
        runScheduler(*runtime, rdram, first);
        const auto elapsed = std::chrono::steady_clock::now() - firstStart;
        require(first.starts == 50u && first.irq2 == 50u && first.irq3 == 50u,
                "Expected exactly 50 VBlank starts, IRQ2s and IRQ3s");
        require(first.irqOrder.size() == 100u, "VBlank interrupt sequence lost or duplicated an event");
        for (size_t i = 0; i < first.irqOrder.size(); ++i) {
            require(first.irqOrder[i] == ((i & 1u) == 0u ? 2u : 3u),
                    "VBlank IRQ2/IRQ3 order changed");
        }
        for (uint32_t tick = 1u; tick <= 50u; ++tick) {
            require(first.waitResults[tick] == ((tick - 1u) & 1u),
                    "WaitVSync parity no longer matches the VBlank tick");
            require(first.guestFlags[tick] == 1u && first.guestTicks[tick] == tick,
                    "VBlank guest flag/tick publication was lost or reordered");
            require(first.fieldBits[tick] == ((tick & 1u) != 0u),
                    "GS FIELD parity no longer matches the VBlank tick");
        }
        require(elapsed >= std::chrono::milliseconds(500) && elapsed < std::chrono::seconds(5),
                "50 VBlank intervals did not run at the expected PAL-scale host pace");
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        checkInsertionsMatchDeliveries(51u, 50u);
        checkTransitionIntervals();
#endif

        RunState afterReset;
        SchedulerTestDeadlineSnapshot pendingAfterReset{};
        SchedulerTestDeadlineSnapshot pendingAfterRun{};
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        drakengard::schedulerTestDeadlines.clear();
        drakengard::schedulerTestDeliveries.clear();
#endif
        runScheduler(*runtime, rdram, afterReset, true, &pendingAfterReset, &pendingAfterRun);
        require(afterReset.starts == 50u && afterReset.irq2 == 50u && afterReset.irq3 == 50u,
                "Scheduler reset lost or duplicated its VBlank events");
        require(pendingAfterReset.cycle == kDefaultPeriodCycles &&
                    pendingAfterRun.cycle - pendingAfterReset.cycle == 294'912'000u &&
                    pendingAfterRun.hostNanoseconds - pendingAfterReset.hostNanoseconds ==
                        1'000'000'000,
                "50 pre-run PAL intervals did not advance the exact queued deadline by 1 second");
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        checkInsertionsMatchDeliveries(51u, 50u);
        checkFiftyPalIntervals();
#endif

        auto lateRuntime = std::make_unique<PS2Runtime>();
        std::vector<uint8_t> lateRdram(PS2_RAM_SIZE, 0u);
        RunState late;
        late.stopAfterEnds = 1u;
        SchedulerTestDeadlineSnapshot injectedLateDeadline{};
        SchedulerTestDeadlineSnapshot pendingAfterLateRun{};
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        drakengard::schedulerTestDeadlines.clear();
        drakengard::schedulerTestDeliveries.clear();
#endif
        const auto lateRunStarted = std::chrono::steady_clock::now();
        runScheduler(*lateRuntime, lateRdram, late, true, &injectedLateDeadline,
                     &pendingAfterLateRun, true);
        const auto lateRunFinished = std::chrono::steady_clock::now();
        require(late.starts == 1u && late.irq2 == 1u && late.irq3 == 1u &&
                    late.irqOrder == std::vector<uint32_t>{2u, 3u},
                "Deterministically late VBlank lost or reordered its callback/IRQs");
        require(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    late.startTimes[1].time_since_epoch()).count() -
                    injectedLateDeadline.hostNanoseconds >= 20'000'000,
                "Fixture did not deliver the VBlank at least one PAL field late");
        require(pendingAfterLateRun.cycle - injectedLateDeadline.cycle == kPalPeriodCycles,
                "Late VBlank changed the guest-cycle interval of its successor");
        const int64_t lateRunStartedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            lateRunStarted.time_since_epoch()).count();
        const int64_t lateRunFinishedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            lateRunFinished.time_since_epoch()).count();
        require(pendingAfterLateRun.hostNanoseconds >= lateRunStartedNs + 20'000'000 &&
                    pendingAfterLateRun.hostNanoseconds <= lateRunFinishedNs + 20'000'000,
                "Late VBlank did not schedule its successor from the rebased PAL epoch");
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        checkInsertionsMatchDeliveries(2u, 1u);
#endif

        auto secondRuntime = std::make_unique<PS2Runtime>();
        std::vector<uint8_t> secondRdram(PS2_RAM_SIZE, 0u);
        RunState secondInstance;
        secondInstance.stopAfterEnds = 1u;
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        drakengard::schedulerTestDeadlines.clear();
        drakengard::schedulerTestDeliveries.clear();
#endif
        runScheduler(*secondRuntime, secondRdram, secondInstance);
        require(secondInstance.starts == 1u && secondInstance.irq2 == 1u && secondInstance.irq3 == 1u,
                "Independent scheduler instance lost or duplicated its first VBlank events");
#if DRAKENGARD_SCHEDULER_TEST_HOOKS
        checkInsertionsMatchDeliveries(2u, 1u);
        require(drakengard::schedulerTestDeadlines[0].cycle == 4'915'299u &&
                    drakengard::schedulerTestDeadlines[1].cycle -
                            drakengard::schedulerTestDeadlines[0].cycle == kDefaultPeriodCycles,
                "Independent scheduler inherited another runtime's PAL mode");
#endif

        runCatchUpAndFrameWaitTests();

        std::cout << "Real EE scheduler PAL VBlank timing, mode transitions, catch-up and reset passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "PAL VBlank scheduler test failed: " << error.what() << '\n';
        return 1;
    }
}
