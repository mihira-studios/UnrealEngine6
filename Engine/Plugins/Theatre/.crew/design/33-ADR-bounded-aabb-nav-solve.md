# ADR 33 — Bounded-AABB Nav Solve, and the Spike-1 Build Plan

**Status:** Proposed — awaiting lead ratification.

**Supersedes** `30-ADR-direct-recast-corridor-bake.md` **on scoping only** — D5, D6, D7 (tiers 1–2),
D8 and D9. ADR 30's D1, D2, D3, D4, D7a, D10, D11 and D12 are **INHERITED** and are not reopened
here; D3 is inherited with one factual correction (T4 below). ADR 30 stays on disk: its evidence base
(seven `UNavigationSystemV1` failure modes) is the record behind forcing ruling FR1.

**Also supersedes** `23-ADR-navmesh-scoped-bake-strategy.md`, already superseded on mechanism by
ADR 30, now also on scoping unit. Its D1 — *never bake the whole stage* — survives in both.

**Supersedes** `26-ADR-intent-preserving-mark-relocation-scope.md` **in full** — lead ruling
2026-08-25, recorded as brief amendment A6. Mark relocation is out of v1; infeasible marks are
reported, not relocated. Consequences for the planned surface are in D9 below.

**Also amends** `22-architecture-agent-driven-procedural-animation.md` §3 (C++ surface loses one
static), §3.1 (mark schema loses one field, two narrow in meaning), §3.2 (`blocklib` loses one
module) and §4 (the relocation leg of the data flow is deleted) — all consequences of D9.

**Context version:** UE 5.8.0, this checkout (`C:\dev\UnrealEngine`), branch `Theatre-3.2.0`,
2026-08-25. Every signature and line citation below was read directly from this tree during
authoring. Nothing is taken from `RecastDemo`, from upstream Recast/Detour documentation, or from
general UE knowledge.

---

## Forcing rulings (project lead, 2026-08-25) — closed, recorded, not reopened

**FR1 — Default nav mesh volumes cannot produce navigation paths in a typical Theatre scene.**
Established by live testing; the failure-mode inventory is in ADR 30's evidence base. Treated as
settled fact. There will be **no `ANavMeshBoundsVolume` in a Theatre level, ever**, and no user setup
step of any kind.

**FR2 — Built-in retargeting cannot transfer animation from the UEFN skeleton to production
characters.** Cause is asset transience; the verification is in ADR 25. Settled fact. (Spike 2's
concern, recorded here because it fixes the seam this spike must deliver against.)

**FR3 — Marks are bounded in separation by the shot.** Film shots run 3–5 seconds and characters
begin within reasonable range of their marks. Kilometre-scale hops are **not a v1 case.** This is the
ruling that retires most of ADR 30's machinery.

---

## The bound FR3 supplies, and why it deletes so much

ADR 30's corridor tiers, `cs`-coarsening ladder, vertex-budget chunking and coarse probe all exist
because that design had **no upper bound on hop length** — its driving scenario was characters
kilometres apart in a 4km × 6km set.

FR3 supplies a hard geometric bound: **the nav volume can never exceed `v_max × shot_duration`
plus margin.**

| Case | Box extent | Cells/side @ `cs` = 19 cm |
|---|---|---|
| Typical hop (~1 s, ~5 m) | ~15 m | ~79 |
| Absolute ceiling (5 s at sprint) | ~60 m | ~316 |

Both are single-tile, single-build. There is no regime in v1 where the old machinery earns its
complexity — and the distance cap and the feasibility gate become **the same mechanism**: marks far
enough apart to make the box expensive are marks the character cannot reach in the time anyway.

### What is deleted from ADR 30

| ADR 30 | Disposition |
|---|---|
| D1 — own Recast/Detour, depend on `Navmesh` | **INHERITED** |
| D2 — no new module, POD boundary, RAII handle | **INHERITED** |
| D3 — gather live components, tri-mesh regardless of `CollisionTraceFlag` | **INHERITED**, one misattribution corrected (T4) |
| D4 — uncollided geometry is a *reported* gap (lead-ratified 2026-08-21) | **INHERITED** |
| D5 — corridor scoping, asymmetric `W_left`/`W_right`, erosion arithmetic | **SUPERSEDED** by D1 below. (Its agent-parameter claim was already corrected by ADR 32 D6.) |
| D6 — vertex-budget coarsen-then-chunk | **DELETED.** Unreachable under FR3; replaced by an assert (D6 below). |
| D7 — three hop tiers, expand-on-failure loop | **SUPERSEDED.** Tier 0 (zero-length early-out) survives as D2 below; tiers 1–2 and the loop are gone. |
| D7a — Epic rewrote two Detour query functions | **INHERITED** — still applies, still a trap. |
| D8 — coarse probe | **DELETED.** Existed only to shape long corridors. |
| D9 — ensemble atomicity, bidirectional reachability, intermediary waypoint | **DEFERRED**, not v1. FR3's flow is report-and-let-the-human-fix. |
| D10 — mandatory build-stage assertions + bake report | **INHERITED and strengthened** (D7 below). |
| D11 — synchronous in v1 | **INHERITED** |
| D12 — navigation layer permanently invisible to the user | **INHERITED** |

