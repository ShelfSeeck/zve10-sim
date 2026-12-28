"""Storage manager wrapping host NAND dir, initramfs staging, and screenshots."""
from __future__ import annotations

import io
import os
from pathlib import Path, PurePosixPath
import tarfile
import time
from typing import Any

from scripts import liveview_compose as lvc
from scripts.make_nand import NAND_DIR, ensure_nand_dir
from scripts.stage_initramfs import stage as stage_initramfs

from .config import BootOptions, ROOT
from .target_base import CapturedFrame


class StorageManager:
    def __init__(
        self,
        nand_dir: Path | None = None,
        work_dir: Path | None = None,
        upstream_dir: Path | None = None,
        harness_dir: Path | None = None,
        backup_bins: dict[str, str] | None = None,
        kmods: list[str] | None = None,
        patch_imdb_enabled: bool = True,
    ) -> None:
        self.last_cpio: Path | None = None
        self.work_dir: Path = work_dir or (ROOT / "work")
        self.nand_dir: Path = nand_dir or (work_dir / "nand" if work_dir is not None else NAND_DIR)
        self.upstream_dir: Path | None = upstream_dir
        self.harness_dir: Path | None = harness_dir
        self.backup_bins: dict[str, str] | None = backup_bins
        self.kmods: list[str] | None = kmods
        self.patch_imdb_enabled: bool = patch_imdb_enabled

    def ensure_nand(
        self,
        lang: str = "cn",
        force_reset: bool = False,
        sd_overlay: str | None = None,
        upstream_dir: Path | None = None,
        backup_bins: dict[str, str] | None = None,
        require_upstream: bool = False,
    ) -> Path:
        path = ensure_nand_dir(
            lang=lang,
            force_reset=force_reset,
            sd_overlay=sd_overlay,
            nand_dir=self.nand_dir,
            upstream_dir=upstream_dir or self.upstream_dir,
            backup_bins=backup_bins or self.backup_bins,
            require_upstream=require_upstream,
        )
        self.nand_dir = path
        return path

    def stage(
        self,
        opts: BootOptions,
        upstream_dir: Path | None = None,
        harness_dir: Path | None = None,
        backup_bins: dict[str, str] | None = None,
        kmods: list[str] | None = None,
    ) -> Path:
        cpio = stage_initramfs(
            plugins=opts.plugins,
            lang=opts.lang,
            sd_overlay=opts.sd_overlay or None,
            fs_overlay=opts.fs_overlay or None,
            guest_env=opts.guest_env or None,
            strict_warmboot=opts.strict_warmboot,
            upstream_dir=upstream_dir or self.upstream_dir,
            work_dir=self.work_dir,
            nand_dir=self.nand_dir,
            harness_dir=harness_dir or self.harness_dir,
            backup_bins=backup_bins or self.backup_bins,
            kmods=kmods if kmods is not None else self.kmods,
            patch_imdb_enabled=self.patch_imdb_enabled,
        )
        self.last_cpio = cpio
        return cpio

    def sync_file_to_nand(self, remote_path: str, data: bytes) -> bool:
        if not remote_path or remote_path.endswith(".simtmp"):
            return False
        p = PurePosixPath(remote_path)
        if ".." in p.parts:
            return False
        if remote_path.startswith("/setting/"):
            rel = remote_path[len("/setting/"):]
            sub = "setting"
        elif remote_path.startswith("/log/"):
            rel = remote_path[len("/log/"):]
            sub = "log"
        elif remote_path.startswith("/mnt/sd/"):
            rel = remote_path[len("/mnt/sd/"):]
            sub = "sd"
        else:
            return False
        if not rel:
            return False
        base = (self.nand_dir / sub).resolve()
        dst = (base / rel).resolve()
        if dst != base and base not in dst.parents:
            return False
        dst.parent.mkdir(parents=True, exist_ok=True)
        tmp = dst.with_name(dst.name + ".simtmp")
        tmp.write_bytes(data)
        tmp.replace(dst)
        return True

    def unpack_persist_tar(
        self,
        tar_bytes: bytes,
        sync_roots: tuple[str, ...] = (),
    ) -> int:
        if not tar_bytes:
            return 0
        count = 0
        base = self.nand_dir.resolve()
        extracted: set[Path] = set()
        with tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:*") as tf:
            for member in tf.getmembers():
                if not member.isfile():
                    continue
                name = member.name.lstrip("./")
                if not name or ".." in PurePosixPath(name).parts:
                    continue
                if name.startswith("mnt/sd/"):
                    name = "sd/" + name[len("mnt/sd/"):]
                if not (
                    name.startswith("setting/mode/")
                    or name == "setting/kemco.txt"
                    or name.startswith("log/")
                    or name.startswith("sd/")
                ):
                    continue
                dst = (base / name).resolve()
                if base not in dst.parents:
                    continue
                f = tf.extractfile(member)
                if f is None:
                    continue
                dst.parent.mkdir(parents=True, exist_ok=True)
                tmp = dst.with_name(dst.name + ".simtmp")
                tmp.write_bytes(f.read())
                os.chmod(tmp, (member.mode & 0o777) or 0o644)
                tmp.replace(dst)
                extracted.add(dst)
                count += 1

        for root in sync_roots:
            root_dir = (base / root).resolve()
            if (root_dir != base and base not in root_dir.parents) or not root_dir.is_dir():
                continue
            for existing in list(root_dir.rglob("*")):
                if existing.is_file() or existing.is_symlink():
                    if existing.resolve() not in extracted:
                        try:
                            existing.unlink()
                        except OSError:
                            pass
        return count

    def sync_from_guest(self, rpc: Any, log_cb: Any = None) -> None:
        cfg_ok = False
        try:
            rpc.exec_sh(
                "rm -f /tmp/.sim_persist_cfg.tar 2>/dev/null; "
                "tar -C / -cf /tmp/.sim_persist_cfg.tar setting/mode setting/kemco.txt 2>/dev/null || true",
                timeout=4.0,
            )
            cfg_ok = True
            cfg_bytes = rpc.get_file("/tmp/.sim_persist_cfg.tar", timeout=5.0)
            self.unpack_persist_tar(cfg_bytes, sync_roots=("setting/mode",))
        except (TimeoutError, RuntimeError) as exc:
            if log_cb:
                log_cb(f"[sim] persist cfg sync skipped (guest unresponsive): {exc}")
            return
        except Exception as exc:
            if log_cb:
                log_cb(f"[sim] persist cfg sync warn: {exc}")
        data_ok = False
        try:
            rpc.exec_sh(
                "rm -f /log/AccessLog.dat /log/AccessLog.bak /tmp/.sim_persist_data.tar 2>/dev/null; "
                "tar -C / -cf /tmp/.sim_persist_data.tar log mnt/sd 2>/dev/null || true",
                timeout=8.0,
            )
            data_ok = True
            data_bytes = rpc.get_file("/tmp/.sim_persist_data.tar", timeout=25.0)
            self.unpack_persist_tar(data_bytes, sync_roots=("log", "sd"))
        except Exception as exc:
            if log_cb:
                log_cb(f"[sim] persist data sync warn: {exc}")
        finally:
            if cfg_ok or data_ok:
                try:
                    rpc.exec_sh(
                        "rm -f /tmp/.sim_persist_cfg.tar /tmp/.sim_persist_data.tar 2>/dev/null || true",
                        timeout=2.0,
                    )
                except Exception:
                    pass

    def save_screenshot(
        self,
        raw_bytes: bytes | None,
        scene: str,
        out_dir: Path | None = None,
        frame: CapturedFrame | None = None,
    ) -> dict[str, Any]:
        target_dir = out_dir or (ROOT / "output" / "screenshots")
        target_dir.mkdir(parents=True, exist_ok=True)
        ts = time.strftime("%Y%m%d_%H%M%S")
        comp_p = target_dir / f"shot_{ts}_composed.png"
        raw_p = target_dir / f"shot_{ts}_raw.png"
        if frame is not None:
            comp_rgb = lvc.compose_raw_to_rgb24(
                frame.data,
                scene,
                width=frame.width,
                height=frame.height,
                pixel_format=frame.pixel_format,
                bg_rgb24=frame.bg_rgb24,
            )
            comp_p.write_bytes(
                lvc.encode_png_rgb24(comp_rgb, compress_level=1, width=frame.width, height=frame.height)
            )
            raw_p.write_bytes(
                lvc.encode_png(
                    lvc.decode_raw_rgba(
                        frame.data,
                        width=frame.width,
                        height=frame.height,
                        pixel_format=frame.pixel_format,
                    ),
                    compress_level=1,
                )
            )
        elif raw_bytes is not None:
            comp_rgb = lvc.compose_raw_to_rgb24(raw_bytes, scene)
            comp_p.write_bytes(lvc.encode_png_rgb24(comp_rgb, compress_level=1))
            raw_p.write_bytes(lvc.encode_png(lvc.decode_raw_rgba(raw_bytes), compress_level=1))
        return {"ok": True, "composed": str(comp_p), "raw": str(raw_p)}
