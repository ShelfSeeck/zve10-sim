# 多机型目标包与外部资源管理

[English](targets.md) | 简体中文

`zve10-sim` 严格分离**仓库代码**与**外部可加载资源**（上游 QEMU 仓库、内核镜像、设备树 DTB、解包固件与可选机身照片）。

## 1. 支持的 Sony 机型

| ID | 机型 | 世代 | SoC | 架构 | 固件版本 | 上游仓库 | 别名 |
|---|---|---|---|---|---|---|---|
| `zve10` | Sony ZV-E10 | `gen1_astra` | CXD90045 | `armv7` | 2.03 | `zve10-qemu` | `zv-e10`, `ilce-zv-e10` |
| `a7m3` | Sony Alpha 7 III | `gen1_astra` | CXD90045 | `armv7` | 4.04 | `a7m3-qemu` | `ilce-7m3`, `a7iii` |
| `a7c` | Sony Alpha 7C | `gen1_astra` | CXD90045 | `armv7` | 2.03 | `a7c-qemu` | `ilce-7c` |
| `a7m4` | Sony Alpha 7 IV | `gen2_bionz_xr` | CXD90057 | `aarch64` | 6.02 | `a7m4-qemu` | `ilce-7m4`, `a7iv` |
| `fx30` | Sony FX30 | `gen2_bionz_xr` | CXD90057 | `aarch64` | 6.01 | `fx30-qemu` | `ilme-fx30` |
| `a7c2` | Sony Alpha 7C II | `gen2_bionz_xr` | CXD90057 | `aarch64` | 2.01 | `a7c2-qemu` | `ilce-7cm2`, `a7cii` |
| `a7cr` | Sony Alpha 7CR | `gen2_bionz_xr` | CXD90057 | `aarch64` | 2.01 | `a7cr-qemu` | `ilce-7cr` |
| `a7m5` | Sony Alpha 7 V | `gen3_bionz_xr2` | CXD90201 | `aarch64` | 2.00 | `a7v-qemu` | `a7v`, `ilce-7m5` |

## 2. 目标包目录结构（`targets/<id>/`）

每个机型均为独立自包含目录：

- `manifest.json`：机型标识、显示规格、上游仓库与标记文件、能力开关、QEMU 参数、键码映射、帧源与资源清单。
- `body.json`：声明式机身布局（矢量轮廓或照片、按键、拨轮、拨杆、LCD 视口）。
- `adapter.py`：轻量适配器工厂，返回 `Gen1AstraAdapter`、`Gen2BionzXrAdapter` 或 `Gen3BionzXr2Adapter`。
- `harness/`（可选）：机型专属 C 配置文件（如 `model_profile.h`）。

非 `zve10` 机型的运行时文件全部隔离在 `work/models/<id>/`（`nand/`、`qmp.sock`、`serial.sock`、`ram.shm`、`sd.img`），`zve10` 保留原有 `work/nand/` 与 `work/bin/` 路径以保持向后兼容。

## 3. 外部资源解析（7 级优先级）

`simcore/resources.py` 按严格顺序解析上游仓库目录：

1. **显式 CLI / API 覆盖**（`--upstream-dir`、`--qemu-bin`、`--kernel`、`--firmware`）
2. **环境变量**（`<ID_UPPER>_QEMU_DIR`，如 `A7M4_QEMU_DIR`）
3. **持久化配置**（`external/resources.json`，参考 [examples/external-resources.example.json](../examples/external-resources.example.json)）
4. **共享上游目录**（`$SIM_UPSTREAMS_DIR/<repo>`）
5. **仓库外部缓存**（`external/upstreams/<repo>`）
6. **子模块路径**（`third_party/<repo>`）
7. **同级目录**（`../<repo>`）

## 4. 外部资源管理（`sim.py resources`）

```bash
# 检查所有已发现机型的就绪状态
python3 sim.py doctor
python3 sim.py resources status --model a7m4

# 拉取上游仓库到 external/upstreams/（可用 --dry-run 预览命令）
python3 sim.py resources fetch a7m4 --dry-run
python3 sim.py resources fetch a7m4

# 校验上游标记文件与 git HEAD
python3 sim.py resources verify a7m4

# 绑定自定义本地路径到 external/resources.json
python3 sim.py resources bind a7m4 --upstream-dir /path/to/a7m4-qemu --qemu-bin /path/to/qemu-system-aarch64

# 干净解绑目标资源（可选删除 external/upstreams/ 与 work/models/<id>/）
python3 sim.py resources detach a7m4 --remove-upstream --remove-work
```

## 5. 加载外部目标包

无需修改仓库内的 `targets/`，可通过 `--target-dir /path/to/custom-targets` 或环境变量 `SIM_TARGET_DIRS=/path/a:/path/b` 加载外部目标包。
