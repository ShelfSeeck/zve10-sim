# Third-Party Notices & Attributions

Original code, scripts, and documentation in `zve10-sim` are licensed under the [MIT License](LICENSE). Third-party components and derived files retain their original licenses and copyrights as listed below.

## 1. Derived UI / Harness Sources (`c-harness/`)

Files in `c-harness/gen1_astra/` (and `c-harness/ui-observe-sim.c`) include components adapted or optimized from [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) (`source/ui/`):

- `c-harness/ui-observe-sim.c`
- `c-harness/gen1_astra/ui-gemini-backend.h`
- `c-harness/gen1_astra/ui-gemini-raster.h`
- `c-harness/gen1_astra/ui-headless.h`
- `c-harness/gen1_astra/ui-present.h`
- `c-harness/gen1_astra/ui-raster.h`
- `c-harness/gen1_astra/ui-slow-clear.h`

Upstream MIT License notice preserved from `chocotan/zve10-qemu`:

```text
MIT License

Copyright (c) 2026 chocotan

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 2. Upstream QEMU Repositories (`third_party/zve10-qemu` & External Upstreams)

- **`third_party/zve10-qemu`** is pinned as a Git submodule pointing to `https://github.com/chocotan/zve10-qemu.git`. Its components—including QEMU patches (GPL-2.0-or-later), Linux 3.0.27 patches, and compile-time included `source/ui/ui-lz77.h` (Dual BSD/GPL, Copyright 2006, 2007 Sony Corporation)—remain subject to their respective upstream licenses.
- **Additional model upstreams** (`a7m3-qemu`, `a7c-qemu`, `a7m4-qemu`, `fx30-qemu`, `a7c2-qemu`, `a7cr-qemu`, `a7v-qemu`) are optional external loadable repositories (cloned into `external/upstreams/` or bound via `external/resources.json`) and remain subject to their respective upstream licenses.

## 3. Firmware & Runtime Assets

- **Sony Firmware**: Official Sony camera firmware packages, unpacked rootfs images, kernel images, DTBs, and compiled QEMU binaries are **not** distributed in this repository and must be obtained by the user through official channels.
- **Console Photos & Backdrops**: `web/assets/zve10-top.png` and `web/assets/zve10-rear.png` are hardware reference photos used strictly as interactive control overlays for this non-commercial virtual testbed; other models render via procedural vector silhouettes (`web/js/camera_svg.js`) unless optional user-supplied photos are bound. `assets/backdrops/*.jpg` are synthetic/test backdrop images for live-view compositing.
