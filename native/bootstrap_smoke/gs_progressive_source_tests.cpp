#include "gs_progressive_source.h"

#include <cstdlib>
#include <utility>

namespace {
using namespace drakengard;

void check(bool value) { if (!value) std::abort(); }

uint64_t dispFb(uint32_t fbp, uint32_t fbw = 10, uint32_t psm = GS_PSM_CT32,
                uint32_t dbx = 0, uint32_t dby = 0, uint32_t reserved = 0) {
    return (uint64_t(fbp) & 0x1FFu) | (uint64_t(fbw) << 9u) |
           (uint64_t(psm) << 15u) | (uint64_t(reserved) << 20u) |
           (uint64_t(dbx) << 32u) | (uint64_t(dby) << 43u);
}

GSPrimitiveBatch clearBatch(uint32_t fbp = 80, uint32_t scanmsk = 0) {
    GSPrimitiveBatch b{};
    b.vertexCount = 2;
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.scanmsk = scanmsk;
    b.state.context.frame = {fbp, 10, GS_PSM_CT32, 0};
    b.state.context.test = 0x30000;
    b.state.context.scissor = {0, 639, 0, 479};
    b.vertices[1].x = 640;
    b.vertices[1].y = 480;
    return b;
}

GSPrimitiveBatch copyBatch(unsigned strip, bool second, uint32_t source = 80,
                           uint64_t tick = 11, uint32_t dest = 0, uint32_t scanmsk = 0) {
    GSPrimitiveBatch b{};
    b.vertexCount = 2;
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = b.state.prim.fst = true;
    b.state.prim.abe = b.state.prim.fix = second;
    b.state.scanmsk = scanmsk;
    b.state.context.frame = {dest, 10, GS_PSM_CT32, 0};
    b.state.context.test = 0x30000;
    b.state.context.alpha = second ? 0x4000000064ull : 0x44ull;
    b.state.context.tex0.tbp0 = source << 5;
    b.state.context.tex0.tbw = 10;
    b.state.context.tex0.psm = GS_PSM_CT32;
    b.state.context.tex0.tfx = 1;
    b.state.context.scissor = {0, 639, 0, 255};
    b.vertices[0] = {};
    b.vertices[0].x = float(strip * 64);
    b.vertices[0].y = second ? 0.5f : 0.0f;
    b.vertices[0].u = uint16_t(strip * 1024 + 8);
    b.vertices[0].v = (tick & 1u) ? 24 : 8;
    b.vertices[1].x = float((strip + 1) * 64);
    b.vertices[1].y = b.vertices[0].y + 256;
    b.vertices[1].u = uint16_t((strip + 1) * 1024 + 8);
    b.vertices[1].v = uint16_t(b.vertices[0].v + 480 * 16);
    return b;
}

GSPrimitiveBatch sourceDrawBatch(uint32_t fbp, uint32_t scanmsk = 0) {
    GSPrimitiveBatch b{};
    b.vertexCount = 2;
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.abe = true;
    b.state.prim.fix = true;
    b.state.scanmsk = scanmsk;
    b.state.context.frame = {fbp, 10, GS_PSM_CT32, 0};
    b.state.context.test = 0x30000;
    b.state.context.alpha = 0x8000000044ull;
    b.state.context.scissor = {0, 639, 0, 479};
    b.vertices[1].x = 640;
    b.vertices[1].y = 480;
    return b;
}

GSPrimitiveBatch offscreenDrawBatch(uint32_t fbp = 315, uint8_t fbw = 4) {
    GSPrimitiveBatch b{};
    b.vertexCount = 2;
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.abe = true;
    b.state.prim.fix = true;
    b.state.context.frame = {fbp, fbw, GS_PSM_CT32, 0};
    b.state.context.test = 0x30000;
    b.state.context.alpha = 0x88ull;
    b.state.context.scissor = {0, 255, 0, 255};
    b.vertices[1].x = 256;
    b.vertices[1].y = 256;
    return b;
}

GSPresentationRequest requestFor(uint64_t tick, uint32_t destFbp = 0) {
    GSPresentationRequest r{};
    r.vsyncTick = tick;
    r.pmode = 0x66;
    r.dispfb2 = dispFb(destFbp);
    r.display2 = 0x1fe9ff0184c29cull;
    r.smode2 = 3;
    return r;
}

GSTransferCommand transfer(uint32_t sourcePage, uint32_t destPage, uint32_t direction) {
    GSTransferCommand c{};
    c.direction = direction;
    c.bitbltbuf.sbp = sourcePage * 32u;
    c.bitbltbuf.sbw = 1;
    c.bitbltbuf.spsm = GS_PSM_CT32;
    c.bitbltbuf.dbp = destPage * 32u;
    c.bitbltbuf.dbw = 1;
    c.bitbltbuf.dpsm = GS_PSM_CT32;
    c.trxreg.rrw = 64;
    c.trxreg.rrh = 32;
    return c;
}

GSTransferCommand upload(uint32_t dbp, uint8_t dbw, uint8_t psm,
                         uint16_t width, uint16_t height) {
    GSTransferCommand c{};
    c.direction = 0;
    c.bitbltbuf.sbp = 0;
    c.bitbltbuf.sbw = 1;
    c.bitbltbuf.spsm = GS_PSM_CT32;
    c.bitbltbuf.dbp = dbp;
    c.bitbltbuf.dbw = dbw;
    c.bitbltbuf.dpsm = psm;
    c.trxreg.rrw = width;
    c.trxreg.rrh = height;
    return c;
}

void sequence(GsProgressiveSourceTracker& tracker, uint64_t tick, uint32_t source = 80,
              uint32_t dest = 0) {
    for (unsigned i = 0; i < 19; ++i)
        check(!tracker.observe(copyBatch(i % 10, i >= 10, source, tick, dest), tick));
    check(tracker.observe(copyBatch(9, true, source, tick, dest), tick));
}

void rejectedSequence(GsProgressiveSourceTracker& tracker, uint64_t tick,
                      uint32_t source = 80, uint32_t dest = 0) {
    for (unsigned i = 0; i < 20; ++i)
        check(!tracker.observe(copyBatch(i % 10, i >= 10, source, tick, dest), tick));
}

bool presented(const GsProgressiveSourceTracker& tracker, uint64_t tick, uint32_t dest = 0) {
    auto r = requestFor(tick, dest);
    return fillGsProgressiveRequest(r, tracker);
}

GsProgressiveSourceTracker published(uint64_t tick, uint32_t source = 80, uint32_t dest = 0) {
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(source), tick - 1u));
    check(!t.observe(sourceDrawBatch(source), tick - 1u));
    sequence(t, tick, source, dest);
    return t;
}

