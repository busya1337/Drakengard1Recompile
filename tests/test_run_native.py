"""Native launcher contract checks use synthetic files only."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import run_native


class NativeLaunchTests(unittest.TestCase):
    def fixture(self, args):
        root = Path(self.temp.name)
        disc = root / "synthetic.iso"
        disc.write_bytes(b"synthetic ISO")
        (root / "work").mkdir()
        def fingerprint(path):
            return {"size": 1, "sha256": "1" * 64}
        self.patchers = [
            patch.object(run_native, "expected", side_effect=lambda key: "1" * 64),
            patch.object(run_native, "ROOT", root),
            patch.object(run_native, "fingerprint", side_effect=fingerprint),
            patch.object(run_native.subprocess, "run", return_value=SimpleNamespace(returncode=0)),
        ]
        for p in self.patchers:
            p.start()
        with contextlib.redirect_stdout(io.StringIO()):
            result = run_native.main(["--input-complete", "--seconds", "1", "--disc", str(disc), *args])
        return result, root, self.patchers[-1].target if False else run_native.subprocess.run

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()

    def tearDown(self):
        for p in getattr(self, "patchers", []):
            p.stop()
        self.temp.cleanup()

    def test_native_command_and_virtual_pad(self):
        result, root, child = self.fixture(["--virtual-pad", "--gs-metrics"])
        self.assertEqual(result, 0)
        call = child.call_args
        self.assertEqual(call.args[0], [str(root / "build/native/ps2xRuntime/ps2EntryRunner.exe"),
                                        str(root / "work/local_input/boot.elf"),
                                        str((root / "synthetic.iso").resolve())])
        self.assertEqual(call.kwargs["env"]["DRAKENGARD_VIRTUAL_PAD"], "1")
        record = json.loads((root / "work/native-run-001/result.json").read_text())
        self.assertTrue(record["gs_metrics_experiment"])

    def refuses_before_intake(self, args):
        with patch.object(run_native, "fingerprint") as fingerprint, contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
            run_native.main(args)
        self.assertEqual(caught.exception.code, 2)
        fingerprint.assert_not_called()

    def test_dependencies_and_legacy_flags(self):
        for args in (["--input-complete", "--pad-control"],
                     ["--input-complete", "--memory-card", "card.ps2"],
                     ["--input-complete", "--iop-bootstrap"],
                     ["--input-complete", "--ee-firmware-entry"]):
            with self.subTest(args=args):
                self.refuses_before_intake(args)


if __name__ == "__main__":
    unittest.main()