---

## Decision

### D1 — The bake unit is one axis-aligned box over both endpoints

Given endpoints `A` and `B` in UE world space: `Box = FBox({A, B})`, inflated by `XY_MARGIN`
(default 500 cm) horizontally and by `Z_BELOW` / `Z_ABOVE` vertically. One heightfield, one
`rcPolyMesh`, one `dtNavMesh`, one query. Built, queried, discarded — no cache, no dirty lifecycle,
no persistent nav data, no registration.

No corridor polyline, no per-segment oriented boxes, no asymmetric lateral expansion, no
expand-on-failure retry loop. If the straight-line distance exceeds `MAX_HOP_DISTANCE` (derived from
`v_max × duration`, not a magic constant), the solve **fails fast with a feasibility report** rather
than growing the box.

The boundary-erosion effect ADR 30 D5 documented is real and inherited: outside the heightfield
nothing is rasterised, so `rcFilterLedgeSpans` marks the outermost span ring unwalkable and
`rcErodeWalkableArea` erodes a further `ceil(agentRadius/cs)` cells. **`XY_MARGIN` must therefore
exceed `agentRadius + 2·cs`**, asserted at build time, so the box can never erode to nothing and
report a false "unreachable."

### D2 — Zero-length hop short-circuits before any Recast call

Inherited verbatim from ADR 30 D7 Tier 0, because it is the one tier that was never about length
budgeting. `horizontal_distance(A, B) < ZERO_HOP_EPS` (default 25 cm) returns solved immediately —
no box, no heightfield, no query. Stationary characters cost nothing, and a character standing on an
uncollided prop can never fail for being off-mesh.

### D3 — Agent parameters are arguments without defaults, never literals

ADR 32 D6 established that ADR 30 D5's "read from the proxy's capsule" was factually wrong (there is
no capsule) and that the shipped values are invented literals. This spike does not repeat either
error and does not resolve where the values come from — that is the character driver's problem.

`agentRadius`, `agentHeight`, `maxClimb`, `maxSlope` are **required parameters with no default
values**. The bake report carries a `bParamsMeasured` flag. Literals-as-fallback is prohibited: a
fallback that silently produces walkable geometry for the wrong-sized agent is exactly the
silently-wrong-output failure this design must not ship.

Units hazard, stated because it compiles either way: `rcConfig::walkableHeight`, `walkableClimb` and
`walkableRadius` are **`int`, in voxels** (`Recast.h:290-297`), while `walkableSlopeAngle`, `cs` and
`ch` are `rcReal` in world units (`:274-286`). Conversion happens at exactly one place and is
asserted.

### D4 — Off-mesh links (jump) are out of spike 1, and the reason is not what ADR 30 assumed

ADR 30 deferred off-mesh links noting only that `Detour/DetourNavLinkBuilder.h` "exists in this tree
if it is ever wanted." Two corrections to that framing, both verified:

**Generation is cheap.** `dtNavLinkBuilderJumpConfig` (`DetourNavLinkBuilderConfig.h:13`) is a
parabolic jump-link generator in the same engine-free `Navmesh` module — `jumpLength` (default 150),
`jumpHeight` (50), `jumpMaxDepth`, `jumpDistanceFromEdge`, sampling separation and similar-link
filtering. It is a config struct and a builder call, not a subsystem.

**Traversal has a crash, not a difficulty.** `PathFollowingComponent.cpp:932-933` and `:961-962`
fetch `UNavigationSystemV1*` and dereference it with **no null check**, reachable solely when a path
point carries a non-`Invalid` `CustomNavLinkId`. Under FR1 there is no navigation system, so setting
that field is a guaranteed null dereference. This is the same landmine ADR 32 D4 identified from the
other direction. Note the escape: the flag-based checks beside them
(`FNavMeshNodeFlags(...).IsNavLink()` at `:952`, `bWalkingNavLinkStart` at `:956`) never touch
`NavSys`, so plain Detour off-mesh connections remain viable *if* `CustomNavLinkId` is never set.

