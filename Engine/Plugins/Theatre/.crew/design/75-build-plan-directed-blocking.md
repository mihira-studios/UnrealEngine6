# 75 — Build plan: directed blocking + Route take + Blocking mode

Status: **PLAN** (orchestrator, 2026-10-08). Inputs: 65 brief, 73/74 lead rulings, ratified ADRs 67-70 (amendments win), 66 rev 4, 71 spike plan, 72 camera spec (lead implements; dependency only). No code has been written on this track.

Provenance. The phase/slice structure, tiers, models and gates below are **Orchestrator decisions** (transcribed and expanded by the architect, who changed none of them). Verification findings, contradictions and the S0-D command block are the architect's, marked "Architect finding". Nothing here is a lead ruling unless it says so and quotes it. Paths marked **UNVERIFIED** were not confirmed to exist or were not re-read on 2026-10-08. File:line cites were read on 2026-10-08 unless marked "as cited in 66".

---

## 1. Process rules

- **Agents never build or compile.** The lead builds, runs and visually QAs every slice and reports back. Each slice handback ends with a COMPLETE pasteable command block for whatever the lead must run (all CVars, never deltas).
- **code-reviewer is OFF for a slice until the lead has built and tested it.** Reviewers report findings to the orchestrator, who triages and presents them; reviewers never implement.
- **Checkpoint reviews (not per slice):** CR1 after Phase A (schema writers = one-way doors), CR2 after the B gate, CR3 after the C gate and BEFORE any deletion, CR4 after E4 + F1 + F2b (riskiest core), CR5 final. Reviewer model: opus.
- **Ledger:** `.crew/RUN-STATE-directed-blocking.md`, rewritten after every completed slice (status, last-known-good build per the lead, gate outcomes, carried tickets). The coding-crew Stop-hook gate watches `.crew/RUN-STATE.md`, not this file, so this ledger is enforced by discipline. `.crew/RUN-STATE.md` currently holds the GenAnim Phase F ledger whose F2 / F3 / F-gate rows still read NOT STARTED (stale or unfinished, see Open Questions OQ3).
- **Slices:** each slice is one agent run of medium size. Any slice that needs investigation gets a READ-ONLY research pass first (sonnet) that returns findings, then an implementation slice. A previous large research-heavy agent stalled with 0 code; never combine open research and implementation in one agent.
- **Every spawn states its model.** Worker prompts inline the relevant spec excerpt; they never say "go read doc X".
- **Python slices** run their own pytest suites in `theatre_py` (usd-core mocks, doc 53 "53-mock-usd" pattern, `.crew/design/53-mock-usd/`) and ruff; that is not a build. Exact commands per repo convention (UNVERIFIED: no pyproject/ruff config was inspected). `theatre_tools.json` is regenerated deliberately at phase end (CLAUDE.md: the auto-regen cannot be trusted).
- **sq01 (bb3) is off-limits; cor sc_01 is the test stage.** No agent writes under `C:\projects\` or `T:`.
- **Working-tree caution.** These carry uncommitted work and slices must not clobber them: `Source/Theatre/Private/Components/TheatreNavDriverComponent.cpp` and `Source/Theatre/Public/Components/TheatreNavDriverComponent.h` (the S0-D instrumentation: CVar `Theatre.Nav.GroundProbeDiag` at `.cpp:154-155`, diagnostic block at `.cpp:698-742`, state at `.h:762-764`), `Content/Python/scripts/theatre_tools.json`, `Source/TheatreRender/Private/Child/TheatreRenderDataSource.cpp`.

---

## 2. Gates (spikes)

| Id | Who | What | Blocks | Status |
|---|---|---|---|---|
| G-S0D | lead runs (instrumented) | Ground-probe diagnostic, doc 71 S0-D. P1 = a settle hit names a mark-handle actor/component; P2 = root height at START/GOAL is about the sphere top (~15 cm) above stage ground with handles, within 1 cm without | P0 (the fix), the B regression baseline, any height measurement in S1-S4 | **WAITING ON LEAD** |
| G-S1 | lead runs SP1 harness | Montage root-motion hand-off in the fixed-step bake (doc 71 S1-P1..P8). After P0 lands (else no handles near a measured foot) | E4, H1, F2b | not started |
| G-S2 | lead runs SP2 harness | Ragdoll fall + get-up. After S1 | F3 | not started |
| G-S3 | lead runs SP3 harness | Pure MMI for two Theatre pawns (re-scoped by 73-A5): pass = same pair + alignment in two same-process runs, roots within clip tolerance; MMI pair-search timeout 2 s RULED. After S1 | F2b | not started |
| G-S4 | lead runs SP4 harness | Upper-body layer. Independent | lookAt beats and talk beyond timing only | not started |
| G-M | lead runs M1 scripts | Measurement data: `profiles/sit.json` (incl. R67-1 anchor-probe window), `traversal.json`, `paired_spacing.json` under `Content/Direction/` (**directory does not exist yet**, verified) | E2 (validator), H1 (offers), F2b slot spacing | not started |

**Rule (verbatim):** nothing that depends on montage hand-off, ragdoll or coupled MMI starts implementation before its spike passes. Spike FAILURE responses are doc 71's tables (kinematic-montage fallback for S1-P2, etc.); a failure that changes a ruling (S2-P1, S3-P1) is escalated to the lead, never absorbed.

**S0-D outcome branches.** Confirmed -> P0 as designed. Killed (no handle hits) -> P0a still ships (it removes the class), plus a research slice **P0-R** on the log's actor names; the bug stays open.

### 2.1 S0-D command block (Architect finding: built only from commands verified in source)

Verified sources: `Theatre.Nav.GroundProbeDiag` (int CVar, 0 off / 1 on) `TheatreNavDriverComponent.cpp:154-155`; it logs at Warning on `LogTheatreNavDriver` with the tag `[S0-D]` (`.cpp:728-740`), once per hit-component change and on every SETTLE pass (`.cpp:702`), including `probeHit`, actor, component, class, `hitZ`, `stageGroundZ`, `delta` and the marker `<-- NOT STAGE GEOMETRY` (`.cpp:740`). Take commands act on the CURRENTLY LOADED shot (`TheatreGenAnimTake.cpp:1278-1292`): `Theatre.GenAnim.Take.Create <character_prim_path> [display_name]` (`:1351,1476`), `Theatre.GenAnim.Take.AddMark <take_prim_path> <x> <y> <z>` in UE cm (`:1366,1480`), `Theatre.GenAnim.Take.List` (`:1472`), `Theatre.GenAnim.Bake <take_prim_path> [verify]` (`TheatreGenAnimBaker.cpp:488-527`), `Theatre.GenAnim.Bake.Cancel` (`:529-532`). Take path format `/world/{scope}/takes/{slot}/genAnim_<8hex>` (`TheatreGenAnimBaker.cpp:492`); `Take.Create` prints the new take path on success (`:1331`).

**NOT verifiable from source, so not guessed:** the cor sc_01 character prim path, the START coordinates, and the editor UI step that opens/closes the take card (doc 71 says handles spawn while the card is open and are destroyed when it closes, `71:43-45`). Fill the `<...>` fields from the stage.

```
; ---- S0-D, run 1: handles PRESENT ---------------------------------------
; Shot loaded in Theatre (cor sc_01). Diagnostic on:
Theatre.Nav.GroundProbeDiag 1
; Create the take; copy the take path it prints into <TAKE>:
Theatre.GenAnim.Take.Create <CHARACTER_PRIM_PATH> S0D
; START mark exists after Create. Add the GOAL mark 300 cm from START along +X (UE cm):
Theatre.GenAnim.Take.AddMark <TAKE> <STARTX+300> <STARTY> <STARTZ>
Theatre.GenAnim.Take.List
; UI STEP (not a console command): open the take card so mark handles are spawned.
Theatre.GenAnim.Bake <TAKE>
; Read the log: filter "[S0-D]". Record for START and GOAL: actor=, component=, hitZ, stageGroundZ, delta.
; Also record the baked root height at START and GOAL.

