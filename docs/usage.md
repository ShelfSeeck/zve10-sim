# Usage Guide & Hardware Fidelity Boundaries

English | [简体中文](usage.zh-CN.md)

## 1. Starting the Simulator

```bash
# Default clean stock FW 2.03 (Chinese UI, scenic backdrop, port 8750)
python3 sim.py --lang cn --scene scenic --port 8750

# Reset persistent storage (work/nand/{setting,log,sd}) to factory stock before boot
python3 sim.py --lang cn --factory-reset --port 8750
```

Open `http://127.0.0.1:8750` in a browser. The camera boots in ~20 seconds.

### CLI Flags (`sim.py`)

| Flag | Default | Description |
|---|---|---|
| `--model` | `zve10` | Target model ID or alias (`zve10`, `a7m3`, `a7c`, `a7m4`, `fx30`, `a7c2`, `a7cr`, `a7m5`). |
| `--target-dir` | none | Extra external target pack search directory (repeatable). |
| `--upstream-dir` / `--qemu-bin` / `--kernel` / `--firmware` | none | Override external upstream repo or binary/firmware paths. |
| `--cmos-image` | none | Optional initial custom CMOS image path (Gen2 targets). |
| `--strict-preflight` | off | Exit non-zero if required external resources are missing. |
| `--host` / `--port` | `127.0.0.1` / `8750` | HTTP & MJPEG bind address (non-loopback prints a security warning). |
| `--lang` | `cn` | Firmware menu language: `cn` or `jp`. |
| `--scene` | `scenic` | Live-view backdrop: `scenic`, `studio`, `highkey`, `raw_black`. |
| `--factory-reset` | off | Reset `work/nand/{setting,log,sd}` to stock before boot. |
| `--strict-warmboot` | off | Emulate retail `warm.mode=2` in `/setting/kemco.txt` (passes `nolt` so `preload` is skipped until `warm.mode=0`). |
| `--plugin <path>` | none | Optional quick-mount shortcut (repeatable) to inject external ARMv7 `.so` via `LD_PRELOAD`. |
| `--sd-overlay <dir>` | none | Merge a host directory into `/mnt/sd` on boot. |
| `--fs-overlay <dir>` | none | Merge a host directory into the guest rootfs (auto-cleaned on next boot). |
| `--plugin-log <path>` | none | Guest log path tailed into `/api/logs` and the web Logs drawer. |
| `--config <file>` | none | External profile manifest (see `examples/external-profiles.example.json`). |
| `--profile <id>` | `stock` | Profile ID from `--config`. |

## 2. Web Console Interactions & Shortcuts

All physical hotspots on the camera photos follow real hardware mechanics (press → hold → release, slide, and spin):

- **Body Buttons (`MENU`, `Fn`, `C1`, `MOVIE`, D-pad, `Center`, `Play`, `Delete/C2`, `Shutter`)**: Quick click sends a short press/release (`>= 25 ms` minimum hold); holding keeps the button pressed until release. `Shift + Shutter` triggers full shutter (`S2`).
- **Zoom Lever (`W` / `T`)**: Hold either side for continuous zoom; slide horizontally between `W` and `T` to switch direction seamlessly.
- **Top Control Dial**: Hold and drag horizontally to spin continuously, click left/right half for single detents, or scroll mouse wheel.
- **Rear Control Wheel**: Hold and drag circularly around the ring, or scroll mouse wheel.
- **Power Switch (`OFF / ON`)**: Slide left to power off, slide right to power on, or click to toggle.
- **640×480 Touchscreen**: Tap, hold, or press-and-drag anywhere on the LCD (including edge swipes).

### Keyboard Shortcuts

| Keys | Hardware Action |
|---|---|
| `ArrowUp` / `ArrowDown` / `ArrowLeft` / `ArrowRight` | D-pad Up (DISP) / Down / Left / Right (ISO) — supports hold |
| `Enter` | Center confirm — supports hold |
| `M` / `F` / `C` / `P` / `R` | `MENU` / `Fn` / `C1` / `Playback` / `MOVIE` — supports hold |
| `W` / `T` | Zoom Wide / Tele — supports hold |
| `Space` / `Shift + Space` | Shutter `S1` / `S2` — supports hold |
| `Q` / `E` | Rear control wheel `-1` / `+1` |
| `[` / `]` | Top control dial `-1` / `+1` |

The bottom strip provides quick simulation controls: backdrop (`实景/色卡/亮天/纯黑`), temperature presets (`常温/告警/红温`), exposure mode (`P/A/S/M`), 180° flip, `REC` flag, language, external `.so` quick mount, reboot, factory reset, screenshot (`output/screenshots/`), live logs drawer, resource doctor drawer, and the collapsible **成像** (Virtual Camera Stack) drawer.

### Virtual Camera Stack (`成像` Drawer)

Click **成像** in the bottom strip to toggle the borderless camera stack drawer:

- **Capture & Flash**: Trigger full shutter (`拍摄 (S2)`) to write EXIF-tagged `DSCxxxxx.JPG` into `DCIM/100MSDCF/` on the virtual SD, fire a test flash (`测试闪光`), switch flash mode (`off`/`auto`/`fill`/`slow`/`rear`/`wireless`), adjust flash compensation (`-3..+3 EV`), and monitor live `闪光就绪`/`回电中` status.
- **Exposure**: Configure `AUTO`/`P`/`A`/`S`/`M`, ISO (`AUTO` or `100..25600`), shutter speed (`1/4000..1s`), aperture (`F1.4..F22`), and EV compensation (`-3.0..+3.0`).
- **Lens & Focus**: Select lens preset (`sel1650`, `sel35f18`, `sel50f18`, `sel2470gm`), adjust focal length (mm), focus mode (`af-s`/`af-c`/`mf`), and focus distance (`0.25m..10m`).
- **White Balance, Creative Styles & 3D LUT**: Configure WB preset (`auto`..`custom`), Kelvin (`2500..9900K`), `AB`/`GM` micro-shifts (`-9..+9`), Creative Style (`std`, `vivid`, `bw`, `sepia`, `fl`, `in`, `sh`, etc.), Picture Profile (`off`, `pp1..pp10`, `slog2`, `slog3`, `hlg`), fine grading (`contrast`, `saturation`, `highlights`, `shadows`, `fade`, `grain`), or load/clear a `.cube` 3D LUT.

