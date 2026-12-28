#!/usr/bin/env python3
"""Comprehensive host-only unit tests for multi-camera targets, adapters, capture sources, and HTTP routes."""
from __future__ import annotations

import base64
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import threading
import unittest
from urllib.error import HTTPError
from urllib.request import ProxyHandler, Request, build_opener

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore.capture import (  # noqa: E402
    FAST_SHM_CTRL_SIZE,
    FAST_SHM_MAGIC,
    FastShmFrameSource,
    HosdContainerSource,
    QmpScreendumpSource,
    _FAST_SHM_BASE_STRUCT,
)
from simcore.config import BootOptions, ProfileConfig  # noqa: E402
from simcore.facade import SimFacade  # noqa: E402
from simcore.gen_adapters import (  # noqa: E402
    Gen1AstraAdapter,
    Gen2BionzXrAdapter,
    Gen3BionzXr2Adapter,
)
from simcore.http_api import FastHTTPServer, make_handler  # noqa: E402
from simcore.resources import ResourceManager  # noqa: E402
from simcore.target_base import TargetManifest  # noqa: E402
from simcore.targets import TargetRegistry  # noqa: E402

ALL_8_TARGETS = ("zve10", "a7m3", "a7c", "a7m4", "fx30", "a7c2", "a7cr", "a7m5")
_NO_PROXY_OPENER = build_opener(ProxyHandler({}))


