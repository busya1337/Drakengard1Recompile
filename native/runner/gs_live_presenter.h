#pragma once

#include "gs_gpu_context.h"
#include "gs_opengl_triangles.h"
#include "gs_scanout.h"
#include "gs_present_rate.h"
#include "gs_field_diagnostic.h"
#include "gs_vblank_capture.h"
#include "capture/gs_rejected_replay.h"
#include "host_frame_presenter.h"
#include "native_phase_time.h"
#include "sampling_profiler.h"
#include "perf_overlay.h"
#include "vu_decode_profile.h"
#include "vu_hot_profile.h"
#include "vif1_phase_time.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string_view>

namespace drakengard {
namespace config { bool readActiveLiveScale(int* scale); }

struct GsPresentationSource {
    bool liveDrawn{}, hostTextureValid{};
    float width{}, height{};
    uint64_t liveTick{}, hostUploadRequest{}, hostUploadSource{};
    bool hostUploadValid{}, hostUploadProgressive{};
};

// Replay scaling is limited to the explicit CPU reference mode
// because the primary compute backend already rasterizes the guest draws.
class GsLivePresenter {
public:
    GsLivePresenter() {
        if (useGpuRaster()) return;
        const auto* requested = std::getenv("DRAKENGARD_INTERNAL_SCALE");
        if (!requested || !*requested || std::string_view(requested) == "1") return;
        const std::string_view value(requested);
        if (value.size() != 1 || value.front() < '2' || value.front() > '4') {
            std::cerr << "[gs-live] expected DRAKENGARD_INTERNAL_SCALE=1..4\n";
            return;
        }
        if (std::getenv("DRAKENGARD_GS_REPLAY_TICK")) {
            std::cerr << "[gs-live] replay export already owns GS capture\n";
            return;
        }
        scale = value.front() - '0';
    }

    GsLivePresenter(const GsLivePresenter&) = delete;
    GsLivePresenter& operator=(const GsLivePresenter&) = delete;
    ~GsLivePresenter() { release(); }

    void beforeLatch() {
        activeRows = 0;
        hostUploadValid = false;
        if (!useGpuRaster() && !std::getenv("DRAKENGARD_GS_REPLAY_TICK") && ++checkTick % 5 == 0) {
            int newScale = 0;
            if (config::readActiveLiveScale(&newScale)) {
                const int effectiveScale = (newScale == 1) ? 0 : newScale;
                if (effectiveScale != scale) {
                    std::cerr << "[gs-live] dynamic scale changed from " << scale << "x to " << newScale << "x\n";
                    release();
                    scale = effectiveScale;
                }
            }
        }
        if (!scale || recording) return;
        cpuFifoAtArm = GsCpuDrawFifo::globalStats();
        if (GsCpuDrawFifo::tinyRequested()) tinyAtArm = GsCpuDrawFifo::tinyCounts();
        recording = gsFrameReplayCapture.armVBlank(64u * 1024 * 1024,scale);
        if (recording) {
            if (scale == 3 && Vif1WorkCapture::requested()) vif1Session = vif1WorkCapture.begin();
            measureNativePhases.store(true, std::memory_order_relaxed);
            std::cerr << "[gs-live] armed internal scale " << scale << "x\n";
        }
    }

