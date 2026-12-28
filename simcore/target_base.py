"""Base dataclasses, capability schemas, and adapter ABC for multi-camera targets."""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from .config import BootOptions, ROOT

PIXEL_FORMAT_BPP: dict[str, int] = {
    "rgba4444": 2,
    "rgb24": 3,
    "xrgb8888": 4,
    "argb8888": 4,
    "rgba8888": 4,
}


class FirmwareFault(RuntimeError):
    """Raised or recorded when a guest firmware hits an unrecoverable fault."""

    def __init__(self, reason: str, line: str = "", target_id: str = "") -> None:
        super().__init__(reason)
        self.reason = reason
        self.line = line
        self.target_id = target_id


@dataclass
class DisplaySpec:
    width: int = 640
    height: int = 480
    pixel_format: str = "rgba4444"
    fb_bytes: int = 0
    aspect: str = "4:3"
    touch_width: int = 640
    touch_height: int = 480

    def __post_init__(self) -> None:
        self.pixel_format = str(self.pixel_format or "rgba4444").lower()
        if self.fb_bytes <= 0:
            bpp = PIXEL_FORMAT_BPP.get(self.pixel_format, 2)
            self.fb_bytes = int(self.width) * int(self.height) * bpp
        if self.touch_width <= 0:
            self.touch_width = int(self.width)
        if self.touch_height <= 0:
            self.touch_height = int(self.height)

    def to_dict(self) -> dict[str, Any]:
        return {
            "width": self.width,
            "height": self.height,
            "pixel_format": self.pixel_format,
            "fb_bytes": self.fb_bytes,
            "aspect": self.aspect,
            "touch_width": self.touch_width,
            "touch_height": self.touch_height,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any] | None) -> DisplaySpec:
        d = data or {}
        width = int(d.get("width", 640))
        height = int(d.get("height", 480))
        return cls(
            width=width,
            height=height,
            pixel_format=str(d.get("pixel_format", "rgba4444")),
            fb_bytes=int(d.get("fb_bytes", 0)),
            aspect=str(d.get("aspect", "4:3")),
            touch_width=int(d.get("touch_width", width)),
            touch_height=int(d.get("touch_height", height)),
        )


@dataclass
class ResourceRequirement:
    id: str
    label: str
    kind: str = "file"  # binary, file, directory, image, repo, artifact
    source: str = "external"  # external | repo
    required: bool = True
    rel_path: str = ""
    override_key: str = ""
    env_var: str = ""
    hint: str = ""
    fallback_rel_paths: list[str] = field(default_factory=list)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "label": self.label,
            "kind": self.kind,
            "source": self.source,
            "required": self.required,
            "rel_path": self.rel_path,
            "override_key": self.override_key,
            "env_var": self.env_var,
            "hint": self.hint,
            "fallback_rel_paths": list(self.fallback_rel_paths),
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> ResourceRequirement:
        return cls(
            id=str(data.get("id", "")),
            label=str(data.get("label") or data.get("name") or data.get("id", "")),
            kind=str(data.get("kind", "file")),
            source=str(data.get("source", "external")),
            required=bool(data.get("required", True)),
            rel_path=str(data.get("rel_path", "")),
            override_key=str(data.get("override_key", "")),
            env_var=str(data.get("env_var", "")),
            hint=str(data.get("hint", "")),
            fallback_rel_paths=[str(x) for x in (data.get("fallback_rel_paths") or []) if str(x)],
        )


@dataclass
class UpstreamSpec:
    repo: str = ""
    git_url: str = ""
    github_repo: str = ""
    branch: str = ""
    commit: str = ""
    env_var: str = ""
    marker_files: list[str] = field(default_factory=list)

    def to_dict(self) -> dict[str, Any]:
        return {
            "repo": self.repo,
            "git_url": self.git_url,
            "github_repo": self.github_repo,
            "branch": self.branch,
            "commit": self.commit,
            "env_var": self.env_var,
            "marker_files": list(self.marker_files),
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any] | None) -> UpstreamSpec:
        d = data or {}
        return cls(
            repo=str(d.get("repo", "")),
            git_url=str(d.get("git_url", "")),
            github_repo=str(d.get("github_repo", "")),
            branch=str(d.get("branch", "")),
            commit=str(d.get("commit", "")),
            env_var=str(d.get("env_var", "")),
            marker_files=[str(x) for x in (d.get("marker_files") or []) if str(x)],
        )


