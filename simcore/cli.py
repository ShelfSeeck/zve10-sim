"""CLI argument parsing and server entrypoint for ZV-E10 simulator."""
from __future__ import annotations

import argparse
import signal
import sys
import threading
from typing import Any

from .config import (
    BootOptions,
    ProfileConfig,
    load_external_config,
    normalize_plugin_list,
    validate_mount,
)
from .facade import SimFacade
from .http_api import FastHTTPServer, make_handler


def build_arg_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="Sony ZV-E10 Virtual Camera Simulator")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8750)
    ap.add_argument("--config", default="", help="Optional external profiles.json manifest")
    ap.add_argument("--profile", default="", help="Profile ID from --config (default: stock)")
    ap.add_argument("--plugin", action="append", default=[], help="External ARMv7 .so plugin path (repeatable)")
    ap.add_argument("--sd-overlay", default="", help="External directory merged onto virtual SD card")
    ap.add_argument("--fs-overlay", default="", help="External directory merged onto guest rootfs")
    ap.add_argument("--plugin-log", default="", help="Optional guest log path readable via /api/logs")
    ap.add_argument("--lang", default="cn", choices=("cn", "jp"))
    ap.add_argument("--scene", default="scenic", choices=("scenic", "studio", "highkey", "raw_black"))
    ap.add_argument("--strict-warmboot", action="store_true", help="Respect warm.mode=2 in /setting/kemco.txt")
    ap.add_argument("--factory-reset", action="store_true", help="Reset persistent NAND to clean stock before boot")
    return ap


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
    args = build_arg_parser().parse_args(argv)
    profiles, default_id = load_external_config(args.config or None)
    opts = resolve_initial_boot(args, profiles, default_id)

    err = validate_mount(opts.plugins, opts.sd_overlay, opts.fs_overlay)
    if err:
        raise SystemExit(err)

    if args.host not in ("127.0.0.1", "localhost", "::1"):
        print(
            f"[WARNING] Binding unauthenticated device shell & host-path API to non-loopback address {args.host}!",
            file=sys.stderr,
            flush=True,
        )

    facade = SimFacade(profiles=profiles, initial_opts=opts, scene=args.scene)
    facade.start()
    srv = FastHTTPServer((args.host, args.port), make_handler(facade))

    def _on_sigterm(_signum: int, _frame: Any) -> None:
        threading.Thread(target=srv.shutdown, daemon=True).start()

    signal.signal(signal.SIGTERM, _on_sigterm)
    label = ", ".join(opts.plugins) if opts.plugins else "stock"
    print(
        f"ZVE10-Sim listening on http://{args.host}:{args.port} "
        f"(profile={opts.profile_id}, plugins=[{label}], lang={opts.lang})",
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
