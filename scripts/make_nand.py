#!/usr/bin/env python3
"""Manage persistent host NAND directory tree (work/nand/{setting,log,sd})."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parent.parent


def _resolve_zve10_qemu_dir() -> Path:
    env_dir = os.environ.get("ZVE10_QEMU_DIR")
    if env_dir:
        return Path(env_dir)
    sub_dir = ROOT / "third_party" / "zve10-qemu"
    if sub_dir.is_dir():
        return sub_dir
    return ROOT.parent / "zve10-qemu"


ZVE10_QEMU = _resolve_zve10_qemu_dir()
NAND_DIR = ROOT / "work" / "nand"


def _backup_bin_path(lang: str) -> Path:
    rk_dir = ZVE10_QEMU / "work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK"
    return rk_dir / ("CX88701_CN1.bin" if lang == "cn" else "CX88701_ALLLANG.bin")


def ensure_nand_dir(
    lang: str = "cn",
    force_reset: bool = False,
    sd_overlay: str | None = None,
    nand_dir: Path | None = None,
) -> Path:
    target = nand_dir or NAND_DIR
    setting_dst = target / "setting"
    log_dst = target / "log"
    sd_dst = target / "sd"
    lang_file = target / ".lang"

    if force_reset or not setting_dst.is_dir():
        if target.exists():
            shutil.rmtree(target)
        target.mkdir(parents=True, exist_ok=True)

        setting_src = ZVE10_QEMU / "work" / "setting"
        shutil.copytree(setting_src, setting_dst, symlinks=True)

        bk_src = _backup_bin_path(lang)
        shutil.copy2(bk_src, setting_dst / "Backup.bin")
        shutil.copy2(bk_src, setting_dst / "Backup.bak")

        mode_dir = setting_dst / "mode"
        mode_dir.mkdir(parents=True, exist_ok=True)
        (mode_dir / "dmode").write_text("3\n", encoding="utf-8")
        (mode_dir / "preload").write_text("", encoding="utf-8")

        log_dst.mkdir(parents=True, exist_ok=True)

        sd_src = ROOT / "work" / "sd_card"
        if sd_src.exists():
            shutil.copytree(sd_src, sd_dst)
        else:
            sd_dst.mkdir(parents=True, exist_ok=True)
        lang_file.write_text(f"{lang}\n", encoding="utf-8")
    else:
        log_dst.mkdir(parents=True, exist_ok=True)
        sd_dst.mkdir(parents=True, exist_ok=True)
        cur_lang = lang_file.read_text(encoding="utf-8").strip() if lang_file.is_file() else ""
        if cur_lang != lang:
            bk_src = _backup_bin_path(lang)
            shutil.copy2(bk_src, setting_dst / "Backup.bin")
            shutil.copy2(bk_src, setting_dst / "Backup.bak")
            lang_file.write_text(f"{lang}\n", encoding="utf-8")

    if sd_overlay:
        ov = Path(sd_overlay)
        if not ov.is_dir():
            raise FileNotFoundError(f"sd_overlay directory not found: {sd_overlay}")
        shutil.copytree(ov, sd_dst, dirs_exist_ok=True)

    return target


def ensure_nand(lang: str = "cn", force_reset: bool = False, sd_overlay: str | None = None) -> Path:
    return ensure_nand_dir(lang=lang, force_reset=force_reset, sd_overlay=sd_overlay)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--lang", choices=("cn", "jp"), default="cn")
    ap.add_argument("--reset", action="store_true")
    ap.add_argument("--sd-overlay", default=None)
    args = ap.parse_args()
    out = ensure_nand_dir(lang=args.lang, force_reset=args.reset, sd_overlay=args.sd_overlay)
    print(f"NAND dir ready: {out}")
