# The ONE way an e2e setup places a test prop: the production handler the asset library's drop calls (UTheatreStatics::AddAssetToStage ->
# primlib.add_asset), never hand-authored USD. Lead's rule: "by default, any prop we place gets added into master" - add_asset defines
# the prim + its payload in MASTER and declares translate / orient / scale there (scene format 2); only the placement's translate (and
# the scale below) go to the stage's edit target, exactly as a viewport drag-drop does.
#
# The stand-in for a box is the blockout kit's `cube` (props / dprims, a 100 cm cube whose pivot is its BOTTOM CENTRE: floor on the pivot),
# sized by a UE-basis scale. Theatre's prop forward = the Maya rig's +Y = USD +Z on the Y-up stage = UE local +Y, so a vehicle's LENGTH is
# the UE-y scale component and its width (right) the UE-x one: size_cm = (right, forward, up). A box long along UE x lies broadside.
#
# Import-safe outside the editor (`unreal` and `pxr` are imported lazily), so a plain interpreter can py_compile / import it.
import base64
import contextlib
import json
import os
import re
import sys

KIT_TYPE, KIT_CATEGORY, KIT_ITEM = "props", "dprims", "cube"
BLOCKOUT_SIZE_KEY = "theatre:blockoutSize"       # the dprim copy's UE-cm size "sx,sy,sz", baked on the prim by add_asset


class PlacementError(RuntimeError):
    pass


def _ensure_api():
    api = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
    if api not in sys.path:
        sys.path.append(api)


def dispatch(cmd, **kw):
    """The same call the UI makes: base64 JSON {cmd, kwargs} -> scripts.theatre_dispatch.theatre_dispatch."""
    _ensure_api()
    from scripts.theatre_dispatch import theatre_dispatch

    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    if not r:
        return None
    try:
        return json.loads(r)
    except ValueError:
        return r


def project_root(stage_path):
    """UTheatreStageSettings::RootPath (what the drop passes as proj_root); when the setting is not readable from Python, the
    root implied by the stage path (<root>/<proj>/publish/...), which is on the master's own volume (add_asset refuses otherwise)."""
    try:
        import unreal

        settings = unreal.get_default_object(unreal.TheatreStageSettings)
        root = str(settings.get_editor_property("root_path").path)
        if root:
            return root
    except Exception:  # noqa: BLE001 - class / property not exposed to Python in this build
        pass
    norm = stage_path.replace("\\", "/")
    head = norm.split("/publish/")[0]
    return head.rsplit("/", 1)[0]


def _kit_source_dir():
    kit = os.environ.get("THEATRE_BLOCKOUT_KIT_DIR")
    return os.path.join(kit, KIT_TYPE, KIT_ITEM) if kit else None


def _parse_name(name):
    m = re.match(r"^(.*?)(\d+)$", name)
    if not m or not m.group(1):
        raise PlacementError("prop name %r must end in a number (add_asset names <name_base><N>)" % name)
    return m.group(1), int(m.group(2))


@contextlib.contextmanager
def _transaction(label):
    """What AddAssetToStage wraps the dispatch in: the stage actor's USD notices accumulate and drain once, not once per authoring op."""
    try:
        import unreal

        scoped = getattr(unreal, "ScopedEditorTransaction", None)
    except ImportError:
        scoped = None
    if scoped is None:
        yield
        return
    with scoped(label):
        yield


