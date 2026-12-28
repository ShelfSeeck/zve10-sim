#!/usr/bin/env python3
"""Multi-architecture guest ELF ABI & GLIBC version verifier (ARMv7 & AArch64)."""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import subprocess
import sys

DEFAULT_MAX_GLIBC: dict[str, str] = {
    "armv7": "2.11",
    "aarch64": "2.17",
}

_MACHINE_RE = re.compile(r"^\s*Machine:\s*(.+?)\s*$", re.MULTILINE)
_CLASS_RE = re.compile(r"^\s*Class:\s*(.+?)\s*$", re.MULTILINE)
_DATA_RE = re.compile(r"^\s*Data:\s*(.+?)\s*$", re.MULTILINE)
_FLAGS_RE = re.compile(r"^\s*Flags:\s*0x([0-9a-fA-F]+)", re.MULTILINE)
_GLIBC_VER_RE = re.compile(r"\bGLIBC_(\d+)\.(\d+)(?:\.(\d+))?\b")


def parse_glibc_version(text: str) -> tuple[int, ...]:
    parts = text.strip().split(".")
    if len(parts) not in (2, 3) or not all(p.isdigit() for p in parts):
        raise ValueError(f"invalid GLIBC version spec: {text!r}")
    return tuple(int(p) for p in parts)


def _version_exceeds(found: tuple[int, ...], limit: tuple[int, ...]) -> bool:
    if len(limit) == 2:
        return found[:2] > limit
    f3 = (found[0], found[1], found[2] if len(found) > 2 else 0)
    return f3 > limit


def find_forbidden_glibc(ver_output: str, max_glibc: str) -> list[str]:
    limit = parse_glibc_version(max_glibc)
    bad: set[str] = set()
    for major_s, minor_s, patch_s in _GLIBC_VER_RE.findall(ver_output):
        if patch_s:
            ver_tuple: tuple[int, ...] = (int(major_s), int(minor_s), int(patch_s))
            label = f"GLIBC_{major_s}.{minor_s}.{patch_s}"
        else:
            ver_tuple = (int(major_s), int(minor_s))
            label = f"GLIBC_{major_s}.{minor_s}"
        if _version_exceeds(ver_tuple, limit):
            bad.add(label)
    return sorted(bad)


def detect_arch_from_header(hdr: str, path: Path) -> str:
    m = _MACHINE_RE.search(hdr)
    if not m:
        raise AssertionError(f"{path}: missing ELF Machine field")
    machine = m.group(1).strip()
    if machine == "ARM":
        return "armv7"
    if machine == "AArch64":
        return "aarch64"
    raise AssertionError(f"{path}: unsupported ELF machine {machine!r}")


def check_elf(path: Path, arch: str = "auto", max_glibc: str | None = None) -> str:
    hdr = subprocess.check_output(["readelf", "-h", str(path)], text=True)
    detected = detect_arch_from_header(hdr, path)
    target_arch = detected if arch == "auto" else arch
    if target_arch not in DEFAULT_MAX_GLIBC:
        raise ValueError(f"unsupported arch: {target_arch!r}")

    if target_arch == "armv7":
        if detected != "armv7":
            raise AssertionError(f"{path}: not ARM ELF (detected {detected})")
        m = _FLAGS_RE.search(hdr)
        if not m:
            raise AssertionError(f"{path}: missing ELF flags")
        flags = int(m.group(1), 16)
        if (flags & 0x05000000) != 0x05000000 or (flags & 0x00000400) != 0:
            raise AssertionError(
                f"{path}: unexpected e_flags=0x{flags:08x} (expected soft-float EABI5)"
            )
    elif target_arch == "aarch64":
        if detected != "aarch64":
            raise AssertionError(f"{path}: not AArch64 ELF (detected {detected})")
        cls_m = _CLASS_RE.search(hdr)
        if not cls_m or cls_m.group(1).strip() != "ELF64":
            raise AssertionError(f"{path}: expected ELF64 for AArch64")
        data_m = _DATA_RE.search(hdr)
        if not data_m or "little endian" not in data_m.group(1).lower():
            raise AssertionError(f"{path}: expected little-endian AArch64 ELF")

    limit_str = max_glibc if max_glibc is not None else DEFAULT_MAX_GLIBC[target_arch]
    vers = subprocess.check_output(
        ["readelf", "-V", str(path)], text=True, stderr=subprocess.DEVNULL
    )
    bad = find_forbidden_glibc(vers, limit_str)
    if bad:
        raise AssertionError(
            f"{path}: forbidden GLIBC versions (max {limit_str}): {bad}"
        )
    return target_arch


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Verify guest ELF ABI and GLIBC symbol compatibility."
    )
    parser.add_argument(
        "--arch",
        choices=("auto", "armv7", "aarch64"),
        default="auto",
        help="Target guest architecture (default: auto-detect from ELF header).",
    )
    parser.add_argument(
        "--max-glibc",
        default=None,
        help="Maximum allowed GLIBC version (default: 2.11 for armv7, 2.17 for aarch64).",
    )
    parser.add_argument("elfs", nargs="+", help="ELF binary paths to verify.")
    args = parser.parse_args(argv)
    for raw in args.elfs:
        p = Path(raw)
        verified_arch = check_elf(p, arch=args.arch, max_glibc=args.max_glibc)
        limit_str = args.max_glibc or DEFAULT_MAX_GLIBC[verified_arch]
        print(f"ABI OK ({verified_arch}, GLIBC<={limit_str}): {p}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
