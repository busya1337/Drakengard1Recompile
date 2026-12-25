from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import prepare_pal


class PreparePalTests(unittest.TestCase):
    def test_runs_iso_preparation_only(self):
        iso = Path("disc.iso")
        with patch.object(sys, "argv", ["prepare_pal.py", str(iso)]), \
                patch.object(prepare_pal.subprocess, "run") as run:
            prepare_pal.main()
        command = run.call_args.args[0]
        self.assertEqual(command[-2:], [str(prepare_pal.ROOT / "scripts/prepare_rus.py"), str(iso)])
        self.assertTrue(run.call_args.kwargs["check"])

    def test_missing_iso_is_rejected(self):
        with patch.object(sys, "argv", ["prepare_pal.py"]), self.assertRaises(SystemExit):
            prepare_pal.main()


if __name__ == "__main__":
    unittest.main()
