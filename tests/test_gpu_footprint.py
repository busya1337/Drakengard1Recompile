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
int main() {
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
                result = subprocess.run([candidate, "-std=c++20", str(src), "-o", str(exe)],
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
        harness = HARNESS.replace("FOOTPRINT", source[start:end])
        with tempfile.TemporaryDirectory() as directory:
            directory = pathlib.Path(directory)
            cpp = directory / "footprint.cpp"
            exe = directory / "footprint.exe"
            cpp.write_text(harness, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()