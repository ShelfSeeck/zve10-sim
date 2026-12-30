"""Strategy-based framebuffer capture sources and multi-format frame cache pipeline."""
from __future__ import annotations

from collections import deque
import mmap
from pathlib import Path
import struct
import threading
import time
from typing import Any, Protocol

from scripts import liveview_compose as lvc

from .config import FB_BYTES, RAM_SIZE, SHM_FB, SHM_RAM
from .qmp import QmpClient
from .target_base import CapturedFrame, PIXEL_FORMAT_BPP

# Gen2 HOSDAP02 & FastShm shared ABI constants (aligned with c-harness/gen2_bionz_xr/sim_gen2_bridge.h)
HOSD_MAGIC = b"HOSDAP02"
HOSD_HEADER_SIZE = 128
HOSD_DEFAULT_TOTAL_SIZE = 639458
_HOSD_HDR_STRUCT = struct.Struct("<8sIIIIIIIIQQQ")

FAST_SHM_MAGIC = 0x314D4853  # "SHM1" little-endian
FAST_SHM_VERSION = 1
FAST_SHM_CTRL_SIZE = 4096
FAST_SHM_MEMFD_OFFSET = 0x3DE100000
FAST_SHM_KEY_RING_OFF = 0x100
FAST_SHM_KEY_RING_SIZE = 64
FAST_SHM_VIDEO_OFF = 0x080
_FAST_SHM_BASE_STRUCT = struct.Struct("<25I")  # 0x000..0x064 (25 * u32 = 100 bytes)
_FAST_SHM_VIDEO_STRUCT = struct.Struct("<6IQII")  # 0x080..0x0A8 (40 bytes + 24 reserved = 64B)
_FAST_SHM_KEY_STRUCT = struct.Struct("<4IiiII")  # 32 bytes per key_cmd slot

_FORMAT_CODE_MAP: dict[int, str] = {
    1: "rgba4444",
    2: "xrgb8888",
    3: "rgb24",
}


class FrameSource(Protocol):
    name: str

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | CapturedFrame | None:
        ...

    def reset(self) -> None:
        ...


class MmapFrameSource:
    name = "mmap"
    requires_hint = True

    def __init__(
        self,
        shm_ram: Path = SHM_RAM,
        ram_size: int = RAM_SIZE,
        fb_bytes: int = FB_BYTES,
        width: int = 640,
        height: int = 480,
        pixel_format: str = "rgba4444",
        phys_base: int = 0,
        fixed_phys: int | None = None,
    ) -> None:
        self._shm_ram = shm_ram
        self._ram_size = ram_size
        self._fb_bytes = fb_bytes
        self._width = width
        self._height = height
        self._pixel_format = pixel_format
        self._phys_base = phys_base
        self._fixed_phys = fixed_phys
        if fixed_phys is not None:
            self.requires_hint = False
        self._lock = threading.Lock()
        self._file = None
        self._mmap: mmap.mmap | None = None
        self._mapped_len = 0

    def _ensure_open_locked(self) -> mmap.mmap | None:
        if self._mmap is not None:
            return self._mmap
        if self._shm_ram.exists():
            try:
                st = self._shm_ram.stat()
                if st.st_size >= self._fb_bytes:
                    map_len = min(st.st_size, self._ram_size) if self._ram_size > 0 else st.st_size
                    if self._phys_base == 0 and st.st_size < self._ram_size and self._fixed_phys is None:
                        return None
                    f = self._shm_ram.open("rb")
                    mm = mmap.mmap(f.fileno(), map_len, access=mmap.ACCESS_READ)
                    self._file = f
                    self._mmap = mm
                    self._mapped_len = map_len
                    return mm
            except OSError:
                return None
        return None

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | CapturedFrame | None:
        del pages
        target_phys = phys if phys else (self._fixed_phys or 0)
        offset = target_phys - self._phys_base
        if offset < 0 or (self._fixed_phys is None and target_phys <= 0):
            return None
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None:
                return None
            if offset + self._fb_bytes > self._mapped_len:
                return None
            try:
                raw = mm[offset : offset + self._fb_bytes]
            except (ValueError, OSError, BufferError):
                return None
        if self._pixel_format == "rgba4444" and self._width == 640 and self._height == 480:
            return raw
        return CapturedFrame(
            data=raw,
            width=self._width,
            height=self._height,
            pixel_format=self._pixel_format,
            source=self.name,
            timestamp=time.monotonic(),
        )

    def reset(self) -> None:
        with self._lock:
            if self._mmap is not None:
                try:
                    self._mmap.close()
                except (OSError, BufferError):
                    pass
                self._mmap = None
                self._mapped_len = 0
            if self._file is not None:
                try:
                    self._file.close()
                except OSError:
                    pass
                self._file = None