    void afterLatch() {
        profiling::openSampleGateOnPresentationLatch();
        if (!scale) {
            if (std::getenv("DRAKENGARD_PROFILE") || std::getenv("DRAKENGARD_PROFILE_SAMPLES"))
                measureNativePhases.store(true, std::memory_order_relaxed);
            // UploadFrame calls this only when it has latched a fresh VBlank.
            const auto now = std::chrono::steady_clock::now();
            if (latches == 0) {
                latchStart = now;
                if (vuDecodeProfiling()) lastVuDecode = vuDecodeSnapshot();
                if (vuHotProfiling()) lastVuHot = vuHotSnapshot();
                if (vuOpcodeProfiling()) lastVuOpcodes = vuOpcodeSnapshot();
            }
            if (++latches == 61) {
                const double elapsed = std::chrono::duration<double>(now - latchStart).count();
                if (elapsed > 0) {
                    const auto hz = std::to_string(60.0 / elapsed);
                    std::cerr << "[pal-latch] rate=" << hz << std::endl;
                    if (vuDecodeProfiling()) {
                        const auto current = vuDecodeSnapshot();
                        std::cerr << "[vu-decode-profile] rebuilds=" << current.rebuilds-lastVuDecode.rebuilds
                                  << " pairs=" << current.pairs-lastVuDecode.pairs
                                  << " changed=" << current.changed-lastVuDecode.changed
                                  << " cold=" << current.cold-lastVuDecode.cold
                                  << " blocks=" << current.blocks-lastVuDecode.blocks
                                  << " block_pairs=" << current.blockPairs-lastVuDecode.blockPairs
                                  << " wall_ms=" << (current.nanoseconds-lastVuDecode.nanoseconds)*1e-6 << std::endl;
                        lastVuDecode = current;
                    }
                    if (vuHotProfiling()) {
                        const auto current = vuHotSnapshot();
                        std::cerr << "[vu-hot-profile] period=" << vuHotPeriod;
                        for (unsigned i = 0; i < vuHotCount; ++i)
                            std::cerr << ' ' << vuHotNames[i] << "_samples=" << current.samples[i]-lastVuHot.samples[i]
                                      << ' ' << vuHotNames[i] << "_sample_ms=" << (current.nanoseconds[i]-lastVuHot.nanoseconds[i])*1e-6;
                        std::cerr << std::endl;
                        lastVuHot = current;
                    }
                    if (vuOpcodeProfiling()) {
                        const auto current = vuOpcodeSnapshot();
                        for (unsigned phase = 0; phase < 2; ++phase) {
                            std::array<unsigned, vuOpcodeCount> order{};
                            for (unsigned op = 0; op < order.size(); ++op) order[op] = op;
                            const auto elapsed = [&](unsigned op) {
                                return current.nanoseconds[phase][op] - lastVuOpcodes.nanoseconds[phase][op];
                            };
                            std::partial_sort(order.begin(), order.begin() + 8, order.end(),
                                [&](unsigned a, unsigned b) { return elapsed(a) > elapsed(b); });
                            std::cerr << "[vu-opcode-profile] phase=" << (phase == 0 ? "upper" : "lower");
                            for (unsigned index = 0; index < 8 && elapsed(order[index]); ++index) {
                                const auto op = order[index];
                                std::cerr << " op=" << op << ",samples=" << current.samples[phase][op] - lastVuOpcodes.samples[phase][op]
                                          << ",sample_ms=" << elapsed(op) * 1e-6;
                            }
                            std::cerr << std::endl;
                        }
                        lastVuOpcodes = current;
                    }
                    if (measureNativePhases.load(std::memory_order_relaxed)) {
                        const NativePhaseSnapshot current{};
                        std::cerr << "[pal-profile] seconds=" << elapsed
                                  << " iop=" << (current.iop - lastPhases.iop) / 1e9
                                  << " vif1=" << (current.vif1 - lastPhases.vif1) / 1e9
                                  << " vu1=" << (current.vu1 - lastPhases.vu1) / 1e9
                                  << " xgkick=" << (current.xgkick - lastPhases.xgkick) / 1e9
                                  << " latch=" << (current.latch - lastPhases.latch) / 1e9 << std::endl;
                        lastPhases = current;
                        const auto latchPhases = gsLatchSnapshot();
                        std::cerr << "[pal-gs-profile]";
                        for (unsigned i=0;i<latchPhases.size();++i)
                            std::cerr << " " << gsLatchPhaseNames[i] << "=" << (latchPhases[i]-lastLatchPhases[i])/1e9;
                        const GsGifWaitSnapshot gifWait{};
                        std::cerr << " gif_submission_lock_wait_exclusive_ms="
                                  << (gifWait.submissionLockWaitNanoseconds - lastGifWait.submissionLockWaitNanoseconds) / 1e6
                                  << " gif_submission_lock_contentions="
                                  << gifWait.submissionLockWaitCount - lastGifWait.submissionLockWaitCount
                                  << " gif_drain_wait_exclusive_ms="
                                  << (gifWait.drainWaitNanoseconds - lastGifWait.drainWaitNanoseconds) / 1e6
                                  << " gif_drain_waits="
                                  << gifWait.drainWaitCount - lastGifWait.drainWaitCount;
                        std::cerr << std::endl;
                        lastLatchPhases = latchPhases;
                        lastGifWait = gifWait;
                    }
                }
                latches = 1;
                latchStart = now;
            }
        } else latches = 0;
        if (!recording) return;
        auto frame = gsFrameReplayCapture.take();
        if (!frame) return;
        if (frame->status != GsReplayFrame::Status::Complete) return;
        const auto start = std::chrono::steady_clock::now();
        try {
            const auto& scanout = frame->scanout;
            if (scanout.kind != GsReplayScanout::Kind::Direct ||
                !scanout.width || scanout.width > 640 || !scanout.readHeight || scanout.readHeight > 512)
                throw std::invalid_argument("Unsupported GS scanout");
            const auto width = int(scanout.width) * scale;
            const auto height = int(scanout.readHeight) * scale;
            // readHeight is the actual row count; displayHeight/rowStep floors odd interlaced heights.
            const auto rows = int(scanout.readHeight) * scale;
            if (rows <= 0 || rows > height)
                throw std::invalid_argument("Invalid active GS scanout rows");
            if (!renderer) renderer = std::make_unique<GsOpenGlTriangles>();
            if (target.texture.width != width || target.texture.height != height) {
                if (target.id) UnloadRenderTexture(target);
                target = LoadRenderTexture(width, height);
                if (!target.id) {
                    target = {};
                    throw std::runtime_error("Could not allocate GS live output");
                }
                SetTextureFilter(target.texture, TEXTURE_FILTER_BILINEAR);
            }
            frameWideZ16Sprites = renderer->renderFrame(target, scale, *frame, false);
            tick = frame->endTick;
            drawCount = frame->draws.size();
            submitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            cpuDrawMs = std::chrono::duration<double, std::milli>(frame->cpuDrawTime).count();
            currentOverlap = frame->drawOverlap;
            captureMs = std::chrono::duration<double, std::milli>(frame->captureTime).count();
            if (++dumpTick % 5 == 0) {
                std::filesystem::path dumpPath;
                if (std::filesystem::exists("gs-live-dump.txt")) dumpPath = "gs-live-dump.txt";
                else if (std::filesystem::exists("../../gs-live-dump.txt")) dumpPath = "../../gs-live-dump.txt";
                if (!dumpPath.empty()) {
                    std::error_code ec;
                    std::filesystem::remove(dumpPath, ec);
                    std::filesystem::create_directories("work", ec);
                    std::filesystem::create_directories("../../work", ec);
                    Image img = LoadImageFromTexture(target.texture);
                    if (img.data) {
                        ImageFlipVertical(&img);
                        ExportImage(img, "work/chapter1-live-3x.png");
                        ExportImage(img, "../../work/chapter1-live-3x.png");
                        UnloadImage(img);
                        std::cerr << "[gs-live] dumped frame tick=" << frame->endTick << " to work/chapter1-live-3x.png\n";
                    }
                }
            }
            activeRows = rows;
        } catch (const std::exception& error) {
            if (const auto* depth = dynamic_cast<const GsReplayDepthSurfaceError*>(&error); depth && !reportedDepth) {
                reportedDepth = true;
                const auto& z = depth->requested;
                const auto test = unsigned((depth->test >> 17) & 3u);
                const bool hasTest = depth->test & (1u << 16);
                const auto& rect = depth->raster;
                std::cerr << "[gs-live-depth] tick=" << frame->endTick << " draw=" << depth->draw
                          << " fbp=" << depth->fbp << " prim=" << depth->primitive << " test=" << depth->test
                          << " zbp=" << z.zbp << " psm=" << unsigned(z.psm) << " zmask=" << z.zmask
                          << " compare=" << (hasTest && test >= 2)
                          << " writeEnabled=" << (hasTest && test != 0 && !z.zmask)
                          << " alphaNever=" << ((depth->test & 15u) == 1u) << " alphaFail=" << ((depth->test >> 12) & 3u)
                          << " unsupportedFormat=" << (z.psm != GS_PSM_Z16 && z.psm != GS_PSM_Z16S)
                          << " changedBase=" << (depth->prior && depth->prior->zbp != z.zbp)
                          << " changedFormat=" << (depth->prior && depth->prior->psm != z.psm)
                          << " priorZbp=" << (depth->prior ? int(depth->prior->zbp) : -1)
                          << " priorPsm=" << (depth->prior ? int(depth->prior->psm) : -1)
                          << " bounds=" << rect.left << ',' << rect.top << ',' << rect.right << ',' << rect.bottom << '\n';
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_TRUE);
            retainRejectedGsReplay(*frame, error.what());
            if (error.what() != lastError) {
                lastError = error.what();
                std::cerr << "[gs-live] CPU fallback at tick " << frame->endTick << ": " << lastError << '\n';
            }
            ++renderRejected;
        }
    }

