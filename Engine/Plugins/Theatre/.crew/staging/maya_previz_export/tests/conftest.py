"""Makes the package importable as `maya_previz_export` without editing sys.path by hand.

Computed relative to this file, so the staging directory can be moved anywhere.
"""
import sys
from pathlib import Path

_PKG_PARENT = str(Path(__file__).resolve().parents[2])
if _PKG_PARENT not in sys.path:
    sys.path.insert(0, _PKG_PARENT)
