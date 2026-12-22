#pragma once
#include <bitset>

// Experimental model only. No GL calls or production integration.
// Callers must execute the returned barriers and transfers in order before
// accessing memory. Never merge upload gaps across gpuNewer pages, since
// host bytes there can be stale. GL barriers must cover shader storage and
// buffer update operations, and queued work must be accounted for before
// CPU access. State changes when a plan is made, so a failed execution must
// abort or invalidate and restore the model from a known coherent backing.
// Page sets must conservatively cover the actual accesses.
namespace drakengard::experimental {
struct VramOwnership {
    using Pages = std::bitset<512>;
    Pages hostNewer, gpuNewer, readsSinceBarrier, writesSinceBarrier;

    VramOwnership() { hostNewer.set(); }

    // Both CPU reads and partial writes require current bytes for whole pages.
    // The returned pages must be downloaded before the CPU operation.
    Pages beforeCpuAccess(const Pages& pages) {
        Pages download = pages & gpuNewer;
        gpuNewer &= ~download;
        return download;
    }

    // Call after beforeCpuAccess and the CPU write. Full-page overwrites may
    // use the same path for simplicity.
    void afterCpuWrite(const Pages& pages) { hostNewer |= pages; }

    struct DispatchPlan {
        Pages upload;
        bool barrier;
    };

    DispatchPlan beforeGpu(const Pages& reads, const Pages& writes) {
        Pages access = reads | writes;
        // Even writes can cover only part of a page.
        Pages upload = hostNewer & access;
        hostNewer &= ~upload;
        // A host-to-GPU upload also overwrites the GPU mirror.
        bool barrier = ((writesSinceBarrier & access) |
                        (readsSinceBarrier & (writes | upload))).any();
        if (barrier) {
            readsSinceBarrier.reset();
            writesSinceBarrier.reset();
        }
        readsSinceBarrier |= reads;
        writesSinceBarrier |= writes;
        gpuNewer |= writes;
        return {upload, barrier};
    }

    // Publish before retiring an owner, replacing backing storage, or reusing
    // the same pointer for a new allocation. Execute the download first.
    Pages publishAll() {
        Pages download = gpuNewer;
        gpuNewer.reset();
        return download;
    }

    // Requires prior publication and completion of outstanding GPU work.
    // Owner switches and pointer reuse both require these steps, even if
    // the new backing has the same address.
    // A new backing allocation or GL buffer starts with no valid GPU pages.
    void resetAfterPublication() {
        hostNewer.set();
        gpuNewer.reset();
        readsSinceBarrier.reset();
        writesSinceBarrier.reset();
    }
};
}
