"""Brief 138 "SetDesg dresses the scene" - unattended end-to-end check (orchestrator #7, lane E2E, 2026-11-30).

Run in Theatre.exe with cor sc_02 open in Set Design, unattended via plan_dressing_e2e.json (run_plan.ps1 -EnvFile with the
sandbox block: registration goes ONLY to the sandbox registrar, labelled sandbox plumbing):

    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/dressing_e2e/dressing_e2e.py"

Returns at once; runs on Slate post-tick callbacks and ends with "DRESSINGE2E DONE". Drives ONLY console commands and
in-process Python (no keyboard / mouse input). Writes dressing_e2e_result.json + PNGs next to this file.

Checks (a-h of the brief): SAFETY hashes every file under the sequence folder before and after; nothing is saved (Theatre's
USD autosave is switched off in memory for the session, before the first hash, and left off until the editor quits).
Structure (generator steps, cleanup always runs) modelled on ghost_look_spike.py.
"""
import builtins
import hashlib
import json
import math
import os
import sys
import time
import traceback
from datetime import datetime, timezone

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)

from pxr import Sdf, UsdUtils  # noqa: E402
from theatre_py.python.utils import ue_bridge  # noqa: E402
from theatre_py.python.utils.scene_format import find_sequence_dir  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__)).replace("\\", "/")
FIXTURE = HERE + "/fixture_place_proposal.json"
RESULT = HERE + "/dressing_e2e_result.json"
DLIB = unreal.TheatreDressingProposalLibrary
GLIB = unreal.TheatreGhostLookLibrary
TOL_CM = 0.5
ROW_YAW = 25.0          # a non-axis yaw: a basis / handedness error moves corners (a 0 / 90 yaw would hide it)
_FLAG = "_theatre_dressing_e2e_running"


def log(msg):
    unreal.log("DRESSINGE2E " + msg)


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


def describe():
    return json.loads(DLIB.describe_dressing())


def undo_buffer():
    return json.loads(DLIB.describe_undo_buffer())


def r(v, n=2):
    return [round(float(x), n) for x in v]


def box_from_json(b):
    """Describe()'s BoxJson -> (min, max) lists, or None."""
    if not isinstance(b, dict):
        return None
    mn, mx = b.get("min"), b.get("max")
    return (list(mn), list(mx)) if mn and mx else None


def aabb_of_points(pts):
    return [min(p[i] for p in pts) for i in range(3)], [max(p[i] for p in pts) for i in range(3)]


def axis_diff(a, b):
    """Per-axis max(|dmin|, |dmax|) between two (min, max) boxes."""
    return [max(abs(a[0][i] - b[0][i]), abs(a[1][i] - b[1][i])) for i in range(3)]


def part_corners(part):
    """The 8 world corners of a view part (center_cm, size_cm [x,y,z] part-local UE basis, rotation_quat [x,y,z,w] UE)."""
    c = part["center_cm"]
    s = part["size_cm"]
    q = part.get("rotation_quat") or [0, 0, 0, 1]
    quat = unreal.Quat(float(q[0]), float(q[1]), float(q[2]), float(q[3]))
    out = []
    for k in range(8):
        v = unreal.Vector(s[0] / 2 * (1 if k & 1 else -1), s[1] / 2 * (1 if k & 2 else -1), s[2] / 2 * (1 if k & 4 else -1))
        w = quat.rotate_vector(v)
        out.append([c[0] + w.x, c[1] + w.y, c[2] + w.z])
    return out


def box_cm_aabb(box):
    """box_cm {center, size [w,d,h], yaw_deg} -> AABB (yaw sign is invisible to an AABB; the corner check covers it)."""
    c, s, yaw = box["center"], box["size"], math.radians(float(box.get("yaw_deg") or 0.0))
    hx = abs(math.cos(yaw)) * s[0] / 2 + abs(math.sin(yaw)) * s[1] / 2
    hy = abs(math.sin(yaw)) * s[0] / 2 + abs(math.cos(yaw)) * s[1] / 2
    hz = s[2] / 2
    return [c[0] - hx, c[1] - hy, c[2] - hz], [c[0] + hx, c[1] + hy, c[2] + hz]


def corner_match(expected, actual):
    """Max over expected corners of the distance to the nearest actual corner (cm)."""
    worst = 0.0
    for e in expected:
        worst = max(worst, min(math.dist(e, a) for a in actual))
    return worst


