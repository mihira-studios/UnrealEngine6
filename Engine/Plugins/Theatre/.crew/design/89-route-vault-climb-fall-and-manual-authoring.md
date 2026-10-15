# 89 - Vault / climb / fall on Route takes, and authoring them by hand in the choreoGRAPH tray

Status: RESEARCH ONLY (unreal-engineer, 2026-10-13). Nothing built, run or edited; no git. F1 (island simulation) is PARKED by
the lead. Another agent is editing `theatre_py` `_route_posture.py` / propose_ops and `TheatreShotSimCommon.cpp` - read only here.
Line numbers read 2026-10-13. Nothing below is a lead ruling unless quoted with its file.

Lead ask (verbatim, relayed by the coordinator): "what about montages like vaulting climbing and falling (using shove, like our
test)? can we build them in and test them too? also, i would really like to test them out, by manually creating the marks and
moving around them."

---

## Summary for the lead (plain language)

- **What works today is the machinery, not the take.** Vault, the 1 m mantle, the 2.5 m climb and the shove fall + get-up all
  PASSED - but in two test harnesses (console spikes that spawn their own character and box), not in any take. **No GenAnim or
  Route take has ever played a vault, climb or fall.** The Route bake refuses a leg event outright
  (`TheatreGenAnimBaker.cpp:1970-1977`). The pieces that are already production code: the character's "traversing" and
  "ragdoll" states, the ragdoll start/stop/get-up calls, the physics stepping, the stage-collision pass. The pieces still living
  only in the spikes: the code that moves the character by the clip's own motion, the warp onto the box, and the landing.
- **Shove cannot be tested on Route takes without F1.** Shove is a moment between two characters; a moment makes an island; only
  solo takes bake; F1 is parked. The two-character interaction itself (SP3 / F2b) is not started either. **But the half you saw
  in the spike - one character playing the shove reaction, falling at the clip's ragdoll moment and getting up - is a
  single-character thing**, and it is the closest equivalent we can build now.
- **Nothing you can author says "fall".** Adding a "fall" beat is new route-file vocabulary (a decision for you, D2). A
  test-only console switch could exercise the same path with no file change, but it would not be something you can place by hand,
  which is what you asked for. Recommendation: add the beat, restricted to the last mark (your earlier default: a fallen character
  holds to the end).
- **Vault / mantle can already be authored in files** (`add_route_event`: vault | hurdle | mantle, on the leg into a mark,
  naming the obstacle), and the tray's edit path even accepts it - **but the tray has no button for it.** Climb (the 2.5 m one) is
  not an offered kind (ADR 69 kept it back "only if measured heights warrant").
- **The hard part nobody has designed:** the path planner walks AROUND obstacles (the box is part of the walkable-surface build),
  so a leg never crosses the box it is meant to vault. Every leg-event bake needs the leg to be planned *through* the obstacle.
  That is the first thing to research before any vault slice is coded.
- **By hand in the tray today** you can: add a Route take, add marks and drag them in the viewport, set gait / travel time, add
  idle / turn / lookAround / sitOn / standUp / lookAt beats, reorder, resize, delete, Ctrl+Z / Ctrl+Y. Missing: add a leg event
  (with an obstacle pick in the viewport), add a fall, show where the leg crosses the obstacle.

**Recommended order:** (1) tray: add-event UI + obstacle pick (useful at once, writes files that already validate);
(2) lift the montage player out of the spike into production code (no behaviour change for existing bakes);
(3) fall beat on the last mark, baked (ragdoll + get-up already proven); (4) leg crossing design, then vault/mantle bakes;
(5) climb kind if you want it.

---

## 1. What exists and passed (all in spike harnesses)

