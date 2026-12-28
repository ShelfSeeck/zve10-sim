"""External vs repository resource management, resolution, fetch, verify, and detach."""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
from typing import Any

from .config import ROOT
from .target_base import PreflightResult, ResourceRequirement, TargetManifest

_SAFE_ID_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,63}$")
_SAFE_REPO_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$")
_CTRL_CHARS_RE = re.compile(r"[\x00-\x1f\x7f]")

OVERRIDE_KEYS = (
    "upstream_dir",
    "qemu_bin",
    "kernel_img",
    "firmware_path",
    "body_top_image",
    "body_rear_image",
)


def validate_target_id(target_id: str) -> str:
    tid = str(target_id or "").strip().lower()
    if not tid or not _SAFE_ID_RE.match(tid):
        raise ValueError(f"Invalid target id: {target_id!r}")
    return tid


def validate_repo_name(repo: str) -> str:
    name = str(repo or "").strip()
    if not name or "/" in name or "\\" in name or name in (".", "..") or not _SAFE_REPO_RE.match(name):
        raise ValueError(f"Invalid upstream repo name: {repo!r}")
    return name


def validate_safe_relpath(rel: str) -> str:
    raw = str(rel or "").strip()
    if not raw:
        return ""
    if _CTRL_CHARS_RE.search(raw) or "\\" in raw or raw.startswith("/"):
        raise ValueError(f"Unsafe relative resource path: {rel!r}")
    parts = PurePosixPath(raw).parts
    if any(p == ".." for p in parts):
        raise ValueError(f"Path traversal rejected in relative path: {rel!r}")
    return raw


def validate_override_path(raw: str) -> str:
    val = str(raw or "").strip()
    if not val:
        return ""
    if _CTRL_CHARS_RE.search(val):
        raise ValueError(f"Control characters rejected in path override: {raw!r}")
    if ".." in Path(val).parts or ".." in PurePosixPath(val.replace("\\", "/")).parts:
        raise ValueError(f"Path traversal rejected in override path: {raw!r}")
    return val


def _dir_has_content(path: Path) -> bool:
    if not path.is_dir():
        return False
    try:
        next(path.iterdir())
        return True
    except (StopIteration, OSError):
        return False


def _matches_markers(path: Path, markers: list[str]) -> bool:
    if not path.is_dir():
        return False
    if not markers:
        return _dir_has_content(path)
    for rel in markers:
        safe_rel = validate_safe_relpath(rel)
        if safe_rel and (path / safe_rel).exists():
            return True
    return False


def _safe_join_under(base: Path, rel: str) -> Path:
    safe_rel = validate_safe_relpath(rel)
    base_res = base.resolve()
    cand = (base_res / safe_rel).resolve()
    if cand != base_res and base_res not in cand.parents:
        raise ValueError(f"Path traversal rejected: {rel!r} escapes {base_res}")
    return cand


