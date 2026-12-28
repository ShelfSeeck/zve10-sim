# 开发与维护指南

[English](development.md) | 简体中文

## 1. 整体架构概览

`zve10-sim` 在四个层次间保持清晰的无环依赖边界：

- **宿主机编排层（`simcore/`）**：
  - `SimFacade`（`facade.py`）协调 `TargetRegistry`、`ResourceManager`、三代适配器（`Gen1AstraAdapter`、`Gen2BionzXrAdapter`、`Gen3BionzXr2Adapter`）、`QemuProcess`、`QmpClient`、`StorageManager`、`FramePipeline`、`SerialBus`、`DeviceRpc` 与 `InputBridge`。
  - 生命周期采用两套独立序号：`self._op_seq` 守卫排队中的用户请求（`reload`、`reboot`、`factory_reset`、`power_off`），`self._gen` 专注标识 QEMU 与串口实例代次，避免在途重启误吞新请求。
  - `FramePipeline`（`capture.py`）采用策略回退链：`MmapFrameSource` / `FastShmFrameSource` / `HosdContainerSource` → `QmpPhysFrameSource` → `QmpPagesFrameSource` → `QmpScreendumpSource`。
  - `StorageManager`（`storage.py`）负责宿主机持久化目录（`zve10` 为 `work/nand/`，其余机型隔离在 `work/models/<id>/nand/`）、`put` 双写与关机前两阶段客体 tar 同步。
- **客体机底座（`c-harness/`）**：
  - 按世代分目录维护：`common/`（`sim_wire.h`、`sim_b64.h`、`sim_device_rpc.h`、`sim_shd.c`、`frame_dec.c`）、`gen1_astra/`、`gen2_bionz_xr/`、`gen3_bionz_xr2/`，以及宿主机 ASan+UBSan 测试 `tests/test_c_harness.c`。
  - 宿主机 C 加速库 `common/frame_dec.c` → `libmorton_dec.so`（RGBA4444 Morton 解码、FNV-1a 去重哈希与零分配 RGB24 合成）。
- **网页控制台（`web/`）**：
  - 零构建原生 ES 模块：`js/api.js`、`js/hardware_controls.js`、`js/body_renderer.js`、`js/camera_svg.js`、`js/input.js`、`js/monitor.js` 及 `app.js`。
- **外部 CLI 适配器（`bin/sim-cam.py`）**：
  - 零第三方依赖单文件工具，基于 `SimHttpClient` 与表驱动命令分发实现 `camtool` 接口。

## 2. 框架通用性与零插件耦合规范

1. **仅模拟通用索尼硬件与原厂固件接口**：仓库代码（`simcore/`、`c-harness/`、`targets/`、`web/`）只实现通用索尼相机硬件与官方固件接口（曝光、光学/对焦、闪光、白平衡、创意风格/图像配置、标准 `.cube` LUT、EXIF 拍摄，以及通用索尼 FSYS/ViewModel/Input/VDF 桩）。
2. **严禁引入第三方插件专属定制**：不得向本仓库合入任何第三方插件的私有 SHM 协议、魔数、插件专属界面徽章/开关或硬编码插件内存补丁签名。
3. **黑盒外部测试边界**：外部插件仅在运行时通过 `--plugin`、`--sd-overlay`、`--fs-overlay` 挂载。测试中如发现失败，仅允许补充缺失的通用索尼固件/硬件接口，严禁针对特定插件编写绕过或专用钩子；若通用接口已完备，剩余失败按插件侧缺陷处理。
4. **仓库与外部资源边界**：严禁提交固件镜像、第三方二进制、硬编码本机路径或外部私有仓库引用。

## 3. 客体进程注入与隔离原则

明确客体机内的注入边界，能避开绝大多数底层死锁：

1. **唯一需要注入的目标进程是 `im.elf`**：
   - `/init` 携带 `libuiobserve-sim.so` 与 `libsim-temp-stub.so` 启动原厂 `/usr/bin/bootin.elf 'target=qemu ' amode=normal`；
   - `bootin.elf` 读取 `/setting/mode/dmode` 与 `/setting/mode/preload`，调用 `putenv("LD_PRELOAD=...")` 并 `execve` 拉起 `im.elf`；
   - `gen1_astra/ui-observe-gen1.c` 拦截 `putenv`/`setenv`，确保 `libuiobserve-sim.so` 居首、`libsim-temp-stub.so` 居尾，同时完整保留中间的外部插件列表。
2. **严禁向 `/usr/bin/sim-shd` 或 shell 子命令注入 `LD_PRELOAD`**：
   - 在多线程 `im.elf`（尤其同时预加载 `libmcheckb.so` 时）直接调用 `fork()` 容易触发 malloc/pthread 锁死锁；
   - `/init` 在拉起 `/usr/bin/sim-shd` 前显式 `unset LD_PRELOAD`，`sim_device_rpc.h` 通过 `/tmp/.sim_shd.sock` 委托执行命令；
   - `sim-shd` 同时在 `/tmp/.sim_bin` 提供内置 `pidof` 与 `ps`，直接按数字遍历 `/proc/<pid>/status`（零 `getdents64("/proc")` 调用），避开索尼预编译 3.0.27 内核的 `PROC_STALE` 空指针 Oops 与串口 `Exception>` 冻结。
