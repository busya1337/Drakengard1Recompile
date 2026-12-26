#pragma once
#include "runtime/gs/gs_types.h"
#include "gs_progressive_transfer.h"
#include <cstdint>
#include <cstdlib>
namespace drakengard {
inline bool gsProgressiveEnabled() {
    static const bool enabled = [] {
        const char* v = std::getenv("DRAKENGARD_DISABLE_PROGRESSIVE");
        return !(v && v[0] == '1');
    }();
    return enabled;
}
class GsProgressiveSourceTracker {
public:
    void reset() { clear_ = {}; active_ = {}; snapshot_ = {}; }
    bool observe(const GSPrimitiveBatch& batch, uint64_t tick) {
        const auto& frame = batch.state.context.frame;
        const bool parity = (batch.state.scanmsk & 3u) != 0u;
        if (isClearShape(batch)) {
            if (overlaps(frame.fbp, kSourcePages, snapshot_.source.destFbp, kDestPages))
                snapshot_.valid = false;
            if (parity) {
                if (clear_.valid) rejectCandidate();
                return false;
            }
            active_ = {};
            clear_ = {frame, true};
            return false;
        }

        const Span span = lateSpan(batch);
        const bool overlapsSnapshotDest = snapshot_.valid &&
            overlaps(span.start, span.count, snapshot_.source.destFbp, kDestPages);
        if (overlapsSnapshotDest) snapshot_.valid = false;
        if (!clear_.valid) return false;

        if (active_.count != 0u) {
            const unsigned pass = active_.count / 10u;
            const unsigned strip = active_.count % 10u;
            if (!isCopy(batch, pass, strip, active_.vPhase)) {
                rejectCandidate();
                return false;
            }
            if (++active_.count != 20u) return false;
            Snapshot snapshot{};
            snapshot.source = {tick, clear_.frame.fbp, clear_.frame.fbw,
                               clear_.frame.psm, 640u, 480u,
                               active_.dest.fbp, active_.dest.fbw, active_.dest.psm};
            snapshot.valid = true;
            snapshot_ = snapshot;
            rejectCandidate();
            return true;
        }

        if (frame.fbp == clear_.frame.fbp) {
            const bool compatible = frame.fbw == clear_.frame.fbw &&
                                    frame.psm == clear_.frame.psm;
            const bool selfCopy = batch.state.prim.tme && batch.state.prim.fst &&
                batch.state.context.tex0.tbp0 == clear_.frame.fbp * 32u;
            if (!compatible || parity || selfCopy) rejectCandidate();
            return false;
        }

        active_ = {};
        active_.dest = frame;
        active_.vPhase = batch.vertices[0].v;
        if (!isCopy(batch, 0, 0, active_.vPhase) ||
            overlaps(clear_.frame.fbp, kSourcePages, frame.fbp, kDestPages)) {
            const bool overlapsSource =
                overlaps(span.start, span.count, clear_.frame.fbp, kSourcePages);
            const bool copyAttempt = isCopyContext(batch);
            active_ = {};
            if (overlapsSnapshotDest || overlapsSource || copyAttempt) rejectCandidate();
            return false;
        }
        snapshot_.valid = false;
        active_.count = 1;
        return false;
    }
    void observeTransfer(const GSTransferCommand& command, uint64_t) {
        if (command.direction != 0u && command.direction != 2u) return;
        if (snapshot_.valid &&
            gsProgressiveTransferOverlaps(command, snapshot_.source.destFbp, kDestPages))
            snapshot_.valid = false;
        if (!clear_.valid) return;
        if (gsProgressiveTransferOverlaps(command, clear_.frame.fbp, kSourcePages) ||
            (active_.count != 0u &&
             gsProgressiveTransferOverlaps(command, active_.dest.fbp, kDestPages)))
            rejectCandidate();
    }
    // Latch reuse spans VBlanks until GS display writes touch the destination
    // or another copy supersedes the snapshot.
    bool resolve(const GSPresentationRequest& request, GSProgressiveSource& out) const {
        if (!snapshot_.valid) return false;
        if (request.pmode != 0x66u || request.display2 != 0x1fe9ff0184c29cull ||
            request.smode2 != 3u || request.vsyncTick < snapshot_.source.frame ||
            request.dispfb2 != (0x1400u | snapshot_.source.destFbp))
            return false;
        out = snapshot_.source;
        return true;
    }
    bool completedSnapshot(uint64_t frame, GSProgressiveSource& out) const {
        if (!snapshot_.valid || snapshot_.source.frame != frame) return false;
        out = snapshot_.source;
        return true;
    }
private:
    static constexpr uint32_t kSourcePages = 150u;
    static constexpr uint32_t kDestPages = 80u;
    struct Span { uint32_t start = 0, count = 0; };
    struct Clear { GSFrameReg frame{}; bool valid = false; };
    struct ActiveCopy {
        GSFrameReg dest{};
        unsigned count = 0;
        uint16_t vPhase = 0;
    };
    struct Snapshot { GSProgressiveSource source{}; bool valid = false; };
    static bool inRange(uint32_t page, uint32_t start, uint32_t count) {
        return ((page - start) & 511u) < count;
    }
    static bool overlaps(uint32_t a, uint32_t aCount, uint32_t b, uint32_t bCount) {
        if (!aCount || !bCount) return false;
        if (aCount >= 512u || bCount >= 512u) return true;
        return inRange(a, b, bCount) || inRange(b, a, aCount);
    }
    static bool isClearShape(const GSPrimitiveBatch& b) {
        const auto& c = b.state.context;
        return b.vertexCount == 2 && b.state.prim.type == GS_PRIM_SPRITE &&
            !b.state.prim.tme && !b.state.prim.abe && !b.state.prim.fst &&
            b.state.context.test == 0x30000u && c.frame.fbp < 512u &&
            c.frame.fbw == 10u && c.frame.psm == GS_PSM_CT32 && c.frame.fbmsk == 0 &&
            c.scissor.x0 == 0 && c.scissor.x1 == 639 &&
            c.scissor.y0 == 0 && c.scissor.y1 == 479 &&
            c.xyoffset.ofx == 0 && c.xyoffset.ofy == 0 &&
            b.vertices[0].x == 0 && b.vertices[0].y == 0 &&
            b.vertices[1].x == 640 && b.vertices[1].y == 480;
    }
    static Span lateSpan(const GSPrimitiveBatch& b) {
        if (!b.vertexCount) return {};
        const auto& c = b.state.context;
        if (c.frame.fbp >= 512u) return {0, 512};
        if (c.scissor.x0 > c.scissor.x1 || c.scissor.y0 > c.scissor.y1) return {};
        unsigned pageW = 64, pageH = 32;
        switch (c.frame.psm) {
        case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH: break;
        case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
            pageH = 64; break;
        case GS_PSM_T8: pageW = 128; pageH = 64; break;
        case GS_PSM_T4: pageW = 128; pageH = 128; break;
        default: return {0, 512};
        }
        const uint32_t fbw = c.frame.fbw ? c.frame.fbw : 1u;
        const uint32_t stride = (fbw * 64u / pageW) ? fbw * 64u / pageW : 1u;
        const uint64_t first = uint64_t(c.frame.fbp) +
            uint64_t(c.scissor.y0 / pageH) * stride + c.scissor.x0 / pageW;
        const uint64_t last = uint64_t(c.frame.fbp) +
            uint64_t(c.scissor.y1 / pageH) * stride + c.scissor.x1 / pageW;
        const uint64_t count = last >= first ? last - first + 1u : 512u;
        return {uint32_t(first) & 511u, uint32_t(count < 512u ? count : 512u)};
    }
    bool isCopyContext(const GSPrimitiveBatch& b) const {
        const auto& c = b.state.context;
        const auto& f = c.frame;
        return b.vertexCount == 2 && b.state.prim.type == GS_PRIM_SPRITE &&
            b.state.prim.tme && b.state.prim.fst &&
            f.fbp < 512u && f.fbw == 10u && f.psm == GS_PSM_CT32 &&
            f.fbmsk == 0 && c.test == 0x30000u &&
            c.scissor.x0 == 0 && c.scissor.x1 == 639 &&
            c.scissor.y0 == 0 && c.scissor.y1 == 255 &&
            c.xyoffset.ofx == 0 && c.xyoffset.ofy == 0 &&
            c.tex0.tbp0 == clear_.frame.fbp * 32u &&
            c.tex0.tbw == clear_.frame.fbw &&
            c.tex0.psm == GS_PSM_CT32 && c.tex0.tfx == 1u;
    }
    bool isCopy(const GSPrimitiveBatch& b, unsigned pass, unsigned strip,
                uint16_t vPhase) const {
        if (pass > 1u || strip > 9u || !clear_.valid) return false;
        if (b.vertexCount != 2 || b.state.prim.type != GS_PRIM_SPRITE) return false;
        if (!b.state.prim.tme || !b.state.prim.fst) return false;
        if (b.state.prim.abe != (pass == 1u)) return false;
        if ((b.state.scanmsk & 3u) != 0u) return false;
        const auto& f = b.state.context.frame;
        if (f.fbp >= 512u || f.fbp != active_.dest.fbp) return false;
        if (f.fbw != 10u || f.psm != GS_PSM_CT32 || f.fbmsk != 0) return false;
        if (b.state.context.test != 0x30000u) return false;
        if (b.state.context.tex0.tbp0 != clear_.frame.fbp * 32u) return false;
        if (b.state.context.tex0.tbw != clear_.frame.fbw) return false;
        if (b.state.context.tex0.psm != GS_PSM_CT32) return false;
        if (b.state.context.tex0.tfx != 1u) return false;
        if (b.state.context.alpha != (pass ? 0x4000000064ull : 0x44ull)) return false;
        if (b.state.context.scissor.x0 != 0 || b.state.context.scissor.x1 != 639 ||
            b.state.context.scissor.y0 != 0 || b.state.context.scissor.y1 != 255)
            return false;
        if (b.state.context.xyoffset.ofx != 0 || b.state.context.xyoffset.ofy != 0)
            return false;
        const auto& a = b.vertices[0];
        const auto& z = b.vertices[1];
        const uint16_t v = a.v;
        if (v != vPhase || (v != 8u && v != 24u)) return false;
        const float y = pass ? 0.5f : 0.0f;
        if (!(a.x == float(strip * 64u) && z.x == float((strip + 1u) * 64u) &&
              a.y == y && z.y == y + 256.0f &&
              a.u == strip * 1024u + 8u && z.u == (strip + 1u) * 1024u + 8u &&
              z.v == uint16_t(v + 480u * 16u)))
            return false;
        return true;
    }
    void rejectCandidate() { clear_ = {}; active_ = {}; }
    Clear clear_{};
    ActiveCopy active_{};
    Snapshot snapshot_{};
};
inline bool fillGsProgressiveRequest(GSPresentationRequest& request,
                                     const GsProgressiveSourceTracker& tracker) {
    request.hasProgressiveSource = false;
    request.progressiveSource = {};
    if (!gsProgressiveEnabled()) return false;
    GSProgressiveSource source{};
    if (!tracker.resolve(request, source)) return false;
    request.progressiveSource = source;
    request.hasProgressiveSource = true;
    return true;
}
} // namespace drakengard