@dataclass
class TargetCapabilities:
    touch: bool = True
    flip: bool = False
    temp: bool = False
    rec: bool = True
    mode_dial: bool = False
    mode_dial_positions: list[str] = field(default_factory=list)
    still_movie_sq: bool = False
    sd_hotplug: bool = False
    custom_cmos: bool = False
    plugins: bool = True
    device_rpc: bool = True
    persistent_nand: bool = True
    exp_mode: bool = False
    extra_dials: list[Any] = field(default_factory=list)
    langs: list[str] = field(default_factory=lambda: ["cn", "jp"])

    def to_dict(self) -> dict[str, Any]:
        return {
            "touch": self.touch,
            "flip": self.flip,
            "temp": self.temp,
            "rec": self.rec,
            "mode_dial": self.mode_dial,
            "mode_dial_positions": list(self.mode_dial_positions),
            "still_movie_sq": self.still_movie_sq,
            "sd_hotplug": self.sd_hotplug,
            "custom_cmos": self.custom_cmos,
            "plugins": self.plugins,
            "device_rpc": self.device_rpc,
            "persistent_nand": self.persistent_nand,
            "exp_mode": self.exp_mode,
            "extra_dials": list(self.extra_dials),
            "langs": list(self.langs),
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any] | None) -> TargetCapabilities:
        d = data or {}
        raw_langs = d.get("langs")
        langs = [str(x) for x in raw_langs] if isinstance(raw_langs, list) and raw_langs else ["cn", "jp"]
        raw_positions = d.get("mode_dial_positions")
        positions = [str(x) for x in raw_positions] if isinstance(raw_positions, list) else []
        raw_extra = d.get("extra_dials")
        extra_dials = list(raw_extra) if isinstance(raw_extra, list) else []
        return cls(
            touch=bool(d.get("touch", True)),
            flip=bool(d.get("flip", False)),
            temp=bool(d.get("temp", False)),
            rec=bool(d.get("rec", True)),
            mode_dial=bool(d.get("mode_dial", False)),
            mode_dial_positions=positions,
            still_movie_sq=bool(d.get("still_movie_sq", False)),
            sd_hotplug=bool(d.get("sd_hotplug", False)),
            custom_cmos=bool(d.get("custom_cmos", False)),
            plugins=bool(d.get("plugins", True)),
            device_rpc=bool(d.get("device_rpc", True)),
            persistent_nand=bool(d.get("persistent_nand", True)),
            exp_mode=bool(d.get("exp_mode", False)),
            extra_dials=extra_dials,
            langs=langs,
        )


@dataclass
class TargetManifest:
    id: str
    name: str
    model_code: str = ""
    generation: str = "gen1_astra"
    soc: str = ""
    arch: str = "armv7"
    firmware: str = ""
    aliases: list[str] = field(default_factory=list)
    description: str = ""
    display: DisplaySpec = field(default_factory=DisplaySpec)
    upstream: UpstreamSpec = field(default_factory=UpstreamSpec)
    capabilities: TargetCapabilities = field(default_factory=TargetCapabilities)
    resources: list[ResourceRequirement] = field(default_factory=list)
    qemu: dict[str, Any] = field(default_factory=dict)
    input: dict[str, Any] = field(default_factory=dict)
    capture: dict[str, Any] = field(default_factory=dict)
    boot: dict[str, Any] = field(default_factory=dict)
    body_file: str = "body.json"
    adapter_file: str = "adapter.py"
    target_dir: Path | None = None
    body: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "name": self.name,
            "model_code": self.model_code,
            "generation": self.generation,
            "soc": self.soc,
            "arch": self.arch,
            "firmware": self.firmware,
            "aliases": list(self.aliases),
            "description": self.description,
            "display": self.display.to_dict(),
            "upstream": self.upstream.to_dict(),
            "capabilities": self.capabilities.to_dict(),
            "resources": [r.to_dict() for r in self.resources],
            "qemu": dict(self.qemu),
            "input": dict(self.input),
            "capture": dict(self.capture),
            "boot": dict(self.boot),
            "body_file": self.body_file,
            "adapter_file": self.adapter_file,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any], target_dir: Path | None = None) -> TargetManifest:
        tid = str(data.get("id", "")).strip().lower()
        if not tid:
            raise ValueError("Target manifest missing required 'id'")
        resources = [
            ResourceRequirement.from_dict(item)
            for item in (data.get("resources") or [])
            if isinstance(item, dict)
        ]
        aliases = [str(a).strip().lower() for a in (data.get("aliases") or []) if str(a).strip()]
        return cls(
            id=tid,
            name=str(data.get("name") or tid.upper()),
            model_code=str(data.get("model_code") or ""),
            generation=str(data.get("generation") or "gen1_astra"),
            soc=str(data.get("soc") or ""),
            arch=str(data.get("arch") or "armv7"),
            firmware=str(data.get("firmware") or data.get("fw_version") or ""),
            aliases=aliases,
            description=str(data.get("description") or ""),
            display=DisplaySpec.from_dict(data.get("display")),
            upstream=UpstreamSpec.from_dict(data.get("upstream")),
            capabilities=TargetCapabilities.from_dict(data.get("capabilities")),
            resources=resources,
            qemu=dict(data.get("qemu") or {}),
            input=dict(data.get("input") or {}),
            capture=dict(data.get("capture") or {}),
            boot=dict(data.get("boot") or {}),
            body_file=str(data.get("body_file") or "body.json"),
            adapter_file=str(data.get("adapter_file") or "adapter.py"),
            target_dir=target_dir,
            body=dict(data.get("body") or {}),
        )


