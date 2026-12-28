#!/usr/bin/env python3
"""Unit tests for bin/sim-cam.py against a local mock HTTP server."""
from __future__ import annotations

import base64
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
SIM_CAM = ROOT / "bin/sim-cam.py"


class _MockState:
    def __init__(self) -> None:
        self.files: dict[str, bytes] = {"/setting/mode/dmode": b"3p\n"}
        self.powered = True
        self.ready = True
        self.wait_polls = 0
        self.last_sh: list[dict] = []
        self.reboot_count = 0
        self.force_http_error: tuple[int, str] | None = None
        self.state_extra: dict = {}
        self.targets: list[dict] = [
            {"id": "zve10", "name": "Sony ZV-E10", "model_code": "ILCE-ZV-E10"},
            {"id": "a7m4", "name": "Sony A7 IV", "model_code": "ILCE-7M4"},
        ]
        self.last_doctor_query: str = ""


def _make_handler(state: _MockState):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def _send_json(self, code: int, obj: dict) -> None:
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def do_GET(self) -> None:
            if state.force_http_error:
                c, msg = state.force_http_error
                self._send_json(c, {"ok": False, "error": msg})
                return
            if self.path == "/api/state":
                state.wait_polls += 1
                payload = {"powered": state.powered, "ready": state.ready, **state.state_extra}
                self._send_json(HTTPStatus.OK, payload)
                return
            if self.path == "/api/targets":
                self._send_json(HTTPStatus.OK, {"ok": True, "active": state.state_extra.get("model", "zve10"), "targets": state.targets})
                return
            if self.path.startswith("/api/doctor"):
                state.last_doctor_query = self.path
                self._send_json(HTTPStatus.OK, {"ok": True, "summary": {"total": len(state.targets), "ready": 1, "missing_external": 1}, "query": self.path})
                return
            self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": "not found"})

        def do_POST(self) -> None:
            if state.force_http_error:
                c, msg = state.force_http_error
                self._send_json(c, {"ok": False, "error": msg})
                return
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8") or "{}")
            if self.path == "/api/device/sh":
                state.last_sh.append(body)
                cmd = body.get("cmd", "")
                if cmd.startswith("cat "):
                    target = cmd.split(" ", 1)[1].strip("'\"")
                    if target in state.files:
                        self._send_json(200, {"returncode": 0, "stdout": state.files[target].decode("utf-8", errors="replace"), "stderr": ""})
                    else:
                        self._send_json(200, {"returncode": 1, "stdout": "", "stderr": "No such file"})
                    return
                self._send_json(200, {"returncode": 0, "stdout": f"OUT:{cmd}\n", "stderr": ""})
                return
            if self.path == "/api/device/put":
                remote = body["remote"]
                state.files[remote] = base64.b64decode(body["data_b64"])
                self._send_json(200, {"ok": True, "remote": remote, "mode": body.get("mode")})
                return
            if self.path == "/api/device/get":
                remote = body["remote"]
                if remote not in state.files:
                    self._send_json(404, {"ok": False, "error": f"missing: {remote}"})
                    return
                self._send_json(200, {"ok": True, "data_b64": base64.b64encode(state.files[remote]).decode("ascii")})
                return
            if self.path == "/api/device/reboot":
                state.reboot_count += 1
                self._send_json(200, {"ok": True})
                return
            self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": "not found"})

    return Handler


