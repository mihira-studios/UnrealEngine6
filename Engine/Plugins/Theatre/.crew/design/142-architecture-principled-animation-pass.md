# 142 — Architecture: Principled Animation Pass (POA)

Status: DESIGN, not built. Author: architect, 2026-12-11; **revised the same day after the lead's
rulings** (section R). Brief: `141-brief-principled-animation-pass.md`.
ADRs: 143 deliverable (format **ruled 2026-12-11**: USD default, FBX backup; scale rule NOT ratified, a
test decides), 144 style label + comparison schema (PROPOSED; "can't tell" ruled), 145 reward
composition (PROPOSED; one taste authority ruled), 146 where generation and evaluation run (**ruled
2026-12-11**: no Python rig copy, measure UE first; the branch taken waits on the measurement), 147 USD
authoring into Theatre in v1 (PROPOSED).

Labels used on every decision: **(lead, brief 141)** = the lead's ruling as written in the brief;
**(lead ruling 2026-12-11)** = a ruling listed in section R; **(orchestrator)** = required by the
orchestrator's task for this design; **(architect)** = my call, open to the lead. `[unverified]` = not
checked in code or files. Every magic number below is marked as mine with the reason; none comes from
the lead unless labelled.

---

## R. Lead rulings 2026-12-11

1. **No Python copy of the rig** (lead ruling 2026-12-11: "no python rig copy"). The Python rig mirror and
   its conformance suite are deleted from the design. An early slice **measures UE Control Rig evaluation
   throughput** instead ("measure UE first"). If UE is fast enough, the search runs in UE. Only if it is
   too slow: the search runs in **joint space** with a **joint-limits table** standing in for rig
   reachability, and the Control Rig is used only to bake what people see. Whether the generator works in
   control space or joint space is therefore contingent on that measurement. "Fast enough" is defined in
   section 6.2 (my number).
