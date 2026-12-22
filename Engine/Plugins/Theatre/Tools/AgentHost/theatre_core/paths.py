"""
Single source of truth for Theatre memory paths and stage slugs.

Resolution priority for the memory root:
  1. $PROJECTS_ROOT_DIR/$MVL_PROJECT/.theatre/memory  (both env vars set)
  2. $THEATRE_MEMORY_ROOT                             (explicit override)
  3. <cwd>/.theatre/memory                            (dev fallback)

All subsystems (scenes, skills, episodes, observer, vectors) share this root.
"""

from __future__ import annotations

import os
import re
from pathlib import Path


def slug_stage(stage_path: str) -> str:
    """Filesystem slug for a stage_path.

    Lowercase; runs of non-alphanumerics collapsed to a single '_'; no leading
    or trailing '_'. Empty or '/'-only input becomes 'default' so files always
    have a name.
    """
    s = stage_path.lower().strip("/")
    s = re.sub(r"[^a-z0-9]+", "_", s).strip("_")
    return s or "default"


def _drive_root(p: str) -> str:
    """Windows: bare 'T:' is drive-relative (cwd on T:), NOT the drive root.
    Append a separator so `Path('T:') / 'bb3'` yields `T:\\bb3` instead of `T:bb3`.
    """
    if len(p) == 2 and p[1] == ":" and p[0].isalpha():
        return p + "/"
    return p


def memory_root() -> Path:
    # Explicit override wins. Tests and dev sessions can point at any path.
    explicit = os.environ.get("THEATRE_MEMORY_ROOT")
    if explicit:
        return Path(_drive_root(explicit))

    # Per-project anchor. Defaults to T:/bb3 when the env doesn't supply them.
    projects_root = "T:/" # os.environ.get("PROJECTS_ROOT_DIR", "T:/")
    mvl_project = os.environ.get("MVL_PROJECT", "bb3")
    if projects_root and mvl_project:
        return Path(_drive_root(projects_root)) / mvl_project / ".theatre" / "memory"

    # Last-ditch fallback for environments without any of the above.
    return Path(".theatre") / "memory"


def scenes_root() -> Path:
    return memory_root() / "scenes"


def skills_root() -> Path:
    return memory_root() / "skills"


def episodes_root() -> Path:
    return memory_root() / "episodes"


def observer_root() -> Path:
    return memory_root() / "observer"


def vectors_root() -> Path:
    return memory_root() / "vectors"


def scene_file(stage_path: str) -> Path:
    return scenes_root() / f"{slug_stage(stage_path)}.msgpack"
