"""Drop-save measurement (unreal-engineer, 2026-11-30; ledger "[drop-save check]" and "[drop-save fix]").

Runs inside Theatre.exe (agent_driver plan, see plan_dropsave.json). Phase comes from C:/scratch/dropcheck/phase.txt:

  undo    set root to the SCRATCH copy of cor sc_02, edit target = its master (Set Design), autosave off, an unrelated unsaved
          master edit, the Python twin of AddAssetToStage (ScopedEditorTransaction + actor.modify + the same
          theatre_dispatch('<b64>') EvaluateStatement), then TRANSACTION UNDO. The plan then quits (QUIT_EDITOR).
  reopen  fresh process: master on disk before anything, open the scratch copy, is there a prim at the origin?
  noundo  same drop, no undo, then the stage's normal save (the Python half of UTheatreStatics::SaveStage:
          theatre_dispatch save_root_layer(stage_path)); the saved file must carry the prim, payload AND transform.

Only the scratch copy is ever opened for authoring; the real sc_02 is hashed by the caller. Nothing here uses keyboard / mouse.
Results: C:/scratch/dropcheck/result_<phase>.json, log lines "DROPCHK ...", final "DROPCHK DONE <phase>".
"""
import base64
import builtins
import hashlib
import json
import os
import sys
import time
import traceback

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)

from pxr import Sdf, Usd, UsdGeom, UsdUtils  # noqa: E402
from theatre_py.python.utils import ue_bridge  # noqa: E402

SCRATCH = "C:/scratch/dropcheck"
SCENE = SCRATCH + "/sc_02/sc_02_scene.usda"
MASTER = SCRATCH + "/sc_02/master/sc_02_master.usda"
PRP = "/world/sc_02/prp"
SITE = "Q:"                      # subst of C:/scratch/dropcheck/site, used only around the add_asset call
_FLAG = "_theatre_dropsave_running"


def log(msg):
    unreal.log("DROPCHK " + msg)


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def console(cmd):
    log(f"console: {cmd}")
    unreal.SystemLibrary.execute_console_command(world(), cmd)


def nkey(p):
    return os.path.normcase(os.path.abspath(str(p))).replace("\\", "/")


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        h.update(fh.read())
    return h.hexdigest()[:8], os.path.getsize(path)


def layer_state(layer):
    """What a master layer (live or an anonymous copy of the file) holds about the dropped cube and the unrelated probe."""
    out = {"prims_under_prp": [], "cube": None, "probe": False}
    prp = layer.GetPrimAtPath(PRP)
    if prp is not None:
        out["prims_under_prp"] = [c.name for c in prp.nameChildren]
    for name in out["prims_under_prp"]:
        if name.startswith("cube"):
            spec = layer.GetPrimAtPath(f"{PRP}/{name}")
            payloads = [i.assetPath for i in spec.payloadList.prependedItems]
            tr = spec.attributes.get("xformOp:translate")
            out["cube"] = {"name": name, "payload": payloads,
                           "translate": None if tr is None else [round(float(x), 3) for x in tr.default],
                           "has_orient_decl": "xformOp:orient" in spec.attributes,
                           "xformOpOrder": list(spec.attributes["xformOpOrder"].default)
                           if "xformOpOrder" in spec.attributes else None}
    w = layer.GetPrimAtPath("/world/sc_02")
    out["probe"] = bool(w is not None and "theatre:dropcheck_probe" in w.attributes)
    return out


def disk_state():
    sh, size = sha(MASTER)
    lyr = Sdf.Layer.OpenAsAnonymous(MASTER)
    st = layer_state(lyr)
    return {"sha": sh, "bytes": size, **st}


