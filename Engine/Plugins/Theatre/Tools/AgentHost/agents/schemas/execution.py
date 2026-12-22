from __future__ import annotations

from enum import Enum
from typing import Any

from pydantic import BaseModel, Field


class ExecutionStatus(str, Enum):
    SUCCESS = "success"
    FAILED = "failed"
    SKIPPED = "skipped"


class ErrorKind(str, Enum):
    ALLOWLIST_VIOLATION = "allowlist_violation"
    CAPABILITY_GAP = "capability_gap"
    BRIDGE_ERROR = "bridge_error"
    VALIDATION_ERROR = "validation_error"
    DEPENDENCY_SKIP = "dependency_skip"
    TIMEOUT = "timeout"
    UNKNOWN = "unknown"


class ExecutionResult(BaseModel):
    action_id: str
    tool_name: str
    status: ExecutionStatus
    result: Any = None
    error_kind: ErrorKind | None = None
    error: str | None = None


class ExecutionSummary(BaseModel):
    agent: str
    total: int
    succeeded: int
    failed: int
    skipped: int
    failure_boundary: str | None = None
    results: list[ExecutionResult] = Field(default_factory=list)


class AllowlistViolation(BaseModel):
    action_id: str
    tool_name: str
    reason: str


class ValidationResult(BaseModel):
    valid: bool
    violations: list[AllowlistViolation] = Field(default_factory=list)
