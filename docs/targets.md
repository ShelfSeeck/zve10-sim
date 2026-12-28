# Multi-Camera Targets & External Resources

English | [简体中文](targets.zh-CN.md)

`zve10-sim` separates **repository-owned orchestration/harness code** from **external loadable resources** (upstream QEMU repos, kernels, DTBs, unpacked Sony firmware, and optional body photos).

## 1. Supported Sony Models

| ID | Model | Generation | SoC | Arch | Firmware | Upstream Repo | Aliases |
|---|---|---|---|---|---|---|---|
| `zve10` | Sony ZV-E10 | `gen1_astra` | CXD90045 | `armv7` | 2.03 | `zve10-qemu` | `zv-e10`, `ilce-zv-e10` |
| `a7m3` | Sony Alpha 7 III | `gen1_astra` | CXD90045 | `armv7` | 4.04 | `a7m3-qemu` | `ilce-7m3`, `a7iii` |
| `a7c` | Sony Alpha 7C | `gen1_astra` | CXD90045 | `armv7` | 2.03 | `a7c-qemu` | `ilce-7c` |
| `a7m4` | Sony Alpha 7 IV | `gen2_bionz_xr` | CXD90057 | `aarch64` | 6.02 | `a7m4-qemu` | `ilce-7m4`, `a7iv` |
| `fx30` | Sony FX30 | `gen2_bionz_xr` | CXD90057 | `aarch64` | 6.01 | `fx30-qemu` | `ilme-fx30` |
| `a7c2` | Sony Alpha 7C II | `gen2_bionz_xr` | CXD90057 | `aarch64` | 2.01 | `a7c2-qemu` | `ilce-7cm2`, `a7cii` |
| `a7cr` | Sony Alpha 7CR | `gen2_bionz_xr` | CXD90057 | `aarch64` | 2.01 | `a7cr-qemu` | `ilce-7cr` |
| `a7m5` | Sony Alpha 7 V | `gen3_bionz_xr2` | CXD90201 | `aarch64` | 2.00 | `a7v-qemu` | `a7v`, `ilce-7m5` |

## 2. Target Pack Layout (`targets/<id>/`)

Each camera target is a self-contained pack:

- `manifest.json`: Identity, display spec, upstream repo/markers, capabilities, QEMU machine/cmdline, input keycodes, capture sources, and required/optional resources.
- `body.json`: Declarative console layout (`silhouette` or optional photo, buttons, dials, switches, LCD viewport).
- `adapter.py`: Thin adapter factory returning a `Gen1AstraAdapter`, `Gen2BionzXrAdapter`, or `Gen3BionzXr2Adapter`.
- `harness/` (optional): Model-specific C profile headers such as `model_profile.h`.

Runtime state for non-`zve10` targets is isolated under `work/models/<id>/` (`nand/`, `qmp.sock`, `serial.sock`, `ram.shm`, `sd.img`). `zve10` preserves legacy `work/nand/` and `work/bin/` paths.

## 3. External Resource Resolution (7-Tier Priority)

`simcore/resources.py` resolves each target's upstream directory in strict order:

1. **Explicit CLI/API override** (`--upstream-dir`, `--qemu-bin`, `--kernel`, `--firmware`)
2. **Environment variable** (`<ID_UPPER>_QEMU_DIR`, e.g., `A7M4_QEMU_DIR`)
3. **Persistent config** (`external/resources.json`, see [examples/external-resources.example.json](../examples/external-resources.example.json))
4. **Shared upstreams directory** (`$SIM_UPSTREAMS_DIR/<repo>`)
5. **Repo external cache** (`external/upstreams/<repo>`)
6. **Submodule path** (`third_party/<repo>`)
7. **Sibling directory** (`../<repo>`)

## 4. Managing External Resources (`sim.py resources`)

```bash
# Inspect readiness across all discovered models
python3 sim.py doctor
python3 sim.py resources status --model a7m4

# Fetch an external upstream into external/upstreams/ (preview with --dry-run)
python3 sim.py resources fetch a7m4 --dry-run
python3 sim.py resources fetch a7m4

# Verify upstream marker files and git HEAD
python3 sim.py resources verify a7m4

# Bind custom local paths into external/resources.json
python3 sim.py resources bind a7m4 --upstream-dir /path/to/a7m4-qemu --qemu-bin /path/to/qemu-system-aarch64

# Detach a target cleanly (optionally remove external/upstreams/ and work/models/<id>/)
python3 sim.py resources detach a7m4 --remove-upstream --remove-work
```

## 5. External Target Packs

Load out-of-tree target packs without modifying `targets/` by passing `--target-dir /path/to/custom-targets` or setting `SIM_TARGET_DIRS=/path/a:/path/b`.