class Run:
    def __init__(self, phase):
        self.phase = phase
        self.res = {"phase": phase, "steps": {}, "notes": []}
        self.actor = None
        self.root_real = None
        self.master = None

    def rec(self, step, **kw):
        self.res["steps"][step] = kw
        log(f"[{step}] {json.dumps(kw, default=str)}")

    def write(self):
        with open(f"{SCRATCH}/result_{self.phase}.json", "w", encoding="utf-8") as fh:
            json.dump(self.res, fh, indent=1, default=str)

    def wait_s(self, s):
        t = time.monotonic()
        while time.monotonic() - t < s:
            yield

    def wait_until(self, pred, timeout):
        t = time.monotonic()
        while time.monotonic() - t < timeout:
            try:
                if pred():
                    return True
            except Exception:  # noqa: BLE001 - not ready yet
                pass
            yield
        return False

    def stage(self):
        want = nkey(self.root_real)
        for s in UsdUtils.StageCache.Get().GetAllStages():
            rl = s.GetRootLayer()
            if rl and rl.realPath and nkey(rl.realPath) == want:
                return s
        raise RuntimeError("scratch stage not in the stage cache")

    def set_autosave_off(self):
        cdo = unreal.get_default_object(unreal.load_class(None, "/Script/Theatre.TheatreStageSettings"))
        for name in ("auto_save_enabled", "b_auto_save_enabled", "bAutoSaveEnabled", "enable_auto_save"):
            try:
                prev = bool(cdo.get_editor_property(name))
                cdo.set_editor_property(name, False, unreal.PropertyAccessChangeNotifyMode.NEVER)
            except Exception:  # noqa: BLE001
                continue
            if not bool(cdo.get_editor_property(name)):
                return name, prev
        raise RuntimeError("could not switch Theatre's autosave off: refusing to run")

    def open_scratch(self):
        self.actor = ue_bridge.find_stage_actor()
        if self.actor is None:
            raise RuntimeError("no stage actor")
        self.actor.set_root_layer(SCENE)
        self.root_real = SCENE
        ok = yield from self.wait_until(lambda: self.stage() is not None and nkey(
            ue_bridge.get_stage_actor_root_layer_real_path(self.actor)) == nkey(SCENE), 240)
        if not ok:
            raise RuntimeError("scratch stage did not open")
        yield from self.wait_s(45)          # the resync after SetRootLayer (~20 s) must finish
        for lyr in self.stage().GetLayerStack():
            if lyr and lyr.realPath and nkey(lyr.realPath) == nkey(MASTER):
                self.master = lyr
        if self.master is None:
            raise RuntimeError("scratch master not in the layer stack")

    def to_set_design(self):
        from theatre_py.python.stagelib.set_edit_target import set_edit_target
        set_edit_target(self.root_real, MASTER)
        et = self.stage().GetEditTarget().GetLayer()
        if nkey(et.realPath) != nkey(MASTER):
            raise RuntimeError("edit target is not the scratch master")

    def dispatch(self, cmd, args):
        payload = {"cmd": cmd, "args": args}
        b64 = base64.b64encode(json.dumps(payload, separators=(",", ":")).encode()).decode()
        res = unreal.PythonScriptLibrary.execute_python_command_ex(
            python_command="theatre_dispatch('" + b64 + "')",
            execution_mode=unreal.PythonCommandExecutionMode.EVALUATE_STATEMENT,
            file_execution_scope=unreal.PythonFileExecutionScope.PUBLIC)
        # the binding returns a tuple whose width differs between engine versions: keep it whole
        return (bool(res[0]) if isinstance(res, tuple) and res and isinstance(res[0], bool) else None), repr(res)[:300]

    def drop(self):
        """The Python twin of UTheatreStatics::AddAssetToStage for a catalog asset (props/probecat/cube at 500,300,0 cm)."""
        args = [self.root_real, "props", "probecat", "cube", {"__type__": "vec3", "x": 500.0, "y": 300.0, "z": 0.0}]
        prev = os.environ.get("PROJECTS_ROOT_DIR")
        os.environ["PROJECTS_ROOT_DIR"] = SITE          # the published prop lives on the scratch site root, never on T:
        try:
            with unreal.ScopedEditorTransaction("Add Asset to Stage"):
                self.actor.modify()
                ok, result = self.dispatch("add_asset", args)
        finally:
            if prev is None:
                os.environ.pop("PROJECTS_ROOT_DIR", None)
            else:
                os.environ["PROJECTS_ROOT_DIR"] = prev
        return ok, result

    def unrelated_edit(self):
        from theatre_py.python.primlib.set_custom_string_attr import set_custom_string_attr
        set_custom_string_attr(MASTER, "/world/sc_02", "theatre:dropcheck_probe", "unsaved_probe")

    def local_translate(self, st):
        prim = st.GetPrimAtPath(f"{PRP}/cube1")
        if not (prim and prim.IsValid()):
            return False, None
        xf = UsdGeom.Xformable(prim)
        mat = xf.GetLocalTransformation(Usd.TimeCode.Default())
        if isinstance(mat, tuple):          # older pxr returns (matrix, resetsXformStack)
            mat = mat[0]
        return True, [round(float(x), 3) for x in mat.ExtractTranslation()]

    def snapshot(self, step, **extra):
        valid, comp = self.local_translate(self.stage())
        self.rec(step, disk=disk_state(), memory=layer_state(self.master), master_dirty=bool(self.master.dirty),
                 stage_prim_valid=valid, stage_local_translate=comp, **extra)

    # ------------------------------------------------------------------ phases
    def phase_drop(self, undo):
        name, prev = self.set_autosave_off()
        self.res["autosave"] = f"{name} off (was {prev})"
        yield from self.open_scratch()
        self.to_set_design()
        self.rec("1_before", disk=disk_state(), memory=layer_state(self.master), master_dirty=bool(self.master.dirty))
        self.unrelated_edit()
        self.snapshot("2_unrelated_edit")
        ok, result = self.drop()
        self.snapshot("3_right_after_drop", dispatch_ok=ok, dispatch_result=result)
        yield from self.wait_s(20)
        self.snapshot("3b_drop_plus_20s")
        if undo:
            console("TRANSACTION UNDO")
            yield from self.wait_until(lambda: self.local_translate(self.stage())[0] is False, 60)
            yield from self.wait_s(5)
            self.snapshot("5_after_undo")
        else:
            ok, result = self.dispatch("save_root_layer", [self.root_real])
            self.snapshot("5_after_normal_save", save_ok=ok, save_result=result)

    def phase_reopen(self):
        self.rec("0_disk_before_open_after_quit", disk=disk_state())
        self.set_autosave_off()
        yield from self.open_scratch()
        valid, comp = self.local_translate(self.stage())
        self.rec("6_fresh_reopen", disk=disk_state(), memory=layer_state(self.master),
                 stage_prim_valid=valid, stage_local_translate=comp)


class Driver:
    def __init__(self, run):
        self.run = run
        self.gen = self.body()
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def body(self):
        try:
            if self.run.phase == "undo":
                yield from self.run.phase_drop(True)
            elif self.run.phase == "noundo":
                yield from self.run.phase_drop(False)
            elif self.run.phase == "reopen":
                yield from self.run.phase_reopen()
            else:
                raise RuntimeError(f"unknown phase {self.run.phase!r}")
        except Exception:  # noqa: BLE001
            self.run.res["error"] = traceback.format_exc()
            log("ERROR " + traceback.format_exc())

    def tick(self, _dt):
        try:
            next(self.gen)
        except StopIteration:
            unreal.unregister_slate_post_tick_callback(self.handle)
            self.run.write()
            setattr(builtins, _FLAG, False)
            log(f"DONE {self.run.phase}")


def main():
    if getattr(builtins, _FLAG, False):
        log("already running")
        return
    with open(SCRATCH + "/phase.txt", encoding="utf-8") as fh:
        phase = fh.read().strip()
    setattr(builtins, _FLAG, True)
    builtins._theatre_dropsave_driver = Driver(Run(phase))


main()
