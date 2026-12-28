"""Thread-safe QMP UNIX socket client."""
from __future__ import annotations

import json
from pathlib import Path
import socket
import threading
import time
from typing import Any

from .config import FB_BYTES, SHM_FB


class QmpClient:
    def __init__(self, sock_path: Path) -> None:
        self.sock_path = sock_path
        self._sock: socket.socket | None = None
        self._buf = bytearray()
        self._lock = threading.Lock()

    def close(self) -> None:
        with self._lock:
            self._close_locked()

    def _close_locked(self) -> None:
        if self._sock is not None:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None
            self._buf.clear()

    def _readline_json_locked(self, timeout: float = 4.0) -> dict[str, Any]:
        assert self._sock is not None
        self._sock.settimeout(timeout)
        while True:
            nl = self._buf.find(b"\n")
            if nl >= 0:
                line = bytes(self._buf[:nl])
                del self._buf[: nl + 1]
                if not line.strip():
                    continue
                return json.loads(line.decode("utf-8", errors="replace"))
            chunk = self._sock.recv(4096)
            if not chunk:
                raise RuntimeError("QMP EOF")
            self._buf.extend(chunk)

    def ensure_connected(self) -> None:
        with self._lock:
            self._ensure_connected_locked()

    def _ensure_connected_locked(self) -> None:
        if self._sock is not None:
            return
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(4.0)
        s.connect(str(self.sock_path))
        self._sock = s
        self._buf.clear()
        hello = self._readline_json_locked()
        if "QMP" not in hello:
            self._close_locked()
            raise RuntimeError(f"Bad QMP greeting: {hello}")
        self._execute_locked("qmp_capabilities")

    def _execute_locked(
        self, command: str, arguments: dict[str, Any] | None = None, timeout: float = 4.0
    ) -> Any:
        assert self._sock is not None
        payload = {"execute": command, "arguments": arguments or {}}
        self._sock.sendall((json.dumps(payload) + "\n").encode("utf-8"))
        deadline = time.monotonic() + timeout
        while True:
            rem = max(0.2, deadline - time.monotonic())
            msg = self._readline_json_locked(timeout=rem)
            if "error" in msg:
                raise RuntimeError(f"QMP error: {msg['error']}")
            if "return" in msg:
                return msg["return"]

    def execute(
        self, command: str, arguments: dict[str, Any] | None = None, timeout: float = 4.0
    ) -> Any:
        with self._lock:
            self._ensure_connected_locked()
            return self._execute_locked(command, arguments=arguments, timeout=timeout)

    def pmemsave(self, phys: int, size: int, shm_path: Path = SHM_FB) -> bytes:
        with self._lock:
            self._ensure_connected_locked()
            self._execute_locked("pmemsave", {"val": phys, "size": size, "filename": str(shm_path)})
            return shm_path.read_bytes()[:size]

    def read_pages(
        self,
        pages: list[tuple[int, int, int]],
        shm_path: Path = SHM_FB,
        fb_bytes: int = FB_BYTES,
    ) -> bytes:
        buf = bytearray(fb_bytes)
        shm_str = str(shm_path)
        with self._lock:
            self._ensure_connected_locked()
            for phys, off, length in pages:
                self._execute_locked("pmemsave", {"val": phys, "size": length, "filename": shm_str})
                buf[off : off + length] = shm_path.read_bytes()[:length]
        return bytes(buf)

    def screendump(
        self,
        filename: Path,
        device: str | None = None,
        head: int | None = None,
        timeout: float = 4.0,
    ) -> bytes:
        args: dict[str, Any] = {"filename": str(filename)}
        if device:
            args["device"] = device
        if head is not None:
            args["head"] = int(head)
        with self._lock:
            self._ensure_connected_locked()
            self._execute_locked("screendump", args, timeout=timeout)
            return filename.read_bytes()

    def human_monitor(
        self,
        command_line: str,
        cpu_index: int | None = None,
        timeout: float = 4.0,
    ) -> str:
        args: dict[str, Any] = {"command-line": str(command_line)}
        if cpu_index is not None:
            args["cpu-index"] = int(cpu_index)
        res = self.execute("human-monitor-command", args, timeout=timeout)
        return str(res) if res is not None else ""
