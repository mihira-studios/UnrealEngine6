# ADR 30 — Direct Recast/Detour Corridor Bake (Supersedes ADR 23)

**Status:** Proposed — awaiting lead ratification. **Genuine one-way door** on the module/dependency
shape and the geometry contract; see "Why one-way" and the ratification checklist.
**Supersedes** `23-ADR-navmesh-scoped-bake-strategy.md` **in full on mechanism** (D2, D3, D4, D5).
ADR 23's **D1 is INHERITED and strengthened** — "never bake the whole stage" survives; the scoping
unit changes from a shot AABB to a per-hop corridor. ADR 23 stays on disk as the historical record of
the wrapper-based strategy and the evidence that killed it, per this repo's rev-numbering convention
(25 → 28 → 29).
**Also amends** `22-architecture-agent-driven-procedural-animation.md` §1, §2 (rehearsal path), §3
(C++ surface), §3.2, §4, §8.4, and `26-ADR-intent-preserving-mark-relocation-scope.md` **D1 only**
(candidate-generation mechanism). ADR 26 **D2 and D3 are INHERITED verbatim** — the three-term
scoring function and the honest v1/stretch boundary are not reopened.
**Forcing ruling (project lead, 2026-08-20):** stop patching the wrapper. Bypass
`UNavigationSystemV1` / `ANavigationData` / `ANavMeshBoundsVolume` entirely and drive Recast/Detour's
own build pipeline directly. This ruling is closed — the evidence base below is recorded as evidence,
not reopened for debate.
**Context version:** UE 5.8.0, this checkout (`C:\dev\UnrealEngine`). Verification below performed
2026-08-20 against `Engine/Source/Runtime/Navmesh` and `Engine/Source/Runtime/NavigationSystem`.

---

## Evidence base (recorded, not relitigated)

A live debugging session against a real production USD shot found seven independent failure modes in
Epic's navigation wrapper, all confirmed by direct source reading and live testing:

1. `EditorLevelLibrary.get_all_level_actors()` / `EditorActorSubsystem.get_all_level_actors()` filter
   `RF_Transient` and silently miss every USD-spawned actor. Fix: `GameplayStatics.get_all_actors_of_class`.
2. `FRecastNavMeshGenerator::ExportRigidBodyTriMesh` reads complex collision **only** when
   `BodySetup.GetCollisionTraceFlag() == CTF_UseComplexAsSimple` exactly. "Has complex collision
   cooked" is not sufficient, and the flag lives on the mesh asset, not the placement.
3. `AverageLayersPerTile` — not `TilePoolSize`, because `bFixedTilePoolSize` was false — silently caps
   tile generation in dynamic-pool mode ("3 tile limit reached", with no obvious connection to the
   property that actually gates it).
4. `ANavMeshBoundsVolume` registration into `RegisteredNavBounds` fires only from `PostEditMove` /
   `PostEditChangeProperty` — editor-UI-only. A scripted `SetActorLocation`/`SetActorScale3D` is
   invisible to the nav system; it requires an explicit `NavigationSystemV1.on_navigation_bounds_updated(vol)`.
5. `"show Navigation"` is a no-op outside PIE **everywhere in the engine** — it routes only through
   `UGameViewportClient::Exec_Runtime`, which does not exist for a plain editor world. Confirmed not
   Theatre-specific: `FTheatreViewportClient` is a real `FEditorViewportClient` with no override of
   `Draw`/`CalcSceneView`, structurally capable of rendering navmesh debug geometry if the flag were
   ever actually set.
6. After fixing 1–4, and after independently confirming via a `bTraceComplex` line trace (real
   `face_index` hit, impact point matching visible terrain within 13cm) that complex collision was
   genuinely cooked and correct, `UNavigationSystemV1::FindPathToLocationSynchronously` between two
   points 2m apart with zero obstacles still returned `IsValid: False`.
7. Re-running the identical fix sequence in a fresh session produced a new and more severe failure —
   `ConstructTiledNavMesh: Failed to create navmesh of size 0` on the freshly auto-spawned
   `RecastNavMesh-Default` — and after recovering from that, a repeat of the exact steps that had
   earlier produced a real `0.41s` build instead produced `0.00s` (no tile processing) and a still-invalid
   pathfind. **Same inputs, same fixes, different outcome across sessions.**

**What this ADR claims, and what it deliberately does not claim.** Failure modes 1–5 are wrapper
defects that this pivot **deletes outright** — there is no bounds volume to register, no tile pool to
cap, no actor enumeration, no show-flag to set. Failure mode 2 is deleted for a subtler reason worth
stating: the trace-flag gate lives in Epic's *exporter*, not in the data. Owning the gather step lets
Theatre read `BodySetup`'s tri-mesh regardless of `CollisionTraceFlag`, because that flag governs
which representation the *physics query* path uses, not whether the data exists.

Failure modes **6 and 7 were never root-caused**, and this ADR does not pretend the pivot fixes them.
Owning the pipeline does not guarantee Recast produces a valid mesh from the same geometry that
defeated the wrapper. What it buys is **observability**: the input becomes a serialisable triangle
soup we hold in our own buffers, and every intermediate (walkable-triangle fraction, span count,
region count, contour count, poly/vertex counts, `dtStatus`) becomes a value we can log, assert on,
and diff between runs. A repeat of #6 or #7 becomes diagnosable in one bake instead of a session.
**That — not bug avoidance — is the load-bearing argument for the pivot, and D10 below is what makes
it real.** If D10 is dropped as "extra logging we can add later," this ADR's main benefit is lost.

---

## Verification performed this session

Every claim in the decision section that depends on engine source was checked directly. Results:

1. **The `Navmesh` module exists and is genuinely engine-free.**
   `Engine/Source/Runtime/Navmesh/Navmesh.Build.cs:9` — `PrivateDependencyModuleNames.AddRange(new string[] { "Core" });`
   That is the module's **entire** dependency list, and `Core` is **private**, so the module's public
   headers do not even expose `Core`. No `bUseRTTI`, no `bEnableExceptions`. Recast/Detour headers are
   therefore materially cheaper to include than the pxr headers that forced `bUseRTTI = true` on
   `TheatreUsdOutlinerViewModels`.
   *(A repo-search pass this session initially reported "there is no separate Navmesh module; the
   Recast generator lives inside NavigationSystem." That is **wrong** — it searched only the plugin
   tree. Recorded here because the mistake is an easy one and the whole ADR rests on the opposite
   fact.)*

2. **Header layout and include prefixes** (all under `Navmesh/Public/`):
   `Recast/Recast.h`, `Recast/RecastAlloc.h`, `Recast/RecastLargeWorldCoordinates.h`,
   `Detour/DetourNavMesh.h`, `Detour/DetourNavMeshBuilder.h`, `Detour/DetourNavMeshQuery.h`,
   `Detour/DetourCommon.h`, `Detour/DetourStatus.h`, `Detour/DetourAlloc.h`,
   `Detour/DetourLargeWorldCoordinates.h`. Also present and NOT needed by this design:
   `DetourCrowd/*`, `DetourTileCache/*`, `DebugUtils/*`, `Detour/DetourNavLinkBuilder.h`.

3. **`rcReal` is `double` in this tree, not `float`.**
   `Navmesh/Public/Recast/RecastLargeWorldCoordinates.h:8-18` —
   `#define RC_LARGE_WORLD_COORDINATES_DISABLED 0` … `typedef double rcReal;`
   This **resolves the large-world-precision concern outright**: a 4km × 6km × 500m set needs no
   origin rebasing, no `FVector3f` narrowing, no precision budget. It is also direct, concrete
   evidence for the "do not vendor an independent Recast copy" part of the ruling — upstream Recast is
   `float`; vendoring would silently lose this.

4. **The Unreal→Recast basis change, exactly.**
   `NavigationSystem/Private/NavMesh/RecastHelpers.cpp:5-8` —
   `Unreal2RecastPoint(P) = FVector(-P[0], P[2], -P[1])`; inverse at `:32-45`,
   `Recast2UnrealPoint(P) = FVector(-P[0], -P[2], P[1])`. Matrix form at `:26-30`:
   `FMatrix(FVector(-1,0,0), FVector(0,0,-1), FVector(0,1,0), ZeroVector)`.
   **Determinant is −1** — this is a handedness flip, not a pure rotation.
   Two consequences, both silent-failure traps:
   - **Bounds cannot be transformed component-wise.** `Unreal2RecastBox` (`:20-24`) does
     `FBox(Points, 2)` on the two transformed corners precisely to re-derive min/max, because the axis
     sign flips scramble them. Transforming `Min`→`Min` and `Max`→`Max` produces an inverted box that
     rasterises nothing.
   - **Triangle winding must be reconsidered per geometry source** (see 5).

