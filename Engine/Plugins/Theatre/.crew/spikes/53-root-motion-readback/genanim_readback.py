"""Doc 53 / D16(1) read-back spike: does root motion in the SkelAnimation `root` joint survive
the TheatreAnimTake activation path and play correctly in UE?

THROWAWAY, test-scoped. Not a dispatchable handler, not part of theatre_py.

Runs in two places:
  * standalone (system python, usd-core): `generate`, `apply`, `verify`, `restore` - used to
    prove the files parse/compose and to pre-compute the numbers the lead checks in-editor.
  * UE Python console: same functions plus `ue_goto(frame)` / `ue_check()`, which read the
    generated USD stage actor's skeletal-mesh component.

Nothing here invents a UE<->USD conversion. Every world-space number is computed by pxr from the
real composed stage (UsdGeom XformCache + UsdSkel SkeletonQuery) and converted to UE with the
theatre_py helper `usd_loc_to_ue` / `usd_dir_to_ue`. The only authored transform is the root
joint's local (== skeleton-space) matrix, obtained by inverting the Skeleton prim's composed
local-to-world, so it is correct for whatever the slot / SkelRoot transforms happen to be.

POST-D18 (doc 51 D18, 2026-09-25): the Manny dprim binding bug is fixed at the source in
`theatre_py.python.querylib.find_skel_root_in_asset` (it now returns the first Skeleton under the
SkelRoot that authors its own `skel:animationSource`, else the SkelRoot itself, so a freshly-placed
or re-bound slot caches the correct `theatre:skelRootSuffix`). The earlier D18 approach - a standalone
`stagelib._repair_skel_binding` dry-run/apply tool that patched an already-published master in place -
was scrapped and reverted; that module no longer exists in theatre_py. The live sq02 data was instead
repaired directly by the main session on 2026-09-25 (editor closed): the kit Manny dprim was refreshed
to kitVersion 1.2.0 and sq02's (and sq03's) masters were rebound at the Skeleton, with hand-made
backups (`_backup_sq02_master_2026-09-25.usda`, `_backup_manny_2026-09-25/`) left next to the
originals. This spike does not re-derive "repaired" from any tool or module - it reads the live
composed stage with pxr and compares two values directly: the cached `theatre:skelRootSuffix`-derived
leaf (`master_leaf_path`, what `load_skel_anim_to_layer` would target) against what UsdSkel actually
binds on the Skeleton (`bound_anim_path`, via `UsdSkel.Cache`/`UsdSkel.BindingAPI` in `_skel_query`).
After the repair these are `/manny/root/Animation` == `/manny/root/Animation`, so the two variants are
EXPECTED TO BE IDENTICAL: `literal` (the real handler) and `bound` (the same three atomics aimed at
the UsdSkel-resolved leaf) author the same lay edit and must read back the same rows. `generate`
refuses an unrepaired master unless `allow_unrepaired=True` (`--allow-unrepaired`), which reproduces
the pre-fix comparison (literal static, bound moving).

Test motion (choices of THIS spike, all two-way doors):
  * frames HOLD_FRAMES (0..12 after shot start) : stand still at the slot placement (time-origin check)
  * frames 12..96                               : root translates WALK_METRES along the character's
                                                  own rest-pose forward (heel->toe), on the stage's
                                                  ground plane (up component removed)
  * frames 48..52                               : root yaws +90 deg about skeleton up (right-handed,
                                                  i.e. a turn to the character's LEFT); translation
                                                  keeps its straight line, so it crab-walks after
  * every non-root joint                        : held at the Skeleton's restTransforms
"""
from __future__ import annotations

import argparse
import base64
import datetime as _dt
import json
import math
import os
import shutil
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

from pxr import Gf, Pcp, Sdf, Usd, UsdGeom, UsdSkel, Vt

SPIKE_DIR = Path(__file__).resolve().parent
# State (plan.json + pristine lay backup) is per publish root, so a selftest against a COPY can never
# leave a backup that a later real run would "restore" onto production.
STATE_DIR = SPIKE_DIR / "state"


def set_state_dir(path: str | Path) -> None:
    global STATE_DIR
    STATE_DIR = Path(path)


def _plan_path() -> Path:
    return STATE_DIR / "plan.json"


def _backup_dir() -> Path:
    return STATE_DIR / "backup"

THEATRE_PY_PARENT_DEFAULT = r"C:\dev\python"  # dir CONTAINING the theatre_py package
PUBLISH_ROOT_DEFAULT = r"C:\projects\bb3\publish"
SEQ, SHOT, SLOT = "sq02", "sh001", "/world/sq02/chr/hero1_1"
TAKE_TAG = "genanim_readback"          # clearly-not-production take id

HOLD_FRAMES = 12                        # 0.5 s at 24 fps
MOVE_END_FRAME = 96                     # 4.0 s at 24 fps
WALK_METRES = 20.0
YAW_DEG = 90.0
YAW_START, YAW_END = 48, 52             # frame offsets from shot start
CHECK_FRAMES = (0, 12, 24, 48, 72, 96)  # offsets reported to the lead

