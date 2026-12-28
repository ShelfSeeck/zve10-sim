#!/usr/bin/env python3
"""Simulated Sony camera camtool/cam.py interface talking to the simulator HTTP device API."""
from __future__ import annotations

import base64
import contextlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import shlex
import sys
import time
from typing import Callable
import urllib.error
import urllib.parse
import urllib.request


def sim_url() -> str:
    return (os.environ.get("SIM_URL") or os.environ.get("ZVE10_SIM_URL") or "http://127.0.0.1:8750").rstrip("/")


def _is_loopback_url(url: str) -> bool:
    host = (urllib.parse.urlparse(url).hostname or "").lower()
    return host in ("127.0.0.1", "localhost", "::1")


class SimHttpClient:
    """Zero-dependency HTTP adapter for the Sony simulator device API."""

    def __init__(self, base_url: str | None = None) -> None:
        self.base_url = (base_url or sim_url()).rstrip("/")
        if _is_loopback_url(self.base_url):
            self._opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        else:
            self._opener = urllib.request.build_opener()

    def _request(
        self,
        method: str,
        path: str,
        payload: dict | None = None,
        timeout: float = 30.0,
    ) -> dict:
        url = f"{self.base_url}{path}"
        data = json.dumps(payload).encode("utf-8") if payload is not None else None
        headers = {"Content-Type": "application/json"} if payload is not None else {}
        req = urllib.request.Request(url, data=data, headers=headers, method=method)
        try:
            with self._opener.open(req, timeout=timeout) as resp:
                raw = resp.read().decode("utf-8")
        except urllib.error.HTTPError as exc:
            body = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"HTTP {exc.code}: {body}") from exc
        except urllib.error.URLError as exc:
            raise RuntimeError(f"Connection error: {exc.reason}") from exc
        parsed = json.loads(raw)
        if not isinstance(parsed, dict):
            raise RuntimeError(f"Unexpected non-object JSON response from {path}")
        return parsed

    def get_state(self, timeout: float = 10.0) -> dict:
        return self._request("GET", "/api/state", timeout=timeout)

    def get_targets(self, timeout: float = 10.0) -> dict:
        return self._request("GET", "/api/targets", timeout=timeout)

    def get_doctor(self, model: str | None = None, timeout: float = 10.0) -> dict:
        path = f"/api/doctor?model={urllib.parse.quote(model)}" if model else "/api/doctor"
        return self._request("GET", path, timeout=timeout)

    def sh(self, cmd: str, timeout: float = 15.0) -> dict:
        return self._request("POST", "/api/device/sh", {"cmd": cmd, "timeout": timeout}, timeout=timeout + 10.0)

    def put(self, remote: str, data: bytes, mode: str = "0644") -> dict:
        return self._request(
            "POST",
            "/api/device/put",
            {"remote": remote, "data_b64": base64.b64encode(data).decode("ascii"), "mode": mode},
            timeout=120.0,
        )

    GET_HTTP_TIMEOUT = 70.0

    def get(self, remote: str) -> bytes:
        res = self._request("POST", "/api/device/get", {"remote": remote}, timeout=self.GET_HTTP_TIMEOUT)
        if not res.get("ok"):
            raise RuntimeError(str(res.get("error", "get failed")))
        b64 = res.get("data_b64")
        if not isinstance(b64, str):
            raise RuntimeError("Missing data_b64 in /api/device/get response")
        return base64.b64decode(b64, validate=True)

    def reboot(self) -> dict:
        return self._request("POST", "/api/device/reboot", {}, timeout=15.0)

    def get_camera(self, timeout: float = 10.0) -> dict:
        return self._request("GET", "/api/camera", timeout=timeout)

    def set_camera(self, patch: dict, timeout: float = 10.0) -> dict:
        return self._request("POST", "/api/camera", patch, timeout=timeout)

    def capture_still(self, timeout: float = 30.0) -> dict:
        return self._request("POST", "/api/camera/capture", {}, timeout=timeout)

    def trigger_flash(self, action: str = "test", timeout: float = 10.0) -> dict:
        return self._request("POST", "/api/camera/flash", {"action": action}, timeout=timeout)


def _run_sh(client: SimHttpClient, cmd: str, timeout: float = 15.0) -> int:
    res = client.sh(cmd, timeout=timeout)
    if res.get("stdout"):
        sys.stdout.write(res["stdout"])
        sys.stdout.flush()
    if res.get("stderr"):
        sys.stderr.write(res["stderr"])
        sys.stderr.flush()
    return int(res.get("returncode", 1))


def _cmd_sh(client: SimHttpClient, args: list[str]) -> int:
    timeout = 15.0
    rest = list(args)
    if len(rest) >= 2 and rest[0] in ("-t", "--timeout"):
        try:
            timeout = float(rest[1])
        except ValueError:
            print(f"invalid timeout: {rest[1]}", file=sys.stderr)
            return 2
        rest = rest[2:]
    cmd = " ".join(rest) if len(rest) > 1 else (rest[0] if rest else "")
    if not cmd:
        print("usage: sim-cam.py sh [-t TIMEOUT] <cmd>", file=sys.stderr)
        return 2
    return _run_sh(client, cmd, timeout=timeout)