5. **Winding is the single highest silent-failure risk, and the correct rule is now pinned.**
   `rcMarkWalkableTrianglesCos` is what decides walkability
   (`NavigationSystem/Private/NavMesh/RecastNavMeshGenerator.cpp:2439`) — it takes the triangle's
   face normal and tests its Recast-Y component against a slope cosine. Get the winding wrong and the
   normal inverts, **nothing is marked walkable, and the build "succeeds" with zero tiles** — which is
   exactly the observed shape of failure mode 7's `0.00s` build. Epic uses **two different index
   orders in two different exporters**:
   - `RecastNavMeshGenerator.cpp:417` — `IndexOrder[3] = { bFlipCullMode ? 0 : 2, 1, bFlipCullMode ? 2 : 0 }`
     → non-mirrored source gets `{2,1,0}`, i.e. **reversed**.
   - `RecastNavMeshGenerator.cpp:717` — `IndexOrder[3] = { bFlipCullMode ? 2 : 0, 1, bFlipCullMode ? 0 : 2 }`
     → non-mirrored source gets `{0,1,2}`, i.e. **not reversed**.
   - `RecastNavMeshGenerator.cpp:2995-3008` flips indices **only** when
     `LocalToWorld.GetDeterminant() < 0` — because by that point the coords are already in Recast
     space (`:2987` comment: *"collision cache stores coordinates in recast space"*).

   **The rule for Theatre's case is settled, not empirical.** We hold UE-world-space triangles, which
   is exactly the input `TransformVertexSoupToRecast` handles
   (`RecastNavMeshGenerator.cpp:1078-1102`): it converts each vertex with `Unreal2RecastPoint` and
   emits indices `(2, 1, 0)` — **reversed, unconditionally** — for the basis flip. On top of that,
   `:2997` applies a second reversal when the source's `LocalToWorld.GetDeterminant() < 0`. So:

   > **`reverse := true;  if (ComponentTransform.GetDeterminant() < 0) reverse := !reverse`**

   The two disagreeing `IndexOrder` sites at `:417` and `:717` are not evidence of engine confusion —
   they consume source buffers whose own winding conventions differ, and neither is our input shape.
   D10's walkable-fraction assertion stays, but as a **safety net on a known rule** rather than the
   primary means of discovering it.

6. **All Detour query entry points this design needs exist**, in
   `Navmesh/Public/Detour/DetourNavMeshQuery.h`, all `NAVMESH_API` and all taking `dtReal`:
   `findNearestPoly` (`:505`), `findNearestPoly2D` (`:518`), `findStraightPath` (`:389`),
   `findPolysAroundCircle` (`:456`), `findLocalNeighbourhood` (`:558`),
   `findRandomPointAroundCircle` (`:661`).

7. **The hard single-tile limit is vertex count, not spatial extent.**
   `Navmesh/Private/Detour/DetourNavMeshBuilder.cpp:300-307` —
   `if (params->nvp > DT_VERTS_PER_POLYGON) return false;` and
   `if (params->vertCount >= 0xffff) return false;`
   Mesh vertices are stored as **tile-local `unsigned short` offsets from `params->bmin`** in cs/ch
   units (`:626` comment), so the *spatial* limit is `65535 × cs`: at cs = 19cm that is **12.4 km**,
   comfortably beyond the 4km × 6km set. The **65534-vertex** ceiling is the real constraint, and it
   is what D6's coarsen-then-chunk guard exists to respect.

8. **Engine defaults, for parameter grounding — and the C++ member defaults are NOT the effective
   ones.** `NavigationSystem/Public/NavMesh/RecastNavMesh.h:559,563,567` — `FNavMeshResolutionParam`
   declares `CellSize = 25.f`, `CellHeight = 10.f`, `AgentMaxStepHeight = 35.f`. **`BaseEngine.ini:3053-3059`
   overrides `CellSize` to 19 for resolutions 1–2 (38 for resolution 0), and sets `AgentRadius = 34`,
   `AgentHeight = 144`.** The shipped, effective cell size is therefore **19 cm**, not 25 — this ADR's
   `CS_FINE` follows the config, not the header. `RecastNavMesh.cpp:85-91` clamps cell size to
   `[1.0, 1024.0]`.

9. **`Navmesh` publishes `PublicDefinitions` that alter Detour struct layout.**
   `Navmesh.Build.cs:12-28` defines `WITH_NAVMESH_SEGMENT_LINKS` and `WITH_NAVMESH_CLUSTER_LINKS`
   (0 or 1) from `Target.bCompileNavmeshSegmentLinks` / `bCompileNavmeshClusterLinks`, and those
   symbols are `#if`-branched inside `DetourNavMeshBuilder.cpp:409-417` and the Detour headers.
   **Consequence, load-bearing:** the headers must be reached via a real module dependency on
   `Navmesh`, which propagates those definitions. Adding the include path by hand (or vendoring)
   compiles fine and produces a **silent struct-layout mismatch** — memory corruption, not a build
   error. This is independent, concrete support for the "depend on the engine's module" half of the
   ruling.

10. **Theatre-side reality check** (verified this session against
    `Engine/Plugins/Theatre/Source` and `C:\dev\python\theatre_py`):
    - `Theatre.Build.cs:60` already carries `"NavigationSystem"` privately; `TheatreEditor` carries
      `NavigationSystem` + `AIModule`. **No** module carries `PhysicsCore`, `Chaos`, `GeometryCore`, or
      `Navmesh`.
    - The plugin has **10** `.Build.cs` modules, not the 8 in CLAUDE.md — `TheatreMeshTranslator` and
      `TheatreCameraConsole` are undocumented. (Ticket-worthy CLAUDE.md drift, noted not fixed here.)
    - **There is no existing triangle-extraction pattern anywhere in the plugin.** The only hit across
      `UStaticMeshComponent`/`BodySetup`/`AggGeom`/`GetPhysicsTriMeshData`/`LODResources` is
      `TheatreMeshTranslator/Private/TheatreGeomMeshTranslator.cpp:276-284`, an *emptiness guard*
      (`RenderData->LODResources[0].GetNumTriangles() > 0`) used to avoid memoising an empty mesh.
      This corrects a premise in the pivot brief: geometry gathering is **new code either way**, not
      a reuse of established extraction patterns.
    - Prim → live component is uniformly `AUsdStageActor::GetGeneratedComponent(PrimPath)`, reached
      via `TActorIterator<AUsdStageActor>` or `IUsdStageModule::GetUsdStageActor(World)`.
    - **Theatre authors zero collision settings.** Zero matches for `CollisionTraceFlag`,
      `CTF_UseComplexAsSimple`, `SetCollisionEnabled`, `UsdPhysics` across the plugin C++ **and** all
      of `theatre_py`. Whatever collision the source `UStaticMesh` carries is what a live actor
      presents at bake time.
    - `theatre_py/python/utils/ue_bridge.py:8-16` `find_stage_actor()` **still uses the broken
      `EditorLevelLibrary.get_all_level_actors()` API** — failure mode 1, live, in a shared helper.
      `querylib/get_current_usd_stage.py:23-24` was already fixed to
      `GameplayStatics.get_all_actors_of_class` with the old call left commented out. Fixing
      `ue_bridge` is a prerequisite for this feature and a standalone bug fix regardless of it.

---

## Decision

### D1 — Own the Recast/Detour pipeline; depend on the engine's `Navmesh` module

Theatre calls Recast/Detour's free functions and POD structs directly:
`rcCreateHeightfield` → `rcMarkWalkableTriangles*` → `rcRasterizeTriangles` → the three
`rcFilter*` passes → `rcBuildCompactHeightfield` → `rcErodeWalkableArea` → `rcBuildDistanceField` →
`rcBuildRegions` → `rcBuildContours` → `rcBuildPolyMesh` → `rcBuildPolyMeshDetail` →
`dtCreateNavMeshData` → `dtNavMesh::init` → `dtNavMeshQuery::init` → `findNearestPoly` / `findPath` /
`findStraightPath`. `Engine/Source/Runtime/Navmesh/RecastDemo/Source.zip` (confirmed present, 1,112,823 bytes, not
compiled) → `Sample_SoloMesh.cpp` (`handleBuild()`) is the reference template for the **call sequence
and ordering only**.

**The sample will not compile verbatim against this tree.** Epic has added parameters across
`rcCreateHeightfield`, `rcRasterizeTriangles`, `rcFilterLedgeSpans` (extra `neighborSlopeFilterMode`,
`maxStepFromWalkableSlope`, `ch`) and `rcConfig` (extra `maxStepFromWalkableSlope`,
`simplificationElevationRatio`, `regionPartitioning`, `regionChunkSize`), and has **rewritten** two
Detour query functions outright (D7a). **Every signature must be taken from `Navmesh/Public/`
headers — never from the sample, and never from upstream Recast/Detour documentation.**