SKEL_TOPOLOGY_PROPS = ("joints", "scales", "skel:animationSource", "restTransforms",
                       "bindTransforms", "skel:joints", "skel:skeleton")


# ----------------------------------------------------------------------------------------------
# paths / theatre_py import
# ----------------------------------------------------------------------------------------------

@dataclass(frozen=True)
class ShotPaths:
    publish_root: Path

    @property
    def seq_dir(self) -> Path:
        return self.publish_root / "sequences" / SEQ

    @property
    def shot_root(self) -> Path:
        return self.seq_dir / SHOT / f"{SEQ}_{SHOT}.usda"

    @property
    def lay(self) -> Path:
        return self.seq_dir / SHOT / "lay" / "layout" / "v001" / f"{SEQ}_{SHOT}_lay_v001.usda"

    @property
    def master(self) -> Path:
        return self.seq_dir / "master" / f"{SEQ}_master.usda"

    @property
    def takes_dir(self) -> Path:
        return self.seq_dir / SHOT / "takes"

    def cache(self, version: int) -> Path:
        slot = SLOT.rsplit("/", 1)[-1]
        v = f"v{version:03d}"
        return (self.takes_dir / slot / TAKE_TAG / f"{TAKE_TAG}_{v}"
                / f"{SEQ}_{SHOT}_{slot}_{TAKE_TAG}_{v}.usda")


def _posix(p: Path | str) -> str:
    return str(p).replace("\\", "/")


def _import_theatre_py(theatre_py_parent: str):
    """Import theatre_py's real modules (never the plugin's theatre_dispatch: importing that
    standalone regenerates the git-tracked theatre_tools.json as a side effect)."""
    parent = os.environ.get("THEATRE_PY_API") or theatre_py_parent
    if parent not in sys.path:
        sys.path.append(parent)
    from theatre_py.python.utils import usd_conversion_utils as conv
    return conv


# ----------------------------------------------------------------------------------------------
# rig facts, read from the real composed stage
# ----------------------------------------------------------------------------------------------

@dataclass
class RigFacts:
    stage_up_axis: str
    meters_per_unit: float
    tcps: float
    shot_start: float
    shot_end: float
    skeleton_path: str
    skel_root_path: str
    bound_anim_path: str                 # what UsdSkel (and UE) actually binds to the Skeleton
    master_leaf_path: str                # what load_skel_anim_to_layer will target
    skel_root_suffix: Optional[str]
    joints: List[str]
    joint_source: str                    # layer that supplied Skeleton.joints
    master_joints_equal: bool
    rest_is_identity_at_root: bool
    skel_forward: List[float]            # heel->toe in skeleton space (unit, derived)
    skel_up: List[float]                 # stage up expressed in skeleton space (unit)
    skel_l2w: List[float]                # row-major 16
    slot_l2w: List[float]


def _m16(m: Gf.Matrix4d) -> List[float]:
    return [m[r][c] for r in range(4) for c in range(4)]


def _m_from16(v: Sequence[float]) -> Gf.Matrix4d:
    return Gf.Matrix4d(*v)


def _stage_up_vec(stage: Usd.Stage) -> Gf.Vec3d:
    return Gf.Vec3d(0, 1, 0) if UsdGeom.GetStageUpAxis(stage) == UsdGeom.Tokens.y else Gf.Vec3d(0, 0, 1)


def _find_skeleton(stage: Usd.Stage, slot: str) -> UsdSkel.Skeleton:
    found = [p for p in Usd.PrimRange(stage.GetPrimAtPath(slot)) if p.IsA(UsdSkel.Skeleton)]
    if len(found) != 1:
        raise RuntimeError(f"expected exactly one Skeleton under {slot}, found {[str(p.GetPath()) for p in found]}")
    return UsdSkel.Skeleton(found[0])


def _skel_query(stage: Usd.Stage, skel: UsdSkel.Skeleton) -> Tuple[UsdSkel.SkeletonQuery, str]:
    root = UsdSkel.Root.Find(skel.GetPrim())
    if not root:
        raise RuntimeError(f"no SkelRoot above {skel.GetPath()}")
    cache = UsdSkel.Cache()
    cache.Populate(root, Usd.PrimDefaultPredicate)
    return cache.GetSkelQuery(skel), str(root.GetPath())


