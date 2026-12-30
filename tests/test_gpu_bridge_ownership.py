"""Exercise production GPU bridge ownership rules against mock GL stubs."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUNNER = ROOT / "native" / "runner"


def production_queue_upload():
    source = (RUNNER / "gs_gpu.h").read_text(encoding="utf-8")
    start = source.index("    void queueUpload(")
    end = source.index("    void publish(", start)
    return source[start:end].rstrip()


def production_texture_footprint():
    source = (RUNNER / "gs_gpu.h").read_text(encoding="utf-8")
    start = source.index("void texture(const Command& c)")
    end = source.index("void command(const Command& c", start)
    return source[start:end].rstrip()


def compiler():
    configured = os.environ.get("DRAKENGARD_TEST_CXX")
    candidates = [configured] if configured else [shutil.which(n) for n in ("clang++", "g++", "c++")]
    probe = "#include <bitset>\nint main() { std::bitset<8> b; return int(b.count()); }\n"
    for candidate in dict.fromkeys(c for c in candidates if c):
        try:
            with tempfile.TemporaryDirectory() as tmp:
                src = pathlib.Path(tmp) / "probe.cpp"
                exe = pathlib.Path(tmp) / ("probe.exe" if os.name == "nt" else "probe")
                src.write_text(probe, encoding="utf-8")
                result = subprocess.run([candidate, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                                         str(src), "-o", str(exe)],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if result.returncode == 0:
                return candidate
        except OSError:
            continue
    return None


MOCK_CONTEXT = r"""
#pragma once
namespace drakengard {
inline bool useGpuRaster() { return true; }
class GpuContextScope {
public:
    GpuContextScope() = default;
    ~GpuContextScope() = default;
};
inline unsigned mockGpuTasks{};
template<class F> void runGpuTask(F&& fn) { ++mockGpuTasks; fn(); }
}
"""

MOCK_GPU = r"""
#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <vector>
namespace drakengard {
struct GSPrimitiveBatch {};
inline std::vector<int> events;
inline int mockFlushes{}, mockDiscards{}, drawCalls{};
namespace gpu_detail {
using U = uint32_t;
using Command = std::array<U, 320>;
inline std::vector<Command> cmds;
inline uint8_t* vram{};
inline bool isProgressiveSnapshot(const Command&) { return false; }
struct Footprint {
    std::bitset<512> bits;
    void rectangle(U base, U bw, U p, U x0, U y0, U x1, U y1) {
        if (x1 < x0 || y1 < y0) return;
        U w = 64, h = 32;
        switch (p) {
        case 0: case 1: case 27: case 36: case 44: case 48: case 49: break;
        case 2: case 10: case 50: case 58: h = 64; break;
        case 19: w = 128; h = 64; break;
        case 20: w = 128; h = 128; break;
        default: bits.set(); return;
        }
        const uint64_t pitch = uint64_t(bw) * 64 / w;
        const uint64_t rows = uint64_t(y1 / h) - y0 / h + 1;
        const uint64_t cols = uint64_t(x1 / w) - x0 / w + 1;
        if (rows > 512 || cols >= 512) { bits.set(); return; }
        for (uint64_t row = y0 / h; row <= y1 / h; row++) {
            uint64_t first = (base >> 5) + row * pitch + x0 / w;
            for (uint64_t col = 0; col < cols + ((base & 31u) ? 1u : 0u); col++)
                bits.set((first + col) & 511u);
        }
    }
__PRODUCTION_TEXTURE_FOOTPRINT__
};
inline Footprint pendingFootprint;
inline Footprint pendingWriteFootprint;
inline bool ownershipProfileEnabled() { return false; }
struct OwnershipProfile {
    std::bitset<512> hypotheticalDirty;
    void cpuAccess(const std::bitset<512>&, bool) {}
    void submitted(const std::bitset<512>&) {}
};
inline OwnershipProfile ownershipProfile;
struct Device {
    struct UploadEvent {
        std::size_t commandIndex{};
        std::bitset<512> pages;
        std::vector<uint8_t> snapshot;
    };
    std::bitset<512> gpuNewer, gpuNewerColor, gpuNewerDepth, published;
    std::vector<UploadEvent> uploadEvents;
    std::vector<int> submissionOrder;
    uint64_t stagedUploadBytes{};
    bool storageReady{};
    int invalidations{}, initializations{}, publishCalls{};
    void invalidateStorage() {
        uploadEvents.clear();
        stagedUploadBytes = 0;
        storageReady = false;
        gpuNewer.reset();
        gpuNewerColor.reset();
        gpuNewerDepth.reset();
        ++invalidations;
    }
    void ensureStorage(uint8_t*) {
        storageReady = true;
        ++initializations;
    }
__PRODUCTION_QUEUE_UPLOAD__
    void publish(const std::bitset<512>& pages, uint8_t* host) {
        publish(pages, host, {});
    }
    void publish(const std::bitset<512>& pages, uint8_t* host,
                 const std::bitset<512>& skip) {
        std::bitset<512> newer = pages & gpuNewer;
        std::bitset<512> download = newer & ~skip;
        if (!host) return;
        if (download.any()) {
            published |= download;
            ++publishCalls;
            events.push_back(2);
        }
        gpuNewer &= ~newer;
        gpuNewerColor &= ~newer;
        gpuNewerDepth &= ~newer;
    }
};
inline Device*& gpuDeviceSlot() { static Device* device{}; return device; }
inline Device* gpuDeviceIfCreated() noexcept { return gpuDeviceSlot(); }
inline Device& gpuDevice() {
    Device*& slot = gpuDeviceSlot();
    if (!slot) slot = new Device();
    return *slot;
}
}
inline void gpuFlush() {
    auto* device = gpu_detail::gpuDeviceIfCreated();
    if (gpu_detail::cmds.empty() && (!device || device->uploadEvents.empty())) return;
    ++mockFlushes;
    events.push_back(1);
    if (device) {
        std::size_t nextUpload = 0;
        for (std::size_t i = 0; i < gpu_detail::cmds.size(); ++i) {
            while (nextUpload < device->uploadEvents.size() &&
                   device->uploadEvents[nextUpload].commandIndex <= i) {
                device->gpuNewer &= ~device->uploadEvents[nextUpload].pages;
                device->gpuNewerColor &= ~device->uploadEvents[nextUpload].pages;
                device->gpuNewerDepth &= ~device->uploadEvents[nextUpload].pages;
                device->submissionOrder.push_back(100);
                ++nextUpload;
            }
            device->submissionOrder.push_back(int(gpu_detail::cmds[i][0]));
        }
        while (nextUpload < device->uploadEvents.size()) {
            device->gpuNewer &= ~device->uploadEvents[nextUpload].pages;
            device->gpuNewerColor &= ~device->uploadEvents[nextUpload].pages;
            device->gpuNewerDepth &= ~device->uploadEvents[nextUpload].pages;
            device->submissionOrder.push_back(100);
            ++nextUpload;
        }
        device->uploadEvents.clear();
        device->stagedUploadBytes = 0;
        device->gpuNewer |= gpu_detail::pendingWriteFootprint.bits;
        device->gpuNewerColor |= gpu_detail::pendingWriteFootprint.bits;
    }
    gpu_detail::cmds.clear();
    gpu_detail::pendingFootprint.bits.reset();
    gpu_detail::pendingWriteFootprint.bits.reset();
}
inline void gpuDiscard() noexcept {
    ++mockDiscards;
    events.push_back(4);
    gpu_detail::cmds.clear();
    gpu_detail::pendingFootprint.bits.reset();
    gpu_detail::pendingWriteFootprint.bits.reset();
    gpu_detail::vram = nullptr;
    if (auto* device = gpu_detail::gpuDeviceIfCreated()) device->invalidateStorage();
}
template<class Lookup>
void gpuDraw(const GSPrimitiveBatch&, uint8_t* ram, uint32_t, Lookup, const uint32_t* = nullptr) {
    ++drawCalls;
    gpu_detail::vram = ram;
}
}
"""

HARNESS = r"""
#include "gs_gpu_bridge.h"
#include <cassert>
#include <cstring>
using namespace drakengard;
using namespace drakengard::gpu_detail;