3. **关键固件 IPC 与串口防护**：
   - `open`/`open64` 拦截对 `/dev/ttyAM0` 返回 `EBUSY`，防止原厂 `libosal_ulogio.so` 与 `sim_transport_main`（走 `SYS_open`）争抢串口；
   - `cam_sim.h` 拦截 `VdfCh::getPanelOut` 与 `DataflowInfraCh::sndRcvAsyncDataflowMsg`，`gen1_astra/ui-observe-gen1.c` 立即释放 VDF DSP 队列 `0x0059000e` 上的消息，彻底解决关闭 `MENU` 时的 UI 线程死锁与 `vpool` 耗尽。

## 4. 分模块改动与验证闭环

| 改动模块 | 编译 / 检查命令 | 验证方式 |
|---|---|---|
| `c-harness/*` | `make build [MODEL=<id>]` + `make test-c` | 确认 0 warning 且产物 `ABI OK`；`make test-c` 运行宿主机 ASan+UBSan 测试（`tests/test_c_harness.c`）。 |
| `simcore/*`、`scripts/*`、`bin/sim-cam.py`、`targets/*` | 无需编译 | 运行 `make test`（串联 `test-c`、`py_compile`、`test_simcore.py`、`test_sim_cam.py`、`test_targets.py`、`test_resources.py`）。 |
| `web/*` | 无需构建（直接刷新浏览器） | 运行 `make test`（已自动串联 `node --check web/app.js web/js/*.js` 与 `node tests/test_web_input.mjs`）。 |
| 提交前总检 | `make build && make test` | 涉及 C 底座、打包脚本、存储或启动路径改动时，再跑一遍 `make test-e2e`。 |

### 扩展硬件按钮框架（`web/js/`）

所有实体机身控件都抽象在 `web/js/hardware_controls.js`：

- `KeyTransport`：每键码串行 FIFO 链、多输入源（指针 + 键盘）引用计数，以及 `25 ms` 最短按住保底；
- 5 类标准控件：`MomentarySwitch`、`RockerSwitch`、`RotaryDial`（`linear` 横滑 / `radial` 径向带 8 px 圆心死区）、`SlideToggle`、`TouchPanel`；
- `HardwareInputController`：统一注册并在 `window.blur` / `document.visibilitychange` 时一次性释放全部状态。

新增机身按键或旋钮时，只需在 `web/index.html` 放置热区，并在 `web/js/input.js` 中通过 `controller.register(...)` 声明式接入，不要在外部散落独立的指针状态变量。

## 5. 升级 `third_party/zve10-qemu` Submodule

```bash
git -C third_party/zve10-qemu fetch origin
git -C third_party/zve10-qemu checkout <新版本提交>
# 如上游更新了内核、QEMU 或固件解包流程，先在 third_party/zve10-qemu 内重建 work/ 产物，再验证：
make build && make test && make test-e2e
git add third_party/zve10-qemu
```

`third_party/zve10-qemu/work/` 被上游 `.gitignore` 忽略，升级后确认 `git -C third_party/zve10-qemu status -s` 为空即可。

## 6. 常见问题排查

- **`verify_guest_abi.py` 报错 `forbidden GLIBC versions`**：当前 `ARM_CC` 引入了高于 `GLIBC_2.11` 的符号，请切换为兼容 GLIBC 2.11 的 ARMv7 软浮点工具链。
- **找不到 `qemu-system-arm` 或 `Image`**：确认已在 `third_party/zve10-qemu/work/` 完成首次构建，或显式设置 `ZVE10_QEMU_DIR`。
- **8750 端口被占用**：停止残留的 `sim.py` / `qemu-system-arm` 进程，或使用 `--port <端口>` 指定其他端口。
- **改完 `web/` 浏览器样式或脚本没生效**：强制刷新即可，`/js/*.js`、`/app.js` 与 `/style.css` 默认返回 `Cache-Control: no-cache`。
- **排查启动异常**：优先查看 `work/qemu-stderr.log` 以及网页日志抽屉（`/api/logs`）。

## 7. 权威技术参考

- **QEMU 监控协议（QMP）**：[QEMU QMP Reference Manual](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
- **QEMU ARM 系统仿真文档**：[QEMU ARM Target Documentation](https://www.qemu.org/docs/master/system/target-arm.html)
- **ARM 32 位 EABI 与调用约定**：[ARM ABI Specifications（`ARM-software/abi-aa`，AAPCS32）](https://github.com/ARM-software/abi-aa)
- **Linux `/proc/<pid>/pagemap` 页表接口**：[Linux Kernel Documentation — Examining Process Page Tables](https://www.kernel.org/doc/html/latest/admin-guide/mm/pagemap.html)
- **浏览器指针捕获与触控事件模型**：[MDN Web Docs — Pointer Events](https://developer.mozilla.org/en-US/docs/Web/API/Pointer_events)
- **上游 QEMU 机型与固件基座**：[`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu)
