#!/usr/bin/env python3
"""Host-only unit tests for simcore/, host persistence, and backend P0/P1 fixes."""
from __future__ import annotations

import errno
import io
import json
from pathlib import Path
import shutil
import socket
import sys
import tarfile
import tempfile
import threading
import time
import unittest
from urllib.error import HTTPError
from urllib.request import ProxyHandler, Request, build_opener

_NO_PROXY_OPENER = build_opener(ProxyHandler({}))

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts.make_nand import ensure_nand_dir
from simcore.capture import FramePipeline
from simcore.config import (
    BootOptions,
    FB_BYTES,
    ProfileConfig,
    load_external_config,
    normalize_plugin_list,
    validate_file_mode,
    validate_lang,
    validate_remote_path,
    validate_uart_token,
)
from simcore.device_rpc import DeviceRpc, MAX_SH_B64_LEN
from simcore.facade import SimFacade
from simcore.http_api import FastHTTPServer, make_handler
from simcore.input_bridge import InputBridge
from simcore.serial_bus import SerialBus
from simcore.storage import StorageManager
from simcore.target_base import PreflightResult


class ConfigValidationTests(unittest.TestCase):
    def test_validate_remote_path(self) -> None:
        self.assertEqual(validate_remote_path("/tmp/foo.so"), "/tmp/foo.so")
        for bad in ("relative/path", "/tmp/a\nb", "/tmp/a\rb", "/tmp/a b", "/" + "x" * 520):
            with self.assertRaises(ValueError):
                validate_remote_path(bad)

    def test_validate_file_mode(self) -> None:
        self.assertEqual(validate_file_mode("0755"), "0755")
        self.assertEqual(validate_file_mode("644"), "644")
        for bad in ("0888", "755\nSH_EXEC", "rwxr-xr-x", "12345"):
            with self.assertRaises(ValueError):
                validate_file_mode(bad)

    def test_validate_uart_token_and_lang(self) -> None:
        self.assertEqual(validate_uart_token("0x15010040", "code"), "0x15010040")
        with self.assertRaises(ValueError):
            validate_uart_token("click\nSYNC_FS", "action")
        with self.assertRaises(ValueError):
            validate_uart_token("a b", "target")
        self.assertEqual(validate_lang("cn"), "cn")
        self.assertEqual(validate_lang("jp"), "jp")
        with self.assertRaises(ValueError):
            validate_lang("en")

    def test_normalize_and_load_config(self) -> None:
        self.assertEqual(normalize_plugin_list("stock, /a.so , /b.so"), ["/a.so", "/b.so"])
        with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as tf:
            json.dump(
                {
                    "default": "optb",
                    "profiles": [{"id": "optb", "label": "Opt B", "plugins": ["/tmp/p.so"]}],
                },
                tf,
            )
            cfg_path = tf.name
        try:
            profs, default_id = load_external_config(cfg_path)
            self.assertEqual(default_id, "optb")
            self.assertEqual([p.id for p in profs], ["stock", "optb"])
        finally:
            Path(cfg_path).unlink(missing_ok=True)


