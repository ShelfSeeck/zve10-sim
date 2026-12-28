# ZV-E10 Virtual Camera Simulator (`zve10-sim`)

English | [简体中文](README.zh-CN.md)

Plugin-agnostic Sony ZV-E10 (Mark I, FW 2.03) virtual camera testbed with a physical-button web console, host-persisted storage (`work/nand/{setting,log,sd}`), and a `camtool`-compatible device interface.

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
git clone --recursive <repo-url>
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

## Acknowledgments & Vision

- Thanks to [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) for pioneering the ZV-E10 QEMU machine model, Linux 3.0.27 kernel adaptation, firmware extraction workflow, and initial UI rasterization foundation.
- Thanks to the broader Sony camera reverse-engineering and open-source tooling community—including `fwtool.py`, `camtool` / PMCA tooling, and community plugin projects—for the ideas, protocols, and inspiration behind this workbench.
- We hope this virtual camera testbed makes both traditional coding and vibe coding for Sony camera plugins and firmware experiments faster, safer, and far more accessible without constantly risking or re-plugging physical hardware.
