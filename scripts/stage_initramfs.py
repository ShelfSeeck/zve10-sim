#!/usr/bin/env python3
"""Stage initramfs-sim/ and pack sim.cpio with native bootin.elf + host persistence."""
from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import subprocess
from pathlib import Path

try:
    from .make_nand import _resolve_zve10_qemu_dir, ensure_nand_dir
    from .patch_imdb import patch_imdb
except ImportError:
    from make_nand import _resolve_zve10_qemu_dir, ensure_nand_dir
    from patch_imdb import patch_imdb

ROOT = Path(__file__).resolve().parent.parent

DEFAULT_KMODS: list[str] = [
    "/kmod/devno.ko",
    "/kmod/dmac.ko",
    "/usr/kmod/osal_utm.ko",
    "/usr/kmod/osal_uipc.ko",
    "/usr/kmod/dma330_stub.ko",
    "/usr/kmod/backup.ko Backup_load=1 Backup_save=1",
    "/usr/kmod/utimer.ko",
    "/usr/kmod/osal_ulogio.ko ulogio_initfile=/setting/ulogio.bin",
    "/usr/kmod/kikilog.ko",
    "/usr/kmod/stream.ko",
    "/usr/kmod/stream2.ko",
    "/usr/kmod/dmm.ko DmmConfig=/setting/DmmConfig.bin",
    "/usr/kmod/grm_ma.ko",
    "/usr/kmod/grm_gles.ko",
]


ZVE10_QEMU = _resolve_zve10_qemu_dir()
FS_MANIFEST = ROOT / "work" / ".fs_overlay_manifest.json"
STAGE_META = ROOT / "work" / ".stage_meta.json"


