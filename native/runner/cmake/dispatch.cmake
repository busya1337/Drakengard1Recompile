# Included by overlay.cmake inside drakengard_configure_runner.
# Add a separate exact-address kernel table instead of expanding the dense
# application table across the unused 2GB guest virtual-address interval.
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/ps2_runtime.cpp" runtime_original)
string(REPLACE "return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;"
    "return lookupKernelFunction(address) != nullptr || (generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr);"
    runtime_guarded "${runtime_original}")
if(runtime_guarded STREQUAL runtime_original)
    message(FATAL_ERROR "Pinned hasFunction contract changed")
endif()
string(REPLACE "pushDispatchPc(address);"
    "pushDispatchPc(address);\n    if (auto kernel = lookupKernelFunction(address)) return kernel;"
    runtime_extended "${runtime_guarded}")
if(runtime_extended STREQUAL runtime_guarded)
    message(FATAL_ERROR "Pinned lookupFunction contract changed")
endif()
string(REPLACE "m_iopSubsystem->onSifTransfer(transfer);"
    "diagnoseSifTransfer(rdram, transfer);\n    if (transfer.phase == ps2x::iop::SifTransferPhase::BeforeCopy) drakengard::processSifTransfer(this, rdram, transfer);\n    m_iopSubsystem->onSifTransfer(transfer);\n    if (transfer.phase != ps2x::iop::SifTransferPhase::BeforeCopy) drakengard::processSifTransfer(this, rdram, transfer);"
    runtime_traced "${runtime_extended}")
if(runtime_traced STREQUAL runtime_extended)
    message(FATAL_ERROR "Pinned SIF transfer contract changed")
endif()
string(REPLACE "m_iopSubsystem->reset();"
    "drakengard::resetSifChannel(this);\n    m_iopSubsystem->reset();"
    runtime_reset "${runtime_traced}")
if(runtime_reset STREQUAL runtime_traced)
    message(FATAL_ERROR "Pinned IOP reset contract changed")
endif()
string(REPLACE "catch (const std::exception &)\n    {"
    "catch (const drakengard::StrictDeviceError&) { throw; }\n    catch (const std::exception &)\n    {"
    runtime_fatal_devices "${runtime_reset}")
if(runtime_fatal_devices STREQUAL runtime_reset)
    message(FATAL_ERROR "Pinned runtime memory exception contract changed")
endif()
include("${REPO_ROOT}/native/runner/cmake/thread_failure.cmake")
string(REPLACE "    const uint32_t entryPc = ctx->pc;\n    targetFn(rdram, ctx, this);"
    "    const uint32_t entryPc = ctx->pc;\n    const uint32_t entryRa = getRegU32(ctx, 31);\n    const uint32_t entrySp = getRegU32(ctx, 29);\n    drakengard::diagnoseEeListEntry(entryPc, rdram, *ctx);\n    targetFn(rdram, ctx, this);\n    drakengard::diagnoseEeTransfer(\"dispatch\", sourcePc, entryPc, entryRa, entrySp, rdram, *ctx);"
    runtime_diagnostic "${runtime_fatal_devices}")
if(runtime_diagnostic STREQUAL runtime_fatal_devices)
    message(FATAL_ERROR "Pinned guest dispatch target invocation changed")
endif()
string(REPLACE "    const uint64_t currentTick = rt->eeScheduler().currentVSyncTick();"
    "    const uint64_t currentTick = rt->memory().gs().vsyncTick.load(std::memory_order_acquire);\n    drakengard::observeGsUiTick(currentTick);"
    runtime_tick_metric "${runtime_diagnostic}")
if(runtime_tick_metric STREQUAL runtime_diagnostic)
    message(FATAL_ERROR "Pinned UploadFrame guest-tick metric point changed")
endif()
set(presentation_metric_anchor "    PS2_IF_AGRESSIVE_LOGS({\n        static uint32_t s_uploadDebugCount = 0u;")
string(REPLACE "${presentation_metric_anchor}"
    "    drakengard::observeGsRgb(s_scratch, width, height);\n${presentation_metric_anchor}"
    runtime_presentation_metric "${runtime_tick_metric}")
if(runtime_presentation_metric STREQUAL runtime_tick_metric)
    message(FATAL_ERROR "Pinned valid GS readback metric point changed")
