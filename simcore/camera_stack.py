"""Host Virtual Camera & Software ISP Stack."""
from __future__ import annotations

from collections import OrderedDict
from dataclasses import dataclass
import io
import math
from pathlib import Path
import re
import threading
import time
from typing import Any

from PIL import Image, ImageFilter, TiffImagePlugin

try:
    import numpy as _np
except ImportError:
    _np = None  # type: ignore[assignment]

# ---------------------------------------------------------------------------
# Camera parameter registries & presets
# ---------------------------------------------------------------------------

EXP_MODES: tuple[str, ...] = ("AUTO", "P", "A", "S", "M")
METERING_MODES: tuple[str, ...] = ("multi", "center", "spot")
FOCUS_MODES: tuple[str, ...] = ("af-s", "af-c", "mf")
FLASH_MODES: tuple[str, ...] = ("off", "auto", "fill", "slow", "rear", "wireless")
FLASH_POWERS: tuple[str, ...] = ("auto", "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64", "1/128")
WB_MODES: tuple[str, ...] = (
    "auto",
    "daylight",
    "shade",
    "cloudy",
    "tungsten",
    "fluorescent",
    "flash",
    "custom",
)
CREATIVE_STYLES: tuple[str, ...] = (
    "std",
    "vivid",
    "neutral",
    "clear",
    "deep",
    "light",
    "portrait",
    "landscape",
    "sunset",
    "night",
    "bw",
    "sepia",
    "fl",
    "in",
    "sh",
)
PICTURE_PROFILES: tuple[str, ...] = (
    "off",
    "pp1",
    "pp2",
    "pp3",
    "pp4",
    "pp5",
    "pp6",
    "pp7",
    "pp8",
    "pp9",
    "pp10",
    "slog2",
    "slog3",
    "hlg",
)
ASPECT_RATIOS: tuple[str, ...] = ("3:2", "16:9", "4:3", "1:1")

WB_MODE_KELVIN: dict[str, int] = {
    "auto": 5500,
    "daylight": 5500,
    "shade": 7500,
    "cloudy": 6000,
    "tungsten": 3200,
    "fluorescent": 4000,
    "flash": 5500,
    "custom": 5500,
}

ISO_STEPS: tuple[int, ...] = (
    0,
    100,
    125,
    160,
    200,
    250,
    320,
    400,
    500,
    640,
    800,
    1000,
    1250,
    1600,
    2000,
    2500,
    3200,
    4000,
    5000,
    6400,
    8000,
    10000,
    12800,
    16000,
    20000,
    25600,
    32000,
    40000,
    51200,
)

# Standard 1/3-stop shutter speeds from 1/4000s to 30s as (numerator, denominator)
SHUTTER_STEPS: tuple[tuple[int, int], ...] = (
    (1, 4000),
    (1, 3200),
    (1, 2500),
    (1, 2000),
    (1, 1600),
    (1, 1250),
    (1, 1000),
    (1, 800),
    (1, 640),
    (1, 500),
    (1, 400),
    (1, 320),
    (1, 250),
    (1, 200),
    (1, 160),
    (1, 125),
    (1, 100),
    (1, 80),
    (1, 60),
    (1, 50),
    (1, 40),
    (1, 30),
    (1, 25),
    (1, 20),
    (1, 15),
    (1, 13),
    (1, 10),
    (1, 8),
    (1, 6),
    (1, 5),
    (1, 4),
    (1, 3),
    (4, 10),
    (5, 10),
    (6, 10),
    (8, 10),
    (1, 1),
    (13, 10),
    (16, 10),
    (2, 1),
    (25, 10),
    (32, 10),
    (4, 1),
    (5, 1),
    (6, 1),
    (8, 1),
    (10, 1),
    (13, 1),
    (15, 1),
    (20, 1),
    (25, 1),
    (30, 1),
)

APERTURE_STEPS: tuple[int, ...] = (
    14,
    16,
    18,
    20,
    22,
    25,
    28,
    32,
    35,
    40,
    45,
    50,
    56,
    63,
    71,
    80,
    90,
    100,
    110,
    130,
    140,
    160,
    180,
    200,
    220,
)


@dataclass(frozen=True)
class LensSpec:
    id: str
    name: str
    min_focal_mm: float
    max_focal_mm: float
    open_ap_wide_x10: int
    open_ap_tele_x10: int
    min_ap_x10: int
    default_focal_mm: float

    def open_aperture_at(self, focal_mm: float) -> int:
        if self.max_focal_mm <= self.min_focal_mm:
            return self.open_ap_wide_x10
        t = (focal_mm - self.min_focal_mm) / (self.max_focal_mm - self.min_focal_mm)
        t = max(0.0, min(1.0, t))
        raw = self.open_ap_wide_x10 + t * (self.open_ap_tele_x10 - self.open_ap_wide_x10)
        return _snap_aperture(int(round(raw)), self.open_ap_wide_x10, self.min_ap_x10)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "name": self.name,
            "min_focal_mm": self.min_focal_mm,
            "max_focal_mm": self.max_focal_mm,
            "open_aperture_x10": self.open_ap_wide_x10,
            "open_aperture_tele_x10": self.open_ap_tele_x10,
            "min_aperture_x10": self.min_ap_x10,
            "default_focal_mm": self.default_focal_mm,
        }


LENS_PRESETS: dict[str, LensSpec] = {
    "sel1650": LensSpec("sel1650", "E PZ 16-50mm F3.5-5.6 OSS", 16.0, 50.0, 35, 56, 220, 16.0),
    "sel35f18": LensSpec("sel35f18", "E 35mm F1.8 OSS", 35.0, 35.0, 18, 18, 220, 35.0),
    "sel50f18": LensSpec("sel50f18", "FE 50mm F1.8", 50.0, 50.0, 18, 18, 220, 50.0),
    "sel2470gm": LensSpec("sel2470gm", "FE 24-70mm F2.8 GM", 24.0, 70.0, 28, 28, 220, 24.0),
}

# Wire enum tables matching c-harness/gen1_astra/sim_cam_stack.h
EXP_MODE_TO_WIRE: dict[str, int] = {"AUTO": 0, "P": 1, "A": 2, "S": 3, "M": 4}
WIRE_TO_EXP_MODE: dict[int, str] = {v: k for k, v in EXP_MODE_TO_WIRE.items()}

WB_MODE_TO_WIRE: dict[str, int] = {m: i for i, m in enumerate(WB_MODES)}
WIRE_TO_WB_MODE: dict[int, str] = {i: m for i, m in enumerate(WB_MODES)}

STYLE_TO_WIRE: dict[str, int] = {s: i + 1 for i, s in enumerate(CREATIVE_STYLES)}
WIRE_TO_STYLE: dict[int, str] = {0: "std", **{i + 1: s for i, s in enumerate(CREATIVE_STYLES)}}

PP_TO_WIRE: dict[str, int] = {p: i for i, p in enumerate(PICTURE_PROFILES)}
WIRE_TO_PP: dict[int, str] = {i: p for i, p in enumerate(PICTURE_PROFILES)}

FLASH_MODE_TO_WIRE: dict[str, int] = {m: i for i, m in enumerate(FLASH_MODES)}
WIRE_TO_FLASH_MODE: dict[int, str] = {i: m for i, m in enumerate(FLASH_MODES)}

FOCUS_MODE_TO_WIRE: dict[str, int] = {m: i for i, m in enumerate(FOCUS_MODES)}
WIRE_TO_FOCUS_MODE: dict[int, str] = {0: "af-s", 1: "af-c", 2: "mf", 3: "mf"}

FLASH_SYNC_MAX_DEN = 160
FLASH_RECYCLE_SECONDS = 0.80
FLASH_PULSE_SECONDS = 0.18
SHUTTER_BLACKOUT_SECONDS = 0.12
SUBJECT_PLANE_M = 2.0
BASE_SCENE_EV100 = 10.5
TARGET_MID_LUMA = 0.45

# ---------------------------------------------------------------------------
# .cube 3D LUT Parser & Trilinear Interpolator
# ---------------------------------------------------------------------------


@dataclass
class CubeLut3D:
    name: str
    size: int
    domain_min: tuple[float, float, float]
    domain_max: tuple[float, float, float]
    table_np: Any  # np.ndarray shape (size, size, size, 3) float32 indexed [r, g, b]
    pillow_lut: Any = None  # PIL.ImageFilter.Color3DLUT fallback
    is_1d: bool = False
    path: str = ""


