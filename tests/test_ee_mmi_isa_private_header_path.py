import ctypes
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest

from run_ee_mmi_isa_test import force_include_options, include_dirs


def run_custom_path_probe(arguments):
    cmake, generator, make_program, compiler, compiler_id, config, platform, toolset = arguments
    with tempfile.TemporaryDirectory(prefix="mmi-private-header-") as directory:
        root = Path(directory)
        custom = root / "custom"
        custom_header = custom / "runtime/ps2_vu1.h"
        custom_header.parent.mkdir(parents=True)
        custom_header.write_text(
            "#ifndef PS2_VU1_H\n#define PS2_VU1_H\n"
            "#define MMI_CUSTOM_PRIVATE_HEADER 1\n#endif\n",
            encoding="utf-8",
        )
        upstream = root / "tools/ps2recomp/ps2xRuntime/include"
        (upstream / "runtime").mkdir(parents=True)
        (upstream / "ps2_runtime.h").write_text(
            '#include "runtime/ps2_vu1.h"\n', encoding="utf-8"
        )
        (upstream / "runtime/ps2_vu1.h").write_text(
            "#ifndef PS2_VU1_H\n#define PS2_VU1_H\n"
            '#error "upstream same-directory stale header was selected"\n#endif\n',
            encoding="utf-8",
        )
        decoy = root / "build/native/private_headers/runtime/ps2_vu1.h"
        decoy.parent.mkdir(parents=True)
        decoy.write_text('#error "stale default header was selected"\n', encoding="utf-8")
        source = root / "probe.cpp"
        source.write_text(
            '#include "ps2_runtime.h"\n'
            "#ifndef MMI_CUSTOM_PRIVATE_HEADER\n"
            '#error "custom private header was not selected"\n'
            "#endif\nint main() { return 0; }\n",
            encoding="utf-8",
        )
        include_options = force_include_options(custom, compiler_id)
        include_paths = " ".join(
            f'"{path.as_posix()}"' for path in include_dirs(custom, root)
        )
        force_options = " ".join(f'"{option}"' for option in include_options)
        cmake_lists = root / "CMakeLists.txt"
        cmake_lists.write_text(
            "cmake_minimum_required(VERSION 3.21)\n"
            "project(MmiPrivateHeaderProbe LANGUAGES CXX)\n"
            "add_executable(probe probe.cpp)\n"
            f"target_include_directories(probe BEFORE PRIVATE {include_paths})\n"
            f"target_compile_options(probe PRIVATE {force_options})\n"
            'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/probe-$<CONFIG>-path.txt" '
            'CONTENT "$<TARGET_FILE:probe>")\n',
            encoding="utf-8",
        )
        build = root / "cmake-build"
        command = [cmake, "-S", str(root), "-B", str(build), "-G", generator]
        if not generator.startswith("Visual Studio"):
            command.append(f"-DCMAKE_CXX_COMPILER={compiler}")
            if config:
                command.append(f"-DCMAKE_BUILD_TYPE={config}")
        if make_program:
            command.append(f"-DCMAKE_MAKE_PROGRAM={make_program}")
        if platform:
            command.extend(["-A", platform])
        if toolset:
            command.extend(["-T", toolset])
        subprocess.run(command, check=True, timeout=120, capture_output=True, text=True)
        build_command = [cmake, "--build", str(build), "--target", "probe"]
        if config:
            build_command.extend(["--config", config])
        built = subprocess.run(build_command, timeout=120, capture_output=True, text=True)
        if built.returncode:
            raise RuntimeError(f"CMake probe build failed:\n{built.stdout}\n{built.stderr}")
        executable = Path(
            (build / f"probe-{config or 'Release'}-path.txt").read_text(encoding="utf-8").strip()
        )
        subprocess.run([str(executable)], check=True, timeout=10)


class PrivateHeaderPathTests(unittest.TestCase):
    def test_module_imports_without_ctest_arguments(self):
        script = Path(__file__).resolve()
        code = (
            "import runpy, sys; from pathlib import Path; "
            "sys.path.insert(0, str(Path(sys.argv[1]).parent)); "
            "runpy.run_path(sys.argv[1], run_name='private_header_import_probe')"
        )
        subprocess.run(
            [sys.executable, "-c", code, str(script)],
            check=True, timeout=30, capture_output=True, text=True,
        )

    def test_requested_path_without_header_fails(self):
        with tempfile.TemporaryDirectory(prefix="mmi-private-header-missing-") as directory:
            with self.assertRaisesRegex(RuntimeError, "runtime/ps2_vu1.h"):
                include_dirs(Path(directory))


if __name__ == "__main__":
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    if len(sys.argv) != 9:
        raise SystemExit(
            "Usage: test_ee_mmi_isa_private_header_path.py "
            "<cmake> <generator> <make-program> <compiler> <compiler-id> "
            "<config> <platform> <toolset>"
        )
    run_custom_path_probe(sys.argv[1:])
    unittest.main(argv=[sys.argv[0]])
