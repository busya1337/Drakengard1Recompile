#pragma once
#include "gs_gpu_context.h"
#include "gs_gpu.h"
#include <mutex>
#include <atomic>
#include <iostream>
#include <map>
#include <string_view>

namespace drakengard {
// The snapshot backend also acquires a GS mutex. Its framebuffer is a copy,
// so it must neither flush nor rebind the guest's pending compute work.
struct GpuBridge {
    std::mutex queue;
    std::atomic<const void*> owner{};
    const void* profileOwner{}; // Diagnostic lifetime only, protected by queue.
    uint64_t submissions{}, barriers{}, uploadDeferred{}, uploadConflicts;
    std::map<std::string_view, uint64_t> barrierReasons;
    std::atomic<uint64_t> cpuDraws{};
    void cpuDraw() {
        const auto count = cpuDraws.fetch_add(1,std::memory_order_relaxed) + 1;
        if (useGpuRaster()) throw std::logic_error("Unexpected CPU raster submission in GPU mode");
        if (count == 1 || count % 16384 == 0)
            std::cerr << "[gs-raster] reference cpu_draws=" << count << std::endl;
    }

    // Shutdown joins the FIFO first. Avoid dereferencing guest memory if a
    // worker failed or the runtime has already begun releasing its backing.
    void detach(const void* backend) noexcept {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) == backend) {
            gpuDiscard();
            owner.store(nullptr,std::memory_order_release);
        }
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
            std::bitset<512> all; all.set();
            gpu_detail::ownershipProfile.cpuAccess(all,true);
            profileOwner=nullptr;
        }
    }
    void drain(const char* reason) {
        gpuFlush();
        ++barriers;
        ++barrierReasons[reason];
        if (barriers == 1 || barriers % 256 == 0) {
            std::cerr << "[gs-raster] submitted=" << submissions << " barriers=" << barriers
                      << " cpu_draws=" << cpuDraws.load(std::memory_order_relaxed) << std::endl;
            std::cerr << "[gs-raster] barrier_reasons";
            for (const auto& [name, count] : barrierReasons) std::cerr << " " << name << "=" << count;
            std::cerr << std::endl;
        }
        owner.store(nullptr,std::memory_order_release);
    }
    void barrier(const void* backend, const char* reason) {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) == backend) drain(reason);
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend) {
            std::bitset<512> all; all.set();
            gpu_detail::ownershipProfile.cpuAccess(all,true);
        }
    }
    // LoadClutUnlocked reads the palette from GS memory. Publish queued draws
    // only when they can have written any of its source pages.
    template<class Tex, class Clut>
    void beforeClut(const void* backend, const Tex& tex, const Clut& clut) {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend &&
            (!gpu_detail::ownershipProfileEnabled() || profileOwner != backend)) return;
        gpu_detail::Footprint source;
        if (tex.csm == 0)
            source.rectangle(tex.cbp, 1, tex.cpsm, 0, 0, 15, 15);
        else {
            const uint32_t x = uint32_t(clut.cou) << 4;
            const uint32_t y = uint32_t(clut.cov);
            // Cover all 256 entries, including the 16-entry indexed case.
            source.rectangle(tex.cbp, std::max(uint32_t(clut.cbw), 1u), tex.cpsm,
                             x, y, x + 255u, y);
        }
        if (owner.load(std::memory_order_relaxed) == backend &&
            (source.bits & gpu_detail::pendingFootprint.bits).any())
            drain("LoadClutImmediate");
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
            gpu_detail::ownershipProfile.cpuAccess(source.bits,false);
    }
    // Host uploads can pass queued commands only when their physical pages
    // are disjoint from every queued GPU read and write.
    void beforeUpload(const void* backend, uint32_t base, uint32_t bw, uint32_t psm,
                      uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
        if (owner.load(std::memory_order_acquire) != backend &&
            !gpu_detail::ownershipProfileEnabled()) return;
        std::lock_guard lock(queue);
        if (owner.load(std::memory_order_relaxed) != backend &&
            (!gpu_detail::ownershipProfileEnabled() || profileOwner != backend)) return;
        gpu_detail::Footprint upload;
        if (width && height && x <= UINT32_MAX - (width - 1) && y <= UINT32_MAX - (height - 1))
            upload.rectangle(base, std::max(bw, 1u), psm, x, y, x + width - 1, y + height - 1);
        else upload.bits.set();
        if (owner.load(std::memory_order_relaxed) != backend) {
            if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
                gpu_detail::ownershipProfile.cpuAccess(upload.bits,false);
            return;
        }
        if ((upload.bits & gpu_detail::pendingFootprint.bits).any()) {
            ++uploadConflicts;
            drain("UploadImageImmediate");
        } else {
            ++uploadDeferred;
        }
        if (gpu_detail::ownershipProfileEnabled() && profileOwner == backend)
            gpu_detail::ownershipProfile.cpuAccess(upload.bits,false);
        if ((uploadConflicts + uploadDeferred) % 4096 == 0)
            std::cerr << "[gs-raster] upload_deferred=" << uploadDeferred
                      << " upload_conflicts=" << uploadConflicts << std::endl;
    }
    template<class Lookup>
    void submit(const void* backend, const GSPrimitiveBatch& batch, uint8_t* vram,
                uint32_t size, const Lookup& lookup) {
        std::lock_guard lock(queue);
        const auto* pending = owner.load(std::memory_order_relaxed);
        if (pending && backend != pending) drain("backend_switch");
        if (gpu_detail::ownershipProfileEnabled() && profileOwner != backend) {
            // A different backing cannot retain the previous mirror's pages.
            if (profileOwner) {
                std::bitset<512> all; all.set();
                gpu_detail::ownershipProfile.cpuAccess(all,true);
            }
            gpu_detail::ownershipProfile.hypotheticalDirty.reset();
            profileOwner=backend;
        }
        gpuDraw(batch,vram,size,lookup);
        ++submissions;
        owner.store(backend,std::memory_order_release);
    }
};
inline GpuBridge gpuBridge;
}
