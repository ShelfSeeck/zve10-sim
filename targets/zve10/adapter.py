"""ZV-E10 detachable camera pack adapter."""
from __future__ import annotations

from pathlib import Path
from typing import Any

from simcore.config import ROOT
from simcore.gen_adapters import Gen1AstraAdapter
from simcore.target_base import TargetManifest


class Zve10Adapter(Gen1AstraAdapter):
    """Reference Gen1 Astra adapter preserving legacy ZV-E10 work/ and /dev/shm paths."""


def create_adapter(
    manifest: TargetManifest,
    root: Path = ROOT,
    resource_manager: Any | None = None,
    overrides: dict[str, str] | None = None,
) -> Zve10Adapter:
    return Zve10Adapter(
        manifest=manifest,
        root=root,
        resource_manager=resource_manager,
        overrides=overrides,
    )
