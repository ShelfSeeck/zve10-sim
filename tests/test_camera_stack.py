#!/usr/bin/env python3
"""Host unit tests for VirtualCameraStack, EXIF still capture, and /api/camera* routes."""
from __future__ import annotations

import io
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import threading
import time
import unittest
from urllib.error import HTTPError
from urllib.request import ProxyHandler, Request, build_opener

from PIL import Image

_NO_PROXY_OPENER = build_opener(ProxyHandler({}))

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts import liveview_compose as lvc
from simcore.camera_stack import VirtualCameraStack, parse_cube_lut
from simcore.capture import FramePipeline
from simcore.config import BootOptions, ProfileConfig
from simcore.facade import SimFacade
from simcore.http_api import FastHTTPServer, make_handler
from simcore.target_base import CapturedFrame


def _make_test_rgb24(width: int = 128, height: int = 96) -> bytes:
    """Create a deterministic colorful gradient + checkerboard test pattern."""
    buf = bytearray(width * height * 3)
    idx = 0
    for y in range(height):
        for x in range(width):
            checker = 20 if ((x // 8 + y // 8) & 1) else -20
            r = max(0, min(255, int(40 + 180 * x / max(1, width - 1)) + checker))
            g = max(0, min(255, int(40 + 170 * y / max(1, height - 1)) + checker))
            b = max(0, min(255, int(190 - 130 * x / max(1, width - 1)) - checker))
            buf[idx] = r
            buf[idx + 1] = g
            buf[idx + 2] = b
            idx += 3
    return bytes(buf)


def _mean_rgb(rgb24: bytes) -> tuple[float, float, float]:
    n = len(rgb24) // 3
    if n <= 0:
        return (0.0, 0.0, 0.0)
    r = sum(rgb24[0::3]) / n
    g = sum(rgb24[1::3]) / n
    b = sum(rgb24[2::3]) / n
    return (r, g, b)


def _luma_from_rgb(rgb: tuple[float, float, float]) -> float:
    return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]


def _make_cube_text(size: int = 17, mode: str = "swap_rb") -> str:
    lines = [f'TITLE "Test_{mode}"', f"LUT_3D_SIZE {size}", "DOMAIN_MIN 0.0 0.0 0.0", "DOMAIN_MAX 1.0 1.0 1.0"]
    denom = float(size - 1)
    for bi in range(size):
        b = bi / denom
        for gi in range(size):
            g = gi / denom
            for ri in range(size):
                r = ri / denom
                if mode == "swap_rb":
                    lines.append(f"{b:.5f} {g:.5f} {r:.5f}")
                elif mode == "warm_lift":
                    lines.append(f"{min(1.0, r * 1.15 + 0.05):.5f} {g:.5f} {b * 0.75:.5f}")
                else:
                    lines.append(f"{r:.5f} {g:.5f} {b:.5f}")
    return "\n".join(lines) + "\n"


class AutoExposureSolverTests(unittest.TestCase):
    def test_ae_modes_p_a_s_m_and_ev_comp(self) -> None:
        cam = VirtualCameraStack()

        # Program mode: dark scene raises ISO, bright scene lowers ISO & speeds shutter
        cam.update({"exp_mode": "P", "iso": 0, "ev_comp": 0.0})
        dark = cam.solve_exposure(measured_luma=0.04)
        bright = cam.solve_exposure(measured_luma=0.85)
        self.assertGreater(dark["effective_iso"], bright["effective_iso"])
        self.assertLess(
            bright["effective_shutter_num"] / bright["effective_shutter_den"],
            dark["effective_shutter_num"] / dark["effective_shutter_den"],
        )

        # Aperture priority: aperture stays locked, shutter adapts to luminance
        cam.update({"exp_mode": "A", "aperture_x10": 80, "iso": 100, "ev_comp": 0.0})
        a_dark = cam.solve_exposure(measured_luma=0.15)
        a_bright = cam.solve_exposure(measured_luma=0.80)
        self.assertEqual(a_dark["effective_aperture_x10"], 80)
        self.assertEqual(a_bright["effective_aperture_x10"], 80)
        self.assertGreater(
            a_dark["effective_shutter_num"] / a_dark["effective_shutter_den"],
            a_bright["effective_shutter_num"] / a_bright["effective_shutter_den"],
        )

        # Shutter priority: shutter locked (and flash sync clamps to 1/160 unless HSS)
        cam.update({"exp_mode": "S", "shutter_num": 1, "shutter_den": 1000, "iso": 0, "flash_hss": False})
        s_sync = cam.solve_exposure(measured_luma=0.45, flash_active=True)
        self.assertLessEqual(s_sync["effective_shutter_den"], 160)
        cam.update({"flash_hss": True})
        s_hss = cam.solve_exposure(measured_luma=0.45, flash_active=True)
        self.assertEqual(s_hss["effective_shutter_den"], 1000)

        # Manual mode: increasing ISO brightens image exposure shift; faster shutter darkens it
        cam.update({"exp_mode": "M", "aperture_x10": 40, "shutter_num": 1, "shutter_den": 125, "iso": 100})
        m_base = cam.solve_exposure(measured_luma=0.45)
        cam.update({"iso": 800})
        m_high_iso = cam.solve_exposure(measured_luma=0.45)
        self.assertAlmostEqual(m_high_iso["ev_shift"] - m_base["ev_shift"], 3.0, delta=0.2)

        cam.update({"iso": 100, "shutter_den": 500})
        m_fast_shutter = cam.solve_exposure(measured_luma=0.45)
        self.assertAlmostEqual(m_base["ev_shift"] - m_fast_shutter["ev_shift"], 2.0, delta=0.2)

    def test_lens_presets_and_variable_open_aperture(self) -> None:
        cam = VirtualCameraStack()
        cam.update({"lens_preset": "sel1650", "focal_mm": 50.0, "aperture_x10": 18})
        st = cam.get_state()
        self.assertEqual(st["focal_mm"], 50.0)
        # At 50mm on 16-50mm F3.5-5.6, open aperture clamps to F5.6
        self.assertEqual(st["open_aperture_x10"], 56)
        self.assertGreaterEqual(st["aperture_x10"], 56)

        cam.update({"lens_preset": "sel35f18", "aperture_x10": 18})
        st2 = cam.get_state()
        self.assertEqual(st2["focal_mm"], 35.0)
        self.assertEqual(st2["aperture_x10"], 18)


class ColorPipelineIspTests(unittest.TestCase):
    def setUp(self) -> None:
        self.w, self.h = 128, 96
        self.rgb = _make_test_rgb24(self.w, self.h)

    def test_wb_kelvin_and_ab_gm_shifts(self) -> None:
        cam = VirtualCameraStack()
        cam.update({"wb_kelvin": 3000, "wb_ab": 0, "wb_gm": 0})
        cool_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        cool_m = _mean_rgb(cool_rgb)

        cam.update({"wb_kelvin": 8500, "wb_ab": 0, "wb_gm": 0})
        warm_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        warm_m = _mean_rgb(warm_rgb)

        # 3000K cools (higher B/R ratio); 8500K warms (higher R/B ratio)
        self.assertGreater(cool_m[2] / max(1.0, cool_m[0]), warm_m[2] / max(1.0, warm_m[0]) * 1.35)
        self.assertGreater(warm_m[0], cool_m[0])

        # Green-Magenta micro-shift
        cam.update({"wb_kelvin": 5500, "wb_gm": -9})
        green_m = _mean_rgb(cam.process_rgb24(self.rgb, self.w, self.h)[0])
        cam.update({"wb_gm": 9})
        magenta_m = _mean_rgb(cam.process_rgb24(self.rgb, self.w, self.h)[0])
        self.assertGreater(green_m[1], magenta_m[1] + 10.0)

    def test_creative_styles_and_picture_profiles(self) -> None:
        cam = VirtualCameraStack()
        base_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)

        # Black & White: R == G == B for every pixel
        cam.update({"creative_style": "bw"})
        bw_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        diffs = [abs(bw_rgb[i] - bw_rgb[i + 1]) + abs(bw_rgb[i + 1] - bw_rgb[i + 2]) for i in range(0, len(bw_rgb), 3)]
        self.assertLessEqual(max(diffs), 1)

        # Sepia: warm R > G > B
        cam.update({"creative_style": "sepia"})
        sep_m = _mean_rgb(cam.process_rgb24(self.rgb, self.w, self.h)[0])
        self.assertGreater(sep_m[0], sep_m[1])
        self.assertGreater(sep_m[1], sep_m[2])

        # Film look (FL) visibly modifies image compared to std
        cam.update({"creative_style": "fl"})
        fl_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        self.assertNotEqual(fl_rgb, base_rgb)

        # S-Log3 raises dark floor (~24/255) and compresses contrast
        cam.update({"creative_style": "std", "picture_profile": "slog3"})
        dark_patch = bytes([4, 4, 4] * (self.w * self.h))
        slog_dark, _, _ = cam.process_rgb24(dark_patch, self.w, self.h)
        self.assertGreater(_mean_rgb(slog_dark)[0], 20.0)

    def test_cube_3d_lut_parse_and_apply(self) -> None:
        cube_text = _make_cube_text(size=17, mode="swap_rb")
        lut = parse_cube_lut(cube_text)
        self.assertEqual(lut.size, 17)
        self.assertEqual(lut.name, "Test_swap_rb")

        cam = VirtualCameraStack()
        # Solid reddish test frame -> R/B swap LUT should turn it blueish
        red_frame = bytes([210, 60, 30] * (self.w * self.h))
        cam.set_lut(cube_text=cube_text, strength=1.0)
        swapped, _, _ = cam.process_rgb24(red_frame, self.w, self.h)
        r_m, _g_m, b_m = _mean_rgb(swapped)
        self.assertGreater(b_m, r_m + 100.0)

        # Strength 0.0 restores original red dominance
        cam.set_lut(strength=0.0)
        bypassed, _, _ = cam.process_rgb24(red_frame, self.w, self.h)
        r0, _g0, b0 = _mean_rgb(bypassed)
        self.assertGreater(r0, b0 + 100.0)

        # Invalid .cube raises ValueError
        with self.assertRaises(ValueError):
            parse_cube_lut("TITLE Bad\n# missing size\n0 0 0\n")

    def test_optics_mf_blur_and_zoom_crop(self) -> None:
        cam = VirtualCameraStack()
        cam.update({"lens_preset": "sel35f18", "aperture_x10": 18, "focus_mode": "mf", "focus_dist_m": 2.0})
        sharp_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        cam.update({"focus_dist_m": 0.30})
        blur_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)

        # Measure horizontal edge energy: defocused frame must have lower gradient energy
        def _edge_energy(buf: bytes) -> float:
            acc = 0
            row_stride = self.w * 3
            for y in range(0, self.h, 2):
                off = y * row_stride
                for x in range(0, row_stride - 3, 3):
                    acc += abs(buf[off + x + 3] - buf[off + x])
            return float(acc)

        self.assertLess(_edge_energy(blur_rgb), _edge_energy(sharp_rgb) * 0.75)

        # Zoom crop changes frame pixels
        cam.update({"lens_preset": "sel1650", "focus_mode": "af-s", "focal_mm": 16.0})
        wide_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        cam.update({"focal_mm": 45.0})
        tele_rgb, _, _ = cam.process_rgb24(self.rgb, self.w, self.h)
        self.assertNotEqual(wide_rgb, tele_rgb)


