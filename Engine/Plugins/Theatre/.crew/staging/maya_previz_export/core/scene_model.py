"""Immutable snapshot of a Maya scene, plus a builder for tests.

The checker only ever sees a SceneSnapshot, never maya. The maya adapter fills one in.
"""
from __future__ import annotations

from dataclasses import dataclass, field

from .units import IDENTITY, Matrix16


@dataclass(frozen=True)
class SceneNode:
    path: str  # Maya long name, e.g. "|world|sc_01|prp|chair_01"
    name: str  # short name
    node_type: str  # "transform" | "joint" | ...
    children: tuple[str, ...] = ()  # child transform long paths
    shape_types: tuple[str, ...] = ()  # direct non-intermediate shape node types
    local_matrix: Matrix16 = IDENTITY  # 16 floats row-major, translation at 12,13,14
    is_startup_camera: bool = False
    is_referenced: bool = False
    instance_count: int = 1


@dataclass(frozen=True)
class SceneSnapshot:
    nodes: dict[str, SceneNode]
    top_level: tuple[str, ...]
    linear_unit: str = "cm"  # Maya token: mm cm m km in ft yd mi
    up_axis: str = "y"  # "y" | "z"
    # Unit the local_matrix translations are ACTUALLY in. This is NOT linear_unit: linear_unit is
    # the scene's UI unit, while Maya's ".matrix" attribute is always in the internal unit (cm),
    # whatever the UI unit is (measured under Maya 2026: UI unit m, translateX=2 -> matrix[12]=200).
    # Anything turning matrix translation into physical units must use this field.
    matrix_linear_unit: str = "cm"


@dataclass
class SnapshotBuilder:
    """Test-fixture builder. Missing ancestors are auto-created as plain identity transforms."""

    linear_unit: str = "cm"
    up_axis: str = "y"
    matrix_linear_unit: str = "cm"
    _specs: dict[str, dict] = field(default_factory=dict)

    def add_transform(
        self,
        path: str,
        shapes: tuple[str, ...] = (),
        matrix: Matrix16 | None = None,
        node_type: str = "transform",
        startup_camera: bool = False,
        referenced: bool = False,
        instances: int = 1,
    ) -> "SnapshotBuilder":
        if not path.startswith("|") or path.endswith("|") or "||" in path:
            raise ValueError(f"not a Maya long path: {path!r}")
        parts = path.split("|")[1:]
        for i in range(1, len(parts)):  # auto-create ancestors
            anc = "|" + "|".join(parts[:i])
            self._specs.setdefault(anc, {})
        self._specs[path] = dict(
            node_type=node_type,
            shapes=tuple(shapes),
            matrix=tuple(matrix) if matrix is not None else IDENTITY,
            startup=startup_camera,
            referenced=referenced,
            instances=instances,
        )
        return self

    def add_joint(self, path: str, **kw) -> "SnapshotBuilder":
        return self.add_transform(path, node_type="joint", **kw)

    def build(self) -> SceneSnapshot:
        children: dict[str, list[str]] = {p: [] for p in self._specs}
        top: list[str] = []
        for p in self._specs:  # insertion order
            parent = p.rsplit("|", 1)[0]
            if parent == "":
                top.append(p)
            else:
                children[parent].append(p)
        nodes: dict[str, SceneNode] = {}
        for p, spec in self._specs.items():
            nodes[p] = SceneNode(
                path=p,
                name=p.rsplit("|", 1)[-1],
                node_type=spec.get("node_type", "transform"),
                children=tuple(children[p]),
                shape_types=spec.get("shapes", ()),
                local_matrix=spec.get("matrix", IDENTITY),
                is_startup_camera=spec.get("startup", False),
                is_referenced=spec.get("referenced", False),
                instance_count=spec.get("instances", 1),
            )
        return SceneSnapshot(nodes, tuple(top), self.linear_unit, self.up_axis, self.matrix_linear_unit)
