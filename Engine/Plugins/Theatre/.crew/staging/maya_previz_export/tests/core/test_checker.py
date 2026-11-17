import re

import pytest

from maya_previz_export.core import checker, structure
from maya_previz_export.core.findings import Severity
from maya_previz_export.core.scene_model import SnapshotBuilder
from maya_previz_export.core.units import compose

S = "|world|sc_01"
MANNY = ("pelvis", "spine_01", "head")


def clean() -> SnapshotBuilder:
    b = SnapshotBuilder()
    b.add_transform("|world")
    b.add_transform(S)
    for r in structure.ROLES:
        b.add_transform(f"{S}|{r}")
    b.add_transform(f"{S}|prp|chair_01", matrix=compose((10, 0, 5), (1, 0, 0, 0), (1, 1, 1)))
    b.add_transform(f"{S}|prp|chair_01|geo", shapes=("mesh",))
    b.add_transform(f"{S}|fol|tree_01|trunk", shapes=("mesh",))
    b.add_transform(f"{S}|env|ground", shapes=("mesh",))
    b.add_transform(f"{S}|cameras|cam_main", shapes=("camera",))
    b.add_transform(f"{S}|chr|manny")
    for j in MANNY:
        b.add_joint(f"{S}|chr|manny|{j}")
    b.add_transform("|persp", shapes=("camera",), startup_camera=True)
    return b


def run(b, **kw):
    return checker.run_checks(b.build(), manny_reference=kw.pop("manny", MANNY), **kw)


def by_id(report, rid):
    return [f for f in report.findings if f.rule_id == rid]


def test_clean_scene_zero_findings():
    r = run(clean())
    assert r.findings == () and r.passed


def test_clean_scene_without_reference_only_reference_missing():
    r = run(clean(), manny=None)
    assert [f.rule_id for f in r.findings] == ["CHR_REFERENCE_MISSING"]
    assert r.findings[0].nodes == (f"{S}|chr|manny",)
    assert not r.passed


def test_world_missing_skips_dependents():
    b = SnapshotBuilder()
    b.add_transform("|sc_01|prp|chair", shapes=("mesh",))
    r = checker.run_checks(b.build(), manny_reference=MANNY)
    ids = [f.rule_id for f in r.findings]
    assert ids == ["WORLD_MISSING", "OUTSIDE_WORLD"]
    assert "1 mesh outside" in r.findings[1].message


def test_world_child_count_zero_and_many():
    b = SnapshotBuilder().add_transform("|world")
    r = run(b)
    f = by_id(r, "WORLD_CHILD_COUNT")[0]
    assert f.nodes == ("|world",)
    assert [x.rule_id for x in r.findings] == ["WORLD_CHILD_COUNT"]  # scope rules skipped

    b = SnapshotBuilder().add_transform("|world|b").add_transform("|world|a")
    f = by_id(run(b), "WORLD_CHILD_COUNT")[0]
    assert f.nodes == ("|world|a", "|world|b")


def test_scope_unknown_child_and_role_missing():
    b = clean()
    b.add_transform(f"{S}|junk")
    b.add_transform(f"{S}|Prp")  # case differs: not a role
    r = run(b)
    f = by_id(r, "SCOPE_UNKNOWN_CHILD")[0]
    assert f.nodes == (f"{S}|Prp", f"{S}|junk")
    assert f.severity is Severity.ERROR and "2 nodes" in f.message


def test_role_missing_is_warning_with_scope_node():
    b = SnapshotBuilder().add_transform(f"{S}|chr").add_transform(f"{S}|prp")
    r = run(b, manny=MANNY)
    miss = by_id(r, "ROLE_MISSING")
    assert [f.message for f in miss] == [
        "Role group 'fol' is missing under the scope",
        "Role group 'env' is missing under the scope",
        "Role group 'cameras' is missing under the scope",
    ]
    assert all(f.nodes == (S,) and f.severity is Severity.WARNING for f in miss)
    assert r.passed


def test_role_not_group():
    b = clean()
    b.add_transform(f"{S}|prp", shapes=("mesh",))
    assert by_id(run(b), "ROLE_NOT_GROUP")[0].nodes == (f"{S}|prp",)


