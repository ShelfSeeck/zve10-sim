#!/usr/bin/env python3
"""CLI tool for inspecting, fetching, verifying, binding, and detaching external camera resources."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore.resources import ResourceManager  # noqa: E402
from simcore.targets import TargetRegistry  # noqa: E402


def _print_json(data: Any) -> None:
    print(json.dumps(data, indent=2, ensure_ascii=False))


def _print_summary_text(summary: dict[str, Any]) -> None:
    s = summary["summary"]
    print(f"External dir: {summary['external_dir']}")
    print(f"Config path : {summary['config_path']}")
    host = summary.get("host")
    if isinstance(host, dict):
        if host.get("ok"):
            print("Host tools  : OK")
        else:
            print(f"Host tools  : MISSING ({', '.join(host.get('missing', []))})")
    print(f"Targets     : {s['ready']}/{s['total']} ready (missing external: {s['missing_external']})")
    for t in summary["targets"]:
        status = "READY" if t["ok"] else "MISSING"
        print(f"\n[{status}] {t['id']} - {t['name']} ({t['generation']} / {t['soc']} / {t['arch']})")
        if t.get("upstream_dir"):
            print(f"  upstream : {t['upstream_dir']} ({t.get('upstream_source', '')})")
        for item in t.get("items", []):
            tag = "REPO" if item["source"] == "repo" else "EXT "
            ok_tag = "OK " if item["exists"] else ("REQ" if item["required"] else "OPT")
            print(f"  [{tag}][{ok_tag}] {item['id']}: {item['path'] or '(unresolved)'}")
            if not item["exists"] and item.get("hint"):
                print(f"             hint: {item['hint']}")


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="Manage external loadable camera simulator resources.")
    ap.add_argument("--target-dir", action="append", default=[], help="Extra target pack search directory")
    ap.add_argument("--external-dir", default="", help="Override external/ resource directory")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_status = sub.add_parser("status", aliases=["list", "doctor"], help="Inspect resource readiness")
    p_status.add_argument("--model", default="", help="Filter to a single target model or alias")
    p_status.add_argument("--strict", action="store_true", help="Exit 1 if any target is missing resources")
    p_status.add_argument("--json", action="store_true", help="Output JSON")

    p_fetch = sub.add_parser("fetch", help="Clone an upstream QEMU repository into external/upstreams/")
    p_fetch.add_argument("model", help="Target model id or alias")
    p_fetch.add_argument("--method", choices=("auto", "gh", "git"), default="auto")
    p_fetch.add_argument("--dest", default="", help="Optional destination directory")
    p_fetch.add_argument("--dry-run", action="store_true", help="Print command without executing")
    p_fetch.add_argument("--json", action="store_true")

    p_verify = sub.add_parser("verify", help="Verify upstream repository markers and git HEAD")
    p_verify.add_argument("model", help="Target model id or alias")
    p_verify.add_argument("--upstream-dir", default="")
    p_verify.add_argument("--json", action="store_true")

    p_bind = sub.add_parser("bind", help="Bind explicit external resource paths in external/resources.json")
    p_bind.add_argument("model", help="Target model id or alias")
    p_bind.add_argument("--upstream-dir", default="")
    p_bind.add_argument("--qemu-bin", default="")
    p_bind.add_argument("--kernel-img", default="")
    p_bind.add_argument("--firmware-path", default="")
    p_bind.add_argument("--body-top-image", default="")
    p_bind.add_argument("--body-rear-image", default="")
    p_bind.add_argument("--json", action="store_true")

    p_detach = sub.add_parser("detach", help="Detach external bindings (and optionally clean local clones/work)")
    p_detach.add_argument("model", help="Target model id or alias")
    p_detach.add_argument("--remove-upstream", action="store_true", help="Delete clone under external/upstreams/")
    p_detach.add_argument("--remove-work", action="store_true", help="Delete isolated work/models/<id>/")
    p_detach.add_argument("--json", action="store_true")

    p_export = sub.add_parser("export", help="Export full JSON resource summary")
    p_export.add_argument("--out", default="", help="Optional output file path")
    return ap


def run_cli(argv: list[str] | None = None, root: Path = ROOT) -> int:
    args = build_parser().parse_args(argv)
    rm = ResourceManager(root=root, external_dir=Path(args.external_dir) if args.external_dir else None)
    reg = TargetRegistry(root=root, extra_dirs=args.target_dir, resource_manager=rm)

    if args.cmd in ("status", "list", "doctor"):
        manifests = [reg.get(args.model)] if args.model else reg.list_targets()
        summary = rm.export_summary(manifests)
        if args.json:
            _print_json(summary)
        else:
            _print_summary_text(summary)
        if getattr(args, "strict", False) and not summary["ok"]:
            return 1
        return 0

    if args.cmd == "fetch":
        manifest = reg.get(args.model)
        res = rm.fetch_upstream(
            manifest,
            dest=Path(args.dest) if args.dest else None,
            method=args.method,
            dry_run=args.dry_run,
        )
        if args.json:
            _print_json(res)
        else:
            print(json.dumps(res, ensure_ascii=False))
        return 0 if res.get("ok") else 1

    if args.cmd == "verify":
        manifest = reg.get(args.model)
        ov = {"upstream_dir": args.upstream_dir} if args.upstream_dir else None
        res = rm.verify_upstream(manifest, overrides=ov)
        if args.json:
            _print_json(res)
        else:
            status = "OK" if res["ok"] else "FAILED"
            print(f"[{status}] {res['target_id']}: {res['upstream_dir']} ({res['upstream_source']})")
            if res.get("git_head"):
                print(f"  HEAD: {res['git_head']}")
            if res.get("missing"):
                print(f"  Missing: {', '.join(res['missing'])}")
        return 0 if res.get("ok") else 1

    if args.cmd == "bind":
        manifest = reg.get(args.model)
        updates = {
            "upstream_dir": args.upstream_dir,
            "qemu_bin": args.qemu_bin,
            "kernel_img": args.kernel_img,
            "firmware_path": args.firmware_path,
            "body_top_image": args.body_top_image,
            "body_rear_image": args.body_rear_image,
        }
        applied: dict[str, str] = {}
        for k, v in updates.items():
            if v:
                applied = rm.set_target_override(manifest.id, k, v)
        pf = rm.preflight(manifest)
        out = {"ok": True, "target_id": manifest.id, "overrides": applied, "preflight": pf.to_dict()}
        if args.json:
            _print_json(out)
        else:
            print(f"Bound overrides for {manifest.id}: {applied}")
            print(f"Preflight ok={pf.ok} missing={len(pf.missing)}")
        return 0

    if args.cmd == "detach":
        manifest = reg.get(args.model) if reg.has(args.model) else None
        tid = manifest.id if manifest is not None else args.model
        res = rm.detach_target_resources(
            tid,
            remove_upstream=args.remove_upstream,
            remove_work=args.remove_work,
            manifest=manifest,
        )
        if args.json:
            _print_json(res)
        else:
            print(f"Detached {res['target_id']} (removed_config={res['removed_config']}, removed={res['removed_paths']})")
        return 0

    if args.cmd == "export":
        summary = rm.export_summary(reg.list_targets())
        text = json.dumps(summary, indent=2, ensure_ascii=False) + "\n"
        if args.out:
            out_p = Path(args.out)
            out_p.parent.mkdir(parents=True, exist_ok=True)
            out_p.write_text(text, encoding="utf-8")
            print(f"Exported resource summary to {out_p}")
        else:
            sys.stdout.write(text)
        return 0

    return 2


if __name__ == "__main__":
    raise SystemExit(run_cli())
