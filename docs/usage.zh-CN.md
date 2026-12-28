# 使用流程与真机仿真边界

[English](usage.md) | 简体中文

## 1. 启动模拟器

```bash
# 默认以纯净原厂 FW 2.03 启动（中文界面、实景背景、端口 8750）
python3 sim.py --lang cn --scene scenic --port 8750

# 启动前将持久化存储（work/nand/{setting,log,sd}）复位回原厂初始状态
python3 sim.py --lang cn --factory-reset --port 8750
```

浏览器打开 `http://127.0.0.1:8750`，约 20 秒内即可进入就绪状态。

### 常用启动参数（`sim.py`）

| 参数 | 默认值 | 说明 |
|---|---|---|
| `--model` | `zve10` | 目标机型 ID 或别名（`zve10`、`a7m3`、`a7c`、`a7m4`、`fx30`、`a7c2`、`a7cr`、`a7m5`）。 |
| `--target-dir` | 无 | 额外外部目标包搜索目录（可重复传入）。 |
| `--upstream-dir` / `--qemu-bin` / `--kernel` / `--firmware` | 无 | 显式覆盖外部上游仓库、QEMU、内核或固件路径。 |
| `--cmos-image` | 无 | 可选初始自定义 CMOS 图像路径（Gen2 机型）。 |
| `--strict-preflight` | 关闭 | 缺少必需外部资源时直接返回非零退出码。 |
| `--host` / `--port` | `127.0.0.1` / `8750` | HTTP 与 MJPEG 监听地址（绑定非回环地址时输出安全警告）。 |
| `--lang` | `cn` | 固件菜单语言：`cn`（中文）或 `jp`（日语）。 |
| `--scene` | `scenic` | 虚拟取景背景：`scenic`、`studio`、`highkey`、`raw_black`。 |
| `--factory-reset` | 关闭 | 启动前清空并重建 `work/nand/{setting,log,sd}` 为原厂基线。 |
| `--strict-warmboot` | 关闭 | 严格模拟真机 `/setting/kemco.txt` 中的 `warm.mode=2`（传入 `nolt` 跳过 `preload`，直到改为 `warm.mode=0`）。 |
| `--plugin <path>` | 无 | 可选快捷挂载参数（可重复），直接经 `LD_PRELOAD` 注入外部 ARMv7 `.so`。 |
| `--sd-overlay <dir>` | 无 | 启动时将宿主机目录叠加到 `/mnt/sd`。 |
| `--fs-overlay <dir>` | 无 | 启动时将宿主机目录叠加到客体根目录（下次启动自动清理还原）。 |
| `--plugin-log <path>` | 无 | 指定客体机日志路径，接入 `/api/logs` 与网页日志抽屉。 |
| `--config <file>` | 无 | 可选外部配置清单（格式见 `examples/external-profiles.example.json`）。 |
| `--profile <id>` | `stock` | 选用 `--config` 中的配置项 ID。 |

## 2. 网页实机控制台与快捷键

机身照片上的全部实体控件均按物理方式工作（支持单点、按住不放、按住滑动与滚轮）：

- **机身按键（`MENU`、`Fn`、`C1`、`MOVIE`、方向键、`确定`、`回放`、`删除/C2`、快门）**：快速点击自动保底 `>= 25 ms` 按下再松开，按住不放则持续保持按下状态；`Shift + 点击快门` 触发全按 `S2`。
- **变焦拨杆（`W` / `T`）**：按住一端持续变焦，按住期间横向滑入另一端无缝切换方向。
- **机顶拨盘**：支持按住左右滑动连续步进、点击左右半区单步调节以及鼠标滚轮。
- **背面控制拨轮**：支持按住绕拨轮圆心滑动连续旋转以及鼠标滚轮。
- **电源开关（`OFF / ON`）**：按住左滑关机、右滑开机，或单击切换。
- **640×480 触摸屏**：支持单点、长按及按住任意拖动（含左缘滑入）。

### 键盘快捷键对照

