"""Ghost-look spike (2026-11-30, lead: "we need to work on the ghost material; i'm not sure what it would look like when
applied to multiple buildings and if that would give the user an idea of what's going on").

Run in the Theatre editor with cor sc_02 open (Set Design), unattended via plan_ghost_look.json:

    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ghost_look_spike/ghost_look_spike.py"

The line returns at once; the spike runs on Slate ticks and ends with "GHOSTSPIKE DONE". Writes PNGs + result.json next
to this file. Looks are switched ONLY through the console variable Theatre.Ghost.Look (0 off, 1 A, 2 B, 3 C), which the
C++ spike (Source/TheatreEditor/Private/Spike/TheatreGhostLookSpike.*) applies to registered component sets.

Scenes (nothing in the sequence folder is written; SAFETY hashes every sequence file before and after):
  interior  - a Leon's-room-like blockout (room shell + 15 furniture stand-ins) as UE-side TRANSIENT actors made of engine
              cubes, far west of the city. The 15 items are ghost groups; the room shell is not.
  ext_row   - 6 real previz building assemblies (multi-mesh drafts) payloaded again as NEW prims in a sublayer of the stage's
              SESSION layer (file in this folder's work/), in two staggered rows outside the city: ghosts behind ghosts,
              with the real city behind them. Their generated components are the ghost groups.
  city      - the look applied directly to 8 neighbouring EXISTING master building assemblies (stage-actor components),
              restored afterwards: the dense "buildings behind buildings" case in real context.
"""
import builtins
import hashlib
import json
import math
import os
import re
import sys
import time
import traceback
from datetime import datetime, timezone

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)

from pxr import Gf, Sdf, Usd, UsdGeom, UsdUtils  # noqa: E402
from theatre_py.python.utils import ue_bridge  # noqa: E402
from theatre_py.python.utils.scene_format import find_sequence_dir  # noqa: E402
from theatre_py.python.utils.usd_conversion_utils import ue_loc_to_usd_d  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.join(HERE, "work")
SESSION_FILE = os.path.join(WORK, "ghostspike_session.usda")
RESULT = os.path.join(HERE, "ghost_look_spike_result.json")
LIB = unreal.TheatreGhostLookSpikeLibrary
LOOKS = {0: "off", 1: "A_translucent", 2: "B_opaque_outline", 3: "C_outline_labels"}
PREFIX = "ghostspike_b"
NL = chr(10)
_FLAG = "_theatre_ghost_look_spike_running"

N_ROW = 6
N_CITY = 8
STATS_FRAMES = 90


def log(msg):
    unreal.log("GHOSTSPIKE " + msg)


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def console(cmd):
    log(f"console: {cmd}")
    unreal.SystemLibrary.execute_console_command(world(), cmd)


def key(p):
    return os.path.normcase(os.path.abspath(str(p))).replace("\\", "/")


def hash_tree(root):
    out = {}
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            h = hashlib.sha256()
            with open(p, "rb") as fh:
                for chunk in iter(lambda: fh.read(1 << 20), b""):
                    h.update(chunk)
            st = os.stat(p)
            out[os.path.relpath(p, root).replace("\\", "/")] = [h.hexdigest(), st.st_size, st.st_mtime_ns]
    return out


def dirty_packages():
    try:
        return sorted(str(p.get_name()) for p in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages()), \
            sorted(str(p.get_name()) for p in unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages())
    except Exception as exc:  # noqa: BLE001
        return [f"<error {exc}>"], []


def vec(v):
    return unreal.Vector(float(v[0]), float(v[1]), float(v[2]))


def look_at(cam, target):
    r = unreal.MathLibrary.find_look_at_rotation(vec(cam), vec(target))
    return r


