#!/usr/bin/env python3
"""Fast C-backed (with pure-Python/NumPy fallback) RGBA4444/XRGB8888/RGB24 live-view compositor."""
from __future__ import annotations

import ctypes
import io
from pathlib import Path
import struct
import threading
from typing import Any
from PIL import Image, ImageOps

try:
    import numpy as _np
except ImportError:
    _np = None  # type: ignore[assignment]

ROOT = Path(__file__).resolve().parent.parent
LIB_PATH = ROOT / "work" / "bin" / "libmorton_dec.so"
BACKDROPS_DIR = ROOT / "assets" / "backdrops"

_lib: ctypes.CDLL | None = None
_hash_fn = None
_dec_fn = None
_comp_fn = None
_dec_xrgb_fn = None
_comp_xrgb_fn = None
_comp_4444_n_fn = None

if LIB_PATH.is_file():
    try:
        _lib = ctypes.CDLL(str(LIB_PATH))
        _hash_fn = _lib.hash_frame64
        _hash_fn.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        _hash_fn.restype = ctypes.c_uint64

        _dec_fn = _lib.decode_morton_rgba4444
        _dec_fn.argtypes = [ctypes.c_char_p, ctypes.c_void_p]
        _dec_fn.restype = None

        _comp_fn = _lib.decode_and_compose_rgb24
        _comp_fn.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p]
        _comp_fn.restype = None

        if hasattr(_lib, "decode_xrgb8888_to_rgba"):
            _dec_xrgb_fn = _lib.decode_xrgb8888_to_rgba
            _dec_xrgb_fn.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t]
            _dec_xrgb_fn.restype = None

        if hasattr(_lib, "compose_xrgb8888_to_rgb24"):
            _comp_xrgb_fn = _lib.compose_xrgb8888_to_rgb24
            _comp_xrgb_fn.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t]
            _comp_xrgb_fn.restype = None

        if hasattr(_lib, "compose_rgba4444_over_rgb24"):
            _comp_4444_n_fn = _lib.compose_rgba4444_over_rgb24
            _comp_4444_n_fn.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t]
            _comp_4444_n_fn.restype = None
    except OSError:
        _lib = None
        _hash_fn = None
        _dec_fn = None
        _comp_fn = None
        _dec_xrgb_fn = None
        _comp_xrgb_fn = None
        _comp_4444_n_fn = None

_BACKDROP_CACHE: dict[tuple[str, int, int], Image.Image] = {}
_BACKDROP_RGB24_CACHE: dict[tuple[str, int, int], bytes] = {}

# Reusable scratch buffer for hot 640x480 live-stream JPEG path
_COMP_LOCK = threading.Lock()
_COMP_SCRATCH = bytearray(640 * 480 * 3)
_COMP_SCRATCH_PTR = ctypes.addressof((ctypes.c_char * len(_COMP_SCRATCH)).from_buffer(_COMP_SCRATCH))

_FNV1A64_OFFSET = 0xCBF29CE484222325
_FNV1A64_PRIME = 0x100000001B3
_MASK64 = 0xFFFFFFFFFFFFFFFF


def has_native_lib() -> bool:
    return _lib is not None


def fnv1a64_bytes(data: bytes | bytearray | memoryview) -> int:
    """Standard byte-wise FNV-1a 64-bit hash (used for HOSDAP02 container verification)."""
    h = _FNV1A64_OFFSET
    for b in data:
        h ^= b
        h = (h * _FNV1A64_PRIME) & _MASK64
    return h


def hash_frame64(raw_bytes: bytes) -> int:
    """Fast 64-bit frame dedup hash matching c-harness/common/frame_dec.c word-wise FNV-1a64."""
    if _hash_fn is not None:
        return int(_hash_fn(raw_bytes, len(raw_bytes)))
    n64 = len(raw_bytes) >> 3
    h = _FNV1A64_OFFSET
    if n64 > 0:
        for (v,) in struct.iter_unpack("<Q", memoryview(raw_bytes)[: n64 * 8]):
            h ^= v
            h = (h * _FNV1A64_PRIME) & _MASK64
    else:
        for b in raw_bytes:
            h ^= b
            h = (h * _FNV1A64_PRIME) & _MASK64
    return h


