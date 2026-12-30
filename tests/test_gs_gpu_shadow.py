"""Synthetic GL-buffer shadow bookkeeping checks without OpenGL."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]

HARNESS = r"""
#include "gs_gpu_shadow.h"
#include <cassert>
using namespace drakengard::gpu_detail;
int main() {
    constexpr unsigned B = GpuUploadShadow::pageBytes;
    std::vector<uint8_t> host(B*512), other(B*512), gl(B*512);
    GpuUploadShadow s(true);
    GpuUploadShadow::Pages pages;
    pages.set(0); pages.set(2);
    assert(s.changed(pages,host.data()) == pages);
    // A merged upload records its intervening page too.
    host[B] = 17;
    std::memcpy(gl.data(),host.data(),3*B);
    s.record(0,3*B,host.data());
    assert(s.changed(pages,host.data()).none());
    GpuUploadShadow::Pages gap; gap.set(1);
    assert(s.changed(gap,host.data()).none());
    host[2*B] = 42;
    auto changed = s.changed(pages,host.data());
    assert(changed.count() == 1 && changed[2]);
    // A different host pointer can contain identical or different bytes.
    other = host;
    assert(s.changed(gap,other.data()).none());
    other[B] = 99;
    assert(s.changed(gap,other.data())[1]);
    // GPU write invalidates the page until synchronous readback records it.
    s.invalidate(gap);
    assert(s.changed(gap,host.data())[1]);
    gl[B] = 33;
    std::memcpy(host.data()+B,gl.data()+B,B);
    s.record(B,B,host.data());
    assert(s.changed(gap,host.data()).none());
    // Buffer recreation or failure invalidates every cached page.
    s.invalidateAll();
    assert(s.changed(pages,host.data()) == pages);
    s.record(1,B,host.data());
    assert(s.valid.none());
    GpuUploadShadow off(false);
    assert(off.changed(pages,host.data()) == pages);
}
"""


class ShadowTests(unittest.TestCase):
    def test_bookkeeping(self):
        compiler = next((p for name in ("clang++", "g++", "c++") if (p := shutil.which(name))), None)
        if compiler is None:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            cpp = pathlib.Path(tmp) / "shadow.cpp"
            exe = pathlib.Path(tmp) / "shadow.exe"
            cpp.write_text(HARNESS, encoding="utf-8")
            subprocess.run([compiler, "-std=c++20", "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                            "-I", str(ROOT / "native/runner"),
                            str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
