"""Auto-discovering target registry for detachable camera packs."""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
from typing import Any

from .config import ROOT
from .resources import ResourceManager, validate_safe_relpath, validate_target_id
from .target_base import CameraTargetAdapter, TargetManifest

BUILTIN_ALIASES: dict[str, str] = {
    "ilce-zv-e10": "zve10",
    "zv-e10": "zve10",
    "ilce-7m3": "a7m3",
    "a7iii": "a7m3",
    "ilce-7c": "a7c",
    "ilce-7m4": "a7m4",
    "a7iv": "a7m4",
    "ilme-fx30": "fx30",
    "fx30b": "fx30",
    "ilce-7cm2": "a7c2",
    "a7cii": "a7c2",
    "ilce-7cr": "a7cr",
    "a7v": "a7m5",
    "ilce-7m5": "a7m5",
    "alpha7v": "a7m5",
}

_GENERATION_ORDER: dict[str, int] = {
    "gen1_astra": 1,
    "gen2_bionz_xr": 2,
    "gen3_bionz_xr2": 3,
}


def _default_adapter_class(generation: str) -> type[CameraTargetAdapter]:
    from .gen_adapters import Gen1AstraAdapter, Gen2BionzXrAdapter, Gen3BionzXr2Adapter

    mapping: dict[str, type[CameraTargetAdapter]] = {
        "gen1_astra": Gen1AstraAdapter,
        "gen2_bionz_xr": Gen2BionzXrAdapter,
        "gen3_bionz_xr2": Gen3BionzXr2Adapter,
    }
    cls = mapping.get(generation)
    if cls is None:
        raise ValueError(f"Unsupported target generation: {generation!r}")
    return cls