**The actual v1 blocker is neither.** A jump arc generated by the navmesh builder is performed by the
animation set, and nothing reconciles the two — a `jumpLength` the animation cannot perform yields a
character sliding along a trajectory its motion does not match. Deriving `dtNavLinkBuilderJumpConfig`
from the animation library's *measured* capability is a prerequisite nobody has met, and a jump is a
fixed-duration segment that the time-budget controller must treat as non-negotiable. Both are
deferred to a phase that follows a working walk/run loop.

Consequence to state plainly: **without jump, a wall is simply untraversable.** Recast routes around
it or reports no path. Under FR3's report-and-fix flow that is the correct v1 behaviour, and it
delivers the "too tall a wall" report the brief asks for without any jump support at all.

### D5 — Coordinate conversion is two functions, written locally, never assumed symmetric

`RecastHelpers.h`/`.cpp` live in `NavigationSystem`, which this feature does not depend on. Both
directions are reimplemented in `TheatreRecastBuild.cpp` against the verified engine behaviour:

```
Unreal → Recast:  (x, y, z) → (-x,  z, -y)     RecastHelpers.cpp:5-8
Recast → Unreal:  (x, y, z) → (-x, -z,  y)     RecastHelpers.cpp:32-35, 42-45
```

These are **not the same function.** A round-trip identity unit test is mandatory, and it runs on the
POD side with no editor world.

### D6 — Vertex budget becomes an assertion, not a ladder

ADR 30 D6's coarsen-then-chunk ladder is deleted. `dtCreateNavMeshData` rejects
`vertCount >= 0xffff`; under FR3's bound that ceiling is unreachable, so exceeding it means the box
derivation is wrong, not that the scene is large. `rcCalcGridSize` (`Recast.h:943`) returning an
unexpected extent is a **hard error naming the derived box**, never a trigger to coarsen `cs`.

`dtCreateNavMeshData` returning false remains a hard error. A build that proceeds with a partial mesh
is prohibited.

### D7 — The bake report and the OBJ dump are both mandatory

Inherited from ADR 30 D10 and strengthened, because ADR 30's own argument for the whole pivot was
observability rather than bug avoidance — and if this is dropped as "logging we can add later," the
pivot's main benefit is lost.

Per-stage assertions, each a value in `FTheatreBakeReport`: triangles gathered, components skipped
and why, net winding flips applied, walkable-triangle fraction after `rcMarkWalkableTriangles`, span
count, compact-span count, region count, contour count, poly/vertex count, and the `dtStatus` from
`dtCreateNavMeshData`. A zero at any stage is a hard error naming the stage.

**Plus a wavefront-OBJ dump of the gathered tri soup and of the final `rcPolyMesh`.** Rationale: ADR
30's failure mode 5 established that `"show Navigation"` is a no-op outside PIE *everywhere in the
engine*, and ADR 30 open item 4 leaves `PersistentLineBatcher` unconfirmed in `Theatre.exe`. The
normal way to look at a navmesh is unavailable and the fallback is unproven. An OBJ file is ~40 lines
of code, depends on no UE rendering path, opens in Maya beside the exported scene geometry, and can
be diffed between runs. For a spike justified by observability, a file on disk beats a debug draw
that has to be trusted.

### D8 — Module dependencies

`Theatre.Build.cs` gains `"Navmesh"` and `"PhysicsCore"` to `PrivateDependencyModuleNames`. Private,
so no consumer of `Theatre` inherits either. `Navmesh`'s entire dependency list is
`PrivateDependencyModuleNames = { "Core" }` (`Navmesh.Build.cs:9`) — no RTTI, no exceptions,
materially cheaper to include than the pxr headers that forced `bUseRTTI` on
`TheatreUsdOutlinerViewModels`.

`PhysicsCore` is required because `FTriMeshCollisionData` lives there
(`PhysicsCore/Public/Interface_CollisionDataProviderCore.h:27`), not in `Engine`.

`NavigationSystem` remains a private dependency (`Theatre.Build.cs:60`) for unrelated existing code.
**Nothing in this feature may call into it.** Housekeeping note, not this spike's job: `AIModule`,
`Mover` and `UnrealUSDWrapper` are each currently declared in *both* the public (`:29`) and private
(`:51`, `:55-56`) lists — redundant; do not copy the pattern.