| Capability | Where it lives | Evidence it passed | Production status |
|---|---|---|---|
| Vault (walk vault over a 90 cm box) | `TheatreMontageSpike.cpp` (`Theatre.GenAnim.MontageSpike ... kind=vault`, `TheatreMontageSpike.cpp:33-49` (top comment)) | G-S1V P1-P5 incl. read-back 0.0073 cm (`RUN-STATE-directed-blocking.md:443-445`); landing fix P4: root 0.000 cm off the floor, determinism 0, read-back 0.0081 (`CHECKPOINT-2026-10-09-montage-spikes-vault.md` LATEST-2) | spike only |
| Hurdle | same spike, `montage=hurdle_walk` under kind=vault (`RUN-STATE:478`) | **no run found in the ledger - UNVERIFIED** | spike only |
| Mantle 1 m | spike `kind=climb` (Mantle_1_0 set, `TheatreMontageSpike.cpp:51-62` (top comment)) | S1C-P1..P3 PASS; climb-top early-stop fix 3a/3b/3c PASS (`RUN-STATE:1274-1275`); P4/P5 for the 1 m clip were "unrun (low risk)" before 10-12 | spike only |
| Climb 2.5 m (`high_walk`) | same | S1C-P1..P5 PASS, P4 0.000000, P5 0.0080 cm; "ends standing on the top" (`CHECKPOINT-2026-10-10...` Done) | spike only; NOT an authorable kind (`_route_take.py:192`, ADR 69 `69-ADR...:103`) |
| Ragdoll fall at the montage's notify | `TheatreRagdollSpike.cpp` (`trigger=notify montage=AM_M_relaxed_ragdoll_shove_stand_F_V`, notify 1.1026 s) | R1-REG PASS both launches: VISIBLE-FIT 0.0000 cm, determinism 0.0000 cm, rest step 79 = 79, restore 21/21 (`RUN-STATE:1276`) | proxy API is production (`TheatreCharacterProxy.h:453-511`: `StartRagdoll`, `CaptureRagdollPrevPose`, `StopRagdoll`, `ExitRagdollToGetUp`); trigger + driving loop are spike |
| Get-up (pose-search chooser) | same spike, `getup=1` | G1 PASS (getup_stand_B, exit step 114, seam OnGround 173/173); G1-L2 two launches 0.0000 cm / 0.0000 deg; G5 cancel PASS (`RUN-STATE:1277-1281`) | `ExitRagdollToGetUp` is production; the root-motion consumer of the get-up montage is the spike's |
| Stage collision for physics | `Physics/TheatreStageCollision.{h,cpp}` | 253 body setups switched, baseline unchanged (`CHECKPOINT-2026-10-12-ragdoll-spike-B2-S4.md`) | production, on load |
| Pawn seam (Traversing / Ragdoll / GetUp) | `TheatreCharacterProxy.h:58-81` + lead BP edits | ABP read-back 0 mismatches | production |

Not production yet (spike-only): the montage root-motion consumer (live / kinematic), `UTheatreMontageSpikeWarpAdapter`
(`TheatreMontageSpike.h:32`), the warp-target geometry (`ComputeVaultGeometry`), the P4 descent rule and its
`UFunction::SetNativeFunc` hook (spike header P4 block; the 10-10 checkpoint B.2 lists replacing that hook as a lead content
edit), the hand-off point search, RECLAIM. Open production TODOs carried in the checkpoints: montage auto blend-out must be off for
ragdoll-tagged clips; the proxy must capture its previous pose itself while a trigger is pending
(`CHECKPOINT-2026-10-12-ragdoll-spike-B2-S4.md` "What's left" A.2); get-up rest rule doc 71 vs GASP and the SNAPSHOT HOLD threshold
are open lead decisions (`CHECKPOINT-2026-10-12-route-editor-timing.md` backlog).

**GenAnim takes never had any of this.** The only mention in the baker is the Route refusal (`TheatreGenAnimBaker.cpp:1974`);
GenAnim marks carry no events (`FBakeMark`, `:248-257`).

---

## 2. Shove, and the closest single-character test

**Can shove be tested without F1? No.** Shove is a moment kind (`Content/Direction/direction_kinds.json`, `"shove" ... "timingOnly":
false`); `create_moment` creates "an interaction between two or more Route takes" (`create_moment.py:12`); moments join takes into
one island (`_route_islands.py:6-10`); the Route bake refuses any island with more than one member, any moment, any group
(`TheatreGenAnimBaker.cpp:1867-1883`), and `_route_bakeable.py` lists every moment kind as not bakeable. Even with F1, the
two-character interaction is F2b, which depends on G-S3 (SP3, MMI for two pawns) - "not started" (`75-build-plan...:30`, `:84`).

**What the spike actually tested is single-character.** It plays the VICTIM's reaction montage on one proxy and lets the
`BP_AnimNotify_TriggerRagdoll` notify start the ragdoll, then the get-up. Nobody shoves. That path - montage, notify, ragdoll,
rest, get-up - is exactly what a Route take would use for "the character falls here".

