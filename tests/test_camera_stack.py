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
from simcore.camera_isp import build_exif_bytes, list_dcf_photos, next_dsc_filename, next_dsc_location
from simcore.camera_stack import VirtualCameraStack, parse_cube_lut
from simcore.capture import FramePipeline
from simcore.config import BootOptions, ProfileConfig
from simcore.facade import SimFacade
from simcore.http_api import FastHTTPServer, make_handler
from simcore.storage import StorageManager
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

    def test_dcf_rollover_exif23_lens_bounds_zoom_luma_and_sync_sd_stats(self) -> None:
        with tempfile.TemporaryDirectory(prefix="sim_dcf_test_") as td:
            nand = Path(td) / "nand"
            d100 = nand / "sd" / "DCIM" / "100MSDCF"
            d100.mkdir(parents=True)
            (d100 / "DSC09999.JPG").write_bytes(b"\xff\xd8\xff\xd9")

            # Rollover from 100MSDCF/DSC09999.JPG -> 101MSDCF/DSC00001.JPG
            self.assertEqual(next_dsc_location(nand / "sd" / "DCIM"), ("101MSDCF", "DSC00001.JPG"))
            self.assertEqual(next_dsc_filename(d100), "101MSDCF/DSC00001.JPG")

            # Limit reached at 999MSDCF/DSC09999.JPG raises RuntimeError
            d999 = nand / "sd" / "DCIM" / "999MSDCF"
            d999.mkdir(parents=True)
            (d999 / "DSC09999.JPG").write_bytes(b"\xff\xd8\xff\xd9")
            with self.assertRaises(RuntimeError):
                next_dsc_location(nand / "sd" / "DCIM")
            shutil.rmtree(d999)

            # build_cam_set_cmd includes lens bounds on full sync and lens_preset update
            cam = VirtualCameraStack(model_code="ILCE-ZV-E10")
            full_cmd = cam.build_cam_set_cmd()
            for tok in ("min_focal=160", "max_focal=500", "open_ap=350", "min_ap=2200"):
                self.assertIn(tok, full_cmd)
            _, chg = cam.update({"lens_preset": "sel35f18"})
            preset_cmd = cam.build_cam_set_cmd(chg)
            for tok in ("min_focal=350", "max_focal=350", "open_ap=180", "min_ap=2200"):
                self.assertIn(tok, preset_cmd)

            # Zoomed luma measurement: bright border, dark center -> wide does not flash, zoomed auto-flashes
            w, h = 64, 48
            frame = bytearray([220, 220, 220] * (w * h))
            for y in range(16, 32):
                for x in range(20, 44):
                    off = (y * w + x) * 3
                    frame[off : off + 3] = b"\x0a\x0a\x0a"
            cam.update({"lens_preset": "sel1650", "focal_mm": 16.0, "flash_mode": "auto", "iso": 100})
            self.assertFalse(cam.capture_still(bytes(frame), w, h, nand_dir=nand)["flash_fired"])
            cam.trigger_flash("charge")
            cam.update({"focal_mm": 50.0, "contrast": 2, "saturation": -1, "sharpness": 3})
            res_zoom = cam.capture_still(bytes(frame), w, h, nand_dir=nand)
            self.assertTrue(res_zoom["flash_fired"])
            self.assertEqual(res_zoom["folder"], "101MSDCF")
            self.assertEqual(res_zoom["file"], "DSC00002.JPG")
            self.assertEqual(res_zoom["guest_path"], "/mnt/sd/DCIM/101MSDCF/DSC00002.JPG")

            # Verify EXIF 2.3 tags persisted into output JPEG
            with Image.open(res_zoom["host_path"]) as im:
                exif = im.getexif()
                self.assertEqual(exif.get(0x0112), 1)
                sub = exif.get_ifd(0x8769)
                self.assertEqual(sub[0x9000], b"0232")
                self.assertEqual(int(sub[0xA001]), 1)
                self.assertEqual(int(sub[0xA002]), w)
                self.assertEqual(int(sub[0xA003]), 42)  # ZV-E10 default 3:2 crop of 64x48
                self.assertEqual(res_zoom["height"], 42)
                self.assertEqual(int(sub[0xA405]), 75)  # 50mm * 1.5 APS-C crop
                self.assertEqual(int(sub[0xA408]), 2)  # Hard contrast
                self.assertEqual(int(sub[0xA409]), 1)  # Low saturation
                self.assertEqual(int(sub[0xA40A]), 2)  # Hard sharpness
                self.assertEqual(int(sub[0x8830]), 2)
                self.assertIn(0x9205, sub)
                self.assertIn(0x9208, sub)
                self.assertIn(0xA432, sub)
                self.assertEqual(len(sub[0xA432]), 4)

            # High ISO clamps 0x8827 to uint16 max while keeping 0x8832 full value
            _, hi_meta = build_exif_bytes(
                model_code="ILCE-ZV-E10",
                iso=102400,
                shutter_num=1,
                shutter_den=125,
                aperture_x10=40,
                focal_mm=35.0,
                ev_comp=0.0,
                exp_mode="M",
                metering="multi",
                wb_mode="auto",
                flash_mode="off",
                flash_fired=False,
                lens_name="Test Lens",
                dt_str="2026:01:01 12:00:00",
                width=w,
                height=h,
                lens_spec=(35.0, 35.0, 1.8, 1.8),
            )
            self.assertEqual(hi_meta["ISOSpeedRatings"], 65535)
            self.assertEqual(hi_meta["RecommendedExposureIndex"], 102400)

            # sync_sd_stats recovers count & last file from disk
            cam2 = VirtualCameraStack()
            stats = cam2.sync_sd_stats(nand)
            self.assertEqual(stats["shot_count"], 3)
            self.assertEqual(stats["last_shot_file"], "DSC00002.JPG")
            self.assertEqual(len(list_dcf_photos(nand / "sd" / "DCIM")), 3)

    def test_playback_letterbox_bypass_isp_pipeline_priority_and_screenshot(self) -> None:
        cam = VirtualCameraStack()
        cam.update({"creative_style": "bw", "ev_comp": 3.0})

        # Letterbox portrait EXIF-rotated JPEG (60x30 with orientation 6 -> 30x60 portrait on 80x60 black canvas)
        with tempfile.TemporaryDirectory(prefix="sim_pb_lb_") as td:
            p = Path(td) / "rot.jpg"
            im = Image.new("RGB", (60, 30), (200, 40, 20))
            ex = Image.Exif()
            ex[0x0112] = 6  # Rotate 90 CW
            im.save(p, format="JPEG", quality=95, exif=ex.tobytes())
            lb = lvc.decode_photo_letterbox_rgb24(p, width=80, height=60)
            lb_im = Image.frombytes("RGB", (80, 60), lb)
            self.assertEqual(lb_im.getpixel((0, 30)), (0, 0, 0))  # Left pillarbox bar is pure black
            cr, cg, _cb = lb_im.getpixel((40, 30))
            self.assertGreater(cr, cg + 100)  # Center remains red

        # bypass_isp=True and source_key="playback:*" skip camera ISP completely
        color_bg = bytes([20, 180, 60] * (64 * 48))
        out_bypass = lvc.get_processed_backdrop_rgb24(
            "scenic", width=64, height=48, bg_rgb24=color_bg, camera_stack=cam, bypass_isp=True
        )
        out_pb_key = lvc.get_processed_backdrop_rgb24(
            "scenic", width=64, height=48, bg_rgb24=color_bg, camera_stack=cam, source_key="playback:DCIM/100MSDCF/DSC00001.JPG"
        )
        self.assertEqual(out_bypass, color_bg)
        self.assertEqual(out_pb_key, color_bg)

        # FramePipeline priority: Gen2 frame.bg_rgb24 > host _playback_bg > custom CMOS > scene
        class _StaticSrc:
            name = "mem"
            requires_hint = False

            def __init__(self, frame: CapturedFrame) -> None:
                self.frame = frame

            def read_frame(self, phys: int, pages: list[tuple[int, int, int]]) -> CapturedFrame:
                del phys, pages
                return self.frame

            def reset(self) -> None:
                pass

        osd_trans = b"\x00\x00" * (64 * 48)
        f_gen2 = CapturedFrame(
            data=osd_trans,
            width=64,
            height=48,
            pixel_format="rgba4444",
            source="fast_shm",
            bg_rgb24=color_bg,
            seq=11,
            metadata={"playback_seq": 7},
        )
        pipe = FramePipeline(sources=[_StaticSrc(f_gen2)], width=64, height=48, camera_stack=cam)
        self.assertTrue(pipe.capture_once("scenic"))
        _bg, skey, is_pb = pipe.get_effective_backdrop("scenic")
        self.assertTrue(is_pb)
        self.assertEqual(skey, "playback:shm:7")  # Stable across OSD seq changes

        # Screenshot preserves playback backdrop without applying B&W ISP
        with tempfile.TemporaryDirectory(prefix="sim_shot_pb_") as td:
            sm = StorageManager(nand_dir=Path(td) / "nand")
            res = sm.save_screenshot(osd_trans, "scenic", out_dir=Path(td), frame=f_gen2, camera_stack=cam)
            shot_im = Image.open(res["composed"]).convert("RGB")
            r, g, b = shot_im.getpixel((32, 24))
            self.assertGreater(g, r + 100)
            self.assertGreater(g, b + 80)

        # Host playback bg overrides custom CMOS and emits on switch even if OSD hash matches
        f_plain = CapturedFrame(data=osd_trans, width=64, height=48, pixel_format="rgba4444", source="mem", seq=1)
        pipe2 = FramePipeline(sources=[_StaticSrc(f_plain)], width=64, height=48, camera_stack=cam)
        pipe2.set_custom_cmos(bytes([10, 10, 220] * (64 * 48)), scene="scenic")
        pipe2.set_playback_bg(color_bg, "DCIM/100MSDCF/DSC00001.JPG", scene="scenic")
        self.assertTrue(pipe2.capture_once("scenic"))
        _bg2, skey2, is_pb2 = pipe2.get_effective_backdrop("scenic")
        self.assertTrue(is_pb2)
        self.assertEqual(skey2, "playback:DCIM/100MSDCF/DSC00001.JPG")
        red_bg = bytes([210, 20, 20] * (64 * 48))
        pipe2.set_playback_bg(red_bg, "DCIM/100MSDCF/DSC00002.JPG", scene="scenic")
        self.assertTrue(pipe2.capture_once("scenic"))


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
        t = threading.Thread(target=srv.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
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
            self.assertIn("SD_RESCAN", sent_cmds)
            self.assertIn("CAM_SHOT_SYNC flash_fired=1", sent_cmds)

            # Verify transient blackout/flash pulse schedules double recovery notify (~310ms)
            deadline_seq = time.monotonic() + 1.0
            while time.monotonic() < deadline_seq and facade._pipeline.frame_seq < seq_before_cap + 3:
                time.sleep(0.02)
            self.assertGreaterEqual(facade._pipeline.frame_seq, seq_before_cap + 3)

            # Verify _on_serial_connect does NOT prematurely emit CAM_SET before harness ready,
            # while SIM_HARNESS_READY (Gen1) emits exactly one CAM_SET + SET_TEMP (no premature SHOOTMODE).
            sent_cmds.clear()
            facade._on_serial_connect(Path("/tmp/fake.sock"))
            self.assertEqual(sent_cmds, [])
            facade._serial.dispatch_line("SIM_HARNESS_READY", 1)
            cam_sets = [c for c in sent_cmds if c.startswith("CAM_SET ")]
            self.assertEqual(len(cam_sets), 1)
            self.assertIn("min_focal=", cam_sets[0])
            self.assertIn("open_ap=", cam_sets[0])
            self.assertTrue(any(c.startswith("SET_TEMP ") for c in sent_cmds))
            self.assertFalse(any(c.startswith("SHOOTMODE ") for c in sent_cmds))

            # SIM_SHOOT_OPENED skips default "still" SHOOTMODE and replays non-still shoot mode
            sent_cmds.clear()
            facade._serial.dispatch_line("SIM_SHOOT_OPENED", 1)
            self.assertFalse(any(c.startswith("SHOOTMODE ") for c in sent_cmds))
            facade._input.still_movie_sq = "movie"
            facade._serial.dispatch_line("SIM_SHOOT_OPENED", 1)
            self.assertIn("SHOOTMODE movie", sent_cmds)
            facade._input.still_movie_sq = "still"

            sent_cmds.clear()
            facade._serial.dispatch_line("SIM_HARNESS_READY gen2", 1)
            self.assertTrue(any(c.startswith("CAM_SET ") and "exp_mode=" in c for c in sent_cmds))

            # Serial guest -> host SIM_CAM_STATE updates camera + input.exp_mode + mode_dial with NO CAM_SET echo
            sent_cmds.clear()
            facade._serial.dispatch_line(
                "SIM_CAM_STATE exp_mode=4 iso=800 shutter_num=1 shutter_den=250 aperture_x10=56 "
                "ev_x10=-10 wb_mode=4 wb_kelvin=3200 wb_ab=2 wb_gm=-1 style=11 pp=12 "
                "flash_mode=2 flash_comp_x10=5 flash_ready=1 focal_x10=350 focus_mode=3 focus_dist_cm=150",
                1,
            )
            self.assertEqual(sent_cmds, [])
            cam_after = facade.get_camera()["camera"]
            self.assertEqual(cam_after["exp_mode"], "M")
            self.assertEqual(facade._input.exp_mode, 4)
            self.assertEqual(facade._input.mode_dial, "M")
            self.assertTrue(cam_after["flash_ready"])
            self.assertEqual(cam_after["iso"], 800)
            self.assertEqual(cam_after["shutter_den"], 250)
            self.assertEqual(cam_after["wb_mode"], "tungsten")
            self.assertEqual(cam_after["creative_style"], "bw")
            self.assertEqual(cam_after["picture_profile"], "slog3")
            self.assertEqual(cam_after["focal_mm"], 35.0)
            self.assertEqual(cam_after["focus_mode"], "mf")
            self.assertAlmostEqual(cam_after["focus_dist_m"], 1.5, places=2)

            # Unified exp_mode + mode_dial across POST /api/sim and POST /api/camera
            sent_cmds.clear()
            code, sim_upd = self._req(port, "POST", "/api/sim", {"exp_mode": 2})
            self.assertEqual(code, 200)
            assert isinstance(sim_upd, dict)
            self.assertEqual(sim_upd["exp_mode"], 2)
            self.assertEqual(sim_upd["mode_dial"], "A")
            self.assertEqual(facade._camera.exp_mode, "A")
            self.assertTrue(any(c == "CAM_SET exp_mode=2" for c in sent_cmds))
            self.assertTrue(any(c == "SET_EXP_MODE 2" for c in sent_cmds))

            sent_cmds.clear()
            code, cam_upd = self._req(port, "POST", "/api/camera", {"exp_mode": "S"})
            self.assertEqual(code, 200)
            assert isinstance(cam_upd, dict)
            self.assertEqual(facade._input.exp_mode, 3)
            self.assertEqual(facade._input.mode_dial, "S")
            self.assertTrue(any(c == "CAM_SET exp_mode=3" for c in sent_cmds))
            self.assertTrue(any(c == "SET_EXP_MODE 3" for c in sent_cmds))

            # SIM_LOG_STATUS captures initdone; SIM_REC_SET updates rec
            facade._serial.dispatch_line("SIM_LOG_STATUS init=1 initdone=1 pb=0", 1)
            self.assertEqual(facade.get_state()["log_status"]["initdone"], 1)
            facade._serial.dispatch_line("SIM_REC_SET 1", 1)
            self.assertEqual(facade.get_state()["rec"], 1)
            facade._serial.dispatch_line("SIM_REC_SET 0", 1)
            self.assertEqual(facade.get_state()["rec"], 0)

            facade._serial.dispatch_line("SIM_CAM_EVENT af_lock locked=1 focus_dist_cm=220", 1)
            self.assertTrue(facade.get_camera()["camera"]["af_locked"])
            self.assertAlmostEqual(facade.get_camera()["camera"]["focus_dist_m"], 2.2, places=2)

            facade._serial.dispatch_line("SIM_CAM_EVENT af_lock locked=0 focus_dist_cm=220", 1)
            self.assertFalse(facade.get_camera()["camera"]["af_locked"])

            facade._serial.dispatch_line("SIM_CAM_EVENT zoom focal_x10=420", 1)
            self.assertAlmostEqual(facade.get_camera()["camera"]["focal_mm"], 42.0, places=1)

            # SIM_CAM_EVENT capture flash_fired=-1 defers auto-flash to host AE/luma & sends CAM_FLASH fire
            sent_cmds.clear()
            facade._camera.update({"flash_mode": "auto", "iso": 100})
            facade._camera.trigger_flash("charge")
            facade.scene = "raw_black"
            facade._serial.dispatch_line(
                "SIM_CAM_EVENT capture flash_fired=-1 focal_x10=420 aperture_x10=56 shutter_num=1 shutter_den=250 iso=0",
                1,
            )
            deadline = time.monotonic() + 2.0
            dsc2 = tmp / "nand" / "sd" / "DCIM" / "100MSDCF" / "DSC00002.JPG"
            while time.monotonic() < deadline and not dsc2.is_file():
                time.sleep(0.02)
            self.assertTrue(dsc2.is_file())
            self.assertIn("SD_RESCAN", sent_cmds)
            self.assertIn("CAM_FLASH fire", sent_cmds)
            self.assertFalse(any(c.startswith("CAM_SHOT_SYNC") for c in sent_cmds))

            # GET /api/sd/photos lists both DCF photos
            code, photos_res = self._req(port, "GET", "/api/sd/photos")
            self.assertEqual(code, 200)
            assert isinstance(photos_res, dict)
            self.assertEqual(photos_res["count"], 2)
            self.assertEqual([p["file"] for p in photos_res["photos"]], ["DSC00001.JPG", "DSC00002.JPG"])

            # SIM_PB_EVENT open/show/close + 8-entry LRU cache + SIM_LOG_STATUS pb=0 fallback
            facade._serial.dispatch_line("SIM_PB_EVENT open idx=1 total=2 path=DCIM/100MSDCF/DSC00002.JPG", 1)
            pb_st = facade.get_state()["playback"]
            self.assertEqual(pb_st, {"active": True, "index": 1, "total": 2, "path": "DCIM/100MSDCF/DSC00002.JPG"})
            self.assertTrue(facade._pipeline.has_playback_bg())
            self.assertEqual(len(facade._pb_lru), 1)

            # Create 9 extra small JPEGs to verify LRU caps at 8 entries
            extra_dir = tmp / "nand" / "sd" / "DCIM" / "100MSDCF"
            for i in range(3, 12):
                p_ex = extra_dir / f"DSC000{i:02d}.JPG"
                Image.new("RGB", (32, 24), (i * 20, 80, 120)).save(p_ex, format="JPEG")
                facade._serial.dispatch_line(f"SIM_PB_EVENT show idx={i - 1} total=11 path=DCIM/100MSDCF/{p_ex.name}", 1)
            self.assertLessEqual(len(facade._pb_lru), 8)

            # SIM_LOG_STATUS pb=0 is edge-triggered: in-flight pb=0 right after open must NOT wipe playback;
            # only a 1 -> 0 transition clears active playback bg as safety fallback.
            facade._serial.dispatch_line("SIM_LOG_STATUS pb=0", 1)
            self.assertTrue(facade.get_state()["playback"]["active"])
            self.assertTrue(facade._pipeline.has_playback_bg())
            facade._serial.dispatch_line("SIM_LOG_STATUS pb=1", 1)
            facade._serial.dispatch_line("SIM_LOG_STATUS pb=0", 1)
            self.assertFalse(facade.get_state()["playback"]["active"])
            self.assertFalse(facade._pipeline.has_playback_bg())

            # Explicit close clears playback too
            facade._serial.dispatch_line("SIM_PB_EVENT active=1 index=0 total=11 path=DCIM/100MSDCF/DSC00001.JPG", 1)
            self.assertTrue(facade._pipeline.has_playback_bg())
            facade._serial.dispatch_line("SIM_PB_EVENT close", 1)
            self.assertFalse(facade._pipeline.has_playback_bg())

            # SIM_SD_EVENT remove rejects traversal, removes valid file, invalidates LRU, resyncs shot_count from disk
            facade._serial.dispatch_line("SIM_SD_EVENT remove ../../etc/passwd", 1)
            facade._serial.dispatch_line("SIM_SD_EVENT remove DCIM/100MSDCF/DSC00011.JPG", 1)
            self.assertFalse((extra_dir / "DSC00011.JPG").exists())
            self.assertFalse(any(k[0].endswith("DSC00011.JPG") for k in facade._pb_lru))
            self.assertEqual(facade._camera.shot_count, 10)
            self.assertEqual(facade._camera.last_shot_file, "DSC00010.JPG")

            # SIM_CAM_EVENT cleaning start/done updates camera_summary and logs
            facade._serial.dispatch_line("SIM_CAM_EVENT cleaning start", 1)
            self.assertEqual(facade.get_state()["camera_summary"]["cleaning_state"], "running")
            facade._serial.dispatch_line("SIM_CAM_EVENT cleaning done", 1)
            self.assertEqual(facade.get_state()["camera_summary"]["cleaning_state"], "done")

            # SIM_SD_EVENT format wipes DCIM (including read-only 0444 protected files) & resyncs stats
            protected = extra_dir / "DSC00010.JPG"
            protected.chmod(0o444)
            facade._serial.dispatch_line("SIM_PB_EVENT open idx=0 total=10 path=DCIM/100MSDCF/DSC00001.JPG", 1)
            facade._serial.dispatch_line("SIM_SD_EVENT format", 1)
            self.assertTrue((tmp / "nand" / "sd" / "DCIM").is_dir())
            self.assertEqual(list((tmp / "nand" / "sd" / "DCIM").iterdir()), [])
            self.assertFalse(facade.get_state()["playback"]["active"])
            self.assertEqual(len(facade._pb_lru), 0)
            self.assertEqual(facade._camera.shot_count, 0)
            self.assertEqual(facade._camera.last_shot_file, "")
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

    def test_wire_parity_focus_wb_iso_aspect_and_additive_state(self) -> None:
        from simcore.camera_presets import FOCUS_MODE_TO_WIRE, FW_TO_WB_MODE, WB_MODE_TO_FW

        self.assertEqual(FOCUS_MODE_TO_WIRE["dmf"], 2)
        self.assertEqual(FOCUS_MODE_TO_WIRE["mf"], 3)

        cam = VirtualCameraStack(model_code="ILCE-ZV-E10")
        # ZV-E10 defaults to 3:2 aspect ratio
        self.assertEqual(cam.get_state()["aspect_ratio"], "3:2")

        # ISO clamp covers 40..102400
        cam.update({"iso": 20})
        self.assertEqual(cam.get_state()["iso"], 40)
        cam.update({"iso": 200000})
        self.assertEqual(cam.get_state()["iso"], 102400)
        cam.update({"exp_mode": "M", "iso": 50, "shutter_den": 125, "aperture_x10": 40})
        self.assertEqual(cam.solve_exposure(measured_luma=0.45)["effective_iso"], 50)

        # Full Sony FW WB codes map bidirectionally without collapsing sub-codes
        for fw_code, expected_mode in (
            (0x01, "auto"),
            (0x02, "daylight"),
            (0x03, "cloudy"),
            (0x04, "shade"),
            (0x05, "fluorescent"),
            (0x06, "fluorescent"),
            (0x07, "fluorescent"),
            (0x08, "fluorescent"),
            (0x09, "tungsten"),
            (0x0A, "flash"),
            (0x0B, "custom"),
            (0x0C, "custom"),
            (0x0D, "custom"),
            (0x0E, "ctemp"),
            (0x12, "underwater"),
        ):
            self.assertEqual(FW_TO_WB_MODE[fw_code], expected_mode)
            cam.apply_guest_cam_state({"wb_fw": str(fw_code)})
            self.assertEqual(cam.get_state()["wb_mode"], expected_mode)
            self.assertEqual(cam.get_state()["wb_fw"], fw_code)
            cmd = cam.build_cam_set_cmd({"wb_mode"})
            self.assertIn(f"wb_fw={fw_code}", cmd)
        self.assertEqual(WB_MODE_TO_FW["ctemp"], 0x0E)
        self.assertEqual(WB_MODE_TO_FW["underwater"], 0x12)

        # Additive SIM_CAM_STATE fields (including DMF, CS override, touch-AF, silent, DRO, HDR)
        cam.apply_guest_cam_state(
            {
                "focus_mode": "2",
                "metering": "4",
                "af_area": "8",
                "drive": "6",
                "dro": "10",
                "silent": "1",
                "ss_still": "2",
                "ss_movie": "2",
                "audio_lvl": "18",
                "aspect": "2",
                "style": "1",
                "cs": "6",
                "pp": "12",
                "touch_x": "64",
                "touch_y": "48",
                "cleaning": "2",
            }
        )
        st = cam.get_state()
        self.assertEqual(st["focus_mode"], "dmf")
        self.assertEqual(st["metering"], "spot")
        self.assertEqual(st["af_area"], 8)
        self.assertEqual(st["drive_mode"], 6)
        self.assertEqual(st["dro_level"], 10)
        self.assertTrue(st["silent_shoot"])
        self.assertEqual(st["steadyshot_still"], 2)
        self.assertEqual(st["steadyshot_movie"], 2)
        self.assertEqual(st["audio_rec_level"], 18)
        self.assertEqual(st["aspect_ratio"], "16:9")
        self.assertEqual(st["creative_style"], "bw")
        self.assertEqual(st["picture_profile"], "slog3")
        self.assertAlmostEqual(st["af_point"][0], 64 / 639.0, places=3)
        self.assertAlmostEqual(st["af_point"][1], 48 / 479.0, places=3)
        self.assertEqual(st["cleaning_state"], "running")

        # Unknown additive codes do not discard valid keys
        cam.apply_guest_cam_state({"wb_fw": "255", "cs": "99", "metering": "99", "aspect": "99", "audio_lvl": "12"})
        self.assertEqual(cam.get_state()["audio_rec_level"], 12)
        self.assertEqual(cam.get_state()["aspect_ratio"], "16:9")

        # Silent shoot string-boolean parsing ("false"/"off" -> False, "true"/"1" -> True)
        cam.update({"silent_shoot": "false"})
        self.assertFalse(cam.get_state()["silent_shoot"])
        cam.update({"silent_shoot": "off"})
        self.assertFalse(cam.get_state()["silent_shoot"])
        cam.update({"silent_shoot": "1"})
        self.assertTrue(cam.get_state()["silent_shoot"])

        # Silent shoot suppresses shutter blackout and flash interlock
        cam.update({"flash_mode": "fill", "silent_shoot": True})
        cam.trigger_flash("charge")
        self.assertFalse(cam.should_fire_flash(measured_luma=0.1))
        cam._blackout_start_ts = time.monotonic()
        self.assertEqual(cam.get_transient_effect()[1], 0.0)

        # DRO visibly lifts dark shadows compared to DRO off
        dark = bytes([30, 30, 30] * (64 * 48))
        cam.update({"creative_style": "std", "picture_profile": "off", "dro_level": 0, "exp_mode": "P", "ev_comp": 0.0, "wb_mode": "auto"})
        base_out, _, _ = cam.process_rgb24(dark, 64, 48)
        cam.update({"dro_level": 6})
        dro_out, _, _ = cam.process_rgb24(dark, 64, 48)
        self.assertGreater(_mean_rgb(dro_out)[0], _mean_rgb(base_out)[0] + 4.0)


if __name__ == "__main__":
    unittest.main()
