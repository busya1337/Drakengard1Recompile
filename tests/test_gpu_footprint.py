"""Exercise the production footprint implementation without OpenGL or game data."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <bitset>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cassert>
#include <initializer_list>
#include <random>
using U = uint32_t;
using Command = std::array<U, 320>;
FOOTPRINT
TARGETPAGES
ACCESS
HAZARDS
PAGES
int main() {
    {
        // Test the production planner's distinct FB-write/depth-read sets.
        for (U fp : {2u, 1u, 0u}) for (U zp : {50u, 49u, 48u}) {
            Command a{}, b{};
            a[3] = b[3] = 1;
            a[0] = a[30] = 0; a[1] = a[31] = 0;
            a[2] = 0; a[4] = fp; a[6] = 0; a[7] = zp;
            a[8] = 1u << 17; a[11] = 1; // FB write only.
            b[0] = b[30] = 32; b[1] = b[31] = 16;
            b[2] = 0; b[4] = fp; b[6] = 0; b[7] = zp;
            b[8] = 2u << 17; b[11] = 1; // Depth read only.
            DispatchTargetPages aa(a), bb(b);
            assert((aa.fbWrite & bb.depthRead).any());
            assert(DispatchHazards::crossFramebufferDepthConflict(
                aa.fbWrite, aa.depthRead, bb.fbWrite, bb.depthRead));

            Command reverseA = b, reverseB = a;
            DispatchTargetPages ra(reverseA), rb(reverseB);
            assert(DispatchHazards::crossFramebufferDepthConflict(
                ra.fbWrite, ra.depthRead, rb.fbWrite, rb.depthRead));

            Command disjoint = b;
            disjoint[0] = disjoint[30] = 128;
            disjoint[1] = disjoint[31] = 128;
            DispatchTargetPages dd(disjoint);
            assert(!DispatchHazards::crossFramebufferDepthConflict(
                aa.fbWrite, aa.depthRead, dd.fbWrite, dd.depthRead));
        }
    }
    {
        // Same-FB writes without depth reads do not trigger cross ordering.
        Command a{}, b{};
        a[3] = b[3] = 1; a[2] = b[2] = 0;
        a[6] = b[6] = 0; a[7] = b[7] = 48;
        a[8] = b[8] = 1u << 17; a[11] = b[11] = 1;
        DispatchTargetPages aa(a), bb(b);
        assert((aa.fbWrite & bb.fbWrite).any());
        assert(aa.depthRead.none() && bb.depthRead.none());
        assert(!DispatchHazards::crossFramebufferDepthConflict(
            aa.fbWrite, aa.depthRead, bb.fbWrite, bb.depthRead));
    }
    {
        // A disjoint middle command must not erase an earlier framebuffer access.
        Command a{}, b{}, c{};
        a[3] = b[3] = c[3] = 1;
        a[0] = a[30] = 0; a[1] = a[31] = 0;
        b[0] = b[30] = 128; b[1] = b[31] = 0;
        c[0] = c[30] = 32; c[1] = c[31] = 16;
        a[2] = b[2] = c[2] = 0;
        a[4] = b[4] = c[4] = 0;
        a[6] = b[6] = c[6] = 0;
        a[7] = b[7] = c[7] = 48;
        a[8] = b[8] = 1u << 17; a[11] = b[11] = 1;
        c[8] = 2u << 17; c[11] = 1;
        DispatchTargetPages aa(a), bb(b), cc(c);
        auto fbWrites = aa.fbWrite;
        auto depthReads = aa.depthRead;
        assert(!DispatchHazards::crossFramebufferDepthConflict(
            fbWrites, depthReads, bb.fbWrite, bb.depthRead));
        fbWrites |= bb.fbWrite;
        depthReads |= bb.depthRead;
        assert(DispatchHazards::crossFramebufferDepthConflict(
            fbWrites, depthReads, cc.fbWrite, cc.depthRead));
    }
    {
        // ZTST ALWAYS plus ZMSK has no depth access; ZTE is deliberately absent.
        Command a{}, b{};
        a[3] = b[3] = 1; a[2] = b[2] = 0; a[4] = b[4] = 0;
        b[0] = b[30] = 128;
        a[6] = b[6] = 0; a[7] = b[7] = 48;
        a[8] = b[8] = 1u << 17; a[11] = b[11] = 1;
        b[8] = 2u << 17; b[11] = 1;
        DispatchTargetPages aa(a), bb(b);
        assert(aa.depthRead.none());
        assert(!DispatchHazards::crossFramebufferDepthConflict(
            aa.fbWrite, aa.depthRead, bb.fbWrite, bb.depthRead));
        // Baseline engine semantics classify raw ZTST=GEQUAL as a depth read even if ZTE=0.
        b[8] = 2u << 17;
        assert(DispatchTargetPages(b).depthRead.any());
    }
    {
        // Page carry and VRAM wrap must retain both page 511 and page zero.
        Command a{}, b{};
        a[0] = a[30] = 0; a[1] = a[31] = 0;
        b[0] = b[30] = 32; b[1] = b[31] = 16;
        a[2] = b[2] = 511u * 32u + 1u; a[3] = b[3] = 1;
        a[4] = b[4] = 0; a[6] = b[6] = 511u * 32u + 1u;
        a[11] = 1;
        b[7] = 48; b[8] = 2u << 17; b[11] = 1;
        DispatchTargetPages aa(a), bb(b);
        assert(aa.fbWrite[511] && aa.fbWrite[0]);
        assert(DispatchHazards::crossFramebufferDepthConflict(
            aa.fbWrite, aa.depthRead, bb.fbWrite, bb.depthRead));
    }
    {
        // GS Z32 uses page-aligned bases. Test depth-to-depth and simultaneous
        // color/depth aliases, including both submission orders.
        for (U zt = 0; zt < 4; ++zt) for (U masked : {0u, 1u})
            for (bool colorAlias : {false, true}) for (bool reverse : {false, true}) {
                Command a{}, b{};
                a[2] = 100 * 32; a[3] = 1; a[6] = 511 * 32;
                a[7] = 48; a[8] = (1u << 16) | (zt << 17); a[11] = masked;
                b[2] = (colorAlias ? 100 : 200) * 32; b[3] = 1;
                b[6] = 511 * 32; b[7] = 48;
                // b reads depth even if a has no depth access.
                b[8] = (1u << 16) | (2u << 17); b[11] = 1;
                DispatchHazards h;
                assert(!h.before(reverse ? b : a));
                assert(h.before(reverse ? a : b) == (colorAlias || !masked || zt >= 2));
            }
    }
    {
        // Cross-alias color and depth in both directions. The second depth
        // is masked and untested so only the first depth may be accessed.
        for (U zt = 0; zt < 4; ++zt) for (U masked : {0u, 1u})
            for (bool reverse : {false, true}) {
                Command a{}, b{};
                a[2] = 100 * 32; a[3] = 1; a[6] = 200 * 32;
                a[7] = 48; a[8] = (1u << 16) | (zt << 17); a[11] = masked;
                b[2] = 200 * 32; b[3] = 1; b[6] = 100 * 32;
                b[7] = 48; b[11] = 1;
                DispatchHazards h;
                assert(!h.before(reverse ? b : a));
                assert(h.before(reverse ? a : b) == (!masked || zt >= 2));
            }
    }
    {
        // Only the first command's depth aliases the second command's color
        // or texture. Exercise both submission orders and VRAM wraparound.
        for (U zt = 0; zt < 4; ++zt) for (U masked : {0u, 1u})
            for (bool texture : {false, true}) for (bool reverse : {false, true}) {
                Command a{}, b{};
                a[2] = 100 * 32; a[3] = 1; a[6] = 511 * 32 + 1;
                a[8] = (1u << 16) | (zt << 17); a[11] = masked;
                b[2] = (texture ? 200 : 0) * 32; b[3] = 1;
                b[6] = 300 * 32; b[11] = 1;
                if (texture) {
                    b[12] = 0; b[13] = 1; b[15] = 64; b[16] = 32; b[26] = 1;
                }
                Footprint ownership;
                ownership.command(a);
                assert(ownership.bits[511] && ownership.bits[0]);
                DispatchHazards h;
                assert(!h.before(reverse ? b : a));
                assert(h.before(reverse ? a : b) == (!masked || zt >= 2));
            }
    }
    {
        DispatchHazards h;
        Command a{}, b{}, c{};
        a[2] = 511 * 32; a[3] = 1; a[6] = 100 * 32;
        b[2] = 10 * 32; b[3] = 1; b[6] = 110 * 32;
        c[2] = 20 * 32; c[3] = 1; c[6] = 120 * 32;
        c[12] = 16383; c[13] = 1; c[15] = 64; c[16] = 32; c[26] = 1;
        Footprint texture;
        texture.rectangle(c[12], c[13], c[14], 0, 0, 63, 31);
        assert(texture.bits[511] && texture.bits[0]);
        unsigned barriers = 0;
        if (h.before(a)) ++barriers;
        if (h.before(b)) ++barriers;
        assert(barriers == 0);
        if (h.before(c)) ++barriers;
        assert(barriers == 1);
    }
    {
        Pages pages;
        pages.bits.set(0); pages.bits.set(2);
        unsigned uploads = 0, readbacks = 0;
        assert(pages.each([&](U pos, U len) {
            assert(pos == 0 && len == 3 * 8192);
            ++uploads;
        }, 1) == 3 * 8192);
        assert(pages.each([&](U pos, U len) {
            assert(pos == (readbacks == 0 ? 0u : 2u * 8192));
            assert(len == 8192);
            ++readbacks;
        }) == 2 * 8192);
        assert(uploads == 1 && readbacks == 2);
    }
    {
        Pages pages;
        pages.bits.set(0); pages.bits.set(2); pages.bits.set(5); pages.bits.set(511);
        unsigned calls = 0;
        auto exact = pages.each([&](U pos, U len) {
            assert(len == 8192);
            assert(pos / 8192 == (calls == 0 ? 0u : calls == 1 ? 2u : calls == 2 ? 5u : 511u));
            ++calls;
        });
        assert(calls == 4 && exact == 4 * 8192);
        calls = 0;
        auto merged = pages.each([&](U pos, U len) {
            if (calls == 0) { assert(pos == 0 && len == 3 * 8192); }
            else { assert(pos == (calls == 1 ? 5u : 511u) * 8192 && len == 8192); }
            ++calls;
        }, 1);
        assert(calls == 3 && merged == 5 * 8192);
    }
    {
        DispatchHazards h;
        Command a{}, b{}, c{};
        a[3] = b[3] = c[3] = 1;
        a[6] = 32 * 100;
        b[2] = 32 * 10; b[6] = 32 * 110;
        c[2] = 32 * 10; c[6] = 32 * 120;
        assert(!h.before(a));
        assert(!h.before(b));
        assert(h.before(c));
        // The barrier clears earlier accesses, while retaining this command.
        assert(!h.before(a));
        assert(h.before(c));
    }
    {
        // A later framebuffer or depth write must not race an earlier texture read.
        std::bitset<512> writes, textureReads, nextTextureReads, nextWrites;
        writes.set(10); textureReads.set(20);
        nextWrites.set(20);
        assert(DispatchHazards::textureConflict(writes, textureReads, nextTextureReads, nextWrites));
        nextWrites.reset(); nextTextureReads.set(10);
        assert(DispatchHazards::textureConflict(writes, textureReads, nextTextureReads, nextWrites));
        nextTextureReads.reset(); nextTextureReads.set(20); nextWrites.set(30);
        assert(!DispatchHazards::textureConflict(writes, textureReads, nextTextureReads, nextWrites));
    }
    {
        Footprint a, b;
        a.rectangle(0, 4, 0, 0, 0, 63, 31);
        b.rectangle(0, 4, 0, 64, 0, 127, 31);
        assert(a.bits.count() == 1 && b.bits.count() == 1);
        assert((a.bits & b.bits).none());
        b.rectangle(0, 4, 0, 63, 31, 64, 32);
        assert((a.bits & b.bits).any());
    }
    {
        Footprint a;
        a.rectangle(511 * 32 + 1, 1, 0, 0, 0, 0, 0);
        assert(a.bits[511] && a.bits[0]);
        for (U p : {3u, 15u, 21u, 63u, 255u}) {
            Footprint unknown;
            unknown.rectangle(0, 1, p, 0, 0, 0, 0);
            assert(unknown.bits.all());
        }
    }
    {
        Command c{};
        c[2] = 32 * 10; c[3] = 1; c[4] = 0;
        c[6] = 32 * 20; c[7] = 48;
        c[12] = 32 * 30; c[13] = 2; c[14] = 19;
        c[15] = 128; c[16] = 64; c[26] = 1;
        Footprint f;
        f.command(c);
        assert(f.bits[10] && f.bits[20] && f.bits[30]);
        assert(!f.bits[40]);
        c[17] = 2;
        c[18] = 64; c[19] = 128;
        Footprint region;
        region.command(c);
        assert(region.bits[30] && region.bits[31]);
        assert(!region.bits[32]);
        c[18] = 100; c[19] = 20;
        Footprint inverted;
        inverted.texture(c);
        assert(inverted.bits[30] && !inverted.bits[31]);
        c[15] = 0;
        Footprint invalid;
        invalid.texture(c);
        assert(invalid.bits.all());
    }
    {
        auto configure = [](Command& c, U modeU, U modeV) {
            c[12] = 100 * 32; c[13] = 4; c[14] = 0;
            c[15] = 256; c[16] = 128;
            c[17] = modeU | (modeV << 2);
            c[18] = 95; c[19] = 160; c[20] = 55; c[21] = 96;
            c[26] = 1;
        };
        auto wrapped = [](int x, int n, U mode, int lo, int hi) {
            if (mode == 0) return x & (n - 1);
            if (mode == 1) return std::max(0, std::min(n - 1, x));
            if (mode == 2) return std::max(lo, std::min(std::max(lo, hi), x));
            return (x & lo) | hi;
        };
        bool sawReduction = false;
        std::bitset<512> repeatOffsetPages, clampPages;
        for (U modeU = 0; modeU < 4; ++modeU)
            for (U modeV = 0; modeV < 4; ++modeV) {
                Command c{};
                configure(c, modeU, modeV);
                Footprint actual, legacy;
                actual.texture(c);
                legacy.rectangle(c[12], c[13], c[14], 0, 0,
                    modeU < 2 ? c[15] - 1 : 1023,
                    modeV < 2 ? c[16] - 1 : 1023);
                assert((actual.bits & ~legacy.bits).none());
                sawReduction |= actual.bits != legacy.bits;
                DispatchAccess access(c);
                assert((actual.bits & ~access.reads.bits).none());
                Pages pages;
                pages.texture(c);
                assert(pages.bits == actual.bits);
                if(modeU==3&&modeV==3)repeatOffsetPages=actual.bits;
                if(modeU==1&&modeV==1)clampPages=actual.bits;
                for (int v = -300; v <= 300; ++v)
                    for (int u = -300; u <= 300; ++u) {
                        const int x = wrapped(u, 256, modeU, 95, 160);
                        const int y = wrapped(v, 128, modeV, 55, 96);
                        const U page = (c[12] >> 5) + U(y / 32) * 4 + U(x / 64);
                        assert(actual.bits[page & 511u]);
                    }
            }
        assert(sawReduction);
        assert((repeatOffsetPages ^ clampPages).any());
    }
    {
        Command c{};
        c[12] = 16383; c[13] = 2; c[14] = 0;
        c[15] = 64; c[16] = 32; c[17] = 2; c[26] = 1;
        c[18] = 64; c[19] = 128;
        Footprint outside;
        outside.texture(c);
        assert(outside.bits[0] && outside.bits[1] && outside.bits[2]);
        c[18] = 0; c[19] = 64;
        Footprint spill;
        spill.texture(c);
        assert(spill.bits[511] && spill.bits[0] && spill.bits[1]);
        c[17] = 3; c[18] = 127; c[19] = 80;
        Footprint mode3Outside;
        mode3Outside.texture(c);
        assert(mode3Outside.bits[0] && mode3Outside.bits[1]);
        c[16] = 0;
        Footprint zeroHeight;
        zeroHeight.texture(c);
        assert(zeroHeight.bits.all());
        c[15] = 64; c[16] = 32;
        c[14] = 255;
        Footprint unknown;
        unknown.texture(c);
        assert(unknown.bits.all());
    }
    // Independent page-grid oracle over every pixel in small rectangles.
    // The entire in-page address range is considered to exercise base carry.
    std::mt19937 rng(12345);
    for (U p : {0u, 1u, 2u, 10u, 19u, 20u, 27u, 36u, 44u, 48u, 49u, 50u, 58u}) {
        U w = (p == 19 || p == 20) ? 128 : 64;
        U h = p == 20 ? 128 : (p == 19 || p == 2 || p == 10 || p == 50 || p == 58) ? 64 : 32;
        for (int i = 0; i < 80; ++i) {
            U base = rng() % 16384, bw = 1 + rng() % 8;
            U x = rng() % 256, y = rng() % 256;
            U right = x + rng() % 20, bottom = y + rng() % 20;
            Footprint f;
            f.rectangle(base, bw, p, x, y, right, bottom);
            for (U yy = y; yy <= bottom; ++yy)
                for (U xx = x; xx <= right; ++xx) {
                    U page = (base >> 5) + (yy / h) * (bw * 64 / w) + xx / w;
                    assert(f.bits[page & 511]);
                    if (base & 31) assert(f.bits[(page + 1) & 511]);
                }
        }
    }
    Footprint huge;
    huge.rectangle(0, 1, 0, 0, 0, 1, 20000);
    assert(huge.bits.all());
}
"""


