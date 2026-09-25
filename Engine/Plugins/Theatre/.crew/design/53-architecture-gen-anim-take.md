# 53 — Architecture: TheatreGenAnimTake

Status: **DRAFT, UNREVIEWED — PHASE 1 (design only).** Architect, 2026-09-25, TIER=hard.
Brief: `51-brief-gen-anim-take.md` (D1–D15 treated as settled; not re-litigated here).
Research input: `52-research-waypoint-take-for-genanimtake.md` (its Part B is an agent proposal, not rulings).
Mocks: `53-mock-usd/` (hand-written `.usda` + `README.md` with mechanical validation expectations).

**Labelling rule for this document.** Every recommendation below is an **Architect proposal** unless it cites a
doc 51 decision number (D1–D15), in which case it restates that decision. Nothing here is a lead ruling. Claims I
could not verify from source are marked **UNVERIFIED** inline and collected in §17.

---

## 0. The design on one screen

```
/world/sq02/                                   (edits layer: ..._lay_v001_edits.usda — marks, take identity, bake record)
  takes/                    def Scope          Architect proposal: one sibling scope per sequence scope, for all takes moved to USD
    genAnim_7c1e4a90/       def (typeless)     one GenAnimTake
      token   theatre:takeType              = "TheatreGenAnimTake"        (D1 — one-way)
      int     theatre:genAnim:schemaVersion = 1
      string  theatre:genAnim:takeId        = "7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b"
      string  theatre:genAnim:displayName   = "Take 1"
      rel     theatre:genAnim:character     = </world/sq02/chr/hero1_1>
      token[] theatre:genAnim:markOrder     = ["m001","m002","m003","m004"]
      int     theatre:genAnim:nextMarkSerial= 5
      -- bake record (absent until first Record) --
      asset   theatre:genAnim:bake:cache             = @../../../takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda@
      string  theatre:genAnim:bake:inputHash         = "sha256:…"   (Python-computed, §8)
      string  theatre:genAnim:bake:solverFingerprint = "sha256:…"   (C++-computed, §8)
      int     theatre:genAnim:bake:startFrame / endFrame / substeps
      string[] theatre:genAnim:bake:warnings
      string  theatre:genAnim:bake:bakedAt
      m001/ m002/ m003/ m004/  def (typeless)  one mark each
        point3f theatre:genAnim:position      (USD stage units, stage WORLD space, via ue_loc_to_usd)
        double  theatre:genAnim:holdSeconds    (>= 0)
        double  theatre:genAnim:travelSeconds  (UNAUTHORED = blank = natural pace, D15)
        token   theatre:genAnim:gait           ("auto"|"walk"|"run"|"sprint")
        double  theatre:genAnim:turnDegrees    (signed; + = turn to the character's RIGHT)
        double  theatre:genAnim:bake:arriveSeconds / bake:leaveSeconds   (solve results, absent until Record)

/world/sq02/chr/hero1_1/manny/Animation        (lay layer: ..._lay_v001.usda — payload ONLY, D8 + hard rule)
  over "Animation" (prepend payload = @../../../takes/…/…_v001.usda@</Animation>)

/world/sq02/chr/hero1_1/manny/Animation        (master layer — UNCHANGED by this feature)
  def SkelAnimation "Animation" { uniform token[] joints; [half3[] scales] }  + rel skel:animationSource on SkelRoot

{shot}/takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_vNNN/sq02_sh001_hero1_1_genanim_7c1e4a90_vNNN.usd[a|c]
  def SkelAnimation "Animation" { joints (== master's, same order); translations/rotations time-sampled;
                                  scales static }   ROOT MOTION LIVES IN THE `root` JOINT (§13.1)
```

---

## 1. Scope

In: USD schema for takes/marks/bake record; layer ownership; cache file location + activation (D8); staleness;
mark-kind derivation (D13/D15); dispatch handler surface (UE units); C++ module placement; FTheatreNavAction reuse;
solver timing contract (D3/D4/D5/D13/D15); bake pipeline (D6/D7/D11/D12/D14); build plan.

Out: the solver's internal algorithm beyond its contract; Slate layout (D15 is authoritative for card vocabulary);
the corner-rounding re-architecture (doc 51 addendum: prototype for v1, re-architect after).

---

## 2. Schema form — typeless `def` + namespaced custom attributes (Architect proposal)

Chosen: **typeless `def` prims with `theatre:genAnim:*` custom attributes; one `theatre:takeType` token.**
Rejected: a codeless typed schema (`def TheatreGenAnimTake`) or applied API schema (`TheatreGenAnimTakeAPI`).

Why (the kill argument is the second bullet):
- Theatre runs **two USD runtimes** against the same files: UE's bundled USD (the stage actor) and theatre_py's pxr
  (rez `OpenUSD-25.05` / usd-core). A codeless schema must be registered (plugInfo + generatedSchema) in **both**.
- **A schema changes what `Get()` returns.** Schema attributes have fallback values; an unauthored attribute
  resolves to the fallback in a runtime that has the plugin and to `None` in one that doesn't. The staleness hash (§8)
  and the solver's inputs would then silently differ between the two runtimes. Typeless prims have no fallbacks:
  absent means absent everywhere.
- UE: a prim with an unregistered type is treated like a typeless prim anyway; a registered typed schema buys UE
  nothing (no translator would exist for it).
- Reversible direction: a typeless-with-attrs prim can later be given a `typeName` (migration = set one field) if a
  schema is ever wanted. The reverse is harder. The attribute names are the actual one-way door, not the prim type.

Takes and marks are **not Xformable**, and mark positions are **raw attributes, not xformOps**: they must not inherit
an ancestor transform and must not become UE scene components (see §13.3).

---

## 3. Namespace and prim naming

| Thing | Path / name | Rule |
|---|---|---|
| Takes scope | `/world/{scope}/takes` (`def Scope`) | Sibling of `chr`/`prp`/`cameras` (CLAUDE.md stage convention). Named generically on purpose: D2 records the lead's direction to move all shot uasset data to USD; other take types can land here later with their own `theatre:takeType`. |
| Take prim | `genAnim_<first 8 hex of takeId>` | Created once, **never renamed**. Collision (1 in 4.3e9 within one scope) → creation retries with a new GUID. |
| Mark prim | `m001`, `m002`, … from `nextMarkSerial` | Monotonic, **never reused** after delete, **never renamed** on reorder. Readable for agents ("move m003"). |
| Take identity | `theatre:genAnim:takeId` = RFC-4122 GUID string, lowercase, hyphenated | Survives a lay-version carry (§13.2) and names the cache folder. |