def read_rig(stage: Usd.Stage) -> RigFacts:
    skel = _find_skeleton(stage, SLOT)
    query, skel_root_path = _skel_query(stage, skel)
    anim = query.GetAnimQuery()
    bound = str(anim.GetPrim().GetPath()) if anim else ""

    slot_prim = stage.GetPrimAtPath(SLOT)
    suffix_attr = slot_prim.GetAttribute("theatre:skelRootSuffix")
    suffix = suffix_attr.Get() if suffix_attr and suffix_attr.HasAuthoredValue() else None
    master_leaf = f"{SLOT}{suffix}/Animation" if suffix else ""

    joints = [str(j) for j in skel.GetJointsAttr().Get()]
    joint_src = skel.GetJointsAttr().GetPropertyStack(Usd.TimeCode.Default())[0].layer.identifier
    master_joints_equal = False
    if master_leaf and stage.GetPrimAtPath(master_leaf):
        mj = stage.GetPrimAtPath(master_leaf).GetAttribute("joints").Get()
        master_joints_equal = mj is not None and [str(j) for j in mj] == joints

    rest = skel.GetRestTransformsAttr().Get()
    if rest is None or len(rest) != len(joints):
        raise RuntimeError("Skeleton.restTransforms missing or wrong length")
    root_identity = Gf.IsClose(rest[0], Gf.Matrix4d(1), 1e-9)

    topo = UsdSkel.Topology(Vt.TokenArray(joints))
    skel_space = UsdSkel.ConcatJointTransforms(topo, rest)
    leaf = [j.rsplit("/", 1)[-1] for j in joints]

    def pos(name: str) -> Gf.Vec3d:
        return skel_space[leaf.index(name)].ExtractTranslation()

    start = stage.GetStartTimeCode()
    xf0 = UsdGeom.XformCache(start)
    xf1 = UsdGeom.XformCache(stage.GetEndTimeCode())
    s_l2w = xf0.GetLocalToWorldTransform(skel.GetPrim())
    if not Gf.IsClose(s_l2w, xf1.GetLocalToWorldTransform(skel.GetPrim()), 1e-9):
        raise RuntimeError("Skeleton local-to-world is animated; this spike assumes a static slot placement")
    inv = s_l2w.GetInverse()
    skel_up = inv.TransformDir(_stage_up_vec(stage)).GetNormalized()
    heel = (pos("foot_l") + pos("foot_r")) * 0.5
    toe = (pos("ball_l") + pos("ball_r")) * 0.5
    fwd = toe - heel
    fwd = (fwd - skel_up * Gf.Dot(fwd, skel_up)).GetNormalized()

    return RigFacts(
        stage_up_axis=str(UsdGeom.GetStageUpAxis(stage)),
        meters_per_unit=UsdGeom.GetStageMetersPerUnit(stage),
        tcps=stage.GetTimeCodesPerSecond(),
        shot_start=start, shot_end=stage.GetEndTimeCode(),
        skeleton_path=str(skel.GetPath()), skel_root_path=skel_root_path,
        bound_anim_path=bound, master_leaf_path=master_leaf, skel_root_suffix=suffix,
        joints=joints, joint_source=joint_src, master_joints_equal=master_joints_equal,
        rest_is_identity_at_root=root_identity,
        skel_forward=list(fwd), skel_up=list(skel_up),
        skel_l2w=_m16(s_l2w), slot_l2w=_m16(xf0.GetLocalToWorldTransform(slot_prim)),
    )


# ----------------------------------------------------------------------------------------------
# motion (pure)
# ----------------------------------------------------------------------------------------------

def _smooth_fraction(f: float, a: float, b: float) -> float:
    if f <= a:
        return 0.0
    if f >= b:
        return 1.0
    return (f - a) / (b - a)


def root_local(rig: RigFacts, offset: float) -> Tuple[Gf.Vec3f, Gf.Quatf]:
    """Root joint local (== skeleton-space) translation/rotation at `offset` frames after shot start."""
    s_l2w = _m_from16(rig.skel_l2w)
    inv = s_l2w.GetInverse()
    up_world = Gf.Vec3d(0, 1, 0) if rig.stage_up_axis == "Y" else Gf.Vec3d(0, 0, 1)
    fwd_world = s_l2w.TransformDir(Gf.Vec3d(*rig.skel_forward))
    fwd_world = (fwd_world - up_world * Gf.Dot(fwd_world, up_world)).GetNormalized()
    dist_units = WALK_METRES / rig.meters_per_unit * _smooth_fraction(offset, HOLD_FRAMES, MOVE_END_FRAME)
    w0 = s_l2w.Transform(Gf.Vec3d(0, 0, 0))            # where the root sits with no motion
    target_world = w0 + fwd_world * dist_units
    t_skel = inv.Transform(target_world)
    yaw = YAW_DEG * _smooth_fraction(offset, YAW_START, YAW_END)
    q = Gf.Rotation(Gf.Vec3d(*rig.skel_up), yaw).GetQuat()
    return Gf.Vec3f(t_skel), Gf.Quatf(q)


def build_samples(rig: RigFacts, rest: Sequence[Gf.Matrix4d]):
    rest_t, rest_r, rest_s = UsdSkel.DecomposeTransforms(Vt.Matrix4dArray(list(rest)))
    frames = [rig.shot_start + i for i in range(0, MOVE_END_FRAME + 1)]
    out = []
    for f in frames:
        t = Vt.Vec3fArray(rest_t)
        r = Vt.QuatfArray(rest_r)
        t[0], r[0] = root_local(rig, f - rig.shot_start)
        out.append((f, t, r))
    return out, Vt.Vec3hArray(rest_s)