def _infer_upload_mode(local_p: Path, data: bytes) -> str:
    if os.name == "nt":
        if data.startswith(b"\x7fELF") or data.startswith(b"#!"):
            return "0755"
        return "0644"
    return "0755" if os.access(local_p, os.X_OK) else "0644"


def _cmd_put(client: SimHttpClient, args: list[str]) -> int:
    if len(args) < 2:
        print("usage: sim-cam.py put <local> <remote>", file=sys.stderr)
        return 2
    local_p = Path(args[0])
    remote_p = args[1]
    data = local_p.read_bytes()
    mode = _infer_upload_mode(local_p, data)
    res = client.put(remote_p, data, mode=mode)
    if not res.get("ok"):
        print(res.get("error", "put failed"), file=sys.stderr)
        return 1
    return 0


def _cmd_get(client: SimHttpClient, args: list[str]) -> int:
    if len(args) < 1:
        print("usage: sim-cam.py get <remote> [local]", file=sys.stderr)
        return 2
    remote_p = args[0]
    if len(args) >= 2:
        local_p = Path(args[1])
    else:
        name = PurePosixPath(remote_p).name
        if not name or name in (".", ".."):
            print(f"invalid remote path without local target: {remote_p}", file=sys.stderr)
            return 2
        local_p = Path(name)
    data = client.get(remote_p)
    local_p.write_bytes(data)
    return 0


def _cmd_cat(client: SimHttpClient, args: list[str]) -> int:
    if not args:
        print("usage: sim-cam.py cat <remote>", file=sys.stderr)
        return 2
    return _run_sh(client, f"cat {shlex.quote(args[0])}")


def _cmd_ls(client: SimHttpClient, args: list[str]) -> int:
    qargs = " ".join(shlex.quote(a) for a in args)
    return _run_sh(client, f"ls {qargs}".strip())


def _cmd_rm(client: SimHttpClient, args: list[str]) -> int:
    if not args:
        print("usage: sim-cam.py rm <remote>...", file=sys.stderr)
        return 2
    qargs = " ".join(shlex.quote(a) for a in args)
    return _run_sh(client, f"rm -f {qargs}")


def _cmd_ps(client: SimHttpClient, _args: list[str]) -> int:
    return _run_sh(client, "ps")


def _cmd_dmesg(client: SimHttpClient, _args: list[str]) -> int:
    return _run_sh(client, "dmesg | tail -n 80")


def _cmd_info(client: SimHttpClient, _args: list[str]) -> int:
    st = client.get_state()
    model = st.get("model_code") or st.get("model") or "ILCE-ZV-E10"
    firmware = st.get("firmware") or "2.03"
    payload = {
        "model": model,
        "target_id": st.get("model") or "zve10",
        "firmware": firmware,
        "simulator": True,
        "powered": st.get("powered"),
        "ready": st.get("ready"),
        "nand_persistent": True,
    }
    for opt_key in ("generation", "soc", "arch", "target_name"):
        if st.get(opt_key):
            payload[opt_key] = st[opt_key]
    print(json.dumps(payload, ensure_ascii=False))
    return 0


def _cmd_models(client: SimHttpClient, _args: list[str]) -> int:
    res = client.get_targets()
    print(json.dumps(res, ensure_ascii=False))
    return 0


def _cmd_doctor(client: SimHttpClient, args: list[str]) -> int:
    model: str | None = None
    strict = False
    it = iter(args)
    for tok in it:
        if tok == "--model":
            model = next(it, None)
        elif tok == "--strict":
            strict = True
        elif not tok.startswith("-") and model is None:
            model = tok
    res = client.get_doctor(model=model)
    print(json.dumps(res, ensure_ascii=False))
    if strict and not res.get("ok", True):
        return 1
    return 0


def _cmd_wait(client: SimHttpClient, args: list[str]) -> int:
    try:
        timeout = float(args[0]) if args else 120.0
    except ValueError:
        print(f"invalid timeout: {args[0]}", file=sys.stderr)
        return 2
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            st = client.get_state(timeout=2.0)
            if st.get("powered") and st.get("ready"):
                return 0
        except Exception:
            pass
        time.sleep(0.5)
    print("Timed out waiting for camera simulator ready", file=sys.stderr)
    return 1


def _cmd_reboot(client: SimHttpClient, _args: list[str]) -> int:
    res = client.reboot()
    if not res.get("ok"):
        print(res.get("error", "reboot failed"), file=sys.stderr)
        return 1
    return 0


def _parse_kv_value(raw: str):
    low = raw.lower()
    if low == "true":
        return True
    if low == "false":
        return False
    try:
        return int(raw)
    except ValueError:
        pass
    try:
        return float(raw)
    except ValueError:
        pass
    return raw


