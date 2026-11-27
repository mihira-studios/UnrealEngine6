"""Doc 137 slice S0 - the go / no-go spike for D2 (where an unaccepted environment proposal lives).

Run in the Theatre editor, Set Design, on a scene that has a stage (format 3, writable, at least one shot):

    py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/envproposal_spike.py"

Optional argument `noswitch` skips check 5 (the Set -> Shot -> Set Design round trip; see "Check 5 writes" below).

UNATTENDED: the line returns at once and the spike runs on Slate ticks (about a minute; longer if the catalog sample is
heavy). Do not touch the editor until the log prints "ENVSPIKE VERDICT". It prints a PASS / FAIL table and writes
envproposal_spike_result.json next to this file.

WHAT IT DOES (doc 137 section 3, option A):
  0. Preflight, nothing touched: the open stage actor + its pxr stage (h0_hand_probe / ue_bridge.find_stage_actor pattern),
     Set Design (edit target == master AND no scene_clips / shot lay on the root), writable, scene format, /world/{scope}/prp
     defined. Hashes EVERY file under the sequence folder.
  1. Writes {RootPath}/{proj}/work/envproposal/{seq}/spike_proposal.usda: under /world/{scope}/prp/ it DEFINES
       envspike_kit      def Xform, payload = the blockout kit cube IN PLACE, absolute path (stands in for a T: asset)
       envspike_draft    def Xform, payload = a copy of the kit cube in the work area, RELATIVE path (a Generate-It draft)
       envspike_catalog  def Xform, payload = the first real catalog prop master already payloads (absolute; optional)
     and sublayers it at index 0 of the stage's SESSION layer. Waits for the stage actor to generate components, reports
     component class, materials (real vs override / ghost / engine default), mesh + material packages, bounds.
  2. Saving: the sequence's unsaved-layer set (a Python mirror of CollectUnsavedSequenceLayers, TheatreStatics.cpp:414)
     must be unchanged by the attach; master text must not mention the proposal. Then, ONLY if nothing in the sequence was
     unsaved before the spike, it runs the save path: the Python half C++ SaveStage dispatches (save_root_layer, the
     exact handler) + the mirrored layer loop. Proves master's bytes AND mtime unchanged.
  3. Level save / autosave: dirty map / content packages before vs after the attach; whether the generated actors are
     transient (absent from EditorActorSubsystem.get_all_level_actors, which skips RF_Transient); which dirty USD layers the
     USD stage editor's PreSaveWorld hook would offer to save; the engine autosave + USD save-dialog settings.
  4. Detaching: removes the session sublayer; components, actors and the session sublayer list must return to baseline.
  5. Shot Design: a CONTROL round trip with no proposal (Theatre's own writes), then the same round trip with the proposal
     attached. Reports SURVIVED / DROPPED, and asserts the files written by the round trip are byte-identical with and
     without the proposal (the doc's "scene manifest regenerated with a proposal attached is byte-identical").
  Finally (always, also after an error): detach, delete the spike file + draft copy + the folders it created, re-hash.

NON-DESTRUCTIVE BY CONSTRUCTION:
  - Every write of the spike is OUTSIDE the sequence folder (asserted) and every scene layer is only READ, except:
  - the save test, which runs only when no sequence layer and no edit target is dirty before AND after the attach. Then
    save_root_layer -> master.Save() is a no-op (Sdf skips a clean layer whose file exists) and the mirrored loop is empty;
    hashes + master mtime prove it. If anything was unsaved, it is SKIPPED (it would save the lead's work for them).
  - Check 5 writes: entering Shot Design is NOT read-only in Theatre itself - enter_shot_design re-exports the scene
    manifest and may re-save scene clips (stagelib/enter_shot_design.py:66-70). Those writes are Theatre's, made by the
    control round BEFORE the proposal is attached, and they are attributed so in the table. `noswitch` avoids them.
  - The session-layer edit runs outside any transaction (the console `py` line opens none), so UUsdTransactor records
    nothing (see UTheatreStatics::EnterShotDesign's comment, TheatreStatics.cpp:1262-1285, for why that matters).

The C++ SaveStage itself is not callable from Python (not a UFUNCTION, no console twin); the mirror is stated as such in
the results. Agents do not run this; the lead does.
"""
import base64
import builtins
import hashlib
import json
import os
import shutil
import sys
import time
import traceback
from datetime import datetime, timezone

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)

from pxr import Sdf, UsdGeom, UsdUtils  # noqa: E402
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402
from theatre_py.python.utils import ue_bridge  # noqa: E402
from theatre_py.python.utils import write_guard  # noqa: E402
from theatre_py.python.utils.scene_format import find_sequence_dir, read_scene_format  # noqa: E402
from theatre_py.python.utils.usd_conversion_utils import ue_loc_to_usd_d  # noqa: E402
from theatre_py.python.utils.usd_utils import find_master_layer  # noqa: E402
from theatre_py.python.stagelib._shot_root_guard import is_shot_lay_entry  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
PLUGIN_ROOT = os.path.dirname(os.path.dirname(HERE))
KIT_CUBE_DIR = os.path.join(PLUGIN_ROOT, "Content", "BlockoutKit", "props", "cube")
RESULT_PATH = os.path.join(HERE, "envproposal_spike_result.json")

SPIKE_FILE = "spike_proposal.usda"
DRAFT_DIR = "spike_draft_cube"
PREFIX = "envspike_"
# UE world cm. Spaced 3 m apart so the three are told apart in the viewport; their position is irrelevant to the checks.
LOCATIONS = {"kit": (0.0, 0.0, 0.0), "draft": (300.0, 0.0, 0.0), "catalog": (600.0, 0.0, 0.0)}

WAIT_GENERATE_S = 120.0
WAIT_GONE_S = 60.0
WAIT_MODE_S = 45.0
SETTLE_TICKS = 30
NO_SWITCH = "noswitch" in [a.lower() for a in sys.argv[1:]]
_RUN_FLAG = "_theatre_envproposal_spike_running"


