"""Reusable generation adapters: Gen1 Astra, Gen2 BIONZ XR, and Gen3 BIONZ XR2."""
from __future__ import annotations

from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import time
from typing import Any

from .capture import (
    FAST_SHM_MAGIC,
    FAST_SHM_MEMFD_OFFSET,
    FastShmFrameSource,
    HosdContainerSource,
    MmapFrameSource,
    QmpPagesFrameSource,
    QmpPhysFrameSource,
    QmpScreendumpSource,
)
from .config import BootOptions, ROOT, validate_uart_token
from .resources import validate_override_path
from .target_base import CameraTargetAdapter, FirmwareFault, PreflightResult, TargetManifest

_DEFAULT_GEN1_CMDLINE = (
    "console=ttyAM0,115200n8 cfg.uart=1 lpj=12000000 mem=1G@0 memrsv=0x1A5E000@0x02E68000 "
    "memrsv=128M@0x20000000:uc memrsv=128K@0x1ff00000 rdinit=/init loglevel=3"
)

# Gen2 BIONZ XR (CXD90057) shared protocol constants
MEMFD_OFFSET = FAST_SHM_MEMFD_OFFSET  # 0x3DE100000
DIAL_CCW_VAL = 0xFFFFFC00
DIAL_CW_VAL = 0x00000400

GEN2_MODE_DIAL_MAP: dict[str, int] = {
    "AUTO": 1,
    "P": 3,
    "S": 4,
    "A": 5,
    "M": 6,
    "MR1": 7,
    "MR2": 19,
    "MR3": 20,
}

GEN2_STILL_MOVIE_SQ_MAP: dict[str, int] = {
    "still": 1,
    "photo": 1,
    "movie": 2,
    "video": 2,
    "sq": 3,
    "s&q": 3,
}

# Event types for fast-shm / app32 / fx30_mailbox
EV_KEY = 1
EV_DIAL = 2
EV_TOUCH = 3
EV_MODE_DIAL = 4
EV_SHOOT_SWITCH = 5

_APP32_PKT_STRUCT = struct.Struct("<8I")  # 32B: magic, type, code, value, x, y, flags, seq
_APP32_MAGIC = 0x32335041  # "AP32"
_FX30_MBX_STRUCT = struct.Struct("<8I")  # 32B: magic, cmd, code, value, arg0, arg1, flags, seq
_FX30_MBX_MAGIC = 0x30335846  # "FX30"

# CXD90057 (Gen2 BIONZ XR) architectural tables
CXD90057_IOMAPS: list[dict[str, Any]] = [
    {"name": "gic_dist", "base": 0x08000000, "size": 0x00010000},
    {"name": "gic_cpu", "base": 0x08010000, "size": 0x00010000},
    {"name": "uart0", "base": 0x09000000, "size": 0x00001000},
    {"name": "ipc_mailbox", "base": 0xF0100000, "size": 0x00010000},
    {"name": "hosd_ctrl", "base": 0xF2000000, "size": 0x00100000},
    {"name": "sdhci0", "base": 0xF4100000, "size": 0x00010000},
]

CXD90057_WORKSPACE_RESERVE: list[tuple[int, int]] = [
    (0x3DE100000, 0x00800000),  # 8 MiB fast-shm / HOSD host bridge window
    (0x3E0000000, 0x02000000),  # 32 MiB BIONZ XR IPC/DMA workspace
]

CXD90057_BLACKLIST: tuple[str, ...] = (
    "liro.ko",
    "wlan.ko",
    "bt_drv.ko",
    "nfc_drv.ko",
    "usb_pd.ko",
    "sensor_isp.ko",
    "lens_ctrl.ko",
    "InfraRemote",
    "InfraStreamingUsb",
)

# CXD90201 (Gen3 BIONZ XR2 / A7M5) architectural constants
GEN3_LCD_RANGE: tuple[int, int] = (0x2F0000000, 0x2F0800000)

CXD90201_BLACKLIST: tuple[str, ...] = (
    "liro.ko",
    "wlan_xr2.ko",
    "bt_xr2.ko",
    "ai_npu.ko",
    "isp_front.ko",
    "cfexpress_hw.ko",
    "usb_pd_xr2.ko",
    "thermal_hw.ko",
    "InfraRemote",
    "InfraStreamingUsb",
)

_MEMRSV_TOKEN_RE = re.compile(r"\bmemrsv=[^\s,;\"']+")
_FDT_MAGIC = 0xD00DFEED


def _parse_int_code(raw: str | int) -> int:
    if isinstance(raw, int):
        return raw
    s = str(raw).strip()
    return int(s, 0)


def parse_kemco_memrsv_text(text: str) -> list[str]:
    """Extract deduplicated `memrsv=...` kernel cmdline entries from kemco.txt contents."""
    found: list[str] = []
    seen: set[str] = set()
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        for match in _MEMRSV_TOKEN_RE.findall(stripped):
            if match not in seen:
                seen.add(match)
                found.append(match)
        if "=" in stripped:
            key, val = stripped.split("=", 1)
            k = key.strip()
            v = val.strip()
            if k.startswith("memrsv.") and v:
                token = f"memrsv={v}"
                if token not in seen:
                    seen.add(token)
                    found.append(token)
    return found


def extract_kemco_memrsv(kemco_path: Path) -> list[str]:
    """Read a kemco.txt file and return extracted `memrsv=...` kernel cmdline entries."""
    if not kemco_path.is_file():
        return []
    return parse_kemco_memrsv_text(kemco_path.read_text(encoding="utf-8", errors="replace"))


def _parse_memrsv_pairs(tokens: list[str]) -> list[tuple[int, int]]:
    """Parse `memrsv=<size>@<addr>[:attr]` tokens into (addr, size) integer pairs."""
    pairs: list[tuple[int, int]] = []
    units = {"k": 1024, "m": 1024 * 1024, "g": 1024 * 1024 * 1024}
    for tok in tokens:
        body = tok.split("=", 1)[1] if "=" in tok else tok
        body = body.split(":", 1)[0]
        if "@" not in body:
            continue
        sz_s, addr_s = body.split("@", 1)
        sz_s = sz_s.strip()
        addr_s = addr_s.strip()
        try:
            mult = 1
            if sz_s and sz_s[-1].lower() in units:
                mult = units[sz_s[-1].lower()]
                sz_s = sz_s[:-1]
            size = int(sz_s, 0) * mult
            addr = int(addr_s, 0)
            if size > 0:
                pairs.append((addr, size))
        except ValueError:
            continue
    return pairs


