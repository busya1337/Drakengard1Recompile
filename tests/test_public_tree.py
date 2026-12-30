"""Unapproved documents and unreviewed binary artifacts stay outside the public tree."""
from pathlib import Path
import hashlib
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from check_public_tree import allowed_path, content_errors, REVIEWED_IMAGES


class SourceOnlyPublicTree(unittest.TestCase):
    def test_only_top_level_markdown_plans_are_allowed(self):
        self.assertTrue(allowed_path("plans/input-update.md"))
        for name in ("plans/notes.txt", "plans/sub/nested.md", "plans/../README.md",
                     "/plans/absolute.md"):
            with self.subTest(name=name):
                self.assertFalse(allowed_path(name))

    def test_documentation_and_former_image_exceptions_are_closed(self):
        for name in ("docs/NEXT_MODEL_PROMPT.md", "docs/CONTINUE.md",
                     "docs/images/native-frame-before.png",
                     "docs/images/native-frame-after.png", "docs/other.md"):
            with self.subTest(name=name):
                self.assertFalse(allowed_path(name))

    def test_only_approved_project_documents_and_skill_are_allowed(self):
        for name in ("AGENTS.md", "PROJECT_MAP.md", "ROADMAP.md", ".agents/skills/graphify/SKILL.md"):
            with self.subTest(name=name):
                self.assertTrue(allowed_path(name))
        for name in (".agents/skills/other/SKILL.md", ".agents/skills/graphify/other.md",
                     "graphify-out/GRAPH_REPORT.md", "graphify-out/graph.json",
                     "native/../graphify-out/report.txt"):
            with self.subTest(name=name):
                self.assertFalse(allowed_path(name))
        self.assertTrue(allowed_path("config/profile.json"))
        self.assertTrue(allowed_path("config/Drakengard.ini"))
        self.assertTrue(allowed_path("config/Bindings.default_keyboard.ini"))
        self.assertTrue(allowed_path("config/Bindings.default_gamepad.ini"))
        self.assertFalse(allowed_path("config/Bindings.default.ini"))
        self.assertFalse(allowed_path("config/other.json"))
        self.assertFalse(allowed_path("config/launcher.ini"))
        self.assertTrue(allowed_path("native/config/DefaultConfigText.h.in"))
        for name in ("native/config/OtherConfig.h.in", "native/config/DefaultConfigText.in",
                     "native/other.in"):
            with self.subTest(name=name):
                self.assertFalse(allowed_path(name))
    def test_binary_paths_and_text_disguises_remain_closed(self):
        for name in ("native/image.png", "docs/images/game.iso", "work/frame.png"):
            self.assertFalse(allowed_path(name))
        self.assertTrue(content_errors("README.md", b"\x89PNG\0\xff"))

    def test_qml_is_allowed_only_under_launcher(self):
        self.assertTrue(allowed_path("native/launcher/qml/Main.qml"))
        self.assertTrue(allowed_path("native/launcher/qml/components/Panel.qml"))
        for name in ("native/qml/Main.qml", "scripts/Main.qml", "qml/Main.qml",
                     ".github/x.qml"):
            with self.subTest(name=name):
                self.assertFalse(allowed_path(name))

    def test_only_exact_reviewed_image_content_is_accepted(self):
        name = "assets/screenshots/radar-and-message.png"
        self.assertTrue(allowed_path(name))
        self.assertFalse(allowed_path("assets/screenshots/other.png"))
        data = b"\x89PNG\r\n\x1a\nsynthetic gate fixture"
        with patch.dict(REVIEWED_IMAGES, {name: hashlib.sha256(data).hexdigest()}):
            self.assertEqual(content_errors(name, data), [])
            self.assertTrue(content_errors(name, data + b"altered"))


if __name__ == "__main__":
    unittest.main()