**Does any authored kind say "fall"? No.** Beats: idle / turn / lookAround / sitOn / standUp / moment / lookAt; events: vault /
hurdle / mantle; moments: talk / faceEachOther / shove / takedown / tackle / fight (`direction_kinds.json`). The ragdoll is listed
in the plan only as F3 "Theatre-triggered at the notify-track time" inside moments (`75:188`). Reusing `lookAround` with a shove
clip as its `variant` would be silently wrong and is refused anyway (a lookAround clip that moves the root more than 2 cm is refused,
`beat_clips.json` notes).

| Option | Change | Hand-authorable? | Door |
|---|---|---|---|
| A. New beat kind `fall` (registry line + route schema accepts it; `variant` = the reaction clip, default from `beat_clips.json`; allowed only as the LAST beat of the GOAL mark) | `direction_kinds.json`, `_route_take.py` kind table + one validation rule, `_route_bakeable.py`, `TheatreRouteTiming`, baker | yes, from the card's + Beat menu | **one-way**: route files will carry `fall`; later moment-driven falls must coexist with it |
| B. Test-only console switch `Theatre.Route.Bake <take> fallat=<mark>` | baker only | no | two-way |
| C. Wait for F1 + F2b and test fall only inside a shove | none now | n/a | n/a |

Recommendation (decision D2): **A**, restricted to the GOAL mark's last beat. That matches the lead's accepted default for doc 78 Q6
- a fallen victim "hold + loud card note" (`78-ragdoll-production.md:362`; "Doc 78 Q5-Q10: "go with your defaults"",
`CHECKPOINT-2026-10-12-ragdoll-spike-B2-S4.md` rulings) - so nothing after a fall has to be timed. A later moment-driven fall (F3)
plays the same bake code; only the trigger source differs.

---

## 3. Vault / hurdle / mantle (/ climb) on Route takes

### What exists on the authoring side
- Schema: `theatre:route:event:{kind, obstaclePath, provider, variant, pinned, crossPoint, crossDirection}` (`_route_take.py:86-162`);
  an unpinned event stores NO crossing - it is a plan output (R69-1, `_route_take.py:604-613`).
- Atomics `add/set/remove/reorder_route_event` exist and are on the manual-edit allow-list (`apply_manual_route_edit.py:14`).
- **No code anywhere derives the crossing** (grep: no crossing computation in `theatre_py` or C++). `INVALID when the leg no longer
  crosses` has no implementation.

### The blocking problem: the planner walks around the obstacle
Every leg is navmesh-routed (`TheatreGenAnimBaker.cpp:1965-1968` refuses `legPath direct`), and a prop is walkable/blocking
geometry in the build (`TheatreNavAreas.cpp:88-96`: Env/Prp walkable, everything else blocking). The gather has no per-prim
exclusion (`TheatreNavGeometry.h:80`, only `bIncludeCharacters`). So the solved leg goes around the box and never crosses it. The
spike never met this: its box is transient and "never affects the navmesh" (spike `TheatreMontageSpike.cpp:43-44` (top comment)) and its legs are straight lines.
The H gate itself is "vault over a ~0.9 m obstacle the navmesh routes around" (`75:210`).

Design needed (a research slice, before code): split an event leg into navmesh-to-near-side -> montage segment across the obstacle
-> navmesh-from-far-side. Near/far points from the obstacle's world bounds and the straight line between the leg's marks; the
crossing = where that line enters the obstacle; no crossing (marks moved so the line misses it) = event INVALID with the reason.
One C++ function, used by both the preview and the bake (the "one timing semantic" rule, `TheatreGenAnimBaker.cpp:2049-2050`).

### Smallest build order (after the leg-crossing design)
1. **Lift the montage player** out of `TheatreMontageSpike.cpp` into production (`Blocking/TheatreRouteMontage.{h,cpp}`): root-motion
   consumer (kinematic mode), warp adapter, warp targets from the obstacle box, hand-off distance, P4 descent, seam set/clear,
   RECLAIM. The spike then calls the production code (it is the regression harness). Gate: spike S1V / S1C runs give the same
   numbers; the GenAnim gate md5 a0384c7a and a solo Route bake are byte-identical (nothing calls the new code yet).