void positiveSpanningAndLateWrites() {
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(91), 10));
    check(!t.observe(sourceDrawBatch(91), 11));
    sequence(t, 12, 91, 0);
    GSProgressiveSource source{};
    check(t.completedSnapshot(12, source));
    check(source.frame == 12 && source.sourceFbp == 91 && source.destFbp == 0 &&
          source.sourceFbw == 10 && source.destFbw == 10 &&
          source.sourcePsm == GS_PSM_CT32 && source.destPsm == GS_PSM_CT32 &&
          source.width == 640 && source.height == 480);
    auto r = requestFor(12, 0);
    check(fillGsProgressiveRequest(r, t));
    check(r.progressiveSource.frame == 12 && r.progressiveSource.sourceFbp == 91 &&
          r.progressiveSource.destFbp == 0);
    for (uint64_t tick : {13u, 14u, 1000u}) {
        r = requestFor(tick, 0);
        check(fillGsProgressiveRequest(r, t));
        check(r.progressiveSource.frame == 12);
    }
    r = requestFor(11, 0);
    check(!fillGsProgressiveRequest(r, t));

    auto expectLateInvalidates = [](auto makeBatch, uint64_t lateTick) {
        auto tracker = published(11, 91, 0);
        check(presented(tracker, 11, 0));
        check(presented(tracker, 500, 0));
        (void)tracker.observe(makeBatch(), lateTick);
        check(!presented(tracker, lateTick, 0));
        check(!presented(tracker, 11, 0));
    };
    expectLateInvalidates([] { return sourceDrawBatch(0); }, 700);
    expectLateInvalidates([] { return sourceDrawBatch(500); }, 701);
    expectLateInvalidates([] { return clearBatch(500); }, 702);
    expectLateInvalidates([] { return copyBatch(0, false, 91, 700, 0); }, 703);
}

