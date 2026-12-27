"""Facade coordinating QEMU, QMP, Storage, Capture, SerialBus, DeviceRpc, and InputBridge."""
from __future__ import annotations

from collections import deque
import json
from pathlib import Path
import threading
import time
from typing import Any, Callable

from .capture import FramePipeline, MmapFrameSource, QmpPagesFrameSource, QmpPhysFrameSource
from .config import (
    BootOptions,
    ProfileConfig,
    ROOT,
    SHM_RAM,
    normalize_plugin_list,
    validate_lang,
    validate_mount,
    validate_remote_path,
)
from .device_rpc import DeviceRpc
from .input_bridge import InputBridge
from .qemu import QemuProcess
from .qmp import QmpClient
from .serial_bus import SerialBus
from .storage import StorageManager


class SimFacade:
    def __init__(
        self,
        profiles: list[ProfileConfig],
        initial_opts: BootOptions,
        scene: str = "scenic",
    ) -> None:
        self.profiles = list(profiles)
        if initial_opts.plugin_log:
            validate_remote_path(initial_opts.plugin_log)
        self.opts = BootOptions(
            profile_id=initial_opts.profile_id,
            plugins=list(initial_opts.plugins),
            lang=validate_lang(initial_opts.lang),
            sd_overlay=initial_opts.sd_overlay,
            fs_overlay=initial_opts.fs_overlay,
            plugin_log=initial_opts.plugin_log,
            guest_env=dict(initial_opts.guest_env),
            strict_warmboot=initial_opts.strict_warmboot,
            force_reset_nand=initial_opts.force_reset_nand,
        )

        self.powered = True
        self.ready = False
        self.booting = True
        self.log_status: dict[str, int] = {k: 0 for k in ("menu", "fn", "qn", "caut", "ufb", "init", "wb", "pb")}

        self._lock = threading.RLock()
        self._lifecycle_lock = threading.RLock()
        self._log_lock = threading.Lock()
        self._capture_ev = threading.Event()
        self._stop_all = False
        self._gen = 0
        self._op_seq = 0
        self._boot_retries = 0

        self.plugin_log_lines: deque[str] = deque(maxlen=300)
        self._last_log_fetch = 0.0
        self.harness_log: deque[str] = deque(maxlen=300)

        qmp_sock = ROOT / "work" / "qmp-sim.sock"
        ser_sock = ROOT / "work" / "serial-sim.sock"
        self._qmp = QmpClient(qmp_sock)
        self._qemu = QemuProcess(qmp_sock, ser_sock, SHM_RAM)
        self._storage = StorageManager()
        self._pipeline = FramePipeline(
            sources=[
                MmapFrameSource(SHM_RAM),
                QmpPhysFrameSource(self._qmp),
                QmpPagesFrameSource(self._qmp),
            ]
        )
        self._serial = SerialBus()
        self._rpc = DeviceRpc(self._serial)
        self._input = InputBridge(
            self._serial,
            self._pipeline,
            is_powered=lambda: self.powered,
            get_state=self.get_state,
            scene=scene,
        )
        self._register_serial_handlers()

    @property
    def scene(self) -> str:
        return self._input.scene

    @scene.setter
    def scene(self, val: str) -> None:
        self._input.scene = val

    @property
    def flipped(self) -> int:
        return self._input.flipped

    @flipped.setter
    def flipped(self, val: int) -> None:
        self._input.flipped = val

    @property
    def rec(self) -> int:
        return self._input.rec

    @rec.setter
    def rec(self, val: int) -> None:
        self._input.rec = val

    @property
    def exp_mode(self) -> int:
        return self._input.exp_mode

    @exp_mode.setter
    def exp_mode(self, val: int) -> None:
        self._input.exp_mode = val

    @property
    def temp_box_raw(self) -> int:
        return self._input.temp_box_raw

    @temp_box_raw.setter
    def temp_box_raw(self, val: int) -> None:
        self._input.temp_box_raw = val

    @property
    def temp_batt_f(self) -> int:
        return self._input.temp_batt_f

    @temp_batt_f.setter
    def temp_batt_f(self, val: int) -> None:
        self._input.temp_batt_f = val

    def _register_serial_handlers(self) -> None:
        self._serial.register_prefix("UI_FRAME ", self._on_ui_frame)
        self._serial.register_prefix("UI_FB_PAGE {", self._on_ui_fb_page)
        self._serial.register_exact("UI_FB_LAYOUT_DONE", self._on_ui_fb_layout_done)
        self._serial.register_exact("SIM_HARNESS_READY", self._on_harness_ready)
        self._serial.register_prefix("SIM_SHOOT_OPENED", self._on_shoot_opened)
        self._serial.register_prefix("SIM_LOG_STATUS ", self._on_log_status)
        self._serial.register_prefix("SIM_PLUGIN_LOG: ", self._on_plugin_log)
        self._serial.set_fallback(self._on_serial_fallback)

    def _on_ui_frame(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split()
        if len(parts) >= 3:
            phys = 0
            draw_us: int | None = None
            try:
                phys = int(parts[2], 16)
            except ValueError:
                phys = 0
            if len(parts) >= 4:
                try:
                    draw_us = int(parts[3])
                except ValueError:
                    draw_us = None
            self._pipeline.on_frame_hint(phys, draw_us)
            self._capture_ev.set()
        return False

    def _on_ui_fb_page(self, line: str, gen: int) -> bool:
        del gen
        if line.endswith("}"):
            d = json.loads(line[11:])
            self._pipeline.add_fb_page(int(d["physical"]), int(d["offset"]), int(d["length"]))
        return False

    def _on_ui_fb_layout_done(self, line: str, gen: int) -> bool:
        del line, gen
        self._pipeline.on_fb_layout()
        self._capture_ev.set()
        return False

    def _on_harness_ready(self, line: str, gen: int) -> bool:
        del gen
        self.harness_log.append(line)
        return False

    def _on_shoot_opened(self, line: str, gen: int) -> bool:
        del gen
        with self._lock:
            self.ready = True
            self.booting = False
        self.harness_log.append(line)
        self._capture_ev.set()
        return False

    def _on_log_status(self, line: str, gen: int) -> bool:
        del gen
        with self._lock:
            for kv in line.split()[1:]:
                if "=" in kv:
                    k, v = kv.split("=", 1)
                    if k in self.log_status:
                        self.log_status[k] = int(v)
        return False

    def _on_plugin_log(self, line: str, gen: int) -> bool:
        del gen
        with self._log_lock:
            self.plugin_log_lines.append(line[16:])
        return False

    def _on_serial_fallback(self, line: str, gen: int) -> bool:
        if self.booting and "Internal error: Oops:" in line and gen == self._gen:
            if self._boot_retries < 6 and self._storage.last_cpio is not None:
                self._boot_retries += 1
                self.harness_log.append(f"[sim] early kernel Oops on boot; fast retry #{self._boot_retries}")
                cpio = self._storage.last_cpio
                threading.Thread(target=self._retry_launch, args=(gen, cpio), daemon=True).start()
                return True
        if line.startswith("SIM_") or line.startswith("UI_") or "panic" in line or "BOOTIN" in line:
            self.harness_log.append(line)
        return False

    def _retry_launch(self, expected_gen: int, cpio: Path) -> None:
        with self._lifecycle_lock:
            if self._stop_all or expected_gen != self._gen or not self.powered:
                return
            self._launch_qemu(cpio)

    def _on_serial_connect(self, sock_path: Path) -> None:
        self.harness_log.append(f"[sim] serial connected: {sock_path}")

    def _on_serial_error(self, msg: str) -> None:
        self.harness_log.append(f"[sim] {msg}")

    def _on_serial_disconnect(self, gen: int, reason: str) -> None:
        self._rpc.abort_all(reason)
        with self._lock:
            if gen != self._gen:
                return
            self.harness_log.append(f"[sim] {reason}")
            rc = self._qemu.returncode()
            if rc is not None:
                tail = self._qemu.read_stderr_tail()
                suffix = f": {tail}" if tail else ""
                self.harness_log.append(f"[sim] qemu exited rc={rc}{suffix}")
                self.ready = False
                self.booting = False

    def is_stopping(self) -> bool:
        return self._stop_all

    def start(self) -> None:
        threading.Thread(target=self._capture_worker, daemon=True).start()
        threading.Thread(target=self._status_poller, daemon=True).start()
        self.reload(self.opts)

    def shutdown(self) -> None:
        with self._lock:
            self._stop_all = True
            self._op_seq += 1
        self._capture_ev.set()
        self._pipeline.notify_all()
        self._stop_qemu(sync_persist=True)

    def _reset_runtime_state(self, clear_logs: bool = False) -> None:
        with self._lock:
            self.ready = False
            self.booting = True
            self._input.reset_volatile()
            self.log_status = {k: 0 for k in self.log_status}
        if clear_logs:
            with self._log_lock:
                self.plugin_log_lines.clear()
        self._pipeline.reset_capture_state()

    def _stop_qemu(self, sync_persist: bool = True) -> None:
        with self._lifecycle_lock:
            if sync_persist and self._qemu.is_alive() and self._serial.is_connected():
                self._storage.sync_from_guest(self._rpc, self.harness_log.append)
                ack = self._serial.send_cmd("PREPARE_SHUTDOWN", wait_prefix="SIM_SYNC_OK", timeout=1.5)
                if ack is None:
                    self._serial.send_cmd("SYNC_FS", wait_prefix="SIM_SYNC_OK", timeout=1.5)
            with self._lock:
                self._gen += 1
                self.ready = False
            self._rpc.abort_all("QEMU stopping")
            self._serial.detach("QEMU stopping")
            self._qmp.close()
            self._pipeline.reset_capture_state()
            self._qemu.stop()

    def _launch_qemu(self, cpio_path: Path) -> None:
        with self._lifecycle_lock:
            self._stop_qemu(sync_persist=True)
            self._reset_runtime_state(clear_logs=False)
            with self._lock:
                gen = self._gen
            self._qemu.start(cpio_path)
            self._serial.attach(
                gen,
                self._qemu.ser_sock,
                on_connect=self._on_serial_connect,
                on_disconnect=self._on_serial_disconnect,
                on_error=self._on_serial_error,
            )

    def _stage_and_launch(
        self,
        opts: BootOptions,
        expected_op_seq: int | None = None,
        force_reset_nand: bool = False,
    ) -> None:
        with self._lifecycle_lock:
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._storage.ensure_nand(
                lang=opts.lang,
                force_reset=force_reset_nand,
                sd_overlay=opts.sd_overlay or None,
            )
            cpio = self._storage.stage(opts)
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._launch_qemu(cpio)

    def _begin_async_boot(self, label: str, fn: Callable[[int], None]) -> int:
        with self._lock:
            self._op_seq += 1
            self.powered = True
            self.ready = False
            self.booting = True
            self._boot_retries = 0
            expected_op_seq = self._op_seq

        def _runner() -> None:
            try:
                fn(expected_op_seq)
            except Exception as exc:
                self.harness_log.append(f"[sim] {label} error: {exc}")
                with self._lock:
                    self.booting = False
                    self.ready = False

        threading.Thread(target=_runner, daemon=True).start()
        return expected_op_seq

    def reload(self, opts: BootOptions, expected_op_seq: int | None = None) -> None:
        with self._lifecycle_lock:
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._stop_qemu(sync_persist=True)
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
                if opts.plugin_log:
                    validate_remote_path(opts.plugin_log)
                self.opts = BootOptions(
                    profile_id=opts.profile_id,
                    plugins=list(opts.plugins),
                    lang=validate_lang(opts.lang),
                    sd_overlay=opts.sd_overlay,
                    fs_overlay=opts.fs_overlay,
                    plugin_log=opts.plugin_log,
                    guest_env=dict(opts.guest_env),
                    strict_warmboot=opts.strict_warmboot,
                    force_reset_nand=opts.force_reset_nand,
                )
                self.powered = True
                self._boot_retries = 0
            self._reset_runtime_state(clear_logs=True)
            self.harness_log.append(
                f"[sim] staging initramfs profile={opts.profile_id} "
                f"plugins={opts.plugins or ['stock']} lang={opts.lang}"
            )
            reset_nand = self.opts.force_reset_nand
            self.opts.force_reset_nand = False
            self._stage_and_launch(self.opts, expected_op_seq=expected_op_seq, force_reset_nand=reset_nand)

    def reload_async(self, opts: BootOptions) -> dict[str, Any]:
        self._begin_async_boot("reload", lambda op_seq: self.reload(opts, expected_op_seq=op_seq))
        return {
            "ok": True,
            "reloading": True,
            "profile": opts.profile_id,
            "plugins": list(opts.plugins),
        }

    def power_off(self) -> None:
        with self._lock:
            self._op_seq += 1
        with self._lifecycle_lock:
            self._stop_qemu(sync_persist=True)
            with self._lock:
                self.powered = False
                self.ready = False
                self.booting = False
                self._input.reset_volatile()
                self.log_status = {k: 0 for k in self.log_status}
            self._pipeline.reset_to_black(powered=False)
            self.harness_log.append("[sim] power OFF")

    def power_on(self) -> dict[str, Any]:
        with self._lifecycle_lock:
            with self._lock:
                if self.powered and (self.ready or self.booting):
                    return {"ok": True, "powered": True, "booting": self.booting, "ready": self.ready}
            self.harness_log.append("[sim] power ON")
            self._begin_async_boot(
                "power_on",
                lambda op_seq: self._stage_and_launch(self.opts, expected_op_seq=op_seq, force_reset_nand=False),
            )
            return {"ok": True, "powered": True, "booting": True}

    def device_reboot(self, expected_op_seq: int | None = None) -> None:
        with self._lifecycle_lock:
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._stop_qemu(sync_persist=True)
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
                self.powered = True
                self.ready = False
                self.booting = True
                self._boot_retries = 0
            self.harness_log.append("[sim] device REBOOT (host NAND preserved)")
            self._stage_and_launch(self.opts, expected_op_seq=expected_op_seq, force_reset_nand=False)

    def reboot_async(self) -> dict[str, Any]:
        self._begin_async_boot("reboot", lambda op_seq: self.device_reboot(expected_op_seq=op_seq))
        return {"ok": True, "rebooting": True}

    def factory_reset(self, lang: str | None = None, expected_op_seq: int | None = None) -> None:
        target_lang = validate_lang(lang or self.opts.lang)
        with self._lifecycle_lock:
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._stop_qemu(sync_persist=False)
            self.harness_log.append(f"[sim] factory RESET (lang={target_lang})")
            self.reload(
                BootOptions(
                    profile_id="stock",
                    plugins=[],
                    lang=target_lang,
                    strict_warmboot=self.opts.strict_warmboot,
                    force_reset_nand=True,
                ),
                expected_op_seq=expected_op_seq,
            )

    def factory_reset_async(self, lang: str | None = None) -> dict[str, Any]:
        target_lang = validate_lang(lang or self.opts.lang)
        self._begin_async_boot(
            "factory_reset",
            lambda op_seq: self.factory_reset(target_lang, expected_op_seq=op_seq),
        )
        return {"ok": True, "resetting": True}

    def resolve_profile(self, profile_id: str) -> ProfileConfig | None:
        for prof in self.profiles:
            if prof.id == profile_id:
                return prof
        return None

    def build_reload_options(self, body: dict[str, Any]) -> BootOptions:
        req_profile = str(body.get("profile") or body.get("preset") or "").strip()
        lang = validate_lang(str(body.get("lang", self.opts.lang)))
        if req_profile == "custom" or "plugins" in body or "plugin_so" in body:
            raw_plugins = body.get("plugins") if "plugins" in body else body.get("plugin_so")
            plugins = normalize_plugin_list(raw_plugins)
            profile_id = "stock" if not plugins else "custom"
            sd_overlay = str(body.get("sd_overlay", ""))
            fs_overlay = str(body.get("fs_overlay", ""))
            plugin_log = str(body.get("plugin_log", ""))
            raw_env = body.get("env") or {}
            if not isinstance(raw_env, dict):
                raise ValueError("'env' must be an object")
            guest_env = {str(k): str(v) for k, v in raw_env.items()}
        elif req_profile:
            prof = self.resolve_profile(req_profile)
            if prof is None:
                raise ValueError(f"Unknown profile: {req_profile}")
            profile_id = prof.id
            plugins = list(prof.plugins)
            sd_overlay = prof.sd_overlay
            fs_overlay = prof.fs_overlay
            plugin_log = prof.plugin_log
            guest_env = dict(prof.env)
        else:
            profile_id = self.opts.profile_id
            plugins = list(self.opts.plugins)
            sd_overlay = self.opts.sd_overlay
            fs_overlay = self.opts.fs_overlay
            plugin_log = self.opts.plugin_log
            guest_env = dict(self.opts.guest_env)

        err = validate_mount(plugins, sd_overlay, fs_overlay)
        if err:
            raise ValueError(err)
        if plugin_log:
            validate_remote_path(plugin_log)
        return BootOptions(
            profile_id=profile_id,
            plugins=plugins,
            lang=lang,
            sd_overlay=sd_overlay,
            fs_overlay=fs_overlay,
            plugin_log=plugin_log,
            guest_env=guest_env,
            strict_warmboot=self.opts.strict_warmboot,
            force_reset_nand=False,
        )

    def send_key(self, code: str, action: str = "click", hold_ms: int = 650) -> dict[str, Any]:
        return self._input.send_key(code=code, action=action, hold_ms=hold_ms)

    def send_dial(self, target: str = "wheel", delta: int = 1) -> dict[str, Any]:
        return self._input.send_dial(target=target, delta=delta)

    def send_touch(
        self, action: str = "tap", x: int = 0, y: int = 0, x2: int = 0, y2: int = 0, steps: int = 5
    ) -> dict[str, Any]:
        return self._input.send_touch(action=action, x=x, y=y, x2=x2, y2=y2, steps=steps)

    def update_sim(self, body: dict[str, Any]) -> dict[str, Any]:
        return self._input.update_sim(body)

    def device_sh(self, cmd: str, timeout: float = 15.0) -> dict[str, Any]:
        if not self.powered or not self.ready:
            raise RuntimeError("Device is offline or booting")
        return self._rpc.exec_sh(cmd, timeout=timeout)

    def device_put(self, remote: str, data: bytes, mode: str = "0644") -> dict[str, Any]:
        if not self.powered or not self.ready:
            raise RuntimeError("Device is offline or booting")
        res = self._rpc.put_file(remote, data, mode=mode)
        self._storage.sync_file_to_nand(remote, data)
        return res

    def device_get(self, remote: str) -> bytes:
        if not self.powered or not self.ready:
            raise RuntimeError("Device is offline or booting")
        return self._rpc.get_file(remote)

    def _capture_worker(self) -> None:
        while not self._stop_all:
            triggered = self._capture_ev.wait(timeout=2.0)
            self._capture_ev.clear()
            if self._stop_all:
                continue
            if not self._pipeline.has_target() or not self._qemu.is_alive():
                continue
            if triggered or self._pipeline.needs_boot_frame():
                self._pipeline.capture_once(self.scene)

    def _status_poller(self) -> None:
        while not self._stop_all:
            time.sleep(1.2)
            if self.ready and self._serial.is_connected():
                self._serial.send_cmd("LOG_STATUS")

    def refresh_plugin_log(self) -> None:
        if not self.ready or not self.opts.plugin_log or not self._serial.is_connected():
            return
        now = time.monotonic()
        if now - self._last_log_fetch < 1.2:
            return
        self._last_log_fetch = now
        with self._log_lock:
            self.plugin_log_lines.clear()
        self._serial.send_cmd(
            f"CAT_LOG {self.opts.plugin_log}",
            wait_prefix="SIM_PLUGIN_LOG_EOF",
            timeout=1.5,
        )

    def get_logs(self) -> dict[str, Any]:
        self.refresh_plugin_log()
        with self._log_lock:
            plines = list(self.plugin_log_lines)
        return {
            "plugin_log": plines,
            "harness_log": list(self.harness_log),
        }

    def get_frame_jpg(self) -> tuple[bytes, int]:
        return self._pipeline.get_jpeg(self.powered, self.scene)

    def get_frame_png(self, raw: bool = False) -> tuple[bytes, int]:
        return self._pipeline.get_png(self.powered, self.scene, raw=raw)

    def wait_stream_frame(self, last_seq: int, timeout: float = 1.0) -> tuple[bytes, int]:
        return self._pipeline.wait_next_jpeg(last_seq, self.powered, self.scene, timeout=timeout)

    def take_screenshot(self, out_dir: Path | None = None) -> dict[str, Any]:
        return self._storage.save_screenshot(self._pipeline.get_raw_bytes(), self.scene, out_dir=out_dir)

    def get_state(self) -> dict[str, Any]:
        box_c = round((1000.0 - self.temp_box_raw) * 0.105, 1)
        batt_c = round((self.temp_batt_f - 32.0) * 5.0 / 9.0, 1)
        metrics = self._pipeline.metrics()
        with self._lock:
            return {
                "powered": self.powered,
                "ready": self.ready,
                "booting": self.booting,
                "profile": self.opts.profile_id,
                "plugins": list(self.opts.plugins),
                "sd_overlay": self.opts.sd_overlay,
                "fs_overlay": self.opts.fs_overlay,
                "plugin_log": self.opts.plugin_log,
                "profiles": [
                    {"id": p.id, "label": p.label, "plugins": list(p.plugins)}
                    for p in self.profiles
                ],
                "lang": self.opts.lang,
                "scene": self.scene,
                "flipped": self.flipped,
                "rec": self.rec,
                "exp_mode": self.exp_mode,
                "temp_box_raw": self.temp_box_raw,
                "temp_batt_f": self.temp_batt_f,
                "temp_box_c": box_c,
                "temp_batt_c": batt_c,
                "frame_seq": metrics["frame_seq"],
                "fps": metrics["fps"],
                "capture_ms": metrics["capture_ms"],
                "guest_draw_ms": metrics["guest_draw_ms"],
                "input_to_frame_ms": metrics["input_to_frame_ms"],
                "ram_mode": metrics["ram_mode"],
                "log_status": dict(self.log_status),
            }


SimController = SimFacade
