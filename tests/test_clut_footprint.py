"""Exercise the actual page tracker and CLUT gate with a standalone C++ harness."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNNER = ROOT / "native" / "runner"


def compiler():
    configured = os.environ.get("DRAKENGARD_TEST_CXX")
    if configured:
        return configured
    found = shutil.which("clang++") or shutil.which("g++")
    if found:
        return found
    bundled = ROOT.parent / "repo/toolchain/llvm-mingw/llvm-mingw-20261104-ucrt-x86_64/bin/clang++.exe"
    return str(bundled) if bundled.is_file() else None


class ClutFootprint(unittest.TestCase):
    def test_gate(self):
        cxx = compiler()
        if not cxx:
            self.skipTest("C++ compiler unavailable")
        gpu = (RUNNER / "gs_gpu.h").read_text(encoding="utf-8")
        bridge = (RUNNER / "gs_gpu_bridge.h").read_text(encoding="utf-8")
        footprint = gpu[gpu.index(" struct Footprint {"):gpu.index(" inline Footprint pendingFootprint;")]
        profile = gpu[gpu.index(" inline bool ownershipProfileEnabled()"):gpu.index(" struct Device {")]
        gate = bridge[bridge.index("    template<class Tex, class Clut>"):bridge.index("    // Host uploads")]
        source = r"""
#include <algorithm>
#include <atomic>
#include <bitset>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string_view>
using U = uint32_t;
using Command = uint32_t[320];
namespace gpu_detail {
""" + footprint + r"""
inline Footprint pendingFootprint;
""" + profile + r"""
}
struct Bridge {
    std::mutex queue;
    std::atomic<const void*> owner{};
    const void* profileOwner{};
    int drains{};
    void drain(const char* reason) {
        assert(std::string_view(reason) == "LoadClutImmediate");
        ++drains;
        owner.store(nullptr);
    }
""" + gate + r"""
};
struct Tex { U csm, cbp, cpsm; };
struct Clut { U cou, cov, cbw; };
int main() {
    Bridge b;
    b.profileOwner = &b;
    Clut c{0,0,1};
    auto check = [&](Tex t, Clut cl, U page, bool conflict) {
        gpu_detail::pendingFootprint.bits.reset();
        gpu_detail::pendingFootprint.bits.set(page);
        b.owner.store(&b);
        int before = b.drains;
        b.beforeClut(&b,t,cl);
        assert((b.drains != before) == conflict);
    };
    // CSM1 16x16, 32-bit and 16-bit. Nonaligned block bases can cross pages.
    check({0,0,0},c,0,true);
    check({0,0,0},c,7,false);
    check({0,31,0},c,1,true);
    check({0,0,2},c,0,true);
    // CSM2 starts at COU*16 and COV and covers up to 256 entries.
    check({1,0,0},{4,32,2},3,true);
    check({1,0,0},{4,32,2},2,false);
    check({1,0,2},{0,64,3},3,true);
    check({1,0,0},{0,0,0},3,true);
    // VRAM wraps at 512 pages.
    check({1,511*32,0},{4,0,1},0,true);
    // Unknown formats must conservatively conflict.
    check({0,0,63},c,300,true);
    check({1,0,63},c,300,true);
    gpu_detail::pendingFootprint.bits.set();
    b.owner.store(nullptr);
    int before = b.drains;
    b.beforeClut(&b,Tex{0,0,0},c);
    assert(b.drains == before);
    if (gpu_detail::ownershipProfileEnabled()) {
        assert(gpu_detail::ownershipProfile.cpuAccesses == 12);
        assert(gpu_detail::ownershipProfile.fullPublications == 0);
    } else {
        assert(gpu_detail::ownershipProfile.cpuAccesses == 0);
        assert(gpu_detail::ownershipProfile.overlappingPages == 0);
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "clut.cpp"
            exe = Path(tmp) / "clut.exe"
            src.write_text(source, encoding="utf-8")
            subprocess.run([cxx, "-std=c++17", str(src), "-o", str(exe)], check=True)
            env = os.environ.copy()
            env["PATH"] = str(Path(cxx).resolve().parent) + os.pathsep + env.get("PATH", "")
            for enabled in ("0", "1"):
                env["DRAKENGARD_GS_OWNERSHIP_PROFILE"] = enabled
                subprocess.run([str(exe)], check=True, env=env)


if __name__ == "__main__":
    unittest.main()