class QmpPhysFrameSource:
    name = "qmp"
    requires_hint = True

    def __init__(
        self,
        qmp: QmpClient,
        ram_size: int = RAM_SIZE,
        fb_bytes: int = FB_BYTES,
        shm_page: Path = SHM_FB,
        width: int = 640,
        height: int = 480,
        pixel_format: str = "rgba4444",
        min_phys: int = 1,
        max_phys: int | None = None,
        fixed_phys: int | None = None,
    ) -> None:
        self._qmp = qmp
        self._ram_size = ram_size
        self._fb_bytes = fb_bytes
        self._shm_page = shm_page
        self._width = width
        self._height = height
        self._pixel_format = pixel_format
        self._min_phys = min_phys
        self._max_phys = max_phys if max_phys is not None else ram_size
        self._fixed_phys = fixed_phys
        if fixed_phys is not None:
            self.requires_hint = False

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | CapturedFrame | None:
        del pages
        target_phys = phys if phys else (self._fixed_phys or 0)
        if not (self._min_phys <= target_phys <= self._max_phys - self._fb_bytes):
            return None
        raw = self._qmp.pmemsave(target_phys, self._fb_bytes, shm_path=self._shm_page)
        if self._pixel_format == "rgba4444" and self._width == 640 and self._height == 480:
            return raw
        return CapturedFrame(
            data=raw,
            width=self._width,
            height=self._height,
            pixel_format=self._pixel_format,
            source=self.name,
            timestamp=time.monotonic(),
        )

    def reset(self) -> None:
        return


class QmpPagesFrameSource:
    name = "qmp_pages"
    requires_hint = True

    def __init__(
        self,
        qmp: QmpClient,
        fb_bytes: int = FB_BYTES,
        shm_page: Path = SHM_FB,
    ) -> None:
        self._qmp = qmp
        self._fb_bytes = fb_bytes
        self._shm_page = shm_page

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
        del phys
        if not pages:
            return None
        return self._qmp.read_pages(pages, shm_path=self._shm_page, fb_bytes=self._fb_bytes)

    def reset(self) -> None:
        return


def parse_ppm_p6(data: bytes) -> tuple[int, int, bytes]:
    """Parse binary Netpbm P6 PPM bytes into (width, height, rgb24)."""
    if not data.startswith(b"P6"):
        raise ValueError("Not a binary P6 PPM image")
    n = len(data)
    pos = 2
    tokens: list[bytes] = []

    while len(tokens) < 3 and pos < n:
        ch = data[pos : pos + 1]
        if ch in b" \t\r\n":
            pos += 1
            continue
        if ch == b"#":
            nl = data.find(b"\n", pos)
            if nl < 0:
                raise ValueError("Truncated PPM comment")
            pos = nl + 1
            continue
        start = pos
        while pos < n and data[pos : pos + 1] not in b" \t\r\n#":
            pos += 1
        tokens.append(data[start:pos])

    if len(tokens) != 3:
        raise ValueError("Incomplete PPM P6 header")
    # Consume exactly one whitespace separator byte after maxval
    if pos >= n or data[pos : pos + 1] not in b" \t\r\n":
        raise ValueError("Missing whitespace delimiter after PPM maxval")
    pos += 1

    width = int(tokens[0])
    height = int(tokens[1])
    maxval = int(tokens[2])
    if width <= 0 or height <= 0 or not (1 <= maxval <= 65535):
        raise ValueError(f"Invalid PPM dimensions/maxval: {width}x{height} maxval={maxval}")

    expected = width * height * 3
    payload = data[pos:]
    if maxval > 255:
        if len(payload) < expected * 2:
            raise ValueError("Truncated 16-bit PPM payload")
        # Downsample big-endian 16-bit samples by taking high byte
        rgb24 = payload[: expected * 2 : 2]
        return width, height, bytes(rgb24)
    if len(payload) < expected:
        raise ValueError(f"Truncated PPM payload ({len(payload)} < {expected})")
    return width, height, bytes(payload[:expected])


class QmpScreendumpSource:
    """Fallback capture via QMP screendump (P6 PPM -> RGB24)."""

    name = "qmp_screendump"
    requires_hint = False

    def __init__(
        self,
        qmp: QmpClient,
        dump_path: Path,
        device: str | None = None,
        head: int | None = None,
    ) -> None:
        self._qmp = qmp
        self._dump_path = Path(dump_path)
        self._device = device
        self._head = head

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> CapturedFrame | None:
        del phys, pages
        self._dump_path.parent.mkdir(parents=True, exist_ok=True)
        ppm_bytes = self._qmp.screendump(self._dump_path, device=self._device, head=self._head)
        width, height, rgb24 = parse_ppm_p6(ppm_bytes)
        return CapturedFrame(
            data=rgb24,
            width=width,
            height=height,
            pixel_format="rgb24",
            source=self.name,
            timestamp=time.monotonic(),
        )

    def reset(self) -> None:
        if self._dump_path.exists():
            try:
                self._dump_path.unlink()
            except OSError:
                pass


