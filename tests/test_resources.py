#!/usr/bin/env python3
"""Host-only unit tests for 7-tier external resource resolution, preflight, detach, and repo hygiene."""
from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore.resources import (  # noqa: E402
    ResourceManager,
    validate_override_path,
    validate_repo_name,
    validate_safe_relpath,
    validate_target_id,
)
from simcore.target_base import ResourceRequirement, TargetManifest, UpstreamSpec  # noqa: E402


def _make_manifest(tid: str = "demo", repo: str = "demo-qemu") -> TargetManifest:
    return TargetManifest(
        id=tid,
        name=f"Demo {tid}",
        upstream=UpstreamSpec(
            repo=repo,
            git_url=f"https://github.com/example/{repo}.git",
            env_var=f"{tid.upper()}_QEMU_DIR",
            marker_files=["README.md"],
        ),
        resources=[
            ResourceRequirement(
                id="kernel_img",
                label="Kernel Image",
                kind="file",
                source="external",
                required=True,
                rel_path="work/Image",
                override_key="kernel_img",
            ),
            ResourceRequirement(
                id="repo_script",
                label="Repo Helper",
                kind="file",
                source="repo",
                required=True,
                rel_path="helper.txt",
            ),
        ],
    )


class ResourceResolutionTests(unittest.TestCase):
    def test_seven_tier_upstream_priority(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            root = base / "repo"
            root.mkdir()
            rm = ResourceManager(root=root)
            m = _make_manifest("demo", "demo-qemu")

            t7 = base / "demo-qemu"
            t6 = root / "third_party" / "demo-qemu"
            t5 = rm.upstreams_dir / "demo-qemu"
            sim_up_base = base / "sim_upstreams"
            t4 = sim_up_base / "demo-qemu"
            t3 = base / "tier3_cfg"
            t2 = base / "tier2_env"
            t1 = base / "tier1_override"
            for d in (t7, t6, t5, t4, t3, t2, t1):
                d.mkdir(parents=True, exist_ok=True)
                (d / "README.md").write_text("ok", encoding="utf-8")

            clean_env = {
                k: v
                for k, v in os.environ.items()
                if k not in ("DEMO_QEMU_DIR", "SIM_UPSTREAMS_DIR")
            }
            with mock.patch.dict(os.environ, clean_env, clear=True):
                # Tier 7: sibling ../demo-qemu
                # First remove higher tiers 5 & 6 temporarily by checking after creating in order:
                shutil_dirs = (t5, t6)
                for d in shutil_dirs:
                    (d / "README.md").unlink()
                t5.rmdir()
                t6.rmdir()
                p, src = rm.resolve_upstream_dir(m)
                self.assertEqual((p, src), (t7, "sibling"))

                # Tier 6: third_party/demo-qemu
                t6.mkdir(parents=True, exist_ok=True)
                (t6 / "README.md").write_text("ok", encoding="utf-8")
                p, src = rm.resolve_upstream_dir(m)
                self.assertEqual((p, src), (t6, "third_party"))

                # Tier 5: external/upstreams/demo-qemu
                t5.mkdir(parents=True, exist_ok=True)
                (t5 / "README.md").write_text("ok", encoding="utf-8")
                p, src = rm.resolve_upstream_dir(m)
                self.assertEqual((p, src), (t5, "external/upstreams"))

                # Tier 4: SIM_UPSTREAMS_DIR
                with mock.patch.dict(os.environ, {"SIM_UPSTREAMS_DIR": str(sim_up_base)}):
                    p, src = rm.resolve_upstream_dir(m)
                    self.assertEqual((p, src), (t4, "env:SIM_UPSTREAMS_DIR"))

                    # Tier 3: external/resources.json
                    rm.set_target_override("demo", "upstream_dir", str(t3))
                    p, src = rm.resolve_upstream_dir(m)
                    self.assertEqual((p, src), (t3, "resources.json"))

                    # Tier 2: DEMO_QEMU_DIR
                    with mock.patch.dict(os.environ, {"DEMO_QEMU_DIR": str(t2)}):
                        p, src = rm.resolve_upstream_dir(m)
                        self.assertEqual((p, src), (t2, "env:DEMO_QEMU_DIR"))

                        # Tier 1: explicit override
                        p, src = rm.resolve_upstream_dir(m, overrides={"upstream_dir": str(t1)})
                        self.assertEqual((p, src), (t1, "override"))

    def test_preflight_fetch_dry_run_verify_and_detach(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "helper.txt").write_text("ok", encoding="utf-8")
            (root / "work" / "nand").mkdir(parents=True)
            (root / "work" / "models" / "demo").mkdir(parents=True)

            rm = ResourceManager(root=root)
            m = _make_manifest("demo", "demo-qemu")

            # Missing external kernel -> preflight False
            pf_missing = rm.preflight(m)
            self.assertFalse(pf_missing.ok)
            self.assertTrue(any("Kernel Image" in item for item in pf_missing.missing))

            # Populate external/upstreams/demo-qemu + kernel -> preflight True
            up = rm.upstreams_dir / "demo-qemu"
            (up / "work").mkdir(parents=True)
            (up / "README.md").write_text("ok", encoding="utf-8")
            (up / "work" / "Image").write_bytes(b"kernel")
            rm.set_target_override("demo", "upstream_dir", str(up))

            pf_ok = rm.preflight(m)
            self.assertTrue(pf_ok.ok)
            ver = rm.verify_upstream(m)
            self.assertTrue(ver["ok"])

            summary = rm.export_summary([m])
            self.assertTrue(summary["ok"])
            self.assertEqual(summary["summary"], {"total": 1, "ready": 1, "missing_external": 0})

            # Detach removes config, external/upstreams/demo-qemu, and work/models/demo (never work/nand)
            det = rm.detach_target_resources("demo", remove_upstream=True, remove_work=True, manifest=m)
            self.assertTrue(det["ok"])
            self.assertTrue(det["removed_config"])
            self.assertFalse(up.exists())
            self.assertFalse((root / "work" / "models" / "demo").exists())
            self.assertTrue((root / "work" / "nand").exists())

            # zve10 work/ is never deleted by detach
            z_det = rm.detach_target_resources("zve10", remove_upstream=False, remove_work=True)
            self.assertTrue(z_det["ok"])
            self.assertTrue((root / "work" / "nand").exists())

            # fetch_upstream dry_run returns command without cloning
            dry = rm.fetch_upstream(m, method="git", dry_run=True)
            self.assertTrue(dry["ok"])
            self.assertTrue(dry["dry_run"])
            self.assertEqual(dry["command"][:3], ["git", "clone", "--depth"])

    def test_validators_reject_traversal_and_unsafe_inputs(self) -> None:
        self.assertEqual(validate_target_id("ZVE10"), "zve10")
        for bad_id in ("", "../etc", "a/b", "bad id"):
            with self.assertRaises(ValueError):
                validate_target_id(bad_id)

        self.assertEqual(validate_repo_name("zve10-qemu"), "zve10-qemu")
        for bad_repo in ("", "..", "a/b", "a\\b"):
            with self.assertRaises(ValueError):
                validate_repo_name(bad_repo)

        for bad_rel in ("/etc/passwd", "../secret", "a\\b", "bad\nline"):
            with self.assertRaises(ValueError):
                validate_safe_relpath(bad_rel)
        for bad_ov in ("../secret", "a/../b", "bad\nline"):
            with self.assertRaises(ValueError):
                validate_override_path(bad_ov)

    def test_zero_hardcoded_home_paths_across_repo(self) -> None:
        candidates: list[Path] = []
        for pattern in (
            "simcore/*.py",
            "scripts/*.py",
            "bin/*.py",
            "tests/*.py",
            "targets/*/manifest.json",
            "targets/*/body.json",
            "targets/*/adapter.py",
            "web/*.js",
            "web/js/*.js",
            "docs/*.md",
        ):
            candidates.extend(ROOT.glob(pattern))
        needle = "/ho" + "me/"
        candidates.extend([ROOT / "sim.py", ROOT / "Makefile", ROOT / "README.md", ROOT / "README.zh-CN.md"])
        for path in candidates:
            if path.is_file() and path.name not in ("test_simcore.py", "test_resources.py"):
                text = path.read_text(encoding="utf-8")
                self.assertNotIn(needle, text, f"Hardcoded {needle} found in {path.relative_to(ROOT)}")


if __name__ == "__main__":
    unittest.main()
