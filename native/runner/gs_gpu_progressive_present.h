#pragma once

// Include after gs_gpu_bridge.h in the production GPU overlay.
namespace drakengard {
inline bool GpuBridge::presentProgressiveSnapshot(
    const void* backend,uint64_t frame,uint32_t sourceFbp,uint32_t sourceFbw,
    uint32_t width,uint32_t height,uint32_t targetTexture,
    std::vector<uint8_t>* optionalPixels) {
    std::lock_guard lock(queue);
    if (owner.load(std::memory_order_relaxed)!=backend || sourceFbp>=512u ||
        !sourceFbw || !width || !height || width>640u || height>512u || !targetTexture)
        return false;
    flushPending();
    auto* device=gpu_detail::gpuDeviceIfCreated();
    if (!device) return false;
    return device->waitProgressiveSnapshot(
        frame,sourceFbp,sourceFbw,width,height,targetTexture,optionalPixels);
}
inline void GpuBridge::invalidateProgressiveSnapshots(const void* backend) {
    std::lock_guard lock(queue);
    if (owner.load(std::memory_order_relaxed)!=backend) return;
    if (auto* device=gpu_detail::gpuDeviceIfCreated())
        device->invalidateProgressiveSnapshots();
}
}
