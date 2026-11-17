"""Rule engine for the Maya previz export checker.

Each rule is a function registered by id (`@_rule`). What it MEANS (severity, wording) lives in a
declarative table, so changing a severity is a one-line edit to the table.

# ==========================================================================================
# PROPOSAL, NOT POLICY. Every rule's existence, severity and wording below is a PROPOSAL pending
# the lead's ratification (doc 120, decision c). Do not treat any entry as agreed behaviour.
# Changing a severity is a one-line table edit in PROPOSED_RULESET_V0.
# ==========================================================================================

The checker never changes the scene: it reads a SceneSnapshot and returns findings.
"""
from __future__ import annotations

import re
from collections.abc import Callable, Iterable, Iterator
from dataclasses import dataclass, field
from typing import NamedTuple

from . import structure
from .findings import CheckReport, Finding, Severity
from .scene_model import SceneNode, SceneSnapshot
from .units import IDENTITY, decompose

# Absolute per-element tolerance for "identity" on structural groups.
IDENTITY_TOLERANCE = 1e-9
# Tolerance on decompose().shear (max |cos| between basis rows).
SHEAR_TOLERANCE = 1e-6
# PROPOSED (doc 120 decision c): scene linear units the export accepts.
ACCEPTED_LINEAR_UNITS: tuple[str, ...] = ("cm", "m")

USD_SAFE_NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


class RuleSpec(NamedTuple):
    severity: Severity
    message: str  # str.format template; keys: n (len(nodes)) plus per-rule params
    description: str


E, W = Severity.ERROR, Severity.WARNING

# Table order is report order.
PROPOSED_RULESET_V0: dict[str, RuleSpec] = {
    "WORLD_MISSING": RuleSpec(E, "No top-level transform named 'world' (expected |world)",
                              "The scene must have a top-level |world group."),
    "WORLD_CHILD_COUNT": RuleSpec(E, "|world must have exactly one child (the scope); found {found}",
                                  "|world holds exactly one child, the scope (scene name)."),
    "SCOPE_UNKNOWN_CHILD": RuleSpec(E, "{what} under the scope: not a role group (chr, prp, fol, env, cameras)",
                                    "The scope may only contain the five role groups."),
    "ROLE_MISSING": RuleSpec(W, "Role group '{role}' is missing under the scope",
                             "Each of chr, prp, fol, env, cameras should exist (proposed: warning)."),
    "ROLE_NOT_GROUP": RuleSpec(E, "{what}: role group has its own shape; it must be a plain group",
                               "A role group must not itself be a mesh or camera transform."),
    "STRUCTURAL_TRANSFORM": RuleSpec(E, "{what} with a non-identity transform; |world, the scope and role groups must be at identity",
                                     "Placements are taken relative to the role group."),
    "NAME_NOT_USD_SAFE": RuleSpec(E, "{what} with a name that is not USD-safe (letters, digits, underscore; no leading digit)",
                                  "Asset and scope names must match ^[A-Za-z_][A-Za-z0-9_]*$."),
    "NAME_CASE_COLLISION": RuleSpec(E, "Names collide ignoring case in '{role}': {names}",
                                    "Two assets in one role group may not differ only by case."),
    "ASSET_SHEAR": RuleSpec(E, "{what} with a sheared transform",
                            "An asset's local matrix must not contain shear."),
    "ASSET_EMPTY": RuleSpec(E, "{what} with no mesh anywhere inside",
                            "A prp/fol/env asset must contain at least one mesh."),
    "CAMERA_NOT_CAMERA": RuleSpec(E, "{what} under cameras without a camera shape",
                                  "Every child of cameras must be a camera."),
    "CHR_SKELETON": RuleSpec(E, "{asset}: {reason}",
                             "A character needs joints, and the Manny reference joint names."),
    "CHR_REFERENCE_MISSING": RuleSpec(E, "Manny reference skeleton (manny_hik) is not installed; characters cannot be checked",
                                      "The reference skeleton is needed to check characters."),
    "LIGHT_IGNORED": RuleSpec(W, "{what} not exported in v1",
                              "Lights are out of v1 scope."),
    "OUTSIDE_WORLD": RuleSpec(W, "{counts} outside |world will not be exported",
                              "Content outside |world is ignored (proposed: warning)."),
    "INSTANCED_SHAPE": RuleSpec(W, "{what} with more than one instance",
                                "Instanced nodes under |world (proposed: warning)."),
    "REFERENCED_NODE": RuleSpec(W, "{what} from a Maya reference",
                                "Referenced assets/groups (proposed: warning)."),
    "SCENE_UNIT": RuleSpec(E, "Scene linear unit is '{unit}'; accepted: {accepted}",
                           "Scene unit must be one of ACCEPTED_LINEAR_UNITS (PROPOSED)."),
    "SCENE_UP_AXIS": RuleSpec(W, "Scene is Z-up; it will be converted to Y-up",
                              "Z-up scenes are converted (PROPOSED)."),
    "SCENE_UP_AXIS_INVALID": RuleSpec(E, "Scene up axis is '{axis}'; expected y or z",
                                      "Up axis must be y or z (PROPOSED)."),
}


