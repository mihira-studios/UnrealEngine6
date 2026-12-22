"""pytest for rename_misnamed_takes.py - the pure half only (names, discovery, reference finding, USD-side apply).

Run:  python -m pytest -q "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/test_rename_misnamed_takes.py"
Uses the REAL fixed parser from theatre_py (C:/dev/python on sys.path) and a temp tree - never the cor tree.
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

import pytest
from pxr import Sdf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.environ.get("THEATRE_PY_API", "C:/dev/python"))

import rename_misnamed_takes as rmt  # noqa: E402
from theatre_py.python.utils.shot_layout_shape import _layout_path_parts  # noqa: E402

_LIVE = []   # keep test layers alive (Sdf's registry is weak)


def _open(path):
    layer = Sdf.Layer.FindOrOpen(path)
    if layer is not None:
        _LIVE.append(layer)
    return layer


def _take(shot_dir: Path, prim: str, prefix: str, ver: int, filename: str) -> Path:
    d = shot_dir / "takes" / prim / prefix / f"{prefix}_v{ver:03d}"
    d.mkdir(parents=True, exist_ok=True)
    f = d / filename
    f.write_text('#usda 1.0\n\nover "world"\n{\n}\n')
    return f


def _shot(root: Path, seq: str, shot: str, sublayers=()) -> Path:
    shot_dir = root / seq / shot
    lay_dir = shot_dir / "lay" / "layout" / "v001"
    lay_dir.mkdir(parents=True, exist_ok=True)
    (lay_dir / f"{seq}_{shot}_lay_v001_edits.usda").write_text("#usda 1.0\n")
    lay = Sdf.Layer.CreateNew(str(lay_dir / f"{seq}_{shot}_lay_v001.usda"))
    for s in sublayers:
        lay.subLayerPaths.append(s)
    lay.subLayerPaths.append(f"{seq}_{shot}_lay_v001_edits.usda")
    lay.Save()
    (shot_dir / "clip").mkdir(exist_ok=True)
    (shot_dir / "clip" / f"{seq}_{shot}_clip.usda").write_text("#usda 1.0\n")
    return shot_dir


@pytest.fixture(autouse=True)
def _clear_live():
    yield
    _LIVE.clear()


# ------------------------------------------------------------------------------------------------- names

def test_expected_name_keeps_the_shot_token():
    assert rmt.expected_take_basename("sc_02", "sh001", "camera1", "controller_v001") == \
        "sc_02_sh001_camera1_controller_v001.usda"


def test_legacy_name_is_the_bug_for_underscored_sequences():
    assert rmt.legacy_take_basename("sc_02_sh001_lay_v001.usda", "camera1", "controller_v001") == \
        "sc_02_camera1_controller_v001.usda"


def test_underscore_free_sequence_was_never_misnamed():
    assert rmt.legacy_take_basename("sc01_sh001_lay_v001.usda", "hero", "anim_v001") == \
        rmt.expected_take_basename("sc01", "sh001", "hero", "anim_v001")


def test_fixed_parser_reads_seq_and_shot_from_the_tree(tmp_path):
    shot_dir = _shot(tmp_path, "sc_01", "sh004")
    root, seq, shot = _layout_path_parts(str(rmt.lay_layers(shot_dir)[-1]))
    assert (seq, shot) == ("sc_01", "sh004") and rmt.norm(root) == rmt.norm(shot_dir)


def test_swap_basename_keeps_form_and_separators():
    assert rmt.swap_basename("../../../takes/a/b/b_v001/old.usda", "new.usda") == "../../../takes/a/b/b_v001/new.usda"
    assert rmt.swap_basename("C:\\x\\old.usda", "new.usda") == "C:\\x\\new.usda"
    assert rmt.swap_basename("old.usda", "new.usda") == "new.usda"


# ------------------------------------------------------------------------------------------------- guards

def test_path_guard_refuses_outside_root_and_bb3(tmp_path):
    assert rmt.assert_under(tmp_path / "a" / "b.usda", str(tmp_path))
    with pytest.raises(RuntimeError, match="outside"):
        rmt.assert_under("D:/elsewhere/x.usda", str(tmp_path))
    with pytest.raises(RuntimeError, match="bb3"):
        rmt.assert_under(tmp_path / "bb3" / "x.usda", str(tmp_path))
    with pytest.raises(RuntimeError, match="outside"):
        rmt.assert_under(str(tmp_path) + "_sibling/x.usda", str(tmp_path))
    with pytest.raises(RuntimeError):
        rmt.assert_under("C:/projects/bb3/publish/x.usda")


# ------------------------------------------------------------------------------------------------- discovery

def test_find_candidates_picks_only_the_legacy_files(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    bad = _take(sh, "camera1", "controller", 1, "sc_02_camera1_controller_v001.usda")
    _take(sh, "cam_ok", "controller", 1, "sc_02_sh001_cam_ok_controller_v001.usda")      # already right
    _take(sh, "odd", "controller", 1, "something_else.usda")                             # unrecognised
    genanim = sh / "takes" / "Cal_1" / "genanim_ab" / "genanim_ab_v001"
    genanim.mkdir(parents=True)
    (genanim / "sc_02_sh001_Cal_1_genanim_ab_v001.usdc").write_bytes(b"PXR-USDC")
    flat = _shot(tmp_path, "sc01", "sh001")
    _take(flat, "hero", "anim", 1, "sc01_sh001_hero_anim_v001.usda")

    items, notes = rmt.find_candidates(str(tmp_path), _layout_path_parts)
    renames = [i for i in items if i.on_disk == "rename"]
    assert [Path(i.old_path) for i in renames] == [bad]
    assert Path(renames[0].new_path).name == "sc_02_sh001_camera1_controller_v001.usda"
    assert Path(renames[0].new_path).parent == bad.parent            # the version folder stays
    assert not renames[0].blocked
    assert any("something_else.usda" in n for n in notes)
    assert all(i.seq != "sc01" for i in items)


def test_shot_filter(tmp_path):
    a = _shot(tmp_path, "sc_02", "sh001")
    b = _shot(tmp_path, "sc_02", "sh002")
    _take(a, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    _take(b, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    items, _ = rmt.find_candidates(str(tmp_path), _layout_path_parts, ["sc_02/sh002"])
    assert [i.shot for i in items if i.on_disk == "rename"] == ["sh002"]


def test_conflict_when_both_names_exist(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    _take(sh, "c", "controller", 1, "sc_02_sh001_c_controller_v001.usda")
    items, _ = rmt.find_candidates(str(tmp_path), _layout_path_parts)
    (it,) = [i for i in items if i.on_disk == "rename"]
    assert it.blocked and "CONFLICT" in it.problems[0]


# ------------------------------------------------------------------------------------------------- references

def _plan(tmp_path, reflatten=True):
    items, _ = rmt.find_candidates(str(tmp_path), _layout_path_parts)
    rmt.resolve_references(items, str(tmp_path), _open, reflatten)
    return items


def test_finds_relative_and_absolute_sublayer_entries(tmp_path):
    sh = tmp_path / "sc_01" / "sh001"
    rel = "../../../takes/cam_a/controller/controller_v002/sc_01_cam_a_controller_v002.usda"
    absolute = (sh / "takes/wp/waypoint/waypoint_v001/sc_01_wp_waypoint_v001.usda").as_posix()
    _shot(tmp_path, "sc_01", "sh001", [rel, absolute])
    _take(sh, "cam_a", "controller", 2, "sc_01_cam_a_controller_v002.usda")
    _take(sh, "wp", "waypoint", 1, "sc_01_wp_waypoint_v001.usda")
    _take(sh, "cam_a", "controller", 1, "sc_01_cam_a_controller_v001.usda")    # inactive: unreferenced

    items = {Path(i.old_path).name: i for i in _plan(tmp_path) if i.on_disk == "rename"}
    cam = items["sc_01_cam_a_controller_v002.usda"]
    assert [(r.index, r.old_entry, r.new_entry) for r in cam.sublayer_refs] == [
        (0, rel, rel.replace("sc_01_cam_a_", "sc_01_sh001_cam_a_"))]
    wp = items["sc_01_wp_waypoint_v001.usda"]
    assert [(r.index, r.new_entry) for r in wp.sublayer_refs] == [
        (1, absolute.replace("sc_01_wp_", "sc_01_sh001_wp_"))]
    assert items["sc_01_cam_a_controller_v001.usda"].sublayer_refs == []
    assert not any(i.blocked for i in items.values())


def test_reference_arc_is_refused_not_guessed(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    take = _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    other = Sdf.Layer.CreateNew(str(sh / "lay" / "layout" / "v001" / "extra.usda"))
    prim = Sdf.CreatePrimInLayer(other, "/world")
    prim.referenceList.Prepend(Sdf.Reference(os.path.relpath(take, other.realPath and os.path.dirname(other.realPath))
                                             .replace("\\", "/")))
    other.Save()
    (it,) = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    assert it.blocked and any("reference/payload" in p for p in it.problems)


def test_extra_text_mention_is_refused(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    note = Sdf.Layer.CreateNew(str(sh / "lay" / "layout" / "v001" / "note.usda"))
    note.customLayerData = {"lastTake": "sc_02_c_controller_v001.usda"}
    note.Save()
    (it,) = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    assert it.blocked and any("unexplained" in p for p in it.problems)


def test_binary_mention_is_refused(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    (sh / "cache.usdc").write_bytes(b"PXR-USDC....sc_02_c_controller_v001.usda....")
    (it,) = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    assert it.blocked and any("binary" in p for p in it.problems)


def test_clip_mention_needs_the_reflatten(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    (sh / "clip" / "sc_02_sh001_clip.usda").write_text('#usda 1.0\n( doc = "sc_02_c_controller_v001.usda" )\n')
    (it,) = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    assert it.clip_hits and not it.blocked
    (it,) = [i for i in _plan(tmp_path, reflatten=False) if i.on_disk == "rename"]
    assert it.blocked


def test_sequence_level_layer_is_scanned(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    take = _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    scene = Sdf.Layer.CreateNew(str(tmp_path / "sc_02" / "sc_02_scene_clips.usda"))
    scene.subLayerPaths.append(os.path.relpath(take, tmp_path / "sc_02").replace("\\", "/"))
    scene.Save()
    (it,) = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    assert {Path(r.layer_path).name for r in it.sublayer_refs} == {"sc_02_scene_clips.usda"}


def _colliding_pair(tmp_path):
    """The bug's own collision: one legacy name in two shots, each lay sublayering its own copy."""
    rel = "../../../takes/car/waypoint/waypoint_v001/sc_01_car_waypoint_v001.usda"
    for shot in ("sh001", "sh002"):
        _shot(tmp_path, "sc_01", shot, [rel])
        _take(tmp_path / "sc_01" / shot, "car", "waypoint", 1, "sc_01_car_waypoint_v001.usda")
    return rel


