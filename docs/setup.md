# Environment Setup & Build Guide

English | [简体中文](setup.zh-CN.md)

This guide explains what needs to be compiled, what tools are required on Linux x86_64, and how to prepare the runtime base from scratch.

## 1. What Needs to Be Compiled?

Everything falls into three clear tiers:

| Tier | Artifacts | Frequency | Compiler / Tool |
|---|---|---|---|
| **Upstream Base** (`third_party/zve10-qemu/work/`) | `qemu-system-arm`, Linux 3.0.27 `Image`, `dma330_stub.ko`, unpacked FW 2.03 (`initramfs-ui/`, `setting/`, `libIMDB.so`, `fakeroot.state`) | **Once per machine** (~5.6 GB on disk, git-ignored) | Host GCC + Ninja/Meson + ARM kernel toolchain + official FW 2.03 DMG |
| **Simulator C Harness** (`work/bin/` or `work/bin/<model>/` via `make build [MODEL=<id>]`) | `libuiobserve-sim.so`, `libsim-temp-stub.so`, `sim-shd` (Gen1 ARMv7) or `sim-gen2-agent`/`libsim-gen2-preload.so`/`sim-gen3-agent` (Gen2/Gen3 AArch64); `libmorton_dec.so` (Host) | **~2 seconds** whenever `c-harness/` changes | `ARM_CC` (GLIBC `<= 2.11.2`) / `AARCH64_CC` (GLIBC `<= 2.17`) + Host GCC |
| **No Compilation** | `simcore/`, `scripts/`, `bin/sim-cam.py`, `sim.py`, `web/`, `work/sd_card.img` | Never compiled | Python 3 + Pillow + `pyelftools`, Node.js (tests only), `make sdcard` |

## 2. Host Prerequisites

Required packages on Linux x86_64 (Debian/Ubuntu names; install equivalents on other distros):

- **Runtime & Simulator**: `python3` (3.10+), `python3-pil` (Pillow), `python3-pyelftools` (`elftools`, required by `scripts/patch_imdb.py`), `cpio`, `fakeroot`, `binutils` (`readelf`), `gcc` (host compiler). Optional for `make sdcard` FAT image generation: `dosfstools` (`mkfs.vfat`) and `mtools` (`mcopy`).
- **Frontend Tests**: `nodejs` (v18+ for `node --check` and `tests/test_web_input.mjs`).
- **Upstream Base Build (first-time only)**: `build-essential`, `ninja-build`, `meson`, `pkg-config`, `libglib2.0-dev`, `libpixman-1-dev`, `e2fsprogs` (`debugfs`), `p7zip-full`, `patch`, `git`, `curl`, `libssl-dev`, `libncurses-dev`, `bc`, `bison`, `flex`.

### ARMv7 Cross-Compiler Requirement (`ARM_CC`)

Sony ZV-E10 FW 2.03 ships **ARMv7 soft-float (EABI5) with GLIBC 2.11.2**. All guest binaries built in `c-harness/` must satisfy two rules verified automatically by `scripts/verify_arm_abi.py`:

1. ELF header `Machine: ARM`, EABI5, **soft-float** (`e_flags & 0x00000400 == 0`).
2. No symbol version requirement newer than `GLIBC_2.11` (no `GLIBC_2.12+`).

> Note: Modern distro `arm-linux-gnueabi-gcc` often links against newer GLIBC symbols (`GLIBC_2.17+` or `2.28+`). Use a GLIBC 2.11-compatible ARMv7 soft-float sysroot/toolchain and pass it via `ARM_CC=/path/to/arm-linux-gnueabi-gcc` (or place it at `../.toolchains/arm-linux-gnueabi-bin/arm-linux-gnueabi-gcc` relative to `zve10-sim`).

## 3. Step-by-Step First-Time Setup

### Step 1: Clone with Submodule

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
```

If cloned without `--recursive`, initialize the submodule afterward:

```bash
git submodule update --init --depth 1
```

### Step 2: Prepare the Upstream QEMU / Kernel / Firmware Base (One-Time)

Official Sony firmware (`Update_ZVE10V203.dmg`) and compiled images are not stored in Git. Follow `third_party/zve10-qemu/docs/setup.md` inside `third_party/zve10-qemu/` to build the base artifacts once:

```bash
cd third_party/zve10-qemu
# 1. Place official Sony ZV-E10 FW 2.03 Update_ZVE10V203.dmg in third_party/zve10-qemu/
# 2. Extract firmware, build initramfs-ui, compile Linux 3.0.27 Image + dma330_stub.ko,
#    and compile patched qemu-system-arm per third_party/zve10-qemu/docs/setup.md.
cd ../..
```

`zve10-sim` only consumes the following 7 outputs from `third_party/zve10-qemu/work/` (plus 4 headers in `source/{ui,menu}/`):

- `work/qemu-src/build-zve10/qemu-system-arm`
- `work/kbuild-ui/arch/arm/boot/Image`
- `work/initramfs-ui/`
- `work/usr/lib/libIMDB.so`
- `work/fakeroot.state`
- `work/setting/`
- `work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK/`

#### Path Resolution Priority

`simcore/resources.py` resolves external upstreams across 7 priority tiers (explicit overrides → `<ID_UPPER>_QEMU_DIR` → `external/resources.json` → `SIM_UPSTREAMS_DIR/<repo>` → `external/upstreams/<repo>` → `third_party/<repo>` → `../<repo>`). See [Multi-Camera Targets & External Resources](targets.md) and [examples/external-resources.example.json](../examples/external-resources.example.json).

You can also override `ZVE10_QEMU_BIN` and `ZVE10_KERNEL` (or pass `--qemu-bin`, `--kernel`, `--firmware`) directly if needed.

### Step 3: Build `zve10-sim` C Harness & Virtual SD Image

```bash
# Optional if toolchain is not on PATH or ../.toolchains/:
# export ARM_CC=/path/to/arm-linux-gnueabi-gcc

