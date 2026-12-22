"""Prepare the exact Russian PAL revision, preserving the original ISO."""
from local_fingerprints import expected

import argparse
import hashlib
import subprocess
import sys
from pathlib import Path

from intake import ROOT, fingerprint





def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    iso = parser.parse_args().iso
    if iso.stat().st_size != 4443832320 or fingerprint(iso)["sha256"] != expected("iso"):
        parser.error("Expected the specific Russian SLES-52322 1.01 disc")
    # Extent from the root directory of this exact ISO.
    with iso.open("rb") as stream:
        stream.seek(287 * 2048)
        data = stream.read(4873284)
    if hashlib.sha256(data).hexdigest() != expected("elf"):
        parser.error("Unexpected boot executable")
    elf = ROOT / "work/local_input/boot.elf"
    elf.parent.mkdir(parents=True, exist_ok=True)
    if not elf.exists():
        with elf.open("xb") as out:
            out.write(data)
    if fingerprint(elf)["sha256"] != expected("elf"):
        parser.error("Another revision is already extracted. Use a clean checkout.")
    kernel = ROOT / "work/kernel-image-002/kernel.elf"
    if not kernel.parent.exists():
        subprocess.run(
            [sys.executable, str(ROOT / "scripts/kernel_image.py"), "--input-complete"],
            check=True,
        )
    if fingerprint(kernel)["sha256"] != expected("kernel_image"):
        parser.error("Kernel checkpoint mismatch")
    print("Russian ISO, boot ELF and kernel image verified. No game was built.")


if __name__ == "__main__":
    main()
