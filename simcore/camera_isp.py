"""Stateless color science, .cube LUT parser, software ISP pipeline, and EXIF writer."""
from __future__ import annotations

from dataclasses import dataclass
import math
from pathlib import Path
import re
from typing import Any

from PIL import Image, ImageFilter, TiffImagePlugin

from .camera_presets import (
    SUBJECT_PLANE_M,
    WB_MODE_KELVIN,
    aspect_crop_box,
    clamp_f,
    clamp_i,
    flash_power_ev,
)

try:
    import numpy as _np
except ImportError:
    _np = None  # type: ignore[assignment]

_RADIAL_CACHE: dict[tuple[int, int, float, float], Any] = {}
_GRAIN_CACHE: dict[tuple[int, int], Any] = {}
_PP_CURVE_CACHE: dict[str, Any] = {}
_DCF_DIR_PATTERN = re.compile(r"^([1-9]\d{2})MSDCF$", re.IGNORECASE)
_DCF_FILE_PATTERN = re.compile(r"^DSC0(\d{4})\.JPG$", re.IGNORECASE)
_LIGHT_SOURCE_MAP: dict[str, int] = {
    "auto": 0,
    "daylight": 1,
    "fluorescent": 2,
    "tungsten": 3,
    "flash": 4,
    "cloudy": 10,
    "shade": 11,
    "custom": 255,
    "ctemp": 255,
    "underwater": 255,
}

# ---------------------------------------------------------------------------
# .cube 3D/1D LUT parsing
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
# White Balance & Color Helpers
# ---------------------------------------------------------------------------


def _kelvin_to_rgb_unit(kelvin: float) -> tuple[float, float, float]:
    """Approximate Planckian blackbody RGB color (Tanner Helland fit) in [0..1]."""
    t = clamp_f(kelvin, 1500.0, 12000.0) / 100.0
    if t <= 66.0:
        r = 255.0
        g = 99.4708025861 * math.log(max(1.0, t)) - 161.1195681661
        b = 0.0 if t <= 19.0 else 138.5177312231 * math.log(max(1.0, t - 10.0)) - 305.0447927307
    else:
        r = 329.698727446 * ((t - 60.0) ** -0.1332047592)
        g = 288.1221695283 * ((t - 60.0) ** -0.0755148492)
        b = 255.0
    return (
        clamp_f(r, 1.0, 255.0) / 255.0,
        clamp_f(g, 1.0, 255.0) / 255.0,
        clamp_f(b, 1.0, 255.0) / 255.0,
    )


_REF_5500K_RGB = _kelvin_to_rgb_unit(5500.0)


def wb_gains_from_params(kelvin: int, ab: int, gm: int) -> tuple[float, float, float]:
    """Compute camera RGB white balance multipliers."""
    k_rgb = _kelvin_to_rgb_unit(float(kelvin))
    r_gain = _REF_5500K_RGB[0] / k_rgb[0]
    g_gain = _REF_5500K_RGB[1] / k_rgb[1]
    b_gain = _REF_5500K_RGB[2] / k_rgb[2]

    r_gain /= g_gain
    b_gain /= g_gain
    g_gain = 1.0

    ab_f = clamp_i(ab, -9, 9) * 0.032
    gm_f = clamp_i(gm, -9, 9) * 0.028
    r_gain *= max(0.55, 1.0 + ab_f + gm_f * 0.5)
    g_gain *= max(0.55, 1.0 - gm_f)
    b_gain *= max(0.55, 1.0 - ab_f + gm_f * 0.5)

    luma_scale = 0.2126 * r_gain + 0.7152 * g_gain + 0.0722 * b_gain
    if luma_scale > 1e-4:
        r_gain /= luma_scale
        g_gain /= luma_scale
        b_gain /= luma_scale
    return (
        clamp_f(r_gain, 0.35, 2.4),
        clamp_f(g_gain, 0.45, 1.9),
        clamp_f(b_gain, 0.35, 2.4),
    )


