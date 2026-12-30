# Keep the pinned checkout unchanged. Only the EE executor advances strict
# devices and delivers real completion events, including during guest spin loops.
if(NOT DRAKENGARD_PS2RECOMP_ROOT)
    set(DRAKENGARD_PS2RECOMP_ROOT "${CMAKE_SOURCE_DIR}")
endif()
file(READ "${DRAKENGARD_PS2RECOMP_ROOT}/ps2xRuntime/src/lib/Kernel/EeScheduler.cpp" scheduler_source)
file(READ "${DRAKENGARD_PS2RECOMP_ROOT}/ps2xRuntime/include/runtime/ee_scheduler.h" scheduler_header)
macro(replace_scheduler anchor replacement)
    string(REPLACE "${anchor}" "${replacement}" scheduler_next "${scheduler_source}")
    if(scheduler_next STREQUAL scheduler_source)
        message(FATAL_ERROR "Pinned EE scheduler contract changed: ${anchor}")
    endif()
    set(scheduler_source "${scheduler_next}")
endmacro()
macro(replace_scheduler_header anchor replacement)
    string(REPLACE "${anchor}" "${replacement}" scheduler_header_next "${scheduler_header}")
    if(scheduler_header_next STREQUAL scheduler_header)
        message(FATAL_ERROR "Pinned EE scheduler header contract changed: ${anchor}")
    endif()
    set(scheduler_header "${scheduler_header_next}")
endmacro()
if(DRAKENGARD_SCHEDULER_TEST_ACCESS)
    replace_scheduler_header("class EeScheduler\n{"
        "class EeScheduler\n{\n    friend struct SchedulerTestAccess;")
endif()
replace_scheduler_header("    [[nodiscard]] uint64_t currentVSyncTick() const noexcept;"
    "    [[nodiscard]] uint64_t currentVSyncTick() const noexcept;\n    [[nodiscard]] uint64_t currentCycle() const noexcept { return m_eeCycle; }\n    void setRawGsVideoMode(int32_t mode) { if (m_executorThread != std::thread::id{}) assertExecutor(); m_rawGsVideoMode = mode; }\n    [[nodiscard]] int32_t rawGsVideoMode() const noexcept { return m_rawGsVideoMode; }")
replace_scheduler_header("    uint64_t m_vsyncTick = 0;"
    "    uint64_t m_vsyncTick = 0;\n    int32_t m_rawGsVideoMode = -1;")
replace_scheduler("    m_vsyncTick = 0;"
    "    m_vsyncTick = 0;\n    m_rawGsVideoMode = -1;\n    m_lastCatchUpTick = ~0ull;\n    m_hostCatchUpPoll = 0u;\n    m_vblankHeldSince = {};\n    m_vblankHeldCycle = 0u;")
replace_scheduler_header("    uint32_t setGsVSyncCallback(uint32_t callback, uint32_t gp, uint32_t sp);"
    "    uint32_t setGsVSyncCallback(uint32_t callback, uint32_t gp, uint32_t sp);\n    // Guest code slower than real time fast-forwards to the next event once its host deadline has passed, so busy-wait loops do not stretch VBlank and timer events. OncePerField skips to at most one event per field; Off lets emulated time slow down instead. DRAKENGARD_EE_CATCHUP=0|field|1 (PS2X_EE_CATCHUP alias) overrides the mode.\n    enum class WallClockCatchUp : uint8_t\n    {\n        Off,\n        OncePerField,\n        Full,\n    };\n    void setWallClockCatchUp(bool enabled) noexcept { m_wallClockCatchUp = enabled ? WallClockCatchUp::Full : WallClockCatchUp::Off; }\n    void setWallClockCatchUp(WallClockCatchUp mode) noexcept { m_wallClockCatchUp = mode; }\n    [[nodiscard]] WallClockCatchUp wallClockCatchUp() const noexcept;\n    [[nodiscard]] uint64_t catchUpCycles() const noexcept { return m_catchUpCycles.load(std::memory_order_relaxed); }\n    // A game that waits for its vblank by spinning on a counter instead of blocking (sceGsSyncV, WaitVSync): thread threadId is in that wait loop while its pc is in [begin, end). Its frame counts as complete there; with holdVBlank, a due VBlankStart also waits (up to the hold limit) while the thread runs outside the loop. end == 0 turns it off.\n    void setGuestFrameWait(int threadId, uint32_t begin, uint32_t end, bool holdVBlank) noexcept\n    {\n        // Publish end last so the executor reads a complete configuration; the fields are atomics because a game override may call this from another host thread.\n        m_frameWaitThread.store(threadId, std::memory_order_relaxed);\n        m_frameWaitPcBegin.store(begin, std::memory_order_relaxed);\n        m_frameWaitHoldsVBlank.store(holdVBlank, std::memory_order_relaxed);\n        m_frameWaitPcEnd.store(end, std::memory_order_release);\n    }\n    [[nodiscard]] uint64_t vblanksHeld() const noexcept { return m_vblanksHeld.load(std::memory_order_relaxed); }")
