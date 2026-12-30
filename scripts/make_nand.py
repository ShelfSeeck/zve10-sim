#!/usr/bin/env python3
"""Manage persistent host NAND directory tree (work/nand/{setting,log,sd} or per-model work/models/<id>/nand)."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
from typing import Any

ROOT = Path(__file__).resolve().parent.parent


def _resolve_zve10_qemu_dir() -> Path:
    env_dir = os.environ.get("ZVE10_QEMU_DIR")
    if env_dir:
        return Path(env_dir)
    for cand in (
        ROOT / "external" / "upstreams" / "zve10-qemu",
        ROOT / "third_party" / "zve10-qemu",
        ROOT.parent / "zve10-qemu",
    ):
        if cand.is_dir():
            try:
                next(cand.iterdir())
                return cand
            except (StopIteration, OSError):
                continue
    sub_dir = ROOT / "third_party" / "zve10-qemu"
    if sub_dir.is_dir():
        return sub_dir
    return ROOT.parent / "zve10-qemu"


ZVE10_QEMU = _resolve_zve10_qemu_dir()
NAND_DIR = ROOT / "work" / "nand"

DEFAULT_BACKUP_BINS: dict[str, str] = {
    "cn": "work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK/CX88701_CN1.bin",
    "jp": "work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK/CX88701_ALLLANG.bin",
}


def _backup_bin_path(
    lang: str,
    upstream_dir: Path | None = None,
    backup_bins: dict[str, str] | None = None,
) -> Path:
    base = upstream_dir or ZVE10_QEMU
    mapping = backup_bins or DEFAULT_BACKUP_BINS
    rel = mapping.get(lang) or mapping.get("jp") or mapping.get("cn")
    if rel:
        p = Path(rel)
        return p if p.is_absolute() else (base / rel)
    rk_dir = base / "work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK"
    return rk_dir / ("CX88701_CN1.bin" if lang == "cn" else "CX88701_ALLLANG.bin")


def _install_backup_bin(setting_dst: Path, bk_src: Path, lang: str, require_upstream: bool) -> None:
    if bk_src.is_file():
        shutil.copy2(bk_src, setting_dst / "Backup.bin")
        shutil.copy2(bk_src, setting_dst / "Backup.bak")
    elif require_upstream:
        raise FileNotFoundError(f"Backup binary not found: {bk_src}")
    else:
        stub = f"SIM_STUB_BACKUP_{lang}\n".encode("ascii")
        (setting_dst / "Backup.bin").write_bytes(stub)
        (setting_dst / "Backup.bak").write_bytes(stub)


def _entry_sig(path: Path) -> dict[str, Any]:
    if path.is_symlink():
        return {"symlink": os.readlink(path)}
    h = hashlib.sha256()
    with path.open("rb") as fp:
        for chunk in iter(lambda: fp.read(65536), b""):
            h.update(chunk)
    return {"size": path.stat().st_size, "sha256": h.hexdigest()}


def _is_dcim_rel(rel: str) -> bool:
    parts = PurePosixPath(rel).parts
    return bool(parts) and parts[0].upper() == "DCIM"


def _cleanup_previous_sd_overlay(
    sd_dst: Path,
    manifest_path: Path,
    keep_rels: set[str],
) -> None:
    if not manifest_path.is_file():
        return
    try:
        prev = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        prev = {}
    if not isinstance(prev, dict):
        prev = {}

    base = sd_dst.resolve()
    pruned_dirs: set[Path] = set()
    for rel, recorded in prev.items():
        if rel in keep_rels or _is_dcim_rel(rel):
            continue
        if ".." in PurePosixPath(rel).parts:
            continue
        dst = (sd_dst / rel).resolve()
        if base not in dst.parents:
            continue
        if not (dst.is_symlink() or dst.is_file()):
            continue
        try:
            if isinstance(recorded, dict) and _entry_sig(dst) == recorded:
                dst.unlink()
                cur = dst.parent
                while cur != base and base in cur.parents:
                    if cur.name.upper() == "DCIM" and cur.parent == base:
                        break
                    pruned_dirs.add(cur)
                    cur = cur.parent
        except OSError:
            continue

    for d in sorted(pruned_dirs, key=lambda p: len(p.parts), reverse=True):
        try:
            d.rmdir()
        except OSError:
            pass

    if not keep_rels:
        try:
            manifest_path.unlink()
        except OSError:
            pass


def _apply_sd_overlay(sd_dst: Path, ov_dir: Path, manifest_path: Path) -> None:
    written: dict[str, dict[str, Any]] = {}
    base = sd_dst.resolve()
    for src in sorted(ov_dir.rglob("*")):
        if src.is_dir() and not src.is_symlink():
            continue
        rel = src.relative_to(ov_dir).as_posix()
        dst = (sd_dst / rel).resolve()
        if base not in dst.parents:
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        if dst.is_symlink() or dst.is_file():
            dst.unlink()
        shutil.copy2(src, dst, follow_symlinks=False)
        written[rel] = _entry_sig(dst)
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text(json.dumps(written, sort_keys=True), encoding="utf-8")


def _seed_sd_directory(sd_dst: Path, model_code: str) -> None:
    try:
        from .make_sd_card import seed_sd_dir as _seed_sd_dir
    except ImportError:
        from make_sd_card import seed_sd_dir as _seed_sd_dir
    _seed_sd_dir(sd_dst, model_code=model_code)


def ensure_nand_dir(
    lang: str = "cn",
    force_reset: bool = False,
    sd_overlay: str | None = None,
    nand_dir: Path | None = None,
    upstream_dir: Path | None = None,
    backup_bins: dict[str, str] | None = None,
    setting_rel: str = "work/setting",
    require_upstream: bool = False,
    model_code: str = "ILCE-ZV-E10",
) -> Path:
    target = nand_dir or NAND_DIR
    base_up = upstream_dir or _resolve_zve10_qemu_dir()
    setting_dst = target / "setting"
    log_dst = target / "log"
    sd_dst = target / "sd"
    lang_file = target / ".lang"
    sd_manifest = target / ".sd_overlay_manifest.json"

    ov_dir: Path | None = None
    if sd_overlay:
        ov_dir = Path(sd_overlay)
        if not ov_dir.is_dir():
            raise FileNotFoundError(f"sd_overlay directory not found: {sd_overlay}")

    if force_reset or not setting_dst.is_dir():
        if target.exists():
            shutil.rmtree(target)
        target.mkdir(parents=True, exist_ok=True)

        setting_src = base_up / setting_rel
        if setting_src.is_dir():
            shutil.copytree(setting_src, setting_dst, symlinks=True)
        elif require_upstream:
            raise FileNotFoundError(f"Upstream setting directory not found: {setting_src}")
        else:
            setting_dst.mkdir(parents=True, exist_ok=True)

        bk_src = _backup_bin_path(lang, upstream_dir=base_up, backup_bins=backup_bins)
        _install_backup_bin(setting_dst, bk_src, lang, require_upstream=require_upstream)

        mode_dir = setting_dst / "mode"
        mode_dir.mkdir(parents=True, exist_ok=True)
        (mode_dir / "dmode").write_text("3\n", encoding="utf-8")
        (mode_dir / "preload").write_text("", encoding="utf-8")

        log_dst.mkdir(parents=True, exist_ok=True)
        _seed_sd_directory(sd_dst, model_code=model_code)
        lang_file.write_text(f"{lang}\n", encoding="utf-8")
    else:
        log_dst.mkdir(parents=True, exist_ok=True)
        sd_dst.mkdir(parents=True, exist_ok=True)
        cur_lang = lang_file.read_text(encoding="utf-8").strip() if lang_file.is_file() else ""
        if cur_lang != lang:
            bk_src = _backup_bin_path(lang, upstream_dir=base_up, backup_bins=backup_bins)
            _install_backup_bin(setting_dst, bk_src, lang, require_upstream=require_upstream)
            lang_file.write_text(f"{lang}\n", encoding="utf-8")

    new_ov_rels: set[str] = set()
    if ov_dir is not None:
        new_ov_rels = {
            src.relative_to(ov_dir).as_posix()
            for src in ov_dir.rglob("*")
            if not (src.is_dir() and not src.is_symlink())
        }
    _cleanup_previous_sd_overlay(sd_dst, sd_manifest, new_ov_rels)
    if ov_dir is not None:
        _apply_sd_overlay(sd_dst, ov_dir, sd_manifest)

    return target


def ensure_nand(lang: str = "cn", force_reset: bool = False, sd_overlay: str | None = None) -> Path:
    return ensure_nand_dir(lang=lang, force_reset=force_reset, sd_overlay=sd_overlay)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--lang", choices=("cn", "jp"), default="cn")
    ap.add_argument("--reset", action="store_true")
    ap.add_argument("--sd-overlay", default=None)
    ap.add_argument("--nand-dir", default=None)
    ap.add_argument("--upstream-dir", default=None)
    args = ap.parse_args()
    out = ensure_nand_dir(
        lang=args.lang,
        force_reset=args.reset,
        sd_overlay=args.sd_overlay,
        nand_dir=Path(args.nand_dir) if args.nand_dir else None,
        upstream_dir=Path(args.upstream_dir) if args.upstream_dir else None,
    )
    print(f"NAND dir ready: {out}")