def parse_cube_lut(text: str, name: str = "", path: str = "") -> CubeLut3D:
    """Parse an Adobe/Iridas .cube 3D (or 1D) LUT file."""
    title = name
    lut_3d_size = 0
    lut_1d_size = 0
    domain_min = (0.0, 0.0, 0.0)
    domain_max = (1.0, 1.0, 1.0)
    values: list[tuple[float, float, float]] = []

    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        upper = line.upper()
        if upper.startswith("TITLE"):
            rest = line[5:].strip().strip('"').strip("'")
            if rest:
                title = rest
            continue
        if upper.startswith("LUT_3D_SIZE"):
            lut_3d_size = int(line.split()[1])
            continue
        if upper.startswith("LUT_1D_SIZE"):
            lut_1d_size = int(line.split()[1])
            continue
        if upper.startswith("DOMAIN_MIN"):
            parts = line.split()
            if len(parts) >= 4:
                domain_min = (float(parts[1]), float(parts[2]), float(parts[3]))
            continue
        if upper.startswith("DOMAIN_MAX"):
            parts = line.split()
            if len(parts) >= 4:
                domain_max = (float(parts[1]), float(parts[2]), float(parts[3]))
            continue
        if upper.startswith(("LUT_3D_INPUT_RANGE", "LUT_1D_INPUT_RANGE")):
            continue
        parts = line.split()
        if len(parts) >= 3:
            try:
                values.append((float(parts[0]), float(parts[1]), float(parts[2])))
            except ValueError:
                continue

    if lut_3d_size > 0:
        if not (2 <= lut_3d_size <= 65):
            raise ValueError(f"Unsupported LUT_3D_SIZE: {lut_3d_size} (expected 2..65)")
        expected = lut_3d_size ** 3
        if len(values) < expected:
            raise ValueError(f"Incomplete .cube 3D LUT: got {len(values)} entries, expected {expected}")
        trimmed = values[:expected]
        # .cube standard order: R changes fastest, then G, then B -> reshape (B, G, R, 3) -> transpose to (R, G, B, 3)
        if _np is not None:
            arr = _np.asarray(trimmed, dtype=_np.float32).reshape((lut_3d_size, lut_3d_size, lut_3d_size, 3))
            table_np = _np.ascontiguousarray(arr.transpose((2, 1, 0, 3)))
        else:
            table_np = trimmed
        pillow_lut = None
        if hasattr(ImageFilter, "Color3DLUT"):
            flat: list[float] = []
            for r, g, b in trimmed:
                flat.extend((r, g, b))
            pillow_lut = ImageFilter.Color3DLUT(lut_3d_size, flat, channels=3)
        return CubeLut3D(
            name=title or (Path(path).name if path else f"LUT_{lut_3d_size}"),
            size=lut_3d_size,
            domain_min=domain_min,
            domain_max=domain_max,
            table_np=table_np,
            pillow_lut=pillow_lut,
            is_1d=False,
            path=path,
        )

    if lut_1d_size > 0:
        if not (2 <= lut_1d_size <= 4096):
            raise ValueError(f"Unsupported LUT_1D_SIZE: {lut_1d_size}")
        if len(values) < lut_1d_size:
            raise ValueError(f"Incomplete .cube 1D LUT: got {len(values)} entries, expected {lut_1d_size}")
        trimmed_1d = values[:lut_1d_size]
        table_np = _np.asarray(trimmed_1d, dtype=_np.float32) if _np is not None else trimmed_1d
        return CubeLut3D(
            name=title or (Path(path).name if path else f"LUT1D_{lut_1d_size}"),
            size=lut_1d_size,
            domain_min=domain_min,
            domain_max=domain_max,
            table_np=table_np,
            pillow_lut=None,
            is_1d=True,
            path=path,
        )

    raise ValueError("Invalid .cube file: missing LUT_3D_SIZE or LUT_1D_SIZE")


# ---------------------------------------------------------------------------
# Color science & optics helper functions
# ---------------------------------------------------------------------------


def _clamp_f(val: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, float(val)))


def _clamp_i(val: int, lo: int, hi: int) -> int:
    return max(lo, min(hi, int(val)))


def _snap_iso(iso: float) -> int:
    cands = [x for x in ISO_STEPS if x > 0]
    best = min(cands, key=lambda x: abs(math.log2(x) - math.log2(max(100.0, iso))))
    return best


def _snap_aperture(ap_x10: int, min_open: int, max_closed: int) -> int:
    cands = [a for a in APERTURE_STEPS if min_open <= a <= max_closed]
    if not cands:
        return _clamp_i(ap_x10, min_open, max_closed)
    return min(cands, key=lambda a: abs(a - ap_x10))


def _snap_shutter(seconds: float, min_s: float = 1.0 / 4000.0, max_s: float = 30.0) -> tuple[int, int]:
    clamped = _clamp_f(seconds, min_s, max_s)
    cands = [s for s in SHUTTER_STEPS if min_s - 1e-9 <= (s[0] / s[1]) <= max_s + 1e-9]
    if not cands:
        cands = list(SHUTTER_STEPS)
    return min(cands, key=lambda s: abs(math.log2(s[0] / s[1]) - math.log2(clamped)))


def format_shutter(num: int, den: int) -> str:
    if den <= 0:
        return "1/125"
    val = num / den
    if val >= 1.0:
        if abs(val - round(val)) < 0.05:
            return f'{int(round(val))}"'
        return f'{val:.1f}"'
    if num == 1:
        return f"1/{den}"
    inv = round(den / num)
    return f"1/{max(1, inv)}"


def parse_shutter_str(raw: str) -> tuple[int, int]:
    s = raw.strip().rstrip('sS"')
    if "/" in s:
        a, b = s.split("/", 1)
        num = max(1, int(round(float(a))))
        den = max(1, int(round(float(b))))
        return _snap_shutter(num / den)
    secs = float(s)
    return _snap_shutter(secs)


def _kelvin_to_rgb_unit(kelvin: float) -> tuple[float, float, float]:
    """Approximate Planckian blackbody RGB color (Tanner Helland fit) in [0..1]."""
    t = _clamp_f(kelvin, 1500.0, 12000.0) / 100.0
    if t <= 66.0:
        r = 255.0
        g = 99.4708025861 * math.log(max(1.0, t)) - 161.1195681661
        b = 0.0 if t <= 19.0 else 138.5177312231 * math.log(max(1.0, t - 10.0)) - 305.0447927307
    else:
        r = 329.698727446 * ((t - 60.0) ** -0.1332047592)
        g = 288.1221695283 * ((t - 60.0) ** -0.0755148492)
        b = 255.0
    return (
        _clamp_f(r, 1.0, 255.0) / 255.0,
        _clamp_f(g, 1.0, 255.0) / 255.0,
        _clamp_f(b, 1.0, 255.0) / 255.0,
    )


_REF_5500K_RGB = _kelvin_to_rgb_unit(5500.0)


def wb_gains_from_params(kelvin: int, ab: int, gm: int) -> tuple[float, float, float]:
    """Compute camera RGB white balance multipliers.

    Higher Kelvin (>5500K) compensates for cooler light by warming the image (R up, B down);
    lower Kelvin (<5500K) compensates for warm tungsten light by cooling (B up, R down).
    """
    k_rgb = _kelvin_to_rgb_unit(float(kelvin))
    # Camera compensation ratio is inverse of assumed illuminant color relative to 5500K
    r_gain = _REF_5500K_RGB[0] / k_rgb[0]
    g_gain = _REF_5500K_RGB[1] / k_rgb[1]
    b_gain = _REF_5500K_RGB[2] / k_rgb[2]

    # Normalize around G so brightness stays stable
    r_gain /= g_gain
    b_gain /= g_gain
    g_gain = 1.0

    # Micro-shift: AB (+ amber / - blue), GM (+ magenta / - green)
    ab_f = _clamp_i(ab, -9, 9) * 0.032
    gm_f = _clamp_i(gm, -9, 9) * 0.028
    r_gain *= max(0.55, 1.0 + ab_f + gm_f * 0.5)
    g_gain *= max(0.55, 1.0 - gm_f)
    b_gain *= max(0.55, 1.0 - ab_f + gm_f * 0.5)

    # Keep overall luma balanced
    luma_scale = 0.2126 * r_gain + 0.7152 * g_gain + 0.0722 * b_gain
    if luma_scale > 1e-4:
        r_gain /= luma_scale
        g_gain /= luma_scale
        b_gain /= luma_scale
    return (
        _clamp_f(r_gain, 0.35, 2.4),
        _clamp_f(g_gain, 0.45, 1.9),
        _clamp_f(b_gain, 0.35, 2.4),
    )


def _flash_power_ev(flash_power: str, flash_comp: float) -> float:
    """Return effective flash illumination gain factor."""
    if flash_power == "auto":
        base = 0.95
    else:
        try:
            num, den = flash_power.split("/", 1)
            frac = float(num) / max(1.0, float(den))
        except (ValueError, ZeroDivisionError):
            frac = 0.25
        # Scale smoothly from 1/128 (subtle fill) to 1/1 (strong strobe)
        base = 0.12 + 1.45 * math.sqrt(max(0.0, frac))
    return _clamp_f(base * (2.0 ** (flash_comp * 0.42)), 0.05, 2.8)


def _aspect_crop_box(width: int, height: int, aspect_ratio: str) -> tuple[int, int, int, int]:
    """Return (x0, y0, x1, y1) active image region for a target aspect ratio."""
    target_ratios = {"3:2": 1.5, "16:9": 16.0 / 9.0, "4:3": 4.0 / 3.0, "1:1": 1.0}
    target = target_ratios.get(aspect_ratio, 4.0 / 3.0)
    cur = width / max(1, height)
    if abs(cur - target) < 0.015:
        return (0, 0, width, height)
    if target > cur:
        # Wider than frame -> letterbox top & bottom
        new_h = max(2, int(round(width / target)) & ~1)
        y0 = (height - new_h) // 2
        return (0, y0, width, y0 + new_h)
    # Taller/narrower than frame -> pillarbox left & right
    new_w = max(2, int(round(height * target)) & ~1)
    x0 = (width - new_w) // 2
    return (x0, 0, x0 + new_w, height)


# ---------------------------------------------------------------------------
# NumPy vectorized ISP stages (with clean Pillow fallback if NumPy absent)
# ---------------------------------------------------------------------------

_RADIAL_CACHE: dict[tuple[int, int, float, float], Any] = {}
_GRAIN_CACHE: dict[tuple[int, int], Any] = {}


def _get_radial_dist2_np(width: int, height: int, cx: float = 0.5, cy: float = 0.5) -> Any:
    key = (width, height, cx, cy)
    cached = _RADIAL_CACHE.get(key)
    if cached is not None:
        return cached
    xs = _np.linspace(-cx, 1.0 - cx, width, dtype=_np.float32) * 2.0
    ys = _np.linspace(-cy, 1.0 - cy, height, dtype=_np.float32) * 2.0
    yy, xx = _np.meshgrid(ys, xs, indexing="ij")
    d2 = (xx * xx + yy * yy).astype(_np.float32)
    if len(_RADIAL_CACHE) >= 16:
        _RADIAL_CACHE.clear()
    _RADIAL_CACHE[key] = d2
    return d2


