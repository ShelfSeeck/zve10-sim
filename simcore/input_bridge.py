"""Hardware input and simulation state bridge over SerialBus, TargetAdapter, and FramePipeline."""
from __future__ import annotations

import time
from typing import Any, Callable

from .capture import FramePipeline
from .config import validate_uart_token
from .serial_bus import SerialBus
from .target_base import CameraTargetAdapter


def send_uart_key_event(serial: Any, code: str, action: str, hold_ms: int) -> None:
    """Emit UART KEYIN press/repeat/release sequence for short and long presses."""
    if action == "long":
        serial.send_cmd(f"KEYIN {code} press")
        total_s = max(0.05, min(10.0, hold_ms / 1000.0))
        if total_s > 0.35:
            time.sleep(0.35)
            elapsed = 0.35
            while elapsed < total_s:
                serial.send_cmd(f"KEYIN {code} repeat")
                step = min(0.12, total_s - elapsed)
                time.sleep(step)
                elapsed += step
        else:
            time.sleep(total_s)
        serial.send_cmd(f"KEYIN {code} release")
    else:
        serial.send_cmd(f"KEYIN {code} {action}")


class InputBridge:
    def __init__(
        self,
        serial: SerialBus,
        pipeline: FramePipeline,
        is_powered: Callable[[], bool],
        get_state: Callable[[], dict[str, Any]],
        scene: str = "scenic",
        adapter_getter: Callable[[], CameraTargetAdapter | None] | None = None,
        is_faulted: Callable[[], bool] | None = None,
    ) -> None:
        self._serial = serial
        self._pipeline = pipeline
        self._is_powered = is_powered
        self._get_state = get_state
        self._adapter_getter = adapter_getter
        self._is_faulted = is_faulted

        self.scene = scene
        self.flipped = 0
        self.rec = 0
        self.exp_mode = 1
        self.temp_box_raw = 650
        self.temp_batt_f = 95
        self.mode_dial = "P"
        self.still_movie_sq = "still"
        self.sd_inserted = False

    def _adapter(self) -> CameraTargetAdapter | None:
        return self._adapter_getter() if self._adapter_getter is not None else None

    def _check_fault_blocked(self) -> dict[str, Any] | None:
        if self._is_faulted is not None and self._is_faulted():
            return {"ok": False, "faulted": True, "error": "Firmware fault active; reboot required"}
        return None

    def reset_volatile(self) -> None:
        self.flipped = 0
        self.rec = 0

    def send_key(self, code: str, action: str = "click", hold_ms: int = 650) -> dict[str, Any]:
        fault = self._check_fault_blocked()
        if fault is not None:
            return fault
        if not self._is_powered():
            return {"ok": True, "powered": False}
        validate_uart_token(code, "code")
        validate_uart_token(action, "action")
        self._pipeline.mark_input_ts()
        adapter = self._adapter()
        if adapter is not None:
            return adapter.send_key(code=code, action=action, hold_ms=hold_ms, serial=self._serial)
        send_uart_key_event(self._serial, code, action, hold_ms)
        return {"ok": True}

    def send_dial(self, target: str = "wheel", delta: int = 1) -> dict[str, Any]:
        fault = self._check_fault_blocked()
        if fault is not None:
            return fault
        if not self._is_powered():
            return {"ok": True, "powered": False}
        validate_uart_token(target, "target")
        clamped = max(-32, min(32, int(delta)))
        self._pipeline.mark_input_ts()
        adapter = self._adapter()
        if adapter is not None:
            return adapter.send_dial(target=target, delta=clamped, serial=self._serial)
        self._serial.send_cmd(f"DIAL {target} {clamped}")
        return {"ok": True}

    def send_touch(
        self, action: str = "tap", x: int = 0, y: int = 0, x2: int = 0, y2: int = 0, steps: int = 5
    ) -> dict[str, Any]:
        fault = self._check_fault_blocked()
        if fault is not None:
            return fault
        if not self._is_powered():
            return {"ok": True, "powered": False}
        validate_uart_token(action, "action")
        if action != "move":
            self._pipeline.mark_input_ts()
        adapter = self._adapter()
        if adapter is not None:
            return adapter.send_touch(
                action=action, x=int(x), y=int(y), x2=int(x2), y2=int(y2), steps=int(steps), serial=self._serial
            )
        if action == "swipe":
            n_steps = max(2, min(30, int(steps)))
            self._serial.send_cmd(f"TOUCH down {int(x)} {int(y)}")
            for i in range(1, n_steps + 1):
                mx = int(x + (x2 - x) * i / n_steps)
                my = int(y + (y2 - y) * i / n_steps)
                time.sleep(0.018)
                self._serial.send_cmd(f"TOUCH move {mx} {my}")
            self._serial.send_cmd(f"TOUCH up {int(x2)} {int(y2)}")
        else:
            self._serial.send_cmd(f"TOUCH {action} {int(x)} {int(y)}")
        return {"ok": True}

    def set_mode_dial(self, mode: str | int) -> dict[str, Any]:
        fault = self._check_fault_blocked()
        if fault is not None:
            return fault
        adapter = self._adapter()
        if adapter is not None:
            res = adapter.set_mode_dial(mode, self._serial)
            if res.get("ok") and res.get("mode"):
                self.mode_dial = str(res["mode"])
            return res
        self.mode_dial = str(mode).upper()
        return {"ok": True, "mode": self.mode_dial}

    def set_still_movie_sq(self, mode: str | int) -> dict[str, Any]:
        fault = self._check_fault_blocked()
        if fault is not None:
            return fault
        adapter = self._adapter()
        if adapter is not None:
            res = adapter.set_still_movie_sq(mode, self._serial)
            if res.get("ok") and res.get("shoot_mode"):
                self.still_movie_sq = str(res["shoot_mode"])
            return res
        sm = validate_uart_token(str(mode), "shoot_mode")
        self.still_movie_sq = sm
        self._serial.send_cmd(f"SHOOTMODE {sm}")
        return {"ok": True, "shoot_mode": sm}

    def update_sim(self, body: dict[str, Any]) -> dict[str, Any]:
        if "scene" in body:
            self.scene = str(body["scene"])
            self._pipeline.recompose(self.scene)
        if not self._is_powered():
            return self._get_state()
        if self._check_fault_blocked() is not None:
            return self._get_state()
        if "flip" in body:
            self.flipped = 1 if body["flip"] else 0
            self._serial.send_cmd(f"FLIP {self.flipped}")
            self._serial.send_cmd("REPAINT")
        if "rec" in body:
            self.rec = 1 if body["rec"] else 0
            self._serial.send_cmd(f"SET_REC {self.rec}")
            self._serial.send_cmd("REPAINT")
        if "exp_mode" in body:
            self.exp_mode = int(body["exp_mode"])
            self._serial.send_cmd(f"SET_EXP_MODE {self.exp_mode}")
        if "temp_box_raw" in body or "temp_batt_f" in body:
            self.temp_box_raw = int(body.get("temp_box_raw", self.temp_box_raw))
            self.temp_batt_f = int(body.get("temp_batt_f", self.temp_batt_f))
            self._serial.send_cmd(f"SET_TEMP {self.temp_box_raw} {self.temp_batt_f}")
        if "shoot_mode" in body:
            self.set_still_movie_sq(body["shoot_mode"])
        if "mode_dial" in body:
            self.set_mode_dial(body["mode_dial"])
        if body.get("open_menu"):
            self._serial.send_cmd("OPEN_MENU")
        if body.get("repaint"):
            self._serial.send_cmd("REPAINT")
        return self._get_state()