class Box:
    def __init__(self):
        self.mn = [math.inf] * 3
        self.mx = [-math.inf] * 3

    def add_comp(self, comp):
        origin, extent, _ = unreal.SystemLibrary.get_component_bounds(comp)
        o, e = [origin.x, origin.y, origin.z], [extent.x, extent.y, extent.z]
        for i in range(3):
            self.mn[i] = min(self.mn[i], o[i] - e[i])
            self.mx[i] = max(self.mx[i], o[i] + e[i])

    def add_box(self, b):
        for i in range(3):
            self.mn[i] = min(self.mn[i], b.mn[i])
            self.mx[i] = max(self.mx[i], b.mx[i])

    @property
    def ok(self):
        return all(math.isfinite(x) for x in self.mn + self.mx)

    @property
    def center(self):
        return [(a + b) / 2 for a, b in zip(self.mn, self.mx)]

    @property
    def size(self):
        return [b - a for a, b in zip(self.mn, self.mx)]

    def radius(self):
        s = self.size
        return 0.5 * math.sqrt(s[0] ** 2 + s[1] ** 2 + s[2] ** 2)

    def as_list(self):
        return {"min": [round(x, 1) for x in self.mn], "max": [round(x, 1) for x in self.mx]}


# Leon's room (doc: "a small, spartan room with a cot, spotless basin, and closet") - 15 items, room-local cm:
# (label, [(cx, cy, z0, w, d, h), ...]) ; x along the room's width, y depth, z up from the floor.
ROOM_W, ROOM_D, WALL_H, WALL_T = 450.0, 360.0, 260.0, 12.0
ITEMS = [
    ("cot", [(140, 315, 0, 200, 80, 35), (140, 315, 35, 190, 75, 15), (55, 315, 50, 30, 55, 10)]),
    ("basin", [(410, 300, 0, 15, 15, 80), (410, 300, 80, 45, 40, 15)]),
    ("mirror", [(443, 300, 110, 3, 45, 60)]),
    ("closet", [(35, 120, 0, 60, 110, 200), (67, 93, 5, 4, 53, 190), (67, 147, 5, 4, 53, 190)]),
    ("chair", [(250, 165, 0, 45, 45, 45), (250, 187, 45, 45, 6, 50)]),
    ("table", [(300, 100, 72, 90, 60, 4), (258, 100, 0, 4, 55, 72), (342, 100, 0, 4, 55, 72)]),
    ("stool", [(195, 60, 0, 35, 35, 45)]),
    ("footlocker", [(140, 250, 0, 80, 40, 40)]),
    ("rug", [(200, 190, 0, 160, 100, 1)]),
    ("floor lamp", [(330, 330, 0, 4, 4, 140), (330, 330, 140, 35, 35, 25)]),
    ("wall shelf", [(433, 150, 150, 22, 90, 3), (433, 150, 185, 22, 90, 3)]),
    ("radiator", [(12, 260, 15, 10, 80, 60)]),
    ("bin", [(415, 40, 0, 30, 30, 40)]),
    ("coat stand", [(25, 30, 0, 5, 5, 170), (25, 30, 166, 30, 30, 4)]),
    ("towel rail", [(443, 230, 100, 4, 50, 4)]),
]