void mostRecentDisplayOnly() {
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(80), 10));
    check(!t.observe(sourceDrawBatch(80), 10));
    sequence(t, 11, 80, 0);
    check(presented(t, 11, 0));
    check(presented(t, 13, 0));

    // Preparing the next frame does not overwrite the displayed snapshot.
    check(!t.observe(clearBatch(200), 11));
    check(!t.observe(sourceDrawBatch(200), 11));
    check(presented(t, 12, 0));

    sequence(t, 12, 200, 350);
    check(presented(t, 12, 350));
    check(presented(t, 13, 350));
    check(presented(t, 1000, 350));
    check(!presented(t, 11, 350));
    check(!presented(t, 11, 0));
    check(!presented(t, 12, 0));
    check(!presented(t, 13, 0));
    GSProgressiveSource source{};
    check(t.completedSnapshot(12, source));
    check(source.frame == 12 && source.sourceFbp == 200 && source.destFbp == 350 &&
          source.destFbw == 10 && source.destPsm == GS_PSM_CT32);
}

void failedPartialCopyDoesNotResurrectPrevious() {
    auto t = published(12, 80, 0);
    check(presented(t, 12, 0));
    check(presented(t, 500, 0));
    check(!t.observe(clearBatch(200), 13));
    check(!t.observe(sourceDrawBatch(200), 14));
    for (unsigned i = 0; i < 20; ++i) {
        auto b = copyBatch(i % 10, i >= 10, 200, 15, 350);
        if (i == 6) b.state.context.alpha++;
        check(!t.observe(b, 15));
    }
    check(!presented(t, 15, 350));
    check(!presented(t, 15, 0));
    check(!presented(t, 12, 0));
    check(!presented(t, 500, 0));
    GSProgressiveSource source{};
    check(!t.completedSnapshot(12, source));
    rejectedSequence(t, 16, 200, 350);
    check(!presented(t, 16, 350));
}

void spanningSourceAndDisjointUploads() {
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(80), 701));
    t.observeTransfer(upload(14496u, uint8_t(10), GS_PSM_T8, 640, 480), 702);
    t.observeTransfer(upload(16377u, uint8_t(1), GS_PSM_T4, 24, 24), 702);
    check(!t.observe(sourceDrawBatch(80), 702));
    sequence(t, 703, 80, 0);
    check(!t.observe(clearBatch(80), 703));

    GSProgressiveSource source{};
    check(t.completedSnapshot(703, source));
    check(source.frame == 703 && source.sourceFbp == 80 && source.destFbp == 0 &&
          source.sourceFbw == 10 && source.destFbw == 10 &&
          source.sourcePsm == GS_PSM_CT32 && source.destPsm == GS_PSM_CT32 &&
          source.width == 640 && source.height == 480);
    for (uint64_t tick : {703u, 704u, 705u}) {
        auto r = requestFor(tick, 0);
        check(fillGsProgressiveRequest(r, t));
        check(r.progressiveSource.frame == 703 && r.progressiveSource.sourceFbp == 80 &&
              r.progressiveSource.destFbp == 0);
    }
    auto r = requestFor(702, 0);
    check(!fillGsProgressiveRequest(r, t));
}