make build sdcard
```

Expected output includes `ABI OK` for all three ARM guest binaries:

- `work/bin/libuiobserve-sim.so`
- `work/bin/libsim-temp-stub.so`
- `work/bin/sim-shd`
- `work/bin/libmorton_dec.so` (host)
- `work/sd_card.img`

### Step 4: Verify Installation

```bash
make test      # Host C (ASan+UBSan) + Python + JS unit tests (no QEMU required)
make models    # List discovered camera targets and preflight readiness
make doctor    # Inspect repo vs external resource readiness
make test-e2e MODEL=zve10  # Boots real QEMU, verifies MENU, power OFF/ON, and persistence
```

Once `make test-e2e` prints `E2E_VERIFY_PASS`, proceed to [Usage Guide](usage.md).

## 4. Windows Setup (via WSL2)

The firmware rootfs contains Linux character device nodes and POSIX permissions that cannot live on Windows NTFS. On Windows 10/11, run the simulator inside **WSL2 (Ubuntu)** while using your native Windows browser and optional PowerShell scripts seamlessly.

### Step 1: Install WSL2 + Ubuntu

Run in an elevated Windows PowerShell, then reboot if prompted:

```powershell
wsl --install -d Ubuntu
wsl -l -v   # Confirm VERSION is 2
```

### Step 2: Clone Inside the WSL2 Linux Filesystem (Never `/mnt/c/`)

Open the **Ubuntu (WSL2)** terminal and store the repository under your Linux home directory (`~/`), **not** under `/mnt/c/`:

```bash
mkdir -p ~/projects && cd ~/projects
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
```

> Why not `/mnt/c/`? Crossing the NTFS/DrvFs layer breaks POSIX permissions/device nodes needed by firmware extraction and causes severe I/O slowdown during QEMU and kernel builds.

### Step 3: Copy Official Firmware & Build Inside WSL2

Copy `Update_ZVE10V203.dmg` downloaded on Windows into the WSL2 submodule directory, then run the exact same Linux steps from Section 2 & Section 3:

```bash
cp /mnt/c/Users/<WindowsUser>/Downloads/Update_ZVE10V203.dmg third_party/zve10-qemu/
# Install Linux packages (Section 2), build third_party/zve10-qemu/work/ once, then:
make build sdcard
make test
```

*(Optional)* If building QEMU/Linux inside WSL2 hits memory pressure, configure `%UserProfile%\.wslconfig` on Windows (e.g. `memory=8GB`) and run `wsl --shutdown` to apply.

### Step 4: Run in WSL2, Control from Windows Browser & PowerShell

1. Start the simulator inside Ubuntu (WSL2):
   ```bash
   python3 sim.py --lang cn --scene scenic --port 8750
   ```
2. Open `http://127.0.0.1:8750` directly in Windows Edge or Chrome—WSL2 forwards `localhost:8750` automatically.
3. `bin/sim-cam.py` is pure Python over HTTP and also runs natively in Windows PowerShell/CMD against the WSL2 simulator:
   ```powershell
   python \\wsl$\Ubuntu\home\<LinuxUser>\projects\zve10-sim\bin\sim-cam.py info
   ```

## 5. Authoritative References

- **Upstream QEMU Base**: [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) (and local `third_party/zve10-qemu/docs/setup.md`, `third_party/zve10-qemu/THIRD-PARTY.md`)
- **Sony Firmware Unpacker**: [`DavidBuchanan314/fwtool.py`](https://github.com/DavidBuchanan314/fwtool.py)
- **ARM Cross-Compilation Toolchains**: [Bootlin Prebuilt Toolchains](https://toolchains.bootlin.com/)
- **QEMU ARM System Emulation**: [QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **Microsoft Official WSL2 Guides**: [Install WSL](https://learn.microsoft.com/en-us/windows/wsl/install) · [Working Across Windows and Linux File Systems](https://learn.microsoft.com/en-us/windows/wsl/filesystems) · [WSL Networking](https://learn.microsoft.com/en-us/windows/wsl/networking)
