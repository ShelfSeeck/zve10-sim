#!/usr/bin/env python3
"""Backward-compatible thin wrapper for ZV-E10 simulator web server."""
from __future__ import annotations

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from simcore import FastHTTPServer, QmpClient, SimController, SimFacade, main, make_handler  # noqa: E402

__all__ = [
    "FastHTTPServer",
    "QmpClient",
    "SimController",
    "SimFacade",
    "main",
    "make_handler",
]

if __name__ == "__main__":
    raise SystemExit(main())
