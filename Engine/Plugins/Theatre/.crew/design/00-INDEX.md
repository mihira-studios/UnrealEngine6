# Design record — index and status

**Purpose:** tell a reader which documents are live and which are historical *without reading them.*
Superseded ADRs are kept on disk deliberately — several hold the evidence base for decisions the
current design treats as settled fact. A banner at the top of each says so.

**Convention:** revisions supersede in place by number (25 → 28 → 29; 23 → 30 → 33). Superseded
documents are never deleted; they get a `⚠ SUPERSEDED` banner naming the successor and stating which
decisions, if any, survive.

Last updated: 2026-09-02.

---

## Agent-driven procedural character blocking (21 → 35)

The active initiative. Read in this order: **21** (scope) → **22** (spine) → **33** → **34** → **35** →
**32** → **28** + **29**.

| # | Document | Status |
|---|---|---|
| 21 | Brief — agent-driven procedural animation | **LIVE** — approved. Amendments A3 (2026-08-21) and A5/A6 (2026-08-25) lead-ratified. **A6 changed an approved acceptance criterion** — read the amendments, not just the body. Amendment A2's "kill shot resolved" is a *pivot*, not a measurement; read it with ADR 30's evidence base. **Amendment 2026-08-27 (A7/A8/A9) is lead-ratified**: A7 WIDENS A5 — the shot envelope is now 10-15 s, not 3-5 s, which is what makes A8 (plausible human paths, not shortest paths) affordable at all; A9 accepts the cold-gather cost. A7 also invalidates the derivation behind MaxHopDistanceCm 5000 - do not restore it without re-deriving per shot. |
| 22 | Architecture — the spine | **LIVE with dead sections.** §1 (navmesh) superseded by 30 → 33. §5.1 (IK Retargeter) superseded by 28. §3/§3.1/§3.2/§4 amended by 33 D9 — **§3.1's `Rationale` comment is now actively wrong**, see 33 D9. §5.2 and §6 stand. |
| 23 | ADR — NavMesh scoped bake | ⚠ **SUPERSEDED** by 30, then 33. Only D1 survives (*never bake the whole stage*). **Retained for the `UNavigationSystemV1` failure-mode evidence** — the record behind "no nav mesh volumes, ever." Retention ruled 2026-08-25. |
| 24 | ADR — proxy rehearsal execution environment | **LIVE.** In-world simulator, no PIE, no synthetic preview world. Amended by 32 D2/D7. |
| 25 | ADR — skeleton retarget & layer placement | ⚠ **SUPERSEDED** in full by 28. **D2 (layer placement) survives via 28's inheritance and is still authoritative.** Retained for the asset-transience verification — the record behind "no built-in retargeting." Retention ruled 2026-08-25. |
| 26 | ADR — intent-preserving mark relocation | ⚠ **DEAD FOR v1** — ruled 2026-08-25, superseded in full by 33 D9 + brief A6. Infeasible marks are reported, never relocated. **Do not build** `GetReachableCandidatesNear`, `score_mark_candidates.py`, or `bUsedAlternative`. |
| 27 | ADR — action gap-filler interface | **LIVE**, untouched. The ARDY/MHA seam. One-way door, ratified as such. |
| 28 | ADR — bone-map FK transfer (rev 2 of 25) | **LIVE and now implementable.** Both silently-wrong-output forks were closed on 2026-09-02 by **ADR 32 Amendment A1.3**, which is the ratifying text — read it, not this file's D1, for the transfer math. D1's bare local-rotation copy is **replaced by delta-from-rest**; the multiplication convention is pinned (column-vector, rightmost-first) and enforced **by a required unit test, not by prose**; capture moves to `RTS_ParentBoneSpace`; `rest_pose` joins the bone-map schema. **D3 step 1's "no new position field" simplification is WITHDRAWN** — it depended on world-space capture. D3 otherwise superseded by 29. |
| 29 | ADR — two-bone analytic IK correction | **LIVE.** Supersedes 28 D3 only. Lead forcing ruling 2026-08-17. |
| 30 | ADR — direct Recast/Detour corridor bake | **PARTLY SUPERSEDED** by 33. Live: D1, D2, D3 (with 33 T4's correction), D4, D7a, D10, D11, D12. Dead: D5–D9. **Retained for its evidence base** — the seven wrapper failure modes. |
| 31 | ADR — launcher-owned splash | **ACCEPTED** 2026-08-21. Unrelated to this initiative. |
| 32 | ADR — proxy skeleton, GAS scope, driving mechanism | **LIVE. Amendment A1 (2026-09-02) is LEAD-RATIFIED and is now the operative text for D3, D8 and D9** — read A1 before the body, which it supersedes on all three. A1.1: the payload goes to a sibling **code + content** plugin (the body recommended content-only; a module dissolves the cross-boundary reference cost), with a **seam table** — schema and nav stay in `Theatre`, execution and payload move — and approval to deprecate `ATheatreActor` **while retaining its per-shot-prim spawn hook**. A1.2: **gait is DERIVED** (peak speed off a trapezoidal profile, not the mean) with an authored override; crouch deferred to v2; **infeasibility is a reported verdict, never a clamp**. This **unblocks ADR 35 D7** — it was never really waiting on an enum. A1.3: delta-from-rest ratified with all four sub-answers. A1.5: marks persist **on the take struct** (option b) — ruled *"as of now"*, so **revisitable**, with the provenance gap **explicitly accepted**, a **required** layout-version drift stamp, the struct in `Theatre` (not the plugin), and four binding schema constraints (value data only — no object refs; **intent only, no solve results**; USD-expressible fields; schema version int) that keep migrating to USD a serializer swap. **Amendment A1 is fully ratified — no open items remain in it**, and `FTheatreMarkSection` is unblocked to write. Body open items 2, 5, 6, 7, 8, 9 unaffected. |
| 33 | ADR — bounded-AABB nav solve + spike-1 build plan | **LIVE, pending ratification.** Supersedes 30 on scoping and 26 in full. Carries the spike-1 build order and six verified implementation traps. Checklist items 7 and 8 already ruled. **Amendment A1 (2026-08-26) is LEAD-RATIFIED and binding** — nav area policy (D10) and coincident-surface merge (D11), plus the first real gather-run evidence base. Read A1 before touching sub-step 3; it retires the `__flipped`-count winding heuristic and forbids a mesh-simplification step. **Amendment A2 (2026-08-26/27) is BUILT AND VERIFIED BY RUN but PENDING RATIFICATION** - adds D12 (snap tolerances DERIVED from the erosion inset, never chosen), D13 (two-phase mark-anchored layer pruning; three recorded attempts, two of them attractive and wrong), D14 (median filter, symptom treatment only) and D15 (own snap candidate ranking; findNearestPoly referencePt is FORBIDDEN - it silently re-anchors the query and voids both extent tests). Read A2 before touching TheatreNavQuery or the anchor radius. |
| 34 | ADR — nav geometry source: provenance gate + render-geo substitution | **LIVE, pending ratification.** Built and measured 2026-08-27. Amends the gather's contract (ADR 30 D2/D3/D4, ADR 33 D1) and supersedes nothing. **The defect it fixes is the sharpest silently-wrong-output case this initiative has hit** — env collision authored as placeholder planes, so Recast built walkable floor through a cliff with every count reading success; ADR 30 D4 does not cover it because the collision is present and lying, not missing. D2 (USD provenance gate) makes the stage the sole authority on scene membership; D4 makes nav baking **permanently editor-only**. **Checklist item 8 is a conflict with an approved brief-21 constraint and needs a ruling before acceptance.** |
| 35 | ADR — path generation: comfort margin + waypoint hygiene | **LIVE, pending ratification.** Written 2026-08-27 and the **first ADR in this family built on measured data rather than reasoning**. Implements brief 21 A8. Key results: every waypoint sits at **0.0 cm** boundary clearance (structural, not bad luck); the two A8 defects do NOT co-occur (long paths are straight, cluttered paths hug); a comfortable 60 cm costs **0.5% on open paths and ~10% on cluttered ones**. **Curve fitting is DEFERRED (D1)** — motion matching does the smoothing and the shipped follower punishes dense sampling. **D7 is the one-way door**: a custom `IPoseSearchTrajectoryPredictorInterface`, which is `Experimental` in 5.8. Retires three candidate approaches from the working notes, including "push away from the nearest edge," whose normal is degenerate at every waypoint. |

| 36 | Build worklist — procedural blocking Parts 0–3 | **LIVE.** The execution plan, created 2026-09-02 from the lead's three-part split (GAS migration → animate on path → USD transfer) and restructured on three findings: the payload commit was ordered before the audit that sizes it; **the D4 polyline spike (zero production mileage engine-wide) was buried in Part 2 and is now Part 0a**, testable today with no GAS content; and the `RTS_ParentBoneSpace` capture fix belonged to Part 2, not Part 3. Carries D4's six hard requirements and the warning that **skipping the `UWalkingMode` swap makes the spike return a false negative on its own question.** A worklist, not a design record — ADRs win on conflict. |

### Load-bearing state, 2026-09-02

- **The 2.7 GB payload NEVER ENTERS THE ENGINE FORK'S GIT HISTORY — A1.1(ii), revised 2026-09-02.**
  Code is committed at `Engine/Plugins/TheatreProxyAnimation/`; `Content/` comes from a new
  `External/TheatreProxyAnim` submodule, copied in at setup, mirroring `TheatreBranding`. **Body D3's
  "submodules add overhead" rejection is VOID — `TheatreBranding` is already a submodule, the overhead
  is paid.** A `V:`-hosted store was rejected as source of truth: no version pinning, and `J:` already
  went unmounted on this project. Payload measured: `Characters/UEFN_Mannequin/` = 2.7 GB of GAS's
  5.5 GB at `C:/Unreal Projects/GameAnimationSample`.
- **`Setup.bat` is Epic-owned and the studio block has already vanished from it once.** Fixed
  2026-09-02 (A1.1(iii)): studio steps moved to a new `Theatre_Setup.bat` at the fork root; `Setup.bat`
  keeps one guarded `call` + errorlevel check. Same reasoning that put the plugin allowlist in
  `EnablePlugins`. **Seven plugins are verified missing from `TheatreEditor.Target.cs:45`** — the five
  open items 5–6 named, plus `RigLogic` and `HairStrands`, which they did not.
- **THE ANIMATION HALF IS NOW UNBLOCKED ON DECISIONS AND STILL AT ZERO LINES OF CODE.** ADR 32
  Amendment A1 (2026-09-02) ratified D3, D8 and D9 — the three decisions that were gating everything
  downstream of the nav solve. A `grep` over `Source/` for `retarget|proxy|rehears|bonemap|gait` still
  returns **nothing**. The gap is now execution, not authority.
- **ADR 35 D7 is no longer blocked.** It was recorded as waiting on ADR 32 D8's `ETheatreMarkGait`.
  A1.2 makes gait a *derived* solve result, and the derived speed profile **is** D7's trajectory
  input — so the dependency dissolved rather than being satisfied. ADR 35's D4 → D2 → D5 → D6 → D9
  build order was never blocked on ADR 32 at all.
- **A1.5 is RULED and nothing in ADR 32 is open any more — mark code is unblocked.** Marks persist on
  the take struct (option b), ruled *"as of now"* and therefore revisitable. **The provenance gap is
  accepted, not overlooked:** marks in a `.uasset` have no version relationship to the animation they
  produce in `lay/layout/{ver}/`. Required mitigation is a **layout-version stamp that warns loudly on
  mismatch** — same shape as `rest_pose`: make it detectable since it is not prevented.
- **Two facts that decided A1.5, both worth not rediscovering.** (1) `UTheatreShots` is a
  `UPrimaryDataAsset` (`TheatreShots.h:29`) and takes are instanced subobjects, so take data **does**
  persist — the "no `ULevel`" argument applies to *actors* only. The `ATheatreWaypoint` defect is
  narrower than it looks: the section persists fine, the `TSoftObjectPtr` **target** does not.
  (2) **`WriteToUsd` is never called** — declared at `TheatreTakeBase.h:168`, overridden once at
  `TheatreWaypointTake.cpp:458`, zero call sites, and no `ReadFromUsd` exists at all. The one
  implementation writes baked *output*, never the `Waypoints` *input*. USD-backed takes are
  aspirational, which is what made the USD option real build time rather than reuse.
- **Binding on the mark schema (A1.5.4), so the deferred USD migration stays cheap:** value data only,
  **no object references of any kind** (prim-path strings instead — the lesson is already written down
  at `TheatreTakeBase.h:51`); **marks hold intent, never solve results**; every field USD-expressible;
  schema version int from the first commit.
- **`ATheatreActor` is approved for deprecation, but it is not dead code.** It is spawned on every
  shot load — `UpdateShotActors()` (`TheatreTimeline.cpp:403`) from `LoadShot` (`:769`), one per
  `ShotPrims` entry. Nothing drives it and `ShotActors` is `Transient`, so it is inert; but removing
  it is a six-call-site refactor and the per-shot-prim spawn hook must survive it.

### Load-bearing state, 2026-08-27 (still current except where 2026-09-02 supersedes)

- **SPIKE 1 IS COMPLETE.** All five sub-steps (gather → Recast build → Detour init → snap → findPath)
  are built and running against bb3 `sq01`: marks to path in **13.9 ms**, 19 automation tests green
  under `Theatre.Blocking.*`. Routing around obstacles is visually confirmed by the lead. **The nav
  half of this initiative exists; the animation half — 24, 27, 28, 29, 32 (proxy rehearsal,
  gap-filler seam, bone-map FK transfer, two-bone IK, proxy skeleton/GAS) — has never been
  compiled.** That asymmetry is the single most important thing to know before planning work here.
- **Four decisions are lead-ratified off real runs** — ADR 33 D10/D11 (A1, 2026-08-26), and brief 21
  A7/A9 (2026-08-27: shot envelope widened to 10–15 s, cold-gather cost accepted). ADR 33 A2 (D12–D15)
  is **built and verified by run but awaiting ratification**.
- **Path generation is designed and measured — ADR 35.** The stale pre-substitution reference artefact
  has been superseded by real measurements on two post-substitution runs; the naturalness phase now has
  an evidence base rather than a single remembered path. Curve fitting is deferred, comfort margin is
  costed, and the one open ruling is D7 (Experimental engine interface).
- **Superseded, kept for the reasoning: the path REFERENCE ARTEFACT was PRE-SUBSTITUTION and
  stale** — its waypoints and its 26% detour predate render-geometry substitution, which took the
  navmesh from 49 walkable triangles to 10,686. Re-measure before designing against it.
- **The geometry-source mechanism is now documented in ADR 34** — USD provenance gate plus
  render-geometry substitution via `UStaticMesh::GetMeshDescription(0)`, which took the navmesh from
  49 walkable triangles to 10,686. **Its checklist item 8 is an open conflict with an approved brief-21
  constraint** ("pathfinding must run against the actual authored scene's collision geometry, not a
  stand-in") and needs a lead ruling; no brief text has been edited pending it.
- Ratified so far: brief 21 and its amendments A3/A5/A6/A7/A9, ADR 30 D4, ADR 31, ADR 33 checklist
  items 7–8 and A1 (D10/D11), and six lead forcing rulings — IK Retargeter rejection and two-bone IK
  (2026-08-17), the Recast pivot (2026-08-20), `/Theatre/` over `/Game/` for proxy content, and
  FR1–FR3 + ADR 26's death (2026-08-25). Plus the 2026-08-27 ruling that **marks at prim origins are
  a test-harness artefact** — a production-tolerance refusal on one is the system answering correctly,
  not a bug to tune away.
- Everything else reads **Proposed — awaiting lead ratification.**
- Two settled facts the whole design rests on, each evidenced in a *superseded* document:
  default nav mesh volumes do not work in a Theatre scene (23), and built-in retargeting cannot
  reach transient USD-generated skeletons (25). Those two files are why deletion was declined.

---

## Earlier clusters — topic groupings, statuses not re-verified in this pass

Listed for navigation only. No supersession claim is made about documents not read during this
index's authoring; check each file's own header before treating it as live.

| Range | Topic |
|---|---|
| 01–03, 10, 11 | Outliner MVVM redesign — notice-diff de-risk, architecture, migration plan, 3.1.0 merge brief, styling inventory |
| 04–09, 12 | USD recomposition cost, Nanite pre-warm / DDC posture, content-revision stamp (07 → 08 rev pair), content-keyed memo scoping |
| 13–20 | Camera promotion & DCC import, camera console (input context stack, native tracking, panel, HUD, sensor schema, worklist, take mode) |

---

## Run-state ledgers

`.crew/RUN-STATE*.md` are orchestrator run ledgers, not design records. `RUN-STATE.md` currently
tracks the ADR 32 authoring run (complete; awaiting the lead's checklist ruling). They are working
notes and go stale — prefer the design documents above as the record.
