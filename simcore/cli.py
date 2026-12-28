"""CLI argument parsing, subcommands (models, doctor, resources), and server entrypoint."""
from __future__ import annotations

import argparse
import json
import signal
import sys
import threading
from typing import Any

from scripts import manage_resources

from .config import (
    BootOptions,
    ProfileConfig,
    ROOT,
    load_external_config,
    normalize_plugin_list,
    validate_mount,
)
from .facade import SimFacade
from .http_api import FastHTTPServer, make_handler
from .resources import ResourceManager
from .targets import TargetRegistry


def build_arg_parser() -> argparse.ArgumentParser:
    epilog = (
        "Subcommands:\n"
        "  models       List discovered camera models and readiness\n"
        "  doctor       Check host tools and external resource readiness\n"
        "  resources    Manage external upstreams (status/fetch/verify/bind/detach)\n"
        "\n"
        "Run 'python3 sim.py <subcommand> --help' for subcommand options."
    )
    ap = argparse.ArgumentParser(
        description="Multi-Camera Sony Virtual Camera Simulator",
        epilog=epilog,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--model", default="zve10", help="Camera target ID or alias (default: zve10)")
    ap.add_argument("--target-dir", action="append", default=[], help="Extra target pack search dir (repeatable)")
    ap.add_argument("--upstream-dir", default="", help="Override external upstream QEMU repo dir")
    ap.add_argument("--firmware", default="", help="Override external camera firmware path")
    ap.add_argument("--qemu-bin", default="", help="Override QEMU executable path")
    ap.add_argument("--kernel", default="", help="Override kernel image path")
    ap.add_argument("--cmos-image", default="", help="Optional initial custom CMOS image path")
    ap.add_argument("--strict-preflight", action="store_true", help="Exit non-zero if required external resources are missing")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8750)
    ap.add_argument("--config", default="", help="Optional external profiles.json manifest")
    ap.add_argument("--profile", default="", help="Profile ID from --config (default: stock)")
    ap.add_argument("--plugin", action="append", default=[], help="External .so plugin path (repeatable)")
    ap.add_argument("--sd-overlay", default="", help="External directory merged onto virtual SD card")
    ap.add_argument("--fs-overlay", default="", help="External directory merged onto guest rootfs")
    ap.add_argument("--plugin-log", default="", help="Optional guest log path readable via /api/logs")
    ap.add_argument("--lang", default="cn", choices=("cn", "jp"))
    ap.add_argument("--scene", default="scenic", choices=("scenic", "studio", "highkey", "raw_black"))
    ap.add_argument("--strict-warmboot", action="store_true", help="Respect warm.mode=2 in /setting/kemco.txt")
    ap.add_argument("--factory-reset", action="store_true", help="Reset persistent NAND to clean stock before boot")
    return ap


def _collect_overrides(args: argparse.Namespace) -> dict[str, str]:
    overrides: dict[str, str] = {}
    if getattr(args, "upstream_dir", ""):
        overrides["upstream_dir"] = args.upstream_dir
    if getattr(args, "firmware", ""):
        overrides["firmware_path"] = args.firmware
    if getattr(args, "qemu_bin", ""):
        overrides["qemu_bin"] = args.qemu_bin
    if getattr(args, "kernel", ""):
        overrides["kernel_img"] = args.kernel
    return overrides


