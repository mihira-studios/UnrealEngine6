"""Persist the export context on a network node in the scene (travels with the .ma/.mb)."""
from __future__ import annotations

from maya import cmds

NODE_NAME = "theatrePrevizExportContext"
SCHEMA = "1"
_FIELDS = ("project", "scope", "container", "target")


def _ensure_attr(attr: str) -> None:
    if not cmds.attributeQuery(attr, node=NODE_NAME, exists=True):
        cmds.addAttr(NODE_NAME, longName=attr, dataType="string")


def store(project: str, scope: str, container: str | None, target: str) -> None:
    if not cmds.objExists(NODE_NAME):
        cmds.createNode("network", name=NODE_NAME, skipSelect=True)
    values = {"project": project, "scope": scope, "container": container or "", "target": target,
              "schema": SCHEMA}
    for attr, val in values.items():
        _ensure_attr(attr)
        cmds.setAttr(f"{NODE_NAME}.{attr}", val, type="string")


def read() -> dict[str, str | None] | None:
    """Stored context, or None if no node. Empty strings come back as None; includes 'schema'."""
    if not cmds.objExists(NODE_NAME):
        return None
    out: dict[str, str | None] = {}
    for attr in _FIELDS + ("schema",):
        if cmds.attributeQuery(attr, node=NODE_NAME, exists=True):
            out[attr] = cmds.getAttr(f"{NODE_NAME}.{attr}") or None
        else:
            out[attr] = None
    return out


def clear() -> bool:
    """Delete the context node (the tool's own node). Returns whether one existed."""
    if cmds.objExists(NODE_NAME):
        cmds.delete(NODE_NAME)
        return True
    return False
