"""Host Virtual Camera & Software ISP Stack Facade."""
from __future__ import annotations

from collections import OrderedDict
import io
import math
from pathlib import Path
import threading
import time
from typing import Any

from PIL import Image

from .camera_isp import (
    CubeLut3D,
    apply_zoom_crop,
    build_exif_bytes,
    list_dcf_photos,
    measure_luma_rgb24,
    next_dsc_location,
    parse_cube_lut,
    run_isp_pipeline,
    wb_gains_from_params,
)
from .camera_presets import (
    APERTURE_STEPS,
    ASPECT_RATIOS,
    ASPECT_TO_WIRE,
    BASE_SCENE_EV100,
    CREATIVE_STYLES,
    CS_FW_TO_STYLE,
    DRO_LEVEL_GRADING,
    EXP_MODES,
    EXP_MODE_TO_WIRE,
    FLASH_MODES,
    FLASH_MODE_TO_WIRE,
    FLASH_POWERS,
    FLASH_PULSE_SECONDS,
    FLASH_RECYCLE_SECONDS,
    FLASH_SYNC_MAX_DEN,
    FOCUS_MODES,
    FOCUS_MODE_TO_WIRE,
    FW_TO_METERING,
    FW_TO_WB_MODE,
    ISO_STEPS,
    LENS_PRESETS,
    LensSpec,
    METERING_MODES,
    METERING_TO_FW,
    PICTURE_PROFILES,
    PP_TO_WIRE,
    SHUTTER_BLACKOUT_SECONDS,
    SHUTTER_STEPS,
    STYLE_TO_CS_FW,
    STYLE_TO_WIRE,
    SUBJECT_PLANE_M,
    TARGET_MID_LUMA,
    WB_MODES,
    WB_MODE_KELVIN,
    WB_MODE_TO_FW,
    WB_MODE_TO_WIRE,
    WIRE_TO_ASPECT,
    WIRE_TO_EXP_MODE,
    WIRE_TO_FLASH_MODE,
    WIRE_TO_FOCUS_MODE,
    WIRE_TO_PP,
    WIRE_TO_STYLE,
    WIRE_TO_WB_MODE,
    clamp_f,
    clamp_i,
    format_shutter,
    parse_enum_value,
    parse_shutter_str,
    snap_aperture,
    snap_iso,
    snap_shutter,
)

__all__ = [
    "APERTURE_STEPS",
    "ASPECT_RATIOS",
    "CREATIVE_STYLES",
    "CubeLut3D",
    "EXP_MODES",
    "FLASH_MODES",
    "FLASH_POWERS",
    "FLASH_PULSE_SECONDS",
    "FLASH_RECYCLE_SECONDS",
    "FOCUS_MODES",
    "ISO_STEPS",
    "LENS_PRESETS",
    "LensSpec",
    "METERING_MODES",
    "PICTURE_PROFILES",
    "SHUTTER_BLACKOUT_SECONDS",
    "SHUTTER_STEPS",
    "VirtualCameraStack",
    "WB_MODES",
    "format_shutter",
    "parse_cube_lut",
    "parse_shutter_str",
    "wb_gains_from_params",
]

_CLEANING_CODE_TO_STATE: dict[int, str] = {
    0: "idle",
    1: "ready",
    2: "running",
    3: "done",
}

_WIRE_INT_KEYS: tuple[str, ...] = (
    "exp_mode",
    "iso",
    "shutter_num",
    "shutter_den",
    "aperture_x10",
    "ev_x10",
    "wb_mode",
    "wb_fw",
    "wb_kelvin",
    "wb_ab",
    "wb_gm",
    "style",
    "cs",
    "pp",
    "flash_mode",
    "flash_comp_x10",
    "focal_x10",
    "focus_mode",
    "focus_dist_cm",
    "metering",
    "af_area",
    "drive",
    "dro",
    "silent",
    "ss_still",
    "ss_movie",
    "audio_lvl",
    "aspect",
    "touch_x",
    "touch_y",
    "cleaning",
)

_RESET_CHANGED_KEYS: set[str] = {
    "exp_mode",
    "iso",
    "shutter_num",
    "shutter_den",
    "aperture_x10",
    "ev_comp",
    "wb_mode",
    "wb_fw",
    "wb_kelvin",
    "wb_ab",
    "wb_gm",
    "creative_style",
    "picture_profile",
    "flash_mode",
    "flash_comp",
    "focal_mm",
    "focus_mode",
    "focus_dist_m",
    "metering",
    "aspect_ratio",
}

_WIRE_KEY_MAP: dict[str, str] = {
    "ev_comp": "ev_x10",
    "creative_style": "style",
    "picture_profile": "pp",
    "flash_comp": "flash_comp_x10",
    "focal_mm": "focal_x10",
    "focus_dist_m": "focus_dist_cm",
    "aspect_ratio": "aspect",
    "metering": "metering",
    "dro_level": "dro",
    "silent_shoot": "silent",
    "steadyshot_still": "ss_still",
    "steadyshot_movie": "ss_movie",
    "audio_rec_level": "audio_lvl",
    "drive_mode": "drive",
    "af_area": "af_area",
}

_GRADING_BOUNDS: tuple[tuple[str, int, int], ...] = (
    ("contrast", -9, 9),
    ("saturation", -9, 9),
    ("highlights", -9, 9),
    ("shadows", -9, 9),
    ("fade", 0, 9),
    ("sharpness", -5, 5),
    ("grain", 0, 5),
)


