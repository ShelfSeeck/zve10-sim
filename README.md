# ZV-E10 Virtual Camera Simulator (`zve10-sim`)

English | [简体中文](README.zh-CN.md)

Run real Sony ZV-E10 (Mark I, FW 2.03) firmware in QEMU as an interactive virtual camera testbed—with a physical-button web console, persistent storage, and a `camtool`-compatible CLI.

## What You Can Do

- **Develop & test camera plugins safely**: Run stock FW 2.03 (`bootin.elf` + `im.elf`) on PC to verify ARMv7 `.so` plugins, menus, OSD overlays, and symbol offsets without risking hardware.
- **Operate a virtual ZV-E10 in the browser**: Click, hold, or slide every body button, dial, zoom rocker, power switch, and 640×480 touchscreen over live 60 fps MJPEG output.
- **Test real deployment & persistence**: Push `.so` files to `/log/`, enable `/setting/mode/preload`, reboot or power-cycle, and keep `/setting`, `/log`, and `/mnt/sd` intact.
- **Plug in external tools & automation**: Drive the simulator via `bin/sim-cam.py` (`--cam-py` / JSON-line `rpc`) or HTTP APIs, toggle language/flip/exposure/thermal stubs, and capture screenshots/logs.

> Faithful to Sony's firmware software stack and UI/input flow; physical CMOS imaging and real photo/video capture are stubbed ([details](docs/usage.md#5-hardware-fidelity-boundaries-what-is-real-vs-stubbed)).

## Architecture

```text
  External Plugins / Tools  ──(bin/sim-cam.py, preload, SD)──▶  zve10-sim (HIL Testbed)
                                                                       │
                                                 (QEMU machine / kernel / stock firmware)
                                                                       ▼
                                                         third_party/zve10-qemu (submodule)
```

| Module | Role |
|---|---|
| `third_party/zve10-qemu` | Pinned upstream QEMU machine, Linux 3.0.27 kernel, and FW 2.03 base (git submodule; `work/` git-ignored). |
| `simcore/` | Host orchestrator, zero-copy mmap/QMP capture, host-backed persistence, and HTTP/MJPEG API. |
| `c-harness/` | ARMv7 `im.elf` `LD_PRELOAD` observer/IPC stubs, standalone `sim-shd`, and host `libmorton_dec.so`. |
| `web/` | Zero-build ESM real-body console (`js/hardware_controls.js`, `input.js`, `monitor.js`). |
| `bin/sim-cam.py` | Zero-dependency `camtool` (`cam.py`) CLI & `rpc` adapter (Linux & Windows). |

## Quick Start

> Supports Linux x86_64 and **Windows 10/11 (WSL2)**. First-time setup requires building `third_party/zve10-qemu/work/` once—see [Setup Guide](docs/setup.md).

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
make build sdcard
python3 sim.py --lang cn --scene scenic --port 8750   # http://127.0.0.1:8750
```

Tests: `make test` (Python + JS unit tests) · `make test-e2e` (full QEMU regression).

## Documentation

| Guide | English | 简体中文 |
|---|---|---|
| Setup, Build Matrix & Windows (WSL2) | [docs/setup.md](docs/setup.md) | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) |
| Usage, Console, Plugin Flow & Fidelity | [docs/usage.md](docs/usage.md) | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) |
| Architecture, Injection & Development | [docs/development.md](docs/development.md) | [docs/development.zh-CN.md](docs/development.zh-CN.md) |

## Acknowledgments, Vision & License

- **Acknowledgments**: Built upon [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) (QEMU machine, kernel, firmware extraction, and initial UI rasterization), and inspired by `fwtool.py`, `camtool` / PMCA tooling, and the Sony camera community.
- **Vision**: Make coding and vibe coding for Sony camera plugins faster and safer without constant hardware plugging. Today only **ZV-E10 (Mark I, FW 2.03)** is supported; core host, console, and CLI layers stay generic so additional Sony models may be supported in the future *(aspirational, not yet implemented)*.
- **License**: [MIT License](LICENSE). Derived `c-harness/` notices and upstream licenses are listed in [THIRD-PARTY.md](THIRD-PARTY.md); official Sony firmware is user-supplied and excluded from Git.