class HostNandPersistenceTests(unittest.TestCase):
    def test_lang_switch_preserves_log_and_mode_and_syncs_put(self) -> None:
        tmp = Path(tempfile.mkdtemp(prefix="zve10_nand_test_"))
        try:
            nand = ensure_nand_dir(lang="cn", force_reset=True, nand_dir=tmp / "nand")
            (nand / "log" / "keep.txt").write_text("keep-log", encoding="utf-8")
            (nand / "setting" / "mode" / "preload").write_text("/log/a.so\n", encoding="utf-8")

            # Switching to jp updates Backup.bin without wiping /log or /setting/mode
            ensure_nand_dir(lang="jp", force_reset=False, nand_dir=nand)
            self.assertEqual((nand / "log" / "keep.txt").read_text(encoding="utf-8"), "keep-log")
            self.assertEqual((nand / "setting" / "mode" / "preload").read_text(encoding="utf-8"), "/log/a.so\n")
            self.assertEqual((nand / ".lang").read_text(encoding="utf-8").strip(), "jp")

            # Same-lang call does not overwrite user-modified Backup.bin
            (nand / "setting" / "Backup.bin").write_bytes(b"custom-backup")
            ensure_nand_dir(lang="jp", force_reset=False, nand_dir=nand)
            self.assertEqual((nand / "setting" / "Backup.bin").read_bytes(), b"custom-backup")

            # StorageManager double-write sync
            sm = StorageManager(nand_dir=nand)
            self.assertTrue(sm.sync_file_to_nand("/log/test.so", b"ELF"))
            self.assertEqual((nand / "log" / "test.so").read_bytes(), b"ELF")
            self.assertFalse(sm.sync_file_to_nand("/tmp/foo", b"123"))
            self.assertFalse(sm.sync_file_to_nand("/log/a.simtmp", b"123"))

            # unpack_persist_tar preserves 0755 permissions and mirror-deletes stale files
            (nand / "log" / "stale_removed.so").write_bytes(b"old")
            buf = io.BytesIO()
            with tarfile.open(fileobj=buf, mode="w") as tf:
                ti = tarfile.TarInfo("log/new_plugin.so")
                payload = b"\x7fELFtest"
                ti.size = len(payload)
                ti.mode = 0o755
                tf.addfile(ti, io.BytesIO(payload))
            cnt = sm.unpack_persist_tar(buf.getvalue(), sync_roots=("log",))
            self.assertEqual(cnt, 1)
            new_p = nand / "log" / "new_plugin.so"
            self.assertEqual(new_p.read_bytes(), payload)
            self.assertEqual(new_p.stat().st_mode & 0o777, 0o755)
            self.assertFalse((nand / "log" / "stale_removed.so").exists())

            # StorageManager.sync_from_guest pulls cfg + data and cleans up tmp tars
            class _FakeRpc:
                def __init__(self, cfg_tar: bytes, data_tar: bytes) -> None:
                    self.cmds: list[str] = []
                    self._cfg_tar = cfg_tar
                    self._data_tar = data_tar

                def exec_sh(self, cmd: str, timeout: float = 15.0) -> dict:
                    del timeout
                    self.cmds.append(cmd)
                    return {"returncode": 0, "stdout": "", "stderr": ""}

                def get_file(self, remote: str, timeout: float = 60.0) -> bytes:
                    del timeout
                    if remote == "/tmp/.sim_persist_cfg.tar":
                        return self._cfg_tar
                    if remote == "/tmp/.sim_persist_data.tar":
                        return self._data_tar
                    raise FileNotFoundError(remote)

            cfg_buf = io.BytesIO()
            with tarfile.open(fileobj=cfg_buf, mode="w") as tf:
                ti = tarfile.TarInfo("setting/mode/dmode")
                ti.size = 3
                ti.mode = 0o644
                tf.addfile(ti, io.BytesIO(b"3p\n"))
            warns: list[str] = []
            sm.sync_from_guest(_FakeRpc(cfg_buf.getvalue(), buf.getvalue()), log_cb=warns.append)
            self.assertEqual(warns, [])
            self.assertEqual((nand / "setting" / "mode" / "dmode").read_text(encoding="utf-8"), "3p\n")

            # Verify seed_sd_dir created DCIM/100MSDCF/DSC00001.JPG (not DSC09999.JPG) with EXIF 2.3
            from PIL import Image
            seed_jpg = nand / "sd" / "DCIM" / "100MSDCF" / "DSC00001.JPG"
            self.assertTrue(seed_jpg.is_file())
            self.assertFalse((nand / "sd" / "DCIM" / "100MSDCF" / "DSC09999.JPG").exists())
            with Image.open(seed_jpg) as sim_im:
                exif = sim_im.getexif()
                self.assertEqual(exif.get(0x010F), "SONY")
                self.assertEqual(exif.get(0x0110), "ILCE-ZV-E10")
                sub = exif.get_ifd(0x8769)
                self.assertEqual(sub[0x9000], b"0232")
                self.assertIn(0xA432, sub)

            # .sd_overlay_manifest.json tracks and cleans unmodified overlay files while preserving DCIM/
            ov1 = tmp / "ov1"
            (ov1 / "APP").mkdir(parents=True)
            (ov1 / "APP" / "unmod.bin").write_bytes(b"ov1")
            (ov1 / "APP" / "edited.bin").write_bytes(b"orig")
            (ov1 / "DCIM" / "100MSDCF").mkdir(parents=True)
            (ov1 / "DCIM" / "100MSDCF" / "DSC00009.JPG").write_bytes(b"\xff\xd8\xff\xd9")
            ensure_nand_dir(lang="jp", force_reset=False, sd_overlay=str(ov1), nand_dir=nand)
            manifest_p = nand / ".sd_overlay_manifest.json"
            self.assertTrue(manifest_p.is_file())
            (nand / "sd" / "APP" / "edited.bin").write_bytes(b"user-edited")
            ensure_nand_dir(lang="jp", force_reset=False, sd_overlay=None, nand_dir=nand)
            self.assertFalse((nand / "sd" / "APP" / "unmod.bin").exists())
            self.assertEqual((nand / "sd" / "APP" / "edited.bin").read_bytes(), b"user-edited")
            self.assertTrue((nand / "sd" / "DCIM" / "100MSDCF" / "DSC00009.JPG").is_file())
            self.assertFalse(manifest_p.exists())

            # stage_initramfs enables Backup_save=1
            from scripts.stage_initramfs import DEFAULT_KMODS
            self.assertIn("/usr/kmod/backup.ko Backup_load=1 Backup_save=1", DEFAULT_KMODS)

            # Backup.bin/Backup.bak persist and host-captured DCIM files survive sync_from_guest
            host_only_jpg = nand / "sd" / "DCIM" / "100MSDCF" / "DSC00010.JPG"
            host_only_jpg.write_bytes(b"host-jpg")
            cfg_buf = io.BytesIO()
            with tarfile.open(fileobj=cfg_buf, mode="w") as tf:
                for rel_name, payload_b in (
                    ("setting/mode/dmode", b"3p\n"),
                    ("setting/Backup.bin", b"saved-backup-bin"),
                    ("setting/Backup.bak", b"saved-backup-bak"),
                ):
                    ti = tarfile.TarInfo(rel_name)
                    ti.size = len(payload_b)
                    ti.mode = 0o644
                    tf.addfile(ti, io.BytesIO(payload_b))

            class _DiffRpc(_FakeRpc):
                def __init__(self, cfg_tar: bytes, data_tar: bytes) -> None:
                    super().__init__(cfg_tar, data_tar)
                    self.pulled: list[str] = []

                def exec_sh(self, cmd: str, timeout: float = 15.0) -> dict:
                    del timeout
                    self.cmds.append(cmd)
                    if "for d in mnt/sd/DCIM/*" in cmd:
                        assert "find " not in cmd
                        return {
                            "returncode": 0,
                            "stdout": (
                                "-rw-r--r-- 1 0 0 8 Jan 1 12:00 mnt/sd/DCIM/100MSDCF/DSC00010.JPG\n"
                                "-rw-r--r-- 1 0 0 9 Jan 1 12:00 mnt/sd/DCIM/100MSDCF/DSC00011.JPG\n"
                            ),
                            "stderr": "",
                        }
                    return {"returncode": 0, "stdout": "", "stderr": ""}

                def get_file(self, remote: str, timeout: float = 60.0) -> bytes:
                    if remote == "/mnt/sd/DCIM/100MSDCF/DSC00011.JPG":
                        self.pulled.append(remote)
                        return b"guest-jpg"
                    if remote == "/mnt/sd/DCIM/100MSDCF/DSC00010.JPG":
                        self.pulled.append(remote)
                        return b"should-skip"
                    return super().get_file(remote, timeout=timeout)

            diff_rpc = _DiffRpc(cfg_buf.getvalue(), buf.getvalue())
            warns = []
            sm.sync_from_guest(diff_rpc, log_cb=warns.append)
            self.assertEqual(warns, [])
            self.assertEqual((nand / "setting" / "Backup.bin").read_bytes(), b"saved-backup-bin")
            self.assertEqual((nand / "setting" / "Backup.bak").read_bytes(), b"saved-backup-bak")
            self.assertEqual(host_only_jpg.read_bytes(), b"host-jpg")
            self.assertEqual((nand / "sd" / "DCIM" / "100MSDCF" / "DSC00011.JPG").read_bytes(), b"guest-jpg")
            self.assertEqual(diff_rpc.pulled, ["/mnt/sd/DCIM/100MSDCF/DSC00011.JPG"])

            # Unresponsive guest aborts immediately on first TimeoutError (no cascading wait)
            class _TimeoutRpc:
                def __init__(self) -> None:
                    self.calls = 0
                def exec_sh(self, cmd: str, timeout: float = 15.0) -> dict:
                    del cmd, timeout
                    self.calls += 1
                    raise TimeoutError("booting")

            t_rpc = _TimeoutRpc()
            t_warns: list[str] = []
            sm.sync_from_guest(t_rpc, log_cb=t_warns.append)
            self.assertEqual(t_rpc.calls, 1)
            self.assertTrue(any("skipped" in w for w in t_warns))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class SerialBusTests(unittest.TestCase):
    def test_multi_waiter_and_detach(self) -> None:
        bus = SerialBus()
        seen: list[str] = []
        bus.register_prefix("SIM_LOG ", lambda line, gen: seen.append(line) and False)
        bus.dispatch_line("SIM_LOG hello", 1)
        self.assertEqual(seen, ["SIM_LOG hello"])

        res1: list[str | None] = []
        res2: list[str | None] = []
        with bus._ser_lock:
            class _FakeSock:
                def sendall(self, data: bytes) -> None:
                    del data
                def shutdown(self, how: int) -> None:
                    del how
                def close(self) -> None:
                    pass
            bus._sock = _FakeSock()  # type: ignore[assignment]

        t1 = threading.Thread(target=lambda: res1.append(bus.send_cmd("PING", wait_prefix="PONG", timeout=2.0)))
        t2 = threading.Thread(target=lambda: res2.append(bus.send_cmd("PING", wait_prefix="PONG", timeout=2.0)))
        t1.start()
        t2.start()
        time.sleep(0.05)
        bus.dispatch_line("PONG 42", 1)
        t1.join(timeout=2.0)
        t2.join(timeout=2.0)
        self.assertEqual(res1, ["PONG 42"])
        self.assertEqual(res2, ["PONG 42"])

        res3: list[str | None] = []
        t3 = threading.Thread(target=lambda: res3.append(bus.send_cmd("PING", wait_prefix="NEVER", timeout=5.0)))
        t3.start()
        time.sleep(0.05)
        bus.detach("test")
        t3.join(timeout=1.0)
        self.assertEqual(res3, [None])

    def test_detach_produces_no_ebadf_error(self) -> None:
        bus = SerialBus()
        errors: list[str] = []
        disconnected = threading.Event()
        s_host, s_guest = socket.socketpair()
        try:
            with bus._ser_lock:
                bus._gen = 1
                bus._sock = s_host

            # Run _worker-like recv loop on s_host with detach() closing it
            def _reader() -> None:
                try:
                    while True:
                        chunk = s_host.recv(1024)
                        if not chunk:
                            break
                except OSError as exc:
                    with bus._ser_lock:
                        still_active = (not bus._stop_all and 1 == bus._gen and bus._sock is s_host)
                    if still_active:
                        errors.append(str(exc))
                finally:
                    disconnected.set()

            t = threading.Thread(target=_reader, daemon=True)
            t.start()
            time.sleep(0.03)
            bus.detach("clean shutdown")
            self.assertTrue(disconnected.wait(timeout=1.0))
            self.assertEqual(errors, [])
        finally:
            s_guest.close()