def _patch_fdt_binary_memrsv(blob: bytes, extra_memrsv: list[tuple[int, int]]) -> bytes:
    """Minimal FDT v17 header validator and mem_rsvmap appender fallback when libfdt/dtc are absent."""
    if len(blob) < 40:
        return blob
    magic, totalsize, off_struct, off_strings, off_rsvmap, version, last_comp, boot_cpuid, sz_strings, sz_struct = (
        struct.unpack_from(">10I", blob, 0)
    )
    if magic != _FDT_MAGIC or not extra_memrsv:
        return blob
    # Find end of existing mem_rsvmap (terminated by (0, 0))
    existing: list[tuple[int, int]] = []
    pos = off_rsvmap
    while pos + 16 <= off_struct and pos + 16 <= len(blob):
        a, s = struct.unpack_from(">QQ", blob, pos)
        if a == 0 and s == 0:
            break
        existing.append((a, s))
        pos += 16
    seen = set(existing)
    added = [p for p in extra_memrsv if p not in seen]
    if not added:
        return blob
    new_rsv = bytearray()
    for a, s in existing + added:
        new_rsv.extend(struct.pack(">QQ", a, s))
    new_rsv.extend(struct.pack(">QQ", 0, 0))

    delta = len(new_rsv) - ((pos + 16) - off_rsvmap)
    if delta < 0:
        return blob
    out = bytearray()
    out.extend(blob[:off_rsvmap])
    out.extend(new_rsv)
    out.extend(blob[pos + 16 :])
    new_off_struct = off_struct + delta
    new_off_strings = off_strings + delta
    new_totalsize = len(out)
    struct.pack_into(
        ">10I",
        out,
        0,
        magic,
        new_totalsize,
        new_off_struct,
        new_off_strings,
        off_rsvmap,
        version,
        last_comp,
        boot_cpuid,
        sz_strings,
        sz_struct,
    )
    return bytes(out)


def patch_dtb_file(
    src_dtb: Path,
    dst_dtb: Path,
    bootargs: str = "",
    extra_memrsv: list[tuple[int, int]] | None = None,
    dtc_bin: Path | None = None,
) -> Path:
    """Patch a Flattened Device Tree (DTB) using libfdt, dtc, or pure-Python FDT fallback."""
    dst_dtb.parent.mkdir(parents=True, exist_ok=True)
    raw = src_dtb.read_bytes()
    rsv_list = list(extra_memrsv or [])

    # Strategy 1: python libfdt
    try:
        import libfdt  # type: ignore[import-not-found]

        fdt = libfdt.Fdt(bytearray(raw))
        for addr, size in rsv_list:
            fdt.add_mem_rsv(addr, size)
        if bootargs:
            chosen = fdt.path_offset("/chosen", quiet=(libfdt.NOTFOUND,))
            if chosen < 0:
                chosen = fdt.add_subnode(0, "chosen")
            fdt.setprop_str(chosen, "bootargs", bootargs)
        fdt.pack()
        dst_dtb.write_bytes(bytes(fdt.as_bytearray()))
        return dst_dtb
    except ImportError:
        pass

    # Strategy 2: dtc decompile -> patch -> recompile
    dtc_exe = str(dtc_bin) if (dtc_bin and dtc_bin.is_file()) else shutil.which("dtc")
    if dtc_exe and len(raw) >= 4 and struct.unpack_from(">I", raw, 0)[0] == _FDT_MAGIC:
        dec = subprocess.run([dtc_exe, "-I", "dtb", "-O", "dts"], input=raw, capture_output=True)
        if dec.returncode == 0:
            dts = dec.stdout.decode("utf-8", errors="replace")
            if rsv_list:
                rsv_lines = "".join(f"/memreserve/ 0x{a:x} 0x{s:x};\n" for a, s in rsv_list)
                dts = dts.replace("/dts-v1/;", f"/dts-v1/;\n{rsv_lines}", 1)
            if bootargs:
                escaped = bootargs.replace("\\", "\\\\").replace('"', '\\"')
                if "bootargs =" in dts:
                    dts = re.sub(r'bootargs\s*=\s*"[^"]*";', f'bootargs = "{escaped}";', dts, count=1)
                elif "chosen {" in dts:
                    dts = dts.replace("chosen {", f'chosen {{\n\t\tbootargs = "{escaped}";', 1)
            enc = subprocess.run(
                [dtc_exe, "-I", "dts", "-O", "dtb", "-o", str(dst_dtb)],
                input=dts.encode("utf-8"),
                capture_output=True,
            )
            if enc.returncode == 0 and dst_dtb.is_file():
                return dst_dtb

    # Strategy 3: pure-Python FDT mem_rsvmap patcher
    patched = _patch_fdt_binary_memrsv(raw, rsv_list)
    dst_dtb.write_bytes(patched)
    return dst_dtb


