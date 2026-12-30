"""Static camera parameter registries, wire enum maps, and pure optics/math helpers."""
from __future__ import annotations

from dataclasses import dataclass
import math
from typing import Any

# ---------------------------------------------------------------------------
# Camera parameter registries & presets
# ---------------------------------------------------------------------------

EXP_MODES: tuple[str, ...] = ("AUTO", "P", "A", "S", "M")
METERING_MODES: tuple[str, ...] = ("multi", "center", "spot")
FOCUS_MODES: tuple[str, ...] = ("af-s", "af-c", "dmf", "mf")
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
    "ctemp",
    "underwater",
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
    "autumn",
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
    "ctemp": 5500,
    "underwater": 4800,
}

ISO_STEPS: tuple[int, ...] = (
    0,
    40,
    50,
    64,
    80,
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
    64000,
    80000,
    102400,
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

# Wire enum tables matching c-harness/gen1_astra/sim_cam_stack.h
EXP_MODE_TO_WIRE: dict[str, int] = {"AUTO": 0, "P": 1, "A": 2, "S": 3, "M": 4}
WIRE_TO_EXP_MODE: dict[int, str] = {v: k for k, v in EXP_MODE_TO_WIRE.items()}

WB_MODE_TO_WIRE: dict[str, int] = {
    "auto": 0,
    "daylight": 1,
    "shade": 2,
    "cloudy": 3,
    "tungsten": 4,
    "fluorescent": 5,
    "flash": 6,
    "custom": 7,
    "ctemp": 7,
    "underwater": 1,
}
WIRE_TO_WB_MODE: dict[int, str] = {
    0: "auto",
    1: "daylight",
    2: "shade",
    3: "cloudy",
    4: "tungsten",
    5: "fluorescent",
    6: "flash",
    7: "custom",
}

# Sony firmware ModelCamera (0x0b info 0x13 key 0x138) WB enum codes
WB_MODE_TO_FW: dict[str, int] = {
    "auto": 0x01,
    "daylight": 0x02,
    "cloudy": 0x03,
    "shade": 0x04,
    "fluorescent": 0x05,  # Fluor 0
    "tungsten": 0x09,
    "flash": 0x0A,
    "custom": 0x0B,       # Custom 1
    "ctemp": 0x0E,
    "underwater": 0x12,
}
FW_TO_WB_MODE: dict[int, str] = {
    0x01: "auto",
    0x02: "daylight",
    0x03: "cloudy",
    0x04: "shade",
    0x05: "fluorescent",
    0x06: "fluorescent",
    0x07: "fluorescent",
    0x08: "fluorescent",
    0x09: "tungsten",
    0x0A: "flash",
    0x0B: "custom",
    0x0C: "custom",
    0x0D: "custom",
    0x0E: "ctemp",
    0x12: "underwater",
}

# Legacy host/guest wire table (kept intact for backwards compatibility with style=...)
STYLE_TO_WIRE: dict[str, int] = {s: i + 1 for i, s in enumerate(CREATIVE_STYLES)}
WIRE_TO_STYLE: dict[int, str] = {0: "std", **{i + 1: s for i, s in enumerate(CREATIVE_STYLES)}}

# Sony firmware ModelCamera (0x0b info 0x28 key 0x181) Creative Style enum codes (cs=...)
STYLE_TO_CS_FW: dict[str, int] = {
    "std": 1,
    "vivid": 2,
    "neutral": 3,
    "portrait": 4,
    "landscape": 5,
    "bw": 6,
    "clear": 7,
    "deep": 8,
    "light": 9,
    "sunset": 10,
    "night": 11,
    "autumn": 12,
    "sepia": 13,
}
CS_FW_TO_STYLE: dict[int, str] = {v: k for k, v in STYLE_TO_CS_FW.items()}

# Sony firmware ModelStillRec (0x0f info 0x16 key 0x156) Aspect Ratio enum codes
ASPECT_TO_WIRE: dict[str, int] = {"4:3": 0, "3:2": 1, "16:9": 2, "1:1": 3}
WIRE_TO_ASPECT: dict[int, str] = {v: k for k, v in ASPECT_TO_WIRE.items()}

# Sony firmware ModelCamera (0x0b info 0x2b key 0x195) Metering Mode enum codes
METERING_TO_FW: dict[str, int] = {"multi": 1, "center": 3, "spot": 4}
FW_TO_METERING: dict[int, str] = {0: "multi", 1: "multi", 3: "center", 4: "spot", 5: "multi", 6: "spot"}

# DRO / Auto HDR wire level -> (shadow_boost, highlight_cut) grading delta
DRO_LEVEL_GRADING: dict[int, tuple[int, int]] = {
    0: (0, 0),
    1: (2, -1),   # DRO Auto
    2: (1, -1),   # DRO Lv1
    3: (2, -1),   # DRO Lv2
    4: (3, -2),   # DRO Lv3
    5: (4, -2),   # DRO Lv4
    6: (5, -3),   # DRO Lv5
    7: (3, -2),   # Auto HDR Auto
    8: (2, -1),   # Auto HDR 1EV
    9: (3, -2),   # Auto HDR 2EV
    10: (4, -2),  # Auto HDR 3EV
    11: (5, -3),  # Auto HDR 4EV
    12: (6, -4),  # Auto HDR 5EV
    13: (7, -4),  # Auto HDR 6EV
}

PP_TO_WIRE: dict[str, int] = {p: i for i, p in enumerate(PICTURE_PROFILES)}
WIRE_TO_PP: dict[int, str] = {i: p for i, p in enumerate(PICTURE_PROFILES)}

FLASH_MODE_TO_WIRE: dict[str, int] = {m: i for i, m in enumerate(FLASH_MODES)}
WIRE_TO_FLASH_MODE: dict[int, str] = {i: m for i, m in enumerate(FLASH_MODES)}

FOCUS_MODE_TO_WIRE: dict[str, int] = {"af-s": 0, "af-c": 1, "dmf": 2, "mf": 3}
WIRE_TO_FOCUS_MODE: dict[int, str] = {0: "af-s", 1: "af-c", 2: "dmf", 3: "mf"}

FLASH_SYNC_MAX_DEN = 160
FLASH_RECYCLE_SECONDS = 0.80
FLASH_PULSE_SECONDS = 0.18
SHUTTER_BLACKOUT_SECONDS = 0.12
SUBJECT_PLANE_M = 2.0
BASE_SCENE_EV100 = 10.5
TARGET_MID_LUMA = 0.45

# ---------------------------------------------------------------------------
# Pure clamping, snapping, parsing, and optics helpers
# ---------------------------------------------------------------------------


def clamp_f(val: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, float(val)))