@dataclass(frozen=True)
class _Hit:
    nodes: tuple[str, ...]
    params: dict = field(default_factory=dict)


def _plural(n: int, noun: str) -> str:
    suffix = "" if n == 1 else ("es" if noun.endswith(("sh", "s")) else "s")
    return f"{n} {noun}{suffix}"


class _View:
    """Read helpers over a snapshot, shared by the rules."""

    def __init__(self, snap: SceneSnapshot, manny_reference: Iterable[str] | None):
        self.snap = snap
        self.manny = frozenset(manny_reference) if manny_reference is not None else None
        wp = structure.world_path()
        self.world: SceneNode | None = snap.nodes.get(wp) if wp in snap.top_level else None
        self.scope: SceneNode | None = None
        if self.world is not None and len(self.world.children) == 1:
            self.scope = snap.nodes.get(self.world.children[0])
        self.roles: dict[str, SceneNode | None] = {r: None for r in structure.ROLES}
        if self.scope is not None:
            for cp in sorted(self.scope.children):
                c = snap.nodes.get(cp)
                if c is not None and c.name in self.roles and self.roles[c.name] is None:
                    self.roles[c.name] = c

    def node(self, path: str) -> SceneNode | None:
        return self.snap.nodes.get(path)

    def subtree(self, path: str) -> Iterator[SceneNode]:
        """Node and all descendants, deterministic (sorted children), cycle-safe."""
        seen: set[str] = set()
        stack = [path]
        while stack:
            p = stack.pop()
            n = self.snap.nodes.get(p)
            if n is None or p in seen:
                continue
            seen.add(p)
            yield n
            stack.extend(sorted(n.children, reverse=True))

    def assets(self, role: str) -> list[SceneNode]:
        grp = self.roles.get(role)
        if grp is None:
            return []
        out = [self.snap.nodes[c] for c in sorted(grp.children) if c in self.snap.nodes]
        return out

    def all_assets(self) -> list[tuple[str, SceneNode]]:
        return [(r, a) for r in structure.ROLES for a in self.assets(r)]

    def structural_groups(self) -> list[SceneNode]:
        out: list[SceneNode] = []
        if self.world is not None:
            out.append(self.world)
        if self.scope is not None:
            out.append(self.scope)
        out.extend(g for g in self.roles.values() if g is not None)
        return out


_RuleFn = Callable[[_View], list[_Hit]]
_RULES: dict[str, tuple[_RuleFn, str | None]] = {}  # id -> (fn, requirement: world|scope|None)


def _rule(rule_id: str, needs: str | None = None) -> Callable[[_RuleFn], _RuleFn]:
    def deco(fn: _RuleFn) -> _RuleFn:
        _RULES[rule_id] = (fn, needs)
        return fn
    return deco


def _hit_what(paths: Iterable[str], noun: str = "node", **extra) -> _Hit:
    ps = tuple(sorted(paths))
    return _Hit(ps, dict(what=_plural(len(ps), noun), **extra))


@_rule("WORLD_MISSING")
def _world_missing(v: _View) -> list[_Hit]:
    return [_Hit(())] if v.world is None else []


