"""
Smoke tests for the camera-placement atomics.

Each test routes through theatre_dispatch (base64 + JSON) so the full payload
path is exercised — this catches signature/annotation regressions that pure
function-call tests would miss.

Usage from the UE Python REPL (Window -> Developer Tools -> Output Log,
switch to Python):

    import importlib, scripts.tools.smoke_camera_placement as st
    importlib.reload(st)        # pick up edits without restarting the editor

    st.STAGE_PATH = r"D:/path/to/your/scope_master.usda"   # set once

    st.test_basis_vectors("/world/scope/chr/Hero")
    st.test_centroid(["/world/scope/chr/Hero"])
    st.test_centroid(["/world/scope/chr/Hero", "/world/scope/chr/Sidekick"])
    st.test_score()
    st.test_los_clear([0,0,150], [500,0,150])
    st.test_los_blocked([0,0,150], [500,0,150], blocker_aabb={"min":[200,-50,100],"max":[300,50,200]})
    st.test_ground_clearance()
    st.test_find_placements(["/world/scope/chr/Hero"])

    st.run_all(character="/world/scope/chr/Hero",
               second_character="/world/scope/chr/Sidekick")  # convenience

    # niepce-style end-to-end (creates real cameras on the stage):
    st.test_niepce_workflow([
        "/world/sq01/chr/baahu1",
        "/world/sq01/chr/bhalla1",
        "/world/sq01/chr/kattap1",
    ])
"""
from __future__ import annotations
import base64
import json

from scripts.theatre_dispatch import theatre_dispatch


# ---- edit this once ------------------------------------------------------
STAGE_PATH: str = r""
# --------------------------------------------------------------------------


def _quatf(quat_dict: dict) -> dict:
    """
    Wrap a {w, x, y, z} quat dict with the __type__:'quatf' tag the
    dispatcher expects on inputs. The FastAPI bridge stamps this for the
    agent automatically; smoke tests that go straight to theatre_dispatch
    have to add it themselves, otherwise the dict arrives untagged and
    handlers that operate on Gf.Quatf will fail.
    """
    return {"__type__": "quatf",
            "w": float(quat_dict["w"]),
            "x": float(quat_dict["x"]),
            "y": float(quat_dict["y"]),
            "z": float(quat_dict["z"])}


def _call(cmd: str, **kwargs):
    """Round-trip a tool call through theatre_dispatch."""
    payload = json.dumps({"cmd": cmd, "kwargs": kwargs})
    b64 = base64.b64encode(payload.encode("utf-8")).decode("ascii")
    print(f"\n--- {cmd} ---")
    print(f"  payload: {payload}")
    raw = theatre_dispatch(b64)
    if not raw:
        print("  -> (empty)")
        return None
    try:
        result = json.loads(raw)
    except json.JSONDecodeError:
        print(f"  -> {raw}")
        return raw
    print(f"  -> {json.dumps(result, indent=2)}")
    return result


def _require_stage():
    if not STAGE_PATH:
        raise RuntimeError(
            "Set scripts.tools.smoke_camera_placement.STAGE_PATH = r'...'"
        )


# ---- 1. get_prim_basis_vectors ------------------------------------------
def test_basis_vectors(prim_path: str) -> dict:
    """
    Expect: unit-length vectors. For an upright character imported from Maya,
    forward should be roughly ±Y and up roughly +Z. Cross-check that
    forward x right ≈ up (left-handed UE).
    """
    _require_stage()
    r = _call("get_prim_basis_vectors",
              stage_path=STAGE_PATH, prim_path=prim_path)

    f, ri, u = r["forward"], r["right"], r["up"]
    # Cross product f x ri should ≈ u in left-handed UE; print so the user sees.
    cross = [f[1] * ri[2] - f[2] * ri[1],
             f[2] * ri[0] - f[0] * ri[2],
             f[0] * ri[1] - f[1] * ri[0]]
    print(f"  forward x right (should ≈ up): {cross}")
    return r


# ---- 2. get_bounds_centroid ---------------------------------------------
def test_centroid(prim_paths: list) -> dict:
    """
    Single prim: centroid sits inside that prim's AABB.
    Multiple prims: centroid sits between the per-prim centroids.
    Verify aggregate_aabb min < max on every axis.
    """
    _require_stage()
    r = _call("get_bounds_centroid",
              stage_path=STAGE_PATH, prim_paths=prim_paths)
    if r and r.get("aggregate_aabb"):
        mn, mx = r["aggregate_aabb"]["min"], r["aggregate_aabb"]["max"]
        ok = all(mn[i] < mx[i] for i in range(3))
        print(f"  aabb sane (min<max all axes): {ok}")
    return r


