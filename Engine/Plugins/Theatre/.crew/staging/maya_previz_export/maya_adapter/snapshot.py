"""Build a core SceneSnapshot from the open Maya scene. Read-only."""
from __future__ import annotations

from maya import cmds

from ..core.scene_model import SceneNode, SceneSnapshot


MATRIX_LINEAR_UNIT = "cm"


def _shapes(node: str) -> list[str]:
    return cmds.listRelatives(node, shapes=True, fullPath=True, noIntermediate=True) or []


def _is_startup_camera(shapes: list[str]) -> bool:
    for s in shapes:
        if cmds.nodeType(s) == "camera" and cmds.camera(s, q=True, startupCamera=True):
            return True
    return False


def _instance_count(node: str, shapes: list[str]) -> int:
    counts = [len(cmds.listRelatives(node, allParents=True, fullPath=True) or [])]
    counts.extend(len(cmds.listRelatives(s, allParents=True, fullPath=True) or []) for s in shapes)
    return max(1, *counts)


def build_snapshot() -> SceneSnapshot:
    paths = cmds.ls(dag=True, long=True, type="transform") or []  # joints are transforms too
    nodes: dict[str, SceneNode] = {}
    for p in paths:
        shapes = _shapes(p)
        children = cmds.listRelatives(p, children=True, fullPath=True, type="transform") or []
        nodes[p] = SceneNode(
            path=p,
            name=p.rsplit("|", 1)[-1],
            node_type=cmds.nodeType(p),
            children=tuple(children),
            shape_types=tuple(cmds.nodeType(s) for s in shapes),
            local_matrix=tuple(float(v) for v in cmds.getAttr(p + ".matrix")),
            is_startup_camera=_is_startup_camera(shapes),
            is_referenced=bool(cmds.referenceQuery(p, isNodeReferenced=True)),
            instance_count=_instance_count(p, shapes),
        )
    top = tuple(p for p in paths if p.count("|") == 1)
    return SceneSnapshot(
        nodes=nodes,
        top_level=top,
        linear_unit=cmds.currentUnit(q=True, linear=True),
        up_axis=cmds.upAxis(q=True, axis=True),
        # getAttr(".matrix") is always Maya's internal unit (cm), independent of the UI unit;
        # measured in test_matrix_unit_is_internal_cm_with_metres_ui.
        matrix_linear_unit=MATRIX_LINEAR_UNIT,
    )