class HosdContainerSource:
    """Gen2 HOSDAP02 128-byte container decoder with FNV-1a64 payload verification."""

    name = "hosd_container"
    requires_hint = False

    def __init__(
        self,
        container_path: Path,
        offset: int = 0,
        max_total_size: int = 2 * 1024 * 1024,
        verify_checksum: bool = True,
    ) -> None:
        self._path = Path(container_path)
        self._offset = int(offset)
        self._max_total_size = int(max_total_size)
        self._verify_checksum = bool(verify_checksum)

    @staticmethod
    def parse_container(blob: bytes, verify_checksum: bool = True) -> CapturedFrame | None:
        if len(blob) < HOSD_HEADER_SIZE:
            return None
        (
            magic,
            _version,
            header_size,
            width,
            height,
            stride,
            fmt_code,
            payload_size,
            flags,
            seq,
            ts_us,
            expected_fnv,
        ) = _HOSD_HDR_STRUCT.unpack_from(blob, 0)
        if magic != HOSD_MAGIC:
            return None
        hdr_sz = header_size if header_size >= HOSD_HEADER_SIZE else HOSD_HEADER_SIZE
        if width == 0 or height == 0 or payload_size == 0:
            return None
        if len(blob) < hdr_sz + payload_size:
            return None

        payload = blob[hdr_sz : hdr_sz + payload_size]
        if verify_checksum and expected_fnv != 0:
            actual_fnv = lvc.fnv1a64_bytes(payload)
            if actual_fnv != expected_fnv:
                return None

        pixel_format = _FORMAT_CODE_MAP.get(fmt_code, "rgba4444")
        bpp = PIXEL_FORMAT_BPP.get(pixel_format, 2)
        expected_frame = width * height * bpp
        if len(payload) < expected_frame:
            return None

        return CapturedFrame(
            data=bytes(payload[:expected_frame]),
            width=width,
            height=height,
            pixel_format=pixel_format,
            source="hosd_container",
            timestamp=time.monotonic(),
            seq=int(seq),
            metadata={"stride": stride, "flags": flags, "timestamp_us": ts_us, "payload_size": payload_size},
        )

    @staticmethod
    def build_container(
        payload: bytes,
        width: int = 640,
        height: int = 480,
        pixel_format: str = "rgba4444",
        seq: int = 1,
        timestamp_us: int = 0,
        flags: int = 0,
    ) -> bytes:
        fmt_rev = {"rgba4444": 1, "xrgb8888": 2, "argb8888": 2, "rgb24": 3}
        fmt_code = fmt_rev.get(pixel_format.lower(), 1)
        bpp = PIXEL_FORMAT_BPP.get(pixel_format.lower(), 2)
        stride = width * bpp
        checksum = lvc.fnv1a64_bytes(payload)
        hdr = bytearray(HOSD_HEADER_SIZE)
        _HOSD_HDR_STRUCT.pack_into(
            hdr,
            0,
            HOSD_MAGIC,
            2,
            HOSD_HEADER_SIZE,
            width,
            height,
            stride,
            fmt_code,
            len(payload),
            flags,
            seq,
            timestamp_us,
            checksum,
        )
        return bytes(hdr) + payload

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> CapturedFrame | None:
        del phys, pages
        if not self._path.is_file():
            return None
        try:
            with self._path.open("rb") as f:
                if self._offset > 0:
                    f.seek(self._offset)
                hdr = f.read(HOSD_HEADER_SIZE)
                if len(hdr) < HOSD_HEADER_SIZE or hdr[:8] != HOSD_MAGIC:
                    return None
                vals = _HOSD_HDR_STRUCT.unpack_from(hdr, 0)
                hdr_sz = max(HOSD_HEADER_SIZE, vals[2])
                payload_size = vals[7]
                if payload_size <= 0 or hdr_sz + payload_size > self._max_total_size:
                    return None
                f.seek(self._offset)
                blob = f.read(hdr_sz + payload_size)
        except OSError:
            return None
        return self.parse_container(blob, verify_checksum=self._verify_checksum)

    def reset(self) -> None:
        return


