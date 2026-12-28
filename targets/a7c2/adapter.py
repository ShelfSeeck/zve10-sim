"""Sony A7C II (ILCE-7CM2) Gen2 BIONZ XR detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import ROOT
from simcore.gen_adapters import Gen2BionzXrAdapter
from simcore.target_base import TargetManifest


class A7c2Adapter(Gen2BionzXrAdapter):
    """Full-feature Gen2 BIONZ XR adapter for ILCE-7CM2 (FW 2.01)."""

    AUTO_WAKE_KEY = "SHUTTER_S1"

    def auto_wake(self, serial: Any = None) -> dict[str, Any]:
        """Wake guest firmware from APO sleep via single SHUTTER_S1 half-press."""
        wake_key = str(self.manifest.boot.get("auto_wake_key") or self.AUTO_WAKE_KEY)
        res = self.send_key(wake_key, action="click", hold_ms=50, serial=serial)
        res["wake_key"] = wake_key
        return res

    def snapshot_path(self, name: str = "ram_snapshot.bin") -> Path:
        safe = Path(name).name
        snap_dir = self.work_dir / "snapshots"
        snap_dir.mkdir(parents=True, exist_ok=True)
        return snap_dir / safe

    def save_ram_snapshot(self, qmp: Any, name: str = "ram_snapshot.bin") -> dict[str, Any]:
        """Trigger a QEMU migration-stream RAM snapshot via QMP."""
        dest = self.snapshot_path(name)
        if qmp is None:
            return {"ok": False, "path": str(dest), "error": "QMP not connected"}
        qmp.execute("migrate", {"uri": f"exec:cat > {dest}"})
        return {"ok": True, "path": str(dest)}

    def get_extra_state(self) -> dict[str, Any]:
        state = super().get_extra_state()
        features = dict(self.manifest.boot.get("features") or {})
        state.update(
            {
                "features": features,
                "usb_device": bool(self.manifest.boot.get("usb_device", True)),
                "ram_snapshot": bool(self.manifest.boot.get("ram_snapshot", True)),
                "auto_wake": bool(self.manifest.boot.get("auto_wake", True)),
                "playback_bg": bool(self.manifest.capture.get("playback_bg", True)),
                "overwrite_dir": str(self.boot_artifacts.get("overwrite_dir", "")),
            }
        )
        return state


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7c2Adapter:
    return A7c2Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