; ---- S0-D, run 2: CONTROL, handles ABSENT -------------------------------
; UI STEP: close the card (handles destroyed). Leave the CVar at 1 so both bakes share one solver fingerprint:
Theatre.Nav.GroundProbeDiag 1
Theatre.GenAnim.Bake <TAKE>

; ---- Pass reading --------------------------------------------------------
; P1: run 1 has a SETTLE line at START/GOAL whose actor/component is a mark-handle (flagged NOT STAGE GEOMETRY).
; P2: run 1 root height exceeds stageGroundZ by about 15 cm; run 2 within 1 cm.
; ---- Cleanup --------------------------------------------------------------
Theatre.Nav.GroundProbeDiag 0
; And the doc 66 Q9 manual test is NOT part of this block (it belongs to the first build carrying NoCollision handles, P0a).
```

**Architect finding (affects this run, flagged to the lead): the diagnostic CVar enters the baker's `solverFingerprint`.** `TheatreGenAnimBaker.cpp:402-441` hashes every `Theatre.Nav.*` / `Theatre.GenAnim.*` CVar except names whose last segment contains Trace, Draw, Debug, Dump or Log, the group-drive settings, and `Theatre.GenAnim.Bake.VerifyRootDeterminism` (`:422-437`). `GroundProbeDiag` matches none of those, so (a) toggling it changes the fingerprint (hence the block above keeps it at 1 for both runs), and (b) merely having the CVar registered adds a `Theatre.Nav.GroundProbeDiag=0` line to every bake's fingerprint, so after the instrumented build every existing GenAnim take will most likely read SOLVER_DRIFT (a soft badge, D16(6)). One-word fix: add `Diag` to the inert list at `:422`. That is a Source edit outside this task; see OQ8. This is UNVERIFIED at runtime (read from source only).

---

## 3. Spike code and measurement slices

Doc 71 only says the unreal-engineer writes console blocks; the spikes need harness code.

| Id | Role / model | Scope | Depends | Can start |
|---|---|---|---|---|
| SP-R | unreal-engineer, **sonnet** (READ-ONLY research; findings go in the handback, the orchestrator files them) | From asset name tables and source record for S1-S3: the ABP montage slot availability; what the GASP pawn's BP does each tick to be MMI-available (BPI calls, Get/Set_InteractionTransform); what constraints `Update_MMIConstraints` takes; GASP's get-up selection rule in `SandboxCharacter_Mover_Ragdoll`; the notify classes on the listed montages | none | **NOW** |
| SP1 | unreal-engineer, **OPUS** (kill-shot core: root-motion consumption ordering in the fixed-step bake and its determinism) | S1 harness (doc 71 S1-P1..P8) | SP-R, P0 | after P0 |
| SP2 | unreal-engineer, sonnet | S2 harness | SP1 run | after S1 |
| SP3 | unreal-engineer, **OPUS** (two coupled pawns on one clock, determinism / order independence) | S3 harness. Needs a BP child of the proxy with MMI calls = a **CONTENT change the lead approves** | SP1 run | after S1 |
| SP4 | unreal-engineer, sonnet | S4 harness. A Theatre-owned ABP variant = content change the lead approves | none | independent |
| M1 | unreal-engineer, sonnet | Measurement editor scripts the lead runs (D9 gait-profile pattern) producing `Content/Direction/profiles/{sit,traversal,paired_spacing}.json` (sit includes the R67-1 probe window) | none | **NOW** |

---

## 4. Phases and slices

Format per row: **goal / outputs**, **files (verified)**, **discipline - model (why)**, **depends / parallel**, **acceptance (measurable)**.

### P0 Ground-probe fix (doc 66 §7.5; after G-S0D)

| Id | Goal / files | Discipline - model | Depends / parallel | Acceptance |
|---|---|---|---|---|
| P0a | Stage-geometry-only allow-list ground probe in `UTheatreNavDriverComponent` and the baker's own ground traces; GenAnim mark handles -> `NoCollision`. Files: `Source/Theatre/Private/Components/TheatreNavDriverComponent.cpp` (probe is at `:658-694` in the current working tree; 66 cites `:655-676`, shifted by the instrumentation), `Source/TheatreGenAnimEditor/Private/TheatreGenAnimMarkHandle.cpp:36-37` (today QueryOnly + ECR_Ignore). Keep the S0-D diagnostic until the rerun | unreal-engineer - sonnet (specified fix) | after G-S0D; first slice; parallel with A | S0-D rerun shows zero handle hits; baked root at START and GOAL within 1 cm of stage ground; the lead's manual click-and-drag of a `NoCollision` handle in Theatre.exe works (hit proxies, 73 round 6 Q9) |
| P0b | 1 cm root-height regression check at every stop mark in the bake, reported as a warning naming the mark | unreal-engineer - sonnet | after P0a | a deliberately mis-grounded mark produces a warning naming it; a correct take produces none |

### A Python route + direction core in `theatre_py` (python-engineer). Depends: ADRs ratified (done). Starts NOW, parallel to everything C++

| Id | Goal / files | Model (why) | Depends | Acceptance |
|---|---|---|---|---|
| A1 | Extract the proven shared helpers from `python/animlib/_gen_anim.py` (shadow guard `find_shadow` `:433`, `assert_no_shadow` `:455`; atomic save `save_layer` `:223`; arc-ensure pattern of `python/stagelib/ensure_gen_anim_arcs.py`) into a neutral non-dispatchable core module; `_gen_anim.py` imports them; GenAnim behaviour unchanged | sonnet (behaviour-preserving move) | none | `tests/test_gen_anim_take.py` and `tests/test_gen_anim_phase_f.py` pass UNCHANGED; ruff clean |
| A2 | Route file schema + `create_route_take` (R70-1 slot key, body derivation/assertion, BODY_CHANGED, DUPLICATE_SLOT, `_direction` reserved name, `cam_<scope>` refused) + mark atomics (add/set/remove/reorder, per-body validation, endBehavior stop/walkOn rules, `save` flag) + new `stagelib/_route_paths.py` | sonnet (fully specified by ADR 69/70) | A1 | pytest: slot key = sanitised leaf + "_" + 8 hex of full-path hash; second create for the same primPath reuses the key; two slots one primPath -> DUPLICATE_SLOT; load validates primPath resolves (ORPHANED / BODY_CHANGED); no "leaf == dir" check exists; `save=False` writes nothing to disk |
| A3 | Beat + leg-event atomics (ADR 69 + R69-1 derived crossing/pin + C69-1) | sonnet | A2 | unpinned event stores no crossPoint/crossDirection; pinned stores both + `pinned = true`; untilShotEnd only on the final beat of the GOAL mark |
| A4 | Direction file: places (ADR 67 incl. anchor frame A = orthonormalised L2W at shot start), moments (intent only, link invariant, multi-file write order, `repair_moment_links`), groups, the `_direction` edits arc, the R68-1 derived bakes-file writer; usd-core composition check of BOTH arcs | sonnet | A2 | composition test resolves both arcs; deleting the bakes file loses no authored data (every take reads STALE); bakes file is never referenced into the stage (66 §4.1 proposal) |
| A5 | Hashes (`inputHash`, `islandHash`, dependent inputs incl. the probed seat height, 66 §6.3), island derivation (union-find, `islandId = sha256(sorted takeIds)`, dependency DAG + cycle refusal, static moment deadlock check), per-take and island bake-record writers incl. R68-2 `sourceShot` + sim range, querylib reads (`list_route_takes`, `get_route_take`, `get_route_trajectory`, `get_shot_direction`, `list_direction_kinds`) + `Content/Direction/direction_kinds.json` registry | **OPUS** (staleness/island logic fails silently: a wrong hash = a FRESH badge on a stale bake) | A2-A4 | property tests: any single input change flips exactly its island's hashes; a third solo take's hash is unchanged (byte-identical); membership change gives a new islandId; cycle and deadlock refused with both edges named |
| A6 | `faceOffset` helper (UE rotator -> rotation in the prim's USD-native local frame, composed after faceTravel), golden-tested against W0 vectors | sonnet; **blocked on W0 goldens** | W0 | all W0 golden rows match within the golden file's stated tolerance |
| A7 | Stored-prim-path prefix-rewrite helper (R67-2 / R69-2 / R70-1), non-dispatchable, unit-tested, **NOT wired to any rename** (Q17 open) | sonnet | A4 | rewrites anchorPath, obstaclePath, beat target, moment/group member primPath and route primPath by prefix, never a sibling-prefix collision (`/a/bench` vs `/a/bench2`) |
| A8 | Regenerate `theatre_tools.json` deliberately; record tool count before/after | haiku (mechanical) | A2-A5 | before/after counts in the ledger (CLAUDE.md records 94 as of 2026-09-11) |

**A gate:** lead runs the pytest block + one live dispatch smoke on cor sc_01; then CR1. See OQ6 (A6 depends on W0, which needs the lead to run an editor command).

### W0 Golden capture (unreal-engineer - sonnet). MUST run before Waypoint is deleted. Starts NOW

Console command evaluating `UTheatreWaypointTake::ComposePathRotation` (`Source/Theatre/Public/TimelineObjects/TheatreWaypointTake.h:171`) over a fixed input table, writing a JSON golden file for A6. Acceptance: the file is committed (by the lead) and the table covers auto-orient on/off, rotation offsets and a vertical-travel row.

### U1 Timeline bar promotion (doc 66 §9A.4; unreal-engineer). Independent; starts NOW

| Id | Goal / files | Model | Depends | Acceptance |
|---|---|---|---|---|
| U1a | Move `SCameraConsoleTimelineBar`, `SCameraTimelineScrubLane`, `SCameraConsoleTakeClipLane` (`Source/TheatreCameraConsole/Private/Widgets/`, verified) to `Public/`, export, add the §9A.4 arguments (Rows, CrumbPrimPath, AddTakeClass+bIsCamera, bTransportLocked, PrePostRoll, Decorations, SaveEnabled); `SCameraConsoleViewfinder.cpp` passes exactly today's hard-coded values. No class rename (orchestrator default; two-way) | sonnet | none | **U1-G:** lead verifies Camera mode visually and behaviourally unchanged |
| U1b | Blocking-only paint additions, all off by default: N rows in an SScrollBox with a 4-row cap constant, pre/post-roll hatch (scrub stays clamped), moment/beat decorations | sonnet | U1-G | with defaults the console bar is pixel-identical; 5 rows scroll at the cap; scrubbing into the hatch is refused |

### B Session refactor (unreal-engineer). Depends: P0 landed (the regression baseline must not sit on the sphere bug)

| Id | Goal / files | Model (why) | Depends | Acceptance |
|---|---|---|---|---|
| B1 | READ-ONLY research over `Source/Theatre/Private/Blocking/TheatreGenAnimBaker.cpp` (+ `Public/Blocking/TheatreGenAnimBaker.h`) and helpers: what lifts into `UTheatreShotSimSession` (FFixedStepClock ~`:328/:1110`, pre-roll, alignment assert ~`:1504-1510`, off-dt abort ~`:1480-1486`, cancel bindings, ticker-deferred abort, commit guard ~`:342`) and every call site. Line numbers as cited in 66, not re-read | sonnet (research) | P0a | findings list with call sites |
| B2 | Lift into `UTheatreShotSimSession` (editor subsystem) with N=1; `UTheatreGenAnimBaker` becomes a thin adapter | **OPUS** (fixed-step core with a 0.001 cm regression gate) | B1 | see B gate |
| B3 | Sim range `[first-5 s, max(last+5 s, settle)]`, settle rule, hard cap last+15 s with take warning, walkOn actors excluded from settle (Q11 RULED) | sonnet | B2 | cap hit writes a warning on every member take; a walkOn take does not trip the cap |

**B gate:** with the range forced to old behaviour, a GenAnim take through the session gives root trajectory <= 0.001 cm vs the old baker in-process; extended range verified invisible to neighbouring shots' value-clip windows. Then CR2.

### C Route take core + Blocking shell (unreal-engineer). Depends: A2-A5, B gate, U1-G

| Id | Goal / files | Model (why) | Acceptance |
|---|---|---|---|
| C1 | `UTheatreRouteTake` projection; `ETheatreTakeType::RouteTake` APPENDED (serialized enum, `TheatreTakeBase.h:20-30`: Waypoint, ..., GenAnimTake last); Route holder in `UTheatreShots` alongside `GenAnimTakes` (`TheatreShots.h:71`); `RefreshProjection` via `querylib.get_shot_direction`; `ForEachSection` yields one baked-range section; the "Blocking-owned" virtual on `UTheatreTakeBase` (Q16: Camera mode switch-only) | sonnet | enum value appended (no renumbering); an unbaked Route take shows an empty clip lane; Camera-mode take sheet hides Delete for it |
| C2 | Character body: `FRouteCharacterSim` on the session; **C70-1 re-home** of the cache writer (root motion in the root joint), the OW4 read-back gate and the D8 activation into the Route path by MOVING the code (list: 66 §10.2c); GenAnim calls the moved code until X2 | **OPUS** (re-homing the proven activation path under a regression gate) | a Character Route take bakes, activates and the read-back gate prints the same `=== READBACK PASS` line (`TheatreGenAnimBakeCommon.cpp:651`) as a GenAnim take of equal marks; a GenAnim take baked afterwards still works |
| C3 | Prop body: `FTheatreWaypointCurve` renamed `FTheatreRouteCurve` (Waypoint updated to the new name), `FRouteKinematicSim` with per-leg ease/orient/faceOffset, `save_animation` prefix `route` + eviction trail via `remove_camera_take_sublayer`, activation. **Must also remove the curve's dependency on `FTheatreWaypoint`** (OQ12). Needs A6 green before X1 | sonnet | W2 rows 1-7 and 10 pass on a Prop take; Ease: None reproduces constant speed; the curve compiles with `FTheatreWaypoint` absent |
|  | **RULED 2026-10-12 (lead, "confirmed"):** Route props face local **+Y** along travel (house Maya convention), not Waypoint's +X (measured on dirtester_1: Waypoint Face Path points local +X along travel). C3 pre-composes the fixed +Y->+X correction before faceOffset; A6 `_face_offset.py` + W0 goldens stay as the maths test; C3 adds its own +Y acceptance test. | | | |
| C4 | Blocking mode shell: generalise `TickConsoleVisibilityCoordination` (`Source/TheatreEditor/Private/TheatreEditor.cpp:1018`) into a mode coordinator with Enter/Exit snapshot/restore; Close (Esc) only, no mode switch (Q14 RULED); Esc precedence; bottom dock panel option A; cast state per-user per-shot editor state, NOT USD (Q12 RULED); cast picker + hit-proxy pick; mutually exclusive with Camera mode | sonnet | Enter/Exit restores panels to their snapshotted state, selection and view range; Esc during a drag cancels the drag only; Camera mode untouched |
| C5 | Tray actor tab (marks row, leg pills, Stop/Walk on pill, details panel) for Character and Prop, Record = Bake (Q13 RULED), bar Rows from the cast, transport lock = session `IsBaking`; built in the existing `TheatreGenAnimEditor` module (rename deferred to X3) | sonnet | one code path for Record and Bake; transport disabled while baking, Record becomes Cancel |
| C6 | Handles/path/ghost for Route (ghost technique from `Source/TheatreWaypointEditor/Private/TheatreWaypointGhost.cpp` moved), handles `NoCollision` | sonnet | handles selectable and draggable in Theatre.exe; ghost shows at a selected mark |
| C7 | Main Shot Timeline Route section (from `Source/TheatreTimeline/Private/Widgets/STimelineGenAnimSection.cpp`) + "Route" add-take entry in `STimelineOutliner.cpp` | sonnet | Route take appears and can be added from the outliner |

**C gate:** lead verifies the W2 day-one checklist (doc 66 §10.3, all 10 rows) on a Prop Route take, one Character Route take baked + activated via the re-homed path, Camera mode unchanged, take sheet switch-only for Route takes. Then CR3.

### D Beats (no spike dependency). Depends: C

| Id | Goal | Model | Acceptance |
|---|---|---|---|
| D1 | Beat schedule in the session: idle/turn/lookAround, STANDING mode, elastic slack split by authored duration, implicit visible "waiting" idle, `untilShotEnd` through the sim range (C69-1), turn = max(duration, turn time) D16(5) | sonnet | marks hit within the 5.0 cm arrival tolerance (D13); root determinism <= 0.001 cm across two runs |
| D2 | Tray beat stack UI + beat decorations on the bar | sonnet | decorations appear after a bake, STALE-tinted after an edit |

**D gate:** lead bakes a turn -> look around -> idle-to-end Character take; hold derived; no pop in the post-roll.

### X Deletions: strictly after replacements are proven

| Id | Preconditions | Scope | Model |
|---|---|---|---|
| X1 Waypoint deletion (66 §10.1/§10.2) | C gate passed (W2 checklist) AND A6 golden test green AND W0 goldens committed | Keeps `ETheatreTakeType::WaypointTake` (deprecated, never constructed), `remove_camera_take_sublayer` + `UnloadAnimationFromLayer` camera branch, `FTheatreRouteCurve`, ghost technique, `Theatre.Icons.WaypointTake` brush (key renamed), `save_animation`, a shot-load guard dropping nullptr ActorTakes with one log line. Removes `Source/TheatreWaypointEditor/**` + its `Theatre.uplugin` entry (`:55`, verified), `UTheatreWaypointTake`, `FTheatreWaypoint`/`FTheatreWaypointSection` (`TheatreSection.h`; users found: only the Waypoint editor module, `TheatreWaypointTake.*` and `TheatreWaypointCurve.*`, so safe only after C3 removes the curve's use, OQ12), the menu entry (`STimelineOutliner.cpp:22,289-295`), dead `WriteToUsd`, stale comments (E7 list) | sonnet (serialized-enum and load-guard care) |
| X2 GenAnim deletion (66 §10.2b/§10.2c + C70-1) | C2 lead-verified, B gate passed, D gate passed (a Character Route take does everything a GenAnim take did), AND spikes S1-S3 have RUN (their harness is GenAnim-based) or SP harnesses ported to the session | Removes `UTheatreGenAnimTake`, `theatre:genAnim` handlers (`animlib/*gen_anim*`, `querylib/*gen_anim*`, `stagelib/ensure_gen_anim_arcs.py`, `stagelib/_gen_anim_paths.py` once nothing imports it), keeps the moved machinery; `ETheatreTakeType::GenAnimTake` kept deprecated; loader logs a `_genanim.usda` arc once and ignores it. **Spike harness files (`TheatreGenAnim*Spike.cpp`) are DEPRECATED, NOT deleted (§7a OQ2 RULED)**: keep them compiling (keep what they need, deprecated) or exclude them from the build behind a flag | sonnet |
| X3 | X1, X2 | Module rename `TheatreGenAnimEditor` -> `TheatreRouteEditor` (+ `.uplugin` `:75`, Build.cs, CLAUDE.md module table via docs-writer; the table is already stale: it lists ten modules, the `.uplugin` also lists Waypoint, GenAnim, Render, RenderEditor) | haiku (mechanical) |
| X4 | X1 | `theatre_tools.json` regen + fix `python/animlib/remove_camera_take_sublayer.py:40`'s module-level `from pxr import Sdf` (E5 side note, verified) | haiku |

### E Places + sockets + sit. Depends: C, A4, G-M (sit.json); E4 also G-S1

| Id | Goal / files | Model | Acceptance |
|---|---|---|---|
| E1 | Strict surface pick (Q15 RULED: refuses when nothing is hit): `PickSurface` on `ITheatreViewportService` (`Source/Theatre/Public/ITheatreViewportService.h`) implemented in the launcher, which lives **OUTSIDE the plugin**: `Engine/Source/Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreViewportService.{h,cpp}` (verified; the sibling `GetDropWorldLocation` is `.cpp:291`, `.h:56`). Cross-boundary change, OQ5 | sonnet | a click on empty sky returns `bSurfaceHit=false` and nothing is written |
| E2 | C++ place validator (sit: height band, depth, approach clearance per entry, facing, **R67-1 anchor-only probe + surface-contact**; spot spacing; groupMark clearance) + `querylib.validate_place` via `utils/ue_bridge.py` | sonnet (opus review at CR4) | a sit place with no anchor surface in the window is INVALID "no seat surface under S1"; a scaled bench passes; a swept anchor (same path, new geometry) re-probes |
| E3 | Socket right-click placement, socket handles (NoCollision), socket checks in the details panel | sonnet | placement writes via `stagelib.create_place(kind="sit", anchor=<hit prim>)`, nothing written into the asset |
| E4 | sitOn/standUp: MONTAGE mode (`FTheatreRootMotionYield` + `UTheatreRouteWarpAdapter`, or the kinematic-montage fallback per the S1 outcome), RECLAIM, moving-anchor stationary check (73-A6) + dependent edge | **OPUS** (montage hand-off core) | seated root within the probed seat height +/- 1 cm; no pop at montage end; determinism <= 0.001 cm |

**E gate** (doc 65 acceptance 1): one Manny turn -> look around -> sit on a socket placed on a wall -> seated to end, baked and scrubbable, hold derived, socket validity shown, marks within doc 51 tolerances; include a SCALED blockout bench (ADR 67 "what would make this wrong") and a blockout-sweep swap of the anchor (R67-1).

### F Islands and moments. F1/F2a depend D + A5 only (F2a also needs F1's island sim, OQ7); F2b depends G-S1 + G-S3 + G-M; F3 depends G-S2

| Id | Goal | Model (why) | Acceptance |
|---|---|---|---|
| F1 | Multi-member islands in the session: one clock per island, sequential islands in dependency order, coherence/PARTIAL activation as a unit with restore, island bake record to the R68-1 derived file | **OPUS** (co-simulation + activation coherence) | activating an older take for one member reads PARTIAL; a failed activation restores the prior artifacts and reports what it could not |
| F2a | Timing-only moments (talk, faceEachOther) + authoring: drag-to-meet, "Moment here", "Interact with..." (`create_moment` composite), Scene tab (N1b), partner ribbon (N1c), early arriver waits | sonnet. **ORCHESTRATOR DECISION (flag for the lead):** doc 66 §12 gated all of F on S1-S3; timing-only moments use no montage or MMI, so they are pulled ahead of the spikes (veto: OQ9) | early arriver shows "waiting"; moment kinds whose provider is unavailable show disabled-with-reason (66 §8) |
| F2b | MMI moments (shove/takedown/tackle, E1 gait limits, 2 s pair-search timeout RULED, MMI choice recorded only in the bake record) | **OPUS** (coupled MMI core) | same pair + alignment across two same-process runs; no variant stored in the authored moment |
| F3 | Ragdoll fall + get-up (Theatre-triggered at the notify-track time; GASP's own get-up rule from S2) | sonnet (proven by S2 by then) | fall at the notify time; get-up asset matches the S2-recorded rule |
| F4 | Dependent edges: look-at prop (Q4 RULED depend), moving-socket sitter | sonnet | target re-bake stales the dependent; a cycle is refused at plan time |

**F gate** (doc 65 acceptance 3): two Mannys drag-to-meet -> talk -> shove -> fall -> get-up; early arriver waits; editing either re-sims that island only; a third solo actor's bake is byte-unchanged. Then CR4 (after E4 + F1 + F2b).

### G Camera. Depends: C; doc 72 landed by the lead (RULED 65-R11)

| Id | Goal | Model | Acceptance |
|---|---|---|---|
| G1 | `theatre_py` `set_camera_channels` + operator-layer atomics (record/clear/set_active) per ADR 70 (python-engineer) | sonnet | pytest incl. roll/focal/focus units and signs per 66 §11 |
| G2 | `FRouteCameraSolver` post-sim: channels against baked trajectories, operator offsets composited in the camera's local frame, samples -> `author_camera_move_take` (prefix route) -> `AdoptCameraTake`; shared golden vector file for the preview frustum | sonnet | the camera take is registered (visible in the take sheet) |
| G3 | Research pass THEN slice: camera cast member tab/row (B5), operator-pass record control in the tray (Q13 RULED), reusing the live capture that today is gated on the console being open (`TheatreCameraConsoleModule.cpp:426-430`, verified) | sonnet (research first, then implementation: two agents) | operator pass records without the Camera Console open |

**G gate** (doc 65 acceptance 4): prop free height + ease + look-at; a camera Route take writes a registered camera take and goes STALE when its aim target re-bakes.

### H Leg events and groups

| Id | Goal | Model | Depends | Acceptance |
|---|---|---|---|---|
| H1 | Leg-event offers (obstacle vs `traversal.json`), derived crossing (R69-1), MONTAGE warped to the crossing, INVALID when the leg no longer crosses | sonnet | G-S1, E4, G-M | an unpinned event stores no crossing; editing the leg off the obstacle marks it INVALID with the reason |
| H2 | Groups as groupMark places with N slots; members solve own legs inside their island | sonnet | F1 | no centroid rebuild (66 E3) |

**H gate** (doc 65 acceptance 2): vault over a ~0.9 m obstacle the navmesh routes around.

### Q QA

qa-engineer (sonnet) authors tests per phase against the gates above plus the per-island determinism diagnostic; the lead runs C++ automation tests.

---

## 5. Dependency and parallelism table

| Can start NOW (before S0-D) | A1-A5, A7, W0, U1a, SP-R, M1 (SP4 also independent) |
|---|---|
| First slices once S0-D runs | P0a, then B1 (then B2, B3) |
| After P0 | B1-B3, SP1 (needs SP-R) |
| After U1-G | U1b; C needs U1-G |
| After A2-A5 + B gate + U1-G | C1-C7 |
| After C | D, E (also G-M, A4; E4 also G-S1), F1/F2a (also A5), G (also doc 72), H |
| After S1 run | SP2, SP3, then G-S2, G-S3 |
| After the gates named in section 4 | X1, X2 (X3 after X1+X2, X4 after X1) |

```
 NOW: A1->A2->A3,A4->A5 -> A7,A8 ... A gate -> CR1
      W0 --------------------> A6 -------------------------------> X1
      U1a -> U1-G -> U1b
      SP-R, M1 (->G-M), SP4
 LEAD: G-S0D -> P0a -> P0b
                 P0a -> B1 -> B2 -> B3 -> B gate -> CR2
                 P0a (+SP-R) -> SP1 -> G-S1 -> SP2->G-S2 ; SP3->G-S3
 C (A2-A5 + B gate + U1-G) -> C gate -> CR3 -> X1, X2 ...
 C -> D -> D gate -> X2
 C + A4 + G-M -> E1..E3 ; E4 (+G-S1) -> E gate
 D + A5 -> F1 -> F2a ; F2b (G-S1,G-S3,G-M) ; F3 (G-S2) ; F4 -> F gate -> CR4 (E4+F1+F2b)
 C + doc 72 -> G1,G2,G3 -> G gate
 G-S1 + E4 + G-M -> H1 ; F1 -> H2 -> H gate
 CR5 final
```

---

## 6. Risks (carried from docs)

- **S1 kill shot:** a montage plays in place silently (no consumer of montage root motion exists in `Source/`).
- **S3 kill shot:** coupled MMI determinism for two pawns on one clock.
- **S2:** ragdoll physics in the editor world is unproven. **S4:** upper-body layer.
- **Content gaps:** no punch / block / dodge / hit-react / wave / talk / lean / pick-up.
- Generative plugin unverified (do not design to it). Render burn-in hook for PLACEHOLDER **UNVERIFIED**.
- Value-clip window invisibility of the extended range (B gate item).
- Bar row cap / B6 viewport height with a big cast. Dock option A self-sizing **UNVERIFIED**. Transport-lock reason **UNVERIFIED**.
- MMI preferences may end up display-only.
- The uncommitted working-tree files listed in section 1.
- Architect-added: the instrumented CVar enters `solverFingerprint` (section 2.1); SP1/SP3 vs B2 touch the same fixed-step code (OQ13).

---

## 7a. Lead rulings on §7 (2026-10-08)
| OQ | Ruling |
|---|---|
| OQ-Q17 rename | **RULED "fine":** `rename_prim` is NOT in this track. A7 ships unwired as the rule for whenever a rename exists. Until then every rename (all outside Theatre) shows loud ORPHANED / LINK_BROKEN / primPath-unresolved, **and the card offers a one-click "re-point to prim…" repair** (add it to the slice that surfaces ORPHANED, C/D). |
| OQ2 spike harness | **RULED: DEPRECATE, DO NOT DELETE** (lead: *"disagree; deprecate it for now. don't delete it"*). The `TheatreGenAnim*Spike.cpp` harness files are kept and marked deprecated at X2. Constraint for X2: if they depend on pieces X2 removes (`UTheatreGenAnimTake`), X2 must either keep those pieces deprecated or exclude the harness from the build behind a flag. **Never delete the files.** |
| OQ3 old ledger | **RULED "fine": archive** `.crew/RUN-STATE.md` to `.crew/archive/` (done 2026-10-08). `.crew/RUN-STATE-directed-blocking.md` is the only live ledger for this track. |
| OQ5 PickSurface | **RULED: option A** (lead, 2026-10-08: *"go with A"*). A strict `bool PickSurface(const FVector2D& ScreenPos, FHitResult& OutHit) const` on `ITheatreViewportService`, implemented in the launcher's `TheatreViewportService.cpp` as a sibling of `GetDropWorldLocation` (same deprojection), returning **false** on a miss (no default-plane fallback) and filling actor/component/normal. The existing 3 `GetDropWorldLocation` callers are untouched. Launcher + plugin are built together. |
| OQ8 S0-D fingerprint | **FIXED by Claude 2026-10-08:** `Diag` added to the baker's inert CVar list (`TheatreGenAnimBaker.cpp:422`), so `Theatre.Nav.GroundProbeDiag` no longer stales existing bakes. Unbuilt. |
| OQ9 F2a ahead of spikes | **RULED "fine":** accepted. |
| OQ11 doc 72 | **RULED: runs IN PARALLEL** (lead: *"this can be done in parallel; this is mostly python changes"*). Only phase G waits for it to land. |

## 7. Open questions for the lead (none resolved silently)

| # | Question | Evidence / plan default |
|---|---|---|
| OQ-Q17 | **No rename path exists (RISK-4).** Is `rename_prim` in this track's scope? | `TheatreUsdStageSync.cpp:472-476`, `TheatreUsdStageSync.h:27`, `TheatreVmStructuralOps.cpp:32-33,437`; no `rename_prim` in `theatre_py`. Default: ship A7 unwired; every rename = loud ORPHANED / LINK_BROKEN / primPath-unresolved until a rename atomic exists |
| OQ2 | GenAnim spike harness files (`TheatreGenAnimBakeSpike.cpp`, `TheatreGenAnimSolveSpike.cpp`, `TheatreGenAnimReadbackSpike.cpp`): port to the session or delete at X2? | `BakeCommon.h:7-9` calls them the regression harness of the extraction; S1-S3 harnesses are GenAnim-based |
| OQ3 | `.crew/RUN-STATE.md` holds the GenAnim Phase F ledger with F2 (integration), F3 and F-gate NOT STARTED: superseded (archive it) or unfinished? | Evidence it is stale: the Phase F UI exists (`Source/TheatreGenAnimEditor/Private/Widgets/STheatreGenAnimCard.cpp`, `TheatreGenAnimMarkHandle.cpp`, `Source/TheatreTimeline/Private/Widgets/STimelineGenAnimSection.cpp`) although the ledger's own NOT STARTED list names "Phase F (card UI, handles, ghosts, D10 proximity)". If unfinished, B's regression baseline sits on unintegrated code |
| OQ4 | Timeline bar class rename (`STheatreTakeTimelineBar`) in U1a: default no | two-way |
| OQ5 | `PickSurface` requires a change in the launcher exe outside the plugin: who owns that boundary? | `Engine/Source/Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreViewportService.{h,cpp}` |
| OQ6 | **Dependency (architect):** the A gate lists A6, but A6 is blocked on W0 goldens and W0 needs the lead to run an editor command. Should the A gate exclude A6, or must W0 run first? | A1-A5, A7, A8 are unblocked; A6 only gates X1 |
| OQ7 | **Dependency (architect):** F2a (moments, drag-to-meet) needs F1's multi-member island sim to execute anything. The orchestrator lists both "depend D + A5"; implied order inside F is F1 -> F2a | no change to phases proposed |
| OQ8 | **Architect finding:** the uncommitted S0-D CVar enters `solverFingerprint` (`TheatreGenAnimBaker.cpp:402-441`), so the instrumented build likely marks every existing GenAnim bake SOLVER_DRIFT (soft). Add `Diag` to the inert list (`:422`) now, or accept the badge until P0a? | out of this task's file allow-list; UNVERIFIED at runtime |
| OQ9 | F2a ahead of the spikes (orchestrator decision): veto? | doc 66 §12 gated all of F on S1-S3 |
| OQ10 | R68-1 bakes file referenced vs Sdf-only. **Architect proposal (66 §4.1): Sdf-only, not referenced into the stage** (nothing composes it for playback; a referenced arc would add shadow-guard and save-order surface for no benefit). Two-way | decision recorded in 66 rev 4 |
| OQ11 | Doc 72 landing date (blocks G) | RULED 65-R11: the lead implements |
| OQ12 | **Contradiction (architect), `FTheatreRouteCurve` still needs `FTheatreWaypoint`:** `TheatreWaypointCurve.h:28,84` takes and stores `TArray<FTheatreWaypoint>`, but X1 removes `FTheatreWaypoint` (`TheatreSection.h`). C3 must give the renamed curve its own point type, or X1 will not compile. Folded into C3's acceptance | verified by grep: only the Waypoint module, `TheatreWaypointTake.*`, `TheatreWaypointCurve.*` use it |
| OQ13 | **Sequencing hazard (architect):** SP1/SP3 (fixed-step harnesses, GenAnim-based) and B2 (lifting the same fixed-step code) touch `TheatreGenAnimBaker.cpp` / `TheatreGenAnimBakeSpike.cpp` in parallel after P0. Plan default: SP1/SP3 add code only in new spike files over `TheatreGenAnimBakeCommon`, not in `Baker.cpp`; otherwise sequence B2 first | the orchestrator's structure is kept |
| OQ14 | C70-1 fate of `TheatreGenAnimEdit.*`, `TheatreGenAnimRecordHooks.h`, `TheatreGenAnimConsole.cpp`, `TheatreGenAnimSettings.*`, `TheatreGenAnimDispatch.*` is not stated in C70-1 | 66 §10.2c marks them UNVERIFIED; decide at C2/X2 |
| OQ15 | CLAUDE.md module table is stale (ten modules; `.uplugin` also has `TheatreWaypointEditor`, `TheatreGenAnimEditor`, `TheatreRender`, `TheatreRenderEditor`) | docs-writer at X3 |

---

## 8. Phase summary

| Id | Gate before | Model | Discipline |
|---|---|---|---|
| SP-R | none | sonnet (research) | unreal-engineer |
| M1 | none | sonnet | unreal-engineer |
| W0 | none | sonnet | unreal-engineer |
| U1a / U1b | none / U1-G | sonnet | unreal-engineer |
| A1-A4, A6, A7 | none (A6: W0) | sonnet | python-engineer |
| A5 | A2-A4 | opus | python-engineer |
| A8 | A2-A5 | haiku | python-engineer |
| P0a / P0b | G-S0D | sonnet | unreal-engineer |
| B1 / B3 | P0a / B2 | sonnet | unreal-engineer |
| B2 | B1 | opus | unreal-engineer |
| SP1 / SP3 | SP-R + P0 / S1 run | opus | unreal-engineer |
| SP2 / SP4 | S1 run / none | sonnet | unreal-engineer |
| C1, C3-C7 | A gate, B gate, U1-G | sonnet | unreal-engineer |
| C2 | A gate, B gate, U1-G | opus | unreal-engineer |
| D1-D2 | C gate | sonnet | unreal-engineer |
| E1-E3 | C gate (+A4, G-M) | sonnet | unreal-engineer |
| E4 | C gate, G-S1 | opus | unreal-engineer |
| F1 | D gate, A5 | opus | unreal-engineer |
| F2a, F3, F4 | D gate / G-S2 | sonnet | unreal-engineer |
| F2b | G-S1, G-S3, G-M | opus | unreal-engineer |
| G1-G3 | C gate, doc 72 | sonnet | python-engineer (G1), unreal-engineer |
| H1-H2 | G-S1 + E4 + G-M / F1 | sonnet | unreal-engineer |
| X1 / X2 | C gate + A6 + W0 / C2, B, D gates + S1-S3 run | sonnet | unreal-engineer + python-engineer |
| X3 / X4 | X1 + X2 / X1 | haiku | unreal-engineer |
| QA | each gate | sonnet | qa-engineer |
| CR1-CR5 | after A / B / C / (E4+F1+F2b) / final | opus | code-reviewer |
