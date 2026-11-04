# 100 — Follow Ground for choreoGRAPH prop takes (PLAN, not built)

Status: PLAN, 2026-11-03. Nothing was built or compiled. No source file was edited. The measurements in §2 were taken this session
with `C:\Python\Python313\python` (pxr 0.26) against `U:\gen63\publish\environments\desert`. The scripts were scratch files and were
not committed. `theatre_py` paths are relative to `C:\dev\python\theatre_py\python\`. Plugin paths are relative to the plugin root.
**Rulings** are only the lead's, quoted from where they are recorded. Everything else is a proposal and is labelled as one. §11 lists
the decisions.

## 0. Rulings this plan builds on (not re-opened)

| Ruling | Where it is recorded |
|---|---|
| "**Follow Ground** for props: opt-in, OFF by default (pitch/roll to terrain)." | lead 2026-11-03, memory `project_gen63_sc01_desert_plan.md:17` (no design doc yet; this doc is the first) |
| "Vehicles = prims animated through choreoGRAPH (doc 93 prop slices), no physics / articulation." | same, `:16` |
| "Terrain arrives as payloaded USDs (not our job to make)." | same, `:15` |
| "Camera following a prop: IN scope." This plan does not design it. §8 shows it is not blocked. | same, `:20` |
| Doc 93 as resolved: the bake writes the EXISTING take type (`save_animation`, prefix `route`). Catmull-Rom through PASS marks (D4). No travel time = not bakeable (D5). faceTravel = yaw only (D10). Shot range only (D13). | `93-…plan.md:329-335` |
| Dirty includes "out of date only by a bake code change" ("Treat it as dirty"). | `CLAUDE.md` choreoGRAPH section |

Not a recorded ruling, taken from this task's brief: "the car briefly airborne is NOT wanted - it sticks". I treat it as the
requirement. It needs no ruling: a kinematic projection cannot leave the ground (§4.3).

## 1. What exists (verified)

- **The refusal.** `structural_problem` refuses `heightMode 'ground'` on any prop or camera mark: "nothing projects it onto the
  ground" (`animlib/_route_kinematic.py:550-552`). An existing test pins that refusal (`tests/test_route_kinematic.py:299-300`).
  Whoever lifts the refusal must change that test.
- **The field already exists.** `HEIGHT_MODES` is validated at `_route_take.py:856-860`. A prop or camera defaults to `free`
  (`set_route_mark.py:31`). The C++ tray already reads it (`TheatreRouteEdit.cpp:421`). So OFF-by-default needs no new code.
- **The evaluator is 3D today.** Mark positions are converted to UE cm (`_route_kinematic.py:611`). `Curve` computes centripetal
  knots from 3D distances (`:157-158`) and arc length from 3D samples (`:137-144`). `pos_at` returns that point (`:616-620`). A
  prop's rotation is the rest pose, or yaw-only faceTravel with forward = rest·(0,1,0) (`:664-717`, `:677`). Nothing reads the
  environment.
- **The purity contract.** "Pure apart from reading the stage it is handed: no clock, no world, no ABP" (`_route_kinematic.py:3-4`).
  A prop Record does not need the editor: "Camera takes need the editor …; a prop take does not."
  (`record_route_kinematic_take.py:34`).
- **An existing pattern for a separate composed stage.** Aim targets open the shot as a masked side stage with an empty session layer
  (`_route_kinematic.py:482-493`).
- **Where an environment lands.** `add_asset` defines the env prim and its payload in **master**
  (`primlib/add_asset.py:240, 342, 352`) under `/world/{scope}/env/<id>` (`:337-340`; `assetlib/get_type_for_asset.py:16`). Its
  **translate goes to the current edit target**, the shot's `edits` layer, "by design" (`add_asset.py:355-361`). So the terrain's
  world placement is per-shot data.
- **Fingerprint.** `fingerprint()` returns `code=<KINEMATIC_CODE_VERSION>` and takes no arguments (`_route_kinematic.py:40, 54-56`).
  It is called from Record (`record_route_kinematic_take.py:199`), `get_route_take` (`querylib/get_route_take.py:141`) and the preview
  (`querylib/preview_route_kinematic.py:42`). C++ `CompareSolverFingerprints` treats `code, route, engine, sync, pair, getup` as code
  keys (`TheatreShotSimCommon.cpp:408`). `sync`, `pair` and `getup` appear only on takes that use the feature (`:405-407`).
- **Input hash, prop branch.** It holds the parent frame plus the rest local matrix (`_route_shot.py:327-345`). The environment is not
  hashed, for any body (docstring `:5-19`).

## 2. Q1: terrain height and normal per frame, deterministically

### 2.1 The terrain, measured

| Quantity | Measured |
|---|---|
| Meshes | 16 `UsdGeom.Mesh` (`/desert/dtchnk_RRCC/dtchnk_RRCCShape`), nothing else: no collision prims, no physics schema |
| Size | 65,535–66,047 points and 130,049–131,070 triangles each. **Total 1,052,658 points, 2,088,950 triangles** |
| Topology | Every face is a triangle (`faceVertexCounts` all 3). `subdivisionScheme = none`. Purpose `default`. Points are not time-varying |
| Lattice | X / Z spacing is exactly 1.000 m. Each chunk covers 256–257 columns, so neighbouring chunks **overlap by 2–3 rows**. The shared points have **identical heights (max Δ = 0.0000 m** on four checked seams). One corner point is dropped per chunk. The union still has no holes: 0 misses in 86,400 random probes |
| Extent | World X and Z −508…+508 m. Y 3.66…53.91 m |
| Slope per triangle | p50 9.6–14.8°, p99 21.4–32.0°, max 25.7–62.9° (worst: chunk 0301 62.9°, chunk 0100 46.2°). "Up to ~33°" is the p99 figure, not the maximum |
| Read cost | `GetPointsAttr().Get()`: 2–25 ms per chunk. Opening and loading the assembly: 0.08 s. A content digest of every chunk (points + indices, md5): **0.18 s** |

### 2.2 The four options

**(a) Python, vertical ray against the USD mesh triangles.** Measured with a uniform 2 m XZ bucket grid over world-space triangles.
The query takes the highest hit:

| Implementation | Index build (all 16 chunks) | Query |
|---|---|---|
| Pure Python (dict of cells, tuple triangles) | 9.0 s, including the per-point `Gf` transform | **8.1 µs / probe** |
| numpy (sorted cell keys + `searchsorted`, batch) | 0.83 s | 86,400 probes in 0.71 s (8.2 µs / probe; 18.2 candidate triangles per probe) |
| Pure Python, the cull pass alone, a 1 km diagonal corridor ±12 m | 3.74 s to scan all chunks | 67,080 of 2,088,950 triangles kept |

The brief's load is 15 vehicles × 60 s × 24 fps × 4 probes = **86,400 probes ≈ 0.7 s** in either implementation. With §4's drape
(about 8,000 probes per 1 km vehicle) the total is about 206,000 probes ≈ 1.7 s. The query is not the cost. The index build is.
Pure Python can bring that down with a lazy build per mesh: about 0.56 s per chunk on first touch (9.0 / 16). The index is cached
in-process, keyed on the mesh's content digest (§6), so it is correct by construction and survives across Records.

Determinism: IEEE double arithmetic on the authored points, the highest-hit rule, and fixed tie-breaks (§5). The same files give
byte-identical heights. The query runs headless (pytest) and in the editor. This is the surface the camera **renders**: UE imports
the same triangles. The desert is pre-triangulated, so there is no question of which way a quad's diagonal runs.

**(b) UE world line trace from C++, against complex-as-simple collision** (`TheatreStageCollision.cpp:160-166`). Rejected. The
reasons, each checkable:
1. It breaks the purity contract (`_route_kinematic.py:3-4`) and the prop Record would need the editor
   (`record_route_kinematic_take.py:34`). The evaluator could no longer be tested headless. Every determinism test in
   `tests/test_route_kinematic.py` assumes it can.
2. **The answer depends on editor state, not on the USD.** Complex collision exists only after the stage-collision pass has flipped
   the body setups (`TheatreStageCollision.cpp:155-180`). The answer also depends on the env payload being loaded in the viewport.
   And on a **Nanite** mesh, complex collision is built from the coarse FALLBACK mesh, not the render mesh. That was measured on
   bb3: "`cliffw` came back 10217 -> 10217 and `tergnd` 736 -> 736" (`TheatreNavGeometry.cpp:349-356`). Whether a 130k-triangle
   chunk imports as Nanite is an import setting (`AUsdStageActor::NaniteTriangleThreshold`, `USDStageActor.h:147`). So the same USD
   can give two different heights, and the wheels can float above or sink into the sand the camera sees.
3. Python would make 86,400–206,000 calls into C++, or need a new batch API. Either way the per-frame evaluation moves into C++,
   the opposite of doc 93 D1.
- Its one real advantage: it agrees with what a **character** stands on, because characters use UE collision. That disagreement
  is the risk in §10.1, with a diagnostic to measure it (slice G6).

**(c) Reuse the nav geometry gather (`TheatreNavGeometry.cpp`).** Rejected. It is a C++ world gather of UE components, so it has
(b)'s objections. It is also tuned for Recast, not for surface fidelity. It deliberately takes "the COARSEST LOD" for substitution
(`:335-345`). It skips meshes over 5 m that have no collision (`TooLargeToBox`, `:1283`). Its output is quantised into 10 cm Recast
cells downstream.

**(d) The existing `querylib.do_raycast`.** Rejected. It is "AABB-level, not mesh-level" (`querylib/do_raycast.py:1, 26-27`), a
slab test against `BBoxCache` bounds (`:40-60`). A vertical ray onto a chunk hits the top of its AABB. That is up to 48.75 m above
the dune floor (the chunk 0002 Y range).

**Recommendation: (a), pure Python** (proposal, D-G1). theatre_py imports no numpy today (`grep "import numpy"` finds nothing). A
bundled numpy does exist (`Content/Python/Lib/site-packages/numpy`, version 2.4.6, with four stale `dist-info` directories next to
it). numpy is 10× faster to build the index, which is the only cost that matters. It is the measured fallback if the first-Record
pause (≤ 9 s once per editor session for the whole desert, 2–4 s for a typical route) proves annoying. Pick one. Two
implementations would give two answers.

**"Normal" is NOT the triangle normal (proposal, important).** A triangle normal is constant across each 1 m triangle. A probe
crosses an edge most frames: 20 m/s at 24 fps is 0.83 m per frame. So tilt taken from normals would pop every frame. Orientation is
instead derived from the **heights** of the footprint probes (§3). Height is continuous (C0) across edges, so pitch and roll come out
continuous in position.

## 3. Q2: semantics. ONE opt-in, height + pitch + roll

**Proposal: `heightMode 'ground'` on a prop = the prop's footprint rests on the terrain, with height, pitch and roll all fitted.**
There is no separate tilt switch. The lead's ruling already says "(pitch/roll to terrain)" (`:17`). Height without tilt would sink
the front of a car on every slope: a 4 m wheelbase on a 30° face is 1.15 m into the sand. There is no use case for height-only on a
vehicle. **No schema change**: the existing field and token are used.

**Footprint (proposal).** Taken from the prop subtree's rest local bound (`UsdGeom.BBoxCache`, Default time, purposes default and
render, payload loaded). It is expressed in the rest frame's forward (rig +Y, as `_route_kinematic.py:677`), right and up axes. That
gives length `L`, width `W`, and the **contact point** = the centre of the bound's bottom face. The asset's pivot can be anywhere.
The contact point is what lands on the ground.

**Pose per frame (proposal, closed form).** Given the path's horizontal origin position `xy` and heading `ψ`:
1. Four probes go at the footprint corners (±L/2 forward, ±W/2 right), placed with the yaw-only frame. One pass, no iteration.
   Tilting the frame shortens the footprint's XY projection by cos(pitch): 0.32 m on a 4 m car at 33°. On a uniform slope that does
   not change the fitted plane.
2. Heights `zFL, zFR, zRL, zRR` come from §2. Body forward = normalise(f·L + up·(mean front − mean rear)). Provisional right =
   normalise(r·W + up·(mean right − mean left)). Up = forward × right, then right is re-orthogonalised. Forward stays exact and roll
   is the best fit. Contact height = the mean of the four, which for a rectangle is exactly the least-squares plane's value at the
   centre.
3. Rotation = (tilted basis) · (flat basis)⁻¹ · (yaw · rest). The rest pitch and roll stay relative to the ground (D10 is unchanged
   for free takes). `orient fixed` keeps the rest yaw and still tilts. faceTravel's yaw is unchanged.
4. Origin Z is the value that puts R·contact_local on the fitted plane. The origin's XY stays exactly on the path.

**"Sticks" has a stated cost.** Four-corner contact means all four wheels touch. On a convex crest the terrain under the car's
middle rises above the fitted plane, so the crest pokes through the floor. In a trough the floor clears it. The alternative is the
highest probe instead of the mean: then nothing pokes through, but wheels float in every trough and the car looks airborne, which is
exactly what is unwanted. The preview reports the worst penetration in numbers (§4.4). It never adjusts silently.

**Holds and turns.** At a ground mark the prop sits on the terrain at the mark's XY. The mark's stored Z is ignored. A faceTravel
turn inside a hold re-fits the tilt every frame as the footprint rotates.

**Mixed legs (proposal).** A leg follows the ground only when **both** of its marks are `ground`. A leg between `ground` and `free`
is **not bakeable**, with one sentence: "mark m003: the leg from a ground mark to a free mark is not baked - set both the same". That
is a new `structural_problem` line, a refusal on the bake and not on the edit, consistent with "validity, not edit blocks". The tray
shows ONE take-level "Follow Ground" toggle that writes `heightMode` on every mark (§9 G5). Storage stays per mark, so mixing only
happens by hand or through the atomic.

**Cameras stay refused.** A camera on `ground` keeps the current refusal, re-worded: "a camera does not follow the ground; aim it at
the vehicle". Camera-follows-vehicle is its own item (§8).

**Narrow bodies (D-G6).** For a dirt bike, `W` ≈ 0.8 m is smaller than the terrain's 1 m triangles. Roll then equals the local
cross-slope: up to ~30° at p99, and noisier than on a car. A real bike stays near vertical. Recommendation: v1 uses the same rule for
every body, and the lead judges it on a bike. If it reads wrong, the additive fix is a token value `groundPitch` (height + pitch, no
roll). It would be added to `HEIGHT_MODES`, not invented now.

## 4. Q3: path, travel and crests

### 4.1 Plan in XY, Z from the terrain (proposal)
For a ground leg, the Catmull-Rom is built through the marks' **XY** (Z = 0), so the centripetal knots ignore authored Z. Z is never
interpolated between marks. With interpolated Z, a dune between two valley marks would be tunnelled, which is today's bug. STOP
splits and PASS marks behave as in doc 93 D4. Free legs are unchanged, byte for byte (test in G3).

### 4.2 Arc length: XY or 3D (D-G3)
The authored `travelSeconds` and the ease are applied to the leg's arc-length fraction (`_route_kinematic.py:15-16`). Arrivals at
marks are exact either way. What differs is the speed **inside** a leg:
- **XY arc length:** the terrain does not affect the timing at all, which is simplest. But the speed along the surface is the
  horizontal speed ÷ cos(slope). That is +2.6% at 13° (p50), +10% at 25° and **+19% at 33°**. The car surges up every steep face and
  slows over every crest. On a 60 s dune run, that is visible.
- **3D surface arc length (recommendation):** constant speed along the surface, modulo the ease. The leg's XY curve is draped at a
  fixed spacing, using the same pose function as the frames (§3 step 4). The 3D length of the contact point is accumulated into the
  leg's arc-length table, and frames invert that table. Proposed spacing: `GROUND_DRAPE_STEP_CM = 50`, which is half the measured
  1 m terrain lattice. It is a named constant behind the fingerprint (§6), never hidden. Cost: 2,000 positions × 4 probes per 1 km,
  about 65 ms.
- Neither option models a real car slowing on a climb. The director gets that with marks and travel times. That is the doc 93 D5
  stance: no invented speeds.

### 4.3 Crests: never airborne, by construction
Every frame's Z is the fitted terrain. There is no velocity state and no ballistic phase, so the car **cannot** leave the ground.
That holds at any speed. The footprint acts as the low-pass filter: pitch transitions over the car's own length, in `L / v` seconds.
For a 4 m car at 20 m/s that is 0.2 s, or 5 frames. Over a knife-edge 33° / −33° crest that is a 66° pitch swing in 5 frames. It is
honest kinematics, and the director can see it in the numbers below.

### 4.4 Numbers, not judgements (proposal)
The preview and Record results carry, per leg: max |pitch|, max |roll|, max pitch change per frame (deg), worst crest penetration
(cm, the terrain above the fitted plane under the footprint centre), and the frame of each. These are **warnings only above
thresholds the asset itself supplies**:
- a **step**, where the centre Z jumps by more than the prop's own height `H` between frames, means it drove up a wall or onto a
  roof. The warning names the hit prim (§5);
- a **second surface** above the vehicle's height (§5).
There is no invented "too steep" constant. The 62.9° triangle in chunk 0301 is driven over, and reported.

## 5. Q4: what counts as ground

**Proposal: ground = every `UsdGeom.Mesh` under `/world/{scope}/env/`, and nothing else.** This is the same path rule that
classifies Env for nav (`TheatreNavAreas::CategoryFromPrimPath`, `TheatreNavAreas.cpp:46-70`, tested at
`Tests/TheatreNavAreasTest.cpp:31`), re-implemented in Python as a prefix test. It ignores:
- **The prop itself and every other vehicle** (`prp/`). A self-hit is impossible by construction, with no ignore list to maintain.
- **Characters** (`chr/`), **foliage** (`fol/`: a car drives through a bush instead of hopping onto it), cameras and lights.
- Purposes `proxy` and `guide`. Only `default` and `render` count, so a proxy and its render mesh are not two stacked surfaces.
- Prims invisible at shot start, and meshes with time-varying `points`. Those are refused, with the prim named: "the ground at
  /world/…/env/x deforms; Follow Ground does not read moving ground".
- Faces listed in `holeIndices`. Faces with more than 3 vertices are fan-triangulated (0,i,i+1), matching UE's import.

**Read from a side stage (proposal).** The ground is read from a masked side stage: the shot's root layer, an empty session layer,
mask `/world/{scope}/env`, LoadAll. That is the `_recorded_stage` pattern (`_route_kinematic.py:482-493`). Two reasons:
- The answer must not depend on whether the artist unloaded the desert payload in the outliner.
- A session-layer Play preview must not leak in.
The env prim's per-shot translate in `edits` (`add_asset.py:355-361`) still composes, because `edits` is in the root's layer stack.

**Multiple hits (proposal).** The highest surface wins. Overlapping seam duplicates (measured Δ = 0) collapse into one hit. If a
probe finds a second distinct surface more than the vehicle's height `H` below the top one (a bridge, an overhang, a building), the
take gets a warning naming both prims: "frame 1042: two ground layers under the car (…/bridge, …/desert); it drives on the top one".
Driving **under** a bridge is out of v1.

**Off the terrain = not bakeable.** If any probe has no hit, the bake refuses with the frame and the UE XY: "frame 1120: no ground
under the car's front-left corner at (50812, -1200) - the route leaves the environment". There is never a fallback to the mark's Z.

**Consequence to accept (D-G4).** A character walks on everything nav gathers, props included. A vehicle drives only on `env/`. So
a ramp placed as a **prop** is a ramp for a soldier and a ghost for a car. The v1 workaround is to place drivable set pieces as
environments. A per-prim `theatre:ground` opt-in would be a schema addition, and is not proposed now.

## 6. Q5: out of date

**Recommendation: do NOT bump `KINEMATIC_CODE_VERSION`.** A bump turns every recorded prop and camera take "BAKE CODE CHANGED"
(dirty, by the lead's rule), while free takes evaluate byte-identically. Today no ground take can exist, because it is refused at
`:550`. Follow the `sync` / `pair` / `getup` precedent instead (`TheatreShotSimCommon.cpp:405-408`):
- `fingerprint(marks)` appends `;ground=route-ground/1 <date>` **only** when the take has a ground leg. The new constant is
  `GROUND_CODE_VERSION`, hand-bumped when the projection, footprint, drape or seam rule changes meaning. The three callers
  (`record_route_kinematic_take.py:199`, `get_route_take.py:141`, `preview_route_kinematic.py:42`) pass the marks.
- C++ adds `TEXT("ground")` to `CodeKeys` (`TheatreShotSimCommon.cpp:408`), so a bump reads "BAKE CODE CHANGED". Without that line
  it would still be dirty (SOLVER CHANGED), only mislabelled. Add an automation test mirroring
  `FTheatreShotSimCompareFingerprintsSyncTest` (`Tests/TheatreRouteSyncBakeTest.cpp:174-182`).

**Terrain change → STALE, for ground takes only (D-G5, recommendation yes).** A ground prop's Z **is** a function of the terrain. A
dune edit that leaves a car buried while its badge reads FRESH is the silent failure this pipeline keeps paying for. For a take with
any ground leg, `_env` (`_route_shot.py:309-348`) gains:
- `ground`: per ground mesh, sorted by path: the path, its world matrix at shot start (`_matrix_hex`), and an md5 of the points and
  face-vertex index bytes (0.18 s for the whole desert, measured). The digest is memoised in-process, keyed on (points layer
  identifier, not dirty, file size + mtime), so a tray refresh does not re-hash 2 M triangles.
- `footprint`: L, W, H and the contact point (`enc_float`). Swapping the blockout car for the real one must stale the take: the rest
  matrix alone does not see an asset swap.
- Every other take's hash stays byte-identical. Test that, as doc 93 K3 did.

The whole env set is hashed, not the route's corridor. Editing a rock 800 m away stales every desert car, and re-Record is about 1 s
per car (§7). A corridor hash would make the hash depend on the path, which is circular and fragile. **Known inconsistency, not
fixed here:** a CHARACTER take's hash ignores the environment (`_route_shot.py:5-19`), so the same dune edit leaves a soldier FRESH.

## 7. Q6: performance, 15 vehicles on 1 km routes

| Step | Per vehicle (60 s, 1 km) | 15 vehicles | Basis |
|---|---|---|---|
| Ground index | shared | ≤ 9.0 s once per editor session (pure Python, all 16 chunks; 2–4 s for a typical route); 0.83 s with numpy | measured §2.2 |
| Frame probes | 1,441 × 4 = 5,764 | 86,460 ≈ 0.7 s | measured 8.1 µs/probe |
| Drape at 50 cm (D-G3) | 2,000 × 4 = 8,000 | 120,000 ≈ 1.0 s | measured rate |
| Input-hash ground digest | 0.18 s per `build()`, memoised | once | measured |
| `save_animation` + clip re-flatten | **unmeasured** | **30 flattens** | see below |

**The flatten is the real cost, and it is doc 93's risk, doubled.** A re-Record deactivates the previous route version
(`deactivate_take.py:50`, one flatten) and then writes the new one (`save_animation.py:347-350`, a second flatten). Each flatten
opens the `lay` stack with every payload loaded and calls `Flatten()` (`stagelib/flatten_stage_for_clip.py:31-35`). So 15 re-recorded
vehicles cost 30 flattens, each re-flattening every character cache in the shot. The terrain does **not** add to it: env payloads
live in master (`add_asset.py:240, 352`), and the flatten opens only `lay`. Each vehicle adds 1,441 translate + orient samples to the
clip. G6 measures the time. If it hurts, the fix is a batch-level "flatten once at the end" flag on the two writers. That is a
separate change to shared writers. It is not in this plan's slices.

## 8. Later items this does not block

- **Camera follows a vehicle.** `_Targets` already aims at a Route prop's RECORDING through a side stage
  (`_route_kinematic.py:457-468`). A ground-following car's recording is an ordinary xform take, so this works unchanged. A follow
  rig built later reads the same recording.
- **Convoy follow-the-leader.** Keep the projection a separate pure module, `animlib/_route_ground.py`: `GroundSampler(stage, scope)`
  and `pose_on_ground(xy, heading, footprint) -> (origin, quat, contact report)`. Do not weave it into `Curve`. A follower whose
  XY path comes from its leader's recorded track can then be draped by the same function.

## 9. Slices, in build order

"Lead check" = buttons on a desert test shot (D-G8). Python tests run headless. Tests that need the desert files are skipped when
`U:` is absent.

| # | Slice | Files | Tests | Lead check | Est. |
|---|---|---|---|---|---|
| G1 | Ground sampler: ground-set selection (§5), lazy per-mesh triangle bucket index cached by content digest, highest-hit query, seam dedupe, second-surface report, fan triangulation, holes, deforming-ground / not-loaded / off-terrain refusals, side stage | new `animlib/_route_ground.py` | synthetic: flat plane (exact Z), tilted plane, two layers, quad mesh vs pre-triangulated (same heights), hole, off edge, `prp/` mesh ignored, proxy ignored; determinism (two runs, same digest); desert fixture: height at every probed lattice vertex == its point Y, plus a timing print | none | 1.5 d |
| G2 | Footprint + pose fit (§3) | same module | flat ground → rest pose exactly and contact Z = ground; uniform 20° slope → pitch 20.000° and nose up toward the rise; cross slope → roll; pivot at the rear axle → contact still on the plane; `fixed` vs faceTravel yaw kept | none | 1 d |
| G3 | Evaluator: lift the prop refusal (`:550-552`), mixed-leg refusal, camera refusal re-worded; XY spline + 3D drape (if D-G3); per-frame pose; step / second-surface warnings; §4.4 numbers; draped polyline + per-mark ground Z in the preview | `_route_kinematic.py`, `querylib/preview_route_kinematic.py`, `tests/test_route_kinematic.py` (`:299-300` rewritten) | **every existing free-take golden digest unchanged**; a ground take on a flat plane at height h == the same take as free at h (equivalence); arrivals exact; determinism; a 1 km desert route never > 0 cm above the fitted plane at any frame | none | 1.5 d |
| G4 | Out of date: `fingerprint(marks)` + `GROUND_CODE_VERSION`; `_env` `ground` + `footprint` (memoised digest); C++ `CodeKeys += "ground"`; bakeable table | `_route_kinematic.py`, `_route_shot.py`, `querylib/get_route_take.py`, `_route_bakeable.py`, `TheatreShotSimCommon.cpp`, new automation test | **all non-ground input hashes byte-identical** (fixture); a moved chunk / edited points / swapped prop asset → STALE; a bumped ground version → BAKE CODE CHANGED naming `ground` | record a car on the dunes → FRESH; nudge one chunk's translate in `edits` → the car reads STALE | 1 d |
| G5 | Tray + viewport: one "Follow Ground" toggle on prop tabs (writes every mark; mixed shows the refusal), ground-mark rings at the preview's ground Z, draped path line | `STheatreBlockingActorTab.cpp`, `TheatreRouteEdit.cpp` | C++: toggle → per-mark writes (pure helper) | add a car to the cast, toggle Follow Ground, place 3 marks across a dune, Play: wheels on the sand, nose pitches over the crest, never airborne | 1.5 d |
| G6 | Measure + cross-check: per-step timings in Record's result (index, probes, drape, write, flatten); optional console `Theatre.Route.Kinematic.GroundCheck <take>` that traces UE collision at the recorded contact points and prints max abs Δz | `record_route_kinematic_take.py`, `TheatreRouteKinematic.cpp` | pure: timing dict present | Record 15 cars in one bar Record, paste the timing lines; run GroundCheck on one car | 0.5–1 d |

**G1 — As built (2026-11-03, unwired; no build, nothing committed).**
- Files (theatre_py): new `python/animlib/_route_ground.py` (`GroundSampler(stage, scope, time)`, `.probe(x, y)` -> distinct
  surfaces top first, `.height(x, y, what)`, `second_surface(hits, gap_cm)`, `GroundNotBakeable(rt.RouteError)`,
  `clear_index_cache()`); new `tests/test_route_ground.py` (25 tests); new `tools/measure_route_ground_desert.py` (measurement,
  not a test). No existing file touched.
- Pure Python (D-G7 as recommended; no numpy). UE cm in and out. `time` is REQUIRED (shot start): a one-sample env translate
  is invisible at Default time.
- Watertight by construction: barycentric weights are edge functions evaluated in a canonical vertex order (by (x, y) rank)
  and sign-flipped, so neighbours across a shared edge compute exactly -w; weights normalised by their own sum. Tested: zero
  misses on every vertex / edge midpoint of a jittered non-planar mesh. Answers are independent of the bucket size (tested).
- Refusals added beyond §5's list: a ground transform that is animated ("moves"), a projective transform, malformed topology,
  and ANY composition error under env (covers the not-loaded case). Off-terrain is a per-probe refusal from `height()`; the
  frame number is G3's to add. The refusal class is not `KinematicNotBakeable` (that would be a circular import once G3
  imports this module); G3 must re-raise it as one.
- Index cache key = index version + content digest (points, counts, indices, holes bytes) + the local->UE affine. The memoised
  digest keyed on layer mtime is G4, not here (G1 re-digests per sampler: 0.43 s for the whole desert).
- Measured on the desert (this machine, Python313 / pxr 0.26): select + digest 16 meshes 0.43 s; index build 3.7 s for all 16
  (0.20–0.28 s per chunk on first touch; plan estimated 9.0 s); index memory ~116 MB shallow estimate for all chunks (plan
  estimated ~400 MB); probes 12.5–15.5 µs warm (plan measured 8.1 µs with tuple triangles: the compact arrays + canonical edge
  cost ~1.7x per probe; 206,000 probes ≈ 3 s). 86,400 random probes: 0 misses. Lattice check: height at 9,436 vertices of
  chunk 0101 == the vertex height, max |dz| 0.0 cm. Sample heights: (0, 0) 2250.78 cm; (12345, -6789) 1296.15 cm.
- Suite: before 2733 passed / 1 failed (`test_author_kit_item::test_generated_item_structurally_matches_real_cube`,
  pre-existing); after 2758 passed / 1 failed (the same test; +25 = the new file).

**G2 — As built (2026-11-03, no build, nothing committed).**
- `animlib/_route_ground.py` gained `Footprint`, `footprint_from_offsets` (pure), `read_footprint(stage, prim_path,
  rest_local_matrix, heading)` (BBoxCache Default time, default + render, on a masked LoadAll side stage, carried through
  the rest LOCAL matrix so rest scale / rotation are in it), `GroundPose`, `pose_on_ground(sampler, x, y, heading, fp,
  report)` (§3 steps 1-4 as written: four corner probes in the flat frame, F / provisional R / U = F x R, contact on the
  plane through the corners' mean at the footprint centre, origin XY untouched) and `tilted_rotation(q_flat, pose,
  heading)` = T · q_flat. Pitch is nose-up +, roll is right-side-up +.
- A pose whose four corners are at one height is `flat`: basis = the flat frame and `tilted_rotation` returns `q_flat`
  itself. To make that hold on a level mesh, G1's `hits()` now returns a level triangle's height exactly (the barycentric
  sum drifted by an ulp at 137.5 cm and produced a 1e-17 tilt). Answers change by at most an ulp; no index change.
- Floor penetration (§4.4) is measured at the footprint centre AND the four edge midpoints (5 extra probes, `report=True`
  only), not the centre alone: a ridge that runs along the car off-centre is otherwise invisible.
- `GROUND_DRAPE_STEP_CM = 50` lives here (D-G3).

**G3 — As built (2026-11-03, no build, nothing committed; G4 not done, so a ground take is NOT yet staled by terrain or
fingerprinted).**
- `animlib/_route_kinematic.py`: `structural_problem` no longer refuses a ground prop; refuses a ground <-> free leg ("mark
  m002: the leg from a free mark to a ground mark is not baked - set both the same"; unauthored = free) and re-words the
  camera refusal ("... a camera does not follow the ground; aim it at the vehicle (use 'free')"). `is_ground_take` = a
  prop whose marks are all ground. `plan()` builds the spline through the marks' XY (Z = 0) and calls `_ground_samples`
  -> `ground_track(sampler, fp, orient, ...)` (callable without a take: the desert check below uses it). `plan()` returns
  a new `ground` key (None for free takes) and, for a ground take, the draped polyline.
- Prop heading logic moved verbatim into `_Orient` (shared by the free and ground paths). Free samples are proven
  unchanged by `tests/test_route_ground_kinematic.py::test_free_take_samples_are_byte_identical_to_pre_g3`: sha256 over
  the float bits of 7 free prop / camera fixtures (fixed, curve + faceTravel, hold turn, rest orient + zero-hold snap,
  cut-off, camera point, camera blend), goldens captured from the code before the change.
- Drape (D-G3): each leg sampled at ceil(XY length / 50 cm) even XY fractions; surface length = XY step (+) the contact
  height's rise; frames invert that table. DEVIATION from §4.2's "3D length of the contact point": the XY step is the
  ORIGIN's path (what free timing uses), not the contact point's, and a leg whose contact height never changes uses the
  identity map, so flat ground reproduces the free take bit for bit (tested at h = 0 exactly; at h = 137.5 XY and
  rotations exact, Z within 1e-9 cm because the free spline's own Z interpolation rounds).
- Refusals carry where: "mark m002: no ground under the prop's front-left corner at (x, y) - the route leaves the
  environment", "the leg into mark m002: ...", "frame 1120: ...". A prop with no geometry / no footprint is refused.
- Report (`plan()["ground"]`, passed through by `preview_route_kinematic`): footprint, drape step, per-mark `ground_z` /
  `contact_z`, per-leg max |pitch|, max |roll|, max pitch change per frame, max penetration, each with its frame (a leg
  row = the frames into its mark + that mark's hold; START's hold goes to the first row). Warnings: contact height jump >
  the prop's height between frames (names the ground prim; skipped for a 0-height prop), and a second ground layer > the
  prop's height below a corner (one warning per prim pair).
- Tests: new `tests/test_route_ground_kinematic.py` (7 free goldens + 9 G2 + 8 G3); `tests/test_route_kinematic.py`
  `test_not_bakeable_reasons` now expects the mixed-leg sentence. Full suite after: 2783 passed / 1 failed (the
  pre-existing `test_author_kit_item::test_generated_item_structurally_matches_real_cube`); before: 2758 / 1.
- Real check (cor sc_05 sh001, scope sc_05, nothing written; scratch script, Python313 / pxr 0.26): a 4-mark faceTravel
  route, 226.6 m XY (228.9 m draped surface), 361 frames, 4.5 x 1.9 x 1.5 m footprint: max floor penetration 4.77 cm (crest),
  max |pitch| 13.48 deg, max |roll| 6.47 deg, max pitch change 0.91 deg / frame. Evaluate 1.1-1.2 s cold (4 of 16 chunk
  indexes built) / 0.09 s warm, + 0.34 s stage open + ground select. Two processes, same md5.
- Seen, not changed: a faceTravel route through PASS marks with no hold warns "turns 4.2 deg in one frame" at each PASS.
  That is the existing free behaviour (`Curve.tangent` is a sample chord, so the heading jumps at a segment boundary by
  the curvature over one 1/32 chord), not a ground effect.

**G4 — As built (2026-11-03, no build, nothing committed; C++ edited, NOT compiled).**
- Fingerprint: `_route_kinematic.GROUND_CODE_VERSION = "route-ground/1 2026-11-03"`; `fingerprint(raw, body, holds)` appends
  `;ground=<it>` only when `is_ground_take` (all marks ground, a prop); `fingerprint()` with no arguments and every free
  prop / camera take stay exactly `code=route-kinematic/1 2026-10-23` (KINEMATIC_CODE_VERSION NOT bumped). New
  `take_fingerprint(tctx)`. Callers pass the take: Record (`info.marks / body / holds` of its snapshot), `get_route_take`
  (`kinematic_fingerprint`), `preview_route_kinematic` (`fingerprint`).
- C++: `TheatreShotSimCommon.cpp` `CodeKeys` += `ground` (and `hold`, doc 99 H3, same line). New automation test
  `Theatre.Route.Kinematic.FingerprintCodeKeys` in `Tests/TheatreRouteKinematicTest.cpp` (bump -> BAKE CODE naming the key;
  gained -> BAKE CODE; free string never drifts; a `code` bump on a ground take still names `code`).
- Input hash (`_route_shot._env`, ground takes only): `ground` = `[[path, world matrix at shot start (_matrix_hex), md5 of
  points + counts + indices + holes]]` sorted by path, read through the SAME selection as the sampler (`_route_ground`:
  `_ground_meshes` / `_side_stage` / `_content_digest` were factored out of `GroundSampler._select`, behaviour unchanged;
  new `ground_inputs`), once per `build()`; `footprint` = L, W, H, contact (`enc_float`) via new
  `_route_kinematic.ground_footprint` (the evaluator's own reads). Unreadable ground / footprint is hashed as
  `{"refused": <sentence>}`, never raised (the take is not bakeable anyway; fixing it moves the hash).
- Memo (D-G5): per-mesh digest memoised in-process, key = mesh path + every layer holding an opinion on points / counts /
  indices / holes as (identifier, spec path, file size, mtime ns). A dirty / anonymous / fileless layer is never memoised.
  `clear_digest_memo()`. Tested: memo hit, dirty edit recomputed, save recomputed once.
- `_route_bakeable.py`: NOT changed - its table is beat / leg-event kinds of CHARACTER takes; a height mode has no row.
- Tests: new `tests/test_route_ground_hash.py` (11). Guard: goldens of a free prop, camera aimed at the character, the
  character, a held take and their islands, captured from the pre-G4 code - byte-identical; only the ground take's hash
  (and its island) moved. Moved chunk / edited points / swapped prop asset -> the ground take's hash moves, the free one's
  does not. Record a ground take -> FRESH with `;ground=`; nudge the chunk's translate -> STALE (INPUT_CHANGED).
- Lead check still to run: record a car on the dunes -> FRESH; nudge one chunk in `edits` -> STALE; run
  `Theatre.Route.Kinematic.FingerprintCodeKeys` after building.

**G5 — As built (2026-11-03, C++ edited, NOT compiled; no Python change for G5).**
- Pure rules: new `Source/Theatre/Public/Blocking/TheatreRoutePropTray.h` + `Private/Blocking/TheatreRoutePropTray.cpp`
  (`FollowGroundState` off / on / mixed from the marks' heightMode, unauthored = free; `FollowGroundWrites` = the per-mark
  set_route_mark writes, ON sets 'ground' on every mark that is not, OFF CLEARS every ground mark - 'free' is never written,
  one spelling, one hash; `NewMarkFollowsGround`; `FollowGroundLabel`). Header-only drawing in `TheatreMarkStyle.h`:
  `GroundRingLocation` (X, Y of the mark, Z = the preview's `ground.marks[].ground_z`) and `EmitGroundDropLine` (dashed, from the
  stored point / handle to the ring; nothing under 2 cm).
- Service (`TheatreRouteEdit.{h,cpp}`): `SubmitFollowGround(bOn)` = ONE `SubmitSteps` (one Ctrl+Z), console twin
  `Theatre.Route.FollowGround <1|0>`; `PlaceMarkAt` on a prop take whose marks are all ground adds the mark AND sets it ground in
  one edit (the new name from `next_serial`; refused with "the previous edit is still being applied" while an edit is in flight,
  so a stale serial can never leave a free mark - a mixed take); console twin `Theatre.Route.PlaceMark <x> <y> <z>`.
  `MergeKinematicPreview` reads `ground.marks[].ground_z` into `FTheatreRouteMarkView::PreviewGroundZ` (cleared with the preview,
  carried across an edit only while the mark has not moved sideways); `DrawLines` draws a prop's ring there + the drop line. The
  draped path needed nothing new: the preview's polyline already IS the drape (G3).
- Tray (`STheatreBlockingActorTab`): a prop take's own row above its marks: "Follow ground: on / off / mixed" pill (on =
  highlighted; mixed = the preview's own "Won't record: ... set both the same" stays in the message line), hidden on a HELD prop.
- Tests: `Theatre.Route.Edit.FollowGround` (state, writes, new-mark rule, ring + drop line) in
  `Private/Blocking/Tests/TheatreRoutePropTrayTest.cpp`.
- Unattended check: `.crew/scripts/unattended/plans/plan_g5h6.json` (`e2e/g5h6_*.py`, cor sc_05 sh001): a 4.5 x 1.9 x 1.5 m
  box `vehicle_1` 15 m off hero_1, toggle + two placed marks 100 m apart, Record, then the RENDERED box's four bottom corners vs
  the `GroundSampler` terrain at 3 frames (mean gap within 2 cm; the centre's crest / trough gap is logged, not judged).
- Lead check still to run (G5 row above) after the build.

Total ≈ 7–7.5 days. Not touched by any slice: `TheatreGenAnimBaker.cpp`, `TheatreGenAnimSolver.*`, `TheatreRouteTiming.*`, the
character input hash, and `KINEMATIC_CODE_VERSION`. The GenAnim gate (md5 `a0384c7a`) cannot move. Re-run it after G4 anyway,
because `_route_shot.py` and `TheatreShotSimCommon.cpp` are shared.

## 10. Risks I could not close here

1. **Render surface vs collision surface.** Cars sit on the USD render triangles. Characters stand on UE collision, which is the
   Nanite fallback if the chunks import as Nanite (`TheatreNavGeometry.cpp:349-356`). Whether they do depends on the stage actor's
   `NaniteTriangleThreshold`, which I did not check on the desert. A soldier next to a car could be centimetres off. G6's
   GroundCheck measures it. The fix, if needed, is an import setting (Nanite off for terrain), not this design.
2. **The clip flatten**, ×2 per re-Record, is unmeasured (§7). It may dominate a 15-vehicle Record.
3. **The footprint is the AABB, not the wheels.** Bumpers and mirrors widen L and W, so the tilt slightly under-follows on curved
   ground and crest penetration is over-reported. v1 has no wheelbase override. Adding one is a schema addition.
4. **Highest-hit only.** Bridges, tunnels and buildings under `env/` put the car on top. That is warned about, not solved.
5. **Seams.** The desert's overlapping seam rows match exactly. A future terrain whose seams do not match gets a step at the seam
   of up to the mismatch, with the higher chunk winning. G1 could report seam mismatch once the ground set loads. I did not plan that.
6. **Pure-Python first-Record pause** (≤ 9 s, game thread) is measured on this machine only. Its fallback is numpy (D-G7).
7. **Index memory.** The pure-Python index for all 2 M triangles is estimated at ~400 MB. That is an estimate, not a measurement.
   The lazy per-mesh build only pays for the chunks a route crosses.

## 11. Lead decisions (recommendation first)

1. **D-G1 Ground source.** Python, a vertical ray against the USD mesh triangles (render surface, deterministic, headless). The
   alternative is a UE collision trace from C++. It breaks the "no world" contract and the editor-free prop Record, and on Nanite it
   reads the fallback mesh.
2. **D-G2 Semantics.** `heightMode 'ground'` = footprint on the terrain: height + pitch + roll from 4 corner probes, all wheels
   touching. No new field. A ground↔free leg is not bakeable. The tray shows one take-level toggle. Cameras stay refused.
3. **D-G3 Travel measure.** 3D surface arc length (constant surface speed, drape every 50 cm). The alternative is XY arc length:
   simpler, but up to +19% surge on 33° faces.
4. **D-G4 What is ground.** Only meshes under `/world/{scope}/env/` (purposes default/render, visible). A ramp that cars must use is
   placed as an environment.
5. **D-G5 Terrain edits stale ground takes.** Yes, through a content digest of the ground meshes plus the prop's footprint, only on
   ground takes. Do not bump `KINEMATIC_CODE_VERSION`. Add a `ground=` fingerprint key and a C++ code key.
6. **D-G6 Bikes.** Same roll rule in v1, judged by eye. `groundPitch` (no roll) is the additive fix if it reads wrong.
7. **D-G7 numpy.** No: pure Python with a lazy per-mesh cached index. numpy (10× faster index build, bundled 2.4.6) is the
   fallback if the first-Record pause bothers you.
8. **D-G8 Test shot.** A gen63 shot with the desert placed (`add_asset` environments `desert`). The house test shot, cor sc_02
   sh002, has no terrain to follow. Name the shot, and set it in `.crew/scripts/test_target.py` only if you want it to become the
   house target.

## Resolved 2026-11-03
- LEAD: test shot = a new cor scene with the desert assembly under env/, preferably sc_05 (lead sets it up).
- MAIN-AGENT defaults (not yet objected to): G1-G7 as recommended. G1 implementation started 2026-11-03.

## As built (banking) — 2026-11-04

Lead 2026-11-04: *"banking/roll for cars not important. banking for bikes, yeah build it. let it be an opt-in feature?"* Built
opt-in, off by default. Module `animlib/_route_bank.py`.

- **Lean.** Per frame: horizontal velocity V = speed × (cos ψ, sin ψ), ψ = the TRAVEL heading from the path's own spline
  derivative (`Curve.tangent`, route-face/1; a convoy follower's from its leader track), speed = horizontal chord over the
  neighbouring frames; a = central difference of V; raw lean = strength × atan(a·right / g), right = the vehicle's horizontal
  right, g = 980.665 cm/s². For a prop facing its travel a·right = v²/R exactly, i.e. the lead's atan(v²/(gR)). Clamped to
  ±`bankMaxDeg` (default 45), THEN smoothed by two 0.5 s box means (support ~1 s): the curvature step at a pass-through mark
  (centripetal Catmull-Rom is C1, not C2) becomes a ramp, the rider leans in slightly before the turn, a steady circle reads its
  exact angle (measured 27.008° vs 27.015° through 20 PASS marks), and every frame stays inside the clamp. + = right side down.
- **Composition.** Roll about the vehicle's own forward axis (rig +Y), applied AFTER heading and Follow Ground's pitch / roll
  (`q' = B · q`, B built from the images of the UE axes like `tilted_rotation`, no handedness assumed).
