#!/usr/bin/env python3
"""
Injects our compiled ARM kernel (loader/data/kernel.zip, with bridgeless BBA
UDP Relay support in kernel/sock.c) into a copy of the proven loader/loader.dol,
updating kernel_zip and kernel_zip_size cleanly without modifying upstream loader.dol.
"""
import os
import struct
import sys

KERNEL_ZIP_OFF = 0x12DF20
KERNEL_ZIP_MAX = 150807
KERNEL_SIZE_OFF = 0x152C38


def main():
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    src_dol = os.path.join(repo_root, "loader", "loader.dol")
    kzip_path = os.path.join(repo_root, "loader", "data", "kernel.zip")
    out_dol = os.path.join(os.path.dirname(__file__), "build", "core_loader.dol")

    os.makedirs(os.path.dirname(out_dol), exist_ok=True)
    dol = bytearray(open(src_dol, "rb").read())
    kzip = open(kzip_path, "rb").read()

    assert dol[KERNEL_ZIP_OFF : KERNEL_ZIP_OFF + 4] == b"PK\x03\x04", "Unexpected loader.dol kernel.zip offset"
    assert struct.unpack(">I", dol[KERNEL_SIZE_OFF : KERNEL_SIZE_OFF + 4])[0] == KERNEL_ZIP_MAX, "Unexpected kernel_zip_size"
    assert len(kzip) <= KERNEL_ZIP_MAX, f"Patched kernel.zip too large: {len(kzip)} > {KERNEL_ZIP_MAX}"

    dol[KERNEL_ZIP_OFF : KERNEL_ZIP_OFF + KERNEL_ZIP_MAX] = kzip + (b"\x00" * (KERNEL_ZIP_MAX - len(kzip)))
    struct.pack_into(">I", dol, KERNEL_SIZE_OFF, len(kzip))

    with open(out_dol, "wb") as f:
        f.write(dol)
    print(f"[Core] Injected patched ARM kernel.zip ({len(kzip):,} / {KERNEL_ZIP_MAX:,} bytes) -> {out_dol}")


if __name__ == "__main__":
    main()