# ----------------------------------------------------------------------------------------------
# cache writer
# ----------------------------------------------------------------------------------------------

def next_cache_path(paths: ShotPaths) -> Path:
    v = 1
    while paths.cache(v).exists() or Sdf.Layer.Find(_posix(paths.cache(v))):
        v += 1
    return paths.cache(v)


def write_cache(stage: Usd.Stage, rig: RigFacts, cache_path: Path) -> None:
    skel = UsdSkel.Skeleton(stage.GetPrimAtPath(rig.skeleton_path))
    rest = skel.GetRestTransformsAttr().Get()
    samples, scales = build_samples(rig, rest)
    cache_path.parent.mkdir(parents=True, exist_ok=True)
    layer = Sdf.Layer.CreateNew(_posix(cache_path))
    cstage = Usd.Stage.Open(layer)
    UsdGeom.SetStageUpAxis(cstage, UsdGeom.GetStageUpAxis(stage))
    UsdGeom.SetStageMetersPerUnit(cstage, rig.meters_per_unit)
    cstage.SetTimeCodesPerSecond(rig.tcps)
    cstage.SetFramesPerSecond(stage.GetFramesPerSecond())
    cstage.SetStartTimeCode(samples[0][0])
    cstage.SetEndTimeCode(samples[-1][0])
    anim = UsdSkel.Animation.Define(cstage, "/Animation")
    cstage.SetDefaultPrim(anim.GetPrim())
    layer.documentation = (
        "THROWAWAY doc-53 D16(1) read-back stub (.crew/spikes/53-root-motion-readback). NOT a bake.\n"
        f"joints = {rig.skeleton_path}.joints ({len(rig.joints)}) from {rig.joint_source}, same order.\n"
        "Non-root joints: Skeleton.restTransforms. Root joint: skeleton-space inverse of the composed\n"
        f"Skeleton local-to-world, hold {HOLD_FRAMES}f, walk {WALK_METRES} m to +{MOVE_END_FRAME}f, "
        f"yaw +{YAW_DEG} deg over +{YAW_START}..+{YAW_END}f.")
    anim.CreateJointsAttr(Vt.TokenArray(rig.joints))
    ta, ra = anim.CreateTranslationsAttr(), anim.CreateRotationsAttr()
    for f, t, r in samples:
        ta.Set(t, f)
        ra.Set(r, f)
    anim.CreateScalesAttr(scales)
    layer.Save()


# ----------------------------------------------------------------------------------------------
# expectations: read back through composition + UsdSkel (independent of how the cache was built)
# ----------------------------------------------------------------------------------------------

def readback(stage: Usd.Stage, conv, offsets: Sequence[int] = CHECK_FRAMES) -> Dict[str, Any]:
    skel = _find_skeleton(stage, SLOT)
    query, _ = _skel_query(stage, skel)
    anim = query.GetAnimQuery()
    leaf = [j.rsplit("/", 1)[-1] for j in query.GetJointOrder()]
    start = stage.GetStartTimeCode()
    rows = []
    for off in offsets:
        f = start + off
        xfc = UsdGeom.XformCache(f)
        world = query.ComputeJointWorldTransforms(xfc)  # time comes from the XformCache

        def wp(name: str, _w=world) -> Gf.Vec3d:
            return _w[leaf.index(name)].ExtractTranslation()

        heel = (wp("foot_l") + wp("foot_r")) * 0.5
        toe = (wp("ball_l") + wp("ball_r")) * 0.5
        d_ue = conv.usd_dir_to_ue(toe - heel, stage)
        rows.append({
            "offset": off, "frame": f,
            "root_ue_cm": [round(v, 3) for v in conv.usd_loc_to_ue(wp("root"), stage)],
            "pelvis_ue_cm": [round(v, 3) for v in conv.usd_loc_to_ue(wp("pelvis"), stage)],
            "facing_yaw_ue_deg": round(math.degrees(math.atan2(d_ue[1], d_ue[0])), 2),
        })
    samples: List[float] = list(anim.GetJointTransformTimeSamples()) if anim else []
    return {
        "bound_anim": str(anim.GetPrim().GetPath()) if anim else None,
        "joint_time_samples": [samples[0], samples[-1], len(samples)] if samples else [],
        "rows": rows,
    }


def lay_audit(lay: Sdf.Layer) -> Dict[str, Any]:
    """lay must stay payload-only: no property specs at all, only overs + payload arcs."""
    props, payloads, non_over = [], [], []

    def visit(path: Sdf.Path) -> None:
        if path.IsPropertyPath():
            props.append(str(path))
            return
        if path.IsPrimPath():
            spec = lay.GetPrimAtPath(path)
            if spec.specifier != Sdf.SpecifierOver:
                non_over.append(str(path))
            pl = spec.payloadList
            for p in list(pl.explicitItems) + list(pl.prependedItems) + list(pl.appendedItems):
                payloads.append([str(path), p.assetPath, str(p.primPath)])

    lay.Traverse(Sdf.Path.absoluteRootPath, visit)
    return {"property_specs": props, "payloads": payloads, "non_over_prims": non_over,
            "skel_topology_specs": [p for p in props if p.rsplit(".", 1)[-1] in SKEL_TOPOLOGY_PROPS]}