# ---- 3. score_camera_candidates -----------------------------------------
def test_score() -> list:
    """
    Pure-math test, no stage involved. Targets at origin, desired direction
    is +X. Synthetic candidates should rank: +X > +Y ≈ origin-offset > -X.
    """
    candidates = [
        [100.0, 0.0, 0.0],     # exactly along +X (expect ≈ +1.0)
        [50.0, 50.0, 0.0],     # 45° in X-Y (expect ≈ +0.707)
        [0.0, 100.0, 0.0],     # +Y (expect 0.0)
        [-100.0, 0.0, 0.0],    # opposite (expect -1.0)
    ]
    r = _call("score_camera_candidates",
              target_point=[0.0, 0.0, 0.0],
              camera_offset_direction=[1.0, 0.0, 0.0],
              candidate_points=candidates)
    expected = "+1.0, +0.707, 0.0, -1.0 (descending)"
    print(f"  expected scores (in sorted order): {expected}")
    return r


# ---- 4. check_camera_los ------------------------------------------------
def test_los_clear(camera_point: list, focus_point: list,
                   subject_aabb: dict | None = None) -> dict:
    """
    Empty space between camera and focus → blocked: False.
    Pass two points known to have nothing between them in your scene.
    """
    _require_stage()
    kw = {"stage_path": STAGE_PATH,
          "camera_point": camera_point,
          "focus_point": focus_point}
    if subject_aabb is not None:
        kw["subject_aabb"] = subject_aabb
    r = _call("check_camera_los", **kw)
    print(f"  expected: blocked=False")
    return r


def test_los_blocked(camera_point: list, focus_point: list,
                     blocker_aabb: dict | None = None) -> dict:
    """
    Two ways to drive blocked=True:

    (a) Pass camera_point and focus_point that straddle a known prim in your
        scene. Leave blocker_aabb=None so the AABB cap is just length-eps;
        do_raycast will hit the in-between prim and report blocked.

    (b) Use the camera-inside-AABB path: pass blocker_aabb that ENCLOSES
        camera_point. check_camera_los reports blocked=True without even
        running do_raycast — useful as a deterministic test that doesn't
        depend on scene contents.
    """
    _require_stage()
    kw = {"stage_path": STAGE_PATH,
          "camera_point": camera_point,
          "focus_point": focus_point}
    if blocker_aabb is not None:
        kw["subject_aabb"] = blocker_aabb
    r = _call("check_camera_los", **kw)
    print(f"  expected: blocked=True")
    return r


# ---- 5. enforce_ground_clearance ----------------------------------------
def test_ground_clearance() -> dict:
    """
    Pure-math test. Two cases in one run:
      - low Z (-50) below mean (0)     -> raised to 0 + 50 = 50
      - high Z (200) above mean (0)    -> unchanged
    """
    print("\n>>> case A: low candidate (should be lifted)")
    r_low = _call("enforce_ground_clearance",
                  camera_point=[100.0, 100.0, -50.0],
                  reference_z_values=[-10.0, 0.0, 10.0],
                  min_clearance_cm=50.0)
    print(f"  expected: point.z = 50.0, raised=True, floor_z=0.0")

    print("\n>>> case B: high candidate (should stay put)")
    r_high = _call("enforce_ground_clearance",
                   camera_point=[100.0, 100.0, 200.0],
                   reference_z_values=[-10.0, 0.0, 10.0],
                   min_clearance_cm=50.0)
    print(f"  expected: point.z = 200.0, raised=False, floor_z=0.0")

    return {"low": r_low, "high": r_high}


# ---- bonus: full orchestrator -------------------------------------------
def test_find_placements(subject_prims: list,
                         camera_offset_direction: list | None = None,
                         distance_cm: float | None = None,
                         arc_deg: float = 45.0,
                         num_candidates: int = 8) -> dict:
    """
    End-to-end orchestrator call. Eyeball the top-ranked candidate:
      - point should sit on the camera_offset_direction side of centroid
        (default +Y), at ~distance_cm from centroid
      - lookat_quat should point the camera back at centroid
      - focal_distance_cm ≈ distance_cm
      - blocked=False if your scene has clear LOS
    """
    _require_stage()
    kw = {"stage_path": STAGE_PATH,
          "subject_prims": subject_prims,
          "arc_deg": arc_deg,
          "num_candidates": num_candidates}
    if camera_offset_direction is not None:
        kw["camera_offset_direction"] = camera_offset_direction
    if distance_cm is not None:
        kw["distance_cm"] = distance_cm
    return _call("find_camera_placements", **kw)