`UNavigationSystemV1`, `ANavigationData`, `ARecastNavMesh`, and `ANavMeshBoundsVolume` are **not used
by this feature at all**. No bounds volumes are spawned, moved, or registered.

**Dependency:** `Theatre.Build.cs` gains `"Navmesh"` in `PrivateDependencyModuleNames`. Private, so no
consumer of `Theatre` inherits it. **Not** vendored — verification items 3 and 9 are the reasons:
vendoring loses Epic's `rcReal = double` LWC conversion and manufactures a
`WITH_NAVMESH_*_LINKS` ABI hazard that does not need to exist.

### D2 — No new C++ module; Recast confined to `Private/`, mirroring the pxr discipline

Consistent with ADR 22 §3 (no new module) and with the plugin's existing containment pattern for
`pxr::` in `TheatreUsdOutlinerViewModels/Private/`:

```
Source/Theatre/Public/Blocking/TheatreNavTypes.h        POD only — FTheatreNavTriSoup, FTheatreCorridor,
                                                        FTheatreNavAgentParams, FTheatreHopSolveResult,
                                                        FTheatreBakeReport. Zero Recast includes.
Source/Theatre/Public/Blocking/TheatreNavSolver.h        FTheatreNavSolver facade. Opaque TUniquePtr impl.
                                                        Zero Recast includes.
Source/Theatre/Private/Blocking/TheatreRecastBuild.cpp   ALL Recast/Detour includes. Free functions over
                                                        POD ONLY — no UWorld, AActor, UObject, FTransform-
                                                        of-a-component. Unit-testable with no editor world.
Source/Theatre/Private/Blocking/TheatreNavGeometry.cpp   Component/BodySetup → FTheatreNavTriSoup.
                                                        Game-thread only. No Recast includes.
Source/Theatre/Private/Blocking/TheatreNavSolver.cpp     Corridor loop, failure taxonomy, retry policy.
```

The POD boundary is not stylistic. It is what makes the Recast phase (a) unit-testable without an
editor world, (b) trivially movable off the game thread later per D11, and (c) the same shape as
`Sample_SoloMesh.cpp`, so the reference template maps onto it line for line.

**Lifetime wrapper — explicitly NOT a UObject.** `FTheatreNavMeshHandle` is a move-only, non-copyable
RAII holder for `dtNavMesh*` + `dtNavMeshQuery*`, freeing via `dtFreeNavMesh`/`dtFreeNavMeshQuery` in
its destructor. These are plain C++ allocations with no GC entanglement whatsoever — materially
simpler than the raw-`UObject`-pointer situation this plugin has already accepted as an outlier in
`TheatreCameraTake`. Do not "improve" this into a UObject; there is nothing for the GC to do, the
object's lifetime is a single hop's scope, and making it a UObject would reintroduce exactly the
ownership question the pivot removes.

### D3 — Geometry gathering: live components, `BodySetup` first, with a reported-gap policy

**Source (confirms the recommended option, for a sharper reason than "simpler"):** gather from the
already-instantiated components in the persistent editor world, reached by
`AUsdStageActor::GetGeneratedComponent(PrimPath)` over the corridor's overlapping prims. Reading
USD collision data directly in Python was rejected — not because a pxr precedent is absent
(`TheatreGeomMeshTranslator.cpp:212-216` already reads `physics:collisionEnabled` and
`UsdUtils::GetCollisionApproximationType` for cache keys) but because it would require
reimplementing USD→UE transform composition, unit conversion, instancing, and the stock importer's
collision-approximation semantics — four chances to be silently, plausibly wrong about geometry that
determines whether a character walks through a cliff. The live components are the *already-resolved
answer* to all four. Note honestly that this is **new code either way** (verification item 10); the
"reuse existing extraction patterns" premise does not hold.

**Per-component gather order:**

1. `UBodySetup::GetPhysicsTriMeshData(FTriMeshCollisionData*, /*bInUseAllTriData=*/true)` — complex
   collision triangles, **read regardless of `CollisionTraceFlag`**. This is what deletes failure
   mode 2: the flag governs which representation physics *queries* use, not whether the data exists.
2. Else tessellate `UBodySetup::AggGeom` simple primitives (`FKBoxElem`, `FKSphereElem`,
   `FKSphylElem`, `FKConvexElem`) into triangles, the same way `RecastNavMeshGenerator.cpp:4862,4935,5021`
   does for the engine's own exporter.
3. Else — no collision of any kind — apply the **bounded conservative fallback** in D4.

All triangles are transformed by the component's `GetComponentTransform()` into UE world space, then
converted to Recast space at the single conversion point in `TheatreRecastBuild.cpp`.

### D4 — Uncollided geometry becomes a REPORTED gap, not a silent one (overturns ADR 22 §8.4 — RATIFIED 2026-08-21)

ADR 22 §8.4 and brief §Risks currently ratify **silent** exclusion of uncollided geometry as
acceptable for a filmmaking tool, on the basis that collision-proxy coverage across the asset library
is "most, not all." Verification item 10 shows Theatre controls none of it. This ADR proposes to
change the policy, and flags the change rather than making it quietly:

- **Every component whose geometry could not be gathered is listed in `FTheatreBakeReport`** with its
  prim path and the reason. A solve that succeeded over a corridor containing ungathered geometry is
  reported as `SOLVED_WITH_GAPS`, never a clean `SOLVED`. The list surfaces to the human through the
  same `clarification_needed` channel D9 uses.
- **Small uncollided components get a conservative box obstacle**: if the component's world bounds
  have max extent ≤ `OBB_FALLBACK_MAX_EXTENT` (default 500 cm), tessellate the oriented bounds into
  12 triangles and rasterise them as an obstacle. 12 triangles regardless of source complexity.
- **Large uncollided components are NOT boxed** — they are skipped and reported. A cliff's bounding
  box would cover the walkable valley floor and make everything unreachable; over-blocking at that
  scale is worse than under-blocking. Above the threshold, the honest output is "this asset is
  missing collision," addressed by fixing the asset.

**Rationale for the polarity:** for a filmmaking tool, a character visibly walking through a rock is
a product failure a director will reject, whereas a reported "I could not route this, here is why" is
a normal negotiation the design already handles (D9). Under-blocking fails invisibly; over-blocking
fails into a mechanism that already exists. **Ratified by the lead 2026-08-21 — this policy inversion
is accepted.**

### D5 — Corridor scoping replaces aggregate-AABB scoping

The bake unit is **one hop for one character** — mark *i* → mark *i+1* — not a shot, not a set. A
corridor is built, queried, and **discarded**; the next hop builds a fresh one. There is no cache, no
dirty-flag lifecycle, no registration, and no persistent nav data. ADR 23's D4 per-shot cache is
therefore not merely superseded but **unnecessary**: the thing it cached does not exist.

This is the direct answer to the driving scenario — characters kilometres apart converging on a
~100 sq ft point in a 4km × 6km × 500m set, reused across many scenes so no hero area can be
predefined. An aggregate AABB over that is nearly the whole set. A corridor is a few hundred metres
of ground.

**Corridor geometry.** Given a route polyline `R = [P0 … Pn]` (initially just `[A, B]`):
- Horizontal axis per segment `u_k = normalise(horizontal(P_{k+1} − P_k))`; lateral `v_k = u_k` rotated
  +90° about world Z.
- Per-segment oriented box: `±W_right/W_left` along `v_k` (tracked **independently** — expansion is
  asymmetric), extended `±E` along `u_k` beyond the segment ends so joints overlap and endpoints are
  never on the rasterisation boundary, where `E ≥ agentRadius + 2·cs`.
- Vertical: `[min_k(P_k.Z) − D_BELOW, max_k(P_k.Z) + D_ABOVE]`.
- The rasterisation AABB is the union of the segment boxes; triangles are gathered against that AABB
  and clipped by `rcRasterizeTriangles`' own bounds arguments.

**The corridor boundary is not neutral — this must be designed for, not discovered.** Outside the
heightfield nothing is rasterised, so `rcFilterLedgeSpans` sees missing neighbours and marks the
outermost ring of spans unwalkable; `rcErodeWalkableArea` then erodes a further
`ceil(agentRadius/cs)` cells inward. **Usable walkable half-width is therefore
`W − agentRadius − 2·cs`, not `W`.** At the defaults (W=400, agentRadius=34, cs=19) that is 328 cm per
side — a 6.6 m walkable band inside an 8 m corridor. `W_MIN` is floored at
`agentRadius + 4·cs` precisely so a corridor can never be built that erodes to nothing and reports a
false "unreachable."