# ----------------------------------------------------------------------------------------------
# steps
# ----------------------------------------------------------------------------------------------

def generate(publish_root: str = PUBLISH_ROOT_DEFAULT,
             theatre_py_parent: str = THEATRE_PY_PARENT_DEFAULT,
             allow_unrepaired: bool = False) -> Dict[str, Any]:
    """Read the real rig, back up lay, write a NEW cache version, write plan.json."""
    conv = _import_theatre_py(theatre_py_parent)
    paths = ShotPaths(Path(publish_root))
    stage = Usd.Stage.Open(_posix(paths.shot_root))
    rig = read_rig(stage)
    repaired = rig.master_leaf_path == rig.bound_anim_path
    if not repaired and not allow_unrepaired:
        raise RuntimeError(
            f"master is NOT repaired (doc 51 D18): load_skel_anim_to_layer targets "
            f"{rig.master_leaf_path or '<no cached suffix>'} but UsdSkel binds {rig.bound_anim_path}. "
            "See RUN.md for repair status (theatre_py.python.querylib.find_skel_root_in_asset already "
            "fixes new bindings; an already-published master needs its slot re-bound), or pass "
            "--allow-unrepaired for the pre-fix comparison")
    if not rig.rest_is_identity_at_root:
        raise RuntimeError("root restTransform is not identity; root_local() does not handle that - stop")
    if not rig.master_joints_equal:
        raise RuntimeError("master Animation.joints != Skeleton.joints (name/order) - stop, joint order would scramble")

    prior = json.loads(_plan_path().read_text()) if _plan_path().exists() else None
    if prior and prior["publish_root"] != _posix(paths.publish_root):
        raise RuntimeError(f"state dir {STATE_DIR} belongs to {prior['publish_root']}; use another --state-dir")
    live = Sdf.Layer.Find(_posix(paths.lay))
    if live and live.dirty:
        raise RuntimeError("sh001 lay has UNSAVED in-memory edits; save the stage first so the backup is the real content")
    _backup_dir().mkdir(parents=True, exist_ok=True)
    lay_backup = _backup_dir() / paths.lay.name
    if not lay_backup.exists():                      # first backup wins: never overwrite the pristine copy
        shutil.copy2(paths.lay, lay_backup)
    takes_existed = prior["takes_dir_preexisted"] if prior else paths.takes_dir.exists()

    cache = next_cache_path(paths)
    write_cache(stage, rig, cache)

    s_l2w = _m_from16(rig.skel_l2w)
    fwd_ue = conv.usd_dir_to_ue(s_l2w.TransformDir(Gf.Vec3d(*rig.skel_forward)).GetNormalized(), stage)
    plan = {
        "created": _dt.datetime.now().isoformat(timespec="seconds"),
        "master_repaired_d18": repaired,
        "publish_root": _posix(paths.publish_root),
        "shot_root": _posix(paths.shot_root), "lay": _posix(paths.lay), "master": _posix(paths.master),
        "lay_backup": _posix(lay_backup), "cache": _posix(cache),
        "takes_dir": _posix(paths.takes_dir), "takes_dir_preexisted": bool(takes_existed),
        "slot": SLOT, "rig": {k: v for k, v in asdict(rig).items() if k != "joints"},
        "joint_count": len(rig.joints), "first_joint": rig.joints[0], "last_joint": rig.joints[-1],
        "character_forward_ue": [round(v, 6) for v in fwd_ue],
        "motion": {"hold_frames": HOLD_FRAMES, "move_end_frame": MOVE_END_FRAME, "walk_m": WALK_METRES,
                   "yaw_deg": YAW_DEG, "yaw_frames": [YAW_START, YAW_END]},
    }
    # Expectations, derived WITHOUT touching lay on disk: the same payload authored in the stage's
    # in-memory session layer, then read back through UsdSkel (the query UE's translator also uses).
    plan["expected"] = {}
    for variant, leaf in (("literal", rig.master_leaf_path), ("bound", rig.bound_anim_path)):
        rb = session_readback(paths, leaf, cache, conv)
        plan["expected"][variant] = {"payload_drives_skeleton": rb["bound_anim"] == leaf, **rb}
    if repaired and plan["expected"]["literal"] != plan["expected"]["bound"]:
        raise RuntimeError("master is repaired but literal and bound expectations differ - stop")
    _plan_path().write_text(json.dumps(plan, indent=2))
    return plan