# ---- niepce workflow simulation -----------------------------------------
def test_niepce_workflow(subject_prims: list,
                         num_candidates: int = 10,
                         arc_deg: float = 180.0,
                         camera_offset_direction: list | None = None) -> dict:
    """
    Replicates niepce's iteration mode end-to-end without involving the
    agent. Useful for confirming the orchestrator's default produces the
    expected placement before blaming niepce.

    Steps:
      1. find_camera_placements(num_candidates, arc_deg, camera_offset_direction)
      2. Filter candidates with blocked=True.
      3. Pick a deterministic lens/aperture per candidate (cycled list, so
         the smoke test stays reproducible — niepce would vary by intent).
      4. add_camera + set_camera_intrinsics for each unblocked candidate.
      5. Print the list of created cameras with prim paths.

    Returns the orchestrator response augmented with the prim paths and
    intrinsics that were authored.
    """
    _require_stage()

    print("\n" + "=" * 60)
    print(" niepce workflow — find_camera_placements")
    print("=" * 60)
    placements = _call("find_camera_placements",
                       stage_path=STAGE_PATH,
                       subject_prims=list(subject_prims),
                       num_candidates=num_candidates,
                       arc_deg=arc_deg,
                       camera_offset_direction=camera_offset_direction)

    if placements is None or not placements.get("candidates"):
        print("  no candidates returned; aborting")
        return {"placements": placements, "created": []}

    print(f"\n  resolved camera_offset_direction: {placements['camera_offset_direction']}")
    print(f"  resolved distance_cm:       {placements['distance_cm']}")
    print(f"  centroid:                   {placements['centroid']}")

    # Cinematographic palette — cycled so the smoke test is deterministic.
    palette = [
        {"focal_mm": 85.0, "f_stop": 2.0,  "intent": "85mm @ f/2.0  intimate portrait"},
        {"focal_mm": 50.0, "f_stop": 2.8,  "intent": "50mm @ f/2.8  naturalistic mid"},
        {"focal_mm": 35.0, "f_stop": 4.0,  "intent": "35mm @ f/4.0  environmental"},
        {"focal_mm": 100.0,"f_stop": 2.0,  "intent": "100mm @ f/2.0 long-lens compressed"},
        {"focal_mm": 24.0, "f_stop": 5.6,  "intent": "24mm @ f/5.6  wide low-angle"},
    ]

    unblocked = [c for c in placements["candidates"] if not c.get("blocked")]
    blocked_count = len(placements["candidates"]) - len(unblocked)

    print(f"\n  {len(unblocked)} of {len(placements['candidates'])} candidates "
          f"unblocked ({blocked_count} dropped for occlusion)")

    created: list[dict] = []
    for i, cand in enumerate(unblocked):
        intent = palette[i % len(palette)]
        print("\n  --- candidate", i + 1, "---")
        print(f"  point: {cand['point']}  score: {cand['score']:.3f}  "
              f"raised: {cand['raised']}  focal_dist: {cand['focal_distance_cm']:.1f}cm")

        prim_path = _call("add_camera",
                          stage_path=STAGE_PATH,
                          location=cand["point"],
                          rotation=_quatf(cand["lookat_quat"]))

        if not isinstance(prim_path, str) or not prim_path:
            print(f"  add_camera did not return a prim path: {prim_path!r}")
            continue

        _call("set_camera_intrinsics",
              stage_path=STAGE_PATH,
              prim_path=prim_path,
              focal_mm=intent["focal_mm"],
              f_stop=intent["f_stop"],
              focus_distance_cm=cand["focal_distance_cm"])

        created.append({
            "prim_path": prim_path,
            "intent": intent["intent"],
            "point": cand["point"],
            "score": cand["score"],
        })

    print("\n" + "=" * 60)
    print(f" Authored {len(created)} cameras")
    print("=" * 60)
    for i, c in enumerate(created, 1):
        print(f"  {i}. {c['prim_path']:<48}  {c['intent']}  "
              f"(score {c['score']:.2f})")

    return {"placements": placements, "created": created}


# ---- run_all helper -----------------------------------------------------
def run_all(character: str, second_character: str | None = None) -> None:
    """Convenience batch-run. Pass a known character path; optionally a
    second one to also exercise multi-prim centroid + orchestrator."""
    _require_stage()
    print("\n" + "=" * 60)
    print(" 1) get_prim_basis_vectors")
    print("=" * 60)
    test_basis_vectors(character)

    print("\n" + "=" * 60)
    print(" 2a) get_bounds_centroid (single)")
    print("=" * 60)
    test_centroid([character])

    if second_character:
        print("\n" + "=" * 60)
        print(" 2b) get_bounds_centroid (pair)")
        print("=" * 60)
        test_centroid([character, second_character])

    print("\n" + "=" * 60)
    print(" 3) score_camera_candidates")
    print("=" * 60)
    test_score()

    print("\n" + "=" * 60)
    print(" 4a) check_camera_los — camera-inside-AABB short-circuit")
    print("=" * 60)
    test_los_blocked(
        camera_point=[0.0, 0.0, 100.0],
        focus_point=[500.0, 0.0, 100.0],
        blocker_aabb={"min": [-50.0, -50.0, 50.0],
                      "max": [50.0, 50.0, 150.0]},
    )

    print("\n" + "=" * 60)
    print(" 4b) check_camera_los — clear path (no AABB cap)")
    print("=" * 60)
    test_los_clear([0.0, 0.0, 100.0], [500.0, 0.0, 100.0])

    print("\n" + "=" * 60)
    print(" 5) enforce_ground_clearance")
    print("=" * 60)
    test_ground_clearance()

    print("\n" + "=" * 60)
    print(" 6) find_camera_placements (orchestrator)")
    print("=" * 60)
    subjects = [character] + ([second_character] if second_character else [])
    test_find_placements(subjects)

    print("\n" + "=" * 60)
    print(" all done.")
    print("=" * 60)