class SimCamTests(unittest.TestCase):
    def setUp(self) -> None:
        self.state = _MockState()
        self.srv = ThreadingHTTPServer(("127.0.0.1", 0), _make_handler(self.state))
        self.port = self.srv.server_address[1]
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.thread.start()
        self.env = {**os.environ, "ZVE10_SIM_URL": f"http://127.0.0.1:{self.port}"}

    def tearDown(self) -> None:
        self.srv.shutdown()
        self.srv.server_close()

    def _run(self, *args: str, stdin_text: str | None = None) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [sys.executable, str(SIM_CAM), *args],
            env=self.env,
            input=stdin_text,
            text=True,
            capture_output=True,
            timeout=10,
        )

    def test_sh_ls_ps_dmesg_cat_rm(self) -> None:
        r = self._run("sh", "-t", "5", "echo hello")
        self.assertEqual(r.returncode, 0)
        self.assertEqual(r.stdout, "OUT:echo hello\n")
        self.assertEqual(self.state.last_sh[-1]["timeout"], 5.0)

        self.assertEqual(self._run("ls", "-la", "/setting").returncode, 0)
        self.assertIn("ls -la /setting", self.state.last_sh[-1]["cmd"])

        self.assertEqual(self._run("ps").returncode, 0)
        self.assertEqual(self.state.last_sh[-1]["cmd"], "ps")

        self.assertEqual(self._run("dmesg").returncode, 0)
        self.assertEqual(self.state.last_sh[-1]["cmd"], "dmesg | tail -n 80")

        r_cat = self._run("cat", "/setting/mode/dmode")
        self.assertEqual(r_cat.returncode, 0)
        self.assertEqual(r_cat.stdout, "3p\n")

        self.assertEqual(self._run("rm", "/tmp/a", "/tmp/b").returncode, 0)
        self.assertEqual(self.state.last_sh[-1]["cmd"], "rm -f /tmp/a /tmp/b")

    def test_put_and_get(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "hello.txt"
            src.write_bytes(b"zve10-payload")
            self.assertEqual(self._run("put", str(src), "/log/hello.txt").returncode, 0)
            self.assertEqual(self.state.files["/log/hello.txt"], b"zve10-payload")

            dst = Path(tmp) / "downloaded.txt"
            self.assertEqual(self._run("get", "/log/hello.txt", str(dst)).returncode, 0)
            self.assertEqual(dst.read_bytes(), b"zve10-payload")

    def test_get_root_rejected_without_traceback(self) -> None:
        r = self._run("get", "/")
        self.assertEqual(r.returncode, 2)
        self.assertNotIn("Traceback", r.stderr)
        self.assertIn("invalid remote path", r.stderr)

    def test_info_wait_reboot_and_http_error_no_traceback(self) -> None:
        r_info = self._run("info")
        self.assertEqual(r_info.returncode, 0)
        info = json.loads(r_info.stdout)
        self.assertEqual(info["model"], "ILCE-ZV-E10")
        self.assertTrue(info["ready"])

        self.assertEqual(self._run("wait", "2").returncode, 0)
        self.assertEqual(self._run("reboot").returncode, 0)
        self.assertEqual(self.state.reboot_count, 1)

        self.state.force_http_error = (503, "device offline")
        r_err = self._run("info")
        self.assertEqual(r_err.returncode, 1)
        self.assertNotIn("Traceback", r_err.stderr)
        self.assertIn("HTTP 503", r_err.stderr)

    def test_rpc_valid_and_malformed_inputs(self) -> None:
        rpc_in = "\n".join([
            "not-json{",
            "[]",
            "null",
            "123",
            json.dumps({"args": []}),
            json.dumps({"args": "sh"}),
            json.dumps({"args": ["sh", "uname"], "sh_timeout": 7}),
            json.dumps({"args": ["info"]}),
            json.dumps({"op": "close"}),
        ]) + "\n"
        r = self._run("rpc", stdin_text=rpc_in)
        self.assertEqual(r.returncode, 0)
        lines = [json.loads(line) for line in r.stdout.strip().splitlines()]
        self.assertEqual(lines[0], {"ready": True, "version": 1})
        self.assertEqual(lines[1]["returncode"], 2)  # invalid json
        self.assertEqual(lines[2]["returncode"], 2)  # []
        self.assertEqual(lines[3]["returncode"], 2)  # null
        self.assertEqual(lines[4]["returncode"], 2)  # 123
        self.assertEqual(lines[5]["returncode"], 2)  # args: []
        self.assertEqual(lines[6]["returncode"], 2)  # args: "sh"
        self.assertEqual(lines[7]["returncode"], 0)
        self.assertEqual(lines[7]["stdout"], "OUT:uname\n")
        self.assertEqual(self.state.last_sh[-1]["timeout"], 7.0)
        self.assertEqual(lines[8]["returncode"], 0)
        self.assertEqual(json.loads(lines[8]["stdout"])["model"], "ILCE-ZV-E10")
        self.assertEqual(lines[9]["returncode"], 0)

    def test_get_timeout_exceeds_server_rpc_timeout(self) -> None:
        spec = importlib.util.spec_from_file_location("sim_cam_mod", SIM_CAM)
        mod = importlib.util.module_from_spec(spec)
        assert spec and spec.loader
        spec.loader.exec_module(mod)
        self.assertGreater(mod.SimHttpClient.GET_HTTP_TIMEOUT, 60.0)
        self.assertEqual(mod.SimHttpClient.GET_HTTP_TIMEOUT, 70.0)

    def test_windows_upload_mode_inference(self) -> None:
        spec = importlib.util.spec_from_file_location("sim_cam_mod_win", SIM_CAM)
        mod = importlib.util.module_from_spec(spec)
        assert spec and spec.loader
        spec.loader.exec_module(mod)
        orig_name = mod.os.name
        try:
            mod.os.name = "nt"
            self.assertEqual(mod._infer_upload_mode(Path("libfoo.so"), b"\x7fELF\x01\x01"), "0755")
            self.assertEqual(mod._infer_upload_mode(Path("run.sh"), b"#!/bin/sh\necho hi\n"), "0755")
            self.assertEqual(mod._infer_upload_mode(Path("notes.txt"), b"hello"), "0644")
        finally:
            mod.os.name = orig_name

    def test_sim_url_precedence_and_ambient_proxy_ignored(self) -> None:
        other_srv = ThreadingHTTPServer(("127.0.0.1", 0), _make_handler(self.state))
        other_port = other_srv.server_address[1]
        other_th = threading.Thread(target=other_srv.serve_forever, daemon=True)
        other_th.start()
        try:
            self.state.state_extra = {"model": "a7c", "model_code": "ILCE-7C", "firmware": "2.03"}
            env = {
                **os.environ,
                "ZVE10_SIM_URL": "http://127.0.0.1:9",
                "SIM_URL": f"http://127.0.0.1:{other_port}",
                "HTTP_PROXY": "http://127.0.0.1:9",
                "ALL_PROXY": "socks5://127.0.0.1:9",
            }
            r = subprocess.run(
                [sys.executable, str(SIM_CAM), "info"],
                env=env,
                text=True,
                capture_output=True,
                timeout=10,
            )
            self.assertEqual(r.returncode, 0, r.stderr)
            info = json.loads(r.stdout)
            self.assertEqual(info["model"], "ILCE-7C")
            self.assertEqual(info["target_id"], "a7c")
        finally:
            other_srv.shutdown()
            other_srv.server_close()

    def test_multi_model_info_models_and_doctor(self) -> None:
        self.state.state_extra = {
            "model": "a7m4",
            "model_code": "ILCE-7M4",
            "firmware": "6.02",
            "generation": "gen2_bionz_xr",
            "soc": "CXD90057",
            "arch": "aarch64",
        }
        r_info = self._run("info")
        self.assertEqual(r_info.returncode, 0, r_info.stderr)
        info = json.loads(r_info.stdout)
        self.assertEqual(info["model"], "ILCE-7M4")
        self.assertEqual(info["target_id"], "a7m4")
        self.assertEqual(info["firmware"], "6.02")
        self.assertEqual(info["generation"], "gen2_bionz_xr")

        r_models = self._run("models")
        self.assertEqual(r_models.returncode, 0, r_models.stderr)
        models = json.loads(r_models.stdout)
        self.assertTrue(models["ok"])
        self.assertEqual(models["active"], "a7m4")
        self.assertEqual([t["id"] for t in models["targets"]], ["zve10", "a7m4"])

        r_doc = self._run("doctor", "--model", "a7m4")
        self.assertEqual(r_doc.returncode, 0, r_doc.stderr)
        doc = json.loads(r_doc.stdout)
        self.assertTrue(doc["ok"])
        self.assertEqual(self.state.last_doctor_query, "/api/doctor?model=a7m4")


if __name__ == "__main__":
    unittest.main()
