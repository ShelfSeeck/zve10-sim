"""Thread-safe UNIX serial transport and table-driven line dispatcher."""
from __future__ import annotations

from pathlib import Path
import socket
import threading
import time
from typing import Callable

LineCallback = Callable[[str, int], bool | None]
FaultCallback = Callable[[int, str], None]

DEFAULT_FAULT_PATTERNS: tuple[str, ...] = (
    "Kernel panic",
    "Unhandled fault",
    "Synchronous External Abort",
    "SError Interrupt",
    "FirmwareFault",
    "Unable to handle kernel",
)


class SerialBus:
    def __init__(
        self,
        exception_policy: str = "auto_escape",
        on_fault: FaultCallback | None = None,
        fault_patterns: tuple[str, ...] | None = None,
    ) -> None:
        self._ser_lock = threading.Lock()
        self._wait_lock = threading.Lock()
        self._sock: socket.socket | None = None
        self._gen = 0
        self._stop_all = False
        self._wait_events: dict[str, list[tuple[threading.Event, list[str]]]] = {}
        self._prefix_handlers: list[tuple[str, LineCallback]] = []
        self._exact_handlers: dict[str, LineCallback] = {}
        self._fallback_handler: LineCallback | None = None
        self.exception_policy: str = exception_policy
        self._on_fault: FaultCallback | None = on_fault
        self._fault_patterns: tuple[str, ...] = (
            tuple(fault_patterns) if fault_patterns is not None else DEFAULT_FAULT_PATTERNS
        )

    def set_exception_policy(
        self,
        policy: str,
        on_fault: FaultCallback | None = None,
        fault_patterns: tuple[str, ...] | list[str] | None = None,
    ) -> None:
        if policy not in ("auto_escape", "fault_halt", "ignore"):
            raise ValueError(f"Unsupported exception_policy: {policy!r}")
        self.exception_policy = policy
        if on_fault is not None:
            self._on_fault = on_fault
        if fault_patterns is not None:
            self._fault_patterns = tuple(str(p) for p in fault_patterns)

    def register_prefix(self, prefix: str, cb: LineCallback) -> None:
        self._prefix_handlers.append((prefix, cb))

    def register_exact(self, text: str, cb: LineCallback) -> None:
        self._exact_handlers[text] = cb

    def set_fallback(self, cb: LineCallback) -> None:
        self._fallback_handler = cb

    def is_connected(self) -> bool:
        with self._ser_lock:
            return self._sock is not None

    def wake_all_waiters(self) -> None:
        with self._wait_lock:
            for entries in self._wait_events.values():
                for ev, _ in entries:
                    ev.set()

    def detach(self, reason: str = "detached") -> None:
        del reason
        with self._ser_lock:
            self._gen += 1
            sock = self._sock
            self._sock = None
        if sock is not None:
            try:
                sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                sock.close()
            except OSError:
                pass
        self.wake_all_waiters()

    def shutdown(self) -> None:
        self._stop_all = True
        self.detach("shutdown")

    def send_cmd(
        self, cmd: str, wait_prefix: str | None = None, timeout: float = 4.0
    ) -> str | None:
        ev = threading.Event()
        holder: list[str] = []
        entry = (ev, holder)
        if wait_prefix:
            with self._wait_lock:
                self._wait_events.setdefault(wait_prefix, []).append(entry)
        try:
            with self._ser_lock:
                if self._sock is None:
                    return None
                try:
                    self._sock.sendall((cmd + "\n").encode("utf-8"))
                except OSError:
                    return None
            if wait_prefix:
                ev.wait(timeout=timeout)
                return holder[0] if holder else None
            return "OK"
        finally:
            if wait_prefix:
                with self._wait_lock:
                    entries = self._wait_events.get(wait_prefix)
                    if entries:
                        try:
                            entries.remove(entry)
                        except ValueError:
                            pass
                        if not entries:
                            self._wait_events.pop(wait_prefix, None)

    def dispatch_line(self, line: str, gen: int) -> bool:
        line = line.strip("\r")
        if not line:
            return False
        exact_cb = self._exact_handlers.get(line)
        if exact_cb is not None:
            if exact_cb(line, gen):
                return True
        else:
            handled = False
            for prefix, cb in self._prefix_handlers:
                if line.startswith(prefix):
                    handled = True
                    if cb(line, gen):
                        return True
                    break
            if not handled and self._fallback_handler is not None:
                if self._fallback_handler(line, gen):
                    return True

        with self._wait_lock:
            for prefix, entries in list(self._wait_events.items()):
                if line.startswith(prefix):
                    for ev, holder in entries:
                        holder.append(line)
                        ev.set()
        return False

    def attach(
        self,
        gen: int,
        sock_path: Path,
        on_connect: Callable[[Path], None] | None = None,
        on_disconnect: Callable[[int, str], None] | None = None,
        on_error: Callable[[str], None] | None = None,
    ) -> threading.Thread:
        with self._ser_lock:
            self._gen = gen
        t = threading.Thread(
            target=self._worker,
            args=(gen, sock_path, on_connect, on_disconnect, on_error),
            daemon=True,
        )
        t.start()
        return t

    def _match_fault_line(self, line: str) -> str | None:
        if line.startswith("SIM_PLUGIN_LOG:"):
            return None
        if "Entering exception monitor." in line or "Exception>" in line:
            return f"Exception monitor triggered: {line[:160]}"
        for pat in self._fault_patterns:
            if pat in line:
                return f"FirmwareFault ({pat}): {line[:160]}"
        return None

    def _worker(
        self,
        gen: int,
        sock_path: Path,
        on_connect: Callable[[Path], None] | None,
        on_disconnect: Callable[[int, str], None] | None,
        on_error: Callable[[str], None] | None,
    ) -> None:
        s: socket.socket | None = None
        last_exc: OSError | None = None
        for _ in range(100):
            if self._stop_all or gen != self._gen:
                return
            if sock_path.exists():
                cand = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                cand.settimeout(5.0)
                try:
                    cand.connect(str(sock_path))
                    s = cand
                    break
                except OSError as exc:
                    last_exc = exc
                    cand.close()
            time.sleep(0.05)

        if s is None:
            if on_error:
                on_error(f"serial connect error: {last_exc}")
            if on_disconnect:
                on_disconnect(gen, f"serial connect error: {last_exc}")
            return

        with self._ser_lock:
            if self._stop_all or gen != self._gen:
                s.close()
                return
            self._sock = s
        if on_connect:
            on_connect(sock_path)

        reason = "serial EOF"
        buf = bytearray()
        last_exc_escape = 0.0
        fault_notified = False

        def _maybe_handle_exception(trigger: str, detail: str = "") -> bool:
            nonlocal last_exc_escape, fault_notified
            policy = self.exception_policy
            if policy == "ignore":
                return False
            if policy == "fault_halt":
                if not fault_notified:
                    fault_notified = True
                    msg = detail or f"FirmwareFault detected ({trigger})"
                    if on_error:
                        on_error(msg)
                    if self._on_fault:
                        self._on_fault(gen, msg)
                return True

            # Default: auto_escape (Gen1 Astra)
            now = time.monotonic()
            if now - last_exc_escape < 0.2:
                return False
            last_exc_escape = now
            with self._ser_lock:
                if self._sock is s and not self._stop_all and gen == self._gen:
                    try:
                        s.sendall(b"exit\n")
                    except OSError:
                        return False
            if on_error:
                on_error(f"kernel Exception> monitor detected ({trigger}); auto-sent 'exit'")
            return False

        try:
            while not self._stop_all and gen == self._gen:
                try:
                    chunk = s.recv(65536)
                    if not chunk:
                        reason = "serial EOF"
                        break
                    buf.extend(chunk)
                    while True:
                        nl = buf.find(b"\n")
                        if nl < 0:
                            break
                        line = bytes(buf[:nl]).decode("utf-8", errors="replace").strip("\r")
                        del buf[: nl + 1]
                        if line:
                            if self.exception_policy == "fault_halt":
                                fault_msg = self._match_fault_line(line)
                                if fault_msg:
                                    _maybe_handle_exception("line", fault_msg)
                                    reason = fault_msg
                                    return
                            elif not line.startswith("SIM_PLUGIN_LOG:") and (
                                "Entering exception monitor." in line or "Exception>" in line
                            ):
                                _maybe_handle_exception("line")
                            try:
                                if self.dispatch_line(line, gen):
                                    return
                            except Exception as exc:
                                if on_error:
                                    on_error(f"serial parse error: {exc} line={line[:80]}")
                    if b"Exception>" in buf and not buf.startswith(b"SIM_PLUGIN_LOG:"):
                        if _maybe_handle_exception("prompt", "Exception> monitor prompt detected"):
                            reason = "Exception> monitor prompt detected"
                            return
                except socket.timeout:
                    continue
                except OSError as exc:
                    reason = f"serial recv error: {exc}"
                    with self._ser_lock:
                        still_active = (not self._stop_all and gen == self._gen and self._sock is s)
                    if still_active and on_error:
                        on_error(reason)
                    break
        finally:
            with self._ser_lock:
                if self._sock is s:
                    self._sock = None
                try:
                    s.close()
                except OSError:
                    pass
            self.wake_all_waiters()
            if on_disconnect:
                on_disconnect(gen, reason)