class Gen1AstraAdapter(CameraTargetAdapter):
    """Shared Gen1 Astra ARMv7 adapter for ZV-E10, A7M3, and A7C."""

    generation = "gen1_astra"

    @property
    def exception_policy(self) -> str:
        return str(self.manifest.boot.get("exception_policy", "auto_escape"))

    @property
    def harness_bin_dir(self) -> Path:
        raw = self.manifest.boot.get("harness_bin_dir")
        if raw:
            p = Path(str(raw))
            return p if p.is_absolute() else (self.root / p)
        per_model = self.root / "work" / "bin" / self.target_id
        return per_model if per_model.is_dir() else (self.root / "work" / "bin")

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        up_str = preflight.resolved.get("upstream_dir") or preflight.upstream_dir
        up_dir = Path(up_str) if up_str else None
        backup_bins = self.manifest.boot.get("backup_bins")
        kmods = self.manifest.boot.get("kmods")

        if hasattr(storage, "upstream_dir"):
            storage.upstream_dir = up_dir
        if hasattr(storage, "harness_dir"):
            storage.harness_dir = self.harness_bin_dir
        if hasattr(storage, "backup_bins") and isinstance(backup_bins, dict):
            storage.backup_bins = backup_bins
        if hasattr(storage, "kmods") and isinstance(kmods, list):
            storage.kmods = kmods
        if hasattr(storage, "patch_imdb_enabled"):
            storage.patch_imdb_enabled = bool(self.manifest.boot.get("patch_imdb", True))

        storage.ensure_nand(
            lang=opts.lang,
            force_reset=force_reset_nand,
            sd_overlay=opts.sd_overlay or None,
        )
        cpio = storage.stage(opts)
        artifacts = {
            "cpio": cpio,
            "qemu_bin": preflight.resolved.get("qemu_bin") or "",
            "kernel_img": preflight.resolved.get("kernel_img") or "",
            "upstream_dir": up_str,
        }
        self.boot_artifacts = artifacts
        return artifacts

    def build_qemu_command(
        self,
        boot_artifacts: dict[str, Any],
        qmp_sock: Path,
        ser_sock: Path,
        shm_ram: Path,
    ) -> list[str]:
        qcfg = self.manifest.qemu
        machine = str(qcfg.get("machine") or self.target_id)
        mem_id = str(qcfg.get("mem_backend_id") or f"{machine}ram")
        cpu = str(qcfg.get("cpu") or "cortex-a9")
        smp = int(qcfg.get("smp", 1))
        ram_mb = int(qcfg.get("ram_mb", 1024))
        tb_size = int(qcfg.get("tb_size", 512))
        cmdline = str(qcfg.get("cmdline") or _DEFAULT_GEN1_CMDLINE)
        qemu_bin = str(boot_artifacts.get("qemu_bin") or "").strip()
        kernel_img = str(boot_artifacts.get("kernel_img") or "").strip()
        if not qemu_bin:
            raise RuntimeError(f"Missing qemu_bin in boot artifacts for {self.target_id}")
        if not kernel_img:
            raise RuntimeError(f"Missing kernel_img in boot artifacts for {self.target_id}")
        cpio_path = boot_artifacts.get("cpio")

        cmd = [
            qemu_bin,
            "-M", f"{machine},memory-backend={mem_id}",
            "-cpu", cpu, "-smp", str(smp), "-m", str(ram_mb),
            "-object", f"memory-backend-file,id={mem_id},size={ram_mb}M,mem-path={shm_ram},share=on",
            "-accel", f"tcg,tb-size={tb_size}",
            "-kernel", kernel_img,
        ]
        if cpio_path is not None:
            cmd.extend(["-initrd", str(cpio_path)])

        # Optionally preload external official Sony RTOS coprocessor firmware (av-cam.bin)
        # into reserved RAM when present under upstream_dir/work/boot/av-cam.bin.
        raw_avcam_addr = self.manifest.boot.get("avcam_addr")
        avcam_addr: int | None = None
        if raw_avcam_addr is not None:
            avcam_addr = int(raw_avcam_addr, 0) if isinstance(raw_avcam_addr, str) else int(raw_avcam_addr)

        avcam_path: Path | None = None
        if boot_artifacts.get("avcam_bin"):
            avcam_path = Path(str(boot_artifacts["avcam_bin"]))
        elif boot_artifacts.get("upstream_dir"):
            avcam_path = Path(str(boot_artifacts["upstream_dir"])) / "work" / "boot" / "av-cam.bin"

        if avcam_addr is not None and avcam_path is not None and avcam_path.is_file():
            try:
                avcam_size = avcam_path.stat().st_size
                ram_bytes = ram_mb * 1024 * 1024
                if avcam_addr >= 0 and avcam_size > 0 and avcam_addr + avcam_size <= ram_bytes:
                    cmd.extend(["-device", f"loader,file={avcam_path},addr=0x{avcam_addr:x},force-raw=on"])
            except OSError:
                pass

        cmd.extend([
            "-append", cmdline,
            "-display", "none", "-monitor", "none", "-no-reboot",
            "-qmp", f"unix:{qmp_sock},server=on,wait=off",
            "-serial", f"unix:{ser_sock},server=on,wait=off",
        ])
        return cmd

    def create_frame_sources(
        self,
        qmp: Any,
        boot_artifacts: dict[str, Any] | None = None,
    ) -> list[Any]:
        del boot_artifacts
        disp = self.display
        return [
            MmapFrameSource(
                shm_ram=self.shm_ram,
                ram_size=self.ram_size,
                fb_bytes=disp.fb_bytes,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
            ),
            QmpPhysFrameSource(
                qmp=qmp,
                ram_size=self.ram_size,
                fb_bytes=disp.fb_bytes,
                shm_page=self.shm_page,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
            ),
            QmpPagesFrameSource(qmp=qmp, fb_bytes=disp.fb_bytes, shm_page=self.shm_page),
        ]

    def send_key(self, code: str, action: str, hold_ms: int, serial: Any) -> dict[str, Any]:
        resolved = self.resolve_key_code(code)
        validate_uart_token(resolved, "code")
        validate_uart_token(action, "action")
        if action == "long":
            serial.send_cmd(f"KEYIN {resolved} press")
            time.sleep(max(0.05, min(10.0, hold_ms / 1000.0)))
            serial.send_cmd(f"KEYIN {resolved} release")
        else:
            serial.send_cmd(f"KEYIN {resolved} {action}")
        return {"ok": True, "transport": "uart"}

    def send_dial(self, target: str, delta: int, serial: Any) -> dict[str, Any]:
        validate_uart_token(target, "target")
        clamped = max(-32, min(32, int(delta)))
        serial.send_cmd(f"DIAL {target} {clamped}")
        return {"ok": True, "transport": "uart"}

    def send_touch(
        self,
        action: str,
        x: int,
        y: int,
        x2: int,
        y2: int,
        steps: int,
        serial: Any,
    ) -> dict[str, Any]:
        validate_uart_token(action, "action")
        if action == "swipe":
            n_steps = max(2, min(30, int(steps)))
            serial.send_cmd(f"TOUCH down {int(x)} {int(y)}")
            for i in range(1, n_steps + 1):
                mx = int(x + (x2 - x) * i / n_steps)
                my = int(y + (y2 - y) * i / n_steps)
                time.sleep(0.018)
                serial.send_cmd(f"TOUCH move {mx} {my}")
            serial.send_cmd(f"TOUCH up {int(x2)} {int(y2)}")
        else:
            serial.send_cmd(f"TOUCH {action} {int(x)} {int(y)}")
        return {"ok": True, "transport": "uart"}

    def set_still_movie_sq(self, mode: str | int, serial: Any) -> dict[str, Any]:
        norm = str(mode).strip().lower()
        if norm in ("1", "still", "photo"):
            tok = "still"
        elif norm in ("2", "movie", "video"):
            tok = "movie"
        elif norm in ("3", "sq", "s&q"):
            tok = "sq"
        else:
            raise ValueError(f"Unsupported shoot mode: {mode!r}")
        validate_uart_token(tok, "shoot_mode")
        serial.send_cmd(f"SHOOTMODE {tok}")
        return {"ok": True, "shoot_mode": tok, "transport": "uart"}