    bool draw(float width, float height) {
        if (!activeRows || width <= 0 || height <= 0) return false;
        const auto destination = fitGamePicture(width, height);
        const Rectangle source{0, float(target.texture.height - activeRows), float(target.texture.width), -float(activeRows)};
        // The GS alpha byte is internal state. The selected scanout is opaque.
        const bool blend = glIsEnabled(GL_BLEND);
        rlDrawRenderBatchActive();
        rlDisableColorBlend();
        DrawTexturePro(target.texture, source, destination, {}, 0, WHITE);
        rlDrawRenderBatchActive();
        if (blend) rlEnableColorBlend();
        if (tick != lastPresentedTick) {
            lastPresentedTick = tick;
            lastPresented = std::chrono::steady_clock::now();
            lastPhases = NativePhaseSnapshot{};
            if (vif1Session) lastVif1 = vif1WorkCapture.snapshot(vif1Session);
            if (presented == 0) {
                firstPresented = lastPresented;
                firstPhases = lastPhases;
                if (vif1Session) firstVif1 = lastVif1;
            }
            ++presented;
            presentedWideZ16Sprites += frameWideZ16Sprites;
            presentedDrawCommands += drawCount;
            totalOverlap.addCompletedFrame(currentOverlap);
            totalSubmitMs += submitMs;
            totalCpuDrawMs += cpuDrawMs;
            totalCaptureMs += captureMs;
            if (presented == 1 || presented == 10 || presented == 30 || presented % 60 == 0) {
                const auto snapStats = gsSnapshotCache.stats();
                const auto capture = gsFrameReplayCapture.vblankStats();
                std::cerr << "[gs-live] presented tick=" << tick << " raster=" << target.texture.width
                          << 'x' << target.texture.height << " activeRows=" << activeRows
                          << " commands=" << drawCount << " submitMs=" << submitMs
                          << " cpuDrawMs=" << cpuDrawMs << " captureMs=" << captureMs
                          << " meanSubmitMs=" << (totalSubmitMs / double(presented))
                          << " frames=" << presented << " rejected=" << renderRejected + capture.rejectionCount()
                          << " superseded=" << capture.superseded
                          << " snapHits=" << snapStats.hits << " snapMisses=" << snapStats.misses << '\n';
            }
        }
        return true;
    }