2. **Clip facts for events**: extend `TheatreBeatClips` (today lookAround only) with an event section in `beat_clips.json` (clip per
   kind and height band, mirroring GASP's chooser - Mantle 0-150 cm, Climb 150-275 cm, `CHECKPOINT-2026-10-10...` B.1); facts =
   clip length, root displacement to the warp-window end, entry speed. Chosen at bake and recorded, `variant` overrides - the rule
   the lead accepted for montage beats ("clip chosen at bake, recorded, `variant` overrides", `CHECKPOINT-2026-10-12-route-bakes.md`
   LEAD RULINGS 2026-10-13).
3. **Plan + preview**: `TheatreRouteTiming` / the solver treat the montage segment as a fixed-duration, fixed-displacement piece of
   the leg (entry speed in, clip time, reclaim). Preview shows the crossing and the event's time.
4. **Bake**: the baker's leg drive hands off to the montage player at the hand-off point and reclaims after; lift the
   `Events.Num() > 0` refusal (`:1970-1977`) for vault / mantle only (hurdle only after its own spike run).
5. **Record**: the bake record has timing rows for marks and beats only (`_route_bake_records.py:136`, `_TIMING_KEYS`). Events need
   rows (begin / end seconds, clip, the derived crossing point) - an additive record-format change (decision D3).
6. **Refusal tables**: `_route_bakeable.py` EVENTS rows flip to bakeable in the same change (its own docstring requires it,
   `:7-12`).

**Determinism.** The montage root comes from the clip's track on the game thread (the kinematic consumer reads it offline, spike
header "kinematic"), and the spike's determinism checks were identical; the pose is not bit-stable even without montages (<= 0.063 deg,
`RUN-STATE:446-449`) but the gate is root-only. Expected to hold; proven only by running.

**GenAnim gate (a0384c7a).** Untouched as long as every new path is entered only from a Route mark that carries an event; GenAnim
marks cannot carry one. The lift (step 1) must keep the spike's numbers and leave the baker byte-identical.

**H1 vs cheap now.** H1 as planned also needs `traversal.json` measurement data (G-M, "not started", `75:32`; file does not exist in
`Content/Direction/`) for "offers" (which events the leg could use). The cheap path skips offers: the director names the obstacle and
kind by hand. Offers stay H1.

