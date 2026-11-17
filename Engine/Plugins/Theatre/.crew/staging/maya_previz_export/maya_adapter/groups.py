"""Create the missing |world|<scope>|<role> groups. Touches nothing else.

Never moves, renames, regroups or deletes artist nodes. The whole operation is pre-flighted before
the first node is created; creation is one undo chunk, and if creation itself fails the nodes THIS
call created are removed again.
"""
from __future__ import annotations

from maya import cmds

from ..core import structure
from ..core.checker import USD_SAFE_NAME


class GroupCreationError(RuntimeError):
    """Pre-flight or creation refused; nothing is left created."""


def _is_plain_group(path: str) -> bool:
    if cmds.nodeType(path) != "transform":
        return False
    return not (cmds.listRelatives(path, shapes=True, fullPath=True) or [])


def _targets(scope: str) -> list[tuple[str | None, str, str]]:
    """(parent path or None, short name, full path) top-down."""
    out: list[tuple[str | None, str, str]] = [(None, structure.WORLD, structure.world_path()),
                                              (structure.world_path(), scope, structure.scope_path(scope))]
    out.extend((structure.scope_path(scope), r, structure.role_path(scope, r)) for r in structure.ROLES)
    return out


def create_role_groups(scope: str) -> list[str]:
    if not USD_SAFE_NAME.fullmatch(scope or ""):
        raise GroupCreationError(f"scope name {scope!r} is not USD-safe (^[A-Za-z_][A-Za-z0-9_]*$)")
    targets = _targets(scope)

    # --- pre-flight: decide everything before touching the scene
    for _, _, path in targets:
        if cmds.objExists(path) and not _is_plain_group(path):
            raise GroupCreationError(f"{path} exists and is not a plain transform group; nothing created")
    world = structure.world_path()
    if cmds.objExists(world):
        others = [c for c in (cmds.listRelatives(world, children=True, fullPath=True) or [])
                  if c != structure.scope_path(scope)]
        if others:
            raise GroupCreationError(
                f"{world} already has another child ({', '.join(sorted(others))}); "
                "creating this scope would make a second scope. Nothing created")

    created: list[str] = []
    cmds.undoInfo(openChunk=True, chunkName="createPrevizRoleGroups")
    try:
        try:
            for parent, name, path in targets:
                if cmds.objExists(path):
                    continue
                kwargs = {"name": name, "skipSelect": True}
                if parent is not None:
                    kwargs["parent"] = parent
                made = cmds.createNode("transform", **kwargs)
                full = ((parent or "") + "|" + made.rsplit("|", 1)[-1])
                if full != path:
                    # e.g. a non-DAG node already owns the name and Maya auto-renamed ours
                    created.append(full)
                    raise GroupCreationError(f"expected to create {path} but Maya created {full}")
                created.append(path)
        except Exception:
            for p in reversed(created):  # only nodes this call made
                if cmds.objExists(p):
                    cmds.delete(p)
            raise
    finally:
        cmds.undoInfo(closeChunk=True)
    return created
