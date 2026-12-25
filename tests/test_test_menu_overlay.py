from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class TestMenuOverlayTests(unittest.TestCase):
    def test_patch_requires_unique_function_anchor_and_inserts_fresh_entry_hook(self):
        overlay = (ROOT / "native/runner/cmake/test_menu.cmake").read_text()
        source = (ROOT / "native/runner/test_menu.cpp").read_text()
        anchor = 'void fn_0013FF00_0x13ff00(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\\n'
        call = "if (drakengard::testMenuGameTick(rdram, ctx, runtime)) return;"
        self.assertIn(anchor, overlay)
        self.assertIn("if(NOT duplicate LESS 0)", overlay)
        self.assertIn("if(NOT matches EQUAL 1)", overlay)
        self.assertIn(call, overlay)
        self.assertIn("ctx->pc != 0x13ff00u", source)
        self.assertIn("if (!testMenuEnabled() || !ctx || ctx->pc != 0x13ff00u) return false;", source)
        header = (ROOT / "native/runner/test_menu.h").read_text()
        self.assertIn("void configureTestMenu(bool enabled);", header)
        self.assertIn("bool testMenuEnabled();", header)
        self.assertNotIn("DRAKENGARD_TEST_MENU", source)


if __name__ == "__main__":
    unittest.main()
