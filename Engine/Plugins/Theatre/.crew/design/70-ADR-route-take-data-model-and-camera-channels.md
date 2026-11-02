# 70 — ADR: Route take data model — namespace, file, Body, Path, camera channels, bake record

Status: **RATIFIED with amendment R70-1 and note C70-1** (lead, 2026-10-07: *"agreed"*). Proposed by the
Architect 2026-10-06 (revision 2 folds in doc 73 — A3 greenfield, A4 save flag, A7 operator layer, A8 per-leg
orientation). One-way door. **Where the amendment conflicts with the body, the amendment wins.**

## Amendment and note (ratified with the ADR, 2026-10-07)
**R70-1: the per-prim slot key is stable and assigned at creation, never derived from the prim's name.**
- At `create_route_take`, the prim gets a **slot key** = sanitised leaf name + `_` + the first 8 hex of a hash of
  its full prim path *at creation* (e.g. `bench_3fa91c02`). The route file, its directory and the edits arc are named
  by the slot key, which never changes afterwards.
- `theatre:route:primPath` is the **single source of truth** for which prim the take drives. The rename path keeps
  it current (R69-2). The **leaf == slot directory == arc name** load check is REMOVED. What's validated on load is
  that `primPath` resolves to a valid prim of the recorded `body` (ORPHANED / BODY_CHANGED otherwise, loud).
- The "another prim with the same leaf name owns that slot → refuse" rule is REMOVED. Same-named prims in
  different categories (`prp/bench`, `env/bench`) each get their own slot key.
- One prim = at most one slot key: `create_route_take` on a prim that already has a slot reuses it, found by
  `primPath`. If two slots claim the same `primPath` (e.g. after an out-of-Theatre rename), that's a loud
  DUPLICATE_SLOT, never a silent pick.

**C70-1: deleting GenAnim deletes the TAKE TYPE, not its machinery.** The proven character activation path this ADR
reuses (the SkelAnimation cache with root motion in the `root` joint, the OW4 read-back gate, the D8 activation via
`TheatreGenAnimTake.h:379-387`) must be **re-homed** into the Route take's character artifact writer and activation
before the GenAnim take type is removed. That's the same rule as keeping Waypoint's shared
`remove_camera_take_sublayer` eviction. The deletion plan (doc 66) lists the re-homed pieces explicitly. Architecture: doc 66 §4–§6, §10–§11.
Rulings in force: RULED 64-R7 / 65-R9 (Waypoint + GenAnim merge into one Route take; Waypoint deleted, not
migrated), RULED 65-R10 (cameras get marks; no special camera leg types), RULED 65-R11 (camera roll; up-vector rule;
lead implements `build_camera_move` himself), RULED 64-R1 (camera solved after the sim), D2/D17/D19 (USD is truth;
per-prim file referenced into edits; write-through save of that file). "Roll as a plain unwrapped angle with its own
ease" is doc 65's phrasing of the decision to make (key decision 4), not a ruling; adopted here as a proposal.

## Context
One take type must move characters, props and cameras. GenAnim (built) is Character-only, namespace
`theatre:genAnim:*`, file `{seq}_{shot}_{slot}_genanim.usda`, takeType `"TheatreGenAnimTake"`, file name FINAL (D19).
Waypoint (to be deleted) is uasset-only. Camera moves already have an agent path (`build_camera_move`) that writes
camera takes.

## Options considered
| | Option | Verdict |
|---|---|---|
| O1 | **New `theatre:route:*` namespace, new file `{seq}_{shot}_{slot}_route.usda`, takeType `"TheatreRouteTake"`**; greenfield — GenAnim takes are deleted, no migration, no compatibility (RULED 73-A3) | **Chosen** |
| O2 | Extend the GenAnim schema in place (`schemaVersion 2`), keep names | Rejected: a prop's and a camera's routes would live in `_genanim.usda` under `genAnim:` attributes forever, and those names are written into every edits arc. With 73-A3 there is no data to preserve, so nothing argues for keeping them. |
| O3 | Separate take types per body sharing a mark format | Rejected by RULED 64-R7 ("one kind of a take") |
| O4 | Body chosen on the card | Rejected: a skinned Manny cannot be driven kinematically without a different artifact; a body switch changes the artifact type and the activation path — that is a different take, not a setting |

## Decision (proposed)