| 按键 | 对应机身动作 |
|---|---|
| `↑` / `↓` / `←` / `→` | 方向键 上（DISP）/ 下 / 左 / 右（ISO），支持长按 |
| `Enter` | 确定键，支持长按 |
| `M` / `F` / `C` / `P` / `R` | `MENU` / `Fn` / `C1` / `回放` / `MOVIE`，支持长按 |
| `W` / `T` | 广角 / 长焦变焦拨杆，支持长按 |
| `Space` / `Shift + Space` | 快门半按 `S1` / 全按 `S2`，支持长按 |
| `Q` / `E` | 背面控制拨轮 `-1` / `+1` |
| `[` / `]` | 机顶拨盘 `-1` / `+1` |

底部扁平控制条提供辅助仿真项：取景背景（`实景/色卡/亮天/纯黑`）、温度预设（`常温/告警/红温`）、曝光模式（`P/A/S/M`）、180° 翻转、`REC` 录像态、中/日语切换、外置 `.so` 快捷挂载、重启、出厂复位、截图（保存至 `output/screenshots/`）、日志抽屉、资源体检抽屉以及可折叠的 **成像**（虚拟成像栈）抽屉。

### 虚拟成像栈（`成像` 抽屉）

点击底部控制条的 **成像** 按钮可展开或收起扁平无边框成像参数面板：

- **拍摄与闪光**：点击 `拍摄 (S2)` 触发全按快门并向虚拟 SD 卡 `DCIM/100MSDCF/` 写入带完整 EXIF 的 `DSCxxxxx.JPG`；支持 `测试闪光`、闪光模式（`off`/`auto`/`fill`/`slow`/`rear`/`wireless`）、闪光补偿（`-3..+3 EV`），并实时显示 `闪光就绪`/`回电中` 状态。
- **曝光参数**：支持 `AUTO`/`P`/`A`/`S`/`M`、ISO（`AUTO` 或 `100..25600`）、快门（`1/4000..1s`）、光圈（`F1.4..F22`）及 EV 补偿（`-3.0..+3.0`）。
- **镜头与对焦**：切换镜头预设（`sel1650`、`sel35f18`、`sel50f18`、`sel2470gm`）、调节焦距（mm）、对焦模式（`af-s`/`af-c`/`mf`）及对焦距离（`0.25m..10m`）。
- **白平衡、滤镜与 3D LUT**：调节白平衡模式（`auto`..`custom`）、色温（`2500..9900K`）、`AB`/`GM` 偏移（`-9..+9`）、创意风格（`std`、`vivid`、`bw`、`sepia`、`fl`、`in`、`sh` 等）、图像配置（`off`、`pp1..pp10`、`slog2`、`slog3`、`hlg`）、对比度/饱和度/高光/阴影/褪色/颗粒微调，以及加载或清除 `.cube` 3D LUT。

## 3. 外置插件测试闭环（原生 `bootin.elf` 加载）

`bin/sim-cam.py` 对接 `http://127.0.0.1:8750`（优先读取 `SIM_URL`，回退 `ZVE10_SIM_URL`），兼容真机 `camtool`（`cam.py`）命令行与 JSON 行 `rpc` 协议。支持 `--cam-py` 参数的外部工具无需改动即可直接接入。

```bash
# 1. 等待开机就绪并检查设备状态
./bin/sim-cam.py wait 90
./bin/sim-cam.py info
./bin/sim-cam.py sh "uname -a; pidof im.elf"

# 2. 推送外部 ARMv7 插件到持久化目录 /log/
./bin/sim-cam.py put /path/to/libexample.so /log/libexample.so

# 3. 走索尼原厂 bootin.elf 启用 preload
#    注意：原厂 bootin.elf 校验 4 项 /usr/tool/* 白名单前缀
#    （LeakTracer.so、libefence.so、libjemalloc_tsh.so、libmcheckb.so）：
./bin/sim-cam.py sh "change_mode.sh p /usr/tool/libmcheckb.so:/log/libexample.so"

# 4. 重启并确认 im.elf 已原生映射该插件
./bin/sim-cam.py reboot
./bin/sim-cam.py wait 90
./bin/sim-cam.py sh "grep libexample /proc/\$(pidof im.elf)/maps"

# 5. 通过网页电源开关或 POST /api/power 断电再开机，/setting 与 /log 配置自动保持

# 6. 干净卸载回原厂状态（change_mode.sh 3 会将 dmode 复位为 3 并清空 preload）
./bin/sim-cam.py sh "change_mode.sh 3; rm -f /log/libexample.so"
./bin/sim-cam.py reboot
./bin/sim-cam.py wait 90
```

