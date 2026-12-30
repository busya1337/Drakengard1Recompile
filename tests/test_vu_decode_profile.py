"""Verify VU decode profiling counters and raw pair comparisons."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class VuDecodeProfileTests(unittest.TestCase):
    def test_helpers(self):
        compiler = next((p for name in ('clang++', 'g++', 'c++') if (p := shutil.which(name))), None)
        if not compiler:
            self.skipTest('C++ compiler unavailable')
        header = (ROOT / 'native/runner/vu_decode_profile.h').as_posix()
        source = f'#include "{header}"\n' + r"""
#include <cassert>
using namespace drakengard;
int main() {
    uint32_t words[2] = {123, 456};
    auto code = reinterpret_cast<const uint8_t*>(words);
    assert(!vuPairChanged(code, 123, 456));
    assert(vuPairChanged(code, 124, 456));
    assert(vuPairChanged(code, 123, 457));
    { VuDecodeRebuildScope disabled(false, 10); }
    assert(vuDecodeSnapshot().rebuilds == 0);
    { VuDecodeRebuildScope cold(true, 2048); cold.cold = 2048; }
    { VuDecodeRebuildScope warm(true, 2048); warm.changed = 3; }
    const auto stats = vuDecodeSnapshot();
    assert(stats.rebuilds == 2 && stats.pairs == 4096);
    assert(stats.cold == 2048 && stats.changed == 3);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            cpp = pathlib.Path(directory) / 'profile.cpp'
            exe = pathlib.Path(directory) / 'profile.exe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([compiler, '-std=c++20', '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH',
                            str(cpp), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