class FlashAndStillCaptureTests(unittest.TestCase):
    def test_flash_lighting_recycle_and_exif_still_capture(self) -> None:
        tmp = Path(tempfile.mkdtemp(prefix="sim_capture_test_"))
        try:
            cam = VirtualCameraStack(model_code="ILCE-ZV-E10")
            w, h = 160, 120
            dim_scene = bytes([45, 42, 40] * (w * h))

            # Capture without flash
            cam.update({"flash_mode": "off", "exp_mode": "M", "iso": 200, "shutter_den": 125, "aperture_x10": 40})
            res_off = cam.capture_still(dim_scene, w, h, nand_dir=tmp)
            self.assertTrue(res_off["ok"])
            self.assertFalse(res_off["flash_fired"])
            self.assertEqual(res_off["file"], "DSC00001.JPG")
            p1 = Path(res_off["host_path"])
            self.assertTrue(p1.is_file())
            im_off = Image.open(p1)
            luma_off = _luma_from_rgb(_mean_rgb(im_off.convert("RGB").tobytes()))

            # Capture with fill flash -> brighter image, valid EXIF, DSC00002.JPG, recycle starts
            cam.update({"flash_mode": "fill", "flash_power": "1/1", "flash_comp": 1.0, "wb_mode": "daylight"})
            res_on = cam.capture_still(dim_scene, w, h, nand_dir=tmp)
            self.assertTrue(res_on["ok"])
            self.assertTrue(res_on["flash_fired"])
            self.assertEqual(res_on["file"], "DSC00002.JPG")
            self.assertFalse(cam.is_flash_ready())  # Recycle timer (~0.8s) active
            self.assertGreater(cam.get_state()["flash_fired_count"], 0)

            p2 = Path(res_on["host_path"])
            im_on = Image.open(p2)
            luma_on = _luma_from_rgb(_mean_rgb(im_on.convert("RGB").tobytes()))
            self.assertGreater(luma_on, luma_off + 30.0)

            # Verify genuine EXIF APP1 tags decoded by Pillow
            exif = im_on.getexif()
            self.assertEqual(exif.get(0x010F), "SONY")
            self.assertEqual(exif.get(0x0110), "ILCE-ZV-E10")
            sub = exif.get_ifd(0x8769)
            self.assertAlmostEqual(float(sub[0x829A]), 1.0 / 125.0, places=5)
            self.assertAlmostEqual(float(sub[0x829D]), 4.0, places=2)
            self.assertEqual(int(sub[0x8827]), 200)
            self.assertAlmostEqual(float(sub[0x920A]), 16.0, places=1)
            self.assertEqual(int(sub[0xA403]), 1)  # Manual/preset WB
            self.assertEqual(int(sub[0x9209]) & 1, 1)  # Flash fired bit set
            self.assertIn(":", str(sub[0x9003]))

            # Charge action makes flash immediately ready again
            ch = cam.trigger_flash("charge")
            self.assertTrue(ch["flash_ready"])
            self.assertTrue(cam.is_flash_ready())
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_liveview_cache_speed_and_raw_black_bypass(self) -> None:
        cam = VirtualCameraStack()
        cam.update({"creative_style": "vivid", "ev_comp": 1.0})
        bg = lvc.get_backdrop_rgb24("scenic", width=640, height=480)
        t0 = time.monotonic()
        out1 = cam.process_liveview(bg, width=640, height=480, source_key="scene:scenic")
        t1 = time.monotonic()
        out2 = cam.process_liveview(bg, width=640, height=480, source_key="scene:scenic")
        t2 = time.monotonic()
        self.assertEqual(out1, out2)
        self.assertLess(t2 - t1, 0.005)  # Cache hit is essentially instant
        self.assertLess(t1 - t0, 0.25)  # Even uncached 640x480 stays fast

        # raw_black bypasses ISP completely
        raw_blk = lvc.get_processed_backdrop_rgb24("raw_black", width=64, height=48, camera_stack=cam)
        self.assertEqual(raw_blk, b"\x00" * (64 * 48 * 3))