endif()
set(runtime_file "${CMAKE_BINARY_DIR}/private_extended_Runtime.cpp")
include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")
drakengard_replace_pinned(runtime_presentation_metric
    "static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight)"
    "static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight, drakengard::GsLivePresenter& livePresenter)"
    "host live GS frame upload")
drakengard_replace_pinned(runtime_presentation_metric
    "static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight, drakengard::GsLivePresenter& livePresenter)\n{"
    [=[static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight, drakengard::GsLivePresenter& livePresenter)
{
    struct ProgressiveTextureScope {
        uint32_t previous;
        explicit ProgressiveTextureScope(uint32_t texture) : previous(drakengard::progressiveTargetTexture) {
            drakengard::progressiveTargetTexture = texture;
        }
        ~ProgressiveTextureScope() { drakengard::progressiveTargetTexture = previous; }
    };]=]
    "host progressive presentation target scope")
drakengard_replace_pinned(runtime_presentation_metric
    "        rt->gs().latchHostPresentationFrame();"
    "        livePresenter.beforeLatch();\n        replayExport.arm(currentTick);\n        drakengard::gsLatchedHostTick = currentTick;\n        {\n            ProgressiveTextureScope progressiveTexture(tex.id);\n            drakengard::latchedHostProgressive = false;\n            drakengard::latchedHostHasPixels = false;\n            const drakengard::NativePhaseTime timing(drakengard::latchWallNanoseconds);\n            rt->gsForPresentation().latchHostPresentationFrame();\n        }\n        replayExport.finish();\n        livePresenter.afterLatch();"
    "host GS frame replay export boundary")
drakengard_replace_pinned(runtime_presentation_metric
    "    if (!rt->gs().copyLatchedHostPresentationFrame(s_scratch,"
    "    if (!rt->gsForPresentation().copyLatchedHostPresentationFrame(s_scratch,"
    "host presentation copy without VIF1 wait")
drakengard_replace_pinned(runtime_presentation_metric
    "        s_lastPresentationTick = currentTick;\n        s_hasLatchedInitialFrame = true;"
    "        s_lastPresentationTick = drakengard::gsLatchedHostTick;\n        s_hasLatchedInitialFrame = true;\n        if (drakengard::latchedHostProgressive && !drakengard::latchedHostHasPixels) {\n            outWidth = drakengard::latchedHostFrameWidth;\n            outHeight = drakengard::latchedHostFrameHeight;\n            s_lastWidth = outWidth;\n            s_lastHeight = outHeight;\n            s_hasUploadedFrame = true;\n            livePresenter.hostUploaded();\n            return;\n        }"
    "remember the exact GS interval consumed by the window")
drakengard_replace_pinned(runtime_presentation_metric
    "    drakengard::observeGsUiTick(currentTick);"
    "    static drakengard::GsFrameReplayExport replayExport;\n    drakengard::observeGsUiTick(currentTick);"
    "host GS replay exporter lifetime")
drakengard_replace_pinned(runtime_presentation_metric
    "    drakengard::observeGsRgb(s_scratch, width, height);"
    "    replayExport.observe(currentTick, s_scratch);\n    drakengard::observeGsRgb(s_scratch, width, height);\n    const bool progressive = drakengard::latchedHostProgressive;\n    const uint32_t rowStep = drakengard::hostScanoutRowStep(drakengard::latchedHostScanoutMode, progressive);\n    const uint32_t textureHeight = gsScanoutReadHeight(height, drakengard::latchedHostScanoutMode, progressive);"
    "host GS replay visible frame trigger")
drakengard_replace_pinned(runtime_presentation_metric
    "            height != s_lastHeight)"
    "            textureHeight != s_lastHeight)" "host upload dimension logging")
drakengard_replace_pinned(runtime_presentation_metric
    "    s_lastHeight = height;\n\n    std::fill(s_uploadBuffer"
    "    s_lastHeight = textureHeight;\n\n    if (progressive) {\n        outWidth = width;\n        outHeight = textureHeight;\n        s_hasUploadedFrame = true;\n        if (!s_scratch.empty() && width && height) livePresenter.hostUploaded();\n        return;\n    }\n\n    std::fill(s_uploadBuffer" "host upload cached dimensions")
