"""Multi-camera Facade coordinating TargetRegistry, ResourceManager, QEMU, QMP, Storage, Capture, SerialBus, DeviceRpc, and InputBridge."""
from __future__ import annotations

from collections import OrderedDict, deque
import json
from pathlib import Path, PurePosixPath
import shutil
import threading
import time
from typing import Any, Callable

from scripts import liveview_compose as lvc

from .camera_isp import list_dcf_photos
from .camera_presets import EXP_MODE_TO_WIRE
from .camera_stack import FLASH_PULSE_SECONDS, SHUTTER_BLACKOUT_SECONDS, VirtualCameraStack
from .capture import FramePipeline
from .config import (
    ASSET_MIME,
    BootOptions,
    ProfileConfig,
    ROOT,
    normalize_plugin_list,
    validate_lang,
    validate_mount,
    validate_remote_path,
)
from .device_rpc import DeviceRpc
from .input_bridge import InputBridge
from .qemu import QemuProcess
from .qmp import QmpClient
from .resources import ResourceManager, validate_override_path
from .serial_bus import SerialBus
from .storage import StorageManager
from .target_base import CameraTargetAdapter, PreflightResult
from .targets import TargetRegistry


class SimFacade:
    def __init__(
        self,
        profiles: list[ProfileConfig],
        initial_opts: BootOptions,
        scene: str = "scenic",
        model: str = "zve10",
        registry: TargetRegistry | None = None,
        resource_manager: ResourceManager | None = None,
        resource_overrides: dict[str, str] | None = None,
        strict_preflight: bool = False,
        cmos_image: str = "",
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

        self._resource_manager = resource_manager or ResourceManager(root=ROOT)
        self._registry = registry or TargetRegistry(root=ROOT, resource_manager=self._resource_manager)
        self._resource_overrides: dict[str, str] = {
            str(k): validate_override_path(str(v))
            for k, v in (resource_overrides or {}).items()
            if v
        }
        self._strict_preflight = bool(strict_preflight)

        self.model_id: str = self._registry.resolve_id(model)
        self.target: TargetManifest = self._registry.get(self.model_id)
        self.adapter: CameraTargetAdapter = self._registry.create_adapter(
            self.model_id, overrides=self._resource_overrides
        )

        self.powered = True
        self.ready = False
        self.booting = True
        self.faulted = False
        self.fault_reason = ""
        self.preflight_result: PreflightResult = self.adapter.preflight(self._resource_overrides)
        self.preflight_ok: bool = self.preflight_result.ok
        self._preflight_cache: dict[tuple[str, tuple[tuple[str, str], ...]], tuple[float, PreflightResult]] = {}
        self._preflight_cache_ttl: float = 15.0
        self.log_status: dict[str, int] = {
            k: 0 for k in ("menu", "fn", "qn", "caut", "ufb", "init", "initdone", "wb", "pb")
        }

        self._lock = threading.RLock()
        self._lifecycle_lock = threading.RLock()
        self._log_lock = threading.Lock()
        self._pb_lock = threading.RLock()
        self._pb_state: dict[str, Any] = {"active": False, "index": 0, "total": 0, "path": ""}
        self._pb_lru: OrderedDict[tuple[str, int, int], bytes] = OrderedDict()
        self._capture_ev = threading.Event()
        self._stop_all = False
        self._gen = 0
        self._op_seq = 0
        self._boot_retries = 0
        self._boot_artifacts: dict[str, Any] = {}

        self.plugin_log_lines: deque[str] = deque(maxlen=300)
        self._last_log_fetch = 0.0
        self._log_fetch_inflight = False
        self._log_fetch_buf: list[str] | None = None
        self.harness_log: deque[str] = deque(maxlen=300)

        self._qmp = QmpClient(self.adapter.qmp_sock)
        self._qemu = self._build_qemu_process(self.adapter)
        self._storage = self._build_storage_manager(self.adapter)
        self._camera = VirtualCameraStack(
            model_code=self.target.model_code,
        )
        self._pipeline = FramePipeline(
            sources=self.adapter.create_frame_sources(self._qmp),
            width=self.adapter.display.width,
            height=self.adapter.display.height,
            pixel_format=self.adapter.display.pixel_format,
            ram_size=self.adapter.ram_size,
            camera_stack=self._camera,
        )
        self._serial = SerialBus(
            exception_policy=self.adapter.exception_policy,
            on_fault=self._on_firmware_fault,
            fault_patterns=self.adapter.fault_patterns,
        )
        self._rpc = DeviceRpc(self._serial)
        self._input = InputBridge(
            self._serial,
            self._pipeline,
            is_powered=lambda: self.powered,
            get_state=self.get_state,
            scene=scene,
            adapter_getter=lambda: self.adapter,
            is_faulted=lambda: self.faulted,
        )
        self._register_serial_handlers()
        self._camera.sync_sd_stats(self._storage.nand_dir)

        if cmos_image:
            self.set_cmos_image(path=cmos_image)

    def _merge_boot_artifacts(
        self,
        cpio_path: Path | None,
        boot_artifacts: dict[str, Any] | None,
        pf: PreflightResult,
    ) -> dict[str, Any]:
        artifacts = dict(boot_artifacts) if boot_artifacts is not None else dict(self._boot_artifacts)
        if cpio_path is not None:
            artifacts["cpio"] = cpio_path
        if not artifacts.get("qemu_bin") and pf.resolved.get("qemu_bin"):
            artifacts["qemu_bin"] = pf.resolved["qemu_bin"]
        if not artifacts.get("kernel_img") and pf.resolved.get("kernel_img"):
            artifacts["kernel_img"] = pf.resolved["kernel_img"]
        up_val = pf.resolved.get("upstream_dir") or pf.upstream_dir
        if not artifacts.get("upstream_dir") and up_val:
            artifacts["upstream_dir"] = up_val
        return artifacts

    def _build_qemu_process(self, adapter: CameraTargetAdapter) -> QemuProcess:
        def _cmd_builder(cpio: Path | None, nand: Path | None) -> list[str]:
            del nand
            artifacts = self._merge_boot_artifacts(cpio, None, self.preflight_result)
            return adapter.build_qemu_command(
                artifacts,
                qmp_sock=adapter.qmp_sock,
                ser_sock=adapter.ser_sock,
                shm_ram=adapter.shm_ram,
            )

        return QemuProcess(
            adapter.qmp_sock,
            adapter.ser_sock,
            adapter.shm_ram,
            stderr_log=adapter.stderr_log,
            command_builder=_cmd_builder,
        )

    def _build_storage_manager(self, adapter: CameraTargetAdapter) -> StorageManager:
        up_str = self.preflight_result.resolved.get("upstream_dir") or self.preflight_result.upstream_dir
        return StorageManager(
            nand_dir=adapter.nand_dir,
            work_dir=adapter.work_dir,
            upstream_dir=Path(up_str) if up_str else None,
            backup_bins=adapter.manifest.boot.get("backup_bins")
            if isinstance(adapter.manifest.boot.get("backup_bins"), dict)
            else None,
            kmods=adapter.manifest.boot.get("kmods")
            if isinstance(adapter.manifest.boot.get("kmods"), list)
            else None,
            patch_imdb_enabled=bool(adapter.manifest.boot.get("patch_imdb", True)),
            model_code=adapter.manifest.model_code,
        )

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
        self._serial.register_prefix("SIM_HARNESS_READY", self._on_harness_ready)
        self._serial.register_prefix("SIM_SHOOT_OPENED", self._on_shoot_opened)
        self._serial.register_prefix("SIM_LOG_STATUS ", self._on_log_status)
        self._serial.register_prefix("SIM_PLUGIN_LOG: ", self._on_plugin_log)
        self._serial.register_prefix("SIM_CAM_STATE ", self._on_cam_state)
        self._serial.register_prefix("SIM_CAM_EVENT ", self._on_cam_event)
        self._serial.register_prefix("SIM_PB_EVENT ", self._on_pb_event)
        self._serial.register_prefix("SIM_SD_EVENT ", self._on_sd_event)
        self._serial.register_prefix("SIM_REC_SET ", self._on_rec_set)
        self._serial.set_fallback(self._on_serial_fallback)

    def _on_firmware_fault(self, gen: int, reason: str) -> None:
        with self._lock:
            if gen != self._gen:
                return
            self.faulted = True
            self.fault_reason = reason
            self.ready = False
            self.booting = False
        self.harness_log.append(f"[sim] FirmwareFault ({self.model_id}): {reason}")
        # Halt QEMU asynchronously so we do not deadlock inside the serial reader thread
        threading.Thread(target=self._halt_on_fault, args=(gen,), daemon=True).start()

    def _halt_on_fault(self, expected_gen: int) -> None:
        with self._lifecycle_lock:
            with self._lock:
                if expected_gen != self._gen:
                    return
            self._qemu.stop()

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
        self._sync_camera_to_guest()
        return False

    def _on_shoot_opened(self, line: str, gen: int) -> bool:
        del gen
        with self._lock:
            self.ready = True
            self.booting = False
        self.harness_log.append(line)
        if (
            self.powered
            and not self.faulted
            and self._serial.is_connected()
            and self.target.generation == "gen1_astra"
            and self._input.still_movie_sq != "still"
        ):
            self._serial.send_cmd(f"SHOOTMODE {self._input.still_movie_sq}")
        self._capture_ev.set()
        return False

    def _on_log_status(self, line: str, gen: int) -> bool:
        del gen
        prev_pb = 0
        new_pb = 0
        with self._lock:
            prev_pb = self.log_status.get("pb", 0)
            for kv in line.split()[1:]:
                if "=" in kv:
                    k, v = kv.split("=", 1)
                    if k in self.log_status:
                        try:
                            self.log_status[k] = int(v)
                        except ValueError:
                            continue
            new_pb = self.log_status.get("pb", 0)
        with self._pb_lock:
            pb_active = bool(self._pb_state["active"])
        if prev_pb == 1 and new_pb == 0 and pb_active:
            self._clear_playback_bg()
        elif prev_pb == 0 and new_pb == 1 and not pb_active:
            self._fallback_open_latest_pb_photo()
        return False

    def _on_plugin_log(self, line: str, gen: int) -> bool:
        msg = line[16:]
        with self._log_lock:
            if gen != self._gen:
                return False
            if self._log_fetch_buf is not None:
                self._log_fetch_buf.append(msg)
                if len(self._log_fetch_buf) > 300:
                    del self._log_fetch_buf[:-300]
            else:
                self.plugin_log_lines.append(msg)
        return False

    @staticmethod
    def _parse_kv_tokens(tokens: list[str]) -> dict[str, str]:
        out: dict[str, str] = {}
        for tok in tokens:
            if "=" in tok:
                k, v = tok.split("=", 1)
                if k:
                    out[k] = v
        return out

    def _validate_sd_rel_path(self, raw_rel: str) -> tuple[str, Path] | None:
        clean = str(raw_rel or "").replace("\\", "/").strip()
        if not clean or clean == "-":
            return None
        clean = clean.lstrip("/")
        if clean.startswith("mnt/sd/"):
            clean = clean[len("mnt/sd/"):]
        if clean.startswith("./"):
            clean = clean[2:]
        if not clean or any(ch in clean for ch in ("\r", "\n", "\x00")):
            return None
        if ".." in PurePosixPath(clean).parts:
            return None
        sd_root = (self._storage.nand_dir / "sd").resolve()
        full = (sd_root / clean).resolve()
        if full == sd_root or sd_root not in full.parents:
            return None
        return clean, full

    def _invalidate_pb_lru(self, rel: str) -> None:
        with self._pb_lock:
            stale = [k for k in self._pb_lru if k[0] == rel]
            for k in stale:
                self._pb_lru.pop(k, None)

    def _clear_playback_bg(self) -> None:
        with self._pb_lock:
            was_active = bool(self._pb_state["active"])
            self._pb_state = {"active": False, "index": 0, "total": 0, "path": ""}
        if was_active or self._pipeline.has_playback_bg():
            self._pipeline.set_playback_bg(None, "", self.scene)

    def _blank_playback_rgb24(self) -> bytes:
        disp = self.adapter.display
        return b"\x00" * (disp.width * disp.height * 3)

    def _decode_and_cache_pb_photo(self, rel: str, full: Path) -> bytes | None:
        try:
            st = full.stat()
        except OSError:
            return None
        cache_key = (rel, st.st_mtime_ns, st.st_size)
        with self._pb_lock:
            cached = self._pb_lru.get(cache_key)
            if cached is not None:
                self._pb_lru.move_to_end(cache_key)
                return cached
        disp = self.adapter.display
        try:
            rgb24 = lvc.decode_photo_letterbox_rgb24(full, width=disp.width, height=disp.height)
        except Exception as exc:
            self.harness_log.append(f"[sim] playback decode warn ({rel}): {exc}")
            return None
        with self._pb_lock:
            self._pb_lru[cache_key] = rgb24
            while len(self._pb_lru) > 8:
                self._pb_lru.popitem(last=False)
        return rgb24

    def _fetch_and_apply_pb_photo(self, rel: str, full: Path, expected_path: str) -> None:
        if not (self.powered and self.ready and not self.faulted and self._serial.is_connected()):
            return
        try:
            data = self._rpc.get_file("/mnt/sd/" + rel, timeout=10.0)
            self._storage.sync_file_to_nand("/mnt/sd/" + rel, data)
        except Exception as exc:
            self.harness_log.append(f"[sim] playback fetch warn ({rel}): {exc}")
            return
        rgb24 = self._decode_and_cache_pb_photo(rel, full)
        if rgb24 is None:
            return
        with self._pb_lock:
            still_match = bool(self._pb_state["active"]) and self._pb_state["path"] == expected_path
        if still_match:
            self._pipeline.set_playback_bg(rgb24, rel, self.scene)

    def _fallback_open_latest_pb_photo(self) -> None:
        photos = list_dcf_photos(self._storage.nand_dir / "sd" / "DCIM")
        if not photos:
            with self._pb_lock:
                self._pb_state = {"active": True, "index": 0, "total": 0, "path": ""}
            self._pipeline.set_playback_bg(self._blank_playback_rgb24(), "empty", self.scene)
            return
        _fn, _num, folder, fname, full = photos[-1]
        rel = f"DCIM/{folder}/{fname}"
        with self._pb_lock:
            self._pb_state = {"active": True, "index": len(photos) - 1, "total": len(photos), "path": rel}
        rgb24 = self._decode_and_cache_pb_photo(rel, full)
        self._pipeline.set_playback_bg(rgb24 if rgb24 is not None else self._blank_playback_rgb24(), rel, self.scene)

    def _on_pb_event(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split()
        if len(parts) < 2:
            return False
        head = parts[1].strip().lower()
        if "=" in head:
            kv = self._parse_kv_tokens(parts[1:])
            active = kv.get("active", "0").strip().lower() not in ("0", "false")
        elif head == "close":
            active = False
            kv = self._parse_kv_tokens(parts[2:])
        elif head in ("open", "show"):
            active = True
            kv = self._parse_kv_tokens(parts[2:])
        else:
            return False

        if not active:
            self._clear_playback_bg()
            return False

        try:
            idx = max(0, int(kv.get("idx", kv.get("index", "0"))))
        except ValueError:
            idx = 0
        try:
            total = max(0, int(kv.get("total", "0")))
        except ValueError:
            total = 0
        raw_path = kv.get("path", "-")
        validated = self._validate_sd_rel_path(raw_path)

        if validated is None or total == 0:
            with self._pb_lock:
                self._pb_state = {"active": True, "index": idx, "total": total, "path": ""}
            self._pipeline.set_playback_bg(self._blank_playback_rgb24(), "empty", self.scene)
            return False

        rel, full = validated
        with self._pb_lock:
            self._pb_state = {"active": True, "index": idx, "total": total, "path": rel}
        if full.is_file():
            rgb24 = self._decode_and_cache_pb_photo(rel, full)
            self._pipeline.set_playback_bg(
                rgb24 if rgb24 is not None else self._blank_playback_rgb24(),
                rel,
                self.scene,
            )
        else:
            self._pipeline.set_playback_bg(self._blank_playback_rgb24(), rel, self.scene)
            threading.Thread(
                target=self._fetch_and_apply_pb_photo,
                args=(rel, full, rel),
                daemon=True,
            ).start()
        return False

    def _clear_sd_dcim(self) -> None:
        sd_root = (self._storage.nand_dir / "sd").resolve()
        dcim_root = (sd_root / "DCIM").resolve()
        if sd_root not in dcim_root.parents:
            return
        if dcim_root.exists():
            def _make_writable_and_retry(func: Callable[..., Any], path_str: str, _exc: Any) -> None:
                p = Path(path_str)
                try:
                    p.parent.chmod(0o755)
                except OSError:
                    pass
                try:
                    p.chmod(0o755 if p.is_dir() else 0o644)
                except OSError:
                    pass
                func(path_str)

            for child in list(dcim_root.iterdir()):
                try:
                    if child.is_dir() and not child.is_symlink():
                        shutil.rmtree(child, onerror=_make_writable_and_retry)
                    else:
                        try:
                            child.chmod(0o644)
                        except OSError:
                            pass
                        child.unlink(missing_ok=True)
                except OSError:
                    pass
        else:
            dcim_root.mkdir(parents=True, exist_ok=True)
        with self._pb_lock:
            self._pb_lru.clear()
        self._clear_playback_bg()
        self._camera.sync_sd_stats(self._storage.nand_dir)
        self.harness_log.append("[sim] SD formatted: cleared DCIM/")

    def _on_sd_event(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split(maxsplit=2)
        if len(parts) < 2:
            return False
        op = parts[1].strip().lower()
        if op == "format":
            self._clear_sd_dcim()
            return False
        if len(parts) < 3:
            return False
        validated = self._validate_sd_rel_path(parts[2])
        if validated is None:
            return False
        rel, full = validated
        if op == "remove":
            try:
                if full.is_file() or full.is_symlink():
                    try:
                        full.chmod(0o644)
                    except OSError:
                        pass
                    full.unlink()
            except OSError:
                pass
            self._invalidate_pb_lru(rel)
            self._camera.sync_sd_stats(self._storage.nand_dir)
        elif op == "add":
            self._invalidate_pb_lru(rel)
            self._camera.sync_sd_stats(self._storage.nand_dir)
        return False

    def _on_rec_set(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split()
        if len(parts) < 2:
            return False
        try:
            self._input.rec = 1 if int(parts[1]) != 0 else 0
        except ValueError:
            pass
        return False

    def _sync_input_exp_mode(self) -> None:
        self._input.exp_mode = EXP_MODE_TO_WIRE.get(self._camera.exp_mode, 1)
        if not self.target.capabilities.mode_dial:
            self._input.mode_dial = self._camera.exp_mode

    def _on_cam_state(self, line: str, gen: int) -> bool:
        del gen
        kv = self._parse_kv_tokens(line.split()[1:])
        try:
            # Mirror guest state without echoing a redundant CAM_SET back.
            changed = self._camera.apply_guest_cam_state(kv)
            if "exp_mode" in kv:
                self._sync_input_exp_mode()
            if changed:
                self._pipeline.recompose(self.scene)
        except ValueError:
            pass
        return False

    def _on_cam_event(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split()
        if len(parts) < 2:
            return False
        event = parts[1].strip().lower()
        kv = self._parse_kv_tokens(parts[2:])
        if event == "af_lock":
            patch: dict[str, Any] = {"af_locked": kv.get("locked", "1").strip().lower() not in ("0", "false")}
            if "focus_dist_cm" in kv:
                try:
                    patch["focus_dist_cm"] = int(kv["focus_dist_cm"])
                except ValueError:
                    pass
            try:
                self._camera.update(patch)
                self._pipeline.recompose(self.scene)
            except ValueError:
                pass
        elif event == "zoom":
            if "focal_x10" in kv:
                try:
                    self._camera.update({"focal_x10": int(kv["focal_x10"])})
                    self._pipeline.recompose(self.scene)
                except ValueError:
                    pass
        elif event == "flash":
            if kv.get("fired", "1") != "0":
                self._camera.trigger_flash("fire")
                self._schedule_transient_recompose()
        elif event == "cleaning":
            raw_state = kv.get("state") or (parts[2].strip().lower() if len(parts) >= 3 and "=" not in parts[2] else "running")
            self._camera.set_cleaning_state(raw_state)
            self.harness_log.append(f"[sim] sensor cleaning: {raw_state}")
        elif event == "capture":
            # Run asynchronously so we never block the serial reader thread during DeviceRpc.put_file
            threading.Thread(target=self._handle_guest_capture_event, args=(kv,), daemon=True).start()
        return False

    def _handle_guest_capture_event(self, kv: dict[str, str]) -> None:
        patch: dict[str, Any] = {}
        for k in ("focal_x10", "aperture_x10", "shutter_num", "shutter_den", "iso"):
            if k in kv:
                try:
                    patch[k] = int(kv[k])
                except ValueError:
                    pass
        if patch:
            try:
                self._camera.update(patch)
            except ValueError:
                pass
        force_flash: bool | None = None
        if "flash_fired" in kv:
            raw_ff = kv["flash_fired"].strip()
            if raw_ff == "-1":
                force_flash = None
            else:
                force_flash = raw_ff != "0"
        try:
            res = self.capture_still(force_flash=force_flash, from_guest=True)
            if (
                force_flash is None
                and res.get("flash_fired")
                and self.powered
                and not self.faulted
                and self._serial.is_connected()
            ):
                self._serial.send_cmd("CAM_FLASH fire")
            self.harness_log.append(
                f"[sim] guest shutter capture -> {res.get('file')} (flash={res.get('flash_fired')})"
            )
        except Exception as exc:
            self.harness_log.append(f"[sim] guest shutter capture warn: {exc}")

    def _on_serial_fallback(self, line: str, gen: int) -> bool:
        fault_reason = self.adapter.check_fault_line(line)
        if fault_reason and gen == self._gen:
            self._on_firmware_fault(gen, fault_reason)
            return True
        if self.adapter.exception_policy == "auto_escape":
            if self.booting and ("Internal error: Oops:" in line or "Attempted to kill init!" in line) and gen == self._gen:
                if self._boot_retries < 20 and self._storage.last_cpio is not None:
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
            self._launch_qemu(cpio, sync_persist=False)

    def _sync_camera_to_guest(self) -> None:
        if self.powered and not self.faulted and self._serial.is_connected():
            cmd = self._camera.build_cam_set_cmd()
            if cmd:
                self._serial.send_cmd(cmd)
            if self.target.generation == "gen1_astra":
                self._serial.send_cmd(f"SET_TEMP {self._input.temp_box_raw} {self._input.temp_batt_f}")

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

    def _invalidate_preflight_cache(self, target_id: str | None = None) -> None:
        with self._lock:
            if target_id is None:
                self._preflight_cache.clear()
            else:
                stale = [k for k in self._preflight_cache if k[0] == target_id]
                for k in stale:
                    self._preflight_cache.pop(k, None)

    def _get_cached_preflight(
        self, manifest: Any, overrides: dict[str, str] | None = None
    ) -> PreflightResult:
        ov_key = tuple(sorted((overrides or {}).items()))
        cache_key = (manifest.id, ov_key)
        now = time.monotonic()
        with self._lock:
            entry = self._preflight_cache.get(cache_key)
            if entry is not None and (now - entry[0]) < self._preflight_cache_ttl:
                return entry[1]
        pf = self._resource_manager.preflight(manifest, overrides=overrides)
        with self._lock:
            self._preflight_cache[cache_key] = (now, pf)
        return pf

    def _refresh_preflight(self) -> PreflightResult:
        pf = self.adapter.preflight(self._resource_overrides)
        ov_key = tuple(sorted(self._resource_overrides.items()))
        now = time.monotonic()
        with self._lock:
            self.preflight_result = pf
            self.preflight_ok = pf.ok
            self._preflight_cache[(self.model_id, ov_key)] = (now, pf)
        return pf

    def start(self) -> None:
        threading.Thread(target=self._capture_worker, daemon=True).start()
        threading.Thread(target=self._status_poller, daemon=True).start()
        pf = self._refresh_preflight()
        if not pf.ok:
            with self._lock:
                self.ready = False
                self.booting = False
            self.harness_log.append(
                f"[sim] preflight failed for {self.model_id}: {len(pf.missing)} missing resource(s)"
            )
            for item in pf.missing:
                self.harness_log.append(f"[sim] missing: {item}")
            return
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
            self.faulted = False
            self.fault_reason = ""
            self._input.reset_volatile()
            self.log_status = {k: 0 for k in self.log_status}
        if clear_logs:
            with self._log_lock:
                self.plugin_log_lines.clear()
                self._log_fetch_buf = None
                self._log_fetch_inflight = False
                self._last_log_fetch = 0.0
        self._clear_playback_bg()
        self._camera.sync_sd_stats(self._storage.nand_dir)
        self._pipeline.reset_capture_state()

    def _stop_qemu(self, sync_persist: bool = True) -> None:
        with self._lifecycle_lock:
            if (
                sync_persist
                and self.target.capabilities.persistent_nand
                and self._qemu.is_alive()
                and self._serial.is_connected()
            ):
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
            self.adapter.on_qemu_stopped()

    def _launch_qemu(
        self,
        cpio_path: Path | None,
        boot_artifacts: dict[str, Any] | None = None,
        sync_persist: bool = True,
    ) -> None:
        with self._lifecycle_lock:
            pf = self._refresh_preflight()
            if not pf.ok:
                with self._lock:
                    self.ready = False
                    self.booting = False
                self.harness_log.append(f"[sim] cannot launch {self.model_id}: preflight failed ({pf.error})")
                return
            self._stop_qemu(sync_persist=sync_persist)
            self._reset_runtime_state(clear_logs=False)
            with self._lock:
                gen = self._gen
            artifacts = self._merge_boot_artifacts(cpio_path, boot_artifacts, pf)
            self._boot_artifacts = artifacts

            cmd = self.adapter.build_qemu_command(
                artifacts,
                qmp_sock=self.adapter.qmp_sock,
                ser_sock=self.adapter.ser_sock,
                shm_ram=self.adapter.shm_ram,
            )
            proc = self._qemu.start(cpio_path, cmd=cmd)
            self.adapter.on_qemu_started(proc, artifacts)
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

            pf = self._refresh_preflight()
            if not pf.ok:
                with self._lock:
                    self.ready = False
                    self.booting = False
                self.harness_log.append(f"[sim] preflight failed for {self.model_id}: {pf.error}")
                return
            try:
                artifacts = self.adapter.prepare_boot(opts, self._storage, pf, force_reset_nand=force_reset_nand)
                self._camera.sync_sd_stats(self._storage.nand_dir)
            except FileNotFoundError as exc:
                self._refresh_preflight()
                with self._lock:
                    self.preflight_ok = False
                    self.ready = False
                    self.booting = False
                self.harness_log.append(f"[sim] staging resource missing: {exc}")
                return
            with self._lock:
                if self._stop_all or not self.powered:
                    return
                if expected_op_seq is not None and expected_op_seq != self._op_seq:
                    return
            self._launch_qemu(artifacts.get("cpio"), boot_artifacts=artifacts)

    def _begin_async_boot(self, label: str, fn: Callable[[int], None]) -> int:
        with self._lock:
            self._op_seq += 1
            self.powered = True
            self.ready = False
            self.booting = True
            self.faulted = False
            self.fault_reason = ""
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
            self._invalidate_preflight_cache()
            self.harness_log.append(
                f"[sim] staging model={self.model_id} profile={opts.profile_id} "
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
            "model": self.model_id,
            "profile": opts.profile_id,
            "plugins": list(opts.plugins),
        }

    def list_targets(self) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for m in self._registry.list_targets():
            overrides = self._resource_overrides if m.id == self.model_id else None
            pf = self._get_cached_preflight(m, overrides=overrides)
            out.append(
                {
                    "id": m.id,
                    "name": m.name,
                    "model_code": m.model_code,
                    "generation": m.generation,
                    "soc": m.soc,
                    "arch": m.arch,
                    "firmware": m.firmware,
                    "aliases": list(m.aliases),
                    "active": m.id == self.model_id,
                    "preflight_ok": pf.ok,
                    "missing_count": len(pf.missing),
                    "faulted": self.faulted if m.id == self.model_id else False,
                    "capabilities": m.capabilities.to_dict(),
                    "display": m.display.to_dict(),
                }
            )
        return out

    def get_target_schema(self, target_id: str | None = None) -> dict[str, Any]:
        if target_id:
            adapter = self._registry.create_adapter(target_id)
            pf = adapter.preflight()
            schema = adapter.get_body_schema()
        else:
            adapter = self.adapter
            pf = self._refresh_preflight()
            schema = adapter.get_body_schema(overrides=self._resource_overrides)
        schema["preflight_ok"] = pf.ok
        schema["preflight"] = pf.to_dict()
        return schema

    def switch_target(
        self,
        target_id: str,
        lang: str | None = None,
        auto_boot: bool = True,
    ) -> dict[str, Any]:
        resolved_id = self._registry.resolve_id(target_id)
        if lang is not None:
            validate_lang(lang)

        with self._lifecycle_lock:
            with self._lock:
                self._op_seq += 1
            self._stop_qemu(sync_persist=True)
            self._invalidate_preflight_cache()

            new_target = self._registry.get(resolved_id)
            new_adapter = self._registry.create_adapter(resolved_id)
            pf = new_adapter.preflight()

            with self._lock:
                self.model_id = resolved_id
                self.target = new_target
                self.adapter = new_adapter
                self._resource_overrides = {}
                self._boot_artifacts = {}
                self.preflight_result = pf
                self.preflight_ok = pf.ok
                self.faulted = False
                self.fault_reason = ""
                self.ready = False
                self.booting = bool(auto_boot and self.powered and pf.ok)
                if lang is not None:
                    self.opts.lang = lang

            self._qmp = QmpClient(new_adapter.qmp_sock)
            self._qemu = self._build_qemu_process(new_adapter)
            self._storage = self._build_storage_manager(new_adapter)
            self._camera.set_target_context(
                model_code=new_target.model_code,
            )
            self._camera.sync_sd_stats(self._storage.nand_dir)
            self._clear_playback_bg()
            self._pipeline.set_sources(
                sources=new_adapter.create_frame_sources(self._qmp),
                width=new_adapter.display.width,
                height=new_adapter.display.height,
                pixel_format=new_adapter.display.pixel_format,
                ram_size=new_adapter.ram_size,
            )
            self._serial.set_exception_policy(
                new_adapter.exception_policy,
                on_fault=self._on_firmware_fault,
                fault_patterns=new_adapter.fault_patterns,
            )
            self._input.reset_volatile()
            self.harness_log.append(
                f"[sim] switched target -> {resolved_id} ({new_target.generation}, preflight_ok={pf.ok})"
            )

            if auto_boot and self.powered and pf.ok:
                self._begin_async_boot(
                    "switch_target",
                    lambda op_seq: self.reload(self.opts, expected_op_seq=op_seq),
                )
            else:
                with self._lock:
                    self.booting = False
                    self.ready = False
                self._pipeline.reset_to_black(powered=False)

        return {
            "ok": True,
            "model": self.model_id,
            "name": self.target.name,
            "generation": self.target.generation,
            "preflight_ok": pf.ok,
            "preflight": pf.to_dict(),
        }

    def run_doctor(self, target_id: str | None = None) -> dict[str, Any]:
        if target_id and target_id.lower() != "all":
            manifests = [self._registry.get(target_id)]
            self._invalidate_preflight_cache(manifests[0].id)
        else:
            manifests = self._registry.list_targets()
            self._invalidate_preflight_cache()
        ov_by_target = {self.model_id: self._resource_overrides} if self._resource_overrides else {}
        summary = self._resource_manager.export_summary(manifests, overrides_by_target=ov_by_target)
        summary["active"] = self.model_id
        return summary

    def resolve_target_asset(self, target_id: str, filename: str) -> tuple[Path, str]:
        if not filename or "/" in filename or "\\" in filename or filename in (".", ".."):
            raise FileNotFoundError("Invalid asset filename")
        manifest = self._registry.get(target_id)
        overrides = self._resource_manager.get_target_overrides(manifest.id)
        if manifest.id == self.model_id:
            overrides.update(self._resource_overrides)

        cand: Path | None = None
        if filename == "override_top" and overrides.get("body_top_image"):
            cand = Path(validate_override_path(overrides["body_top_image"])).resolve()
        elif filename == "override_rear" and overrides.get("body_rear_image"):
            cand = Path(validate_override_path(overrides["body_rear_image"])).resolve()
        else:
            search_dirs: list[Path] = []
            if manifest.target_dir is not None:
                search_dirs.append((manifest.target_dir / "assets").resolve())
                search_dirs.append(manifest.target_dir.resolve())
            search_dirs.append((ROOT / "web" / "assets").resolve())
            for base in search_dirs:
                p = (base / filename).resolve()
                if p.parent == base and p.is_file():
                    cand = p
                    break

        if cand is None or not cand.is_file():
            raise FileNotFoundError(f"Target asset not found: {target_id}/{filename}")
        ctype = ASSET_MIME.get(cand.suffix.lower())
        if not ctype:
            raise FileNotFoundError(f"Unsupported asset MIME type: {cand.suffix}")
        return cand, ctype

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
            self._clear_playback_bg()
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
                self.faulted = False
                self.fault_reason = ""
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
            self._clear_playback_bg()
            self._camera.reset()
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
            self._camera.sync_sd_stats(self._storage.nand_dir)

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

    def set_mode_dial(self, mode: str | int) -> dict[str, Any]:
        return self._input.set_mode_dial(mode)

    def set_still_movie_sq(self, mode: str | int) -> dict[str, Any]:
        return self._input.set_still_movie_sq(mode)

    def sd_action(self, action: str = "status", image_path: str | None = None) -> dict[str, Any]:
        res = self.adapter.sd_action(action=action, image_path=image_path, qmp=self._qmp, serial=self._serial)
        if res.get("ok") and "inserted" in res:
            self._input.sd_inserted = bool(res["inserted"])
        return res

    def set_cmos_image(
        self,
        data: bytes | None = None,
        path: str | None = None,
        clear: bool = False,
    ) -> dict[str, Any]:
        disp = self.adapter.display
        if clear or (data is None and not path):
            self._pipeline.set_custom_cmos(None, scene=self.scene)
            res = self.adapter.set_cmos_image(None, width=disp.width, height=disp.height)
            res["active"] = False
            return res
        raw_bytes = data
        if raw_bytes is None and path:
            clean = validate_override_path(path)
            p = Path(clean)
            if not p.is_file():
                raise FileNotFoundError(f"CMOS image not found: {clean}")
            raw_bytes = p.read_bytes()
        assert raw_bytes is not None
        rgb24 = lvc.decode_image_to_rgb24(raw_bytes, width=disp.width, height=disp.height)
        self._pipeline.set_custom_cmos(rgb24, scene=self.scene)
        res = self.adapter.set_cmos_image(rgb24, width=disp.width, height=disp.height)
        res["active"] = True
        return res

    def update_sim(self, body: dict[str, Any]) -> dict[str, Any]:
        if "exp_mode" in body and self.powered and not self.faulted:
            _state, changed = self._camera.update({"exp_mode": body["exp_mode"]})
            self._sync_input_exp_mode()
            merged = dict(body)
            merged["exp_mode"] = self._input.exp_mode
            if changed and self._serial.is_connected():
                cmd = self._camera.build_cam_set_cmd(changed)
                if cmd:
                    self._serial.send_cmd(cmd)
            self._pipeline.recompose(self.scene)
            return self._input.update_sim(merged)
        return self._input.update_sim(body)

    def _schedule_transient_recompose(self) -> None:
        self._pipeline.recompose(self.scene)
        delay = max(FLASH_PULSE_SECONDS, SHUTTER_BLACKOUT_SECONDS) + 0.05

        def _recover() -> None:
            if self._stop_all:
                return
            self._pipeline.recompose(self.scene)
            # Emit a rapid second frame (~80ms later) so Chromium's MJPEG parser
            # immediately commits and paints the recovered frame instead of holding blackout.
            follow = threading.Timer(0.08, self._recover_followup)
            follow.daemon = True
            follow.start()

        timer = threading.Timer(delay, _recover)
        timer.daemon = True
        timer.start()

    def _recover_followup(self) -> None:
        if not self._stop_all:
            self._pipeline.recompose(self.scene)

    def get_camera(self) -> dict[str, Any]:
        return {
            "ok": True,
            "camera": self._camera.get_state(),
            "presets": self._camera.get_presets(),
        }

    def update_camera(self, patch: dict[str, Any]) -> dict[str, Any]:
        state, changed = self._camera.update(patch)
        if "exp_mode" in changed:
            self._sync_input_exp_mode()
        if changed and self.powered and not self.faulted and self._serial.is_connected():
            cmd = self._camera.build_cam_set_cmd(changed)
            if cmd:
                self._serial.send_cmd(cmd)
            if "exp_mode" in changed:
                self._serial.send_cmd(f"SET_EXP_MODE {self._input.exp_mode}")
        self._pipeline.recompose(self.scene)
        return {"ok": True, "camera": state}

    def capture_still(self, force_flash: bool | None = None, from_guest: bool = False) -> dict[str, Any]:
        rgb24, w, h = self._pipeline.get_source_rgb24(self.scene)
        res = self._camera.capture_still(
            rgb24,
            w,
            h,
            nand_dir=self._storage.nand_dir,
            model_code=self.target.model_code,
            force_flash=force_flash,
        )
        jpg_bytes = res.pop("jpeg_bytes")
        guest_synced = False
        if self.powered and self.ready and not self.faulted and self._serial.is_connected():
            try:
                self._rpc.put_file(res["guest_path"], jpg_bytes, mode="0644")
                guest_synced = True
                self._serial.send_cmd("SD_RESCAN")
                if not from_guest:
                    self._serial.send_cmd(f"CAM_SHOT_SYNC flash_fired={1 if res['flash_fired'] else 0}")
            except Exception as exc:
                self.harness_log.append(f"[sim] capture guest push skipped: {exc}")
        res["guest_synced"] = guest_synced
        self._schedule_transient_recompose()
        return res

    def list_sd_photos(self) -> dict[str, Any]:
        photos = []
        for idx, (_fn, _num, folder, fname, path) in enumerate(list_dcf_photos(self._storage.nand_dir / "sd" / "DCIM")):
            try:
                st = path.stat()
                size = st.st_size
                mtime = int(st.st_mtime)
            except OSError:
                continue
            rel = f"DCIM/{folder}/{fname}"
            photos.append(
                {
                    "index": idx,
                    "folder": folder,
                    "file": fname,
                    "path": rel,
                    "guest_path": f"/mnt/sd/{rel}",
                    "size": size,
                    "mtime": mtime,
                }
            )
        return {"ok": True, "count": len(photos), "photos": photos}

    def trigger_flash(self, action: str = "test") -> dict[str, Any]:
        res = self._camera.trigger_flash(action=action)
        act = str(action or "test").strip().lower()
        if self.powered and not self.faulted and self._serial.is_connected():
            self._serial.send_cmd(f"CAM_FLASH {act}")
        if res.get("flash_fired"):
            self._schedule_transient_recompose()
        return res

    def set_camera_lut(self, body: dict[str, Any]) -> dict[str, Any]:
        clear = bool(body.get("clear", False))
        path = str(body["path"]) if body.get("path") else None
        cube_text = str(body["cube_text"]) if body.get("cube_text") else None
        strength = float(body["strength"]) if ("strength" in body and body["strength"] is not None) else None
        name = str(body.get("name", ""))
        if path:
            path = validate_override_path(path)
        state = self._camera.set_lut(
            path=path,
            cube_text=cube_text,
            clear=clear,
            strength=strength,
            name=name,
        )
        self._pipeline.recompose(self.scene)
        return {"ok": True, "camera": state}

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
            triggered = self._capture_ev.wait(timeout=0.5)
            self._capture_ev.clear()
            if self._stop_all:
                continue
            if not self._pipeline.has_target() or not self._qemu.is_alive():
                continue
            if triggered or self._pipeline.needs_boot_frame() or self.target.generation != "gen1_astra":
                self._pipeline.capture_once(self.scene)

    def _status_poller(self) -> None:
        while not self._stop_all:
            time.sleep(2.5)
            if self.ready and self._serial.is_connected() and self.target.generation == "gen1_astra":
                self._serial.send_cmd("LOG_STATUS")

    def refresh_plugin_log(self, blocking: bool = False) -> None:
        if not self.ready or not self.opts.plugin_log or not self._serial.is_connected():
            return
        now = time.monotonic()
        with self._log_lock:
            if self._log_fetch_inflight or (now - self._last_log_fetch < 2.5):
                return
            self._last_log_fetch = now
            self._log_fetch_inflight = True
            self._log_fetch_buf = []
            log_path = self.opts.plugin_log
            expected_gen = self._gen

        def _fetch() -> None:
            try:
                ack = self._serial.send_cmd(
                    f"CAT_LOG {log_path}",
                    wait_prefix="SIM_PLUGIN_LOG_EOF",
                    timeout=0.5,
                )
                with self._log_lock:
                    if ack is not None and self._gen == expected_gen and self._log_fetch_buf is not None:
                        self.plugin_log_lines = deque(self._log_fetch_buf, maxlen=300)
            finally:
                with self._log_lock:
                    if self._gen == expected_gen:
                        self._log_fetch_buf = None
                        self._log_fetch_inflight = False

        if blocking:
            _fetch()
        else:
            threading.Thread(target=_fetch, daemon=True).start()

    def get_logs(self) -> dict[str, Any]:
        self.refresh_plugin_log(blocking=False)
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
        bg_rgb24, source_key, is_playback = self._pipeline.get_effective_backdrop(self.scene)
        return self._storage.save_screenshot(
            self._pipeline.get_raw_bytes(),
            self.scene,
            out_dir=out_dir,
            frame=self._pipeline.get_latest_frame(),
            camera_stack=self._camera,
            bg_rgb24=bg_rgb24,
            source_key=source_key,
            bypass_isp=is_playback,
        )

    def get_state(self) -> dict[str, Any]:
        box_c = round((1000.0 - self.temp_box_raw) * 0.105, 1)
        batt_c = round((self.temp_batt_f - 32.0) * 5.0 / 9.0, 1)
        metrics = self._pipeline.metrics()
        with self._lock:
            pf_dict = self.preflight_result.to_dict()
            return {
                "model": self.model_id,
                "target_name": self.target.name,
                "model_code": self.target.model_code,
                "generation": self.target.generation,
                "soc": self.target.soc,
                "arch": self.target.arch,
                "firmware": self.target.firmware,
                "powered": self.powered,
                "ready": self.ready,
                "booting": self.booting,
                "preflight_ok": self.preflight_ok,
                "missing_resources": list(self.preflight_result.missing),
                "preflight": pf_dict,
                "faulted": self.faulted,
                "fault_reason": self.fault_reason,
                "capabilities": self.target.capabilities.to_dict(),
                "display": self.target.display.to_dict(),
                "mode_dial": self._input.mode_dial,
                "still_movie_sq": self._input.still_movie_sq,
                "sd_inserted": self._input.sd_inserted,
                "custom_cmos": self._pipeline.has_custom_cmos(),
                "extra": self.adapter.get_extra_state(),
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
                "playback": dict(self._pb_state),
                "camera_summary": self._camera.get_summary(),
            }
