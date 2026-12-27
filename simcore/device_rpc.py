"""Device Shell / File RPC session management over SerialBus."""
from __future__ import annotations

import base64
import binascii
import errno
import threading
import time
from typing import Any

from .config import PayloadTooLargeError, validate_file_mode, validate_remote_path
from .serial_bus import SerialBus

MAX_SH_B64_LEN = 12000


class DeviceRpc:
    def __init__(self, bus: SerialBus) -> None:
        self._bus = bus
        self._dev_lock = threading.Lock()
        self._ops_lock = threading.Lock()
        self._seq = 0
        self._ops: dict[str, dict[str, Any]] = {}

        for tag in (
            "SIM_SH_OUT ",
            "SIM_SH_ERR ",
            "SIM_SH_DONE ",
            "SIM_PUT_ACK ",
            "SIM_PUT_DONE ",
            "SIM_PUT_ERR ",
            "SIM_GET_DATA ",
            "SIM_GET_DONE ",
            "SIM_GET_ERR ",
        ):
            self._bus.register_prefix(tag, self._on_serial_line)

    def _next_id(self) -> str:
        with self._ops_lock:
            self._seq += 1
            return str(self._seq)

    def abort_all(self, reason: str = "Device disconnected") -> None:
        with self._ops_lock:
            for op in self._ops.values():
                if not op.get("errno"):
                    op["errno"] = errno.ENOTCONN
                op["abort_reason"] = reason
                op["ev"].set()

    @staticmethod
    def _parse_int_or_abort(op: dict[str, Any], rest: str, tag: str, default: int) -> int | None:
        if not rest:
            return default
        try:
            return int(rest)
        except ValueError:
            op["errno"] = errno.EBADMSG
            op["abort_reason"] = f"Malformed integer in {tag}: {rest!r}"
            op["ev"].set()
            return None

    @staticmethod
    def _raise_for_errno(err_no: int, msg: str) -> None:
        if err_no == errno.ENOENT:
            raise FileNotFoundError(msg)
        if err_no in (errno.EISDIR, errno.EINVAL):
            raise ValueError(msg)
        if err_no == errno.EFBIG:
            raise PayloadTooLargeError(msg)
        raise RuntimeError(msg)

    def _on_serial_line(self, line: str, gen: int) -> bool:
        del gen
        parts = line.split(" ", 2)
        if len(parts) < 2:
            return False
        tag, op_id = parts[0], parts[1]
        rest = parts[2] if len(parts) > 2 else ""
        with self._ops_lock:
            op = self._ops.get(op_id)
        if op is None:
            return False

        if tag == "SIM_SH_OUT":
            try:
                op["out"].append(base64.b64decode(rest, validate=True))
            except (binascii.Error, ValueError):
                op["errno"] = errno.EBADMSG
                op["abort_reason"] = "Corrupted base64 in SIM_SH_OUT"
                op["ev"].set()
        elif tag == "SIM_SH_ERR":
            try:
                op["err"].append(base64.b64decode(rest, validate=True))
            except (binascii.Error, ValueError):
                op["errno"] = errno.EBADMSG
                op["abort_reason"] = "Corrupted base64 in SIM_SH_ERR"
                op["ev"].set()
        elif tag == "SIM_SH_DONE":
            val = self._parse_int_or_abort(op, rest, tag, 1)
            if val is not None:
                op["rc"] = val
                op["ev"].set()
        elif tag == "SIM_PUT_ACK":
            val = self._parse_int_or_abort(op, rest, tag, 0)
            if val is not None:
                op["ack_seq"] = val
                op["ev"].set()
        elif tag == "SIM_PUT_DONE":
            val = self._parse_int_or_abort(op, rest, tag, 0)
            if val is not None:
                op["bytes"] = val
                op["done"] = True
                op["ev"].set()
        elif tag == "SIM_PUT_ERR":
            val = self._parse_int_or_abort(op, rest, tag, errno.EIO)
            if val is not None:
                op["errno"] = val
                op["ev"].set()
        elif tag == "SIM_GET_DATA":
            try:
                op["data"].append(base64.b64decode(rest, validate=True))
            except (binascii.Error, ValueError):
                op["errno"] = errno.EBADMSG
                op["abort_reason"] = "Corrupted base64 in SIM_GET_DATA"
                op["ev"].set()
        elif tag == "SIM_GET_DONE":
            op["done"] = True
            op["ev"].set()
        elif tag == "SIM_GET_ERR":
            val = self._parse_int_or_abort(op, rest, tag, errno.ENOENT)
            if val is not None:
                op["errno"] = val
                op["ev"].set()
        return False

    def exec_sh(self, cmd: str, timeout: float = 15.0) -> dict[str, Any]:
        if not self._bus.is_connected():
            raise RuntimeError("Device is offline or booting")
        cmd_b64 = base64.b64encode(cmd.encode("utf-8")).decode("ascii")
        if len(cmd_b64) > MAX_SH_B64_LEN:
            raise ValueError(f"Shell command too long (base64 {len(cmd_b64)} > {MAX_SH_B64_LEN})")
        with self._dev_lock:
            op_id = self._next_id()
            ev = threading.Event()
            op: dict[str, Any] = {"ev": ev, "out": [], "err": [], "rc": 124, "errno": 0}
            with self._ops_lock:
                self._ops[op_id] = op
            try:
                t_int = max(1, min(120, int(round(timeout))))
                if self._bus.send_cmd(f"SH_EXEC {op_id} {t_int} {cmd_b64}") is None:
                    raise RuntimeError("Serial send failed")
                if not ev.wait(timeout=t_int + 5.0):
                    raise TimeoutError(f"sh timed out after {t_int}s")
                if op.get("errno"):
                    raise RuntimeError(op.get("abort_reason") or f"sh failed errno={op['errno']}")
                return {
                    "returncode": op["rc"],
                    "stdout": b"".join(op["out"]).decode("utf-8", errors="replace"),
                    "stderr": b"".join(op["err"]).decode("utf-8", errors="replace"),
                }
            finally:
                with self._ops_lock:
                    self._ops.pop(op_id, None)

    def put_file(self, remote: str, data: bytes, mode: str = "0644") -> dict[str, Any]:
        validate_remote_path(remote)
        validate_file_mode(mode)
        if not self._bus.is_connected():
            raise RuntimeError("Device is offline or booting")
        with self._dev_lock:
            op_id = self._next_id()
            ev = threading.Event()
            op: dict[str, Any] = {"ev": ev, "ack_seq": -1, "done": False, "errno": 0}
            with self._ops_lock:
                self._ops[op_id] = op
            try:
                if self._bus.send_cmd(f"FILE_PUT_BEGIN {op_id} {mode} {remote}") is None:
                    raise RuntimeError("Serial send failed")
                if not ev.wait(timeout=5.0) or op["errno"]:
                    self._raise_for_errno(
                        int(op["errno"]),
                        op.get("abort_reason") or f"put begin failed errno={op['errno']}",
                    )
                chunk_size = 1536
                seq = 0
                for off in range(0, len(data), chunk_size):
                    seq += 1
                    b64 = base64.b64encode(data[off : off + chunk_size]).decode("ascii")
                    acked = False
                    for _attempt in range(3):
                        ev.clear()
                        if self._bus.send_cmd(f"FILE_PUT_CHUNK {op_id} {seq} {b64}") is None:
                            raise RuntimeError("Serial send failed")
                        deadline = time.monotonic() + 5.0
                        while True:
                            rem = max(0.01, deadline - time.monotonic())
                            if not ev.wait(timeout=rem):
                                break
                            if op["errno"]:
                                self._raise_for_errno(
                                    int(op["errno"]),
                                    op.get("abort_reason")
                                    or f"put chunk {seq} failed errno={op['errno']}",
                                )
                            if op["ack_seq"] == seq:
                                acked = True
                                break
                            if op["ack_seq"] < seq and time.monotonic() < deadline:
                                ev.clear()
                                continue
                            break
                        if acked:
                            break
                    if not acked:
                        self._raise_for_errno(
                            int(op["errno"]),
                            op.get("abort_reason") or f"put chunk {seq} failed errno={op['errno']}",
                        )
                ev.clear()
                if self._bus.send_cmd(f"FILE_PUT_END {op_id}") is None:
                    raise RuntimeError("Serial send failed")
                if not ev.wait(timeout=10.0) or not op["done"] or op["errno"]:
                    self._raise_for_errno(
                        int(op["errno"]),
                        op.get("abort_reason") or f"put end failed errno={op['errno']}",
                    )
                return {"ok": True, "bytes": op.get("bytes", len(data))}
            finally:
                with self._ops_lock:
                    self._ops.pop(op_id, None)

    def get_file(self, remote: str, timeout: float = 60.0) -> bytes:
        validate_remote_path(remote)
        if not self._bus.is_connected():
            raise RuntimeError("Device is offline or booting")
        with self._dev_lock:
            op_id = self._next_id()
            ev = threading.Event()
            op: dict[str, Any] = {"ev": ev, "data": [], "done": False, "errno": 0}
            with self._ops_lock:
                self._ops[op_id] = op
            try:
                if self._bus.send_cmd(f"FILE_GET {op_id} {remote}") is None:
                    raise RuntimeError("Serial send failed")
                if not ev.wait(timeout=timeout):
                    raise TimeoutError(f"get timed out after {timeout}s")
                if not op["done"] or op["errno"]:
                    self._raise_for_errno(
                        int(op["errno"]),
                        op.get("abort_reason") or f"get failed errno={op['errno']} ({remote})",
                    )
                return b"".join(op["data"])
            finally:
                with self._ops_lock:
                    self._ops.pop(op_id, None)