drakengard_replace_pinned(runtime_presentation_metric
    "const uint32_t copyHeight = std::min<uint32_t>(height, FB_HEIGHT);"
    "const uint32_t copyHeight = std::min<uint32_t>(textureHeight, FB_HEIGHT);" "host upload source rows")
drakengard_replace_pinned(runtime_presentation_metric
    "const size_t srcOffset = static_cast<size_t>(y) * srcRowBytes;"
    "const size_t srcOffset = static_cast<size_t>(y) * rowStep * srcRowBytes;" "host upload ignores scanout row expansion")
drakengard_replace_pinned(runtime_presentation_metric
    "    outWidth = width;\n    outHeight = height;\n    s_hasUploadedFrame"
    "    outWidth = width;\n    outHeight = textureHeight;\n    s_hasUploadedFrame" "host upload active rectangle")
drakengard_replace_pinned(runtime_presentation_metric
    "    outHeight = textureHeight;\n    s_hasUploadedFrame = true;"
    "    outHeight = textureHeight;\n    s_hasUploadedFrame = true;\n    if (!s_scratch.empty() && width && height) livePresenter.hostUploaded();"
    "host valid GS upload")
drakengard_replace_pinned(runtime_presentation_metric
    "void PS2Runtime::Store32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint32_t value)\n{"
    "void PS2Runtime::Store32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint32_t value)\n{\n    drakengard::GsDmaCpuScope gifCpuScope((vaddr&0x1fffffffu)==0x1000a000u && (value&0x100u),ctx->pc,getRegU32(ctx,31),getRegU32(ctx,29),rdram,PS2_RAM_SIZE);"
    "GIF CPU store scope")
drakengard_replace_pinned(runtime_presentation_metric
    "                                         uint32_t chcr)\n{"
    "                                         uint32_t chcr)\n{\n    drakengard::GsDmaCpuScope gifCpuScope(true,ctx->pc,getRegU32(ctx,31),getRegU32(ctx,29),rdram,PS2_RAM_SIZE);"
    "GIF CPU chain scope")
include("${CMAKE_CURRENT_LIST_DIR}/caim_vif_trace.cmake")
drakengard_trace_caim_micro(runtime_presentation_metric)
drakengard_replace_pinned(runtime_presentation_metric
    "        SetConfigFlags(FLAG_WINDOW_RESIZABLE);\n        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);"
    "        SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);\n        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);\n        drakengard::sizeGameWindow();"
    "host game window initialization")
drakengard_replace_pinned(runtime_presentation_metric
    "    Texture2D frameTex = LoadTextureFromImage(blank);\n    UnloadImage(blank);"
    "    Texture2D frameTex = LoadTextureFromImage(blank);\n    UnloadImage(blank);\n    drakengard::HostFramePresenter framePresenter(frameTex);\n    drakengard::GsLivePresenter livePresenter;"
    "host frame texture initialization")
drakengard_replace_pinned(runtime_presentation_metric
    "        UploadFrame(frameTex, this, presentWidth, presentHeight);"
    "        drakengard::perfOverlayBeginFrame();\n        UploadFrame(frameTex, this, presentWidth, presentHeight, livePresenter);\n        drakengard::perfOverlayEndUpload();"
    "host live GS latch")
drakengard_replace_pinned(runtime_presentation_metric
    "        BeginDrawing();\n        ClearBackground"
    "        BeginDrawing();\n        drakengard::perfOverlayBeginDraw();\n        ClearBackground"
    "host draw timing start")
drakengard_replace_pinned(runtime_presentation_metric
    [=[        const float srcWidth = static_cast<float>(std::max<uint32_t>(1u, presentWidth));
        const float srcHeight = static_cast<float>(std::max<uint32_t>(1u, presentHeight));
        const float screenWidth = static_cast<float>(GetScreenWidth());
        const float screenHeight = static_cast<float>(GetScreenHeight());
        const float scale = std::min(screenWidth / srcWidth, screenHeight / srcHeight);
        const float dstWidth = srcWidth * scale;
        const float dstHeight = srcHeight * scale;
        const Rectangle srcRect{0.0f, 0.0f, srcWidth, srcHeight};
        const Rectangle dstRect{
            (screenWidth - dstWidth) * 0.5f,
            (screenHeight - dstHeight) * 0.5f,
            dstWidth,
            dstHeight};
        DrawTexturePro(frameTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);]=]
    "        const auto screenWidth = static_cast<float>(GetScreenWidth());\n        const auto screenHeight = static_cast<float>(GetScreenHeight());\n        const bool liveDrawn = livePresenter.draw(screenWidth, screenHeight);\n        if (!liveDrawn)\n            framePresenter.draw(presentWidth, presentHeight, screenWidth, screenHeight,\n                drakengard::hostFieldSampleOffset(drakengard::latchedHostScanoutMode,\n                    drakengard::gsLatchedHostTick, drakengard::latchedHostProgressive));\n        livePresenter.drawFpsOverlay();"
    "host frame draw")