### D9 — Mark relocation is out; the solve result becomes two-state, not three

Lead ruling 2026-08-25 (brief amendment A6). ADR 26 is superseded in full. An infeasible mark is
**reported and the solve stops.** The human extends the mark's time, moves the mark, or changes the
set. Nothing is auto-relocated.

**Do not build** — removed from the planned surface, not deferred:

| Planned item | Source | Disposition |
|---|---|---|
| `UTheatreStatics::GetReachableCandidatesNear` | ADR 22 §3, ADR 26 D1 | **Deleted.** Never write it. |
| `blocklib/score_mark_candidates.py` | ADR 22 §3.2, ADR 26 D2 | **Deleted.** |
| `FTheatreMarkSection::bUsedAlternative` | ADR 22 §3.1 | **Deleted.** |
| The `score_mark_candidates → best alt` leg of the data flow | ADR 22 §4 | **Deleted.** |

**Two surviving fields change meaning, and the invariant on one of them inverts.** This is the part
an implementer working from ADR 22 §3.1 would get wrong, so it is pinned here:

- **`ResolvedLocation` narrows but survives.** It no longer means "the alternative we chose." It means
  **the navmesh-projected on-mesh point for the mark as authored** — a mark's authored Z may sit above
  the ground or a few centimetres inside geometry, and `findNearestPoly` snaps it. Keeping the field
  keeps that snap visible instead of hiding a silent adjustment.
