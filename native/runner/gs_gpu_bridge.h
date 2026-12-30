#pragma once
#include "gs_gpu_context.h"
#include "gs_gpu.h"
#include "gs_upload_diagnostics.h"
#include <mutex>
#include <atomic>
#include <iostream>
#include <map>
#include <string_view>
#include "gs_cpu_phases.h"

namespace drakengard {
namespace gpu_detail {
bool isProgressiveSnapshot(const Command&);
bool queueProgressiveSnapshot(uint64_t,uint32_t,uint32_t,uint32_t,uint32_t);
}
// Devices without the skip overload (test mocks) publish everything, which is still correct.
template<class D, class P>
auto publishDevice(D* d, const P& pages, uint8_t* host, const P& skip, int)
    -> decltype(d->publish(pages, host, skip), void()) { d->publish(pages, host, skip); }
template<class D, class P>
void publishDevice(D* d, const P& pages, uint8_t* host, const P&, long) { d->publish(pages, host); }

// The snapshot backend also acquires a GS mutex. Its framebuffer is a copy,
// so it must neither flush nor rebind the guest's pending compute work.
struct GpuBridge {
    std::mutex queue;
    std::atomic<const void*> owner{};
    std::atomic<uint64_t> gpuPublishGeneration{};
    const void* profileOwner{}; // Diagnostic lifetime only, protected by queue.
    uint64_t submissions{}, barriers{}, uploadDeferred{}, uploadConflicts;
    uint64_t deferredColorBytes{}, deferredColorPublishes{};
    std::map<std::string_view, uint64_t> barrierReasons;
    gpu_detail::Footprint pendingUpload;
    const void* pendingUploadBackend{};
    GsUploadDiagnostics uploadDiagnostics;
    std::chrono::steady_clock::time_point uploadDiagStart{}, uploadDiagInterval{};
    bool uploadDiagStarted{};
    void reportUploads() {
        if (!uploadDiagnostics.counts.calls) return;
        const auto now = std::chrono::steady_clock::now();
        const auto ms = [](auto d) { return std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); };
        uploadDiagnostics.report(std::cerr, ms(now - uploadDiagStart), ms(now - uploadDiagInterval));
        uploadDiagInterval = now;
    }
    static bool uploadDiagnosticsEnabled() {
        static const bool enabled = [] {
            const char* value = std::getenv("DRAKENGARD_GS_UPLOAD_DIAGNOSTICS");
            return value && value[0] == '1';
        }();
        return enabled;
    }
    // Select the previous full-transfer check for controlled comparisons.
    static bool fullUploadBarrierEnabled() {
        static const bool enabled = [] {
            const char* value = std::getenv("DRAKENGARD_GS_FULL_UPLOAD_BARRIER");
            return value && value[0] == '1';
        }();
        return enabled;
    }
    // Observation only; beforeUpload and UploadScope own upload ordering.
    void observeUpload(const void* backend, uint32_t base, uint32_t bw, uint32_t psm,
                       uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                       bool hasDataAndVram, uint32_t bytes, uint32_t direction,
                       uint32_t copied, uint32_t total, uint32_t cursorX, uint32_t cursorY) {
        if (!uploadDiagnosticsEnabled()) return;
        std::lock_guard lock(queue);
        const auto now = std::chrono::steady_clock::now();
        if (!uploadDiagStarted) { uploadDiagStart = uploadDiagInterval = now; uploadDiagStarted = true; }
        const auto pixels = copied < total ? gsUploadPossiblePixels(psm, bytes, total - copied) : 0;
        const bool noop = !hasDataAndVram || direction != 0 || !width || !height || !pixels;
        gpu_detail::Footprint upload, reads, writes, cls;
        GsUploadDiagnostics::Access access;
        if (owner.load(std::memory_order_relaxed) == backend) {
            if (!gsUploadUnknownExtent(x, y, width, height))
                upload.rectangle(base, std::max(bw, 1u), psm, x, y, x + width - 1, y + height - 1);
            else upload.bits.set();
            for (const auto& c : gpu_detail::cmds) {
                if (gpu_detail::isProgressiveSnapshot(c)) continue;
                // Framebuffer accesses may include blending, masks and DATE.
                reads.rectangle(c[2], c[3], c[4], c[0], c[1], c[30], c[31]);
                writes.rectangle(c[2], c[3], c[4], c[0], c[1], c[30], c[31]);
                cls.bits.reset(); cls.rectangle(c[2], c[3], c[4], c[0], c[1], c[30], c[31]);
                access.framebufferRead |= cls.bits;
                access.framebufferWrite |= cls.bits;
                if (((c[8] >> 17) & 3u) >= 2u) {
                    reads.rectangle(c[6], c[3], c[7], c[0], c[1], c[30], c[31]);
                    cls.bits.reset(); cls.rectangle(c[6], c[3], c[7], c[0], c[1], c[30], c[31]);
                    access.depth |= cls.bits;
                }
                if (!c[11]) {
                    writes.rectangle(c[6], c[3], c[7], c[0], c[1], c[30], c[31]);
                    reads.rectangle(c[6], c[3], c[7], c[0], c[1], c[30], c[31]);
                    cls.bits.reset(); cls.rectangle(c[6], c[3], c[7], c[0], c[1], c[30], c[31]);
                    access.depth |= cls.bits;
                }
                if (c[26] & 1u) {
                    cls.bits.reset(); cls.texture(c);
                    reads.bits |= cls.bits;
                    access.textureRead |= cls.bits;
                }
            }
        }
        // RAW includes a possible CPU read/modify/write of packed storage.
        const bool packed = gsUploadReadModifyWrite(psm);
        gpu_detail::Footprint fragment;
        const bool known = !noop && (owner.load(std::memory_order_relaxed) != backend ||
            gsUploadFragment(fragment, base, std::max(bw, 1u), psm,
                x, y, width, height, cursorX, cursorY, copied, total, bytes));
        const std::bitset<512> empty;
        const auto& pending = owner.load(std::memory_order_relaxed) == backend
            ? gpu_detail::pendingFootprint.bits : empty;
        uploadDiagnostics.observe(noop, noop ? 0 : pixels, upload.bits, reads.bits, writes.bits,
                                  access, pending, packed, fragment.bits, known);
        if (now - uploadDiagInterval >= std::chrono::seconds(1)) reportUploads();
    }
    std::atomic<uint64_t> cpuDraws{};
    void cpuDraw() {
        const auto count = cpuDraws.fetch_add(1,std::memory_order_relaxed) + 1;
        if (useGpuRaster()) throw std::logic_error("Unexpected CPU raster submission in GPU mode");
        if (count == 1 || count % 16384 == 0)
            std::cerr << "[gs-raster] reference cpu_draws=" << count << std::endl;
    }