    void drawFpsOverlay() const {
        if (liveFpsOverlayHidden().load(std::memory_order_relaxed)) return;
        perfOverlayDraw();
    }

    void hostUploaded() {
        hostUploadValid = true;
        hostUploadRequest = gsLatchedHostTick;
        hostUploadProgressive = latchedHostProgressive;
        hostUploadSource = hostUploadProgressive ? gsFieldSourceFrame : gsLatchedHostTick;
    }

    GsPresentationSource presentationSource(bool liveDrawn, bool hostTextureValid, float width, float height) const {
        return {liveDrawn,hostTextureValid,width,height,tick,hostUploadRequest,hostUploadSource,
                hostUploadValid,hostUploadProgressive};
    }

    void windowPresented(const GsPresentationSource& source, uint64_t presentedAtNs, const PerfFrameTiming& timing) {
        std::optional<GsPresentRate::Observation> presented;
        if (source.width > 0 && source.height > 0) {
            if (source.liveDrawn) presented = GsPresentRate::Observation{GsPresentRate::Mode::Live, source.liveTick, source.liveTick};
            else if (source.hostUploadValid && source.hostTextureValid) {
                const auto mode = source.hostUploadProgressive ? GsPresentRate::Mode::HostProgressive : GsPresentRate::Mode::HostTick;
                presented = GsPresentRate::Observation{mode, source.hostUploadRequest, source.hostUploadSource};
            }
        }
        std::optional<uint64_t> tickToCount;
        if (presented) tickToCount = presented->source;
        perfOverlayObservePresented(tickToCount,presentedAtNs,timing);
        const auto report = presentRate.observe(GsPresentRate::Clock::time_point(std::chrono::nanoseconds(presentedAtNs)), presented);
        if (!report) return;
        const auto fps = std::to_string(static_cast<unsigned>(report->sourceFps + 0.5));
        liveFpsValue().store(static_cast<int>(report->sourceFps + 0.5), std::memory_order_relaxed);
        displayedFps = "FPS: " + fps + "  p95: " +
            (report->frameMsP95 ? std::to_string(static_cast<unsigned>(*report->frameMsP95 + 0.5)) + "ms" : "--");
        if (IsWindowReady()) SetWindowTitle(("Drakengard PAL RU | " + fps + " FPS").c_str());
        char p50[32], p95[32], max[32];
        const auto formatMs = [](char* buffer, std::size_t size, std::optional<double> value) {
            if (value) std::snprintf(buffer, size, "%g", *value);
            else std::snprintf(buffer, size, "--");
        };
        formatMs(p50, sizeof(p50), report->frameMsP50);
        formatMs(p95, sizeof(p95), report->frameMsP95);
        formatMs(max, sizeof(max), report->frameMsMax);
        std::fprintf(stderr, "[pal-present] gs_fps=%g source_fps=%g repeated_sources=%llu"
                     " frame_ms_p50=%s frame_ms_p95=%s frame_ms_max=%s\n",
                     report->requestFps, report->sourceFps,
                     static_cast<unsigned long long>(report->repeatedSources), p50, p95, max);
    }