class E2E:
    def __init__(self):
        self.res = {"script": __file__, "started_utc": datetime.now(timezone.utc).isoformat(), "checks": {}, "shots": [],
                    "notes": [], "sandbox_label": "SANDBOX PLUMBING: the cor sc_02 test scene registers into the adopted "
                                                  "hem project in the sandbox catalog_real (MVL_PROJECT_ID / MVL_SEQUENCE_ID)"}
        self.actor = None
        self.root_real = None
        self.seq_dir = None
        self.hash0 = None
        self.master = None
        self.master_text0 = None
        self.master_dirty0 = None
        self.stage_path = None
        self.ghost_boxes = {}
        self.placed = []

    # ---------------------------------------------------------------- plumbing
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

    def master_text(self):
        return self.master.ExportToString()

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

    def view(self):
        from theatre_py.python.querylib.get_dressing_proposal import get_dressing_proposal
        v = get_dressing_proposal(self.stage_path)
        return json.loads(v) if isinstance(v, str) else v

    def set_autosave(self, enabled):
        """Theatre's USD autosave (TickAutoSave -> SaveStage) would WRITE a dirty master: off in memory (settings CDO, no
        SaveConfig), verified by read-back (same probe as envproposal_spike.py)."""
        cdo = unreal.get_default_object(unreal.load_class(None, "/Script/Theatre.TheatreStageSettings"))
        for name in ("auto_save_enabled", "b_auto_save_enabled", "bAutoSaveEnabled", "enable_auto_save"):
            try:
                prev = bool(cdo.get_editor_property(name))
                cdo.set_editor_property(name, bool(enabled), unreal.PropertyAccessChangeNotifyMode.NEVER)
            except Exception:  # noqa: BLE001
                continue
            if bool(cdo.get_editor_property(name)) == bool(enabled):
                return name, prev
        raise RuntimeError("could not switch Theatre's autosave off: refusing to run (it could save master)")

    def comps(self, prim_path):
        comp = self.actor.get_generated_component(prim_path)
        if comp is None:
            return []
        return [c for c in [comp] + list(comp.get_children_components(True)) if isinstance(c, unreal.PrimitiveComponent)]

    def placed_geometry(self, prim_path):
        """(AABB of every primitive component, oriented corners of every static mesh component's mesh box)."""
        pts, corners = [], []
        for c in self.comps(prim_path):
            origin, extent, _ = unreal.SystemLibrary.get_component_bounds(c)
            if extent.x == 0 and extent.y == 0 and extent.z == 0:
                continue
            pts += [[origin.x - extent.x, origin.y - extent.y, origin.z - extent.z],
                    [origin.x + extent.x, origin.y + extent.y, origin.z + extent.z]]
            if isinstance(c, unreal.StaticMeshComponent) and c.static_mesh is not None:
                bb = c.static_mesh.get_bounding_box()
                xf = c.get_world_transform()
                for k in range(8):
                    v = unreal.Vector(bb.max.x if k & 1 else bb.min.x, bb.max.y if k & 2 else bb.min.y, bb.max.z if k & 4 else bb.min.z)
                    w = xf.transform_location(v)
                    corners.append([w.x, w.y, w.z])
        return (aabb_of_points(pts) if pts else None), corners

    def shot(self, name):
        path = f"{HERE}/{name}.png"
        out = GLIB.capture_viewport(path)
        self.res["shots"].append({"name": name, "path": path, "result": out})
        log(f"shot {name}: {out}")
        return out.startswith("OK")

    def frame_ghosts(self, d):
        boxes = [box_from_json(e.get("ghost_world_bounds")) for e in d["entries"]]
        boxes = [b for b in boxes if b]
        mn = [min(b[0][i] for b in boxes) for i in range(3)]
        mx = [max(b[1][i] for b in boxes) for i in range(3)]
        c = [(a + b) / 2 for a, b in zip(mn, mx)]
        rad = max(150.0, 0.5 * math.dist(mn, mx))
        dist = rad / math.tan(math.radians(35)) * 1.3
        loc = [c[0] - dist * 0.75, c[1] - dist * 0.55, c[2] + dist * 0.55]
        rot = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*loc), unreal.Vector(*c))
        ok = GLIB.set_viewport_camera(unreal.Vector(*loc), rot)
        self.res["camera"] = {"location": r(loc, 1), "target": r(c, 1), "ok": bool(ok)}
        return ok

    # ---------------------------------------------------------------- a + b: preflight
    def preflight(self):
        name, prev = self.set_autosave(False)
        self.res["autosave"] = f"Theatre autosave property '{name}' switched off (was {prev}); left off until quit"
        self.actor = ue_bridge.find_stage_actor()
        if self.actor is None:
            raise RuntimeError("no stage actor")
        self.root_real = ue_bridge.get_stage_actor_root_layer_real_path(self.actor)
        stage = self.stage()
        self.seq_dir = find_sequence_dir(self.root_real)
        et = stage.GetEditTarget().GetLayer()
        if not et.identifier.replace("\\", "/").endswith("_master.usda"):
            raise RuntimeError(f"edit target is not master ({et.identifier}): not in Set Design")
        self.master = et
        self.hash0 = hash_tree(self.seq_dir)
        self.master_text0 = self.master_text()
        self.master_dirty0 = bool(self.master.dirty)
        self.undo0 = undo_buffer()
        d = describe()
        self.stage_path = d.get("stage_path") or self.root_real
        self.res.update({"root_layer": self.root_real, "sequence_dir": self.seq_dir, "master": self.master.identifier,
                         "sequence_files": len(self.hash0), "master_dirty_at_start": self.master_dirty0,
                         "master_text_len": len(self.master_text0), "undo_at_start": self.undo0})
        self.check("a_hash_before", "PASS", f"{len(self.hash0)} files under {self.seq_dir} hashed (sha256)")
        self.check("b_set_design", "PASS", f"edit target = master {self.master.identifier}; master text {len(self.master_text0)} chars, "
                                           f"dirty at start {self.master_dirty0}")

    def listing_rows(self):
        try:
            from theatre_py.python.assetlib import _warehouse
            _warehouse.clear_cache()
            listing = _warehouse.get_asset_browser_listing()
            text = json.dumps(listing, default=str)
            n = None
            if isinstance(listing, dict):
                for k in ("assets", "items", "rows", "records"):
                    if isinstance(listing.get(k), list):
                        n = len(listing[k])
                        break
            elif isinstance(listing, list):
                n = len(listing)
            return n, text
        except Exception as exc:  # noqa: BLE001
            return None, f"<listing error {exc!r}>"

    # ---------------------------------------------------------------- c: seed + ghost bounds
    def seed_and_check(self, label):
        console(f"Theatre.Dressing.Seed {FIXTURE} {ROW_YAW}")
        ok = yield from self.wait_until(lambda: (lambda d: d["state"] == "OPEN" and not d["busy"] and d["entries"]
                                                 and all(e.get("ghost_components", 0) > 0 for e in d["entries"] if e["status"] == "proposed"))(describe()), 120)
        d = describe()
        v = self.view()
        entries = [e for e in v.get("entries", []) if e.get("status") == "proposed"]
        rows, worst = [], 0.0
        for e in entries:
            de = next((x for x in d["entries"] if x["entry_id"] == e["entry_id"]), {})
            g = box_from_json(de.get("ghost_world_bounds"))
            exp_parts = aabb_of_points([c for p in e.get("parts", []) for c in part_corners(p)])
            exp_box = box_cm_aabb(e["box_cm"]) if e.get("box_cm") else None
            dp = axis_diff(g, exp_parts) if g else [math.inf] * 3
            db = axis_diff(g, exp_box) if (g and exp_box) else [math.inf] * 3
            worst = max(worst, max(dp), max(db))
            self.ghost_boxes[e["entry_id"]] = g
            rows.append({"entry_id": e["entry_id"], "name": e.get("name"), "code": e.get("code"), "size_cm": e.get("size_cm"),
                         "yaw_deg": e.get("yaw_deg"), "box_cm": e.get("box_cm"), "ghost_aabb": [r(g[0]), r(g[1])] if g else None,
                         "diff_vs_parts_cm": r(dp, 3), "diff_vs_box_cm_cm": r(db, 3), "ghost_components": de.get("ghost_components")})
        n_ok = bool(ok) and len(entries) == 6 and len(d["entries"]) == len(v.get("entries", []))
        status = "PASS" if (n_ok and worst <= TOL_CM) else "FAIL"
        self.check(label, status, f"proposal {v.get('proposal_id')} rev {v.get('revision')} state {v.get('state')}: {len(entries)} proposed "
                                  f"entries (fixture expects 6), ghost look {d.get('ghost_look')}; ghost AABB vs entry parts / box_cm worst "
                                  f"axis diff {worst:.3f} cm (tol {TOL_CM}); warnings {v.get('warnings')}", entries=rows)
        return v, d

    # ---------------------------------------------------------------- the run
    def run(self):
        n0, listing0 = self.listing_rows()
        self.res["listing_before"] = {"rows": n0, "error": listing0 if listing0.startswith("<listing error") else None}
        GLIB.ensure_ghost_materials()
        yield from self.wait_until(lambda: GLIB.ensure_ghost_materials(), 120)

        # c
        v, d = yield from self.seed_and_check("c_seed_ghosts")
        entries = [e for e in v.get("entries", []) if e.get("status") == "proposed"]
        if not entries:
            raise RuntimeError("nothing seeded")

        # d: screenshots
        self.frame_ghosts(d)
        yield from self.wait_s(3.0)
        self.shot("e2e_1_lookB_overview")
        target = entries[0]
        console(f"Theatre.Dressing.Hover {target['entry_id']}")
        yield from self.wait_s(2.0)
        dh = describe()
        self.shot("e2e_2_lookB_hover_label")
        label_ok = dh.get("hovered") == target["entry_id"] and dh.get("hover_label") == target.get("name")
        console("Theatre.Dressing.Hover none")
        yield from self.wait_s(1.0)
        dn = describe()
        cleared = not dn.get("hovered") and not dn.get("hover_label")
        self.check("d_screens_hover", "PASS" if (label_ok and cleared) else "FAIL",
                   f"hovered {dh.get('hovered')!r} label {dh.get('hover_label')!r} (want {target.get('name')!r}); after Hover none: "
                   f"hovered {dn.get('hovered')!r} label {dn.get('hover_label')!r}; shots {[s['result'][:40] for s in self.res['shots']]}")

        # d2: Matte View with ghosts up (follow-up 2026-11-30: ghosts own stencil band 128..254, Matte-stamped prims must get
        # NO ghost outline). Screenshot only: judged by eye; the stencil numbers are asserted in Theatre.Dressing.GhostLook.
        console("Theatre.MatteView 1")
        yield from self.wait_s(4.0)
        ms = self.shot("e2e_3_matteview_with_ghosts")
        console("Theatre.MatteView 0")
        yield from self.wait_s(2.0)
        self.check("d2_matte_view", "PASS" if ms else "FAIL",
                   "Matte View on with ghosts shown, screenshot e2e_3_matteview_with_ghosts.png (visual check: no ghost outline on matte-stamped prims)")

        # e: forced failure
        u0 = undo_buffer()
        console("Theatre.Dressing.Debug.FailAfterAccept 1")
        console("Theatre.Dressing.Accept")
        yield from self.wait_until(lambda: "Not accepted" in describe().get("status_line", "") and not describe()["busy"], 120)
        yield from self.wait_s(2.0)
        de = describe()
        u1 = undo_buffer()
        text_same = self.master_text() == self.master_text0
        ghosts_shown = de.get("ghosts_visible") and any(e.get("ghost_components", 0) > 0 for e in de.get("entries", []))
        ve = self.view()
        self.check("e_forced_failure", "PASS" if (text_same and u1["queue_length"] == u0["queue_length"]
                                                   and u1["undo_count"] == u0["undo_count"]) else "FAIL",
                   f"status {de.get('status_line')!r}; master text == pre-Seed {text_same}; undo queue {u0['queue_length']} -> "
                   f"{u1['queue_length']}, redo-able {u0['undo_count']} -> {u1['undo_count']} (newest {u1['newest_titles'][-1:]}); "
                   f"store state after {ve.get('state')!r}; ghosts still shown {bool(ghosts_shown)}; registration started "
                   f"{de.get('registering')}/{de.get('registration', {}).get('state')!r}",
                   ghosts_still_shown=bool(ghosts_shown), store_state_after=ve.get("state"))
        # re-seed (main agent's decision: the store says ACCEPTED after the forced path)
        v, d = yield from self.seed_and_check("e_reseed_ghosts")
        entries = [e for e in v.get("entries", []) if e.get("status") == "proposed"]

        # f: real accept
        u0 = undo_buffer()
        console("Theatre.Dressing.Accept")
        yield from self.wait_until(lambda: (lambda x: not x["busy"] and x["state"] == "ACCEPTED")(describe()), 180)
        da = describe()
        u1 = undo_buffer()
        va = self.view()
        placed = [e for e in va.get("entries", []) if e.get("status") == "placed" and e.get("prim_path")]
        self.placed = [e["prim_path"] for e in placed]
        stage = self.stage()
        yield from self.wait_until(lambda: all(self.comps(p) for p in self.placed), 180)
        yield from self.wait_s(2.0)
        rows, worst_ghost, worst_corner, tag_ok = [], 0.0, 0.0, True
        for e in placed:
            spec = self.master.GetPrimAtPath(e["prim_path"])
            tag = None
            if spec is not None and "theatre:blockoutTag" in spec.attributes:
                tag = spec.attributes["theatre:blockoutTag"].default
            prim = stage.GetPrimAtPath(e["prim_path"])
            if not tag and prim:
                a = prim.GetAttribute("theatre:blockoutTag")
                tag = a.Get() if a else None
            tag_ok = tag_ok and bool(tag) and spec is not None
            aabb, corners = self.placed_geometry(e["prim_path"])
            g = self.ghost_boxes.get(e["entry_id"])
            dg = axis_diff(aabb, g) if (aabb and g) else [math.inf] * 3
            exp = [c for p in e.get("parts", []) for c in part_corners(p)]
            cm = corner_match(exp, corners) if (corners and exp) else math.inf
            worst_ghost, worst_corner = max(worst_ghost, max(dg)), max(worst_corner, cm)
            rows.append({"entry_id": e["entry_id"], "prim_path": e["prim_path"], "in_master": spec is not None, "blockout_tag": tag,
                         "placed_aabb": [r(aabb[0]), r(aabb[1])] if aabb else None, "ghost_aabb": [r(g[0]), r(g[1])] if g else None,
                         "diff_vs_ghost_cm": r(dg, 3), "oriented_corner_err_cm": round(cm, 3), "mesh_corners": len(corners)})
        ghosts_hidden = all(e.get("ghost_components", 0) == 0 for e in da.get("entries", []))
        one_tx = u1["queue_length"] == u0["queue_length"] + 1 and (u1["newest_titles"] or [""])[-1] == "Accept set dressing"
        ok = (len(placed) == len(entries) and tag_ok and one_tx and ghosts_hidden and worst_ghost <= TOL_CM and worst_corner <= TOL_CM)
        self.check("f_accept", "PASS" if ok else "FAIL",
                   f"{len(placed)} placed in master of {len(entries)} entries; blockout tags all present {tag_ok}; undo queue "
                   f"{u0['queue_length']} -> {u1['queue_length']} newest {u1['newest_titles'][-1:]}; ghosts hidden {ghosts_hidden}; "
                   f"placed component AABB vs ghost worst axis diff {worst_ghost:.3f} cm; oriented mesh corners vs entry part "
                   f"worst {worst_corner:.3f} cm (tol {TOL_CM})", placed=rows, accept_status=da.get("status_line"))

        # f (registration)
        yield from self.wait_until(lambda: (lambda x: not x["registering"] and x["registration"]["state"] in ("registered", "partial", "failed"))(describe()), 240)
        dr = describe()
        reg = dr.get("registration", {})
        n1, listing1 = self.listing_rows()
        codes = [e.get("code") for e in placed]
        in_listing = {c: (c in listing1) for c in codes if c}
        self.res["listing_after"] = {"rows": n1, "codes_in_listing": in_listing}
        self.check("f_registration", "PASS" if reg.get("state") == "registered" else "FAIL",
                   f"state {reg.get('state')!r} key {reg.get('registration_key')!r} message {reg.get('message')!r}; items "
                   f"{[(i['dressing_id'], i['status'], i['error_code']) for i in reg.get('items', [])]}; sandbox listing rows {n0} -> {n1}, "
                   f"codes present {in_listing}", registration=reg)

        # g: one undo
        u0 = undo_buffer()
        console("TRANSACTION UNDO")
        yield from self.wait_until(lambda: not any(stage.GetPrimAtPath(p) for p in self.placed), 120)
        yield from self.wait_until(lambda: not any(self.comps(p) for p in self.placed), 120)
        yield from self.wait_s(2.0)
        u1 = undo_buffer()
        left = [p for p in self.placed if stage.GetPrimAtPath(p) or self.master.GetPrimAtPath(p)]
        text_same = self.master_text() == self.master_text0
        if not text_same:
            import difflib
            self.res["undo_master_diff"] = list(difflib.unified_diff(self.master_text0.splitlines(), self.master_text().splitlines(), lineterm="", n=1))[:80]
        self.check("g_undo_once", "PASS" if (not left and text_same) else "FAIL",
                   f"one TRANSACTION UNDO: placements left {left or 'none'}; master text == pre-Seed {text_same}; redo-able "
                   f"{u0['undo_count']} -> {u1['undo_count']}")

    # ---------------------------------------------------------------- h: cleanup (always runs)
    def cleanup(self):
        notes = []
        try:
            d = describe()
            if d.get("state") == "OPEN":
                console("Theatre.Dressing.Reject")
                yield from self.wait_s(1.0)
            console("Theatre.Dressing.Hover none")
            GLIB.release_viewport_camera()
        except Exception as exc:  # noqa: BLE001
            notes.append(f"reject / release failed: {exc!r}")
        yield from self.wait_s(2.0)
        # A master that was clean at start and whose text is back to the start: drop the dirty flag (Reload re-reads the
        # unchanged file) so nothing offers to save it at quit. A master dirty at start keeps its unsaved work untouched.
        try:
            if self.master is not None and self.master_dirty0 is False and self.master.dirty:
                if self.master_text() == self.master_text0:
                    ok = self.master.Reload()
                    notes.append(f"master clean at start, dirty after undo with identical text -> Reload() {ok}, dirty {self.master.dirty}")
                else:
                    notes.append("master text differs from start: NOT reloaded (left for inspection, never saved)")
        except Exception as exc:  # noqa: BLE001
            notes.append(f"master reload failed: {exc!r}")
        yield from self.wait_s(3.0)
        if self.hash0 is not None:
            h1 = hash_tree(self.seq_dir)
            changed = sorted(k for k in set(self.hash0) | set(h1) if (self.hash0.get(k) or [None])[0] != (h1.get(k) or [None])[0])
            mtime = sorted(k for k in set(self.hash0) & set(h1) if self.hash0[k][2] != h1[k][2])
            self.check("h_safety", "PASS" if not changed else "FAIL",
                       f"{len(h1)} sequence files; content changed {changed or 'none'}; mtime changed {mtime or 'none'}; "
                       f"master dirty now {self.master.dirty if self.master is not None else '?'}; {notes or ''}",
                       changed=changed, mtime_changed=mtime)
        self.res["cleanup_notes"] = notes

    def write(self):
        self.res["finished_utc"] = datetime.now(timezone.utc).isoformat()
        with open(RESULT, "w", encoding="utf-8") as f:
            json.dump(self.res, f, indent=2, default=str)
        st = {k: v["status"] for k, v in self.res["checks"].items()}
        log(f"DONE checks={st} result={RESULT}")