def test_same_legacy_name_in_two_shots_is_explained_not_blocked(tmp_path):
    rel = _colliding_pair(tmp_path)
    items = sorted((i for i in _plan(tmp_path) if i.on_disk == "rename"), key=lambda i: i.shot)
    assert [(i.shot, i.blocked) for i in items] == [("sh001", False), ("sh002", False)]
    for it in items:
        (r,) = it.sublayer_refs
        assert rmt.norm(Path(r.layer_path).parents[3]) == rmt.norm(it.shot_dir)     # its OWN lay only
        assert r.new_entry == rel.replace("sc_01_car_", f"sc_01_{it.shot}_car_")


def test_renaming_one_of_a_colliding_pair_verifies_and_leaves_the_other(tmp_path):
    rel = _colliding_pair(tmp_path)
    sh1 = [i for i in _plan(tmp_path) if i.on_disk == "rename" and i.shot == "sh001"]
    rmt.apply_usd_side(sh1, _open, str(tmp_path))
    assert rmt.verify_usd_side(sh1[0], _open) == []                       # sh002's lay is not a leftover of sh001
    left = [i for i in _plan(tmp_path) if i.on_disk == "rename" or i.sublayer_refs]
    assert [(i.shot, i.blocked) for i in left] == [("sh002", False)]
    sh2_lay = Sdf.Layer.OpenAsAnonymous(str(rmt.lay_layers(tmp_path / "sc_01" / "sh002")[-1]))
    assert rel in list(sh2_lay.subLayerPaths)


