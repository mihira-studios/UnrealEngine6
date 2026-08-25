# ADR — NavMesh Bake Strategy: Shot-Scoped, Cached, Not Whole-Stage

> ## ⚠ SUPERSEDED — HISTORICAL RECORD ONLY. DO NOT BUILD AGAINST THIS DOCUMENT.
>
> **Superseded by** `30-ADR-direct-recast-corridor-bake.md` (mechanism, in full) and then by
> `33-ADR-bounded-aabb-nav-solve.md` (scoping unit). **D1 is the only decision that survives**, and it
> survives in both successors: *never bake the whole stage.*
>
> **Retained deliberately, not out of inertia.** This document holds the empirical spike numbers and
> the source-grounded account of why Epic's `UNavigationSystemV1` / `ANavigationData` /
> `ANavMeshBoundsVolume` wrapper cannot be used in a Theatre scene. That evidence is the *reason* the
> "no nav mesh volumes, ever" constraint is treated as settled fact. Deleting it would leave the
> project's most load-bearing premise with no record of how it was established.
>
> Read it for the evidence. Take no decision from it except D1.

**Status:** SUPERSEDED (was: Proposed — awaiting lead ratification). **One-way-ish door** (see "Why one-way" below —
technically reversible, but every downstream component of this feature is sized against it).
**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §1 (the
empirical evidence and full spike report summary). This ADR is the ratifiable decision; the design
doc §1.1 is the evidence.
**Context version:** UE 5.8.0 exact, this checkout (`C:\dev\UnrealEngine`); bb3 production catalog
at `T:\bb3\publish\sequences\sq01\`, spiked live this session by `unreal-engineer`.

---

## Context

The brief flagged NavMesh bake performance on a real, dense production set as a "kill-shot
candidate" — completely unvalidated before this session. A live spike was run against the real bb3
catalog (one sequence: cave/cliff environment + 3 hero characters, not the full ~191-asset
production set — `J:\bb3` referenced in prior memory does not exist; the live catalog is on `T:`
only, a correction recorded in the main design doc §8.1).

**What the spike found:**
- Cold USD import/Nanite-cook of that one sequence: 153–217s wall-clock; warm (OS filesystem cache
  only): 66s. Individual meshes: 9.8–10.8M triangles, 40–52s Nanite build each, 5.6–6.8GB transient
  memory estimate each.
- The actual Recast tile-bake wall-clock was **not obtained** — the spike never reached a state with
  spawned collision-bearing actors within a single synchronous script invocation (a genuine, useful
  negative finding about how UE's USD-actor-spawn continuation and Slate/game-thread ticking
  interact with one-shot commandlet-style invocations, not a dead end).
- Source-grounded, unambiguous: `UNavigationSystemV1::Build()` (`NavigationSystem.cpp:4441`)
  unconditionally calls `RebuildAll()` (`:4492`), dirtying every tile of every registered
  `ANavigationData` (`:4846-4870`). No incremental "only what changed" mode exists on this path.
  `bWholeWorldNavigable` is explicitly disabled by the engine itself ("currently broken... not sure
  we can make it efficient," `NavigationSystem.h:366-371`).
- A region-scoped primitive already exists in the engine — `UNavigationSystemV1::SetBuildBounds()`/
  `BuildBounds` (`NavigationSystem.h:427-429,749`, `NavigationSystem.cpp:2443-2446,4485-4488`) — but
  it is a plain virtual C++ method, **not** a `UFUNCTION`. Not Blueprint- or Python-reachable today.

---

## Decision — shot-scoped bake, cached per shot, new C++ surface required

**D1. Never trigger a whole-stage `UNavigationSystemV1::Build()` from this feature.** Every bake this
feature triggers is scoped to a bounding volume, never the full loaded stage.

**D2. Bounds are derived automatically from the shot's own prim set** — the aggregate AABB of
`UTheatreShots::ShotPrims`, computed the same way `querylib.get_bounds_centroid` already aggregates
AABBs elsewhere in this codebase, expanded by a fixed walk-margin (default 500cm, a tunable
constant, not itself escalated — a two-way door). This satisfies the brief's "no manual per-asset
settings exposed to end users" constraint: the human never marks anything as "ground" or names a
bake region; it falls out of the shot's already-existing prim membership.

**D3. New required C++ surface** (does not exist today): `UTheatreStatics::BuildBlockingNavMesh(FBox Bounds)`,
a `UFUNCTION(BlueprintCallable)` wrapping:
```cpp
NavSys->SetBuildBounds(Bounds);
NavSys->Build();
```
This is the concrete change that makes the engine's own existing (but unreachable) scoped-build
primitive usable from the Python dispatch surface, via the same `unreal`-reflection convention
`utils/ue_bridge.py` already establishes for Theatre UObject access from Python.

**D4. Cache per shot; rebuild only on geometry change, not on every solve request.** A session-scoped
dirty flag per shot (not a persisted USD stamp — this is transient editor-session state, analogous
in spirit but not mechanism to the memo pattern already ratified in
`.crew/design/07-ADR-contentrevision-stamp.md`'s C2/C4: fall through to a real rebuild on any
uncertainty, never assume stale data is still valid). Triggers for rebuild: no navmesh baked yet for
this shot; the shot's `ShotPrims` set changed; a prim's transform or collision inside the shot bounds
changed since the last bake.

**D5. The Recast tile-bake wall-clock itself remains an open, named prerequisite**, not an assumed
number. Before the pathfinding component's cost budget is locked into an implementation plan, a
tick-driven harness (a latent `FAutomationTestBase`, not a one-shot script — the spike's own failure
mode proves why a one-shot script can't observe this) must measure `BuildBlockingNavMesh` wall-clock
against a real, fully-spawned bb3 shot. This ADR does not claim the mitigation makes bake cost
acceptable — only that it bounds the *blast radius* of whatever that cost turns out to be to one
shot's geometry instead of the whole production catalog.

### Why one-way(-ish)

Reversing D1–D3 later (e.g., discovering shot-scoping is unnecessary because Recast on bb3-scale
collision turns out to be cheap) is technically cheap — it's a config/call-site change, not a schema.
What makes it worth ratifying explicitly rather than treating as a two-way default: every downstream
component (the pathfinding call shape in `solve_blocking_take.py`, the rehearsal timing model, the
UI's expectations about solve latency) gets built assuming a bounded, cached bake, not an
always-fresh whole-scene one. Changing the shape later means touching every caller, not flipping one
flag — hence "one-way-ish," not a hard one-way door like a published schema.

### Rejected alternatives

- **Whole-stage `Build()` per solve request.** Rejected outright — no incremental mode exists on
  this path (source-confirmed), and even setting aside the unmeasured Recast cost, the precondition
  (a fully-spawned, Nanite-cooked bb3-density scene) alone costs 65–217+ seconds per the spike. Doing
  this per solve iteration is unjustifiable regardless of the missing Recast number.
- **Live/incremental per-mark revalidation** (an always-warm navmesh, incremental cascading
  revalidation as marks are dragged). This is the brief's own already-closed decision
  ("batch solve-then-report... too big a bet pre-NavMesh-cost-data") — this spike's inconclusive
  Recast number, if anything, reinforces that the bet remains unjustified, not less so. Not
  reopened here.
- **Coarser navmesh / reduced tile size as the primary mitigation.** Considered, but rejected as the
  *first* lever: it trades pathing fidelity for bake speed without addressing the structural problem
  (whole-scene dirtying). Scoping the *bounds* first is strictly better — it reduces both the tile
  count *and* the geometry-import precondition cost simultaneously, and fidelity-vs-speed tuning
  (tile size, cell size) remains available as a *second* lever within the shot-scoped bake if D5's
  measurement shows it's still needed. Not discarded — deferred and subordinate to D2/D3.
- **Precomputed offline bake as a separate pipeline step** (à la a farm/commandlet pattern, mirroring
  `.crew/design/05-ADR-ddc-cache-posture.md`'s deferred "(b) farm" for DDC prewarm). Rejected for v1
  specifically because shot-scoped, cached, on-demand bakes are cheap enough in *blast radius* (one
  shot, not 191 assets) that an offline farm step is very likely unjustified complexity — but this is
  exactly the kind of call D5's actual measurement should confirm or overturn. Recorded as the
  natural escalation path if D5 comes back expensive even at shot scope.

---

## Consequences

- **Positive:** no naive whole-scene bake ships; blast radius of any bake is bounded to one shot's
  geometry, consistent with the brief's "no manual classification" constraint (bounds derive
  automatically from `ShotPrims`); reuses an existing engine primitive (`SetBuildBounds`) rather than
  inventing a new spatial-partitioning scheme; the caching posture mirrors a pattern this team
  already trusts (ADR 07's "slow-but-correct, cache once" philosophy).
- **Negative / accepted:** a new C++ surface must be built and maintained (`BuildBlockingNavMesh`) —
  small, but real; the actual bake cost at shot-scope is still unmeasured, so this ADR ratifies a
  *strategy*, not a proven performance number — D5 must close before implementation cost estimates
  are trusted.
- **Deferred:** coarser-tile / reduced-cell-size tuning if D5's measurement shows shot-scoped bakes
  are still too slow; an offline farm-style prewarm if even that isn't enough. Neither is designed
  here — both are named escalation paths, gated on measurement, not built preemptively.

---

## Ratification checklist for the lead

1. **D1–D3 accepted?** Shot-scoped bounds, automatic derivation from `ShotPrims`, the new
   `BuildBlockingNavMesh` C++ surface.
2. **D4 accepted?** Session-scoped cache-per-shot with the three named dirty triggers.
3. **D5 accepted as a hard prerequisite?** No cost budget for the pathfinding component is locked in
   until a tick-driven harness produces a real Recast wall-clock number at shot scope against real
   bb3 geometry.
4. **Walk-margin default (500cm) accepted** as a two-way-door tunable, not escalated further?

> **Ratification record:** _pending._