**Agent parameters are read, never invented.** `agentRadius`, `agentHeight`, `maxClimb`, and
`maxSlope` come from the rehearsal proxy's capsule component and its `UMoverComponent` step-up
configuration. The engine defaults in verification item 8 are fallbacks used **only** if the proxy is
unavailable, and using a fallback is recorded in `FTheatreBakeReport`. The one parameter that
determines whether the solved path is physically walkable by the actual character must not be a
magic number in this ADR.

### D6 — Vertex-budget guard: coarsen, then chunk, never silently truncate

Per verification item 7, `dtCreateNavMeshData` rejects `vertCount >= 0xffff`. After
`rcBuildPolyMesh`, if `nverts > MAX_TILE_VERTS` (default 60000, a deliberate margin under 65534) or
`dtCreateNavMeshData` returns false:

1. Double `cs` (and `ch`) and rebuild, up to `CS_COARSEN_STEPS` (default 2) times.
2. If still over budget, the corridor is too long for one tile — hand it to D7's chunking path.
3. Only then fail, with the actual poly/vertex counts in the report.

A build that silently proceeds with a partial mesh is prohibited; `dtCreateNavMeshData` returning
false is a hard error, never a warning.

One upstream limit to know before tuning detail-mesh parameters: `dtNavMeshCreateParams::detailTris`
is `unsigned char`, capping each detail sub-mesh at 256 vertices, so `detailSampleDist` /
`detailSampleMaxError` must stay conservative. The detail mesh is optional in Detour (`detailMeshes`
may be null, at the cost of coarser path Z), but v1 builds it: blocking places a character's feet, and
poly-plane-interpolated Z is a visible error on sloped ground.

### D7 — Hop-length tiers and the expand-on-failure algorithm, specified

Three tiers, one loop. Long hops are the *primary* case in the driving scenario, not an edge case, so
the long path is designed here rather than deferred.

- **Tier 0 — zero-length hop.** `horizontal_distance(A, B) < ZERO_HOP_EPS` (default 25 cm): the
  character is already at its destination. **No corridor is built, no navmesh, no query, no Recast
  call at all.** Emit a zero-length hop with `ResolvedLocation = MarkLocation`, `bSolved = true`.
  Action-only / stationary characters cost nothing. (Note the interaction with `SNAP_EXTENT`: a
  stationary character is never snapped to the navmesh, so a stationary mark can never fail for being
  off-mesh. This is intentional — a character standing on a prop that has no collision is a valid
  blocking choice, not a pathing error.)
- **Tier 1 — short hop**, `≤ L_SPLIT` (default 5000 cm): start the loop with the straight-line route.
- **Tier 2 — long hop**, `> L_SPLIT`: **skip the straight-line attempt entirely and enter at
  `REROUTE`.** A 4 km corridor cannot be single-tiled at character-scale `cs` (the aspect ratio is the
  problem: a fixed cell budget on the long axis forces `cs` so coarse that the short axis erodes to
  nothing), so the coarse route must shape the corridor before any fine build is attempted.

```
solve_hop(A, B, agent):

  if horizontal_dist(A, B) < ZERO_HOP_EPS:
      return SOLVED_ZERO_LENGTH                     # Tier 0 — no Recast, no navmesh

  route      = [A, B]
  W_left     = W_right = W0
  cs         = CS_FINE
  node_pool  = NODE_POOL_INIT
  attempt    = 0

  if horizontal_dist(A, B) > L_SPLIT:               # Tier 2 enters here
      goto REROUTE

  BUILD:
  while attempt <= N_WIDEN:
      corridor = corridor_along(route, W_left, W_right, D_BELOW, D_ABOVE)
      tris     = gather(corridor)                   # D3/D4, game thread
      if tris.walkable_candidate_count == 0:
          return FAIL(NO_GEOMETRY_IN_CORRIDOR, corridor, tris.skipped)

      mesh = recast_build(tris, corridor, cs, agent) # D1; D6 guard inside; D10 asserts inside
      if mesh.failed_vertex_budget:  goto REROUTE    # D6 step 2
      if mesh.failed_other:          return FAIL(BUILD_FAILED, mesh.diagnostics)

      refA = findNearestPoly(A, SNAP_EXTENT)
      refB = findNearestPoly(B, SNAP_EXTENT)
      if !refA or !refB:
          return FAIL(MARK_NOT_ON_NAVMESH, which_end, snap_extent_used)
          # NOT a width problem. Widening never fixes it. Route to ADR 26 relocation.

      st, polys = findPath(refA, refB, A, B, COST_LIMIT_UNBOUNDED, node_pool)   # D7a

      if st & DT_OUT_OF_NODES:
          # A query-BUDGET failure, not a geometry failure. Widening makes it WORSE.
          if node_pool < NODE_POOL_MAX:
              node_pool *= 4;  continue              # does NOT consume a widen attempt
          return FAIL(QUERY_BUDGET_EXHAUSTED, node_pool)

      straight = findStraightPath(A, B, polys)

      if st & DT_PARTIAL_RESULT:
          if attempt < N_WIDEN: widen(BOTH); attempt++; continue
          goto REROUTE

      press = lateral_pressure(straight, route, W_left, W_right, agent, cs)
      if press.side != NONE:
          if attempt < N_WIDEN: widen(press.side); attempt++; continue
          goto REROUTE

      return SOLVED(straight, FTheatreBakeReport{...})

  REROUTE:
      coarse = coarse_probe(A, B, agent)             # D8 — optimistic, zero-erosion, CS_COARSE
      if coarse.unreachable:
          return ENSEMBLE_FAILURE_PATH(A, B, coarse) # D9
      route   = simplify(coarse.path)
      W_left  = W_right = W0
      cs      = CS_FINE
      attempt = 0
      if polyline_length(route) > L_SPLIT:
          return solve_chained(route, agent)         # split at ≤ L_SPLIT, chain sub-solves
      if already_rerouted:
          return FAIL(HOP_UNSOLVED, full_attempt_log)
      already_rerouted = true
      goto BUILD
```

**Failure taxonomy — the point of the whole listing.** "Expand and retry" hides five distinct
failures with three distinct remedies. Conflating them is how a diagnosable problem becomes a
mysterious one:

| Symptom | Real cause | Remedy | Widening would… |
|---|---|---|---|
| `findNearestPoly` fails at an endpoint | mark in the air / inside geometry / on too-steep a face / no collision under it | report `MARK_NOT_ON_NAVMESH`, hand to ADR 26 relocation | never help |
| `DT_PARTIAL_RESULT` | true route leaves the corridor, **or** genuine disconnection | widen → reroute → D9 | help, or be futile |
| `DT_OUT_OF_NODES` | query node budget too small | grow node pool ×4 | **make it worse** |
| `DT_PARTIAL_RESULT` under a finite `costLimit` | cost budget, not topology (D7a) | pin `costLimit` unbounded | be futile and actively misleading |
| path presses the corridor edge | corridor too narrow on one side | widen with directional bias | help |
| poly-mesh empty / `dtCreateNavMeshData` false | build-side limit | coarsen `cs`, then chunk (D6) | be irrelevant |

**Edge-pressure detection, concretely.** For each `findStraightPath` point `P`, take the nearest
route segment `k` and compute signed lateral offset `d = dot(P − P_k, v_k)`. Let
`usable_left = W_left − agentRadius − 2·cs` and likewise right. The path *presses* when
`d > usable_right − CONTACT_MARGIN` (right side) or `d < −(usable_left − CONTACT_MARGIN)` (left).
Bias = the side of the largest violation; if both sides violate (a snaking path), widen both.

**Expansion is asymmetric and geometric.** Only the pressed side grows:
`W_side ← min(W_side × K_EXPAND, W_MAX)`. `K_EXPAND = 2.0`, not 1.5 — every retry pays a full
gather + rasterise + build, so a small factor wastes attempts on a lever that is cheap to overshoot.
`N_WIDEN = 3` from `W0 = 400` reaches 3200 cm on one side; past roughly 30 m the "corridor" premise is
void and the correct move is re-routing, not more widening. Directional bias exists because the
common real case — a boulder on one side of the line — needs width on exactly one side, and widening
both doubles rasterisation cost for nothing.

### D7a — Epic's Detour query API differs from upstream; two traps

`dtNavMeshQuery::findPath` and `findStraightPath` are **rewritten** in this tree, not merely extended
(`Navmesh/Public/Detour/DetourNavMeshQuery.h`; `findStraightPath` at `:389`). Both return results
through a self-growing `dtQueryResult&` instead of caller-sized arrays, and `findPath` gained a
`costLimit`:

```cpp
dtStatus findPath(dtPolyRef startRef, dtPolyRef endRef,
                  const dtReal* startPos, const dtReal* endPos,
                  const dtReal costLimit, const dtQueryFilter* filter,
                  dtQueryResult& result, dtReal* totalCost) const;
```

Two consequences for D7's loop:

