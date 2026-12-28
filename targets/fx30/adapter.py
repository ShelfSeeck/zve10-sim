"""Sony FX30 (ILME-FX30) Gen2 BIONZ XR detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.capture import QmpScreendumpSource
from simcore.config import BootOptions, ROOT
from simcore.gen_adapters import Gen2BionzXrAdapter
from simcore.target_base import PreflightResult, TargetManifest


class Fx30Adapter(Gen2BionzXrAdapter):
    """Gen2 BIONZ XR Cinema Line adapter for ILME-FX30 (FW 6.01, model_id 0x11030082)."""

    MODEL_ID = 0x11030082
    SD_SIZE_MB = 128
    DEFAULT_MAILBOX_FILE = Path("/tmp/fx30-key.request")
    DEFAULT_MEMRSV: tuple[str, ...] = (
        "memrsv=0x00020000@0x41d000000:uc",
        "memrsv=0x00500000@0x41e100000:uc",
        "memrsv=0x00160000@0x41c000000:uc",
        "memrsv=0x00002000@0x500000000:uc",
    )

    @property
    def mailbox_request_path(self) -> Path:
        custom = self.manifest.input.get("fx30_mailbox_file")
        if custom:
            return Path(str(custom))
        return self.DEFAULT_MAILBOX_FILE

    def extract_memrsv(self, upstream_dir: Path | None) -> list[str]:
        tokens: list[str] = []
        seen: set[str] = set()
        configured = self.manifest.boot.get("memrsv") or list(self.DEFAULT_MEMRSV)
        for tok in list(configured) + super().extract_memrsv(upstream_dir):
            s = str(tok).strip()
            if s and s not in seen:
                seen.add(s)
                tokens.append(s)
        return tokens

    def ensure_sd_image(self, sd_overlay: str | None = None, size_mb: int | None = None) -> Path:
        target_mb = int(size_mb if size_mb is not None else self.manifest.boot.get("sd_size_mb", self.SD_SIZE_MB))
        return super().ensure_sd_image(sd_overlay=sd_overlay, size_mb=target_mb)

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        artifacts = super().prepare_boot(opts, storage, preflight, force_reset_nand=force_reset_nand)
        cmdline = str(artifacts.get("cmdline") or "")
        required_tokens = ["fx30.run=1", *self.extract_memrsv(Path(artifacts["upstream_dir"]) if artifacts.get("upstream_dir") else None)]
        for tok in required_tokens:
            if tok not in cmdline:
                cmdline = f"{cmdline} {tok}".strip()
        artifacts["cmdline"] = cmdline
        artifacts["model_id"] = self.MODEL_ID
        artifacts["sd_size_mb"] = int(self.manifest.boot.get("sd_size_mb", self.SD_SIZE_MB))
        artifacts["mailbox_request_path"] = str(self.mailbox_request_path)
        artifacts["profile_flags"] = dict(self.manifest.boot.get("profile_flags") or {})
        self.boot_artifacts = artifacts
        return artifacts

    def create_frame_sources(
        self,
        qmp: Any,
        boot_artifacts: dict[str, Any] | None = None,
    ) -> list[Any]:
        sources = super().create_frame_sources(qmp, boot_artifacts=boot_artifacts)
        # Prioritize ramfb QMP screendump as primary display capture on FX30
        screendump = [s for s in sources if isinstance(s, QmpScreendumpSource)]
        others = [s for s in sources if not isinstance(s, QmpScreendumpSource)]
        return screendump + others

    def _write_mailbox_request(self, event_type: int, code: int, value: int, x: int = 0, y: int = 0) -> bool:
        req_path = self.mailbox_request_path
        if not req_path.parent.is_dir():
            return False
        payload = f"{event_type} 0x{code & 0xFFFFFFFF:x} 0x{value & 0xFFFFFFFF:x} {int(x)} {int(y)}\n"
        tmp = req_path.with_suffix(".request.tmp")
        try:
            tmp.write_text(payload, encoding="utf-8")
            tmp.replace(req_path)
            return True
        except OSError:
            return False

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
        res = super()._dispatch_gen2_event(
            event_type=event_type,
            code=code,
            value=value,
            x=x,
            y=y,
            flags=flags,
            serial=serial,
        )
        if res.get("ok"):
            return res
        profile_flags = self.manifest.boot.get("profile_flags") or {}
        if profile_flags.get("use_mailbox_file", True) and self._write_mailbox_request(
            event_type=event_type, code=code, value=value, x=x, y=y
        ):
            return {
                "ok": True,
                "transport": "fx30_mailbox_file",
                "path": str(self.mailbox_request_path),
                "code": code,
                "value": value,
            }
        return res

    def set_mode_dial(self, mode: str | int, serial: Any) -> dict[str, Any]:
        del mode, serial
        return {
            "ok": False,
            "error": "FX30 has no physical PASM mode dial; use EXPOSURE_MODE key (0x71c7)",
        }

    def get_extra_state(self) -> dict[str, Any]:
        state = super().get_extra_state()
        state.update(
            {
                "model_id": f"0x{self.MODEL_ID:x}",
                "ramfb": bool(self.manifest.boot.get("ramfb", True)),
                "sd_size_mb": int(self.manifest.boot.get("sd_size_mb", self.SD_SIZE_MB)),
                "mailbox_request_path": str(self.mailbox_request_path),
                "memrsv": list(self.DEFAULT_MEMRSV),
                "profile_flags": dict(self.manifest.boot.get("profile_flags") or {}),
            }
        )
        return state


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> Fx30Adapter:
    return Fx30Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
