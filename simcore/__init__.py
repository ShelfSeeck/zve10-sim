"""Multi-camera Sony QEMU simulator core package."""
from .cli import main
from .facade import SimController, SimFacade
from .gen_adapters import Gen1AstraAdapter, Gen2BionzXrAdapter, Gen3BionzXr2Adapter
from .http_api import FastHTTPServer, make_handler
from .qmp import QmpClient
from .resources import ResourceManager
from .target_base import (
    CameraTargetAdapter,
    CapturedFrame,
    DisplaySpec,
    FirmwareFault,
    PreflightResult,
    ResourceRequirement,
    TargetCapabilities,
    TargetManifest,
    UpstreamSpec,
)
from .targets import TargetRegistry

__all__ = [
    "CameraTargetAdapter",
    "CapturedFrame",
    "DisplaySpec",
    "FastHTTPServer",
    "FirmwareFault",
    "Gen1AstraAdapter",
    "Gen2BionzXrAdapter",
    "Gen3BionzXr2Adapter",
    "PreflightResult",
    "QmpClient",
    "ResourceManager",
    "ResourceRequirement",
    "SimController",
    "SimFacade",
    "TargetCapabilities",
    "TargetManifest",
    "TargetRegistry",
    "UpstreamSpec",
    "main",
    "make_handler",
]