def _write_synthetic_pack(
    base_dir: Path,
    tid: str,
    generation: str,
    soc: str,
    arch: str,
    aliases: list[str],
    extra: dict | None = None,
) -> Path:
    pack = base_dir / tid
    pack.mkdir(parents=True, exist_ok=True)
    manifest = {
        "id": tid,
        "name": f"Synthetic {tid.upper()}",
        "model_code": f"SYN-{tid.upper()}",
        "generation": generation,
        "soc": soc,
        "arch": arch,
        "firmware": "1.00",
        "aliases": aliases,
        "display": {"width": 640, "height": 480, "pixel_format": "rgba4444"},
        "upstream": {"repo": f"{tid}-qemu"},
        "capabilities": {
            "touch": True,
            "mode_dial": generation == "gen2_bionz_xr",
            "mode_dial_positions": ["AUTO", "P", "S", "A", "M"] if generation == "gen2_bionz_xr" else [],
            "still_movie_sq": True,
            "sd_hotplug": generation == "gen2_bionz_xr",
            "custom_cmos": generation == "gen2_bionz_xr",
        },
        "qemu": {"machine": tid, "cpu": "cortex-a53" if arch == "aarch64" else "cortex-a9", "ram_mb": 2048},
        "input": {"keycodes": {"MENU": "0x150100F0", "ENTER": "0x15010040"}},
        "resources": [],
    }
    if extra:
        manifest.update(extra)
    (pack / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    (pack / "body.json").write_text(json.dumps({"silhouette": "a7-evf-body", "controls": []}), encoding="utf-8")
    return pack


class TargetRegistryAndSchemaTests(unittest.TestCase):
    def test_discovered_models_and_full_8_guard(self) -> None:
        reg = TargetRegistry(root=ROOT)
        ids = {m.id for m in reg.list_targets()}
        self.assertIn("zve10", ids)
        all_8_present = all((ROOT / "targets" / tid / "manifest.json").is_file() for tid in ALL_8_TARGETS)
        if all_8_present:
            for tid in ALL_8_TARGETS:
                self.assertIn(tid, ids)

    def test_synthetic_packs_aliases_schema_and_detach(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            extra_root = Path(td)
            _write_synthetic_pack(extra_root, "syn1", "gen1_astra", "CXD90045", "armv7", ["syn-one"])
            _write_synthetic_pack(extra_root, "syn2", "gen2_bionz_xr", "CXD90057", "aarch64", ["syn-two"])
            _write_synthetic_pack(extra_root, "syn3", "gen3_bionz_xr2", "CXD90201", "aarch64", ["syn-three"])

            reg = TargetRegistry(root=ROOT, extra_dirs=[extra_root])
            self.assertEqual(reg.resolve_id("zv-e10"), "zve10")
            self.assertEqual(reg.resolve_id("ILCE-ZV-E10"), "zve10")
            self.assertEqual(reg.resolve_id("syn-two"), "syn2")
            self.assertEqual(reg.resolve_id("SYN-THREE"), "syn3")

            for tid in ("zve10", "syn1", "syn2", "syn3"):
                m = reg.get(tid)
                self.assertTrue(m.name)
                self.assertIn(m.generation, ("gen1_astra", "gen2_bionz_xr", "gen3_bionz_xr2"))
                adapter = reg.create_adapter(tid)
                schema = adapter.get_body_schema()
                self.assertEqual(schema["id"], tid)
                self.assertIn("display", schema)
                self.assertIn("capabilities", schema)
                self.assertIsInstance(schema["body"], dict)

            with self.assertRaises(ValueError):
                TargetManifest.from_dict({})

            # Detach in memory removes target and its aliases cleanly
            self.assertTrue(reg.detach_in_memory("syn2"))
            self.assertFalse(reg.has("syn2"))
            self.assertFalse(reg.has("syn-two"))
            self.assertFalse(reg.detach_in_memory("syn2"))
            reg.discover()
            self.assertTrue(reg.has("syn-two"))

    def test_pairwise_isolated_paths_and_qemu_commands_all_3_gens(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "targets").mkdir()
            _write_synthetic_pack(
                root / "targets",
                "zve10",
                "gen1_astra",
                "CXD90045",
                "armv7",
                [],
                extra={"boot": {"work_dir": "work", "shm_prefix": "zve10_sim"}},
            )
            _write_synthetic_pack(root / "targets", "a7m4", "gen2_bionz_xr", "CXD90057", "aarch64", [])
            _write_synthetic_pack(
                root / "targets",
                "a7m5",
                "gen3_bionz_xr2",
                "CXD90201",
                "aarch64",
                [],
                extra={"qemu": {"machine": "virt", "cpu": "cortex-a55", "ram_mb": 4096, "load_entry_stub": True, "entry_stub_addr": 0x200100000}},
            )

            rm = ResourceManager(root=root)
            reg = TargetRegistry(root=root, resource_manager=rm)
            adapters = [reg.create_adapter(tid) for tid in ("zve10", "a7m4", "a7m5")]
            self.assertIsInstance(adapters[0], Gen1AstraAdapter)
            self.assertIsInstance(adapters[1], Gen2BionzXrAdapter)
            self.assertIsInstance(adapters[2], Gen3BionzXr2Adapter)

            # Pairwise isolated runtime paths
            for attr in ("qmp_sock", "ser_sock", "shm_ram", "nand_dir"):
                vals = [str(getattr(a, attr)) for a in adapters]
                self.assertEqual(len(vals), len(set(vals)), f"Path collision on {attr}: {vals}")
            self.assertEqual(adapters[0].nand_dir, root / "work" / "nand")
            self.assertEqual(adapters[1].nand_dir, root / "work" / "models" / "a7m4" / "nand")

            # QEMU commands across all 3 generations
            cmd1 = adapters[0].build_qemu_command(
                {"qemu_bin": "qemu-system-arm", "kernel_img": "/k/Image", "cpio": root / "sim.cpio"},
                adapters[0].qmp_sock,
                adapters[0].ser_sock,
                adapters[0].shm_ram,
            )
            self.assertIn("-kernel", cmd1)
            self.assertIn("-initrd", cmd1)
            self.assertNotIn("if=sd", " ".join(cmd1))

            cmd2 = adapters[1].build_qemu_command(
                {"qemu_bin": "qemu-system-aarch64", "kernel_img": "/k/Image2", "initrd": "/k/initrd", "dtb": "/k/a7m4.dtb", "sd_img": "/k/sd.img"},
                adapters[1].qmp_sock,
                adapters[1].ser_sock,
                adapters[1].shm_ram,
            )
            self.assertIn("-dtb", cmd2)
            self.assertIn("if=none,id=sd0,format=raw,file=/k/sd.img", cmd2)

            cmd3 = adapters[2].build_qemu_command(
                {"qemu_bin": "qemu-system-aarch64", "kernel_img": "/k/Image3", "dtb": "/k/a7m5.dtb", "entry_stub": "/k/stub.bin"},
                adapters[2].qmp_sock,
                adapters[2].ser_sock,
                adapters[2].shm_ram,
            )
            self.assertIn("-device", cmd3)
            self.assertIn("loader,file=/k/stub.bin,addr=0x200100000,cpu-num=0", cmd3)


class CaptureSourcesTests(unittest.TestCase):
    def test_fast_shm_frame_source_and_controls(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            shm_path = Path(td) / "fast.shm"
            w, h = 4, 2
            osd_bytes = b"\x0f\xf0" * (w * h)
            pb_bytes = b"\x11\x22\x33" * (w * h)
            slot0_off = FAST_SHM_CTRL_SIZE
            slot1_off = slot0_off + 256
            pb_off = slot1_off + 256
            cmos_off = pb_off + 256
            buf = bytearray(cmos_off + 256)
            _FAST_SHM_BASE_STRUCT.pack_into(
                buf,
                0,
                FAST_SHM_MAGIC,
                1,          # version
                w,
                h,
                1,          # rgba4444
                1,          # active_slot=1
                7,          # osd_seq
                256,        # slot_size
                slot0_off,
                slot1_off,
                1,          # pb_active
                w,
                h,
                pb_off,
                3,          # pb_seq
                0,          # 0x03C cmos_active
                0,          # 0x040 cmos_w
                0,          # 0x044 cmos_h
                cmos_off,   # 0x048 cmos_off
                0,          # 0x04C cmos_seq
                0, 0, 0, 0, 0,  # remaining ctrl fields
            )
            buf[slot1_off : slot1_off + len(osd_bytes)] = osd_bytes
            buf[pb_off : pb_off + len(pb_bytes)] = pb_bytes
            shm_path.write_bytes(bytes(buf))

            src = FastShmFrameSource(shm_path)
            self.assertTrue(src.is_ready())
            frame = src.read_frame(0, [])
            self.assertIsNotNone(frame)
            assert frame is not None
            self.assertEqual(frame.source, "fast_shm")
            self.assertEqual(frame.data, osd_bytes)
            self.assertEqual(frame.bg_rgb24, pb_bytes)
            self.assertEqual(frame.seq, 7)

            self.assertTrue(src.push_key_event(1, 0x150100F0, 1))
            self.assertTrue(src.set_mode_status(mode_val=6, shoot_val=2))
            self.assertTrue(src.write_cmos_rgb24(pb_bytes, width=w, height=h))
            self.assertTrue(src.clear_cmos())
            self.assertIsInstance(src.get_video_status(), dict)
            src.reset()

    def test_hosd_container_and_qmp_screendump_sources(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            cpath = Path(td) / "hosd.bin"
            payload = b"\xaa\xbb" * (4 * 2)
            blob = HosdContainerSource.build_container(payload, width=4, height=2, pixel_format="rgba4444", seq=12)
            cpath.write_bytes(blob)

            hosd = HosdContainerSource(cpath)
            frame = hosd.read_frame(0, [])
            self.assertIsNotNone(frame)
            assert frame is not None
            self.assertEqual(frame.seq, 12)
            self.assertEqual(frame.data, payload)

            # Corrupted payload fails FNV-1a verification
            bad = bytearray(blob)
            bad[-1] ^= 0xFF
            self.assertIsNone(HosdContainerSource.parse_container(bytes(bad), verify_checksum=True))

            # QMP screendump P6 PPM
            dump_path = Path(td) / "dump.ppm"
            ppm = b"P6\n2 2\n255\n" + (b"\x10\x20\x30" * 4)

            class _FakeQmp:
                def screendump(self, path: Path, device=None, head=None) -> bytes:
                    del device, head
                    path.write_bytes(ppm)
                    return ppm

            qsrc = QmpScreendumpSource(_FakeQmp(), dump_path)  # type: ignore[arg-type]
            qframe = qsrc.read_frame(0, [])
            self.assertIsNotNone(qframe)
            assert qframe is not None
            self.assertEqual((qframe.width, qframe.height, qframe.pixel_format), (2, 2, "rgb24"))
            qsrc.reset()
            self.assertFalse(dump_path.exists())


class MultiTargetHttpRoutesTests(unittest.TestCase):
    def _req(self, method: str, url: str, body: dict | None = None) -> tuple[int, dict]:
        data = json.dumps(body).encode("utf-8") if body is not None else None
        headers = {"Content-Type": "application/json"} if body is not None else {}
        req = Request(url, data=data, headers=headers, method=method)
        try:
            with _NO_PROXY_OPENER.open(req, timeout=3.0) as resp:
                return resp.status, json.loads(resp.read().decode("utf-8"))
        except HTTPError as err:
            with err:
                raw = err.read().decode("utf-8", errors="replace")
                try:
                    return err.code, json.loads(raw)
                except json.JSONDecodeError:
                    return err.code, {"error": raw}

    def test_multi_target_http_routes_and_traversal_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            extra = Path(td)
            _write_synthetic_pack(extra, "syn2", "gen2_bionz_xr", "CXD90057", "aarch64", ["syntwo"])
            reg = TargetRegistry(root=ROOT, extra_dirs=[extra])
            facade = SimFacade([ProfileConfig(id="stock", label="Stock")], BootOptions(), registry=reg)
            facade.powered = True
            facade.ready = True

            srv = FastHTTPServer(("127.0.0.1", 0), make_handler(facade))
            base = f"http://127.0.0.1:{srv.server_address[1]}"
            th = threading.Thread(target=srv.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
            th.start()
            try:
                code, targets = self._req("GET", f"{base}/api/targets")
                self.assertEqual(code, 200)
                self.assertTrue(targets["ok"])
                self.assertIn("zve10", [t["id"] for t in targets["targets"]])

                code, schema = self._req("GET", f"{base}/api/target/schema?model=syn2")
                self.assertEqual(code, 200)
                self.assertEqual(schema["id"], "syn2")

                code, doc = self._req("GET", f"{base}/api/doctor?model=zve10")
                self.assertEqual(code, 200)
                self.assertIn("summary", doc)

                code, sw = self._req("POST", f"{base}/api/target/switch", {"model": "syntwo", "auto_boot": False})
                self.assertEqual(code, 200)
                self.assertEqual(sw["model"], "syn2")

                code, _ = self._req("POST", f"{base}/api/target/switch", {"model": "nonexistent", "auto_boot": False})
                self.assertEqual(code, 404)

                code, sd_res = self._req("POST", f"{base}/api/sd", {"action": "status"})
                self.assertEqual(code, 200)
                self.assertTrue(sd_res["ok"])

                code, mode_res = self._req("POST", f"{base}/api/mode", {"mode": "M", "shoot_mode": "movie"})
                self.assertEqual(code, 200)
                self.assertTrue(mode_res["ok"])

                code, cmos_res = self._req("POST", f"{base}/api/cmos", {"clear": True})
                self.assertEqual(code, 200)
                self.assertTrue(cmos_res["ok"])

                code, _ = self._req("POST", f"{base}/api/cmos", {"data_b64": "not-valid-b64!"})
                self.assertEqual(code, 400)

                # Path traversal checks
                for bad_url in (
                    f"{base}/assets/target/zve10/../../sim.py",
                    f"{base}/assets/../app.js",
                    f"{base}/js/../app.js",
                ):
                    c, _ = self._req("GET", bad_url)
                    self.assertEqual(c, 404, f"Expected 404 for {bad_url}")
            finally:
                facade._stop_all = True
                facade._pipeline.notify_all()
                srv.shutdown()
                srv.server_close()


if __name__ == "__main__":
    unittest.main()
