# 环境准备与编译指南

[English](setup.md) | 简体中文

本文说明在 Linux x86_64 主机上从零搭建环境时，哪些部分需要编译、依赖什么工具链，以及如何一次配齐运行基座。

## 1. 哪些部分需要编译？

按编译频率分为三层，边界清晰：

| 层级 | 产物 | 编译频率 | 编译器 / 工具 |
|---|---|---|---|
| **上游基座**（`third_party/zve10-qemu/work/`） | `qemu-system-arm`、Linux 3.0.27 内核 `Image`、`dma330_stub.ko`、解包原厂 FW 2.03（`initramfs-ui/`、`setting/`、`libIMDB.so`、`fakeroot.state`） | **每台机器仅一次**（约 5.6 GB，被 git 忽略） | 宿主机 GCC + Ninja/Meson + ARM 内核工具链 + 官方 2.03 固件包 |
| **本项目 C 底座**（`work/bin/` 或 `work/bin/<model>/`，`make build [MODEL=<id>]`） | `libuiobserve-sim.so`、`libsim-temp-stub.so`、`sim-shd`（Gen1 ARMv7）或 `sim-gen2-agent`/`libsim-gen2-preload.so`/`sim-gen3-agent`（Gen2/Gen3 AArch64）；`libmorton_dec.so`（宿主机） | **约 2 秒**（仅修改 `c-harness/` 后重编） | `ARM_CC`（GLIBC `<= 2.11.2`）/ `AARCH64_CC`（GLIBC `<= 2.17`）+ 宿主机 GCC |
| **完全免编译** | `simcore/`、`scripts/`、`bin/sim-cam.py`、`sim.py`、`web/`、`work/sd_card.img` | 无需编译 | Python 3 + Pillow + `pyelftools`、Node.js（仅跑前端单测）、`make sdcard` |

## 2. 宿主机依赖与工具链

Linux x86_64 所需软件包（以 Debian/Ubuntu 命名为例，其他发行版安装对应包即可）：

- **日常运行与编译本项目**：`python3`（3.10+）、`python3-pil`（Pillow）、`python3-pyelftools`（`elftools`，`scripts/patch_imdb.py` 必装依赖）、`cpio`、`fakeroot`、`binutils`（`readelf`）、`gcc`（宿主机编译器）。若执行 `make sdcard` 生成 FAT 虚拟卡镜像，另需 `dosfstools`（`mkfs.vfat`）与 `mtools`（`mcopy`，缺失时自动跳过）。
- **前端测试**：`nodejs`（v18+，用于 `node --check` 与 `tests/test_web_input.mjs`）。
- **首次构建上游基座**：`build-essential`、`ninja-build`、`meson`、`pkg-config`、`libglib2.0-dev`、`libpixman-1-dev`、`e2fsprogs`（`debugfs`）、`p7zip-full`、`patch`、`git`、`curl`、`libssl-dev`、`libncurses-dev`、`bc`、`bison`、`flex`。

### ARMv7 交叉编译器要求（`ARM_CC`）

Sony ZV-E10 FW 2.03 采用 **ARMv7 软浮点（EABI5）与 GLIBC 2.11.2**。`c-harness/` 产出的客体二进制在编译后会自动经过 `scripts/verify_arm_abi.py` 校验，必须满足两条硬约束：

1. ELF 头为 `ARM`、EABI5、**软浮点**（`e_flags & 0x00000400 == 0`）。
2. 不得引入高于 `GLIBC_2.11` 的符号版本（禁止 `GLIBC_2.12+`）。

> 注意：现代 Linux 发行版自带的 `arm-linux-gnueabi-gcc` 常会链接到较新的 GLIBC 符号（如 `2.17+` / `2.28+`）。请使用兼容 GLIBC 2.11 的 ARMv7 软浮点工具链，并通过 `ARM_CC=/path/to/arm-linux-gnueabi-gcc` 指定（或放置在与 `zve10-sim` 同级的 `../.toolchains/arm-linux-gnueabi-bin/arm-linux-gnueabi-gcc`）。

## 3. 从零搭建步骤

### 第 1 步：克隆仓库与 Submodule

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
```

若克隆时未加 `--recursive`，事后补拉 submodule：

```bash
git submodule update --init --depth 1
```

### 第 2 步：构建上游 QEMU、内核与原厂固件基座（一次性）

索尼官方固件（`Update_ZVE10V203.dmg`）和编译产物不包含在 Git 中。进入 `third_party/zve10-qemu/`，按其 `docs/setup.md` 完成一次构建：

```bash
cd third_party/zve10-qemu
# 1. 将官方 Sony ZV-E10 FW 2.03 的 Update_ZVE10V203.dmg 放到 third_party/zve10-qemu/
# 2. 按 third_party/zve10-qemu/docs/setup.md 完成固件解包、initramfs-ui 组装、
#    Linux 3.0.27 内核 + dma330_stub.ko 编译，以及打补丁的 qemu-system-arm 编译。
cd ../..
```

`zve10-sim` 实际只消费 `third_party/zve10-qemu/work/` 中的以下 7 份产物（以及 `source/{ui,menu}/` 下的 4 个头文件）：

- `work/qemu-src/build-zve10/qemu-system-arm`
- `work/kbuild-ui/arch/arm/boot/Image`
- `work/initramfs-ui/`
- `work/usr/lib/libIMDB.so`
- `work/fakeroot.state`
- `work/setting/`
- `work/unpacked/firmware.tar_unpacked/0110_backup/SYSASTRA-DSLR/RK/`

#### 路径自动解析顺序

`simcore/resources.py` 按 7 级优先级解析外部上游仓库（显式覆盖 → `<ID_UPPER>_QEMU_DIR` → `external/resources.json` → `SIM_UPSTREAMS_DIR/<repo>` → `external/upstreams/<repo>` → `third_party/<repo>` → `../<repo>`），详见[多机型目标包与外部资源管理](targets.zh-CN.md)与 [examples/external-resources.example.json](../examples/external-resources.example.json)。

如需单独指定内核或 QEMU 路径，也可设置 `ZVE10_QEMU_BIN` 与 `ZVE10_KERNEL`（或传入 `--qemu-bin`、`--kernel`、`--firmware`）。

### 第 3 步：编译本项目 C 底座与虚拟 SD 卡镜像

```bash
# 若交叉编译器不在 PATH 或 ../.toolchains/ 下，可先指定 ARM_CC：
# export ARM_CC=/path/to/arm-linux-gnueabi-gcc