- **`Rationale`'s population invariant inverts.** ADR 22 §3.1 documents it as *"populated iff
  `bUsedAlternative`."* It is now **populated iff `!bSolved`**, and it must name the specific failure —
  over-distance, no route, or an ungathered-geometry gap (ADR 30 D4's `SOLVED_WITH_GAPS`). Carrying
  the old comment forward would leave `Rationale` empty on every failure, which is precisely the
  silent-failure the brief's acceptance criterion forbids.

So the post-solve state is **two-state, not ADR 22's three**: solved at `ResolvedLocation` with an
empty rationale, or not solved with a non-empty one. Assert that XOR rather than commenting it.

**Not in spike 1 either way** — spike 1 has no mark schema and no `blocklib`. D9 is recorded here
because ADR 33 is the live document and the ruling has to land somewhere an implementer will read
before ADR 22 §3 misleads them.

---

## Verified traps — read before writing any of this

Every item was checked against this tree during authoring. Each one compiles happily and fails
silently, which is why they are first-class content rather than implementation notes.

**T1 — The coordinate transform is not self-inverse.** See D5. Writing one function and reusing it
for both directions produces a plausible, wrong answer with no error anywhere.

**T2 — Box conversion cannot be componentwise.** Two axes are negated, so min and max swap on those
axes. Epic re-derives from a point set: `FVector Points[2] = {Unreal2RecastPoint(Box.Min),
Unreal2RecastPoint(Box.Max)}; return FBox(Points, 2);` (`RecastHelpers.cpp:20-24`). A
`Min→Min, Max→Max` mapping yields an inverted box, which rasterises nothing and then reports a clean,
successful build of an empty heightfield.

**T3 — Triangle winding flips from three independent sources, and they XOR.** This is the one that
silently reclassifies the world — nothing walkable, or ceilings walkable.

| Source | Evidence |
|---|---|
| The UE→Recast basis itself (determinant −1) | `RecastNavMeshGenerator.cpp:1093-1098` adds faces as `(2,1,0)` immediately after `Unreal2RecastPoint`; explicit flip helper at `:3002-3007` |
| Negatively-scaled / mirrored components | `:599-603` — `if (bMirrored) Swap(I1, I2)`. USD scene graphs do contain negative scale. |
| Per-mesh `bFlipNormals` | `Interface_CollisionDataProviderCore.h:41` |

Compute the net flip per component as an XOR of all three, record it in the bake report (D7), and
assert it. `rcMarkWalkableTriangles` (`Recast.h:980`) derives slope from the face normal, so a wrong
winding does not error — it inverts the meaning of the output.

**T4 — ADR 30 D3 misattributes the gather call.** `GetPhysicsTriMeshData` is **not** a `UBodySetup`
method. It is declared on `IInterface_CollisionDataProvider`
(`Interface_CollisionDataProvider.h:32`) and implemented by **`UStaticMesh`** (`StaticMesh.h:602`,
override at `:2255`). The real path is `UStaticMeshComponent::GetStaticMesh()` → the asset. Also
available and unmentioned in ADR 30: `GetPhysicsTriMeshDataCheckComplex(...,
bInCheckComplexCollisionMesh)` (`:2261`), which handles meshes designating a *separate* mesh for
complex collision. Use `ContainsPhysicsTriMeshData` (`:2256`) to test before allocating.

D3's load-bearing claim is unaffected and still correct: read the tri mesh **regardless of
`CollisionTraceFlag`**, because that flag governs which representation physics *queries* use, not
whether the data exists. Only the receiving type was wrong.

**T5 — Epic's signatures differ from the sample in precisely the places one copy-pastes.**

```cpp
rcCreateHeightfield(ctx, hf, w, h, bmin, bmax, cs, ch,
                    bool bAllocateTempSpanColumns = false);          // :956   1 UE extra

rcRasterizeTriangles(ctx, verts, nv, tris, areas, nt, solid,
                     flagMergeThr, rasterizationFlags,
                     rasterizationMasks, vertsbmin, vertsbmax);      // :1075  4 UE extras

rcFilterLedgeSpans(ctx, walkableHeight, walkableClimb,
                   neighborSlopeFilterMode,
                   maxStepFromWalkableSlope, ch, solid);             // :1153  3 UE extras
```

`rcConfig` carries UE-only fields `maxStepFromWalkableSlope` (`:300`),
`simplificationElevationRatio` (`:311`), `regionChunkSize` (`:321`) and `regionPartitioning`
(`:324`).

Two further asymmetries: **`rcRasterizeTriangles`' `vertsbmin`/`vertsbmax` are the clip bounds** —
that is how D1's box actually constrains rasterisation, and they are in **Recast** space. And
`rcBuildRegions` takes `const int borderSize` (`:1327`) while `rcBuildRegionsMonotone` (`:1341`) and
`rcBuildRegionsChunky` (`:1356`) take an `rcBorderSize` **struct** with `low`/`high` members. They
are not interchangeable.

**T6 — `rcReal` is `double`; the source vertices are `float`.**
`RecastLargeWorldCoordinates.h:16` — LWC is enabled in this tree, so `rcReal` is `double`.
`FTriMeshCollisionData::Vertices` is `TArray<FVector3f>`, mesh-local. Perform the local→world
transform in double (`FTransform` is double under LWC), *then* widen into the Recast buffer. Never
narrow a world position to `float`: bb3 sets are 4 km × 6 km, which is exactly where float32 world
coordinates begin losing centimetres.

---

## Build order — each sub-step independently verifiable

1. **Module deps, POD headers, coordinate helpers.** `FTheatreNavTriSoup`,
   `FTheatreNavAgentParams`, `FTheatreBakeReport`, `FTheatreNavMeshHandle` (move-only,
   non-`UObject`, frees via `dtFreeNavMesh`/`dtFreeNavMeshQuery`). Round-trip coordinate unit test.
   No editor world required.
2. **Geometry gather.** Box → overlapping components via `AUsdStageActor::GetGeneratedComponent` →
   tri soup in UE world space, with T3's three-way winding resolution and D4-inherited gap
   reporting. **OBJ-dump the gather output before Recast is written** — if the soup is wrong nothing
   downstream can be right, and this is the sub-step with no engine precedent to copy.
3. **Recast build to `rcPolyMesh`**, full assertion table, OBJ dump.
4. **`dtCreateNavMeshData` → `dtNavMesh::init` → `dtNavMeshQuery::init`**, RAII-wrapped.
5. **`findNearestPoly` → `findPath` → `findStraightPath`** between two hardcoded points. Check ADR
   30 D7a first — Epic rewrote two Detour query functions outright; take those signatures from the
   headers as well.

Expect sub-step 2 to dominate the schedule.

**Out of scope for spike 1, restated so it is not quietly absorbed:** the time-budget controller,
gait selection, the character driver, mark UI, agent wiring, pose capture, and everything in
spike 2. This ADR delivers a queryable navmesh and a polyline. Nothing that moves.

---

## Why one-way

The scoping unit (single AABB vs. corridor) is **two-way** — it is one function computing an `FBox`,
and reverting to corridors is a localised change behind the same POD interface. That is a genuine
reduction in commitment versus ADR 30, whose corridor shape leaked into its retry loop, probe and
chunking policy.

Genuinely one-way, and inherited rather than introduced here: the `Navmesh` module dependency and the
POD geometry contract (ADR 30 D1/D2). Once the gather, build and query stages are written against
`FTheatreNavTriSoup`, changing that struct touches every stage at once.

---

## Open items

1. **`Navmesh` module availability in `Theatre.exe` is not compile-verified.** Carried from ADR 30
   open item 5. It is an engine `Runtime` module rather than a plugin, so it should be
   unconditional — but per standing project convention the user owns builds, and **nothing in this
   ADR has been compiled or run.**
2. **Component enumeration.** ADR 30 open item 6 — `ue_bridge.find_stage_actor()` uses
   `EditorLevelLibrary.get_all_level_actors()`, which filters `RF_Transient` and silently misses
   every USD-spawned actor. Sub-step 5 can hardcode the stage actor; this must be fixed before
   sub-step 2 enumerates anything for real.
3. **RESOLVED 2026-08-25 — kept here so it is not reopened.** The question was whether ADR 26's
   mark-relocation scoring survives FR3's report-and-fix flow. **It does not.** Lead ruled ADR 26 dead
   for v1; see D9 for the surface consequences and brief amendment A6 for the two acceptance-criteria
   changes it forces. Not an open item.
4. **Where agent parameters come from** (D3). Deliberately unresolved in this spike, which only
   refuses to invent them. ADR 32 D6's measure-or-configure ruling is the live proposal.
5. **`XY_MARGIN`, `ZERO_HOP_EPS`, `Z_BELOW`/`Z_ABOVE`, `cs`/`ch`** are two-way tunables with the
   stated defaults. `XY_MARGIN`'s floor (`> agentRadius + 2·cs`, D1) is **not** a tunable — it is an
   assertion.

---

## Ratification checklist for the lead

1. [ ] **FR3 as stated** — kilometre-scale hops are not a v1 case, and the resulting deletion of ADR
       30 D5/D6/D7/D8/D9 is accepted.
2. [ ] **D1** — single AABB over both endpoints; over-distance fails fast into a feasibility report
       rather than growing the box.
3. [ ] **D4** — jump/off-mesh links out of spike 1. Accepts that generation is cheap, that
       `CustomNavLinkId` is a null-deref under FR1, that the real blocker is arc-vs-animation
       reconciliation, and that a wall being untraversable is correct v1 behaviour.
4. [ ] **D3** — agent parameters are required arguments with no defaults and a `bParamsMeasured`
       flag; literals-as-fallback prohibited.
5. [ ] **D7** — the OBJ dump is mandatory, not optional tooling, because no navmesh debug-render path
       is confirmed to work in `Theatre.exe`.
6. [ ] **T4** — accepts the correction to ADR 30 D3's `UBodySetup` misattribution.
7. [x] **ADR 23 and ADR 25 are retained on disk as superseded historical record**, carrying the
       evidence for FR1 and FR2 respectively. **RULED 2026-08-25 — leave them.** Banners applied; no
       deletion, no relocation, cross-references in ADR 28/30/32 stay valid.
8. [x] **D9 / ADR 26** — **RULED 2026-08-25: ADR 26 is dead for v1.** Infeasible marks are reported,
       not relocated. Accepts the three deletions from the planned surface, the narrowed meaning of
       `ResolvedLocation`, the inverted `Rationale` invariant, and brief amendment A6's two changes to
       the approved acceptance criteria.
9. [ ] **Open items 1, 2, 4, 5 acknowledged as unresolved** (item 3 is resolved), in particular that
       item 1 means this ADR claims no compile and no runtime verification of anything.

> **Ratification record:** _pending._

---

# Amendment A1 — Nav area policy and coincident-surface merge

**Status: LEAD-RATIFIED 2026-08-26.** Both decisions below were ruled by the project lead in session.
They are not proposals. They add D10 and D11 to the Decision section above and are binding on
sub-step 3.

**Why this amendment exists and did not before:** every decision in the body of this ADR was written
against zero runtime evidence — Open item 1 says so explicitly. On 2026-08-26 `GatherNavGeometry`
executed for the first time, against bb3 `sq01`. The measurements below are the first real data this
initiative has ever had, and two of them force decisions the body could not have made.

## Evidence base — first real gather, 2026-08-26

Recorded here because both decisions rest on it and it is not reproducible from the source tree.

**E1 — Foliage contributes walkable surface high above the ground.** Slope alone (44°) marks as
walkable:

| span | walkable tris | of those, >1 m above the ground band |
|---|---|---|
| `/world/sq01/fol/ficutb1` (tree) | 81 | **81** |
| `/world/sq01/fol/ficupa1` (palm) | 336 | **142** |
| `/world/sq01/prp/grocka1` (boulder) | 3443 | 0 |
| `/world/sq01/env/cliff1/clifwh` | 13 | 0 |

223 canopy triangles pass the walkable-slope test in a single ~15 m box containing two plants.
`rcFilterWalkableLowHeightSpans` removes some, but the topmost frond layer has open sky above it and
survives; beyond that the only defence is `minRegionArea`, a tuning parameter rather than a
guarantee. Once those polygons exist `dtNavMeshQuery::findNearestPoly` can snap a mark onto them.

**E2 — Triangle count is NOT the problem.** The same box gathered 17,941 triangles total. Recast
routinely processes millions. **Do not build a mesh-simplification step**; it costs asset work, does
not change what is semantically walkable, and leaves fewer still-walkable canopy triangles.

**E3 — Env collision proxies are open shells with zero downward faces.**

| span | tris | up | side | down | boundary edges |
|---|---|---|---|---|---|
| `clifwh` | 27 | 27 | 0 | **0** | 15 |
| `cliffw` | 3 | 2 | 1 | **0** | 5 |
| `tergnd` | 2 | 2 | 0 | **0** | 4 |

Not one closed solid anywhere in the set. The env collision proxies are heightfield patches —
structurally incapable of representing an overhang, bridge, cave or mezzanine.

**E4 — Winding is correct, and the old detection heuristic was wrong.** The prior guidance ("every
source group carrying `__flipped`, or none, means the winding resolution is wrong") is **retired**.
Every prim carries the same Y-up→Z-up mirror, so every component legitimately flips; 8-of-8 flipped
was a false alarm. The valid test is the **sign of the ground normal**: `tergnd` mean Nz **+0.997**,
`clifwh` +0.991 with 27/27 faces up. Use that, never the flip count.

---

## D10 — Nav area policy: `env/` and `prp/` are walkable, everything else is `RC_NULL_AREA`

Walkable surface is decided by **prim category, then slope** — never by slope alone.

| USD category | Rasterised as | Effect |
|---|---|---|
| `env/` | walkable, subject to slope | provides floor |
| `prp/` | walkable, subject to slope | provides floor |
| `fol/` | `RC_NULL_AREA` | blocks, never becomes floor |
| `chr/` and everything else | `RC_NULL_AREA` | blocks, never becomes floor |

Per-prim override: a custom USD string attribute **`theatre:navArea`**, authored via the same
mechanism as `theatre:skelRootSuffix` (`primlib.set_custom_string_attr`). Category is the default;
the attribute wins where present.

**`theatre:navArea` is the one-way door in this amendment.** Once shots author it, its name, its
value set and its meaning-when-absent are a pipeline contract that cannot be quietly changed. Ratified
as such.

### Why `prp/` is walkable — a correction to the originally proposed policy

The first proposal put `prp/` in `RC_NULL_AREA` alongside `fol/`. **The lead rejected that, correctly.**
A `RC_NULL_AREA` prop is an *obstacle*: a 30 cm rock half-buried in terrain would punch a hole in
walkable ground and force the character to path around it, which reads as wrong on screen. E1 shows
`grocka1`'s 3443 walkable triangles all sit at ground level — a rock a character should step over,
not circle. Keeping `prp/` walkable is the behaviour a director expects.

### The weakness, recorded rather than hidden

Keying policy off prim-path prefixes **will** be wrong for anything walkable authored under a
non-walkable category, and for anything unwalkable under `prp/`. That is precisely why
`theatre:navArea` exists; it is not optional polish. A build that ships the category defaults without
the override mechanism has shipped a rule with no escape hatch.

---

## D11 — Coincident-surface merge, NOT "keep the topmost span"

**The requirement, in the lead's words:** as long as surfaces overlap, the result is one continuous
navmesh even if offset from the true surface; a genuine gap appears as a hole.

**Offset is cheap here specifically because ADR 29's two-bone IK pass runs downstream** and corrects
foot placement against real geometry at bake time. The navmesh must be topologically right, not
geometrically exact. This reasoning does **not** transfer to a game navmesh.

### The rule

> Within a heightfield column, walk walkable spans top-down. Discard any span within
> `SurfaceFuseToleranceCm` of the one above it — same surface, offset. A span separated by **more**
> than the tolerance is a genuine second layer and is **KEPT**.

It is the topmost **walkable** span that competes. `RC_NULL_AREA` spans still rasterise and still
occlude, so a low canopy correctly removes the floor beneath it via `rcFilterWalkableLowHeightSpans`.
D10 and D11 compose rather than fight.

| case | result |
|---|---|
| two cliff walls (`clifwh` / `cliffw`) diverging by 20 cm | fused, continuous |
| boulder embedded in ground | fused, character steps over |
| 3 m crate under `prp/` | two layers, ground preserved, path goes around |
| walkway 3 m above ground | both preserved |
| genuine gap, no geometry | hole |

### Why not "keep the topmost walkable span, period"

That was the original proposal and **D10 breaks it.** With `prp/` walkable, a 3 m crate's top becomes
the topmost walkable span, the ground beneath it is discarded, and its near-vertical sides put it far
beyond `walkableClimb` (35 cm) from anything — leaving a **hole in the ground where the crate stands
plus an unreachable walkable island on top of it.** That is strictly worse than either policy alone,
and it fails silently as a plausible-looking wrong path. The correction is recorded because the
naive form is the one a reader will reinvent.

### `Theatre.Nav.SurfaceFuseToleranceCm` — default and ceiling are both `AgentMaxClimbCm`

An earlier argument in this initiative held that a fuse threshold was an unprincipled guess and that a
pure upper envelope avoided it. **That argument depended on `env/`-only walkability**, where E3
guarantees the input has no height. D10 makes props walkable, props have height, and the threshold
becomes load-bearing. The objection does not survive D10.

The threshold is nonetheless **not** a guess:

> Two surfaces within one step height are surfaces Recast would have connected anyway, so fusing them
> removes a seam without changing reachability. Fusing beyond one step height **does** change
> reachability.

So `AgentMaxClimbCm` is the principled *ceiling*, not merely a convenient default. Exceeding it is a
correctness change, not a tuning choice.

**Do not reuse `walkableClimb` as `flagMergeThr` by convention.** That silently makes one number serve
two jobs — "how high can the mannequin step" and "how far apart are two surfaces still the same
surface." They are separate cvars that happen to share a default.

### Mandatory diagnostic

The merge **must report the count of discarded walkable spans**, on the same reasoning as
`TrianglesCulled` in D7 — the pair is diagnostic where neither number is alone. `discarded = 0`
confirms the set really was single-valued as E3 predicts. A large count means either a set that
violates E3 or, under D10, **a tall prop eating the ground beneath it** — which is the D11 failure
mode above, caught rather than shipped.

---

## Consequences for the build order

Sub-step 3 (Recast build) gains two obligations that its entry in the Build Order section does not
mention:

1. Per-triangle area assignment from the owning `FTheatreNavSourceSpan`'s `PrimPath` **before**
   `rcRasterizeTriangles`, rather than `rcMarkWalkableTriangles` on slope alone.
2. The coincident-surface merge pass over the heightfield, plus its discarded-span counter in
   `FTheatreBakeReport`.

**Unchanged and reaffirmed:** size the Recast heightfield from the **requested box**, never from
`FTheatreNavTriSoup::WorldBounds`. Measured 2026-08-26, soup area is **5.1×** box area from ordinary
geometry — the clip test is a conservative triangle-AABB test, so a clipping triangle is kept whole
and coarse terrain drags its far vertices thousands of cm outside. The factor is unbounded; it scales
with source-triangle coarseness.

## Ratification checklist — amendment items

10. [x] **D10** — `env/` + `prp/` walkable, all else `RC_NULL_AREA`, `theatre:navArea` per-prim
        override. **RULED 2026-08-26.** Accepts `theatre:navArea` as a one-way pipeline contract and
        accepts that prefix-keyed policy needs the override to be correct.
11. [x] **D11** — coincident-surface merge with genuinely separated layers preserved;
        `SurfaceFuseToleranceCm` defaulting to and ceilinged at `AgentMaxClimbCm`; discarded-span
        count mandatory. **RULED 2026-08-26.** Accepts the correction away from "keep the topmost
        span," which D10 breaks on tall props.

## Open sub-questions this amendment does not close

1. **`theatre:navArea`'s value set is unspecified.** `walkable` / `null` at minimum; whether it also
   carries Recast area *IDs* for future cost-weighted pathing is undecided. Deciding it late is
   expensive — it is the one-way door.
2. **No `prp/` asset in the probed set is tall enough to exercise D11's second layer.** The 3 m crate
   is reasoning, not a measurement. First set containing one is the real test.
3. **`StaticMeshComponent0`, extent 1,638,400 cm (16.4 km), no resolved prim path**, present in every
   probe and dropped every time. If it is a landscape it is real ground being silently lost, and it
   has no category under D10 because it has no prim path.
