from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

from prepare_pal import mec_for_romver


class MecFromRomverTests(unittest.TestCase):
    def test_supported_romver(self):
        self.assertEqual(mec_for_romver(b"0200E20240101"), b"\x03\x06\x02\x00")

    def test_unsupported_romver(self):
        with self.assertRaises(ValueError):
            mec_for_romver(b"0200A20240101")


if __name__ == "__main__":
    unittest.main()
