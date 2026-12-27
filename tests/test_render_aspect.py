from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
CMAKE = ROOT / "native/runner/cmake/render_aspect.cmake"
UNITS = {
    "fn_00300FB8_0x300fb8.cpp": (
        "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));\n"
        "{ uint32_t bits = GPR_U32(ctx, 1); std::memcpy(&ctx->f[30], &bits, sizeof(bits)); }\n"
        "ctx->f[24] = FPU_MUL_S(ctx->f[24], ctx->f[30]);\n"
    ),
    "fn_00264820_0x264820.cpp":
        "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)17366 << 16));\n",
    "fn_0012A020_0x12a020.cpp":
        "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)17494 << 16));\n",
}


class RenderAspectOverlayTests(unittest.TestCase):
    def run_overlay(self, root, drift=None):
        source_dir = root / "source"
        source_dir.mkdir(exist_ok=True)
        paths = []
        for name, content in UNITS.items():
            path = source_dir / name
            if drift == "changed" and "264820" in name:
                content = content.replace("17366", "17367")
            elif drift == "duplicate-instruction" and "264820" in name:
                content += content
            elif drift == "duplicate-include" and "264820" in name:
                content = '#include "render_settings.h"\n' + content
                content = '#include "render_settings.h"\n' + content
            path.write_text(content)
            paths.append(path)
        driver = root / "driver.cmake"
        cmake_paths = [path.as_posix() for path in paths]
        cmake_sources = " ".join(f'"{path}"' for path in cmake_paths)
        cmake_include = CMAKE.as_posix()
        cmake_output = (root / "out").as_posix()
        driver.write_text(
            f'include("{cmake_include}")\n'
            f"set(sources {cmake_sources})\n"
            f'drakengard_prepare_render_aspect(sources "{cmake_output}")\n'
        )
        return subprocess.run(
            ["cmake", "-P", str(driver)], text=True, capture_output=True, check=False
        )

    def test_rewrites_runtime_choices_and_rejects_drift(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "render aspect fixture"
            root.mkdir()
            result = self.run_overlay(root)
            self.assertEqual(result.returncode, 0, result.stderr)
            first = (root / "out" / "fn_00300FB8_0x300fb8.cpp").read_text()
            self.assertEqual(first.count(
                "if (drakengard::wideAspectEnabled()) "
                "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));"), 1)
            self.assertEqual(first.count(
                "if (drakengard::wideAspectEnabled()) { uint32_t bits = GPR_U32(ctx, 1); "
                "std::memcpy(&ctx->f[30], &bits, sizeof(bits)); }"), 1)
            self.assertEqual(first.count(
                "if (drakengard::wideAspectEnabled()) "
                "ctx->f[24] = FPU_MUL_S(ctx->f[24], ctx->f[30]);"), 1)
            self.assertEqual(first.count('#include "render_settings.h"'), 1)
            camera = (root / "out" / "fn_00264820_0x264820.cpp").read_text()
            self.assertIn("wideAspectEnabled() ? 17366 : 17312", camera)
            far_clip = (root / "out" / "fn_0012A020_0x12a020.cpp").read_text()
            self.assertIn("wideAspectEnabled() ? 17494 : 17440", far_clip)
            self.assertNotIn("17366 << 16", camera)
            self.assertNotIn("17494 << 16", far_clip)

        for drift in ("changed", "duplicate-instruction", "duplicate-include"):
            with self.subTest(drift=drift), tempfile.TemporaryDirectory() as directory:
                result = self.run_overlay(Path(directory), drift=drift)
                self.assertNotEqual(result.returncode, 0)
                expected = "Unexpected 16:9 render patch" if drift == "changed" else "Ambiguous render patch"
                self.assertIn(expected, result.stderr)


if __name__ == "__main__":
    unittest.main()