@dataclass
class PreflightResult:
    ok: bool
    target_id: str
    missing: list[str] = field(default_factory=list)
    missing_items: list[dict[str, Any]] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)
    resolved: dict[str, str] = field(default_factory=dict)
    items: list[dict[str, Any]] = field(default_factory=list)
    repo_resources: list[dict[str, Any]] = field(default_factory=list)
    external_resources: list[dict[str, Any]] = field(default_factory=list)
    upstream_dir: str = ""
    upstream_source: str = ""
    error: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "ok": self.ok,
            "preflight_ok": self.ok,
            "target_id": self.target_id,
            "missing": list(self.missing),
            "missing_items": list(self.missing_items),
            "warnings": list(self.warnings),
            "resolved": dict(self.resolved),
            "items": list(self.items),
            "repo_resources": list(self.repo_resources),
            "external_resources": list(self.external_resources),
            "upstream_dir": self.upstream_dir,
            "upstream_source": self.upstream_source,
            "error": self.error,
        }


@dataclass
class CapturedFrame:
    data: bytes
    width: int = 640
    height: int = 480
    pixel_format: str = "rgba4444"
    source: str = ""
    bg_rgb24: bytes | None = None
    timestamp: float = 0.0
    seq: int = 0
    metadata: dict[str, Any] = field(default_factory=dict)

    @property
    def expected_bytes(self) -> int:
        bpp = PIXEL_FORMAT_BPP.get(self.pixel_format.lower(), 2)
        return self.width * self.height * bpp