class FastShmFrameSource:
    """Gen2 SHM1 fast shared memory bridge: ping-pong OSD, playback bg, custom CMOS, SPSC key ring, video status."""

    name = "fast_shm"
    requires_hint = False

    def __init__(
        self,
        shm_path: Path,
        offset: int = 0,
        map_size: int = 8 * 1024 * 1024,
        writable: bool = True,
    ) -> None:
        self._shm_path = Path(shm_path)
        self._offset = int(offset)
        self._map_size = int(map_size)
        self._writable = bool(writable)
        self._lock = threading.Lock()
        self._file = None
        self._mmap: mmap.mmap | None = None
        self._mapped_len = 0
        self._key_seq = 0

    def _ensure_open_locked(self) -> mmap.mmap | None:
        if self._mmap is not None:
            return self._mmap
        if not self._shm_path.exists():
            return None
        try:
            st = self._shm_path.stat()
            if st.st_size < self._offset + FAST_SHM_CTRL_SIZE:
                return None
            avail = st.st_size - self._offset
            length = min(avail, self._map_size)
            mode = "r+b" if self._writable else "rb"
            access = mmap.ACCESS_WRITE if self._writable else mmap.ACCESS_READ
            try:
                f = self._shm_path.open(mode)
                mm = mmap.mmap(f.fileno(), length, access=access, offset=self._offset)
            except PermissionError:
                f = self._shm_path.open("rb")
                mm = mmap.mmap(f.fileno(), length, access=mmap.ACCESS_READ, offset=self._offset)
            self._file = f
            self._mmap = mm
            self._mapped_len = length
            return mm
        except OSError:
            return None

    def is_ready(self) -> bool:
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None or self._mapped_len < FAST_SHM_CTRL_SIZE:
                return False
            magic = struct.unpack_from("<I", mm, 0)[0]
            return magic == FAST_SHM_MAGIC

    def _read_ctrl_locked(self, mm: mmap.mmap) -> tuple[int, ...] | None:
        if self._mapped_len < FAST_SHM_CTRL_SIZE:
            return None
        vals = _FAST_SHM_BASE_STRUCT.unpack_from(mm, 0)
        if vals[0] != FAST_SHM_MAGIC:
            return None
        return vals

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> CapturedFrame | None:
        del phys, pages
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None:
                return None
            ctrl = self._read_ctrl_locked(mm)
            if ctrl is None:
                return None
            (
                _magic,
                _ver,
                osd_w,
                osd_h,
                osd_fmt_code,
                osd_active_slot,
                osd_seq,
                osd_slot_size,
                osd_slot0_off,
                osd_slot1_off,
                pb_active,
                pb_w,
                pb_h,
                pb_off,
                pb_seq,
                *_rest,
            ) = ctrl
            if osd_w == 0 or osd_h == 0:
                return None
            pixel_format = _FORMAT_CODE_MAP.get(osd_fmt_code, "rgba4444")
            bpp = PIXEL_FORMAT_BPP.get(pixel_format, 2)
            frame_bytes = osd_w * osd_h * bpp
            slot_off = osd_slot1_off if (osd_active_slot & 1) else osd_slot0_off
            if slot_off < FAST_SHM_CTRL_SIZE or slot_off + frame_bytes > self._mapped_len:
                return None
            if osd_slot_size and frame_bytes > osd_slot_size:
                return None
            raw_osd = bytes(mm[slot_off : slot_off + frame_bytes])

            bg_rgb24: bytes | None = None
            if pb_active and pb_w == osd_w and pb_h == osd_h:
                pb_bytes = pb_w * pb_h * 3
                if pb_off >= FAST_SHM_CTRL_SIZE and pb_off + pb_bytes <= self._mapped_len:
                    bg_rgb24 = bytes(mm[pb_off : pb_off + pb_bytes])

        return CapturedFrame(
            data=raw_osd,
            width=osd_w,
            height=osd_h,
            pixel_format=pixel_format,
            source=self.name,
            bg_rgb24=bg_rgb24,
            timestamp=time.monotonic(),
            seq=osd_seq,
            metadata={"slot": osd_active_slot & 1, "playback_active": bool(pb_active), "playback_seq": pb_seq},
        )

    def push_key_event(
        self,
        event_type: int,
        code: int,
        value: int,
        x: int = 0,
        y: int = 0,
        flags: int = 0,
    ) -> bool:
        """Push one event into the 64-slot SPSC key ring in SHM1 control page."""
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None:
                return False
            ctrl = self._read_ctrl_locked(mm)
            if ctrl is None:
                return False
            head = ctrl[20]  # 0x050 key_ring_head
            tail = ctrl[21]  # 0x054 key_ring_tail
            ring_size = ctrl[22] or FAST_SHM_KEY_RING_SIZE  # 0x058
            if ring_size > FAST_SHM_KEY_RING_SIZE:
                ring_size = FAST_SHM_KEY_RING_SIZE
            next_head = (head + 1) % ring_size
            if next_head == (tail % ring_size):
                return False  # ring full
            self._key_seq += 1
            slot_off = FAST_SHM_KEY_RING_OFF + (head % ring_size) * _FAST_SHM_KEY_STRUCT.size
            try:
                _FAST_SHM_KEY_STRUCT.pack_into(
                    mm,
                    slot_off,
                    self._key_seq & 0xFFFFFFFF,
                    int(event_type) & 0xFFFFFFFF,
                    int(code) & 0xFFFFFFFF,
                    int(value) & 0xFFFFFFFF,
                    int(x),
                    int(y),
                    int(flags) & 0xFFFFFFFF,
                    0,
                )
                struct.pack_into("<I", mm, 0x050, next_head)
                return True
            except (TypeError, ValueError, OSError):
                return False

    def set_mode_status(self, mode_val: int | None = None, shoot_val: int | None = None) -> bool:
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None or self._read_ctrl_locked(mm) is None:
                return False
            try:
                if mode_val is not None:
                    struct.pack_into("<I", mm, 0x05C, int(mode_val) & 0xFFFFFFFF)
                if shoot_val is not None:
                    struct.pack_into("<I", mm, 0x060, int(shoot_val) & 0xFFFFFFFF)
                return True
            except (TypeError, ValueError, OSError):
                return False

    def write_cmos_rgb24(self, rgb24: bytes, width: int = 640, height: int = 480) -> bool:
        """Write a custom host CMOS RGB24 image into the SHM1 CMOS buffer."""
        expected = width * height * 3
        if len(rgb24) < expected:
            return False
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None:
                return False
            ctrl = self._read_ctrl_locked(mm)
            if ctrl is None:
                return False
            cmos_off = ctrl[18] or 0x601000  # 0x048
            cmos_seq = ctrl[19]  # 0x04C
            if cmos_off < FAST_SHM_CTRL_SIZE or cmos_off + expected > self._mapped_len:
                return False
            try:
                mm[cmos_off : cmos_off + expected] = rgb24[:expected]
                struct.pack_into("<IIIII", mm, 0x03C, 1, width, height, cmos_off, (cmos_seq + 1) & 0xFFFFFFFF)
                return True
            except (TypeError, ValueError, OSError):
                return False

    def clear_cmos(self) -> bool:
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None or self._read_ctrl_locked(mm) is None:
                return False
            try:
                struct.pack_into("<I", mm, 0x03C, 0)
                return True
            except (TypeError, ValueError, OSError):
                return False

    def get_video_status(self) -> dict[str, Any]:
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None or self._read_ctrl_locked(mm) is None:
                return {"available": False}
            (
                recording,
                mode,
                fps_x100,
                width,
                height,
                frame_count,
                elapsed_ms,
                bitrate_kbps,
                codec,
            ) = _FAST_SHM_VIDEO_STRUCT.unpack_from(mm, FAST_SHM_VIDEO_OFF)
        return {
            "available": True,
            "recording": bool(recording),
            "mode": mode,
            "fps": round(fps_x100 / 100.0, 2),
            "width": width,
            "height": height,
            "frame_count": frame_count,
            "elapsed_ms": elapsed_ms,
            "bitrate_kbps": bitrate_kbps,
            "codec": codec,
        }

    def reset(self) -> None:
        with self._lock:
            if self._mmap is not None:
                try:
                    self._mmap.close()
                except (OSError, BufferError):
                    pass
                self._mmap = None
                self._mapped_len = 0
            if self._file is not None:
                try:
                    self._file.close()
                except OSError:
                    pass
                self._file = None


