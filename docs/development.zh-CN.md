# 开发与维护指南

[English](development.md) | 简体中文

## 1. 整体架构概览

`zve10-sim` 在四个层次间保持清晰的无环依赖边界：

- **宿主机编排层（`simcore/`）**：
  - `SimFacade`（`facade.py`）作为外观门面，协调 `QemuProcess`、`QmpClient`、`StorageManager`、`FramePipeline`、`SerialBus`、`DeviceRpc` 与 `InputBridge`。
  - 生命周期采用两套独立序号：`self._op_seq` 守卫排队中的用户请求（`reload`、`reboot`、`factory_reset`、`power_off`），`self._gen` 专注标识 QEMU 与串口实例代次，避免在途重启误吞新请求。
  - `FramePipeline`（`capture.py`）采用策略回退链：零拷贝 `MmapFrameSource`（`/dev/shm/zve10_sim_ram.bin`）→ `QmpPhysFrameSource` → `QmpPagesFrameSource`。
  - `StorageManager`（`storage.py`）统一负责宿主机持久化目录（`work/nand/{setting,log,sd}`）、`put` 双写（`sync_file_to_nand`）以及关机/重启前的两阶段客体 tar 同步（`sync_from_guest`）。
- **客体机底座（`c-harness/`）**：
  - 单翻译单元模块头文件（`sim_wire.h` → `sim_b64.h` → `cam_sim.h` → `sim_input.h` → `sim_device_rpc.h` → `sim_capture.h` → `sim_transport.h`）编译为 `libuiobserve-sim.so`。
  - 独立守护进程 `sim_shd.c` → `/usr/bin/sim-shd`。
  - 宿主机 C 加速库 `morton_dec.c` → `libmorton_dec.so`（RGBA4444 Morton 解码、FNV-1a 去重哈希与零分配 RGB24 合成）。
- **网页控制台（`web/`）**：
  - 零构建原生 ES 模块：`js/api.js`、`js/hardware_controls.js`（可复用硬件输入框架）、`js/input.js`（ZV-E10 声明式机身绑定）、`js/monitor.js`（状态轮询与流自愈）及 `app.js`。
- **外部 CLI 适配器（`bin/sim-cam.py`）**：
  - 零第三方依赖单文件工具，基于 `SimHttpClient` 与表驱动命令分发实现 `camtool` 接口。

## 2. 客体进程注入与隔离原则

明确客体机内的注入边界，能避开绝大多数底层死锁：

1. **唯一需要注入的目标进程是 `im.elf`**：
   - `/init` 携带 `libuiobserve-sim.so` 与 `libsim-temp-stub.so` 启动原厂 `/usr/bin/bootin.elf 'target=qemu ' amode=normal`；
   - `bootin.elf` 读取 `/setting/mode/dmode` 与 `/setting/mode/preload`，调用 `putenv("LD_PRELOAD=...")` 并 `execve` 拉起 `im.elf`；
   - `ui-observe-sim.c` 拦截 `putenv`/`setenv`，确保 `libuiobserve-sim.so` 居首、`libsim-temp-stub.so` 居尾，同时完整保留中间的外部插件列表。
2. **严禁向 `/usr/bin/sim-shd` 或 shell 子命令注入 `LD_PRELOAD`**：
   - 在多线程 `im.elf`（尤其同时预加载 `libmcheckb.so` 时）直接调用 `fork()` 容易触发 malloc/pthread 锁死锁；
   - `/init` 在拉起 `/usr/bin/sim-shd` 前显式 `unset LD_PRELOAD`，`sim_device_rpc.h` 通过 `/tmp/.sim_shd.sock` 委托执行命令；
   - `sim-shd` 同时在 `/tmp/.sim_bin` 提供内置 `pidof` 与 `ps`，直接按数字遍历 `/proc/<pid>/status`（零 `getdents64("/proc")` 调用），避开索尼预编译 3.0.27 内核的 `PROC_STALE` 空指针 Oops 与串口 `Exception>` 冻结。
3. **关键固件 IPC 与串口防护**：
   - `open`/`open64` 拦截对 `/dev/ttyAM0` 返回 `EBUSY`，防止原厂 `libosal_ulogio.so` 与 `sim_transport_main`（走 `SYS_open`）争抢串口；
   - `cam_sim.h` 拦截 `VdfCh::getPanelOut` 与 `DataflowInfraCh::sndRcvAsyncDataflowMsg`，`ui-observe-sim.c` 立即释放 VDF DSP 队列 `0x0059000e` 上的消息，彻底解决关闭 `MENU` 时的 UI 线程死锁与 `vpool` 耗尽。

