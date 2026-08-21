# Architecture — Agent-Driven Procedural Character Blocking

**Status:** Design for ratification. TIER=hard — every non-cosmetic call below was pressure-tested
against real evidence (empirical spike + engine source), not assumed from the brief's framing.
**Input:** `.crew/design/21-brief-agent-driven-procedural-animation.md` (approved, closed decisions
not relitigated here).
**Companion ADRs:** `23-ADR-navmesh-scoped-bake-strategy.md`, `24-ADR-proxy-rehearsal-execution-environment.md`,
`25-ADR-skeleton-retarget-and-layer-placement.md`, `26-ADR-intent-preserving-mark-relocation-scope.md`,
`27-ADR-action-gap-filler-interface.md`.
**Evidence base:** a real NavMesh/USD-import empirical spike against the actual bb3 production
catalog (`T:\bb3\publish\sequences\sq01\`), and a source-verification pass against this exact UE
5.8.0 checkout (`C:\dev\UnrealEngine\Engine`) — both run by `unreal-engineer` this session, cited
throughout. Existing Theatre code read directly: `Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp`,
`Source/Theatre/Public/Actors/TheatreActor.h`, `Source/Theatre/Public/TimelineObjects/{TheatreSection,TheatreTakeBase,TheatreCameraTake,TheatreAnimTake}.h`,
`Content/Python/scripts/theatre_dispatch.py`, and the `theatre_py` libs at `C:\dev\python\theatre_py\python\{animlib,stagelib,querylib}\*`.

---

## 0. Verdicts up front (read this before the rest)

| # | Question | Verdict |
|---|---|---|
| 1 | NavMesh bake at production scale | **MODIFY.** No naive whole-stage `Build()`. Shot-scoped `NavMeshBoundsVolume` + a new `SetBuildBounds`-wrapping C++ static, baked once per shot and cached, not per-solve. Recast's own tile-bake wall-clock is **still unmeasured** (spike didn't reach it) — flagged as a required pre-implementation spike, not silently assumed cheap. |
| 2 | Execution environment for rehearsal | **REJECT the brief's literal suggestion** (spawn-and-manually-tick a synthetic non-PIE `UWorld`). **MODIFY to a third option** the brief didn't name: extend Theatre's own already-shipped in-place pattern — spawn a proxy actor into the **current persistent editor world** and tick it via `ShouldTickIfViewportsOnly()`, exactly as `ATheatreActor`/`UTheatreWaypointTake` already do today. No PIE, no synthetic world, no navigation gap. |
| 3 | IK Retargeter sufficiency | **CONFIRMED sufficient**, with one unresolved sub-question (retarget execution path) named as an open build-time spike, not guessed. |
| 4 | Intent-preserving mark relocation | v1 = a 3-term weighted scoring function (distance, facing, target-prim LOS/proximity) over navmesh-reachable candidates. Full "functional purpose" reasoning is explicitly **out of v1** — the curated library has no reach-envelope/grasp metadata to reason over. |
| 5 | Action gap-filler interface | A single normalized function contract (`generate_action_pose_sequence`) that v1's fixed library and any future ARDY/MHA backend both implement. ADR 27. |

Three **new risks not in the original brief**, surfaced by this session's verification work, are called out in §8 — read them before treating this design as ready to build against.

---

## 1. NavMesh bake de-risking

### 1.1 What was actually measured

Full empirical report is in the orchestrator transcript; the load-bearing facts:

- **Scene tested:** real bb3 catalog on `T:\bb3\publish\sequences\sq01\` (cave/cliff environment +
  3 hero characters — baahubali, bhallaladeva, kattappa). This is **one sequence**, not the full
  ~191-asset production set. `J:\bb3` referenced in prior project memory **does not exist** on this
  machine (only an empty `J:\__bb3\`) — the live catalog is on `T:` only. This is a correction to
  standing project memory, not a new fact invented here (§8.1).
- **USD import/cook cost, cold:** 153.1s (UE's own `LogUsd` stage-load line) to 217s (wall-clock
  around the whole `SetRootLayer` call). Warm (OS filesystem cache only, not UE-side reuse —
  `.uasset` timestamps didn't change between runs): 65.7s.
- **Per-heavy-mesh cost, straight from `LogStaticMesh`:** `SM_cliffw` — 9.8M triangles, Nanite build
  39.87s, "Required Memory Estimate: 6774 MB." `SM_clifwh` — 10.8M triangles, Nanite build 51.83s,
  ~5.6GB. A dozen more meshes of similar order sit in just this one sequence's `env/cliff1` subtree.
- **The actual Recast bake number: not obtained.** The spike never reached a state with
  collision-bearing actors spawned (0 of 8 top-level actors had collision when queried) within one
  synchronous `-ExecutePythonScript` invocation — the USD-prim→UE-actor spawn continuation outlives
  a single script call. A tick-callback poll (`register_slate_post_tick_callback`) observed **zero
  ticks in 250s**, confirming the game-thread/Slate tick loop that would finish that spawn simply
  doesn't run inside that invocation shape. This is a real, useful negative finding: it means **any
  future measurement of the Recast bake itself needs a tick-driven harness** (an `FAutomationTestBase`
  latent test, or a genuine multi-frame editor session), not a one-shot commandlet call.
- **Source-grounded architecture facts** (`Engine\Source\Runtime\NavigationSystem\Private\NavigationSystem.cpp`,
  `RecastNavMeshGenerator.cpp`):
  - `UNavigationSystemV1::Build()` (`:4441`) unconditionally calls `RebuildAll()` (`:4492`), which
    dirties **every tile of every registered `ANavigationData`** (`:4846-4870`) — there is no
    "only what changed" branch on the standard entry point. `bWholeWorldNavigable` is explicitly
    disabled with the engine's own comment "currently broken... not sure we can make it efficient"
    (`NavigationSystem.h:366-371`).
  - Tile generation genuinely runs on the task-graph thread pool (`FRecastNavMeshGenerator::EnsureBuildCompletion`,
    `RecastNavMeshGenerator.cpp:5822-5854`), but the calling thread **blocks** until the whole queue
    drains (`NavigationSystem.cpp:4494-4499`) when invoked through `Build()`.
  - A region-scoped build primitive already exists — `UNavigationSystemV1::SetBuildBounds()` /
    `BuildBounds` (`NavigationSystem.h:427-429,749`; `NavigationSystem.cpp:2443-2446,4485-4488`,
    `DirtyTilesInBuildBounds()`) — but it is a **plain virtual C++ method, not a `UFUNCTION`**. Not
    Blueprint- or Python-reachable today.
- **Hitches:** a dead, machine-specific absolute `RootLayer` path baked into the test level (fixed
  in-session via `SetRootLayer()`, `USDStageActor.h:198`) — a portability bug in the test asset, not
  a nav finding. A pre-existing, unrelated Theatre bug: `LogOutputDevice: Error: === Handled ensure ===
  Native Gameplay Tag 'Foley.Event.Jump' defined in 'Theatre'. The module type is 'Editor' but needs
  to be 'Runtime' or 'RuntimeAndProgram'` fires on every run from `TheatreAudioStatics.cpp:13` —
  flagged in §8.3, not this feature's problem to fix, but worth a ticket.

### 1.2 Go / no-go / modify

**MODIFY.** Two independent lines of evidence both point away from "trigger a whole-scene
`UNavigationSystemV1::Build()` synchronously whenever the agent needs a path":

1. Getting a real bb3-density scene into a *state where there's collision geometry to bake at all*
   already costs 65–217s and multi-GB transient memory per heavy mesh, before a single Recast tile
   is touched. This cost is **not new** — it's already paid whenever a director opens the shot for
   editing at all — but it means "just rebuild the navmesh, it's cheap" is not a safe assumption to
   design around, and repeating a *whole-stage* rebuild per solve/rehearsal iteration would compound
   it needlessly.
2. `Build()`'s own architecture has no incremental mode on the standard path — every rebuild dirties
   every tile of every nav data, blocking the calling thread. The one architecturally-scoped
   mitigation (`SetBuildBounds`) isn't callable from Python/Blueprint today.

This is exactly the situation the brief's own closed decision ("batch solve-then-report, not live
per-mark validation... too big a bet pre-NavMesh-cost-data") anticipated — the spike **confirms**
that deferral was correct, it doesn't overturn it.

### 1.3 The mitigation this design is built around

- **Scope every bake to a bounded region, never the whole stage.** The bounds are derived
  automatically (no manual "mark this as ground" setting, per the brief's constraint) from the
  aggregate AABB of the shot's own prims (`UTheatreShots::ShotPrims`), computed the same way
  `querylib.get_bounds_centroid` already aggregates AABBs elsewhere in this codebase, expanded by a
  fixed walk-margin (default 500cm — a two-way-door constant, tune later, not escalated).
- **Required new C++ surface** (does not exist today — call this out explicitly, same as CLAUDE.md
  calls out the `_LIBS` tuple edit for a new Python lib category): a `UFUNCTION(BlueprintCallable)`
  static, e.g. `UTheatreStatics::BuildBlockingNavMesh(FBox Bounds)`, wrapping
  `NavSys->SetBuildBounds(Bounds); NavSys->Build();` so the scoped-build primitive that already
  exists in the engine becomes reachable from the Python dispatch surface (via `unreal` reflection,
  same convention as `utils/ue_bridge.py`).
- **Cache per shot, dirty only on geometry change, not on every solve.** Mirrors the "slow-but-correct,
  cache once, over-key deliberately" posture this team already ratified in
  `.crew/design/07-ADR-contentrevision-stamp.md` (C2/C3) — same shape, new subsystem. A shot's
  navmesh is rebuilt when: it doesn't exist yet, the shot's prim set changed, or a prim's transform/
  collision inside the shot bounds changed since the last bake (tracked by a session-scoped dirty
  flag, not a persisted stamp — this is transient editor-session data, not a USD-authored contract).
- **The still-open item:** the actual Recast tile-bake wall-clock for a shot-scoped volume against
  real bb3 collision geometry is unmeasured. **This is named in the build plan (§7) as a required
  pre-implementation spike** — run with a tick-driven harness (latent automation test), not a
  one-shot script — before the pathfinding component's cost budget is locked in. Do not let an
  implementer silently assume this is fast.

Full ratified decision, rejected alternatives, and consequences: `23-ADR-navmesh-scoped-bake-strategy.md`.

---

## 2. Execution environment for proxy rehearsal

### 2.1 What the brief assumed, and why it doesn't survive scrutiny

The brief's suggested direction — spawn a `UWorld` from the same USD-stage-actor geometry and
manually tick it, avoiding PIE because "Theatre's shell reportedly skips normal editor init" — was
checked against actual source, not accepted on the memory note's word.

**Confirmed pieces of the memory claim** (`Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs:20`,
`TheatreEditorLauncher/Private/TheatreEditorRun.cpp:414,508-536`): Theatre.exe *is* `TargetType.Editor`
(same as stock `UnrealEditor.Target.cs:10`), but its custom `TheatreEditorLauncher` module calls
`GEngineLoop.Init()` directly and **deliberately skips the global `EditorInit()` wrapper**
(`UnrealEdGlobals.cpp:231-284`) — which is exactly why `FUnrealEdMisc::OnInit()`
(`UnrealEdMisc.cpp:293-306`, where the interactive "Cmd" console executor is registered) never runs
in Theatre.exe. Root-caused with file:line, not just repeated from memory.

**What that does NOT mean:** `GEditor` is populated inside the *lower-level* `FEngineLoop::Init()`
(`LaunchEngineLoop.cpp:4792`, gated only on `GIsEditor && WITH_EDITOR`), which Theatre.exe does call.
So `GEditor` exists, and `PlayLevel.cpp`'s PIE machinery (`RequestPlaySession`, etc.) is built
entirely on `GEditor`-member state with no reference to the skipped `FUnrealEdMisc` path — **PIE is
structurally reachable in Theatre.exe.** Whether it's *reliable/costly in practice* is a runtime
claim no static read settles either way (flagged, not guessed, in the verification report); the
team has already had to caveat other systems in this shell as "needs a live test" (VCam, per
`TheatreEditorRun.cpp:165`).

**The actual disqualifying finding is about the *alternative*, not PIE:** every real engine
precedent for "manually tick a non-PIE preview world" — starting with `FPreviewScene` itself
(`Engine\Source\Runtime\Engine\Private\PreviewScene.cpp:38-54`) — **explicitly disables navigation**
at construction: `.CreateNavigation(false)` (line 48), `.CreateAISystem(false)` (line 49). There is
no engine precedent anywhere in this checkout (Persona's `FAnimationEditorPreviewScene`, the
Material/Static Mesh editors, thumbnail rendering) of a manually-ticked, non-PIE preview world
running `UNavigationSystemV1`. Standing one up would be uncharted R&D, not an available capability.

### 2.2 The steelman, the unstated assumption, and the actual verdict

**Steelman of the brief's instinct:** avoid PIE inside a bespoke, partially-nonstandard editor shell
that has already needed hand-patches for things `EditorInit()` normally provides — extra unverified
surface area in a custom launcher is a real cost, and preferring a well-trodden pattern over it is
sound risk management. That instinct is correct.

**The unstated assumption that fails:** that "a well-trodden non-PIE pattern" means *inventing a new
one* (a from-scratch preview `UWorld`). It doesn't have to — **Theatre already has a well-trodden,
shipped, non-PIE pattern of its own**, and it's a better fit than either PIE or a synthetic preview
world:

`ATheatreActor` (`Source/Theatre/Public/Actors/TheatreActor.h:64-67`) already declares
`ShouldTickIfViewportsOnly() const override { return true; }` — the actor documents its own purpose
in its class comment: *"serves as a simulation dummy... primarily used in shot design mode to
simulate movement and animations."* `UTheatreWaypointTake`'s `FWaypointCaptureWorker`
(`Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp:139-289`) **already does exactly
what this feature needs**, today, in shipped code: it spawns an `ATheatreActor` into the *current,
already-loaded, already-composited* editor world (not PIE, not a separate world), sets
`GAllowActorScriptExecutionInEditor = true`, drives it via `UMoverComponent`/`UNavMoverComponent`/
`UPathFollowingComponent`, and calls `UNavigationSystemV1::FindPathSync` against that world's real
navmesh and real collision geometry — because that world already has both. It records per-frame
transforms and bone data as it ticks.

This sidesteps every landmine found this session at once: no PIE reliability question, no
synthetic-world navigation gap (the persistent editor world already has navigation once §1's
shot-scoped bake runs), and it's not new engineering risk — it's an extension of code Theatre
already ships and has apparently exercised.

**Verdict: reject the synthetic-preview-world direction; extend the existing in-world simulator
pattern instead.** Full decision, including how Motion Matching fits into this world (§2.3) and the
one real risk this modification carries, is in `24-ADR-proxy-rehearsal-execution-environment.md`.

### 2.3 Motion Matching fits without new infrastructure

`AnimNode_MotionMatching` (`Engine\Plugins\Animation\PoseSearch\Source\Runtime\Public\PoseSearch\AnimNode_MotionMatching.h:18,62-63`)
and `AnimNode_PoseSearchHistoryCollector` are ordinary anim-graph nodes — no different in kind from
any AnimBP node the engine already ticks continuously in Persona's non-PIE preview world (verified:
root-motion consumption and LOD tracking prove Persona's preview world genuinely runs a live anim
graph, `AnimationEditorPreviewScene.cpp:1320-1341`). Since the Manny proxy actor in this design ticks
inside a real, continuously-ticking editor world (not a visibility-gated asset-editor preview pane),
an AnimBP on its `USkeletalMeshComponent` containing these nodes needs no special hosting — it's
just another AnimBP driven by the actor's normal component tick. `UPoseSearchLibrary::MotionMatch`
(`PoseSearchLibrary.h:212-219`) is even directly `BlueprintCallable`/`BlueprintThreadSafe` if a more
manual invocation is preferred over a pure AnimGraph node.

### 2.4 One real risk this modification introduces (not silently assumed away)

Persona's own tick mechanism is `FTickableEditorObject`-gated on **recent viewport visibility** (a
0.25s window, `AnimationEditorPreviewScene.cpp:1344-1350`) — the pattern Theatre's own code
descends from (world ticks only while a realtime viewport wants updates). `ATheatreActor`'s
`ShouldTickIfViewportsOnly` rides the same underlying mechanism: the persistent editor world only
ticks each frame if some realtime-viewport-client wants it to. Theatre.exe's whole raison d'être is
being a dedicated viewport-hosting shot-design app, so this is much lower risk than an asset-editor
tab that can lose focus — but it is **not proven zero-risk**, and an agent-driven rehearsal
triggered while a user is looking at a different panel (e.g. the chat sidebar, not the 3D viewport)
could in principle starve. This is called out explicitly as an open risk with a concrete, buildable
mitigation (force the Theatre viewport realtime during an active rehearsal, or drive an explicit
manual tick pump the way `TheatreEditorRun.cpp`'s own main loop already does) rather than a silent
assumption — see §8.2.

---

## 3. Module & service boundaries

No new C++ module. Following the camera-take/waypoint-take precedent exactly (they live in the
existing `Theatre` + `TheatreEditor` modules, not their own modules), this feature extends `Theatre`:

```
Theatre (existing module)
  Public/TimelineObjects/TheatreSection.h        + FTheatreMarkSection (new struct)
  Public/TimelineObjects/TheatreBlockingTake.h    (new) UTheatreBlockingTake : UTheatreTakeBase
  Public/TimelineObjects/TheatreTakeBase.h        + ETheatreTakeType::BlockingTake (new enum value)
  Public/Actors/TheatreBlockingProxyActor.h       (new) : ATheatreActor — Manny proxy + retarget target
  Public/TheatreStatics.h                         + BuildBlockingNavMesh, SolveBlockingPath,
                                                     GetReachableCandidatesNear, WriteSkelAnimCache
                                                     (new BlueprintCallable statics — the concrete
                                                     C++ surface §1 and §5 both depend on)

TheatreEditor (existing module)
  Widgets/STheatreBlockingMarkPanel (new)          mark list / review UI — outliner-pattern, zero
                                                     direct USD reads (see §3.1)

theatre_py (EXTERNAL repo, C:\dev\python\theatre_py — NOT this plugin)
  python/blocklib/                                 (new lib — see §3.2, requires editing this
                                                     plugin's theatre_dispatch.py _LIBS tuple)

Tools/AgentHost (existing multi-agent host, this plugin)
  agents/allowlists/ollie.json                     + blocklib.* entries (see §6)
```

**Required, concrete, non-optional repo change:** `Content/Python/scripts/theatre_dispatch.py:111`
currently hardcodes `_LIBS = ("primlib", "animlib", "assetlib", "stagelib", "querylib")`. This must
become `_LIBS = ("primlib", "animlib", "assetlib", "stagelib", "querylib", "blocklib")`. Calling
this out explicitly per CLAUDE.md's own instruction that a new lib category is not auto-discovered
without this edit.

### 3.1 Mark data — where it lives before it's USD

Marks are **pre-solve authoring data**, not yet USD. They live exactly where waypoint/camera take
data already lives: as `UTheatreTakeBase`-derived UObject data owned by `UTheatreShots`
(`ActorTakes`), following `FTheatreSectionBase`'s existing stable-`FGuid SectionId` pattern
(`TheatreSection.h:26`, the same identity mechanism `FTheatreCameraSection`/`FTheatreWaypointSection`
already use) so marks can be safely re-resolved, reordered, and referenced across an approval/
negotiation round-trip without dangling `FStructView`s.

```cpp
// New — Source/Theatre/Public/TimelineObjects/TheatreSection.h
USTRUCT(BlueprintType)
struct FTheatreMarkSection : public FTheatreSectionBase
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Section|Mark")
    FVector MarkLocation = FVector::ZeroVector;      // UE cm, world space

    UPROPERTY(EditAnywhere, Category="Section|Mark")
    FRotator DesiredFacing = FRotator::ZeroRotator;   // optional; ZeroRotator = "unconstrained"

    UPROPERTY(EditAnywhere, Category="Section|Mark")
    FString ActionId;                                 // key into the curated action library

    UPROPERTY(EditAnywhere, Category="Section|Mark")
    FString TargetPrimPath;                            // optional — "reach for X" style actions

    // --- Solve result. Structurally never left ambiguous: exactly one of the
    // three states below is true after a solve attempt, enforced by blocklib.
    UPROPERTY(VisibleAnywhere, Category="Section|Mark|Solve")
    bool bSolved = false;

    UPROPERTY(VisibleAnywhere, Category="Section|Mark|Solve")
    bool bUsedAlternative = false;          // true => ResolvedLocation != MarkLocation

    UPROPERTY(VisibleAnywhere, Category="Section|Mark|Solve")
    FVector ResolvedLocation = FVector::ZeroVector;

    UPROPERTY(VisibleAnywhere, Category="Section|Mark|Solve")
    FString Rationale;                      // human-readable, populated iff bUsedAlternative

    virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#E8A33D"); }
};
```

`UTheatreBlockingTake : UTheatreTakeBase` holds `TArray<TInstancedStruct<FTheatreMarkSection>> Sections`
in the same shape as `UTheatreWaypointTake`/`UTheatreCameraTake`, plus `bool bIsApproved` (the
human-approval gate, §6) and a reference to the scratch rehearsal-pose cache (§5).

**UI (`STheatreBlockingMarkPanel`) never touches USD or the mark data's USTRUCT fields directly for
structural changes** — it follows the same convention CLAUDE.md documents for the outliner: reads
render off a snapshot, mutations route through `UTheatreBlockingTake`'s own methods
(`AddMark`/`RemoveMark`/`GetMarkMutable(SectionId)`), which is the identical shape `UTheatreShots`/
`UTheatreTakeBase` already establish. There is no new VM-store pattern to invent here — marks are
UObject/UStruct data like every other take, not USD-notice-driven state like the prim outliner.

### 3.2 `theatre_py/python/blocklib/` — the new Python lib

All handlers here are dispatchable atomics (module stem = function name, per the existing
auto-discovery convention). Handlers that need to read/write `UTheatreBlockingTake`/
`UTheatreBlockingProxyActor` data use `import unreal` reflection (the same convention already used
by `utils/ue_bridge.py` — "imports `unreal`, keep out of pure-USD atomics"), not `theatre_dispatch`'s
C++→Python direction. Handlers that write final USD go through `pxr`, same as every other lib.

| Module | Responsibility |
|---|---|
| `place_mark.py` | Create/update a mark section on a character's `UTheatreBlockingTake` (creates the take if absent). UE-coords in, UE-coords out — no conversion needed here since nothing is USD yet. |
| `solve_blocking_take.py` | Orchestrator atomic. Ensures a shot-scoped navmesh exists (calls `UTheatreStatics::BuildBlockingNavMesh` via `unreal` reflection, bounds from the shot's prim AABB — §1.3), then per-leg calls `UTheatreStatics::SolveBlockingPath` (Recast `FindPathSync` wrapper). On infeasible leg: calls `score_mark_candidates`, writes `bUsedAlternative=true` + `Rationale`, **never** silently drops or silently succeeds (the acceptance criterion is structural, not a code-review promise — see `FTheatreMarkSection` above). Also calls `check_speed_plausibility` per leg (Metatron contract, §6). |
| `score_mark_candidates.py` | Pure scoring function, modeled directly on the existing `querylib/score_camera_candidates.py` (dot-product style, UE coords, returns a descending-sorted list). See ADR 26 for the exact term weights and v1/stretch split. |
| `rehearse_blocking_take.py` | Spawns/reuses a `ATheatreBlockingProxyActor` in the persistent editor world (§2), drives it leg-by-leg using the solved path + the action library's Motion Matching database, records the resulting proxy-space pose track into a scratch cache (§5 — explicitly **not** part of master/lay/clip composition). |
| `approve_blocking_take.py` | Flips `bIsApproved` on the take. Pure UObject state change — the actual HITL protocol lives in the existing agent chat contract (§6), this is just the data-side flag it sets. |
| `retarget_and_bake_blocking_take.py` | Reads the scratch pose track, drives the retarget (§5/ADR 25), writes a skel-anim-cache `.usda` via a `UTheatreStatics::WriteSkelAnimCache` C++ helper (modeled on the existing `UTheatreWaypointTake::WriteToUsd` `UsdSkelAnimation`-authoring code, retargeted to write a standalone cache file rather than inline take data), then calls the **existing, unmodified** `animlib.create_anim_take` → `animlib.load_skel_anim_to_layer` → `animlib.activate_take` pipeline. |

### 3.3 Why the take-versioning pipeline needs zero new mechanism

`animlib.next_take_version` (`take_v001`, `take_v002`, ...), `animlib.activate_take` (sublayer at
index 0 into the shot's `lay` layout, save + `flatten_stage_for_clip`) are **reused verbatim**. This
satisfies "takes are immutable once solved; edits create a new take" for free — a re-solve after
approval simply produces a new `take_vNNN` folder and a new `activate_take` call, exactly like any
hand-authored or DCC-imported animation take today. No new versioning concept, no cascading
invalidation to design (consistent with the brief's closed decision).

---

## 4. Data flow: mark authoring → solve → rehearsal → approval → retarget/bake

```
 director/agent                Theatre C++ (UObject/take data)         blocklib (Python)              USD
 ───────────────                ─────────────────────────────           ──────────────────              ───
 place marks  ──────────────►  UTheatreBlockingTake.Sections            place_mark.py (unreal refl.)
   (pos, timing, action,        [FTheatreMarkSection...]  ◄───────────────────┘
    optional target prim)

 solve  ─────────────────────► BuildBlockingNavMesh(shot AABB)  ◄────  solve_blocking_take.py
                                 (once per shot, cached, §1.3)
                                SolveBlockingPath(leg i)         ◄────  (per leg)
                                  feasible? write ResolvedLocation=MarkLocation, bSolved=true
                                  infeasible? score_mark_candidates.py → ResolvedLocation=best alt,
                                              bUsedAlternative=true, Rationale=<text>
                                check_speed_plausibility per leg  ◄──  Metatron contract (§6, gap flagged)

 [if any leg used an alternative or has a plausibility warning]
   final: status=clarification_needed, clarification.questions = human-readable per-leg rationale
   (existing NDJSON contract, STheatreAgentChat/STheatreViewportAgentChat — §6)

 human approves / adjusts marks & re-solves  (immutable-until-approved; re-solve = new attempt,
                                               no cascading invalidation across legs)

 rehearse ───────────────────► ATheatreBlockingProxyActor spawned in the CURRENT persistent editor
                                 world (§2), ticks via ShouldTickIfViewportsOnly — real navmesh, real
                                 collision, real Motion Matching AnimBP.
                                Per-frame proxy pose recorded to a scratch cache (§5) — NOT USD yet.

 human reviews the rehearsal in-viewport, approves  ──────────────►  approve_blocking_take.py
                                                                       (bIsApproved = true)

 retarget + bake ────────────► retarget_and_bake_blocking_take.py
                                  reads scratch pose track
                                  runs IK Retargeter (proxy skeleton → production skeleton, §5/ADR 25)
                                  WriteSkelAnimCache(...) → temp .usda (UsdSkelAnimation, joint order
                                    matched to master's authored `joints` token array — §5)
                                                                    │
                                                                    ▼
                              animlib.create_anim_take  →  animlib.load_skel_anim_to_layer  →
                              animlib.activate_take                                    (existing,
                                                                                         unmodified)
                                                                    │
                                                                    ▼
                              shot's `lay` layer: over "Animation" (prepend payload = @take_vNNN@)
                              — payload-only, per Theatre's existing hard skel-binding split. Master's
                              static binding (rel skel:animationSource + def SkelAnimation) is
                              untouched — it already exists for the production character from
                              primlib.add_asset / stagelib.bind_skel_topology_to_master.
```

**UE-coords contract, applied at every boundary crossing** per CLAUDE.md's non-negotiable rule:
`place_mark`'s location/facing are UE cm/degrees straight through (no USD yet, nothing to convert).
`SolveBlockingPath`/`score_mark_candidates` operate entirely in UE coords (Recast/NavMesh natively
is UE-space, so this is the *only* leg of the pipeline with no conversion at all). The retarget/bake
step is where `usd_conversion_utils.py`'s `ue_rot_to_usd_world`/`ue_loc_to_usd` (Maya rig convention:
forward=+Y, right=-X, up=+Z for the non-camera production character) apply, exactly like every other
`animlib` write today — no new conversion logic, reuse what's there.

---

## 5. Skeleton mapping: proxy → production retarget

### 5.1 IK Retargeter sufficiency verdict — CONFIRMED, with one named gap

Verified against this exact 5.8.0 checkout (not general UE knowledge): `Engine\Plugins\Animation\IKRig`
is **one plugin** (runtime `IKRig` + `IKRigEditor` + `IKRigUAF`), not two as the brief guessed.

- **Automatable path exists.** `FIKRetargetProcessor::RunRetargeter` (`IKRig/Public/Retargeter/IKRetargetProcessor.h:406,413`)
  is the runtime retarget math; `UIKRetargeterController` (`IKRigEditor/Public/RetargetEditor/IKRetargeterController.h:38-41`)
  is a `BlueprintType`/`BlueprintCallable` asset-authoring API, proven Python-reachable by a
  **shipped engine example**: `Engine\Plugins\Animation\IKRig\Content\Python\ik_rig_asset_query.py`.
  Both the per-skeleton `UIKRigDefinition` and the source↔target `UIKRetargeter` are ordinary
  `UObject` assets — pre-authorable once per character pair, not requiring live interaction per run.
- **Named limitation:** `UIKRetargeterController` lives in the **editor-only** `IKRigEditor` module —
  fine for Theatre.exe (it's `TargetType.Editor`) but confirms this cannot run in a packaged/shipping
  build, which is not a concern for this feature (Theatre is editor-only end to end).
- **Genuinely unresolved, flagged rather than guessed:** whether `IKRig`'s `.uplugin` is actually
  compiled into Theatre.exe's explicit `EnablePlugins` allowlist (`TheatreEditor.Target.cs:65-183`)
  was **not verified this session** — this is a concrete pre-implementation check, not an assumption.
- **Genuinely unresolved, flagged rather than guessed:** whether running the retarget math itself
  (`FIKRetargetProcessor::RunRetargeter`) is reachable outside the anim-graph node
  (`AnimNode_RetargetPoseFromMesh`), or whether retargeting must be executed by ticking an AnimBP
  containing that node and capturing its output pose per frame, was **not verified this session**
  (the spike confirmed asset *authoring* is Python-reachable; it did not confirm the *execution* path).
  **Recommended default, not yet build-verified:** drive it the second way — add a hidden second
  `USkeletalMeshComponent` on the production character's mesh, with an AnimBP containing
  `AnimNode_RetargetPoseFromMesh` sourcing the live Manny proxy component in the same rehearsal tick
  loop, and capture its output pose per frame exactly the way `UTheatreWaypointTake.cpp`'s existing
  `FWaypointCaptureWorker` already captures per-frame bone transforms today
  (`TheatreWaypointTake.cpp:249-260`, `GetBoneTransform` loop) — just retargeted-source instead of
  raw self-bones. This reuses proven capture code and needs no new retarget-math C++ wrapper, only a
  capture point. Confirm with a short build spike before committing (§7).

Full decision and rejected alternatives: `25-ADR-skeleton-retarget-and-layer-placement.md`.

### 5.2 Where retargeted output lands in the layer split

**The scratch/proxy-space pose track (Manny rig, before retarget) is never composed into
master/lay/clip.** It lives only as an in-session/scratch cache (an in-memory array or a throwaway
temp file, not sublayered anywhere) until retarget produces production-skeleton data. This is a
hard requirement, not a stylistic choice — Theatre's skel-binding split (CLAUDE.md, "do not remix")
has zero tolerance for stray skel content in `scene_clips` or an unrelated skeleton's data leaking
into `master`/`lay`.

**After retarget**, the output is **just another animation take**, authored exactly like a
DCC-exported one:

- **`master`** — untouched. The production character's static binding (`rel skel:animationSource`,
  `def SkelAnimation "Animation"` with `joints`/`scales`) already exists from
  `stagelib.bind_skel_topology_to_master`, authored when the character was originally added via
  `primlib.add_asset`. This feature adds no new master authoring.
- **`lay`** — gets the new take exactly like `animlib.load_skel_anim_to_layer` already does for any
  animation source: `over "Animation" (prepend payload = @cache@</Animation>)`, no `rel`, no `def`.
  Zero new authoring pattern.
- **`scene_clips`** — untouched, as always: no skel content, ever.

**Correctness requirement (concrete, not hand-waved):** `WriteSkelAnimCache`'s output joint order
**must match** the `joints` token array already authored in `master` by
`bind_skel_topology_to_master` for this character. The write function reads that array back
(the same lookup `animlib._resolve_skel_anim_leaf`/`_read_cached_skel_leaf` already perform) before
emitting translations/rotations/scales, so the retarget output can never silently misalign joints
against the existing master binding.

---

## 6. Agent Stack integration & the human-approval gate

**No new agent, no new protocol.** `Tools/AgentHost/agents/registry.py` shows the existing hierarchy:
`jeeves → dunia → [niepce, ollie, lumiere]`, `jeeves → [marco, metatron, mr_data]`. `ollie` already
owns `["coordinate_safety", "animation", "timing"]` skills (`registry.py:48`) — the natural, existing
home for this feature's reasoning. **Concrete required change:** add `blocklib.*` entries to
`Tools/AgentHost/agents/allowlists/ollie.json`, following the existing glob-pattern convention
(`"primlib.*"`, `"querylib.*"` per `ARCHITECTURE.md`'s documented allowlist format). No new sub-agent
class, no new runner.

**Human-approval / infeasible-mark negotiation rides the existing `clarification_needed` contract**,
per CLAUDE.md's documented NDJSON `final` event (`status: "ok" | "clarification_needed"`). When
`solve_blocking_take` produces any leg with `bUsedAlternative=true` or a Metatron plausibility
warning, Ollie (via Jeeves) surfaces this as a `clarification_needed` final with the per-leg
rationale text already computed by `score_mark_candidates` — **no new UI, no new protocol field**,
just populating the existing `clarification.questions` shape with this feature's content. Approval
after a successful rehearsal is a normal user action against the take's `bIsApproved` flag (a button
in the mark panel or a chat-relayed confirmation) — again, no new mechanism.

### 6.1 Metatron — real discrepancy found, flagged rather than papered over

The brief describes Metatron as "existing live project-style/continuity agent" providing
speed-plausibility gating. **The actual shipped code contradicts this framing.**
`Tools/AgentHost/agents/metatron.py`'s own docstring: *"MetatronRunner — script breakdown
specialist... Pure LLM analysis — no tool calls or scene mutations."* Its `run()` method takes raw
screenplay text and returns an LLM-generated breakdown string — there is no tool-calling surface, no
scene/motion data path, nothing resembling a speed-plausibility check anywhere in this file or in
`registry.py`'s wiring of it (`metatron`'s skill list is empty — `registry.py:51`).

**This design does not invent a Metatron internals to compensate.** Per the task's own instruction
not to guess at a system not owned by this design, the interface contract Theatre *needs* is defined
here, without assuming it currently exists on the Metatron side:

```
check_speed_plausibility(distance_cm: float, duration_frames: int, frame_rate: float,
                          character_class: str | None) -> {
    "plausible": bool,
    "warning": str | None,
    "source": "metatron" | "no_data"
}
```
Warn-and-allow on `"no_data"` or explicit override, per the brief's closed decision. **This is
flagged in §8 as an open question for Metatron's actual owner** — either this capability is planned
but not yet in this checkout, or the brief's description doesn't match current Metatron scope, or a
different service is meant. Do not build against an assumed API; confirm first.

---

## 7. Build plan (dependency-ordered, for the orchestrator to delegate)

1. **Pre-implementation spike (blocks §2 sizing):** tick-driven (latent automation test, not a
   one-shot script) measurement of `SetBuildBounds` + `Build()` wall-clock for a shot-scoped
   `NavMeshBoundsVolume` against real bb3 collision geometry, once the USD scene is fully spawned.
   Also confirm `IKRig.uplugin`'s `EnabledByDefault`/module inclusion in Theatre.exe's
   `EnablePlugins` list (§5.1).
2. **C++ (unreal-engineer):** `FTheatreMarkSection`, `ETheatreTakeType::BlockingTake`,
   `UTheatreBlockingTake`, `ATheatreBlockingProxyActor` (extends `ATheatreActor`), and the four new
   `UTheatreStatics` statics (`BuildBlockingNavMesh`, `SolveBlockingPath`, `GetReachableCandidatesNear`,
   `WriteSkelAnimCache`). Depends on (1) only for sizing/confidence, not for the interface shapes.
3. **Python (python-engineer):** `theatre_py/python/blocklib/*` per §3.2, plus the `_LIBS` tuple
   edit in this plugin's `theatre_dispatch.py`. Depends on (2)'s statics existing (reflection calls).
4. **Retarget spike (unreal-engineer):** resolve the open question in §5.1 — `AnimNode_RetargetPoseFromMesh`
   capture vs. direct `FIKRetargetProcessor` call — before `WriteSkelAnimCache`'s exact input shape
   is finalized.
5. **Agent Stack wiring:** `ollie.json` allowlist entries (§6), Metatron contract confirmation with
   its owner (§6.1) — can proceed in parallel with (2)-(4).
6. **UI (frontend/unreal-engineer, Slate):** `STheatreBlockingMarkPanel` — mark placement + review,
   following the outliner's read-snapshot/route-through-take-methods convention (§3.1). Depends on (2).
7. **QA (qa-engineer):** end-to-end validation against the acceptance criteria — the Kattappa
   walk-and-lift shot0010 substitution test, and the "never silently drop/succeed" invariant test
   (force an infeasible mark, assert `bUsedAlternative` + non-empty `Rationale`, never a silent
   `bSolved=false` with no explanation).

---

## 8. Risks & open questions

### 8.1 NEW — project memory's `J:\bb3` path is stale; live catalog is on `T:` only

Prior project memory (`project_bb3_usd_recomposition.md`, `project_theatre_memory_anchor.md`)
states `PROJECTS_ROOT_DIR=J:/` and a `J:\bb3` root. This session's spike found `J:\bb3` **does not
exist** — only an empty `J:\__bb3\` — while the real, live, ~191-asset bb3 catalog is mounted at
`T:\bb3\publish\`. This is a factual correction surfaced by direct filesystem verification, not
assumed. **Action for the lead:** confirm which is authoritative and update the memory note; this
design was written against `T:` as ground truth.

### 8.2 NEW — rehearsal tick-liveness depends on an unverified assumption about Theatre.exe's viewport

Per §2.4: the in-world simulator pattern this design adopts inherits a dependency on *some*
realtime-viewport-client existing for the persistent editor world to tick at all. Theatre.exe is
presumably always running a realtime viewport while active, but this was **not empirically
confirmed this session** for the specific case of an agent-triggered rehearsal running while the
user's attention (and possibly viewport focus) is elsewhere (e.g., in the chat panel). Concrete,
buildable mitigations exist (force-realtime during rehearsal, or an explicit manual tick pump) —
this is a two-way door, not a blocker, but an implementer should not silently assume it's fine.

### 8.3 NEW — pre-existing, unrelated Theatre bug surfaced incidentally

`Native Gameplay Tag 'Foley.Event.Jump' defined in 'Theatre'. The module type is 'Editor' but needs
to be 'Runtime' or 'RuntimeAndProgram'` fires as a handled ensure on every editor start
(`TheatreAudioStatics.cpp:13`). Unrelated to this feature; flagged because it was seen twice during
verification and appears to be a real, if non-fatal, existing defect worth its own ticket.

### 8.4 Carried over from the brief, still open

- **Recast tile-bake wall-clock at production scale** — genuinely unmeasured (§1.1). Do not let this
  design's "cache per shot" mitigation be mistaken for "therefore it's fast" — it isn't validated
  either way yet. §7 item 1 is a hard prerequisite before committing to a cost budget for the
  pathfinding component.
- **Coverage of collision proxies across the existing asset library** ("most, not all," per the
  brief) — silent gaps mean silent obstacle-avoidance holes. Not addressed by this design (the brief
  explicitly ratifies silent exclusion of uncollided geometry as acceptable for a filmmaking tool) —
  restated here so it isn't lost.
- **ARDY's commercial license terms** — explicitly out of this architecture's scope; needs a
  legal/IP owner, not an architecture answer. Not touched here.
- **Metatron's actual owner must confirm or correct the interface in §6.1** — this design does not
  invent Metatron internals, and the discrepancy found (§6.1) is real, not a misreading.
- **IK Retargeter execution path** (§5.1, §7 item 4) and **IKRig plugin inclusion in Theatre.exe**
  (§5.1) — both named as required pre-implementation confirmations, not assumed.
