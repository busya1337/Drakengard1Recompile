import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
GRAPHICS_CMAKE = ROOT / "native/runner/cmake/graphics.cmake"
UPSTREAM_CPP = ROOT / "tools/ps2recomp/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp"
UPSTREAM_HEADER = ROOT / "tools/ps2recomp/ps2xRuntime/include/runtime/gs/gs_texture_page_cache.h"


class GraphicsTlsAlignmentTests(unittest.TestCase):
    def test_overlay_pins_aligned_allocation_before_present_patches(self):
        cmake = GRAPHICS_CMAKE.read_text(encoding="utf-8")
        for contract in ("GS <memory> include", "GS scanout backend aligned allocation"):
            self.assertEqual(cmake.count(f'"{contract}"'), 1)

        include_patch = cmake.index('"GS <memory> include"')
        measured_assignment = cmake.index("graphics_clut_measured", cmake.index("file(READ"))
        self.assertLess(include_patch, measured_assignment)

        tls_patch = cmake.index('"GS scanout backend aligned allocation"')
        self.assertLess(tls_patch, cmake.index('"    snapshotBackend.Initialize(snapshot.data()'))
        self.assertLess(tls_patch, cmake.index("drakengard_fifo_backend(graphics_clut_measured)"))
        self.assertLess(tls_patch, cmake.index('file(CONFIGURE OUTPUT "${graphics_file}"'))
        self.assertIn("std::unique_ptr<GSCpuBackend> snapshotBackendOwner", cmake)
        self.assertIn("auto& snapshotBackend = *snapshotBackendOwner;", cmake)
        self.assertIn("Windows/Wine TLS blocks are only 16-byte aligned; GSCpuBackend requires 64.", cmake)

        # The fix itself must use the checked helper, not add another raw replace.
        fix_region = cmake[cmake.index('drakengard_replace_pinned(graphics_source "#include <stdexcept>"'):
                           cmake.index("set(copy_begin")]
        self.assertNotIn("string(REPLACE", fix_region)
        tls_region = cmake[cmake.index('drakengard_replace_pinned(graphics_clut_measured\n    "    thread_local'):
                           cmake.index('"GS scanout backend aligned allocation"')]
        self.assertNotIn("string(REPLACE", tls_region)

    @unittest.skipUnless(UPSTREAM_CPP.exists(), "pinned upstream source not present")
    def test_pinned_cpp_anchors_survive_tls_replacement(self):
        text = UPSTREAM_CPP.read_text(encoding="utf-8")
        include_anchor = "#include <stdexcept>"
        tls_anchor = "    thread_local GSCpuBackend snapshotBackend;"
        self.assertEqual(text.count(include_anchor), 1)
        self.assertEqual(text.count(tls_anchor), 1)
        original = text

        text = text.replace(include_anchor, include_anchor + "\n#include <memory>", 1)
        text = text.replace(
            tls_anchor,
            "    thread_local std::unique_ptr<GSCpuBackend> snapshotBackendOwner = "
            "std::make_unique<GSCpuBackend>();\n"
            "    auto& snapshotBackend = *snapshotBackendOwner;",
            1,
        )
        self.assertIn("    auto& snapshotBackend = *snapshotBackendOwner;", text)
        self.assertIn("snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));", text)
        self.assertIn("return snapshotBackend.PresentFromLocalMemory(request);", text)
        self.assertEqual(text.count("std::make_unique<GSCpuBackend>()"), 1)
        self.assertLess(text.index("#include <memory>"), text.index("thread_local std::unique_ptr<GSCpuBackend>"))
        self.assertIn("    SnapshotVram(snapshot);\n    if (snapshot.empty())", text)
        self.assertIn("    snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));", text)
        self.assertIn("    return snapshotBackend.PresentFromLocalMemory(request);", text)
        self.assertEqual(UPSTREAM_CPP.read_text(encoding="utf-8"), original)

    @unittest.skipUnless(UPSTREAM_HEADER.exists(), "pinned upstream header not present")
    def test_backend_member_requires_overalignment(self):
        header = UPSTREAM_HEADER.read_text(encoding="utf-8")
        self.assertRegex(header, re.compile(r"alignas\s*\(\s*64\s*\)"))


if __name__ == "__main__":
    unittest.main()