class Driver:
    def __init__(self, e2e):
        self.e2e = e2e
        self.phase = "run"
        self.gen = e2e.run()
        self.busy = False
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        if self.busy:        # a console command can pump Slate and re-enter
            return
        self.busy = True
        try:
            try:
                next(self.gen)
            except StopIteration:
                self.advance()
            except Exception as exc:  # noqa: BLE001
                self.e2e.res.setdefault("errors", []).append(f"{self.phase}: {exc!r}\n{traceback.format_exc()}")
                unreal.log_error(f"DRESSINGE2E error in {self.phase}: {exc!r}\n{traceback.format_exc()}")
                self.advance()
        finally:
            self.busy = False

    def advance(self):
        if self.phase == "run":
            self.phase = "cleanup"
            self.gen = self.e2e.cleanup()
            return
        unreal.unregister_slate_post_tick_callback(self.handle)
        try:
            self.e2e.write()
        finally:
            setattr(builtins, _FLAG, False)


def main():
    if getattr(builtins, _FLAG, False):
        unreal.log_error("DRESSINGE2E already running")
        return
    e2e = E2E()
    try:
        e2e.preflight()
    except Exception as exc:  # noqa: BLE001
        e2e.check("PRE", "FAIL", repr(exc))
        e2e.write()
        return
    setattr(builtins, _FLAG, True)
    builtins._theatre_dressing_e2e_driver = Driver(e2e)


main()
