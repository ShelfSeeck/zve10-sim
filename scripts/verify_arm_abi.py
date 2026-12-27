#!/usr/bin/env python3
"""Verify ARMv7 soft-float ELF ABI and GLIBC <= 2.11.2 compatibility."""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

FORBIDDEN_VER = re.compile(r"GLIBC_2\.(1[2-9]|[2-9]\d)\b")


def check_elf(path: Path) -> None:
    hdr = subprocess.check_output(["readelf", "-h", str(path)], text=True)
    if "Machine:                           ARM" not in hdr:
        raise AssertionError(f"{path}: not ARM ELF")
    m = re.search(r"Flags:\s*0x([0-9a-fA-F]+)", hdr)
    if not m:
        raise AssertionError(f"{path}: missing ELF flags")
    flags = int(m.group(1), 16)
    if (flags & 0x05000000) != 0x05000000 or (flags & 0x00000400) != 0:
        raise AssertionError(f"{path}: unexpected e_flags=0x{flags:08x} (expected soft-float EABI5)")
    vers = subprocess.check_output(["readelf", "-V", str(path)], text=True, stderr=subprocess.DEVNULL)
    bad = sorted(set(FORBIDDEN_VER.findall(vers)))
    if bad:
        raise AssertionError(f"{path}: forbidden GLIBC versions: {bad}")


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: verify_arm_abi.py <elf>...", file=sys.stderr)
        return 2
    for arg in sys.argv[1:]:
        p = Path(arg)
        check_elf(p)
        print(f"ABI OK: {p}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