1. **`DT_BUFFER_TOO_SMALL` is unreachable — it is a dead branch.** There is no `maxPath`/`pathCount`
   pair to undersize. D7's budget branch handles `DT_OUT_OF_NODES` only, remedied by growing the
   `maxNodes` argument to `dtNavMeshQuery::init(nav, maxNodes, linkFilter)`.
2. **`costLimit` is a silent-truncation trap and MUST be pinned.** It has no default. Any finite value
   makes a long hop return a *partial* path indistinguishable from a genuine topology failure — which
   would send D7 into pointless widening and then into D9's human negotiation over what is purely a
   budget artefact. UE's own unbounded query passes `TNumericLimits<FVector::FReal>::Max()`
   (`PImplRecastNavMesh.cpp:1420`); Theatre does the same, and the value is listed as **non-tunable**
   in the parameter table. **Cost budgeting is explicitly not a feature of this design.** If it is ever
   wanted it needs its own failure class in D7's taxonomy, because "too expensive" and "unreachable"
   are not the same answer to give a director.

Two further differences, both convenient rather than hazardous: `findNearestPoly` (`:505`) takes an
optional `referencePt` that biases nearest-poly selection — a candidate mitigation for the multi-level
snap hazard in Open Item 2 — and `rcRasterizeTriangles` has an overload taking a flat triangle soup
with no index buffer, which matches the shape D3's gather naturally produces.

### D8 — The coarse probe: optimistic on purpose, and it does double duty

`coarse_probe` builds a single navmesh over the hop's AABB (expanded by `D_BELOW`/`D_ABOVE`) at
`CS_COARSE` (default 150 cm) / `CH_COARSE` (25 cm), **with erosion disabled**
(`walkableRadius = 0`, i.e. `rcErodeWalkableArea` skipped).

**The polarity is deliberate and load-bearing.** At `cs = 150` a 34 cm agent radius would erode a
full cell (1.5 m per side), silently closing every gap under ~3 m and producing **false
"unreachable"** verdicts — which would spuriously trigger D9's human-negotiation path and teach the
director to distrust it. So: **coarse says "maybe," fine says "yes/no."** Coarse false-positives are
caught by the fine pass at no cost beyond one wasted build. Coarse false-negatives, with erosion off,
mean genuinely disconnected geometry — which is exactly the signal D9 needs. Never invert this; a
conservative coarse pass gates a permissive fine pass and the whole thing silently under-reports
reachable routes.

The coarse mesh is retained for the duration of the hop because D9 queries it.

### D9 — Ensemble atomicity, bidirectional reachability, and the proposed intermediary waypoint

**D9a — Two-phase solve/commit (amends ADR 22 §3.2, which writes per-leg).** `solve_blocking_take`
solves **every hop of every character into a transient plan** and writes **nothing** until all
succeed. On any character's failure: no `FTheatreMarkSection` solve fields are written, no USD is
touched, no partial bake exists. The take's sections are left in their pre-solve state.

This is not a silent failure and does not weaken ADR 22's structural "never silently succeed or fail"
guarantee: the failure is reported through the `clarification_needed` channel with **per-character,
per-hop diagnostics** — which hop, which failure class from D7's taxonomy, the corridor widths tried,
the skipped-geometry list from D4. What changes versus ADR 22 §3.2 is only that the diagnosis arrives
as a report rather than as half-written section data, because a partially-solved multi-character take
is worse than an unsolved one: the director cannot tell which characters they can trust.

**D9b — Bidirectional reachability, before declaring failure.** When D8's coarse probe reports
unreachable, do not fail yet. On the coarse mesh:

- `findPolysAroundCircle(refA, A, R_PROBE, …)` → poly set `S_A` with costs.
- `findPolysAroundCircle(refB, B, R_PROBE, …)` → poly set `S_B` with costs.
- `R_PROBE = min(1.5 × straight_line_distance(A, B), R_PROBE_MAX)` (default cap 50000 cm).

Then:

- **`S_A ∩ S_B ≠ ∅`** → the hop **is** reachable and the earlier failure was a corridor or build
  artefact, not a topology fact. Take the lowest-combined-cost common poly as an explicit
  intermediary, re-route through it, and retry the fine pass. **No human is involved** — this is a
  routing correction, not a change to the director's intent, and asking about it would be noise.
- **`S_A ∩ S_B = ∅`** → genuinely disconnected at coarse resolution with erosion off. Take the
  frontier polys of each set, find the minimum-distance frontier pair, and generate candidate
  waypoints from poly centres near that gap on both frontiers. Score them (D9c), then **propose the
  best to the human and stop. Never auto-apply.**
