# RUN-STATE — TheatreGenAnimTake (doc 53) — PHASE 4 (C, D20 solver change, E) IN PROGRESS

Tier: **HARD**. Ledger writer: architect (orchestrator has no Write tool). Rewritten after every completed step.
Last updated: 2026-09-25 (Phase 4 dispatched).

Lead ruling landed 2026-09-25: doc 51 D16(1)-(14) answers every §16 open question plus OW4 (root motion,
PROVISIONAL) and the auto-gait reading (§11.3/§18). Doc 53 and the mocks under `53-mock-usd/` were updated to
match (see doc 53's changelog and the mock README's changelog note) — every §16 Q1-Q12 is now marked
`RESOLVED — doc 51 D16(n)` in doc 53, OW4 is marked PROVISIONAL pending the phase-2 read-back test, and 72 Hz
(D16(11)) is ratified pending re-validation. m003/m004's `bake:*Seconds` and the cache's timeSamples were
re-timed for D16(5) (turn inside the hold, not additional to it); V21's reported hash is unchanged (bake results
are not hash inputs). Re-validated: 22/22 scored checks still PASS.

**Previous occupant of this slot archived to `.crew/RUN-STATE-42-blockout-primitives-design.md`** (verified present
and non-empty 2026-09-25 by the architect; not re-archived).

Brief: `.crew/design/51-brief-gen-anim-take.md` (D1-D15, bake spikes CLOSED).
Research input: `.crew/design/52-research-waypoint-take-for-genanimtake.md` (Part B = agent proposal, not rulings).

## PHASE 3 — BUILD GATES & RULES
Lead ruling: doc 51 D16–D19 → GO on doc 53 §15 Phases **A, B, D only** (then STOP at a lead-build gate; C, E, F, G not started).
- **sq01 is SACROSANCT** — no agent writes, re-saves, repairs, or normalises anything in C:\projects\bb3\publish\sequences\sq01.
- **No agent writes to live files** under C:\projects\ or T:; tests and harnesses use temp copies. Live-touching steps (sq02/sq03 repairs, theatre_tools.json regeneration, §4.4(ii) test) are lead-run with **complete command blocks**.
- NO git. NO builds (lead owns builds + visual QA). **Code-reviewer OFF.**
- All writes under `.crew/`, plus temporary changes under scratchpad copies.

## Phase 1 — DONE
| # | Step | Owner | Status |
|---|---|---|---|
| 1a | Architecture doc `.crew/design/53-architecture-gen-anim-take.md` | architect | DONE 2026-09-25 (DRAFT, unreviewed at the time; OW1-OW7 + 12 open questions) |
| 1b | Mock USD set `.crew/design/53-mock-usd/` + README (validation expectations V1-V23) | architect | DONE 2026-09-25 (5 .usda + README; inputHash is a PLACEHOLDER for the validator to compute, V21) |
| 2 | Validate mocks with usd-core; fill README "Validation output" | validator agent | DONE 2026-09-25 (usd-core 0.26.8; 22/22 scored checks PASS V1-V20+V22-V23; V21 report-only, computed hash `sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83`, not patched in; 0 syntax fixes needed, all 5 layers parsed clean) |
| 3 | Orchestrator report to lead | orchestrator | **DONE 2026-09-25** — lead returned doc 51 D16(1)-(14), answering all 12 open questions plus OW4 and the auto-gait reading |