replace_scheduler_header("    void updateNextDeadline();"
    "    void updateNextDeadline();\n    // The setGuestFrameWait thread, when it is running or ready: whether it sits in its wait loop.\n    [[nodiscard]] std::optional<bool> guestFrameWaiting();")
replace_scheduler_header("    std::atomic<uint64_t> m_nextDeadlineCycle{0};"
    "    std::atomic<uint64_t> m_nextDeadlineCycle{0};\n    // Host deadline of the event at m_nextDeadlineCycle; lets slow guest code catch up to wall-clock time.\n    std::atomic<std::chrono::steady_clock::rep> m_nextDeadlineHostTicks{0};\n    uint32_t m_hostCatchUpPoll = 0;\n    // Default Full matches upstream and Drakengard's PAL frame-wait needs; the PAL VBlank rebase below stays in place for late fields.\n    WallClockCatchUp m_wallClockCatchUp = WallClockCatchUp::Full;\n    std::optional<WallClockCatchUp> m_envWallClockCatchUp;\n    uint64_t m_lastCatchUpTick = ~0ull;\n    std::atomic<uint64_t> m_catchUpCycles{0};\n    // Guest-frame-wait hold state.\n    std::chrono::microseconds m_vblankHoldLimit{6000};\n    std::chrono::steady_clock::time_point m_vblankHeldSince{};\n    uint64_t m_vblankHeldCycle = 0;\n    std::atomic<uint64_t> m_vblanksHeld{0};\n    std::atomic<int> m_frameWaitThread{0};\n    std::atomic<uint32_t> m_frameWaitPcBegin{0};\n    std::atomic<uint32_t> m_frameWaitPcEnd{0};\n    std::atomic<bool> m_frameWaitHoldsVBlank{false};")
replace_scheduler("#include <algorithm>"
    "#include <algorithm>\n#include <cstdlib>")
replace_scheduler("EeScheduler::EeScheduler(PS2Runtime &runtime)\n    : m_runtime(runtime)\n{\n}"
    "EeScheduler::EeScheduler(PS2Runtime &runtime)\n    : m_runtime(runtime)\n{\n    // DRAKENGARD_EE_CATCHUP=0|field|1 (PS2X_EE_CATCHUP accepted as the upstream alias).\n    const auto parseCatchUp = [](const char *value) noexcept\n    {\n        if (std::strcmp(value, \"0\") == 0)\n            return WallClockCatchUp::Off;\n        if (std::strcmp(value, \"field\") == 0)\n            return WallClockCatchUp::OncePerField;\n        return WallClockCatchUp::Full;\n    };\n    if (const char *value = std::getenv(\"DRAKENGARD_EE_CATCHUP\"); value && *value)\n        m_envWallClockCatchUp = parseCatchUp(value);\n    else if (const char *alias = std::getenv(\"PS2X_EE_CATCHUP\"); alias && *alias)\n        m_envWallClockCatchUp = parseCatchUp(alias);\n}")