class Gen2BionzXrAdapter(CameraTargetAdapter):
    """Shared Gen2 BIONZ XR (CXD90057 / AArch64) adapter for A7C2, A7M4, FX30, and A7CR."""

    generation = "gen2_bionz_xr"
    IOMAPS = CXD90057_IOMAPS
    WORKSPACE_RESERVE = CXD90057_WORKSPACE_RESERVE
    BLACKLIST = CXD90057_BLACKLIST
    FAST_SHM_MAGIC = FAST_SHM_MAGIC
    MEMFD_OFFSET = MEMFD_OFFSET
    MODE_DIAL_MAP = GEN2_MODE_DIAL_MAP
    STILL_MOVIE_SQ_MAP = GEN2_STILL_MOVIE_SQ_MAP
    DIAL_CCW = DIAL_CCW_VAL
    DIAL_CW = DIAL_CW_VAL

    def __init__(
        self,
        manifest: TargetManifest,
        root: Path = ROOT,
        resource_manager: Any | None = None,
        overrides: dict[str, str] | None = None,
    ) -> None:
        super().__init__(manifest, root=root, resource_manager=resource_manager, overrides=overrides)
        self._fast_shm: FastShmFrameSource | None = None
        self._sd_inserted: bool = False
        self._sd_image: Path | None = None
        self._mode_dial: str = "M"
        self._still_movie_sq: str = "still"
        self._pkt_seq: int = 0

    @property
    def exception_policy(self) -> str:
        return str(self.manifest.boot.get("exception_policy", "fault_halt"))

    @property
    def fast_shm_path(self) -> Path:
        custom = self.manifest.capture.get("fast_shm_path")
        if custom:
            return Path(str(custom))
        return Path(f"/dev/shm/sony_sim_{self.target_id}_fast.bin")

    @property
    def hosd_container_path(self) -> Path:
        custom = self.manifest.capture.get("hosd_path")
        if custom:
            return Path(str(custom))
        return self.work_dir / "hosd_frame.bin"

    @property
    def app32_sock_path(self) -> Path:
        custom = self.manifest.input.get("app32_sock")
        if custom:
            return Path(str(custom))
        return self.work_dir / "app32.sock"

    @property
    def fx30_mailbox_sock_path(self) -> Path:
        custom = self.manifest.input.get("fx30_mailbox_sock")
        if custom:
            return Path(str(custom))
        return self.work_dir / "fx30-mailbox.sock"

    def extract_memrsv(self, upstream_dir: Path | None) -> list[str]:
        candidates: list[Path] = []
        if upstream_dir is not None:
            for rel in ("kemco.txt", "work/setting/kemco.txt", "overwrite/setting/kemco.txt"):
                candidates.append(upstream_dir / rel)
        candidates.append(self.nand_dir / "setting" / "kemco.txt")
        tokens: list[str] = []
        seen: set[str] = set()
        for p in candidates:
            for tok in extract_kemco_memrsv(p):
                if tok not in seen:
                    seen.add(tok)
                    tokens.append(tok)
        return tokens

    def stage_overlays(self, upstream_dir: Path | None, opts: BootOptions) -> Path:
        staged = self.work_dir / "overwrite_staged"
        if staged.exists():
            shutil.rmtree(staged)
        staged.mkdir(parents=True, exist_ok=True)

        if upstream_dir is not None:
            ov_src = upstream_dir / "overwrite"
            if ov_src.is_dir():
                shutil.copytree(ov_src, staged, symlinks=True, dirs_exist_ok=True)

        # Strip blacklisted modules/files that cannot execute in QEMU
        blacklist = set(self.BLACKLIST) | set(self.manifest.boot.get("blacklist") or [])
        for p in list(staged.rglob("*")):
            if (p.is_file() or p.is_symlink()) and p.name in blacklist:
                try:
                    p.unlink()
                except OSError:
                    pass

        if opts.fs_overlay:
            fs_ov = Path(opts.fs_overlay)
            if not fs_ov.is_dir():
                raise FileNotFoundError(f"fs_overlay directory not found: {opts.fs_overlay}")
            shutil.copytree(fs_ov, staged, symlinks=True, dirs_exist_ok=True)

        if opts.plugins:
            pdir = staged / "usr" / "lib" / "sim-plugins"
            pdir.mkdir(parents=True, exist_ok=True)
            for idx, raw_p in enumerate(opts.plugins):
                sp = Path(raw_p)
                if sp.is_file():
                    shutil.copy2(sp, pdir / f"{idx}_{sp.name}")

        return staged

    def ensure_sd_image(self, sd_overlay: str | None = None, size_mb: int = 64) -> Path:
        sd_img = self.work_dir / "sd_card.img"
        sd_img.parent.mkdir(parents=True, exist_ok=True)
        if not sd_img.is_file():
            with sd_img.open("wb") as fp:
                fp.truncate(size_mb * 1024 * 1024)
            if shutil.which("mkfs.vfat"):
                subprocess.run(
                    ["mkfs.vfat", "-F", "32", "-n", self.target_id.upper()[:11], str(sd_img)],
                    check=False,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
        if sd_overlay and Path(sd_overlay).is_dir() and shutil.which("mcopy"):
            for item in Path(sd_overlay).iterdir():
                subprocess.run(
                    ["mcopy", "-o", "-s", "-i", str(sd_img), str(item), "::/"],
                    check=False,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
        self._sd_image = sd_img
        self._sd_inserted = True
        return sd_img

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        del storage, force_reset_nand
        self.work_dir.mkdir(parents=True, exist_ok=True)
        up_str = preflight.resolved.get("upstream_dir") or preflight.upstream_dir
        up_dir = Path(up_str) if up_str else None

        memrsv_tokens = self.extract_memrsv(up_dir)
        base_cmdline = str(
            self.manifest.qemu.get("cmdline")
            or "console=ttyAMA0,115200n8 earlycon=pl011,0x09000000 rdinit=/init loglevel=3"
        )
        full_cmdline = " ".join([base_cmdline] + [t for t in memrsv_tokens if t not in base_cmdline]).strip()

        dtb_out: Path | None = None
        dtb_src_str = preflight.resolved.get("dtb") or ""
        if not dtb_src_str and up_dir is not None:
            cand = up_dir / "virt-packed.dtb"
            if cand.is_file():
                dtb_src_str = str(cand)
        if dtb_src_str and Path(dtb_src_str).is_file():
            rsv_pairs = list(self.WORKSPACE_RESERVE) + _parse_memrsv_pairs(memrsv_tokens)
            dtc_str = preflight.resolved.get("dtc_bin") or ""
            dtb_out = patch_dtb_file(
                Path(dtb_src_str),
                self.work_dir / "virt-patched.dtb",
                bootargs=full_cmdline,
                extra_memrsv=rsv_pairs,
                dtc_bin=Path(dtc_str) if dtc_str else None,
            )

        staged_ov = self.stage_overlays(up_dir, opts)
        sd_img = self.ensure_sd_image(sd_overlay=opts.sd_overlay or None)

        artifacts = {
            "qemu_bin": preflight.resolved.get("qemu_bin") or "qemu-system-aarch64",
            "kernel_img": preflight.resolved.get("kernel_img") or "",
            "initrd": preflight.resolved.get("initrd") or "",
            "firmware_path": preflight.resolved.get("firmware_path") or "",
            "dtb": dtb_out,
            "cmdline": full_cmdline,
            "memrsv_tokens": memrsv_tokens,
            "overwrite_dir": staged_ov,
            "sd_img": sd_img,
            "upstream_dir": up_str,
        }
        self.boot_artifacts = artifacts
        return artifacts

    def build_qemu_command(
        self,
        boot_artifacts: dict[str, Any],
        qmp_sock: Path,
        ser_sock: Path,
        shm_ram: Path,
    ) -> list[str]:
        qcfg = self.manifest.qemu
        qemu_bin = str(boot_artifacts.get("qemu_bin") or "qemu-system-aarch64")
        machine = str(qcfg.get("machine") or "virt")
        cpu = str(qcfg.get("cpu") or "cortex-a53")
        smp = int(qcfg.get("smp", 4))
        ram_mb = int(qcfg.get("ram_mb", 4096))
        mem_id = str(qcfg.get("mem_backend_id") or f"{self.target_id}ram")
        cmdline = str(boot_artifacts.get("cmdline") or qcfg.get("cmdline") or "")

        cmd = [
            qemu_bin,
            "-M", f"{machine},memory-backend={mem_id}",
            "-cpu", cpu,
            "-smp", str(smp),
            "-m", str(ram_mb),
            "-object", f"memory-backend-file,id={mem_id},size={ram_mb}M,mem-path={shm_ram},share=on",
            "-accel", f"tcg,tb-size={int(qcfg.get('tb_size', 512))}",
        ]
        if boot_artifacts.get("kernel_img"):
            cmd.extend(["-kernel", str(boot_artifacts["kernel_img"])])
        if boot_artifacts.get("initrd"):
            cmd.extend(["-initrd", str(boot_artifacts["initrd"])])
        if boot_artifacts.get("dtb"):
            cmd.extend(["-dtb", str(boot_artifacts["dtb"])])
        if cmdline:
            cmd.extend(["-append", cmdline])
        if boot_artifacts.get("sd_img") and self.manifest.capabilities.sd_hotplug:
            cmd.extend([
                "-drive", f"if=none,id=sd0,format=raw,file={boot_artifacts['sd_img']}",
            ])
        for arg in qcfg.get("extra_args") or []:
            cmd.append(str(arg))
        cmd.extend([
            "-display", "none", "-monitor", "none", "-no-reboot",
            "-qmp", f"unix:{qmp_sock},server=on,wait=off",
            "-serial", f"unix:{ser_sock},server=on,wait=off",
        ])
        return cmd

    def create_frame_sources(
        self,
        qmp: Any,
        boot_artifacts: dict[str, Any] | None = None,
    ) -> list[Any]:
        del boot_artifacts
        disp = self.display
        shm_off = int(self.manifest.capture.get("fast_shm_offset", 0))
        use_memfd = bool(self.manifest.capture.get("fast_shm_in_ram", False))
        fast_path = self.shm_ram if use_memfd else self.fast_shm_path
        fast_offset = int(self.manifest.capture.get("memfd_offset", self.MEMFD_OFFSET)) if use_memfd else shm_off
        self._fast_shm = FastShmFrameSource(shm_path=fast_path, offset=fast_offset, writable=True)

        return [
            self._fast_shm,
            HosdContainerSource(container_path=self.hosd_container_path),
            MmapFrameSource(
                shm_ram=self.shm_ram,
                ram_size=self.ram_size,
                fb_bytes=disp.fb_bytes,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
            ),
            QmpScreendumpSource(qmp=qmp, dump_path=self.work_dir / "screendump.ppm"),
            QmpPhysFrameSource(
                qmp=qmp,
                ram_size=self.ram_size,
                fb_bytes=disp.fb_bytes,
                shm_page=self.shm_page,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
            ),
        ]

    def _send_unix_packet(self, sock_path: Path, payload: bytes) -> bool:
        if not sock_path.exists():
            return False
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(0.5)
        try:
            s.connect(str(sock_path))
            s.sendall(payload)
            return True
        except OSError:
            return False
        finally:
            s.close()

    def _dispatch_gen2_event(
        self,
        event_type: int,
        code: int,
        value: int,
        x: int = 0,
        y: int = 0,
        flags: int = 0,
        serial: Any = None,
    ) -> dict[str, Any]:
        """Priority: fast-shm SPSC ring -> app32_server -> fx30_mailbox."""
        self._pkt_seq = (self._pkt_seq + 1) & 0xFFFFFFFF

        # 1) fast-shm 64-slot SPSC ring
        if self._fast_shm is not None and self._fast_shm.push_key_event(
            event_type=event_type, code=code, value=value, x=x, y=y, flags=flags
        ):
            return {"ok": True, "transport": "fast_shm", "code": code, "value": value}

        # 2) app32_server (32-byte packet over UNIX socket)
        app32_pkt = _APP32_PKT_STRUCT.pack(
            _APP32_MAGIC,
            event_type & 0xFFFFFFFF,
            code & 0xFFFFFFFF,
            value & 0xFFFFFFFF,
            x & 0xFFFFFFFF,
            y & 0xFFFFFFFF,
            flags & 0xFFFFFFFF,
            self._pkt_seq,
        )
        if self._send_unix_packet(self.app32_sock_path, app32_pkt):
            return {"ok": True, "transport": "app32_server", "code": code, "value": value}

        # 3) fx30_mailbox (32-byte mailbox packet over UNIX socket or serial fallback)
        mbx_pkt = _FX30_MBX_STRUCT.pack(
            _FX30_MBX_MAGIC,
            event_type & 0xFFFFFFFF,
            code & 0xFFFFFFFF,
            value & 0xFFFFFFFF,
            x & 0xFFFFFFFF,
            y & 0xFFFFFFFF,
            flags & 0xFFFFFFFF,
            self._pkt_seq,
        )
        if self._send_unix_packet(self.fx30_mailbox_sock_path, mbx_pkt):
            return {"ok": True, "transport": "fx30_mailbox", "code": code, "value": value}

        if serial is not None and serial.is_connected():
            serial.send_cmd(
                f"FX30_MAILBOX {event_type} 0x{code & 0xFFFFFFFF:x} 0x{value & 0xFFFFFFFF:x} {int(x)} {int(y)}"
            )
            return {"ok": True, "transport": "fx30_mailbox_serial", "code": code, "value": value}

        return {"ok": False, "transport": "none", "error": "No Gen2 input transport connected"}

    def send_key(self, code: str, action: str, hold_ms: int, serial: Any) -> dict[str, Any]:
        """Momentary key semantics: press=1, release=0, click=1->0."""
        resolved = self.resolve_key_code(code)
        code_int = _parse_int_code(resolved)
        act = str(action or "click").lower()
        if act == "press":
            return self._dispatch_gen2_event(EV_KEY, code_int, 1, serial=serial)
        if act == "release":
            return self._dispatch_gen2_event(EV_KEY, code_int, 0, serial=serial)
        if act == "long":
            r1 = self._dispatch_gen2_event(EV_KEY, code_int, 1, serial=serial)
            time.sleep(max(0.05, min(10.0, hold_ms / 1000.0)))
            r2 = self._dispatch_gen2_event(EV_KEY, code_int, 0, serial=serial)
            return r2 if r2.get("ok") else r1
        # click: momentary 1 -> 0
        r1 = self._dispatch_gen2_event(EV_KEY, code_int, 1, serial=serial)
        time.sleep(0.025)
        r2 = self._dispatch_gen2_event(EV_KEY, code_int, 0, serial=serial)
        return r2 if r2.get("ok") else r1

    def send_dial(self, target: str, delta: int, serial: Any) -> dict[str, Any]:
        """Dial single-event 0xFFFFFC00 (CCW) / 0x00000400 (CW) with NO release event."""
        validate_uart_token(target, "target")
        clamped = max(-32, min(32, int(delta)))
        if clamped == 0:
            return {"ok": True, "transport": "noop", "events": 0}
        dial_codes = self.manifest.input.get("dial_codes") or {}
        raw_code = dial_codes.get(target, 0x100)
        code_int = _parse_int_code(raw_code)
        val = self.DIAL_CW if clamped > 0 else self.DIAL_CCW
        last: dict[str, Any] = {"ok": True}
        for _ in range(abs(clamped)):
            last = self._dispatch_gen2_event(EV_DIAL, code_int, val, serial=serial)
        last["events"] = abs(clamped)
        last["release_sent"] = False
        return last

    def send_touch(
        self,
        action: str,
        x: int,
        y: int,
        x2: int,
        y2: int,
        steps: int,
        serial: Any,
    ) -> dict[str, Any]:
        act = str(action or "tap").lower()
        if act == "down":
            return self._dispatch_gen2_event(EV_TOUCH, 1, 1, x=int(x), y=int(y), serial=serial)
        if act == "move":
            return self._dispatch_gen2_event(EV_TOUCH, 2, 1, x=int(x), y=int(y), serial=serial)
        if act == "up":
            return self._dispatch_gen2_event(EV_TOUCH, 0, 0, x=int(x), y=int(y), serial=serial)
        if act == "swipe":
            n_steps = max(2, min(30, int(steps)))
            self._dispatch_gen2_event(EV_TOUCH, 1, 1, x=int(x), y=int(y), serial=serial)
            for i in range(1, n_steps + 1):
                mx = int(x + (x2 - x) * i / n_steps)
                my = int(y + (y2 - y) * i / n_steps)
                time.sleep(0.015)
                self._dispatch_gen2_event(EV_TOUCH, 2, 1, x=mx, y=my, serial=serial)
            return self._dispatch_gen2_event(EV_TOUCH, 0, 0, x=int(x2), y=int(y2), serial=serial)
        # tap: down -> up
        self._dispatch_gen2_event(EV_TOUCH, 1, 1, x=int(x), y=int(y), serial=serial)
        time.sleep(0.02)
        return self._dispatch_gen2_event(EV_TOUCH, 0, 0, x=int(x), y=int(y), serial=serial)

    def set_mode_dial(self, mode: str | int, serial: Any) -> dict[str, Any]:
        if isinstance(mode, int):
            val = mode
            inv = {v: k for k, v in self.MODE_DIAL_MAP.items()}
            if val not in inv:
                raise ValueError(f"Unsupported Gen2 mode dial value: {mode!r}")
            label = inv[val]
        else:
            label = str(mode).strip().upper()
            if label not in self.MODE_DIAL_MAP:
                raise ValueError(
                    f"Unsupported mode dial {mode!r}; expected one of {sorted(self.MODE_DIAL_MAP)}"
                )
            val = self.MODE_DIAL_MAP[label]

        self._mode_dial = label
        if self._fast_shm is not None:
            self._fast_shm.set_mode_status(mode_val=val)
        mode_code = _parse_int_code((self.manifest.input.get("mode_dial_code")) or 0x200)
        res = self._dispatch_gen2_event(EV_MODE_DIAL, mode_code, val, serial=serial)
        return {"ok": True, "mode": label, "value": val, "transport": res.get("transport", "state")}

    def set_still_movie_sq(self, mode: str | int, serial: Any) -> dict[str, Any]:
        if isinstance(mode, int):
            if mode not in (1, 2, 3):
                raise ValueError(f"Unsupported Still/Movie/SQ value: {mode!r}")
            val = mode
            label = {1: "still", 2: "movie", 3: "sq"}[val]
        else:
            key = str(mode).strip().lower()
            if key not in self.STILL_MOVIE_SQ_MAP:
                raise ValueError(f"Unsupported Still/Movie/SQ mode: {mode!r}")
            val = self.STILL_MOVIE_SQ_MAP[key]
            label = {1: "still", 2: "movie", 3: "sq"}[val]

        self._still_movie_sq = label
        if self._fast_shm is not None:
            self._fast_shm.set_mode_status(shoot_val=val)
        sw_code = _parse_int_code((self.manifest.input.get("shoot_switch_code")) or 0x201)
        res = self._dispatch_gen2_event(EV_SHOOT_SWITCH, sw_code, val, serial=serial)
        return {"ok": True, "shoot_mode": label, "value": val, "transport": res.get("transport", "state")}

    def sd_action(
        self,
        action: str,
        image_path: str | None,
        qmp: Any,
        serial: Any,
    ) -> dict[str, Any]:
        del serial
        act = str(action or "status").strip().lower()
        if act not in ("status", "insert", "eject", "create"):
            raise ValueError(f"Unsupported SD action: {action!r}")
        if act == "status":
            return {
                "ok": True,
                "inserted": self._sd_inserted,
                "image": str(self._sd_image) if self._sd_image else "",
            }
        if act == "create":
            img = self.ensure_sd_image()
            return {"ok": True, "inserted": self._sd_inserted, "image": str(img)}
        if act == "eject":
            hmp_out = ""
            if qmp is not None:
                try:
                    qmp.execute("eject", {"device": "sd0", "force": True})
                except Exception:
                    try:
                        hmp_out = qmp.human_monitor("eject -f sd0")
                    except Exception:
                        pass
            self._sd_inserted = False
            return {"ok": True, "inserted": False, "image": "", "detail": hmp_out}

        # insert
        if image_path:
            clean = validate_override_path(image_path)
            img = Path(clean)
            if not img.is_file():
                raise FileNotFoundError(f"SD image not found: {clean}")
        else:
            img = self._sd_image if (self._sd_image and self._sd_image.is_file()) else self.ensure_sd_image()
        hmp_out = ""
        if qmp is not None:
            try:
                qmp.execute("blockdev-change-medium", {"device": "sd0", "filename": str(img), "format": "raw"})
            except Exception:
                try:
                    hmp_out = qmp.human_monitor(f"change sd0 {img} raw")
                except Exception:
                    pass
        self._sd_image = img
        self._sd_inserted = True
        return {"ok": True, "inserted": True, "image": str(img), "detail": hmp_out}

    def set_cmos_image(self, rgb24: bytes | None, width: int = 640, height: int = 480) -> dict[str, Any]:
        if rgb24 is None:
            if self._fast_shm is not None:
                self._fast_shm.clear_cmos()
            return {"ok": True, "cleared": True}
        wrote_shm = False
        if self._fast_shm is not None:
            wrote_shm = self._fast_shm.write_cmos_rgb24(rgb24, width=width, height=height)
        return {"ok": True, "fast_shm_written": wrote_shm, "width": width, "height": height}

    def get_extra_state(self) -> dict[str, Any]:
        video = self._fast_shm.get_video_status() if self._fast_shm is not None else {"available": False}
        return {
            "mode_dial": self._mode_dial,
            "still_movie_sq": self._still_movie_sq,
            "sd_inserted": self._sd_inserted,
            "sd_image": str(self._sd_image) if self._sd_image else "",
            "video": video,
        }


class Gen3BionzXr2Adapter(CameraTargetAdapter):
    """Gen3 BIONZ XR2 (CXD90201 / AArch64) adapter for A7M5 (a7v)."""

    generation = "gen3_bionz_xr2"
    LCD_RANGE: tuple[int, int] = GEN3_LCD_RANGE
    BLACKLIST: tuple[str, ...] = CXD90201_BLACKLIST
    UART_TYPE: str = "8250"

    @property
    def exception_policy(self) -> str:
        return str(self.manifest.boot.get("exception_policy", "fault_halt"))

    @staticmethod
    def entry_stub(
        kernel_addr: int = 0x40080000,
        dtb_addr: int = 0x48000000,
    ) -> bytes:
        """Build a 40-byte AArch64 boot trampoline: x0=dtb_addr, x1=x2=x3=0, br kernel_addr."""
        # 0x00: LDR X0, [PC, #24]  -> loads 64-bit dtb_addr at offset 0x18
        # 0x04: MOV X1, XZR        -> ORR X1, XZR, XZR
        # 0x08: MOV X2, XZR        -> ORR X2, XZR, XZR
        # 0x0C: MOV X3, XZR        -> ORR X3, XZR, XZR
        # 0x10: LDR X4, [PC, #16]  -> loads 64-bit kernel_addr at offset 0x20
        # 0x14: BR  X4
        # 0x18: .quad dtb_addr
        # 0x20: .quad kernel_addr
        return struct.pack(
            "<6IQQ",
            0x580000C0,  # LDR X0, #24
            0xAA1F03E1,  # MOV X1, XZR
            0xAA1F03E2,  # MOV X2, XZR
            0xAA1F03E3,  # MOV X3, XZR
            0x58000084,  # LDR X4, #16
            0xD61F0080,  # BR X4
            dtb_addr & 0xFFFFFFFFFFFFFFFF,
            kernel_addr & 0xFFFFFFFFFFFFFFFF,
        )

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        del opts, storage, force_reset_nand
        self.work_dir.mkdir(parents=True, exist_ok=True)
        up_str = preflight.resolved.get("upstream_dir") or preflight.upstream_dir
        up_dir = Path(up_str) if up_str else None

        prepared_str = preflight.resolved.get("prepared_dir") or (
            str(up_dir / "runtime" / "prepared") if up_dir else ""
        )
        dtc_str = preflight.resolved.get("dtc_bin") or (
            str(up_dir / "runtime" / "tools" / "dtc") if up_dir else ""
        )
        qemu_bin = preflight.resolved.get("qemu_bin") or (
            str(up_dir / "runtime" / "qemu" / "build" / "qemu-system-aarch64") if up_dir else "qemu-system-aarch64"
        )

        kernel_addr = int(self.manifest.qemu.get("kernel_addr", 0x40080000))
        dtb_addr = int(self.manifest.qemu.get("dtb_addr", 0x48000000))
        stub_path = self.work_dir / "entry_stub.bin"
        stub_path.write_bytes(self.entry_stub(kernel_addr=kernel_addr, dtb_addr=dtb_addr))

        kernel_img = preflight.resolved.get("kernel_img") or ""
        dtb_path: Path | None = None
        if prepared_str and Path(prepared_str).is_dir():
            pdir = Path(prepared_str)
            if not kernel_img:
                for cand_name in ("Image", "kernel.bin", "vmlinux"):
                    if (pdir / cand_name).is_file():
                        kernel_img = str(pdir / cand_name)
                        break
            for dtb_name in ("a7v.dtb", "cxd90201.dtb", "virt.dtb"):
                if (pdir / dtb_name).is_file():
                    dtb_path = pdir / dtb_name
                    break

        artifacts = {
            "qemu_bin": qemu_bin,
            "dtc_bin": dtc_str,
            "prepared_dir": prepared_str,
            "kernel_img": kernel_img,
            "dtb": dtb_path,
            "entry_stub": stub_path,
            "lcd_shm": self.work_dir / "lcd_ram.bin",
            "upstream_dir": up_str,
        }
        self.boot_artifacts = artifacts
        return artifacts

    def build_qemu_command(
        self,
        boot_artifacts: dict[str, Any],
        qmp_sock: Path,
        ser_sock: Path,
        shm_ram: Path,
    ) -> list[str]:
        qcfg = self.manifest.qemu
        qemu_bin = str(boot_artifacts.get("qemu_bin") or "qemu-system-aarch64")
        machine = str(qcfg.get("machine") or "virt")
        cpu = str(qcfg.get("cpu") or "cortex-a55")
        smp = int(qcfg.get("smp", 4))
        ram_mb = int(qcfg.get("ram_mb", 4096))
        mem_id = str(qcfg.get("mem_backend_id") or f"{self.target_id}ram")
        cmdline = str(
            qcfg.get("cmdline")
            or "console=ttyS0,115200n8 earlycon=uart8250,mmio32,0x09000000 loglevel=3"
        )

        cmd = [
            qemu_bin,
            "-M", f"{machine},memory-backend={mem_id}",
            "-cpu", cpu,
            "-smp", str(smp),
            "-m", str(ram_mb),
            "-object", f"memory-backend-file,id={mem_id},size={ram_mb}M,mem-path={shm_ram},share=on",
            "-accel", f"tcg,tb-size={int(qcfg.get('tb_size', 512))}",
        ]
        if boot_artifacts.get("kernel_img"):
            cmd.extend(["-kernel", str(boot_artifacts["kernel_img"])])
        if boot_artifacts.get("dtb"):
            cmd.extend(["-dtb", str(boot_artifacts["dtb"])])
        if boot_artifacts.get("entry_stub") and qcfg.get("load_entry_stub"):
            stub_addr = int(qcfg.get("entry_stub_addr", 0x40000000))
            cmd.extend(["-device", f"loader,file={boot_artifacts['entry_stub']},addr=0x{stub_addr:x},cpu-num=0"])
        if cmdline:
            cmd.extend(["-append", cmdline])
        for arg in qcfg.get("extra_args") or []:
            cmd.append(str(arg))
        cmd.extend([
            "-display", "none", "-monitor", "none", "-no-reboot",
            "-qmp", f"unix:{qmp_sock},server=on,wait=off",
            "-serial", f"unix:{ser_sock},server=on,wait=off",
        ])
        return cmd

    def create_frame_sources(
        self,
        qmp: Any,
        boot_artifacts: dict[str, Any] | None = None,
    ) -> list[Any]:
        disp = self.display
        lcd_start, lcd_end = self.LCD_RANGE
        lcd_shm = (boot_artifacts or {}).get("lcd_shm") or (self.work_dir / "lcd_ram.bin")
        return [
            MmapFrameSource(
                shm_ram=Path(lcd_shm),
                ram_size=lcd_end - lcd_start,
                fb_bytes=disp.fb_bytes,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
                phys_base=lcd_start,
                fixed_phys=lcd_start,
            ),
            QmpPhysFrameSource(
                qmp=qmp,
                ram_size=lcd_end,
                fb_bytes=disp.fb_bytes,
                shm_page=self.shm_page,
                width=disp.width,
                height=disp.height,
                pixel_format=disp.pixel_format,
                min_phys=lcd_start,
                max_phys=lcd_end,
                fixed_phys=lcd_start,
            ),
            QmpScreendumpSource(qmp=qmp, dump_path=self.work_dir / "screendump.ppm"),
        ]

    def send_key(self, code: str, action: str, hold_ms: int, serial: Any) -> dict[str, Any]:
        resolved = self.resolve_key_code(code)
        validate_uart_token(resolved, "code")
        validate_uart_token(action, "action")
        if action == "long":
            serial.send_cmd(f"KEYIN {resolved} press")
            time.sleep(max(0.05, min(10.0, hold_ms / 1000.0)))
            serial.send_cmd(f"KEYIN {resolved} release")
        else:
            serial.send_cmd(f"KEYIN {resolved} {action}")
        return {"ok": True, "transport": "uart8250"}

    def send_dial(self, target: str, delta: int, serial: Any) -> dict[str, Any]:
        validate_uart_token(target, "target")
        clamped = max(-32, min(32, int(delta)))
        serial.send_cmd(f"DIAL {target} {clamped}")
        return {"ok": True, "transport": "uart8250"}

    def send_touch(
        self,
        action: str,
        x: int,
        y: int,
        x2: int,
        y2: int,
        steps: int,
        serial: Any,
    ) -> dict[str, Any]:
        validate_uart_token(action, "action")
        if action == "swipe":
            n_steps = max(2, min(30, int(steps)))
            serial.send_cmd(f"TOUCH down {int(x)} {int(y)}")
            for i in range(1, n_steps + 1):
                mx = int(x + (x2 - x) * i / n_steps)
                my = int(y + (y2 - y) * i / n_steps)
                time.sleep(0.018)
                serial.send_cmd(f"TOUCH move {mx} {my}")
            serial.send_cmd(f"TOUCH up {int(x2)} {int(y2)}")
        else:
            serial.send_cmd(f"TOUCH {action} {int(x)} {int(y)}")
        return {"ok": True, "transport": "uart8250"}

    def get_extra_state(self) -> dict[str, Any]:
        return {
            "uart_type": self.UART_TYPE,
            "lcd_range": [f"0x{self.LCD_RANGE[0]:x}", f"0x{self.LCD_RANGE[1]:x}"],
        }
