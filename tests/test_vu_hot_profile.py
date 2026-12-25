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
#include <numeric>
using namespace drakengard;
int main(int argc, char**) {
    const bool enabled = argc > 1;
    assert(vuHotProfiling() == enabled);
    auto before = vuHotSnapshot();
    {
        VuHotScope ignored(VuHotPhase::Commit, false);
    }
    assert(vuHotSnapshot().samples == before.samples);
    uint32_t seed = 0x9e3779b9u;
    unsigned samples = 0;
    std::array<unsigned, 8> lanes{};
    for (unsigned i = 0; i < 1024 * 1024; ++i) {
        if (vuHotSample(seed)) { ++samples; ++lanes[i % lanes.size()]; }
    }
    assert(samples > 800 && samples < 1250);
    for (auto count : lanes) assert(count > 70 && count < 190);
    assert(vuUpperOpcode(0x2au) == 0x2au);
    assert(vuUpperOpcode(0x3fu) == 67u);
    assert(vuLowerOpcode(0x12u << 25) == 0x12u);
    assert(vuLowerOpcode((0x40u << 25) | 0x20u) == 160u);
    assert(vuLowerOpcode((0x40u << 25) | 0x3fu) == 195u);
    for (unsigned funct = 0x3cu; funct <= 0x3fu; ++funct)
        assert(vuLowerOpcode((0x40u << 25) | funct) == 192u + (funct & 3u));
    assert(vuLowerOpcode(0u) == 320u);
    assert(vuLowerOpcode(0x8000033cu) == 321u);
    assert(vuLowerOpcode(1u) == 0u);
    assert(vuOpcodeProfiling() == (argc > 2));
    for (unsigned i = 0; i < 1024 * 1024; ++i) {
        VuHotScope upper(VuHotPhase::Upper, true, 0x2au);
        VuHotScope lower(VuHotPhase::Lower, true, (0x40u << 25) | 0x20u);
    }
    auto second = vuHotSnapshot();
    const auto opcodes = vuOpcodeSnapshot();
    if (vuOpcodeProfiling()) {
        assert(opcodes.samples[0][42] == second.samples[2]);
        assert(opcodes.samples[1][160] == second.samples[3]);
        assert(opcodes.nanoseconds[0][42] == second.nanoseconds[2]);
        assert(opcodes.nanoseconds[1][160] == second.nanoseconds[3]);
    } else {
        assert(opcodes.samples[0][42] == 0 && opcodes.samples[1][160] == 0);
    }
    if (enabled) {
        assert(second.samples[2] > 800 && second.samples[3] > 800);
        assert(second.nanoseconds[2] > 0 && second.nanoseconds[3] > 0);
    } else {
        for (auto ns : second.nanoseconds) assert(ns == 0);
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            cpp = pathlib.Path(directory) / 'profile.cpp'
            exe = pathlib.Path(directory) / 'profile.exe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([compiler, '-std=c++20', '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH',
                            str(cpp), '-o', str(exe)], check=True)
            env = os.environ.copy()
            env.pop('DRAKENGARD_PROFILE', None)
            env.pop('DRAKENGARD_VU_DECODE_PROFILE', None)
            env.pop('DRAKENGARD_VU_OPCODE_PROFILE', None)
            subprocess.run([str(exe)], env=env, check=True)
            env.update(DRAKENGARD_PROFILE='1', DRAKENGARD_VU_DECODE_PROFILE='1')
            subprocess.run([str(exe), 'enabled'], env=env, check=True)
            env['DRAKENGARD_VU_OPCODE_PROFILE'] = '1'
            subprocess.run([str(exe), 'enabled', 'opcodes'], env=env, check=True)