def session_readback(paths: ShotPaths, leaf: str, cache: Path, conv) -> Dict[str, Any]:
    stage = Usd.Stage.Open(_posix(paths.shot_root))
    with Usd.EditContext(stage, stage.GetSessionLayer()):
        stage.OverridePrim(leaf).GetPayloads().AddPayload(Sdf.Payload(_posix(cache), "/Animation"))
    return readback(stage, conv)


def _load_plan() -> Dict[str, Any]:
    if not _plan_path().exists():
        raise RuntimeError(f"{_plan_path()} missing - run generate first")
    return json.loads(_plan_path().read_text())


def _leaf_for(plan: Dict[str, Any], variant: str) -> str:
    if variant == "literal":
        return plan["rig"]["master_leaf_path"]
    if variant == "bound":
        return plan["rig"]["bound_anim_path"]
    raise ValueError(f"variant must be 'literal' or 'bound', got {variant!r}")


def apply(variant: str, call: Callable[[str, list, dict], Any]) -> str:
    """Author the lay payload.

    literal: animlib.load_skel_anim_to_layer(lay, slot, cache) - byte-for-byte the call
             UTheatreStatics::AddAnimationToLayer makes for a non-camera TheatreAnimTake.
    bound  : the SAME three atomics load_skel_anim_to_layer runs after leaf resolution
             (build_prim_hierarchy_over -> remove_payload -> add_payload(/Animation, relative)),
             aimed at the SkelAnimation UsdSkel actually binds to the Skeleton.
    """
    plan = _load_plan()
    lay, slot, cache = plan["lay"], plan["slot"], plan["cache"]
    if variant == "literal":
        call("animlib.load_skel_anim_to_layer", [lay, slot, cache], {})
    else:
        leaf = _leaf_for(plan, "bound")
        call("primlib.build_prim_hierarchy_over", [lay, leaf], {})
        call("primlib.remove_payload", [lay, leaf], {})
        call("primlib.add_payload", [lay, leaf, cache], {"target_prim_path": "/Animation", "make_relative": True})
    return _leaf_for(plan, variant)


def reset_lay() -> str:
    """Put lay back to the pristine backup, in place on the LIVE layer (so a running UE stage re-composes),
    after snapshotting its current live content. Keeps the cache, so another variant can be applied."""
    plan = _load_plan()
    lay_path, backup = plan["lay"], Path(plan["lay_backup"])
    if not backup.exists():
        raise RuntimeError(f"backup {backup} missing - refusing to guess the original lay content")
    snap = _backup_dir() / f"lay_before_reset_{_dt.datetime.now():%Y%m%d_%H%M%S_%f}.usda"
    layer = Sdf.Layer.FindOrOpen(lay_path)
    snap.write_text(layer.ExportToString())          # live content, so even an unsaved edit is kept
    if not layer.ImportFromString(backup.read_text()):
        raise RuntimeError("ImportFromString failed on lay")
    layer.Save()
    identical = Path(lay_path).read_bytes() == backup.read_bytes()
    return f"lay reset (byte-identical to backup: {identical}); previous content saved as {snap.name}"


def restore() -> str:
    """Full cleanup: reset_lay(), delete this spike's cache directory, and remove takes/ dirs only if this
    spike created them."""
    plan = _load_plan()
    msg = reset_lay()
    slot_dir = Path(plan["takes_dir"]) / plan["slot"].rsplit("/", 1)[-1]
    tag_dir = slot_dir / TAKE_TAG
    if tag_dir.exists():
        try:
            shutil.rmtree(tag_dir)
        except OSError as exc:
            raise RuntimeError(f"lay IS restored, but could not delete {tag_dir} ({exc}); "
                               "delete it by hand after closing the editor") from exc
    if not plan["takes_dir_preexisted"]:
        for d in (slot_dir, Path(plan["takes_dir"])):
            if d.exists() and not any(d.iterdir()):
                d.rmdir()
    return f"{msg}; cache dir removed"


def verify(variant: str, theatre_py_parent: str = THEATRE_PY_PARENT_DEFAULT) -> Dict[str, Any]:
    conv = _import_theatre_py(theatre_py_parent)
    plan = _load_plan()
    stage = Usd.Stage.Open(plan["shot_root"])
    lay = Sdf.Layer.FindOrOpen(plan["lay"])
    rb = readback(stage, conv)
    leaf = _leaf_for(plan, variant)
    leaf_prim = stage.GetPrimAtPath(leaf)
    arcs = []
    for arc in Usd.PrimCompositionQuery(leaf_prim).GetCompositionArcs():
        if arc.GetArcType() == Pcp.ArcTypePayload and arc.GetIntroducingLayer() == lay:
            arcs.append(_posix(arc.GetTargetNode().layerStack.identifier.rootLayer.realPath))
    tr = leaf_prim.GetAttribute("translations")
    return {
        "variant": variant, "payload_leaf": leaf,
        "lay_payload_targets_resolved": arcs,
        "leaf_translations_from": [_posix(sp.layer.identifier).rsplit("/", 1)[-1]
                                   for sp in tr.GetPropertyStack(Usd.TimeCode.EarliestTime())] if tr else [],
        "skeleton_bound_to": rb["bound_anim"],
        "payload_drives_skeleton": rb["bound_anim"] == leaf,
        "joint_time_samples[first,last,n]": rb["joint_time_samples"],
        "readback_rows": rb["rows"],
        "lay_audit": lay_audit(lay),
    }


