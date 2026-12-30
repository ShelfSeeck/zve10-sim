"""Table-driven HTTP/MJPEG router over SimFacade."""
from __future__ import annotations

import base64
import binascii
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import socket
import time
from typing import Any, Callable
from urllib.parse import parse_qs, unquote, urlparse

from .config import ASSET_MIME, MAX_JSON_BYTES, PayloadTooLargeError, ROOT, validate_lang
from .facade import SimFacade


class FastHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def process_request(self, request: socket.socket, client_address: Any) -> None:
        try:
            request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except OSError:
            pass
        super().process_request(request, client_address)


def make_handler(facade: SimFacade) -> type[BaseHTTPRequestHandler]:
    web_dir = (ROOT / "web").resolve()
    assets_dir = (web_dir / "assets").resolve()
    js_dir = (web_dir / "js").resolve()

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        timeout = 30.0

        def log_message(self, format: str, *args: Any) -> None:
            del format, args
            return

        def _send_bytes(
            self,
            code: int,
            ctype: str,
            body: bytes,
            extra_headers: dict[str, str] | None = None,
            close: bool | None = None,
        ) -> None:
            headers = getattr(self, "headers", None)
            req_conn = (headers.get("Connection", "") if headers is not None else "").lower()
            conn_tokens = {t.strip() for t in req_conn.split(",") if t.strip()}
            req_ver = getattr(self, "request_version", "HTTP/1.0")
            should_close = (
                close
                if close is not None
                else (code >= 400 or "close" in conn_tokens or req_ver < "HTTP/1.1")
            )
            self.close_connection = bool(should_close)
            try:
                self.send_response(code)
                if code != HTTPStatus.NO_CONTENT:
                    self.send_header("Content-Type", ctype)
                if extra_headers:
                    for k, v in extra_headers.items():
                        self.send_header(k, v)
                if code != HTTPStatus.NO_CONTENT:
                    self.send_header("Content-Length", str(len(body)))
                self.send_header("Connection", "close" if should_close else "keep-alive")
                self.end_headers()
                if code != HTTPStatus.NO_CONTENT:
                    self.wfile.write(body)
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, OSError):
                self.close_connection = True
                return

        def _send_json(self, code: int, obj: Any, close: bool | None = None) -> None:
            self._send_bytes(code, "application/json", json.dumps(obj).encode("utf-8"), close=close)

        def _read_json(self) -> dict[str, Any]:
            try:
                ln = int(self.headers.get("Content-Length", "0"))
            except ValueError as exc:
                raise ValueError("Invalid Content-Length header") from exc
            if ln <= 0:
                return {}
            if ln > MAX_JSON_BYTES:
                raise PayloadTooLargeError(f"Request body too large ({ln} > {MAX_JSON_BYTES})")
            raw = self.rfile.read(ln)
            try:
                data = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                raise ValueError(f"Malformed JSON body: {exc}") from exc
            if not isinstance(data, dict):
                raise ValueError("JSON body must be an object")
            return data

        def _handle_static_root(self, path: str) -> None:
            fname = "index.html" if path == "/" else path.lstrip("/")
            fp = (web_dir / fname).resolve()
            if fp.parent != web_dir or not fp.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            ctype = {
                "html": "text/html; charset=utf-8",
                "css": "text/css; charset=utf-8",
                "js": "application/javascript; charset=utf-8",
            }.get(fp.suffix.lstrip("."))
            if not ctype:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(200, ctype, fp.read_bytes(), {"Cache-Control": "no-cache"})

        def _handle_asset(self, rel: str) -> None:
            if not rel or "/" in rel or "\\" in rel or rel in (".", ".."):
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            fp = (assets_dir / rel).resolve()
            if fp.parent != assets_dir or not fp.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            ctype = ASSET_MIME.get(fp.suffix.lower())
            if not ctype:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(200, ctype, fp.read_bytes(), {"Cache-Control": "public, max-age=3600"})

        def _handle_target_asset(self, tail: str) -> None:
            parts = tail.split("/")
            if len(parts) != 2:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            model = unquote(parts[0])
            fname = unquote(parts[1])
            try:
                fp, ctype = facade.resolve_target_asset(model, fname)
            except (KeyError, FileNotFoundError, ValueError):
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(200, ctype, fp.read_bytes(), {"Cache-Control": "public, max-age=3600"})

        def _handle_js(self, rel: str) -> None:
            if not rel or "/" in rel or "\\" in rel or rel in (".", "..") or not rel.endswith(".js"):
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            fp = (js_dir / rel).resolve()
            if fp.parent != js_dir or not fp.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(
                200,
                "application/javascript; charset=utf-8",
                fp.read_bytes(),
                {"Cache-Control": "no-cache"},
            )

        def _get_state(self, query: str) -> None:
            del query
            self._send_json(200, facade.get_state())

        def _get_logs(self, query: str) -> None:
            del query
            self._send_json(200, facade.get_logs())

        def _get_targets(self, query: str) -> None:
            del query
            self._send_json(200, {"ok": True, "active": facade.model_id, "targets": facade.list_targets()})

        def _get_target_schema(self, query: str) -> None:
            qs = parse_qs(query)
            model = qs.get("model", [""])[0].strip() or None
            self._send_json(200, facade.get_target_schema(target_id=model))

        def _get_doctor(self, query: str) -> None:
            qs = parse_qs(query)
            model = qs.get("model", [""])[0].strip() or None
            self._send_json(200, facade.run_doctor(target_id=model))

        def _get_camera(self, query: str) -> None:
            del query
            self._send_json(200, facade.get_camera())

        def _get_sd_photos(self, query: str) -> None:
            del query
            self._send_json(200, facade.list_sd_photos())

        def _get_frame_jpg(self, query: str) -> None:
            del query
            jpg, seq = facade.get_frame_jpg()
            self._send_bytes(
                200,
                "image/jpeg",
                jpg,
                {"X-Frame-Seq": str(seq), "Cache-Control": "no-store"},
            )

        def _get_frame_png(self, query: str) -> None:
            qs = parse_qs(query)
            raw = qs.get("raw", ["0"])[0] == "1"
            png, seq = facade.get_frame_png(raw=raw)
            self._send_bytes(
                200,
                "image/png",
                png,
                {"X-Frame-Seq": str(seq), "Cache-Control": "no-store"},
            )

        def _get_stream(self, query: str) -> None:
            del query
            self.close_connection = True
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
            self.send_header("Pragma", "no-cache")
            self.send_header("Connection", "close")
            self.end_headers()

            def _emit(jpg_bytes: bytes, seq_num: int) -> None:
                part = (
                    f"Content-Type: image/jpeg\r\n"
                    f"Content-Length: {len(jpg_bytes)}\r\n"
                    f"X-Frame-Seq: {seq_num}\r\n\r\n"
                ).encode() + jpg_bytes + b"\r\n--frame\r\n"
                self.wfile.write(part)
                self.wfile.flush()

            try:
                self.wfile.write(b"--frame\r\n")
                self.wfile.flush()
                # Emit each new frame immediately, then send one duplicate commit part
                # after 50ms of stasis so Chromium's MultipartImageResourceParser
                # paints single-frame Menu/Fn updates without holding for the heartbeat.
                jpg, last_seq = facade.get_frame_jpg()
                _emit(jpg, last_seq)
                flush_pending = True
                last_send = time.monotonic()
                while not facade.is_stopping():
                    wait_tmo = 0.05 if flush_pending else 1.0
                    jpg, seq = facade.wait_stream_frame(last_seq, timeout=wait_tmo)
                    now = time.monotonic()
                    if seq != last_seq:
                        last_seq = seq
                        _emit(jpg, seq)
                        flush_pending = True
                        last_send = now
                    elif flush_pending:
                        _emit(jpg, seq)
                        flush_pending = False
                        last_send = now
                    elif (now - last_send) >= 2.5:
                        _emit(jpg, seq)
                        last_send = now
            except (BrokenPipeError, ConnectionResetError, OSError):
                return

        def _post_power(self, body: dict[str, Any]) -> None:
            action = str(body.get("action", "toggle")).lower()
            if action not in ("on", "off", "toggle"):
                raise ValueError(f"Invalid power action: {action!r}")
            turn_off = action == "off" or (action == "toggle" and facade.powered)
            if turn_off:
                facade.power_off()
                self._send_json(200, {"ok": True, "powered": False})
            else:
                self._send_json(200, facade.power_on())

        def _post_key(self, body: dict[str, Any]) -> None:
            code = str(body.get("code", "0x15010040"))
            action = str(body.get("action", "click"))
            hold_ms = int(body.get("hold_ms", 650))
            self._send_json(200, facade.send_key(code=code, action=action, hold_ms=hold_ms))

        def _post_dial(self, body: dict[str, Any]) -> None:
            target = str(body.get("target", "wheel"))
            delta = int(body.get("delta", 1))
            self._send_json(200, facade.send_dial(target=target, delta=delta))

        def _post_touch(self, body: dict[str, Any]) -> None:
            act = str(body.get("action", "tap"))
            x = int(body.get("x", 0))
            y = int(body.get("y", 0))
            x2 = int(body.get("x2", x))
            y2 = int(body.get("y2", y))
            steps = int(body.get("steps", 5))
            self._send_json(200, facade.send_touch(action=act, x=x, y=y, x2=x2, y2=y2, steps=steps))

        def _post_sim(self, body: dict[str, Any]) -> None:
            self._send_json(200, facade.update_sim(body))

        def _post_reload(self, body: dict[str, Any]) -> None:
            opts = facade.build_reload_options(body)
            self._send_json(200, facade.reload_async(opts))

        def _post_target_switch(self, body: dict[str, Any]) -> None:
            model = str(body.get("model") or body.get("target") or "").strip()
            if not model:
                raise ValueError("Missing required 'model'")
            raw_lang = body.get("lang")
            lang = validate_lang(str(raw_lang)) if raw_lang is not None else None
            auto_boot = bool(body.get("auto_boot", True))
            self._send_json(200, facade.switch_target(model, lang=lang, auto_boot=auto_boot))

        def _post_mode(self, body: dict[str, Any]) -> None:
            results: dict[str, Any] = {"ok": True}
            if "mode" in body or "mode_dial" in body:
                raw_mode = body["mode"] if "mode" in body else body["mode_dial"]
                res = facade.set_mode_dial(raw_mode)
                results.update(res)
            if "shoot_mode" in body or "still_movie_sq" in body:
                raw_sm = body["shoot_mode"] if "shoot_mode" in body else body["still_movie_sq"]
                res = facade.set_still_movie_sq(raw_sm)
                results.update(res)
            if len(results) == 1:
                raise ValueError("Expected 'mode', 'mode_dial', 'shoot_mode', or 'still_movie_sq'")
            self._send_json(200, results)

        def _post_sd(self, body: dict[str, Any]) -> None:
            action = str(body.get("action", "status"))
            image = str(body.get("image") or body.get("path") or "").strip() or None
            self._send_json(200, facade.sd_action(action=action, image_path=image))

        def _post_cmos(self, body: dict[str, Any]) -> None:
            if body.get("clear"):
                self._send_json(200, facade.set_cmos_image(clear=True))
                return
            if "data_b64" in body and body["data_b64"]:
                try:
                    raw = base64.b64decode(str(body["data_b64"]), validate=True)
                except (binascii.Error, ValueError) as exc:
                    raise ValueError(f"Invalid base64 CMOS payload: {exc}") from exc
                self._send_json(200, facade.set_cmos_image(data=raw))
                return
            path = str(body.get("path", "")).strip()
            if not path:
                self._send_json(200, facade.set_cmos_image(clear=True))
                return
            self._send_json(200, facade.set_cmos_image(path=path))

        def _post_device_sh(self, body: dict[str, Any]) -> None:
            cmd = str(body.get("cmd", ""))
            timeout_s = float(body.get("timeout", 15.0))
            if not math.isfinite(timeout_s) or timeout_s <= 0.0:
                raise ValueError("Invalid timeout value")
            res = facade.device_sh(cmd, timeout=timeout_s)
            self._send_json(200, res)

        def _post_device_put(self, body: dict[str, Any]) -> None:
            remote = str(body.get("remote", ""))
            mode = str(body.get("mode", "0644"))
            try:
                data = base64.b64decode(str(body.get("data_b64", "")), validate=True)
            except (binascii.Error, ValueError) as exc:
                raise ValueError(f"Invalid base64 payload: {exc}") from exc
            self._send_json(200, facade.device_put(remote, data, mode=mode))

        def _post_device_get(self, body: dict[str, Any]) -> None:
            remote = str(body.get("remote", ""))
            data = facade.device_get(remote)
            self._send_json(200, {"ok": True, "data_b64": base64.b64encode(data).decode("ascii")})

        def _post_device_reboot(self, body: dict[str, Any]) -> None:
            del body
            self._send_json(200, facade.reboot_async())

        def _post_device_factory_reset(self, body: dict[str, Any]) -> None:
            raw_lang = body.get("lang")
            lang = validate_lang(str(raw_lang)) if raw_lang is not None else None
            self._send_json(200, facade.factory_reset_async(lang=lang))

        def _post_screenshot(self, body: dict[str, Any]) -> None:
            del body
            self._send_json(200, facade.take_screenshot())

        def _post_camera(self, body: dict[str, Any]) -> None:
            self._send_json(200, facade.update_camera(body))

        def _post_camera_capture(self, body: dict[str, Any]) -> None:
            force_flash = body.get("force_flash")
            if force_flash is not None:
                force_flash = bool(force_flash)
            self._send_json(200, facade.capture_still(force_flash=force_flash))

        def _post_camera_flash(self, body: dict[str, Any]) -> None:
            action = str(body.get("action", "test"))
            self._send_json(200, facade.trigger_flash(action=action))

        def _post_camera_lut(self, body: dict[str, Any]) -> None:
            self._send_json(200, facade.set_camera_lut(body))

        _GET_ROUTES: dict[str, Callable[[Handler, str], None]] = {
            "/api/state": _get_state,
            "/api/logs": _get_logs,
            "/api/targets": _get_targets,
            "/api/target/schema": _get_target_schema,
            "/api/doctor": _get_doctor,
            "/api/camera": _get_camera,
            "/api/sd/photos": _get_sd_photos,
            "/api/frame.jpg": _get_frame_jpg,
            "/api/frame.png": _get_frame_png,
            "/api/stream": _get_stream,
        }

        _POST_ROUTES: dict[str, Callable[[Handler, dict[str, Any]], None]] = {
            "/api/power": _post_power,
            "/api/key": _post_key,
            "/api/dial": _post_dial,
            "/api/touch": _post_touch,
            "/api/sim": _post_sim,
            "/api/reload": _post_reload,
            "/api/target/switch": _post_target_switch,
            "/api/mode": _post_mode,
            "/api/sd": _post_sd,
            "/api/cmos": _post_cmos,
            "/api/camera": _post_camera,
            "/api/camera/capture": _post_camera_capture,
            "/api/camera/flash": _post_camera_flash,
            "/api/camera/lut": _post_camera_lut,
            "/api/device/sh": _post_device_sh,
            "/api/device/put": _post_device_put,
            "/api/device/get": _post_device_get,
            "/api/device/reboot": _post_device_reboot,
            "/api/device/factory_reset": _post_device_factory_reset,
            "/api/screenshot": _post_screenshot,
        }

        def do_GET(self) -> None:
            u = urlparse(self.path)
            if u.path == "/favicon.ico":
                self._send_bytes(HTTPStatus.NO_CONTENT, "image/x-icon", b"")
                return
            if u.path in ("/", "/index.html", "/style.css", "/app.js"):
                self._handle_static_root(u.path)
                return
            if u.path.startswith("/assets/target/"):
                self._handle_target_asset(u.path[len("/assets/target/"):])
                return
            if u.path.startswith("/assets/"):
                self._handle_asset(u.path[len("/assets/"):])
                return
            if u.path.startswith("/js/"):
                self._handle_js(u.path[len("/js/"):])
                return
            fn = self._GET_ROUTES.get(u.path)
            if fn is None:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            try:
                fn(self, u.query)
            except (KeyError, FileNotFoundError) as exc:
                self._send_json(404, {"ok": False, "error": str(exc)})
            except ValueError as exc:
                self._send_json(400, {"ok": False, "error": str(exc)})

        def do_POST(self) -> None:
            u = urlparse(self.path)
            fn = self._POST_ROUTES.get(u.path)
            if fn is None:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            try:
                body = self._read_json()
                fn(self, body)
            except PayloadTooLargeError as exc:
                self._send_json(413, {"ok": False, "error": str(exc)}, close=True)
            except (ValueError, TypeError, OverflowError) as exc:
                self._send_json(400, {"ok": False, "error": str(exc)}, close=True)
            except (KeyError, FileNotFoundError) as exc:
                self._send_json(404, {"ok": False, "error": str(exc)}, close=True)
            except TimeoutError as exc:
                self._send_json(504, {"ok": False, "error": str(exc)}, close=True)
            except RuntimeError as exc:
                self._send_json(503, {"ok": False, "error": str(exc)}, close=True)

    return Handler