replace_scheduler("    if (m_eeCycle < m_sliceEndCycle)\n    {\n        return false;\n    }"
    "    // Guest code that runs slower than real time (busy-wait loops) would otherwise stretch\n    // VBlank and timer events; once the host deadline has passed, fast-forward to the event.\n    const WallClockCatchUp catchUp = wallClockCatchUp();\n    if (catchUp != WallClockCatchUp::Off && nextEventCycle != 0u && (++m_hostCatchUpPoll & 0xFFu) == 0u &&\n        !(catchUp == WallClockCatchUp::OncePerField && m_lastCatchUpTick == m_vsyncTick))\n    {\n        const auto hostDeadline = std::chrono::steady_clock::time_point(\n            std::chrono::steady_clock::duration(m_nextDeadlineHostTicks.load(std::memory_order_acquire)));\n        if (std::chrono::steady_clock::now() >= hostDeadline)\n        {\n            m_lastCatchUpTick = m_vsyncTick;\n            const auto skipped = static_cast<uint32_t>(std::min<uint64_t>(\n                nextEventCycle - m_eeCycle, std::numeric_limits<uint32_t>::max()));\n            m_catchUpCycles.fetch_add(skipped, std::memory_order_relaxed);\n            accountCycles(skipped);\n            m_checkpointPending.store(true, std::memory_order_release);\n            return true;\n        }\n    }\n\n    if (m_eeCycle < m_sliceEndCycle)\n    {\n        return false;\n    }")
replace_scheduler("void EeScheduler::accountCycles(uint32_t cycles) noexcept"
    "EeScheduler::WallClockCatchUp EeScheduler::wallClockCatchUp() const noexcept\n{\n    return m_envWallClockCatchUp.value_or(m_wallClockCatchUp);\n}\n\nvoid EeScheduler::accountCycles(uint32_t cycles) noexcept")
replace_scheduler("void EeScheduler::bindMainContextForSyscall(R5900Context &ctx, uint8_t *rdram)\n{"
    "std::optional<bool> EeScheduler::guestFrameWaiting()\n{\n    const uint32_t end = m_frameWaitPcEnd.load(std::memory_order_acquire);\n    if (end == 0u)\n        return std::nullopt;\n    const int threadId = m_frameWaitThread.load(std::memory_order_relaxed);\n    const uint32_t begin = m_frameWaitPcBegin.load(std::memory_order_relaxed);\n    const auto it = m_threads.find(threadId);\n    if (it == m_threads.end())\n        return std::nullopt;\n    const GuestThread &thread = it->second;\n    // Blocked on something else (a semaphore, a sleep): neither drawing nor waiting for its vblank.\n    if (thread.status != EeThreadStatus::Running && thread.status != EeThreadStatus::Ready)\n        return std::nullopt;\n    const uint32_t pc = thread.activeContext().pc;\n    return pc >= begin && pc < end;\n}\n\nvoid EeScheduler::bindMainContextForSyscall(R5900Context &ctx, uint8_t *rdram)\n{")
replace_scheduler("    m_nextDeadlineCycle.store(it->deadlineCycle, std::memory_order_release);\n}"
    "    m_nextDeadlineCycle.store(it->deadlineCycle, std::memory_order_release);\n    m_nextDeadlineHostTicks.store(it->hostDeadline.time_since_epoch().count(), std::memory_order_release);\n}")
set(scheduler_header_file "${CMAKE_BINARY_DIR}/private_headers/runtime/ee_scheduler.h")
get_filename_component(scheduler_header_dir "${scheduler_header_file}" DIRECTORY)
file(MAKE_DIRECTORY "${scheduler_header_dir}")
file(CONFIGURE OUTPUT "${scheduler_header_file}" CONTENT "${scheduler_header}" @ONLY)
target_include_directories(ps2_runtime BEFORE PUBLIC "${CMAKE_BINARY_DIR}/private_headers")
set(scheduler_wait "                waitForEvent();\n                continue;")
replace_scheduler("${scheduler_wait}"
    "                if (drakengard::advanceFirmwareIopWhileEeIdle()) {\n                    for (uint32_t cause : m_runtime.memory().consumeCompletedDmacCauses()) dispatchIrq(true, cause);\n                    if (!m_pendingInvocations.empty()) continue;\n                }\n${scheduler_wait}")