class DeviceRpcTests(unittest.TestCase):
    def _make_connected_rpc(self) -> tuple[SerialBus, DeviceRpc, list[str]]:
        bus = SerialBus()
        sent: list[str] = []

        class _FakeSock:
            def sendall(self, data: bytes) -> None:
                sent.append(data.decode("utf-8").strip())
            def close(self) -> None:
                pass

        with bus._ser_lock:
            bus._sock = _FakeSock()  # type: ignore[assignment]
        rpc = DeviceRpc(bus)
        return bus, rpc, sent

    def test_sh_too_long_rejected(self) -> None:
        _, rpc, _ = self._make_connected_rpc()
        with self.assertRaises(ValueError):
            rpc.exec_sh("a" * (MAX_SH_B64_LEN + 10))

    def test_malformed_base64_and_int_abort_immediately(self) -> None:
        bus, rpc, sent = self._make_connected_rpc()

        def _respond() -> None:
            while not sent:
                time.sleep(0.01)
            op_id = sent[0].split()[1]
            bus.dispatch_line(f"SIM_GET_DATA {op_id} !!!NOT_BASE64!!!", 1)

        threading.Thread(target=_respond, daemon=True).start()
        t0 = time.monotonic()
        with self.assertRaises(RuntimeError) as ctx:
            rpc.get_file("/tmp/test.bin", timeout=10.0)
        self.assertLess(time.monotonic() - t0, 1.0)
        self.assertIn("base64", str(ctx.exception).lower())

        sent.clear()

        def _respond_bad_int() -> None:
            while not sent:
                time.sleep(0.01)
            op_id = sent[0].split()[1]
            bus.dispatch_line(f"SIM_SH_DONE {op_id} garbage_printk", 1)

        threading.Thread(target=_respond_bad_int, daemon=True).start()
        t0 = time.monotonic()
        with self.assertRaises(RuntimeError):
            rpc.exec_sh("echo hi", timeout=10.0)
        self.assertLess(time.monotonic() - t0, 1.0)

    def test_put_chunk_retries_on_ack_timeout(self) -> None:
        bus, rpc, sent = self._make_connected_rpc()
        chunk_sends = 0

        def _respond() -> None:
            nonlocal chunk_sends
            seen_idx = 0
            while True:
                if seen_idx < len(sent):
                    cmd = sent[seen_idx]
                    seen_idx += 1
                    parts = cmd.split()
                    if parts[0] == "FILE_PUT_BEGIN":
                        bus.dispatch_line(f"SIM_PUT_ACK {parts[1]} 0", 1)
                    elif parts[0] == "FILE_PUT_CHUNK":
                        chunk_sends += 1
                        if chunk_sends == 2:
                            # Respond on 2nd attempt
                            bus.dispatch_line(f"SIM_PUT_ACK {parts[1]} {parts[2]}", 1)
                    elif parts[0] == "FILE_PUT_END":
                        bus.dispatch_line(f"SIM_PUT_DONE {parts[1]} 5", 1)
                        return
                time.sleep(0.01)

        # Speed up wait timeout for test
        orig_wait = threading.Event.wait
        def _fast_wait(self_ev: threading.Event, timeout: float | None = None) -> bool:
            return orig_wait(self_ev, timeout=0.05 if (timeout is not None and timeout > 0.2) else timeout)

        threading.Thread(target=_respond, daemon=True).start()
        threading.Event.wait = _fast_wait  # type: ignore[method-assign]
        try:
            res = rpc.put_file("/tmp/retry.bin", b"hello")
        finally:
            threading.Event.wait = orig_wait  # type: ignore[method-assign]
        self.assertTrue(res["ok"])
        self.assertEqual(chunk_sends, 2)

    def test_abort_all_wakes_caller(self) -> None:
        _, rpc, sent = self._make_connected_rpc()

        def _abort() -> None:
            while not sent:
                time.sleep(0.01)
            time.sleep(0.02)
            rpc.abort_all("serial EOF")

        threading.Thread(target=_abort, daemon=True).start()
        t0 = time.monotonic()
        with self.assertRaises(RuntimeError) as ctx:
            rpc.exec_sh("sleep 10", timeout=30.0)
        self.assertLess(time.monotonic() - t0, 1.0)
        self.assertIn("serial EOF", str(ctx.exception))


