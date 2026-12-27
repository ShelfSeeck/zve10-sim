#!/usr/bin/env python3
"""Top-level CLI launcher for ZV-E10 Interactive QEMU Simulator."""
from __future__ import annotations

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore.cli import main  # noqa: E402

if __name__ == "__main__":
    argv = sys.argv[1:]
    if argv and argv[0] == "web":
        argv = argv[1:]
    raise SystemExit(main(argv))
