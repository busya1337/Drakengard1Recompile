# Instrument pinned source copies only. Timers are enabled by DRAKENGARD_PROFILE.
function(drakengard_latch_region variable begin end output)
    string(FIND "${${variable}}" "${begin}" first)
    string(FIND "${${variable}}" "${end}" last)
    if(first LESS 0 OR last LESS first)
        message(FATAL_ERROR "GS latch profiling region changed: ${begin}")
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${${variable}}" ${first} ${length} region)
    set(${output} "${region}" PARENT_SCOPE)
endfunction()

function(drakengard_profile_scanout variable)
    drakengard_latch_region(${variable} "void GSCpuBackend::SnapshotVram(" "GSTransferSnapshot GSCpuBackend::" original)
    set(region "${original}")
    drakengard_replace_pinned(region "    DrainCpuCommands(drakengard::Vif1FifoSite::Readback);"
        "    drakengard::measureGsLatchCall(drakengard::GsLatchPhase::Drain, [&] { DrainCpuCommands(drakengard::Vif1FifoSite::Readback); });" "snapshot drain")
    drakengard_replace_pinned(region "    std::lock_guard<std::mutex> lock(m_mutex);"
        "    drakengard::GsLatchLock lock(m_mutex, drakengard::GsLatchPhase::SnapshotWait);" "snapshot lock")
    drakengard_replace_pinned(region "    drakengard::gpuBridge.barrier(this, __func__);"
        "    { const drakengard::NativePhaseTime timing(drakengard::gsLatchCounter(drakengard::GsLatchPhase::SnapshotBarrier)); drakengard::gpuBridge.barrier(this, __func__); }" "snapshot barrier")
    drakengard_replace_pinned(region "    out.resize(m_vramSize);\n    std::memcpy(out.data(), m_vram, m_vramSize);"
        "    drakengard::measureGsLatchCall(drakengard::GsLatchPhase::SnapshotCopy, [&] { out.resize(m_vramSize); std::memcpy(out.data(), m_vram, m_vramSize); });" "snapshot copy")
    string(REPLACE "${original}" "${region}" source "${${variable}}")
    drakengard_latch_region(source "PresentationFrame GSCpuBackend::Present(" "PresentationFrame GSCpuBackend::PresentFromLocalMemory(" original)
    set(region "${original}")
    drakengard_replace_pinned(region "    if (!drakengard::gsDisplayVBlankInterval) DrainCpuCommands(drakengard::gsProducerVBlankTick ? drakengard::Vif1FifoSite::VBlank : drakengard::Vif1FifoSite::Other);"
        "    if (!drakengard::gsDisplayVBlankInterval) drakengard::measureGsLatchCall(drakengard::GsLatchPhase::Drain, [&] { DrainCpuCommands(drakengard::gsProducerVBlankTick ? drakengard::Vif1FifoSite::VBlank : drakengard::Vif1FifoSite::Other); });" "present drain")
    drakengard_replace_pinned(region "std::lock_guard<std::mutex> lock(m_mutex);"
        "drakengard::GsLatchLock lock(m_mutex, drakengard::GsLatchPhase::SnapshotWait);" "present snapshot lock")
    drakengard_replace_pinned(region "snapshot.assign(m_vram, m_vram + m_vramSize);"
        "drakengard::measureGsLatchCall(drakengard::GsLatchPhase::SnapshotCopy, [&] { snapshot.assign(m_vram, m_vram + m_vramSize); });" "present snapshot copy")
    drakengard_replace_pinned(region "snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));"
        "drakengard::measureGsLatchCall(drakengard::GsLatchPhase::SnapshotInitialize, [&] { snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size())); });" "snapshot initialize")
    drakengard_replace_pinned(region "snapshotBackend.PresentFromLocalMemory(request)"
        "drakengard::measureGsLatchCall(drakengard::GsLatchPhase::Scanout, [&] { return snapshotBackend.PresentFromLocalMemory(request); })" "scanout conversion")
    string(REPLACE "${original}" "${region}" source "${source}")
    set(${variable} "#include \"native_phase_time.h\"\n${source}" PARENT_SCOPE)
endfunction()

function(drakengard_profile_frontend variable)
    drakengard_latch_region(${variable} "void GS::latchHostPresentationFrame()" "bool GS::copyLatchedHostPresentationFrame(" original)
    set(region "${original}")
    drakengard_replace_pinned(region "std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
        "drakengard::GsLatchLock lock(m_stateMutex, drakengard::GsLatchPhase::StateWait);" "latch state lock")
    drakengard_replace_pinned(region "std::lock_guard<std::mutex> backendLock(m_backendLifetimeMutex);"
        "drakengard::GsLatchLock backendLock(m_backendLifetimeMutex, drakengard::GsLatchPhase::BackendWait);" "latch backend lock")
    drakengard_replace_pinned(region "std::lock_guard<std::mutex> presentationLock(m_presentationMutex);"
        "drakengard::GsLatchLock presentationLock(m_presentationMutex, drakengard::GsLatchPhase::PublishWait);" "latch presentation lock")
    drakengard_replace_pinned(region "m_backend->Flush();"
        "drakengard::measureGsLatchCall(drakengard::GsLatchPhase::Flush, [&] { m_backend->Flush(); });" "latch flush")
    drakengard_replace_pinned(region "m_backend->Sync(GSSyncReason::Presentation);"
        "drakengard::measureGsLatchCall(drakengard::GsLatchPhase::Sync, [&] { m_backend->Sync(GSSyncReason::Presentation); });" "latch sync")
    drakengard_replace_pinned(region "frame = m_backend->Present(request);"
        "frame = drakengard::measureGsLatchCall(drakengard::GsLatchPhase::BackendPresent, [&] { return m_backend->Present(request); });" "latch backend present")
    drakengard_replace_pinned(region "        m_hostPresentationFrame = std::move(frame.pixels);"
        "        const drakengard::NativePhaseTime timing(drakengard::gsLatchCounter(drakengard::GsLatchPhase::Publish));\n        m_hostPresentationFrame = std::move(frame.pixels);" "latch publication")
    string(REPLACE "${original}" "${region}" source "${${variable}}")
    set(${variable} "#include \"native_phase_time.h\"\n${source}" PARENT_SCOPE)
endfunction()