## 3. 分模块改动与验证闭环

| 改动模块 | 编译 / 检查命令 | 验证方式 |
|---|---|---|
| `c-harness/*` | `make build`（自动运行 `make -C c-harness` 与 `verify_arm_abi.py`） | 确认 0 warning 且 3 个 ARM 产物全为 `ABI OK`；修改独立 C 工具（如 `sim_shd.c`、`sim_b64.h`）建议顺手跑宿主机 ASan+UBSan；合并前跑 `make test-e2e`。 |
| `simcore/*`、`scripts/*`、`bin/sim-cam.py` | 无需编译 | 运行 `make test`（覆盖 `py_compile`、`tests/test_simcore.py` 与 `tests/test_sim_cam.py`）。 |
| `web/*` | 无需构建（直接刷新浏览器） | 运行 `make test`（已自动串联 `node --check web/app.js web/js/*.js` 与 `node tests/test_web_input.mjs`）。 |
| 提交前总检 | `make build && make test` | 涉及 C 底座、打包脚本、存储或启动路径改动时，再跑一遍 `make test-e2e`。 |

### 扩展硬件按钮框架（`web/js/`）

所有实体机身控件都抽象在 `web/js/hardware_controls.js`：

- `KeyTransport`：每键码串行 FIFO 链、多输入源（指针 + 键盘）引用计数，以及 `25 ms` 最短按住保底；
- 5 类标准控件：`MomentarySwitch`、`RockerSwitch`、`RotaryDial`（`linear` 横滑 / `radial` 径向带 8 px 圆心死区）、`SlideToggle`、`TouchPanel`；
- `HardwareInputController`：统一注册并在 `window.blur` / `document.visibilitychange` 时一次性释放全部状态。

新增机身按键或旋钮时，只需在 `web/index.html` 放置热区，并在 `web/js/input.js` 中通过 `controller.register(...)` 声明式接入，不要在外部散落独立的指针状态变量。

## 4. 升级 `third_party/zve10-qemu` Submodule

```bash
git -C third_party/zve10-qemu fetch origin
git -C third_party/zve10-qemu checkout <新版本提交>
# 如上游更新了内核、QEMU 或固件解包流程，先在 third_party/zve10-qemu 内重建 work/ 产物，再验证：
make build && make test && make test-e2e
git add third_party/zve10-qemu
```

`third_party/zve10-qemu/work/` 被上游 `.gitignore` 忽略，升级后确认 `git -C third_party/zve10-qemu status -s` 为空即可。

## 5. 常见问题排查

- **`verify_arm_abi.py` 报错 `forbidden GLIBC versions`**：当前 `ARM_CC` 引入了高于 `GLIBC_2.11` 的符号，请切换为兼容 GLIBC 2.11 的 ARMv7 软浮点工具链。
- **找不到 `qemu-system-arm` 或 `Image`**：确认已在 `third_party/zve10-qemu/work/` 完成首次构建，或显式设置 `ZVE10_QEMU_DIR`。
- **8750 端口被占用**：停止残留的 `sim.py` / `qemu-system-arm` 进程，或使用 `--port <端口>` 指定其他端口。
- **改完 `web/` 浏览器样式或脚本没生效**：强制刷新即可，`/js/*.js`、`/app.js` 与 `/style.css` 默认返回 `Cache-Control: no-cache`。
- **排查启动异常**：优先查看 `work/qemu-stderr.log` 以及网页日志抽屉（`/api/logs`）。

## 6. 权威技术参考

- **QEMU 监控协议（QMP）**：[QEMU QMP Reference Manual](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
- **QEMU ARM 系统仿真文档**：[QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **ARM 32 位 EABI 与调用约定**：[ARM ABI Specifications（`ARM-software/abi-aa`，AAPCS32）](https://github.com/ARM-software/abi-aa)
- **Linux `/proc/<pid>/pagemap` 页表接口**：[Linux Kernel Documentation — Examining Process Page Tables](https://www.kernel.org/doc/html/latest/admin-guide/mm/pagemap.html)
- **浏览器指针捕获与触控事件模型**：[MDN Web Docs — Pointer Events](https://developer.mozilla.org/en-US/docs/Web/API/Pointer_events)
- **上游 QEMU 机型与固件基座**：[`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