### Take prim (`rt_<8hex>` under `/{slot}` in the route file)
| Attribute | Type | Rule |
|---|---|---|
| `theatre:takeType` | token | `"TheatreRouteTake"` (one-way) |
| `theatre:route:schemaVersion` | int | 1 |
| `theatre:route:takeId` / `displayName` | string | GUID identity; prim name = first 8 hex, never renamed |
| `theatre:route:body` | token | `character` \| `prop` \| `camera` — **an assertion recorded at creation**, not a choice (below) |
| `theatre:route:markOrder`, `theatre:route:nextSerial` | token[], int | ADR 69 |
| *(orientation)* | — | **Per leg, not per take** (73-A8): `orient` (`faceTravel` \| `fixed`) and `faceOffset` (quatd) live on the destination mark (ADR 69). `faceOffset` is the one new conversion in the design: UE rotator → rotation in the prim's own USD-native local frame, composed after path-facing, by a new helper **golden-tested against today's `UTheatreWaypointTake::ComposePathRotation` output** (`TheatreWaypointTake.h:169-171`) before Waypoint is deleted. |
| bake record | — | `bake:artifact` (asset), `bake:authoredArtifacts` (asset[]; eviction trail, replaces `AuthoredTakePaths`, `TheatreWaypointTake.h:197-209`), `bake:inputHash`, `bake:islandBakeId`, `bake:solverFingerprint`, `bake:startFrame`/`endFrame`/`substeps`, `bake:warnings`, `bake:bakedAt`, `bake:layoutVersion`; per mark/beat `bake:arriveSeconds`/`leaveSeconds` |

Per-prim root `/{slot}`: `string theatre:route:primPath` — validated on every load exactly like `characterPath`
(`_gen_anim.py:494-517`: names a valid prim; leaf == slot directory == arc name). Slot directory = the prim's leaf
name; `create_route_take` **refuses** if another prim in `/world/{scope}` with the same leaf name already owns that
slot (two categories can hold `table`) — loud, never a silent merge into one file.

### Body — derived from the prim, asserted, never chosen
| Composed prim | Body |
|---|---|
| `UsdGeom.Camera` | camera (never `cam_<scope>` — refused, CLAUDE.md) |
| a UsdSkel binding whose joints equal the kit Manny's (the existing Manny-only check, `_gen_anim.py:712-745`) | character |
| other `UsdGeom.Xformable` | prop |
| skinned non-Manny | refused (65 non-goal: no other skeletons) |

Re-derived on every read; mismatch with the stored `body` ⇒ state **BODY_CHANGED**, loud, bake refused. Real case
this catches: a blockout sweep (`apply_blockout_sweep`) swaps a dprim placeholder prop for a published skinned
character — the marks' meaning (PASS exactness, ease vs gait) would otherwise change silently.

### Path per leg
`legPath` on the destination mark (ADR 69). Allowed: character `navmesh` | `direct`; prop/camera `direct` (v1).
No camera-specific leg types (RULED 65-R10; orbit/spiral dropped).

### Camera channels (on camera-body marks; keyed at marks, interpolated on their own eases)
| Attribute | Type / unit | Rule |
|---|---|---|
| `theatre:route:cam:aimMode` | token | `point` \| `target` |
| `theatre:route:cam:aimPoint` | double3 | USD world, stage units |
| `theatre:route:cam:aimTarget` | string | prim path or `place:<id>`; evaluated against **baked** trajectories (64-R1). Creates a dependent edge (doc 66 §6.3): target re-bake ⇒ camera STALE; never couples. Target aim point on a character = a named joint (default `head`, a token attr `aimJoint`) read from the baked cache. |
| `theatre:route:cam:rollDegrees` | double, degrees | **Plain, unwrapped**: 350 → 370 is +20°, not −340°. Sign: `+` = clockwise as seen by the operator (UE `FRotator` roll sense); defined exactly by basis formula in doc 72 §2. Semantic angle about the camera's own forward, so it needs no basis conversion (same argument as `turnDegrees`, doc 53 §10.3). |
| `theatre:route:cam:rollEase` | token | ease of the roll channel on the segment INTO this mark, independent of the position ease |
| `theatre:route:cam:focalMm` / `focalEase` | double mm / token | mm is invariant (CLAUDE.md lens row) |
| `theatre:route:cam:focusMode` | token | `distance` \| `target` |
| `theatre:route:cam:focusDistance` / `focusTarget` / `focusEase` | double (stage units) / string / token | converted with `ue_cm_to_usd_length` at the boundary |

Unauthored channel at a mark = held from the previous keyed mark (first mark must key aim, focal, focus; roll
defaults 0). Evaluation emits per-frame `{frame, position, aim, roll_degrees, focal_mm, focus_distance_cm}` in UE
units → `animlib.author_camera_move_take` (prefix `route`) → `AdoptCameraTake` (C++). The orientation math lives in
**one place, theatre_py** (`_camera_move_samples`, doc 72); the C++ preview frustum is checked against a shared
golden vector file, not re-derived freely (doc 53 §8.1 single-implementation argument).