class CameraHttpAndSerialTests(unittest.TestCase):
    def _req(self, port: int, method: str, path: str, body: dict | None = None) -> tuple[int, dict | bytes]:
        data = json.dumps(body).encode("utf-8") if body is not None else None
        headers = {"Content-Type": "application/json"} if data is not None else {}
        req = Request(f"http://127.0.0.1:{port}{path}", data=data, headers=headers, method=method)
        try:
            with _NO_PROXY_OPENER.open(req, timeout=5) as resp:
                raw = resp.read()
                ctype = resp.headers.get("Content-Type", "")
                if "application/json" in ctype:
                    return resp.status, json.loads(raw.decode("utf-8"))
                return resp.status, raw
        except HTTPError as exc:
            raw = exc.read()
            try:
                return exc.code, json.loads(raw.decode("utf-8"))
            except Exception:
                return exc.code, raw

    def test_http_camera_routes_and_serial_sync(self) -> None:
        tmp = Path(tempfile.mkdtemp(prefix="sim_cam_http_test_"))
        facade = SimFacade(
            profiles=[ProfileConfig(id="stock", label="Stock")],
            initial_opts=BootOptions(),
            scene="scenic",
        )
        facade._storage.nand_dir = tmp / "nand"
        sent_cmds: list[str] = []
        facade._serial.is_connected = lambda: True  # type: ignore[method-assign]
        facade._serial.send_cmd = lambda cmd, **kw: sent_cmds.append(cmd) or None  # type: ignore[method-assign]

        srv = FastHTTPServer(("127.0.0.1", 0), make_handler(facade))
        port = srv.server_address[1]
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        try:
            # GET /favicon.ico returns 204 No Content (prevents browser 404 console noise)
            code, fav_body = self._req(port, "GET", "/favicon.ico")
            self.assertEqual(code, 204)
            self.assertEqual(fav_body, b"")

            # GET /api/state includes camera_summary
            code, st = self._req(port, "GET", "/api/state")
            self.assertEqual(code, 200)
            assert isinstance(st, dict)
            self.assertIn("camera_summary", st)
            self.assertEqual(st["camera_summary"]["exp_mode"], "P")

            # GET /api/camera returns camera + presets
            code, cam_res = self._req(port, "GET", "/api/camera")
            self.assertEqual(code, 200)
            assert isinstance(cam_res, dict)
            self.assertTrue(cam_res["ok"])
            self.assertIn("camera", cam_res)
            self.assertIn("presets", cam_res)
            self.assertIn("sel1650", cam_res["presets"]["lenses"])

            # Baseline liveview frame
            code, jpg_base = self._req(port, "GET", "/api/frame.jpg")
            self.assertEqual(code, 200)
            assert isinstance(jpg_base, bytes)
            self.assertGreater(len(jpg_base), 10000)

            # POST /api/camera updates settings, emits CAM_SET, and changes rendered liveview pixels
            code, upd = self._req(port, "POST", "/api/camera", {"creative_style": "bw", "ev_comp": 2.0})
            self.assertEqual(code, 200)
            assert isinstance(upd, dict)
            self.assertEqual(upd["camera"]["creative_style"], "bw")
            self.assertEqual(upd["camera"]["ev_comp"], 2.0)
            self.assertTrue(any(c.startswith("CAM_SET ") and "ev_x10=20" in c for c in sent_cmds))

            code, jpg_bw = self._req(port, "GET", "/api/frame.jpg")
            self.assertEqual(code, 200)
            assert isinstance(jpg_bw, bytes)
            self.assertNotEqual(jpg_bw, jpg_base)
            im_bw = Image.open(io.BytesIO(jpg_bw)).convert("RGB")
            raw_bw = im_bw.tobytes()
            max_chroma = max(
                max(abs(raw_bw[i] - raw_bw[i + 1]), abs(raw_bw[i + 1] - raw_bw[i + 2]))
                for i in range(0, len(raw_bw), 3 * 257)
            )
            self.assertLessEqual(max_chroma, 4)

            # POST /api/camera/lut loads inline .cube, adjusts strength, then clears
            code, lut_res = self._req(port, "POST", "/api/camera/lut", {"cube_text": _make_cube_text(9), "strength": 0.8})
            self.assertEqual(code, 200)
            assert isinstance(lut_res, dict)
            self.assertTrue(lut_res["camera"]["lut_active"])
            self.assertEqual(lut_res["camera"]["lut_size"], 9)
            self.assertAlmostEqual(lut_res["camera"]["lut_strength"], 0.8, places=2)

            code, lut_clr = self._req(port, "POST", "/api/camera/lut", {"clear": True})
            self.assertEqual(code, 200)
            assert isinstance(lut_clr, dict)
            self.assertFalse(lut_clr["camera"]["lut_active"])

            # POST /api/camera/flash fires test flash pulse & sends CAM_FLASH test
            code, fl_res = self._req(port, "POST", "/api/camera/flash", {"action": "test"})
            self.assertEqual(code, 200)
            assert isinstance(fl_res, dict)
            self.assertTrue(fl_res["flash_fired"])
            self.assertIn("CAM_FLASH test", sent_cmds)

            # Charge flash then capture still via POST /api/camera/capture with strict DeviceRpc.put_file signature
            pushed_files: list[tuple[str, bytes, str]] = []

            def _strict_put_file(remote: str, data: bytes, mode: str = "0644") -> dict:
                pushed_files.append((remote, data, mode))
                return {"ok": True, "remote": remote, "bytes": len(data)}

            facade.ready = True
            facade._rpc.put_file = _strict_put_file  # type: ignore[method-assign]

            self._req(port, "POST", "/api/camera/flash", {"action": "charge"})
            self._req(port, "POST", "/api/camera", {"creative_style": "std", "ev_comp": 0.0, "flash_mode": "fill"})
            seq_before_cap = facade._pipeline.frame_seq
            code, cap_res = self._req(port, "POST", "/api/camera/capture", {})
            self.assertEqual(code, 200)
            assert isinstance(cap_res, dict)
            self.assertTrue(cap_res["ok"])
            self.assertTrue(cap_res["flash_fired"])
            self.assertTrue(cap_res["guest_synced"])
            self.assertEqual(cap_res["file"], "DSC00001.JPG")
            self.assertTrue(Path(cap_res["host_path"]).is_file())
            self.assertEqual(cap_res["exif"]["Make"], "SONY")
            self.assertEqual(len(pushed_files), 1)
            self.assertEqual(pushed_files[0][0], "/mnt/sd/DCIM/100MSDCF/DSC00001.JPG")
            self.assertEqual(pushed_files[0][2], "0644")
            self.assertGreater(len(pushed_files[0][1]), 5000)

            # Verify transient blackout/flash pulse schedules double recovery notify (~310ms)
            deadline_seq = time.monotonic() + 1.0
            while time.monotonic() < deadline_seq and facade._pipeline.frame_seq < seq_before_cap + 3:
                time.sleep(0.02)
            self.assertGreaterEqual(facade._pipeline.frame_seq, seq_before_cap + 3)

            # Verify _on_serial_connect does NOT prematurely emit CAM_SET before harness ready,
            # while SIM_HARNESS_READY (Gen1) and SIM_HARNESS_READY gen2/gen3 do push CAM_SET.
            sent_cmds.clear()
            facade._on_serial_connect(Path("/tmp/fake.sock"))
            self.assertEqual(sent_cmds, [])
            facade._serial.dispatch_line("SIM_HARNESS_READY", 1)
            self.assertTrue(any(c.startswith("CAM_SET ") and "exp_mode=" in c and "focal_x10=" in c for c in sent_cmds))
            sent_cmds.clear()
            facade._serial.dispatch_line("SIM_HARNESS_READY gen2", 1)
            self.assertTrue(any(c.startswith("CAM_SET ") and "exp_mode=" in c for c in sent_cmds))

            # Serial guest -> host SIM_CAM_STATE & SIM_CAM_EVENT handlers
            facade._serial.dispatch_line(
                "SIM_CAM_STATE exp_mode=4 iso=800 shutter_num=1 shutter_den=250 aperture_x10=56 "
                "ev_x10=-10 wb_mode=4 wb_kelvin=3200 wb_ab=2 wb_gm=-1 style=11 pp=12 "
                "flash_mode=2 flash_comp_x10=5 flash_ready=1 focal_x10=350 focus_mode=2 focus_dist_cm=150",
                1,
            )
            cam_after = facade.get_camera()["camera"]
            self.assertEqual(cam_after["exp_mode"], "M")
            self.assertEqual(cam_after["iso"], 800)
            self.assertEqual(cam_after["shutter_den"], 250)
            self.assertEqual(cam_after["wb_mode"], "tungsten")
            self.assertEqual(cam_after["creative_style"], "bw")
            self.assertEqual(cam_after["picture_profile"], "slog3")
            self.assertEqual(cam_after["focal_mm"], 35.0)
            self.assertEqual(cam_after["focus_mode"], "mf")
            self.assertAlmostEqual(cam_after["focus_dist_m"], 1.5, places=2)

            facade._serial.dispatch_line("SIM_CAM_EVENT af_lock locked=1 focus_dist_cm=220", 1)
            self.assertTrue(facade.get_camera()["camera"]["af_locked"])
            self.assertAlmostEqual(facade.get_camera()["camera"]["focus_dist_m"], 2.2, places=2)

            facade._serial.dispatch_line("SIM_CAM_EVENT af_lock locked=0 focus_dist_cm=220", 1)
            self.assertFalse(facade.get_camera()["camera"]["af_locked"])

            facade._serial.dispatch_line("SIM_CAM_EVENT zoom focal_x10=420", 1)
            self.assertAlmostEqual(facade.get_camera()["camera"]["focal_mm"], 42.0, places=1)

            # SIM_CAM_EVENT capture runs asynchronously and writes DSC00002.JPG
            facade._serial.dispatch_line(
                "SIM_CAM_EVENT capture flash_fired=0 focal_x10=420 aperture_x10=56 shutter_num=1 shutter_den=250 iso=800",
                1,
            )
            deadline = time.monotonic() + 2.0
            dsc2 = tmp / "nand" / "sd" / "DCIM" / "100MSDCF" / "DSC00002.JPG"
            while time.monotonic() < deadline and not dsc2.is_file():
                time.sleep(0.02)
            self.assertTrue(dsc2.is_file())
        finally:
            srv.shutdown()
            srv.server_close()
            facade._stop_all = True
            shutil.rmtree(tmp, ignore_errors=True)

    def test_gen1_optional_avcam_loader_arg(self) -> None:
        from simcore.gen_adapters import Gen1AstraAdapter
        from simcore.target_base import TargetManifest

        tmp = Path(tempfile.mkdtemp(prefix="sim_avcam_loader_test_"))
        try:
            manifest = TargetManifest.from_dict(
                {
                    "id": "zve10",
                    "name": "Sony ZV-E10",
                    "model_code": "ILCE-ZV-E10",
                    "generation": "gen1_astra",
                    "soc": "CXD90045",
                    "arch": "armv7",
                    "firmware": "2.03",
                    "boot": {"avcam_addr": "0x035C6000"},
                }
            )
            adapter = Gen1AstraAdapter(manifest, root=tmp)
            up_dir = tmp / "upstream"
            up_dir.mkdir(parents=True)

            # Absent av-cam.bin -> no loader device arg
            cmd_absent = adapter.build_qemu_command(
                {"qemu_bin": "qemu-system-arm", "kernel_img": "/k/Image", "upstream_dir": str(up_dir)},
                adapter.qmp_sock,
                adapter.ser_sock,
                adapter.shm_ram,
            )
            self.assertNotIn("-device", cmd_absent)

            # Present av-cam.bin -> passes generic QEMU loader at PA 0x035C6000
            avcam = up_dir / "work" / "boot" / "av-cam.bin"
            avcam.parent.mkdir(parents=True)
            avcam.write_bytes(b"\x00" * 4096)
            cmd_present = adapter.build_qemu_command(
                {"qemu_bin": "qemu-system-arm", "kernel_img": "/k/Image", "upstream_dir": str(up_dir)},
                adapter.qmp_sock,
                adapter.ser_sock,
                adapter.shm_ram,
            )
            self.assertIn("-device", cmd_present)
            idx = cmd_present.index("-device")
            self.assertEqual(cmd_present[idx + 1], f"loader,file={avcam},addr=0x35c6000,force-raw=on")
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