@_rule("WORLD_CHILD_COUNT", needs="world")
def _world_child_count(v: _View) -> list[_Hit]:
    assert v.world is not None
    kids = v.world.children
    if len(kids) == 1:
        return []
    nodes = tuple(sorted(kids)) if kids else (v.world.path,)
    return [_Hit(nodes, dict(found=len(kids)))]


@_rule("SCOPE_UNKNOWN_CHILD", needs="scope")
def _scope_unknown_child(v: _View) -> list[_Hit]:
    assert v.scope is not None
    bad = [c for c in v.scope.children if (v.node(c).name if v.node(c) else structure.short_name(c)) not in structure.ROLES]
    return [_hit_what(bad)] if bad else []


@_rule("ROLE_MISSING", needs="scope")
def _role_missing(v: _View) -> list[_Hit]:
    assert v.scope is not None
    return [_Hit((v.scope.path,), dict(role=r)) for r in structure.ROLES if v.roles[r] is None]


@_rule("ROLE_NOT_GROUP", needs="scope")
def _role_not_group(v: _View) -> list[_Hit]:
    bad = [g.path for g in v.roles.values() if g is not None and g.shape_types]
    return [_hit_what(bad, "role group")] if bad else []


def _is_identity(m: tuple[float, ...]) -> bool:
    return all(abs(a - b) <= IDENTITY_TOLERANCE for a, b in zip(m, IDENTITY)) and len(m) == 16


@_rule("STRUCTURAL_TRANSFORM", needs="world")
def _structural_transform(v: _View) -> list[_Hit]:
    bad = [g.path for g in v.structural_groups() if not _is_identity(g.local_matrix)]
    return [_hit_what(bad, "group")] if bad else []


@_rule("NAME_NOT_USD_SAFE", needs="scope")
def _name_not_usd_safe(v: _View) -> list[_Hit]:
    assert v.scope is not None
    cands = [v.scope] + [a for _, a in v.all_assets()]
    bad = [n.path for n in cands if not USD_SAFE_NAME.fullmatch(n.name)]
    return [_hit_what(bad)] if bad else []


@_rule("NAME_CASE_COLLISION", needs="scope")
def _name_case_collision(v: _View) -> list[_Hit]:
    hits: list[_Hit] = []
    for role in structure.ROLES:
        groups: dict[str, list[str]] = {}
        for a in v.assets(role):
            groups.setdefault(a.name.lower(), []).append(a.path)
        for key in sorted(groups):
            ps = groups[key]
            if len(ps) > 1:
                ps = sorted(ps)
                hits.append(_Hit(tuple(ps), dict(role=role, names=", ".join(structure.short_name(p) for p in ps))))
    return hits


@_rule("ASSET_SHEAR", needs="scope")
def _asset_shear(v: _View) -> list[_Hit]:
    bad = [a.path for _, a in v.all_assets() if decompose(a.local_matrix).shear > SHEAR_TOLERANCE]
    return [_hit_what(bad, "asset")] if bad else []


@_rule("ASSET_EMPTY", needs="scope")
def _asset_empty(v: _View) -> list[_Hit]:
    bad: list[str] = []
    for role in ("prp", "fol", "env"):
        for a in v.assets(role):
            if not any("mesh" in n.shape_types for n in v.subtree(a.path)):
                bad.append(a.path)
    return [_hit_what(bad, "asset")] if bad else []


@_rule("CAMERA_NOT_CAMERA", needs="scope")
def _camera_not_camera(v: _View) -> list[_Hit]:
    bad = [a.path for a in v.assets("cameras") if "camera" not in a.shape_types]
    return [_hit_what(bad)] if bad else []


@_rule("CHR_SKELETON", needs="scope")
def _chr_skeleton(v: _View) -> list[_Hit]:
    # TODO(open lead decision, doc 120): rest-pose comparison against the Manny reference is NOT
    # implemented; the tolerance is undecided. Only joint presence and joint NAMES are checked.
    # Joint names are compared as raw short names (namespaces NOT stripped; stricter, visible).
    hits: list[_Hit] = []
    for a in v.assets("chr"):
        joints = [structure.short_name(n.path) for n in v.subtree(a.path) if n.node_type == "joint"]
        if not joints:
            hits.append(_Hit((a.path,), dict(asset=a.name, reason="no joints found inside the character")))
        elif v.manny is not None:
            missing = sorted(v.manny - set(joints))
            if missing:
                shown = ", ".join(missing[:5]) + (f" (+{len(missing) - 5} more)" if len(missing) > 5 else "")
                hits.append(_Hit((a.path,), dict(asset=a.name, reason=f"missing joints from the Manny reference: {shown}")))
    return hits


