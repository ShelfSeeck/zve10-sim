#!/usr/bin/env python3
"""Fast C-backed RGBA4444 decoder, hash dedup, and zero-copy live-view compositor."""
from __future__ import annotations

import ctypes
import io
from pathlib import Path
import threading
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
LIB_PATH = ROOT / "work" / "bin" / "libmorton_dec.so"
BACKDROPS_DIR = ROOT / "assets" / "backdrops"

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

_BACKDROP_CACHE: dict[str, Image.Image] = {}
_BACKDROP_RGB24_CACHE: dict[str, bytes] = {}

# Reusable scratch buffer for hot live-stream JPEG path (avoids 921KB alloc+copy per frame)
_COMP_LOCK = threading.Lock()
_COMP_SCRATCH = bytearray(640 * 480 * 3)
_COMP_SCRATCH_PTR = ctypes.addressof((ctypes.c_char * len(_COMP_SCRATCH)).from_buffer(_COMP_SCRATCH))


def hash_frame64(raw_bytes: bytes) -> int:
    return int(_hash_fn(raw_bytes, len(raw_bytes)))


def get_backdrop(scene: str) -> Image.Image:
    if scene in _BACKDROP_CACHE:
        return _BACKDROP_CACHE[scene]
    if scene == "raw_black":
        img = Image.new("RGBA", (640, 480), (0, 0, 0, 255))
    else:
        p = BACKDROPS_DIR / f"{scene}.jpg"
        if not p.exists():
            p = BACKDROPS_DIR / "scenic.jpg"
        img = Image.open(p).convert("RGBA").resize((640, 480), Image.Resampling.BILINEAR)
    _BACKDROP_CACHE[scene] = img
    return img


def get_backdrop_rgb24(scene: str) -> bytes:
    if scene in _BACKDROP_RGB24_CACHE:
        return _BACKDROP_RGB24_CACHE[scene]
    if scene == "raw_black":
        rgb_bytes = b"\x00" * (640 * 480 * 3)
    else:
        rgb_bytes = get_backdrop(scene).convert("RGB").tobytes()
    _BACKDROP_RGB24_CACHE[scene] = rgb_bytes
    return rgb_bytes


def decode_raw_rgba(raw_bytes: bytes) -> Image.Image:
    out_buf = bytearray(640 * 480 * 4)
    out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
    _dec_fn(raw_bytes, out_ptr)
    return Image.frombuffer("RGBA", (640, 480), out_buf, "raw", "RGBA", 0, 1).copy()


def compose_raw_to_rgb24(raw_bytes: bytes, scene: str) -> bytes:
    bg_rgb = get_backdrop_rgb24(scene)
    out_buf = bytearray(640 * 480 * 3)
    out_ptr = ctypes.addressof((ctypes.c_char * len(out_buf)).from_buffer(out_buf))
    _comp_fn(raw_bytes, bg_rgb, out_ptr)
    return bytes(out_buf)


def compose_raw_to_jpeg(raw_bytes: bytes, scene: str, quality: int = 80) -> bytes:
    """Zero-allocation C RGBA4444->RGB24 alpha composite + direct libjpeg-turbo encode."""
    bg_rgb = get_backdrop_rgb24(scene)
    bio = io.BytesIO()
    with _COMP_LOCK:
        _comp_fn(raw_bytes, bg_rgb, _COMP_SCRATCH_PTR)
        Image.frombuffer("RGB", (640, 480), _COMP_SCRATCH, "raw", "RGB", 0, 1).save(
            bio, format="JPEG", quality=quality
        )
    return bio.getvalue()


def encode_png(img: Image.Image, compress_level: int = 1) -> bytes:
    bio = io.BytesIO()
    img.save(bio, format="PNG", compress_level=compress_level)
    return bio.getvalue()


def encode_png_rgb24(rgb_bytes: bytes, compress_level: int = 1) -> bytes:
    bio = io.BytesIO()
    Image.frombuffer("RGB", (640, 480), rgb_bytes, "raw", "RGB", 0, 1).save(
        bio, format="PNG", compress_level=compress_level
    )
    return bio.getvalue()


def encode_jpeg_rgb24(rgb_bytes: bytes, quality: int = 80) -> bytes:
    bio = io.BytesIO()
    Image.frombuffer("RGB", (640, 480), rgb_bytes, "raw", "RGB", 0, 1).save(
        bio, format="JPEG", quality=quality
    )
    return bio.getvalue()


def encode_jpeg(img: Image.Image, quality: int = 80) -> bytes:
    bio = io.BytesIO()
    img.convert("RGB").save(bio, format="JPEG", quality=quality)
    return bio.getvalue()


def compose_rgba(osd_img: Image.Image, scene: str) -> Image.Image:
    bg = get_backdrop(scene)
    return Image.alpha_composite(bg, osd_img)