## Phase 2 — DE-RISK ONLY (gate at end)
| # | Step | Owner | Status |
|---|---|---|---|
| P2.0 | Apply doc 51 D16 to doc 53 + the mocks: mark every §16 Q1-Q12 `RESOLVED — doc 51 D16(n)`, rewrite contradicting text (turn-inside-hold formula, scrub-does-nothing wording, auto-gait rule, OW4/72Hz provisional framing), recompute m003/m004 `bake:*Seconds` + cache timeSamples under D16(5), re-run the validator | doc/mock updater | **DONE 2026-09-25** — 22/22 scored checks still PASS; V21 hash unchanged (bake results aren't hash inputs); no semantic validator failures hit |
| P2.0b | Apply doc 51 D17 (take file move) to doc 53 + mocks | python-engineer | **DONE 2026-09-25** — take + marks moved to `sh001/takes/hero1_1/sq02_sh001_hero1_1_genanim.usda` (composed `/world/sq02/takes/hero1_1/genAnim_7c1e4a90`), edits = one reference arc; the character `rel` is DROPPED by USD across the reference with NO composition error (tested) -> Architect proposal `string characterPath` (OW2 change); D17's literal `over "takes"` hides all takes (tested) -> `def Scope`; 29/29 scored checks PASS (V24-V30 new), V21 hash unchanged; 4 OPEN risks in doc 53 §4.4 (shadowing, shared Sdf registry, genanim save ownership/interrupted Record, takes shared across layout versions break derived-active) |
| P2.a | Root-motion read-back test harness (stub cache, real Manny joints, root walking tens of metres, loaded through `TheatreAnimTake`, checked visible + correctly placed for the whole path) — gates every further task built on OW4/D16(1) | python-engineer | DONE. Result: harness at `.crew/spikes/53-root-motion-readback/` (genanim_readback.py, RUN.md, selftest_output.log); Python-only, no build. FINDING: Manny kit crate `manny_arg.usd` authors its own `skel:animationSource` on Skeleton `/world/sq02/chr/hero1_1/manny/root` -> `.../manny/root/Animation`, which wins over master's SkelRoot binding, so `load_skel_anim_to_layer`'s payload on `.../manny/Animation` is silently ignored; harness runs `literal` (expected static) and `bound` variants. Binding fix = lead decision. Harness writes production sh001 lay reversibly (backup + byte-identical restore). |
| P2.b | Shot-uasset feasibility read: every `ActorTakes`/`UTheatreTakeBase` consumer, to scope how GenAnimTakes are excluded from `SaveShot` per D16(14) | unreal-engineer (read-only) | DONE. Result: doc `.crew/design/54-feasibility-genanim-out-of-shot-uasset.md`; verdict feasible-with-changes; proposal Option C (transient holder rebuilt from USD + dedicated overlay-card entry point). |
| P2.c | 72 Hz console block: re-validate determinism + zero off-dt frames at k=3/72Hz (spike only proved 60Hz), per D16(11) | unreal-engineer (read-only) | DONE with placeholders: block in doc 54; `hz` is a runtime arg, no code change; hero1_1 start coords left as placeholders (candidate 4109.77, 229.93, -0.5 from CHECKPOINT-2026-09-24 lines 47/77, needs lead confirmation); DriverAccelCmS2 reset 0 vs sentinel -1 discrepancy; D14 0.0001cm vs acceptance 0.001cm discrepancy. |
| P2.gate | Report P2.a/P2.b/P2.c results to lead; go/no-go on Phase A-G of doc 53 §15 | orchestrator | DONE 2026-09-25; run STOPPED at gate awaiting lead. |

P2.0b note: the D17 agent ran one read-only `git status` probe in 53-mock-usd (self-reported rule breach; no changes).

## Phase 2b — dprim skel-binding fix (doc 51 D18) — SUPERSEDED (scrapped by lead, reverted)
Agent D18 rewrite SCRAPPED by the lead and reverted 2026-09-25. Actual fix landed: `querylib/find_skel_root_in_asset.py` now returns the first Skeleton under the SkelRoot that authors its own `skel:animationSource`, else the SkelRoot as before. This replaces the deleted repair tools. Theatre_py HEAD plus one change; deleted: `utils/skel_binding.py`, `stagelib/_repair_skel_binding.py`, `tests/test_skel_binding_d18.py`, `tests/test_skel_binding_resolver.py` (backup in session scratchpad as d18-agent-backup; do not restore).
| # | Step | Owner | Status |
|---|---|---|---|
| P2b.1 | Agent-written fix (now superseded) | python-engineer | **SUPERSEDED** — queried for SkelRoot suffix, discovered cause in kit Manny crate + sq03 master (not generic add_asset); lead scrapped approach and rewrote find_skel_root_in_asset.py |
| P2b.2 | Agent-written repair tool (now superseded) | python-engineer | **SUPERSEDED** — lead performed direct fixes on live files with editor closed |
| P2b.3 | Agent-written tests (now superseded) | python-engineer | **SUPERSEDED** — suite after the real fix: 362 pass, 1 pre-existing fail (test_author_kit_item). |
| P2b.4 | Agent-written read-back harness (now superseded) | python-engineer | **SUPERSEDED** — live repairs confirmed: kit Manny dprim refreshed at C:\projects\bb3\publish\characters\dprims\manny (backup _backup_manny_2026-09-25, kitVersion 1.2.0); sq02 and sq03 masters rebound at the Skeleton (backups _backup_sq0N_master_2026-09-25.usda); UsdSkel verified master's opinion now lands on the resolved Animation for all 6 characters, no strays. |
| P2b.gate | In-editor read-back run (lead checklist item 2a, Phase 3 P3.gate) | — | **CLOSED except the lead-run in-editor read-back** (deferred to P3.gate). |

## Phase 3 — BUILD (doc 53 §15, phases A, B, D dispatched 2026-09-25)
| # | Step | Owner | Status |
|---|---|---|---|
| P3.0 | Ledger update (RUN-STATE.md) + doc 53 D19 application | architect | **DONE 2026-09-25** |
| P3.A | Python §9 handlers, inputHash canonical, validation (SHADOWED/ORPHANED/UNREFERENCED), genanim write-through save, in-memory edits arc, tests, §4.4(iii) atomic-save resolution, theatre_tools.json regen | python-engineer (opus) | DONE 2026-09-25. theatre_py new: stagelib/_gen_anim_paths.py, animlib/_gen_anim_hash.py, animlib/_gen_anim.py, animlib/{create_gen_anim_take,add_gen_anim_mark,set_gen_anim_mark,remove_gen_anim_mark,reorder_gen_anim_marks,set_gen_anim_take_info,delete_gen_anim_take,new_gen_anim_cache_path,record_gen_anim_bake}.py, querylib/{list_gen_anim_takes,get_gen_anim_take,get_gen_anim_root_trajectory}.py, stagelib/ensure_gen_anim_arcs.py, tests/test_gen_anim_take.py (38 new). Suite 400 pass / 1 pre-existing fail (test_author_kit_item). ruff clean on new files; mypy/semgrep not installed. inputHash on mock == V21 (sha256:fa1252...cf83). §4.4(iii) RESOLVED: Sdf Save is temp-file + rename (TfSafeOutputFile → MoveFileExW REPLACE_EXISTING) on usd-core 0.26.8 (observed) and UE's bundled OpenUSD 26.03 (source only); writers rely on Save(); a failed save leaves an orphan temp file. theatre_tools.json regenerated 104 → 117 tools. Decisions: edits layer NOT pinned; create_gen_anim_take has kit_source_dir kwarg (C++ caller must pass it; env fallback THEATRE_BLOCKOUT_KIT_DIR unset today); caches .usdc; record refuses <2 marks. Findings: delete_gen_anim_take on an active take saves lay (via existing remove_payload); master skel binding authored with SkelBindingAPI unapplied. |
| P3.A-facing check | Yaw convention validation test | python-engineer | DONE: handler yaw == data-derived heel→toe yaw within 0.0001 deg for hero1_1/2_1/3_1 (0, 0, 10 deg); holds for these placements (slot 90 deg Y rotation cancels the rig convention), not a general guarantee. |
| P3.B | C++ verification spike: cache writer via ConvertAnimSequence, root frame W_c⁻¹·W_p, joint reorder to bound Skeleton order, time origin; read-back console harness; registry probe for §4.4(ii) — OW4 gate | unreal-engineer (opus) | DONE (written, unbuilt, unrun). New Source/Theatre/Private/Blocking/: TheatreGenAnimCacheWriter.{h,cpp}, TheatreGenAnimReadbackSpike.cpp, TheatreGenAnimRecordHooks.h; TheatreGenAnimBakeSpike.cpp additive (SpawnProxy optional yaw; RecordPathSpike/RecordSpike/.Abort CLI unchanged). Build.cs unchanged. Findings: ConvertAnimSequence omits the metersPerUnit translation scaling the importer applies (×100 on mpu-1.0 stages; writer fixes ×0.01/mpu and proves it via an importer round trip); child-bone locals may need a Z-up-cm skel-space basis change (harness MEASURES Identity vs SkelSpaceZUpCm, returns a decision request if neither fits); kit Manny bind != rest (bind lies down, rotX 90) — prediction: without a cache the stage-actor Manny shows lying down; exporter time origin = 0, re-authored at stageStart+n. |
| P3.D | C++ timing solver §11 incl. solved-speed corner radius (D13 stop marks sharp) | unreal-engineer (sonnet) | DONE (written, unbuilt). New: Private/Blocking/TheatreGenAnimSolver.{h,cpp}, TheatreGenAnimSolveSpike.cpp, Tests/TheatreGenAnimSolverTest.cpp (8 automation tests); additive accessors in TheatreNavDriverComponent.{h,cpp}. No CVars added. Open: PASS corners assume cruise carries through (a geometry-clamped radius makes the driver slow down unpredicted); gait-band gaps where no self-consistent gait exists (warns, uses last tried); SolveSpike's RecordPathSpike paste-back line uses hz 60 (edit to 72). |
| P3.X | Python read-back harness fixed for deleted D18 modules + RUN.md updated; Manny skinning re-check (read-only); P2.c 72 Hz block finalised in doc 54 | python-engineer (sonnet) | DONE. Harness genanim_readback.py docstrings fixed (it never imported the deleted modules); RUN.md rewritten (repair ALREADY DONE); selftest on fresh copy exit 0, rows == Expected. Manny IS skinned live (manny_geo, 8 influences/vertex, bound to .../manny/root) for hero1_1/2_1/3_1 — D18's "not skinned" finding is out of date. hero1_1 start UE 4109.77 229.94 -0.50 yaw 0. Doc 54 P2.c block finalised (DriverAccelCmS2 -1 ≡ 0; gate ≤0.001 cm, 0.0001 = baseline). |
| P3.gate | Lead build + checklist: (1) build; (2a) Python in-editor read-back; (2b) Phase B C++ read-back; (3) 72 Hz run; (4) §4.4(ii) shared-Sdf-registry test | lead | PENDING (lead): build; 2a Python in-editor read-back (RUN.md); 2b Phase B C++ read-back; 3 72 Hz run; 4 §4.4(ii) registry test. Phases C, E, F, G NOT started. |

## Notes
- Nothing in doc 53 is a lead ruling unless it cites a doc 51 decision number. As of 2026-09-25, every former
  "Architect proposal" that doc 51 D16 answered now cites one.
- **Phase 3 rules:** GO on doc 53 §15 phases A, B, D only (STOP at lead-build gate; C, E, F, G not started). sq01 is SACROSANCT. No agent writes to live C:\projects\ or T:; tests use temp copies. Live-touching steps are lead-run with complete command blocks. NO git, NO builds, Code-reviewer OFF.
- Next after the gate: Phase C (projection, needs Phase A + doc 54 Option C) and Phase E (baker; needs B PASS and 72 Hz PASS).

## OW4 GATE — PASSED 2026-09-25 (lead-run, Phase B read-back, sq02 sh001 hero1_1, 2000cm straight walk @72Hz k=3)
Verify PASS on both runs. Compressed: max 0.0026cm, root 0.0005cm, rot 0.199deg. Raw (a.ForceEvalRawData 1): max 0.0014cm,
root 0.0004cm, rot 0.083deg. Path 1999.55/1999.55cm, heading 0.000deg, time origin 1001.000, 349/349 moving frames at +0,
bounds-out 0. 2a (Python read-back, hand-made cache) PASSED earlier the same day, literal == bound.
Fixes made on the way (main session, direct edits, all built + verified by this run):
- kit + dprim manny_rig.usda: overs strip a -90X baked into bindTransforms AND geomBindTransform of manny_arg.usd (UE builds
  its ref pose from bind -> Manny lay down). TRAP: 161 hard-coded bind matrices; delete the overs when the Maya export is fixed.
- ReadbackSpike: time range read from the SHOT ROOT layer (Shot-mode composed stage reports 0..0).
- BakeSpike: the first post-tick (engine delta computed before the fixed step switched on, measured 1/60) is discarded loudly;
  any other off-dt frame still refuses. Ground trace now ignores ATheatreActor stand-ins linked to /chr/ prims (the proxy
  spawned onto hero1_1's Collider box, +84cm).
- CacheWriter: `scales` written TIME-SAMPLED when any joint drifts (GASP correctives animate scale up to 0.26); refuses if
  master authors a static `scales` (it would outrank the cache). Round-trip rotation gate is now: no joint >1deg and at most
  8 joints >0.01deg (was: any joint >0.01deg) — MAIN-SESSION DECISION, lead may veto.
- Verify time-origin probe: offset 0 wins ties; stationary frames reported as ambiguous and excluded (the -3..+3 scan picked
  -3 for the whole end idle).
OPEN (cosmetic, carry to Phase E): ball_l/ball_r export as EXACTLY 90deg while planted (input 90 +-0.08deg) — the
foot-placement toe roll is lost at idle; walking frames track. Cause not found.
PHASE E REQUIREMENTS from this gate: time-sampled scales; exclude character stand-ins from the ground trace; time origin from the
shot root; discard the pre-switch warm-up frame. Remaining lead checklist: test 4 (shared Sdf registry), then 72Hz determinism.

## §4.4(ii) SHARED Sdf REGISTRY — ANSWERED YES 2026-09-25 (lead-run test 4)
Part 1 (payloaded spike cache): C++ probe `same object=1`; an UNSAVED Python Sdf write fired SdfLayersChanged -> ObjectsChanged ->
OnPrimChanged within 50-150ms and the C++ stage read the nonce with dirty=1. Part 2 (real path): create_gen_anim_take's IN-MEMORY
edits arc + genanim file resynced /world/sq02/takes into the stage actor within 80ms; an unsaved mark write (41.09768 -> 42.09768)
was read by the C++ stage with dirty=1. D19's in-memory arc + genanim save-on-write WORK in the editor.
Findings for Phase C:
- Theatre's [autosave] saved the edits layer (with the in-memory arc) 0.6s after the test. Consistent with D19 ("saved with the
  artist's normal save"), but any "discard by closing without saving" assumption is FALSE while autosave runs.
- UE logged "Recorded the addition of prim .../takes" into its transaction system: Ctrl+Z may undo the arc while the genanim file
  stays on disk. D19's loader re-add should repair it; needs an explicit undo test in Phase C/G.
Cleanup done by the main session with the editor closed: test arc removed from sq02_sh001_lay_v001_edits.usda (now an empty layer),
test genanim file + takes/ folders deleted; backups of both in the session scratchpad.

## 72 Hz DETERMINISM GATE (D16(11), P2.c) — PASSED 2026-09-25 (lead-run, fresh editor)
L path hero1_1 sq02 sh001, k=3. Run 450cm/s: root delta A vs B 0.0000cm, off-dt 0/0, both settle t=6.86s. Walk 150cm/s (20s):
root 0.0000cm, off-dt 0/0, both settle t=16.64s. Bone deltas (diagnostic, D14 Chooser RNG): moving 0.14 / 2.08cm, standing 34.7 /
0.0cm. FIRST ATTEMPT FAILED (7.5 / 2.5cm root) - root cause was the spike, not the ABP: run A was spawned inside the console command,
so its first tick ran on the PRE-switch delta (1/60), run B (spawned from the core ticker) never did. 60 Hz only ever passed because
1/60 IS its fixed step. Fix: all three record commands defer run A's spawn to the first core tick; the warm-up "discard" added
earlier the same day was REVERTED (it hid the sample, not the step) - off-dt is strict again. PHASE E REQUIREMENT: the baker spawns
its proxy on a frame whose delta is already the fixed step (defer one core tick after enabling FApp fixed step).
ALL PHASE-2 GATES NOW CLOSED: OW4 read-back, §4.4(ii) shared registry, 72 Hz. Phase C is unblocked pending the lead's answers on
(1) gait-gap policy and (2) delete_gen_anim_take saving the whole lay.

## Phase 4 — BUILD (doc 53 §15 phases C + E, plus doc 51 D20(1) solver change) — dispatched 2026-09-25
Rules unchanged: sq01 SACROSANCT; no agent writes live files under C:\projects\ or T:; NO git; NO builds; code-reviewer OFF;
complete command blocks; line endings matched per file. STOP at a lead-build gate after C + D20 + E. Phase F (UI) and G NOT started.

| # | Step | Owner | Status |
|---|---|---|---|
| P4.0 | Ledger opened | docs-writer (haiku) | DONE 2026-09-25 |
| P4.C | UTheatreGenAnimTake projection (doc 53 §10 + doc 54 Option C), enum, shot-load + notice reconcile incl. arc repair (D19), serialisation exclusion, D8 activation API, Take console commands | unreal-engineer (sonnet) | PENDING |
| P4.D20 | Solver: gait-gap = nearest band, hit the authored time, warn (D20(1)); driver forced-gait override; automation tests | unreal-engineer (sonnet), same run as P4.C | PENDING |
| P4.E | Production baker UTheatreGenAnimBaker (§12) at 72 Hz k=3, deferred spawn, writer reuse, record_gen_anim_bake, D8 activation, progress/cancel, Bake console commands, optional post-bake verify | unreal-engineer (opus) | PENDING |
| P4.py | theatre_py suite run + ledger close | haiku | PENDING |
| P4.gate | Lead build + checklist (build; solver automation tests; Phase C smoke incl. Ctrl+Z arc test; first real bake hero1_1 sq02 sh001 with verify) | lead | PENDING |

### Orchestrator decisions for Phase 4 (MINE, not lead rulings — lead may veto)
- OD1 Activation: GenAnimTake activation is a dedicated path (`TheatreGenAnim::ActivateTake`), NOT `UTheatreShots::ActivateTakeForPrim` (map-scoped — cannot see a take outside ActorTakes — and it force-saves the shot uasset). Doc 54 §5's reading that the bake is activated as a wrapped UTheatreAnimTake in ActorTakes is REJECTED: it would serialise bake state into the shot uasset (against D2/D16(14)). Scrub needs no change: UTheatreAnimTake::Evaluate is empty; playback is the stage actor's time.
- OD2 Driver forced gait: UTheatreNavDriverComponent::GetGaitIndex classifies gait from the commanded cruise (TheatreNavDriverComponent.cpp:367-387) and the accel/decel getters follow it, so a gait run outside its band (D20) — or an explicit gait whose solved cruise lands in another band (pre-existing, D16(2)) — would be driven with a different gait's ramps than the solver predicted: silently wrong timing. Fix: additive forced-gait override on the driver (-1 = unchanged behaviour), set per leg by the baker.
- OD3 D20 "nearest band": for each gait g, solve the cruise with g's own ramps; distance = how far that cruise lies outside g's classification band (0 if inside); pick the minimum; tie -> the lower gait.
- OD4 Undo: arc repair (stagelib.ensure_gen_anim_arcs, in memory) runs on shot load AND on notice-driven refresh when an on-disk genanim file has no arc, loop-guarded, logged as a warning.
- OD5 Bake mark results (bake:arriveSeconds/leaveSeconds) are MEASURED from the recorded bake (D12: the samples are the truth); solver predictions are logged; a difference > 1 frame is a bake warning.
- OD6 Spike helpers the baker needs (deferred proxy spawn, fixed-step clock guard, ground-trace ignore of /chr/ stand-ins) are extracted into a shared unit that the spikes also call, so the lead can re-run the 72 Hz spike as a regression of the extraction.
- OD7 Projection holder = a Transient member of UTheatreShots (doc 54 Option C), cleared on PostLoad/PostDuplicate and on shot exit; GenAnimTakes never enter ActorTakes/CameraTakes.
- OD8 Activating a GenAnimTake deactivates a conflicting active UTheatreAnimTake on the same prim and marks the shot package dirty (no force save).