# --------------------------------------------------------------------------------------------------------- small helpers

def log(msg):
    unreal.log("ENVSPIKE " + msg)


def warn(msg):
    unreal.log_warning("ENVSPIKE " + msg)


def slash(path):
    return os.path.abspath(str(path)).replace("\\", "/")


def key(path):
    """Comparison key for a filesystem path (Windows: case-insensitive)."""
    return os.path.normcase(os.path.abspath(str(path))).replace("\\", "/")


def is_under(path, directory):
    return key(path).startswith(key(directory).rstrip("/") + "/")


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def console(cmd):
    log(f"console: {cmd}")
    unreal.SystemLibrary.execute_console_command(world(), cmd)


def dispatch(cmd, *args, **kwargs):
    payload = {"cmd": cmd, "args": list(args)}
    if kwargs:
        payload["kwargs"] = kwargs
    return theatre_dispatch(base64.b64encode(json.dumps(payload).encode("utf-8")).decode("ascii"))


def hash_tree(root):
    """{relative path: [sha256, size, mtime_ns]} for every file under root."""
    out = {}
    for dirpath, _dirs, files in os.walk(root):
        for name in files:
            full = os.path.join(dirpath, name)
            h = hashlib.sha256()
            with open(full, "rb") as f:
                for chunk in iter(lambda: f.read(1 << 20), b""):
                    h.update(chunk)
            st = os.stat(full)
            out[os.path.relpath(full, root).replace("\\", "/")] = [h.hexdigest(), st.st_size, st.st_mtime_ns]
    return out


def diff_hashes(before, after):
    changed = sorted(k for k in before.keys() & after.keys() if before[k][0] != after[k][0])
    touched = sorted(k for k in before.keys() & after.keys() if before[k][0] == after[k][0] and before[k][2] != after[k][2])
    return {"changed": changed, "added": sorted(after.keys() - before.keys()),
            "removed": sorted(before.keys() - after.keys()), "rewritten_same_bytes": touched}


def any_change(d):
    return bool(d["changed"] or d["added"] or d["removed"])


def unsaved_sequence_layers(stage, all_used=True):
    """Python mirror of CollectUnsavedSequenceLayers (TheatreStatics.cpp:414-446): every dirty, non-anonymous layer under
    the scene root's folder, never the root itself or the session layer. all_used=True = what SaveStage writes; False =
    the layer stack, what HasUnsavedStageChanges asks."""
    root_real = stage.GetRootLayer().realPath
    if not root_real:
        return []
    root_key = key(root_real)
    seq_dir = os.path.dirname(root_key) + "/"
    session = stage.GetSessionLayer()
    layers = stage.GetUsedLayers() if all_used else stage.GetLayerStack(includeSessionLayers=False)
    out = []
    for layer in layers:
        if not layer or layer.anonymous or not layer.dirty or (session and layer.identifier == session.identifier):
            continue
        real = layer.realPath
        if not real or key(real) == root_key or not key(real).startswith(seq_dir):
            continue
        out.append(slash(real))
    return sorted(set(out))


def has_unsaved_stage_changes(stage):
    """Mirror of UTheatreStatics::HasUnsavedStageChanges (TheatreStatics.cpp:449-463): the autosave / Save-badge test."""
    et = stage.GetEditTarget().GetLayer()
    return bool((et and et.dirty) or unsaved_sequence_layers(stage, all_used=False))


def stage_mode(stage):
    """set_design | shot_design | in_shot, read from the scene root's sublayers (the edit target alone cannot tell Set Design
    from Shot Design's scene view: both target master)."""
    subs = list(stage.GetRootLayer().subLayerPaths)
    if any(is_shot_lay_entry(s) for s in subs):
        return "in_shot"
    if any(s.replace("\\", "/").endswith("_scene_clips.usda") for s in subs):
        return "shot_design"
    return "set_design"


def dirty_packages():
    out = {"maps": [], "content": []}
    try:
        out["maps"] = sorted(p.get_name() for p in unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages())
        out["content"] = sorted(p.get_name() for p in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages())
    except Exception as exc:  # noqa: BLE001 - reported, never fatal
        out["error"] = repr(exc)
    return out


def all_actors():
    # GameplayStatics, NOT EditorActorSubsystem: the latter skips RF_Transient, i.e. every USD-generated actor
    # (memory: theatre-usd-actor-enumeration-rf-transient).
    return list(unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.Actor))


def level_actor_paths():
    """Path names of the actors a level save would serialize (EditorActorSubsystem skips RF_Transient)."""
    try:
        subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        return {a.get_path_name() for a in subsystem.get_all_level_actors()}
    except Exception:  # noqa: BLE001
        return None


def setting(cls_name, prop):
    try:
        cls = getattr(unreal, cls_name)
        return str(unreal.get_default_object(cls).get_editor_property(prop))
    except Exception as exc:  # noqa: BLE001
        return f"<unreadable: {exc!r}>"


def _material_info(m):
    if m is None:
        return None
    info = {"name": m.get_name(), "path": m.get_path_name(), "package": m.get_outermost().get_name(),
            "class": m.get_class().get_name()}
    try:
        if isinstance(m, unreal.MaterialInstance):
            parent = m.get_editor_property("parent")
            info["parent"] = parent.get_path_name() if parent else None
        base = m.get_base_material()
        info["base"] = base.get_path_name() if base else None
    except Exception:  # noqa: BLE001
        pass
    return info


