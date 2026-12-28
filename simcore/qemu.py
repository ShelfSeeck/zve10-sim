"""QEMU process lifecycle management and stderr logging."""
from __future__ import annotations

from pathlib import Path
import subprocess
import threading
from typing import Callable

from .config import CMDLINE, KERNEL_IMG, QEMU_BIN, ROOT, SHM_RAM

CommandBuilder = Callable[[Path | None, Path | None], list[str]]


class QemuProcess:
    def __init__(
        self,
        qmp_sock: Path,
        ser_sock: Path,
        shm_ram: Path = SHM_RAM,
        stderr_log: Path | None = None,
        command_builder: CommandBuilder | None = None,
    ) -> None:
        self.qmp_sock = qmp_sock
        self.ser_sock = ser_sock
        self.shm_ram = shm_ram
        self.stderr_log = stderr_log or (ROOT / "work" / "qemu-stderr.log")
        self._command_builder: CommandBuilder | None = command_builder
        self._proc: subprocess.Popen[bytes] | None = None
        self._lock = threading.Lock()

    def set_command_builder(self, builder: CommandBuilder | None) -> None:
        with self._lock:
            self._command_builder = builder

    def build_command(self, cpio_path: Path | None, nand_path: Path | None = None) -> list[str]:
        if self._command_builder is not None:
            return self._command_builder(cpio_path, nand_path)
        del nand_path
        return [
            QEMU_BIN,
            "-M", "zve10,memory-backend=zve10ram",
            "-cpu", "cortex-a9", "-smp", "1", "-m", "1024",
            "-object", f"memory-backend-file,id=zve10ram,size=1024M,mem-path={self.shm_ram},share=on",
            "-accel", "tcg,tb-size=512",
            "-kernel", KERNEL_IMG,
            "-initrd", str(cpio_path),
            "-append", CMDLINE,
            "-display", "none", "-monitor", "none", "-no-reboot",
            "-qmp", f"unix:{self.qmp_sock},server=on,wait=off",
            "-serial", f"unix:{self.ser_sock},server=on,wait=off",
        ]

    def start(
        self,
        cpio_path: Path | None = None,
        nand_path: Path | None = None,
        cmd: list[str] | None = None,
    ) -> subprocess.Popen[bytes]:
        self.stop()
        for p in (self.qmp_sock, self.ser_sock, self.shm_ram):
            if p.exists():
                try:
                    p.unlink()
                except OSError:
                    pass
        self.qmp_sock.parent.mkdir(parents=True, exist_ok=True)
        self.stderr_log.parent.mkdir(parents=True, exist_ok=True)
        final_cmd = list(cmd) if cmd is not None else self.build_command(cpio_path, nand_path)
        err_f = self.stderr_log.open("wb")
        try:
            proc = subprocess.Popen(final_cmd, stdout=subprocess.DEVNULL, stderr=err_f)
        finally:
            err_f.close()
        with self._lock:
            self._proc = proc
        return proc

    def stop(self) -> None:
        with self._lock:
            proc = self._proc
            self._proc = None
        if proc is not None:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    try:
                        proc.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        pass
            else:
                try:
                    proc.wait(timeout=0.1)
                except Exception:
                    pass
        if self.shm_ram.exists():
            try:
                self.shm_ram.unlink()
            except OSError:
                pass

    def is_alive(self) -> bool:
        with self._lock:
            proc = self._proc
        return proc is not None and proc.poll() is None

    def returncode(self) -> int | None:
        with self._lock:
            proc = self._proc
        if proc is None:
            return None
        return proc.poll()

    def read_stderr_tail(self, max_bytes: int = 1024) -> str:
        if not self.stderr_log.is_file():
            return ""
        try:
            data = self.stderr_log.read_bytes()
            return data[-max_bytes:].decode("utf-8", errors="replace").strip()
        except OSError:
            return ""