def get_backdrop(scene: str, width: int = 640, height: int = 480) -> Image.Image:
    key = (scene, width, height)
    if key in _BACKDROP_CACHE:
        return _BACKDROP_CACHE[key]
    if scene == "raw_black":
        img = Image.new("RGBA", (width, height), (0, 0, 0, 255))
    else:
        p = BACKDROPS_DIR / f"{scene}.jpg"
        if not p.exists():
            p = BACKDROPS_DIR / "scenic.jpg"
        if p.exists():
            img = Image.open(p).convert("RGBA").resize((width, height), Image.Resampling.BILINEAR)
        else:
            img = Image.new("RGBA", (width, height), (18, 22, 28, 255))
    _BACKDROP_CACHE[key] = img
    return img


def get_backdrop_rgb24(scene: str, width: int = 640, height: int = 480) -> bytes:
    key = (scene, width, height)
    if key in _BACKDROP_RGB24_CACHE:
        return _BACKDROP_RGB24_CACHE[key]
    if scene == "raw_black":
        rgb_bytes = b"\x00" * (width * height * 3)
    else:
        rgb_bytes = get_backdrop(scene, width=width, height=height).convert("RGB").tobytes()
    _BACKDROP_RGB24_CACHE[key] = rgb_bytes
    return rgb_bytes


def decode_image_to_rgb24(data: bytes, width: int = 640, height: int = 480) -> bytes:
    """Decode JPEG/PNG/PPM/raw RGB24 bytes into a resized RGB24 buffer."""
    expected = width * height * 3
    if len(data) == expected and not data.startswith((b"\xff\xd8", b"\x89PNG", b"P6", b"BM")):
        return bytes(data)
    with Image.open(io.BytesIO(data)) as img:
        rgb = img.convert("RGB")
        if rgb.size != (width, height):
            rgb = rgb.resize((width, height), Image.Resampling.BILINEAR)
        return rgb.tobytes()


