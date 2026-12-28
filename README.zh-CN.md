# ZV-E10 虚拟真机测试平台（`zve10-sim`）

[English](README.md) | 简体中文

在电脑上通过 QEMU 真实运行 Sony ZV-E10（一代，FW 2.03）原厂固件，提供实机按键网页控制台、断电持久化存储与兼容 `camtool` 的命令行接口。

## 它能做什么

- **安全开发与测试相机插件**：真实跑起原厂 FW 2.03（`bootin.elf` + `im.elf`），验证 ARMv7 `.so` 插件、菜单浮层、交互状态机与固件符号偏移，无需反复折腾真机。
- **浏览器直操虚拟真机**：在机身照片上单点、长按或滑动全部物理按键、拨盘、变焦拨杆、电源开关与 640×480 触摸屏，实时查看 60 fps 取景画面流。
- **走真机部署与断电持久化闭环**：向 `/log/` 推送 `.so`、配置 `/setting/mode/preload`，重启或开关机后 `/setting`、`/log` 与 `/mnt/sd` 数据自动保留。
- **无缝对接外部脚本与自动化**：通过 `bin/sim-cam.py`（兼容 `--cam-py` 与 JSON 行 `rpc`）或 HTTP 接口控机，按需切换语言、翻转屏、曝光/温控预设并导出截图与日志。

> 高度还原原厂软件栈与交互逻辑；物理传感器成像及真实拍照录视频以软件桩替代（详见 [仿真边界](docs/usage.zh-CN.md#5-真机仿真边界真实运行-vs-软件桩)）。

## 定位与结构

```text
  外部插件 / 工具  ──(bin/sim-cam.py, preload, SD)──▶  zve10-sim（虚拟真机工作台）
                                                               │
                                         （QEMU 机型 / 内核 / 原厂固件基座）
                                                               ▼
                                                 third_party/zve10-qemu（submodule）
```

| 模块 | 职责 |
|---|---|
| `third_party/zve10-qemu` | 锁版本的上游 QEMU 机型、Linux 3.0.27 内核与 FW 2.03 基座（git submodule，`work/` 不入库）。 |
| `simcore/` | 宿主机编排、零拷贝 mmap/QMP 抓帧、持久化同步与 HTTP/MJPEG 接口。 |
| `c-harness/` | ARMv7 `im.elf` `LD_PRELOAD` 观测/IPC 桩、独立 `sim-shd` 与宿主机 `libmorton_dec.so`。 |
| `web/` | 零构建原生 ESM 实机控制台（`js/hardware_controls.js`、`input.js`、`monitor.js`）。 |
| `bin/sim-cam.py` | 零依赖 `camtool`（`cam.py`）CLI 与 `rpc` 适配器（兼容 Linux 与 Windows）。 |

## 快速启动

> 支持 Linux x86_64 与 **Windows 10/11（WSL2）**。首次使用需在 `third_party/zve10-qemu/work/` 构建一次上游基座，详见 [环境准备指南](docs/setup.zh-CN.md)。

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
make build sdcard
python3 sim.py --lang cn --scene scenic --port 8750   # http://127.0.0.1:8750
```

验证命令：`make test`（Python + JS 单元测试）· `make test-e2e`（端到端 QEMU 回归）。

## 文档导航

| 文档 | 简体中文 | English |
|---|---|---|
| 环境准备、编译清单与 Windows（WSL2） | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) | [docs/setup.md](docs/setup.md) |
| 使用流程、控制台、插件闭环与仿真边界 | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) | [docs/usage.md](docs/usage.md) |
| 架构原理、客体注入与开发维护流程 | [docs/development.zh-CN.md](docs/development.zh-CN.md) | [docs/development.md](docs/development.md) |

## 致谢、愿景与许可证

- **致谢**：感谢 [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) 提供的机型、内核、固件解包与初始光栅化基础，以及 `fwtool.py`、`camtool` / PMCA 工具链和 Sony 相机社区带来的灵感。
- **愿景**：让 Sony 相机插件开发与固件探索的日常 coding 和 vibe coding 更高效安全。当前仅支持 **ZV-E10（一代，FW 2.03）**；宿主机编排、硬件按键框架与 CLI 保持通用设计，远期愿景在具备上游基座时扩展至更多 Sony 机型*（暂未实现）*。
- **许可证**：[MIT 许可证](LICENSE)。`c-harness/` 衍生文件归属与上游组件许可见 [THIRD-PARTY.md](THIRD-PARTY.md)；索尼官方固件由用户自行提供，不随仓库分发。