- **No candidate pair within `GAP_MAX`** → fail with both frontier points, so the human can see
  precisely where the world is severed. **The report must name the most likely cause explicitly:
  missing collision on the geometry between them** (D4's skipped list for that region is attached).
  In a set where Theatre controls no collision settings, "no route exists" is far more often an asset
  defect than a level-design fact, and the diagnostic should say so instead of letting a director
  conclude their staging is impossible.

**D9c — Scoring an intermediary waypoint extends ADR 26 rather than reusing it as-is.** ADR 26 D2
scores *relocations of a declared mark*, using that mark's own `DesiredFacing` and `TargetPrimPath`.
An intermediary waypoint has **neither** — it is a routing artefact the director never authored — so
"use ADR 26's logic" would be hand-waving over a function whose inputs do not exist. The adaptation,
stated explicitly:

```python
# theatre_py/python/blocklib/score_intermediary_waypoints.py
# Reuses ADR 26 D2's term implementations. Inputs and weights differ, deliberately.
score = - w_progress  * normalised_distance(candidate, destination_mark)
        - w_reachcost * normalised_cost_from(candidate, S_A)          # free: already computed by D9b
        + w_facing    * facing_alignment(candidate, destination_mark.DesiredFacing)
        + w_target    * target_proximity_and_los(candidate, destination_mark.TargetPrimPath)
```

- The distance term is measured to the **destination**, not to the original mark — a routing waypoint
  should make progress, not stay close to where the character started.
- `w_reachcost` is a new term, free from D9b's Dijkstra costs, preferring waypoints that are cheap to
  reach from `A`.
- Facing/target terms are **inherited from the destination mark** so a waypoint cannot force the
  character to face away from where it is going.
- Default weights, **deliberately inverting ADR 26's intent-dominant balance**:
  `w_progress = 0.4, w_reachcost = 0.3, w_facing = 0.2, w_target = 0.1`. Rationale: relocating a
  *destination* changes what the shot means, so intent must dominate; inserting a *waypoint* changes
  only the route, so geometry should dominate. Two-way door — retune freely once real data exists.
- The component breakdown is surfaced verbatim in the proposal, per ADR 26's interpretability
  requirement.

### D10 — Mandatory build-stage assertions and the bake report (do not defer this)

Per the evidence-base note, observability *is* the pivot's benefit. Every bake records, and returns in
`FTheatreBakeReport`: triangles gathered, components gathered / skipped (with prim paths and reasons),
**walkable-marked triangle count and fraction**, span count, compact-cell count, region count,
contour count, poly count, vertex count, every `dtStatus`, `cs`/`ch` actually used (after any D6
coarsening), corridor widths actually used (after any D7 widening), agent parameters used and whether
they came from the proxy or from fallbacks, and wall-clock per stage.

**Two hard assertions, both fail the bake loudly rather than producing a plausible-looking empty mesh:**

1. **After `rcMarkWalkableTriangles*`: if the walkable fraction is zero while the triangle count is
   non-zero, fail with `WINDING_OR_BASIS_ERROR`.** This is the direct, deterministic catch for
   verification item 5 — the basis change has determinant −1, Epic's own exporters disagree on index
   order per source type, and a wrong winding turns every floor into a ceiling and yields a
   zero-tile build that looks like success. This exact symptom shape appeared in failure mode 7.
   Do not soften it to a warning.
2. **After `rcBuildPolyMesh`: if `npolys == 0` while walkable spans existed, fail with
   `NO_REGIONS_SURVIVED`** and report `minRegionArea`/`mergeRegionArea` — the usual cause is a
   corridor so thin that region filtering culled it, which `W_MIN` should have prevented and which
   therefore indicates a parameter bug, not a scene problem.

**Winding follows the pinned rule in verification item 5** — reverse unconditionally for the basis
flip, reverse again if the component transform's determinant is negative — applied identically to
`GetPhysicsTriMeshData` output, tessellated `AggGeom`, and the D4 box fallback, since all three are
produced in UE world space before conversion. The assertion above exists because a rule this easy to
get subtly wrong must not be trusted silently, not because the rule is unknown.

### D11 — Threading: synchronous in v1, but structured so async is a move, not a rewrite

Geometry gathering touches components and **must** run on the game thread. The Recast phase is pure
CPU over POD and could run anywhere. v1 runs the whole solve synchronously on the game thread,
because the `theatre_dispatch` / `/exec` path is synchronous and a long hop's bake will stall the
editor for a noticeable interval. This is accepted for v1 and **named, not hidden** — this codebase
has an unhappy history with unexplained editor stalls, and D10's per-stage wall-clock is what makes
this one attributable in one run.

D2's POD boundary is what makes the later move cheap: gather on the game thread, hand a
`FTheatreNavTriSoup` to a task, get an `FTheatreHopSolveResult` back. No redesign, no new boundary.
Do not build the async path in v1; do not put anything across that boundary that is not POD.

### D12 — UX principle: NavMesh, corridors, and bounds are permanently invisible

The filmmaker interacts with **marks, characters, timing, and actions**, plus one plain-language
action to trigger a solve. NavMesh, corridors, cell sizes, widths, bounds, and agent parameters are
**never exposed in any UI, ever** — not behind an "advanced" toggle, not as a debug view. The only
visible output of a solve is **each character's solved path curve rendered in the viewport**. The raw
navmesh is never shown.

This is a product decision first, but it also has a load-bearing engineering consequence: it means
the product **never depends on the rendering path that failure mode 5 proved is dead outside PIE**.
`"show Navigation"` being a no-op in an editor world stops being a problem to solve and becomes a
path we simply never use.

**Path-curve rendering mechanism — NOT verified, flagged.** The proposed mechanism is the world's
persistent line batcher (`UWorld::PersistentLineBatcher` / `ULineBatchComponent`), which is a real
primitive component and therefore independent of the `UGameViewportClient::Exec_Runtime` show-flag
path that failure mode 5 killed. **This has not been confirmed to render in Theatre.exe's editor
viewport** and is listed in Open Items as a required pre-implementation check. Do not treat the D12
principle as blocked on it — the principle stands regardless of which drawing primitive wins.

---

## Parameters

All values below are **two-way-door tunables**, not escalated individually. What *is* escalated is the
principle in D5 that agent parameters are read from the proxy rather than chosen here.

| Parameter | Default | Unit | Basis |
|---|---|---|---|
| `ZERO_HOP_EPS` | 25 | cm | roughly one fine cell; below this there is no locomotion to solve |
| `CS_FINE` | 19 | cm | the **effective** engine default — `BaseEngine.ini:3053-3059` overrides the `25.f` C++ member (`RecastNavMesh.h:559`) to 19 for resolutions 1–2. Following the shipped config keeps paths comparable to the engine's |
| `CH_FINE` | 10 | cm | matches `CellHeight` default (`RecastNavMesh.h:563`) |
| `maxClimb` | 35 | cm | `AgentMaxStepHeight` default (`RecastNavMesh.h:567`) — **fallback only**, prefer the proxy's Mover config |
| `maxSlope` | 44 | deg | engine default — **fallback only**, prefer the proxy |
| `agentRadius` / `agentHeight` | from proxy capsule | cm | **no default is asserted here on purpose** (D5). `BaseEngine.ini` ships 34 / 144 — fallback only, and recorded in the bake report whenever used |
| `W0` | 400 | cm per side | 8 m corridor; 328 cm usable per side (`400 − 34 − 2·19`) ≈ 6.6 m walkable band |
| `W_MIN` | `agentRadius + 4·CS_FINE` (34 + 76 = 110 → floor 150) | cm per side | below this the corridor erodes to nothing and reports a false unreachable |
| `W_MAX` | 3200 | cm per side | past ≈30 m the corridor premise is void; reroute instead |
| `K_EXPAND` | 2.0 | × | each retry costs a full gather+build; a small factor wastes attempts |
| `N_WIDEN` | 3 | attempts | 400 → 3200 on the pressed side |
| `CONTACT_MARGIN` | `1 × CS_FINE` (19) | cm | edge-pressure detection tolerance |
| `D_BELOW` / `D_ABOVE` | 1000 / 400 | cm | generous rasterisation margins; independent of `SNAP_EXTENT` |
| `SNAP_EXTENT` | (150, 150, 200) | cm | **deliberately tight** — see the multi-level hazard in Open Items |
| `L_SPLIT` | 5000 | cm | above this, coarse-route first (Tier 2) |
| `CS_COARSE` / `CH_COARSE` | 150 / 25 | cm | probe resolution; erosion **disabled** (D8) |
| `MAX_TILE_VERTS` | 60000 | verts | margin under the hard 65534 limit (`DetourNavMeshBuilder.cpp:302`) |
| `CS_COARSEN_STEPS` | 2 | × (factor 2.0) | D6 escalation before chunking |
| `NODE_POOL_INIT` / `NODE_POOL_MAX` | 8192 / ×4 twice | nodes | the `maxNodes` argument to `dtNavMeshQuery::init`; the `DT_OUT_OF_NODES` remedy, never a widen attempt |
| `COST_LIMIT` | `TNumericLimits<dtReal>::Max()` | — | **NOT tunable** (D7a). Any finite value silently truncates long hops into fake topology failures |
| `R_PROBE` | `min(1.5 × dist(A,B), 50000)` | cm | D9b bidirectional flood radius |
| `GAP_MAX` | 2000 | cm | beyond this frontier gap, no waypoint is proposed |
| `OBB_FALLBACK_MAX_EXTENT` | 500 | cm | above this, uncollided geometry is skipped-and-reported, not boxed (D4) |
| `w_progress / w_reachcost / w_facing / w_target` | 0.4 / 0.3 / 0.2 / 0.1 | — | D9c; deliberately inverts ADR 26's intent-dominant balance |

---

## Cascade — what this ADR changes elsewhere

This is the part the pivot brief did not enumerate. Bypassing the nav system removes APIs that
ratified designs depend on.

| Doc | Item | Status |
|---|---|---|
| ADR 23 | D1 "never whole-stage" | **INHERITED and strengthened** — scoping unit becomes a corridor |
| ADR 23 | D2 shot-AABB bounds, D3 `BuildBlockingNavMesh(FBox)` wrapping `SetBuildBounds`+`Build`, D4 per-shot cache | **SUPERSEDED** — no bounds volume, no cache, no wrapper |
| ADR 23 | D5 "measure the Recast wall-clock" | **REPLACED, not dropped** — the thing to measure changes (per-corridor direct build). D10's per-stage timing makes it a by-product of every bake rather than a separate spike |
| ADR 23 | 500 cm walk-margin | superseded by the corridor margin table |
| ADR 22 | §1 (whole section) | superseded by D1–D8 |
| ADR 22 | §3 `UTheatreStatics::BuildBlockingNavMesh` / `SolveBlockingPath` / `GetReachableCandidatesNear` | **all three signatures change** — see the new surface below |
| ADR 22 | §3.2 `solve_blocking_take.py` per-leg writes | **amended by D9a** to two-phase solve/commit |
| ADR 22 | §4 "Recast/NavMesh natively is UE-space, so this is the *only* leg with no conversion at all" | **NOW FALSE.** Recast is Y-up with a determinant −1 basis change (verification item 4). The agent surface stays UE-coords per CLAUDE.md; the UE↔Recast conversion is a new internal boundary confined to `TheatreRecastBuild.cpp`. This sentence in ADR 22 must not be trusted |
| ADR 22 | §8.4 silent exclusion of uncollided geometry | **PROPOSED OVERTURN by D4 — needs ratification** |
| ADR 26 | D1 candidate generation via `ProjectPointToNavigation` + `GetRandomReachablePointInRadius` | **MECHANISM SUPERSEDED** — those are `UNavigationSystemV1` APIs and are gone. Replacements, verified present: `dtNavMeshQuery::findNearestPoly` (`DetourNavMeshQuery.h:505`) for project-to-nav, `findRandomPointAroundCircle` (`:661`) for ring sampling, `findPolysAroundCircle` (`:456`) for bounded reachable sets. `GetReachableCandidatesNear` is re-specified over the corridor's or probe's `dtNavMeshQuery` |
| ADR 26 | D2 three-term scoring, D3 v1/stretch boundary | **INHERITED verbatim**, not reopened. D9c *extends* it for waypoints without altering it |
| ADR 24 | D4 "pathfinding and rehearsal share one world" | **INHERITED** — still one world, still the persistent editor world. What changes is that the world no longer needs a registered navmesh, which removes ADR 24's dependency on ADR 23's bake succeeding |
| ADR 22 | §2 / §3.2 rehearsal via `UNavMoverComponent` + `UPathFollowingComponent` + `FindPathSync` | **BROKEN BY THIS PIVOT — top open risk.** See Open Items |

**Revised C++ surface** (replaces ADR 22 §3's four statics; all in `Theatre`):

```cpp
// Public/Blocking/TheatreNavSolver.h — facade, zero Recast includes
FTheatreHopSolveResult   SolveHop(const FTheatreMarkSection& From, const FTheatreMarkSection& To,
                                 const FTheatreNavAgentParams& Agent, FTheatreBakeReport& OutReport);
FTheatreTakeSolveResult  SolveTake(UTheatreBlockingTake* Take, FTheatreBakeReport& OutReport); // D9a atomic
TArray<FVector>          GetReachableCandidatesNear(const FVector& Origin, float Radius,
                                                    const FTheatreNavAgentParams& Agent);       // ADR 26 D1 replacement
// BuildBlockingNavMesh(FBox) is DELETED — there is no persistent navmesh to build.
```

---

## Why one-way

Two elements are genuine one-way doors and are why this is an ADR rather than a default:

1. **The dependency and containment shape (D1, D2).** Adding `Navmesh` to `Theatre` and committing to
   POD boundaries around Recast is what every downstream component gets built against. Reversing it
   later is not a config flip — it is re-plumbing the geometry contract, the threading boundary, and
   the test surface. The `WITH_NAVMESH_*_LINKS` ABI hazard (verification item 9) makes "we'll just
   include the headers differently later" actively dangerous.
2. **The geometry contract (D3, D4).** What counts as an obstacle, and what happens when an asset has
   no collision, propagates into asset-authoring expectations across the library. Once directors and
   asset authors learn that uncollided props are boxed and uncollided environments are reported, that
   is a pipeline contract, not a code path.

The corridor parameters (D5–D8) and the waypoint weights (D9c) are explicitly **two-way** and are
tabled above so they can be retuned without reopening this ADR.

---

## Rejected alternatives

- **Keep patching the wrapper.** Closed by the lead's forcing ruling. Recorded for completeness: five
  of seven failure modes were fixed and the sixth and seventh got worse, non-reproducibly. The
  decisive property is not the count of bugs but that #7 makes the *same inputs* produce *different
  outcomes* — you cannot build a director-facing feature on a component that does that, and you cannot
  fix what you cannot reproduce.
- **Vendor an independent Recast/Detour copy.** Rejected on three verified grounds, not on taste:
  it discards Epic's `rcReal = double` LWC conversion (verification item 3), which this 4km × 6km set
  actually needs; and it manufactures a `WITH_NAVMESH_SEGMENT_LINKS` / `WITH_NAVMESH_CLUSTER_LINKS`
  struct-layout hazard (item 9) that compiles cleanly and corrupts memory. Third: Epic has
  **rewritten** Detour's core query API in this tree (D7a), so a vendored copy would be a materially
  different navigation library wearing the same header names — any knowledge or code transferred from
  UE's own navigation stack would silently not apply. Depending on the engine's own module is both
  cheaper and safer.
- **A new `TheatreNav` C++ module.** Rejected for consistency with ADR 22 §3 and with the
  camera-take/waypoint-take precedent. `Navmesh` depends only on `Core` (privately) and needs no RTTI
  or exceptions, so there is nothing to isolate — a private dependency plus `Private/`-only includes
  achieves the same containment with no new module boundary to maintain.
- **A single aggregate AABB per shot** (ADR 23 D2). Rejected by the driving scenario: characters
  kilometres apart in a 4km × 6km × 500m set make the "shot AABB" nearly the whole set, which is the
  cost problem ADR 23 was written to avoid. Corridors are the scoping unit that actually tracks the
  work.
- **Blind widening as the only failure remedy.** Rejected: it is the correct remedy for exactly one of
  the five failure classes in D7's table, is futile for two, and is actively harmful for
  `DT_OUT_OF_NODES`. The taxonomy is the mechanism; widening is one branch of it.
- **A real multi-tile Detour build** (`dtNavMesh::init(dtNavMeshParams)` + `addTile` per tile, with
  `rcConfig::borderSize`) instead of D7's chained sub-solves. Not wrong — it is what
  `Sample_TileMesh` does and it would give seamless long-range paths. Rejected for v1 because it adds
  tile-coordinate bookkeeping, border-size handling, and cross-tile link generation for a fidelity
  benefit that blocking does not need: a C0 seam at a chunk junction on a kilometre-long walk is
  invisible once the path is smoothed into an animation curve. **Named as the escalation path** if
  chained sub-solves produce visibly poor long-range routing.
- **Reading collision straight from USD in Python** (the "Option B" of the pivot brief). Rejected per
  D3 — it would require reimplementing transform composition, units, instancing, and the stock
  importer's collision-approximation semantics, each a chance to be silently wrong about the geometry
  that decides whether a character walks through a cliff.
- **A render-LOD triangle fallback for uncollided geometry**, instead of D4's bounded box. Considered
  seriously and rejected: it is precisely useless for the case that matters. The bb3 environment
  meshes that lack collision are the 9.8–10.8M-triangle cliffs (ADR 22 §1.1) — any sane triangle cap
  rejects them, so the fallback would fire only on small props, where a 12-triangle box is strictly
  cheaper and conservative in the right direction.
- **Boxing all uncollided geometry regardless of size.** Rejected: a cliff's bounding box swallows the
  walkable valley floor and makes the shot unsolvable. Over-blocking at environment scale is worse
  than the reported gap it replaces.
- **Caching baked corridors or triangle soups across hops.** Deferred, not rejected. The expensive
  step is plausibly the component/`BodySetup` traversal rather than rasterisation, and many hops in
  one scene revisit the same geometry — so a spatial cache **of the gathered triangle soup** (not of
  navmeshes) is the natural optimisation. Not built in v1: D10's per-stage timing will say whether it
  is needed, and building it first would be optimising a cost nobody has measured.

---

## Consequences

**Positive.** Failure modes 1–5 are structurally deleted rather than worked around — no actor
enumeration, no trace-flag gate in our path, no tile pool, no bounds-volume registration, no
show-flag dependency. The bake's entire input and every intermediate becomes an inspectable value, so
a recurrence of #6/#7 is a one-run diagnosis. Scoping tracks the actual work instead of the shot's
extent. Corridor lifetime is a scope, not a cache — no dirty-flag lifecycle, no staleness bugs. The
lifetime wrapper is genuinely simpler than the UObject/GC pattern already accepted elsewhere in this
plugin. The Recast phase is unit-testable with no editor world. `rcReal = double` means the 4km × 6km
× 500m set needs no precision engineering at all.

**Negative / accepted.** Theatre now owns navmesh-generation code it did not previously own, including
correctness for winding, basis, and cell-size selection — mitigated but not eliminated by D10's
assertions. Long hops get chained sub-solves with C0 seams rather than globally optimal paths. v1
stalls the editor synchronously during a solve (D11). ADR 22 §2's rehearsal path depends on the nav
system and is broken by this pivot (top open item). Every hop rebuilds geometry it may have built
before, with no cache until measurement justifies one.

**Deferred, with explicit triggers.** True multi-tile Detour build — if chained sub-solves route
visibly badly. Async gather/build split — if D10's timings show the synchronous stall is
user-hostile. Spatial triangle-soup cache — if gather dominates D10's per-stage timings. Off-mesh
links (jumps, ledges, ladders): **not in v1 at all**; `Detour/DetourNavLinkBuilder.h` exists in this
tree if it is ever wanted.

---

## Open items — genuinely unresolved, none of them guessed

1. **RESOLVED (statically) — not the risk originally framed. Rescoped as a one-line mode swap plus a
   small new driver class, pending one live spike.** Follow-up investigation (2026-08-20) read
   `PathFollowingComponent.cpp` and the `Mover` plugin in full rather than treating ADR 22's design as
   fixed:
   - **`UPathFollowingComponent` was never actually the problem.** A manually-constructed
     `FNavPathSharedPtr` (no `DestinationActor`, no custom nav links, default-constructed
     `FNavPathPoint`s) drives `RequestMove()`/`TickComponent()`/`FollowPathSegment()`/`OnPathFinished()`
     with **zero live `UNavigationSystem`/`ANavigationData` required** — every coupling point is either
     absent from the tick path or null-guarded (`RequestMove` `:351-467`, `SetNavMovementInterface`
     `:692-726`, `FollowPathSegment` `:1116-1161`). Two unguarded null-derefs exist
     (`SetMoveSegment`'s custom-nav-link branch `:930-962`, `HasReachedDestination`'s
     goal-actor-raycast branch `:1044-1056`) but are dormant by construction for Theatre's use case
     (off-mesh links already excluded by D5; hops are location-based, never `DestinationActor`-based).
   - **`UMoverComponent`/`UNavMoverComponent` split cleanly from `NavigationSystem`** — confirmed by a
     module-wide grep of `Engine/Plugins/Experimental/Mover/Source/Mover`: exactly 3 files reference
     `NavigationSystem` at all, and `UNavMoverComponent` (`NavMoverComponent.h:27`) is a plain adapter,
     not a `UMoverComponent` subclass.
   - **The actual break, uncaught by ADR 22 or this ADR's first pass: `TheatreMoverComponent.cpp:19`
     registers `UNavWalkingMode` — not the plain `UWalkingMode` — as the live `Walking` mode.**
     `UNavWalkingMode::GetNavData()` (`NavWalkingMode.cpp:444-465`) calls
     `World->GetNavigationSystem()`; with no NavSys in the world (the entire premise of this pivot),
     that's null, `bFoundPointOnNavMesh` stays false, and the mode's `BehaviorOffNavMesh` default
     (`SwitchToWalking` — the same mode key it's already registered under) sets
     `MoveRecord.SetDeltaSeconds(0.0f)` (`NavWalkingMode.cpp:290-292`). **The character stands
     completely still, forever, with no error surfaced** — a silent, plausible-looking failure, the
     exact class this whole design exists to eliminate, and it would have shipped broken.
   - **Fix: swap `UNavWalkingMode` → `UWalkingMode` at `TheatreMoverComponent.cpp:19`. Independently
     verified to hold, not assumed:** `Mover_IsNavWalking` (set only by `UNavWalkingMode`/
     `UAsyncNavWalkingMode`) is write-only across this entire engine checkout — zero readers anywhere,
     so its absence under `UWalkingMode` changes nothing observable. `Mover_IsOnGround` is set
     identically by both `UWalkingMode.cpp:24` and `NavWalkingMode.cpp:47`, and it's the only tag
     `UNavMoverComponent::IsMovingOnGround()` reads (`NavMoverComponent.cpp:311-313`).
     `ATheatreActor::OnMovementModeChanged` (`TheatreActor.cpp:180-205`) branches on the FName
     mode-key registered at `TheatreMoverComponent.cpp:19`, not on the mode subclass's identity — the
     swap is invisible to it by construction. `UWalkingMode` reads the same
     `UCommonLegacyMovementSettings` `TheatreMoverComponent.cpp:20` already wires up for
     `UNavWalkingMode` — no new settings plumbing needed. **Orthogonal pre-existing gap, not created
     or fixed by this swap:** no `Falling` mode is registered anywhere in Theatre's C++ (likely
     Blueprint-side); `UNavWalkingMode` has this same gap today.
   - **Minimal replacement driver, smaller than resurrecting `UPathFollowingComponent`/`AIModule` at
     all:** `ATheatreActor` already implements `IMoverInputProducerInterface`/`OnProduceInput()`
     (`TheatreActor.cpp:86-157`), shipped and unmodified — the exact per-simulation-frame extension
     point Mover already calls. A new small Theatre-owned class (sibling to the corridor solver, not
     `AIModule`) should own the corridor solve's resolved waypoint polyline (D7's `straight` result)
     plus a current-index, and each tick compute direction-to-next-waypoint from
     `NavMoverComponent->GetFeetLocation()`, advance on arrival, and call
     `UNavMoverComponent::RequestDirectMove()` — self-reporting success/blocked/aborted with a plain
     enum, no `FPathFollowingResult`/`AIModule` types needed.
   - **Still open, not proven by static reading alone:** a live, tick-driven test in an actual editor
     session is still required before this is treated as proven rather than well-evidenced — the
     `UWalkingMode` swap and the new driver have not been run. The corridor-follower's motion quality
     at the corridor's resolved Z still depends on open item 2 (mark-Z convention), which remains
     separately unresolved.
2. **RESOLVED 2026-08-21 — `MarkLocation` is pinned to foot-level.** `FTheatreMarkSection::MarkLocation`
   was documented only as "UE cm, world space" (ADR 22 §3.1); the lead has now pinned it to
   **foot-level**, matching a Character capsule's normal ground anchor. This must be written into
   ADR 22 §3.1 as the authoritative convention, not left implicit. The "wrong floor" hazard the tight
   `SNAP_EXTENT` (150/150/200 cm) guards against is separately mitigated in practice — marks are
   authored from the shot camera's own framing, not a top-down view, so a director cannot plausibly
   place one on the wrong level by accident. `SNAP_EXTENT` stays tight regardless; widening it to "make
   snapping work" is still explicitly the wrong fix, for the same reason as before — a snap failure
   must stay a hard error routed to ADR 26 relocation, not a looser search.
   **Deferred, not designed here:** v1 assumes ground-contact bipedal locomotion only. Flying/swimming
   characters would need a different Z-convention/snap model entirely (no floor to anchor "foot-level"
   to) — explicitly out of scope until it's actually needed, not designed against speculatively.
3. **RESOLVED this session — winding is pinned**, see verification item 5: reverse unconditionally for
   the basis flip, reverse again if the component transform's determinant is negative. Applies
   identically to all three geometry sources. D10's assertion remains as a safety net, and the first
   bake against real bb3 geometry is still the moment to confirm it empirically.
4. **Path-curve rendering (D12)** — `UWorld::PersistentLineBatcher` / `ULineBatchComponent` is
   proposed but unconfirmed in Theatre.exe's editor viewport.
5. **`Navmesh` module availability in Theatre.exe's build.** `Theatre.Build.cs` gaining `"Navmesh"`
   should be sufficient (it is a Runtime module already linked transitively by `NavigationSystem`,
   which `Theatre` already depends on), but this was not compile-verified. Per standing project
   convention, the user owns builds — this ADR does not claim it compiles.
6. **`ue_bridge.find_stage_actor()` is live-broken** (verification item 10) — uses
   `EditorLevelLibrary.get_all_level_actors()`, i.e. failure mode 1, in a shared helper. Prerequisite
   for this feature; worth its own ticket regardless.
7. **RESOLVED this session — `RecastDemo/Source.zip` is present** (1,112,823 bytes) and is not
   compiled. Retained as a reference template, with D7a's caveat that its call *signatures* are
   upstream and will not compile against this tree.
8. **CLAUDE.md documents 8 modules; there are 10** (`TheatreMeshTranslator`, `TheatreCameraConsole`
   undocumented). Unrelated drift, flagged.
9. Carried forward unchanged from ADR 22 §8: Metatron's actual interface (§6.1), the `Foley.Event.Jump`
   gameplay-tag ensure (§8.3), rehearsal tick-liveness (§8.2).

---

## Ratification checklist for the lead

1. **D1–D2 accepted?** Direct Recast/Detour via a private `Navmesh` dependency on `Theatre`; no new
   module; Recast confined to `Private/`; POD boundary; non-UObject RAII lifetime wrapper.
2. **D3 accepted?** Geometry gathered from live components via `GetGeneratedComponent`, `BodySetup`
   tri-mesh read **regardless of `CollisionTraceFlag`**, `AggGeom` tessellation as second choice.
3. **D4 — THIS ONE OVERTURNS A RATIFIED DECISION.** ADR 22 §8.4 currently ratifies *silent* exclusion
   of uncollided geometry. D4 replaces it with reported gaps plus a size-bounded box fallback, on the
   argument that a character visibly walking through a rock is worse than a reported routing failure.
   **Accept, reject, or amend — this is not the ADR's call to make unilaterally.**
4. **D5–D8 accepted?** Per-hop corridors as the bake unit; asymmetric widening with the D7 failure
   taxonomy; **D7a's unbounded `costLimit` as a non-tunable** (any finite value manufactures fake
   topology failures); the deliberately optimistic zero-erosion coarse probe; the `W_MIN` erosion
   floor; **agent parameters read from the proxy rather than fixed here.**