- **Pivot (MAIN-AGENT call).** The CONTACT LINE: the forward axis through the footprint contact point (bottom centre of the rest
  bound, the point Follow Ground lands on the terrain) — same rule with or without Follow Ground. The tyres stay put, the body
  swings over them; rolling about the origin would slide a 50 cm-high pivot 25 cm sideways and lift it 7 cm at 30°. A wide body's
  low edge dips ~width/2 × sin(lean) below the fitted plane (bike: a few cm; why it is opt-in for cars); Follow Ground's
  penetration report is measured before the lean. A prop with no geometry cannot bank (refused: no footprint to pivot on).
- **Stored.** `theatre:route:bank` (double strength, 0 / unauthored = off, 0..5) and `theatre:route:bankMaxDeg` (double, (0, 80],
  unauthored = 45, never authored at the default) on the TAKE spec. Atomic `animlib.set_route_bank(strength, max_deg=None)`
  (write-stage, `_MANUAL_CMDS`); refused on a camera and on a held prop (a hand-edited held+bank take records unbanked with a
  warning). `rt.take_view` reports `bank` = {strength, max_deg} on prop takes.
- **Works for** marks-driven takes (free and Follow Ground) and convoy followers (doc 101).
- **Reported.** plan / preview `bank` = {strength, max_deg, pivot "contact", max_lean_deg, max_lean_frame, clamped_frames, summary};
  the tray shows "Bank: leans up to 27 deg into turns (strength 1)" (+ "; held at the 45 deg limit over …").
- **Fingerprint / hash.** `;bank=route-bank/1 2026-11-04` ONLY on takes with bank on (C++ CODE key `bank`); env `footprint` (the
  pivot) added to a banked take's input hash. Bank off = byte-identical samples, hash and fingerprint (tested by turning it on
  and off again).
- **Tray / console.** Prop row, beside Follow ground: "Bank into turns: on/off" (one Ctrl+Z) + a strength field;
  `Theatre.Blocking.Bank <prop> <strength|off>`.
- **Follow camera on a banked bike** (doc 102): frame 'full' rolls the offset with the bike; the default heading-only frame does not.
- Tests: `tests/test_route_bank.py` (12).