class TargetRegistry:
    """Discovers targets/*/manifest.json plus optional SIM_TARGET_DIRS / extra_dirs."""

    def __init__(
        self,
        root: Path = ROOT,
        extra_dirs: list[Path | str] | None = None,
        resource_manager: ResourceManager | None = None,
    ) -> None:
        self.root = Path(root).resolve()
        self.extra_dirs: list[Path] = [Path(d) for d in (extra_dirs or []) if str(d).strip()]
        self.resource_manager = resource_manager or ResourceManager(root=self.root)
        self._targets: dict[str, TargetManifest] = {}
        self._aliases: dict[str, str] = {}
        self._adapter_factories: dict[str, Any] = {}
        self.discover()

    def _search_roots(self) -> list[Path]:
        roots: list[Path] = [self.root / "targets"]
        env_dirs = os.environ.get("SIM_TARGET_DIRS", "").strip()
        if env_dirs:
            for item in env_dirs.split(":"):
                item = item.strip()
                if item:
                    roots.append(Path(item))
        roots.extend(self.extra_dirs)
        return roots

    def discover(self) -> None:
        self._targets.clear()
        self._aliases.clear()
        self._adapter_factories.clear()

        manifest_paths: list[Path] = []
        seen_dirs: set[Path] = set()
        for base in self._search_roots():
            if not base.is_dir():
                continue
            direct = base / "manifest.json"
            if direct.is_file():
                res = base.resolve()
                if res not in seen_dirs:
                    seen_dirs.add(res)
                    manifest_paths.append(direct)
                continue
            for child in sorted(base.iterdir()):
                if not child.is_dir():
                    continue
                mf = child / "manifest.json"
                if mf.is_file():
                    res = child.resolve()
                    if res not in seen_dirs:
                        seen_dirs.add(res)
                        manifest_paths.append(mf)

        for mf_path in manifest_paths:
            self._load_pack(mf_path.parent, mf_path)

        # Bind built-in aliases for any target currently loaded
        for alias, target_id in BUILTIN_ALIASES.items():
            if target_id in self._targets and alias not in self._targets:
                self._aliases.setdefault(alias, target_id)

    def _load_pack(self, pack_dir: Path, manifest_path: Path) -> None:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
        manifest = TargetManifest.from_dict(data, target_dir=pack_dir)
        validate_target_id(manifest.id)

        # Load optional body.json
        body_rel = validate_safe_relpath(manifest.body_file)
        if body_rel:
            body_path = (pack_dir / body_rel).resolve()
            if pack_dir.resolve() in body_path.parents and body_path.is_file():
                body_data = json.loads(body_path.read_text(encoding="utf-8"))
                if isinstance(body_data, dict):
                    manifest.body = body_data

        self.register_manifest(manifest)

    def register_manifest(self, manifest: TargetManifest) -> None:
        tid = validate_target_id(manifest.id)
        self._targets[tid] = manifest
        for alias in manifest.aliases:
            norm = alias.strip().lower()
            if norm and norm != tid:
                self._aliases[norm] = tid
        if manifest.model_code:
            mc = manifest.model_code.strip().lower()
            if mc and mc != tid:
                self._aliases.setdefault(mc, tid)

    def resolve_id(self, name_or_alias: str) -> str:
        raw = str(name_or_alias or "").strip().lower()
        if raw in self._targets:
            return raw
        if raw in self._aliases:
            mapped = self._aliases[raw]
            if mapped in self._targets:
                return mapped
        # Also allow built-in alias lookup directly
        if raw in BUILTIN_ALIASES and BUILTIN_ALIASES[raw] in self._targets:
            return BUILTIN_ALIASES[raw]
        raise KeyError(f"Unknown camera target: {name_or_alias!r}")

    def has(self, name_or_alias: str) -> bool:
        try:
            self.resolve_id(name_or_alias)
            return True
        except KeyError:
            return False

    def get(self, name_or_alias: str) -> TargetManifest:
        tid = self.resolve_id(name_or_alias)
        return self._targets[tid]

    def list_targets(self) -> list[TargetManifest]:
        def _sort_key(m: TargetManifest) -> tuple[int, int, str]:
            is_zve10 = 0 if m.id == "zve10" else 1
            gen_rank = _GENERATION_ORDER.get(m.generation, 99)
            return (is_zve10, gen_rank, m.id)

        return sorted(self._targets.values(), key=_sort_key)

    def _load_adapter_factory(self, manifest: TargetManifest) -> Any | None:
        if manifest.id in self._adapter_factories:
            return self._adapter_factories[manifest.id]
        if manifest.target_dir is None or not manifest.adapter_file:
            return None
        rel = validate_safe_relpath(manifest.adapter_file)
        adapter_path = (manifest.target_dir / rel).resolve()
        if manifest.target_dir.resolve() not in adapter_path.parents or not adapter_path.is_file():
            return None

        mod_name = f"simcore._target_adapter_{manifest.id.replace('-', '_')}"
        spec = importlib.util.spec_from_file_location(mod_name, str(adapter_path))
        if spec is None or spec.loader is None:
            return None
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        factory = getattr(mod, "create_adapter", None)
        if callable(factory):
            self._adapter_factories[manifest.id] = factory
            return factory
        return None

    def create_adapter(
        self,
        name_or_alias: str,
        overrides: dict[str, str] | None = None,
    ) -> CameraTargetAdapter:
        manifest = self.get(name_or_alias)
        factory = self._load_adapter_factory(manifest)
        if factory is not None:
            try:
                adapter = factory(
                    manifest,
                    root=self.root,
                    resource_manager=self.resource_manager,
                    overrides=overrides,
                )
            except TypeError:
                adapter = factory(manifest)
            if isinstance(adapter, CameraTargetAdapter):
                return adapter
        cls = _default_adapter_class(manifest.generation)
        return cls(
            manifest=manifest,
            root=self.root,
            resource_manager=self.resource_manager,
            overrides=overrides,
        )

    def detach_in_memory(self, name_or_alias: str) -> bool:
        try:
            tid = self.resolve_id(name_or_alias)
        except KeyError:
            return False
        self._targets.pop(tid, None)
        self._adapter_factories.pop(tid, None)
        for alias, target in list(self._aliases.items()):
            if target == tid:
                self._aliases.pop(alias, None)
        return True
