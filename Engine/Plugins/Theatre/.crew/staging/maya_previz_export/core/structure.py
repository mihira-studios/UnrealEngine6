"""The fixed Maya scene structure every export must match.

    |world / |<scope> (scene name) / one of each role group: chr, prp, fol, env, cameras

Every asset is a direct child of its role group. Maya long paths use '|' separators.
"""
from __future__ import annotations

WORLD = "world"
ROLES: tuple[str, ...] = ("chr", "prp", "fol", "env", "cameras")  # ordered


def world_path() -> str:
    return "|" + WORLD


def scope_path(scope: str) -> str:
    return f"{world_path()}|{scope}"


def role_path(scope: str, role: str) -> str:
    if role not in ROLES:
        raise ValueError(f"unknown role {role!r}; expected one of {ROLES}")
    return f"{scope_path(scope)}|{role}"


def short_name(path: str) -> str:
    """Last segment of a Maya long path."""
    return path.rsplit("|", 1)[-1]