def _get_grain_tile_np(width: int, height: int) -> Any:
    key = (width, height)
    cached = _GRAIN_CACHE.get(key)
    if cached is not None:
        return cached
    rng = _np.random.default_rng(20260401)
    tile = rng.normal(0.0, 1.0, size=(height, width, 1)).astype(_np.float32)
    if len(_GRAIN_CACHE) >= 8:
        _GRAIN_CACHE.clear()
    _GRAIN_CACHE[key] = tile
    return tile


def _apply_cube_lut_np(arr: Any, lut: CubeLut3D, strength: float) -> Any:
    """Apply 3D or 1D .cube LUT with vectorized trilinear interpolation."""
    if strength <= 1e-4:
        return arr
    dmin = _np.array(lut.domain_min, dtype=_np.float32)
    dmax = _np.array(lut.domain_max, dtype=_np.float32)
    span = _np.maximum(dmax - dmin, 1e-6)
    norm = _np.clip((arr - dmin) / span, 0.0, 1.0)

    if lut.is_1d:
        n = lut.size
        pos = norm * (n - 1)
        i0 = _np.minimum(_np.floor(pos).astype(_np.int32), n - 2)
        f = pos - i0
        out = _np.empty_like(arr)
        for c in range(3):
            v0 = lut.table_np[i0[..., c], c]
            v1 = lut.table_np[i0[..., c] + 1, c]
            out[..., c] = v0 + (v1 - v0) * f[..., c]
    else:
        n = lut.size
        scaled = norm * (n - 1)
        r0 = _np.minimum(_np.floor(scaled[..., 0]).astype(_np.int32), n - 2)
        g0 = _np.minimum(_np.floor(scaled[..., 1]).astype(_np.int32), n - 2)
        b0 = _np.minimum(_np.floor(scaled[..., 2]).astype(_np.int32), n - 2)
        fr = (scaled[..., 0] - r0)[..., None]
        fg = (scaled[..., 1] - g0)[..., None]
        fb = (scaled[..., 2] - b0)[..., None]

        t = lut.table_np
        c000 = t[r0, g0, b0]
        c001 = t[r0, g0, b0 + 1]
        c010 = t[r0, g0 + 1, b0]
        c011 = t[r0, g0 + 1, b0 + 1]
        c100 = t[r0 + 1, g0, b0]
        c101 = t[r0 + 1, g0, b0 + 1]
        c110 = t[r0 + 1, g0 + 1, b0]
        c111 = t[r0 + 1, g0 + 1, b0 + 1]

        c00 = c000 + (c001 - c000) * fb
        c01 = c010 + (c011 - c010) * fb
        c10 = c100 + (c101 - c100) * fb
        c11 = c110 + (c111 - c110) * fb
        c0 = c00 + (c01 - c00) * fg
        c1 = c10 + (c11 - c10) * fg
        out = c0 + (c1 - c0) * fr

    if abs(strength - 1.0) > 1e-4:
        out = arr + (out - arr) * float(strength)
    return _np.clip(out, 0.0, 1.0)