## 4. `bin/sim-cam.py` 与 HTTP API 速查

- **`bin/sim-cam.py` 子命令**：`sh [-t <秒>] <命令>`、`put <本地> <远端>`、`get <远端> [本地]`、`cat`、`ls`、`rm`、`ps`、`dmesg`、`info`、`models`、`doctor [--model <id>]`、`wait [超时秒数]`、`reboot`、`camera [k=v ...]`、`capture`、`flash [test|fire|charge]`、`rpc`。
- **HTTP `GET` 接口**：`/api/state`、`/api/logs`、`/api/targets`、`/api/target/schema`、`/api/doctor`、`/api/camera`、`/api/frame.jpg`、`/api/frame.png`（加 `?raw=1` 取透明 RGBA UI 图层）、`/api/stream`（MJPEG 实时流）。
- **HTTP `POST` 接口**：`/api/power`、`/api/key`、`/api/dial`、`/api/touch`、`/api/sim`、`/api/reload`、`/api/target/switch`、`/api/mode`、`/api/sd`、`/api/cmos`、`/api/camera`、`/api/camera/capture`、`/api/camera/flash`、`/api/camera/lut`、`/api/screenshot`、`/api/device/{sh,put,get,reboot,factory_reset}`。

## 5. 真机仿真边界（真实运行 vs. 软件桩）

本项目对**原厂软件栈与交互行为**高度还原，同时对 QEMU 中不存在的物理芯片采用软件桩替代：

| 维度 | 状态 | 说明 |
|---|---|---|
| 原厂内核、`bootin.elf`、`im.elf` 及系统库 | **真实运行** | 运行 ZV-E10 FW 2.03 原厂 ARMv7 二进制与精确偏移（`libObj.so`、`viewUnified2.so`、`libNetService.so`、`CautionConfig.so` 等）。 |
| UI 渲染、菜单、HUD 与输入事件流 | **真实运行** | 真实输出 640×480 RGBA4444 帧缓冲，按键/拨轮/触屏均走原厂 `_InfraInputEvent` 管线。 |
| 原生 `preload` 加载与断电持久化 | **真实运行** | 通过原厂 `/setting/mode/{dmode,preload}` 加载，宿主机持久化 `/setting`、`/log`、`/mnt/sd`。 |
| CMOS 传感器、ISP、对焦与真实拍录 | **软件桩** | 取景画面由静态背景图与原厂透明 UI 合成；快门、P/A/S/M、`REC` 与温度由软件桩控制，不产出真实照片或视频文件。 |
| 图形加速引擎与 VDF DSP 通信 | **软件桩** | `c-harness/` 中的软件光栅化与 VDF IPC 桩替代缺失的硬件引擎（避免无画面或关闭菜单死锁）。 |
| USB MTP/PTP、Wi-Fi/蓝牙、物理 MMC、`ssboot` | **等价模拟 / 未模拟** | `camtool` 在接口层由 HTTP + 串口 RPC 等价模拟；存储持久化走宿主机目录而非物理 MMC 驱动；`--strict-warmboot` 通过 `nolt` 模拟跳过 `preload`，不做内核休眠快照恢复。 |

## 6. 权威参考资料

- **上游 ZV-E10 QEMU 基座**：[`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
- **索尼相机逆向与 USB 工具生态**：[`ma1co/Sony-PMCA-RE`](https://github.com/ma1co/Sony-PMCA-RE)
- **索尼固件解包工具**：[`DavidBuchanan314/fwtool.py`](https://github.com/DavidBuchanan314/fwtool.py)
- **Windows（WSL2）与 PowerShell 使用**：[环境准备指南 — Windows（WSL2）](setup.zh-CN.md#4-windows-环境搭建通过-wsl2)