class VirtualCameraStack:
    """Thread-safe virtual camera state, AE solver, flash timing, ISP & EXIF still capture."""

    def __init__(self, model_code: str = "ILCE-ZV-E10", crop_factor: float = 1.5) -> None:
        self._lock = threading.RLock()
        self._model_code = model_code
        self._crop_factor = float(crop_factor)
        self._lut: CubeLut3D | None = None
        self._lv_cache: OrderedDict[tuple[Any, ...], bytes] = OrderedDict()
        self._state_version = 1

        self._flash_pulse_start_ts = 0.0
        self._blackout_start_ts = 0.0

        self.shot_count = 0
        self.last_shot_file = ""
        self.last_shot_path = ""

        self._init_defaults_locked()

    def _init_defaults_locked(self) -> None:
        self.exp_mode: str = "P"
        self.iso: int = 0
        self.effective_iso: int = 100
        self.shutter_num: int = 1
        self.shutter_den: int = 125
        self.effective_shutter_num: int = 1
        self.effective_shutter_den: int = 125
        self.aperture_x10: int = 35
        self.effective_aperture_x10: int = 35
        self.ev_comp: float = 0.0
        self.metering: str = "multi"
        self.measured_luma: float = TARGET_MID_LUMA
        self.scene_ev100: float = BASE_SCENE_EV100
        self.exposure_ev_shift: float = 0.0

        self.lens_preset: str = "sel1650"
        self.focal_mm: float = LENS_PRESETS[self.lens_preset].default_focal_mm
        self.focus_mode: str = "af-s"
        self.focus_dist_m: float = SUBJECT_PLANE_M
        self.af_locked: bool = False
        self.af_point: list[float] = [0.5, 0.5]

        self.flash_mode: str = "auto"
        self.flash_comp: float = 0.0
        self.flash_power: str = "auto"
        self.flash_hss: bool = False
        self.flash_fired_count: int = 0
        self.last_flash_ts: float = 0.0

        self.wb_mode: str = "auto"
        self.wb_fw: int = WB_MODE_TO_FW["auto"]
        self.wb_kelvin: int = 5500
        self.wb_ab: int = 0
        self.wb_gm: int = 0

        self.creative_style: str = "std"
        self.picture_profile: str = "off"
        self.contrast: int = 0
        self.saturation: int = 0
        self.highlights: int = 0
        self.shadows: int = 0
        self.fade: int = 0
        self.sharpness: int = 0
        self.grain: int = 0
        self.aspect_ratio: str = "3:2"
        self.af_area: int = 1
        self.drive_mode: int = 0
        self.dro_level: int = 0
        self.silent_shoot: bool = False
        self.steadyshot_still: int = 1
        self.steadyshot_movie: int = 1
        self.audio_rec_level: int = 26
        self.cleaning_state: str = "idle"
        self.lut_strength: float = 1.0
        self._lut = None

        self._state_version += 1
        self._lv_cache.clear()

    def set_target_context(self, model_code: str | None = None, crop_factor: float | None = None) -> None:
        with self._lock:
            if model_code:
                self._model_code = model_code
            if crop_factor is not None:
                self._crop_factor = float(crop_factor)
            self._lv_cache.clear()

    def sync_sd_stats(self, nand_dir: Path) -> dict[str, Any]:
        """Recover shot_count and last_shot_file/path from <nand_dir>/sd/DCIM/."""
        photos = list_dcf_photos(Path(nand_dir) / "sd" / "DCIM")
        with self._lock:
            self.shot_count = len(photos)
            if photos:
                _fn, _num, _folder, fname, path = photos[-1]
                self.last_shot_file = fname
                self.last_shot_path = str(path)
            else:
                self.last_shot_file = ""
                self.last_shot_path = ""
            return {
                "shot_count": self.shot_count,
                "last_shot_file": self.last_shot_file,
                "last_shot_path": self.last_shot_path,
            }

    def reset(self) -> dict[str, Any]:
        with self._lock:
            self._init_defaults_locked()
            return self.get_state()

    def _current_lens_locked(self) -> LensSpec:
        return LENS_PRESETS.get(self.lens_preset, LENS_PRESETS["sel1650"])

    def is_flash_ready(self, now: float | None = None) -> bool:
        t = time.monotonic() if now is None else now
        with self._lock:
            return self.last_flash_ts <= 0.0 or (t - self.last_flash_ts) >= FLASH_RECYCLE_SECONDS

    def flash_recycle_remaining(self, now: float | None = None) -> float:
        t = time.monotonic() if now is None else now
        with self._lock:
            if self.last_flash_ts <= 0.0:
                return 0.0
            return round(max(0.0, FLASH_RECYCLE_SECONDS - (t - self.last_flash_ts)), 3)

    def get_transient_effect(self, now: float | None = None) -> tuple[float, float, int]:
        """Return (flash_pulse_strength, blackout_strength, cache_bucket)."""
        t = time.monotonic() if now is None else now
        with self._lock:
            fp_dt = t - self._flash_pulse_start_ts if self._flash_pulse_start_ts > 0.0 else 99.0
            bo_dt = t - self._blackout_start_ts if (not self.silent_shoot and self._blackout_start_ts > 0.0) else 99.0
        flash_s = max(0.0, 1.0 - (fp_dt / FLASH_PULSE_SECONDS)) ** 1.4 if 0.0 <= fp_dt < FLASH_PULSE_SECONDS else 0.0
        blackout_s = max(0.0, 1.0 - (bo_dt / SHUTTER_BLACKOUT_SECONDS)) if 0.0 <= bo_dt < SHUTTER_BLACKOUT_SECONDS else 0.0
        if flash_s <= 0.01 and blackout_s <= 0.01:
            return 0.0, 0.0, 0
        bucket = (int(round(flash_s * 10.0)) << 4) | int(round(blackout_s * 10.0))
        return flash_s, blackout_s, max(1, bucket)

    def has_active_transient(self, now: float | None = None) -> bool:
        return self.get_transient_effect(now=now)[2] != 0

    def liveview_cache_token(self) -> tuple[Any, ...]:
        _, _, pulse_bucket = self.get_transient_effect()
        with self._lock:
            return (self._state_version, pulse_bucket)

    # ------------------------------------------------------------------
    # Auto-Exposure Solver
    # ------------------------------------------------------------------

    def measure_luma(self, rgb24: bytes, width: int, height: int) -> float:
        with self._lock:
            metering = self.metering
            af_x, af_y = self.af_point[0], self.af_point[1]
        return measure_luma_rgb24(rgb24, width, height, metering, af_x, af_y)

    def solve_exposure(
        self,
        measured_luma: float | None = None,
        flash_active: bool = False,
    ) -> dict[str, Any]:
        """Compute effective ISO, shutter, aperture, and image exposure shift (EV)."""
        with self._lock:
            luma = self.measured_luma if measured_luma is None else clamp_f(measured_luma, 0.01, 1.0)
            self.measured_luma = luma
            lens = self._current_lens_locked()
            open_ap = lens.open_aperture_at(self.focal_mm)
            min_ap = lens.min_ap_x10

            scene_ev100 = BASE_SCENE_EV100 + math.log2(max(luma, 0.01) / TARGET_MID_LUMA)
            self.scene_ev100 = round(scene_ev100, 2)

            min_shutter_s = (1.0 / FLASH_SYNC_MAX_DEN) if (flash_active and not self.flash_hss) else (1.0 / 4000.0)
            max_shutter_s = 30.0
            handheld_s = min(1.0 / 60.0, 1.0 / max(30.0, self.focal_mm * 1.5))
            mode = self.exp_mode
            ev_comp = self.ev_comp
            target_cam_ev100 = scene_ev100 - ev_comp

            def _cam_ev100(ap_x10: int, sh_s: float, iso_v: int) -> float:
                n = ap_x10 / 10.0
                return math.log2((n * n) / max(1e-6, sh_s)) - math.log2(max(40, iso_v) / 100.0)

            if mode == "M":
                eff_ap = snap_aperture(self.aperture_x10, open_ap, min_ap)
                eff_num, eff_den = snap_shutter(
                    self.shutter_num / max(1, self.shutter_den),
                    min_s=min_shutter_s,
                    max_s=max_shutter_s,
                )
                eff_sh_s = eff_num / eff_den
                if self.iso == 0:
                    req_iso = 100.0 * (((eff_ap / 10.0) ** 2) / eff_sh_s) / (2.0 ** target_cam_ev100)
                    eff_iso = snap_iso(clamp_f(req_iso, 40.0, 102400.0))
                else:
                    eff_iso = clamp_i(self.iso, 40, 102400)
            elif mode == "A":
                eff_ap = snap_aperture(self.aperture_x10, open_ap, min_ap)
                n2 = (eff_ap / 10.0) ** 2
                if self.iso == 0:
                    eff_iso = 100
                    req_t = n2 / (2.0 ** target_cam_ev100)
                    if req_t > handheld_s:
                        eff_iso = snap_iso(clamp_f(100.0 * (req_t / handheld_s), 40.0, 102400.0))
                        req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                else:
                    eff_iso = clamp_i(self.iso, 40, 102400)
                    req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                eff_num, eff_den = snap_shutter(req_t, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den
            elif mode == "S":
                eff_num, eff_den = snap_shutter(
                    self.shutter_num / max(1, self.shutter_den),
                    min_s=min_shutter_s,
                    max_s=max_shutter_s,
                )
                eff_sh_s = eff_num / eff_den
                if self.iso == 0:
                    eff_iso = 100
                    req_n = math.sqrt(max(0.01, eff_sh_s * (2.0 ** target_cam_ev100)))
                    if req_n * 10.0 < open_ap:
                        eff_ap = open_ap
                        req_iso = 100.0 * (((eff_ap / 10.0) ** 2) / eff_sh_s) / (2.0 ** target_cam_ev100)
                        eff_iso = snap_iso(clamp_f(req_iso, 40.0, 102400.0))
                    else:
                        eff_ap = snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
                else:
                    eff_iso = clamp_i(self.iso, 40, 102400)
                    req_n = math.sqrt(max(0.01, eff_sh_s * (2.0 ** target_cam_ev100) * (eff_iso / 100.0)))
                    eff_ap = snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
            else:
                eff_iso = 100 if self.iso == 0 else clamp_i(self.iso, 40, 102400)
                prog_ev = target_cam_ev100 + math.log2(eff_iso / 100.0)
                if prog_ev <= 9.0:
                    eff_ap = open_ap
                elif prog_ev >= 14.0:
                    eff_ap = snap_aperture(min(min_ap, 110), open_ap, min_ap)
                else:
                    ap_f = (open_ap / 10.0) * (2.0 ** (((prog_ev - 9.0) / 5.0) * 1.1))
                    eff_ap = snap_aperture(int(round(ap_f * 10.0)), open_ap, min_ap)
                n2 = (eff_ap / 10.0) ** 2
                req_t = n2 / (2.0 ** prog_ev)
                if self.iso == 0 and req_t > handheld_s:
                    eff_ap = open_ap
                    n2 = (eff_ap / 10.0) ** 2
                    eff_iso = snap_iso(clamp_f(100.0 * (n2 / handheld_s) / (2.0 ** target_cam_ev100), 40.0, 102400.0))
                    req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                if req_t < min_shutter_s:
                    req_n = math.sqrt(max(0.01, min_shutter_s * (2.0 ** target_cam_ev100) * (eff_iso / 100.0)))
                    eff_ap = snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
                    req_t = ((eff_ap / 10.0) ** 2) / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                eff_num, eff_den = snap_shutter(req_t, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den

            ev_shift = scene_ev100 - _cam_ev100(eff_ap, eff_sh_s, eff_iso)
            if mode != "M" and abs(ev_shift - ev_comp) < 0.35:
                ev_shift = ev_comp

            ev_shift = clamp_f(ev_shift, -5.5, 5.5)
            self.effective_iso = eff_iso
            self.effective_shutter_num = eff_num
            self.effective_shutter_den = eff_den
            self.effective_aperture_x10 = eff_ap
            self.exposure_ev_shift = round(ev_shift, 3)

            return {
                "effective_iso": eff_iso,
                "effective_shutter_num": eff_num,
                "effective_shutter_den": eff_den,
                "effective_aperture_x10": eff_ap,
                "ev_shift": ev_shift,
                "scene_ev100": scene_ev100,
            }

    # ------------------------------------------------------------------
    # Flash Logic
    # ------------------------------------------------------------------

    def should_fire_flash(self, measured_luma: float | None = None, force: bool | None = None) -> bool:
        if force is not None:
            return bool(force)
        with self._lock:
            if self.silent_shoot:
                return False
            mode = self.flash_mode
            ready = self.is_flash_ready()
            luma = self.measured_luma if measured_luma is None else measured_luma
            eff_iso = self.effective_iso
        if not ready or mode == "off":
            return False
        if mode in ("fill", "slow", "rear", "wireless"):
            return True
        return mode == "auto" and (luma < 0.35 or eff_iso >= 1600)

    def set_cleaning_state(self, state: str | int) -> str:
        with self._lock:
            if isinstance(state, int) or (isinstance(state, str) and state.strip().isdigit()):
                mapped = _CLEANING_CODE_TO_STATE.get(int(state), "idle")
            else:
                norm = str(state).strip().lower()
                if norm in ("start", "running", "in_exec"):
                    mapped = "running"
                elif norm in ("done", "complete", "comp_ok"):
                    mapped = "done"
                elif norm in ("ready",):
                    mapped = "ready"
                else:
                    mapped = "idle"
            self.cleaning_state = mapped
            return mapped

    def trigger_flash(self, action: str = "test") -> dict[str, Any]:
        act = str(action or "test").strip().lower()
        now = time.monotonic()
        with self._lock:
            if act == "charge":
                self.last_flash_ts = 0.0
                return {"ok": True, "flash_fired": False, "flash_ready": True, "camera": self.get_state()}
            if act not in ("test", "fire"):
                raise ValueError(f"Unsupported flash action: {action!r} (expected 'test', 'fire', or 'charge')")
            self.last_flash_ts = now
            self._flash_pulse_start_ts = now
            self.flash_fired_count += 1
            return {"ok": True, "flash_fired": True, "camera": self.get_state()}

    # ------------------------------------------------------------------
    # Parameter Updates, LUT Loading & Guest Wire Sync
    # ------------------------------------------------------------------

    def update(self, patch: dict[str, Any]) -> tuple[dict[str, Any], set[str]]:
        """Apply partial camera settings update; return (full_state, changed_keys)."""
        if not isinstance(patch, dict):
            raise ValueError("Camera update payload must be an object")
        changed: set[str] = set()
        with self._lock:
            if patch.get("reset"):
                self._init_defaults_locked()
                return self.get_state(), set(_RESET_CHANGED_KEYS)

            if "lens_preset" in patch:
                lp = parse_enum_value(patch["lens_preset"], tuple(LENS_PRESETS), None, "lens_preset")
                if lp != self.lens_preset:
                    self.lens_preset = lp
                    lens = LENS_PRESETS[lp]
                    self.focal_mm = clamp_f(self.focal_mm, lens.min_focal_mm, lens.max_focal_mm)
                    open_ap = lens.open_aperture_at(self.focal_mm)
                    self.aperture_x10 = clamp_i(self.aperture_x10, open_ap, lens.min_ap_x10)
                    changed.update({"lens_preset", "focal_mm", "aperture_x10"})

            lens = self._current_lens_locked()

            if "exp_mode" in patch:
                self.exp_mode = parse_enum_value(patch["exp_mode"], EXP_MODES, WIRE_TO_EXP_MODE, "exp_mode", upper=True)
                changed.add("exp_mode")

            if "iso" in patch:
                raw_iso = patch["iso"]
                val_iso = 0 if (isinstance(raw_iso, str) and raw_iso.strip().upper() == "AUTO") else int(raw_iso)
                self.iso = 0 if val_iso <= 0 else clamp_i(val_iso, 40, 102400)
                changed.add("iso")

            if "shutter" in patch or "shutter_str" in patch:
                self.shutter_num, self.shutter_den = parse_shutter_str(
                    str(patch.get("shutter", patch.get("shutter_str", "1/125")))
                )
                changed.update({"shutter_num", "shutter_den"})
            else:
                if "shutter_num" in patch:
                    self.shutter_num = clamp_i(int(patch["shutter_num"]), 1, 300)
                    changed.add("shutter_num")
                if "shutter_den" in patch:
                    self.shutter_den = clamp_i(int(patch["shutter_den"]), 1, 4000)
                    changed.add("shutter_den")
                if "shutter_num" in changed or "shutter_den" in changed:
                    secs = clamp_f(self.shutter_num / max(1, self.shutter_den), 1.0 / 4000.0, 30.0)
                    self.shutter_num, self.shutter_den = snap_shutter(secs)

            if "focal_mm" in patch or "focal_x10" in patch:
                fm = float(patch["focal_mm"]) if "focal_mm" in patch else float(patch["focal_x10"]) / 10.0
                self.focal_mm = round(clamp_f(fm, lens.min_focal_mm, lens.max_focal_mm), 1)
                open_ap = lens.open_aperture_at(self.focal_mm)
                if self.aperture_x10 < open_ap:
                    self.aperture_x10 = open_ap
                    changed.add("aperture_x10")
                changed.add("focal_mm")

            if "aperture_x10" in patch or "f_number" in patch:
                ap_v = int(round(float(patch["f_number"]) * 10.0)) if "f_number" in patch else int(patch["aperture_x10"])
                self.aperture_x10 = clamp_i(ap_v, lens.open_aperture_at(self.focal_mm), lens.min_ap_x10)
                changed.add("aperture_x10")

            if "ev_comp" in patch or "ev_x10" in patch:
                ev = float(patch["ev_comp"]) if "ev_comp" in patch else float(patch["ev_x10"]) / 10.0
                self.ev_comp = round(clamp_f(ev, -5.0, 5.0), 2)
                changed.add("ev_comp")

            if "metering" in patch:
                self.metering = parse_enum_value(patch["metering"], METERING_MODES, FW_TO_METERING, "metering")
                changed.add("metering")

            if "focus_mode" in patch:
                self.focus_mode = parse_enum_value(patch["focus_mode"], FOCUS_MODES, WIRE_TO_FOCUS_MODE, "focus_mode")
                changed.add("focus_mode")

            if "focus_dist_m" in patch or "focus_dist_cm" in patch:
                raw_d = patch["focus_dist_m"] if "focus_dist_m" in patch else float(patch["focus_dist_cm"]) / 100.0
                if isinstance(raw_d, str) and raw_d.strip().lower() in ("inf", "infinity"):
                    d_val = 100.0
                else:
                    d_val = float(raw_d)
                    if math.isinf(d_val):
                        d_val = 100.0
                self.focus_dist_m = round(clamp_f(d_val, 0.25, 100.0), 2)
                changed.add("focus_dist_m")

            if "af_locked" in patch:
                self.af_locked = bool(patch["af_locked"])
                changed.add("af_locked")

            if "af_point" in patch:
                pt = patch["af_point"]
                if not isinstance(pt, (list, tuple)) or len(pt) != 2:
                    raise ValueError("af_point must be a 2-element [x, y] list")
                self.af_point = [round(clamp_f(float(pt[0]), 0.0, 1.0), 3), round(clamp_f(float(pt[1]), 0.0, 1.0), 3)]
                changed.add("af_point")

            if "flash_mode" in patch:
                self.flash_mode = parse_enum_value(patch["flash_mode"], FLASH_MODES, WIRE_TO_FLASH_MODE, "flash_mode")
                changed.add("flash_mode")

            if "flash_comp" in patch or "flash_comp_x10" in patch:
                fc = float(patch["flash_comp"]) if "flash_comp" in patch else float(patch["flash_comp_x10"]) / 10.0
                self.flash_comp = round(clamp_f(fc, -3.0, 3.0), 2)
                changed.add("flash_comp")

            if "flash_power" in patch:
                self.flash_power = parse_enum_value(patch["flash_power"], FLASH_POWERS, None, "flash_power")
                changed.add("flash_power")

            if "flash_hss" in patch:
                self.flash_hss = bool(patch["flash_hss"])
                changed.add("flash_hss")

            wb_mode_explicit = "wb_mode" in patch
            wb_fw_explicit = "wb_fw" in patch
            wb_kelvin_explicit = "wb_kelvin" in patch
            if wb_fw_explicit:
                fw_code = int(patch["wb_fw"])
                mapped_wb = FW_TO_WB_MODE.get(fw_code)
                if mapped_wb is None:
                    raise ValueError(f"Invalid wb_fw: {patch['wb_fw']!r}")
                self.wb_fw = fw_code
                self.wb_mode = mapped_wb
                if not wb_kelvin_explicit and mapped_wb in WB_MODE_KELVIN and mapped_wb not in ("custom", "ctemp"):
                    self.wb_kelvin = WB_MODE_KELVIN[mapped_wb]
                    changed.add("wb_kelvin")
                changed.update({"wb_mode", "wb_fw"})
            elif wb_mode_explicit:
                wbm = parse_enum_value(patch["wb_mode"], WB_MODES, WIRE_TO_WB_MODE, "wb_mode")
                self.wb_mode = wbm
                self.wb_fw = WB_MODE_TO_FW.get(wbm, 0x01)
                if not wb_kelvin_explicit and wbm in WB_MODE_KELVIN and wbm not in ("custom", "ctemp"):
                    self.wb_kelvin = WB_MODE_KELVIN[wbm]
                    changed.add("wb_kelvin")
                changed.update({"wb_mode", "wb_fw"})

            if wb_kelvin_explicit:
                self.wb_kelvin = clamp_i(int(round(float(patch["wb_kelvin"]))), 2500, 9900)
                if not wb_mode_explicit and not wb_fw_explicit:
                    self.wb_mode = "custom"
                    self.wb_fw = WB_MODE_TO_FW["custom"]
                    changed.update({"wb_mode", "wb_fw"})
                changed.add("wb_kelvin")

            if "wb_ab" in patch:
                self.wb_ab = clamp_i(int(round(float(patch["wb_ab"]))), -9, 9)
                changed.add("wb_ab")

            if "wb_gm" in patch:
                self.wb_gm = clamp_i(int(round(float(patch["wb_gm"]))), -9, 9)
                changed.add("wb_gm")

            if "cs" in patch:
                cs_code = int(patch["cs"])
                mapped_cs = CS_FW_TO_STYLE.get(cs_code)
                if mapped_cs is None:
                    raise ValueError(f"Invalid cs: {patch['cs']!r}")
                self.creative_style = mapped_cs
                changed.add("creative_style")
            elif "creative_style" in patch or "style" in patch:
                raw_st = patch.get("creative_style", patch.get("style"))
                self.creative_style = parse_enum_value(raw_st, CREATIVE_STYLES, WIRE_TO_STYLE, "creative_style")
                changed.add("creative_style")

            if "picture_profile" in patch or "pp" in patch:
                raw_pp = patch.get("picture_profile", patch.get("pp"))
                self.picture_profile = parse_enum_value(raw_pp, PICTURE_PROFILES, WIRE_TO_PP, "picture_profile")
                changed.add("picture_profile")

            for key, lo, hi in _GRADING_BOUNDS:
                if key in patch:
                    setattr(self, key, clamp_i(int(round(float(patch[key]))), lo, hi))
                    changed.add(key)

            if "aspect_ratio" in patch or "aspect" in patch:
                raw_ar = patch.get("aspect_ratio", patch.get("aspect"))
                ar = parse_enum_value(raw_ar, ASPECT_RATIOS, WIRE_TO_ASPECT, "aspect_ratio")
                self.aspect_ratio = ar
                changed.add("aspect_ratio")

            if "af_area" in patch:
                self.af_area = clamp_i(int(patch["af_area"]), 0, 15)
                changed.add("af_area")

            if "drive_mode" in patch or "drive" in patch:
                self.drive_mode = clamp_i(int(patch.get("drive_mode", patch.get("drive"))), 0, 15)
                changed.add("drive_mode")

            if "dro_level" in patch or "dro" in patch:
                self.dro_level = clamp_i(int(patch.get("dro_level", patch.get("dro"))), 0, 13)
                changed.add("dro_level")

            if "silent_shoot" in patch or "silent" in patch:
                raw_sil = patch.get("silent_shoot", patch.get("silent"))
                if isinstance(raw_sil, str):
                    self.silent_shoot = raw_sil.strip().lower() not in ("", "0", "false", "off", "no")
                else:
                    self.silent_shoot = bool(raw_sil)
                changed.add("silent_shoot")

            if "steadyshot_still" in patch or "ss_still" in patch:
                self.steadyshot_still = clamp_i(int(patch.get("steadyshot_still", patch.get("ss_still"))), 0, 2)
                changed.add("steadyshot_still")

            if "steadyshot_movie" in patch or "ss_movie" in patch:
                self.steadyshot_movie = clamp_i(int(patch.get("steadyshot_movie", patch.get("ss_movie"))), 0, 2)
                changed.add("steadyshot_movie")

            if "audio_rec_level" in patch or "audio_lvl" in patch:
                self.audio_rec_level = clamp_i(int(patch.get("audio_rec_level", patch.get("audio_lvl"))), 0, 31)
                changed.add("audio_rec_level")

            if "cleaning" in patch:
                raw_cl = patch["cleaning"]
                if isinstance(raw_cl, int) or (isinstance(raw_cl, str) and raw_cl.strip().isdigit()):
                    self.cleaning_state = _CLEANING_CODE_TO_STATE.get(int(raw_cl), "idle")
                else:
                    self.cleaning_state = str(raw_cl).strip().lower() or "idle"
                changed.add("cleaning")

            if "lut_strength" in patch:
                self.lut_strength = round(clamp_f(float(patch["lut_strength"]), 0.0, 2.0), 3)
                changed.add("lut_strength")

            if changed:
                self._state_version += 1
                self._lv_cache.clear()
                self.solve_exposure(self.measured_luma, flash_active=self.flash_mode not in ("off", "auto"))

            return self.get_state(), changed

    def set_lut(
        self,
        *,
        path: str | None = None,
        cube_text: str | None = None,
        clear: bool = False,
        strength: float | None = None,
        name: str = "",
    ) -> dict[str, Any]:
        with self._lock:
            dirty = False
            if clear:
                self._lut = None
                dirty = True
            if cube_text is not None and cube_text.strip():
                self._lut = parse_cube_lut(cube_text, name=name)
                dirty = True
            elif path is not None and path.strip():
                p = Path(path.strip()).expanduser().resolve()
                if not p.is_file():
                    raise FileNotFoundError(f"LUT file not found: {p}")
                if p.stat().st_size > 16 * 1024 * 1024:
                    raise ValueError("LUT file too large (>16 MiB)")
                text = p.read_text(encoding="utf-8", errors="replace")
                self._lut = parse_cube_lut(text, name=name or p.stem, path=str(p))
                dirty = True
            if strength is not None:
                self.lut_strength = round(clamp_f(float(strength), 0.0, 2.0), 3)
                dirty = True
            if dirty:
                self._state_version += 1
                self._lv_cache.clear()
            return self.get_state()

    def build_cam_set_cmd(self, keys: set[str] | None = None) -> str:
        """Build guest wire command `CAM_SET k=v ...` matching guest sim_cam_stack.h."""
        with self._lock:
            lens = self._current_lens_locked()
            all_kv: dict[str, int] = {
                "exp_mode": EXP_MODE_TO_WIRE.get(self.exp_mode, 1),
                "iso": self.iso,
                "shutter_num": self.shutter_num,
                "shutter_den": self.shutter_den,
                "aperture_x10": self.aperture_x10,
                "ev_x10": int(round(self.ev_comp * 10.0)),
                "wb_mode": WB_MODE_TO_WIRE.get(self.wb_mode, 0),
                "wb_fw": self.wb_fw,
                "wb_kelvin": self.wb_kelvin,
                "wb_ab": self.wb_ab,
                "wb_gm": self.wb_gm,
                "style": STYLE_TO_WIRE.get(self.creative_style, 1),
                "cs": STYLE_TO_CS_FW.get(self.creative_style, 1),
                "pp": PP_TO_WIRE.get(self.picture_profile, 0),
                "flash_mode": FLASH_MODE_TO_WIRE.get(self.flash_mode, 1),
                "flash_comp_x10": int(round(self.flash_comp * 10.0)),
                "min_focal": int(round(lens.min_focal_mm * 10.0)),
                "max_focal": int(round(lens.max_focal_mm * 10.0)),
                "open_ap": int(lens.open_aperture_at(self.focal_mm) * 10),
                "min_ap": int(lens.min_ap_x10 * 10),
                "focal_x10": int(round(self.focal_mm * 10.0)),
                "focus_mode": FOCUS_MODE_TO_WIRE.get(self.focus_mode, 0),
                "focus_dist_cm": int(round(self.focus_dist_m * 100.0)),
                "metering": METERING_TO_FW.get(self.metering, 1),
                "aspect": ASPECT_TO_WIRE.get(self.aspect_ratio, 1),
                "af_area": self.af_area,
                "drive": self.drive_mode,
                "dro": self.dro_level,
                "silent": 1 if self.silent_shoot else 0,
                "ss_still": self.steadyshot_still,
                "ss_movie": self.steadyshot_movie,
                "audio_lvl": self.audio_rec_level,
            }
        if keys is not None:
            wire_keys = {_WIRE_KEY_MAP.get(k, k) for k in keys}
            if "wb_mode" in keys or "wb_fw" in keys:
                wire_keys.update({"wb_mode", "wb_fw"})
            if "creative_style" in keys or "style" in keys or "cs" in keys:
                wire_keys.update({"style", "cs"})
            if "lens_preset" in keys:
                wire_keys.update({"min_focal", "max_focal", "open_ap", "min_ap", "focal_x10", "aperture_x10"})
            elif "focal_mm" in keys or "focal_x10" in keys:
                wire_keys.add("open_ap")
            pairs = [f"{k}={v}" for k, v in all_kv.items() if k in wire_keys]
        else:
            pairs = [f"{k}={v}" for k, v in all_kv.items()]
        return ("CAM_SET " + " ".join(pairs)) if pairs else ""

    def apply_guest_cam_state(self, kv: dict[str, str]) -> bool:
        """Update host mirror state from guest `SIM_CAM_STATE ...` line."""
        patch: dict[str, Any] = {}
        for k in _WIRE_INT_KEYS:
            if k in kv:
                try:
                    patch[k] = int(kv[k])
                except ValueError:
                    if k in ("wb_fw", "cs", "metering", "aspect", "af_area", "drive", "dro", "silent", "ss_still", "ss_movie", "audio_lvl", "touch_x", "touch_y", "cleaning"):
                        continue
                    patch[k] = kv[k]
        # Prefer explicit Sony FW enum keys when present and valid; ignore unknown additive codes cleanly.
        if "wb_fw" in patch and patch["wb_fw"] not in FW_TO_WB_MODE:
            patch.pop("wb_fw")
        if "cs" in patch and patch["cs"] not in CS_FW_TO_STYLE:
            patch.pop("cs")
        if "metering" in patch and patch["metering"] not in FW_TO_METERING:
            patch.pop("metering")
        if "aspect" in patch and patch["aspect"] not in WIRE_TO_ASPECT:
            patch.pop("aspect")
        if "touch_x" in patch or "touch_y" in patch:
            tx = patch.pop("touch_x", None)
            ty = patch.pop("touch_y", None)
            with self._lock:
                cur_x, cur_y = self.af_point[0], self.af_point[1]
            nx = clamp_f(float(tx) / 639.0, 0.0, 1.0) if tx is not None else cur_x
            ny = clamp_f(float(ty) / 479.0, 0.0, 1.0) if ty is not None else cur_y
            patch["af_point"] = [nx, ny]
        flash_changed = False
        if "flash_ready" in kv:
            try:
                ready_val = int(kv["flash_ready"]) != 0
            except ValueError:
                ready_val = kv["flash_ready"].strip().lower() not in ("0", "false")
            now = time.monotonic()
            with self._lock:
                cur_ready = self.last_flash_ts <= 0.0 or (now - self.last_flash_ts) >= FLASH_RECYCLE_SECONDS
                if ready_val and not cur_ready:
                    self.last_flash_ts = 0.0
                    flash_changed = True
                elif not ready_val and cur_ready:
                    self.last_flash_ts = now
                    flash_changed = True
        if not patch:
            return flash_changed
        _, changed = self.update(patch)
        return bool(changed) or flash_changed

    # ------------------------------------------------------------------
    # State Serialization
    # ------------------------------------------------------------------

    def get_state(self) -> dict[str, Any]:
        now = time.monotonic()
        with self._lock:
            lens = self._current_lens_locked()
            return {
                "exp_mode": self.exp_mode,
                "iso": self.iso,
                "effective_iso": self.effective_iso,
                "shutter_num": self.shutter_num,
                "shutter_den": self.shutter_den,
                "shutter_str": format_shutter(self.shutter_num, self.shutter_den),
                "effective_shutter_num": self.effective_shutter_num,
                "effective_shutter_den": self.effective_shutter_den,
                "effective_shutter_str": format_shutter(self.effective_shutter_num, self.effective_shutter_den),
                "aperture_x10": self.aperture_x10,
                "effective_aperture_x10": self.effective_aperture_x10,
                "f_number": round(self.effective_aperture_x10 / 10.0, 1),
                "ev_comp": self.ev_comp,
                "metering": self.metering,
                "measured_luma": round(self.measured_luma, 3),
                "scene_ev100": self.scene_ev100,
                "exposure_ev_shift": self.exposure_ev_shift,
                "lens_preset": self.lens_preset,
                "lens_name": lens.name,
                "focal_mm": self.focal_mm,
                "min_focal_mm": lens.min_focal_mm,
                "max_focal_mm": lens.max_focal_mm,
                "open_aperture_x10": lens.open_aperture_at(self.focal_mm),
                "min_aperture_x10": lens.min_ap_x10,
                "focus_mode": self.focus_mode,
                "focus_dist_m": self.focus_dist_m,
                "af_locked": self.af_locked,
                "af_point": list(self.af_point),
                "flash_mode": self.flash_mode,
                "flash_comp": self.flash_comp,
                "flash_power": self.flash_power,
                "flash_hss": self.flash_hss,
                "flash_ready": self.is_flash_ready(now),
                "flash_recycle_remaining_s": self.flash_recycle_remaining(now),
                "flash_fired_count": self.flash_fired_count,
                "last_flash_ts": round(self.last_flash_ts, 3),
                "wb_mode": self.wb_mode,
                "wb_fw": self.wb_fw,
                "wb_kelvin": self.wb_kelvin,
                "wb_ab": self.wb_ab,
                "wb_gm": self.wb_gm,
                "creative_style": self.creative_style,
                "picture_profile": self.picture_profile,
                "contrast": self.contrast,
                "saturation": self.saturation,
                "highlights": self.highlights,
                "shadows": self.shadows,
                "fade": self.fade,
                "sharpness": self.sharpness,
                "grain": self.grain,
                "aspect_ratio": self.aspect_ratio,
                "af_area": self.af_area,
                "drive_mode": self.drive_mode,
                "dro_level": self.dro_level,
                "silent_shoot": self.silent_shoot,
                "steadyshot_still": self.steadyshot_still,
                "steadyshot_movie": self.steadyshot_movie,
                "audio_rec_level": self.audio_rec_level,
                "cleaning_state": self.cleaning_state,
                "lut_active": self._lut is not None,
                "lut_name": self._lut.name if self._lut is not None else "",
                "lut_path": self._lut.path if self._lut is not None else "",
                "lut_size": self._lut.size if self._lut is not None else 0,
                "lut_strength": self.lut_strength,
                "shot_count": self.shot_count,
                "last_shot_file": self.last_shot_file,
                "last_shot_path": self.last_shot_path,
            }

    def get_summary(self) -> dict[str, Any]:
        now = time.monotonic()
        with self._lock:
            return {
                "exp_mode": self.exp_mode,
                "iso": self.iso,
                "effective_iso": self.effective_iso,
                "shutter_str": format_shutter(self.effective_shutter_num, self.effective_shutter_den),
                "f_number": round(self.effective_aperture_x10 / 10.0, 1),
                "ev_comp": self.ev_comp,
                "focal_mm": self.focal_mm,
                "focus_mode": self.focus_mode,
                "af_locked": self.af_locked,
                "flash_mode": self.flash_mode,
                "flash_ready": self.is_flash_ready(now),
                "wb_mode": self.wb_mode,
                "wb_kelvin": self.wb_kelvin,
                "creative_style": self.creative_style,
                "picture_profile": self.picture_profile,
                "metering": self.metering,
                "aspect_ratio": self.aspect_ratio,
                "dro_level": self.dro_level,
                "silent_shoot": self.silent_shoot,
                "steadyshot_still": self.steadyshot_still,
                "steadyshot_movie": self.steadyshot_movie,
                "audio_rec_level": self.audio_rec_level,
                "cleaning_state": self.cleaning_state,
                "lut_name": self._lut.name if self._lut is not None else "",
                "shot_count": self.shot_count,
                "last_shot_file": self.last_shot_file,
            }

    def get_presets(self) -> dict[str, Any]:
        return {
            "exp_modes": list(EXP_MODES),
            "metering_modes": list(METERING_MODES),
            "lenses": {k: v.to_dict() for k, v in LENS_PRESETS.items()},
            "focus_modes": list(FOCUS_MODES),
            "flash_modes": list(FLASH_MODES),
            "flash_powers": list(FLASH_POWERS),
            "wb_modes": list(WB_MODES),
            "creative_styles": list(CREATIVE_STYLES),
            "picture_profiles": list(PICTURE_PROFILES),
            "aspect_ratios": list(ASPECT_RATIOS),
            "iso_steps": list(ISO_STEPS),
            "shutter_steps": [format_shutter(n, d) for n, d in SHUTTER_STEPS],
            "aperture_steps": [round(a / 10.0, 1) for a in APERTURE_STEPS],
        }

    # ------------------------------------------------------------------
    # Software ISP Entry Points
    # ------------------------------------------------------------------

    def _is_neutral_passthrough_locked(self, flash_pulse: float, blackout: float) -> bool:
        lens = self._current_lens_locked()
        return (
            self._lut is None
            and flash_pulse <= 0.005
            and blackout <= 0.005
            and self.exp_mode != "M"
            and abs(self.ev_comp) < 1e-4
            and (self.focal_mm / max(1.0, lens.min_focal_mm)) <= 1.01
            and self.focus_mode != "mf"
            and self.wb_mode in ("auto", "daylight", "flash")
            and self.wb_ab == 0
            and self.wb_gm == 0
            and self.creative_style == "std"
            and self.picture_profile == "off"
            and self.dro_level == 0
            and not any((self.contrast, self.saturation, self.highlights, self.shadows, self.fade, self.sharpness, self.grain))
            and self.aspect_ratio == "4:3"
            and self.effective_aperture_x10 >= 56
        )

    def process_rgb24(
        self,
        rgb24: bytes,
        width: int,
        height: int,
        *,
        is_still: bool = False,
        apply_flash: bool = False,
        flash_pulse: float = 0.0,
        blackout: float = 0.0,
    ) -> tuple[bytes, int, int]:
        """Run full software ISP pipeline on RGB24 buffer -> (out_rgb24, out_w, out_h)."""
        with self._lock:
            lens = self._current_lens_locked()
            zoom = self.focal_mm / max(1.0, lens.min_focal_mm)
            dro_sh, dro_hi = DRO_LEVEL_GRADING.get(self.dro_level, (0, 0))
            eff_blackout = 0.0 if self.silent_shoot else blackout
            params = {
                "focus_mode": self.focus_mode,
                "focus_dist_m": self.focus_dist_m,
                "wb_mode": self.wb_mode,
                "wb_kelvin": self.wb_kelvin,
                "wb_ab": self.wb_ab,
                "wb_gm": self.wb_gm,
                "style": self.creative_style,
                "pp": self.picture_profile,
                "contrast": self.contrast,
                "saturation": self.saturation,
                "highlights": clamp_i(self.highlights + dro_hi, -9, 9),
                "shadows": clamp_i(self.shadows + dro_sh, -9, 9),
                "fade": self.fade,
                "sharpness": self.sharpness,
                "grain": self.grain,
                "aspect_ratio": self.aspect_ratio,
                "lut": self._lut,
                "lut_strength": self.lut_strength,
                "flash_power": self.flash_power,
                "flash_comp": self.flash_comp,
            }

        src_rgb = apply_zoom_crop(rgb24, width, height, zoom)
        luma = self.measure_luma(src_rgb, width, height)
        ae = self.solve_exposure(luma, flash_active=apply_flash)

        with self._lock:
            if not is_still and not apply_flash and self._is_neutral_passthrough_locked(flash_pulse, eff_blackout):
                return src_rgb, width, height

        return run_isp_pipeline(
            src_rgb,
            width,
            height,
            ev_shift=float(ae["ev_shift"]),
            eff_ap_x10=int(ae["effective_aperture_x10"]),
            is_still=is_still,
            apply_flash=apply_flash,
            flash_pulse=flash_pulse,
            blackout=eff_blackout,
            **params,
        )

    def process_liveview(
        self,
        rgb24: bytes,
        width: int = 640,
        height: int = 480,
        source_key: str = "scenic",
    ) -> bytes:
        flash_pulse, blackout, pulse_bucket = self.get_transient_effect()
        with self._lock:
            cache_key = (source_key, width, height, self._state_version, pulse_bucket)
            cached = self._lv_cache.get(cache_key)
            if cached is not None:
                self._lv_cache.move_to_end(cache_key)
                return cached

        out_rgb, _, _ = self.process_rgb24(
            rgb24,
            width,
            height,
            is_still=False,
            apply_flash=False,
            flash_pulse=flash_pulse,
            blackout=blackout,
        )
        with self._lock:
            self._lv_cache[cache_key] = out_rgb
            while len(self._lv_cache) > 8:
                self._lv_cache.popitem(last=False)
        return out_rgb

    # ------------------------------------------------------------------
    # Still Capture & EXIF Writer
    # ------------------------------------------------------------------

    def capture_still(
        self,
        rgb24: bytes,
        width: int,
        height: int,
        *,
        nand_dir: Path,
        model_code: str | None = None,
        force_flash: bool | None = None,
        quality: int = 92,
    ) -> dict[str, Any]:
        """Capture a full processed JPEG still with EXIF into <nand_dir>/sd/DCIM/xxxMSDCF/."""
        with self._lock:
            lens = self._current_lens_locked()
            zoom = self.focal_mm / max(1.0, lens.min_focal_mm)
        zoomed_rgb = apply_zoom_crop(rgb24, width, height, zoom)
        luma = self.measure_luma(zoomed_rgb, width, height)
        self.solve_exposure(luma, flash_active=False)
        flash_fired = self.should_fire_flash(luma, force=force_flash)

        now = time.monotonic()
        with self._lock:
            if not self.silent_shoot:
                self._blackout_start_ts = now
            if flash_fired:
                self.last_flash_ts = now
                self._flash_pulse_start_ts = now
                self.flash_fired_count += 1
            eff_model = model_code or self._model_code

        out_rgb, out_w, out_h = self.process_rgb24(
            rgb24,
            width,
            height,
            is_still=True,
            apply_flash=flash_fired,
        )

        with self._lock:
            lens = self._current_lens_locked()
            exif_bytes, exif_meta = build_exif_bytes(
                model_code=eff_model,
                iso=self.effective_iso,
                shutter_num=self.effective_shutter_num,
                shutter_den=self.effective_shutter_den,
                aperture_x10=self.effective_aperture_x10,
                focal_mm=self.focal_mm,
                ev_comp=self.ev_comp,
                exp_mode=self.exp_mode,
                metering=self.metering,
                wb_mode=self.wb_mode,
                flash_mode=self.flash_mode,
                flash_fired=flash_fired,
                lens_name=lens.name,
                dt_str=time.strftime("%Y:%m:%d %H:%M:%S"),
                width=out_w,
                height=out_h,
                lens_spec=(
                    lens.min_focal_mm,
                    lens.max_focal_mm,
                    lens.open_ap_wide_x10 / 10.0,
                    lens.open_ap_tele_x10 / 10.0,
                ),
                open_ap_f=lens.open_aperture_at(self.focal_mm) / 10.0,
                crop_factor=self._crop_factor,
                contrast=self.contrast,
                saturation=self.saturation,
                sharpness=self.sharpness,
            )

        bio = io.BytesIO()
        Image.frombytes("RGB", (out_w, out_h), out_rgb).save(bio, format="JPEG", quality=quality, exif=exif_bytes)
        jpg_bytes = bio.getvalue()

        dcim_root = Path(nand_dir) / "sd" / "DCIM"
        with self._lock:
            folder, filename = next_dsc_location(dcim_root)
            dcim_dir = dcim_root / folder
            dcim_dir.mkdir(parents=True, exist_ok=True)
            host_path = dcim_dir / filename
            tmp_path = dcim_dir / f".{filename}.tmp"
            tmp_path.write_bytes(jpg_bytes)
            tmp_path.replace(host_path)
            rel_path = f"DCIM/{folder}/{filename}"
            self.shot_count += 1
            self.last_shot_file = filename
            self.last_shot_path = str(host_path)

        return {
            "ok": True,
            "folder": folder,
            "file": filename,
            "rel_path": rel_path,
            "host_path": str(host_path),
            "guest_path": f"/mnt/sd/{rel_path}",
            "width": out_w,
            "height": out_h,
            "size": len(jpg_bytes),
            "flash_fired": flash_fired,
            "exif": exif_meta,
            "jpeg_bytes": jpg_bytes,
            "camera": self.get_state(),
        }