class ResourceManager:
    """Separates repo-owned code from external loadable binaries/firmware/upstreams."""

    def __init__(self, root: Path = ROOT, external_dir: Path | None = None) -> None:
        self.root = Path(root).resolve()
        self.external_dir = (
            Path(external_dir).resolve() if external_dir is not None else (self.root / "external")
        )
        self.config_path = self.external_dir / "resources.json"
        self.upstreams_dir = self.external_dir / "upstreams"

    def load_config(self) -> dict[str, Any]:
        if not self.config_path.is_file():
            return {"version": 1, "targets": {}, "upstreams": {}}
        try:
            data = json.loads(self.config_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {"version": 1, "targets": {}, "upstreams": {}}
        if not isinstance(data, dict):
            return {"version": 1, "targets": {}, "upstreams": {}}
        data.setdefault("version", 1)
        data.setdefault("targets", {})
        data.setdefault("upstreams", {})
        return data

    def save_config(self, cfg: dict[str, Any]) -> Path:
        self.external_dir.mkdir(parents=True, exist_ok=True)
        tmp = self.config_path.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(cfg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        tmp.replace(self.config_path)
        return self.config_path

    def get_target_overrides(self, target_id: str) -> dict[str, str]:
        tid = validate_target_id(target_id)
        cfg = self.load_config()
        raw = cfg.get("targets", {}).get(tid, {})
        if not isinstance(raw, dict):
            return {}
        out: dict[str, str] = {}
        for k, v in raw.items():
            if isinstance(v, str) and v.strip():
                out[str(k)] = validate_override_path(v)
        return out

    def set_target_override(self, target_id: str, key: str, value: str) -> dict[str, str]:
        tid = validate_target_id(target_id)
        clean_key = str(key or "").strip()
        if not clean_key or _CTRL_CHARS_RE.search(clean_key):
            raise ValueError(f"Invalid override key: {key!r}")
        clean_val = validate_override_path(value)
        cfg = self.load_config()
        targets = cfg.setdefault("targets", {})
        entry = targets.setdefault(tid, {})
        if clean_val:
            entry[clean_key] = clean_val
        else:
            entry.pop(clean_key, None)
        if not entry:
            targets.pop(tid, None)
        self.save_config(cfg)
        return self.get_target_overrides(tid)

    def resolve_upstream_dir(
        self,
        manifest: TargetManifest,
        overrides: dict[str, str] | None = None,
    ) -> tuple[Path | None, str]:
        """Resolve upstream repo dir using strict 7-tier priority order:
        1) explicit override
        2) <ID_UPPER>_QEMU_DIR (or manifest.upstream.env_var)
        3) external/resources.json
        4) SIM_UPSTREAMS_DIR/<repo>
        5) external/upstreams/<repo>
        6) third_party/<repo>
        7) ../<repo>
        """
        tid = validate_target_id(manifest.id)
        ov = overrides or {}

        # (1) Explicit override
        explicit = ov.get("upstream_dir") or ov.get("upstream") or ""
        if explicit:
            clean = validate_override_path(explicit)
            return Path(clean), "override"

        # (2) <ID_UPPER>_QEMU_DIR / upstream.env_var / alias env vars
        env_candidates: list[str] = []
        primary_env = f"{tid.upper().replace('-', '_')}_QEMU_DIR"
        env_candidates.append(primary_env)
        if manifest.upstream.env_var and manifest.upstream.env_var not in env_candidates:
            env_candidates.append(manifest.upstream.env_var)
        for alias in manifest.aliases:
            a_env = f"{alias.upper().replace('-', '_')}_QEMU_DIR"
            if a_env not in env_candidates:
                env_candidates.append(a_env)
        for env_name in env_candidates:
            val = os.environ.get(env_name, "").strip()
            if val:
                return Path(validate_override_path(val)), f"env:{env_name}"

        repo = manifest.upstream.repo.strip()
        if repo:
            validate_repo_name(repo)

        # (3) external/resources.json
        cfg = self.load_config()
        target_cfg = cfg.get("targets", {}).get(tid, {})
        if isinstance(target_cfg, dict) and target_cfg.get("upstream_dir"):
            return Path(validate_override_path(str(target_cfg["upstream_dir"]))), "resources.json"
        if repo:
            up_cfg = cfg.get("upstreams", {}).get(repo)
            if isinstance(up_cfg, str) and up_cfg.strip():
                return Path(validate_override_path(up_cfg)), "resources.json"

        if not repo:
            return None, "none"

        # Tiers (4)-(7)
        tiered: list[tuple[Path, str]] = []
        sim_upstreams = os.environ.get("SIM_UPSTREAMS_DIR", "").strip()
        if sim_upstreams:
            base = Path(validate_override_path(sim_upstreams))
            tiered.append((base / repo, "env:SIM_UPSTREAMS_DIR"))
        tiered.append((self.upstreams_dir / repo, "external/upstreams"))
        tiered.append((self.root / "third_party" / repo, "third_party"))
        tiered.append((self.root.parent / repo, "sibling"))

        markers = list(manifest.upstream.marker_files)
        # Prefer first tier that actually matches marker files or has content
        for cand, label in tiered:
            if _matches_markers(cand, markers):
                return cand, label
        for cand, label in tiered:
            if _dir_has_content(cand):
                return cand, label
        # Next prefer an existing directory (e.g. initialized empty checkout or test dir)
        for cand, label in tiered:
            if cand.is_dir():
                return cand, label
        # Default fallback path so callers know where to fetch/place it
        return tiered[0][0], "missing"

    def _resolve_single_requirement(
        self,
        manifest: TargetManifest,
        req: ResourceRequirement,
        upstream_dir: Path | None,
        saved_overrides: dict[str, str],
        explicit_overrides: dict[str, str],
    ) -> dict[str, Any]:
        tid = manifest.id
        resolved_path: Path | None = None
        origin = "unresolved"

        override_keys = [k for k in (req.override_key, req.id) if k]
        # 1) Explicit override
        for k in override_keys:
            if explicit_overrides.get(k):
                resolved_path = Path(validate_override_path(explicit_overrides[k]))
                origin = f"override:{k}"
                break

        # 2) Resource-specific environment variable
        if resolved_path is None:
            env_vars: list[str] = []
            if req.env_var:
                env_vars.append(req.env_var)
            if req.override_key:
                env_vars.append(f"{tid.upper().replace('-', '_')}_{req.override_key.upper()}")
            for ev in env_vars:
                val = os.environ.get(ev, "").strip()
                if val:
                    resolved_path = Path(validate_override_path(val))
                    origin = f"env:{ev}"
                    break

        # 3) external/resources.json override
        if resolved_path is None:
            for k in override_keys:
                if saved_overrides.get(k):
                    resolved_path = Path(validate_override_path(saved_overrides[k]))
                    origin = f"resources.json:{k}"
                    break

        # 4) Relative path under repo root or upstream_dir (with fallbacks)
        if resolved_path is None:
            rel_candidates = [r for r in [req.rel_path, *req.fallback_rel_paths] if r]
            if req.source == "repo":
                base_dir = self.root
                if manifest.target_dir is not None and req.rel_path.startswith("target:"):
                    base_dir = manifest.target_dir
                for rel in rel_candidates:
                    actual_rel = rel[len("target:"):] if rel.startswith("target:") else rel
                    cand_base = manifest.target_dir if (rel.startswith("target:") and manifest.target_dir) else self.root
                    cand = _safe_join_under(cand_base, actual_rel)
                    if resolved_path is None:
                        resolved_path = cand
                        origin = "repo"
                    if cand.exists():
                        resolved_path = cand
                        origin = "repo"
                        break
            else:
                if req.kind == "repo" and not rel_candidates:
                    if upstream_dir is not None:
                        resolved_path = upstream_dir
                        origin = "upstream"
                elif upstream_dir is not None:
                    for rel in rel_candidates:
                        cand = _safe_join_under(upstream_dir, rel)
                        if resolved_path is None:
                            resolved_path = cand
                            origin = "upstream"
                        if cand.exists():
                            resolved_path = cand
                            origin = "upstream"
                            break

        exists = False
        if resolved_path is not None:
            if req.kind in ("directory", "repo"):
                exists = resolved_path.is_dir() and (
                    _dir_has_content(resolved_path) if req.kind == "repo" else True
                )
            else:
                exists = resolved_path.is_file()

        return {
            "id": req.id,
            "name": req.label or req.id,
            "label": req.label or req.id,
            "role": req.override_key or req.id,
            "kind": req.kind,
            "source": req.source,
            "required": req.required,
            "path": str(resolved_path) if resolved_path is not None else "",
            "exists": exists,
            "ok": exists,
            "origin": origin,
            "hint": req.hint,
        }

    def resolve_target_resources(
        self,
        manifest: TargetManifest,
        overrides: dict[str, str] | None = None,
    ) -> dict[str, Any]:
        tid = validate_target_id(manifest.id)
        explicit_ov: dict[str, str] = {}
        for k, v in (overrides or {}).items():
            if v:
                explicit_ov[str(k)] = validate_override_path(str(v))
        saved_ov = self.get_target_overrides(tid)
        upstream_dir, upstream_source = self.resolve_upstream_dir(manifest, overrides=explicit_ov)

        resolved_map: dict[str, dict[str, Any]] = {}
        items: list[dict[str, Any]] = []
        for req in manifest.resources:
            info = self._resolve_single_requirement(
                manifest=manifest,
                req=req,
                upstream_dir=upstream_dir,
                saved_overrides=saved_ov,
                explicit_overrides=explicit_ov,
            )
            resolved_map[req.id] = info
            items.append(info)

        # Also include body image overrides if explicitly supplied or saved
        for img_key in ("body_top_image", "body_rear_image"):
            val = explicit_ov.get(img_key) or saved_ov.get(img_key)
            if val and img_key not in resolved_map:
                p = Path(val)
                info = {
                    "id": img_key,
                    "name": img_key,
                    "label": img_key,
                    "role": img_key,
                    "kind": "image",
                    "source": "external",
                    "required": False,
                    "path": str(p),
                    "exists": p.is_file(),
                    "ok": p.is_file(),
                    "origin": "override" if explicit_ov.get(img_key) else "resources.json",
                    "hint": "Optional custom camera body photo override",
                }
                resolved_map[img_key] = info
                items.append(info)

        return {
            "target_id": tid,
            "upstream_dir": str(upstream_dir) if upstream_dir is not None else "",
            "upstream_source": upstream_source,
            "resources": resolved_map,
            "items": items,
            "overrides": {**saved_ov, **explicit_ov},
        }

    def preflight(
        self,
        manifest: TargetManifest,
        overrides: dict[str, str] | None = None,
    ) -> PreflightResult:
        res = self.resolve_target_resources(manifest, overrides=overrides)
        items = res["items"]
        missing: list[str] = []
        missing_items: list[dict[str, Any]] = []
        warnings: list[str] = []
        resolved_paths: dict[str, str] = {}
        repo_resources: list[dict[str, Any]] = []
        external_resources: list[dict[str, Any]] = []

        if res["upstream_dir"]:
            resolved_paths["upstream_dir"] = res["upstream_dir"]

        for item in items:
            if item["path"]:
                resolved_paths[item["id"]] = item["path"]
            if item["source"] == "repo":
                repo_resources.append(item)
            else:
                external_resources.append(item)
            if not item["exists"]:
                desc = f"{item['label']} ({item['path'] or 'unconfigured'})"
                if item["required"]:
                    missing.append(desc)
                    missing_items.append(item)
                else:
                    warnings.append(desc)

        ok = len(missing) == 0
        error = "" if ok else f"Missing {len(missing)} required resource(s) for {manifest.id}"
        return PreflightResult(
            ok=ok,
            target_id=manifest.id,
            missing=missing,
            missing_items=missing_items,
            warnings=warnings,
            resolved=resolved_paths,
            items=items,
            repo_resources=repo_resources,
            external_resources=external_resources,
            upstream_dir=res["upstream_dir"],
            upstream_source=res["upstream_source"],
            error=error,
        )

    def fetch_upstream(
        self,
        manifest: TargetManifest,
        dest: Path | None = None,
        method: str = "auto",
        dry_run: bool = False,
    ) -> dict[str, Any]:
        tid = validate_target_id(manifest.id)
        repo = manifest.upstream.repo.strip()
        if not repo:
            return {"ok": False, "target_id": tid, "error": f"Target {tid} defines no upstream repository"}
        validate_repo_name(repo)

        if dest is not None:
            dest_path = Path(validate_override_path(str(dest))).resolve()
        else:
            dest_path = _safe_join_under(self.upstreams_dir, repo)

        if _dir_has_content(dest_path):
            ver = self.verify_upstream(manifest, overrides={"upstream_dir": str(dest_path)})
            return {
                "ok": True,
                "target_id": tid,
                "already_exists": True,
                "path": str(dest_path),
                "verified": ver,
            }

        gh_repo = manifest.upstream.github_repo.strip()
        git_url = manifest.upstream.git_url.strip()
        branch = manifest.upstream.branch.strip()

        if not gh_repo and git_url.startswith("https://github.com/"):
            slug = git_url[len("https://github.com/"):].removesuffix(".git").strip("/")
            if slug.count("/") == 1:
                gh_repo = slug
        if not git_url and gh_repo:
            git_url = f"https://github.com/{gh_repo}.git"

        if not gh_repo and not git_url:
            return {
                "ok": False,
                "target_id": tid,
                "error": f"No upstream git_url or github_repo configured for {tid}",
            }

        use_gh = method == "gh" or (method == "auto" and bool(gh_repo) and shutil.which("gh") is not None)
        if use_gh:
            if not gh_repo:
                return {"ok": False, "target_id": tid, "error": "gh method requested but github_repo is empty"}
            cmd = ["gh", "repo", "clone", gh_repo, str(dest_path), "--", "--depth", "1"]
            if branch:
                cmd.extend(["--branch", branch])
        else:
            cmd = ["git", "clone", "--depth", "1"]
            if branch:
                cmd.extend(["--branch", branch])
            cmd.extend([git_url, str(dest_path)])

        if dry_run:
            return {
                "ok": True,
                "dry_run": True,
                "target_id": tid,
                "path": str(dest_path),
                "command": cmd,
            }

        dest_path.parent.mkdir(parents=True, exist_ok=True)
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            return {
                "ok": False,
                "target_id": tid,
                "path": str(dest_path),
                "command": cmd,
                "returncode": proc.returncode,
                "stderr": proc.stderr.strip(),
            }

        self.set_target_override(tid, "upstream_dir", str(dest_path))
        ver = self.verify_upstream(manifest, overrides={"upstream_dir": str(dest_path)})
        return {
            "ok": True,
            "target_id": tid,
            "path": str(dest_path),
            "command": cmd,
            "verified": ver,
        }

    def verify_upstream(
        self,
        manifest: TargetManifest,
        overrides: dict[str, str] | None = None,
    ) -> dict[str, Any]:
        tid = validate_target_id(manifest.id)
        upstream_dir, upstream_source = self.resolve_upstream_dir(manifest, overrides=overrides)
        if upstream_dir is None or not upstream_dir.is_dir():
            return {
                "ok": False,
                "target_id": tid,
                "upstream_dir": str(upstream_dir) if upstream_dir else "",
                "upstream_source": upstream_source,
                "checked": [],
                "missing": ["upstream_dir"],
                "git_head": "",
            }

        checked: list[dict[str, Any]] = []
        missing: list[str] = []
        for rel in manifest.upstream.marker_files:
            cand = _safe_join_under(upstream_dir, rel)
            exists = cand.exists()
            checked.append({"rel_path": rel, "path": str(cand), "exists": exists})
            if not exists:
                missing.append(rel)

        git_head = ""
        if (upstream_dir / ".git").exists() and shutil.which("git"):
            res = subprocess.run(
                ["git", "-C", str(upstream_dir), "rev-parse", "--short", "HEAD"],
                capture_output=True,
                text=True,
            )
            if res.returncode == 0:
                git_head = res.stdout.strip()

        has_any_content = _dir_has_content(upstream_dir)
        ok = has_any_content and len(missing) == 0
        return {
            "ok": ok,
            "target_id": tid,
            "upstream_dir": str(upstream_dir),
            "upstream_source": upstream_source,
            "checked": checked,
            "missing": missing,
            "git_head": git_head,
        }

    def detach_target_resources(
        self,
        target_id: str,
        remove_upstream: bool = False,
        remove_work: bool = False,
        manifest: TargetManifest | None = None,
    ) -> dict[str, Any]:
        tid = validate_target_id(target_id)
        cfg = self.load_config()
        removed_config = False
        removed_paths: list[str] = []

        target_entry = cfg.get("targets", {}).pop(tid, None)
        if target_entry is not None:
            removed_config = True

        repo = manifest.upstream.repo.strip() if manifest and manifest.upstream.repo else ""
        if repo:
            validate_repo_name(repo)
            if repo in cfg.get("upstreams", {}):
                cfg["upstreams"].pop(repo, None)
                removed_config = True

        if removed_config:
            self.save_config(cfg)

        # Only delete upstream clones strictly inside external/upstreams/
        if remove_upstream and repo:
            cand = _safe_join_under(self.upstreams_dir, repo)
            up_root = self.upstreams_dir.resolve()
            if cand.exists() and up_root in cand.parents:
                shutil.rmtree(cand)
                removed_paths.append(str(cand))

        # Only delete isolated work/models/<tid>, never root work/
        if remove_work and tid != "zve10":
            models_root = (self.root / "work" / "models").resolve()
            model_work = _safe_join_under(models_root, tid)
            if model_work.exists() and models_root in model_work.parents:
                shutil.rmtree(model_work)
                removed_paths.append(str(model_work))

        return {
            "ok": True,
            "target_id": tid,
            "removed_config": removed_config,
            "removed_paths": removed_paths,
        }

    def check_host_environment(self, target_arch: str | None = None) -> dict[str, Any]:
        """Check required host runtime dependencies and optional cross-compilers."""
        required_cmds = ("cpio", "fakeroot", "readelf", "gcc")
        required_py = ("PIL", "elftools")
        items: list[dict[str, Any]] = []
        missing_required: list[str] = []

        for cmd in required_cmds:
            path = shutil.which(cmd) or ""
            ok = bool(path)
            if not ok:
                missing_required.append(cmd)
            items.append({"id": cmd, "kind": "command", "required": True, "ok": ok, "path": path})

        for mod in required_py:
            ok = importlib.util.find_spec(mod) is not None
            if not ok:
                missing_required.append(f"python3-{mod.lower()}")
            items.append({"id": mod, "kind": "python", "required": True, "ok": ok, "path": ""})

        arm_cc = os.environ.get("ARM_CC", "").strip()
        if not arm_cc:
            local_arm = (self.root.parent / ".toolchains" / "arm-linux-gnueabi-bin" / "arm-linux-gnueabi-gcc").resolve()
            arm_cc = str(local_arm) if local_arm.is_file() else (shutil.which("arm-linux-gnueabi-gcc") or "")
        a64_cc = os.environ.get("AARCH64_CC", "").strip()
        if not a64_cc:
            local_a64 = (self.root.parent / ".toolchains" / "aarch64-linux-gnu-bin" / "aarch64-linux-gnu-gcc").resolve()
            a64_cc = str(local_a64) if local_a64.is_file() else (shutil.which("aarch64-linux-gnu-gcc") or "")

        if target_arch in (None, "armv7"):
            items.append({"id": "ARM_CC", "kind": "compiler", "required": False, "ok": bool(arm_cc and (Path(arm_cc).is_file() or shutil.which(arm_cc))), "path": arm_cc})
        if target_arch in (None, "aarch64"):
            items.append({"id": "AARCH64_CC", "kind": "compiler", "required": False, "ok": bool(a64_cc and (Path(a64_cc).is_file() or shutil.which(a64_cc))), "path": a64_cc})

        return {
            "ok": len(missing_required) == 0,
            "missing": missing_required,
            "items": items,
        }

    def export_summary(
        self,
        manifests: list[TargetManifest],
        overrides_by_target: dict[str, dict[str, str]] | None = None,
    ) -> dict[str, Any]:
        ov_map = overrides_by_target or {}
        targets_list: list[dict[str, Any]] = []
        models_dict: dict[str, dict[str, Any]] = {}
        ready_count = 0
        missing_external = 0

        for m in manifests:
            pf = self.preflight(m, overrides=ov_map.get(m.id))
            if pf.ok:
                ready_count += 1
            missing_external += sum(1 for item in pf.missing_items if item.get("source") == "external")
            entry = {
                "id": m.id,
                "name": m.name,
                "model_code": m.model_code,
                "generation": m.generation,
                "soc": m.soc,
                "arch": m.arch,
                "firmware": m.firmware,
                **pf.to_dict(),
            }
            targets_list.append(entry)
            models_dict[m.id] = entry

        target_arch = manifests[0].arch if len(manifests) == 1 else None
        host_env = self.check_host_environment(target_arch=target_arch)
        return {
            "ok": ready_count == len(manifests),
            "external_dir": str(self.external_dir),
            "config_path": str(self.config_path),
            "host": host_env,
            "targets": targets_list,
            "models": models_dict,
            "summary": {
                "total": len(manifests),
                "ready": ready_count,
                "missing_external": missing_external,
            },
        }