def describe_component(c, level_paths):
    d = {"component": c.get_name(), "class": c.get_class().get_name(), "path": c.get_path_name()}
    owner = c.get_owner()
    d["owner"] = owner.get_path_name() if owner else None
    d["owner_class"] = owner.get_class().get_name() if owner else None
    d["owner_saved_with_level"] = (None if level_paths is None or owner is None else owner.get_path_name() in level_paths)
    origin, extent, _ = unreal.SystemLibrary.get_component_bounds(c)
    d["bounds_min"] = [round(origin.x - extent.x, 2), round(origin.y - extent.y, 2), round(origin.z - extent.z, 2)]
    d["bounds_max"] = [round(origin.x + extent.x, 2), round(origin.y + extent.y, 2), round(origin.z + extent.z, 2)]
    d["bounds_size_cm"] = [round(2 * extent.x, 2), round(2 * extent.y, 2), round(2 * extent.z, 2)]
    try:
        n = c.get_num_materials()
        d["materials"] = [_material_info(c.get_material(i)) for i in range(n)]
    except Exception as exc:  # noqa: BLE001
        d["materials_error"] = repr(exc)
    try:
        overrides = c.get_editor_property("override_materials")
        d["override_materials"] = [o.get_path_name() if o else None for o in overrides]
    except Exception:  # noqa: BLE001
        d["override_materials"] = "<not readable>"
    if isinstance(c, unreal.StaticMeshComponent):
        mesh = c.get_editor_property("static_mesh")
        d["mesh"] = mesh.get_path_name() if mesh else None
        d["mesh_package"] = mesh.get_outermost().get_name() if mesh else None
    return d


def material_verdict(comps):
    """(ok, reason): every primitive has >= 1 material, none is an engine default / ghost, no override slot is set."""
    if not comps:
        return False, "no primitive component"
    for d in comps:
        mats = d.get("materials") or []
        if not mats or any(m is None for m in mats):
            return False, f"{d['component']}: missing material"
        for m in mats:
            p = (m.get("path") or "").lower()
            if p.startswith("/engine/enginematerials/"):
                return False, f"{d['component']}: engine default material {m['path']}"
            if "ghost" in p:
                return False, f"{d['component']}: ghost material {m['path']}"
        ov = d.get("override_materials")
        if isinstance(ov, list) and any(o for o in ov):
            return False, f"{d['component']}: override material(s) {ov}"
    return True, "real materials, no overrides"


# ------------------------------------------------------------------------------------------------------------ the spike