def decode_photo_letterbox_rgb24(
    source: Path | str | bytes,
    width: int = 640,
    height: int = 480,
) -> bytes:
    """Decode a photo path or bytes with EXIF orientation and letterbox onto pure black RGB24."""
    src: Path | str | io.BytesIO = io.BytesIO(source) if isinstance(source, (bytes, bytearray)) else source
    with Image.open(src) as img:
        oriented = ImageOps.exif_transpose(img)
        rgb = oriented.convert("RGB")
        iw, ih = rgb.size
        if iw <= 0 or ih <= 0:
            return b"\x00" * (width * height * 3)
        scale = min(width / iw, height / ih)
        nw = max(1, min(width, int(round(iw * scale))))
        nh = max(1, min(height, int(round(ih * scale))))
        if (nw, nh) != (iw, ih):
            rgb = rgb.resize((nw, nh), Image.Resampling.BILINEAR)
        if (nw, nh) == (width, height):
            return rgb.tobytes()
        canvas = Image.new("RGB", (width, height), (0, 0, 0))
        canvas.paste(rgb, ((width - nw) // 2, (height - nh) // 2))
        return canvas.tobytes()


def _decode_rgba4444_fallback(raw_bytes: bytes, width: int, height: int) -> bytes:
    npixels = width * height
    if _np is not None:
        arr = _np.frombuffer(raw_bytes, dtype="<u2", count=npixels)
        out = _np.empty((npixels, 4), dtype=_np.uint8)
        out[:, 0] = ((arr >> 12) & 0xF) * 17
        out[:, 1] = ((arr >> 8) & 0xF) * 17
        out[:, 2] = ((arr >> 4) & 0xF) * 17
        out[:, 3] = (arr & 0xF) * 17
        return out.tobytes()
    out_buf = bytearray(npixels * 4)
    idx = 0
    for (v,) in struct.iter_unpack("<H", memoryview(raw_bytes)[: npixels * 2]):
        out_buf[idx] = ((v >> 12) & 0xF) * 17
        out_buf[idx + 1] = ((v >> 8) & 0xF) * 17
        out_buf[idx + 2] = ((v >> 4) & 0xF) * 17
        out_buf[idx + 3] = (v & 0xF) * 17
        idx += 4
    return bytes(out_buf)


def _decode_xrgb8888_fallback(raw_bytes: bytes, width: int, height: int) -> bytes:
    npixels = width * height
    if _np is not None:
        src = _np.frombuffer(raw_bytes, dtype=_np.uint8, count=npixels * 4).reshape((npixels, 4))
        b = src[:, 0]
        g = src[:, 1]
        r = src[:, 2]
        a_raw = src[:, 3]
        non_black = (r | g | b) != 0
        a = _np.where(a_raw != 0, a_raw, _np.where(non_black, _np.uint8(255), _np.uint8(0)))
        out = _np.empty((npixels, 4), dtype=_np.uint8)
        out[:, 0] = r
        out[:, 1] = g
        out[:, 2] = b
        out[:, 3] = a
        return out.tobytes()
    out_buf = bytearray(npixels * 4)
    mv = memoryview(raw_bytes)
    for i in range(0, npixels * 4, 4):
        b = mv[i]
        g = mv[i + 1]
        r = mv[i + 2]
        a = mv[i + 3]
        eff_a = a if a else (255 if (r | g | b) else 0)
        out_buf[i] = r
        out_buf[i + 1] = g
        out_buf[i + 2] = b
        out_buf[i + 3] = eff_a
    return bytes(out_buf)


def _alpha_composite_rgba_over_rgb24(rgba_bytes: bytes, bg_rgb: bytes, width: int, height: int) -> bytes:
    npixels = width * height
    if _np is not None:
        fg = _np.frombuffer(rgba_bytes, dtype=_np.uint8, count=npixels * 4).reshape((npixels, 4))
        bg = _np.frombuffer(bg_rgb, dtype=_np.uint8, count=npixels * 3).reshape((npixels, 3))
        a = fg[:, 3:4].astype(_np.uint16)
        inv = 255 - a
        blended = (fg[:, :3].astype(_np.uint16) * a + bg.astype(_np.uint16) * inv + 128)
        blended = (blended + (blended >> 8)) >> 8
        return blended.astype(_np.uint8).tobytes()
    fg_img = Image.frombytes("RGBA", (width, height), rgba_bytes)
    bg_img = Image.frombytes("RGB", (width, height), bg_rgb).convert("RGBA")
    return Image.alpha_composite(bg_img, fg_img).convert("RGB").tobytes()


def decode_raw_rgba(
    raw_bytes: bytes,
    width: int = 640,
    height: int = 480,
    pixel_format: str = "rgba4444",
) -> Image.Image:
    fmt = pixel_format.lower()
    npixels = width * height
    if fmt == "rgb24":
        return Image.frombytes("RGB", (width, height), raw_bytes[: npixels * 3]).convert("RGBA")
    if fmt in ("xrgb8888", "argb8888"):
        if _dec_xrgb_fn is not None:
            out_buf = bytearray(npixels * 4)
            out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
            _dec_xrgb_fn(raw_bytes, out_ptr, npixels)
            return Image.frombuffer("RGBA", (width, height), out_buf, "raw", "RGBA", 0, 1).copy()
        rgba = _decode_xrgb8888_fallback(raw_bytes, width, height)
        return Image.frombytes("RGBA", (width, height), rgba)
    if fmt == "rgba8888":
        return Image.frombytes("RGBA", (width, height), raw_bytes[: npixels * 4])

    # Default: rgba4444
    if _dec_fn is not None and width == 640 and height == 480:
        out_buf = bytearray(640 * 480 * 4)
        out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
        _dec_fn(raw_bytes, out_ptr)
        return Image.frombuffer("RGBA", (640, 480), out_buf, "raw", "RGBA", 0, 1).copy()
    rgba = _decode_rgba4444_fallback(raw_bytes, width, height)
    return Image.frombytes("RGBA", (width, height), rgba)


def get_processed_backdrop_rgb24(
    scene: str,
    width: int = 640,
    height: int = 480,
    bg_rgb24: bytes | None = None,
    camera_stack: Any = None,
    source_key: str | None = None,
    bypass_isp: bool = False,
) -> bytes:
    """Resolve backdrop or custom CMOS RGB24 and run through VirtualCameraStack unless bypassed."""
    expected_rgb = width * height * 3
    if bg_rgb24 is not None and len(bg_rgb24) >= expected_rgb:
        base_rgb = bg_rgb24[:expected_rgb]
        skey = source_key or f"custom:{width}x{height}"
    else:
        base_rgb = get_backdrop_rgb24(scene, width=width, height=height)
        skey = source_key or f"scene:{scene}"
    skip_isp = bypass_isp or scene == "raw_black" or (skey or "").startswith("playback:")
    if camera_stack is not None and not skip_isp:
        return camera_stack.process_liveview(base_rgb, width=width, height=height, source_key=skey)
    return base_rgb


def compose_raw_to_rgb24(
    raw_bytes: bytes,
    scene: str,
    width: int = 640,
    height: int = 480,
    pixel_format: str = "rgba4444",
    bg_rgb24: bytes | None = None,
    camera_stack: Any = None,
    source_key: str | None = None,
    bypass_isp: bool = False,
) -> bytes:
    fmt = pixel_format.lower()
    npixels = width * height
    expected_rgb = npixels * 3

    if fmt == "rgb24":
        return bytes(raw_bytes[:expected_rgb])

    bg_rgb = get_processed_backdrop_rgb24(
        scene,
        width=width,
        height=height,
        bg_rgb24=bg_rgb24,
        camera_stack=camera_stack,
        source_key=source_key,
        bypass_isp=bypass_isp,
    )

    if fmt in ("xrgb8888", "argb8888"):
        if _comp_xrgb_fn is not None:
            out_buf = bytearray(expected_rgb)
            out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
            _comp_xrgb_fn(raw_bytes, bg_rgb, out_ptr, npixels)
            return bytes(out_buf)
        rgba = _decode_xrgb8888_fallback(raw_bytes, width, height)
        return _alpha_composite_rgba_over_rgb24(rgba, bg_rgb, width, height)

    if fmt == "rgba8888":
        return _alpha_composite_rgba_over_rgb24(raw_bytes[: npixels * 4], bg_rgb, width, height)

    # Default: rgba4444
    if _comp_fn is not None and width == 640 and height == 480:
        out_buf = bytearray(expected_rgb)
        out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
        _comp_fn(raw_bytes, bg_rgb, out_ptr)
        return bytes(out_buf)
    if _comp_4444_n_fn is not None:
        out_buf = bytearray(expected_rgb)
        out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
        _comp_4444_n_fn(raw_bytes, bg_rgb, out_ptr, npixels)
        return bytes(out_buf)
    rgba = _decode_rgba4444_fallback(raw_bytes, width, height)
    return _alpha_composite_rgba_over_rgb24(rgba, bg_rgb, width, height)


def compose_raw_to_jpeg(
    raw_bytes: bytes,
    scene: str,
    quality: int = 80,
    width: int = 640,
    height: int = 480,
    pixel_format: str = "rgba4444",
    bg_rgb24: bytes | None = None,
    camera_stack: Any = None,
    source_key: str | None = None,
    bypass_isp: bool = False,
) -> bytes:
    """Fast RGBA4444/XRGB8888/RGB24 composite + JPEG encode."""
    fmt = pixel_format.lower()
    if fmt == "rgba4444" and _comp_fn is not None and width == 640 and height == 480:
        bg_rgb = get_processed_backdrop_rgb24(
            scene,
            width=640,
            height=480,
            bg_rgb24=bg_rgb24,
            camera_stack=camera_stack,
            source_key=source_key,
            bypass_isp=bypass_isp,
        )
        bio = io.BytesIO()
        with _COMP_LOCK:
            _comp_fn(raw_bytes, bg_rgb, _COMP_SCRATCH_PTR)
            Image.frombuffer("RGB", (640, 480), _COMP_SCRATCH, "raw", "RGB", 0, 1).save(
                bio, format="JPEG", quality=quality
            )
        return bio.getvalue()

    comp_rgb = compose_raw_to_rgb24(
        raw_bytes,
        scene,
        width=width,
        height=height,
        pixel_format=fmt,
        bg_rgb24=bg_rgb24,
        camera_stack=camera_stack,
        source_key=source_key,
        bypass_isp=bypass_isp,
    )
    return encode_jpeg_rgb24(comp_rgb, quality=quality, width=width, height=height)


def encode_png(img: Image.Image, compress_level: int = 1) -> bytes:
    bio = io.BytesIO()
    img.save(bio, format="PNG", compress_level=compress_level)
    return bio.getvalue()


def encode_png_rgb24(
    rgb_bytes: bytes,
    compress_level: int = 1,
    width: int = 640,
    height: int = 480,
) -> bytes:
    bio = io.BytesIO()
    Image.frombuffer("RGB", (width, height), rgb_bytes, "raw", "RGB", 0, 1).save(
        bio, format="PNG", compress_level=compress_level
    )
    return bio.getvalue()


def encode_jpeg_rgb24(
    rgb_bytes: bytes,
    quality: int = 80,
    width: int = 640,
    height: int = 480,
) -> bytes:
    bio = io.BytesIO()
    Image.frombuffer("RGB", (width, height), rgb_bytes, "raw", "RGB", 0, 1).save(
        bio, format="JPEG", quality=quality
    )
    return bio.getvalue()


def encode_jpeg(img: Image.Image, quality: int = 80) -> bytes:
    bio = io.BytesIO()
    img.convert("RGB").save(bio, format="JPEG", quality=quality)
    return bio.getvalue()


def compose_rgba(osd_img: Image.Image, scene: str) -> Image.Image:
    bg = get_backdrop(scene, width=osd_img.width, height=osd_img.height)
    return Image.alpha_composite(bg, osd_img)