void traceClear2431Source2443Copy2444() {
    // 2431 clear, 2443 source after disjoint indexed uploads and 2444 full copy.
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(80), 2431));
    t.observeTransfer(upload(14496u, uint8_t(10), GS_PSM_T8, 640, 480), 2443);
    t.observeTransfer(upload(16377u, uint8_t(1), GS_PSM_T4, 24, 24), 2443);
    check(!t.observe(sourceDrawBatch(80), 2443));
    sequence(t, 2444, 80, 0);
    GSProgressiveSource source{};
    check(t.completedSnapshot(2444, source));
    check(source.frame == 2444 && source.sourceFbp == 80 && source.destFbp == 0);
    check(presented(t, 2444, 0));
    check(presented(t, 2445, 0));
}

void disjointOffscreenDrawsAndAliasedSourceWrite() {
    GsProgressiveSourceTracker t;
    check(!t.observe(clearBatch(80), 10));
    for (uint64_t tick : {11u, 12u}) {
        check(!t.observe(sourceDrawBatch(80), tick));
        for (unsigned i = 0; i < 7; ++i)
            check(!t.observe(offscreenDrawBatch(), tick));
    }
    sequence(t, 13, 80, 0);
    GSProgressiveSource source{};
    check(t.completedSnapshot(13, source));
    check(source.frame == 13 && source.sourceFbp == 80 && source.destFbp == 0);
    check(presented(t, 13, 0));
    check(presented(t, 14, 0));

    // FBP500 wraps pages 88..137 into cleared source pages 80..229.
    GsProgressiveSourceTracker alias;
    check(!alias.observe(clearBatch(80), 10));
    check(!alias.observe(sourceDrawBatch(80), 11));
    auto aliased = sourceDrawBatch(500);
    aliased.state.context.scissor = {0, 639, 320, 479};
    check(!alias.observe(aliased, 12));
    rejectedSequence(alias, 13, 80, 0);
    check(!presented(alias, 13, 0));
}

void vPhaseConsistency() {
    auto setPhase = [](GSPrimitiveBatch& b, int delta) {
        b.vertices[0].v = uint16_t(int(b.vertices[0].v) + delta);
        b.vertices[1].v = uint16_t(int(b.vertices[1].v) + delta);
    };
    {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80), 10));
        check(!t.observe(sourceDrawBatch(80), 11));
        for (unsigned i = 0; i < 20; ++i) {
            auto b = copyBatch(i % 10, i >= 10, 80, 12);
            setPhase(b, 16); // V=24 on an even tick, same phase on every strip.
            check(t.observe(b, 12) == (i == 19));
        }
        check(presented(t, 12, 0));
    }
    {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80), 10));
        check(!t.observe(sourceDrawBatch(80), 11));
        for (unsigned i = 0; i < 20; ++i) {
            auto b = copyBatch(i % 10, i >= 10, 80, 12);
            setPhase(b, 16); // First pass uses V=24.
            if (i >= 10) setPhase(b, -16); // Second pass switches to V=8.
            check(!t.observe(b, 12));
        }
        check(!presented(t, 12, 0));
    }
}