class Spike:
    def __init__(self):
        self.t0 = time.monotonic()
        self.res = {"script": slash(__file__), "started_utc": datetime.now(timezone.utc).isoformat(),
                    "no_switch": NO_SWITCH, "checks": {}, "notes": [], "snapshots": {}}
        self.rows = []
        self.actor = None
        self.root_real = None
        self.seq_dir = None
        self.spike_path = None
        self.layer = None              # the spike layer: held so Sdf's weak registry keeps the one we wrote
        self.attached = False
        self.switched_to_shot = False
        self.created_dirs = []
        self.prims = {}                # role -> prim path
        self.hashes = {}               # phase -> hash tree (ordered by insertion)

    # ---- plumbing
    def stage(self):
        """The editor's pxr stage, re-found every time (a mode switch could reopen it)."""
        want = key(self.root_real)
        for s in UsdUtils.StageCache.Get().GetAllStages():
            rl = s.GetRootLayer()
            if rl and rl.realPath and key(rl.realPath) == want:
                return s
        raise RuntimeError(f"the editor stage for {self.root_real} is not in the USD stage cache any more")

    def check(self, cid, status, summary, **evidence):
        self.res["checks"][cid] = {"status": status, "summary": summary, **evidence}
        self.rows.append((cid, status, summary))
        log(f"[{cid}] {status} - {summary}")

    def snapshot(self, phase):
        t = time.monotonic()
        self.hashes[phase] = hash_tree(self.seq_dir)
        log(f"hashed {len(self.hashes[phase])} sequence files ({phase}, {time.monotonic() - t:.1f}s)")
        return self.hashes[phase]

    def generated(self, path):
        """Primitive components the stage actor generated for `path` (the prim's component and everything under it)."""
        comp = self.actor.get_generated_component(path)
        if comp is None:
            return None
        return [c for c in [comp] + list(comp.get_children_components(True)) if isinstance(c, unreal.PrimitiveComponent)]

    def all_generated(self):
        return all(self.generated(p) for p in self.prims.values())

    def none_generated(self):
        return all(self.actor.get_generated_component(p) is None for p in self.prims.values())

    def session_has_spike(self, stage):
        session = stage.GetSessionLayer()
        return any(key(session.ComputeAbsolutePath(e)) == key(self.spike_path) or key(e) == key(self.spike_path)
                   for e in session.subLayerPaths)

    # ---- preflight (synchronous; nothing is touched)
    def preflight(self):
        actors = list(unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.UsdStageActor))
        if not actors:
            raise RuntimeError("no USD stage actor in the level: open a scene first")
        self.actor = ue_bridge.find_stage_actor()
        if len(actors) > 1:
            self.res["notes"].append(f"{len(actors)} stage actors; using {self.actor.get_name()} (ue_bridge.find_stage_actor)")
        try:
            self.root_real = ue_bridge.get_stage_actor_root_layer_real_path(self.actor)
        except Exception:  # noqa: BLE001 - older build without TheatreStageRefreshLibrary
            self.root_real = str(self.actor.get_editor_property("root_layer").file_path)
        if not self.root_real:
            raise RuntimeError("the stage actor has no root layer on disk")
        stage = self.stage()
        self.seq_dir = slash(find_sequence_dir(self.root_real))
        if key(os.path.dirname(self.root_real)) != key(self.seq_dir):
            raise RuntimeError(f"the open root {self.root_real} is not a scene root in {self.seq_dir} (open the SCENE)")
        seq = os.path.basename(self.seq_dir)
        master = find_master_layer(stage)
        et = stage.GetEditTarget().GetLayer()
        mode = stage_mode(stage)
        if et.identifier != master.identifier or mode != "set_design":
            raise RuntimeError(f"not in Set Design (edit target {et.identifier}, root composition {mode}): switch to Set Design")
        ro = write_guard.read_only_reason(self.root_real)
        if ro:
            raise RuntimeError(f"the scene is read-only in this session ({ro}); the save checks need a writable scene")
        fmt = read_scene_format(master)

        default_prim = stage.GetDefaultPrim()
        if not default_prim or default_prim.GetName() != "world":
            raise RuntimeError(f"default prim is {default_prim.GetPath() if default_prim else None}, expected /world")
        scopes = [c.GetName() for c in default_prim.GetChildren()]
        scope = seq if seq in scopes else None
        if scope is None:
            with_prp = [s for s in scopes if stage.GetPrimAtPath(f"/world/{s}/prp")]
            if len(with_prp) != 1:
                raise RuntimeError(f"cannot tell the scene's scope under /world (children {scopes})")
            scope = with_prp[0]
        prp = stage.GetPrimAtPath(f"/world/{scope}/prp")
        if not prp or not prp.IsDefined():
            raise RuntimeError(f"/world/{scope}/prp is not defined on the stage")
        session = stage.GetSessionLayer()
        if not session:
            raise RuntimeError("the stage has no session layer")

        # The work area: {RootPath}/{proj}/work/envproposal/{seq}/ (doc 137 section 3.2). RootPath from the setting, else
        # the root the stage path implies (<root>/<proj>/publish/sequences/...), as e2e_place.project_root does.
        implied = slash(self.root_real).split("/publish/")[0]
        proj, implied_root = os.path.basename(implied), os.path.dirname(implied)
        configured = ""
        try:
            configured = str(unreal.get_default_object(unreal.TheatreStageSettings).get_editor_property("root_path").path)
        except Exception:  # noqa: BLE001
            pass
        proj_root = slash(configured) if configured else slash(implied_root)
        if configured and key(configured) != key(implied_root):
            self.res["notes"].append(f"RootPath setting {configured} differs from the root the stage path implies "
                                     f"{implied_root}; using the setting (doc 137 {{proj_root}})")
        work_dir = slash(os.path.join(proj_root, proj, "work", "envproposal", seq))
        self.spike_path = slash(os.path.join(work_dir, SPIKE_FILE))
        if is_under(self.spike_path, self.seq_dir) or self.spike_path.endswith("_master.usda"):
            raise RuntimeError(f"refusing: the work file {self.spike_path} would be inside the sequence folder")
        if not os.path.isfile(os.path.join(KIT_CUBE_DIR, "cube.usda")):
            raise RuntimeError(f"no blockout kit cube at {KIT_CUBE_DIR}")

        self.prims = {"kit": f"/world/{scope}/prp/{PREFIX}kit", "draft": f"/world/{scope}/prp/{PREFIX}draft"}
        catalog = self.find_catalog_payload(master, scope, proj_root)
        if catalog:
            self.prims["catalog"] = f"/world/{scope}/prp/{PREFIX}catalog"
        for p in self.prims.values():
            if stage.GetPrimAtPath(p):
                raise RuntimeError(f"{p} already exists on the stage; rename it or remove it first")

        # A spike file left attached by a crashed earlier run is ours: detach it before measuring the baseline.
        if self.session_has_spike(stage):
            self.res["notes"].append("a spike sublayer from an earlier run was still attached; detached it first")
            self.detach(stage)

        self.res.update(stage_root=slash(self.root_real), sequence_dir=self.seq_dir, sequence=seq, scope=scope,
                        master=slash(master.realPath), scene_format=fmt, proj_root=proj_root, proj=proj,
                        work_dir=work_dir, spike_layer=self.spike_path, prims=self.prims, catalog_sample=catalog,
                        stage_actor=self.actor.get_path_name())
        self.catalog = catalog
        self.scope = scope
        self.work_dir = work_dir
        self.master_path = slash(master.realPath)
        self.session_id0 = session.identifier
        self.session_subs0 = list(session.subLayerPaths)
        self.session_dirty0 = session.dirty
        self.unsaved0 = unsaved_sequence_layers(stage)
        self.et_dirty0 = et.dirty
        self.packages0 = dirty_packages()
        self.actor_count0 = len(all_actors())
        self.snapshot("0_start")
        self.res["baseline"] = {"unsaved_sequence_layers": self.unsaved0, "edit_target_dirty": self.et_dirty0,
                                "has_unsaved_stage_changes": has_unsaved_stage_changes(stage),
                                "session_layer": self.session_id0, "session_sublayers": self.session_subs0,
                                "session_dirty": self.session_dirty0, "dirty_packages": self.packages0,
                                "actor_count": self.actor_count0}
        status = "PASS" if fmt == 3 else "WARN"
        self.check("PRE", status, f"{seq} scope {scope}, format {fmt}, Set Design, writable; "
                                  f"{len(self.unsaved0)} unsaved sequence layer(s) at start; "
                                  f"catalog sample: {catalog['asset'] if catalog else 'none found'}")
        if self.unsaved0 or self.et_dirty0:
            warn(f"the scene has unsaved work ({self.unsaved0 or 'edit target'}); the save test (check 2) will be "
                 "SKIPPED. Press Save, then re-run for a complete answer.")

    def find_catalog_payload(self, master, scope, proj_root):
        """The first prop / foliage master already payloads from OUTSIDE the project's local tree (a T: catalog asset),
        whose file exists: a real published asset with real materials, guaranteed to resolve on this machine."""
        for sub in ("prp", "fol"):
            parent = master.GetPrimAtPath(f"/world/{scope}/{sub}")
            if not parent:
                continue
            for child in parent.nameChildren:
                items = (list(child.payloadList.explicitItems) + list(child.payloadList.prependedItems)
                         + list(child.payloadList.appendedItems))
                for item in items:
                    if not item.assetPath:
                        continue
                    absolute = slash(master.ComputeAbsolutePath(item.assetPath))
                    if is_under(absolute, proj_root) or not os.path.isfile(absolute):
                        continue
                    return {"asset": absolute, "prim_path": str(item.primPath) if item.primPath else "",
                            "copied_from": str(child.path)}
        return None

    # ---- the proposal file
    def write_spike_files(self, stage):
        missing, d = [], self.work_dir                 # every ancestor this run creates, outermost first
        while not os.path.isdir(d):
            missing.insert(0, d)
            d = os.path.dirname(d)
        for d in missing:
            os.mkdir(d)
            self.created_dirs.append(slash(d))
        draft_dir = os.path.join(self.work_dir, DRAFT_DIR)
        if not os.path.isdir(draft_dir):
            shutil.copytree(KIT_CUBE_DIR, draft_dir)

        def translate(role):
            v = ue_loc_to_usd_d(list(LOCATIONS[role]), stage)
            return f"({v[0]!r}, {v[1]!r}, {v[2]!r})"

        def slot(role, asset, prim_path):
            target = f"<{prim_path}>" if prim_path else ""
            name = self.prims[role].rsplit("/", 1)[1]
            return (f'            def Xform "{name}" (\n'
                    f'                prepend payload = @{asset}@{target}\n'
                    f'            )\n'
                    f'            {{\n'
                    f'                custom string theatre:envProposal = "doc137-S0-spike"\n'
                    f'                double3 xformOp:translate = {translate(role)}\n'
                    f'                uniform token[] xformOpOrder = ["xformOp:translate"]\n'
                    f'            }}\n')

        slots = slot("kit", slash(os.path.join(KIT_CUBE_DIR, "cube.usda")), "/cube")
        slots += slot("draft", f"./{DRAFT_DIR}/cube.usda", "/cube")
        if self.catalog:
            slots += slot("catalog", self.catalog["asset"], self.catalog["prim_path"])
        text = ("#usda 1.0\n(\n"
                '    customLayerData = {\n'
                '        string "theatre:envProposalSpike" = "doc 137 S0 spike - safe to delete"\n'
                '    }\n'
                f'    metersPerUnit = {UsdGeom.GetStageMetersPerUnit(stage)!r}\n'
                f'    upAxis = "{UsdGeom.GetStageUpAxis(stage)}"\n'
                ")\n\n"
                'over "world"\n{\n'
                f'    over "{self.scope}"\n    {{\n'
                '        over "prp"\n        {\n'
                f"{slots}"
                "        }\n    }\n}\n")
        layer = Sdf.Layer.Find(self.spike_path)
        if layer is None:
            if os.path.exists(self.spike_path):
                os.remove(self.spike_path)
            layer = Sdf.Layer.CreateNew(self.spike_path)
        if layer is None or not layer.ImportFromString(text) or not layer.Save():
            raise RuntimeError(f"could not write {self.spike_path}")
        self.layer = layer
        self.res["spike_layer_text"] = text

    def attach(self, stage):
        """Index 0 of the SESSION layer's sublayers (absolute path: the session layer is anonymous)."""
        if self.layer is None:
            self.write_spike_files(stage)
        stage.GetSessionLayer().subLayerPaths.insert(0, self.spike_path)
        self.attached = True
        log(f"attached {self.spike_path} to session layer {stage.GetSessionLayer().identifier}")
        unloaded = []
        for p in self.prims.values():
            prim = stage.GetPrimAtPath(p)
            if not prim:
                raise RuntimeError(f"{p} did not compose from the session sublayer")
            if not prim.IsLoaded():
                unloaded.append(p)
                stage.Load(p)
        return unloaded

    def detach(self, stage):
        session = stage.GetSessionLayer()
        for entry in list(session.subLayerPaths):
            if key(session.ComputeAbsolutePath(entry)) == key(self.spike_path) or key(entry) == key(self.spike_path):
                session.subLayerPaths.remove(entry)
        self.attached = False
        log("detached the spike sublayer")

    # ---- the run (a generator: each `yield` waits one Slate tick)
    def wait_until(self, pred, timeout_s):
        t = time.monotonic()
        while True:
            value = pred()
            if value:
                return value
            if time.monotonic() - t > timeout_s:
                return value
            yield

    def wait_ticks(self, n):
        for _ in range(n):
            yield

    def run(self):
        # ---------------- 1. defining prims
        stage = self.stage()
        t = time.monotonic()
        unloaded = self.attach(stage)
        ok = yield from self.wait_until(self.all_generated, WAIT_GENERATE_S)
        yield from self.wait_ticks(5)
        gen_s = round(time.monotonic() - t, 2)
        level_paths = level_actor_paths()
        per_role = {}
        for role, p in self.prims.items():
            comps = self.generated(p) or []
            descs = [describe_component(c, level_paths) for c in comps]
            mat_ok, mat_reason = material_verdict(descs)
            sizes = [d["bounds_size_cm"] for d in descs]
            per_role[role] = {"prim": p, "components": descs, "materials_ok": mat_ok, "materials_reason": mat_reason,
                              "has_bounds": any(max(s) > 0.01 for s in sizes) if sizes else False}
        self.res["generated_seconds"] = gen_s
        self.res["payloads_needed_explicit_load"] = unloaded

        def role_line(role):
            r = per_role[role]
            if not r["components"]:
                return f"{role}: NOTHING generated"
            c = r["components"][-1]
            mats = ", ".join(m["name"] for m in (c.get("materials") or []) if m)
            return f"{role}: {c['class']} '{mats}' {c['bounds_size_cm']} cm"

        def role_ok(role):
            r = per_role[role]
            return bool(r["components"]) and r["materials_ok"] and r["has_bounds"]

        core_ok = role_ok("kit") and role_ok("draft")
        self.check("1", "PASS" if core_ok else "FAIL",
                   f"session-sublayer def prims generated in {gen_s}s: {role_line('kit')}; {role_line('draft')}"
                   + ("" if core_ok else f" | kit: {per_role['kit']['materials_reason']}; "
                                         f"draft: {per_role['draft']['materials_reason']}"),
                   per_prim=per_role, all_generated_before_timeout=bool(ok))
        if "catalog" in per_role:
            self.check("1c", "PASS" if role_ok("catalog") else "FAIL",
                       f"catalog sample {self.catalog['asset']}: {role_line('catalog')}; {per_role['catalog']['materials_reason']}")
        else:
            self.check("1c", "SKIP", "no catalog (T:) prop payload found in master to sample")

        # ---------------- 2. saving
        stage = self.stage()
        unsaved1 = unsaved_sequence_layers(stage)
        master = find_master_layer(stage)
        et_dirty1 = stage.GetEditTarget().GetLayer().dirty
        master_text = master.ExportToString()
        leaks = [w for w in (PREFIX, SPIKE_FILE, "envproposal") if w in master_text]
        sub_leaks = [lyr.identifier for lyr in stage.GetLayerStack(includeSessionLayers=False)
                     if any(SPIKE_FILE in e for e in lyr.subLayerPaths)]
        flags_ok = unsaved1 == self.unsaved0 and et_dirty1 == self.et_dirty0 and not leaks and not sub_leaks
        evidence = {"unsaved_before": self.unsaved0, "unsaved_after_attach": unsaved1,
                    "edit_target_dirty_before": self.et_dirty0, "edit_target_dirty_after": et_dirty1,
                    "has_unsaved_stage_changes_after_attach": has_unsaved_stage_changes(stage),
                    "master_mentions_proposal": leaks, "scene_layers_sublayering_it": sub_leaks,
                    "save_path": "C++ SaveStage is not Python-callable: ran its Python half (save_root_layer, the exact "
                                 "handler it dispatches) + a mirror of its CollectUnsavedSequenceLayers loop"}
        if not flags_ok:
            self.check("2", "FAIL", f"the attach changed the scene's save state (unsaved {self.unsaved0} -> {unsaved1}, "
                                    f"edit target dirty {self.et_dirty0} -> {et_dirty1}, master mentions {leaks}, "
                                    f"sublayered by {sub_leaks}); save NOT run", **evidence)
        elif self.unsaved0 or self.et_dirty0:
            self.check("2", "PARTIAL", "the attach dirtied nothing in the sequence and master never mentions it; save test "
                                       f"SKIPPED: the scene had unsaved work at start ({self.unsaved0 or 'edit target'}) "
                                       "that a save would write for the lead - press Save and re-run", **evidence)
        else:
            mtime0 = os.stat(self.master_path).st_mtime_ns
            ret = dispatch("save_root_layer", slash(self.root_real))
            looped = []
            for p in unsaved_sequence_layers(stage):         # empty by the precondition above; mirrored for completeness
                lyr = Sdf.Layer.Find(p)
                if lyr is not None:
                    looped.append(p)
                    lyr.Save()
            mtime1 = os.stat(self.master_path).st_mtime_ns
            d = diff_hashes(self.hashes["0_start"], self.snapshot("2_after_save_test"))
            saved_ok = not any_change(d) and not d["rewritten_same_bytes"] and mtime0 == mtime1
            self.check("2", "PASS" if saved_ok else "FAIL",
                       ("save path ran with the proposal attached: master + every sequence file byte-identical, master "
                        "not even rewritten" if saved_ok else f"save path changed files: {d}"),
                       save_root_layer_returned=ret, mirrored_loop_saved=looped, master_mtime_unchanged=mtime0 == mtime1,
                       file_diff=d, **evidence)

        # ---------------- 3. level save / autosave
        stage = self.stage()
        packages1 = dirty_packages()
        new_maps = sorted(set(packages1["maps"]) - set(self.packages0["maps"]))
        new_content = sorted(set(packages1["content"]) - set(self.packages0["content"]))
        owners = {}
        for r in per_role.values():
            for c in r["components"]:
                owners[c["owner"]] = c["owner_saved_with_level"]
        stage_actor_path = self.actor.get_path_name()
        persistent_owners = [o for o, saved in owners.items() if saved and o != stage_actor_path]
        asset_packages = sorted({m["package"] for r in per_role.values() for c in r["components"]
                                 for m in (c.get("materials") or []) if m}
                                | {c.get("mesh_package") for r in per_role.values() for c in r["components"]
                                   if c.get("mesh_package")})
        # A mesh / material in a saved /Game package would be captured by an asset save. Judged against how an EXISTING
        # placement is cached: if Theatre's asset cache puts every placed prop under the same /Game root, that is the
        # house norm for any placement, not something the proposal adds.
        baseline_roots = set()
        if self.catalog:
            for c in self.generated(self.catalog["copied_from"]) or []:
                bd = describe_component(c, None)
                for p in [m["package"] for m in (bd.get("materials") or []) if m] + [bd.get("mesh_package")]:
                    if p:
                        baseline_roots.add("/".join(p.split("/")[:3]))
        persistent_assets = [p for p in asset_packages if p.startswith("/Game")
                             and "/".join(p.split("/")[:3]) not in baseline_roots]
        usd_presave_rows = [{"layer": lyr.identifier, "anonymous": lyr.anonymous, "comment": lyr.comment}
                            for lyr in stage.GetUsedLayers() if lyr.dirty]
        lvl_ok = not new_content and not persistent_owners and not persistent_assets
        self.check("3", "PASS" if lvl_ok else "FAIL",
                   f"new dirty maps {new_maps or 'none'}, new dirty content {new_content or 'none'}; generated owners "
                   f"saved with the level: {persistent_owners or 'none'}; generated asset packages {asset_packages}; "
                   f"USD PreSaveWorld would visit {len(usd_presave_rows)} dirty layer(s)",
                   dirty_packages_after_attach=packages1, new_dirty_maps=new_maps, new_dirty_content=new_content,
                   generated_owners_saved_with_level=owners, generated_asset_packages=asset_packages,
                   usd_presave_world_dirty_layers=usd_presave_rows,
                   usd_show_save_layers_dialog_when_saving=setting("UsdProjectSettings", "show_save_layers_dialog_when_saving"),
                   engine_package_autosave=setting("EditorLoadingSavingSettings", "auto_save_enable"),
                   theatre_autosave="Theatre autosave = UTheatreStatics::SaveStage (TheatreEditor.cpp:650-671), "
                                    "fires only when HasUnsavedStageChanges - covered by check 2")

        # ---------------- 4. detaching
        stage = self.stage()
        self.detach(stage)
        gone = yield from self.wait_until(self.none_generated, WAIT_GONE_S)
        yield from self.wait_ticks(5)
        stage = self.stage()
        actors = all_actors()
        leftovers = [a.get_path_name() for a in actors if PREFIX in a.get_name() or PREFIX in a.get_actor_label()]
        still_prims = [p for p in self.prims.values() if stage.GetPrimAtPath(p)]
        session = stage.GetSessionLayer()
        unsaved4 = unsaved_sequence_layers(stage)
        detach_ok = (bool(gone) and not leftovers and not still_prims and len(actors) == self.actor_count0
                     and list(session.subLayerPaths) == self.session_subs0 and unsaved4 == self.unsaved0)
        self.check("4", "PASS" if detach_ok else "FAIL",
                   f"after detach: components gone {bool(gone)}, actors {len(actors)} (start {self.actor_count0}), "
                   f"leftover actors {leftovers or 'none'}, prims left {still_prims or 'none'}, session sublayers "
                   f"restored {list(session.subLayerPaths) == self.session_subs0}, unsaved sequence layers unchanged "
                   f"{unsaved4 == self.unsaved0}; session layer dirty {self.session_dirty0} -> {session.dirty} (INFO)",
                   unsaved_after_detach=unsaved4, session_sublayers_after=list(session.subLayerPaths),
                   session_dirty_before=self.session_dirty0, session_dirty_after=session.dirty)

        # ---------------- 5. Set -> Shot -> Set Design
        if NO_SWITCH:
            self.check("5", "SKIP", "noswitch given")
            return
        self.snapshot("5a_after_checks_1_to_4")

        def mode_is(want):
            return lambda: stage_mode(self.stage()) == want

        console("Theatre.Shell.ShotDesign 1")
        self.switched_to_shot = True
        entered = yield from self.wait_until(mode_is("shot_design"), WAIT_MODE_S)
        yield from self.wait_ticks(SETTLE_TICKS)
        console("Theatre.Shell.ShotDesign 0")
        back = yield from self.wait_until(mode_is("set_design"), WAIT_MODE_S)
        if back:
            self.switched_to_shot = False
        yield from self.wait_ticks(SETTLE_TICKS)
        ctrl_diff = diff_hashes(self.hashes["5a_after_checks_1_to_4"], self.snapshot("5b_after_control_round"))
        if not (entered and back):
            self.check("5", "FAIL", f"could not switch modes (entered Shot Design {bool(entered)}, back {bool(back)}); "
                                    "the proposal round was not run", control_diff=ctrl_diff)
            return

        stage = self.stage()
        self.attach(stage)
        yield from self.wait_until(self.all_generated, WAIT_GENERATE_S)
        yield from self.wait_ticks(5)
        session_before = self.stage().GetSessionLayer().identifier
        console("Theatre.Shell.ShotDesign 1")
        self.switched_to_shot = True
        entered = yield from self.wait_until(mode_is("shot_design"), WAIT_MODE_S)
        yield from self.wait_ticks(SETTLE_TICKS)
        stage = self.stage()
        in_shot = {"session_layer_same": stage.GetSessionLayer().identifier == session_before,
                   "sublayer_present": self.session_has_spike(stage),
                   "components_present": self.all_generated(), "mode": stage_mode(stage)}
        console("Theatre.Shell.ShotDesign 0")
        back = yield from self.wait_until(mode_is("set_design"), WAIT_MODE_S)
        if back:
            self.switched_to_shot = False
        yield from self.wait_ticks(SETTLE_TICKS)
        stage = self.stage()
        after = {"session_layer_same": stage.GetSessionLayer().identifier == session_before,
                 "sublayer_present": self.session_has_spike(stage),
                 "components_present": self.all_generated(), "mode": stage_mode(stage)}
        prop_diff = diff_hashes(self.hashes["5b_after_control_round"], self.snapshot("5c_after_proposal_round"))
        survived = all(in_shot[k] for k in ("session_layer_same", "sublayer_present")) and \
            all(after[k] for k in ("session_layer_same", "sublayer_present"))
        identical = not any_change(prop_diff)
        status = "INFO" if (entered and back and identical) else "FAIL"
        self.check("5", status,
                   f"{'SURVIVED' if survived else 'DROPPED'}: in Shot Design {in_shot}; back in Set Design {after}. "
                   f"Theatre's own writes in the control round: {ctrl_diff['changed'] + ctrl_diff['added'] or 'none'}; "
                   f"with the proposal attached the round trip wrote "
                   f"{'byte-identical files' if identical else 'DIFFERENT files: ' + str(prop_diff)}",
                   survived=survived, in_shot_design=in_shot, back_in_set_design=after, control_diff=ctrl_diff,
                   proposal_round_diff_vs_control=prop_diff)
        stage = self.stage()
        self.detach(stage)
        yield from self.wait_until(self.none_generated, WAIT_GONE_S)

    # ---- cleanup (always runs; also a generator)
    def cleanup(self):
        notes = []
        try:
            if self.switched_to_shot and self.root_real and stage_mode(self.stage()) != "set_design":
                console("Theatre.Shell.ShotDesign 0")
                back = yield from self.wait_until(lambda: stage_mode(self.stage()) == "set_design", WAIT_MODE_S)
                notes.append("returned to Set Design" if back else "COULD NOT return to Set Design - switch by hand")
        except Exception as exc:  # noqa: BLE001
            notes.append(f"mode restore failed: {exc!r}")
        try:
            if self.root_real and self.spike_path and self.session_has_spike(self.stage()):
                self.detach(self.stage())
                yield from self.wait_until(self.none_generated, WAIT_GONE_S)
        except Exception as exc:  # noqa: BLE001
            notes.append(f"DETACH FAILED: {exc!r} - remove {self.spike_path} from the session layer by hand")
        self.layer = None
        leftovers = []
        if self.spike_path:
            targets = [self.spike_path, os.path.join(os.path.dirname(self.spike_path), DRAFT_DIR)]
            t = time.monotonic()
            while True:
                leftovers = []
                for target in targets:
                    try:
                        if os.path.isdir(target):
                            shutil.rmtree(target)
                        elif os.path.exists(target):
                            os.remove(target)
                    except OSError as exc:      # a crate the stage still maps stays locked until it lets go
                        leftovers.append(f"{slash(target)} ({exc.strerror})")
                if not leftovers or time.monotonic() - t > 15.0:
                    break
                yield
            for d in reversed(self.created_dirs):
                try:
                    os.rmdir(d)                  # only if empty: never removes anything it did not create
                except OSError:
                    pass
        stage = None
        try:
            stage = self.stage() if self.root_real else None
        except Exception:  # noqa: BLE001
            pass
        restored = stage is not None and list(stage.GetSessionLayer().subLayerPaths) == getattr(self, "session_subs0", [])
        status = "PASS" if (restored and not leftovers and not self.attached) else "FAIL"
        self.check("CLEANUP", status, f"session sublayers as at start {restored}; files left "
                                      f"{leftovers or 'none'}; {'; '.join(notes) or 'mode unchanged'}",
                   leftovers=leftovers, notes=notes)

        if self.seq_dir and "0_start" in self.hashes:
            final = self.snapshot("9_final")
            d = diff_hashes(self.hashes["0_start"], final)
            moved = d["changed"] + d["added"] + d["removed"]
            phases = [p for p in self.hashes if p not in ("0_start", "9_final")]

            def first_phase(rel):
                for p in phases:
                    before = self.hashes["0_start"].get(rel)
                    now = self.hashes[p].get(rel)
                    if (before[0] if before else None) != (now[0] if now else None):
                        return p
                return "9_final"
            attribution = {rel: first_phase(rel) for rel in moved}
            by_theatre = all(p == "5b_after_control_round" for p in attribution.values())
            if not moved:
                self.check("SAFETY", "PASS", f"all {len(final)} sequence files byte-identical to the start",
                           rewritten_same_bytes=d["rewritten_same_bytes"])
            else:
                self.check("SAFETY", "FAIL", f"!!! {len(moved)} SEQUENCE FILE(S) CHANGED: {attribution} - "
                           + ("all by Theatre's own Shot Design entry in the CONTROL round, before the proposal was "
                              "attached (manifest / clip regeneration)" if by_theatre else
                              "NOT all explained by the control round: inspect before saving anything"),
                           diff=d, attribution=attribution, all_from_control_round=by_theatre)
                unreal.log_error(f"ENVSPIKE SAFETY: sequence files changed: {attribution}")

    # ---- verdict + output
    def verdict(self):
        c = self.res["checks"]
        st = {k: v["status"] for k, v in c.items()}
        safety = c.get("SAFETY", {})
        safety_ok = st.get("SAFETY") == "PASS" or bool(safety.get("all_from_control_round"))
        core = [st.get(k) for k in ("1", "3", "4")]
        if "error" in self.res or "FAIL" in core or st.get("2") == "FAIL" or not safety_ok or st.get("CLEANUP") == "FAIL":
            return "NO-GO"
        if all(s == "PASS" for s in core) and st.get("2") == "PASS":
            return "GO"
        return "INCOMPLETE"

    def write(self):
        self.res["verdict"] = self.verdict()
        self.res["finished_utc"] = datetime.now(timezone.utc).isoformat()
        self.res["seconds"] = round(time.monotonic() - self.t0, 1)
        self.res["hash_phases"] = {p: len(h) for p, h in self.hashes.items()}
        with open(RESULT_PATH, "w", encoding="utf-8") as f:
            json.dump(self.res, f, indent=1, default=str)
        lines = ["", "ENVSPIKE ===== doc 137 S0: environment proposal in the session layer =====",
                 f"ENVSPIKE stage {self.res.get('stage_root')}  ->  proposal {self.res.get('spike_layer')}"]
        for cid, status, summary in self.rows:
            lines.append(f"ENVSPIKE {cid:<8} {status:<8} {summary}")
        if "error" in self.res:
            lines.append(f"ENVSPIKE ERROR    {self.res['error']}")
        lines.append(f"ENVSPIKE VERDICT {self.res['verdict']}  (results: {slash(RESULT_PATH)})")
        for line in lines:
            print(line)
            unreal.log(line)


