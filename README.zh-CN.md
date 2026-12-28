# ZV-E10 虚拟真机测试平台（`zve10-sim`）

[English](README.md) | 简体中文

面向 Sony ZV-E10（一代，FW 2.03）的插件无关虚拟相机测试台，提供实机按键网页控制台、宿主机持久化存储（`work/nand/{setting,log,sd}`）以及兼容 `camtool` 的外部设备接口。

## 项目定位

```text
  外部插件 / 部署工具  ──(bin/sim-cam.py, /setting/mode/preload, SD)──▶  zve10-sim（虚拟真机工作台）
                                                                                │
                                                            （QEMU 机型 / 内核 / 原厂固件基座）
                                                                                ▼
                                                                  third_party/zve10-qemu（submodule）
```

1. **外部插件与工具**：任意 ARMv7 `.so` 插件或部署脚本均通过 `bin/sim-cam.py`、`/setting/mode/preload` 或虚拟存储卡接入，不与本仓库耦合。
2. **`zve10-sim`（本项目）**：独立的 Sony ZV-E10 硬件在环（HIL）虚拟真机平台，真实运行原厂 `/usr/bin/bootin.elf` 与主进程 `im.elf`，提供实时画面推流、实体交互与断电持久化。
3. **`third_party/zve10-qemu`（下游 Submodule）**：锁定版本的上游 QEMU 机型、Linux 3.0.27 内核与原厂 2.03 固件解包基座；`work/` 与 `output/` 等本地产物均被 git 忽略。

## 模块划分

| 模块 | 职责 |
|---|---|
| `third_party/zve10-qemu` | 上游 QEMU 机型、Linux 3.0.27 内核与原厂固件解包基座（git submodule）。 |
| `simcore/` | 宿主机编排层（`config`、`qmp`、`qemu`、`storage`、`capture`、`serial_bus`、`device_rpc`、`input_bridge`、`facade`、`http_api`、`cli`）；`web/server.py` 仅作兼容入口。 |
| `c-harness/` | ARMv7 客体 `LD_PRELOAD` 观测/IPC 桩（`ui-observe-sim.c`、`sim_*.h`、`cam_sim.h`）、独立 `sim-shd` 守护进程，以及宿主机帧合成加速库 `libmorton_dec.so`。 |
| `web/` | 零构建原生 ESM 实机控制台（`app.js`、`js/{api,hardware_controls,input,monitor}.js`），叠加在正拍 ZV-E10 机身图上。 |
| `bin/sim-cam.py` | 零第三方依赖的外部 CLI 与 JSON 行 `rpc` 适配器，模拟真机 `camtool`（`cam.py`）接口。 |

## 快速启动

> 支持 Linux x86_64 及 **Windows 10/11（通过 WSL2）**。首次使用前，需先在 `third_party/zve10-qemu/work/` 完成一次上游 QEMU、内核与官方固件基座构建，详见 [环境准备与编译指南](docs/setup.zh-CN.md)。

```bash
git clone --recursive <repo-url>
cd zve10-sim
make build sdcard
python3 sim.py --lang cn --scene scenic --port 8750
# 浏览器打开 http://127.0.0.1:8750
```

## 验证命令

```bash
make test      # Python 语法与单元测试 + 前端语法与硬件输入框架单测
make test-e2e  # 端到端 QEMU 启动、菜单、开关机与持久化回归
```

## 文档导航

| 文档 | 简体中文 | English |
|---|---|---|
| 环境准备与编译清单 | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) | [docs/setup.md](docs/setup.md) |
| 使用流程、控制台、插件闭环与仿真边界 | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) | [docs/usage.md](docs/usage.md) |
| 架构原理、客体注入与开发维护流程 | [docs/development.zh-CN.md](docs/development.zh-CN.md) | [docs/development.md](docs/development.md) |

## 致谢与愿景

- 衷心致谢上游项目 [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)，提供了 ZV-E10 QEMU 机型模型、Linux 3.0.27 内核适配、固件解包流程与初始 UI 光栅化基础。
- 感谢 Sony 相机逆向与开源社区生态（包括 `fwtool.py`、`camtool` / PMCA 工具链以及各类社区相机插件项目）带来的思路、协议参考与灵感。
- 希望这个虚拟真机测试台能为 Sony 相机插件开发与固件探索的日常 coding 及 vibe coding 带来实实在在的便利，让大家无需反复插拔或折腾真机，就能随时迭代、实测和验证想法。
