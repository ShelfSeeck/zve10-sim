# Development & Maintenance Guide

English | [简体中文](development.zh-CN.md)

## 1. Architecture Overview

`zve10-sim` keeps a strict acyclic boundary across four layers:

- **Host Orchestration (`simcore/`)**:
  - `SimFacade` (`facade.py`) coordinates `QemuProcess`, `QmpClient`, `StorageManager`, `FramePipeline`, `SerialBus`, `DeviceRpc`, and `InputBridge`.
  - Lifecycle transitions use two separate counters: `self._op_seq` guards queued user requests (`reload`, `reboot`, `factory_reset`, `power_off`), while `self._gen` tracks QEMU/serial process generations.
  - `FramePipeline` (`capture.py`) uses a Strategy fallback chain: zero-copy `MmapFrameSource` (`/dev/shm/zve10_sim_ram.bin`) → `QmpPhysFrameSource` → `QmpPagesFrameSource`.
  - `StorageManager` (`storage.py`) owns host NAND initialization (`work/nand/{setting,log,sd}`), dual-write `sync_file_to_nand()`, and two-stage guest tar pull (`sync_from_guest()`) before shutdown/reboot.
- **Guest Harness (`c-harness/`)**:
  - Single-TU modular headers (`sim_wire.h` → `sim_b64.h` → `cam_sim.h` → `sim_input.h` → `sim_device_rpc.h` → `sim_capture.h` → `sim_transport.h`) compiled into `libuiobserve-sim.so`.
  - Standalone `sim_shd.c` → `/usr/bin/sim-shd` daemon.
  - Host C accelerator `morton_dec.c` → `libmorton_dec.so` (RGBA4444 Morton decode, FNV-1a dedup hash, and zero-allocation RGB24 alpha composite).
- **Web Console (`web/`)**:
  - Zero-build native ES modules: `js/api.js`, `js/hardware_controls.js` (reusable hardware input framework), `js/input.js` (declarative ZV-E10 body binding), `js/monitor.js` (state/log polling & stream recovery), and `app.js`.
- **External CLI Adapter (`bin/sim-cam.py`)**:
  - Single-file zero-dependency `camtool` adapter built around `SimHttpClient` and a table-driven command dispatcher.

## 2. Guest Process Injection & Isolation Rules

Understanding which guest process is injected avoids subtle deadlocks:

1. **Only `im.elf` is the target process**:
   - `/init` launches `/usr/bin/bootin.elf 'target=qemu ' amode=normal` with `LD_PRELOAD` containing `libuiobserve-sim.so` and `libsim-temp-stub.so`.
   - `bootin.elf` reads `/setting/mode/dmode` and `/setting/mode/preload`, calls `putenv("LD_PRELOAD=...")`, and `execve`s `im.elf`.
   - `ui-observe-sim.c` intercepts `putenv`/`setenv` to keep `libuiobserve-sim.so` first and `libsim-temp-stub.so` last while preserving all external plugins in the middle.
2. **Never inject `/usr/bin/sim-shd` or shell subprocesses**:
   - Calling `fork()` inside multi-threaded `im.elf` (especially when `libmcheckb.so` is preloaded) deadlocks on malloc/pthread locks.
   - `/init` unsets `LD_PRELOAD` before launching `/usr/bin/sim-shd`. `sim_device_rpc.h` delegates `SH_EXEC` over `/tmp/.sim_shd.sock`.
   - `sim-shd` also provides built-in `pidof` and `ps` applets under `/tmp/.sim_bin` that read `/proc/<pid>/status` directly (zero `getdents64("/proc")`), avoiding a `PROC_STALE` kernel Oops in Sony's prebuilt 3.0.27 kernel that otherwise traps UART into `Exception>`.
3. **Key Firmware IPC & UART Guards**:
   - `open`/`open64` intercept returns `EBUSY` for `/dev/ttyAM0` so Sony's `libosal_ulogio.so` cannot contend with `sim_transport_main` (which uses `SYS_open`).
   - `cam_sim.h` stubs `VdfCh::getPanelOut` and `DataflowInfraCh::sndRcvAsyncDataflowMsg`, and `ui-observe-sim.c` frees `osal_snd_msg` messages on VDF DSP queue `0x0059000e` to prevent UI deadlocks when closing `MENU`.