def test_structural_transform():
    b = clean()
    b.add_transform(S, matrix=compose((1, 0, 0), (1, 0, 0, 0), (1, 1, 1)))
    b.add_transform(f"{S}|env", matrix=compose((0, 0, 0), (1, 0, 0, 0), (2, 2, 2)))
    f = by_id(run(b), "STRUCTURAL_TRANSFORM")[0]
    assert f.nodes == (S, f"{S}|env")


def test_structural_identity_tolerance():
    b = clean()
    b.add_transform(S, matrix=compose((1e-12, 0, 0), (1, 0, 0, 0), (1, 1, 1)))
    assert by_id(run(b), "STRUCTURAL_TRANSFORM") == []


def test_name_not_usd_safe_incl_scope():
    b = SnapshotBuilder()
    b.add_transform("|world|sc-01|prp|ns:chair", shapes=("mesh",))
    b.add_transform("|world|sc-01|prp|1table", shapes=("mesh",))
    for r in ("chr", "fol", "env", "cameras"):
        b.add_transform(f"|world|sc-01|{r}")
    f = by_id(run(b), "NAME_NOT_USD_SAFE")[0]
    assert f.nodes == ("|world|sc-01", "|world|sc-01|prp|1table", "|world|sc-01|prp|ns:chair")


def test_case_collision():
    b = clean()
    b.add_transform(f"{S}|prp|Chair_01|geo", shapes=("mesh",))
    f = by_id(run(b), "NAME_CASE_COLLISION")[0]
    assert f.nodes == (f"{S}|prp|Chair_01", f"{S}|prp|chair_01")
    assert "prp" in f.message


