#!/usr/bin/env python3
"""Verify ARMv7 soft-float ELF ABI and GLIBC <= 2.11.2 compatibility."""
from __future__ import annotations

from pathlib import Path
import re
import sys

try:
    from .verify_guest_abi import check_elf as _check_guest_elf
except ImportError:
    from verify_guest_abi import check_elf as _check_guest_elf

FORBIDDEN_VER = re.compile(r"GLIBC_2\.(1[2-9]|[2-9]\d)\b")


def check_elf(path: Path) -> None:
    _check_guest_elf(path, arch="armv7", max_glibc="2.11")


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