static Device& reset() {
    gpuBridge.owner.store(nullptr);
    gpuBridge.profileOwner = nullptr;
    gpuBridge.submissions = gpuBridge.barriers = 0;
    gpuBridge.uploadDeferred = gpuBridge.uploadConflicts = 0;
    gpuBridge.barrierReasons.clear();
    gpuBridge.uploadDiagnostics = {};
    cmds.clear();
    pendingFootprint.bits.reset();
    pendingWriteFootprint.bits.reset();
    gpuBridge.pendingUpload.bits.reset();
    gpuBridge.pendingUploadBackend = nullptr;
    vram = nullptr;
    events.clear();
    mockGpuTasks = 0;
    mockFlushes = mockDiscards = drawCalls = 0;
    Device*& slot = gpuDeviceSlot();
    if (!slot) slot = new Device();
    *slot = Device{};
    return *slot;
}

int main() {
    static uint8_t host[4194304]{}, host2[4194304]{};
    int backend{}, other{};
    const auto uploadPage = [](const void* b, uint8_t* host, uint32_t page,
                               uint32_t x = 0, uint8_t value = 0x5a) {
        // 32-bit 64x32 transfer starting at page base.
        assert(gpuBridge.beforeUpload(b, page * 32, 1, 0, x, 0, 64, 32,
                                      true, 8192, 0, 0, 2048, x, 0));
        std::memset(host + page * 8192, value, 8192);
        gpuBridge.afterUpload(b);
    };
    {
        // A three-page rectangle has partial edges and a fully overwritten
        // middle page. A pending write must precede the upload; unrelated
        // color/depth ownership must survive it.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(10); d.gpuNewerColor.set(10);
        d.gpuNewer.set(11); d.gpuNewerDepth.set(11);
        d.gpuNewer.set(12); d.gpuNewerDepth.set(12);
        d.gpuNewer.set(13); d.gpuNewerColor.set(13);
        d.gpuNewer.set(14); d.gpuNewerDepth.set(14);
        cmds.emplace_back(); cmds.back()[0] = 7;
        pendingFootprint.bits.set(11);
        pendingWriteFootprint.bits.set(11);
        assert(gpuBridge.beforeUpload(&backend, 10 * 32, 3, 0, 32, 0, 128, 32,
                                      true, 128 * 32 * 4, 0, 0, 128 * 32, 32, 0));
        assert((events == std::vector<int>{1, 2}));
        assert(d.published.count() == 2 && d.published[10] && d.published[12]);
        assert(!d.gpuNewer[11] && !d.gpuNewerDepth[11] && !d.published[11]);
        assert(d.gpuNewer.count() == 2 && d.gpuNewer[13] && d.gpuNewer[14]);
        assert(d.gpuNewerColor[13] && d.gpuNewerDepth[14]);
        assert(!d.gpuNewerColor[10] && !d.gpuNewerDepth[12]);
        // The mock has no VRAM readback. Supply the host bytes explicitly
        // and check the actual queued snapshot and subsequent command order.
        std::memset(host + 10 * 8192, 0x66, 3 * 8192);
        gpuBridge.afterUpload(&backend);
        assert(d.uploadEvents.size() == 1 && d.uploadEvents[0].pages.count() == 3);
        assert(d.uploadEvents[0].commandIndex == 0);
        assert(d.uploadEvents[0].snapshot[0] == 0x66 &&
               d.uploadEvents[0].snapshot[2 * 8192] == 0x66);
        cmds.emplace_back(); cmds.back()[0] = 8; // next draw reads uploaded texture
        gpuFlush();
        assert((d.submissionOrder == std::vector<int>{7, 100, 8}));
        assert(d.gpuNewerColor[13] && d.gpuNewerDepth[14]);
    }
    {
        // A 24-bit upload preserves the high byte of every word even for
        // page-sized rectangles, so it must publish instead of skipping.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(20); d.gpuNewerDepth.set(20);
        d.gpuNewer.set(21); d.gpuNewerColor.set(21);
        assert(gpuBridge.beforeUpload(&backend, 20 * 32, 1, 1, 0, 0, 64, 32,
                                      true, 64 * 32 * 3, 0, 0, 64 * 32, 0, 0));
        assert(d.published[20]);
        assert(d.gpuNewer[21] && d.gpuNewerColor[21]);
        gpuBridge.afterUpload(&backend);
        struct Tex { uint32_t csm, cbp, cpsm; };
        struct Clut { uint32_t cou, cov, cbw; };
        gpuBridge.beforeClut(&backend, Tex{0, 20 * 32, 0}, Clut{0, 0, 1});
        cmds.emplace_back(); cmds.back()[0] = 9;
        gpuFlush();
        assert((d.submissionOrder == std::vector<int>{100, 9}));
    }
    {
        // A texture WAR overlap stays queued and captures the post-upload page
        // at the number of draws already queued.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        cmds.emplace_back();
        cmds.back()[0] = 1;
        pendingFootprint.bits.set(5);
        uploadPage(&backend, host, 5);
        assert(mockFlushes == 0);
        assert(d.publishCalls == 0 && d.uploadEvents.size() == 1);
        assert(d.uploadEvents[0].commandIndex == 1 && d.uploadEvents[0].pages[5]);
        assert(d.uploadEvents[0].snapshot.size() == 8192 &&
               d.uploadEvents[0].snapshot[0] == 0x5a);
        cmds.emplace_back();
        cmds.back()[0] = 2;
        gpuFlush();
        assert((d.submissionOrder == std::vector<int>{1, 100, 2}));
        // A pending GPU write dispatches first, but a full overwrite
        // discards its result without a readback.
        d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        pendingFootprint.bits.set(6);
        pendingWriteFootprint.bits.set(6);
        cmds.emplace_back();
        events.clear();
        const auto tasksBefore = mockGpuTasks;
        uploadPage(&backend, host, 6);
        assert(mockFlushes == 1 && d.publishCalls == 0 && !d.gpuNewer[6]);
        assert(mockGpuTasks == tasksBefore); // Full overwrite bypasses the raster thread.
        assert(!d.gpuNewerColor[6] && !d.gpuNewerDepth[6]);
        assert(d.uploadEvents.size() == 1 && d.uploadEvents[0].commandIndex == 0);
        assert((events == std::vector<int>{1}));
    }
    {
        // A partial overwrite still needs a raster-thread publication.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(7); d.gpuNewerColor.set(7);
        d.gpuNewer.set(8); d.gpuNewerDepth.set(8);
        std::bitset<512> pages, covered;
        pages.set(7); pages.set(8); covered.set(7);
        gpuBridge.publishPages(pages, covered);
        assert(mockGpuTasks == 1 && d.publishCalls == 1);
        assert(!d.published[7] && d.published[8] && d.gpuNewer.none());
    }
    {
        // Same-command uploads coalesce in ascending page order, refresh
        // overlapping page bytes, and never cross a queued draw boundary.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        uploadPage(&backend, host, 5, 0, 0x11);
        uploadPage(&backend, host, 2, 0, 0x22);
        uploadPage(&backend, host, 5, 0, 0x33);
        assert(d.uploadEvents.size() == 1 && d.stagedUploadBytes == 2 * 8192);
        const auto& merged = d.uploadEvents[0];
        assert(merged.commandIndex == 0 && merged.pages[2] && merged.pages[5]);
        assert(merged.snapshot.size() == 2 * 8192);
        assert(merged.snapshot[0] == 0x22 && merged.snapshot[8192] == 0x33);

        cmds.emplace_back();
        uploadPage(&backend, host, 2, 0, 0x44);
        assert(d.uploadEvents.size() == 2 && d.stagedUploadBytes == 3 * 8192);
        assert(d.uploadEvents[1].commandIndex == 1 &&
               d.uploadEvents[1].pages.count() == 1 &&
               d.uploadEvents[1].snapshot[0] == 0x44);
    }
    {
        // Upload profiling uses the clamped texture region, not 0..1023.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        Command c{};
        c[3] = 1; c[11] = 1;
        c[12] = 40 * 32; c[13] = 1; c[14] = 0;
        c[15] = 64; c[16] = 32; c[17] = 2;
        c[18] = 8; c[19] = 15; c[26] = 1;
        cmds.push_back(c);
        gpuBridge.observeUpload(&backend, 40 * 32, 1, 0, 0, 0, 64, 32,
                                true, 8192, 0, 0, 2048, 0, 0);
        assert(gpuBridge.uploadDiagnostics.counts.warTexRead == 1);
        gpuBridge.observeUpload(&backend, 41 * 32, 1, 0, 0, 0, 64, 32,
                                true, 8192, 0, 0, 2048, 0, 0);
        assert(gpuBridge.uploadDiagnostics.counts.warTexRead == 1);
    }
    {
        // Calls rejected by UploadImageImmediate's own guard must not claim
        // pages or flush unrelated queued GPU commands.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(5);
        gpuBridge.pendingUploadBackend = nullptr;
        gpuBridge.pendingUpload.bits.reset();
        pendingFootprint.bits.set(5);
        pendingWriteFootprint.bits.set(5);
        assert(!gpuBridge.beforeUpload(&backend, 5 * 32, 1, 0, 0, 0, 64, 32,
                                       false, 8192, 0, 0, 2048, 0, 0));
        assert(!gpuBridge.beforeUpload(&backend, 5 * 32, 1, 0, 0, 0, 64, 32,
                                       true, 8192, 1, 0, 2048, 0, 0));
        assert(!gpuBridge.beforeUpload(&backend, 5 * 32, 1, 0, 0, 0, 64, 32,
                                       true, 0, 0, 0, 2048, 0, 0));
        assert(mockFlushes == 0 && d.publishCalls == 0 && d.gpuNewer[5]);
        assert(d.uploadEvents.empty() && events.empty());
    }
    {
        // Presentation publishes dirty color pages but leaves depth for later
        // reads; a full barrier still publishes the remaining dirty pages.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(1); d.gpuNewerColor.set(1);
        d.gpuNewer.set(4); d.gpuNewerDepth.set(4);
        gpuBridge.barrierColor(&backend, "Present");
        assert(d.publishCalls == 1 && d.published[1] && !d.gpuNewer[1]);
        assert(d.gpuNewer[4] && !d.published[4]);
        assert(gpuBridge.owner.load() == &backend);
        assert(gpuBridge.barriers == 1 && gpuBridge.barrierReasons["Present"] == 1);
        gpuBridge.barrier(&backend, "Present");
        assert(mockFlushes == 0 && d.publishCalls == 2);
        assert(d.published[1] && d.published[4] && !d.gpuNewer[1] && !d.gpuNewer[4]);
        assert(gpuBridge.owner.load() == &backend);
        assert(gpuBridge.barriers == 2 && gpuBridge.barrierReasons["Present"] == 2);
    }
    {
        // CLUT publication flushes only on pending-write overlap and publishes only source pages.
        struct Tex { uint32_t csm, cbp, cpsm; };
        struct Clut { uint32_t cou, cov, cbw; };
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(3); d.gpuNewer.set(7);
        pendingFootprint.bits.set(4); // disjoint from source page 3
        gpuBridge.beforeClut(&backend, Tex{0, 3 * 32, 0}, Clut{0, 0, 1});
        assert(mockFlushes == 0);
        assert(d.publishCalls == 1 && d.published[3] && !d.published[7]);
        assert(!d.gpuNewer[3] && d.gpuNewer[7]);
        // Read-only overlap publishes current source without dispatching queued work.
        d.gpuNewer.set(3);
        pendingFootprint.bits.set(3);
        gpuBridge.beforeClut(&backend, Tex{0, 3 * 32, 0}, Clut{0, 0, 1});
        assert(mockFlushes == 0 && d.published[3] && !d.gpuNewer[3]);
        // Pending GPU writes dispatch first, then publish source.
        d.gpuNewer.set(3);
        pendingWriteFootprint.bits.set(3);
        cmds.emplace_back();
        events.clear();
        gpuBridge.beforeClut(&backend, Tex{0, 3 * 32, 0}, Clut{0, 0, 1});
        assert(mockFlushes == 1 && d.published[3]);
        assert((events == std::vector<int>{1, 2}));
    }
    {
        // CPU writes and local transfers become ordered upload snapshots.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(12);
        gpuBridge.barrier(&backend, "WriteVram");
        gpuBridge.afterCpuWrite(&backend, 12 * 32, 1, 0, 0, 0);
        assert(!d.gpuNewer[12] && d.uploadEvents.size() == 1 &&
               d.uploadEvents[0].pages[12]);
        d.uploadEvents.clear();
        d.stagedUploadBytes = 0;
        d.gpuNewer.set(20);
        gpuBridge.afterCpuLocalTransfer(&backend);
        assert(d.uploadEvents.size() == 1 && d.uploadEvents[0].pages.all());
        // Backing replacement invalidates ownership for the current backend.
        d.gpuNewer.set(2);
        gpuBridge.backingChanged(&backend);
        assert(d.uploadEvents.empty() && d.stagedUploadBytes == 0);
        assert(!d.storageReady && d.gpuNewer.none() && d.invalidations == 1);
        // Another backend's backing change does not disturb the owner.
        gpuBridge.backingChanged(&other);
        assert(d.invalidations == 1);
    }
    {
        // Full-VRAM snapshots at the same command index coalesce.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        gpuBridge.afterCpuLocalTransfer(&backend);
        gpuBridge.afterCpuLocalTransfer(&backend);
        assert(mockFlushes == 0 && d.uploadEvents.size() == 1);
        assert(d.stagedUploadBytes == 4 * 1024 * 1024);
        assert(d.uploadEvents[0].snapshot.size() == 4 * 1024 * 1024);
    }
    {
        // Seven conservative full-VRAM transfer snapshots at distinct command
        // indices exceed the 24 MiB staging cap and submit the batch.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        for (int i = 0; i < 7; ++i) {
            gpuBridge.afterCpuLocalTransfer(&backend);
            if (i != 6) cmds.emplace_back();
        }
        assert(mockFlushes == 1 && d.uploadEvents.empty() && d.stagedUploadBytes == 0);
        assert((events == std::vector<int>{1}));
    }
    {
        // Switching backends publishes the old mirror, discards the old
        // ownership and installs the new persistent owner.
        Device& d = reset();
        d.storageReady = true;
        gpuBridge.owner.store(&backend);
        vram = host;
        d.gpuNewer.set(2);
        events.clear();
        gpuBridge.submit(&other, GSPrimitiveBatch{}, host2, sizeof(host2), [](uint32_t){ return 0u; });
        assert(mockFlushes == 0 && d.publishCalls == 1 && d.published[2]);
        assert(mockDiscards == 1);
        assert((events == std::vector<int>{2, 4}));
        assert(gpuBridge.owner.load() == &other);
        assert(vram == host2 && drawCalls == 1 && gpuBridge.submissions == 1);
        assert(gpuBridge.barriers == 1 && gpuBridge.barrierReasons["backend_switch"] == 1);
        assert(d.storageReady && d.gpuNewer.none() && d.initializations == 1);
        // Detach discards pending work and clears ownership.
        d.gpuNewer.set(8);
        gpuBridge.detach(&other);
        assert(gpuBridge.owner.load() == nullptr);
        assert(!d.storageReady && d.gpuNewer.none());
    }
    return 0;
}
"""


class GpuBridgeOwnershipTests(unittest.TestCase):
    def test_bridge_ownership(self):
        cxx = compiler()
        if not cxx:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = pathlib.Path(tmp)
            (tmp / "gs_gpu_context.h").write_text(MOCK_CONTEXT, encoding="utf-8")
            mock_gpu = MOCK_GPU.replace("__PRODUCTION_QUEUE_UPLOAD__", production_queue_upload())
            mock_gpu = mock_gpu.replace("__PRODUCTION_TEXTURE_FOOTPRINT__",
                                        production_texture_footprint())
            (tmp / "gs_gpu.h").write_text(mock_gpu, encoding="utf-8")
            (tmp / "gs_gpu_bridge.h").write_text(
                (RUNNER / "gs_gpu_bridge.h").read_text(encoding="utf-8"), encoding="utf-8")
            cpp = tmp / "bridge.cpp"
            exe = tmp / "bridge.exe"
            cpp.write_text(HARNESS, encoding="utf-8")
            subprocess.run([cxx, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                            "-I", str(tmp), "-I", str(RUNNER),
                            str(cpp), "-o", str(exe)], check=True)
            env = os.environ.copy()
            env["DRAKENGARD_GS_UPLOAD_DIAGNOSTICS"] = "1"
            subprocess.run([str(exe)], check=True, env=env)


if __name__ == "__main__":
    unittest.main()
