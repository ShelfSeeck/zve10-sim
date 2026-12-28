"""Sony A7CR (ILCE-7CR) Gen2 BIONZ XR detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import BootOptions, ROOT
from simcore.gen_adapters import Gen2BionzXrAdapter
from simcore.target_base import PreflightResult, TargetManifest


class A7crAdapter(Gen2BionzXrAdapter):
    """Gen2 BIONZ XR adapter for ILCE-7CR (FW 2.01, model_id 0x20030013)."""

    MODEL_ID = 0x20030013
    INITRD_ADDR = 0x500000000
    DDR_BYTES = 0x180000000
    RAM_MB = 24576
    INJECT_KEY_CMD: tuple[str, ...] = ("inject-key", "--serve-app")
    APPFW_OFFSETS: dict[str, int] = {
        "Application_System_Init": 0x17969F8,
        "create_screen": 0x17CDBE0,
        "dispatch_slot": 0x58DBF38,
        "dispatch_base": 0x58DBF18,
    }

    def prepare_boot(
        self,
        opts: BootOptions,
        storage: Any,
        preflight: PreflightResult,
        force_reset_nand: bool = False,
    ) -> dict[str, Any]:
        artifacts = super().prepare_boot(opts, storage, preflight, force_reset_nand=force_reset_nand)
        artifacts["model_id"] = self.MODEL_ID
        artifacts["initrd_addr"] = self.INITRD_ADDR
        artifacts["ddr_bytes"] = self.DDR_BYTES
        artifacts["appfw_offsets"] = dict(self.APPFW_OFFSETS)
        artifacts["inject_key_cmd"] = list(
            self.manifest.input.get("inject_key_cmd") or self.INJECT_KEY_CMD
        )
        self.boot_artifacts = artifacts
        return artifacts

    def get_extra_state(self) -> dict[str, Any]:
        state = super().get_extra_state()
        state.update(
            {
                "model_id": f"0x{self.MODEL_ID:x}",
                "initrd_addr": f"0x{self.INITRD_ADDR:x}",
                "ddr_bytes": f"0x{self.DDR_BYTES:x}",
                "inject_key_cmd": list(
                    self.manifest.input.get("inject_key_cmd") or self.INJECT_KEY_CMD
                ),
                "appfw_offsets": {k: f"0x{v:x}" for k, v in self.APPFW_OFFSETS.items()},
            }
        )
        return state


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7crAdapter:
    return A7crAdapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
