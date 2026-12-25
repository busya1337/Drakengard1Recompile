"""Verify bounded hot-path trace sampling without game data."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class TraceSamplingTests(unittest.TestCase):
    def test_samples_and_full_trace(self):
        compiler = next((p for name in ('clang++', 'g++', 'c++') if (p := shutil.which(name))), None)
        if not compiler:
            self.skipTest('C++ compiler unavailable')
        header = (ROOT / 'native/iop_probe/trace_sampling.h').as_posix()
        source = f'#include "{header}"\n' + r'''
#include <cassert>
int main() {
    std::atomic<uint64_t> sampled{}, full{};
    for (unsigned n = 1; n <= 1024; ++n) {
        assert(traceSample(sampled, false) == (n <= 8 || (n & (n - 1)) == 0));
        assert(traceSample(full, true));
    }
    assert(sampled == 1024 && full == 1024);
}
'''
        with tempfile.TemporaryDirectory() as directory:
            cpp = pathlib.Path(directory) / 'sample.cpp'
            exe = pathlib.Path(directory) / 'sample.exe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([compiler, '-std=c++20', '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH',
                            str(cpp), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
