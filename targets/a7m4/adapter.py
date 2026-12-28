"""Sony A7 IV (ILCE-7M4) Gen2 BIONZ XR detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import BootOptions, ROOT
from simcore.gen_adapters import Gen2BionzXrAdapter
from simcore.target_base import PreflightResult, TargetManifest


class A7m4Adapter(Gen2BionzXrAdapter):
    """Gen2 BIONZ XR adapter for ILCE-7M4 (FW 6.02, model_id 0x1030081)."""

    MODEL_ID = 0x1030081
    INITRD_ADDR = 0x440000000
    DDR_BYTES = 0x140000000
    RAM_MB = 24576
    APPFW_OFFSETS: dict[str, int] = {
        "Application_System_Init": 0x183DBC0,
        "create_screen": 0x186A51C,
        "dispatch_slot": 0x584E0A8,
        "dispatch_base": 0x584E098,
    }

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        artifacts = super().prepare_boot(opts, storage, preflight, force_reset_nand=force_reset_nand)
        cmdline = str(artifacts.get("cmdline") or "")
        if "a7m4.run=1" not in cmdline:
            cmdline = f"{cmdline} a7m4.run=1".strip()
        artifacts["cmdline"] = cmdline
        artifacts["model_id"] = self.MODEL_ID
        artifacts["initrd_addr"] = self.INITRD_ADDR
        artifacts["ddr_bytes"] = self.DDR_BYTES
        artifacts["skip_setup"] = bool(self.manifest.boot.get("skip_setup", True))
        artifacts["appfw_offsets"] = dict(self.APPFW_OFFSETS)
        self.boot_artifacts = artifacts
        return artifacts

    def get_extra_state(self) -> dict[str, Any]:
        state = super().get_extra_state()
        state.update(
            {
                "model_id": f"0x{self.MODEL_ID:x}",
                "initrd_addr": f"0x{self.INITRD_ADDR:x}",
                "ddr_bytes": f"0x{self.DDR_BYTES:x}",
                "skip_setup": bool(self.manifest.boot.get("skip_setup", True)),
                "appfw_offsets": {k: f"0x{v:x}" for k, v in self.APPFW_OFFSETS.items()},
            }
        )
        return state


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7m4Adapter:
    return A7m4Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