5. **D9a accepted?** Two-phase atomic solve/commit — a failing multi-character take writes **nothing**
   and reports per-character diagnostics. This changes ADR 22 §3.2's per-leg writes.
6. **D9b–D9c accepted?** Bidirectional `findPolysAroundCircle` probe; automatic re-route through a
   common poly with **no** human involvement; human proposal (never auto-apply) only for a genuine
   topological gap; the extended waypoint scorer with geometry-dominant weights inverting ADR 26's
   intent-dominant balance.
7. **D10 accepted as MANDATORY, not deferrable logging?** The bake report and both hard assertions.
   The pivot's benefit is observability; dropping D10 forfeits it.
8. **D11 accepted?** Synchronous v1 with a named editor stall; POD boundary preserved for a later
   async move.
9. **D12 accepted?** NavMesh/corridors/bounds permanently invisible; solved path curve is the only
   visible output. Also to be reflected in the brief.
10. **Open item 1 accepted as a hard pre-implementation spike?** No implementation starts on the
    rehearsal path until `UPathFollowingComponent`/`UNavMoverComponent` behaviour without a nav system
    is verified.
11. **Open item 2 accepted as blocking?** The mark-Z convention is pinned before the solver ships, and
    `SNAP_EXTENT` is **not** widened as a workaround.
12. **Parameter table accepted as two-way-door tunables**, with the D5 principle (agent params read,
    not invented) as the one non-tunable part?

> **Ratification record:** _pending._