**Climb (2.5 m).** Same machinery (the spike's kind=climb), but a registry addition (`direction_kinds.json` events) - ADR 69 kept it
out "only if measured heights warrant" (`69-ADR...:103`). Mantle and climb are one GASP traversal family chosen by height; offering
`climb` as its own kind or letting `mantle` choose by obstacle height is decision D4.

---

## 4. Ragdoll fall + get-up on Route takes

Build order (after the montage-player lift, which the get-up's root-motion consumer shares):
1. Registry + schema: `fall` beat, GOAL-last only (D2).
2. Timing: `TheatreRouteTiming` marks it "unknown until baked" (the status exists, `TheatreRouteTiming.h:181`); preview shows the clip
   up to its notify, then "falls; length decided by the simulation".
3. Bake: play the reaction clip with auto blend-out OFF (production TODO), proxy captures its previous pose while armed, start the
   ragdoll at the notify step, the proxy's physics stepper runs inside the bake's fixed step, rest detection, `ExitRagdollToGetUp`,
   consume the get-up's root motion, hold to the end of the sim range.
4. Record: the fall beat's begin / end, the clip, the get-up clip (the chooser's choice), rest step - fits the existing per-beat row
   plus `clip` (the get-up montage would need one more field: part of D3).
5. Determinism: the Route bake's root gate is 0.001 cm; the lead's ragdoll tolerance is "pelvis within 0.5 cm and 1 deg across two
   launches" (`CHECKPOINT-2026-10-12-ragdoll-spike-B2-S4.md`), and doc 66 says the determinism diagnostic excludes ragdoll windows
   (`66:250`). The bake must apply the ragdoll tolerance inside the fall window and 0.001 cm elsewhere (two-way default).
6. Read-back: the cache captures the visible mesh, which VISIBLE-FIT showed follows the bodies at 0.0000 cm - the existing read-back
   should pass unchanged (UNVERIFIED until run).
Open lead decisions that bite here (already listed in the checkpoints, not new): get-up rest rule doc 71 vs GASP; SNAPSHOT HOLD
threshold.

GenAnim gate: unaffected (GenAnim has no beats of this kind and never reaches the code).

---

## 5. Manual authoring in the choreoGRAPH tray

**Today** (`STheatreBlockingActorTab.cpp`): create take (`:909`), "+ Mark" after the last (`:779-780`, `:1591-1618`), drag mark
handles in the viewport (`TheatreRouteEdit.h` header: ghost handles; `CommitHandleDrag`), set mark gait / travel (`set_route_mark`,
`:1630-1673`), "+ Beat" menu with idle / turn / lookAround / sitOn / standUp / lookAt (`:979-999`), beat length / turn / target edits,
drag-reorder (`:1778`), delete. Every edit applies immediately with Ctrl+Z / Ctrl+Y (ruling quoted at `TheatreRouteEdit.h:8-9`:
"i do need a manual way of adding and tweaking these beats and stacks"; "yes, apply immediately",
`CHECKPOINT-2026-10-12-route-editor-timing.md`). The tray only COUNTS events (`TheatreRouteEdit.cpp:398`).

**Missing, in build order:**
1. **"+ Event" on a mark card's incoming leg**: kind (vault / hurdle / mantle) + **obstacle pick** - click a prim in the viewport
   (the shell's hit-proxy picking, doc 66 9A.6) or "use selected prim"; writes through the existing `apply_manual_route_edit`
   (`add_route_event` is already allowed), so undo comes free. Event pill on the card with delete / change kind.
2. **"fall" in the + Beat menu** once D2 is ruled (greyed with the reason on any mark but the GOAL).
3. **Viewport crossing display**: draw the derived crossing (from the planner function of section 3) on the leg; red with the reason
   when the leg no longer crosses. Needs the crossing function first.
4. Bake from the tray (today Route bakes are console-only - no editor caller of `StartRouteBake`; grep). Optional for testing: the
   console command works.

Undo: no new mechanism; every one of these is one `apply_manual_route_edit` call = one undo step.

---

## 6. Test plan on cor sc_02 sh002 (`.crew/scripts/test_target.py`)

**Obstacles.** The spike's transient boxes do not exist for a take. Use real stage prims: place the blockout kit `cube`
(`Content/BlockoutKit/props/cube`, a dprim prop) three times with `primlib.add_asset` and size them by transform - vault box
90 x 30 x 120 cm (the spike's default, `TheatreMontageSpike.cpp:40` (top comment)), mantle box 100 cm high x 200 deep (the climb default `boxd=200`), climb box
250 cm high x 200 deep. As stage prims they are stage ground automatically (`TheatreGround.h:20-27`: an actor under the stage actor;
the spike needed `AttachClimbBoxToStage` only because its box was not a prim) and get complex-as-simple collision from the stage pass.
The kit cube's authored extent is UNVERIFIED here - the setup script must read it and solve the scale (as `add_assembly_part` does).
They are props, so they are in the navmesh - which is the point of the section 3 crossing work.

| Check | What it verifies | Script (new) |
|---|---|---|
| T0 setup | three boxes placed and sized; a Route take for scaler_1 with START, a mark beyond each box | `vc_setup.py` |
| T1 tray authoring | lead adds a vault event to the leg over the vault box by hand, drags the far mark, Ctrl+Z / Ctrl+Y | manual + `vc_dump.py` (prints the route file's events) |
| T2 crossing | preview shows the crossing; drag the mark so the line misses the box -> INVALID with the reason | `vc_crossing_check.py` |
| T3 vault bake | `Theatre.Route.Bake <take> verify`: lands on the far side, root 0 cm off the floor after reclaim, determinism 0, read-back PASS, event row recorded with clip + crossing | `vc_bake_check.py` (log parser, `rb_lib` pattern) |
| T4 mantle / climb bake | ends standing on the box top; climb-top stop honoured | same script, other take |
| T5 fall bake | GOAL last beat `fall`: ragdoll at the notify step, rest, get-up, hold to end; pelvis within 0.5 cm / 1 deg on a second launch; read-back PASS | `fall_bake_check.py` |
| T6 gates | GenAnim gate md5 a0384c7a on sh001; a plain solo Route bake on sh002 byte-identical to a reference taken before the lift | `rb_csv_md5.py`, `ru_gate_diff.py` pattern |

---

## 7. Slices, parallelism, decisions

| # | Slice | Agent / model | Files owned | Parallel with | Acceptance |
|---|---|---|---|---|---|
| M1 | Tray "+ Event" with viewport obstacle pick, event pills | unreal-engineer, sonnet | `STheatreBlockingActorTab.*`, `TheatreRouteEdit.*` | M2, M3 | T1 |
| M2 | Lift the montage player + get-up consumer to production; spikes call it | unreal-engineer, **opus** | new `TheatreRouteMontage.*`, `TheatreMontageSpike.*`, `TheatreRagdollSpike.cpp` | M1, M3 | spike S1V / S1C / G1 numbers unchanged; T6 |
| M3 | Leg-crossing design (research): splitting an event leg around the navmesh, INVALID rule, timing model | ue5-rd / unreal-engineer, opus, doc only | none | M1, M2 | lead reads |
| M4 | `fall` beat: registry + schema + bakeable table (after D2) | python-engineer, sonnet | `direction_kinds.json`, `_route_take.py`, `_route_bakeable.py`, tests | after M2 starts | pytest |
| M5 | Fall bake (timing status, baker, record) + "+ Beat: fall" in the tray | unreal-engineer, opus | `TheatreGenAnimBaker.cpp`, `TheatreRouteTiming.*`, tray | after M2, M4 | T5, T6 |
| M6 | Crossing function + preview + INVALID + viewport display | unreal-engineer, opus | `TheatreRouteTiming.*`, solver/solve-world, `TheatreRouteSolvePreview.cpp`, `TheatreRouteEdit.cpp` | after M3 | T2 |
| M7 | Event clip facts + vault / mantle bake + event record rows + bakeable flip | unreal-engineer opus + python-engineer sonnet | baker, `TheatreBeatClips.*`, `beat_clips.json`; `_route_bake_records.py`, `record_route_bake.py` | after M2, M6, D3 | T3, T4, T6 |
| M8 | Climb kind or mantle-by-height (after D4); hurdle spike run | as M7 | registry | after M7 | T4 climb |

The baker file is the contention point: M5 and M7 both own `TheatreGenAnimBaker.cpp`; run them in sequence. Another agent is in
`TheatreShotSimCommon.cpp` now; M2/M5/M7 must not touch it until that lands.

### Decisions for the lead (one-way doors only)

- **D1 - Shove now?** It cannot be tested on Route takes until F1 (and the real two-character version until F2b / SP3). Recommend:
  test the single-character half (fall) now; shove waits for F1. (Not a door - stated so the expectation is set.)
- **D2 - How a fall is authored.** (a) a new `fall` beat, GOAL-last only, `variant` = the reaction clip; (b) a test-only console switch,
  no file change; (c) wait for moments. **Recommend (a)**: it is the only option you can author by hand, it matches your Q6 default
  (fallen = holds to the end), and later moment-driven falls reuse its bake code. One-way because route files will carry the word.
- **D3 - Bake record rows for events (and the get-up clip).** Additive fields under the existing bake namespace: event begin / end
  seconds, clip, derived crossing point; a `getUpClip` on a fall beat row. **Recommend yes, additive** - same pattern as the look-around
  `clip` you accepted; readers that do not know the fields ignore them.
- **D4 - Climb.** (a) `mantle` picks mantle or climb by obstacle height (GASP's own chooser split, 150 cm); (b) a separate `climb`
  kind. **Recommend (a)**: the director names "get up onto that", the height decides the clip, and no new vocabulary.

### Two-way defaults (taken unless you say otherwise)
Hand-picked obstacles, no offers (offers stay H1 with `traversal.json`); hurdle refused until a spike run exists; ragdoll tolerance
inside the fall window, 0.001 cm elsewhere; event clips listed in `beat_clips.json`; tray bake button not in scope (console bake).

## Lead rulings (2026-10-13)
- Shove: "cool with the shove; we'll run it in the unified sim" — shove waits for the multi-character simulation (F1).
- D2 ACCEPTED: a new `fall` beat, allowed only as the last beat of the last mark (fallen character holds to the end).
- D3 ACCEPTED: additive bake-record fields for events (times, clip, crossing point) and the get-up clip.
- D4 ACCEPTED: no `climb` kind; `mantle` chooses mantle vs climb from the obstacle height (GASP's 150 cm split).
- AUTHORING CHANGE (lead, 2026-10-13, "yes" to the proposal): traversals are authored with a MARK ON THE OBSTACLE, not an
  event on a leg. Vault/hurdle = a pass-through mark on the obstacle whose card says how it is passed ("Pass by: walk /
  vault / hurdle"); timing is controlled like any mark (travel time / gait into it). Mantle/climb = a mark ON TOP whose
  card says how it is reached ("Arrive by: walk / climb / mantle"); it can then carry ordinary beats. Never a standing
  "vault" beat. STORAGE = option 1: NO route-schema change — the mark is stored as today's leg event with its crossing
  pinned by hand at that mark (`cross_point` / `cross_direction`). A dedicated per-mark field stays a later decision.
- VALIDITY, NOT EDIT BLOCKS (lead, 2026-10-13, "yes, go with that"): ordering/posture rules never refuse an edit
  mid-layout. The edit goes through and the take reads INVALID with a plain reason until fixed; the bake refuses
  invalid takes. Applies to the seated rules (sit/stand pairs, starts-seated) and to the fall rule ("Fall must be the
  last beat: the character can't carry on after a fall yet"). Later, once the fall bake passes: loosen to fall ->
  get-up -> continue (times after the fall "unknown until baked"; determinism after a fall at the ragdoll tolerance).
- JUMPS (lead, 2026-10-13, "yes"): queued AFTER the vault bake (X5). GASP jumps are not montages: Jump/ holds start /
  fall-loop / land pieces picked by motion matching (PSD_Dense_Jumps, PSS_Jump) when the movement state is in-air; physics
  (launch velocity + gravity) moves the body. Plan: a SHORT spike first — one jump in the fixed-step sim (ballistic arc in
  the driver, in-air pawn state fed to the ABP): does the ABP pick start/loop/land, is the arc deterministic? Only then add
  a `jump` kind to the route vocabulary (one-way door, lead's call at that point). Fallback if the ABP won't select the
  pieces from our state: play them as a montage chain ourselves.
- DETECT AND SUGGEST (lead, 2026-10-13: "i prefer the detect and suggest method: keep the walk around as the default
  thing"). Supersedes the explicit-only authoring above as the PRIMARY flow:
  * Walking (around, via the navmesh) is the default. Nothing is stored for the default.
  * The system DETECTS traversal opportunities from geometry and SUGGESTS them on the card; the director accepts with one
    click. Only an accepted suggestion (or a manual choice) is stored — as today's leg event (pinned), i.e. an override.
  * Vault/hurdle: detected when the straight line between two marks is blocked by a vault-sized obstacle -> "vault
    available (<obstacle> in the way)"; the take keeps walking around until accepted.
  * Mantle/climb: detected when a mark is off the navmesh on a surface rising above the nearest navmesh point just beside
    it (rise ~45-150 cm mantle, 150-275 cm climb; >275 warning; <45 cm = a step, plain walking). There is no walk-around
    to a mark ON TOP, so until the climb is accepted (or the mark moved) the take reads INVALID "m00x is up on <obstacle>:
    accept the climb or move the mark" (coordinator's reading of the ruling — no silent automatic action).
  * Stability: the step-up (45 cm), the mantle/climb split and a small hysteresis band are FIXED numbers (stability, not
    look) — coordinator default; size bands stay guidelines (warnings).
- CLIMB IS AUTOMATIC (lead, 2026-10-13: "climb is automatic here. since this is actually intentional"): a mark placed ON
  TOP of an obstacle (off the navmesh, on a surface rising >=45 cm above the nearest navmesh point just beside it) gets
  mantle/climb AUTOMATICALLY — derived at preview AND bake time by the shared detector, NOTHING stored. The card shows
  "Arrive by: climb (auto, <rise> cm onto <obstacle>)". A stored event on that leg is an override (e.g. a variant, or a
  different obstacle). The bake record stores the decision made (kind, obstacle, clip, rise) so a flip reads out of date.
  Vault/hurdle stay detect-and-suggest (walk around by default). Replaces the "INVALID until accepted" reading above.
- LEAD RULINGS 2026-10-13 (late): stitch fix applied (Out.MarkWaypointIndex[0] = 0, compile review); HURDLE stays BAKEABLE
  (lead: "bakeable") although its clip has never run in a spike; misnamed take files: "rename properly"; JUMPS: jump-down is
  AUTOMATIC (like climb) — "yes"; the lead will make the Blueprint in-air edit (doc 90 §2, 77a style) — "yes"; do NOT hold off
  the word — add `jump` to the route vocabulary now (doc 90 option B: derived/automatic jump-down + jump-across where no
  walk-around, plus a stored `jump` leg event for an accepted gap jump over an available walk-around; never a standing beat).