def place_box(stage_path, prim_path, size_cm, location=None, tag=None):
    """Place the kit cube as the prop at `prim_path` (/world/<scope>/prp/<name>; <scope> must be the run's MVL_SCOPE, which add_asset uses), sized size_cm = (right, forward, up) UE cm, pivot at the
    bottom centre, at `location` (UE cm; default the origin - a take's START moves it). Returns the prim path.

    Re-runnable: a prim already in MASTER is reused untouched. A prim that exists but has no master definition (the old edits-layer
    props) is refused - clean it up (cleanup_sc05.py), never build on it. Raises PlacementError BEFORE authoring anything when the
    name cannot come out as asked (add_asset picks `<name_base><N>` itself: N = first free from 1)."""
    _ensure_api()
    from pxr import Sdf

    from theatre_py.python.config import get_context
    from theatre_py.python.utils.usd_utils import find_master_layer, get_stage

    parent, _, name = prim_path.rpartition("/")
    scope_parent = "/world/%s/prp" % get_context().scope
    if parent != scope_parent:
        raise PlacementError("%s is not under %s: add_asset places under the run's MVL_SCOPE (run_plan -Scope), so this plan was started "
                             "with the wrong scope" % (prim_path, scope_parent))
    base, index = _parse_name(name)
    tag = tag or base.rstrip("_") or "e2e_prop"
    stage = get_stage(stage_path)
    master = find_master_layer(stage)
    spec = master.GetPrimAtPath(prim_path)
    if spec is not None and spec.specifier == Sdf.SpecifierDef:
        return prim_path
    if stage.GetPrimAtPath(prim_path):
        raise PlacementError("%s exists but is not defined in master (%s): an edits-layer leftover. Remove it first "
                             "(e2e/cleanup_sc05.py); a test prop is placed through add_asset, never authored by hand." % (
                                 prim_path, master.realPath))
    for j in range(1, index):
        if not stage.GetPrimAtPath("%s/%s%d" % (parent, base, j)):
            raise PlacementError("cannot place %s: add_asset would name it %s%d (it numbers from the first free slot). Place %s%d first."
                                 % (name, base, j, base, j))
    right, forward, up = (float(v) for v in size_cm)
    with _transaction("e2e place " + name):
        ok = dispatch("add_asset", stage_path=stage_path, asset_type=KIT_TYPE, asset_category=KIT_CATEGORY, asset_name=KIT_ITEM,
                      location=[float(v) for v in (location or (0.0, 0.0, 0.0))], name_base=base, blockout_tag=tag,
                      kit_source_dir=_kit_source_dir(), proj_root=project_root(stage_path))
        if ok is not True:
            raise PlacementError("add_asset returned %r" % (ok,))
        prim = get_stage(stage_path).GetPrimAtPath(prim_path)
        if not prim:
            raise PlacementError("add_asset did not produce %s (the unique-name pick differed); look under %s/%s*" % (
                prim_path, parent, base))
        # Size by scale, relative to what the kit copy measures (add_asset baked it: UE cm "sx,sy,sz"; 100,100,100 today).
        kit = [float(v) for v in str(prim.GetAttribute(BLOCKOUT_SIZE_KEY).Get()).split(",")]
        if len(kit) != 3 or min(kit) <= 0.0:
            raise PlacementError("%s has no usable %s (%r)" % (prim_path, BLOCKOUT_SIZE_KEY, kit))
        scale = [right / kit[0], forward / kit[1], up / kit[2]]
        edit_layer = get_stage(stage_path).GetEditTarget().GetLayer()
        res = dispatch("primlib.set_prim_transform", stage_path=stage_path, prim_path=prim_path, scale=scale)
        if res is not True:                            # apply_trs_on_layer -> bool; a raise propagates through theatre_dispatch
            raise PlacementError("set_prim_transform did not size %s: %r" % (prim_path, res))
        # The translate (add_asset) and this scale land on the EDIT TARGET (the shot's edits while a shot is loaded), as a UI drop
        # would. Save it too: unsaved, a re-run reuses the master def above (early return) and gets a 1 m cube at the origin.
        if edit_layer is not None and edit_layer.dirty and edit_layer.realPath != master.realPath:
            edit_layer.Save()
        # add_asset leaves master dirty and unsaved (the drop's save prompt persists it later); an unattended run has no prompt, and an
        # unsaved master def becomes an orphan `over` after a quit (the add_camera lesson). Same rule add_camera applies.
        layer = Sdf.Layer.FindOrOpen(master.realPath)
        if layer is not None and layer.dirty:
            layer.Save()
    return prim_path


def place_box_or_report(verdict, stage_path, prim_path, size_cm, location=None, tag=None):
    """place_box, but a refusal becomes a FAIL verdict + None instead of a traceback mid-setup."""
    try:
        path = place_box(stage_path, prim_path, size_cm, location=location, tag=tag)
    except Exception as exc:  # noqa: BLE001
        verdict("test prop %s placed through add_asset" % prim_path.rsplit("/", 1)[-1], False, repr(exc))
        return None
    return path