set(scheduler_run_entry "    m_running.store(true, std::memory_order_release);")
replace_scheduler("${scheduler_run_entry}" "${scheduler_run_entry}\n    EeDeviceSafePoint devices;")
replace_scheduler("        processPendingEvents();"
    "        devices.advance(*this,m_runtime,m_eeCycle,(m_enabledIntcMask & 1u)!=0,thread(kMainThreadId) ? &thread(kMainThreadId)->context : nullptr);\n        processPendingEvents();")
replace_scheduler("            function(m_rdram, &context, &m_runtime);"
    "            const uint32_t entryPc = context.pc;\n            const uint32_t entryRa = getRegU32(&context, 31);\n            const uint32_t entrySp = getRegU32(&context, 29);\n            function(m_rdram, &context, &m_runtime);\n            drakengard::diagnoseEeTransfer(\"scheduler\", entryPc, entryPc, entryRa, entrySp, m_rdram, context);")
replace_scheduler("    handlers.emplace(id,"
    "    logEeIrqRegistration(dmac,cause,handler,argument,gp);\n    handlers.emplace(id,")
replace_scheduler("    case EeEventType::VBlankStart:\n        ++m_vsyncTick;"
    "    case EeEventType::VBlankStart:\n        drakengard::firmwareIopVideoEvent(true);\n        ++m_vsyncTick;")
replace_scheduler("        m_runtime.memory().gs().vsyncTick.store(m_vsyncTick, std::memory_order_release);"
    "        drakengard::captureGsVBlank(m_runtime.gs(), m_vsyncTick);\n        m_runtime.memory().gs().vsyncTick.store(m_vsyncTick, std::memory_order_release);")
replace_scheduler("    case EeEventType::VBlankEnd:\n        dispatchIrq(false, 3u);"
    "    case EeEventType::VBlankEnd:\n        drakengard::firmwareIopVideoEvent(false);\n        dispatchIrq(false, 3u);")
replace_scheduler("    std::sort(matching.begin(), matching.end(),"
    "    logEeIrqDelivery(dmac,cause,matching.size());\n    std::sort(matching.begin(), matching.end(),")
replace_scheduler("void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)\n{\n    assertExecutor();"
    "void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)\n{\n    assertExecutor();\n    if (!dmac) drakengard::latchEeIntcCause(cause);")
replace_scheduler("    std::memcpy(m_rdram + physical, &value, sizeof(value));"
    "    auto* writer = currentThread();\n    drakengard::traceEeWatchedWrite(m_rdram, physical, sizeof(value), value, 0u, \"SCHEDULER32\", writer ? &writer->activeContext() : nullptr);\n    std::memcpy(m_rdram + physical, &value, sizeof(value));")
replace_scheduler("    constexpr auto kVBlankPeriod = std::chrono::microseconds(16667);"
    "    constexpr auto kVBlankPeriod = std::chrono::microseconds(16667);\n    // Nominal interlaced PAL is 50 fields/s; non-interlaced PAL's ~49.76 Hz is not modeled.\n    constexpr auto kPalVBlankPeriod = std::chrono::microseconds(20000);")
replace_scheduler("    constexpr uint64_t kVBlankPeriodCycles = microsecondsToEeCycles(16667u);"
    "    constexpr uint64_t kVBlankPeriodCycles = microsecondsToEeCycles(16667u);\n    constexpr uint64_t kPalVBlankPeriodCycles = 5898240u;")
