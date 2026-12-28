"""Sony Alpha 7 V (ILCE-7M5 / a7v) detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import ROOT
from simcore.gen_adapters import Gen3BionzXr2Adapter
from simcore.target_base import TargetManifest


class A7m5Adapter(Gen3BionzXr2Adapter):
    """Gen3 BIONZ XR2 (CXD90201 / AArch64) adapter for Sony A7M5."""


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7m5Adapter:
    return A7m5Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
