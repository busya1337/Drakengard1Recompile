"""Exercise sampled VU profiling without game data."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class VuHotProfileTests(unittest.TestCase):
    def test_sampling_and_snapshots(self):
        compiler = next((p for name in ('clang++', 'g++', 'c++') if (p := shutil.which(name))), None)
        if not compiler:
            self.skipTest('C++ compiler unavailable')
        header = (ROOT / 'native/runner/vu_hot_profile.h').as_posix()
        source = f'#include "{header}"\n' + r"""
#include <cassert>
#include <thread>
using namespace drakengard;
int main(int argc, char**) {
    const bool enabled = argc > 1;
    assert(vuHotProfiling() == enabled);
    auto before = vuHotSnapshot();
    {
        VuHotScope ignored(VuHotPhase::Commit, false);
    }
    assert(vuHotSnapshot().samples == before.samples);
    {
        VuHotScope outer(VuHotPhase::Commit); // First commit is sampled.
        // The first ready sample is on its 852nd invocation.
        for (unsigned i = 0; i <= vuHotPeriod - 173; ++i) {
            VuHotScope inner(VuHotPhase::Ready);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    auto first = vuHotSnapshot();
    assert(first.samples[0] == unsigned(enabled));
    assert(first.samples[1] == unsigned(enabled));
    for (unsigned i = 0; i < vuHotPeriod - 1; ++i) {
        VuHotScope scope(VuHotPhase::Commit);
    }
    assert(vuHotSnapshot().samples[0] == first.samples[0]);
    { VuHotScope next(VuHotPhase::Commit); }
    auto second = vuHotSnapshot();
    assert(second.samples[0] == 2 * unsigned(enabled));
    assert(first.samples[0] == unsigned(enabled)); // Snapshots are values.
    if (enabled) {
        assert(first.nanoseconds[0] > 0);
        assert(second.nanoseconds[0] >= first.nanoseconds[0]);
    } else {
        for (auto ns : second.nanoseconds) assert(ns == 0);
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            cpp = pathlib.Path(directory) / 'profile.cpp'
            exe = pathlib.Path(directory) / 'profile.exe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([compiler, '-std=c++20', str(cpp), '-o', str(exe)], check=True)
            env = os.environ.copy()
            env.pop('DRAKENGARD_PROFILE', None)
            env.pop('DRAKENGARD_VU_DECODE_PROFILE', None)
            subprocess.run([str(exe)], env=env, check=True)
            env.update(DRAKENGARD_PROFILE='1', DRAKENGARD_VU_DECODE_PROFILE='1')
            subprocess.run([str(exe), 'enabled'], env=env, check=True)