drakengard_replace_pinned(runtime_presentation_metric
    "        EndDrawing();"
    "        drakengard::perfOverlayEndDraw();\n        drakengard::perfOverlayBeginPresent();\n        EndDrawing();\n        livePresenter.windowPresented(liveDrawn, frameTex.id != 0 && presentWidth && presentHeight, screenWidth, screenHeight);"
    "host window presentation")
drakengard_replace_pinned(runtime_presentation_metric
    "        uint32_t presentWidth = FB_WIDTH;"
    "        if (drakengard::gsFieldHotkeyEnabled() && IsWindowFocused() && IsKeyPressed(KEY_F8)) drakengard::armGsFieldCapture();\n        if (!IsWindowState(FLAG_WINDOW_HIDDEN) && IsKeyPressed(KEY_F11)) ToggleBorderlessWindowed();\n        uint32_t presentWidth = FB_WIDTH;"
    "host fullscreen input")
drakengard_replace_pinned(runtime_presentation_metric
    "    UnloadTexture(frameTex);\n    CloseWindow();"
    "    livePresenter.release();\n    framePresenter.release();\n    UnloadTexture(frameTex);\n    CloseWindow();"
    "host frame cleanup")
include("${CMAKE_CURRENT_LIST_DIR}/gs_cpu_fifo.cmake")
drakengard_fifo_runtime(runtime_presentation_metric)
set(execute_anchor [=[                                     m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                   m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                   m_gs, &m_memory, startPC, top, itop, 65536);]=])
drakengard_replace_pinned(runtime_presentation_metric
    "${execute_anchor}"
    "                                      drakengard::runVu1Recorded(m_vu1, m_memory, false, startPC, top, itop, 65536, [&] {\n                                      drakengard::runMtvu(m_memory, [&] {\n${execute_anchor}\n                                      });\n                                      });"
    "VU1 MSCAL execute handoff")
set(resume_anchor [=[                                     m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                  m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                  m_gs, &m_memory, top, itop, 65536);]=])
drakengard_replace_pinned(runtime_presentation_metric
    "${resume_anchor}"
    "                                      drakengard::runVu1Recorded(m_vu1, m_memory, true, 0, top, itop, 65536, [&] {\n                                      drakengard::runMtvu(m_memory, [&] {\n${resume_anchor}\n                                      });\n                                      });"
    "VU1 MSCNT resume handoff")
drakengard_replace_pinned(runtime_presentation_metric
    "                                     R5900Context *cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;\n                                     if (!cpuContext)\n                                     {\n                                         cpuContext = &m_cpuContext;\n                                     }\n                                     m_vu1.state().dBitEnabled =\n                                         (cpuContext->vu0_fbrst & (1u << 10)) != 0u;\n                                     m_vu1.state().tBitEnabled =\n                                         (cpuContext->vu0_fbrst & (1u << 11)) != 0u;"
    "                                     const bool onVif1Worker = m_memory.onVif1Worker();\n                                     R5900Context *cpuContext = onVif1Worker ? nullptr : (m_eeScheduler ? m_eeScheduler->currentContext() : nullptr);\n                                     if (!cpuContext && !onVif1Worker)\n                                     {\n                                         cpuContext = &m_cpuContext;\n                                     }\n                                     const uint32_t vu0Fbrst = onVif1Worker ? m_memory.vif1JobVu0Fbrst() : cpuContext->vu0_fbrst;\n                                     m_vu1.state().dBitEnabled =\n                                         (vu0Fbrst & (1u << 10)) != 0u;\n                                     m_vu1.state().tBitEnabled =\n                                         (vu0Fbrst & (1u << 11)) != 0u;"
    "VU1 VIF1 worker FBRST snapshot")