replace_scheduler("                scheduleEvent(scheduled.deadlineCycle + kVBlankDurationCycles,\n                              scheduled.hostDeadline + kVBlankDuration,\n                              EeEvent{EeEventType::VBlankEnd, 0, m_vsyncTick + 1u});\n                scheduleEvent(scheduled.deadlineCycle + kVBlankPeriodCycles,\n                              scheduled.hostDeadline + kVBlankPeriod,"
    "                uint64_t deadlineCycle = scheduled.deadlineCycle;\n                auto anchor = scheduled.hostDeadline;\n                const bool held = m_vblankHeldSince != std::chrono::steady_clock::time_point{};\n                if (m_frameWaitHoldsVBlank.load(std::memory_order_acquire) && guestFrameWaiting() == false)\n                {\n                    // Held (setGuestFrameWait holdVBlank): again in a moment, unless it has waited its limit.\n                    constexpr auto kHoldStep = std::chrono::microseconds(250);\n                    const auto now = std::chrono::steady_clock::now();\n                    if (!held)\n                    {\n                        m_vblankHeldSince = scheduled.hostDeadline;\n                        m_vblankHeldCycle = scheduled.deadlineCycle;\n                    }\n                    if (now - m_vblankHeldSince < m_vblankHoldLimit)\n                    {\n                        scheduleEvent(std::max(scheduled.deadlineCycle, m_eeCycle) + microsecondsToEeCycles(250u),\n                                      now + kHoldStep, scheduled.event);\n                        continue;\n                    }\n                    // The frame overran even the limit: it gets its second field as without the hold, the\n                    // fields keep their times.\n                    deadlineCycle = m_vblankHeldCycle;\n                    anchor = m_vblankHeldSince;\n                }\n                else if (held)\n                {\n                    // Released in time: the next field counts from now.\n                    m_vblanksHeld.fetch_add(1u, std::memory_order_relaxed);\n                }\n                m_vblankHeldSince = {};\n                const bool pal50 = m_rawGsVideoMode == 3;\n                const uint64_t periodCycles = pal50 ? kPalVBlankPeriodCycles : kVBlankPeriodCycles;\n                const auto hostPeriod = pal50 ? kPalVBlankPeriod : kVBlankPeriod;\n                const auto hostNow = std::chrono::steady_clock::now();\n                const auto hostEpoch = hostNow - anchor >= hostPeriod ? hostNow : anchor;\n                const uint64_t nextCycle = deadlineCycle + periodCycles;\n                scheduleEvent(deadlineCycle + kVBlankDurationCycles,\n                              hostEpoch + kVBlankDuration,\n                              EeEvent{EeEventType::VBlankEnd, 0, m_vsyncTick + 1u});\n                const auto nextHostDeadline = hostEpoch + hostPeriod;\n                scheduleEvent(nextCycle, nextHostDeadline,")
if(DRAKENGARD_SCHEDULER_TEST_HOOKS)
    set(vblank_test_delivery "            if (scheduled.event.type == EeEventType::VBlankStart) drakengard::recordSchedulerTestDelivery(scheduled.sequence);\n")
    set(vblank_test_insertion "        if (event.type == EeEventType::VBlankStart) drakengard::recordSchedulerTestInsertion(m_deadlines.back().sequence, deadlineCycle, std::chrono::duration_cast<std::chrono::nanoseconds>(hostDeadline.time_since_epoch()).count());\n")
    replace_scheduler("        for (ScheduledEvent &scheduled : due)\n        {\n            if (scheduled.event.type == EeEventType::VBlankStart)"
        "        for (ScheduledEvent &scheduled : due)\n        {\n${vblank_test_delivery}            if (scheduled.event.type == EeEventType::VBlankStart)")
    replace_scheduler("        m_deadlines.push_back(ScheduledEvent{deadlineCycle, hostDeadline, event, ++m_eventSequence});"
        "        m_deadlines.push_back(ScheduledEvent{deadlineCycle, hostDeadline, event, ++m_eventSequence});\n${vblank_test_insertion}")
endif()
set(scheduler_file "${CMAKE_BINARY_DIR}/private_cooperative_Scheduler.cpp")
file(CONFIGURE OUTPUT "${scheduler_file}"
    CONTENT "#include \"ee_device_safe_point.h\"\n#include \"ee_transfer_diagnostic.h\"\n#include \"gs_vblank_capture.h\"\n${scheduler_source}" @ONLY)
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/EeScheduler[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${scheduler_file}")
