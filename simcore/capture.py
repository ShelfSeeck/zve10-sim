"""Strategy-based framebuffer capture sources and frame cache pipeline."""
from __future__ import annotations

from collections import deque
import mmap
from pathlib import Path
import threading
import time
from typing import Protocol

from scripts import liveview_compose as lvc

from .config import FB_BYTES, RAM_SIZE, SHM_RAM
from .qmp import QmpClient


class FrameSource(Protocol):
    name: str

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
        ...

    def reset(self) -> None:
        ...


class MmapFrameSource:
    name = "mmap"

    def __init__(self, shm_ram: Path = SHM_RAM) -> None:
        self._shm_ram = shm_ram
        self._lock = threading.Lock()
        self._file = None
        self._mmap: mmap.mmap | None = None

    def _ensure_open_locked(self) -> mmap.mmap | None:
        if self._mmap is not None:
            return self._mmap
        if self._shm_ram.exists():
            try:
                st = self._shm_ram.stat()
                if st.st_size >= RAM_SIZE:
                    f = self._shm_ram.open("rb")
                    mm = mmap.mmap(f.fileno(), RAM_SIZE, access=mmap.ACCESS_READ)
                    self._file = f
                    self._mmap = mm
                    return mm
            except OSError:
                return None
        return None

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
        del pages
        if not (0 < phys <= RAM_SIZE - FB_BYTES):
            return None
        with self._lock:
            mm = self._ensure_open_locked()
            if mm is None:
                return None
            try:
                return mm[phys : phys + FB_BYTES]
            except (ValueError, OSError, BufferError):
                return None

    def reset(self) -> None:
        with self._lock:
            if self._mmap is not None:
                try:
                    self._mmap.close()
                except (OSError, BufferError):
                    pass
                self._mmap = None
            if self._file is not None:
                try:
                    self._file.close()
                except OSError:
                    pass
                self._file = None


class QmpPhysFrameSource:
    name = "qmp"

    def __init__(self, qmp: QmpClient) -> None:
        self._qmp = qmp

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
        del pages
        if not (0 < phys <= RAM_SIZE - FB_BYTES):
            return None
        return self._qmp.pmemsave(phys, FB_BYTES)

    def reset(self) -> None:
        return


class QmpPagesFrameSource:
    name = "qmp_pages"

    def __init__(self, qmp: QmpClient) -> None:
        self._qmp = qmp

    def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> bytes | None:
        del phys
        if not pages:
            return None
        return self._qmp.read_pages(pages)

    def reset(self) -> None:
        return


class FramePipeline:
    def __init__(self, sources: list[FrameSource] | None = None) -> None:
        self._sources: list[FrameSource] = list(sources or [])
        self._cond = threading.Condition()
        self._state_lock = threading.Lock()
        self._latest_phys = 0
        self._fb_pages: list[tuple[int, int, int]] = []
        self._pending_pages: list[tuple[int, int, int]] = []
        self._last_hash = -1
        self._has_boot_frame = False
        self._latest_raw_bytes: bytes | None = None
        self._latest_comp_jpg: bytes | None = None
        self._black_jpg: bytes = lvc.encode_jpeg(lvc.get_backdrop("raw_black"), quality=80)
        self._pending_input_ts: float | None = None
        self._fps_ts: deque[float] = deque(maxlen=20)

        self.frame_seq = 0
        self.fps = 0.0
        self.capture_ms = 0.0
        self.guest_draw_ms = 0.0
        self.input_to_frame_ms = 0.0
        self.ram_mode = "mmap"

    def on_frame_hint(self, phys: int, draw_us: int | None = None) -> None:
        with self._state_lock:
            if 0 < phys <= RAM_SIZE - FB_BYTES:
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
            return bool(self._latest_phys or self._fb_pages)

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
            self._has_boot_frame = False

    def reset_to_black(self, powered: bool = False) -> None:
        self.reset_capture_state()
        with self._cond:
            self._latest_raw_bytes = None
            if not powered:
                self._latest_comp_jpg = self._black_jpg
                self.frame_seq += 1
                self._cond.notify_all()
        with self._state_lock:
            self.fps = 0.0
            self.capture_ms = 0.0
            self.guest_draw_ms = 0.0
            self.input_to_frame_ms = 0.0

    def capture_once(self, scene: str) -> bool:
        with self._state_lock:
            phys = self._latest_phys
            pages = list(self._fb_pages)
        if not phys and not pages:
            return False

        t0 = time.monotonic()
        raw_bytes: bytes | None = None
        used_mode = self.ram_mode
        for src in self._sources:
            try:
                cand = src.read_frame(phys, pages)
            except Exception:
                cand = None
            if cand is not None and len(cand) >= FB_BYTES:
                raw_bytes = cand
                used_mode = src.name
                break

        if raw_bytes is None or len(raw_bytes) < FB_BYTES:
            return False

        h = lvc.hash_frame64(raw_bytes)
        with self._cond:
            if h == self._last_hash and self._has_boot_frame:
                return False
            self._last_hash = h

        comp_jpg = lvc.compose_raw_to_jpeg(raw_bytes, scene, quality=80)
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
            self._latest_raw_bytes = raw_bytes
            self._latest_comp_jpg = comp_jpg
            self._has_boot_frame = True
            self.frame_seq += 1
            self._cond.notify_all()
        return True

    def recompose(self, scene: str) -> None:
        with self._cond:
            if self._latest_raw_bytes is None:
                return
            self._latest_comp_jpg = lvc.compose_raw_to_jpeg(self._latest_raw_bytes, scene, quality=80)
            self.frame_seq += 1
            self._cond.notify_all()

    def get_jpeg(self, powered: bool, scene: str) -> tuple[bytes, int]:
        with self._cond:
            seq = self.frame_seq
            if not powered:
                return self._black_jpg, seq
            jpg = self._latest_comp_jpg
        if jpg is None:
            jpg = lvc.encode_jpeg(lvc.get_backdrop(scene), quality=80)
        return jpg, seq

    def get_png(self, powered: bool, scene: str, raw: bool) -> tuple[bytes, int]:
        with self._cond:
            raw_bytes = self._latest_raw_bytes
            seq = self.frame_seq
        if not powered:
            return lvc.encode_png(lvc.get_backdrop("raw_black"), compress_level=1), seq
        if raw and raw_bytes is not None:
            return lvc.encode_png(lvc.decode_raw_rgba(raw_bytes), compress_level=1), seq
        if not raw and raw_bytes is not None:
            comp_rgb = lvc.compose_raw_to_rgb24(raw_bytes, scene)
            return lvc.encode_png_rgb24(comp_rgb, compress_level=1), seq
        return lvc.encode_png(lvc.get_backdrop(scene), compress_level=1), seq

    def get_raw_bytes(self) -> bytes | None:
        with self._cond:
            return self._latest_raw_bytes

    def wait_next_jpeg(
        self, last_seq: int, powered: bool, scene: str, timeout: float = 1.0
    ) -> tuple[bytes, int]:
        with self._cond:
            if self.frame_seq == last_seq:
                self._cond.wait(timeout=timeout)
            seq = self.frame_seq
            jpg = self._black_jpg if not powered else self._latest_comp_jpg
        if jpg is None:
            jpg = self._black_jpg if not powered else lvc.encode_jpeg(lvc.get_backdrop(scene), quality=80)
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