### Artifacts and activation (no new path)
| Body | Artifact | Activation |
|---|---|---|
| character | SkelAnimation cache, root motion in the `root` joint (OW4, doc 53 §13.1; read-back gate passed, §12.9) | D8 path (`TheatreGenAnimTake.h:379-387`) |
| prop | `save_animation` xform take file, prefix `route`, sublayer 0 of `lay` | ActivateTake/DeactivateTake + eviction via `remove_camera_take_sublayer` |
| camera | camera take file via `author_camera_move_take` | `UTheatreCameraTakeLibrary::AdoptCameraTake` (`TheatreCameraTakeLibrary.h:39-48`) |

"Active" is derived per body (doc 53 §5 principle): the composed artifact on the prim resolves to `bake:artifact`.

### Operator layer (defined by 73-A7; storage is this ADR's proposal)
Meaning (73-A7, from the C1 card the lead liked): live controller/VCam **offsets** — aim, roll, zoom/focus —
recorded **on top of** a camera route. The route is the rails; the operator layer is re-recordable without touching
marks. Following 73-A7's proposal: a separate layer of offset channels keyed to the route take, composited at bake.

```
rt_<8hex>/operator                    def Scope
  string theatre:route:op:activeLayer = "ol_3f9a…"   (unauthored = none; at most one active — a switch, like takes)
  ol_<8hex>                           def          one recorded pass, immutable after recording
    string   theatre:route:op:layerId ; string displayName ; string recordedAt ; string device ("controller"|"vcam")
    string   theatre:route:op:routeInputHash   = the camera take's inputHash when this pass was recorded
    double   theatre:route:op:aimYawDegrees     (time-sampled, frames = shot frames)  offset in the camera's own frame
    double   theatre:route:op:aimPitchDegrees   (time-sampled)
    double   theatre:route:op:rollDegrees       (time-sampled, unwrapped, same sign as the route roll)
    double   theatre:route:op:focalMm           (time-sampled, additive)
    double   theatre:route:op:focusDistance     (time-sampled, additive, stage units)
```
- **Offsets, not absolutes**, each in the route camera's local frame at that frame: yaw/pitch rotate the route's
  aim direction, roll adds to the route roll, focal/focus add. Composited in `FRouteCameraSolver` before the
  per-frame samples go to `author_camera_move_take`, so the artifact is one ordinary camera take.
- Time-sampled attributes are allowed **only** under `operator/` (every other route attribute is static and a
  sampled one is refused — the GenAnim rule, kept).
- The route edited after recording: the layer's `routeInputHash` no longer matches → the layer is shown
  **"recorded against an older route"** (soft, still applies — offsets are relative so they usually remain usable);
  it never blocks a bake.
- The camera take's `inputHash` includes `activeLayer` (the layer id; layers are immutable, so the id identifies the
  data): switching, recording or clearing the active layer makes the camera STALE.
- Recording uses the existing live camera pass with pre-roll (RULED 64-R1; doc 64 AC6), playing the route take as
  the base and capturing controller deltas; the operator never edits marks from this mode.
- Viewport drags of Route marks write the route file, never edits (doc 53 §4.1 rule, kept).

## Consequences
- One projection class, one card, one bake session, three artifact writers that already exist.
- GenAnim is deleted (RULED 73-A3); nothing in this schema exists for its sake.
- Every route-file writer takes `save: bool = True` (RULED 73-A4).
- The prop face offset is the single new conversion and is gated on a golden test.
- A re-recordable operator pass never touches marks; the route stays the rails.
- `body` mismatch is loud; there is no way to "re-interpret" an existing take for a different prim kind.

## What would make this wrong
- If a skinned non-Manny prop (a door with a skeleton) must ride a Route take, the derivation table refuses it; a
  `prop` override for skinned prims would be needed — additive.
- If roll must interpolate *shortest-path* (a director keys 350° then 10° meaning +20°), unwrapped storage records
  −340° — the card must show the delta it will perform, and the agent surface documents it; the alternative
  (wrapped + shortest path) cannot express a deliberate 360° barrel roll, which is why unwrapped is chosen.
- If operators expect their pass to be **absolute** (a handheld pass that replaces the route over a frame range)
  rather than offsets, the layer needs a per-range "override" mode — additive to the schema.
- If cameras need to influence the sim (crowd reacting to the lens) — RULED out by 64-R1/non-goals.