void rejectsMalformedSequencesAndDisplay() {
    for (unsigned defect = 0; defect < 9; ++defect) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(), 10));
        check(!t.observe(sourceDrawBatch(80), 11));
        for (unsigned i = 0; i < 20; ++i) {
            const unsigned pass = i / 10, strip = i % 10;
            auto b = copyBatch(strip, pass != 0, 80, 12);
            if (i == 5) {
                switch (defect) {
                case 0: b.vertices[0].x += 1; break; // gap/overlap
                case 1: b.state.context.scissor.y1 = 254; break; // discarded rows
                case 2: b.state.context.frame.fbmsk = 1; break;
                case 3: b.state.context.tex0.tbp0++; break;
                case 4: b.vertices[0].v++; break;
                case 5: b.state.context.alpha = 0x4000000044ull; break;
                case 6: b.state.context.alpha++; break;
                case 7: b.state.context.xyoffset.ofx = 16; break;
                case 8: b.state.context.frame.psm = GS_PSM_CT16; break;
                }
            }
            check(!t.observe(b, 12));
        }
        check(!presented(t, 12, 0));
        check(!presented(t, 13, 0));
        GSProgressiveSource source{};
        check(!t.completedSnapshot(12, source));
    }

    GsProgressiveSourceTracker order;
    check(!order.observe(clearBatch(), 10));
    check(!order.observe(copyBatch(0, true, 80, 11), 11));
    for (unsigned i = 0; i < 10; ++i) check(!order.observe(copyBatch(i, false), 11));
    for (unsigned i = 0; i < 10; ++i) check(!order.observe(copyBatch(i, true), 11));
    check(!presented(order, 11));

    GsProgressiveSourceTracker wrongFirst;
    check(!wrongFirst.observe(clearBatch(), 10));
    check(!wrongFirst.observe(sourceDrawBatch(80), 11));
    check(!wrongFirst.observe(copyBatch(1, false, 80, 12), 12));
    for (unsigned i = 0; i < 10; ++i)
        check(!wrongFirst.observe(copyBatch(i, false, 80, 12), 12));
    for (unsigned i = 0; i < 10; ++i)
        check(!wrongFirst.observe(copyBatch(i, true, 80, 12), 12));
    check(!presented(wrongFirst, 12));
    rejectedSequence(wrongFirst, 13, 80, 0);
    check(!presented(wrongFirst, 13));

    auto t = published(11);
    check(presented(t, 11));
    check(!presented(t, 10));
    auto reject = [&](auto mutate) {
        auto bad = requestFor(12);
        mutate(bad);
        check(!fillGsProgressiveRequest(bad, t));
    };
    reject([](GSPresentationRequest& q) { q.pmode = 0; });
    reject([](GSPresentationRequest& q) { q.smode2 = 2; });
    reject([](GSPresentationRequest& q) { q.display2++; });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(1); });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(0, 11); });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(0, 10, GS_PSM_CT16); });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(0, 10, GS_PSM_CT32, 1); });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(0, 10, GS_PSM_CT32, 0, 1); });
    reject([](GSPresentationRequest& q) { q.dispfb2 = dispFb(0, 10, GS_PSM_CT32, 0, 0, 1); });
}

void differentDestStrips() {
    for (unsigned badStrip : {5u, 15u}) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80), 10));
        for (unsigned i = 0; i < 20; ++i) {
            const uint32_t dest = i == badStrip ? 300u : 0u;
            check(!t.observe(copyBatch(i % 10, i >= 10, 80, 11, dest), 11));
        }
        check(!presented(t, 11, 0));
        check(!presented(t, 11, 300));
    }
    // Source (150 pages) may not overlap the 80-page display destination.
    for (auto [source, dest] : {std::pair{80u, 40u}, std::pair{500u, 0u}}) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(source), 10));
        rejectedSequence(t, 11, source, dest);
        check(!presented(t, 11, dest));
    }
}

void scanMasks() {
    for (uint32_t mask : {1u, 2u, 3u}) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80, mask), 10));
        rejectedSequence(t, 11);
        check(!presented(t, 11));
    }
    for (uint32_t mask : {1u, 2u}) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80), 10));
        check(!t.observe(sourceDrawBatch(80, mask), 10));
        rejectedSequence(t, 11);
        check(!presented(t, 11));
    }
    for (unsigned badStrip : {0u, 5u, 19u}) {
        GsProgressiveSourceTracker t;
        check(!t.observe(clearBatch(80), 10));
        for (unsigned i = 0; i < 20; ++i) {
            const uint32_t mask = i == badStrip ? 1u : 0u;
            check(!t.observe(copyBatch(i % 10, i >= 10, 80, 11, 0, mask), 11));
        }
        check(!presented(t, 11));
    }
}

void resetTracker() {
    auto t = published(11);
    GSProgressiveSource source{};
    check(t.completedSnapshot(11, source));
    check(presented(t, 11));

    t.reset();
    check(!presented(t, 11));
    check(!t.completedSnapshot(11, source));

    check(!t.observe(clearBatch(80), 20));
    for (unsigned i = 0; i < 10; ++i)
        check(!t.observe(copyBatch(i, false, 80, 21), 21));
    t.reset();
    for (unsigned i = 0; i < 10; ++i)
        check(!t.observe(copyBatch(i, true, 80, 21), 21));
    check(!presented(t, 21));

    check(!t.observe(clearBatch(91), 30));
    sequence(t, 31, 91);
    check(presented(t, 31));
}

