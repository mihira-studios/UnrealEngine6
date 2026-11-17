"""Select the nodes of a finding. Selection only; never edits the scene."""
from __future__ import annotations

from maya import cmds

from ..core.findings import Finding


def select_finding(finding: Finding) -> list[str]:
    """Select the finding's nodes that still exist. Returns the vanished paths (may be empty)."""
    existing = [n for n in finding.nodes if cmds.objExists(n)]
    vanished = [n for n in finding.nodes if n not in existing]
    if existing:
        cmds.select(existing, replace=True)
    else:
        cmds.select(clear=True)
    return vanished
