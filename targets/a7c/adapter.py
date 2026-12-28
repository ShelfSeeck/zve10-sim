"""Sony Alpha 7C (ILCE-7C) detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import ROOT
from simcore.gen_adapters import Gen1AstraAdapter
from simcore.target_base import TargetManifest


class A7cAdapter(Gen1AstraAdapter):
    """Gen1 Astra adapter for Sony A7C (ILCE-7C, FW 2.03)."""


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> A7cAdapter:
    return A7cAdapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
