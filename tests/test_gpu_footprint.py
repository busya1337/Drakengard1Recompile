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
#include <array>
#include <cstdint>
#include <cassert>
#include <random>
using U = uint32_t;
using Command = std::array<U, 320>;
FOOTPRINT
HAZARDS
PAGES
int main() {
    {
        // GS Z32 uses page-aligned bases. Test depth-to-depth and simultaneous
        // color/depth aliases, including both submission orders.
        for (U zt = 0; zt < 4; ++zt) for (U masked : {0u, 1u})
            for (bool colorAlias : {false, true}) for (bool reverse : {false, true}) {
                Command a{}, b{};
                a[2] = 100 * 32; a[3] = 1; a[6] = 511 * 32;
                a[7] = 48; a[8] = zt << 17; a[11] = masked;
                b[2] = (colorAlias ? 100 : 200) * 32; b[3] = 1;
                b[6] = 511 * 32; b[7] = 48;
                // b reads depth even if a has no depth access.
                b[8] = 2u << 17; b[11] = 1;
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
                a[7] = 48; a[8] = zt << 17; a[11] = masked;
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
                a[8] = zt << 17; a[11] = masked;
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
        Footprint region;
        region.command(c);
        assert(region.bits[30 + 7]);
        c[15] = 0;
        Footprint invalid;
        invalid.command(c);
        assert(invalid.bits.all());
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
        access_end = source.index("struct DispatchAccessProfile {", access_start)
        hazard_start = source.index("struct DispatchHazards {")
        hazard_end = source.index("inline bool dispatchRwBarriersEnabled()", hazard_start)
        pages_start = source.index("struct Pages {")
        pages_end = source.index("void (*update)", pages_start)
        harness = HARNESS.replace("FOOTPRINT", source[start:end]).replace(
            "HAZARDS", source[access_start:access_end] + source[hazard_start:hazard_end]
        ).replace("PAGES", source[pages_start:pages_end])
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