def _cleanup_previous_fs_overlay(initramfs: Path, base_initramfs: Path, fs_manifest: Path) -> None:
    if not fs_manifest.exists():
        return
    try:
        files = json.loads(fs_manifest.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        files = []
    pruned_dirs: set[Path] = set()
    for rel in files:
        p = initramfs / rel
        base_p = base_initramfs / rel
        if base_p.is_symlink() or base_p.is_file():
            p.parent.mkdir(parents=True, exist_ok=True)
            if p.is_symlink() or p.is_file():
                p.unlink()
            shutil.copy2(base_p, p, follow_symlinks=False)
        elif p.is_file() or p.is_symlink():
            try:
                p.unlink()
            except OSError:
                pass
            cur = p.parent
            while cur != initramfs and initramfs in cur.parents:
                pruned_dirs.add(cur)
                cur = cur.parent
    for d in sorted(pruned_dirs, key=lambda path: len(path.parts), reverse=True):
        rel_d = d.relative_to(initramfs)
        if not (base_initramfs / rel_d).exists():
            try:
                d.rmdir()
            except OSError:
                pass
    try:
        fs_manifest.unlink()
    except OSError:
        pass


def _apply_fs_overlay(initramfs: Path, overlay_dir: Path, fs_manifest: Path) -> None:
    written: list[str] = []
    for src in overlay_dir.rglob("*"):
        if src.is_dir() and not src.is_symlink():
            continue
        rel = src.relative_to(overlay_dir)
        dst = initramfs / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        if dst.is_symlink() or dst.is_file():
            dst.unlink()
        shutil.copy2(src, dst, follow_symlinks=False)
        written.append(str(rel))
    fs_manifest.parent.mkdir(parents=True, exist_ok=True)
    fs_manifest.write_text(json.dumps(written), encoding="utf-8")


def _file_sig(p: Path) -> str:
    st = p.lstat()
    return f"{p}:{st.st_size}:{st.st_mtime_ns}"


def _dir_sigs(raw_dir: str | Path | None) -> list[str]:
    if not raw_dir:
        return []
    d = Path(raw_dir)
    if not d.is_dir():
        return [f"missing:{raw_dir}"]
    sigs: list[str] = []
    for p in sorted(d.rglob("*")):
        if p.is_file() or p.is_symlink():
            sigs.append(_file_sig(p))
    return sigs


def _sync_tree(src: Path, dst: Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    if src.is_dir():
        shutil.copytree(src, dst, symlinks=True)
    else:
        dst.mkdir(parents=True, exist_ok=True)


def _resolve_harness_file(name: str, harness_dir: Path | None) -> Path:
    if harness_dir is not None:
        cand = harness_dir / name
        if cand.is_file():
            return cand
    return ROOT / "work" / "bin" / name


def stage(
    plugins: list[str] | None = None,
    lang: str = "cn",
    sd_overlay: str | None = None,
    fs_overlay: str | None = None,
    guest_env: dict[str, str] | None = None,
    strict_warmboot: bool = False,
    upstream_dir: Path | None = None,
    work_dir: Path | None = None,
    nand_dir: Path | None = None,
    harness_dir: Path | None = None,
    backup_bins: dict[str, str] | None = None,
    kmods: list[str] | None = None,
    patch_imdb_enabled: bool = True,
    base_initramfs_rel: str = "work/initramfs-ui",
    imdb_rel: str = "work/usr/lib/libIMDB.so",
) -> Path:
    up = upstream_dir or _resolve_zve10_qemu_dir()
    wdir = work_dir or (ROOT / "work")
    initramfs = wdir / "initramfs-sim"
    cpio_out = wdir / "sim.cpio"
    tmp_cpio = wdir / "sim.cpio.tmp"
    fs_manifest = wdir / ".fs_overlay_manifest.json"
    stage_meta = wdir / ".stage_meta.json"
    base_initramfs = up / base_initramfs_rel

    actual_nand = ensure_nand_dir(
        lang=lang,
        force_reset=False,
        sd_overlay=sd_overlay,
        nand_dir=nand_dir or (wdir / "nand"),
        upstream_dir=up,
        backup_bins=backup_bins,
        require_upstream=True,
    )

    obs_so = _resolve_harness_file("libuiobserve-sim.so", harness_dir)
    tmp_so = _resolve_harness_file("libsim-temp-stub.so", harness_dir)
    shd_bin = _resolve_harness_file("sim-shd", harness_dir)
    patch_py = Path(__file__).with_name("patch_imdb.py")
    mounted_plugins = [p for p in (plugins or []) if p and p != "stock"]

    meta = {
        "upstream": str(up),
        "plugins": [_file_sig(Path(p)) for p in mounted_plugins if Path(p).is_file()],
        "lang": lang,
        "sd_overlay": sd_overlay or "",
        "sd_overlay_files": _dir_sigs(sd_overlay),
        "fs_overlay": fs_overlay or "",
        "fs_overlay_files": _dir_sigs(fs_overlay),
        "nand_files": _dir_sigs(actual_nand),
        "guest_env": guest_env or {},
        "strict_warmboot": bool(strict_warmboot),
        "obs": _file_sig(obs_so),
        "tmp": _file_sig(tmp_so),
        "shd": _file_sig(shd_bin) if shd_bin.is_file() else "",
        "patch_imdb": _file_sig(patch_py) if patch_py.is_file() else "",
        "self": _file_sig(Path(__file__)),
    }
    meta_json = json.dumps(meta, sort_keys=True)
    if cpio_out.exists() and stage_meta.exists():
        try:
            if stage_meta.read_text(encoding="utf-8") == meta_json:
                return cpio_out
        except OSError:
            pass

    wdir.mkdir(parents=True, exist_ok=True)
    if not initramfs.exists():
        shutil.copytree(base_initramfs, initramfs, symlinks=True)

    _cleanup_previous_fs_overlay(initramfs, base_initramfs, fs_manifest)

    plugin_dir = initramfs / "usr" / "lib" / "sim-plugins"
    if plugin_dir.exists():
        shutil.rmtree(plugin_dir)

    shutil.copy2(obs_so, initramfs / "usr/lib/libuiobserve-sim.so")
    shutil.copy2(tmp_so, initramfs / "usr/lib/libsim-temp-stub.so")
    if shd_bin.is_file():
        shd_dst = initramfs / "usr/bin/sim-shd"
        shd_dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(shd_bin, shd_dst)
        shd_dst.chmod(0o755)
    imdb_src = up / imdb_rel
    if patch_imdb_enabled and imdb_src.is_file():
        patch_imdb(imdb_src, initramfs / "usr/lib/libIMDB.so")

    _sync_tree(actual_nand / "setting", initramfs / "setting")
    _sync_tree(actual_nand / "log", initramfs / "log")
    _sync_tree(actual_nand / "sd", initramfs / "mnt" / "sd")

    (initramfs / "tmp").mkdir(parents=True, exist_ok=True)
    (initramfs / "tmp/sim_temp").write_text("650 95\n", encoding="utf-8")

    if fs_overlay:
        ov_fs = Path(fs_overlay)
        if not ov_fs.is_dir():
            raise FileNotFoundError(f"fs_overlay directory not found: {fs_overlay}")
        _apply_fs_overlay(initramfs, ov_fs, fs_manifest)

    preload = ["/usr/lib/libuiobserve-sim.so"]
    if mounted_plugins:
        plugin_dir.mkdir(parents=True, exist_ok=True)
        used_names: set[str] = set()
        for idx, raw_p in enumerate(mounted_plugins):
            src_p = Path(raw_p)
            if not src_p.is_file():
                raise FileNotFoundError(f"External plugin .so not found: {raw_p}")
            name = src_p.name if src_p.name not in used_names else f"{idx}_{src_p.name}"
            used_names.add(name)
            shutil.copy2(src_p, plugin_dir / name)
            preload.append(f"/usr/lib/sim-plugins/{name}")
    preload.append("/usr/lib/libsim-temp-stub.so")
    preload_str = ":".join(preload)

    env_lines = []
    for k, v in (guest_env or {}).items():
        if k.isidentifier():
            env_lines.append(f"export {k}={shlex.quote(str(v))}")
    env_block = ("\n".join(env_lines) + "\n") if env_lines else ""

    kmod_list = kmods if kmods is not None else DEFAULT_KMODS
    kmod_block = "\n".join(f"load {entry}" for entry in kmod_list)

    strict_flag = "1" if strict_warmboot else "0"
    init_sh = f"""#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin
export LD_LIBRARY_PATH=/usr/lib:/lib
unset LD_PRELOAD
{env_block}mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
exec >/dev/kmsg 2>&1
echo UI_BOOT_V2
mkdir -p /mnt/sd /log /setting /tmp/jiritsu
[ -x /usr/bin/sim-shd ] && /usr/bin/sim-shd &
load() {{
    insmod "$@" >/dev/null 2>&1 || true
}}
{kmod_block}
for spec in 'uipc 251 207' 'backup 251 208' 'dmpgles2 248 29' 'stream 249 7' 'stream2 249 8' 'ldec 251 205'; do
    set -- $spec
    [ -e /dev/"$1" ] || mknod /dev/"$1" c "$2" "$3"
done
if [ "{strict_flag}" = "1" ] && grep -q '^warm\\.mode=2' /setting/kemco.txt 2>/dev/null; then
    ( LD_PRELOAD={shlex.quote(preload_str)} /usr/bin/bootin.elf 'target=qemu ' nolt amode=normal; echo "BOOTIN_EXIT=$?" ) &
else
    ( LD_PRELOAD={shlex.quote(preload_str)} /usr/bin/bootin.elf 'target=qemu ' amode=normal; echo "BOOTIN_EXIT=$?" ) &
fi
sleep 100000
"""
    init_path = initramfs / "init"
    init_path.write_text(init_sh, encoding="utf-8")
    init_path.chmod(0o755)

    fakeroot_state_p = up / "work" / "fakeroot.state"
    if tmp_cpio.exists():
        tmp_cpio.unlink()
    if fakeroot_state_p.is_file() and shutil.which("fakeroot"):
        fakeroot_cmd = f"fakeroot -i {shlex.quote(str(fakeroot_state_p))} "
    else:
        fakeroot_cmd = ""
    subprocess.run(
        f"cd {shlex.quote(str(initramfs))} && find . -print0 | "
        f"{fakeroot_cmd}"
        f"cpio --null -o -H newc > {shlex.quote(str(tmp_cpio))} 2>/dev/null",
        shell=True,
        check=True,
    )
    tmp_cpio.replace(cpio_out)
    stage_meta.parent.mkdir(parents=True, exist_ok=True)
    stage_meta.write_text(meta_json, encoding="utf-8")
    return cpio_out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--plugin", action="append", default=[])
    ap.add_argument("--lang", choices=("cn", "jp"), default="cn")
    ap.add_argument("--sd-overlay", default=None)
    ap.add_argument("--fs-overlay", default=None)
    ap.add_argument("--strict-warmboot", action="store_true")
    ap.add_argument("--upstream-dir", default=None)
    ap.add_argument("--work-dir", default=None)
    args = ap.parse_args()
    out = stage(
        args.plugin,
        args.lang,
        args.sd_overlay,
        args.fs_overlay,
        strict_warmboot=args.strict_warmboot,
        upstream_dir=Path(args.upstream_dir) if args.upstream_dir else None,
        work_dir=Path(args.work_dir) if args.work_dir else None,
    )
    print(f"Staged {out}")