2. **USD is the default deliverable, FBX the backup** (lead ruling 2026-12-11: "USD is default, FBX is a
   backup"). The custom lossless file format and the custom Maya / Blender importers are dropped. The
   scale round-trip test measures whether UsdSkel's half-precision scales (~0.05%) are visible; FBX is used
   only if USD fails. This is about the deliverable file; it is separate from ADR 147 (what POA writes
   into Theatre's scene format, which stays "nothing in v1").
3. **The scale rule is NOT ratified** (non-uniform scale only on leaf / bend joints, stretch as child
   translation) (lead ruling 2026-12-11: "let's do a test of this and determine what's happening"). The
   scale round-trip test must include non-uniform squash on **mid-chain (non-leaf) spine joints**, since
   that case decides the rule. The lead runs the scale test personally (Maya + Blender + UE); full
   pasteable command blocks are written when that slice is built.
4. **One lead is the taste authority** (lead ruling 2026-12-11: "one lead is the authority"). The week-1
   kill test's pass/fail = the authority lead's **self-consistency** on the repeated pairs: the same pick
   on ≥ 8 of 10 repeats. Two-lead agreement (35/50 pass; 30–34 = extend by 50 more pairs; "can't tell"
   picks excluded) becomes a **warning measure**, not the gate: low agreement means the taste is one
   person's (key-person risk).
5. **The "can't tell" button is approved** (lead ruling 2026-12-11).
6. **Kimodo checkpoint licence:** the lead is passing it to legal; it is **not a blocker** (lead ruling
   2026-12-11). Slice 1 renders on the mesh that ships with Kimodo, so passing slice 1 proves the
   authority lead's consistency, **not** that stylisation reads on studio characters.
7. **Animator time, corrected:** there is no animator time to **produce** samples (custom examples,
   hundreds); quick reviews are fine. The one-time acceptance session (~30 min, 3 animators) is approved
   (lead ruling 2026-12-11).
8. **The lead runs the Maya / Blender tests personally** (lead ruling 2026-12-11).
9. **Still open, deferred until slices 1–2 report** (lead ruling 2026-12-11): headless UE overnight on a
   dedicated machine; hosting / phone security; body joints only in v1; deliverable frame rate;
   ground-level root joint / negative-scale mirroring; mixing styles in a pair. Kept in section 12, marked
   DEFERRED.

---

## C. Conflicts raised by the 2026-12-11 rulings (questions for the lead, not decisions)

Each item: the conflict, then my recommended fix **as a question**. Until answered, the design runs the
ruling as written; items a, b and c must be answered before slice 1's first session, because slice 1's
thresholds are pre-registered (section 3.4).

**a. The ≥ 8/10 self-consistency gate is statistically weak.** "Self-consistent" here = the same take
picked on both showings of a repeated pair (left/right swapped, ≥ 2 days apart, so the same take means
opposite screen sides). Binomial, n = 10, pass at
≥ 8 (computed by hand, 2026-12-11):
- a lead who is only **65%** self-consistent passes **26%** of the time (P(X ≥ 8 | p = 0.65) = 0.2616);
- a truly **85%** lead **fails 18%** of the time (P(X ≥ 8 | p = 0.85) = 0.820);
- a lead picking at random (50%) passes 5.5% of the time (56/1024).
Options: (i) **30 repeats in week 1, pass at ≥ 23/30 (77%)**: 65% lead passes 12%, 85% lead passes 93%,
random lead passes 0.3%; cost +20 judgments for the authority lead (~10 min, once; week 1 becomes 80
judgments ≈ 40 min, still inside 1 h). (ii) **Keep ≥ 8/10, treat a pass as provisional**, re-checked
cumulatively by the weekly 5 retest repeats (section 5.3): at week 5 the authority has 30 repeats; same
≥ 23/30 rule then, failure at that point stops the learned half. (iii) Keep the gate as ruled and accept
the error rates above. **Question:** I recommend (i) — a kill test that passes a 65% judge one time in four
is not a kill test, and it costs 10 minutes once. Which do you want?

**b. How "can't tell" counts on a repeated pair is undefined.** Cases: tie on both showings; tie on one and
a pick on the other. Readings: (1) tie/tie = consistent, tie/pick = inconsistent; (2) any repeat with a tie
is excluded (n shrinks below 10; a lead who says "can't tell" on hard pairs is then never measured on
them); (3) tie/pick counts half. **Question:** I recommend (1) with a minimum of 8 counted repeats — a
consistent "can't tell" is a consistent judgment, and excluding ties would let the gate skip exactly the
pairs that test consistency. The app reports the tie rate either way. Which reading?

**c. The second lead's ~1 h/week.** With one authority, the second lead's picks can be (i) **freed** —
nothing after week 1; (ii) **tracked only** — shared pairs only, for the agreement warning; (iii) **used as
a prior / trained on with a per-lead offset**, scored at the authority's utility. Budget arithmetic per
answer (section 5.3): authority 100 judgments/week (~50–60 min) in every case; second lead after week 1 =
(i) 0, (ii) 35/week (~18–20 min: 15 progress + 15 control + 5 retest), (iii) 100/week (~50–60 min,
unchanged). Week 1 is 60 judgments for both leads under every answer, because the agreement warning is
ruled to exist. Under (i) the ongoing key-person warning is lost after week 1. **Question:** I recommend
(ii): it keeps the key-person warning alive at a third of the time, and keeps the second lead's taste out
of the model (which is what "one authority" says). Which answer? Also: **which lead is the authority?**
And **if the authority fails the gate but the second lead passes it** (both do the week-1 repeats), does
the second lead become the authority, or does the learned half stop?

**d. The throughput slice needs a Control Rig, and the real one is not built yet.** If slice 3 waits for
the studio-rig rebuild (slice 6) it is not early. Proposal: measure on a **stand-in** Control Rig, then
re-measure on the rebuild in slice 6. A stand-in exists in this engine checkout:
`Templates/TemplateResources/High/Characters/Content/Mannequins/Rigs/CR_Mannequin_Body.uasset` (file found
2026-12-11; whether its solve cost is comparable to the studio rig's — IK chains, stretch, bend / twist
drivers — is **[unverified]**). Two more parts of the same problem: (1) "takes/hour on the overnight
machine" presumes a machine that open question Q7 has not granted (deferred) — proposal: measure on the
lead's workstation, report per process and how it scales with process count, re-measure when a machine
exists; (2) a naive harness that drives the rig frame-by-frame from Python may measure Python call
overhead, not the Control Rig — proposal: the harness reports both, so a slow Python handoff is not
mistaken for a slow rig (a small batch-evaluate function would fix the former). **Question:** OK to
measure on `CR_Mannequin_Body` on your workstation and treat the verdict as provisional until slice 6?

**e. The joint-space fallback re-opens the rig-reachability risk.** The design moved the generator into
control space so the pass could never write bend / twist values the real rig cannot produce (section 13
item 4). A joint-limits table covers **per-joint ranges only**, not **coupled drivers** (twist joints
driven by a parent's rotation, bend joints driven by the knee / elbow angle, stretch tied to IK distance).
In joint space the search can produce combinations the rig can't, and animators then can't pose their rig
to match. Further: "Control Rig used only to bake what people see" needs a **joints -> controls** solve
(Control Rig's backwards-solve event); whether the rebuilt rig has one is **[unverified]**. Without it, the
Control Rig contributes nothing in the fallback and the deliverable is the searched joints as-is. With it,
what people see is the forward solve of back-solved controls, which differs from the searched take wherever
reachability failed — fine for honesty (everything shown is re-scored), bad for search efficiency.
**Question:** if the fallback is taken, do you accept per-joint limits only, or should slice 5 also
encode the main coupled drivers as constraints in the table (more work, closer to the rig)?

**f. Dropping the self-checking importers removes the "never silent" check.** The per-frame comparison in
the scale test still needs comparison tooling in Maya, Blender and UE: scripts that dump per-frame world
joint matrices, and one script that compares them. These are **test scripts inside slice 2**, not shipped
importers. In production there is **no self-check** on an animator's import: a bad import (wrong unit
setting, bone-orientation option) is silent. **Question:** do you want a small in-production check (e.g.
a "verify import" script an animator can run against the USD file), or none?

**g. Renumbered slices.** Deleted: old slice 7 (rig mirror + conformance suite) and old slice 10 (Maya and
Blender importers). Added: new slice 3 (UE Control Rig throughput measurement). Old -> new: 1->1, 2->2,
(new) 3, 3->4, 4->5, 5->6, 6->7, 8->8, 9->9, 11->10, 12->11, 13->12, 14->13, 15->14, 16->15, 17->16,
18->17. Every slice number, ADR section reference, dependency list and AC mapping in docs 142–147 was
updated to the new numbers on 2026-12-11. (No question; recorded for checking.)

**h. UsdSkel shears too — "FBX if USD fails" may not rescue mid-chain squash** (found while applying
rulings 2 and 3). UsdSkel composes joints as matrix products: `jointSkelSpaceTransform =
jointLocalSpaceTransform * parentJointSkelSpaceTransform` (openusd.org UsdSkel intro page, read
2026-12-11). Matrix products shear when a non-uniformly scaled parent has a rotated child — the same as
Maya with segment scale compensate off and Blender with full scale inheritance. UE's `FTransform` composes
without shear. So on the mid-chain spine squash case, **the USD file itself** (not only the DCC import)
cannot express what UE shows; half precision is the small question, composition is the big one. FBX into
the same DCCs meets the same composition, so it is unlikely to fix this case [unverified until slice 2].
**Question:** if slice 2 shows mid-chain squash visibly differs in USD, is the fix (A) accept the
difference, (B) the scale-safe rule (ADR 143 option C), or (C) imposing one inheritance mode on the studio
rigs — rather than switching to FBX?

**i. Easy retest pairs inflate self-consistency.** The 10 repeats were spread over all strata, including
Kimodo-vs-high-strength pairs that may be obvious; consistency on obvious pairs says little about taste.
**Question:** draw the repeats only from the medium-difference strata (low-vs-medium, medium-vs-high,
Kimodo-vs-medium), and report consistency per stratum? I recommend yes.

**j. Whose picks count in the progress chart and the v1 acceptance test?** Both were designed on both
leads' picks (30 shared progress pairs/week; 100 acceptance pairs, 50 per lead). Authority-only halves the
progress data: 15 pairs/week at 70% has a 95% interval of **45%–87%** (Wilson, mine), 30 over two weeks
**52%–83%**. Authority-only acceptance = 100 pairs from one lead = his whole review week. **Question:** the
progress chart and the 70% acceptance figure — authority only, or both leads (with the second lead's
figure shown alongside)? I recommend authority-only for the gate figures, both shown.

**k. The lead's own hands-on time is outside the 1 h/week.** Rulings 3 and 8 put the scale test (UE, Maya,
Blender) on the lead personally; slices 3, 6, 7, 9, 12 and the first runs of 15 are also lead-run (agents
never build or run the editor). AC6 ("lead time ≤ ~1 h/week") was written for review time. Week 1–2 asks
for slice 1's judgments plus slices 2 and 3. **Question:** confirm AC6 counts review time only, and that
slices 2 and 3 can share weeks 1–2 with the judgments?

**l. FBX backup per DCC or for both?** If USD passes in Maya but fails in Blender (or the reverse), is FBX
used only for the failing DCC? I recommend per DCC (the rule "FBX only if USD fails" applied per
destination).

---

## 0. The design in ten lines

1. Kimodo blocking comes in, is retargeted ONCE in UE (IK Retargeter) onto the studio standard skeleton,
   and is cached as a "blocking package" (joints + contacts + root path + intent events). (architect)
2. A **procedural generator** written in plain Python (host-agnostic: runs inside UE's Python and in a
   normal Python for tests) turns the blocking into curves using ~28 settings: key-pose choice, pose
   push, retime, ease, anticipation, overlap, arcs, squash/stretch, secondary, staging. It writes
   **control curves on the rebuilt studio Control Rig** if UE is fast enough to search in, else **joint
   curves** clamped by a joint-limits table (lead ruling 2026-12-11; section 6). (architect, built on lead,
   brief 141 decisions 1–4)
3. **Critics** measure how much of each principle a take has; a **Kimodo-constraint term** measures
   contacts / balance / root path / event order *after undoing the pass's own retime*, so timing and
   amplitude stay free. (lead, brief 141 decision 3; time-warp mapping is architect)
4. A **taste model** (Gaussian-process preference model, ~18 inputs) learns from the **authority lead's**
   A/B picks how much of each measured principle is right in each context and style. It, not the
   critics, is the objective; critics are its rulers and diagnostics. (orchestrator objection 7 +
   architect; one authority = lead ruling 2026-12-11)
5. An **overnight search** (CMA-ES per clip) optimises the settings against: defect gate, then taste
   model minus Kimodo-constraint penalty. **There is no Python copy of the rig** (lead ruling 2026-12-11).
   UE Control Rig throughput is measured first; if fast enough the search runs in UE, else in joint space
   with the Control Rig baking only what people see. (ADR 146)
6. The deliverable is **baked bound-skeleton joints in a USD (UsdSkel) file; FBX is the backup** (lead
   ruling 2026-12-11). No custom file format, no custom importers. The scale rule is decided by a test the
   lead runs. (ADR 143)
7. Every take, render, comparison and pick carries a **style id** from day one; picks are append-only and
   carry the lead's identity. (lead, brief 141 decision 7; schema ADR 144)
8. A tiny LAN-hosted web app (phone-usable) serves daily A/B sessions of grey-mannequin playblasts, with a
   "can't tell" button (lead ruling 2026-12-11), mixing active-learning pairs, progress pairs, blind
   Kimodo controls and retest repeats inside ~12 min/day for the authority lead. (architect)
9. v1 writes **no USD into Theatre's scene format** by default (ADR 147) — separate from the deliverable
   being a standalone USD file; an optional later slice reuses the existing DCC joint-take shape so no
   scene-format bump is needed. (architect)
10. The first three slices are the authority-lead consistency test (kill shot), the scale round-trip test
    and the UE Control Rig throughput measurement; nothing freezes before they report. (orchestrator +
    lead ruling 2026-12-11)

---

## 1. Facts this design rests on (and where they come from)

### 1.1 Kimodo (read in `C:\dev\python\kimodo`, 2026-12-11)
- Skeletons: **SOMA** (default; model runs on `somaskel30`, exports `somaskel77`), SMPL-X 22 (docs call
  it "not recommended ... severe retargeting artifacts"), Unitree G1 34. (`docs/source/key_concepts/skeleton.md`)
- All Kimodo SOMA training data is on **one uniform body proportion** (same doc). Any studio body differs
  from it, so a retarget is unavoidable.
- NPZ output per sample: `posed_joints [T,J,3]` global positions, `global_rot_mats [T,J,3,3]`,
  `local_rot_mats [T,J,3,3]`, `foot_contacts [T,4]` (left heel, left toe, right heel, right toe),
  `smooth_root_pos [T,3]`, `root_positions [T,3]`, `global_root_heading [T,2]`. Also SOMA BVH (cm, local
  rotations + root translation). (`docs/source/user_guide/output_formats.md`)
- Coordinates: **Y-up, metres, +Z forward**, root starts at XZ = (0,0), heading 0 faces +Z.
  (`key_concepts/constraints.md`)
- Frame rate: **30 Hz** ("Kimodo operates at 30 Hz", `user_guide/seed_dataset.md`; converter writes 30 Hz,
  `motion_convert.md`).
- Contacts: **feet only** (heel/toe per foot) in the output. No hand / prop / sit contacts are emitted.
  A reusable heuristic exists: `kimodo/motion_rep/feet.py::foot_detect_from_pos_and_vel` (height under a
  threshold AND speed under a threshold; assumes floor at y = 0). Metrics in `kimodo/metrics/foot_skate.py`
  (`FootSkateFromContacts`, `FootSkateRatio`, `FootContactConsistency`) are directly reusable as the
  Kimodo-constraint term's foot part (Apache-2.0 code; **model checkpoints are licensed separately** per
  `project_info.md` — with legal, not a blocker, lead ruling 2026-12-11; Q12).
- Limits: max **10 s per prompt**; multi-prompt sequences put the transition at the start of the next
  prompt; the model foot-skates without its post-processing. (`key_concepts/limitations.md`)
- A skinned SOMA mesh ships: `kimodo/assets/skeletons/somaskel77/skin_standard.npz` (used by
  `kimodo/viz/soma_skin.py`). This is what spike 1 renders.

### 1.2 The Theatre UE -> Kimodo integration: UNKNOWNS (not built; nothing in the plugin repo)
The design must not assume any of these; slice 4 ("Blocking package contract") pins them when the
integration exists:
- U1. Which Kimodo skeleton it runs (SOMA 77 / 30 / SMPL-X).
- U2. What it hands over: Kimodo NPZ, BVH, a Theatre take (UsdSkel), or UE AnimSequence on a UE skeleton.
- U3. Whether contacts arrive explicit (Kimodo `foot_contacts`, post-processed or not) or must be
  detected; whether hand / sit / prop contacts exist at all.
- U4. Whether it is already retargeted onto the studio skeleton (and by which retargeter).
- U5. Frame rate handed over (30 Hz native vs resampled to the shot's 24 fps).
- U6. World placement: canonical Kimodo origin, or already in shot world (UE cm, Z-up).
- U7. How shots longer than 10 s are stitched (seam frames must be known to key-pose extraction).
- U8. Whether the integration keeps the prompt / intent text (useful context for the taste model).

### 1.3 The studio skeleton (from a memory note, NOT verified in code)
From `project_mihira_skeleton_retarget.md` (note dated 2026-11-16/17, not re-checked):
- The studio standard is "family S", **95 joints** (maleA/C/D, femaleB/C/D); Rudra-family rigs have 341.
  Advanced Skeleton names (`Root_M`, `Chest_M`, `Hip_L`), deform skeleton only, Maya units m, Y-up,
  A-pose, a `DeformationSystem` group scaled 93x. [unverified]
- Twist "Part" joints lose their drivers in a plain retarget (candy-wrap) — a twist step is needed. [unverified]
- Whether bend joints are leaves, whether any joint uses negative scale for mirroring, whether Maya
  segment scale compensate is on, and whether there is a ground-level root joint: **all unknown**. Slice 2
  (scale test) and slice 5 (studio rig spec) answer them.

### 1.4 Theatre (from CLAUDE.md and the theatre_py checkout)
- Stage convention: 24 fps, Y-up, metersPerUnit 1.0 in USD; agent surface is UE convention (cm, Z-up).
  Shots have camera takes and an active camera in scene data; cast prims live under `/world/{scope}/chr`.
- `querylib.get_scene_snapshot` exists (UE-coords snapshot incl. camera intrinsics) — read.
- `animlib.load_skel_anim_to_layer` exists; the previz B4 import writes DCC-shaped joint takes at
  `takes/<slot>/anim/vNNN/{seq}_{shot}_{slot}_anim_vNNN.usdc` (CLAUDE.md; file layout not re-read).
- UsdSkelAnimation `scales` is **`half3[]`**, translations `float3[]`, rotations `quatf[]` (verified on
  openusd.org API page, 2026-12-11).
- UsdSkel composes joint transforms by **matrix product** (`jointSkelSpaceTransform =
  jointLocalSpaceTransform * parentJointSkelSpaceTransform`; openusd.org UsdSkel intro, read 2026-12-11).
  So a non-uniformly scaled parent with a rotated child shears in USD, unlike UE (conflict h).
- A stand-in Control Rig exists in this engine checkout:
  `Templates/TemplateResources/High/Characters/Content/Mannequins/Rigs/CR_Mannequin_Body.uasset` (found by
  file search 2026-12-11; contents and solve cost not inspected).

---

## 2. System shape

```
 Kimodo (via the planned Theatre integration)            Theatre USD shot (camera take, cast)
        |  U1–U8                                                   | read-only theatre_py handlers
        v                                                          v   (UE coords at the boundary)
 [A] Blocking ingest (UE IK Retargeter, once per clip) -> Blocking package (studio skeleton)
        |                                                          |
        v                                                          v
 [B] Generator (Python, host-agnostic): settings theta -> control curves (UE branch)
        |                                                 or joint curves + limits table (fallback)
        v
 [F] Overnight search (CMA-ES per clip), each candidate:
        UE branch:       [G] UE Control Rig R evaluates -> bound joints -> [D] critics, gate, K -> [E] taste -> score
        fallback branch: joint curves -> skeleton FK in Python (no rig) -> [D] -> [E] -> score
        |
        v  night's shortlist
 [G] UE bake (headless): Control Rig R -> bound-skeleton joints (fallback: back-solve to controls first,
        conflict e) -> score from UE joints -> USD deliverable (ADR 143; FBX only where USD failed)
        -> [H] grey-mannequin review renders (UE) -> [I] store (ADR 144) -> [J] review app
        -> picks -> [E] taste model retrain (daily)
        -> animators open the USD file in Maya / Blender with the stock importers
                                                           (optional [L] Theatre joint take, ADR 147)
```

Note on the fallback branch: forward kinematics of the bound skeleton in Python (turning joint local
transforms into world positions for the critics) is **not a rig copy** — it has no controls, IK, stretch
or drivers. That is my reading of ruling 1's fallback, which needs world joints to score anything. (architect)

### 2.1 Components and ownership

| | Component | Owns | Discipline |
|---|---|---|---|
| A | Blocking ingest | Kimodo -> studio skeleton retarget (UE IK Rig / Retargeter + twist step), 30 -> 24 fps resample, contact/event extraction, blocking package file | unreal + python |
| B | Generator | the POA operators over control curves (UE branch) or joint curves (fallback); settings vector theta; key-pose selector | python |
| — | Rig spec | ONE description of the studio rig: joint list, rest pose, controls, IK chains, stretch/squash rules, bend/twist drivers, limits, + a Maya-exported pose set as the rebuild's acceptance test. The Control Rig is built from it; in the fallback the **joint-limits table** is derived from it | unreal + Maya |
| D | Critics + gate + K-term | per-principle measures z, defect flags, Kimodo-constraint penalty K; input = world joint arrays only, so unit-testable without UE | python |
| E | Taste model + pair selector | GP preference model on the authority's picks; daily retrain; pair proposals | python/ML |
| F | Overnight search | CMA-ES per clip, scheduling, candidate shortlist; runs in UE's Python (UE branch) or plain Python (fallback) | python (+ unreal) |
| G | UE evaluation + bake | Control Rig R evaluates control curves (per candidate in the UE branch; shortlist only in the fallback), bakes bound skeleton, writes the USD deliverable | unreal + python |
| H | Review renders | UE headless playblasts: grey mannequin on the studio body, shot camera or default camera, other cast as grey proxies | unreal |
| I | Store | takes, renders, comparisons, picks, tags, model versions, style ids, authority record | data |
| J | Review app | phone-usable A/B sessions with "can't tell", progress chart | frontend + data |
| L | (optional) Theatre joint take | write pass output as an existing-shape joint take | python |

Removed 2026-12-11: the portable evaluator (Python rig mirror, old C) and the DCC importers (old K) (lead
ruling 2026-12-11, rulings 1 and 2).

Dependency direction: B and D import nothing from UE. G and H call into the same B code (inside UE's
Python) and the same rig spec. The store is the only shared state between nights.

---

## 3. Spike 1 — authority-lead consistency test (THE kill shot) + two-lead agreement warning

**Why first:** if the authority lead does not pick the same way twice, the only judge of "better" is noise
and the learned half has nothing to learn from (lead ruling 2026-12-11 makes the authority's
self-consistency the gate). Whether the second lead shares that taste is measured too, as a key-person
warning, not a gate.

### 3.1 The chicken-and-egg answer: a throwaway "variant maker" (architect)
In week 1 there is no generator, no Control Rig, no studio retarget. So:
- **Source clips:** 25 Kimodo SOMA clips (a spread: walk-and-stop, turn, sit, stand up, reach/pick up,
  gesture/point, jump, run-stop, push, look around), generated with Kimodo's own post-processing on.
  Fallback if the checkpoint is not available to the python engineer that week: the 8 SOMA example
  motions shipped under `kimodo/assets/demo/examples/kimodo-soma-rp/` plus whatever can be generated.
  25 is mine: 2 pairs per clip keeps any one clip from dominating.
- **Variant maker (Python, numpy, throwaway — deleted after spike 1):** joint-curve edits on Kimodo's
  `local_rot_mats` + `root_positions`, one operator at a time:
  1. *Retime*: monotone time warp that holds near speed minima and compresses transitions.
  2. *Ease*: slow-in/slow-out power on the spacing between detected speed minima.
  3. *Amplitude push*: scale each joint's rotation deviation from a low-passed version of itself around
     key frames.
  4. *Lag down chains*: per chain (spine->neck->head, clavicle->arm->hand), delay + decay of rotation
     curves (overlap / follow-through).
  5. *Anticipation*: a short counter-rotation of the spine/root before speed peaks.
  6. *Squash on the spine*: per-joint scale on spine joints, volume-kept.
  Every variant then gets a cheap **foot re-lock** (analytic two-bone IK on hip/knee/ankle during Kimodo
  contact frames, contacts mapped through the time warp) so variants don't fail on foot slide.
  Each operator has three strengths: low / medium / high (my values, tuned by eye by the python engineer
  before any lead sees a pair).
- **What the leads look at:** the **SOMA 77 standard skinned mesh** (Kimodo's `skin_standard.npz`,
  linear-blend skinned, so joint scale shows), grey matte, ground grid, fixed 3/4-front camera at chest
  height, 24 fps, 1280x720, **side by side, synchronised, left/right randomised**, looping. Rendered
  headless in **Blender** (`blender --background`, Workbench engine) from a script that builds the
  SOMA mesh + armature + weights from the NPZ. Not the studio body (section 3.5).

### 3.2 Pair design (architect)
- **Defect filter before sampling:** a candidate is excluded if it has foot slide > 2 cm during any
  contact frame, a joint angular-acceleration spike above the pop threshold, or visible self-intersection
  (capsule test). Reason: agreement on "broken vs fine" is inflated and tells us nothing about taste.
- **Near-identical filter:** both sides must differ by at least the "low" strength of one operator.
  Reason: pairs below the leads' just-noticeable difference are coin flips.
- **50 pairs, stratified** (counts mine; they follow the two questions v1 will actually ask):
  - 20 **Kimodo vs variant** (the form of the v1 success question): strength low 5 / medium 10 / high 5.
  - 30 **variant vs variant, same clip, same operator, different strength** (the form of the taste
    question): low-vs-medium 8, low-vs-high 8, medium-vs-high 14.
  - Operators spread evenly (5 operators x ~6 pairs; squash in ≤ 6 because SOMA's body isn't the studio's).
- **Retest subset (the gate's data):** 10 of the 50 shown again **≥ 2 days later, left/right swapped**, to
  both leads (lead ruling 2026-12-11: gate on ≥ 8 of 10). Which strata they come from is conflict i; the
  count may grow to 30 (conflict a).
- **Order:** each lead sees the same 60 judgments in a different random order, 12 per day over 5 days.
- **"Can't tell" button:** present (lead ruling 2026-12-11, ruling 5). How it counts on a repeated pair
  is conflict b; for two-lead agreement, "can't tell" picks are excluded (lead ruling 2026-12-11).

### 3.3 Budget (week 1, per lead)
60 judgments x ~30 s (two loops of a 3–8 s clip + choose + optional tag; my estimate, measured by the app
as response time) = **30 min**, i.e. ~6 min/day, for **both** leads (the second lead's week-1 picks are
what the agreement warning is computed from). If conflict a's option (i) is chosen, the authority does 80
judgments (~40 min). Inside the 1 h/week either way.

### 3.4 The gate, the warning, and their statistics
**Gate — authority self-consistency (lead ruling 2026-12-11):**
- **PASS: the authority makes the same pick (the same take, whichever side it is shown on) on ≥ 8 of the
  10 repeats.** Counting of "can't tell" on a
  repeat: conflict b. Error rates of this gate: conflict a (a 65%-consistent lead passes 26% of the time;
  an 85% lead fails 18%).
- **FAIL: < 8 of 10.** The learned half (slices 10–16) is not built beyond scaffolding. The procedural
  generator still ships with hand-set defaults. What follows (the second lead as authority if their own
  repeats pass, or more repeats, or stop) is the lead's call — conflict c, last question.
- What a pass proves: that this lead's taste on these proxy pairs is stable enough to learn. It does not
  prove that stylisation reads on studio characters (section 3.5, lead ruling 2026-12-11 ruling 6).

**Warning — two-lead agreement (lead ruling 2026-12-11; bands carried from the original design):**
- A = share of the 50 pairs where both leads picked the same side, **"can't tell" picks excluded** (lead
  ruling 2026-12-11). Chance = 50%. Reported with a **Wilson 95% interval** and Cohen's kappa.
- **No warning: ≥ 35/50 agree (≥ 70%)** (35/50 is the lead's figure; if exclusions shrink n, the same 70%
  share applies — my reading).
- **Extend: 30–34/50** -> 50 more pairs over weeks 2–3 inside the normal budget, decided at n = 100
  (interval at 70% narrows to 60%–78%). Read agreement by stratum: high agreement on large differences +
  ~50% on small ones means "small pairs are below the JND", not "the leads disagree".
- **Warning: ≤ 29/50.** Recorded: **the taste being learned is one person's** (key-person risk: if the
  authority leaves, the model encodes a taste no one else holds). The learned half proceeds.
- How wide 50 is: at A = 70% the 95% interval is **56%–81%**; at 60% **46%–72%**; at 80% **67%–89%**.
- Context: two judges each ~85% self-consistent with one shared taste agree about 0.85² + 0.15² ≈ **74%**,
  so 70% is about what agreement can be when the taste is shared.
- **Also reported, not gated:** agreement and self-consistency per stratum and per operator; each lead's
  "can't tell" rate.
- **Pre-registration:** gate, counting rule for "can't tell" (conflict b), number of repeats (conflict a),
  repeat strata (conflict i), warning bands and strata are fixed in the store before the first session.

### 3.5 Honest limits of spike 1
- It measures consistency on a **proxy**: the SOMA mesh that ships with Kimodo and throwaway variants.
  **Passing slice 1 proves the authority lead's consistency, not that stylisation reads on studio
  characters** (lead ruling 2026-12-11). Therefore the authority's retest repeats (5/week) and, if kept,
  the shared pairs keep being measured every week (section 5.3); a later drop is a stop signal too.
- Forced choice on similar pairs lowers consistency; the "can't tell" button and the near-identical filter
  are the levers.

---

## 4. Spike 2 — scale round-trip test (the lead runs it: UE, Maya, Blender)

### 4.1 What is tested (orchestrator + brief + lead ruling 2026-12-11)
Two questions: **(Q-precision)** are UsdSkel's half-precision scales (~0.05%) visible (lead ruling
2026-12-11, ruling 2)? **(Q-rule)** what happens to non-uniform scale on mid-chain joints, which decides
whether the scale rule is needed (lead ruling 2026-12-11, ruling 3: "let's do a test of this and determine
what's happening")?
- **Case 1 — mid-chain spine squash/stretch (decides the rule):** a non-leaf spine joint scaled
  **(1.3, 0.85, 0.85)** (the brief's case) and a volume-kept squash (e.g. 0.8 along the bone, 1.12 across;
  mine), with the chest child rotated **40°** (three sub-cases: about each local axis), over 24 frames
  ramping in and out.
- **Case 1b — squash on consecutive mid-chain spine joints at once** (two or three non-leaf spine joints
  scaled together, children rotated) — the compounding case a real squash pose produces.
- Case 2: same on an arm chain (upperarm scaled, forearm rotated) — limbs are where stretch lives.
- Case 3: non-uniform scale on a **bend joint** only (if bend joints are leaves, this is the scale-safe
  case).
- Case 4: **negative scale / mirroring**: inspect the studio skeleton's rest pose for any negative scale on
  left/right joints; if found, animate a left/right pair through a rotation and compare.
- Case 5: a synthetic 4-joint chain built in UE (isolates semantics from rig quirks) plus the studio
  family-S skeleton (needs the standard mesh the lead said he will provide — dependency).

### 4.2 Paths compared
UE bake -> (a) **USD via UE's stock USD animation export**, (b) **USD via a small pxr writer** run in UE's
Python from the baked joint transforms (we control units, joint order, time codes), (c) **FBX** via UE
export (the backup) -> import into **Maya** (stock USD import and FBX, segment scale compensate **on** and
**off**) and **Blender** (stock USD importer; FBX importer with automatic bone orientation off) -> dump
**world-space joint matrices per frame** from every DCC and from UE -> compare. Also: USD composed in pxr
itself (no DCC) — this separates "the file can't express it" (conflict h) from "the importer changed it".
To isolate precision, the same transforms are also composed with float scales (from the UE dump): the
difference is what half precision costs.

**Test tooling (part of this slice; conflict f):** a dump script per host (Maya `cmds`/OpenMaya, Blender
`bpy`, UE Python, pxr) writing per-frame world joint matrices to one plain format, and one compare script
producing the table. These are **test scripts, not shipped importers**; nothing in production self-checks
an animator's import unless the lead asks (conflict f).

### 4.3 Measures and pass bands (mine)
Per joint per frame: position error (cm), rotation error (deg), scale ratio error (%), and **shear**
(off-diagonal after polar decomposition of the DCC world matrix; UE has none by construction).
- **Q-precision:** numeric proxy = the half-vs-float difference must be ≤ 0.05 cm position and ≤ 0.1%
  scale at every joint, every frame (mine: 0.05 cm is below anything visible at playblast resolution).
  "Visible" is finally the lead's eye: a side-by-side playblast of the studio mesh, UE vs the DCC import,
  on the cases above.
- **Q-rule (composition):** per case per path: position ≤ 0.05 cm, rotation ≤ 0.05°, scale ≤ 0.1%, shear
  ≤ 1e-4 vs UE (mine), plus the lead's side-by-side look on Cases 1 and 1b. A path can pass Q-precision and
  fail Q-rule (conflict h).

### 4.4 Outcome handling
- **Format:** USD is the deliverable (lead ruling 2026-12-11). FBX is used only if USD fails — per DCC is
  my reading (conflict l). If USD's failure is composition (Q-rule), FBX is unlikely to help (conflict h).
- **Scale rule:** decided from Cases 1 / 1b: if mid-chain squash matches (or the difference is not
  visible), non-uniform scale is allowed anywhere (ADR 143 option A); if it visibly differs, the lead
  chooses between accepting it, the scale-safe rule (option C) and imposing an inheritance mode (option B)
  — conflict h.
- **Who runs it:** the lead personally, UE + Maya + Blender (lead ruling 2026-12-11, rulings 3 and 8).
  Full pasteable command blocks are written when this slice is built, not now.

---

## 5. The learning loop

### 5.1 Generator settings (theta) — planned dimensionality ~28 (architect)
| Group | Dims | What |
|---|---|---|
| Key-pose selection | 5 | key density (keys/s), detector weights: contact events, speed minima, end-effector path extremes, pose saliency; min spacing |
| Pose push | 4 | amplitude per region: spine, arms, legs, head |
| Retime | 4 | hold length on keys, timing contrast (fast/slow ratio), ease-in exponent, ease-out exponent |
| Anticipation | 2 | amount, lead frames |
| Overlap / follow-through | 4 | lag per chain level, decay, overshoot, settle |
| Arcs | 2 | path smoothing strength, arc bias on end effectors |
| Squash / stretch | 3 | amount, volume-keep strength, speed-driven stretch |
| Secondary | 2 | head settle, hand settle |
| Staging | 2 | torso/head turn toward camera for silhouette, limit |

28 is mine: one or two knobs per principle the brief names, plus key selection (objection 6). It is the
largest space CMA-ES searches reliably in a few thousand evaluations per clip. The settings mean the same
in either branch; what the operators edit differs: **control curves** (IK effectors, FK controls; the rig
solves the joints) in the UE branch, **joint rotation / translation / scale curves** clamped by the
joint-limits table in the fallback (lead ruling 2026-12-11; section 6). Where the squash operator may put
scale waits on slice 2 (section 4.4).

### 5.2 Key-pose selection is a searchable, learnable setting (orchestrator objection 6; architect)
No fixed algorithm. Candidate keys come from several detectors, each a frame score: contact on/off,
root/end-effector speed minima, end-effector path direction extremes, and pose saliency (error of
interpolating the frame from its neighbours, Douglas-Peucker style). Selection = pick N = density x
duration frames maximising the weighted score with a minimum spacing (dynamic programming). The weights,
density and spacing are 5 of the 28 search dims. Two measures feed the taste model so the authority's
picks decide how far from mocap to go: **key density** and **timing departure** (how far the pass's time
warp is from identity — 0 = Kimodo's timing kept). A pass that drifts back to mocap keys shows up as
timing departure ≈ 0, and the taste model learns whether the authority punishes that.

### 5.3 Daily review sessions and the lead-time budget (architect, inside lead, brief 141 decision 6)
Assumption: ~30 s per judgment (measured in spike 1; replan if different). The **authority** plans on
**20 judgments per 12-minute session** x 5 days = **100 judgments/week = ~50–60 min**.

| Pair kind | Authority per week | Second lead per week: (i) freed / (ii) tracked only / (iii) prior | Purpose |
|---|---|---|---|
| Active-learning | 60 | 0 / 0 / 60 | taste model training; pairs where the model is least sure (5.5) |
| Progress (current pass vs previous pass, same clip) | 15 | 0 / 15 / 15 | **the progress chart** |
| Control (pass vs raw Kimodo, blind) | 15 | 0 / 15 / 15 | v1 success estimate, rolling |
| Retest repeat (L/R swapped, ≥ 2 days later) | 5 | 0 / 5 / 5 | self-consistency over time (the authority's keeps the gate honest, conflict a option ii) |
| Spare (new style onboarding, re-checks) | 5 | 0 / 0 / 5 | |
| **Total** | **100 (~50–60 min)** | **0 / 35 (~18–20 min) / 100 (~50–60 min)** | |

The second lead's column is conflict c; until answered, (ii) is planned. Under (ii) and (iii) the 35
shared pairs/week give an ongoing two-lead agreement figure (the key-person warning) for free; under (i)
it ends after week 1. After weeks 6–8: two sessions/week = ~24 min/week for the authority (lead, brief 141
decision 6), mix unchanged, so the progress chart widens to a 4-week window. A new show's style: back to
daily, spare budget goes to that style.

**Precision of the charts (state it):** authority-only progress pairs, 15/week at 70% -> 95% interval
45%–87%; on a 2-week window (30) -> 52%–83%; with both leads counted (conflict j) the 2-week window has 60
-> 58%–80%. The chart is a trend with wide error bars, drawn with them.

### 5.4 Taste model (architect; ADR 145)
- **Form:** Gaussian-process preference model (Thurstone/probit likelihood, i.e. a Bayesian
  Bradley-Terry with a smooth utility), Laplace approximation, ARD squared-exponential kernel on the
  inputs below, times a **style kernel** (learned correlation between styles: one model, labels as input —
  lead, brief 141 decision 7). **Trained on the authority lead's picks** (lead ruling 2026-12-11). The
  original per-lead offset exists only under conflict c answer (iii) (the second lead's picks as a prior:
  shared utility + per-lead deviation, scored at the authority's utility); under (i) and (ii) there is no
  lead term and the second lead's picks are stored but never trained on.
- **Inputs (~18):** 10 measured principle amounts z (timing contrast, ease profile, arc smoothness,
  anticipation amount, overlap lag, squash amount, volume error, silhouette clarity, key density, timing
  departure) + ~7 context features (action class from Kimodo intent, root speed, contact count,
  duration, shot size from camera distance / focal, has-camera flag, cast count) + style id.
- **"Can't tell" picks** enter the likelihood as a tie (an ordinal probit with a tie band, whose width is
  learned) rather than being dropped — they say "these two are within the JND", which is information. (architect)
- **Why inputs are measured amounts, not raw settings:** the same theta means different things on a
  stroll and a jump; measured amounts transfer across clips, are fewer dims, and are exactly the "how
  much of each principle" the brief asks the leads to set. It also kills critic gaming by construction:
  pushing a critic up only helps if the authority's picks say more is better in that context.
- **Why a GP at this scale:** 60–100 training picks/week (authority only), ~1,500–2,500 in the first 6
  months, 18 dims: a GP is data-efficient, gives calibrated uncertainty for pair selection, and reverts to
  its prior outside the data. A deep reward model would overfit at this size. A linear Bradley-Terry model
  is trained alongside as a sanity baseline; whichever has better held-out log-likelihood on the last 2
  weeks drives selection (two-way door).
- **Cold start (weeks 1–3, mine):** GP prior mean = mild "moderate is better" bands on each z (centred on
  the medium strength of spike 1's variant maker), weight shrinking as picks arrive. Spike 1's 60 authority
  picks are the first training data.

### 5.5 Pair selection (architect)
Active-learning pairs = same clip, two candidate takes from the night's shortlist, chosen to maximise
expected information (BALD) under the GP, subject to: both pass the defect gate, difference above the
authority's measured JND (from spike 1 strata and "can't tell" rates), no clip twice in a session, at most
1 in 4 pairs near the JND. Pure uncertainty sampling would serve only coin-flip pairs: noisy and tiring.

### 5.6 Blind A/B validity (orchestrator objection 2; architect)
Perfect blindness is impossible: after weeks of reviews the leads will know the pass's look. Make it as
blind as practical, and measure what can't be hidden:
- **Same pipeline both sides:** raw Kimodo is put through the **same retarget, the same Control Rig bake
  (an identity pass: theta = "do nothing"), the same body, same grey material, same camera, same render**.
  No difference except the motion.
- **Controls mixed in daily, unannounced:** 15% of each session (table 5.3). They also feed the rolling
  success estimate at zero extra lead time.
- **Decoys:** some active-learning pairs include **near-Kimodo takes** (very low settings), so "looks like
  mocap" is not a reliable tell for "is the control".
- **Left/right randomised; no labels, ids or file names in the UI.**
- **The second success criterion is the independent check:** "animators would start a shot from it" is
  judged by 3 animators in one ~30-minute session, not by the leads (lead ruling 2026-12-11, ruling 7).
- The **v1 acceptance test** is a dedicated run of fresh clips never used in training or search: 100 pass
  vs raw Kimodo pairs in one week, replacing active-learning picks. Whose picks count (authority only, or
  50 per lead as originally planned) is conflict j. At 70% the 95% interval is 60%–78%. Pass = point
  estimate ≥ 70% (lead, brief 141) **and** lower bound > 50% (mine).

---

## 6. Reward and search (ADR 145, ADR 146)

### 6.1 Score of a candidate take (architect)
`score = -inf if defect gate fails; else  T(z, context, style) - lambda_K * K`
- T = the taste model's utility for the authority (posterior mean for the take kept as the night's best;
  mean minus one standard deviation for anything shown as "current pass", so the shipped choice is
  cautious; pairs come from 5.5).
- K = Kimodo-constraint term, **time-warp invariant**: the generator knows its own time warp tau(t), so
  Kimodo's contact intervals, root path and events are mapped through tau before comparing:
  - contacts: foot position drift during mapped contact intervals (reuses Kimodo's `FootSkateFromContacts`
    idea on world joints);
  - balance: centre of mass (segment-mass approximation) projected inside the support polygon at mapped
    contact keys;
  - root path: distance between the two root paths as *curves* (discrete Fréchet), not per frame;
  - intent: the same ordered list of events (contact changes, speed peaks), none dropped.
  Timing and amplitude are never penalised (lead, brief 141 decision 3).
- lambda_K: set so that K dominates any taste gain once foot drift exceeds 1 cm (mine; tuned in slice 10).
- Defect gate (dev team, brief 141): pops, interpenetration, foot slide, broken arcs — fixed thresholds.
  In the fallback branch, a joint-limits violation is also a defect.

### 6.2 Search size, and what "fast enough" means for UE (lead ruling 2026-12-11: "measure UE first")
- **Search:** CMA-ES per clip over the 28 dims, ~3,000 evaluations per clip (population ~14 x ~200
  generations; mine). Night set: up to ~50 clips (new clips + re-runs after the daily retrain) ->
  **~150,000 evaluations/night** (mine).
- **One evaluation** = one candidate take of a 5 s clip (120 frames at 24 fps): generator -> Control Rig
  evaluation of 120 frames -> bound-skeleton world joints -> critics + K + taste score.
- **Time available:** an 8 h night, of which 2 h are reserved for the shortlist's bakes, review renders and
  the taste retrain (mine) -> 6 h = 21,600 s for search -> 150,000 / 21,600 ≈ **6.9 evaluations/s** needed.
- **"Fast enough" = ≥ 10 full evaluations/s sustained on the overnight machine, i.e. ≥ 36,000 takes/hour
  of a 5 s clip** (mine: the 6.9/s need with ~1.5x headroom for restarts and retries). This is my number,
  derived from my own evaluation-count estimate above; the lead has not set it.
- **Below 10/s = too slow -> fallback** (lead ruling 2026-12-11 for the fallback itself; the threshold is
  mine): the search runs in joint space in plain Python (skeleton FK, no rig), with the joint-limits
  table; the Control Rig bakes only the shortlist (conflict e on how). One alternative the lead may prefer
  when the number is in, not a decision: between ~5 and 10/s the night set could be halved to ~25 clips
  and the search kept in UE (mine).
- **What slice 3 can and can't measure:** only the Control Rig part plus the handoff of joints to Python
  (the generator and critics don't exist yet). Their cost is estimated at 10–20 ms per evaluation
  [unverified, mine] and re-measured in slice 15. Slice 3 reports Control Rig cost and Python handoff
  cost separately (conflict d). The verdict is provisional on the stand-in rig and confirmed in slice 6 on
  the rebuilt rig.

### 6.3 Where it runs
- **UE branch:** the overnight job runs UE headless; the generator, critics and taste scoring run in UE's
  Python (numpy is bundled with the plugin's site-packages per CLAUDE.md; CMA-ES needs one small package
  added there [unverified which]). Every candidate is evaluated by the real Control Rig, so what is
  searched is what is baked.
- **Fallback branch:** search in plain Python on the overnight machine; UE headless bakes and renders the
  shortlist.
- Either way **the product's overnight job runs UE headless** (bake + renders). Agents never build or run
  the editor in development; this is the shipped product running on a studio machine. Whether that machine
  exists is Q7 (DEFERRED).

---

## 7. Shot context: staging critic (orchestrator objection 8)

- **Read path:** through theatre_py handlers called as Python functions (inside UE's Python in the UE
  branch; in a plain Python with pxr in the fallback; no `/exec` either way). Values cross the handler
  boundary in **UE conventions** per CLAUDE.md's agent-surface contract; the POA core converts once into
  its own frame.
- **Needed reads:** per-frame shot camera world transform + focal length + filmback for the shot's active
  camera take; per-frame root position + coarse bounds (or skel-aware joint positions) of the other cast
  members. Existing pieces: `querylib.get_scene_snapshot` (static snapshot incl. camera intrinsics), scene
  data (active camera per shot), skel-aware bounds queries (memory note). A new **read-scope** handler
  pair is likely needed, e.g. `querylib.get_shot_camera_track(stage_path, shot, frames)` and
  `querylib.get_shot_cast_tracks(stage_path, shot, frames)` [names mine; exact existing coverage
  unverified]. Declared `THEATRE_MUTATION_SCOPE = "read"`.
- **Staging critic:** silhouette clarity from the shot camera (projected-capsule silhouette area of the
  limbs not overlapping the torso, per sampled frame), screen-space readability of key poses, and
  occlusion by other cast proxies.
- **No shot camera:** the staging critic is switched off (feature = missing, `has_camera = 0` in the taste
  model context), staging settings are pinned at 0. Review renders use a default 3/4 front camera, which is
  for viewing only, never scored.
- **Staleness:** the take record stores the camera-take hash and cast-take hashes it was scored against;
  a re-cut shot marks staging scores stale.

---

## 8. Data store and review app (orchestrator objection 9; ADR 144)

- **Store (smallest thing for 2 users):** one SQLite database + a content-addressed blob folder (USD
  deliverables, renders) on the overnight machine; nightly backup copy. Schema in ADR 144. Postgres / cloud
  only if hosting moves (Q8, DEFERRED).
- **Review app:** one small web app (server + a single mobile-first page) on the same machine. Session =
  20 pairs; tap left / right / **can't tell** (lead ruling 2026-12-11), optional single tag (timing / pose /
  overlap / too much); response time logged; no free text (lead, brief 141). Progress chart page with
  intervals; each lead sees their own "can't tell" rate.
- **Security — unreleased show footage on phones:**
  - Design lever (architect): review renders are **grey mannequins** on the studio body, no environment,
    no character designs, other cast as grey proxies. That is far less sensitive than show footage. The
    style label lives in the store, not in the frames.
  - Still: LAN/VPN only, per-user login (2 accounts), streamed video with short-lived links, no download
    button, no third-party analytics. Screen recording can't be prevented. Whether studio-managed phones
    and home access are allowed is an IT/lead call (Q8, DEFERRED).
- **Hosting:** options are (a) a studio LAN machine (the overnight box), (b) the studio's AWS account
  (the user's notes say a warehouse runs on Fargate; I do not assume it hosts this). Q8, DEFERRED.

---

## 9. USD: the deliverable vs. Theatre's scene format (orchestrator objection 10; ADR 143, ADR 147)

Two separate things, not to be confused:
- **The deliverable is a standalone USD (UsdSkel) file per take** (lead ruling 2026-12-11; ADR 143),
  opened by animators in Maya / Blender with the stock USD importers. It is not part of any Theatre stage
  and authors nothing into a Theatre sequence; it is not covered by the scene-format rule.
- **v1 authors no USD into Theatre stages** (ADR 147, PROPOSED). An optional later slice (17) can show a
  pass take inside Theatre by writing the **existing DCC joint-take shape** (the B4 previz shape:
  `takes/<slot>/anim/vNNN/..._anim_vNNN.usdc`, payloaded via `animlib.load_skel_anim_to_layer`). Reused in
  shape -> nothing new authored -> no scene-format bump. If the deliverable file carries POA metadata keys
  (ADR 143), a copy placed into a Theatre sequence must drop them, or that is a change to what Theatre
  authors: version bump + upgrade step + old-format fixture test in the same change (CLAUDE.md, doc 105).
  Provenance (settings, style, model version) stays in the POA store keyed by the file's hash.

---

## 10. Phase 2 (stated now, not designed)
A neural joint generator trained on the tuned pass's baked, taste-selected output (lead, brief 141
decision 5). **Its quality is capped by the pass it learns from**; it can only be faster, smoother across
contexts, or cheaper — not better-tasting than its teacher, except by interpolating taste between
contexts. The store keeps every baked take (as its USD deliverable; scales at half precision, which is
immaterial for training) with its settings, style, model version and verdicts, so the phase-2 dataset is a
query, not a project.

---

## 11. Slices (ordered)

Legend: **[LEAD]** = the lead builds/runs something; he receives full pasteable command blocks at build
time (not written now). AC = acceptance criterion from brief 141: AC1 kill test (now: authority
self-consistency gate, lead ruling 2026-12-11), AC2 scale round trip, AC3 procedural generator
playable/useful alone, AC4 progress chart rises, AC5 v1 success (70% + animators), AC6 lead time ≤ ~1
h/week (review time — conflict k).

| # | Name | What it is / done means | Owner | Depends on | AC |
|---|---|---|---|---|---|
| 1 | **Authority consistency test** | Variant maker + Blender playblasts on the SOMA mesh + a minimal pick page with "can't tell" + SQLite; done = both leads judged the week-1 set; report: the authority's self-consistency vs the pre-registered gate, two-lead agreement (warning band, interval), per-stratum figures, "can't tell" rates. | python + frontend + data | Kimodo clips; authority named; conflicts a, b, c, i answered (pre-registration) | AC1, AC6 |
| 2 | **Scale round-trip test** [LEAD: UE, Maya, Blender] | Cases 1, 1b (mid-chain spine squash), 2–5 baked in UE, through USD (stock export and pxr writer) and FBX into Maya (SSC on/off) and Blender, plus the per-host dump scripts and the compare script (test tooling, not importers); done = per-path error table, a precision verdict (are half scales visible) and a scale-rule verdict. | unreal + python + Maya-Blender scripts | studio standard skeleton + mesh in UE | AC2 |
| 3 | **UE Control Rig throughput measurement** [LEAD] | Headless harness evaluating control curves over 120 frames on the stand-in `CR_Mannequin_Body` and handing bound joints to Python; done = takes/hour per process, scaling with process count, rig cost vs Python handoff cost, and a provisional verdict against the ≥ 10 evaluations/s bar (section 6.2). | unreal + python | none (stand-in rig) | AC3 |
| 4 | **Blocking package contract** | Pin U1–U8 with whoever builds the Kimodo integration; write the package format (studio-skeleton joints, contacts, root path, events, seams, fps); done = a reader + contact/event extractor (reusing Kimodo's heuristics where contacts are missing) passing on 3 real handovers. | python | Kimodo integration existing | AC3 |
| 5 | **Studio rig spec** [LEAD for the Maya export] | One description of the family-S rig: bound skeleton, controls, IK, stretch/squash, bend/twist drivers, limits, + a pose set (control values -> joints) exported from Maya as the rebuild's acceptance test, + the joint-limits table (used only in the fallback; coupled drivers per conflict e); done = spec and pose set reviewed. | unreal + Maya | slice 2 findings, standard mesh | AC3 |
| 6 | **Control Rig rebuild + re-measure** [LEAD] | UE Control Rig built from the rig spec (with a backwards-solve if the fallback is taken, conflict e); done = it bakes the bound skeleton, passes the pose set, and slice 3's harness re-run on it gives the final verdict: UE branch or fallback. | unreal | 3, 5 | AC3 |
| 7 | **Kimodo retarget in UE** [LEAD] | SOMA -> family S IK Rig/Retargeter + twist step, 30 -> 24 fps; done = retargeted blocking packages on the studio skeleton for the spike-1 clips, foot drift ≤ 1 cm in contacts. | unreal | 4, 6 | AC3 |
| 8 | **Procedural generator v0** | The POA operators with the 28 settings and the searchable key-pose selector, on control curves (UE branch) or joint curves + limits table (fallback); done = playable takes from 10 blocking packages at hand-set defaults, baked through the Control Rig. | python | 6 (verdict), 7 | AC3 |
| 9 | **UE bake + USD deliverable** [LEAD] | Generator output -> Control Rig -> bound skeleton -> USD file per ADR 143 (writer chosen by slice 2; FBX only for a DCC where USD failed); done = the 10 takes baked, scored from UE joints, and opened by the lead in Maya and Blender. | unreal + python | 2, 6, 8 | AC3, AC5 |
| 10 | **Critics, defect gate, Kimodo term** | z measures, gate, time-warp-invariant K on world joint arrays; done = unit-tested on synthetic arrays and spike-1 SOMA data (can start after slice 1) + scores on the 10 baked takes match expectations. | python | 8, 9 | AC4 |
| 11 | **Shot context reader + staging critic** | Read-scope theatre_py handlers for camera and cast tracks (UE coords) + staging critic; done = scores on 3 real shots, no-camera fallback tested. | python | 10 | AC4 |
| 12 | **Review renders in UE** [LEAD] | Headless grey-mannequin playblasts of baked takes through the shot or default camera; done = identical-recipe renders for both sides of a pair. | unreal | 9 | AC4, AC5 |
| 13 | **Store + review app v1** | ADR 144 schema, session builder with the 5.3 mix, phone page with "can't tell", progress chart; done = a full week of sessions run end to end on dummy data. | data + frontend | 1 (grows from it), ADR 144 ratified | AC4, AC6 |
| 14 | **Taste model + pair selector** | GP preference model on the authority's picks (+ second lead per conflict c) + BT baseline + BALD selection; done = trained on spike-1 picks, held-out log-lik reported, a session proposed. | python/ML | 10, 13 | AC4 |
| 15 | **Overnight search job** [LEAD for first runs] | CMA-ES per clip in UE (UE branch) or in Python with UE baking the shortlist (fallback); full evaluation cost re-measured; daily retrain; done = 3 unattended nights, sessions served each morning. | python + unreal | 9, 12, 14; Q7 machine | AC4, AC6 |
| 16 | **v1 acceptance** | 100-pair blind test on fresh clips (whose picks: conflict j) + the ~30-min session with 3 animators; done = the two verdicts recorded. | data + leads + 3 animators | 15 running ≥ 6 weeks | AC5 |
| 17 | *(optional)* **Pass take in Theatre** | Write pass output as an existing-shape DCC joint take (ADR 147); done = it plays in a shot with no scene-format change. | python | 9 | — |

Slices 1, 2 and 3 run first, in parallel (conflict k on the lead's load). Nothing in ADR 143's scale rule
is frozen before 2 reports; the generator's working space (slice 8) is not chosen before 3 (provisional)
and 6 (final) report; nothing in the learned half (10–16) is built beyond scaffolding if 1 FAILS.

AC mapping: AC1 <- 1; AC2 <- 2; AC3 <- 3–9; AC4 <- 10–15; AC5 <- 9, 12, 16; AC6 <- 1, 13, 15.

---

## 12. Open questions for the lead

Status after 2026-12-11. Closed items keep their number so older references still resolve.

- **Q1. "Can't tell" button?** **RULED 2026-12-11: yes.** How it counts on repeats: conflict b.
- **Q2. If the agreement test fails, what then?** **SUPERSEDED 2026-12-11** by ruling 4 (one authority;
  agreement is a warning). Remaining question — what happens if the *authority* fails — is in conflict c.
- **Q3. The 70% agreement bar.** **SUPERSEDED 2026-12-11**: 35/50 kept as the warning band (ruling 4); the
  gate is the authority's ≥ 8/10 (strength of that gate: conflict a).
- **Q4. Animator time for "animators would start a shot from it".** **RULED 2026-12-11:** one ~30-minute
  session with 3 animators at v1 acceptance is approved; no animator time to produce samples; quick reviews
  are fine.
- **Q5. Where does the search run?** **RULED 2026-12-11:** no Python rig copy; measure UE first; UE if fast
  enough, joint-space fallback otherwise (ADR 146; "fast enough" in section 6.2; conflicts d, e).
- **Q6. File format to animators.** **RULED 2026-12-11:** USD default, FBX backup; no custom format or
  importers (ADR 143; conflicts f, h, l).
- **Q7. The product's overnight job runs UE headless on a dedicated studio machine.** **OPEN — DEFERRED
  until slices 1–2 report** (lead ruling 2026-12-11). Recommendation unchanged: a dedicated machine (UE +
  GPU for renders, 16+ cores), unattended, outside working hours. Note: ruling 1 makes this more central —
  in the UE branch the whole search runs there.
- **Q8. Hosting and phone security.** **OPEN — DEFERRED until slices 1–2 report.** Recommendation
  unchanged: a studio LAN machine reachable only on studio Wi-Fi / VPN, two logins, grey-mannequin renders
  only; cloud only if home review without VPN is required; IT says whether personal phones are allowed.
- **Q9. Who runs Maya and Blender for the tests?** **RULED 2026-12-11: the lead, personally.**
- **Q10. Body joints only in v1?** **OPEN — DEFERRED until slices 1–2 report.** Recommendation unchanged:
  yes — the 95 body joints (incl. bend and twist) animated; face and cloth joints written at rest.
- **Q11. Frame rate of the deliverable.** **OPEN — DEFERRED until slices 1–2 report.** Recommendation
  unchanged: the shot's rate (Theatre default 24 fps), every frame keyed; Kimodo's 30 Hz resampled once at
  ingest.
- **Q12. Kimodo model licence.** **RULED 2026-12-11: with legal, not a blocker.** Slice 1 renders on the
  Kimodo mesh; see section 3.5 for what a pass then proves.
- **Q13. Ground-level root joint; negative-scale mirroring.** **OPEN — DEFERRED until slices 1–2 report.**
  Slice 2 case 4 inspects for negative scale. Recommendation unchanged: root motion goes where the studio
  rig keeps it.
- **Q14. Mixing styles in a pair.** **OPEN — DEFERRED until slices 1–2 report.** Recommendation
  unchanged: a pair always compares two takes of the same clip in the same style; style is a model input,
  never a pair contrast.

New questions from the rulings are in section C (a–l).

---

## 13. Where I think the brief (and the rulings) are wrong or risky

1. **Animator criterion — corrected 2026-12-11.** The earlier text said the criterion needs animator time
   the brief says doesn't exist. The lead's correction: there is no animator time to *produce* samples, but
   quick reviews are fine, and the ~30-minute, 3-animator acceptance session is approved (ruling 7). The
   criterion can be met. Remaining risk: 3 animators x 5 shots is a small sample — it detects "clearly not
   usable", not fine differences.
2. **"Blind" pass-vs-Kimodo is not truly blind** after weeks of reviews; recognition favours whatever the
   authority has been shaping. The controls measure preference, not blind preference. The animator check is
   the only judge not shaped by the loop.
3. **The authority may prefer "any stylisation" over mocap (novelty).** 70% over raw Kimodo may be reached
   by a pass that isn't yet usable. The progress chart (pass vs previous pass) and the animator check guard
   this; the 70% alone does not. With one authority this risk is no longer diluted by a second judge.
4. **The Control Rig risk is reachability, not look.** If the pass writes bend/twist joints to values the
   real rig cannot produce, animators can't pose the rig to match. In the UE branch the generator moves
   controls and the rig solves, so this is handled; in the joint-space fallback it comes back, and a
   joint-limits table only partly covers it (conflict e).
5. **Spike 1 tests a proxy** (Kimodo's SOMA mesh, throwaway variants). Passing proves the authority's
   consistency, not that stylisation reads on studio characters (ruling 6); consistency must be tracked
   weekly.
6. **Uncertainty-only pair picking** (brief decision 6) serves the hardest pairs; mixed with progress,
   controls and a JND floor here.
7. **Kimodo's 10 s per prompt** means most shots are stitched; seams are mocap transitions the pass must
   not mistake for key poses (U7).
8. **Kimodo checkpoint licence** is with legal and not a blocker (ruling 6). Residual risk, stated once: if
   legal later says derived commercial use or phase-2 training is not covered, picks and takes built on
   Kimodo output may be unusable for phase 2; the store keeps provenance so the affected rows are a query.
9. **Searching in UE costs development speed** (ruling 1). Agents never run the editor, so every
   end-to-end search change needs a lead-run UE session. Mitigation: generator and critics stay pure Python
   on recorded joint arrays, unit-testable without UE; only rig evaluation needs UE.
10. **One authority is a key-person risk by construction** (ruling 4). If the authority leaves or changes
    taste, the model's picks are one person's history. The warning measure and, under conflict c (ii) or
    (iii), the ongoing shared pairs are the only early signal.
11. **The ≥ 8/10 gate's error rates** (conflict a) are high enough that the kill test can pass an
    unreliable judge; the weekly retest repeats are the backstop only if someone reads them.