`{scope}` is the sequence scope (`MVL_SCOPE`, e.g. `sq02`), matching `/world/sq02/chr/hero1_1`.

---

## 4. Which layer holds what

| Layer | GenAnimTake content | Written by | Hard-rule check |
|---|---|---|---|
| `{shot}/lay/layout/{ver}/..._lay_{ver}_edits.usda` | `takes` scope, take prims, mark prims, bake record (hash, cache path, results) | new `animlib` atomics (§9) | D2: "in the shot's edits layer". Interactive edits go to edits (ratified 2026-09-11, doc 51 Constraints). |
| `..._lay_{ver}.usda` | `over "Animation" (prepend payload = @cache@</Animation>)` on the character's skel-root leaf — nothing else | **existing** `animlib.load_skel_anim_to_layer` via `UTheatreStatics::AddAnimationToLayer` (D8) | lay = payload only. |
| `master/{seq}_master.usda` | **nothing new.** Static binding (`joints`, `[scales]`, `skel:animationSource`) stays as authored by `bind_skel_topology_to_master` | — | master = static skel binding. |
| `{seq}_scene_clips.usda` | **nothing.** | — | pure ClipsAPI. |
| cache file (own layer) | `def SkelAnimation "Animation"` with time-sampled `translations`/`rotations` incl. root motion; static `joints` (== master's) and `scales` | C++ baker (§12) | Composes via the lay payload only. `joints` in the cache is **shadowed** by master's local opinion (L beats P) — see §12 step 7 for why it is still authored. |

The take never writes the character's slot xform, never writes to master, never writes skel topology outside master.

---

## 5. Cache file: location, format, payload, activation (D8)

**Location** (Architect proposal — mirrors `animlib/save_animation.py:237-244` exactly, with prefix `genanim_<8hex>`):
```
{shot_dir}/takes/{slot_name}/genanim_<8hex>/genanim_<8hex>_v{NNN}/{seq}_{shot}_{slot_name}_genanim_<8hex>_v{NNN}.usd[c|a]
```
`{shot_dir}/takes/` is outside the versioned `lay/layout/{ver}/` directory, so a lay-version carry keeps every
relative asset path valid (both `lay/layout/v001/` and `lay/layout/v002/` resolve `../../../takes/…` to the same
file — §13.2). Version numbers come from the existing `animlib.next_take_version` scan.

**Immutability** (Architect proposal): a cache file is written once and never modified. A re-Record writes `v{NNN+1}`
and repoints the payload. Rationale: UE's USD asset cache keys AnimSequences by content hash
(`USDSkelSkeletonTranslator.cpp:1825-1837`), `Sdf` layers are pinned per process (`utils/layer_registry.py`,
CLAUDE.md), and a carried lay version may reference the same file — overwrite-in-place would make all three stale
silently. Old versions are retained (disk is cheap; D12 says each bake is its own result). Garbage collection is a
later tool.

**Format**: `.usdc` in production (a 161-joint × ~400-frame bake is ~4–5 MB as text; it is also re-flattened into the
shot clip). Mocks use `.usda` for readability. Two-way door: readers take any extension.

**Payload + activation (D8)**: activation is **the existing `TheatreAnimTake` path**, unchanged:
`UTheatreShots::ActivateTakeForPrim` (`TheatreShots.cpp:193-204`, one active take per prim, deactivates the
current one) → `UTheatreGenAnimTake::SetTakeActiveState(true)` → `UTheatreStatics::AddAnimationToLayer`
(`TheatreStatics.cpp:382-423`) → `load_skel_anim_to_layer(lay, slot, cache)` (swap-in: `remove_payload` +
`add_payload(target_prim_path="/Animation", make_relative=True)`, `load_skel_anim_to_layer.py:122-131`).
Deactivation → `unload_skel_anim_from_layer`. No GenAnimTake-specific activation code.

**"Which take is active" is derived, not stored** (Architect proposal): a GenAnimTake is active iff the composed
lay payload on its character's `Animation` leaf resolves to the same file as its `theatre:genAnim:bake:cache`.
No `active` attribute — a second copy of that truth could disagree with the payload, and the payload is what UE
actually plays.

---

## 6. Take identity and selection matching

- **USD identity** = `theatre:genAnim:takeId` (GUID). Prim path is the address; GUID is the identity.
- **UObject projection** (`UTheatreGenAnimTake`): rebuilt from `querylib.list_gen_anim_takes` on shot load and
  refreshed on USD change under `/world/{scope}/takes`. It holds `TakePrimPath` + `TakeId` as transient caches.
- **Selection** (Architect proposal): the take exposes one timeline section whose `FTheatreSectionBase::SectionId`
  is **set to the take's GUID** (parsed from USD). The editor subsystem resolves a selected section by GUID
  (`GetSectionIndexById`-style, `TheatreWaypointTake.h:47`), not by `FStructView` pointer equality
  (`TheatreWaypointEditorSubsystem.cpp:410-428` — which cannot work when the section is rebuilt from USD).
- **Integration risk — the biggest C++ one** (see §10, §16 Q12): `UTheatreTakeBase` persists `Name`,
  `ParentPrimPath`, `bIsBaked`, `bIsTakeActive`, `TakeFilePath`, `TakeUsdPath` as UPROPERTYs
  (`TheatreTakeBase.h:44-124`), and `UTheatreShots::SaveShot` writes `ActorTakes` to the shot uasset. D2 says the
  projection holds nothing USD doesn't. Every one of those fields must be *projected* for GenAnimTake, and a
  GenAnimTake must never be resurrected from the uasset over what USD says.

---

## 7. Mark kinds (D13, D15) — derived, never stored

Given `markOrder = [m_0 … m_n]`:

| Kind | Rule | Trajectory (D13) |
|---|---|---|
| START | index 0 | take t=0 is here; Hold/Turn editable; Travel/Gait **must be unauthored** (validated) |
| GOAL | index n, n ≥ 1 | always a stop (velocity 0 at end); Hold/Turn apply after arrival |
| STOP | interior, `holdSeconds > 0` **or** `turnDegrees != 0` | exact: velocity 0 within 5.0 cm, legs split, standing turn |
| PASS | interior, otherwise | route hint; corner rounded; timing at closest approach |

This is exactly `FTheatreNavAction::IsNoOp()` (`TheatreNavAction.h:108-111`) under the mapping in §10.3, as D13
requires. A take with one mark (START only) is valid but not bakeable. D15 "Add Marks APPENDS": a new mark gets the
next serial and is appended to `markOrder`, so it becomes GOAL and the old GOAL becomes interior (PASS or STOP by
its own hold/turn). Reorder keeps START at index 0 (D15 "START row fixed"; validated).

---

## 8. Staleness

### 8.1 Two fingerprints, each computed by exactly one language (Architect proposal)

A byte-identical canonicalisation implemented twice (C++ and Python) is a classic silent-divergence bug, especially
for floats. So:

| Fingerprint | Computed by | Covers | Mismatch means |
|---|---|---|---|
| `bake:inputHash` | **Python only** (`querylib.get_gen_anim_take`) | everything authored on the stage that the solve reads | **STALE** (hard): Record needed; D15 "dirty" |
| `bake:solverFingerprint` | **C++ only** (baker) | solver/baker code version + every tunable it read | **SOLVER DRIFT** (soft): badge, still playable — Architect proposal, §16 Q4 |

**No TOCTOU**: the baker obtains `input_hash` from the same `get_gen_anim_take` response it solves from, and
`record_gen_anim_bake` writes *that* value — it never recomputes. An edit made during a bake therefore leaves the
take correctly STALE afterwards.

### 8.2 `inputHash` canonical serialisation (exact)

```python
def _h(x: float) -> str:            # exact, locale-free, no repr() ambiguity
    x = float(x)
    if x == 0.0: x = 0.0            # normalise -0.0
    return x.hex()

canonical = {
  "schema": 1,
  "takeType": "TheatreGenAnimTake",
  "upAxis": UsdGeom.GetStageUpAxis(stage),                   # "Y"
  "metersPerUnit": _h(UsdGeom.GetStageMetersPerUnit(stage)),
  "timeCodesPerSecond": _h(stage.GetTimeCodesPerSecond()),
  "startTimeCode": _h(shot_start),                            # §11.4
  "character": str(rel target path),                          # "/world/sq02/chr/hero1_1"
  "characterXform": [_h(v) for row in M for v in row],        # UsdGeom.Xformable(slot).ComputeLocalToWorldTransform(shot_start), row-major, 16
  "skelJoints": sha256("\n".join(composed Animation.joints)).hexdigest(),
  "marks": [ {                                                # in markOrder
      "p": [_h(c) for c in position],                         # float(Gf.Vec3f component) — the authored float32, exactly
      "hold": _h(holdSeconds or 0.0),
      "travel": None if travelSeconds unauthored else _h(travelSeconds),
      "gait": gait or "auto",
      "turn": _h(turnDegrees or 0.0) } ... ]
}
blob = json.dumps(canonical, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False).encode("utf-8")
input_hash = "sha256:" + hashlib.sha256(blob).hexdigest()
```
Values are read with `Usd.Attribute.Get(Usd.TimeCode.Default())`; a time-sampled mark attribute is rejected (raise),
never hashed. Mark **names are excluded** (a delete + identical re-add solves identically, so it must not be stale);
**order is included** (it is the list order).

### 8.3 What is deliberately excluded, and what each exclusion costs

| Excluded input | Consequence (a bake that looks fresh but isn't) | Mitigation |
|---|---|---|
| **Navmesh / collision / set geometry** | Set dressing moved after the bake: the baked path may cross it; take shows FRESH. **This is the one real silent-wrongness hole.** | Not hashable cheaply or stably. Architect proposal: an on-demand `route clearance` check (§16 Q5). Lead must accept or fund it. |
| Other characters' takes | By construction (D11). Two takes may collide; neither goes stale. | D10 proximity warning + ghosts. |
| ABP, motion-matching DB, Chooser, anim content | Poses come from older content; **root trajectory and every mark time are unaffected** because root motion is off and C++ owns the transform (doc 51 Goals, ruling 2026-09-22). Cosmetic only. | None needed; re-Record refreshes. |
| Chooser randomness | Accepted (D14). | — |
| Mark names, displayName, bake results | Do not affect the solve. | — |
| Character rest pose / proportions | Cosmetic (same skeleton, D-constraints: Manny only). | `skelJoints` catches a skeleton swap. |

In `solverFingerprint` (C++), not `inputHash`: solver+baker code version constant (hand-bumped when solve semantics
change), engine version string, SHA-256 of the gait-profile asset content (D9; today `Saved/TheatreGaitProfile.json`),
sorted `name=value` of every `Theatre.Nav.*` / `Theatre.GenAnim.*` CVar the solve/bake reads (corner rounding
`Round`/`LatAccelCmS2`/`MinRadiusCm`, `MarkApproachDecelCmS2`, gait bands, …), substeps, settle parameters, proxy
mesh + ABP asset paths. Exclusion consequence if this fingerprint were dropped: a CVar or code change between bakes
leaves old bakes looking fresh.

### 8.4 States (reported by `get_gen_anim_take` / projected in C++)

`NEVER_BAKED` (no `bake:inputHash`) → `MISSING_CACHE` (cache asset doesn't resolve on disk) → `STALE`
(input hash differs) → `SOLVER_DRIFT` (C++ only) → `FRESH`. First match wins. D15 behaviour: Play/Record on
NEVER_BAKED/STALE/MISSING_CACHE → solve + bake; FRESH/SOLVER_DRIFT → play/scrub.

---

## 9. Dispatch handlers — UE-coords contract on every one

All values across the boundary are UE: locations `[x, y, z]` cm Z-up; angles degrees, **+ = right turn** (UE yaw
sign, `TheatreNavAction.h:52-54`); times seconds. Conversion at handler entry/exit only, through
`utils/usd_conversion_utils.py` (`ue_loc_to_usd` / `usd_loc_to_ue`). `stage_path` is the **scene root** and
`shot` the shot id, resolved through `stagelib/_shot_layer_paths.shot_layer_paths` (same as
`set_shot_instance_transform`). Writers are **no-save** atomics on the pinned edits layer (house contract);
C++ saves the edits layer on card close and on Record; `exit_shot` already saves it (`exit_shot.py:72-73`).
Per the "no raw quaternions to agents" rule, any returned orientation is `yaw_degrees` + `{forward, right, up}`.

**Mark dict** (returned everywhere):
`{"name": "m003", "index": 2, "kind": "START|PASS|STOP|GOAL", "location": [x,y,z] /*cm*/, "hold_seconds": float,
"travel_seconds": float|None, "gait": "auto|walk|run|sprint", "turn_degrees": float,
"baked": {"arrive_seconds": float, "leave_seconds": float} | None}`

| Handler | Signature | Notes |
|---|---|---|
| `animlib.create_gen_anim_take` | `(stage_path, shot, character_prim_path, start_location: list[float]\|None = None, display_name: str = "") -> dict` | Creates scope/take/START (`m001`). `start_location` None = slot's composed world location. Refuses non-Manny characters (skelJoints check, doc 51 v1 constraint). Returns take dict. |
| `animlib.add_gen_anim_mark` | `(stage_path, shot, take_path, location: list[float]) -> dict` | Appends (D15). New mark: hold 0, travel unauthored, gait "auto", turn 0. |
| `animlib.set_gen_anim_mark` | `(stage_path, shot, take_path, mark_name, location=None, hold_seconds=None, travel_seconds=None, clear_travel: bool = False, gait=None, turn_degrees=None) -> dict` | `None` = unchanged. `clear_travel=True` removes the attribute spec (blank). Validates hold ≥ 0, travel > 0, gait token, turn ∈ [-180, 180], START has no travel/gait. |
| `animlib.remove_gen_anim_mark` | `(stage_path, shot, take_path, mark_name) -> dict` | Refuses START. Removes prim + `markOrder` entry in one `Sdf.ChangeBlock`. |
| `animlib.reorder_gen_anim_marks` | `(stage_path, shot, take_path, mark_order: list[str]) -> dict` | Must be a permutation with START first. |
| `animlib.set_gen_anim_take_info` | `(stage_path, shot, take_path, display_name: str) -> dict` | |
| `animlib.delete_gen_anim_take` | `(stage_path, shot, take_path) -> dict` | If active, unloads the payload first (`unload_skel_anim_from_layer`). Cache files are kept. |
| `animlib.new_gen_anim_cache_path` | `(stage_path, shot, take_path) -> str` | Next `_v{NNN}` path; creates the directory. Called by the baker before writing. |
| `animlib.record_gen_anim_bake` | `(stage_path, shot, take_path, cache_path, input_hash, solver_fingerprint, start_frame: int, end_frame: int, substeps: int, mark_results: list[dict], warnings: list[str], activate: bool = True) -> dict` | The only bake-record writer. Refuses unless the cache has `/Animation` with `joints` **identical, in order,** to the composed master `joints`. Writes all `bake:*` attrs in one `Sdf.ChangeBlock`, saves edits. Activation itself is done by C++ through D8's path, not here — `activate` only tells C++ what the caller wants (Architect proposal: keep the one activation path in one place). |
| `querylib.list_gen_anim_takes` | `(stage_path, shot, character_prim_path: str\|None = None) -> list[dict]` | `{take_path, take_id, display_name, character, mark_count, state, is_active}` |
| `querylib.get_gen_anim_take` | `(stage_path, shot, take_path) -> dict` | Full take: marks (UE), `input_hash` (current), `state`, `is_active`, `bake` record, `character` `{prim_path, location, yaw_degrees, forward, right, up}`, `shot_start_frame`, `fps`. |
| `querylib.get_gen_anim_root_trajectory` | `(stage_path, shot, take_path, frame_step: int = 1) -> dict` | From the take's cache (active or not) via `UsdSkel.AnimQuery` × the Skeleton's world transform on the shot stage, then `usd_loc_to_ue`. `{frames, locations: [[x,y,z]], yaw_degrees, forward}`. Feeds ghosts, D10 proximity and agents (the slot's own transform no longer tells you where she is — §13.1). |
| *(existing)* `animlib.load_skel_anim_to_layer` / `unload_skel_anim_from_layer` | unchanged | D8. |

All new writers regenerate `theatre_tools.json`; per CLAUDE.md, re-run `generate()` deliberately — do not trust
the mtime check.

---

## 10. C++ architecture

### 10.1 Placement (Architect proposal — **recommend, not decide**)

| Piece | Module | Why |
|---|---|---|
| `UTheatreGenAnimTake`, `ETheatreTakeType::GenAnimTake` (append at the END of the enum) | `Theatre` (`TimelineObjects/`) | Same home as every take type (doc 52 §1). |
| Timing solver `FTheatreGenAnimSolver` | `Theatre` (`Blocking/`) | Next to `TheatreNavGroup`, corner rounding, driver. |
| Baker `UTheatreGenAnimBaker` + cache writer | `Theatre` (`Blocking/`, cache writer `Private/`) | Needs the proxy, driver, PathFollowing, USDUtilities. |
| Card, handles, ghosts, editor subsystem | **new module `TheatreGenAnimEditor`** | Mirrors `TheatreWaypointEditor` (doc 52 §1). Keeps Slate/actor-authoring out of core. |

**Recommendation**: new `TheatreGenAnimEditor` module, and as part of it **extract** the placement
`IInputProcessor` (today file-local in `TheatreWaypointEditorSubsystem.cpp:45-179`) and `UTheatreWaypointPathComponent`
into a shared public location rather than copying them. Alternative (extend `TheatreWaypointEditor`): fewer modules,
but couples a take that authors USD to one that authors uasset, and its subsystem's singular
`ActiveTake`/`ActiveSectionIndex` state (doc 52 §6) would need generalising anyway. Lead/orchestrator call.
Either way: add `TheatreWaypointEditor` (and the new module) to CLAUDE.md's module table — doc 52 found it missing.

### 10.2 Projection lifecycle

- **Shot load**: `list_gen_anim_takes` → create/refresh one `UTheatreGenAnimTake` per USD take; set
  `ParentPrimPath` from the `character` rel; set `bIsTakeActive` from §5's derivation; set `bIsBaked` =
  state ≠ NEVER_BAKED; `TakeUsdPath` = resolved cache path. Any GenAnimTake instance in `ActorTakes` with no USD
  prim is dropped (USD wins). If a `TheatreAnimTake` on the same prim also claims active while the lay payload says a
  GenAnimTake is live, USD wins and a warning is logged (cross-type flag drift — pre-existing hazard).
- **Serialisation** (Architect proposal): GenAnimTake projections are **not** saved into the shot uasset (transient
  list, or `ActorTakes` filtered at save). The exact mechanism touches every `GetTakesForPrim` consumer — needs an
  `unreal-engineer` feasibility pass before build (§16 Q12).
- **Refresh**: subscribe to the stage actor's prim-changed delegate filtered to `/world/{scope}/takes` (or the
  outliner VM store's batch delegate), re-query, rebuild. An agent's `set_gen_anim_mark` therefore shows STALE in the
  card without polling (doc 51 acceptance).
- **Mutations** from the card/handles call the §9 atomics; nothing is cached as authoritative in C++.
- **Undo** (UNVERIFIED): wrap each gesture in `FScopedTransaction`; whether `AUsdStageActor`'s transactor captures
  layer edits made from Python inside it must be tested in QA.

### 10.3 FTheatreNavAction reuse — verbatim, as solver input only

Mark → `FTheatreNavAction{ HoldSeconds = holdSeconds; Facing = turnDegrees != 0 ? RelativeDelta :
KeepTravelDirection; TurnDeltaDeg = turnDegrees; bTurnBeforeHold = false; bAuthored = true; }`.
`IsNoOp()` then *is* the PASS/STOP split (D13). `FacingYawDeg`/`bAuthored` are transient solver state and are
**not** persisted — the USD schema is not a serialisation of the struct. `UseMarkArrow` is unused in v1.
Sign convention matches with **no conversion**: the USD `turnDegrees` is defined semantically (+ = the character's
right), which is `TurnDeltaDeg`'s definition. No coordinate transform is applied to a turn anywhere in this design.

---

## 11. Solver timing contract

Inputs: ordered marks (UE), the character's start transform, gait profile (D9), navmesh. Output: a driven polyline
(corners rounded at PASS marks), a per-leg cruise/gait schedule, predicted arrive/leave per mark, warnings.

1. **Legs.** Leg *i* runs from mark *i-1*'s **departure** to mark *i*'s **arrival** (D3). Departure = arrival +
   hold + standing-turn duration (Architect proposal: the turn is *additional* to the hold, matching
   `FTheatreNavAction`'s "hold and turn are separate things"; §16 Q3). First leg counts from take t=0 (D3).
2. **Travel optional** (D15). Blank → the leg's gait at its natural cruise (walk = 200 cm/s measured, doc 51
   addendum). Given → required average speed = leg path length / travel.
3. **Gait on the leg INTO the mark** (D5). **`auto` reading** (Architect interpretation, flagged in §18):
   `auto` + blank travel = walk (D15 "auto = walk"); `auto` + authored travel = derived from required speed,
   staging up through measured bands (doc 51 Goals). The acceptance criterion "no walk cycle above the walk band's
   measured max" rules out walking at 460 cm/s, so `auto` cannot mean walk when travel demands more.
   An explicit override (`walk` with a short travel) is honoured and warned (D4).
4. **Time origin.** Take t=0 = the shot's start time code. Source (Architect proposal): `startTimeCode` of the shot
   root layer `{seq}_{shot}.usda` (authored by `create_shot` → `set_stage_timecodes`, `create_shot.py:76`). C++
   `UTheatreShots::ShotStartFrame` must agree; disagreement is a load-time error, not a silent pick (UNVERIFIED that
   they are always equal today).
5. **Infeasible → warn and solve** (D4). Warnings are stored in `bake:warnings`, text like doc 51's example.
6. **STOP marks** split the path into independently solved runs; velocity 0 within 5.0 cm (D13, doc 51 acceptance);
   approach decel **per gait** from the gait profile (doc 51 addendum — not the shipped single 400 cm/s²).
7. **PASS marks**: corner rounded (prototype `TheatreNavCornerRounding`, v1 per doc 51); timing measured at closest
   approach. **Debt (3) is now payable**: this solver owns timing, so the fillet radius must use the *solved* speed at
   the corner, not cruise; radius changes path length, which changes speed — iterate to a fixed point (2–3 passes).
8. **No arrive-together pacing** (D11b). Per-character approach shaping only.
9. **Frame mapping.** Times are continuous seconds. Frame = `startTimeCode + round(t · timeCodesPerSecond)` only at
   sampling/display. Travel 1.2 s at 24 fps = 28.8 frames: arrival lands between frames; acceptance is ±1 frame.
10. **Initial facing** (Architect proposal, §16 Q1): the slot's composed yaw at `startTimeCode`; START's turn is
    relative to that facing. **Deviation**: the group-drive pump measures a START relative turn against the first leg
    (`TheatreNavGroup.cpp:1496-1509`). Either is implementable; they give different performances silently.

---

## 12. Bake pipeline

One bake at a time, process-wide (FApp's fixed step is global). A shot's first bake of N characters is N sequential
solves (D11a). Owner: `UTheatreGenAnimBaker` (editor subsystem).

1. **Snapshot.** `get_gen_anim_take` → marks, character, `input_hash`, shot start, fps. The card is locked
   (progress + Cancel) for the bake's duration (the whole editor runs on fake time — doc 51 addendum).
2. **Solve** (§11) on the navmesh. Ground/visibility traces must ignore the USD character components (checkpoint
   2026-09-24 run-review: a ground trace hit hero1_1's own USD Manny and popped the proxy +180.5 cm).
3. **Own the clock.** Save `FApp::UseFixedTimeStep()` + `GetFixedDeltaTime()`; set dt = 1 / (fps · k). **k = 3 → 72 Hz
   (Architect proposal, magic number)**: must be an integer multiple of 24 so samples land exactly on stage frames
   (D7); the spike validated 60 Hz, which is *not* a multiple of 24 — **72 Hz must be re-validated** for the
   off-dt-frame count (must be 0) and root determinism before build. Restore on finish, cancel, timeout, error, shot
   change, and module shutdown (RAII guard + ticker fallback, as `FinishRecord` does, spike `:742-743`).
4. **One proxy** (D11a): spawn `ATheatreCharacterProxy` (SKM_Manny + locomotion ABP) at START with §11.10 facing.
   Pre-roll (Architect proposal): 0.5 s held in place before t=0 so the ABP reaches idle; not recorded. UNVERIFIED
   that 0.5 s suffices.
5. **Record** on `FWorldDelegates::OnWorldPostActorTick` (spike `:850-931`): every step, driver state + mesh
   component world transform; every k-th step, all bone local transforms. Replace the spike's GFrameCounter
   freshness with a step counter the baker owns (spike header `:18-22`).
6. **Settle / end.** After the GOAL action completes: ground speed < 0.5 cm/s for **0.5 s** (spike: 30 frames at
   60 Hz, re-expressed in seconds). Last sample = end of that window. Hard cap (Architect proposal): simulated time >
   2 × predicted duration + 10 s → abort with an error, write nothing.
7. **Write the cache** (C++, own layer, via `new_gen_anim_cache_path`):
   - Root motion into the `root` joint (§13.1): in UE space, root bone component transform
     `B_root(t) = W_c⁻¹ · W_p(t) · B_p,root(t)`, where `W_p(t)` is the proxy mesh component's world transform and
     `W_c` the stage actor's generated skeletal-mesh component for the character (static, from the slot). Child bones
     keep their local transforms.
   - Convert with UE's own exporter, **not hand math**: build a transient `UAnimSequence` on the Manny skeleton and
     call `UnrealToUsd::ConvertAnimSequence` (`USDSkeletalDataConversion.h:402`), which is the importer's inverse. The
     theatre_py helpers cover world locations/rotations only — there is no helper for joint-local skeleton space, and
     inventing one is exactly the silent-wrong transform class.
   - **Joint order**: reorder every array to the composed master `joints` order by joint name (doc 51 Spike 3
     remainder); refuse if the name sets differ. Author `joints` in the cache too (identical to master) so
     `record_gen_anim_bake` can assert identity mechanically — composed `joints` resolve from master regardless
     (local beats payload), which is precisely why a mis-ordered cache would scramble silently.
   - Samples at absolute stage frames `startTimeCode + n` (UNVERIFIED what time origin `ConvertAnimSequence` uses —
     offset afterwards if needed). Metadata: `upAxis`, `metersPerUnit`, `timeCodesPerSecond` copied from the stage;
     `defaultPrim = "Animation"`; `startTimeCode`/`endTimeCode`.
   - `scales`: static. Master's local `scales` (if any) shadow it; if master has none the cache's are used — UsdSkel
     needs all three arrays.
8. **Determinism diagnostic** (D12/D14): opt-in CVar `Theatre.GenAnim.Bake.VerifyRootDeterminism` runs a second
   solve with a fresh proxy and compares the **root trajectory only**, ≤ 0.001 cm (doc 51 acceptance). Off by default
   (doubles bake time); on in QA.
9. **Record + activate**: `record_gen_anim_bake(…, input_hash from step 1, …)`, then
   `UTheatreShots::ActivateTakeForPrim` (D8). Destroy the proxy, restore the clock.

**Verification item that gates the baker build** (Architect proposal, first C++ task): bake 2 s of walking →
activate → read back through the stage actor → per-bone component-space positions vs the proxy's recorded pose,
≤ 0.1 cm at every frame, including root. This proves the `W_c⁻¹ · W_p` frame, the exporter's axis handling, joint
order and time origin in one test.

---

## 13. Orchestrator challenges

### 13.1 Root motion vs LIVRPS — **decided: bake root motion into the SkelAnimation `root` joint**

Evidence:
- The lay payload is `over "Animation" (prepend payload = @cache@</Animation>)`. A payload contributes opinions
  **only to the prim it sits on and its descendants** — it cannot author the slot's xformOps at all, whatever their
  strength. "Time-sampled xformOp via the payload" is not an option that exists.
- UE plays joint time samples, root included: `USDSkelSkeletonTranslator.cpp:1793-1800` requires joint time
  samples; `RootMotionHandling` defaults to `NoAdditionalRootMotion` (`USDStageImportOptions.h:140`,
  `USDLevelSequenceHelper.cpp:1027`), in which case no prim xform is folded in (`USDSkelSkeletonTranslator.cpp:1802-1823`)
  and the root joint's motion is used as authored.
- A local static xformOp in `edits` (a viewport drag, `set_shot_instance_transform`) no longer *fights* the take:
  it **composes multiplicatively** (slot world × skeleton-space root). The drag moves the whole performance rigidly;
  `characterXform` in `inputHash` flips the take to STALE — visible, not silent.
- The camera anim-take lesson (memory: payload/reference can never override `edits`) is honoured by construction:
  nothing here needs to beat a local opinion.

Rejected — take sublayer with time-sampled slot xformOps (the `save_animation` pattern, `save_animation.py:313-318`,
sublayered at lay index 0): LIVRPS-correct (stronger than edits), but (a) a second artifact and a second activation
step — breaks D8's one path; (b) it inverts the silent failure: while the take is active every artist drag in edits
is silently outranked (the exact hazard CLAUDE.md documents for writing into `lay`).

Costs of the decision, stated plainly:
- The slot prim's transform, gizmo pivot, outliner and `get_prim_transform` report the **static placement**, not
  the walking character. Agents must use `get_gen_anim_root_trajectory` (§9).
- Skeletal-mesh bounds/culling while the root joint walks far from the component origin: UNVERIFIED (physics-asset
  bounds normally follow bones). QA item.
- Mocks show it: the cache's `root` joint translations change across frames; the slot's xform is static
  (`53-mock-usd/README.md`).

### 13.2 Lay version bump — **carried, by whoever creates the version; caches survive by location**

Source facts: nothing in theatre_py or the plugin creates a new layout version. `increment_version` is defined
(`utils/version_utils.py:37`) with **zero callers**; `create_shot` reuses the latest version or `v001`
(`create_shot.py:39`); `enter_shot`, `exit_shot`, `add_shot_clip`, `update_master_clips` and `_shot_layer_paths` all
pick `get_latest_version`. Version bumps are out-of-band today.

Design: marks/takes live in `edits_{ver}`; they are **carried** (not lost, not re-derived) iff the version creator
copies edits content — take GUIDs, mark names and bake records copy verbatim. Caches live in `{shot}/takes/`,
outside the version directory, at a depth identical from every `lay/layout/{ver}/`, so carried relative asset paths
resolve unchanged; immutability (§5) makes two versions sharing one cache safe. A future
`stagelib.create_layout_version` should own this (not in scope).

**Pre-existing hazard found (independent of GenAnimTake):** a copy-and-rename bump leaves `lay_v002`'s sublayer
entry pointing at `sq02_sh001_lay_v001_edits.usda` by filename (`add_sublayer` relativises, `add_sublayer.py:20`),
while `enter_shot` sets the edit target to `edits_v002` (`enter_shot.py:56,81`) — a layer not in the stack. Edits
would then go nowhere visible. Flag to the pipeline owner.

### 13.3 Where the take prim sits — **sibling scope `/world/{scope}/takes` with a `rel` to the character**

- **Payload unload**: under the slot, an unloaded character hides its own takes (USD does not populate descendants
  of an unloaded payloaded prim — standard load semantics, not tested here). A sibling scope is unaffected.
- **UE translation**: only `UsdGeomXformable` has a base translator (`USDSchemasModule.cpp:57`); a typeless or
  `Scope` prim gets a `UUsdPrimTwin` and **no component** (`USDStageActor.cpp:2083, 2100-2131`). Cost of the sibling
  scope in UE: twins only.
- **Collapsing**: the slot is a component-kind Xform inside a subtree Theatre collapses (memory: collapse-root memo,
  26 collapsed subtrees re-converting). A mark-drag notice under the slot risks re-translating the character's
  skeletal mesh on every drag (UNVERIFIED for this case, but the risk is asymmetric: the sibling scope cannot hit it).
- **Rename**: a `rel` does not auto-follow a rename, but a dangling rel is **loud** (`character` resolves to no
  prim → take state ORPHANED, card shows it); a child under the old slot path becomes a silent `over` that composes
  to nothing.
- Cost: the outliner will list `/world/sq02/takes` unless filtered (§16 Q7).

### 13.4 Staleness hash inputs — see §8.2/§8.3. Summary: marks+params **plus** character rel path, character world
transform at shot start, skeleton joints digest, fps, shot start, upAxis, metersPerUnit (Python `inputHash`); solver
code version, engine version, gait-profile content hash, every read CVar, substeps, settle params, proxy assets
(C++ `solverFingerprint`). Deliberately excluded: navmesh/set geometry (**silent-fresh hole, lead decision needed**),
other takes (D11), animation content/Chooser (cosmetic — root is C++-owned), names/results.

### 13.5 Mark ordering & identity — `token[] theatre:genAnim:markOrder` + serial prim names never reused

Rejected child-prim order (`reorder nameChildren` is per-layer list-op metadata, easily lost by tools and flattening)
and a per-mark `order` attribute (a reorder rewrites N prims and two marks can transiently share an index). Reorder
= one attribute write; delete = remove prim + list entry in one change block; no prim is ever renamed, so nothing
another layer or an agent holds by name is invalidated.

### 13.6 Two takes on one character — the existing one-payload activation; inactive caches are inert files

Exactly one `Animation` payload per character per shot, swapped by `load_skel_anim_to_layer`
(`UTheatreShots::ActivateTakeForPrim` enforces one active take per prim across **all** take types). Active is
derived (§5). The inactive take's cache is an ordinary file under its own `genanim_<8hex>/` folder, referenced only
by its take's `bake:cache` attr, composed nowhere; ghosts read it directly (`get_gen_anim_root_trajectory`). A
second take adds one take prim + its marks to edits and one cache folder on disk — and nothing to lay unless
activated. See the README "second take" section.

### 13.7 Units of time — seconds, `double`, fps read from the stage

Hold/Travel are seconds (the director's language, D3/D15; the waypoint take precedent is also seconds). 24 fps enters
only via `stage.GetTimeCodesPerSecond()` at solve/sample time (and it is hashed); nothing hard-codes 24. Frames exist
only at sampling and display (§11.9). "arrives X · leaves Y": before any bake, computed from authored times where
every upstream Travel is set (`arrive_i = leave_{i-1} + travel_i`, `leave_i = arrive_i + hold_i`), else shown as "—";
after a bake, the solved `bake:arriveSeconds`/`bake:leaveSeconds` (leave includes the standing-turn time), greyed
when STALE. Display to 0.01 s, frame number on hover (two-way).

### 13.8 Schema form — typeless + `theatre:genAnim:*` (§2). The take-type token `theatre:takeType =
"TheatreGenAnimTake"` is the D1 migration point: fixed now, before anything ships.

---

## 14. One-way doors

| # | Door | Why one-way | Scrutiny applied |
|---|---|---|---|
| OW1 | Namespace `/world/{scope}/takes/<take>/<mark>` and naming (`genAnim_<8hex>`, `m###`) | Every saved edits layer, agent prompt and ghost/query path depends on it | §13.3 evidence; generic `takes` name so later take types don't force a second scope |
| OW2 | Attribute names, types, units and sign conventions (`theatre:genAnim:*`; positions stage-unit world `point3f`; seconds `double`; `turnDegrees` + = right; travel blank = unauthored) | Data on disk; D2 | Units chosen to need **no invented conversion**: positions go through `ue_loc_to_usd` only; turn is semantic |
| OW3 | `theatre:takeType = "TheatreGenAnimTake"` | D1: rename after ship = migration | Token equals the class name minus prefix |
| OW4 | **Root motion in the `root` joint, skeleton space relative to the slot's static placement** | Every cache on disk encodes it; changing = rebake everything or migrate caches | §13.1; verification item §12 gates the build |
| OW5 | Cache location `{shot}/takes/{slot}/genanim_<8hex>/…_vNNN` + immutability | Lay/edits reference it by relative path; carried versions share it | Mirrors `save_animation`; outside the version dir by design |
| OW6 | `inputHash` canonical spec | Changing it marks every existing take STALE (recoverable by re-Record, no data loss — a "soft" one-way door) | Single implementation (Python), exact float encoding, `schema` field allows a versioned change |
| OW7 | Typeless (no codeless schema) | Moving later to a typed schema is a migration, though a cheap one | §2 |

Two-way (defaults chosen, change freely): module placement, substeps k, pre-roll, settle and cap thresholds,
proximity threshold, `.usdc` vs `.usda`, card UI, handler names (tool surface, regenerate `theatre_tools.json`),
solver internals.

---

## 15. Build plan (for the orchestrator)

Gate 0 — **this phase**: mocks validated with usd-core (step 2). Lead reviews OW1–OW7 and §16.

| Phase | Work | Owner | Depends on |
|---|---|---|---|
| A | Python: §9 handlers, canonical hash, validation, tests (hash stability incl. -0.0/None/order; permutation rules; START rules; float32 round trip through `ue_loc_to_usd`/`usd_loc_to_ue`) | python-engineer | Gate 0 |
| B | C++ verification spike: cache writer via `ConvertAnimSequence`, root frame `W_c⁻¹·W_p`, joint reorder, time origin — the §12 read-back test | unreal-engineer | Gate 0 (can run parallel to A with a hand-made take) |
| C | C++: `UTheatreGenAnimTake` projection, enum, shot-load reconcile, serialisation exclusion, activation via D8 | unreal-engineer | A, feasibility answer to §16 Q12 |
| D | C++: timing solver (§11) incl. solved-speed corner radius | unreal-engineer | A |
| E | C++: baker (§12) at 72 Hz, re-validating determinism + off-dt frames | unreal-engineer | B, D |
| F | UI module: card (D15), handles, ghosts, D10 proximity | unreal-engineer | C, E |
| G | QA against doc 51 acceptance + §12 read-back + undo test | qa-engineer | F |

Every C++ phase ends with a lead build + targeted visual checks (lead owns builds).

---

## 16. Open questions for the lead

1. **START facing**: initial facing = the slot's placed yaw, and START's Turn relative to it (Architect proposal) —
   or the group drive's rule (relative to the first leg)? Different performances, no error either way.
2. **"Scrubbing a dirty take does nothing" (D15)**: proposal = the old bake stays payloaded and visible with a STALE
   badge; edits never touch lay. Alternative = unload the payload on the first edit. Which did you mean?
3. **Turn time vs Hold**: is a standing turn *additional* to Hold (proposal) or inside it?
4. **Solver drift** (code/CVar/gait-profile change since bake): soft badge, still playable (proposal) — or hard STALE?
5. **Navmesh/set changes are not in the hash** — a bake can look fresh after the set moved. Accept, or fund an
   on-demand route-clearance check (sweep the baked root trajectory against current colliders)?
6. **Cache retention**: keep every version (proposal) or prune on re-Record?
7. **Outliner**: hide `/world/{scope}/takes`?
8. **Flying start** ("enters running", doc 51 scenarios) isn't in the D15 card. v1 schema or later (additive attr)?
9. **Sim rate**: 72 Hz (3 substeps/frame) proposed; the spike passed at 60 Hz. OK to re-validate at 72?
10. **Layout version creation** (§13.2): who owns it, and is the edits-sublayer-by-filename hazard known?
11. **Scene-mode playback**: activation writes lay but does not re-flatten the shot clip (true of `TheatreAnimTake`
    today); scene mode updates at `exit_shot`. Acceptable for GenAnimTake?
12. **Projection vs uasset**: exclude GenAnimTakes from shot-uasset serialisation (proposal). Needs an
    unreal-engineer feasibility read of every `ActorTakes` consumer before Phase C.

---

## 17. UNVERIFIED claims (also marked inline)

- Stage Manny skel-root suffix = `/manny` (so the leaf is `/world/sq02/chr/hero1_1/manny/Animation`): **inferred** from
  `Content/BlockoutKit/characters/manny/{manny,luk/manny_luk,arg/manny_rig}.usda` + checkpoint 09-24 run-review
  line 90 ("UsdSkel `/manny/manny/root`"). Not read from a live stage.
- Manny joint names/order: no plaintext Manny UsdSkel joint list was found on disk (`manny_arg.usd` is crate; `grep`
  for `spine_01`/`root/pelvis` in `.usda` found none). Mock names are ASSUMED (README cites the partial sources).
- `UnrealToUsd::ConvertAnimSequence` time origin, joint order (UE ref-skeleton order), and axis handling for Y-up.
- Skeletal-mesh bounds following a root joint far from the component (§13.1).
- USD notice under a collapsed slot re-translating the character (§13.3).
- Descendants of an unloaded payload are not populated (standard USD; not re-tested here).
- `AUsdStageActor` transactor capturing Python-side layer edits for undo (§10.2).
- `UTheatreShots::ShotStartFrame` == shot root `startTimeCode` (§11.4).
- 72 Hz fixed step: determinism and zero off-dt frames (§12.3); 0.5 s pre-roll sufficiency (§12.4).
- Whether current `TheatreAnimTake` mocap caches carry root motion in the root joint (consistency argument in
  §13.1 is not relied on).

---

## 18. Pushback on the brief (hard tier — raised, not overridden)

- **D15 "auto = walk" vs Goals "the system derives speed and gait" vs acceptance "no walk above the walk band".**
  Read literally, D15 makes `auto` + a 1.2 s travel walk at 460 cm/s — the banned slide-walk. §11.3 reads
  `auto = walk` as applying to blank travel only. If that reading is wrong, the solver ships the exact defect the
  acceptance criteria exist to catch. Confirm.
- **D2 "the take UObject holds nothing USD doesn't"** collides with `UTheatreTakeBase`'s persisted fields and
  `SaveShot`. Not a reason to change D2 — a reason to budget Phase C properly (§6, §16 Q12).
- **D8 "one activation path"** inherits that path's gap: activation doesn't refresh scene clips (§16 Q11).
- **D14 text (≤ 0.0001 cm observed) vs acceptance (≤ 0.001 cm)**: this design uses the acceptance number.
- **D13 pass-through timing at closest approach** + rounded corners means a PASS mark's authored position is not
  on the trajectory (≈ 0.41 r). The ghost/label must show the closest-approach point, not the vertex, or directors
  will read a correct bake as a miss.