    void release() {
        perfOverlayReset();
        liveFpsValue().store(-1, std::memory_order_relaxed);
        GsVBlankStats capture;
        if (recording) {
            if (vif1Session) vif1WorkCapture.end(vif1Session);
            measureNativePhases.store(false, std::memory_order_relaxed);
            gsFrameReplayCapture.stop();
            if (GsCpuDrawFifo::requested()) {
                const auto fifo=GsCpuDrawFifo::globalStats();
                std::cerr<<"[gs-cpu-worker] submitted="<<fifo.submitted-cpuFifoAtArm.submitted
                         <<" completed="<<fifo.completed-cpuFifoAtArm.completed
                         <<" waits="<<fifo.drains-cpuFifoAtArm.drains
                         <<" capacityWaits="<<fifo.capacityWaits-cpuFifoAtArm.capacityWaits
                         <<" sessionHighWater="<<fifo.highWater<<'\n';
                if (scale == 3 && GsCpuDrawFifo::tinyRequested()) {
                    const auto counts = GsCpuDrawFifo::tinyCounts();
                    std::cerr << "[gs-cpu-tiny] begins=" << counts[0] - tinyAtArm[0]
                              << " uploads=" << counts[1] - tinyAtArm[1] << '\n';
                }
            }
            capture = gsFrameReplayCapture.vblankStats();
        }
        if (presented > 0) {
            const auto snapStats = gsSnapshotCache.stats();
            const auto wallSeconds = std::chrono::duration<double>(lastPresented - firstPresented).count();
            std::cerr << "[gs-live] summary frames=" << presented << " rejected=" << renderRejected + capture.rejectionCount()
                      << " meanSubmitMs=" << (totalSubmitMs / double(presented))
                      << " meanCpuDrawMs=" << (totalCpuDrawMs / double(presented))
                      << " meanCaptureMs=" << (totalCaptureMs / double(presented))
                      << " presentedDrawCommands=" << presentedDrawCommands
                      << " iopAdvanceWallMs=" << (lastPhases.iop - firstPhases.iop) / 1e6
                      << " vif1WallMs=" << (lastPhases.vif1 - firstPhases.vif1) / 1e6
                      << " vu1WallMs=" << (lastPhases.vu1 - firstPhases.vu1) / 1e6
                      << " xgkickSubmitWallMs=" << (lastPhases.xgkick - firstPhases.xgkick) / 1e6
                      << " latchWallMs=" << (lastPhases.latch - firstPhases.latch) / 1e6
                      << " presentedSpanSeconds=" << wallSeconds
                      << " snapHits=" << snapStats.hits << " snapMisses=" << snapStats.misses
                      << " snapBypass=" << snapStats.uncachedBypass
                      << " superseded=" << capture.superseded << " renderRejected=" << renderRejected
                      << " wideZ16Sprites=" << presentedWideZ16Sprites << '\n';
            const auto milliseconds = [](auto time) { return std::chrono::duration<double, std::milli>(time).count(); };
            std::cerr << "[gs-draw-overlap] commands=" << totalOverlap.commands
                      << " overlapMs=" << milliseconds(totalOverlap.overlapped)
                      << " waitMs=" << milliseconds(totalOverlap.waited)
                      << " longestSpan=" << totalOverlap.longestSpan;
            for (const auto count : totalOverlap.fences) std::cerr << ' ' << count;
            std::cerr << " (fences: VBlank FINISH SIGNAL LABEL readback)\n";
            if (vif1Session) writeVif1Work(std::cerr, firstVif1, lastVif1);
        } else if (recording) {
            std::cerr << "[gs-live] summary frames=0 rejected=" << renderRejected + capture.rejectionCount()
                      << " renderRejected=" << renderRejected << " superseded=" << capture.superseded << '\n';
        }
        for (std::size_t status = 1; status < capture.rejected.size(); ++status) {
            if (!capture.rejected[status]) continue;
            const auto [first, last] = capture.firstRejectedTicks[status];
            std::cerr << "[gs-live] capture dropped, status=" << status << " count=" << capture.rejected[status]
                      << " firstStart=" << first << " firstEnd=" << last << '\n';
        }
        if (capture.packedIntervals)
            std::cerr << "[gs-live-storage] completed=" << capture.packedIntervals << " indexedAssets=" << capture.compactImages
                      << " bytesSaved=" << capture.compactSavings << " expandedAboveBudget=" << capture.expandedAboveBudget
                      << " firstStart=" << capture.firstExpandedTick << " storedBytes=" << capture.firstStoredBytes
                      << " expandedBytes=" << capture.firstExpandedBytes << '\n';
        constexpr std::array budgetSources{"draw", "texture", "upload"};
        if (capture.clippedDraws)
            std::cerr << "[gs-live-clip] draws=" << capture.clippedDraws
                      << " textured=" << capture.clippedTexturedDraws << '\n';
        for (std::size_t i = 0; i < budgetSources.size(); ++i) {
            const auto& first = capture.firstBudgetFailures[i];
            if (!first) continue;
            std::cerr << "[gs-live-budget] source=" << budgetSources[i] << " count=" << capture.budgetFailures[i]
                      << " firstStart=" << first->tick << " required=" << first->required << " remaining=" << first->remaining
                      << " draws=" << first->draws << " textures=" << first->textures << " uploads=" << first->uploads
                      << " drawBytes=" << first->drawBytes << " textureBytes=" << first->textureBytes
                      << " uploadBytes=" << first->uploadBytes
                      << " requestPsm=" << first->requestedPsm << " requestTbp=" << first->requestedTbp
                      << " requestWidth=" << first->requestedWidth << " requestHeight=" << first->requestedHeight
                      << " ct32Bytes=" << first->bytesByPsm[0] << " t8Bytes=" << first->bytesByPsm[1]
                      << " t4Bytes=" << first->bytesByPsm[2] << " otherBytes=" << first->bytesByPsm[3]
                      << " compactBytes=" << first->compactBytes << " uniqueTextureCapacity=" << first->uniqueTextureCapacity << '\n';
        }
        reportedDepth = false;
        recording = false;
        vif1Session = 0;
        activeRows = 0;
        presented = 0;
        presentedDrawCommands = 0;
        presentedWideZ16Sprites = 0;
        totalOverlap = {};
        renderRejected = 0;
        totalSubmitMs = 0;
        totalCpuDrawMs = 0;
        totalCaptureMs = 0;
        displayedFps = "FPS: --";
        presentRate = {};
        if (IsWindowReady()) SetWindowTitle("Drakengard PAL RU | experimental");
        lastPresentedTick = 0;
        lastError.clear();
        tick = 0;
        renderer.reset();
        if (target.id) UnloadRenderTexture(target);
        target = {};
    }

private:
    GsCpuDrawFifo::Stats cpuFifoAtArm{};
    std::array<uint64_t,2> tinyAtArm{};
    std::unique_ptr<GsOpenGlTriangles> renderer;
    RenderTexture2D target{};
    std::string lastError;
    int scale{}, activeRows{};
    bool recording{};
    GsPresentRate presentRate{};
    std::string displayedFps{"FPS: --"};
    bool hostUploadValid{};
    unsigned latches{};
    std::chrono::steady_clock::time_point latchStart{};
    bool reportedDepth{};
    uint64_t tick{}, lastPresentedTick{}, presented{}, renderRejected{}, checkTick{}, dumpTick{};
    uint64_t hostUploadRequest{}, hostUploadSource{};
    bool hostUploadProgressive{};
    std::size_t drawCount{};
    uint64_t presentedDrawCommands{};
    std::size_t frameWideZ16Sprites{};
    uint64_t presentedWideZ16Sprites{};
    GsDrawOverlap currentOverlap, totalOverlap;
    std::chrono::steady_clock::time_point firstPresented{}, lastPresented{};
    NativePhaseSnapshot firstPhases{}, lastPhases{};
    decltype(gsLatchSnapshot()) lastLatchPhases{};
    GsGifWaitSnapshot lastGifWait{};
    VuDecodeStats lastVuDecode{};
    VuHotStats lastVuHot{};
    VuOpcodeStats lastVuOpcodes{};
    uint64_t vif1Session{};
    Vif1WorkTotals firstVif1{}, lastVif1{};
    double submitMs{}, cpuDrawMs{}, captureMs{};
    double totalSubmitMs{}, totalCpuDrawMs{}, totalCaptureMs{};
};

}