drakengard_replace_pinned(runtime_presentation_metric
    "                                     cpuContext->vu0_vpu_stat =\n                                         (cpuContext->vu0_vpu_stat & ~0x0600u) |\n                                         (m_vu1.state().stoppedByD ? 0x0200u : 0u) |\n                                         (m_vu1.state().stoppedByT ? 0x0400u : 0u); });"
    "                                     if (onVif1Worker)\n                                     {\n                                         m_memory.setVif1WorkerStopBits((m_vu1.state().stoppedByD ? 0x0200u : 0u) |\n                                                                        (m_vu1.state().stoppedByT ? 0x0400u : 0u));\n                                     }\n                                     else if (cpuContext)\n                                     {\n                                         cpuContext->vu0_vpu_stat =\n                                             (cpuContext->vu0_vpu_stat & ~0x0600u) |\n                                             (m_vu1.state().stoppedByD ? 0x0200u : 0u) |\n                                             (m_vu1.state().stoppedByT ? 0x0400u : 0u);\n                                     } });"
    "VU1 VIF1 worker status handoff")
drakengard_replace_pinned(runtime_presentation_metric
    "    m_gs.init(gsVram, static_cast<uint32_t>(PS2_GS_VRAM_SIZE), &m_memory.gs());"
    "    m_memory.setVif1Threaded(false);\n    drakengard::setVif1VpuStatReadHook(nullptr, nullptr);\n    m_gs.init(gsVram, static_cast<uint32_t>(PS2_GS_VRAM_SIZE), &m_memory.gs());"
    "stop VIF1 worker before rebinding core subsystems")
drakengard_replace_pinned(runtime_presentation_metric
    "    m_vu0.reset();\n    m_vu1.reset();\n\n    m_boundRdram = rdram;"
    [=[    m_vu0.reset();
    m_vu1.reset();
    m_memory.setVu0FbrstProvider([this]()
                                 {
                                     const R5900Context *cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                     return (cpuContext ? cpuContext : &m_cpuContext)->vu0_fbrst; });
    m_memory.setVif1CompletionNotifier([this]()
                                       {
                                           if (m_eeScheduler)
                                               m_eeScheduler->postEvent(EeEvent{EeEventType::Dmac, 0u, 0u});
                                       });
    drakengard::setVif1VpuStatReadHook(&m_memory, [](void *context, uint32_t value) -> uint32_t
                                       { return static_cast<PS2Memory *>(context)->vif1VpuStatForEe(value); });
    if (drakengard::vif1ThreadRequested())
        m_memory.setVif1Threaded(true);

    m_boundRdram = rdram;]=]
    "enable opt-in VIF1 worker")
drakengard_replace_pinned(runtime_presentation_metric
    "        requestStop();\n        m_iopSubsystem.reset();"
    "        requestStop();\n        m_memory.setVif1Threaded(false);\n        drakengard::setVif1VpuStatReadHook(nullptr, nullptr);\n        m_iopSubsystem.reset();"
    "stop VIF1 worker during runtime teardown")
drakengard_replace_pinned(runtime_presentation_metric
    "        InitAudioDevice();"
    "        // Muted local build."
    "disable host audio initialization")
drakengard_replace_pinned(runtime_presentation_metric
    "m_audioBackend.setAudioReady(IsAudioDeviceReady());"
    "m_audioBackend.setAudioReady(false);"
    "disable host audio backend")
drakengard_replace_pinned(runtime_presentation_metric
    "    drakengard::observeGsRgb(s_scratch, width, height);"
    "    drakengard::captureGsFields(drakengard::gsLatchedHostTick, drakengard::latchedHostScanoutMode, width, height, s_scratch, displayFbp, sourceFbp);\n    drakengard::observeGsRgb(s_scratch, width, height);"
    "bounded host field capture")
