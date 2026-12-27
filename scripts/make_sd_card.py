#!/usr/bin/env python3
"""Build stock Sony ZV-E10 virtual SD card (work/sd_card/ and 64 MiB FAT32 work/sd_card.img)."""
from __future__ import annotations

import shutil
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_JPG = ROOT / "assets" / "backdrops" / "scenic.jpg"
SD_DIR = ROOT / "work" / "sd_card"
SD_IMG = ROOT / "work" / "sd_card.img"


def build_sony_af_app1() -> bytes:
    e = lambda t, ty, c, v: struct.pack("<HHII", t, ty, c, v)
    ifd0 = struct.pack("<H", 4) + e(0x0100, 3, 1, 6000) + e(0x0101, 3, 1, 3376) + e(0x0112, 3, 1, 1) + e(0x8769, 4, 1, 62) + struct.pack("<I", 0)
    exif = struct.pack("<H", 3) + e(0xA002, 4, 1, 6000) + e(0xA003, 4, 1, 3376) + e(0x927C, 7, 44, 104) + struct.pack("<I", 0)
    mn = struct.pack("<H", 2) + e(0x2027, 3, 4, 134) + e(0x2037, 3, 3, 142) + struct.pack("<I", 0)
    vals = struct.pack("<4H3H", 6000, 3376, 3600, 1350, 480, 480, 257)
    tiff = b"II" + struct.pack("<HI", 42, 8) + ifd0 + exif + mn + vals
    return b"\xff\xe1" + struct.pack(">H", 2 + 6 + len(tiff)) + b"Exif\x00\x00" + tiff


def main() -> int:
    if SD_DIR.exists():
        shutil.rmtree(SD_DIR)
    for sub in ("DCIM/100MSDCF", "PRIVATE/M4ROOT/GENERAL/SOUNDS", "AVF_INFO", "MISC"):
        (SD_DIR / sub).mkdir(parents=True, exist_ok=True)

    raw_jpg = SRC_JPG.read_bytes()
    assert raw_jpg[:2] == b"\xff\xd8"
    (SD_DIR / "DCIM/100MSDCF/DSC09999.JPG").write_bytes(b"\xff\xd8" + build_sony_af_app1() + raw_jpg[2:])

    if shutil.which("mkfs.vfat") and shutil.which("mcopy"):
        SD_IMG.parent.mkdir(parents=True, exist_ok=True)
        with SD_IMG.open("wb") as fp:
            fp.truncate(64 * 1024 * 1024)
        subprocess.run(["mkfs.vfat", "-F", "32", "-n", "ZVE10SIM", str(SD_IMG)], check=True, stdout=subprocess.DEVNULL)
        for item in SD_DIR.iterdir():
            subprocess.run(["mcopy", "-s", "-i", str(SD_IMG), str(item), "::/"], check=True)
        print(f"Built {SD_DIR} and {SD_IMG}")
    else:
        print(f"Built {SD_DIR} (mkfs.vfat/mcopy not found, skipped {SD_IMG})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
