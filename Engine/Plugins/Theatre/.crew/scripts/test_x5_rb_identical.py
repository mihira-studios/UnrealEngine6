"""pytest for x5_rb_identical.py - the pure half (log -> take attribution, row comparison). No Unreal.

Run:  python -m pytest -q "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/test_x5_rb_identical.py"
"""
from __future__ import annotations

import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import x5_rb_identical as rbi  # noqa: E402

_LOG = [
    "[2026.10.13-07.37.00:000][  1]LogTheatreGenAnimBake: === Route.Bake BEGIN /world/sc_02/takes/paler_1/rt_aaaa | character x ===",
    "[2026.10.13-07.37.39:636][587]LogTheatreGenAnimBake:   per-step trajectory csv -> ../../Saved/TheatreGenAnim/bake/bake-20261013-130739.csv",
    "[2026.10.13-07.40.00:000][  2]LogTheatreGenAnimBake: === Route.Bake BEGIN /world/sc_02/takes/paler_1/rt_bbbb | character x ===",
    # a check script echoing an OLD bake section must not re-attribute anything
    "[2026.10.13-07.41.00:000][  3]LogPython:     [x]LogTheatreGenAnimBake: === Route.Bake BEGIN /world/sc_02/takes/paler_1/rt_aaaa | x ===",
    "[2026.10.13-07.41.00:000][  3]LogPython:     [x]LogTheatreGenAnimBake:   per-step trajectory csv -> bake/bake-20261013-130739.csv",
    "[2026.10.13-07.42.00:000][  4]LogTheatreGenAnimBake:   per-step trajectory csv -> ../../Saved/TheatreGenAnim/bake/bake-20261013-131000.csv",
    "[2026.10.13-07.43.00:000][  5]LogTheatreGenAnimBake: === GenAnim.Bake BEGIN /world/sc_02/takes/paler_1/ga_cccc | character x ===",
    "[2026.10.13-07.44.00:000][  6]LogTheatreGenAnimBake:   per-step trajectory csv -> ../../Saved/TheatreGenAnim/bake/bake-20261013-131400.csv",
]


def test_attribution_by_take_path_not_by_first_row():
    owners = rbi.map_csvs_to_takes(_LOG)
    assert owners["bake-20261013-130739.csv"] == ("Route", "/world/sc_02/takes/paler_1/rt_aaaa")
    assert owners["bake-20261013-131000.csv"] == ("Route", "/world/sc_02/takes/paler_1/rt_bbbb")
    assert owners["bake-20261013-131400.csv"] == ("GenAnim", "/world/sc_02/takes/paler_1/ga_cccc")
    assert len(owners) == 3


def test_csv_before_any_begin_is_unattributed():
    owners = rbi.map_csvs_to_takes(["LogTheatreGenAnimBake:   per-step trajectory csv -> bake/bake-20261013-120000.csv"])
    assert owners == {}


HDR = "step,t,feet_x"


def _csv(rows):
    return "\n".join([HDR] + [f"{s},{s * 0.1:.5f},{v}" for s, v in rows]) + "\n"


def test_identical_common_rows_pass_when_lengths_differ():
    older = _csv([(i, 1.0) for i in range(890)])
    newer = _csv([(i, 1.0) for i in range(1000)])
    res = rbi.compare(newer, older)
    assert res["ok"] and res["common"] == 890 and res["only_newer"] == 110 and res["only_older"] == 0


def test_a_differing_common_row_fails_and_is_named():
    older = _csv([(i, 1.0) for i in range(10)])
    newer = _csv([(i, 1.0 if i != 7 else 1.5) for i in range(12)])
    res = rbi.compare(newer, older)
    assert not res["ok"] and res["differing"] == ["7"] and "1 of 10" in res["why"]


def test_header_mismatch_fails():
    res = rbi.compare("step,t,feet_x\n0,0,1\n", "step,t,feet_y\n0,0,1\n")
    assert not res["ok"] and "headers differ" in res["why"]


def test_no_common_step_fails():
    res = rbi.compare(_csv([(1, 1.0)]), _csv([(2, 1.0)]))
    assert not res["ok"] and res["why"] == "no step in common"


_BAKE = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Source/Programs/TheatreEditor/Saved/TheatreGenAnim/bake"


@pytest.mark.skipif(not (os.path.exists(f"{_BAKE}/bake-20261013-130739.csv") and os.path.exists(f"{_BAKE}/bake-20261013-204557.csv")),
                    reason="the 2026-10-13 sh002 playback CSVs are not on this machine")
def test_real_playback_pair_identical_on_889_common_rows():
    # The coordinator's hand check (890 LINES = header + 889 rows). NOTE the logs attribute these to two DIFFERENT takes:
    # 130739 = rt_cdfcfd7d in sh001 (1001..1121), 204557 = rt_454908a8 in sh002 (1001..1361, NEVER_BAKED) - rb_playback_bake.py's
    # playback recipe re-created per shot. Same start, same marks: identical on every common step.
    with open(f"{_BAKE}/bake-20261013-204557.csv", encoding="utf-8") as a, open(f"{_BAKE}/bake-20261013-130739.csv", encoding="utf-8") as b:
        res = rbi.compare(a.read(), b.read())
    assert res["ok"], res["why"]
    assert res["common"] == 889 and res["only_newer"] == 1441 - 889 and res["only_older"] == 0
