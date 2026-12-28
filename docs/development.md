# Development & Maintenance Guide

English | [简体中文](development.zh-CN.md)

## 1. Architecture Overview

`zve10-sim` keeps a strict acyclic boundary across four layers:

- **Host Orchestration (`simcore/`)**:
  - `SimFacade` (`facade.py`) coordinates `TargetRegistry`, `ResourceManager`, generation adapters (`Gen1AstraAdapter`, `Gen2BionzXrAdapter`, `Gen3BionzXr2Adapter`), `QemuProcess`, `QmpClient`, `StorageManager`, `FramePipeline`, `SerialBus`, `DeviceRpc`, and `InputBridge`.
  - Lifecycle transitions use two separate counters: `self._op_seq` guards queued user requests (`reload`, `reboot`, `factory_reset`, `power_off`), while `self._gen` tracks QEMU/serial process generations.
  - `FramePipeline` (`capture.py`) uses a Strategy fallback chain: `MmapFrameSource` / `FastShmFrameSource` / `HosdContainerSource` → `QmpPhysFrameSource` → `QmpPagesFrameSource` → `QmpScreendumpSource`.
  - `StorageManager` (`storage.py`) owns host NAND initialization (`work/nand/` for `zve10`, `work/models/<id>/nand/` for other targets), dual-write `sync_file_to_nand()`, and two-stage guest tar pull (`sync_from_guest()`) before shutdown/reboot.
- **Guest Harness (`c-harness/`)**:
  - Organized by generation: `common/` (`sim_wire.h`, `sim_b64.h`, `sim_device_rpc.h`, `sim_shd.c`, `frame_dec.c`), `gen1_astra/`, `gen2_bionz_xr/`, `gen3_bionz_xr2/`, plus host ASan+UBSan unit tests in `tests/test_c_harness.c`.
  - Host C accelerator `common/frame_dec.c` → `libmorton_dec.so` (RGBA4444 Morton decode, FNV-1a dedup hash, and zero-allocation RGB24 alpha composite).
- **Web Console (`web/`)**:
  - Zero-build native ES modules: `js/api.js`, `js/hardware_controls.js`, `js/body_renderer.js`, `js/camera_svg.js`, `js/input.js`, `js/monitor.js`, and `app.js`.
- **External CLI Adapter (`bin/sim-cam.py`)**:
  - Single-file zero-dependency `camtool` adapter built around `SimHttpClient` and a table-driven command dispatcher.

## 2. Framework Genericity & Zero Plugin-Specific Coupling

1. **Generic Sony Hardware & Firmware Only**: Repository code (`simcore/`, `c-harness/`, `targets/`, `web/`) simulates only generic Sony camera hardware and official firmware interfaces (exposure, optics, flash, WB, Creative Style/Picture Profile, standard `.cube` LUT, EXIF capture, generic Sony FSYS/ViewModel/Input/VDF stubs).
2. **Zero Third-Party Plugin Customization**: Never merge third-party plugin private SHM protocols, magic numbers, plugin-specific UI badges/switches, or hardcoded plugin memory-patch signatures into this repository.
3. **Black-Box External Testing Boundary**: External plugins are mounted exclusively at runtime (`--plugin`, `--sd-overlay`, `--fs-overlay`). When testing reveals a failure, only supplement missing generic Sony firmware/hardware interfaces — never add workarounds or hooks tailored to a specific plugin; if the generic interface is complete, treat remaining failures as plugin bugs.
4. **Repo vs. External Resource Boundary**: Never commit firmware dumps, third-party binaries, hardcoded local paths, or references to external private repositories.

## 3. Guest Process Injection & Isolation Rules

Understanding which guest process is injected avoids subtle deadlocks:

1. **Only `im.elf` is the target process**:
   - `/init` launches `/usr/bin/bootin.elf 'target=qemu ' amode=normal` with `LD_PRELOAD` containing `libuiobserve-sim.so` and `libsim-temp-stub.so`.
   - `bootin.elf` reads `/setting/mode/dmode` and `/setting/mode/preload`, calls `putenv("LD_PRELOAD=...")`, and `execve`s `im.elf`.
   - `gen1_astra/ui-observe-gen1.c` intercepts `putenv`/`setenv` to keep `libuiobserve-sim.so` first and `libsim-temp-stub.so` last while preserving all external plugins in the middle.
2. **Never inject `/usr/bin/sim-shd` or shell subprocesses**:
   - Calling `fork()` inside multi-threaded `im.elf` (especially when `libmcheckb.so` is preloaded) deadlocks on malloc/pthread locks.
   - `/init` unsets `LD_PRELOAD` before launching `/usr/bin/sim-shd`. `sim_device_rpc.h` delegates `SH_EXEC` over `/tmp/.sim_shd.sock`.
   - `sim-shd` also provides built-in `pidof` and `ps` applets under `/tmp/.sim_bin` that read `/proc/<pid>/status` directly (zero `getdents64("/proc")`), avoiding a `PROC_STALE` kernel Oops in Sony's prebuilt 3.0.27 kernel that otherwise traps UART into `Exception>`.
