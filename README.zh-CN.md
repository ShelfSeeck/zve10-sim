# Sony 虚拟相机仿真器（`zve10-sim`）

[English](README.md) | 简体中文

在 QEMU 中运行真实 Sony 相机固件，提供带机身物理按键交互的 Web 控制台、跨重启持久化存储及兼容 `camtool` 的命令行接口，支持 **8 款 Sony 机型**（`zve10`、`a7m3`、`a7c`、`a7m4`、`fx30`、`a7c2`、`a7cr`、`a7m5`）。

## 核心能力

- **安全测试插件**：无需实体相机，在 PC 上运行原厂固件验证 `.so` 插件界面、菜单与 Hook 逻辑。
- **跨代多机型切换**：通过 `targets/` 可插拔目标包支持 Gen1 Astra (ARMv7)、Gen2 BIONZ XR (AArch64) 与 Gen3 BIONZ XR2 (AArch64)。
- **拟真机身操作**：在浏览器中点击、长按或滑动按键、拨轮、模式转盘、变焦杆、电源开关与触摸屏。
- **跨重启持久化**：支持原厂 `preload` 注入，断电重启后保留 `/setting`、`/log` 与虚拟 SD 卡内容。
- **自动化工具对接**：通过 `bin/sim-cam.py`（兼容 `camtool`）或 HTTP API 控制仿真相机。

> 软件栈与交互流程贴近真实固件；物理 CMOS 成像与真实拍照录像由软件桩模拟（详见[使用边界说明](docs/usage.zh-CN.md#5-硬件拟真边界真实与模拟部分)）。

## 架构概览

```text
  外部插件 / 工具  ──(bin/sim-cam.py, preload, SD)──▶  simcore + targets/（HIL 测试台）
                                                              │
                                               （QEMU 机型 / 内核 / 原厂固件）
                                                              ▼
                                                external/upstreams/ 或 third_party/
```

| 模块 | 职责 |
|---|---|
| `targets/` | 可插拔机型目标包（`manifest.json`、`body.json`、`adapter.py`、`harness/`）。 |
| `simcore/` | 宿主机编排、`TargetRegistry`、7 级 `ResourceManager`、帧采集管线与 HTTP/MJPEG 接口。 |
| `c-harness/` | 客户机预加载与代理模块（`common/`、`gen1_astra/`、`gen2_bionz_xr/`、`gen3_bionz_xr2/`）及宿主机 `libmorton_dec.so`。 |
| `web/` | 零构建 ESM 控制台，支持基于 `body_renderer.js` 与 `camera_svg.js` 的动态机身渲染。 |
| `bin/sim-cam.py` | 零依赖 `camtool`（`cam.py`）命令行与 `rpc` 适配器（支持 `SIM_URL` / `ZVE10_SIM_URL`）。 |

## 快速开始

> 支持 Linux x86_64 与 **Windows 10/11 (WSL2)**。首次使用需编译上游 QEMU 与固件基础产物，详见[环境配置指南](docs/setup.zh-CN.md)。

```bash
git clone --recursive https://github.com/ShelfSeeck/zve10-sim.git
cd zve10-sim
make build sdcard
python3 sim.py models                                 # 查看已发现机型与就绪状态
python3 sim.py doctor                                 # 检查仓库与外部资源完整性
python3 sim.py --model zve10 --lang cn --port 8750    # 访问 http://127.0.0.1:8750
```

测试：`make test`（C ASan+UBSan + Python + JS 单元测试） · `make test-e2e MODEL=zve10`（完整 QEMU 回归）。

## 文档导航

| 文档 | English | 简体中文 |
|---|---|---|
| 环境配置、编译矩阵与 Windows (WSL2) | [docs/setup.md](docs/setup.md) | [docs/setup.zh-CN.md](docs/setup.zh-CN.md) |
| 使用指南、控制台、插件流程与边界 | [docs/usage.md](docs/usage.md) | [docs/usage.zh-CN.md](docs/usage.zh-CN.md) |
| 多机型目标包与外部资源管理 | [docs/targets.md](docs/targets.md) | [docs/targets.zh-CN.md](docs/targets.zh-CN.md) |
| 架构设计、注入机制与开发维护 | [docs/development.md](docs/development.md) | [docs/development.zh-CN.md](docs/development.zh-CN.md) |

## 致谢与协议

- **致谢**：基于 [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) 及 `chocotan/*-qemu` 系列项目（QEMU 机型、内核、固件解包与初始 UI 光栅化），并受 `fwtool.py`、`camtool` / PMCA 工具链及 Sony 相机社区启发。
- **许可协议**：[MIT License](LICENSE)。`c-harness/` 衍生声明与上游协议见 [THIRD-PARTY.md](THIRD-PARTY.md)；Sony 官方固件需由用户自行提供，不包含在 Git 仓库中。
