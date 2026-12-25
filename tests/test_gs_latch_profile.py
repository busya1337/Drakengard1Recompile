"""Exercise opt-in phase helpers without a game image or graphics context."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class GsLatchProfileTests(unittest.TestCase):
    def test_helpers(self):
        compiler = next((p for name in ('clang++', 'g++', 'c++') if (p := shutil.which(name))), None)
        if not compiler:
            self.skipTest('C++ compiler unavailable')
        header = (ROOT / 'native/runner/native_phase_time.h').as_posix()
        source = f'#include "{header}"\n' + r"""
#include <cassert>
using namespace drakengard;
int main() {
    std::mutex mutex;
    bool called = false;
    {
        GsLatchLock lock(mutex, GsLatchPhase::StateWait);
        assert(measureGsLatchCall(GsLatchPhase::Scanout, [&] { called = true; return 42; }) == 42);
    }
    assert(called);
    for (auto n : gsLatchSnapshot()) assert(n == 0);
    measureNativePhases.store(true);
    measureGsLatchCall(GsLatchPhase::SnapshotCopy, [&] { called = false; });
    assert(!called);
    for (auto n : gsLatchSnapshot()) assert(n >= 0);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            cpp = pathlib.Path(directory) / 'profile.cpp'
            exe = pathlib.Path(directory) / 'profile.exe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([compiler, '-std=c++20', '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH',
                            str(cpp), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