# ------------------------------------------------------------------------------------------------- apply

def test_apply_renames_rewrites_keeps_order_and_offsets_and_is_idempotent(tmp_path):
    sh = tmp_path / "sc_01" / "sh001"
    rel = "../../../takes/cam_a/controller/controller_v001/sc_01_cam_a_controller_v001.usda"
    _shot(tmp_path, "sc_01", "sh001", ["../../../takes/x/x/x_v001/keep_me.usda", rel])
    _take(sh, "x", "x", 1, "keep_me.usda")
    take = _take(sh, "cam_a", "controller", 1, "sc_01_cam_a_controller_v001.usda")
    lay_path = rmt.lay_layers(sh)[-1]
    lay = _open(str(lay_path))
    lay.subLayerOffsets[1] = Sdf.LayerOffset(10, 2)
    lay.Save()
    before = rmt.md5(take)

    items = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    digests = rmt.apply_usd_side(items, _open, str(tmp_path))
    (it,) = items
    assert not take.exists() and Path(it.new_path).exists() and digests[it.new_path] == before
    reread = Sdf.Layer.OpenAsAnonymous(str(lay_path))
    assert list(reread.subLayerPaths) == [
        "../../../takes/x/x/x_v001/keep_me.usda",
        rel.replace("sc_01_cam_a_", "sc_01_sh001_cam_a_"),
        "sc_01_sh001_lay_v001_edits.usda"]
    assert reread.subLayerOffsets[1] == Sdf.LayerOffset(10, 2)
    assert rmt.verify_usd_side(it, _open) == []

    again = [i for i in _plan(tmp_path) if i.on_disk == "rename" or i.sublayer_refs]
    assert again == []