# ---------------------------------------------------------------------------
# Metering & Optics
# ---------------------------------------------------------------------------


def measure_luma_rgb24(
    rgb24: bytes,
    width: int,
    height: int,
    metering: str,
    af_x: float,
    af_y: float,
) -> float:
    """Measure metered luminance in [0.01, 1.0] according to metering mode."""
    if _np is not None:
        arr = _np.frombuffer(rgb24, dtype=_np.uint8, count=width * height * 3).reshape((height, width, 3))
        sub = arr[::4, ::4, :].astype(_np.float32) * (1.0 / 255.0)
        y = 0.2126 * sub[..., 0] + 0.7152 * sub[..., 1] + 0.0722 * sub[..., 2]
        sh, sw = y.shape
        if metering == "spot":
            cx = int(clamp_f(af_x, 0.05, 0.95) * sw)
            cy = int(clamp_f(af_y, 0.05, 0.95) * sh)
            rx = max(1, sw // 12)
            ry = max(1, sh // 12)
            patch = y[max(0, cy - ry) : min(sh, cy + ry + 1), max(0, cx - rx) : min(sw, cx + rx + 1)]
            val = float(patch.mean()) if patch.size else float(y.mean())
        elif metering == "center":
            y0, y1 = int(sh * 0.25), max(int(sh * 0.75), int(sh * 0.25) + 1)
            x0, x1 = int(sw * 0.25), max(int(sw * 0.75), int(sw * 0.25) + 1)
            val = 0.65 * float(y[y0:y1, x0:x1].mean()) + 0.35 * float(y.mean())
        else:
            val = float(y.mean())
        return clamp_f(val, 0.01, 1.0)

    gray = Image.frombytes("RGB", (width, height), rgb24).resize((32, 24), Image.Resampling.BILINEAR).convert("L")
    if metering == "spot":
        cx = int(clamp_f(af_x, 0.1, 0.9) * 32)
        cy = int(clamp_f(af_y, 0.1, 0.9) * 24)
        px = gray.crop((max(0, cx - 3), max(0, cy - 3), min(32, cx + 4), min(24, cy + 4))).tobytes()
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
    return clamp_f(val, 0.01, 1.0)


def apply_zoom_crop(rgb24: bytes, width: int, height: int, zoom: float) -> bytes:
    if zoom <= 1.01:
        return rgb24
    cw = max(16, int(round(width / zoom)))
    ch = max(16, int(round(height / zoom)))
    x0 = (width - cw) // 2
    y0 = (height - ch) // 2
    im = Image.frombytes("RGB", (width, height), rgb24)
    return im.crop((x0, y0, x0 + cw, y0 + ch)).resize((width, height), Image.Resampling.BILINEAR).tobytes()


def compute_defocus_radius(focus_mode: str, focus_dist_m: float, eff_ap_x10: int) -> float:
    if focus_mode != "mf":
        return 0.0
    diopter_err = abs((1.0 / max(0.25, focus_dist_m)) - (1.0 / SUBJECT_PLANE_M))
    if diopter_err < 0.04:
        return 0.0
    f_num = max(1.4, eff_ap_x10 / 10.0)
    radius = diopter_err * (7.0 / f_num)
    return min(6.0, radius) if radius >= 0.25 else 0.0


# ---------------------------------------------------------------------------
# NumPy Vectorized ISP Kernels
# ---------------------------------------------------------------------------


def _luma(arr: Any) -> Any:
    return (0.2126 * arr[..., 0] + 0.7152 * arr[..., 1] + 0.0722 * arr[..., 2])[..., None]


def _adjust_sat(arr: Any, factor: float) -> Any:
    luma = _luma(arr)
    return luma + (arr - luma) * factor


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


def apply_cube_lut_np(arr: Any, lut: CubeLut3D, strength: float) -> Any:
    """Apply 3D or 1D .cube LUT with vectorized trilinear interpolation."""
    if strength <= 1e-4:
        return arr
    dmin = _np.array(lut.domain_min, dtype=_np.float32)
    dmax = _np.array(lut.domain_max, dtype=_np.float32)
    span = _np.maximum(dmax - dmin, 1e-6)
    norm = _np.clip((arr - dmin) / span, 0.0, 1.0)

    n = lut.size
    if lut.is_1d:
        pos = norm * (n - 1)
        i0 = _np.minimum(_np.floor(pos).astype(_np.int32), n - 2)
        f = pos - i0
        out = _np.empty_like(arr)
        for c in range(3):
            v0 = lut.table_np[i0[..., c], c]
            v1 = lut.table_np[i0[..., c] + 1, c]
            out[..., c] = v0 + (v1 - v0) * f[..., c]
    else:
        scaled = norm * (n - 1)
        r0 = _np.minimum(_np.floor(scaled[..., 0]).astype(_np.int32), n - 2)
        g0 = _np.minimum(_np.floor(scaled[..., 1]).astype(_np.int32), n - 2)
        b0 = _np.minimum(_np.floor(scaled[..., 2]).astype(_np.int32), n - 2)
        fr = (scaled[..., 0] - r0)[..., None]
        fg = (scaled[..., 1] - g0)[..., None]
        fb = (scaled[..., 2] - b0)[..., None]

        t = lut.table_np
        c00 = t[r0, g0, b0] + (t[r0, g0, b0 + 1] - t[r0, g0, b0]) * fb
        c01 = t[r0, g0 + 1, b0] + (t[r0, g0 + 1, b0 + 1] - t[r0, g0 + 1, b0]) * fb
        c10 = t[r0 + 1, g0, b0] + (t[r0 + 1, g0, b0 + 1] - t[r0 + 1, g0, b0]) * fb
        c11 = t[r0 + 1, g0 + 1, b0] + (t[r0 + 1, g0 + 1, b0 + 1] - t[r0 + 1, g0 + 1, b0]) * fb
        c0 = c00 + (c01 - c00) * fg
        c1 = c10 + (c11 - c10) * fg
        out = c0 + (c1 - c0) * fr

    if abs(strength - 1.0) > 1e-4:
        out = arr + (out - arr) * float(strength)
    return _np.clip(out, 0.0, 1.0)


def apply_creative_style_np(arr: Any, style: str) -> Any:
    """Apply Sony Creative Style / Creative Look color transform in float32 [0..1]."""
    if style == "std":
        return arr

    if style == "bw":
        mono = _np.clip((_luma(arr) - 0.5) * 1.12 + 0.5, 0.0, 1.0)
        return _np.repeat(mono, 3, axis=-1)
    if style == "sepia":
        mono = _np.clip((_luma(arr) - 0.5) * 1.06 + 0.5, 0.0, 1.0)
        return _np.clip(mono * _np.array([1.14, 0.96, 0.74], dtype=_np.float32), 0.0, 1.0)
    if style == "vivid":
        return _np.clip((_adjust_sat(arr, 1.38) - 0.5) * 1.14 + 0.5, 0.0, 1.0)
    if style == "neutral":
        return _np.clip((_adjust_sat(arr, 0.80) - 0.5) * 0.86 + 0.5, 0.0, 1.0)
    if style == "clear":
        out = (arr - 0.5) * 1.16 + 0.51
        return _np.clip(out * _np.array([0.98, 1.00, 1.03], dtype=_np.float32), 0.0, 1.0)
    if style == "deep":
        out = _adjust_sat(_np.power(_np.clip(arr, 0.0, 1.0), 1.16), 1.20)
        return _np.clip(out, 0.0, 1.0)
    if style == "light":
        out = _adjust_sat(_np.power(_np.clip(arr, 0.0, 1.0), 0.86) * 0.95 + 0.04, 0.92)
        return _np.clip(out, 0.0, 1.0)
    if style == "portrait":
        out = (arr - 0.5) * 0.94 + 0.51
        return _np.clip(out * _np.array([1.05, 1.00, 0.96], dtype=_np.float32), 0.0, 1.0)
    if style == "landscape":
        out = _adjust_sat((arr - 0.5) * 1.12 + 0.5, 1.24)
        return _np.clip(out * _np.array([0.98, 1.04, 1.05], dtype=_np.float32), 0.0, 1.0)
    if style == "sunset":
        out = _adjust_sat(arr * _np.array([1.18, 0.99, 0.80], dtype=_np.float32), 1.18)
        return _np.clip(out, 0.0, 1.0)
    if style == "autumn":
        out = _adjust_sat(arr * _np.array([1.14, 1.01, 0.84], dtype=_np.float32), 1.22)
        return _np.clip(out, 0.0, 1.0)
    if style == "night":
        out = (_np.power(_np.clip(arr, 0.0, 1.0), 1.10) - 0.5) * 1.12 + 0.48
        return _np.clip(out * _np.array([0.92, 0.97, 1.10], dtype=_np.float32), 0.0, 1.0)
    if style == "fl":
        out = (arr * 0.93 + 0.035 - 0.48) * 1.12 + 0.48
        l2 = _luma(out)
        out = (l2 + (out - l2) * 0.88) * _np.array([1.04, 0.99, 0.93], dtype=_np.float32)
        shadow_w = _np.clip(1.0 - l2 * 2.0, 0.0, 1.0)
        out = out + shadow_w * _np.array([-0.015, 0.012, 0.025], dtype=_np.float32)
        return _np.clip(out, 0.0, 1.0)
    if style == "in":
        out = _adjust_sat(arr * 0.86 + 0.08, 0.78)
        return _np.clip(out * _np.array([1.03, 1.03, 0.92], dtype=_np.float32), 0.0, 1.0)
    if style == "sh":
        out = _adjust_sat(_np.power(_np.clip(arr, 0.0, 1.0), 0.78) * 0.90 + 0.09, 0.76)
        return _np.clip(out, 0.0, 1.0)
    return arr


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


def apply_picture_profile_np(arr: Any, pp: str) -> Any:
    """Apply Sony Picture Profile / Log / HLG transfer curve in float32 [0..1]."""
    if pp == "off":
        return arr

    curve_specs: dict[str, tuple[str, float]] = {
        "slog3": ("slog3", 0.62),
        "pp8": ("slog3", 0.68),
        "pp9": ("slog3", 0.68),
        "slog2": ("slog2", 0.65),
        "pp7": ("slog2", 0.65),
        "hlg": ("hlg", 1.08),
        "pp10": ("hlg", 1.08),
        "pp3": ("pp3", 1.0),
        "pp5": ("pp5", 0.88),
        "pp6": ("pp6", 0.84),
    }
    if pp in curve_specs:
        kind, sat = curve_specs[pp]
        lut = _get_pp_curve_np(kind)
        out = lut[_np.clip((arr * 1023.0 + 0.5).astype(_np.int32), 0, 1023)]
        return out if sat == 1.0 else _np.clip(_adjust_sat(out, sat), 0.0, 1.0)
    if pp == "pp1":
        return _np.clip((arr - 0.5) * 0.96 + 0.50, 0.0, 1.0)
    if pp == "pp2":
        return _np.clip((arr - 0.5) * 1.04 + 0.50, 0.0, 1.0)
    if pp == "pp4":
        return _np.clip(_adjust_sat(arr, 0.94), 0.0, 1.0)
    return arr


def apply_grading_np(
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
        out = _np.clip(out + (out * out) * (highlights * 0.032), 0.0, 1.0)
    if shadows != 0:
        inv = 1.0 - out
        mask = inv * inv * out * 2.5 + inv * inv * 0.35
        out = _np.clip(out + mask * (shadows * 0.032), 0.0, 1.0)
    if contrast != 0:
        out = _np.clip((out - 0.5) * (1.0 + contrast * 0.075) + 0.5, 0.0, 1.0)
    if saturation != 0:
        out = _np.clip(_adjust_sat(out, max(0.0, 1.0 + saturation * 0.11)), 0.0, 1.0)
    if fade > 0:
        f_amt = fade * 0.022
        out = out * (1.0 - f_amt) + f_amt
    if grain > 0:
        h, w = out.shape[0], out.shape[1]
        out = _np.clip(out + _get_grain_tile_np(w, h) * (grain * 0.016), 0.0, 1.0)
    return out


# ---------------------------------------------------------------------------
# Full ISP Execution (NumPy fast path + compact Pillow fallback)
# ---------------------------------------------------------------------------


def _effective_wb_gains(wb_mode: str, wb_kelvin: int, wb_ab: int, wb_gm: int) -> tuple[float, float, float] | None:
    if wb_mode == "auto":
        if wb_ab == 0 and wb_gm == 0:
            return None
        return wb_gains_from_params(5500, wb_ab, wb_gm)
    eff_k = wb_kelvin if wb_mode in ("custom", "ctemp") else WB_MODE_KELVIN.get(wb_mode, wb_kelvin)
    return wb_gains_from_params(eff_k, wb_ab, wb_gm)


def _process_pillow_fallback(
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
        gain *= 1.0 + flash_power_ev(flash_power, flash_comp) * 0.75
    rg, gg, bg = _effective_wb_gains(wb_mode, wb_kelvin, wb_ab, wb_gm) or (1.0, 1.0, 1.0)
    lut_rgb = (
        [min(255, max(0, int(round(i * gain * rg)))) for i in range(256)]
        + [min(255, max(0, int(round(i * gain * gg)))) for i in range(256)]
        + [min(255, max(0, int(round(i * gain * bg)))) for i in range(256)]
    )
    im = im.point(lut_rgb)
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
        im = Image.blend(im, lut_im, min(1.0, lut_strength)) if abs(lut_strength - 1.0) > 1e-3 else lut_im
    if not is_still:
        if flash_pulse > 0.01:
            im = Image.blend(im, Image.new("RGB", (width, height), (255, 255, 255)), min(0.85, flash_pulse * 0.72))
        if blackout > 0.01:
            im = Image.blend(im, Image.new("RGB", (width, height), (0, 0, 0)), min(0.9, blackout * 0.82))
    x0, y0, x1, y1 = aspect_crop_box(width, height, aspect_ratio)
    if (x0, y0, x1, y1) != (0, 0, width, height):
        if is_still:
            im = im.crop((x0, y0, x1, y1))
            return im.tobytes(), im.width, im.height
        framed = Image.new("RGB", (width, height), (0, 0, 0))
        framed.paste(im.crop((x0, y0, x1, y1)), (x0, y0))
        im = framed
    return im.tobytes(), width, height


def run_isp_pipeline(
    src_rgb: bytes,
    width: int,
    height: int,
    *,
    ev_shift: float,
    eff_ap_x10: int,
    focus_mode: str,
    focus_dist_m: float,
    wb_mode: str,
    wb_kelvin: int,
    wb_ab: int,
    wb_gm: int,
    style: str,
    pp: str,
    contrast: int,
    saturation: int,
    highlights: int,
    shadows: int,
    fade: int,
    sharpness: int,
    grain: int,
    aspect_ratio: str,
    lut: CubeLut3D | None,
    lut_strength: float,
    flash_power: str,
    flash_comp: float,
    is_still: bool = False,
    apply_flash: bool = False,
    flash_pulse: float = 0.0,
    blackout: float = 0.0,
) -> tuple[bytes, int, int]:
    """Execute software ISP pixel pipeline + spatial filters -> (rgb24, out_w, out_h)."""
    if _np is not None:
        arr = (
            _np.frombuffer(src_rgb, dtype=_np.uint8, count=width * height * 3)
            .reshape((height, width, 3))
            .astype(_np.float32)
            * (1.0 / 255.0)
        )
        if abs(ev_shift) > 1e-3:
            gain = float(2.0 ** ev_shift)
            arr = arr * gain
            if gain > 1.0:
                over = _np.maximum(arr - 0.85, 0.0)
                arr = _np.where(arr > 0.85, 0.85 + 0.15 * (over / (over + 0.35)), arr)
            arr = _np.clip(arr, 0.0, 1.0)

        if apply_flash:
            f_gain = flash_power_ev(flash_power, flash_comp)
            d2 = _get_radial_dist2_np(width, height, cx=0.5, cy=0.45)
            falloff = (1.0 / (1.0 + 0.65 * d2))[..., None]
            flash_tint = _np.array([1.02, 1.00, 0.97], dtype=_np.float32)
            arr = arr * (1.0 + f_gain * 0.85 * falloff * flash_tint) + (0.14 * f_gain * falloff * flash_tint)
            over = _np.maximum(arr - 0.88, 0.0)
            arr = _np.where(arr > 0.88, 0.88 + 0.12 * (over / (over + 0.30)), arr)
            arr = _np.clip(arr, 0.0, 1.0)

        wb_gains = _effective_wb_gains(wb_mode, wb_kelvin, wb_ab, wb_gm)
        if wb_gains is not None:
            arr = _np.clip(arr * _np.array(wb_gains, dtype=_np.float32), 0.0, 1.0)

        if style != "std":
            arr = apply_creative_style_np(arr, style)
        if pp != "off":
            arr = apply_picture_profile_np(arr, pp)
        if contrast or saturation or highlights or shadows or fade or grain:
            arr = apply_grading_np(
                arr,
                contrast=contrast,
                saturation=saturation,
                highlights=highlights,
                shadows=shadows,
                fade=fade,
                grain=grain,
            )
        if lut is not None:
            arr = apply_cube_lut_np(arr, lut, lut_strength)

        f_num = max(1.4, eff_ap_x10 / 10.0)
        if f_num < 5.6:
            vig_strength = clamp_f((5.6 - f_num) / 4.2, 0.0, 1.0) * 0.22
            d2 = _get_radial_dist2_np(width, height, cx=0.5, cy=0.5)
            arr = arr * _np.clip(1.0 - vig_strength * (d2 * 0.45), 0.65, 1.0)[..., None]

        if not is_still:
            if flash_pulse > 0.01:
                fp = clamp_f(flash_pulse * 0.72, 0.0, 0.85)
                arr = arr * (1.0 - fp) + fp
            if blackout > 0.01:
                bo = clamp_f(blackout * 0.82, 0.0, 0.90)
                arr = arr * (1.0 - bo)

        out_u8 = _np.clip(arr * 255.0 + 0.5, 0.0, 255.0).astype(_np.uint8)
        out_w, out_h = width, height
        x0, y0, x1, y1 = aspect_crop_box(width, height, aspect_ratio)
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
        out_bytes, out_w, out_h = _process_pillow_fallback(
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

    blur_r = compute_defocus_radius(focus_mode, focus_dist_m, eff_ap_x10)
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


# ---------------------------------------------------------------------------
# EXIF & DCF Naming
# ---------------------------------------------------------------------------


def list_dcf_photos(dcim_root: Path) -> list[tuple[int, int, str, str, Path]]:
    """List valid Sony DCF 2.0 JPEGs under a DCIM root sorted by (folder_num, file_num)."""
    photos: list[tuple[int, int, str, str, Path]] = []
    if not dcim_root.is_dir():
        return photos
    for sub in dcim_root.iterdir():
        if not sub.is_dir() or sub.name.startswith("."):
            continue
        dm = _DCF_DIR_PATTERN.match(sub.name)
        if not dm:
            continue
        folder_num = int(dm.group(1))
        for child in sub.iterdir():
            if child.name.startswith(".") or not child.is_file():
                continue
            fm = _DCF_FILE_PATTERN.match(child.name)
            if not fm:
                continue
            file_num = int(fm.group(1))
            if 1 <= file_num <= 9999:
                photos.append((folder_num, file_num, sub.name.upper(), child.name.upper(), child))
    photos.sort(key=lambda item: (item[0], item[1], item[3]))
    return photos


def next_dsc_location(dcim_root: Path) -> tuple[str, str]:
    """Return next Sony DCF 2.0 (folder_name, filename), rolling over 100MSDCF..999MSDCF."""
    max_folder = 0
    max_file = 0
    for folder_num, file_num, _folder, _fname, _path in list_dcf_photos(dcim_root):
        if (folder_num, file_num) > (max_folder, max_file):
            max_folder, max_file = folder_num, file_num
    if max_folder == 0:
        return ("100MSDCF", "DSC00001.JPG")
    if max_file < 9999:
        return (f"{max_folder:03d}MSDCF", f"DSC0{max_file + 1:04d}.JPG")
    if max_folder >= 999:
        raise RuntimeError("DCF directory limit reached (999MSDCF/DSC09999.JPG)")
    return (f"{max_folder + 1:03d}MSDCF", "DSC00001.JPG")


def next_dsc_filename(dcim_dir: Path) -> str:
    """Return next DCF filename (or '<folder>/<filename>' when rolling over / given DCIM root)."""
    dm = _DCF_DIR_PATTERN.match(dcim_dir.name)
    if dm:
        folder, fname = next_dsc_location(dcim_dir.parent)
        return fname if folder == dcim_dir.name.upper() else f"{folder}/{fname}"
    if dcim_dir.is_dir():
        has_dcf_subdirs = any(
            child.is_dir() and not child.name.startswith(".") and _DCF_DIR_PATTERN.match(child.name)
            for child in dcim_dir.iterdir()
        )
        if not has_dcf_subdirs:
            max_n = 0
            for child in dcim_dir.iterdir():
                if child.name.startswith("."):
                    continue
                fm = _DCF_FILE_PATTERN.match(child.name)
                if fm:
                    n = int(fm.group(1))
                    if 1 <= n <= 9999:
                        max_n = max(max_n, n)
            if max_n > 0:
                if max_n < 9999:
                    return f"DSC0{max_n + 1:04d}.JPG"
                return "101MSDCF/DSC00001.JPG"
    folder, fname = next_dsc_location(dcim_dir)
    return f"{folder}/{fname}"


def _exif_level_code(val: int) -> int:
    if val < 0:
        return 1
    if val > 0:
        return 2
    return 0


def build_exif_bytes(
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
    width: int = 0,
    height: int = 0,
    lens_spec: tuple[float, float, float, float] | None = None,
    open_ap_f: float | None = None,
    crop_factor: float = 1.5,
    contrast: int = 0,
    saturation: int = 0,
    sharpness: int = 0,
) -> tuple[bytes, dict[str, Any]]:
    exif = Image.Exif()
    exif[0x010F] = "SONY"  # Make
    exif[0x0110] = model_code  # Model
    exif[0x0112] = 1  # Orientation (Horizontal / normal)
    exif[0x0131] = "VirtualCameraStack 1.0"  # Software
    exif[0x0132] = dt_str  # DateTime

    iso_i = max(0, int(iso))
    iso_u16 = min(65535, iso_i)
    eff_open_f = open_ap_f if open_ap_f is not None else (
        lens_spec[2] if lens_spec is not None else (aperture_x10 / 10.0)
    )
    max_ap_apex = round(2.0 * math.log2(max(1.0, float(eff_open_f))), 2)
    focal_35 = int(round(focal_mm * float(crop_factor)))
    light_source = _LIGHT_SOURCE_MAP.get(wb_mode, 0)
    exp_mode_tag = 1 if exp_mode == "M" else 0
    contrast_tag = _exif_level_code(int(contrast))
    saturation_tag = _exif_level_code(int(saturation))
    sharpness_tag = _exif_level_code(int(sharpness))

    sub = exif.get_ifd(0x8769)  # ExifIFD
    sub[0x829A] = TiffImagePlugin.IFDRational(shutter_num, shutter_den)
    sub[0x829D] = TiffImagePlugin.IFDRational(aperture_x10, 10)
    sub[0x8822] = {"AUTO": 0, "M": 1, "P": 2, "A": 3, "S": 4}.get(exp_mode, 2)
    sub[0x8827] = iso_u16
    sub[0x8830] = 2  # SensitivityType = RecommendedExposureIndex
    sub[0x8832] = iso_i  # RecommendedExposureIndex (32-bit safe)
    sub[0x9000] = b"0232"  # ExifVersion 2.32
    sub[0x9003] = dt_str
    sub[0x9004] = dt_str
    sub[0x9204] = TiffImagePlugin.IFDRational(int(round(ev_comp * 10)), 10)
    sub[0x9205] = TiffImagePlugin.IFDRational(int(round(max_ap_apex * 100)), 100)
    sub[0x9207] = {"multi": 5, "center": 2, "spot": 3}.get(metering, 5)
    sub[0x9208] = light_source
    if flash_fired:
        flash_tag = 0x0019 if flash_mode == "auto" else 0x0009
    else:
        flash_tag = 0x0018 if flash_mode == "auto" else 0x0010
    sub[0x9209] = flash_tag
    sub[0x920A] = TiffImagePlugin.IFDRational(int(round(focal_mm * 10)), 10)
    sub[0xA001] = 1  # ColorSpace = sRGB
    if width > 0:
        sub[0xA002] = int(width)
    if height > 0:
        sub[0xA003] = int(height)
    sub[0xA402] = exp_mode_tag
    wb_tag = 0 if wb_mode == "auto" else 1
    sub[0xA403] = wb_tag
    sub[0xA405] = focal_35
    sub[0xA408] = contrast_tag
    sub[0xA409] = saturation_tag
    sub[0xA40A] = sharpness_tag
    if lens_spec is not None and len(lens_spec) == 4:
        sub[0xA432] = tuple(
            TiffImagePlugin.IFDRational(int(round(float(v) * 10)), 10) for v in lens_spec
        )
    sub[0xA434] = lens_name

    meta: dict[str, Any] = {
        "Make": "SONY",
        "Model": model_code,
        "Orientation": 1,
        "ExifVersion": "0232",
        "ColorSpace": 1,
        "ExposureTime": f"{shutter_num}/{shutter_den}",
        "FNumber": round(aperture_x10 / 10.0, 1),
        "MaxApertureValue": max_ap_apex,
        "ISOSpeedRatings": iso_u16,
        "SensitivityType": 2,
        "RecommendedExposureIndex": iso_i,
        "FocalLength": round(focal_mm, 1),
        "FocalLengthIn35mmFilm": focal_35,
        "ExposureBiasValue": round(ev_comp, 2),
        "ExposureMode": exp_mode_tag,
        "LightSource": light_source,
        "WhiteBalance": wb_tag,
        "Flash": flash_tag,
        "Contrast": contrast_tag,
        "Saturation": saturation_tag,
        "Sharpness": sharpness_tag,
        "DateTimeOriginal": dt_str,
        "LensModel": lens_name,
    }
    if width > 0:
        meta["PixelXDimension"] = int(width)
    if height > 0:
        meta["PixelYDimension"] = int(height)
    if lens_spec is not None and len(lens_spec) == 4:
        meta["LensSpecification"] = [round(float(v), 1) for v in lens_spec]
    return exif.tobytes(), meta