class FramePipelineTests(unittest.TestCase):
    def test_strategy_fallback_and_metrics(self) -> None:
        class _FailSource:
            name = "fail"
            def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
                del phys, pages
                raise BufferError("mmap closed")
            def reset(self) -> None:
                pass

        class _OkSource:
            name = "qmp"
            def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
                del phys, pages
                return b"\x00\xff" * (FB_BYTES // 2)
            def reset(self) -> None:
                pass

        pipe = FramePipeline(sources=[_FailSource(), _OkSource()])
        pipe.on_frame_hint(0x100000, draw_us=2500)
        pipe.mark_input_ts()
        self.assertTrue(pipe.capture_once("raw_black"))
        m = pipe.metrics()
        self.assertEqual(m["ram_mode"], "qmp")
        self.assertEqual(m["frame_seq"], 1)
        self.assertEqual(m["guest_draw_ms"], 2.5)
        jpg, seq = pipe.get_jpeg(True, "raw_black")
        self.assertEqual(seq, 1)
        self.assertTrue(jpg.startswith(b"\xff\xd8"))

    def test_recompose_releases_cond_and_skips_stale_publish(self) -> None:
        from scripts import liveview_compose as lvc
        from simcore.target_base import CapturedFrame

        class _SeqSrc:
            name = "mem"
            requires_hint = False

            def __init__(self, frame: CapturedFrame) -> None:
                self.frame = frame

            def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> CapturedFrame:
                del phys, pages
                return self.frame

            def reset(self) -> None:
                pass

        f1 = CapturedFrame(data=b"\x00\x00" * (64 * 48), width=64, height=48, pixel_format="rgba4444", source="mem", seq=1)
        f2 = CapturedFrame(data=b"\x0f\xf0" * (64 * 48), width=64, height=48, pixel_format="rgba4444", source="mem", seq=2)
        src = _SeqSrc(f1)
        pipe = FramePipeline(sources=[src], width=64, height=48)
        self.assertTrue(pipe.capture_once("raw_black"))

        entered = threading.Event()
        release = threading.Event()
        orig_compose = lvc.compose_raw_to_jpeg

        def _slow_compose(*args, **kwargs):
            if not entered.is_set():
                entered.set()
                release.wait(timeout=2.0)
                return b"\xff\xd8STALE\xff\xd9"
            return orig_compose(*args, **kwargs)

        lvc.compose_raw_to_jpeg = _slow_compose  # type: ignore[assignment]
        try:
            t = threading.Thread(target=pipe.recompose, args=("raw_black",), daemon=True)
            t.start()
            self.assertTrue(entered.wait(timeout=1.0))

            # Readers & newer capture_once must proceed without blocking on _cond.
            t0 = time.monotonic()
            _jpg_mid, _seq_mid = pipe.get_jpeg(True, "raw_black")
            src.frame = f2
            self.assertTrue(pipe.capture_once("raw_black"))
            seq_after_cap = pipe.frame_seq
            self.assertLess(time.monotonic() - t0, 0.25)

            # Release stale recompose and confirm it does not clobber the newer frame.
            release.set()
            t.join(timeout=2.0)
            jpg_final, seq_final = pipe.get_jpeg(True, "raw_black")
            self.assertEqual(seq_final, seq_after_cap)
            self.assertNotIn(b"STALE", jpg_final)
        finally:
            lvc.compose_raw_to_jpeg = orig_compose  # type: ignore[assignment]


class FacadeAndHttpTests(unittest.TestCase):
    def _post(self, url: str, body: bytes, ctype: str = "application/json") -> tuple[int, dict]:
        req = Request(url, data=body, method="POST", headers={"Content-Type": ctype})
        try:
            with _NO_PROXY_OPENER.open(req, timeout=3.0) as resp:
                return resp.status, json.loads(resp.read().decode("utf-8"))
        except HTTPError as err:
            with err:
                return err.code, json.loads(err.read().decode("utf-8"))

    def test_idempotent_power_on_reboot_sync_and_http_validation(self) -> None:
        facade = SimFacade([ProfileConfig(id="stock", label="原厂")], BootOptions())
        facade.powered = True
        facade.ready = True
        facade.booting = False
        facade._qemu.is_alive = lambda: True  # type: ignore[method-assign]

        res = facade.power_on()
        self.assertTrue(res["ok"])
        self.assertTrue(facade.ready)
        self.assertFalse(facade.booting)

        # Verify _stop_qemu syncs even if ready=False when qemu+serial are alive
        cmds: list[str] = []
        facade.ready = False
        facade._storage.sync_from_guest = lambda *_a, **_kw: None  # type: ignore[method-assign]
        facade._serial.is_connected = lambda: True  # type: ignore[method-assign]
        facade._serial.send_cmd = lambda cmd, **kw: cmds.append(cmd) or "SIM_SYNC_OK"  # type: ignore[method-assign]
        facade._stop_qemu(sync_persist=True)
        self.assertIn("PREPARE_SHUTDOWN", cmds)
        self.assertFalse(facade.ready)

        # Restore ready for HTTP tests
        facade.powered = True
        facade.ready = True
        srv = FastHTTPServer(("127.0.0.1", 0), make_handler(facade))
        port = srv.server_address[1]
        th = threading.Thread(target=srv.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
        th.start()
        try:
            base = f"http://127.0.0.1:{port}"
            with _NO_PROXY_OPENER.open(f"{base}/api/state", timeout=3.0) as r:
                self.assertEqual(r.status, 200)
                st = json.loads(r.read().decode("utf-8"))
                self.assertTrue(st["ready"])

            with _NO_PROXY_OPENER.open(f"{base}/api/logs", timeout=3.0) as r:
                logs = json.loads(r.read().decode("utf-8"))
                self.assertIn("plugin_log", logs)
                self.assertNotIn("zvp_log", logs)

            # Malformed JSON -> 400
            code, obj = self._post(f"{base}/api/device/sh", b"{bad json")
            self.assertEqual(code, 400)
            self.assertFalse(obj["ok"])

            # Non-dict JSON -> 400
            code, _ = self._post(f"{base}/api/power", b"[1, 2]")
            self.assertEqual(code, 400)

            # TypeError / inf -> 400
            code, _ = self._post(f"{base}/api/dial", json.dumps({"delta": None}).encode())
            self.assertEqual(code, 400)
            code, _ = self._post(f"{base}/api/device/sh", json.dumps({"cmd": "x", "timeout": "inf"}).encode())
            self.assertEqual(code, 400)

            # Invalid lang on factory_reset -> 400 synchronously
            code, _ = self._post(f"{base}/api/device/factory_reset", json.dumps({"lang": "fr"}).encode())
            self.assertEqual(code, 400)

            # Invalid power action -> 400
            code, _ = self._post(f"{base}/api/power", json.dumps({"action": "explode"}).encode())
            self.assertEqual(code, 400)

            # Idempotent power on keeps ready=True
            code, obj = self._post(f"{base}/api/power", json.dumps({"action": "on"}).encode())
            self.assertEqual(code, 200)
            self.assertTrue(obj["ready"])

            # Invalid base64 -> 400
            code, _ = self._post(
                f"{base}/api/device/put",
                json.dumps({"remote": "/tmp/a", "data_b64": "not-b64!"}).encode(),
            )
            self.assertEqual(code, 400)

            # Path traversal on /js/ -> 404
            try:
                _NO_PROXY_OPENER.open(f"{base}/js/../app.js", timeout=3.0)
                self.fail("Expected 404")
            except HTTPError as err:
                with err:
                    self.assertEqual(err.code, 404)

            # reboot_async synchronously clears ready before returning 200
            facade.device_reboot = lambda expected_op_seq=None: None  # type: ignore[method-assign]
            code, obj = self._post(f"{base}/api/device/reboot", b"{}")
            self.assertEqual(code, 200)
            self.assertFalse(facade.ready)
            self.assertTrue(facade.booting)

            # /api/stream emits >= 2 JPEG parts quickly on a static screen so
            # Chromium commits and paints frame 1 without staying black.
            facade.ready = True
            facade.booting = False
            t0 = time.monotonic()
            buf = b""
            with _NO_PROXY_OPENER.open(f"{base}/api/stream", timeout=2.0) as resp:
                self.assertIn("multipart/x-mixed-replace", resp.headers.get("Content-Type", ""))
                while buf.count(b"Content-Type: image/jpeg\r\n") < 2 and (time.monotonic() - t0) < 1.0:
                    chunk = resp.read(4096)
                    if not chunk:
                        break
                    buf += chunk
            self.assertIn(b"Content-Type: image/jpeg\r\n", buf)
            self.assertGreaterEqual(buf.count(b"Content-Type: image/jpeg\r\n"), 2)
            self.assertLess(time.monotonic() - t0, 0.8)
            self.assertIn(b"\xff\xd8", buf)
        finally:
            facade._stop_all = True
            facade._pipeline.notify_all()
            srv.shutdown()
            srv.server_close()

    def test_mjpeg_subsequent_single_frame_flush_and_keepalive(self) -> None:
        import http.client

        facade = SimFacade([ProfileConfig(id="stock", label="原厂")], BootOptions())
        facade.powered = True
        facade.ready = True
        facade.booting = False
        srv = FastHTTPServer(("127.0.0.1", 0), make_handler(facade))
        port = srv.server_address[1]
        th = threading.Thread(target=srv.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
        th.start()
        try:
            # Verify HTTP/1.1 keep-alive reuses the same TCP connection for JSON responses
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=3.0)
            conn.request("GET", "/api/state")
            r1 = conn.getresponse()
            _ = r1.read()
            sock1 = conn.sock
            self.assertEqual(r1.status, 200)
            self.assertEqual(r1.getheader("Connection", "").lower(), "keep-alive")
            conn.request("GET", "/api/state")
            r2 = conn.getresponse()
            _ = r2.read()
            self.assertEqual(r2.status, 200)
            self.assertIs(conn.sock, sock1)
            conn.request("GET", "/favicon.ico")
            r3 = conn.getresponse()
            _ = r3.read()
            self.assertEqual(r3.status, 204)
            self.assertIsNone(r3.getheader("Content-Type"))
            self.assertIsNone(r3.getheader("Content-Length"))
            conn.request("GET", "/api/state", headers={"Connection": "keep-alive, close"})
            r4 = conn.getresponse()
            _ = r4.read()
            self.assertEqual(r4.status, 200)
            self.assertEqual(r4.getheader("Connection", "").lower(), "close")
            conn.close()

            # Verify /api/stream flushes a 50ms duplicate commit part after a LATER single-frame update too
            sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
            sock.settimeout(0.2)
            sock.sendall(b"GET /api/stream HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
            data = bytearray()
            t0 = time.monotonic()
            while data.count(b"Content-Type: image/jpeg\r\n") < 2 and (time.monotonic() - t0) < 0.8:
                try:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    data.extend(chunk)
                except socket.timeout:
                    continue
            self.assertGreaterEqual(data.count(b"Content-Type: image/jpeg\r\n"), 2)

            # Drain briefly and trigger a single new frame (seq 0 -> 1)
            with facade._pipeline._cond:
                facade._pipeline.frame_seq += 1
                new_seq = facade._pipeline.frame_seq
                facade._pipeline._cond.notify_all()
            marker = f"X-Frame-Seq: {new_seq}\r\n".encode()
            t1 = time.monotonic()
            while data.count(marker) < 2 and (time.monotonic() - t1) < 0.6:
                try:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    data.extend(chunk)
                except socket.timeout:
                    continue
            self.assertGreaterEqual(data.count(marker), 2)
            self.assertLess(time.monotonic() - t1, 0.5)
            sock.close()
        finally:
            facade._stop_all = True
            facade._pipeline.notify_all()
            srv.shutdown()
            srv.server_close()

    def test_preflight_cache_and_nonblocking_logs(self) -> None:
        from collections import deque

        facade = SimFacade(
            [ProfileConfig(id="stock", label="原厂")],
            BootOptions(plugin_log="/tmp/fake_plugin.log"),
        )
        calls = 0
        orig_pf = facade._resource_manager.preflight

        def _counting_pf(manifest, overrides=None):
            nonlocal calls
            calls += 1
            return orig_pf(manifest, overrides=overrides)

        facade._resource_manager.preflight = _counting_pf  # type: ignore[method-assign]
        t1 = facade.list_targets()
        first_calls = calls
        self.assertGreater(first_calls, 0)
        t2 = facade.list_targets()
        self.assertEqual(len(t1), len(t2))
        self.assertEqual(calls, first_calls)  # 15s cache hit

        facade.run_doctor()
        facade.list_targets()
        self.assertGreater(calls, first_calls)  # invalidated by run_doctor

        # Non-blocking GET /api/logs preserves cached lines even when guest RPC hangs
        facade.ready = True
        facade.plugin_log_lines = deque(["cached-ok"], maxlen=300)
        facade._serial.is_connected = lambda: True  # type: ignore[method-assign]
        started = threading.Event()
        release = threading.Event()

        def _hang_send(*_a, **_kw):
            started.set()
            release.wait(timeout=2.0)
            return None

        facade._serial.send_cmd = _hang_send  # type: ignore[method-assign]
        t0 = time.monotonic()
        logs = facade.get_logs()
        self.assertLess(time.monotonic() - t0, 0.15)
        self.assertEqual(logs["plugin_log"], ["cached-ok"])
        self.assertTrue(started.wait(timeout=1.0))
        # Cached line stays intact while background fetch is blocked
        self.assertEqual(list(facade.plugin_log_lines), ["cached-ok"])
        release.set()
        deadline = time.monotonic() + 1.0
        while facade._log_fetch_inflight and time.monotonic() < deadline:
            time.sleep(0.005)
        self.assertFalse(facade._log_fetch_inflight)
        self.assertEqual(list(facade.plugin_log_lines), ["cached-ok"])
        facade._stop_all = True

    def test_serial_bus_auto_escapes_kernel_exception_monitor(self) -> None:
        import socket

        with tempfile.TemporaryDirectory() as td:
            sock_path = Path(td) / "ser.sock"
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            srv.bind(str(sock_path))
            srv.listen(1)
            received: list[bytes] = []
            errs: list[str] = []

            def _peer() -> None:
                conn, _ = srv.accept()
                try:
                    conn.settimeout(3.0)
                    conn.sendall(b"Entering exception monitor.\nException> ")
                    data = conn.recv(64)
                    received.append(data)
                finally:
                    conn.close()

            th = threading.Thread(target=_peer, daemon=True)
            th.start()
            bus = SerialBus()
            try:
                bus.attach(1, sock_path, on_error=errs.append)
                th.join(timeout=4.0)
            finally:
                bus.shutdown()
                srv.close()
            self.assertEqual(received, [b"exit\n"])
            self.assertTrue(any("Exception>" in m for m in errs))

    def test_plugin_log_exception_prompt_does_not_escape(self) -> None:
        bus = SerialBus()
        errs: list[str] = []
        disc = threading.Event()
        with tempfile.TemporaryDirectory() as td:
            sock_path = Path(td) / "ser2.sock"
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            srv.bind(str(sock_path))
            srv.listen(1)
            bus.attach(1, sock_path, on_disconnect=lambda _g, _r: disc.set(), on_error=errs.append)
            conn, _ = srv.accept()
            conn.settimeout(0.08)
            conn.sendall(b"SIM_PLUGIN_LOG: Exception> harmless text\n")
            time.sleep(0.03)
            with self.assertRaises(socket.timeout):
                conn.recv(64)
            self.assertEqual(errs, [])
            conn.close()
            srv.close()
            disc.wait(timeout=1.0)
            bus.shutdown()

    def test_input_bridge_clamping_and_validation(self) -> None:
        sent: list[str] = []
        bus = SerialBus()
        bus.send_cmd = lambda cmd, **kw: sent.append(cmd) or "OK"  # type: ignore[method-assign]
        ib = InputBridge(bus, FramePipeline(), is_powered=lambda: True, get_state=lambda: {"ok": True})
        self.assertEqual(ib.exp_mode, 1)
        self.assertEqual(ib.mode_dial, "P")
        ib.send_dial("wheel", 999)
        ib.send_dial("dial", -999)
        self.assertEqual(sent, ["DIAL wheel 32", "DIAL dial -32"])
        sent.clear()
        orig_sleep = time.sleep
        time.sleep = lambda _s: None  # type: ignore[assignment]
        try:
            ib.send_key("0x15010200", action="long", hold_ms=520)
        finally:
            time.sleep = orig_sleep  # type: ignore[assignment]
        self.assertEqual(sent[0], "KEYIN 0x15010200 press")
        self.assertIn("KEYIN 0x15010200 repeat", sent)
        self.assertEqual(sent[-1], "KEYIN 0x15010200 release")
        from simcore.gen_adapters import Gen1AstraAdapter
        from simcore.target_base import TargetManifest
        sent.clear()
        g1 = Gen1AstraAdapter(
            TargetManifest.from_dict(
                {
                    "id": "zve10",
                    "name": "Sony ZV-E10",
                    "model_code": "ILCE-ZV-E10",
                    "generation": "gen1_astra",
                    "soc": "CXD90045",
                    "arch": "armv7",
                    "firmware": "2.03",
                }
            )
        )
        time.sleep = lambda _s: None  # type: ignore[assignment]
        try:
            g1.send_key("0x15010200", "long", 520, bus)
        finally:
            time.sleep = orig_sleep  # type: ignore[assignment]
        self.assertEqual(sent[0], "KEYIN 0x15010200 press")
        self.assertIn("KEYIN 0x15010200 repeat", sent)
        self.assertEqual(sent[-1], "KEYIN 0x15010200 release")
        with self.assertRaises(ValueError):
            ib.send_key("0x1\nREBOOT")

    def test_op_seq_prevents_gen_swallow_and_cancels_on_power_off(self) -> None:
        facade = SimFacade([ProfileConfig(id="stock", label="原厂")], BootOptions())
        launched: list[str] = []
        facade._refresh_preflight = lambda: PreflightResult(ok=True, target_id="zve10")  # type: ignore[method-assign]
        facade._storage.ensure_nand = lambda **kw: Path("/tmp/nand")  # type: ignore[method-assign]
        facade._storage.stage = lambda opts: Path(f"/tmp/{opts.profile_id}.cpio")  # type: ignore[method-assign]
        facade._launch_qemu = lambda cpio, boot_artifacts=None: launched.append(cpio.name)  # type: ignore[method-assign]

        # 1. In-flight _stop_qemu bumps _gen; a queued request with matching _op_seq is NOT dropped
        facade._op_seq = 5
        facade._stop_qemu(sync_persist=False)  # increments _gen, NOT _op_seq
        facade.reload(BootOptions(profile_id="stock"), expected_op_seq=5)
        self.assertEqual(launched, ["stock.cpio"])

        # 2. power_off() increments _op_seq; stale queued request is cleanly cancelled
        launched.clear()
        stale_op_seq = facade._op_seq
        facade.power_off()
        facade.reload(BootOptions(profile_id="stock"), expected_op_seq=stale_op_seq)
        self.assertEqual(launched, [])

    def test_retry_launch_skips_persist_sync(self) -> None:
        facade = SimFacade([ProfileConfig(id="stock", label="原厂")], BootOptions())
        seen_sync: list[bool] = []
        facade._stop_qemu = lambda sync_persist=True: seen_sync.append(sync_persist)  # type: ignore[method-assign]
        facade._refresh_preflight = lambda: PreflightResult(ok=True, target_id="zve10")  # type: ignore[method-assign]
        facade.adapter.build_qemu_command = lambda *a, **kw: ["true"]  # type: ignore[method-assign]
        facade._qemu.start = lambda *a, **kw: None  # type: ignore[method-assign]
        facade.adapter.on_qemu_started = lambda *a, **kw: None  # type: ignore[method-assign]
        facade._serial.attach = lambda *a, **kw: None  # type: ignore[method-assign]
        facade._gen = 3
        facade.powered = True
        facade._stop_all = False
        facade._retry_launch(3, Path("/tmp/fake.cpio"))
        self.assertEqual(seen_sync, [False])

    def test_http_send_bytes_ignores_broken_pipe(self) -> None:
        facade = SimFacade([ProfileConfig(id="stock", label="原厂")], BootOptions())
        handler_cls = make_handler(facade)
        h = handler_cls.__new__(handler_cls)
        h.send_response = lambda code: None  # type: ignore[method-assign]
        h.send_header = lambda k, v: None  # type: ignore[method-assign]
        h.end_headers = lambda: None  # type: ignore[method-assign]

        class _BrokenWfile:
            def write(self, data: bytes) -> None:
                del data
                raise BrokenPipeError(errno.EPIPE, "Broken pipe")
            def flush(self) -> None:
                pass

        h.wfile = _BrokenWfile()  # type: ignore[assignment]
        h._send_bytes(200, "application/json", b"{}")

    def test_fs_overlay_symlinks_replace_and_prune_empty_dirs(self) -> None:
        from scripts.stage_initramfs import _apply_fs_overlay, _cleanup_previous_fs_overlay

        with tempfile.TemporaryDirectory(prefix="zve10_ov_test_") as td:
            root = Path(td)
            base = root / "base"
            initramfs = root / "initramfs"
            overlay = root / "overlay"
            manifest = root / ".fs_overlay_manifest.json"
            (base / "etc").mkdir(parents=True)
            (base / "etc" / "keep.conf").write_text("orig\n", encoding="utf-8")
            shutil.copytree(base, initramfs)

            (overlay / "etc").mkdir(parents=True)
            (overlay / "etc" / "keep.conf").write_text("patched\n", encoding="utf-8")
            (overlay / "setting" / "pkg").mkdir(parents=True)
            (overlay / "setting" / "pkg" / "mod.so").write_bytes(b"ELF")
            (overlay / "setting" / "pkg" / "link.so").symlink_to("mod.so")
            (overlay / "setting" / "pkg" / "dangling").symlink_to("/nonexistent/target")

            _apply_fs_overlay(initramfs, overlay, manifest)
            self.assertEqual((initramfs / "etc" / "keep.conf").read_text(encoding="utf-8"), "patched\n")
            self.assertTrue((initramfs / "setting" / "pkg" / "link.so").is_symlink())
            self.assertEqual(str((initramfs / "setting" / "pkg" / "dangling").readlink()), "/nonexistent/target")

            # Re-applying replaces existing symlink/file cleanly
            _apply_fs_overlay(initramfs, overlay, manifest)
            self.assertTrue((initramfs / "setting" / "pkg" / "link.so").is_symlink())

            # Cleanup restores base file and prunes overlay-only empty dirs
            _cleanup_previous_fs_overlay(initramfs, base, manifest)
            self.assertEqual((initramfs / "etc" / "keep.conf").read_text(encoding="utf-8"), "orig\n")
            self.assertFalse((initramfs / "setting").exists())
            self.assertTrue((initramfs / "etc").is_dir())
            self.assertFalse(manifest.exists())

    def test_serial_bus_strips_leading_and_trailing_cr(self) -> None:
        bus = SerialBus()
        seen: list[str] = []
        bus.set_fallback(lambda line, gen: seen.append(line) or False)
        bus.dispatch_line("\rSIM_CAM_OBJ patched=2\r", 1)
        self.assertEqual(seen, ["SIM_CAM_OBJ patched=2"])

        with tempfile.TemporaryDirectory(prefix="zve10_ser_cr_") as td:
            sock_path = Path(td) / "ser.sock"
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            srv.bind(str(sock_path))
            srv.listen(1)
            seen.clear()
            done = threading.Event()

            def _on_line(line: str, gen: int) -> bool:
                del gen
                seen.append(line)
                if line == "SIM_CAM_OBJ patched=2":
                    done.set()
                return False

            bus.set_fallback(_on_line)
            bus.attach(1, sock_path)
            conn, _ = srv.accept()
            try:
                conn.sendall(b"[ulogio] noise \n\rSIM_CAM_OBJ patched=2\n")
                self.assertTrue(done.wait(timeout=2.0))
                self.assertIn("SIM_CAM_OBJ patched=2", seen)
            finally:
                conn.close()
                bus.shutdown()
                srv.close()


if __name__ == "__main__":
    unittest.main()
