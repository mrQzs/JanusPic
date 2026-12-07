"""Core data models and host detection for JanusPic cross-platform E2E suite."""

from __future__ import annotations

from dataclasses import dataclass, field
from enum import Enum
from pathlib import Path
import platform
import sys
from typing import Any, Callable, Dict, Optional, Tuple


HARMONY_DEVICE_VERIFIED: bool = False
HARMONY_CAVEAT_TEXT: str = (
    "HarmonyOS Desktop (F14/S11 & .hap S12) is verified via static source, "
    "JSON5/CMake/ArkTS/N-API config, and boundary checks only; NOT verified "
    "on real HarmonyOS hardware or emulator."
)

VALID_FEATURES: Tuple[str, ...] = tuple(f"F{i:02d}" for i in range(1, 16))

VALID_ENV_TARGETS: Tuple[str, ...] = (
    "current",
    "repo-static",
    "windows",
    "linux",
    "macos-x64",
    "macos-arm64",
    "harmony-static",
    "all",
)

STATIC_ENV_SCOPES: Tuple[str, ...] = ("repo-static", "harmony-static")
RUNTIME_ENV_SCOPES: Tuple[str, ...] = ("windows", "linux", "macos-x64", "macos-arm64")


class TestStatus(str, Enum):
    PASS = "PASS"
    FAIL = "FAIL"
    NOT_APPLICABLE_ON_HOST = "NOT_APPLICABLE_ON_HOST"


@dataclass
class CaseResult:
    case_id: str
    tier: int
    feature_id: str
    title: str
    env_scope: str
    channel: str
    status: TestStatus
    message: str
    duration_ms: float = 0.0
    details: Dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> Dict[str, Any]:
        return {
            "case_id": self.case_id,
            "tier": self.tier,
            "feature_id": self.feature_id,
            "title": self.title,
            "env_scope": self.env_scope,
            "channel": self.channel,
            "status": self.status.value,
            "message": self.message,
            "duration_ms": round(self.duration_ms, 2),
            "details": self.details,
        }


@dataclass
class RunContext:
    repo_root: Path
    build_dir: Optional[Path]
    target_env: str
    host_env: str
    strict: bool
    temp_root: Path
    remote_repo_dir: Optional[str] = None
    extra: Dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class TestCaseSpec:
    case_id: str
    tier: int
    feature_id: str
    title: str
    env_scopes: Tuple[str, ...]
    channel: str
    description: str
    expected_oracle: str
    check_fn: Callable[[RunContext, "TestCaseSpec"], CaseResult]
    metadata: Dict[str, Any] = field(default_factory=dict)


def detect_host_env() -> str:
    """Return canonical E2E environment identifier for the current OS/arch."""
    if sys.platform.startswith("win"):
        return "windows"
    if sys.platform == "darwin":
        machine = platform.machine().lower()
        if machine in ("arm64", "aarch64"):
            return "macos-arm64"
        return "macos-x64"
    return "linux"


def make_result(
    spec: TestCaseSpec,
    status: TestStatus,
    message: str,
    duration_ms: float = 0.0,
    details: Optional[Dict[str, Any]] = None,
    env_scope_override: Optional[str] = None,
) -> CaseResult:
    return CaseResult(
        case_id=spec.case_id,
        tier=spec.tier,
        feature_id=spec.feature_id,
        title=spec.title,
        env_scope=env_scope_override or ",".join(spec.env_scopes),
        channel=spec.channel,
        status=status,
        message=message,
        duration_ms=duration_ms,
        details=dict(details or {}),
    )
