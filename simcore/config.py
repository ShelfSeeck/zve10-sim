"""Configuration, constants, and validation helpers for ZV-E10 simulator."""
from __future__ import annotations

from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import re
from typing import Any

ROOT = Path(__file__).resolve().parent.parent


def resolve_zve10_qemu_dir(root: Path = ROOT) -> Path:
    env_dir = os.environ.get("ZVE10_QEMU_DIR")
    if env_dir:
        return Path(env_dir)
    sub_dir = root / "third_party" / "zve10-qemu"
    if sub_dir.is_dir():
        return sub_dir
    return root.parent / "zve10-qemu"


ZVE10_QEMU_DIR = resolve_zve10_qemu_dir()
QEMU_BIN = os.environ.get("ZVE10_QEMU_BIN", str(ZVE10_QEMU_DIR / "work/qemu-src/build-zve10/qemu-system-arm"))
KERNEL_IMG = os.environ.get("ZVE10_KERNEL", str(ZVE10_QEMU_DIR / "work/kbuild-ui/arch/arm/boot/Image"))
CMDLINE = (
    "console=ttyAM0,115200n8 cfg.uart=1 lpj=12000000 mem=1G@0 memrsv=0x1A5E000@0x02E68000 "
    "memrsv=128M@0x20000000:uc memrsv=128K@0x1ff00000 rdinit=/init loglevel=3"
)
SHM_FB = Path("/dev/shm/zve10_sim_page.bin")
SHM_RAM = Path("/dev/shm/zve10_sim_ram.bin")
RAM_SIZE = 1024 * 1024 * 1024
FB_BYTES = 640 * 480 * 2
MAX_JSON_BYTES = 32 * 1024 * 1024

ASSET_MIME = {
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".webp": "image/webp",
    ".svg": "image/svg+xml",
}

_MODE_RE = re.compile(r"^[0-7]{3,4}$")
_UNSAFE_CHARS_RE = re.compile(r"[\x00-\x20\x7f]")


class PayloadTooLargeError(Exception):
    """Raised when a remote file or payload exceeds allowed bounds (HTTP 413)."""


@dataclass
class ProfileConfig:
    id: str
    label: str
    plugins: list[str] = field(default_factory=list)
    sd_overlay: str = ""
    fs_overlay: str = ""
    plugin_log: str = ""
    env: dict[str, str] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "label": self.label,
            "plugins": list(self.plugins),
            "sd_overlay": self.sd_overlay,
            "fs_overlay": self.fs_overlay,
            "plugin_log": self.plugin_log,
            "env": dict(self.env),
        }


STOCK_PROFILE = ProfileConfig(id="stock", label="原厂")


@dataclass
class BootOptions:
    profile_id: str = "stock"
    plugins: list[str] = field(default_factory=list)
    lang: str = "cn"
    sd_overlay: str = ""
    fs_overlay: str = ""
    plugin_log: str = ""
    guest_env: dict[str, str] = field(default_factory=dict)
    strict_warmboot: bool = False
    force_reset_nand: bool = False


def load_external_config(config_path: str | None) -> tuple[list[ProfileConfig], str]:
    profiles: list[ProfileConfig] = [ProfileConfig(id=STOCK_PROFILE.id, label=STOCK_PROFILE.label)]
    default_id = "stock"
    if not config_path:
        return profiles, default_id
    p = Path(config_path)
    data = json.loads(p.read_text(encoding="utf-8"))
    if isinstance(data, dict):
        if data.get("default"):
            default_id = str(data["default"])
        raw_list = data.get("profiles", [])
    elif isinstance(data, list):
        raw_list = data
    else:
        raise ValueError("External config must be a JSON object or list")
    seen = {"stock"}
    for item in raw_list:
        if not isinstance(item, dict):
            continue
        pid = str(item.get("id", "")).strip()
        if not pid or pid in seen:
            continue
        seen.add(pid)
        plugins = [str(x) for x in (item.get("plugins") or []) if str(x).strip()]
        profiles.append(
            ProfileConfig(
                id=pid,
                label=str(item.get("label") or pid),
                plugins=plugins,
                sd_overlay=str(item.get("sd_overlay") or ""),
                fs_overlay=str(item.get("fs_overlay") or ""),
                plugin_log=str(item.get("plugin_log") or ""),
                env={str(k): str(v) for k, v in dict(item.get("env") or {}).items()},
            )
        )
    return profiles, default_id


def normalize_plugin_list(raw: Any) -> list[str]:
    if not raw:
        return []
    if isinstance(raw, str):
        parts = [s.strip() for s in raw.split(",")]
        return [s for s in parts if s and s != "stock"]
    if isinstance(raw, list):
        return [str(s).strip() for s in raw if str(s).strip() and str(s).strip() != "stock"]
    return []


def validate_mount(plugins: list[str], sd_overlay: str = "", fs_overlay: str = "") -> str | None:
    for p in plugins:
        if not Path(p).is_file():
            return f"External plugin .so not found: {p}"
    if sd_overlay and not Path(sd_overlay).is_dir():
        return f"sd_overlay directory not found: {sd_overlay}"
    if fs_overlay and not Path(fs_overlay).is_dir():
        return f"fs_overlay directory not found: {fs_overlay}"
    return None


def validate_remote_path(remote: str) -> str:
    if not isinstance(remote, str) or not remote.startswith("/"):
        raise ValueError("Remote path must be absolute")
    if len(remote.encode("utf-8")) >= 512:
        raise ValueError("Remote path too long (<512 bytes)")
    if _UNSAFE_CHARS_RE.search(remote):
        raise ValueError("Remote path contains invalid whitespace or control characters")
    return remote


def validate_file_mode(mode: str) -> str:
    if not isinstance(mode, str) or not _MODE_RE.match(mode):
        raise ValueError(f"Invalid file mode: {mode!r}")
    return mode


def validate_uart_token(val: str, name: str = "arg") -> str:
    if not isinstance(val, str) or not val or _UNSAFE_CHARS_RE.search(val):
        raise ValueError(f"Invalid {name}: {val!r}")
    return val


def validate_lang(lang: str) -> str:
    if lang not in ("cn", "jp"):
        raise ValueError(f"Unsupported lang: {lang!r} (expected 'cn' or 'jp')")
    return lang