## 3. Module-by-Module Development & Verification Workflow

| Area Changed | Build / Lint Command | Verification |
|---|---|---|
| `c-harness/*` | `make build` (runs `make -C c-harness` + `verify_arm_abi.py` automatically) | Check 0 warnings + `ABI OK` on all 3 ARM outputs; optionally run host ASan+UBSan on standalone C helpers (`sim_shd.c`, `sim_b64.h`); run `make test-e2e`. |
| `simcore/*`, `scripts/*`, `bin/sim-cam.py` | None (pure Python) | `make test` (runs `py_compile` + `tests/test_simcore.py` + `tests/test_sim_cam.py`). |
| `web/*` | None (zero-build ESM; reload browser) | `make test` (includes `node --check web/app.js web/js/*.js` + `node tests/test_web_input.mjs`). |
| Before committing | `make build && make test` | Also run `make test-e2e` whenever guest C, staging, storage, or QEMU boot paths change. |

### Extending the Hardware Button Framework (`web/js/`)

All camera body controls live as reusable primitives in `web/js/hardware_controls.js`:

- `KeyTransport`: per-keycode FIFO promise chain, multi-source reference counting (pointer + keyboard), and `25 ms` minimum hold padding.
- `MomentarySwitch`, `RockerSwitch`, `RotaryDial` (`linear` or `radial` with 8 px deadzone), `SlideToggle`, and `TouchPanel`.
- `HardwareInputController`: registers every control and releases all active states on `window.blur` and `document.visibilitychange`.

To add a new physical control, place its hotspot in `web/index.html` and register it declaratively in `web/js/input.js` via `controller.register(...)`—avoid adding standalone pointer globals.

## 4. Updating `third_party/zve10-qemu` Submodule

```bash
git -C third_party/zve10-qemu fetch origin
git -C third_party/zve10-qemu checkout <new-commit>
# Rebuild upstream work/ artifacts if kernel, QEMU, or firmware extraction changed, then:
make build && make test && make test-e2e
git add third_party/zve10-qemu
```

Remember that `third_party/zve10-qemu/work/` is git-ignored; verify `git -C third_party/zve10-qemu status -s` stays empty.

## 5. Common Troubleshooting

- **`verify_arm_abi.py` fails with `forbidden GLIBC versions`**: Your `ARM_CC` links symbols newer than `GLIBC_2.11`. Point `ARM_CC` to a GLIBC 2.11-compatible ARMv7 soft-float toolchain.
- **Missing `qemu-system-arm` or `Image`**: Ensure `third_party/zve10-qemu/work/` is built (or set `ZVE10_QEMU_DIR`).
- **Port 8750 already in use**: Stop any existing `sim.py` / `qemu-system-arm` instance or pass `--port <port>`.
- **Browser shows stale JS/HTML after editing `web/`**: Perform a hard reload; all `/js/*.js`, `/app.js`, and `/style.css` routes serve `Cache-Control: no-cache`.
- **Inspecting QEMU boot errors**: Check `work/qemu-stderr.log` and the web UI Logs drawer (`/api/logs`).

## 6. Authoritative Technical References

- **QEMU Monitor Protocol (QMP)**: [QEMU QMP Reference Manual](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
- **QEMU ARM System Emulation**: [QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **ARM 32-bit EABI / Calling Convention**: [ARM ABI Specifications (`ARM-software/abi-aa`, AAPCS32)](https://github.com/ARM-software/abi-aa)
- **Linux `/proc/<pid>/pagemap` Interface**: [Linux Kernel Documentation — Examining Process Page Tables](https://www.kernel.org/doc/html/latest/admin-guide/mm/pagemap.html)
- **Browser Pointer Capture & Touch Model**: [MDN Web Docs — Pointer Events](https://developer.mozilla.org/en-US/docs/Web/API/Pointer_events)
- **Upstream Machine & Firmware Base**: [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