class CameraTargetAdapter:
    """Base adapter encapsulating per-target paths, boot staging, capture, and input."""

    generation: str = "base"

    def __init__(
        self,
        manifest: TargetManifest,
        root: Path = ROOT,
        resource_manager: Any | None = None,
        overrides: dict[str, str] | None = None,
    ) -> None:
        self.manifest = manifest
        self.root = Path(root)
        self.resource_manager = resource_manager
        self.overrides: dict[str, str] = dict(overrides or {})
        self.boot_artifacts: dict[str, Any] = {}

    @property
    def target_id(self) -> str:
        return self.manifest.id

    @property
    def is_legacy_zve10(self) -> bool:
        return self.manifest.id == "zve10"

    @property
    def display(self) -> DisplaySpec:
        return self.manifest.display

    @property
    def work_dir(self) -> Path:
        if self.is_legacy_zve10:
            return self.root / "work"
        return self.root / "work" / "models" / self.manifest.id

    @property
    def qmp_sock(self) -> Path:
        return self.work_dir / "qmp-sim.sock"

    @property
    def ser_sock(self) -> Path:
        return self.work_dir / "serial-sim.sock"

    @property
    def stderr_log(self) -> Path:
        return self.work_dir / "qemu-stderr.log"

    @property
    def nand_dir(self) -> Path:
        return self.work_dir / "nand"

    @property
    def shm_ram(self) -> Path:
        if self.is_legacy_zve10:
            return Path("/dev/shm/zve10_sim_ram.bin")
        return Path(f"/dev/shm/sony_sim_{self.manifest.id}_ram.bin")

    @property
    def shm_page(self) -> Path:
        if self.is_legacy_zve10:
            return Path("/dev/shm/zve10_sim_page.bin")
        return Path(f"/dev/shm/sony_sim_{self.manifest.id}_page.bin")

    @property
    def ram_size(self) -> int:
        ram_mb = int(self.manifest.qemu.get("ram_mb", 1024))
        return ram_mb * 1024 * 1024

    @property
    def exception_policy(self) -> str:
        return str(self.manifest.boot.get("exception_policy", "auto_escape"))

    @property
    def fault_patterns(self) -> tuple[str, ...]:
        raw = self.manifest.boot.get("fault_patterns")
        if isinstance(raw, list) and raw:
            return tuple(str(x) for x in raw)
        return (
            "Kernel panic",
            "Unhandled fault",
            "Synchronous External Abort",
            "SError Interrupt",
            "FirmwareFault",
            "Unable to handle kernel",
        )

    def preflight(self, overrides: dict[str, str] | None = None) -> PreflightResult:
        merged = dict(self.overrides)
        if overrides:
            merged.update({k: v for k, v in overrides.items() if v})
        if self.resource_manager is not None:
            return self.resource_manager.preflight(self.manifest, overrides=merged)
        return PreflightResult(ok=True, target_id=self.target_id)

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        del opts, storage, force_reset_nand
        self.boot_artifacts = {"resolved": dict(preflight.resolved)}
        return self.boot_artifacts

    def build_qemu_command(
        self,
        boot_artifacts: dict[str, Any],
        qmp_sock: Path,
        ser_sock: Path,
        shm_ram: Path,
    ) -> list[str]:
        raise NotImplementedError(f"{type(self).__name__}.build_qemu_command must be implemented")

    def create_frame_sources(
        self,
        qmp: Any,
        boot_artifacts: dict[str, Any] | None = None,
    ) -> list[Any]:
        del qmp, boot_artifacts
        return []

    def register_serial_handlers(self, serial: Any, callbacks: dict[str, Any]) -> None:
        del serial, callbacks
        return

    def check_fault_line(self, line: str) -> str | None:
        if self.exception_policy != "fault_halt":
            return None
        if line.startswith("SIM_PLUGIN_LOG:"):
            return None
        for pat in self.fault_patterns:
            if pat in line:
                return f"Firmware fault ({pat}): {line[:160]}"
        return None

    def resolve_key_code(self, code: str) -> str:
        keycodes = self.manifest.input.get("keycodes") or {}
        if isinstance(keycodes, dict):
            mapped = keycodes.get(code) or keycodes.get(code.upper())
            if mapped is not None:
                return str(mapped)
        return str(code)

    def send_key(self, code: str, action: str, hold_ms: int, serial: Any) -> dict[str, Any]:
        del code, action, hold_ms, serial
        return {"ok": False, "error": f"send_key not implemented for {self.target_id}"}

    def send_dial(self, target: str, delta: int, serial: Any) -> dict[str, Any]:
        del target, delta, serial
        return {"ok": False, "error": f"send_dial not implemented for {self.target_id}"}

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
        del action, x, y, x2, y2, steps, serial
        return {"ok": False, "error": f"send_touch not implemented for {self.target_id}"}

    def set_mode_dial(self, mode: str | int, serial: Any) -> dict[str, Any]:
        del mode, serial
        return {"ok": False, "error": f"Mode dial not supported on {self.target_id}"}

    def set_still_movie_sq(self, mode: str | int, serial: Any) -> dict[str, Any]:
        del mode, serial
        return {"ok": False, "error": f"Still/Movie/S&Q switch not supported on {self.target_id}"}

    def sd_action(
        self,
        action: str,
        image_path: str | None,
        qmp: Any,
        serial: Any,
    ) -> dict[str, Any]:
        del action, image_path, qmp, serial
        return {"ok": False, "error": f"SD hot-plug not supported on {self.target_id}"}

    def set_cmos_image(self, rgb24: bytes | None, width: int = 640, height: int = 480) -> dict[str, Any]:
        del rgb24, width, height
        return {"ok": True, "backend": "pipeline"}

    def on_qemu_started(self, proc: Any, boot_artifacts: dict[str, Any]) -> None:
        del proc, boot_artifacts
        return

    def on_qemu_stopped(self) -> None:
        return

    def get_extra_state(self) -> dict[str, Any]:
        return {}

    def get_body_schema(self, overrides: dict[str, str] | None = None) -> dict[str, Any]:
        body = dict(self.manifest.body or {})
        merged_overrides = dict(self.overrides)
        if overrides:
            merged_overrides.update({k: v for k, v in overrides.items() if v})
        if self.resource_manager is not None:
            saved = self.resource_manager.get_target_overrides(self.target_id)
            for k, v in saved.items():
                merged_overrides.setdefault(k, v)
        if merged_overrides.get("body_top_image"):
            body["top_photo"] = f"/assets/target/{self.target_id}/override_top"
        if merged_overrides.get("body_rear_image"):
            body["rear_photo"] = f"/assets/target/{self.target_id}/override_rear"
        return {
            "id": self.manifest.id,
            "name": self.manifest.name,
            "model_code": self.manifest.model_code,
            "generation": self.manifest.generation,
            "soc": self.manifest.soc,
            "arch": self.manifest.arch,
            "firmware": self.manifest.firmware,
            "aliases": list(self.manifest.aliases),
            "display": self.manifest.display.to_dict(),
            "capabilities": self.manifest.capabilities.to_dict(),
            "input": dict(self.manifest.input),
            "body": body,
        }