set(runtime_presentation_metric "#include \"gs_field_diagnostic.h\"\n${runtime_presentation_metric}")
file(CONFIGURE OUTPUT "${runtime_file}"
    CONTENT "#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n#include \"gs_live_presenter.h\"\n#include \"capture/gs_frame_replay_export.h\"\n#include <exception>\n#include \"game_thread_guard.h\"\n#include \"kernel_functions.h\"\n#include \"strict_device_error.h\"\n#include \"sif_diagnostic.h\"\n#include \"sif_transport.h\"\n#include \"ee_transfer_diagnostic.h\"\n#include \"mtvu.h\"\n#include \"vu1_recording.h\"\n${runtime_presentation_metric}" @ONLY)
set_source_files_properties("${runtime_file}" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib")

# Opt-in VIF1/VU1 worker: the GS facade waits at HLE sync points while
# presentation reads the GS without waiting, and VPU_STAT reads route through
# the worker-aware proxy below.
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/include/ps2_runtime.h" runtime_header)
drakengard_replace_pinned(runtime_header
    "#include \"runtime/ps2_vfs.h\"\n#include \"ps2x/iop/iop_types.h\""
    "#include \"runtime/ps2_vfs.h\"\n#include \"ps2x/iop/iop_types.h\"\n#include \"${REPO_ROOT}/native/runner/vif1_worker.h\""
    "PS2Runtime VIF1 VPU_STAT proxy include")
drakengard_replace_pinned(runtime_header
    "    inline GS &gs() { return m_gs; }\n    inline const GS &gs() const { return m_gs; }"
    "    // The GS as the guest sees it: after queued VIF1 transfers.\n    inline GS &gs() { m_memory.waitForVif1(); return m_gs; }\n    inline const GS &gs() const { m_memory.waitForVif1(); return m_gs; }\n    // Without waiting: presentation shows whatever has been drawn by then.\n    inline GS &gsForPresentation() { return m_gs; }"
    "PS2Runtime GS VIF1 worker wait")
drakengard_replace_pinned(runtime_header
    "    uint32_t vu0_vpu_stat;\n"
    "    drakengard::Vif1VpuStat vu0_vpu_stat;\n"
    "PS2Runtime VPU_STAT read proxy")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/private_headers")
file(WRITE "${CMAKE_BINARY_DIR}/private_headers/ps2_runtime.h" "${runtime_header}")
if(MSVC)
    target_compile_options(ps2_runtime PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_BINARY_DIR}/private_headers/ps2_runtime.h>")
else()
    target_compile_options(ps2_runtime PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include \"${CMAKE_BINARY_DIR}/private_headers/ps2_runtime.h\">")
endif()
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/ps2_runtime[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${runtime_file}")

# HLE sceDmaSend: after kicking a transfer it consumed DMAC causes before the
# async VIF1 worker finished, then treated the cleared CHCR as a missed cause.
# Wait for queued VIF1 work and consume its completion before the fallback.
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/Kernel/Stubs/Helpers/Support.h" support_header)
drakengard_replace_pinned(support_header
    "        std::vector<uint32_t> completedCauses = mem.consumeCompletedDmacCauses();\n        if (completedCauses.empty() && (mem.readIORegister(channelBase + 0x00u) & 0x100u) == 0u)"
    "        std::vector<uint32_t> completedCauses = mem.consumeCompletedDmacCauses();\n        if (completedCauses.empty())\n        {\n            mem.waitForVif1();\n            completedCauses = mem.consumeCompletedDmacCauses();\n        }\n        if (completedCauses.empty() && (mem.readIORegister(channelBase + 0x00u) & 0x100u) == 0u)"
    "HLE DMA send VIF1 worker wait")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/private_stubs/Helpers")
file(WRITE "${CMAKE_BINARY_DIR}/private_stubs/Helpers/Support.h" "${support_header}")
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/Kernel/Stubs/Common.h" common_header)
file(WRITE "${CMAKE_BINARY_DIR}/private_stubs/Common.h" "${common_header}")
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/Kernel/Stubs/DMA.cpp" dma_source)
file(WRITE "${CMAKE_BINARY_DIR}/private_stubs/DMA.cpp" "${dma_source}")
set_source_files_properties("${CMAKE_BINARY_DIR}/private_stubs/DMA.cpp" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/Kernel/Stubs;${CMAKE_BINARY_DIR}/private_stubs/Helpers")
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/Kernel/Stubs/DMA[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${CMAKE_BINARY_DIR}/private_stubs/DMA.cpp")