void transferOverlap() {
    auto expectTransfer = [](bool survives, auto makeTransfer, uint64_t lateTick) {
        auto t = published(11);
        t.observeTransfer(makeTransfer(), lateTick);
        check(presented(t, lateTick, 0) == survives);
        if (!survives) check(!presented(t, 11, 0));
    };
    expectTransfer(true, [] { return transfer(0, 511, 0); }, 700);
    expectTransfer(false, [] { return transfer(200, 0, 0); }, 700);
    expectTransfer(true, [] { return transfer(200, 100, 0); }, 700);
    expectTransfer(false, [] { return transfer(200, 79, 0); }, 700);
    expectTransfer(true, [] {
        return upload(16377u, uint8_t(1), GS_PSM_T4, 24, 24);
    }, 704);
    expectTransfer(false, [] {
        return upload(511u * 32u + 31u, uint8_t(1), GS_PSM_T4, 24, 24);
    }, 705);

    // Misaligned tiny upload at VRAM end: the block table stays on page 511.
    auto tail = [] {
        auto c = transfer(400, 511, 0);
        c.bitbltbuf.dbp = 511u * 32u + 31u;
        c.trxreg.rrw = 8;
        c.trxreg.rrh = 2;
        c.trxpos.dsax = 0;
        c.trxpos.dsay = 0;
        return c;
    };
    expectTransfer(true, tail, 701);
    expectTransfer(false, [tail] { auto c = tail(); c.trxpos.dsay = 8; return c; }, 701);
    // Z24/Z32 use the Z32 block table, not the CT32 table.
    expectTransfer(true, [tail] {
        auto c = tail();
        c.bitbltbuf.dpsm = GS_PSM_Z32;
        c.bitbltbuf.dbp = 511u * 32u + 5u;
        c.trxpos.dsay = 8;
        return c;
    }, 702);
    expectTransfer(false, [tail] {
        auto c = tail();
        c.bitbltbuf.dpsm = GS_PSM_Z32;
        c.bitbltbuf.dbp = 511u * 32u + 6u;
        c.trxpos.dsay = 8;
        return c;
    }, 702);

    // Writing destination page 200, inside the active source range 80..229,
    // invalidates the copy.
    GsProgressiveSourceTracker active;
    check(!active.observe(clearBatch(80), 10));
    check(!active.observe(sourceDrawBatch(80), 11));
    for (unsigned i = 0; i < 10; ++i)
        check(!active.observe(copyBatch(i, false, 80, 12), 12));
    active.observeTransfer(transfer(80, 200, 2), 12);
    for (unsigned i = 0; i < 10; ++i)
        check(!active.observe(copyBatch(i, true, 80, 12), 12));
    check(!presented(active, 12));

    // A pre-copy transfer into the source corrupts the pending clear/frame.
    GsProgressiveSourceTracker corrupt;
    check(!corrupt.observe(clearBatch(80), 10));
    check(!corrupt.observe(sourceDrawBatch(80), 11));
    corrupt.observeTransfer(transfer(200, 80, 0), 11);
    rejectedSequence(corrupt, 12, 80, 0);
    check(!presented(corrupt, 12));
}
}

int main() {
    positiveSpanningAndLateWrites();
    mostRecentDisplayOnly();
    failedPartialCopyDoesNotResurrectPrevious();
    spanningSourceAndDisjointUploads();
    traceClear2431Source2443Copy2444();
    disjointOffscreenDrawsAndAliasedSourceWrite();
    vPhaseConsistency();
    rejectsMalformedSequencesAndDisplay();
    differentDestStrips();
    scanMasks();
    resetTracker();
    transferOverlap();
}
