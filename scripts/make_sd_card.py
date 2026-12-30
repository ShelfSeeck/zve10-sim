#!/usr/bin/env python3
"""Build stock Sony ZV-E10 virtual SD card (work/sd_card/ and 64 MiB FAT32 work/sd_card.img)."""
from __future__ import annotations

import io
import shutil
import struct
import subprocess
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore.camera_isp import build_exif_bytes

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


def seed_sd_dir(sd_dst: Path, model_code: str = "ILCE-ZV-E10") -> Path:
    """Seed a Sony DCF directory tree with DSC00001.JPG carrying full EXIF 2.3 metadata."""
    for sub in ("DCIM/100MSDCF", "PRIVATE/M4ROOT/GENERAL/SOUNDS", "AVF_INFO", "MISC"):
        (sd_dst / sub).mkdir(parents=True, exist_ok=True)

    if SRC_JPG.is_file():
        with Image.open(SRC_JPG) as src_im:
            rgb = src_im.convert("RGB")
    else:
        rgb = Image.new("RGB", (640, 480), (42, 68, 96))

    w, h = rgb.size
    exif_bytes, _meta = build_exif_bytes(
        model_code=model_code,
        iso=100,
        shutter_num=1,
        shutter_den=125,
        aperture_x10=56,
        focal_mm=24.0,
        ev_comp=0.0,
        exp_mode="P",
        metering="multi",
        wb_mode="daylight",
        flash_mode="auto",
        flash_fired=False,
        lens_name="E PZ 16-50mm F3.5-5.6 OSS",
        dt_str="2026:01:01 12:00:00",
        width=w,
        height=h,
        lens_spec=(16.0, 50.0, 3.5, 5.6),
        open_ap_f=4.0,
        crop_factor=1.5,
    )
    bio = io.BytesIO()
    rgb.save(bio, format="JPEG", quality=92, exif=exif_bytes)
    dst_photo = sd_dst / "DCIM" / "100MSDCF" / "DSC00001.JPG"
    tmp_photo = dst_photo.with_name(".DSC00001.JPG.tmp")
    tmp_photo.write_bytes(bio.getvalue())
    tmp_photo.replace(dst_photo)
    return sd_dst


def main() -> int:
    if SD_DIR.exists():
        shutil.rmtree(SD_DIR)
    seed_sd_dir(SD_DIR)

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
