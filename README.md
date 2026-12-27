# ZV-E10 Virtual Camera Simulator (`zve10-sim`)

Plugin-agnostic Sony ZV-E10 (Mark I, FW 2.03) QEMU virtual camera testbed with a hardware-button web console, host-backed persistent storage (`work/nand/{setting,log,sd}`), and a `camtool`-compatible device interface.

## Project Positioning

```
  External Plugins / Tools  ──(bin/sim-cam.py, /setting/mode/preload, SD)──▶  zve10-sim (HIL Testbed)
                                                                                   │
                                                             (QEMU machine / kernel / stock firmware)
                                                                                   ▼
                                                                     third_party/zve10-qemu (submodule)
```

1. **Upstream Plugins & Tools**: Any external ARMv7 `.so` plugin or deployment tool integrates via `bin/sim-cam.py`, `/setting/mode/preload`, or SD overlays—without coupling into this repository.
2. **`zve10-sim` (This Repo)**: Standalone Sony ZV-E10 virtual hardware-in-the-loop (HIL) testbed running Sony's native `/usr/bin/bootin.elf` with host-persisted `work/nand/{setting,log,sd}` (injected on boot, dual-written on `put`, synced back before reboot/shutdown).
3. **`third_party/zve10-qemu` (Submodule)**: Version-pinned upstream QEMU machine, Linux kernel, and unpacked stock firmware base. Local build/runtime artifacts under `work/` and `output/` are git-ignored.

## Module Architecture

| Module | Responsibility |
|---|---|
| `third_party/zve10-qemu` | Upstream QEMU machine, Linux kernel, and unpacked stock firmware base (git submodule). |
| `simcore/` | Host orchestrator (`config`, `qmp`, `qemu`, `storage`, `capture`, `serial_bus`, `device_rpc`, `input_bridge`, `facade`, `http_api`, `cli`); `web/server.py` is a thin compatibility wrapper. |
| `c-harness/` | ARMv7 guest `LD_PRELOAD` observer/IPC stubs (`sim_wire.h`, `sim_b64.h`, `cam_sim.h`, `sim_input.h`, `sim_device_rpc.h`, `sim_capture.h`, `sim_transport.h`, `ui-observe-sim.c`) and standalone `sim-shd` shell daemon. |
| `web/` | Zero-build native ESM console (`app.js`, `js/{api,hardware_controls,input,monitor}.js`) overlaid on straight-on camera hardware photos (`web/assets/`). |
| `bin/sim-cam.py` | Zero-dependency external CLI & `rpc` JSON-line adapter implementing the `camtool` (`cam.py`) interface. |

## Quick Start

```bash
git clone --recursive <repo-url>
cd zve10-sim
make build sdcard
python3 sim.py --lang cn --scene scenic --port 8750
# Open http://127.0.0.1:8750
```

## Simulated Real-Camera Interface (`bin/sim-cam.py`)

`bin/sim-cam.py` speaks to `http://127.0.0.1:8750` (override via `ZVE10_SIM_URL`):

```bash
./bin/sim-cam.py info
./bin/sim-cam.py sh "ls -la /setting /log /mnt/sd"
./bin/sim-cam.py put /path/to/libexample.so /log/libexample.so
# Note: stock bootin.elf enforces a 4-entry /usr/tool/* prefix whitelist
# (LeakTracer.so, libefence.so, libjemalloc_tsh.so, libmcheckb.so) for change_mode.sh p:
./bin/sim-cam.py sh "change_mode.sh p /usr/tool/LeakTracer.so"
./bin/sim-cam.py reboot
./bin/sim-cam.py wait
```

Any deployment script accepting `--cam-py` can target `./bin/sim-cam.py` directly.

## Optional Flags

- `--factory-reset`: Reset persistent `work/nand/{setting,log,sd}` to clean stock FW 2.03 before boot.
- `--strict-warmboot`: Emulate retail `warm.mode=2` in `/setting/kemco.txt` (passes `nolt` so `preload` is skipped until `warm.mode=0`).
- `--plugin /path/to/lib.so`: Optional quick-mount shortcut into `LD_PRELOAD` for rapid local testing.
- `--config /path/to/profiles.json`: Optional external profile manifest (see `examples/external-profiles.example.json`).

## Verification

```bash
# Unified host unit tests (Python + JS syntax + web input tests)
make test

# End-to-end QEMU verification (requires running or launched simulator)
make test-e2e
```