## 3. External Plugin Lifecycle (Native `bootin.elf` Flow)

`bin/sim-cam.py` implements the standard `camtool` (`cam.py`) CLI and `rpc` JSON-line protocol against `http://127.0.0.1:8750` (override with `SIM_URL`, falling back to `ZVE10_SIM_URL`). Any external deployment tool supporting `--cam-py` works unmodified.

```bash
# 1. Wait until booted and inspect device
./bin/sim-cam.py wait 90
./bin/sim-cam.py info
./bin/sim-cam.py sh "uname -a; pidof im.elf"

# 2. Push an external ARMv7 plugin into persistent /log/
./bin/sim-cam.py put /path/to/libexample.so /log/libexample.so

# 3. Enable native Sony preload via stock bootin.elf
#    Note: stock bootin.elf requires one of its 4 /usr/tool/* whitelist prefixes
#    (LeakTracer.so, libefence.so, libjemalloc_tsh.so, libmcheckb.so):
./bin/sim-cam.py sh "change_mode.sh p /usr/tool/libmcheckb.so:/log/libexample.so"

# 4. Reboot and verify im.elf natively mapped the plugin
./bin/sim-cam.py reboot
./bin/sim-cam.py wait 90
./bin/sim-cam.py sh "grep libexample /proc/\$(pidof im.elf)/maps"

# 5. Power off / on (via UI switch or POST /api/power) -> /setting & /log persist!

# 6. Clean uninstall back to stock (change_mode.sh 3 resets dmode=3 and clears preload)
./bin/sim-cam.py sh "change_mode.sh 3; rm -f /log/libexample.so"
./bin/sim-cam.py reboot
./bin/sim-cam.py wait 90
```

## 4. `bin/sim-cam.py` & HTTP API Quick Reference

- **`bin/sim-cam.py` subcommands**: `sh [-t <sec>] <cmd>`, `put <local> <remote>`, `get <remote> [local]`, `cat`, `ls`, `rm`, `ps`, `dmesg`, `info`, `models`, `doctor [--model <id>]`, `wait [timeout]`, `reboot`, `camera [k=v ...]`, `capture`, `flash [test|fire|charge]`, `rpc`.
- **HTTP `GET` routes**: `/api/state`, `/api/logs`, `/api/targets`, `/api/target/schema`, `/api/doctor`, `/api/camera`, `/api/frame.jpg`, `/api/frame.png` (`?raw=1` for transparent RGBA overlay), `/api/stream` (MJPEG).
- **HTTP `POST` routes**: `/api/power`, `/api/key`, `/api/dial`, `/api/touch`, `/api/sim`, `/api/reload`, `/api/target/switch`, `/api/mode`, `/api/sd`, `/api/cmos`, `/api/camera`, `/api/camera/capture`, `/api/camera/flash`, `/api/camera/lut`, `/api/screenshot`, `/api/device/{sh,put,get,reboot,factory_reset}`.

## 5. Hardware Fidelity Boundaries (What Is Real vs. Stubbed)

`zve10-sim` is faithful to the **firmware software stack and user interaction**, while stubbing unavailable physical chips:

| Area | Status | Details |
|---|---|---|
| Stock kernel, `bootin.elf`, `im.elf`, Sony libraries | **Real** | Runs authentic Sony FW 2.03 ARMv7 binaries and symbol offsets (`libObj.so`, `viewUnified2.so`, `libNetService.so`, `CautionConfig.so`, etc.). |
| UI rendering, menus, OSD, input events | **Real** | Authentic 640×480 RGBA4444 UI output and `_InfraInputEvent` button/dial/touch dispatch. |
| Native `preload` loading & persistence | **Real** | Uses stock `/setting/mode/{dmode,preload}` and persists `/setting`, `/log`, `/mnt/sd` across reboots and power cycles. |
| CMOS sensor, ISP, AF, photo/video capture | **Stubbed** | Live view composites a static backdrop under Sony's UI layer; `S1/S2`, `P/A/S/M`, `REC`, and temperature are controllable software stubs (no real RAW/MP4 recording). |
| Graphics engine & VDF DSP IPC | **Stubbed** | Software rasterizer + VDF IPC stubs in `c-harness/` replace missing hardware accelerators. |
| USB MTP/PTP, Wi-Fi/BLE, physical MMC, `ssboot` | **Approximated / Absent** | `camtool` is emulated at the API/CLI layer via HTTP + UART RPC; persistence uses host directories rather than PL181 MMC; `--strict-warmboot` emulates preload skipping via `nolt` rather than kernel hibernation snapshot restore. |

## 6. Authoritative References

- **Upstream ZV-E10 QEMU Base**: [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
- **Sony Camera Reverse-Engineering & USB Tooling**: [`ma1co/Sony-PMCA-RE`](https://github.com/ma1co/Sony-PMCA-RE)
- **Sony Firmware Extraction Tool**: [`DavidBuchanan314/fwtool.py`](https://github.com/DavidBuchanan314/fwtool.py)
- **Windows WSL2 Setup & PowerShell Usage**: [Setup Guide — Windows (WSL2)](setup.md#4-windows-setup-via-wsl2)