def _cmd_camera(client: SimHttpClient, args: list[str]) -> int:
    if not args:
        res = client.get_camera()
        print(json.dumps(res, ensure_ascii=False))
        return 0 if res.get("ok", True) else 1
    patch: dict[str, object] = {}
    for tok in args:
        if "=" not in tok:
            print("usage: sim-cam.py camera [key=value ...]", file=sys.stderr)
            return 2
        key, val = tok.split("=", 1)
        if not key:
            print("usage: sim-cam.py camera [key=value ...]", file=sys.stderr)
            return 2
        patch[key] = _parse_kv_value(val)
    res = client.set_camera(patch)
    print(json.dumps(res, ensure_ascii=False))
    return 0 if res.get("ok", True) else 1


def _cmd_capture(client: SimHttpClient, _args: list[str]) -> int:
    res = client.capture_still()
    print(json.dumps(res, ensure_ascii=False))
    return 0 if res.get("ok", True) else 1


def _cmd_flash(client: SimHttpClient, args: list[str]) -> int:
    action = args[0] if args else "test"
    res = client.trigger_flash(action=action)
    print(json.dumps(res, ensure_ascii=False))
    return 0 if res.get("ok", True) else 1


COMMANDS: dict[str, Callable[[SimHttpClient, list[str]], int]] = {
    "sh": _cmd_sh,
    "put": _cmd_put,
    "get": _cmd_get,
    "cat": _cmd_cat,
    "ls": _cmd_ls,
    "rm": _cmd_rm,
    "ps": _cmd_ps,
    "dmesg": _cmd_dmesg,
    "info": _cmd_info,
    "models": _cmd_models,
    "doctor": _cmd_doctor,
    "wait": _cmd_wait,
    "reboot": _cmd_reboot,
    "camera": _cmd_camera,
    "capture": _cmd_capture,
    "flash": _cmd_flash,
}


def dispatch(client: SimHttpClient, subcmd: str, args: list[str]) -> int:
    handler = COMMANDS.get(subcmd)
    if handler is None:
        print(f"Unsupported sim-cam subcommand: {subcmd}", file=sys.stderr)
        return 2
    return handler(client, args)


def _write_rpc(out: io.TextIOBase, payload: dict) -> None:
    out.write(json.dumps(payload, ensure_ascii=False) + "\n")
    out.flush()


def cmd_rpc(client: SimHttpClient) -> int:
    real_out = sys.stdout
    _write_rpc(real_out, {"ready": True, "version": 1})
    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue
        try:
            req = json.loads(line)
        except Exception as exc:
            _write_rpc(real_out, {"returncode": 2, "stdout": "", "stderr": f"invalid rpc json: {exc}"})
            continue

        if not isinstance(req, dict):
            _write_rpc(real_out, {"returncode": 2, "stdout": "", "stderr": "invalid rpc request: expected JSON object"})
            continue

        if req.get("op") == "close":
            _write_rpc(real_out, {"returncode": 0, "stdout": "", "stderr": ""})
            break

        raw_args = req.get("args")
        if not isinstance(raw_args, list) or not raw_args:
            _write_rpc(real_out, {"returncode": 2, "stdout": "", "stderr": "invalid rpc args: expected non-empty list"})
            continue

        subcmd = str(raw_args[0])
        subargs = [str(x) for x in raw_args[1:]]
        if subcmd == "sh" and req.get("sh_timeout") and "-t" not in subargs and "--timeout" not in subargs:
            subargs = ["-t", str(req["sh_timeout"])] + subargs

        buf_out = io.StringIO()
        buf_err = io.StringIO()
        rc = 0
        try:
            with contextlib.redirect_stdout(buf_out), contextlib.redirect_stderr(buf_err):
                rc = dispatch(client, subcmd, subargs)
        except SystemExit as exc:
            rc = int(exc.code) if isinstance(exc.code, int) else (0 if exc.code is None else 1)
        except Exception as exc:
            buf_err.write(f"{type(exc).__name__}: {exc}\n")
            rc = 1

        _write_rpc(real_out, {
            "returncode": rc,
            "stdout": buf_out.getvalue(),
            "stderr": buf_err.getvalue(),
        })
    return 0


def main() -> int:
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        reconf = getattr(stream, "reconfigure", None)
        if callable(reconf):
            try:
                reconf(encoding="utf-8", errors="replace")
            except Exception:
                pass
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help", "help"):
        print("usage: sim-cam.py <sh|put|get|cat|ls|rm|ps|dmesg|info|models|doctor|wait|reboot|camera|capture|flash|rpc> [args...]")
        return 0
    client = SimHttpClient()
    subcmd = sys.argv[1]
    if subcmd == "rpc":
        return cmd_rpc(client)
    try:
        return dispatch(client, subcmd, sys.argv[2:])
    except (RuntimeError, OSError, ValueError) as exc:
        print(f"sim-cam.py error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