def _cmd_models(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(prog="sim.py models", description="List discovered camera target packs")
    ap.add_argument("--target-dir", action="append", default=[])
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args(argv)

    rm = ResourceManager(root=ROOT)
    reg = TargetRegistry(root=ROOT, extra_dirs=args.target_dir, resource_manager=rm)
    rows: list[dict[str, Any]] = []
    for m in reg.list_targets():
        pf = rm.preflight(m)
        rows.append(
            {
                "id": m.id,
                "name": m.name,
                "model_code": m.model_code,
                "generation": m.generation,
                "soc": m.soc,
                "arch": m.arch,
                "firmware": m.firmware,
                "aliases": list(m.aliases),
                "preflight_ok": pf.ok,
                "missing_count": len(pf.missing),
            }
        )
    if args.json:
        print(json.dumps(rows, indent=2, ensure_ascii=False))
    else:
        for r in rows:
            status = "READY  " if r["preflight_ok"] else f"MISSING({r['missing_count']})"
            aliases = f" aliases={','.join(r['aliases'])}" if r["aliases"] else ""
            print(f"{r['id']:<8} {status:<12} {r['generation']:<15} {r['soc']:<10} {r['arch']:<8} {r['name']}{aliases}")
    return 0


def _cmd_doctor(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(prog="sim.py doctor", description="Check repo vs external resource readiness")
    ap.add_argument("--model", default="", help="Check a specific model (default: all)")
    ap.add_argument("--target-dir", action="append", default=[])
    ap.add_argument("--upstream-dir", default="")
    ap.add_argument("--firmware", default="")
    ap.add_argument("--qemu-bin", default="")
    ap.add_argument("--kernel", default="")
    ap.add_argument("--strict-preflight", action="store_true")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args(argv)

    rm = ResourceManager(root=ROOT)
    reg = TargetRegistry(root=ROOT, extra_dirs=args.target_dir, resource_manager=rm)
    manifests = [reg.get(args.model)] if args.model else reg.list_targets()
    ov = _collect_overrides(args)
    ov_by_target = {manifests[0].id: ov} if (ov and len(manifests) == 1) else {}
    summary = rm.export_summary(manifests, overrides_by_target=ov_by_target)
    if args.json:
        print(json.dumps(summary, indent=2, ensure_ascii=False))
    else:
        manage_resources._print_summary_text(summary)
    if args.strict_preflight and not summary["ok"]:
        return 2
    return 0


def resolve_initial_boot(
    args: argparse.Namespace,
    profiles: list[ProfileConfig],
    default_id: str,
) -> BootOptions:
    cli_plugins = normalize_plugin_list(args.plugin)
    if cli_plugins or args.sd_overlay or args.fs_overlay or args.plugin_log:
        profile_id = "custom" if cli_plugins else "stock"
        return BootOptions(
            profile_id=profile_id,
            plugins=cli_plugins,
            lang=args.lang,
            sd_overlay=args.sd_overlay,
            fs_overlay=args.fs_overlay,
            plugin_log=args.plugin_log,
            guest_env={},
            strict_warmboot=args.strict_warmboot,
            force_reset_nand=args.factory_reset,
        )
    target_id = args.profile or default_id
    chosen = next((p for p in profiles if p.id == target_id), profiles[0])
    return BootOptions(
        profile_id=chosen.id,
        plugins=list(chosen.plugins),
        lang=args.lang,
        sd_overlay=chosen.sd_overlay,
        fs_overlay=chosen.fs_overlay,
        plugin_log=chosen.plugin_log,
        guest_env=dict(chosen.env),
        strict_warmboot=args.strict_warmboot,
        force_reset_nand=args.factory_reset,
    )


def main(argv: list[str] | None = None) -> int:
    raw_argv = list(sys.argv[1:] if argv is None else argv)
    if raw_argv:
        head = raw_argv[0]
        if head == "models":
            return _cmd_models(raw_argv[1:])
        if head == "doctor":
            return _cmd_doctor(raw_argv[1:])
        if head == "resources":
            return manage_resources.run_cli(raw_argv[1:], root=ROOT)
        if head == "web":
            raw_argv = raw_argv[1:]

    args = build_arg_parser().parse_args(raw_argv)
    profiles, default_id = load_external_config(args.config or None)
    opts = resolve_initial_boot(args, profiles, default_id)

    err = validate_mount(opts.plugins, opts.sd_overlay, opts.fs_overlay)
    if err:
        raise SystemExit(err)

    rm = ResourceManager(root=ROOT)
    reg = TargetRegistry(root=ROOT, extra_dirs=args.target_dir, resource_manager=rm)
    overrides = _collect_overrides(args)

    if args.host not in ("127.0.0.1", "localhost", "::1"):
        print(
            f"[WARNING] Binding unauthenticated device shell & host-path API to non-loopback address {args.host}!",
            file=sys.stderr,
            flush=True,
        )

    facade = SimFacade(
        profiles=profiles,
        initial_opts=opts,
        scene=args.scene,
        model=args.model,
        registry=reg,
        resource_manager=rm,
        resource_overrides=overrides,
        strict_preflight=args.strict_preflight,
        cmos_image=args.cmos_image,
    )
    if args.strict_preflight and not facade.preflight_ok:
        print(f"[ERROR] Preflight failed for model={facade.model_id}:", file=sys.stderr)
        for item in facade.preflight_result.missing:
            print(f"  - {item}", file=sys.stderr)
        return 2

    try:
        srv = FastHTTPServer((args.host, args.port), make_handler(facade))
    except OSError as exc:
        print(
            f"[ERROR] Failed to bind http://{args.host}:{args.port}: {exc} "
            f"(pass --port <N> or stop the process using this port)",
            file=sys.stderr,
        )
        return 1

    facade.start()
    if not facade.preflight_ok:
        print(f"[WARN] External resources missing for model={facade.model_id}:", file=sys.stderr)
        for item in facade.preflight_result.missing:
            print(f"  - {item}", file=sys.stderr)
        print(f"  -> Run: python3 sim.py doctor --model {facade.model_id}", file=sys.stderr, flush=True)

    def _on_sigterm(_signum: int, _frame: Any) -> None:
        threading.Thread(target=srv.shutdown, daemon=True).start()

    signal.signal(signal.SIGTERM, _on_sigterm)
    label = ", ".join(opts.plugins) if opts.plugins else "stock"
    pf_note = "ready" if facade.preflight_ok else f"preflight_missing={len(facade.preflight_result.missing)}"
    print(
        f"Sony-Sim ({facade.model_id}) listening on http://{args.host}:{args.port} "
        f"(profile={opts.profile_id}, plugins=[{label}], lang={opts.lang}, {pf_note})",
        flush=True,
    )
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        facade.shutdown()
        srv.server_close()
    return 0