# ----------------------------------------------------------------------------------------------
# UE-only
# ----------------------------------------------------------------------------------------------

def _ue_dispatch(cmd: str, args: list, kwargs: dict) -> Any:
    import __main__
    fn = getattr(__main__, "theatre_dispatch", None)
    if fn is None:
        from scripts.theatre_dispatch import theatre_dispatch as fn  # type: ignore
    payload = {"cmd": cmd, "args": args}
    if kwargs:
        payload["kwargs"] = kwargs
    b64 = base64.b64encode(json.dumps(payload).encode("utf-8")).decode("ascii")
    return fn(b64)


def _ue_stage_actor():
    import unreal
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.UsdStageActor)
    if len(actors) != 1:
        raise RuntimeError(f"expected 1 UsdStageActor, found {len(actors)}")
    return actors[0]


def ue_preflight() -> None:
    """Print what the editor has open; refuse to continue if sh001's lay is not in the stage."""
    plan = _load_plan()
    a = _ue_stage_actor()
    root = a.get_editor_property("root_layer").file_path
    print(f"stage actor root layer : {root}")
    print(f"stage actor transform  : {a.get_actor_transform()}")
    print(f"root motion handling   : {a.get_editor_property('root_motion_handling')}")
    rootl = Sdf.Layer.FindOrOpen(root)
    lay_in = any(Path(rootl.ComputeAbsolutePath(p)).resolve() == Path(plan["lay"]).resolve()
                 for p in rootl.subLayerPaths)
    print(f"sh001 lay in root's subLayers: {lay_in}")
    if not lay_in:
        raise RuntimeError("sh001 lay is not sublayered by the open stage - open shot sh001 first")


def ue_apply(variant: str = "bound") -> None:
    ue_preflight()
    leaf = apply(variant, _ue_dispatch)
    print(f"[{variant}] payload authored on {leaf}. Wait for the stage to re-translate, then ue_goto()/ue_check().")


def ue_goto(offset: int) -> None:
    a = _ue_stage_actor()
    plan = _load_plan()
    a.set_time(float(plan["rig"]["shot_start"] + offset))
    print(f"stage time -> {a.get_time()} (offset {offset}); run ue_check() as a SEPARATE command")


def _ue_skel_component():
    import unreal
    plan = _load_plan()
    a = _ue_stage_actor()
    for p in (plan["rig"]["skeleton_path"], plan["rig"]["skel_root_path"], plan["slot"]):
        comp = a.get_generated_component(p)
        if comp is None:
            continue
        cands = [comp] + list(comp.get_children_components(True))
        for c in cands:
            if isinstance(c, unreal.SkinnedMeshComponent) and c.get_bone_index("root") != -1:
                return c, p
    raise RuntimeError("no generated SkinnedMeshComponent with a 'root' bone found for hero1_1")


def ue_check() -> None:
    """Compare the live component to the pxr expectation at the CURRENT stage time."""
    import unreal
    plan = _load_plan()
    a = _ue_stage_actor()
    comp, via = _ue_skel_component()
    offset = round(a.get_time() - plan["rig"]["shot_start"])
    exp = {r["offset"]: r for r in plan["expected"]["bound"]["rows"]}

    def bone(n: str):
        if comp.get_bone_index(n) == -1:
            raise RuntimeError(f"bone {n} not on component - get_socket_location would silently return the component origin")
        v = comp.get_socket_location(n)
        return [v.x, v.y, v.z]

    root, pelvis = bone("root"), bone("pelvis")
    heel = [(x + y) / 2 for x, y in zip(bone("foot_l"), bone("foot_r"), strict=True)]
    toe = [(x + y) / 2 for x, y in zip(bone("ball_l"), bone("ball_r"), strict=True)]
    yaw = math.degrees(math.atan2(toe[1] - heel[1], toe[0] - heel[0]))
    origin, extent, radius = unreal.SystemLibrary.get_component_bounds(comp)
    print(f"component via {via}: {comp.get_name()} ({comp.get_class().get_name()})")
    print(f"stage time {a.get_time()} (offset {offset})")
    print(f"  root   UE cm : {[round(v, 2) for v in root]}")
    print(f"  pelvis UE cm : {[round(v, 2) for v in pelvis]}")
    print(f"  facing yaw   : {yaw:.2f} deg (heel->toe)")
    o3, e3 = [origin.x, origin.y, origin.z], [extent.x, extent.y, extent.z]
    outside = any(abs(r - o) > e for r, o, e in zip(root, o3, e3, strict=True))
    print(f"  bounds origin: {[round(v, 1) for v in o3]} extent {[round(v, 1) for v in e3]}"
          f"  (root outside bounds box: {outside})")
    if offset in exp:
        e = exp[offset]
        dr = math.dist(root, e["root_ue_cm"])
        dy = (yaw - e["facing_yaw_ue_deg"] + 180) % 360 - 180
        print(f"  EXPECTED root {e['root_ue_cm']}  -> error {dr:.2f} cm   facing {e['facing_yaw_ue_deg']} -> error {dy:.2f} deg"
              f"   {'PASS' if dr <= 1.0 and abs(dy) <= 2.0 else 'FAIL'}")
    else:
        print(f"  (no expectation stored for offset {offset}; expected offsets: {sorted(exp)})")