def test_refs_only_repairs_a_half_finished_run(tmp_path):
    sh = tmp_path / "sc_02" / "sh001"
    rel = "../../../takes/c/controller/controller_v001/sc_02_c_controller_v001.usda"
    _shot(tmp_path, "sc_02", "sh001", [rel])
    _take(sh, "c", "controller", 1, "sc_02_sh001_c_controller_v001.usda")     # renamed, reference left behind
    items = [i for i in _plan(tmp_path) if i.sublayer_refs]
    (it,) = items
    assert it.on_disk == "refs-only" and not it.blocked
    rmt.apply_usd_side(items, _open, str(tmp_path))
    assert rmt.verify_usd_side(it, _open) == []


def test_apply_rolls_back_when_the_layer_changed_since_the_plan(tmp_path):
    sh = tmp_path / "sc_02" / "sh001"
    rel = "../../../takes/c/controller/controller_v001/sc_02_c_controller_v001.usda"
    _shot(tmp_path, "sc_02", "sh001", [rel])
    take = _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    items = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    lay = _open(str(rmt.lay_layers(sh)[-1]))
    lay.subLayerPaths.insert(0, "intruder.usda")          # plan is now stale: index 0 moved
    with pytest.raises(RuntimeError, match="changed since the plan"):
        rmt.apply_usd_side(items, _open, str(tmp_path))
    assert take.exists() and not Path(items[0].new_path).exists()
    assert rel in list(lay.subLayerPaths)


def test_apply_refuses_blocked_items(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    take = _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    items = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    items[0].problems.append("nope")
    with pytest.raises(RuntimeError, match="blocked"):
        rmt.apply_usd_side(items, _open, str(tmp_path))
    assert take.exists()


def test_apply_refuses_paths_outside_the_root(tmp_path):
    sh = _shot(tmp_path, "sc_02", "sh001")
    take = _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    items = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    with pytest.raises(RuntimeError, match="outside"):
        rmt.apply_usd_side(items, _open)                    # default root = C:/projects/cor
    assert take.exists()


def test_format_plan_mentions_every_state(tmp_path):
    sh = tmp_path / "sc_02" / "sh001"
    _shot(tmp_path, "sc_02", "sh001", ["../../../takes/c/controller/controller_v001/sc_02_c_controller_v001.usda"])
    _take(sh, "c", "controller", 1, "sc_02_c_controller_v001.usda")
    _take(sh, "d", "controller", 1, "sc_02_d_controller_v001.usda")
    items = [i for i in _plan(tmp_path) if i.on_disk == "rename"]
    items[1].problems.append("example stop")
    text = rmt.format_plan(items, ["a note"])
    assert "[READY]" in text and "[BLOCKED]" in text and "STOP : example stop" in text
    assert "subLayerPaths[0]" in text and "disk rename only" in text and "[note] a note" in text


class _FakeLib:
    def __init__(self, ret):
        self.ret, self.calls = ret, []

    def retarget_take_file(self, pkg, old, new):
        self.calls.append((pkg, old, new))
        return self.ret


class _FakeUnreal:
    def __init__(self, lib=None):
        if lib is not None:
            self.TheatreCameraTakeLibrary = lib


def test_can_retarget_follows_the_binding():
    assert not rmt._can_retarget(_FakeUnreal())
    assert not rmt._can_retarget(_FakeUnreal(type("OldLib", (), {})()))
    assert rmt._can_retarget(_FakeUnreal(_FakeLib(("m", True))))


@pytest.mark.parametrize("ret, expected", [
    (("retargeted 1 take(s)", True), True),
    (("refused: shot is entered; nothing changed", False), False),
    ("refused: x", False),
    ("error: save failed", False),
    ("no take in /Game/x records y; nothing changed", False),
    ("retargeted 2 take(s)", True),
])
def test_retarget_take_file_reads_both_return_shapes(ret, expected):
    lib = _FakeLib(ret)
    changed, message = rmt.retarget_take_file(_FakeUnreal(lib), "/Game/sequences/sc_01/sc_01_sh001", "a", "b")
    assert changed is expected and message
    assert lib.calls == [("/Game/sequences/sc_01/sc_01_sh001", "a", "b")]


def test_retarget_take_file_rejects_an_unknown_shape():
    with pytest.raises(RuntimeError):
        rmt.retarget_take_file(_FakeUnreal(_FakeLib(42)), "p", "a", "b")
