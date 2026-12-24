"""Packaging removes legacy firmware artifacts and emits the two-line config."""
import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import build_paths
import package_pal


class PackageTests(unittest.TestCase):
    def test_iso_only_package_and_stale_cleanup(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            iso = root / "disc.iso"
            iso.write_bytes(b"iso")
            elf = root / "work/local_input/boot.elf"
            elf.parent.mkdir(parents=True)
            elf.write_bytes(b"elf")
            runner = build_paths.runner_executable(root)
            build = runner.parent
            build.mkdir(parents=True)
            runner.write_bytes(b"exe")
            out = root / "out"
            data = out / "data"
            data.mkdir(parents=True)
            for name in ("boot-plan.bin", "hardware-state.bin", "Europe.bin", "Europe.mec"):
                (data / name).write_bytes(b"stale")
            def fingerprint(path):
                return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            def expected(key):
                return fingerprint(iso if key == "iso" else elf)["sha256"]
            with patch.object(package_pal, "ROOT", root), patch.object(package_pal, "fingerprint", side_effect=fingerprint), patch.object(package_pal, "expected", side_effect=expected), patch.object(sys, "argv", ["package_pal.py", str(iso), "--out", str(out)]):
                package_pal.main()
            self.assertEqual((out / "Drakengard.ini").read_text().splitlines(),
                             ["data/boot.elf", Path(os.path.relpath(iso, out)).as_posix()])
            self.assertTrue((out / ("Drakengard.exe" if runner.suffix.lower() == ".exe" else "Drakengard")).is_file())
            self.assertEqual({p.name for p in data.iterdir()}, {"boot.elf"})
            for script in ("build_pal.py", "prepare_pal.py", "package_pal.py", "translate_pal.py"):
                text = (Path(__file__).resolve().parents[1] / "scripts" / script).read_text()
                self.assertNotRegex(text, r"BIOS|MEC|firmware")


if __name__ == "__main__":
    unittest.main()
