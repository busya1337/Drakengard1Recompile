"""Synthetic tests for the standalone, unintegrated VRAM ownership model."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS = r"""
#include "gs_vram_ownership.h"
#include <array>
#include <cassert>
#include <random>
using Model = drakengard::experimental::VramOwnership;
using Pages = Model::Pages;
constexpr unsigned N = 512, B = 8;
using Memory = std::array<unsigned, N * B>;
Pages range(unsigned start, unsigned count) {
    Pages p;
    for (unsigned i = 0; i < count; ++i) p.set((start+i)%N);
    return p;
}
void copyPages(Memory& dst, const Memory& src, const Pages& pages) {
    for (unsigned p = 0; p < N; ++p) if (pages[p])
        for (unsigned b = 0; b < B; ++b) dst[p*B+b] = src[p*B+b];
}
int main() {
    {
        Model m;
        Memory host{}, gpu{};
        Pages zero = range(0,1), one = range(1,1), two = range(2,1);
        auto first = m.beforeGpu({}, one);
        copyPages(gpu,host,first.upload);
        gpu[B] = 123;
        auto next = m.beforeGpu(zero | two, {});
        assert(next.upload == (zero | two));
        assert(!next.upload[1] && m.gpuNewer[1]);
        // A transfer spanning pages 0 through 2 would overwrite page 1.
        copyPages(gpu,host,next.upload);
        assert(gpu[B] == 123);
        copyPages(host,gpu,m.publishAll());
        assert(host[B] == 123);
    }
    {
        Model m;
        Memory host{}, gpu{};
        Pages page = range(10,1);
        auto first = m.beforeGpu(page, {});
        copyPages(gpu,host,first.upload);
        assert(m.beforeCpuAccess(page).none());
        host[10*B] = 42; // Partial CPU write after a GPU read.
        m.afterCpuWrite(page);
        auto next = m.beforeGpu(page, {});
        assert(next.upload == page && next.barrier); // Upload has WAR.
        copyPages(gpu,host,next.upload);
        assert(gpu[10*B] == 42);
    }
    {
        Model m;
        Pages wrap = range(511, 2), other = range(10, 1);
        assert(wrap[511] && wrap[0]);
        assert(!m.beforeGpu(wrap, {}).barrier);
        assert(!m.beforeGpu(other, {}).barrier);
        assert(m.beforeGpu({}, wrap).barrier); // WAR
        assert(m.beforeGpu(wrap, {}).barrier); // RAW
        assert(m.beforeGpu({}, wrap).barrier); // WAR
        assert(m.beforeGpu({}, wrap).barrier); // WAW
        assert(m.beforeCpuAccess(wrap) == wrap);
        m.afterCpuWrite(wrap);
        auto plan = m.beforeGpu(wrap, {});
        assert(plan.upload == wrap && plan.barrier);
        assert(m.publishAll().none());
    }
    Model m;
    Memory host{}, gpu{}, reference{};
    std::mt19937 rng(12345);
    for (unsigned step = 0; step < 12000; ++step) {
        unsigned start = rng()%N, count = 1+rng()%4;
        Pages p = range(start,count);
        unsigned address = start*B + rng()%B;
        unsigned op = rng()%6;
        if (op == 0 || op == 1) {
            copyPages(host,gpu,m.beforeCpuAccess(p));
            for (unsigned i = 0; i < N*B; ++i)
                if (p[i/B]) assert(host[i] == reference[i]);
            if (op == 1) {
                host[address] = reference[address] = rng();
                m.afterCpuWrite(p);
            }
        } else if (op == 2 || op == 3 || op == 4) {
            Pages reads = op == 3 ? range(rng()%N,2) : p;
            Pages writes = op == 2 ? Pages{} : p;
            auto plan = m.beforeGpu(reads,writes);
            copyPages(gpu,host,plan.upload);
            for (unsigned i = 0; i < N*B; ++i)
                if (reads[i/B]) assert(gpu[i] == reference[i]);
            if (op != 2) {
                unsigned value = rng();
                gpu[address] = reference[address] = value;
            }
        } else {
            // Retire backing and simulate reuse of the same host address.
            copyPages(host,gpu,m.publishAll());
            assert(host == reference);
            for (auto& v : host) v = rng();
            reference = host;
            m.resetAfterPublication();
        }
        assert((m.hostNewer & m.gpuNewer).none());
    }
    copyPages(host,gpu,m.publishAll());
    assert(host == reference);
}
"""


class OwnershipTests(unittest.TestCase):
    def test_shader_to_buffer_update_order(self):
        compiler = next((p for name in ("clang++", "g++", "c++") if (p := shutil.which(name))), None)
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        source = (ROOT / "native/runner/gs_gpu.h").read_text(encoding="utf-8")
        start = source.index("    void beforeBufferUpdate(")
        end = source.index("\n    }", start) + len("\n    }")
        method = source[start:end]
        harness = r"""
#include <cassert>
struct Device {
    bool dispatchNeedsBufferUpdateBarrier{};
    unsigned barriers{};
    void barrier(unsigned bits) { assert(bits == 0x2200); ++barriers; }
""" + method + r"""
};
int main() {
    Device d;
    d.beforeBufferUpdate(0); assert(d.barriers == 0);
    d.dispatchNeedsBufferUpdateBarrier = true; // Includes a prior submit.
    d.beforeBufferUpdate(0); assert(d.barriers == 1);
    d.beforeBufferUpdate(0); assert(d.barriers == 1);
    d.dispatchNeedsBufferUpdateBarrier = true;
    d.beforeBufferUpdate(0); assert(d.barriers == 2);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "update.cpp"
            exe = pathlib.Path(tmp) / "update.exe"
            cpp.write_text(harness, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
        uploads = source.index("auto applyUploads=")
        self.assertLess(source.index("beforeBufferUpdate(testMode)", uploads), source.index("update(ssbo,pos,len", uploads))
        self.assertIn("dispatchNeedsBufferUpdateBarrier=true;", source[source.index("dispatch((seg.maxX"):])

    def test_profile_accounting(self):
        compiler = next((p for name in ("clang++", "g++", "c++") if (p := shutil.which(name))), None)
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        source = (ROOT / "native/runner/gs_gpu.h").read_text(encoding="utf-8")
        start = source.index("struct OwnershipProfile {")
        end = source.index("inline OwnershipProfile ownershipProfile;", start)
        harness = r"""
#include <bitset>
#include <cstdint>
#include <iostream>
#include <cassert>
""" + source[start:end] + r"""
int main() {
    OwnershipProfile p;
    std::bitset<512> a, b;
    a.set(511); a.set(0); b.set(0); b.set(1);
    p.submitted(a);
    p.cpuAccess(b,false);
    assert(p.eagerPages == 2 && p.overlappingPages == 1);
    assert(p.hypotheticalDirty[511] && !p.hypotheticalDirty[0]);
    b.set();
    p.cpuAccess(b,true);
    assert(p.fullPublications == 1 && p.overlappingPages == 2);
    assert(p.hypotheticalDirty.none());
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "profile.cpp"
            exe = pathlib.Path(tmp) / "profile.exe"
            cpp.write_text(harness, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                            str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_synthetic_model(self):
        compiler = next((p for name in ("clang++", "g++", "c++") if (p := shutil.which(name))), None)
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "ownership.cpp"
            exe = pathlib.Path(tmp) / "ownership.exe"
            cpp.write_text(HARNESS, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                            "-I", str(ROOT / "native/runner"),
                            str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