def find_compiler():
    configured = os.environ.get("DRAKENGARD_TEST_CXX")
    candidates = [configured] if configured else [shutil.which(n) for n in ("clang++", "g++", "c++")]
    probe = "#include <bitset>\n#include <cstdint>\nint main() { std::bitset<8> b; return int(b.count()); }\n"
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


class GpuFootprintTests(unittest.TestCase):
    def test_production_footprint(self):
        compiler = find_compiler()
        if compiler is None:
            self.skipTest("No compatible C++ compiler available")
        source = (ROOT / "native/runner/gs_gpu.h").read_text(encoding="utf-8")
        start = source.index("struct Footprint {")
        end = source.index("inline Footprint pendingFootprint;", start)
        access_start = source.index("struct DispatchAccess {")
        target_start = source.index("struct DispatchTargetPages {")
        target_end = source.index("struct DispatchAccessProfile {", target_start)
        access_end = target_start
        hazard_start = source.index("struct DispatchHazards {")
        hazard_end = source.index("inline bool dispatchRwBarriersEnabled()", hazard_start)
        pages_start = source.index("struct Pages {")
        pages_end = source.index("void (*update)", pages_start)
        harness = HARNESS.replace("FOOTPRINT", source[start:end]).replace(
            "TARGETPAGES", source[target_start:target_end]
        ).replace(
            "HAZARDS", source[hazard_start:hazard_end]
        ).replace("ACCESS", source[access_start:access_end]).replace(
            "PAGES", source[pages_start:pages_end])
        with tempfile.TemporaryDirectory() as directory:
            directory = pathlib.Path(directory)
            cpp = directory / "footprint.cpp"
            exe = directory / "footprint.exe"
            cpp.write_text(harness, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                            str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