    struct UploadScope {
        GpuBridge& bridge;
        const void* backend;
        bool tracked;
        UploadScope(GpuBridge& owner, const void* value, bool hasUpload)
            : bridge(owner), backend(value), tracked(hasUpload) {}
        ~UploadScope() noexcept(false) { if (tracked) bridge.afterUpload(backend); }
    };

    void flushPending() { gpuFlush(); }
    bool queueProgressiveSnapshot(const void* backend,uint64_t frame,uint32_t sourceFbp,
                                  uint32_t sourceFbw,uint32_t width,uint32_t height) {
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed)!=backend) return false;
        return gpu_detail::queueProgressiveSnapshot(frame,sourceFbp,sourceFbw,width,height);
    }
    bool presentProgressiveSnapshot(const void* backend,uint64_t frame,uint32_t sourceFbp,
                                    uint32_t sourceFbw,uint32_t width,uint32_t height,
                                    uint32_t targetTexture,std::vector<uint8_t>* optionalPixels);
    void invalidateProgressiveSnapshots(const void* backend);
    uint64_t publishGeneration() const noexcept {
        return gpuPublishGeneration.load(std::memory_order_relaxed);
    }
    void publishPages(const std::bitset<512>& pages, const std::bitset<512>& skipPages = {}) {
        auto* device = gpu_detail::gpuDeviceIfCreated();
        if (!device || !gpu_detail::vram || (device->gpuNewer & pages).none()) return;
        const auto newer = device->gpuNewer & pages;
        if ((newer & ~skipPages).none()) {
            device->gpuNewer &= ~newer;
            device->gpuNewerColor &= ~newer;
            device->gpuNewerDepth &= ~newer;
            gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        runGpuTask([&]{ publishDevice(device, pages, gpu_detail::vram, skipPages, 0); });
        gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
    }
    void publishColorPages() {
        auto* device = gpu_detail::gpuDeviceIfCreated();
        if (!device || !gpu_detail::vram) return;
        const auto pages = device->gpuNewerColor;
        if ((device->gpuNewer & pages).none()) return;
        runGpuTask([&]{ device->publish(pages, gpu_detail::vram); });
        gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
    }
    void publishAllPages() {
        std::bitset<512> all;
        all.set();
        publishPages(all);
    }
    uint64_t deferColorPublication() {
        auto* device = gpu_detail::gpuDeviceIfCreated();
        if (!device || !gpu_detail::vram) return 0;
        const auto pages = device->gpuNewer & device->gpuNewerColor;
        const uint64_t bytes = pages.count() * 8192u;
        if (bytes) {
            deferredColorBytes += bytes;
            ++deferredColorPublishes;
        }
        return bytes;
    }
    // Flush/Sync wait for queued work; real host readers use full/page barriers.
    static bool deferrableColorBarrier(const char* reason) {
        const std::string_view name = reason ? reason : "";
        return name == "Flush" || name == "Sync";
    }
    bool clutSourceCacheClean(const void* backend, const std::bitset<512>& pages,
                              uint64_t expectedGeneration) {
        std::lock_guard lock(queue);
        if (gpu_detail::ownershipProfileEnabled()) return false;
        if (owner.load(std::memory_order_relaxed) == backend) {
            if ((gpu_detail::pendingWriteFootprint.bits & pages).any()) return false;
            auto* device = gpu_detail::gpuDeviceIfCreated();
            if (device && (device->gpuNewer & pages).any()) return false;
        }
        return publishGeneration() == expectedGeneration;
    }

    // Shutdown joins the FIFO first. Avoid dereferencing guest memory if a
    // worker failed or the runtime has already begun releasing its backing.
    void detach(const void* backend) noexcept {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled() && !uploadDiagnosticsEnabled()) return;
        std::lock_guard lock(queue);
        if (uploadDiagnosticsEnabled()) reportUploads();
        if (owner.load(std::memory_order_relaxed) == backend) {
            gpuDiscard();
            owner.store(nullptr,std::memory_order_release);
            gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
        }
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
            std::bitset<512> all; all.set();
            gpu_detail::ownershipProfile.cpuAccess(all,true);
            profileOwner=nullptr;
        }
    }
    // Full host publication: dispatch queued work, then copy every GPU-owned
    // page back to host VRAM. The backend keeps its persistent GPU mirror.
    void drain(const char* reason) {
        flushPending();
        publishAllPages();
        ++barriers;
        ++barrierReasons[reason];
        if (barriers == 1 || barriers % 256 == 0) {
            std::cerr << "[gs-raster] submitted=" << submissions << " barriers=" << barriers
                      << " cpu_draws=" << cpuDraws.load(std::memory_order_relaxed) << std::endl;
            std::cerr << "[gs-raster] barrier_reasons";
            for (const auto& [name, count] : barrierReasons) std::cerr << " " << name << "=" << count;
            std::cerr << std::endl;
        }
    }
    void drainColor(const char* reason) {
        flushPending();
        if (deferrableColorBarrier(reason)) deferColorPublication();
        else publishColorPages();
        ++barriers;
        ++barrierReasons[reason];
        if (barriers == 1 || barriers % 256 == 0) {
            std::cerr << "[gs-raster] submitted=" << submissions << " barriers=" << barriers
                      << " cpu_draws=" << cpuDraws.load(std::memory_order_relaxed)
                      << " deferred_color_bytes=" << deferredColorBytes
                      << " deferred_color_publishes=" << deferredColorPublishes << std::endl;
            std::cerr << "[gs-raster] barrier_reasons";
            for (const auto& [name, count] : barrierReasons) std::cerr << " " << name << "=" << count;
            std::cerr << std::endl;
        }
    }
    void barrier(const void* backend, const char* reason) {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        static const bool profile = [] {
            const char* value = std::getenv("DRAKENGARD_GS_BRIDGE_PROFILE");
            return value && value[0] == '1';
        }();
        if (!profile) {
            std::lock_guard lock(queue);
            if (owner.load(std::memory_order_relaxed) == backend) drain(reason);
            if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
                std::bitset<512> all; all.set();
                gpu_detail::ownershipProfile.cpuAccess(all,true);
            }
            return;
        }

        using Clock = std::chrono::steady_clock;
        static std::mutex profileMutex;
        static uint64_t profileCalls{}, lockNs{}, flushNs{}, publishNs{};
        std::unique_lock<std::mutex> lk(queue, std::defer_lock);
        const auto lockStart = Clock::now();
        lk.lock();
        const auto lockEnd = Clock::now();
        uint64_t flushElapsed = 0, publishElapsed = 0;
        const bool didBarrier = owner.load(std::memory_order_relaxed) == backend;
        if (didBarrier) {
            auto started = Clock::now();
            flushPending();
            auto finished = Clock::now();
            flushElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(finished - started).count());
            started = Clock::now();
            publishAllPages();
            finished = Clock::now();
            publishElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(finished - started).count());
            ++barriers;
            ++barrierReasons[reason];
            if (barriers == 1 || barriers % 256 == 0) {
                std::cerr << "[gs-raster] submitted=" << submissions << " barriers=" << barriers
                          << " cpu_draws=" << cpuDraws.load(std::memory_order_relaxed) << std::endl;
                std::cerr << "[gs-raster] barrier_reasons";
                for (const auto& [name, count] : barrierReasons) std::cerr << " " << name << "=" << count;
                std::cerr << std::endl;
            }
        }
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
            std::bitset<512> all; all.set();
            gpu_detail::ownershipProfile.cpuAccess(all,true);
        }
        lk.unlock();
        if (didBarrier) {
            const auto lockElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(lockEnd - lockStart).count());
            std::lock_guard<std::mutex> profileLock(profileMutex);
            lockNs += lockElapsed;
            flushNs += flushElapsed;
            publishNs += publishElapsed;
            if (++profileCalls == 60u) {
                std::cerr << "[gs-bridge-profile] calls=" << profileCalls
                          << " lock_ms=" << (lockNs / 1e6)
                          << " flush_ms=" << (flushNs / 1e6)
                          << " publish_ms=" << (publishNs / 1e6)
                          << " total_ms=" << ((lockNs + flushNs + publishNs) / 1e6) << '\n';
                profileCalls = lockNs = flushNs = publishNs = 0;
            }
        }
    }
    void barrierColor(const void* backend, const char* reason) {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        static const bool profile = [] {
            const char* value = std::getenv("DRAKENGARD_GS_BRIDGE_PROFILE");
            return value && value[0] == '1';
        }();
        if (!profile) {
            std::lock_guard lock(queue);
            if (owner.load(std::memory_order_relaxed) == backend) drainColor(reason);
            if (!deferrableColorBarrier(reason) &&
                gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
                std::bitset<512> all; all.set();
                gpu_detail::ownershipProfile.cpuAccess(all,true);
            }
            return;
        }

        using Clock = std::chrono::steady_clock;
        static std::mutex profileMutex;
        static uint64_t profileCalls{}, lockNs{}, flushNs{}, publishNs{};
        static uint64_t profileDeferredBytes{}, profileDeferredPublishes{};
        std::unique_lock<std::mutex> lk(queue, std::defer_lock);
        const auto lockStart = Clock::now();
        lk.lock();
        const auto lockEnd = Clock::now();
        uint64_t flushElapsed = 0, publishElapsed = 0, deferredBytes = 0;
        const bool didBarrier = owner.load(std::memory_order_relaxed) == backend;
        if (didBarrier) {
            auto started = Clock::now();
            flushPending();
            auto finished = Clock::now();
            flushElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(finished - started).count());
            started = Clock::now();
            if (deferrableColorBarrier(reason)) deferredBytes = deferColorPublication();
            else publishColorPages();
            finished = Clock::now();
            publishElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(finished - started).count());
            ++barriers;
            ++barrierReasons[reason];
            if (barriers == 1 || barriers % 256 == 0) {
                std::cerr << "[gs-raster] submitted=" << submissions << " barriers=" << barriers
                          << " cpu_draws=" << cpuDraws.load(std::memory_order_relaxed)
                          << " deferred_color_bytes=" << deferredColorBytes
                          << " deferred_color_publishes=" << deferredColorPublishes << std::endl;
                std::cerr << "[gs-raster] barrier_reasons";
                for (const auto& [name, count] : barrierReasons) std::cerr << " " << name << "=" << count;
                std::cerr << std::endl;
            }
        }
        if (!deferrableColorBarrier(reason) &&
            gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
            std::bitset<512> all; all.set();
            gpu_detail::ownershipProfile.cpuAccess(all,true);
        }
        lk.unlock();
        if (didBarrier) {
            const auto lockElapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(lockEnd - lockStart).count());
            std::lock_guard<std::mutex> profileLock(profileMutex);
            lockNs += lockElapsed;
            flushNs += flushElapsed;
            publishNs += publishElapsed;
            profileDeferredBytes += deferredBytes;
            if (deferredBytes) ++profileDeferredPublishes;
            if (++profileCalls == 60u) {
                std::cerr << "[gs-bridge-profile] calls=" << profileCalls
                          << " lock_ms=" << (lockNs / 1e6)
                          << " flush_ms=" << (flushNs / 1e6)
                          << " publish_ms=" << (publishNs / 1e6)
                          << " deferred_color_bytes=" << profileDeferredBytes
                          << " deferred_color_publishes=" << profileDeferredPublishes
                          << " total_ms=" << ((lockNs + flushNs + publishNs) / 1e6) << '\n';
                profileCalls = lockNs = flushNs = publishNs = 0;
                profileDeferredBytes = profileDeferredPublishes = 0;
            }
        }
    }
    // LoadClutUnlocked reads the palette from GS memory. Publish queued draws
    // only when they can have written any of its source pages.
    template<class Tex, class Clut>
    bool beforeClut(const void* backend, const Tex& tex, const Clut& clut,
                    std::bitset<512>* sourcePages = nullptr) {
        const bool activeOwner = owner.load(std::memory_order_acquire) == backend;
        const bool profileEnabled = gpu_detail::ownershipProfileEnabled();
        if (!activeOwner && !profileEnabled && !sourcePages) return false;
        const auto pages = clutSourcePages(tex.csm, tex.cbp, tex.cpsm,
                                           clut.cou, clut.cov, clut.cbw);
        if (sourcePages) *sourcePages = pages;
        if (!activeOwner && !profileEnabled) return false;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend &&
            (!gpu_detail::ownershipProfileEnabled() || profileOwner != backend)) return false;
        bool changed = false;
        if (owner.load(std::memory_order_relaxed) == backend &&
            (pages & gpu_detail::pendingWriteFootprint.bits).any()) {
            flushPending();
            changed = true;
        }
        const auto generationBeforePublish = publishGeneration();
        if (owner.load(std::memory_order_relaxed) == backend)
            publishPages(pages);
        changed = changed || publishGeneration() != generationBeforePublish;
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
            gpu_detail::ownershipProfile.cpuAccess(pages,false);
        return changed;
    }
    std::bitset<512> clutSourcePages(uint32_t csm, uint32_t cbp, uint32_t cpsm,
                                     uint32_t cou, uint32_t cov, uint32_t cbw) const {
        gpu_detail::Footprint source;
        if (csm == 0)
            source.rectangle(cbp, 1, cpsm, 0, 0, 15, 15);
        else {
            const uint32_t x = cou << 4;
            const uint32_t y = cov;
            // Cover all 256 entries, including the 16-entry indexed case.
            source.rectangle(cbp, std::max(cbw, 1u), cpsm,
                             x, y, x + 255u, y);
        }
        return source.bits;
    }
    // Host uploads can pass queued commands when they do not overlap pending writes.
    bool beforeUpload(const void* backend, uint32_t base, uint32_t bw, uint32_t psm,
                      uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                      bool hasDataAndVram, uint32_t bytes, uint32_t direction,
                      uint32_t copied, uint32_t total,
                      uint32_t cursorX, uint32_t cursorY) {
        const auto pixels = copied < total ? gsUploadPossiblePixels(psm, bytes, total - copied) : 0;
        if (!hasDataAndVram || direction != 0 || !width || !height || !pixels) return false;
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return false;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend &&
            (!gpu_detail::ownershipProfileEnabled() || profileOwner != backend)) return false;
        gpu_detail::Footprint upload;
        // The backend writes only complete pixels from this packet. If the
        // cursor is inconsistent, retain the full transfer footprint.
        const bool known = !fullUploadBarrierEnabled() && gsUploadFragment(upload, base, std::max(bw, 1u), psm,
            x, y, width, height, cursorX, cursorY, copied, total, bytes);
        if (!known) {
            if (!gsUploadUnknownExtent(x, y, width, height))
                upload.rectangle(base, std::max(bw, 1u), psm, x, y, x + width - 1, y + height - 1);
            else upload.bits.set();
        }
        if (owner.load(std::memory_order_relaxed) != backend) {
            if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
                gpu_detail::ownershipProfile.cpuAccess(upload.bits,false);
            return false;
        }
        pendingUpload=upload;
        pendingUploadBackend=backend;
        if ((upload.bits & gpu_detail::pendingWriteFootprint.bits).any()) {
            ++uploadConflicts;
            // Only overlapping GPU writes require dispatch and publication.
            flushPending();
        } else {
            ++uploadDeferred;
        }
        // A complete single packet overwrites these pages, so their GPU bytes need no readback.
        std::bitset<512> covered;
        if (known && copied == 0 && pixels >= total)
            covered = gsUploadFullPages(base, std::max(bw, 1u), psm, x, y, width, height);
        publishPages(upload.bits, covered);
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
            gpu_detail::ownershipProfile.cpuAccess(upload.bits,false);
        if ((uploadConflicts + uploadDeferred) % 4096 == 0)
            std::cerr << "[gs-raster] upload_deferred=" << uploadDeferred
                      << " upload_conflicts=" << uploadConflicts << std::endl;
        return true;
    }
    void queueCpuPages(const std::bitset<512>& pages) {
        if (!gpu_detail::vram || pages.none()) return;
        auto* device = gpu_detail::gpuDeviceIfCreated();
        if (!device) return; // First storage creation copies the current host backing.
        if (!device->storageReady) {
            runGpuTask([&]{ device->ensureStorage(gpu_detail::vram); });
            return;
        }
        device->queueUpload(pages,gpu_detail::vram);
        if (device->stagedUploadBytes > 24u * 1024u * 1024u ||
            gpu_detail::cmds.size() >= 2048)
            flushPending();
    }
    void afterUpload(const void* backend) {
        std::lock_guard lock(queue);
        if (pendingUploadBackend != backend) return;
        const auto pages=pendingUpload.bits;
        pendingUpload.bits.reset();
        pendingUploadBackend=nullptr;
        if (owner.load(std::memory_order_relaxed) != backend) return;
        queueCpuPages(pages);
    }
    void afterCpuWrite(const void* backend, uint32_t base, uint32_t bw, uint32_t psm,
                       uint32_t x, uint32_t y) {
        if (owner.load(std::memory_order_acquire) != backend) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend) return;
        gpu_detail::Footprint written;
        written.rectangle(base, std::max(bw, 1u), psm, x, y, x, y);
        queueCpuPages(written.bits);
    }
    void afterCpuLocalTransfer(const void* backend) {
        if (owner.load(std::memory_order_acquire) != backend) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend) return;
        std::bitset<512> all;
        all.set();
        queueCpuPages(all);
    }
    void backingChanged(const void* backend) {
        if (owner.load(std::memory_order_acquire) != backend) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend) return;
        flushPending();
        if (auto* device = gpu_detail::gpuDeviceIfCreated())
            device->invalidateStorage();
        gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
        pendingUpload.bits.reset();
        pendingUploadBackend=nullptr;
        gpu_detail::vram=nullptr;
    }
    template<class Lookup>
    void submit(const void* backend, const GSPrimitiveBatch& batch, uint8_t* vram,
                uint32_t size, const Lookup& lookup, const uint32_t* palette=nullptr) {
        std::lock_guard lock(queue);
        const drakengard::GsCpuPhaseScope cpuSubmit(drakengard::GsCpuPhase::BridgeSubmit);
        auto* pending = owner.load(std::memory_order_relaxed);
        if (pending && backend != pending) {
            drain("backend_switch");
            gpuDiscard();
            owner.store(nullptr, std::memory_order_release);
            gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
            pending = nullptr;
        }
        if (gpu_detail::ownershipProfileEnabled() && profileOwner != backend) {
            // A different backing cannot retain the previous mirror's pages.
            if (profileOwner) {
                std::bitset<512> all; all.set();
                gpu_detail::ownershipProfile.cpuAccess(all,true);
            }
            gpu_detail::ownershipProfile.hypotheticalDirty.reset();
            profileOwner=backend;
        }
        if (pending == nullptr) {
            if (auto* device = gpu_detail::gpuDeviceIfCreated())
                device->invalidateStorage();
        }
        if (gpu_detail::vram != vram) {
            flushPending();
            if (auto* device = gpu_detail::gpuDeviceIfCreated())
                device->invalidateStorage();
            gpu_detail::vram=vram;
            gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
        }
        auto* device=gpu_detail::gpuDeviceIfCreated();
        if (!device || !device->storageReady) {
            runGpuTask([&]{ gpu_detail::gpuDevice().ensureStorage(vram); });
        }
        gpuDraw(batch,vram,size,lookup,palette);
        ++submissions;
        if (pending != backend)
            gpuPublishGeneration.fetch_add(1, std::memory_order_relaxed);
        owner.store(backend,std::memory_order_release);
    }
};
inline GpuBridge gpuBridge;
}
