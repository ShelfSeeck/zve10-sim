# Sony Virtual Camera Simulator (`zve10-sim`)

English | [简体中文](README.zh-CN.md)

Run real Sony camera firmware in QEMU as an interactive virtual camera testbed—with a physical-body web console, persistent storage, and a `camtool`-compatible CLI across **8 Sony models** (`zve10`, `a7m3`, `a7c`, `a7m4`, `fx30`, `a7c2`, `a7cr`, `a7m5`).

## Demo

![Sony ZV-E10 virtual camera console demo](docs/assets/demo-console.gif)

> Shown above: stock Sony ZV-E10 firmware running in the browser console. External `.so` plugins can be mounted on top of stock firmware at runtime via `--plugin` or the console's custom `.so` option.

## What You Can Do

- **Test plugins safely**: Run stock firmware on PC to verify `.so` UI, menus, and hooks without hardware.
- **Switch camera generations**: Support Gen1 Astra (ARMv7), Gen2 BIONZ XR (AArch64), and Gen3 BIONZ XR2 (AArch64) via detachable target packs in `targets/`.
- **Operate a virtual body**: Click, hold, or slide buttons, dials, zoom, mode dial, power, and touchscreen in your browser.
- **Tune software ISP & capture**: Adjust exposure, lens/zoom/defocus, flash strobe, WB, Creative Styles, `.cube` 3D LUTs, and capture EXIF JPEGs via the collapsible camera drawer.
- **Keep state across reboots**: Deploy via native `preload` and retain `/setting`, `/log`, and virtual SD contents after power cycles.
- **Automate with existing tools**: Control the camera via `bin/sim-cam.py` (`camtool`-compatible) or HTTP APIs.

> Faithful to Sony's firmware software stack and UI/input flow; physical CMOS imaging and real photo/video capture are software-simulated ([details](docs/usage.md#5-hardware-fidelity-boundaries-what-is-real-vs-stubbed)).

## Architecture

```text
  External Plugins / Tools  ──(bin/sim-cam.py, preload, SD)──▶  simcore + targets/ (HIL Testbed)
                                                                       │
                                                 (QEMU machine / kernel / stock firmware)
                                                                       ▼
                                                        external/upstreams/ or third_party/
```

| Module | Role |
|---|---|
| `targets/` | Detachable per-model packs (`manifest.json`, `body.json`, `adapter.py`, `harness/`). |
| `simcore/` | Host orchestrator, `TargetRegistry`, 7-tier `ResourceManager`, capture pipeline, and HTTP/MJPEG API. |
| `c-harness/` | Guest `LD_PRELOAD` / agent bridges (`common/`, `gen1_astra/`, `gen2_bionz_xr/`, `gen3_bionz_xr2/`) and host `libmorton_dec.so`. |
| `web/` | Zero-build ESM real-body console with dynamic `body_renderer.js` and `camera_svg.js`. |
| `bin/sim-cam.py` | Zero-dependency `camtool` (`cam.py`) CLI & `rpc` adapter (`SIM_URL` / `ZVE10_SIM_URL`). |

## Quick Start

> Supports Linux x86_64 and **Windows 10/11 (WSL2)**. First-time setup requires building an upstream QEMU/firmware base once—see [Setup Guide](docs/setup.md).

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
make                                                  # Build C harness + virtual SD card
python3 sim.py doctor --model zve10                   # Verify host tools & external base
python3 sim.py --model zve10 --lang cn --port 8750    # Open http://127.0.0.1:8750
```

For development & contributor regression checks (`make test`, `make test-e2e`), see [Development Guide](docs/development.md).

## Documentation

| Guide | English | 简体中文 |
|---|---|---|
| Setup, Build Matrix & Windows (WSL2) | [docs/setup.md](docs/setup.md) | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) |
| Usage, Console, Plugin Flow & Fidelity | [docs/usage.md](docs/usage.md) | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) |
| Multi-Camera Targets & External Resources | [docs/targets.md](docs/targets.md) | [docs/targets.zh-CN.md](docs/targets.zh-CN.md) |
| Architecture, Injection & Development | [docs/development.md](docs/development.md) | [docs/development.zh-CN.md](docs/development.zh-CN.md) |

## Acknowledgments & License

- **Acknowledgments**: Built upon [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) and the `chocotan/*-qemu` family (QEMU machines, kernels, firmware extraction, and initial UI rasterization), and inspired by `fwtool.py`, `camtool` / PMCA tooling, and the Sony camera community.
- **License**: [MIT License](LICENSE). Derived `c-harness/` notices and upstream licenses are listed in [THIRD-PARTY.md](THIRD-PARTY.md); official Sony firmware is user-supplied and excluded from Git.