def ue_audit() -> None:
    """lay must stay payload-only (no joints/scales/skel:animationSource or any property spec)."""
    plan = _load_plan()
    print(json.dumps(lay_audit(Sdf.Layer.FindOrOpen(plan["lay"])), indent=2))


def ue_unapply() -> None:
    """Remove this spike's lay payload (lay back to backup), keep the cache for the next variant."""
    print(reset_lay())


def ue_restore() -> None:
    print(restore())


# ----------------------------------------------------------------------------------------------
# standalone CLI
# ----------------------------------------------------------------------------------------------

def _direct_call(theatre_py_parent: str) -> Callable[[str, list, dict], Any]:
    _import_theatre_py(theatre_py_parent)
    import importlib

    def call(cmd: str, args: list, kwargs: dict) -> Any:
        lib, name = cmd.split(".")
        return getattr(importlib.import_module(f"theatre_py.python.{lib}.{name}"), name)(*args, **kwargs)
    return call


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("step", choices=["generate", "apply", "verify", "reset-lay", "restore", "selftest"])
    ap.add_argument("--variant", choices=["literal", "bound"], default="bound")
    ap.add_argument("--publish-root", default=PUBLISH_ROOT_DEFAULT)
    ap.add_argument("--theatre-py-parent", default=THEATRE_PY_PARENT_DEFAULT)
    ap.add_argument("--state-dir", default=str(STATE_DIR))
    ap.add_argument("--allow-unrepaired", action="store_true",
                    help="run against a master NOT yet repaired for doc 51 D18 (pre-fix comparison)")
    a = ap.parse_args(argv)
    set_state_dir(a.state_dir)
    call = _direct_call(a.theatre_py_parent)
    if a.step == "generate":
        print(json.dumps(generate(a.publish_root, a.theatre_py_parent, a.allow_unrepaired), indent=2))
    elif a.step == "apply":
        print("payload on", apply(a.variant, call))
    elif a.step == "verify":
        print(json.dumps(verify(a.variant, a.theatre_py_parent), indent=2))
    elif a.step == "reset-lay":
        print(reset_lay())
    elif a.step == "restore":
        print(restore())
    elif a.step == "selftest":
        plan = generate(a.publish_root, a.theatre_py_parent, a.allow_unrepaired)
        print("GENERATE:", json.dumps({k: plan[k] for k in ("cache", "master_repaired_d18", "joint_count",
                                                           "first_joint", "last_joint",
                                                           "character_forward_ue")}, indent=2))
        print("RIG:", json.dumps(plan["rig"], indent=2))
        print("EXPECTED (session-layer, no disk write):", json.dumps(plan["expected"], indent=2))
        verified: Dict[str, Dict[str, Any]] = {}
        for variant in ("literal", "bound"):
            apply(variant, call)                      # the REAL theatre_py handlers, writing the copy's lay
            res = verify(variant, a.theatre_py_parent)
            print(f"VERIFY {variant} (lay on disk):", json.dumps(res, indent=2))
            exp = plan["expected"][variant]
            same = (res["readback_rows"] == exp["rows"]
                    and res["payload_drives_skeleton"] == exp["payload_drives_skeleton"])
            print(f"disk-composed read-back == session-layer expectation for {variant}: {same}")
            if not same:
                raise RuntimeError(f"{variant}: on-disk authoring disagrees with the expectation")
            lay_now = Path(plan["lay"]).read_text()
            print(f"LAY after {variant}:\n{lay_now}")
            verified[variant] = {"res": res, "lay": lay_now}
            print("RESET:", reset_lay())
        if plan["master_repaired_d18"]:
            lit, bnd = verified["literal"], verified["bound"]
            same = (lit["lay"] == bnd["lay"] and lit["res"]["readback_rows"] == bnd["res"]["readback_rows"]
                    and lit["res"]["payload_drives_skeleton"] and bnd["res"]["payload_drives_skeleton"])
            print(f"POST-D18: literal and bound identical (lay text, rows, both drive the skeleton): {same}")
            if not same:
                raise RuntimeError("repaired master, but literal and bound differ on disk")
        print("RESTORE:", restore())
    return 0


if __name__ == "__main__":
    sys.exit(main())