def clamp_i(val: int, lo: int, hi: int) -> int:
    return max(lo, min(hi, int(val)))


def snap_iso(iso: float) -> int:
    cands = [x for x in ISO_STEPS if x > 0]
    return min(cands, key=lambda x: abs(math.log2(x) - math.log2(max(40.0, iso))))


def snap_aperture(ap_x10: int, min_open: int, max_closed: int) -> int:
    cands = [a for a in APERTURE_STEPS if min_open <= a <= max_closed]
    if not cands:
        return clamp_i(ap_x10, min_open, max_closed)
    return min(cands, key=lambda a: abs(a - ap_x10))


def snap_shutter(seconds: float, min_s: float = 1.0 / 4000.0, max_s: float = 30.0) -> tuple[int, int]:
    clamped = clamp_f(seconds, min_s, max_s)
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
    return f"1/{max(1, round(den / num))}"


def parse_shutter_str(raw: str) -> tuple[int, int]:
    s = raw.strip().rstrip('sS"')
    if "/" in s:
        a, b = s.split("/", 1)
        num = max(1, int(round(float(a))))
        den = max(1, int(round(float(b))))
        return snap_shutter(num / den)
    return snap_shutter(float(s))


def flash_power_ev(flash_power: str, flash_comp: float) -> float:
    """Return effective flash illumination gain factor."""
    if flash_power == "auto":
        base = 0.95
    else:
        try:
            num, den = flash_power.split("/", 1)
            frac = float(num) / max(1.0, float(den))
        except (ValueError, ZeroDivisionError):
            frac = 0.25
        base = 0.12 + 1.45 * math.sqrt(max(0.0, frac))
    return clamp_f(base * (2.0 ** (flash_comp * 0.42)), 0.05, 2.8)


def aspect_crop_box(width: int, height: int, aspect_ratio: str) -> tuple[int, int, int, int]:
    """Return (x0, y0, x1, y1) active image region for a target aspect ratio."""
    target_ratios = {"3:2": 1.5, "16:9": 16.0 / 9.0, "4:3": 4.0 / 3.0, "1:1": 1.0}
    target = target_ratios.get(aspect_ratio, 4.0 / 3.0)
    cur = width / max(1, height)
    if abs(cur - target) < 0.015:
        return (0, 0, width, height)
    if target > cur:
        new_h = max(2, int(round(width / target)) & ~1)
        y0 = (height - new_h) // 2
        return (0, y0, width, y0 + new_h)
    new_w = max(2, int(round(height * target)) & ~1)
    x0 = (width - new_w) // 2
    return (x0, 0, x0 + new_w, height)


def parse_enum_value(
    raw: Any,
    valid: tuple[str, ...],
    wire_map: dict[int, str] | None,
    name: str,
    *,
    upper: bool = False,
) -> str:
    """Normalize a string or wire-integer enum value and validate against `valid`."""
    val = str(raw).strip()
    val = val.upper() if upper else val.lower()
    if wire_map is not None and val.isdigit():
        mapped = wire_map.get(int(val))
        if mapped is not None:
            val = mapped
    if val not in valid:
        raise ValueError(f"Invalid {name}: {raw!r}")
    return val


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
        t = clamp_f((focal_mm - self.min_focal_mm) / (self.max_focal_mm - self.min_focal_mm), 0.0, 1.0)
        raw = self.open_ap_wide_x10 + t * (self.open_ap_tele_x10 - self.open_ap_wide_x10)
        return snap_aperture(int(round(raw)), self.open_ap_wide_x10, self.min_ap_x10)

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
