# Third-Party Notices & Attributions

Original code, scripts, and documentation in `zve10-sim` are licensed under the [MIT License](LICENSE). Third-party components and derived files retain their original licenses and copyrights as listed below.

## 1. Derived UI / Harness Sources (`c-harness/`)

The following files in `c-harness/` are adapted or optimized from [`chocotan/zve10-qemu`](https://github.com/chocotan/zve10-qemu) (`source/ui/`):

- `c-harness/ui-observe-sim.c`
- `c-harness/ui-gemini-backend.h`
- `c-harness/ui-gemini-raster.h`
- `c-harness/ui-headless.h`
- `c-harness/ui-present.h`
- `c-harness/ui-raster.h`
- `c-harness/ui-slow-clear.h`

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

## 2. Upstream Submodule & Compile-Time Headers (`third_party/zve10-qemu`)

`third_party/zve10-qemu` is pinned as a Git submodule pointing to `https://github.com/chocotan/zve10-qemu.git`. Its components—including QEMU 11.1.2 patches (GPL-2.0-or-later), Linux 3.0.27 patches, and compile-time included `source/ui/ui-lz77.h` (Dual BSD/GPL, Copyright 2006, 2007 Sony Corporation)—remain subject to their respective upstream licenses. See `third_party/zve10-qemu/THIRD-PARTY.md`.

## 3. Firmware & Runtime Assets

- **Sony Firmware**: Official Sony ZV-E10 firmware packages (`Update_ZVE10V203.dmg`), unpacked rootfs images, kernel images, and compiled QEMU binaries are **not** distributed in this repository and must be obtained by the user through official channels.
- **Console Photos & Backdrops**: `web/assets/zve10-top.png` and `web/assets/zve10-rear.png` are straight-on hardware reference photos used strictly as interactive control overlays for this non-commercial virtual testbed; `assets/backdrops/*.jpg` are synthetic/test backdrop images for live-view compositing.