# ------------------------------------------------------------------------------------------------------------ the driver

class Driver:
    """Runs Spike.run() then Spike.cleanup() on Slate post-ticks. A console command can pump Slate (the mode switch
    does), which re-enters this callback: one at a time (agent_driver.py's guard)."""

    def __init__(self, spike):
        self.spike = spike
        self.phase = "run"
        self.gen = spike.run()
        self.in_tick = False
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        if self.in_tick:
            return
        self.in_tick = True
        try:
            next(self.gen)
        except StopIteration:
            self.advance()
        except Exception as exc:  # noqa: BLE001 - recorded, then cleanup runs
            self.spike.res.setdefault("error", f"{self.phase}: {exc!r}")
            self.spike.res.setdefault("traceback", traceback.format_exc())
            unreal.log_error(f"ENVSPIKE {self.phase} error: {exc!r}\n{traceback.format_exc()}")
            self.advance()
        finally:
            self.in_tick = False

    def advance(self):
        if self.phase == "run":
            self.phase = "cleanup"
            self.gen = self.spike.cleanup()
            return
        self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        try:
            self.spike.write()
        finally:
            setattr(builtins, _RUN_FLAG, False)


def main():
    if getattr(builtins, _RUN_FLAG, False):
        unreal.log_error("ENVSPIKE a spike is already running in this editor; wait for its VERDICT line")
        return
    spike = Spike()
    try:
        spike.preflight()
    except Exception as exc:  # noqa: BLE001 - nothing was touched yet
        spike.check("PRE", "FAIL", str(exc))
        spike.res["error"] = f"preflight: {exc!r}"
        spike.write()
        return
    setattr(builtins, _RUN_FLAG, True)
    log("preflight ok; running on Slate ticks - do not touch the editor until 'ENVSPIKE VERDICT'")
    try:
        builtins._theatre_envproposal_spike_driver = Driver(spike)   # keep it alive past this script's return
    except Exception:
        setattr(builtins, _RUN_FLAG, False)
        raise


main()