make build sdcard
```

成功后会看到 3 个 ARM 产物均打印 `ABI OK`，最终生成：

- `work/bin/libuiobserve-sim.so`
- `work/bin/libsim-temp-stub.so`
- `work/bin/sim-shd`
- `work/bin/libmorton_dec.so`（宿主机库）
- `work/sd_card.img`

### 第 4 步：验证环境就绪

```bash
make test      # 宿主机 C (ASan+UBSan) + Python + JS 单元测试（无需启动 QEMU）
make models    # 列出已发现机型与预检就绪状态
make doctor    # 检查仓库与外部资源完整性
make test-e2e MODEL=zve10  # 拉起真实 QEMU 验证开机、MENU、开关机与持久化
```

看到 `E2E_VERIFY_PASS` 即表示整套环境可用，日常操作请继续阅读 [使用流程指南](usage.zh-CN.md)。

## 4. Windows 环境搭建（通过 WSL2）

原厂固件根目录包含 Linux 字符设备节点与 POSIX 权限，不能直接展开在 Windows NTFS 分区上。Windows 10/11 推荐在 **WSL2（Ubuntu）** 中运行模拟器本体，同时直接在 Windows 浏览器和 PowerShell 中无感使用。

### 第 1 步：安装 WSL2 与 Ubuntu

以管理员身份打开 Windows PowerShell 执行（如提示重启请按要求重启）：

```powershell
wsl --install -d Ubuntu
wsl -l -v   # 确认 Ubuntu 的 VERSION 为 2
```

### 第 2 步：克隆到 WSL2 Linux 文件系统（切勿放在 `/mnt/c/`）

打开 **Ubuntu（WSL2）** 终端，把仓库克隆到 Linux 家目录（`~/`）下，**不要**放在 `/mnt/c/` 中：

```bash
mkdir -p ~/projects && cd ~/projects
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
```

> 为什么不能放 `/mnt/c/`？跨 NTFS/DrvFs 挂载层会导致固件解包所需的 POSIX 权限和设备节点丢失，同时会让 QEMU 与内核编译的磁盘读写速度大幅下降。

### 第 3 步：复制官方固件并在 WSL2 内完成构建

把在 Windows 侧下载好的 `Update_ZVE10V203.dmg` 复制进 WSL2 内的 submodule 目录，随后完全按第 2 节与第 3 节的 Linux 步骤执行：

```bash
cp /mnt/c/Users/<Windows用户名>/Downloads/Update_ZVE10V203.dmg third_party/zve10-qemu/
# 按第 2 节安装依赖，完成一次 third_party/zve10-qemu/work/ 构建，然后执行：
make build sdcard
make test
```

*（可选）* 若在 WSL2 中编译 QEMU/内核时内存吃紧，可在 Windows 的 `%UserProfile%\.wslconfig` 中提高内存上限（例如 `memory=8GB`），再于 PowerShell 运行 `wsl --shutdown` 生效。

### 第 4 步：在 WSL2 启动，在 Windows 浏览器与 PowerShell 控制

1. 在 Ubuntu（WSL2）终端启动模拟器：
   ```bash
   python3 sim.py --lang cn --scene scenic --port 8750
   ```
2. 直接用 Windows 本机的 Edge / Chrome 打开 `http://127.0.0.1:8750`（WSL2 自动转发 `localhost` 端口）。
3. `bin/sim-cam.py` 为纯 Python HTTP 客户端，也可以直接在原生 Windows PowerShell / CMD 中操控 WSL2 里的模拟器：
   ```powershell
   python \\wsl$\Ubuntu\home\<Linux用户名>\projects\zve10-sim\bin\sim-cam.py info
   ```

## 5. 权威参考资料

- **上游 QEMU 基座**：[`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)（另见本地 `third_party/zve10-qemu/docs/setup.md` 与 `third_party/zve10-qemu/THIRD-PARTY.md`）
- **索尼固件解包工具**：[`DavidBuchanan314/fwtool.py`](https://github.com/DavidBuchanan314/fwtool.py)
- **ARM 交叉编译工具链**：[Bootlin 预构建工具链](https://toolchains.bootlin.com/)
- **QEMU ARM 系统仿真官方文档**：[QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **微软官方 WSL2 文档**：[安装 WSL](https://learn.microsoft.com/zh-cn/windows/wsl/install) · [跨 Windows 和 Linux 文件系统工作](https://learn.microsoft.com/zh-cn/windows/wsl/filesystems) · [使用 WSL 访问网络应用](https://learn.microsoft.com/zh-cn/windows/wsl/networking)