def test_asset_shear():
    b = clean()
    sheared = (1, 0, 0, 0, 0.5, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
    b.add_transform(f"{S}|prp|chair_01", matrix=sheared)
    assert by_id(run(b), "ASSET_SHEAR")[0].nodes == (f"{S}|prp|chair_01",)


def test_asset_empty():
    b = clean()
    b.add_transform(f"{S}|prp|ghost|nothing")
    b.add_transform(f"{S}|env|self_mesh", shapes=("mesh",))  # mesh on the asset itself is fine
    f = by_id(run(b), "ASSET_EMPTY")[0]
    assert f.nodes == (f"{S}|prp|ghost",)


def test_camera_not_camera():
    b = clean()
    b.add_transform(f"{S}|cameras|notcam", shapes=("mesh",))
    assert by_id(run(b), "CAMERA_NOT_CAMERA")[0].nodes == (f"{S}|cameras|notcam",)


def test_chr_skeleton_no_joints_and_missing_names():
    b = clean()
    b.add_transform(f"{S}|chr|statue|geo", shapes=("mesh",))
    b.add_transform(f"{S}|chr|partial")
    b.add_joint(f"{S}|chr|partial|pelvis")
    b.add_joint(f"{S}|chr|ns_manny|rig|head")
    f = by_id(run(b), "CHR_SKELETON")
    assert [x.nodes for x in f] == [(f"{S}|chr|ns_manny",), (f"{S}|chr|partial",), (f"{S}|chr|statue",)] or len(f) == 3
    msgs = {x.nodes[0]: x.message for x in f}
    assert "no joints" in msgs[f"{S}|chr|statue"]
    assert "spine_01" in msgs[f"{S}|chr|partial"] and "head" in msgs[f"{S}|chr|partial"]
    assert f"{S}|chr|manny" not in msgs


def test_chr_no_reference_still_flags_jointless():
    b = clean()
    b.add_transform(f"{S}|chr|statue|geo", shapes=("mesh",))
    r = run(b, manny=None)
    assert len(by_id(r, "CHR_REFERENCE_MISSING")) == 2  # one per chr child
    assert [f.nodes for f in by_id(r, "CHR_SKELETON")] == [(f"{S}|chr|statue",)]


def test_light_ignored():
    b = clean()
    b.add_transform(f"{S}|env|sun", shapes=("directionalLight",))
    b.add_transform(f"{S}|env|rect", shapes=("aiAreaLight",))
    b.add_transform("|world|loose_light", shapes=("pointLight",))
    b.add_transform("|outside_light", shapes=("spotLight",))  # outside world: not this rule
    f = by_id(run(b), "LIGHT_IGNORED")[0]
    assert f.nodes == ("|world|loose_light", f"{S}|env|rect", f"{S}|env|sun")
    assert f.severity is Severity.WARNING and "3 lights" in f.message


def test_outside_world_excludes_startup_cameras():
    b = clean()
    for i in range(40):
        b.add_transform(f"|stray|m{i:02d}", shapes=("mesh",))
    b.add_transform("|stray|cam", shapes=("camera",))
    b.add_transform("|stray|cam2", shapes=("camera",), startup_camera=True)
    b.add_joint("|stray|j")
    f = by_id(run(b), "OUTSIDE_WORLD")[0]
    assert f.message == "40 meshes, 1 camera, 1 joint outside |world will not be exported"
    assert len(f.nodes) == 42 and "|persp" not in f.nodes and "|stray|cam2" not in f.nodes
    assert f.severity is Severity.WARNING


def test_instanced_and_referenced():
    b = clean()
    b.add_transform(f"{S}|prp|chair_01|geo", shapes=("mesh",), instances=2)
    b.add_transform(f"{S}|fol", referenced=True)
    b.add_transform(f"{S}|env|ground", shapes=("mesh",), referenced=True)
    r = run(b)
    assert by_id(r, "INSTANCED_SHAPE")[0].nodes == (f"{S}|prp|chair_01|geo",)
    assert by_id(r, "REFERENCED_NODE")[0].nodes == (f"{S}|env|ground", f"{S}|fol")
    assert r.passed


def test_scene_unit_and_up_axis():
    b = clean()
    b.linear_unit = "ft"
    b.up_axis = "z"
    r = run(b)
    assert by_id(r, "SCENE_UNIT")[0].nodes == () and "'ft'" in by_id(r, "SCENE_UNIT")[0].message
    assert by_id(r, "SCENE_UP_AXIS")[0].severity is Severity.WARNING
    assert not r.passed

    b.up_axis = "x"
    assert by_id(run(b), "SCENE_UP_AXIS_INVALID")[0].severity is Severity.ERROR
    assert by_id(run(b), "SCENE_UP_AXIS") == []


def messy():
    b = clean()
    b.add_transform(f"{S}|junk")
    b.add_transform(f"{S}|prp|Chair_01|geo", shapes=("mesh",))
    b.add_transform(f"{S}|prp|ghost")
    b.add_transform("|stray|m", shapes=("mesh",))
    b.add_transform(f"{S}|env|sun", shapes=("directionalLight",))
    return b


def test_determinism():
    a = checker.run_checks(messy().build(), manny_reference=MANNY)
    c = checker.run_checks(messy().build(), manny_reference=MANNY)
    assert a == c and len(a.findings) >= 5


def test_findings_follow_table_order_and_nodes_sorted():
    r = checker.run_checks(messy().build(), manny_reference=MANNY)
    order = list(checker.PROPOSED_RULESET_V0)
    idx = [order.index(f.rule_id) for f in r.findings]
    assert idx == sorted(idx)
    assert all(list(f.nodes) == sorted(f.nodes) for f in r.findings)


def test_severity_is_a_table_edit():
    ruleset = dict(checker.PROPOSED_RULESET_V0)
    spec = ruleset["ROLE_MISSING"]
    ruleset["ROLE_MISSING"] = spec._replace(severity=Severity.ERROR)
    b = SnapshotBuilder().add_transform(f"{S}|chr")
    r = checker.run_checks(b.build(), ruleset=ruleset, manny_reference=MANNY)
    assert all(f.severity is Severity.ERROR for f in by_id(r, "ROLE_MISSING"))


def test_ruleset_subset_and_unknown_rule():
    only = {"SCENE_UNIT": checker.PROPOSED_RULESET_V0["SCENE_UNIT"]}
    b = clean()
    b.linear_unit = "mm"
    assert [f.rule_id for f in checker.run_checks(b.build(), ruleset=only).findings] == ["SCENE_UNIT"]
    with pytest.raises(KeyError):
        checker.run_checks(b.build(), ruleset={"NOPE": checker.PROPOSED_RULESET_V0["SCENE_UNIT"]})


def test_every_table_rule_has_implementation():
    assert set(checker.PROPOSED_RULESET_V0) <= set(checker._RULES)


def test_core_has_no_maya_or_pxr_imports():
    import pathlib
    core = pathlib.Path(checker.__file__).parent
    for p in core.glob("*.py"):
        text = p.read_text(encoding="utf-8")
        assert not re.search(r"^\s*(import|from)\s+(maya|pxr)", text, re.M), p
