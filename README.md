# ZV-E10 Virtual Camera Simulator (`zve10-sim`)

English | [简体中文](README.zh-CN.md)

Run authentic Sony ZV-E10 (Mark I, FW 2.03) firmware inside QEMU with a real-time interactive camera console, persistent camera storage, and a `camtool`-compatible device interface—without touching physical hardware.

## What You Can Do

- **Test camera plugins & firmware UI safely**: Boot real Sony FW 2.03 (`bootin.elf` + `im.elf`) on your PC, iterate on ARMv7 `.so` plugins, and verify menus, OSD overlays, state machines, and symbol offsets without risking or re-plugging a physical camera.
- **Operate a full virtual camera body in the browser**: Click, press-and-hold, or slide every physical control—`MENU`, `Fn`, `C1`, `MOVIE`, D-pad, zoom rocker (`W`/`T`), top dial, rear wheel, `OFF/ON` power switch, and 640×480 touchscreen—with live 60 fps MJPEG output over switchable backdrops.
- **Verify native deployment & power-cycle persistence**: Push `.so` files to `/log/`, enable `/setting/mode/preload` via stock `change_mode.sh`, reboot or power-cycle, and confirm settings and plugins survive restarts (plus optional `--strict-warmboot` emulation).
- **Drop-in external tooling & automation**: Point existing `--cam-py` deployment scripts or AI/automated test workflows directly at `bin/sim-cam.py` (`sh`, `put`, `get`, `reboot`, `wait`, JSON-line `rpc`) or the HTTP API (`/api/key`, `/api/touch`, `/api/frame.png`, `/api/device/*`).
- **Simulate edge conditions on demand**: Switch Chinese/Japanese firmware UI, 180° screen flip, exposure modes (`P`/`A`/`S`/`M`), `REC` state, thermal presets (normal/warning/overheat), and capture raw/composed screenshots or live guest logs.
- **Clear scope**: Faithful to Sony's firmware software stack and UI/input behavior; physical sensor/ISP capture and real photo/video recording are stubbed (see [Hardware Fidelity Boundaries](docs/usage.md#5-hardware-fidelity-boundaries-what-is-real-vs-stubbed)).

## Project Positioning

```text
  External Plugins / Tools  ──(bin/sim-cam.py, /setting/mode/preload, SD)──▶  zve10-sim (HIL Testbed)
                                                                                   │
                                                             (QEMU machine / kernel / stock firmware)
                                                                                   ▼
                                                                     third_party/zve10-qemu (submodule)
```

1. **External Plugins & Tools**: Any ARMv7 `.so` plugin or deployment script connects through `bin/sim-cam.py`, `/setting/mode/preload`, or SD overlays without coupling into this repository.
2. **`zve10-sim` (This Repo)**: Standalone Sony ZV-E10 hardware-in-the-loop (HIL) workbench running Sony's native `/usr/bin/bootin.elf` and `im.elf`, backed by host-persisted storage and real-time MJPEG live view.
3. **`third_party/zve10-qemu` (Submodule)**: Version-pinned upstream QEMU machine, Linux 3.0.27 kernel, and stock FW 2.03 extraction base. Local build/runtime artifacts under `work/` and `output/` are git-ignored.

## Module Architecture

| Module | Responsibility |
|---|---|
| `third_party/zve10-qemu` | Upstream QEMU machine, Linux 3.0.27 kernel, and unpacked stock firmware base (git submodule). |
| `simcore/` | Host orchestrator (`config`, `qmp`, `qemu`, `storage`, `capture`, `serial_bus`, `device_rpc`, `input_bridge`, `facade`, `http_api`, `cli`); `web/server.py` is a thin compatibility wrapper. |
| `c-harness/` | ARMv7 guest `LD_PRELOAD` observer/IPC stubs (`ui-observe-sim.c`, `sim_*.h`, `cam_sim.h`), standalone `sim-shd` daemon, and host `libmorton_dec.so` compositor. |
| `web/` | Zero-build native ESM console (`app.js`, `js/{api,hardware_controls,input,monitor}.js`) overlaid on straight-on ZV-E10 body photos. |
| `bin/sim-cam.py` | Zero-dependency external CLI & JSON-line `rpc` adapter implementing the `camtool` (`cam.py`) interface. |

## Quick Start

> Supports Linux x86_64 and **Windows 10/11 (via WSL2)**. First-time setup requires building the upstream QEMU/kernel/firmware base once under `third_party/zve10-qemu/work/`. See [Setup & Build Guide](docs/setup.md).

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
make build sdcard
python3 sim.py --lang cn --scene scenic --port 8750
# Open http://127.0.0.1:8750
```

## Verification

```bash
make test      # Python py_compile + unittest + JS syntax & hardware input tests
make test-e2e  # Full QEMU boot, MENU, power cycle, and persistence check
```

## Documentation

| Document | English | 简体中文 |
|---|---|---|
| Environment Setup & Build Matrix | [docs/setup.md](docs/setup.md) | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) |
| Usage, Console, Plugin Lifecycle & Fidelity | [docs/usage.md](docs/usage.md) | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) |
| Architecture, Guest Injection & Development | [docs/development.md](docs/development.md) | [docs/development.zh-CN.md](docs/development.zh-CN.md) |

## Acknowledgments, Vision & License

- Thanks to [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) for pioneering the ZV-E10 QEMU machine model, Linux 3.0.27 kernel adaptation, firmware extraction workflow, and initial UI rasterization foundation.
- Thanks to the broader Sony camera reverse-engineering and open-source tooling community—including `fwtool.py`, `camtool` / PMCA tooling, and community plugin projects—for the ideas, protocols, and inspiration behind this workbench.
- **Vision**: We hope this virtual camera testbed makes both traditional coding and vibe coding for Sony camera plugins and firmware experiments faster, safer, and far more accessible without constantly risking or re-plugging physical hardware. Today, **Sony ZV-E10 (Mark I, FW 2.03)** is the sole verified target; long term, we keep the host orchestrator (`simcore/`), reusable hardware-control framework (`web/js/hardware_controls.js`), and `sim-cam.py` device interface intentionally generic so future community efforts can extend support to additional Sony camera models as upstream QEMU/firmware bases emerge *(aspirational roadmap—not yet implemented)*.
- **License**: Original code, scripts, and documentation in this repository are released under the [MIT License](LICENSE). Derived UI/harness headers in `c-harness/` retain upstream MIT attributions in [THIRD-PARTY.md](THIRD-PARTY.md). Components inside `third_party/zve10-qemu` (including QEMU and Linux kernel patches) remain under their respective upstream licenses; official Sony firmware packages are user-supplied and excluded from Git.
