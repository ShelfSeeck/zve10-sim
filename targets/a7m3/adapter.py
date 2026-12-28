"""Sony Alpha 7 III (ILCE-7M3) detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import ROOT
from simcore.gen_adapters import Gen1AstraAdapter
from simcore.target_base import TargetManifest


class A7m3Adapter(Gen1AstraAdapter):
    """Gen1 Astra adapter for Sony A7M3 (ILCE-7M3, FW 4.04)."""


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7m3Adapter:
    return A7m3Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