class Spike:
    def __init__(self):
        self.res = {"script": __file__, "started_utc": datetime.now(timezone.utc).isoformat(), "checks": {},
                    "shots": [], "stats": [], "groups": {}, "notes": []}
        self.actor = None
        self.root_real = None
        self.seq_dir = None
        self.scope = None
        self.layer = None
        self.attached = False
        self.hash0 = None
        self.session_subs0 = None
        self.row_prims = []
        self.cams = {}

    # ---- plumbing
    def stage(self):
        want = key(self.root_real)
        for s in UsdUtils.StageCache.Get().GetAllStages():
            rl = s.GetRootLayer()
            if rl and rl.realPath and key(rl.realPath) == want:
                return s
        raise RuntimeError("editor stage not in the stage cache")

    def check(self, cid, status, summary, **ev):
        self.res["checks"][cid] = {"status": status, "summary": summary, **ev}
        log(f"[{cid}] {status} - {summary}")

    def prims_comps(self, path):
        comp = self.actor.get_generated_component(path)
        if comp is None:
            return []
        return [c for c in [comp] + list(comp.get_children_components(True)) if isinstance(c, unreal.PrimitiveComponent)]

    def bounds(self, comps):
        b = Box()
        for c in comps:
            b.add_comp(c)
        return b

    # ---- preflight (nothing touched)
    def preflight(self):
        self.actor = ue_bridge.find_stage_actor()
        if self.actor is None:
            raise RuntimeError("no stage actor")
        self.root_real = ue_bridge.get_stage_actor_root_layer_real_path(self.actor)
        stage = self.stage()
        self.seq_dir = find_sequence_dir(self.root_real)
        self.hash0 = hash_tree(self.seq_dir)
        names = [c.GetName() for c in stage.GetPrimAtPath("/world").GetChildren()]
        self.scope = next(n for n in names if stage.GetPrimAtPath(f"/world/{n}/prp"))
        self.session_subs0 = list(stage.GetSessionLayer().subLayerPaths)
        self.dirty0 = dirty_packages()
        self.res.update({"root_layer": self.root_real, "sequence_dir": self.seq_dir, "scope": self.scope,
                         "sequence_files": len(self.hash0), "dirty_content_before": len(self.dirty0[0]),
                         "dirty_maps_before": self.dirty0[1]})
        log(f"preflight ok: {self.root_real}, {len(self.hash0)} sequence files hashed")

    # ---- buildings in the city (existing master placements of previz assemblies)
    def city_buildings(self, stage):
        """One BUILDING = every previz storey slot sharing a name stem (canal_block__s3_1..5 = ground, mids, top)."""
        stems = {}
        self.prp_meshes = []
        diag = {"slots": 0, "mesh_components_per_slot": {}}
        prp = stage.GetPrimAtPath(f"/world/{self.scope}/prp")
        for child in prp.GetAllChildren():
            payload = None
            for spec in child.GetPrimStack():
                items = spec.payloadList.GetAddedOrExplicitItems() if spec.hasPayloads else []
                if items:
                    payload = (spec.layer.ComputeAbsolutePath(items[0].assetPath), str(items[0].primPath))
                    break
            if not payload or "/previz/" not in payload[0].replace("\\", "/"):
                continue
            comps = self.prims_comps(str(child.GetPath()))
            meshes = [c for c in comps if isinstance(c, unreal.MeshComponent)]
            self.prp_meshes.extend(meshes)
            diag["slots"] += 1
            diag["mesh_components_per_slot"][len(meshes)] = diag["mesh_components_per_slot"].get(len(meshes), 0) + 1
            if not meshes:
                continue
            stem = re.sub(r"_\d+$", "", child.GetName())
            stems.setdefault(stem, []).append({"path": str(child.GetPath()), "name": child.GetName(), "payload": payload,
                                               "prim": child, "meshes": meshes})
        out = []
        for stem, slots in stems.items():
            b = Box()
            for sl in slots:
                b.add_box(self.bounds(sl["meshes"]))
            if not b.ok:
                continue
            sx, sy, sz = b.size
            if not (500.0 <= sz <= 10000.0 and max(sx, sy) <= 5000.0):
                continue      # ground slabs / street sections
            out.append({"name": stem, "slots": slots, "box": b, "meshes": sum(len(sl["meshes"]) for sl in slots),
                        "asset_key": tuple(sorted(sl["payload"][0] for sl in slots))})
        diag["buildings"] = len(out)
        diag["stems"] = len(stems)
        self.res["city_diag"] = {k: (v if not isinstance(v, dict) else {str(a): c for a, c in v.items()}) for k, v in diag.items()}
        log(f"city: {diag}")
        return out

    # ---- session sublayer with copies of N building assemblies (every storey slot, same shift)
    def write_session(self, stage, picks, targets):
        os.makedirs(WORK, exist_ok=True)
        zero = ue_loc_to_usd_d([0.0, 0.0, 0.0], stage)
        body = ""
        self.row_groups = {}
        for i, (b, tgt) in enumerate(zip(picks, targets)):
            delta = [tgt[k] - b["box"].center[k] for k in range(3)]
            d_usd = ue_loc_to_usd_d(delta, stage) - zero
            label = f"{b['name']} (proposed)"
            for k, sl in enumerate(b["slots"]):
                ops = UsdGeom.Xformable(sl["prim"]).GetOrderedXformOps()
                lines, order = [], []
                have_t = False
                for op in ops:
                    name = op.GetOpName()
                    val = op.Get()
                    tname = op.GetAttr().GetTypeName()
                    if op.GetOpType() == UsdGeom.XformOp.TypeTranslate and not have_t:
                        have_t = True
                        val = d_usd if val is None else type(val)(Gf.Vec3d(val) + d_usd)
                    if tname in (Sdf.ValueTypeNames.Quatf, Sdf.ValueTypeNames.Quatd):
                        im = val.GetImaginary()
                        sval = f"({val.GetReal()!r}, {im[0]!r}, {im[1]!r}, {im[2]!r})"
                    else:
                        sval = "(" + ", ".join(repr(float(x)) for x in val) + ")"
                    lines.append(f"                {tname} {name} = {sval}")
                    order.append(f'"{name}"')
                if not have_t:
                    lines.insert(0, f"                double3 xformOp:translate = ({d_usd[0]!r}, {d_usd[1]!r}, {d_usd[2]!r})")
                    order.insert(0, '"xformOp:translate"')
                name = f"{PREFIX}{i + 1}_{k + 1}"
                body += NL.join([
                    f'            def Xform "{name}" (',
                    f'                prepend payload = @{sl["payload"][0].replace(chr(92), "/")}@<{sl["payload"][1]}>',
                    '            )',
                    '            {',
                    f'                custom string theatre:ghostLookSpike = "copy of {sl["name"]} - safe to delete"',
                ] + lines + [
                    f'                uniform token[] xformOpOrder = [{", ".join(order)}]',
                    '            }',
                    ''])
                path = f"/world/{self.scope}/prp/{name}"
                self.row_prims.append((path, label))
                self.row_groups.setdefault(label, []).append(path)
        text = NL.join([
            '#usda 1.0', '(',
            f'    metersPerUnit = {UsdGeom.GetStageMetersPerUnit(stage)!r}',
            f'    upAxis = "{UsdGeom.GetStageUpAxis(stage)}"',
            ')', '',
            'over "world"', '{',
            f'    over "{self.scope}"', '    {',
            '        over "prp"', '        {',
            body + '        }', '    }', '}', ''])
        if os.path.exists(SESSION_FILE):
            os.remove(SESSION_FILE)
        layer = Sdf.Layer.CreateNew(SESSION_FILE)
        if layer is None or not layer.ImportFromString(text) or not layer.Save():
            raise RuntimeError("could not write the session sublayer")
        self.layer = layer
        self.res["session_layer_text"] = text

    def attach(self, stage):
        self.attached = True      # before the insert: cleanup must detach even if the insert's resync raises
        stage.GetSessionLayer().subLayerPaths.insert(0, SESSION_FILE.replace("\\", "/"))
        for p, _ in self.row_prims:
            prim = stage.GetPrimAtPath(p)
            if not prim:
                raise RuntimeError(f"{p} did not compose")
            if not prim.IsLoaded():
                stage.Load(p)

    def detach(self, stage):
        session = stage.GetSessionLayer()
        for e in list(session.subLayerPaths):
            if key(session.ComputeAbsolutePath(e)) == key(SESSION_FILE) or key(e) == key(SESSION_FILE):
                session.subLayerPaths.remove(e)
        self.attached = False

    # ---- generator helpers
    def wait_s(self, s):
        t = time.monotonic()
        while time.monotonic() - t < s:
            yield

    def wait_until(self, pred, timeout):
        t = time.monotonic()
        while not pred() and time.monotonic() - t < timeout:
            yield
        return pred()

    def set_look(self, n):
        console(f"Theatre.Ghost.Look {n}")

    def shoot(self, cam_name, look, mode="lit"):
        fn = f"{cam_name}__{look}_{LOOKS[look]}" + ("" if mode == "lit" else f"__{mode}") + ".png"
        info = LIB.capture_viewport(os.path.join(HERE, fn))
        ok = info.startswith("OK")
        self.res["shots"].append({"file": fn, "camera": cam_name, "look": look, "mode": mode, "ok": ok, "info": info})
        log(f"shot {fn} ok={ok} {info}")

    def stats(self, cam_name, look, mode="lit"):
        LIB.begin_render_stats_sample(STATS_FRAMES)
        t = time.monotonic()
        while not LIB.get_render_stats_result() and time.monotonic() - t < 30:
            yield
        raw = LIB.get_render_stats_result()
        try:
            data = json.loads(raw) if raw else {"error": "timeout"}
        except ValueError:
            data = {"error": raw}
        self.res["stats"].append({"camera": cam_name, "look": look, "mode": mode, **data})
        log(f"stats {cam_name} look {look} {mode}: {raw}")

    # ---- the run
    def run(self):
        stage = self.stage()
        # materials first (compiled synchronously, in the transient package)
        t = time.monotonic()
        ok = yield from self.wait_until(LIB.ensure_ghost_materials, 120)
        self.res["materials_ready_s"] = round(time.monotonic() - t, 2)
        self.check("MAT", "PASS" if ok else "FAIL", f"spike materials compiled in {self.res['materials_ready_s']} s")

        # ---------- buildings
        blds = self.city_buildings(stage)
        if len(blds) < N_ROW + N_CITY:
            raise RuntimeError(f"only {len(blds)} building assemblies found in {self.scope}")
        city = Box()
        for b in blds:
            city.add_box(b["box"])
        # Everything the stage drew (long blocks, street slabs included), so the row and the room land in empty space.
        whole = Box()
        # (only meshes under /world/{scope}/prp: the stage actor's other primitives include sky / far-away helpers)
        for c in self.prp_meshes:
            bb = Box()
            bb.add_comp(c)
            if bb.ok:
                whole.add_box(bb)
        self.res["city"] = {"buildings": len(blds), "box": city.as_list(), "all_stage_components_box": whole.as_list()}
        cx, cy = sum(b["box"].center[0] for b in blds) / len(blds), sum(b["box"].center[1] for b in blds) / len(blds)
        blds.sort(key=lambda b: (b["box"].center[0] - cx) ** 2 + (b["box"].center[1] - cy) ** 2)
        seed = blds[0]
        near = sorted(blds, key=lambda b: (b["box"].center[0] - seed["box"].center[0]) ** 2
                      + (b["box"].center[1] - seed["box"].center[1]) ** 2)
        city_group = near[:N_CITY]
        used = {b["name"] for b in city_group}
        # row copies: distinct assets, tallest first
        picks, seen = [], set()
        for b in sorted(blds, key=lambda b: -b["box"].size[2]):
            if b["name"] in used or b["asset_key"] in seen:
                continue
            picks.append(b)
            seen.add(b["asset_key"])
            if len(picks) == N_ROW:
                break
        if len(picks) < N_ROW:
            raise RuntimeError("not enough distinct building assets for the row")
        foot = max(max(b["box"].size[0], b["box"].size[1]) for b in picks)
        gap = foot + 400.0
        y0 = whole.mx[1] + 2500.0 + foot / 2
        base_x = city.center[0] - gap
        targets = []
        for i, b in enumerate(picks):
            row, col = divmod(i, 3)
            # second row offset half a slot so a front building half-hides a back one
            x = base_x + col * gap + (gap * 0.5 if row else 0.0)
            y = y0 + row * (foot + 600.0)
            targets.append([x, y, b["box"].center[2]])
        self.write_session(stage, picks, targets)
        t = time.monotonic()
        self.attach(stage)
        ok = yield from self.wait_until(lambda: all(self.prims_comps(p) for p, _ in self.row_prims), 240)
        yield from self.wait_s(3)
        self.res["session_generate_s"] = round(time.monotonic() - t, 2)
        self.check("GEN", "PASS" if ok else "FAIL",
                   f"{len(self.row_groups)} buildings = {len(self.row_prims)} session-sublayer storey slots generated in {self.res['session_generate_s']} s")

        # ---------- interior (UE-side transient actors)
        ox, oy, oz = whole.mn[0] - 4000.0, city.center[1], city.mn[2]
        shell = []
        def box(cx_, cy_, z0, w, d, h):
            return unreal.Transform(location=vec([ox + cx_, oy + cy_, oz + z0 + h / 2.0]), rotation=unreal.Rotator(0, 0, 0),
                                    scale=vec([w / 100.0, d / 100.0, h / 100.0]))
        shell.append(box(ROOM_W / 2, ROOM_D / 2, -10, ROOM_W + 2 * WALL_T, ROOM_D + 2 * WALL_T, 10))      # floor
        shell.append(box(ROOM_W / 2, ROOM_D + WALL_T / 2, 0, ROOM_W + 2 * WALL_T, WALL_T, WALL_H))         # north
        shell.append(box(-WALL_T / 2, ROOM_D / 2, 0, WALL_T, ROOM_D, WALL_H))                                # west
        shell.append(box(ROOM_W + WALL_T / 2, ROOM_D / 2, 0, WALL_T, ROOM_D, WALL_H))                        # east
        shell.append(box(150 - WALL_T / 2, -WALL_T / 2, 0, 300 + WALL_T, WALL_T, WALL_H))                   # south, left of door
        shell.append(box(420 + WALL_T / 2, -WALL_T / 2, 0, 60 + WALL_T, WALL_T, WALL_H))                     # south, right of door
        LIB.spawn_box_stand_in("room_shell", shell, False)

        # ---------- register ghost groups, interior first
        self.groups = {"interior": [], "ext_row": [], "city": []}
        for label, parts in ITEMS:
            LIB.spawn_box_stand_in(label, [box(*p) for p in parts], True)
        self.res["groups"]["interior"] = json.loads(LIB.describe_ghost_groups())
        n_int = len(ITEMS)
        for label, paths in self.row_groups.items():
            LIB.register_ghost_group(label, [c for p in paths for c in self.prims_comps(p)])
        for b in city_group:
            LIB.register_ghost_group(b["name"], [c for sl in b["slots"] for c in self.prims_comps(sl["path"])])
        allg = json.loads(LIB.describe_ghost_groups())
        self.res["groups"] = {"interior": allg[:n_int], "ext_row": allg[n_int:n_int + N_ROW], "city": allg[n_int + N_ROW:]}

        # ---------- cameras
        room_c = [ox + ROOM_W / 2, oy + ROOM_D / 2, oz + 60]
        row_box = Box()
        for p, _ in self.row_prims:
            row_box.add_box(self.bounds(self.prims_comps(p)))
        rc, rr = row_box.center, row_box.radius()
        city_box = Box()
        for b in city_group:
            city_box.add_box(b["box"])
        cc, cr = city_box.center, city_box.radius()
        self.cams = {
            "interior_overview": ([ox + ROOM_W / 2 - 40, oy - 230, oz + 640], [ox + ROOM_W / 2, oy + ROOM_D / 2 + 20, oz]),
            "interior_eye": ([ox + 400, oy + 25, oz + 165], [ox + 60, oy + 300, oz + 40]),
            "ext_row_front": ([rc[0] + 0.15 * rr, row_box.mx[1] + 1.6 * rr, row_box.mn[2] + 0.55 * rr], rc),
            "ext_row_along": ([row_box.mx[0] + 1.2 * rr, row_box.mx[1] + 0.7 * rr, row_box.mn[2] + 0.35 * rr], rc),
            "city_block": ([cc[0] - 1.1 * cr, cc[1] - 1.1 * cr, city_box.mn[2] + 0.8 * cr], cc),
        }
        self.res["cameras"] = {k: {"location": [round(x, 1) for x in v[0]], "target": [round(x, 1) for x in v[1]]}
                               for k, v in self.cams.items()}
        self.res["boxes"] = {"row": row_box.as_list(), "city_block": city_box.as_list(),
                             "room_origin": [round(ox, 1), round(oy, 1), round(oz, 1)]}

        # ---------- shots
        self.res["viewport"] = LIB.describe_viewport()
        log(f"viewport: {self.res['viewport']}")
        for cam, (loc, tgt) in self.cams.items():
            if not LIB.set_viewport_camera(vec(loc), look_at(loc, tgt)):
                raise RuntimeError("no viewport to drive: " + self.res["viewport"])
            yield from self.wait_s(2.5)
            for look in (0, 1, 2, 3):
                self.set_look(look)
                yield from self.wait_s(2.0 if look else 1.5)
                self.shoot(cam, look)
                yield from self.stats(cam, look)
        # shader complexity + quad overdraw on the two densest views
        for cam in ("ext_row_along", "city_block", "interior_eye"):
            loc, tgt = self.cams[cam]
            LIB.set_viewport_camera(vec(loc), look_at(loc, tgt))
            for mode in ("shadercomplexity", "quadoverdraw"):
                LIB.set_view_mode(mode)
                yield from self.wait_s(4.0)
                for look in (0, 1, 2, 3):
                    self.set_look(look)
                    yield from self.wait_s(2.0)
                    self.shoot(cam, look, mode)
                    yield from self.stats(cam, look, mode)
            LIB.set_view_mode("lit")
        # the overlap view again with a GPU profile per look (log only)
        console("r.ProfileGPU.ShowUI 0")
        loc, tgt = self.cams["city_block"]
        LIB.set_viewport_camera(vec(loc), look_at(loc, tgt))
        yield from self.wait_s(2.0)
        for look in (0, 1, 2, 3):
            self.set_look(look)
            yield from self.wait_s(2.0)
            log(f"PROFILEGPU BEGIN look {look}")
            console("ProfileGPU")
            yield from self.wait_s(2.0)
            log(f"PROFILEGPU END look {look}")
        self.set_look(0)
        yield from self.wait_s(1.0)
        # did any generated component get replaced while we held it (a resync would drop the overrides)?
        final = json.loads(LIB.describe_ghost_groups())
        lost = [g["label"] for g in final if g["alive"] != g["registered"]]
        self.res["components_lost_during_run"] = lost

    def cleanup(self):
        notes = []
        log("cleanup: restoring components")
        try:
            self.set_look(0)
            LIB.clear_ghost_groups()
        except Exception as exc:  # noqa: BLE001
            notes.append(f"clear failed: {exc}")
        stage = None
        try:
            stage = self.stage()
            if self.attached:
                log("cleanup: detaching the session sublayer")
                self.detach(stage)
                log("cleanup: detached")
        except Exception as exc:  # noqa: BLE001
            notes.append(f"detach failed: {exc}")
        if self.row_prims and self.actor is not None:
            yield from self.wait_until(lambda: all(self.actor.get_generated_component(p) is None for p, _ in self.row_prims), 120)
        log("cleanup: generated components gone")
        yield from self.wait_s(2.0)
        self.layer = None
        t = time.monotonic()
        while os.path.exists(SESSION_FILE) and time.monotonic() - t < 15:
            try:
                os.remove(SESSION_FILE)
            except OSError:
                yield
        try:
            os.rmdir(WORK)
        except OSError:
            pass
        leftover_actors = [a.get_name() for a in unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.Actor)
                           if a.get_name().startswith("GhostSpike_")]
        restored = stage is not None and list(stage.GetSessionLayer().subLayerPaths) == self.session_subs0
        still = [p for p, _ in self.row_prims if stage is not None and stage.GetPrimAtPath(p)]
        dirty1 = dirty_packages()
        new_dirty = sorted(set(dirty1[0]) - set(self.dirty0[0])) if hasattr(self, "dirty0") else []
        new_maps = sorted(set(dirty1[1]) - set(self.dirty0[1])) if hasattr(self, "dirty0") else []
        ok = restored and not still and not leftover_actors and not os.path.exists(SESSION_FILE) and not notes
        self.check("CLEANUP", "PASS" if ok else "FAIL",
                   f"session sublayers restored {restored}; prims left {still or 'none'}; spike actors left "
                   f"{leftover_actors or 'none'}; session file removed {not os.path.exists(SESSION_FILE)}; {notes or ''}")
        self.check("DIRTY", "INFO", f"new dirty /Game content {new_dirty or 'none'}; new dirty maps {new_maps or 'none'}",
                   new_dirty_content=new_dirty, new_dirty_maps=new_maps)
        if self.hash0 is not None:
            h1 = hash_tree(self.seq_dir)
            changed = sorted(k for k in set(self.hash0) | set(h1) if (self.hash0.get(k) or [None])[0] != (h1.get(k) or [None])[0])
            mtime = sorted(k for k in set(self.hash0) & set(h1) if self.hash0[k][2] != h1[k][2])
            self.check("SAFETY", "PASS" if not changed else "FAIL",
                       f"{len(h1)} sequence files; content changed {changed or 'none'}; mtime changed {mtime or 'none'}",
                       changed=changed, mtime_changed=mtime)

    def write(self):
        self.res["finished_utc"] = datetime.now(timezone.utc).isoformat()
        with open(RESULT, "w", encoding="utf-8") as f:
            json.dump(self.res, f, indent=2, default=str)
        st = {k: v["status"] for k, v in self.res["checks"].items()}
        log(f"DONE checks={st} shots={len(self.res['shots'])} result={RESULT}")


