#!/usr/bin/env python3
"""E2E verification for pure stock ZV-E10 virtual camera (and optional external --plugin)."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parent.parent
PORT = 8759
_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def req(path: str, payload: dict | None = None) -> tuple[int, bytes]:
    url = f"http://127.0.0.1:{PORT}{path}"
    if payload is None:
        r = _OPENER.open(url, timeout=10)
    else:
        r = _OPENER.open(
            urllib.request.Request(
                url,
                data=json.dumps(payload).encode(),
                headers={"Content-Type": "application/json"},
                method="POST",
            ),
            timeout=10,
        )
    return r.status, r.read()


def get_state() -> dict:
    return json.loads(req("/api/state")[1])


def wait_ready(timeout: float = 90.0) -> dict:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            st = get_state()
            if st.get("powered") and st.get("ready") and st.get("frame_seq", 0) > 0:
                return st
        except Exception:
            pass
        time.sleep(0.8)
    raise TimeoutError("Simulator did not become ready in time")


def wait_powered_off(timeout: float = 15.0) -> dict:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        st = get_state()
        if st.get("powered") is False and st.get("ready") is False:
            return st
        time.sleep(0.3)
    raise TimeoutError("Simulator did not power off in time")


def wait_log_status(key: str, expected: int, timeout: float = 12.0) -> dict:
    deadline = time.monotonic() + timeout
    last = {}
    while time.monotonic() < deadline:
        last = get_state()
        if last.get("log_status", {}).get(key) == expected:
            return last
        time.sleep(0.3)
    logs = req("/api/logs")[1].decode(errors="replace")
    raise AssertionError(f"Expected log_status[{key}]=={expected}, got {last.get('log_status')}; logs={logs[-800:]}")


def verify_stock_cycle() -> None:
    st = wait_ready()
    time.sleep(1.2)
    st = get_state()
    ls = st["log_status"]
    print("stock ready:", ls, "seq=", st["frame_seq"], "plugins=", st["plugins"], flush=True)
    assert st["profile"] == "stock" and st["plugins"] == [], f"Expected stock profile, got {st}"
    assert ls.get("init") == 0 and ls.get("caut") == 0 and ls.get("ufb") == 0, f"Bad boot status: {ls}"
    assert st.get("flipped") == 0, f"Expected upright boot, got flipped={st.get('flipped')}"

    # Verify /api/frame.jpg is non-black
    _, jpg = req("/api/frame.jpg")
    assert len(jpg) > 20000, f"Expected non-black scenic JPEG, got {len(jpg)} bytes"

    # Temp Warn / Danger / Normal
    req("/api/sim", {"temp_box_raw": 430, "temp_batt_f": 118})
    time.sleep(0.8)
    req("/api/sim", {"temp_box_raw": 300, "temp_batt_f": 135})
    time.sleep(0.8)
    req("/api/sim", {"temp_box_raw": 650, "temp_batt_f": 95})

    # Scene switching
    for scene in ("studio", "highkey", "raw_black", "scenic"):
        st_sc = json.loads(req("/api/sim", {"scene": scene})[1])
        assert st_sc.get("scene") == scene, f"Scene mismatch: {st_sc}"

    # Physical key/dial/touch + 180 deg Flip
    req("/api/key", {"code": "0x15010070", "action": "click"})
    req("/api/dial", {"target": "wheel", "delta": 1})
    req("/api/touch", {"action": "tap", "x": 320, "y": 240})
    st_f1 = json.loads(req("/api/sim", {"flip": 1})[1])
    assert st_f1.get("flipped") == 1
    time.sleep(0.4)
    st_f0 = json.loads(req("/api/sim", {"flip": 0})[1])
    assert st_f0.get("flipped") == 0
    time.sleep(0.4)

    # Sony MENU open -> menu=1
    req("/api/sim", {"open_menu": True})
    wait_log_status("menu", 1)
    print("stock MENU open OK (menu=1)", flush=True)

    _, shot_b = req("/api/screenshot", {})
    shot = json.loads(shot_b)
    assert Path(shot["composed"]).exists() and Path(shot["composed"]).stat().st_size > 0
    assert Path(shot["raw"]).exists() and Path(shot["raw"]).stat().st_size > 0
    print("stock screenshot:", shot, flush=True)

    # Physical OFF/ON power switch cycle
    off_res = json.loads(req("/api/power", {"action": "off"})[1])
    assert off_res.get("powered") is False
    wait_powered_off()
    _, off_jpg = req("/api/frame.jpg")
    assert len(off_jpg) < 10000, f"Expected pure-black JPEG when powered off, got {len(off_jpg)} bytes"
    on_res = json.loads(req("/api/power", {"action": "on"})[1])
    assert on_res.get("powered") is True
    wait_ready(90.0)
    print("stock power OFF/ON cycle OK", flush=True)

    # Verify host persistence across reboot: put -> reboot -> get
    import base64
    marker = f"persist-e2e-{int(time.time())}".encode("utf-8")
    put_res = json.loads(
        req(
            "/api/device/put",
            {
                "remote": "/log/e2e_persist.txt",
                "data_b64": base64.b64encode(marker).decode("ascii"),
                "mode": "0644",
            },
        )[1]
    )
    assert put_res.get("ok"), f"put failed: {put_res}"
    req("/api/device/reboot", {})
    wait_ready(90.0)
    get_res = json.loads(req("/api/device/get", {"remote": "/log/e2e_persist.txt"})[1])
    assert base64.b64decode(get_res["data_b64"]) == marker, "Persistence mismatch after reboot"
    print("stock persistence put -> reboot -> get OK", flush=True)

    # Verify zero EBADF serial recv errors
    logs = req("/api/logs")[1].decode(errors="replace")
    assert "Bad file descriptor" not in logs, f"Unexpected EBADF in logs: {logs[-600:]}"


def verify_external_plugin(plugin_path: str) -> None:
    p = Path(plugin_path)
    assert p.is_file(), f"Plugin not found: {plugin_path}"
    req("/api/reload", {"profile": "custom", "plugins": [str(p)], "lang": "cn"})
    time.sleep(1.5)
    st = wait_ready(90.0)
    time.sleep(1.2)
    st = get_state()
    ls = st["log_status"]
    print("external plugin ready:", st["plugins"], ls, "seq=", st["frame_seq"], flush=True)
    assert st["plugins"] == [str(p)], f"Expected mounted plugin {[str(p)]}, got {st['plugins']}"
    assert ls.get("init") == 0 and ls.get("caut") == 0 and ls.get("ufb") == 0, f"Bad plugin boot status: {ls}"

    # C1 menu toggle + Sony MENU check
    req("/api/key", {"code": "0x150102A0", "action": "click"})
    time.sleep(0.5)
    req("/api/key", {"code": "0x150102A0", "action": "click"})
    time.sleep(0.4)
    req("/api/sim", {"open_menu": True})
    wait_log_status("menu", 1)
    print("external plugin MENU open OK (menu=1)", flush=True)

    # Unmount back to pure stock
    req("/api/reload", {"profile": "stock", "lang": "cn"})
    time.sleep(1.5)
    st_back = wait_ready(90.0)
    assert st_back["profile"] == "stock" and st_back["plugins"] == []
    print("unmount back to stock OK", flush=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default="zve10", help="Camera target ID or alias (default: zve10)")
    ap.add_argument("--plugin", default="", help="Optional external ARMv7 .so to test hot-mount & unmount")
    args = ap.parse_args()

    srv_log = open(f"/tmp/{args.model}-e2e-server.log", "wb")
    proc = subprocess.Popen(
        [sys.executable, "-u", str(ROOT / "sim.py"), "--model", args.model, "--lang", "cn", "--port", str(PORT)],
        stdout=srv_log,
        stderr=subprocess.STDOUT,
    )
    try:
        verify_stock_cycle()
        if args.plugin:
            verify_external_plugin(args.plugin)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        srv_log.close()
    print("E2E_VERIFY_PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