@_rule("CHR_REFERENCE_MISSING", needs="scope")
def _chr_reference_missing(v: _View) -> list[_Hit]:
    if v.manny is not None:
        return []
    return [_Hit((a.path,)) for a in v.assets("chr")]


@_rule("LIGHT_IGNORED", needs="world")
def _light_ignored(v: _View) -> list[_Hit]:
    assert v.world is not None
    bad = [n.path for n in v.subtree(v.world.path) if any("Light" in s for s in n.shape_types)]
    return [_hit_what(bad, "light")] if bad else []


@_rule("OUTSIDE_WORLD")
def _outside_world(v: _View) -> list[_Hit]:
    # Needs no |world: with world missing, everything is outside and this says so once.
    wp = structure.world_path()
    content: dict[str, str] = {}
    for top in v.snap.top_level:
        if top == wp:
            continue
        for n in v.subtree(top):
            if "mesh" in n.shape_types:
                content[n.path] = "mesh"
            elif "camera" in n.shape_types and not n.is_startup_camera:
                content[n.path] = "camera"
            elif n.node_type == "joint":
                content[n.path] = "joint"
    if not content:
        return []
    kinds = list(content.values())
    counts = ", ".join(_plural(kinds.count(k), k) for k in ("mesh", "camera", "joint") if k in kinds)
    return [_Hit(tuple(sorted(content)), dict(counts=counts))]


@_rule("INSTANCED_SHAPE", needs="world")
def _instanced_shape(v: _View) -> list[_Hit]:
    assert v.world is not None
    bad = [n.path for n in v.subtree(v.world.path) if n.instance_count > 1]
    return [_hit_what(bad)] if bad else []


@_rule("REFERENCED_NODE", needs="world")
def _referenced_node(v: _View) -> list[_Hit]:
    cands = v.structural_groups() + [a for _, a in v.all_assets()]
    bad = [n.path for n in cands if n.is_referenced]
    return [_hit_what(bad)] if bad else []


@_rule("SCENE_UNIT")
def _scene_unit(v: _View) -> list[_Hit]:
    if v.snap.linear_unit in ACCEPTED_LINEAR_UNITS:
        return []
    return [_Hit((), dict(unit=v.snap.linear_unit, accepted=", ".join(ACCEPTED_LINEAR_UNITS)))]


@_rule("SCENE_UP_AXIS")
def _scene_up_axis(v: _View) -> list[_Hit]:
    return [_Hit(())] if v.snap.up_axis == "z" else []


@_rule("SCENE_UP_AXIS_INVALID")
def _scene_up_axis_invalid(v: _View) -> list[_Hit]:
    return [_Hit((), dict(axis=v.snap.up_axis))] if v.snap.up_axis not in ("y", "z") else []


def run_checks(
    snapshot: SceneSnapshot,
    ruleset: dict[str, RuleSpec] = PROPOSED_RULESET_V0,
    manny_reference: Iterable[str] | None = None,
) -> CheckReport:
    """Run every rule in `ruleset` (table order). Deterministic: same snapshot -> same report.

    If |world is missing, rules that depend on it are skipped (WORLD_MISSING is the one finding).
    If |world does not have exactly one child, scope-dependent rules are skipped too (the scope
    is unknowable); WORLD_CHILD_COUNT reports it.
    """
    view = _View(snapshot, manny_reference)
    findings: list[Finding] = []
    for rule_id, spec in ruleset.items():
        if rule_id not in _RULES:
            raise KeyError(f"ruleset names rule {rule_id!r} with no registered implementation")
        fn, needs = _RULES[rule_id]
        if needs == "world" and view.world is None:
            continue
        if needs == "scope" and view.scope is None:
            continue
        for hit in fn(view):
            nodes = tuple(sorted(hit.nodes))
            msg = spec.message.format(n=len(nodes), **hit.params)
            findings.append(Finding(rule_id, spec.severity, msg, nodes))
    return CheckReport(tuple(findings))