class FramePipeline:
    def __init__(
        self,
        sources: list[FrameSource] | None = None,
        width: int = 640,
        height: int = 480,
        pixel_format: str = "rgba4444",
        ram_size: int = RAM_SIZE,
        camera_stack: Any = None,
    ) -> None:
        self._sources: list[FrameSource] = list(sources or [])
        self._width = int(width)
        self._height = int(height)
        self._pixel_format = str(pixel_format).lower()
        self._ram_size = int(ram_size)
        self._fb_bytes = self._width * self._height * PIXEL_FORMAT_BPP.get(self._pixel_format, 2)
        self._camera_stack: Any = camera_stack

        self._cond = threading.Condition()
        self._state_lock = threading.Lock()
        self._latest_phys = 0
        self._fb_pages: list[tuple[int, int, int]] = []
        self._pending_pages: list[tuple[int, int, int]] = []
        self._last_hash = -1
        self._last_cam_token: Any = None
        self._last_pb_seq = -1
        self._compose_gen = 0
        self._has_boot_frame = False
        self._latest_raw_bytes: bytes | None = None
        self._latest_frame: CapturedFrame | None = None
        self._latest_comp_jpg: bytes | None = None
        self._playback_bg_rgb24: bytes | None = None
        self._playback_bg_key: str = ""
        self._playback_bg_seq = 0
        self._custom_cmos_rgb24: bytes | None = None
        self._custom_cmos_seq = 0
        self._black_jpg: bytes = lvc.encode_jpeg(
            lvc.get_backdrop("raw_black", width=self._width, height=self._height), quality=80
        )
        self._pending_input_ts: float | None = None
        self._fps_ts: deque[float] = deque(maxlen=20)

        self.frame_seq = 0
        self.fps = 0.0
        self.capture_ms = 0.0
        self.guest_draw_ms = 0.0
        self.input_to_frame_ms = 0.0
        self.ram_mode = self._sources[0].name if self._sources else "mmap"

    def set_sources(
        self,
        sources: list[FrameSource],
        width: int = 640,
        height: int = 480,
        pixel_format: str = "rgba4444",
        ram_size: int = RAM_SIZE,
    ) -> None:
        self.reset_capture_state()
        with self._state_lock:
            self._sources = list(sources)
            self._width = int(width)
            self._height = int(height)
            self._pixel_format = str(pixel_format).lower()
            self._ram_size = int(ram_size)
            self._fb_bytes = self._width * self._height * PIXEL_FORMAT_BPP.get(self._pixel_format, 2)
            self.ram_mode = self._sources[0].name if self._sources else "mmap"
        with self._cond:
            self._black_jpg = lvc.encode_jpeg(
                lvc.get_backdrop("raw_black", width=self._width, height=self._height), quality=80
            )
            self._latest_raw_bytes = None
            self._latest_frame = None
            self._latest_comp_jpg = None
            self._playback_bg_rgb24 = None
            self._playback_bg_key = ""
            self._playback_bg_seq += 1
            self._last_pb_seq = -1
            self._compose_gen += 1

    def set_camera_stack(self, camera_stack: Any) -> None:
        with self._cond:
            self._camera_stack = camera_stack
            self._last_cam_token = None

    def set_playback_bg(self, rgb24: bytes | None, key: str = "", scene: str = "scenic") -> None:
        with self._cond:
            self._playback_bg_rgb24 = rgb24
            self._playback_bg_key = key if rgb24 is not None else ""
            self._playback_bg_seq += 1
            self._last_hash = -1
            self._latest_comp_jpg = None
            self._compose_gen += 1
        self.recompose(scene)

    def has_playback_bg(self) -> bool:
        with self._cond:
            return self._playback_bg_rgb24 is not None

    def get_effective_backdrop(self, scene: str) -> tuple[bytes | None, str, bool]:
        with self._cond:
            return self._effective_bg_locked(self._latest_frame, scene)

    def set_custom_cmos(self, rgb24: bytes | None, scene: str = "scenic") -> None:
        with self._cond:
            self._custom_cmos_rgb24 = rgb24
            self._custom_cmos_seq += 1
            self._latest_comp_jpg = None
            self._compose_gen += 1
        self.recompose(scene)

    def has_custom_cmos(self) -> bool:
        with self._cond:
            return self._custom_cmos_rgb24 is not None

    def get_source_rgb24(self, scene: str) -> tuple[bytes, int, int]:
        """Return the raw unprocessed sensor/backdrop RGB24 buffer and dimensions."""
        with self._cond:
            cmos = self._custom_cmos_rgb24
            w, h = self._width, self._height
        if cmos is not None and len(cmos) == w * h * 3:
            return cmos, w, h
        return lvc.get_backdrop_rgb24(scene, width=w, height=h), w, h

    def on_frame_hint(self, phys: int, draw_us: int | None = None) -> None:
        with self._state_lock:
            if phys > 0 and (self._ram_size <= 0 or phys <= self._ram_size - self._fb_bytes or phys >= 0x100000000):
                self._latest_phys = phys
            if draw_us is not None:
                self.guest_draw_ms = round(draw_us / 1000.0, 2)

    def add_fb_page(self, phys: int, offset: int, length: int) -> None:
        with self._state_lock:
            self._pending_pages.append((phys, offset, length))

    def on_fb_layout(self, pages: list[tuple[int, int, int]] | None = None) -> None:
        with self._state_lock:
            if pages is None:
                self._fb_pages = list(self._pending_pages)
                self._pending_pages.clear()
            else:
                self._fb_pages = list(pages)

    def mark_input_ts(self) -> None:
        with self._state_lock:
            self._pending_input_ts = time.monotonic()

    def has_target(self) -> bool:
        with self._state_lock:
            if self._latest_phys or self._fb_pages:
                return True
            return any(not getattr(s, "requires_hint", True) for s in self._sources)

    def needs_boot_frame(self) -> bool:
        with self._cond:
            return not self._has_boot_frame

    def reset_capture_state(self) -> None:
        for src in self._sources:
            src.reset()
        with self._state_lock:
            self._fb_pages = []
            self._pending_pages = []
            self._latest_phys = 0
            self._pending_input_ts = None
        with self._cond:
            self._last_hash = -1
            self._last_cam_token = None
            self._last_pb_seq = -1
            self._compose_gen += 1
            self._has_boot_frame = False

    def reset_to_black(self, powered: bool = False) -> None:
        self.reset_capture_state()
        with self._cond:
            self._latest_raw_bytes = None
            self._latest_frame = None
            self._playback_bg_rgb24 = None
            self._playback_bg_key = ""
            self._playback_bg_seq += 1
            self._compose_gen += 1
            if not powered:
                self._latest_comp_jpg = self._black_jpg
                self.frame_seq += 1
                self._cond.notify_all()
        with self._state_lock:
            self.fps = 0.0
            self.capture_ms = 0.0
            self.guest_draw_ms = 0.0
            self.input_to_frame_ms = 0.0

    def _effective_bg_locked(self, frame: CapturedFrame | None, scene: str) -> tuple[bytes | None, str, bool]:
        w = frame.width if frame is not None else self._width
        h = frame.height if frame is not None else self._height
        expected = w * h * 3
        if frame is not None and frame.bg_rgb24 is not None and len(frame.bg_rgb24) >= expected:
            pb_seq = frame.metadata.get("playback_seq", 0) if frame.metadata else 0
            return frame.bg_rgb24, f"playback:shm:{pb_seq}", True
        if self._playback_bg_rgb24 is not None and len(self._playback_bg_rgb24) == expected:
            return self._playback_bg_rgb24, f"playback:{self._playback_bg_key or self._playback_bg_seq}", True
        if self._custom_cmos_rgb24 is not None and len(self._custom_cmos_rgb24) == expected:
            return self._custom_cmos_rgb24, f"cmos:{self._custom_cmos_seq}", False
        return None, f"scene:{scene}", False

    def capture_once(self, scene: str) -> bool:
        with self._state_lock:
            phys = self._latest_phys
            pages = list(self._fb_pages)
            sources = list(self._sources)
            has_poll = any(not getattr(s, "requires_hint", True) for s in sources)
        if not phys and not pages and not has_poll:
            return False

        t0 = time.monotonic()
        captured: CapturedFrame | None = None
        used_mode = self.ram_mode
        for src in sources:
            if getattr(src, "requires_hint", True) and not phys and not pages:
                continue
            try:
                cand = src.read_frame(phys, pages)
            except Exception:
                cand = None
            if cand is None:
                continue
            if isinstance(cand, CapturedFrame):
                if len(cand.data) >= cand.expected_bytes:
                    captured = cand
                    used_mode = cand.source or src.name
                    break
            elif isinstance(cand, (bytes, bytearray)) and len(cand) >= self._fb_bytes:
                captured = CapturedFrame(
                    data=bytes(cand[: self._fb_bytes]),
                    width=self._width,
                    height=self._height,
                    pixel_format=self._pixel_format,
                    source=src.name,
                    timestamp=t0,
                )
                used_mode = src.name
                break

        if captured is None:
            return False

        h = lvc.hash_frame64(captured.data)
        if captured.bg_rgb24 is not None:
            h ^= lvc.hash_frame64(captured.bg_rgb24)
        cam_stack = self._camera_stack
        cam_token = cam_stack.liveview_cache_token() if (cam_stack is not None and scene != "raw_black") else None
        with self._cond:
            pb_seq = self._playback_bg_seq
            if (
                h == self._last_hash
                and cam_token == self._last_cam_token
                and pb_seq == self._last_pb_seq
                and self._has_boot_frame
            ):
                return False
            self._last_hash = h
            self._last_cam_token = cam_token
            self._last_pb_seq = pb_seq
            bg_rgb24, source_key, is_playback = self._effective_bg_locked(captured, scene)

        comp_jpg = lvc.compose_raw_to_jpeg(
            captured.data,
            scene,
            quality=80,
            width=captured.width,
            height=captured.height,
            pixel_format=captured.pixel_format,
            bg_rgb24=bg_rgb24,
            camera_stack=cam_stack,
            source_key=source_key,
            bypass_isp=is_playback,
        )
        now = time.monotonic()
        cap_ms = round((now - t0) * 1000.0, 2)

        with self._state_lock:
            self.ram_mode = used_mode
            self.capture_ms = cap_ms
            if self._pending_input_ts is not None:
                self.input_to_frame_ms = round((now - self._pending_input_ts) * 1000.0, 2)
                self._pending_input_ts = None
            self._fps_ts.append(now)
            if len(self._fps_ts) >= 2:
                dt = self._fps_ts[-1] - self._fps_ts[0]
                self.fps = round((len(self._fps_ts) - 1) / dt, 1) if dt > 0 else 0.0

        with self._cond:
            self._latest_raw_bytes = captured.data
            self._latest_frame = captured
            self._latest_comp_jpg = comp_jpg
            self._has_boot_frame = True
            self._compose_gen += 1
            self.frame_seq += 1
            self._cond.notify_all()
        return True

    def recompose(self, scene: str) -> None:
        cam_stack = self._camera_stack
        cam_token = cam_stack.liveview_cache_token() if (cam_stack is not None and scene != "raw_black") else None
        with self._cond:
            frame = self._latest_frame
            self._compose_gen += 1
            my_gen = self._compose_gen
            if frame is None:
                self._last_cam_token = cam_token
                self._latest_comp_jpg = None
                self.frame_seq += 1
                self._cond.notify_all()
                return
            my_seq = self.frame_seq
            pb_seq = self._playback_bg_seq
            cmos_seq = self._custom_cmos_seq
            bg_rgb24, source_key, is_playback = self._effective_bg_locked(frame, scene)

        # Compose outside self._cond so slow ISP/JPEG encoding never blocks HTTP readers or capture.
        comp_jpg = lvc.compose_raw_to_jpeg(
            frame.data,
            scene,
            quality=80,
            width=frame.width,
            height=frame.height,
            pixel_format=frame.pixel_format,
            bg_rgb24=bg_rgb24,
            camera_stack=cam_stack,
            source_key=source_key,
            bypass_isp=is_playback,
        )

        with self._cond:
            if (
                self._compose_gen != my_gen
                or self._latest_frame is not frame
                or self.frame_seq != my_seq
                or self._playback_bg_seq != pb_seq
                or self._custom_cmos_seq != cmos_seq
            ):
                return
            self._latest_comp_jpg = comp_jpg
            self._last_cam_token = cam_token
            self._last_pb_seq = pb_seq
            self.frame_seq += 1
            self._cond.notify_all()

    def get_jpeg(self, powered: bool, scene: str) -> tuple[bytes, int]:
        with self._cond:
            seq = self.frame_seq
            if not powered:
                return self._black_jpg, seq
            jpg = self._latest_comp_jpg
            bg_rgb24, source_key, is_playback = self._effective_bg_locked(None, scene)
            w, h = self._width, self._height
            cam_stack = self._camera_stack
        if jpg is None:
            bg_rgb = lvc.get_processed_backdrop_rgb24(
                scene,
                width=w,
                height=h,
                bg_rgb24=bg_rgb24,
                camera_stack=cam_stack,
                source_key=source_key,
                bypass_isp=is_playback,
            )
            jpg = lvc.encode_jpeg_rgb24(bg_rgb, quality=80, width=w, height=h)
        return jpg, seq

    def get_png(self, powered: bool, scene: str, raw: bool) -> tuple[bytes, int]:
        with self._cond:
            frame = self._latest_frame
            seq = self.frame_seq
            bg_rgb24, source_key, is_playback = self._effective_bg_locked(frame, scene)
            w, h = self._width, self._height
            cam_stack = self._camera_stack
        if not powered:
            return lvc.encode_png(lvc.get_backdrop("raw_black", width=w, height=h), compress_level=1), seq
        if raw and frame is not None:
            return (
                lvc.encode_png(
                    lvc.decode_raw_rgba(frame.data, width=frame.width, height=frame.height, pixel_format=frame.pixel_format),
                    compress_level=1,
                ),
                seq,
            )
        if not raw and frame is not None:
            comp_rgb = lvc.compose_raw_to_rgb24(
                frame.data,
                scene,
                width=frame.width,
                height=frame.height,
                pixel_format=frame.pixel_format,
                bg_rgb24=bg_rgb24,
                camera_stack=cam_stack,
                source_key=source_key,
                bypass_isp=is_playback,
            )
            return lvc.encode_png_rgb24(comp_rgb, compress_level=1, width=frame.width, height=frame.height), seq
        proc_rgb = lvc.get_processed_backdrop_rgb24(
            scene,
            width=w,
            height=h,
            bg_rgb24=bg_rgb24,
            camera_stack=cam_stack,
            source_key=source_key,
            bypass_isp=is_playback,
        )
        return lvc.encode_png_rgb24(proc_rgb, compress_level=1, width=w, height=h), seq

    def get_raw_bytes(self) -> bytes | None:
        with self._cond:
            return self._latest_raw_bytes

    def get_latest_frame(self) -> CapturedFrame | None:
        with self._cond:
            return self._latest_frame

    def wait_next_jpeg(
        self, last_seq: int, powered: bool, scene: str, timeout: float = 1.0
    ) -> tuple[bytes, int]:
        with self._cond:
            if self.frame_seq == last_seq:
                self._cond.wait(timeout=timeout)
            seq = self.frame_seq
            jpg = self._black_jpg if not powered else self._latest_comp_jpg
            bg_rgb24, source_key, is_playback = self._effective_bg_locked(None, scene)
            w, h = self._width, self._height
            cam_stack = self._camera_stack
        if jpg is None:
            if not powered:
                jpg = self._black_jpg
            else:
                bg_rgb = lvc.get_processed_backdrop_rgb24(
                    scene,
                    width=w,
                    height=h,
                    bg_rgb24=bg_rgb24,
                    camera_stack=cam_stack,
                    source_key=source_key,
                    bypass_isp=is_playback,
                )
                jpg = lvc.encode_jpeg_rgb24(bg_rgb, quality=80, width=w, height=h)
        return jpg, seq

    def notify_all(self) -> None:
        with self._cond:
            self._cond.notify_all()

    def metrics(self) -> dict[str, float | int | str]:
        with self._state_lock:
            fps = self.fps
            cap_ms = self.capture_ms
            draw_ms = self.guest_draw_ms
            in_ms = self.input_to_frame_ms
            mode = self.ram_mode
        with self._cond:
            seq = self.frame_seq
        return {
            "frame_seq": seq,
            "fps": fps,
            "capture_ms": cap_ms,
            "guest_draw_ms": draw_ms,
            "input_to_frame_ms": in_ms,
            "ram_mode": mode,
        }
