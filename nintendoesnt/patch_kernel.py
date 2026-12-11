#!/usr/bin/env python3
"""
Build Nintendoesn't's embedded core: upstream's prebuilt loader/loader.dol with
our own ARM kernel (kernel/kernel.bin, which carries the bridgeless relay in
kernel/sock.c) swapped into its kernel.zip slot.

Why patch instead of rebuilding the loader: the upstream loader needs an older
libogc than current devkitPro ships, so we keep the proven prebuilt loader and
replace only the kernel.

The slot in loader.dol is fixed at 150,807 bytes (upstream's own kernel.zip).
An -O3 kernel zipped with Info-ZIP does not fit, which is why v3.0 fell back to
-Os. 7-Zip's deflate at max settings is a standard deflate zip that minizip
(the loader's unzip) reads fine, and it leaves several KB of headroom at -O3.

Usage:
  python patch_kernel.py [--kernel-bin PATH] [--loader PATH] [--out PATH]
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

KERNEL_ZIP_OFF = 0x12DF20
KERNEL_ZIP_MAX = 150807
KERNEL_SIZE_OFF = 0x152C38

SEVEN_ZIP_CANDIDATES = [
    os.environ.get("SEVEN_ZIP", ""),
    r"C:\Program Files\7-Zip\7z.exe",
    r"C:\Program Files (x86)\7-Zip\7z.exe",
    "7z",
]


def find_7z():
    for c in SEVEN_ZIP_CANDIDATES:
        if c and (os.path.isfile(c) or shutil.which(c)):
            return c
    sys.exit("7-Zip not found: install it or set SEVEN_ZIP to 7z.exe")


def zip_kernel(kernel_bin):
    """Return kernel.zip bytes containing kernel.bin, max-compressed by 7-Zip."""
    seven = find_7z()
    with tempfile.TemporaryDirectory() as td:
        shutil.copyfile(kernel_bin, os.path.join(td, "kernel.bin"))
        subprocess.run(
            [seven, "a", "-tzip", "-mm=Deflate", "-mx=9", "-mfb=258", "-mpass=15",
             "-mtc=off", "kernel.zip", "kernel.bin"],
            cwd=td, check=True, stdout=subprocess.DEVNULL)
        return open(os.path.join(td, "kernel.zip"), "rb").read()


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    repo_root = os.path.abspath(os.path.join(here, ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel-bin", default=os.path.join(repo_root, "kernel", "kernel.bin"))
    ap.add_argument("--loader", default=os.path.join(repo_root, "loader", "loader.dol"))
    ap.add_argument("--out", default=os.path.join(here, "build", "core_loader.dol"))
    args = ap.parse_args()

    dol = bytearray(open(args.loader, "rb").read())
    assert dol[KERNEL_ZIP_OFF:KERNEL_ZIP_OFF + 4] == b"PK\x03\x04", "Unexpected loader.dol kernel.zip offset"
    assert struct.unpack(">I", dol[KERNEL_SIZE_OFF:KERNEL_SIZE_OFF + 4])[0] == KERNEL_ZIP_MAX, \
        "loader.dol is not the expected upstream build (kernel_zip_size mismatch)"

    kzip = zip_kernel(args.kernel_bin)
    if len(kzip) > KERNEL_ZIP_MAX:
        sys.exit(f"kernel.zip too large: {len(kzip):,} > {KERNEL_ZIP_MAX:,} bytes")

    dol[KERNEL_ZIP_OFF:KERNEL_ZIP_OFF + KERNEL_ZIP_MAX] = kzip + b"\x00" * (KERNEL_ZIP_MAX - len(kzip))
    struct.pack_into(">I", dol, KERNEL_SIZE_OFF, len(kzip))

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(dol)
    print(f"[Core] kernel.zip {len(kzip):,} / {KERNEL_ZIP_MAX:,} bytes "
          f"({KERNEL_ZIP_MAX - len(kzip):,} spare) -> {args.out}")


if __name__ == "__main__":
    main()