3. **Key Firmware IPC & UART Guards**:
   - `open`/`open64` intercept returns `EBUSY` for `/dev/ttyAM0` so Sony's `libosal_ulogio.so` cannot contend with `sim_transport_main` (which uses `SYS_open`).
   - `cam_sim.h` stubs `VdfCh::getPanelOut` and `DataflowInfraCh::sndRcvAsyncDataflowMsg`, and `gen1_astra/ui-observe-gen1.c` frees `osal_snd_msg` messages on VDF DSP queue `0x0059000e` to prevent UI deadlocks when closing `MENU`.

## 4. Module-by-Module Development & Verification Workflow

| Area Changed | Build / Lint Command | Verification |
|---|---|---|
| `c-harness/*` | `make build [MODEL=<id>]` + `make test-c` | Check 0 warnings + `ABI OK`; `make test-c` runs host ASan+UBSan (`tests/test_c_harness.c`). |
| `simcore/*`, `scripts/*`, `bin/sim-cam.py`, `targets/*` | None (pure Python/JSON) | `make test` (runs `test-c` + `py_compile` + `test_simcore.py`, `test_sim_cam.py`, `test_targets.py`, `test_resources.py`). |
| `web/*` | None (zero-build ESM; reload browser) | `make test` (includes `node --check web/app.js web/js/*.js` + `node tests/test_web_input.mjs`). |
| Before committing | `make build && make test` | Also run `make test-e2e` whenever guest C, staging, storage, or QEMU boot paths change. |

### Extending the Hardware Button Framework (`web/js/`)

All camera body controls live as reusable primitives in `web/js/hardware_controls.js`:

- `KeyTransport`: per-keycode FIFO promise chain, multi-source reference counting (pointer + keyboard), and `25 ms` minimum hold padding.
- `MomentarySwitch`, `RockerSwitch`, `RotaryDial` (`linear` or `radial` with 8 px deadzone), `SlideToggle`, and `TouchPanel`.
- `HardwareInputController`: registers every control and releases all active states on `window.blur` and `document.visibilitychange`.

To add a new physical control, place its hotspot in `web/index.html` and register it declaratively in `web/js/input.js` via `controller.register(...)`—avoid adding standalone pointer globals.

## 5. Updating `third_party/zve10-qemu` Submodule

```bash
git -C third_party/zve10-qemu fetch origin
git -C third_party/zve10-qemu checkout <new-commit>
# Rebuild upstream work/ artifacts if kernel, QEMU, or firmware extraction changed, then:
make build && make test && make test-e2e
git add third_party/zve10-qemu
```

Remember that `third_party/zve10-qemu/work/` is git-ignored; verify `git -C third_party/zve10-qemu status -s` stays empty.

## 6. Common Troubleshooting

- **`verify_guest_abi.py` fails with `forbidden GLIBC versions`**: Your `ARM_CC` links symbols newer than `GLIBC_2.11`. Point `ARM_CC` to a GLIBC 2.11-compatible ARMv7 soft-float toolchain.
- **Missing `qemu-system-arm` or `Image`**: Ensure `third_party/zve10-qemu/work/` is built (or set `ZVE10_QEMU_DIR`).
- **Port 8750 already in use**: Stop any existing `sim.py` / `qemu-system-arm` instance or pass `--port <port>`.
- **Browser shows stale JS/HTML after editing `web/`**: Perform a hard reload; all `/js/*.js`, `/app.js`, and `/style.css` routes serve `Cache-Control: no-cache`.
- **Inspecting QEMU boot errors**: Check `work/qemu-stderr.log` and the web UI Logs drawer (`/api/logs`).

## 7. Authoritative Technical References

- **QEMU Monitor Protocol (QMP)**: [QEMU QMP Reference Manual](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
- **QEMU ARM System Emulation**: [QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **ARM 32-bit EABI / Calling Convention**: [ARM ABI Specifications (`ARM-software/abi-aa`, AAPCS32)](https://github.com/ARM-software/abi-aa)
- **Linux `/proc/<pid>/pagemap` Interface**: [Linux Kernel Documentation — Examining Process Page Tables](https://www.kernel.org/doc/html/latest/admin-guide/mm/pagemap.html)
- **Browser Pointer Capture & Touch Model**: [MDN Web Docs — Pointer Events](https://developer.mozilla.org/en-US/docs/Web/API/Pointer_events)
- **Upstream Machine & Firmware Base**: [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