def _apply_creative_style_np(arr: Any, style: str) -> Any:
    """Apply Sony Creative Style / Creative Look color transform in float32 [0..1]."""
    if style == "std":
        return arr

    luma = (0.2126 * arr[..., 0] + 0.7152 * arr[..., 1] + 0.0722 * arr[..., 2])[..., None]

    if style == "bw":
        mono = _np.clip((luma - 0.5) * 1.12 + 0.5, 0.0, 1.0)
        return _np.repeat(mono, 3, axis=-1)

    if style == "sepia":
        mono = _np.clip((luma - 0.5) * 1.06 + 0.5, 0.0, 1.0)
        tint = _np.array([1.14, 0.96, 0.74], dtype=_np.float32)
        return _np.clip(mono * tint, 0.0, 1.0)

    if style == "vivid":
        out = luma + (arr - luma) * 1.38
        out = (out - 0.5) * 1.14 + 0.5
        return _np.clip(out, 0.0, 1.0)

    if style == "neutral":
        out = luma + (arr - luma) * 0.80
        out = (out - 0.5) * 0.86 + 0.5
        return _np.clip(out, 0.0, 1.0)

    if style == "clear":
        out = (arr - 0.5) * 1.16 + 0.51
        out = out * _np.array([0.98, 1.00, 1.03], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "deep":
        out = _np.power(_np.clip(arr, 0.0, 1.0), 1.16)
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 1.20
        return _np.clip(out, 0.0, 1.0)

    if style == "light":
        out = _np.power(_np.clip(arr, 0.0, 1.0), 0.86) * 0.95 + 0.04
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 0.92
        return _np.clip(out, 0.0, 1.0)

    if style == "portrait":
        out = (arr - 0.5) * 0.94 + 0.51
        out = out * _np.array([1.05, 1.00, 0.96], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "landscape":
        out = (arr - 0.5) * 1.12 + 0.5
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 1.24
        out = out * _np.array([0.98, 1.04, 1.05], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "sunset":
        out = arr * _np.array([1.18, 0.99, 0.80], dtype=_np.float32)
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 1.18
        return _np.clip(out, 0.0, 1.0)

    if style == "night":
        out = _np.power(_np.clip(arr, 0.0, 1.0), 1.10)
        out = (out - 0.5) * 1.12 + 0.48
        out = out * _np.array([0.92, 0.97, 1.10], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "fl":
        # Sony Creative Look FL (Film): rich matte shadows, slightly muted greens/blues, warm rolloff
        out = arr * 0.93 + 0.035
        out = (out - 0.48) * 1.12 + 0.48
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 0.88
        out = out * _np.array([1.04, 0.99, 0.93], dtype=_np.float32)
        # Subtle teal shift in shadows
        shadow_w = _np.clip(1.0 - l2 * 2.0, 0.0, 1.0)
        out = out + shadow_w * _np.array([-0.015, 0.012, 0.025], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "in":
        # Sony Creative Look IN (Instant): vintage faded blacks + warm/greenish retro cast
        out = arr * 0.86 + 0.08
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 0.78
        out = out * _np.array([1.03, 1.03, 0.92], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)

    if style == "sh":
        # Sony Creative Look SH (Soft Highkey): airy, lifted shadows, pastel low contrast
        out = _np.power(_np.clip(arr, 0.0, 1.0), 0.78) * 0.90 + 0.09
        l2 = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = l2 + (out - l2) * 0.76
        return _np.clip(out, 0.0, 1.0)

    return arr


_PP_CURVE_CACHE: dict[str, Any] = {}


def _get_pp_curve_np(kind: str) -> Any:
    cached = _PP_CURVE_CACHE.get(kind)
    if cached is not None:
        return cached
    x = _np.linspace(0.0, 1.0, 1024, dtype=_np.float32)
    lin = _np.power(x, 2.2)
    if kind == "slog3":
        curve = (420.0 + _np.log10((lin + 0.01) / 0.19) * 261.5) / 1023.0
        curve = _np.where(lin < 0.01125, (lin * (171.2102946929 - 95.0) / 0.01125 + 95.0) / 1023.0, curve)
        curve = _np.clip(curve, 0.0, 1.0).astype(_np.float32)
    elif kind == "slog2":
        curve = (0.432699 * _np.log10(lin * 155.0 / 219.0 + 0.037584) + 0.616596) + 0.03
        curve = _np.clip(curve, 0.035, 0.94).astype(_np.float32)
    elif kind == "hlg":
        a, b, c = 0.17883277, 0.28466892, 0.55991073
        curve = _np.where(
            lin <= (1.0 / 12.0),
            _np.sqrt(3.0 * lin),
            a * _np.log(_np.maximum(12.0 * lin - b, 1e-6)) + c,
        )
        curve = _np.clip(curve, 0.0, 1.0).astype(_np.float32)
    elif kind == "pp3":
        curve = _np.clip(_np.power(x, 0.96), 0.0, 1.0).astype(_np.float32)
    elif kind == "pp5":
        curve = _np.clip(_np.power(lin, 0.44) * 0.94 + 0.03, 0.0, 1.0).astype(_np.float32)
    elif kind == "pp6":
        curve = _np.clip(_np.power(lin, 0.42) * 0.90 + 0.04, 0.0, 1.0).astype(_np.float32)
    else:
        curve = x
    _PP_CURVE_CACHE[kind] = curve
    return curve


def _apply_picture_profile_np(arr: Any, pp: str) -> Any:
    """Apply Sony Picture Profile / Log / HLG transfer curve in float32 [0..1]."""
    if pp == "off":
        return arr

    if pp in ("slog3", "pp8", "pp9"):
        lut = _get_pp_curve_np("slog3")
        out = lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
        luma = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        sat = 0.62 if pp == "slog3" else 0.68
        return _np.clip(luma + (out - luma) * sat, 0.0, 1.0)

    if pp in ("slog2", "pp7"):
        lut = _get_pp_curve_np("slog2")
        out = lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
        luma = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        return _np.clip(luma + (out - luma) * 0.65, 0.0, 1.0)

    if pp in ("hlg", "pp10"):
        lut = _get_pp_curve_np("hlg")
        out = lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
        luma = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        return _np.clip(luma + (out - luma) * 1.08, 0.0, 1.0)

    if pp == "pp1":
        return _np.clip((arr - 0.5) * 0.96 + 0.50, 0.0, 1.0)
    if pp == "pp2":
        return _np.clip((arr - 0.5) * 1.04 + 0.50, 0.0, 1.0)
    if pp == "pp3":
        lut = _get_pp_curve_np("pp3")
        return lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
    if pp == "pp4":
        luma = (0.2126 * arr[..., 0] + 0.7152 * arr[..., 1] + 0.0722 * arr[..., 2])[..., None]
        return _np.clip(luma + (arr - luma) * 0.94, 0.0, 1.0)
    if pp in ("pp5", "pp6"):
        lut = _get_pp_curve_np(pp)
        out = lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
        luma = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        sat = 0.88 if pp == "pp5" else 0.84
        return _np.clip(luma + (out - luma) * sat, 0.0, 1.0)
    return arr


def _apply_grading_np(
    arr: Any,
    *,
    contrast: int,
    saturation: int,
    highlights: int,
    shadows: int,
    fade: int,
    grain: int,
) -> Any:
    """Apply fine grading controls in float32 [0..1]."""
    out = arr
    if highlights != 0:
        h_amt = highlights * 0.032
        mask = out * out
        out = _np.clip(out + mask * h_amt, 0.0, 1.0)
    if shadows != 0:
        s_amt = shadows * 0.032
        inv = 1.0 - out
        mask = inv * inv * out * 2.5 + inv * inv * 0.35
        out = _np.clip(out + mask * s_amt, 0.0, 1.0)
    if contrast != 0:
        c_gain = 1.0 + contrast * 0.075
        out = _np.clip((out - 0.5) * c_gain + 0.5, 0.0, 1.0)
    if saturation != 0:
        s_gain = max(0.0, 1.0 + saturation * 0.11)
        luma = (0.2126 * out[..., 0] + 0.7152 * out[..., 1] + 0.0722 * out[..., 2])[..., None]
        out = _np.clip(luma + (out - luma) * s_gain, 0.0, 1.0)
    if fade > 0:
        f_amt = fade * 0.022
        out = out * (1.0 - f_amt) + f_amt
    if grain > 0:
        h, w = out.shape[0], out.shape[1]
        sigma = grain * 0.016
        out = _np.clip(out + _get_grain_tile_np(w, h) * sigma, 0.0, 1.0)
    return out


# ---------------------------------------------------------------------------
# VirtualCameraStack
# ---------------------------------------------------------------------------


class VirtualCameraStack:
    """Full virtual camera parameter state, AE solver, flash system, ISP & EXIF still capture."""

    def __init__(self, model_code: str = "ILCE-ZV-E10") -> None:
        self._lock = threading.RLock()
        self._model_code = model_code
        self._lut: CubeLut3D | None = None
        self._lv_cache: OrderedDict[tuple[Any, ...], bytes] = OrderedDict()
        self._state_version = 1

        # Transient capture/flash liveview timestamps
        self._flash_pulse_start_ts = 0.0
        self._blackout_start_ts = 0.0

        # Capture history
        self.shot_count = 0
        self.last_shot_file = ""
        self.last_shot_path = ""

        # Initialize all camera parameters to clean defaults
        self._init_defaults_locked()

    def _init_defaults_locked(self) -> None:
        # Exposure
        self.exp_mode: str = "P"
        self.iso: int = 0  # 0 = Auto ISO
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

        # Optics / Lens / Focus
        self.lens_preset: str = "sel1650"
        lens = LENS_PRESETS[self.lens_preset]
        self.focal_mm: float = lens.default_focal_mm
        self.focus_mode: str = "af-s"
        self.focus_dist_m: float = SUBJECT_PLANE_M
        self.af_locked: bool = False
        self.af_point: list[float] = [0.5, 0.5]

        # Flash / Strobe
        self.flash_mode: str = "auto"
        self.flash_comp: float = 0.0
        self.flash_power: str = "auto"
        self.flash_hss: bool = False
        self.flash_fired_count: int = 0
        self.last_flash_ts: float = 0.0

        # White Balance
        self.wb_mode: str = "auto"
        self.wb_kelvin: int = 5500
        self.wb_ab: int = 0
        self.wb_gm: int = 0

        # Creative Styles / Picture Profiles / Grading / LUT
        self.creative_style: str = "std"
        self.picture_profile: str = "off"
        self.contrast: int = 0
        self.saturation: int = 0
        self.highlights: int = 0
        self.shadows: int = 0
        self.fade: int = 0
        self.sharpness: int = 0
        self.grain: int = 0
        self.aspect_ratio: str = "4:3"
        self.lut_strength: float = 1.0
        self._lut = None

        self._state_version += 1
        self._lv_cache.clear()

    def set_target_context(self, model_code: str | None = None) -> None:
        with self._lock:
            if model_code:
                self._model_code = model_code
            self._lv_cache.clear()

    def reset(self) -> dict[str, Any]:
        with self._lock:
            self._init_defaults_locked()
            return self.get_state()

    def _current_lens_locked(self) -> LensSpec:
        return LENS_PRESETS.get(self.lens_preset, LENS_PRESETS["sel1650"])

    def is_flash_ready(self, now: float | None = None) -> bool:
        t = time.monotonic() if now is None else now
        with self._lock:
            if self.last_flash_ts <= 0.0:
                return True
            return (t - self.last_flash_ts) >= FLASH_RECYCLE_SECONDS

    def flash_recycle_remaining(self, now: float | None = None) -> float:
        t = time.monotonic() if now is None else now
        with self._lock:
            if self.last_flash_ts <= 0.0:
                return 0.0
            rem = FLASH_RECYCLE_SECONDS - (t - self.last_flash_ts)
            return round(max(0.0, rem), 3)

    def get_transient_effect(self, now: float | None = None) -> tuple[float, float, int]:
        """Return (flash_pulse_strength, blackout_strength, cache_bucket)."""
        t = time.monotonic() if now is None else now
        with self._lock:
            fp_dt = t - self._flash_pulse_start_ts if self._flash_pulse_start_ts > 0.0 else 99.0
            bo_dt = t - self._blackout_start_ts if self._blackout_start_ts > 0.0 else 99.0
        flash_s = 0.0
        blackout_s = 0.0
        if 0.0 <= fp_dt < FLASH_PULSE_SECONDS:
            flash_s = max(0.0, 1.0 - (fp_dt / FLASH_PULSE_SECONDS)) ** 1.4
        if 0.0 <= bo_dt < SHUTTER_BLACKOUT_SECONDS:
            # Peak dark shutter curtain briefly right after flash start
            blackout_s = max(0.0, 1.0 - (bo_dt / SHUTTER_BLACKOUT_SECONDS))
        if flash_s <= 0.01 and blackout_s <= 0.01:
            return 0.0, 0.0, 0
        bucket = (int(round(flash_s * 10.0)) << 4) | int(round(blackout_s * 10.0))
        return flash_s, blackout_s, max(1, bucket)

    def has_active_transient(self, now: float | None = None) -> bool:
        _, _, bucket = self.get_transient_effect(now=now)
        return bucket != 0

    def liveview_cache_token(self) -> tuple[Any, ...]:
        """Compact token representing ISP parameters + transient pulses."""
        _, _, pulse_bucket = self.get_transient_effect()
        with self._lock:
            return (self._state_version, pulse_bucket)

    # ------------------------------------------------------------------
    # Auto-Exposure Solver
    # ------------------------------------------------------------------

    def measure_luma(self, rgb24: bytes, width: int, height: int) -> float:
        """Measure metered luminance in [0.01, 1.0] according to metering mode."""
        with self._lock:
            metering = self.metering
            af_x, af_y = self.af_point[0], self.af_point[1]

        if _np is not None:
            arr = _np.frombuffer(rgb24, dtype=_np.uint8, count=width * height * 3).reshape((height, width, 3))
            # Subsample by 4 for sub-millisecond metering
            sub = arr[::4, ::4, :].astype(_np.float32) * (1.0 / 255.0)
            y = 0.2126 * sub[..., 0] + 0.7152 * sub[..., 1] + 0.0722 * sub[..., 2]
            sh, sw = y.shape
            if metering == "spot":
                cx = int(_clamp_f(af_x, 0.05, 0.95) * sw)
                cy = int(_clamp_f(af_y, 0.05, 0.95) * sh)
                rx = max(1, sw // 12)
                ry = max(1, sh // 12)
                patch = y[max(0, cy - ry) : min(sh, cy + ry + 1), max(0, cx - rx) : min(sw, cx + rx + 1)]
                val = float(patch.mean()) if patch.size else float(y.mean())
            elif metering == "center":
                y0, y1 = int(sh * 0.25), max(int(sh * 0.75), int(sh * 0.25) + 1)
                x0, x1 = int(sw * 0.25), max(int(sw * 0.75), int(sw * 0.25) + 1)
                center_mean = float(y[y0:y1, x0:x1].mean())
                full_mean = float(y.mean())
                val = 0.65 * center_mean + 0.35 * full_mean
            else:
                val = float(y.mean())
            return _clamp_f(val, 0.01, 1.0)

        # Pure Pillow fallback
        im = Image.frombytes("RGB", (width, height), rgb24).resize((32, 24), Image.Resampling.BILINEAR)
        gray = im.convert("L")
        if metering == "spot":
            cx = int(_clamp_f(af_x, 0.1, 0.9) * 32)
            cy = int(_clamp_f(af_y, 0.1, 0.9) * 24)
            crop = gray.crop((max(0, cx - 3), max(0, cy - 3), min(32, cx + 4), min(24, cy + 4)))
            px = crop.tobytes()
            val = (sum(px) / max(1, len(px))) / 255.0
        elif metering == "center":
            full_px = gray.tobytes()
            crop_px = gray.crop((8, 6, 24, 18)).tobytes()
            val = 0.65 * (sum(crop_px) / max(1, len(crop_px)) / 255.0) + 0.35 * (
                sum(full_px) / max(1, len(full_px)) / 255.0
            )
        else:
            px = gray.tobytes()
            val = (sum(px) / max(1, len(px))) / 255.0
        return _clamp_f(val, 0.01, 1.0)

    def solve_exposure(
        self,
        measured_luma: float | None = None,
        flash_active: bool = False,
    ) -> dict[str, Any]:
        """Compute effective ISO, shutter, aperture, and image exposure shift (EV)."""
        with self._lock:
            luma = self.measured_luma if measured_luma is None else _clamp_f(measured_luma, 0.01, 1.0)
            self.measured_luma = luma
            lens = self._current_lens_locked()
            open_ap = lens.open_aperture_at(self.focal_mm)
            min_ap = lens.min_ap_x10

            scene_ev100 = BASE_SCENE_EV100 + math.log2(max(luma, 0.01) / TARGET_MID_LUMA)
            self.scene_ev100 = round(scene_ev100, 2)

            # Flash sync limit: 1/160s unless HSS enabled
            min_shutter_s = (1.0 / FLASH_SYNC_MAX_DEN) if (flash_active and not self.flash_hss) else (1.0 / 4000.0)
            max_shutter_s = 30.0
            handheld_s = min(1.0 / 60.0, 1.0 / max(30.0, self.focal_mm * 1.5))

            mode = self.exp_mode
            ev_comp = self.ev_comp
            target_cam_ev100 = scene_ev100 - ev_comp

            def _cam_ev100(ap_x10: int, sh_s: float, iso_v: int) -> float:
                n = ap_x10 / 10.0
                return math.log2((n * n) / max(1e-6, sh_s)) - math.log2(max(100, iso_v) / 100.0)

            if mode == "M":
                eff_ap = _snap_aperture(self.aperture_x10, open_ap, min_ap)
                user_sh_s = self.shutter_num / max(1, self.shutter_den)
                eff_num, eff_den = _snap_shutter(user_sh_s, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den
                if self.iso == 0:
                    # Auto ISO in Manual mode solves to hit target exposure
                    req_iso = 100.0 * (((eff_ap / 10.0) ** 2) / eff_sh_s) / (2.0 ** target_cam_ev100)
                    eff_iso = _snap_iso(_clamp_f(req_iso, 100.0, 51200.0))
                else:
                    eff_iso = _clamp_i(self.iso, 100, 51200)
                actual_ev100 = _cam_ev100(eff_ap, eff_sh_s, eff_iso)
                ev_shift = scene_ev100 - actual_ev100

            elif mode == "A":
                eff_ap = _snap_aperture(self.aperture_x10, open_ap, min_ap)
                n2 = (eff_ap / 10.0) ** 2
                if self.iso == 0:
                    # Start at ISO 100; bump ISO if shutter gets slower than hand-held limit
                    eff_iso = 100
                    req_t = n2 / (2.0 ** target_cam_ev100)
                    if req_t > handheld_s:
                        req_iso = 100.0 * (req_t / handheld_s)
                        eff_iso = _snap_iso(_clamp_f(req_iso, 100.0, 51200.0))
                        req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                else:
                    eff_iso = _clamp_i(self.iso, 100, 51200)
                    req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                eff_num, eff_den = _snap_shutter(req_t, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den
                # In auto-exposure modes, honor ev_comp directly plus any clipping residual
                actual_ev100 = _cam_ev100(eff_ap, eff_sh_s, eff_iso)
                ev_shift = scene_ev100 - actual_ev100

            elif mode == "S":
                user_sh_s = self.shutter_num / max(1, self.shutter_den)
                eff_num, eff_den = _snap_shutter(user_sh_s, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den
                if self.iso == 0:
                    eff_iso = 100
                    req_n = math.sqrt(max(0.01, eff_sh_s * (2.0 ** target_cam_ev100)))
                    if req_n * 10.0 < open_ap:
                        eff_ap = open_ap
                        req_iso = 100.0 * (((eff_ap / 10.0) ** 2) / eff_sh_s) / (2.0 ** target_cam_ev100)
                        eff_iso = _snap_iso(_clamp_f(req_iso, 100.0, 51200.0))
                    else:
                        eff_ap = _snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
                else:
                    eff_iso = _clamp_i(self.iso, 100, 51200)
                    req_n = math.sqrt(max(0.01, eff_sh_s * (2.0 ** target_cam_ev100) * (eff_iso / 100.0)))
                    eff_ap = _snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
                actual_ev100 = _cam_ev100(eff_ap, eff_sh_s, eff_iso)
                ev_shift = scene_ev100 - actual_ev100

            else:
                # AUTO / P Program line: balance aperture & shutter around open_ap -> F8
                eff_iso = 100 if self.iso == 0 else _clamp_i(self.iso, 100, 51200)
                prog_ev = target_cam_ev100 + math.log2(eff_iso / 100.0)
                if prog_ev <= 9.0:
                    eff_ap = open_ap
                elif prog_ev >= 14.0:
                    eff_ap = _snap_aperture(min(min_ap, 110), open_ap, min_ap)
                else:
                    # Smooth program line from open aperture to ~F8
                    frac = (prog_ev - 9.0) / 5.0
                    ap_f = (open_ap / 10.0) * (2.0 ** (frac * 1.1))
                    eff_ap = _snap_aperture(int(round(ap_f * 10.0)), open_ap, min_ap)
                n2 = (eff_ap / 10.0) ** 2
                req_t = n2 / (2.0 ** prog_ev)
                if self.iso == 0 and req_t > handheld_s:
                    eff_ap = open_ap
                    n2 = (eff_ap / 10.0) ** 2
                    req_iso = 100.0 * (n2 / handheld_s) / (2.0 ** target_cam_ev100)
                    eff_iso = _snap_iso(_clamp_f(req_iso, 100.0, 51200.0))
                    req_t = n2 / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                if req_t < min_shutter_s:
                    # Stop down aperture to keep shutter within sync/max limit
                    req_n = math.sqrt(max(0.01, min_shutter_s * (2.0 ** target_cam_ev100) * (eff_iso / 100.0)))
                    eff_ap = _snap_aperture(int(round(req_n * 10.0)), open_ap, min_ap)
                    req_t = ((eff_ap / 10.0) ** 2) / ((2.0 ** target_cam_ev100) * (eff_iso / 100.0))
                eff_num, eff_den = _snap_shutter(req_t, min_s=min_shutter_s, max_s=max_shutter_s)
                eff_sh_s = eff_num / eff_den
                actual_ev100 = _cam_ev100(eff_ap, eff_sh_s, eff_iso)
                ev_shift = scene_ev100 - actual_ev100

            # In AE modes (AUTO/P/A/S), eliminate tiny 1/3-stop snapping jitter when within operating bounds
            if mode != "M" and abs(ev_shift - ev_comp) < 0.35:
                ev_shift = ev_comp

            ev_shift = _clamp_f(ev_shift, -5.5, 5.5)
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
            mode = self.flash_mode
            ready = self.is_flash_ready()
            luma = self.measured_luma if measured_luma is None else measured_luma
            eff_iso = self.effective_iso
        if not ready or mode == "off":
            return False
        if mode in ("fill", "slow", "rear", "wireless"):
            return True
        if mode == "auto":
            return luma < 0.35 or eff_iso >= 1600
        return False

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
                return self.get_state(), {
                    "exp_mode",
                    "iso",
                    "shutter_num",
                    "shutter_den",
                    "aperture_x10",
                    "ev_comp",
                    "wb_mode",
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
                }

            if "lens_preset" in patch:
                lp = str(patch["lens_preset"]).strip().lower()
                if lp not in LENS_PRESETS:
                    raise ValueError(f"Unknown lens_preset: {lp!r}")
                if lp != self.lens_preset:
                    self.lens_preset = lp
                    lens = LENS_PRESETS[lp]
                    self.focal_mm = _clamp_f(self.focal_mm, lens.min_focal_mm, lens.max_focal_mm)
                    open_ap = lens.open_aperture_at(self.focal_mm)
                    self.aperture_x10 = _clamp_i(self.aperture_x10, open_ap, lens.min_ap_x10)
                    changed.update({"lens_preset", "focal_mm", "aperture_x10"})

            lens = self._current_lens_locked()

            if "exp_mode" in patch:
                em = str(patch["exp_mode"]).strip().upper()
                if em.isdigit() and int(em) in WIRE_TO_EXP_MODE:
                    em = WIRE_TO_EXP_MODE[int(em)]
                if em not in EXP_MODES:
                    raise ValueError(f"Invalid exp_mode: {patch['exp_mode']!r}")
                self.exp_mode = em
                changed.add("exp_mode")

            if "iso" in patch:
                raw_iso = patch["iso"]
                if isinstance(raw_iso, str) and raw_iso.strip().upper() == "AUTO":
                    val_iso = 0
                else:
                    val_iso = int(raw_iso)
                self.iso = 0 if val_iso <= 0 else _clamp_i(val_iso, 100, 51200)
                changed.add("iso")

            if "shutter" in patch or "shutter_str" in patch:
                s_val = str(patch.get("shutter", patch.get("shutter_str", "1/125")))
                num, den = parse_shutter_str(s_val)
                self.shutter_num = num
                self.shutter_den = den
                changed.update({"shutter_num", "shutter_den"})
            else:
                if "shutter_num" in patch:
                    self.shutter_num = _clamp_i(int(patch["shutter_num"]), 1, 300)
                    changed.add("shutter_num")
                if "shutter_den" in patch:
                    self.shutter_den = _clamp_i(int(patch["shutter_den"]), 1, 4000)
                    changed.add("shutter_den")
                if "shutter_num" in changed or "shutter_den" in changed:
                    secs = _clamp_f(self.shutter_num / max(1, self.shutter_den), 1.0 / 4000.0, 30.0)
                    self.shutter_num, self.shutter_den = _snap_shutter(secs)

            if "focal_mm" in patch or "focal_x10" in patch:
                fm = float(patch["focal_mm"]) if "focal_mm" in patch else float(patch["focal_x10"]) / 10.0
                self.focal_mm = round(_clamp_f(fm, lens.min_focal_mm, lens.max_focal_mm), 1)
                open_ap = lens.open_aperture_at(self.focal_mm)
                if self.aperture_x10 < open_ap:
                    self.aperture_x10 = open_ap
                    changed.add("aperture_x10")
                changed.add("focal_mm")

            if "aperture_x10" in patch or "f_number" in patch:
                ap_v = int(round(float(patch["f_number"]) * 10.0)) if "f_number" in patch else int(patch["aperture_x10"])
                open_ap = lens.open_aperture_at(self.focal_mm)
                self.aperture_x10 = _clamp_i(ap_v, open_ap, lens.min_ap_x10)
                changed.add("aperture_x10")

            if "ev_comp" in patch or "ev_x10" in patch:
                ev = float(patch["ev_comp"]) if "ev_comp" in patch else float(patch["ev_x10"]) / 10.0
                self.ev_comp = round(_clamp_f(ev, -5.0, 5.0), 2)
                changed.add("ev_comp")

            if "metering" in patch:
                mt = str(patch["metering"]).strip().lower()
                if mt not in METERING_MODES:
                    raise ValueError(f"Invalid metering mode: {mt!r}")
                self.metering = mt
                changed.add("metering")

            if "focus_mode" in patch:
                fmod = str(patch["focus_mode"]).strip().lower()
                if fmod.isdigit() and int(fmod) in WIRE_TO_FOCUS_MODE:
                    fmod = WIRE_TO_FOCUS_MODE[int(fmod)]
                if fmod not in FOCUS_MODES:
                    raise ValueError(f"Invalid focus_mode: {patch['focus_mode']!r}")
                self.focus_mode = fmod
                changed.add("focus_mode")

            if "focus_dist_m" in patch or "focus_dist_cm" in patch:
                raw_d = patch["focus_dist_m"] if "focus_dist_m" in patch else float(patch["focus_dist_cm"]) / 100.0
                if isinstance(raw_d, str) and raw_d.strip().lower() in ("inf", "infinity"):
                    d_val = 100.0
                else:
                    d_val = float(raw_d)
                    if math.isinf(d_val):
                        d_val = 100.0
                self.focus_dist_m = round(_clamp_f(d_val, 0.25, 100.0), 2)
                changed.add("focus_dist_m")

            if "af_locked" in patch:
                self.af_locked = bool(patch["af_locked"])
                changed.add("af_locked")

            if "af_point" in patch:
                pt = patch["af_point"]
                if not isinstance(pt, (list, tuple)) or len(pt) != 2:
                    raise ValueError("af_point must be a 2-element [x, y] list")
                self.af_point = [
                    round(_clamp_f(float(pt[0]), 0.0, 1.0), 3),
                    round(_clamp_f(float(pt[1]), 0.0, 1.0), 3),
                ]
                changed.add("af_point")

            if "flash_mode" in patch:
                flm = str(patch["flash_mode"]).strip().lower()
                if flm.isdigit() and int(flm) in WIRE_TO_FLASH_MODE:
                    flm = WIRE_TO_FLASH_MODE[int(flm)]
                if flm not in FLASH_MODES:
                    raise ValueError(f"Invalid flash_mode: {patch['flash_mode']!r}")
                self.flash_mode = flm
                changed.add("flash_mode")

            if "flash_comp" in patch or "flash_comp_x10" in patch:
                fc = float(patch["flash_comp"]) if "flash_comp" in patch else float(patch["flash_comp_x10"]) / 10.0
                self.flash_comp = round(_clamp_f(fc, -3.0, 3.0), 2)
                changed.add("flash_comp")

            if "flash_power" in patch:
                fp = str(patch["flash_power"]).strip().lower()
                if fp not in FLASH_POWERS:
                    raise ValueError(f"Invalid flash_power: {fp!r}")
                self.flash_power = fp
                changed.add("flash_power")

            if "flash_hss" in patch:
                self.flash_hss = bool(patch["flash_hss"])
                changed.add("flash_hss")

            wb_mode_explicit = "wb_mode" in patch
            wb_kelvin_explicit = "wb_kelvin" in patch
            if wb_mode_explicit:
                wbm = str(patch["wb_mode"]).strip().lower()
                if wbm.isdigit() and int(wbm) in WIRE_TO_WB_MODE:
                    wbm = WIRE_TO_WB_MODE[int(wbm)]
                if wbm not in WB_MODES:
                    raise ValueError(f"Invalid wb_mode: {patch['wb_mode']!r}")
                self.wb_mode = wbm
                if not wb_kelvin_explicit and wbm in WB_MODE_KELVIN and wbm != "custom":
                    self.wb_kelvin = WB_MODE_KELVIN[wbm]
                    changed.add("wb_kelvin")
                changed.add("wb_mode")

            if wb_kelvin_explicit:
                self.wb_kelvin = _clamp_i(int(round(float(patch["wb_kelvin"]))), 2500, 9900)
                if not wb_mode_explicit:
                    self.wb_mode = "custom"
                    changed.add("wb_mode")
                changed.add("wb_kelvin")

            if "wb_ab" in patch:
                self.wb_ab = _clamp_i(int(round(float(patch["wb_ab"]))), -9, 9)
                changed.add("wb_ab")

            if "wb_gm" in patch:
                self.wb_gm = _clamp_i(int(round(float(patch["wb_gm"]))), -9, 9)
                changed.add("wb_gm")

            if "creative_style" in patch or "style" in patch:
                raw_st = patch.get("creative_style", patch.get("style"))
                st = str(raw_st).strip().lower()
                if st.isdigit() and int(st) in WIRE_TO_STYLE:
                    st = WIRE_TO_STYLE[int(st)]
                if st not in CREATIVE_STYLES:
                    raise ValueError(f"Invalid creative_style: {raw_st!r}")
                self.creative_style = st
                changed.add("creative_style")

            if "picture_profile" in patch or "pp" in patch:
                raw_pp = patch.get("picture_profile", patch.get("pp"))
                pp = str(raw_pp).strip().lower()
                if pp.isdigit() and int(pp) in WIRE_TO_PP:
                    pp = WIRE_TO_PP[int(pp)]
                if pp not in PICTURE_PROFILES:
                    raise ValueError(f"Invalid picture_profile: {raw_pp!r}")
                self.picture_profile = pp
                changed.add("picture_profile")

            for key, lo, hi in (
                ("contrast", -9, 9),
                ("saturation", -9, 9),
                ("highlights", -9, 9),
                ("shadows", -9, 9),
                ("fade", 0, 9),
                ("sharpness", -5, 5),
                ("grain", 0, 5),
            ):
                if key in patch:
                    setattr(self, key, _clamp_i(int(round(float(patch[key]))), lo, hi))
                    changed.add(key)

            if "aspect_ratio" in patch:
                ar = str(patch["aspect_ratio"]).strip()
                if ar not in ASPECT_RATIOS:
                    raise ValueError(f"Invalid aspect_ratio: {ar!r}")
                self.aspect_ratio = ar
                changed.add("aspect_ratio")

            if "lut_strength" in patch:
                self.lut_strength = round(_clamp_f(float(patch["lut_strength"]), 0.0, 2.0), 3)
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
            if clear:
                self._lut = None
                self._state_version += 1
                self._lv_cache.clear()
            if cube_text is not None and cube_text.strip():
                self._lut = parse_cube_lut(cube_text, name=name)
                self._state_version += 1
                self._lv_cache.clear()
            elif path is not None and path.strip():
                p = Path(path.strip()).expanduser().resolve()
                if not p.is_file():
                    raise FileNotFoundError(f"LUT file not found: {p}")
                if p.stat().st_size > 16 * 1024 * 1024:
                    raise ValueError("LUT file too large (>16 MiB)")
                text = p.read_text(encoding="utf-8", errors="replace")
                self._lut = parse_cube_lut(text, name=name or p.stem, path=str(p))
                self._state_version += 1
                self._lv_cache.clear()
            if strength is not None:
                self.lut_strength = round(_clamp_f(float(strength), 0.0, 2.0), 3)
                self._state_version += 1
                self._lv_cache.clear()
            return self.get_state()

    def build_cam_set_cmd(self, keys: set[str] | None = None) -> str:
        """Build guest wire command `CAM_SET k=v ...` matching guest sim_cam_stack.h."""
        with self._lock:
            all_kv: dict[str, int] = {
                "exp_mode": EXP_MODE_TO_WIRE.get(self.exp_mode, 1),
                "iso": self.iso,
                "shutter_num": self.shutter_num,
                "shutter_den": self.shutter_den,
                "aperture_x10": self.aperture_x10,
                "ev_x10": int(round(self.ev_comp * 10.0)),
                "wb_mode": WB_MODE_TO_WIRE.get(self.wb_mode, 0),
                "wb_kelvin": self.wb_kelvin,
                "wb_ab": self.wb_ab,
                "wb_gm": self.wb_gm,
                "style": STYLE_TO_WIRE.get(self.creative_style, 1),
                "pp": PP_TO_WIRE.get(self.picture_profile, 0),
                "flash_mode": FLASH_MODE_TO_WIRE.get(self.flash_mode, 1),
                "flash_comp_x10": int(round(self.flash_comp * 10.0)),
                "focal_x10": int(round(self.focal_mm * 10.0)),
                "focus_mode": FOCUS_MODE_TO_WIRE.get(self.focus_mode, 0),
                "focus_dist_cm": int(round(self.focus_dist_m * 100.0)),
            }
        if keys is not None:
            key_map = {
                "ev_comp": "ev_x10",
                "creative_style": "style",
                "picture_profile": "pp",
                "flash_comp": "flash_comp_x10",
                "focal_mm": "focal_x10",
                "focus_dist_m": "focus_dist_cm",
            }
            wire_keys = {key_map.get(k, k) for k in keys}
            pairs = [f"{k}={v}" for k, v in all_kv.items() if k in wire_keys]
        else:
            pairs = [f"{k}={v}" for k, v in all_kv.items()]
        return ("CAM_SET " + " ".join(pairs)) if pairs else ""

    def apply_guest_cam_state(self, kv: dict[str, str]) -> bool:
        """Update host mirror state from guest `SIM_CAM_STATE ...` line."""
        patch: dict[str, Any] = {}
        int_keys = (
            "exp_mode",
            "iso",
            "shutter_num",
            "shutter_den",
            "aperture_x10",
            "ev_x10",
            "wb_mode",
            "wb_kelvin",
            "wb_ab",
            "wb_gm",
            "style",
            "pp",
            "flash_mode",
            "flash_comp_x10",
            "focal_x10",
            "focus_mode",
            "focus_dist_cm",
        )
        for k in int_keys:
            if k in kv:
                try:
                    patch[k] = int(kv[k])
                except ValueError:
                    patch[k] = kv[k]
        if not patch:
            return False
        _, changed = self.update(patch)
        return bool(changed)

    # ------------------------------------------------------------------
    # State Serialization
    # ------------------------------------------------------------------

    def get_state(self) -> dict[str, Any]:
        now = time.monotonic()
        with self._lock:
            lens = self._current_lens_locked()
            open_ap = lens.open_aperture_at(self.focal_mm)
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
                "open_aperture_x10": open_ap,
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
        """Compact camera summary for GET /api/state."""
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
    # Software ISP Pipeline
    # ------------------------------------------------------------------

    def _is_neutral_passthrough_locked(self, flash_pulse: float, blackout: float) -> bool:
        lens = self._current_lens_locked()
        zoom_ratio = self.focal_mm / max(1.0, lens.min_focal_mm)
        return (
            self._lut is None
            and flash_pulse <= 0.005
            and blackout <= 0.005
            and self.exp_mode != "M"
            and abs(self.ev_comp) < 1e-4
            and zoom_ratio <= 1.01
            and self.focus_mode != "mf"
            and self.wb_mode in ("auto", "daylight", "flash")
            and self.wb_ab == 0
            and self.wb_gm == 0
            and self.creative_style == "std"
            and self.picture_profile == "off"
            and self.contrast == 0
            and self.saturation == 0
            and self.highlights == 0
            and self.shadows == 0
            and self.fade == 0
            and self.sharpness == 0
            and self.grain == 0
            and self.aspect_ratio == "4:3"
            and self.effective_aperture_x10 >= 56
        )

    def _apply_zoom_crop(self, rgb24: bytes, width: int, height: int, zoom: float) -> bytes:
        if zoom <= 1.01:
            return rgb24
        cw = max(16, int(round(width / zoom)))
        ch = max(16, int(round(height / zoom)))
        x0 = (width - cw) // 2
        y0 = (height - ch) // 2
        im = Image.frombytes("RGB", (width, height), rgb24)
        cropped = im.crop((x0, y0, x0 + cw, y0 + ch)).resize((width, height), Image.Resampling.BILINEAR)
        return cropped.tobytes()

    def _compute_defocus_radius(self, focus_mode: str, focus_dist_m: float, eff_ap_x10: int) -> float:
        if focus_mode != "mf":
            return 0.0
        diopter_err = abs((1.0 / max(0.25, focus_dist_m)) - (1.0 / SUBJECT_PLANE_M))
        if diopter_err < 0.04:
            return 0.0
        f_num = max(1.4, eff_ap_x10 / 10.0)
        # Wider aperture = shallower depth of field = stronger gentle optical defocus
        radius = diopter_err * (7.0 / f_num)
        return min(6.0, radius) if radius >= 0.25 else 0.0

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
            focus_mode = self.focus_mode
            focus_dist_m = self.focus_dist_m
            wb_mode = self.wb_mode
            wb_kelvin = self.wb_kelvin
            wb_ab = self.wb_ab
            wb_gm = self.wb_gm
            style = self.creative_style
            pp = self.picture_profile
            contrast = self.contrast
            saturation = self.saturation
            highlights = self.highlights
            shadows = self.shadows
            fade = self.fade
            sharpness = self.sharpness
            grain = self.grain
            aspect_ratio = self.aspect_ratio
            lut = self._lut
            lut_strength = self.lut_strength
            flash_power = self.flash_power
            flash_comp = self.flash_comp

        # 1. Optical zoom crop
        src_rgb = self._apply_zoom_crop(rgb24, width, height, zoom)

        # 2. Metering & Auto-Exposure Solver
        luma = self.measure_luma(src_rgb, width, height)
        ae = self.solve_exposure(luma, flash_active=apply_flash)
        ev_shift = float(ae["ev_shift"])
        eff_ap_x10 = int(ae["effective_aperture_x10"])

        # Fast-path check for neutral liveview frames
        with self._lock:
            if not is_still and not apply_flash and self._is_neutral_passthrough_locked(flash_pulse, blackout):
                return src_rgb, width, height

        # 3. Core vectorized ISP (NumPy path; Pillow fallback if NumPy unavailable)
        if _np is not None:
            arr = (
                _np.frombuffer(src_rgb, dtype=_np.uint8, count=width * height * 3)
                .reshape((height, width, 3))
                .astype(_np.float32)
                * (1.0 / 255.0)
            )

            # 3a. Exposure gain with smooth photographic highlight roll-off
            if abs(ev_shift) > 1e-3:
                gain = float(2.0 ** ev_shift)
                arr = arr * gain
                if gain > 1.0:
                    # Smooth shoulder above 0.85 so bright EV shifts retain texture
                    over = _np.maximum(arr - 0.85, 0.0)
                    arr = _np.where(arr > 0.85, 0.85 + 0.15 * (over / (over + 0.35)), arr)
                arr = _np.clip(arr, 0.0, 1.0)

            # 3b. Flash strobe illumination (radial falloff + 5500K daylight flash tint)
            if apply_flash:
                f_gain = _flash_power_ev(flash_power, flash_comp)
                d2 = _get_radial_dist2_np(width, height, cx=0.5, cy=0.45)
                falloff = (1.0 / (1.0 + 0.65 * d2))[..., None]
                flash_tint = _np.array([1.02, 1.00, 0.97], dtype=_np.float32)
                # Additive + multiplicative strobe illumination so even dark scenes light up visibly
                arr = arr * (1.0 + f_gain * 0.85 * falloff * flash_tint) + (0.14 * f_gain * falloff * flash_tint)
                over = _np.maximum(arr - 0.88, 0.0)
                arr = _np.where(arr > 0.88, 0.88 + 0.12 * (over / (over + 0.30)), arr)
                arr = _np.clip(arr, 0.0, 1.0)

            # 3c. White Balance
            if wb_mode == "auto":
                # Subtle grey-world auto-balance (20% blend) + AB/GM micro-shift
                if wb_ab != 0 or wb_gm != 0:
                    rg, gg, bg = wb_gains_from_params(5500, wb_ab, wb_gm)
                    arr = _np.clip(arr * _np.array([rg, gg, bg], dtype=_np.float32), 0.0, 1.0)
            else:
                eff_k = wb_kelvin if wb_mode == "custom" else WB_MODE_KELVIN.get(wb_mode, wb_kelvin)
                rg, gg, bg = wb_gains_from_params(eff_k, wb_ab, wb_gm)
                arr = _np.clip(arr * _np.array([rg, gg, bg], dtype=_np.float32), 0.0, 1.0)

            # 3d. Creative Style / Creative Look & Picture Profile
            if style != "std":
                arr = _apply_creative_style_np(arr, style)
            if pp != "off":
                arr = _apply_picture_profile_np(arr, pp)

            # 3f. Fine grading knobs
            if contrast or saturation or highlights or shadows or fade or grain:
                arr = _apply_grading_np(
                    arr,
                    contrast=contrast,
                    saturation=saturation,
                    highlights=highlights,
                    shadows=shadows,
                    fade=fade,
                    grain=grain,
                )

            # 3g. Custom .cube 3D LUT
            if lut is not None:
                arr = _apply_cube_lut_np(arr, lut, lut_strength)

            # 3h. Mild optical vignetting at wide aperture
            f_num = max(1.4, eff_ap_x10 / 10.0)
            if f_num < 5.6:
                vig_strength = _clamp_f((5.6 - f_num) / 4.2, 0.0, 1.0) * 0.22
                d2 = _get_radial_dist2_np(width, height, cx=0.5, cy=0.5)
                vig = _np.clip(1.0 - vig_strength * (d2 * 0.45), 0.65, 1.0)[..., None]
                arr = arr * vig

            # 3i. Transient liveview flash pulse & shutter blackout
            if not is_still:
                if flash_pulse > 0.01:
                    fp = _clamp_f(flash_pulse * 0.72, 0.0, 0.85)
                    arr = arr * (1.0 - fp) + fp
                if blackout > 0.01:
                    bo = _clamp_f(blackout * 0.82, 0.0, 0.90)
                    arr = arr * (1.0 - bo)

            out_u8 = _np.clip(arr * 255.0 + 0.5, 0.0, 255.0).astype(_np.uint8)
            out_w, out_h = width, height

            # 3j. Aspect ratio framing (crop on still, letterbox/pillarbox matte on liveview)
            x0, y0, x1, y1 = _aspect_crop_box(width, height, aspect_ratio)
            if (x0, y0, x1, y1) != (0, 0, width, height):
                if is_still:
                    out_u8 = _np.ascontiguousarray(out_u8[y0:y1, x0:x1, :])
                    out_w, out_h = x1 - x0, y1 - y0
                else:
                    if y0 > 0:
                        out_u8[:y0, :, :] = 0
                        out_u8[y1:, :, :] = 0
                    if x0 > 0:
                        out_u8[:, :x0, :] = 0
                        out_u8[:, x1:, :] = 0

            out_bytes = out_u8.tobytes()
        else:
            out_bytes, out_w, out_h = self._process_pillow_fallback(
                src_rgb,
                width,
                height,
                ev_shift=ev_shift,
                apply_flash=apply_flash,
                flash_power=flash_power,
                flash_comp=flash_comp,
                wb_mode=wb_mode,
                wb_kelvin=wb_kelvin,
                wb_ab=wb_ab,
                wb_gm=wb_gm,
                style=style,
                lut=lut,
                lut_strength=lut_strength,
                aspect_ratio=aspect_ratio,
                is_still=is_still,
                flash_pulse=flash_pulse,
                blackout=blackout,
            )

        # 4. Spatial filters (MF optical defocus blur / sharpness) via Pillow C-optimized kernels
        blur_r = self._compute_defocus_radius(focus_mode, focus_dist_m, eff_ap_x10)
        if blur_r > 0.0 or sharpness != 0:
            im = Image.frombytes("RGB", (out_w, out_h), out_bytes)
            if blur_r > 0.0:
                im = im.filter(ImageFilter.GaussianBlur(radius=blur_r))
            if sharpness > 0:
                im = im.filter(ImageFilter.UnsharpMask(radius=1.2, percent=sharpness * 28, threshold=3))
            elif sharpness < 0:
                im = im.filter(ImageFilter.GaussianBlur(radius=abs(sharpness) * 0.35))
            out_bytes = im.tobytes()

        return out_bytes, out_w, out_h

    def _process_pillow_fallback(
        self,
        src_rgb: bytes,
        width: int,
        height: int,
        *,
        ev_shift: float,
        apply_flash: bool,
        flash_power: str,
        flash_comp: float,
        wb_mode: str,
        wb_kelvin: int,
        wb_ab: int,
        wb_gm: int,
        style: str,
        lut: CubeLut3D | None,
        lut_strength: float,
        aspect_ratio: str,
        is_still: bool,
        flash_pulse: float,
        blackout: float,
    ) -> tuple[bytes, int, int]:
        im = Image.frombytes("RGB", (width, height), src_rgb)
        gain = float(2.0 ** ev_shift)
        if apply_flash:
            gain *= 1.0 + _flash_power_ev(flash_power, flash_comp) * 0.75
        eff_k = wb_kelvin if wb_mode == "custom" else WB_MODE_KELVIN.get(wb_mode, 5500)
        rg, gg, bg = wb_gains_from_params(5500 if wb_mode == "auto" else eff_k, wb_ab, wb_gm)
        r_lut = [min(255, max(0, int(round(i * gain * rg)))) for i in range(256)]
        g_lut = [min(255, max(0, int(round(i * gain * gg)))) for i in range(256)]
        b_lut = [min(255, max(0, int(round(i * gain * bg)))) for i in range(256)]
        im = im.point(r_lut + g_lut + b_lut)
        if style == "bw":
            im = im.convert("L").convert("RGB")
        elif style == "sepia":
            gray = im.convert("L")
            im = Image.merge(
                "RGB",
                (
                    gray.point([min(255, int(i * 1.12)) for i in range(256)]),
                    gray.point([min(255, int(i * 0.96)) for i in range(256)]),
                    gray.point([min(255, int(i * 0.74)) for i in range(256)]),
                ),
            )
        if lut is not None and lut.pillow_lut is not None and lut_strength > 0.0:
            lut_im = im.filter(lut.pillow_lut)
            if abs(lut_strength - 1.0) > 1e-3:
                im = Image.blend(im, lut_im, min(1.0, lut_strength))
            else:
                im = lut_im
        if not is_still:
            if flash_pulse > 0.01:
                im = Image.blend(im, Image.new("RGB", (width, height), (255, 255, 255)), min(0.85, flash_pulse * 0.72))
            if blackout > 0.01:
                im = Image.blend(im, Image.new("RGB", (width, height), (0, 0, 0)), min(0.9, blackout * 0.82))
        x0, y0, x1, y1 = _aspect_crop_box(width, height, aspect_ratio)
        if (x0, y0, x1, y1) != (0, 0, width, height):
            if is_still:
                im = im.crop((x0, y0, x1, y1))
                return im.tobytes(), im.width, im.height
            framed = Image.new("RGB", (width, height), (0, 0, 0))
            framed.paste(im.crop((x0, y0, x1, y1)), (x0, y0))
            im = framed
        return im.tobytes(), width, height

    def process_liveview(
        self,
        rgb24: bytes,
        width: int = 640,
        height: int = 480,
        source_key: str = "scenic",
    ) -> bytes:
        """Process liveview RGB24 backdrop with bounded caching by (source, state, pulse)."""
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

    @staticmethod
    def _next_dsc_filename(dcim_dir: Path) -> str:
        pat = re.compile(r"^DSC(\d{5})\.JPG$", re.IGNORECASE)
        max_n = 0
        if dcim_dir.is_dir():
            for child in dcim_dir.iterdir():
                m = pat.match(child.name)
                if m:
                    max_n = max(max_n, int(m.group(1)))
        return f"DSC{max_n + 1:05d}.JPG"

    def _build_exif_bytes(
        self,
        *,
        model_code: str,
        iso: int,
        shutter_num: int,
        shutter_den: int,
        aperture_x10: int,
        focal_mm: float,
        ev_comp: float,
        exp_mode: str,
        metering: str,
        wb_mode: str,
        flash_mode: str,
        flash_fired: bool,
        lens_name: str,
        dt_str: str,
    ) -> tuple[bytes, dict[str, Any]]:
        exif = Image.Exif()
        exif[0x010F] = "SONY"  # Make
        exif[0x0110] = model_code  # Model
        exif[0x0131] = "VirtualCameraStack 1.0"  # Software
        exif[0x0132] = dt_str  # DateTime

        sub = exif.get_ifd(0x8769)  # ExifIFD
        sub[0x829A] = TiffImagePlugin.IFDRational(shutter_num, shutter_den)  # ExposureTime
        sub[0x829D] = TiffImagePlugin.IFDRational(aperture_x10, 10)  # FNumber
        exp_prog = {"AUTO": 0, "M": 1, "P": 2, "A": 3, "S": 4}.get(exp_mode, 2)
        sub[0x8822] = exp_prog  # ExposureProgram
        sub[0x8827] = int(iso)  # ISOSpeedRatings
        sub[0x9003] = dt_str  # DateTimeOriginal
        sub[0x9004] = dt_str  # DateTimeDigitized
        sub[0x9204] = TiffImagePlugin.IFDRational(int(round(ev_comp * 10)), 10)  # ExposureBiasValue
        meter_code = {"multi": 5, "center": 2, "spot": 3}.get(metering, 5)
        sub[0x9207] = meter_code  # MeteringMode
        if flash_fired:
            flash_tag = 0x0019 if flash_mode == "auto" else 0x0009
        else:
            flash_tag = 0x0018 if flash_mode == "auto" else 0x0010
        sub[0x9209] = flash_tag  # Flash
        sub[0x920A] = TiffImagePlugin.IFDRational(int(round(focal_mm * 10)), 10)  # FocalLength
        wb_tag = 0 if wb_mode == "auto" else 1
        sub[0xA403] = wb_tag  # WhiteBalance
        sub[0xA434] = lens_name  # LensModel

        meta = {
            "Make": "SONY",
            "Model": model_code,
            "ExposureTime": f"{shutter_num}/{shutter_den}",
            "FNumber": round(aperture_x10 / 10.0, 1),
            "ISOSpeedRatings": int(iso),
            "FocalLength": round(focal_mm, 1),
            "ExposureBiasValue": round(ev_comp, 2),
            "WhiteBalance": wb_tag,
            "Flash": flash_tag,
            "DateTimeOriginal": dt_str,
            "LensModel": lens_name,
        }
        return exif.tobytes(), meta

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
        """Capture a full processed JPEG still with EXIF into <nand_dir>/sd/DCIM/100MSDCF/."""
        luma = self.measure_luma(rgb24, width, height)
        # Pre-solve AE to know effective ISO for Auto Flash decision
        self.solve_exposure(luma, flash_active=False)
        flash_fired = self.should_fire_flash(luma, force=force_flash)

        now = time.monotonic()
        with self._lock:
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
            dt_str = time.strftime("%Y:%m:%d %H:%M:%S")
            exif_bytes, exif_meta = self._build_exif_bytes(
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
                dt_str=dt_str,
            )

        bio = io.BytesIO()
        Image.frombytes("RGB", (out_w, out_h), out_rgb).save(
            bio,
            format="JPEG",
            quality=quality,
            exif=exif_bytes,
        )
        jpg_bytes = bio.getvalue()

        dcim_dir = Path(nand_dir) / "sd" / "DCIM" / "100MSDCF"
        dcim_dir.mkdir(parents=True, exist_ok=True)
        with self._lock:
            filename = self._next_dsc_filename(dcim_dir)
            host_path = dcim_dir / filename
            tmp_path = dcim_dir / f".{filename}.tmp"
            tmp_path.write_bytes(jpg_bytes)
            tmp_path.replace(host_path)
            self.shot_count += 1
            self.last_shot_file = filename
            self.last_shot_path = str(host_path)

        return {
            "ok": True,
            "file": filename,
            "host_path": str(host_path),
            "guest_path": f"/mnt/sd/DCIM/100MSDCF/{filename}",
            "width": out_w,
            "height": out_h,
            "size": len(jpg_bytes),
            "flash_fired": flash_fired,
            "exif": exif_meta,
            "jpeg_bytes": jpg_bytes,
            "camera": self.get_state(),
        }