class Driver:
    def __init__(self, spike):
        self.spike = spike
        self.phase = "run"
        self.gen = spike.run()
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        # A stage resync (session sublayer attach / Load) pumps Slate from inside the step (Theatre's progress dialog),
        # which re-enters this callback: skip the nested tick.
        if getattr(self, "busy", False):
            return
        self.busy = True
        try:
            self._tick()
        finally:
            self.busy = False

    def _tick(self):
        try:
            next(self.gen)
        except StopIteration:
            self.advance()
        except Exception as exc:  # noqa: BLE001
            self.spike.res.setdefault("errors", []).append(f"{self.phase}: {exc!r}\n{traceback.format_exc()}")
            unreal.log_error(f"GHOSTSPIKE error in {self.phase}: {exc!r}\n{traceback.format_exc()}")
            self.advance()

    def advance(self):
        if self.phase == "run":
            self.phase = "cleanup"
            self.gen = self.spike.cleanup()
            return
        unreal.unregister_slate_post_tick_callback(self.handle)
        try:
            self.spike.write()
        finally:
            setattr(builtins, _FLAG, False)


def main():
    if getattr(builtins, _FLAG, False):
        unreal.log_error("GHOSTSPIKE already running")
        return
    spike = Spike()
    try:
        spike.preflight()
    except Exception as exc:  # noqa: BLE001
        spike.check("PRE", "FAIL", repr(exc))
        spike.write()
        return
    spike.check("PRE", "PASS", "stage found, sequence hashed")
    setattr(builtins, _FLAG, True)
    builtins._theatre_ghost_look_spike_driver = Driver(spike)


main()
