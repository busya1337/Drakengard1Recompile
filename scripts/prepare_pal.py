"""Prepare and verify the local PAL ISO-derived inputs."""

import argparse
import subprocess
import sys
from pathlib import Path

from intake import ROOT


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    args = parser.parse_args()
    subprocess.run(
        [sys.executable, str(ROOT / "scripts/prepare_rus.py"), str(args.iso)],
        check=True,
    )
    print("Local inputs ready")


if __name__ == "__main__":
    main()
