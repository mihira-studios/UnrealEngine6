# 84 - Montage beats in Route bakes, and face-a-target turns

Status: **RESEARCH + DESIGN ONLY** (unreal-engineer, opus, 2026-10-13). No code written, nothing built, no Unreal run, no git.
Inputs read: CHECKPOINT-2026-10-12-route-bakes, CHECKPOINT-2026-10-12-route-editor-timing, CHECKPOINT-2026-10-09-montage-spikes-vault,
docs 81, 82 (in full), 66 sections 7-8, 67, 69 (beat rows), 75 (E rows), 77 section 0, 79 section 3, RUN-STATE-directed-blocking
(SP-R, SP1, SP1b, S1-V, SP2 auto-blend-out entries), and the source cited below.

Line numbers are as read on 2026-10-13. **`TheatreGenAnimBaker.cpp` is being edited by another agent right now**, so its line numbers
drift; every baker cite also names the function or log text. UNVERIFIED = read from source or assets, never observed running.
Web research was not used (house rule); every engine claim below is from this repo's source or spike logs.

---

## Summary for the lead (plain words)

**What this covers.** Teaching the Route bake to play the beats it refuses today (look around, sit, stand up, look at, and
moments), choosing which animation clip a beat plays, the "places" a sit needs, and turning a character to face another prim or
character.

**Build order (each step is one agent run; the lead builds and tests between them):**
1. *(Already waiting on you)* Your rulings on the stop-mark creep and on what "arrived" means. Every montage beat starts "when the
   character has arrived", so it inherits whichever rule you pick. Building montages first would bake the 2 s creep into them.
2. A short read-only research pass: what the look-around candidate clips contain (root motion, length, blend-out), whether the
   seated idle clip loops, and which spike functions are lifted.
3. One shared "clip facts" function (length, blend times, when the next clip may start, how far the clip moves the root),
   used by both the preview and the bake, so their timings agree.
4. Clip lists: the look-around clips (your content call) and the bench clip set, in the existing kinds registry.
5. **Look around**, end to end. It is the cheapest montage beat: the character stands still on its mark (the driver holds it, as it
   already does for an idle) and the clip plays on top. No root-motion machinery.
6. **Face a target** turns (a prim, a place, or another character's baked motion), timed in the preview and resolved in the bake.
   Its Python half can run in parallel with steps 2-5.
7. Seat height probe shared by the preview, the timeline and the bake (without it a sitting take can never read FRESH, so it
   can never bake), plus the "seated" rules in the take validator.
8. **Sit down at the last mark and stay seated to the end** - the real montage mode (driver frozen, the clip moves the root,
   warped onto the seat). This is doc 75's E gate shape (look around, then sit, seated to end).
9. **Stand up and walk on** - the hardest part: after standing the character is not on its mark, so the rest of the route is
   re-issued from where the clip left it, and the preview must predict that point.
10. **Look at** - after your upper-body spike (SP4, doc 79). Reuses step 6's target tracking.
11. **Moments** - not montage work at heart: they need the multi-character island simulation first. Shove / tackle / takedown also
    need your MMI spike (SP3). The two ragdoll TODOs land there.

**Decisions that need you (one-way doors only; my recommendation first):**
1. **Where a sitting character stands before it sits.** Recommend: the approach mark is *derived* from the seat and the chosen
   entry clip (the clip only works from one distance and direction), never typed by hand. The alternative (hand-placed approach
   mark, refused when too far off) is simpler data but produced "walking in place" in spike S1 run 1.
2. **Clip choice is decided at bake time and written into the bake record** (with the beat's existing optional `variant` as a
   manual override), rather than stored in the take when the beat is authored.
3. **Add "seated" rules to the take validator now** (stand up only when seated, no turn / look-around / leaving while seated,
   no sitting twice). It will reject any existing take that breaks them; very few exist today, so now is the cheap moment.

**Things you should know (already ruled, no decision asked):**
- "Disable montage auto blend-out" was logged for *ragdoll-tagged* montages (the shove victim), not for every montage. Look-around
  and stand-up need the normal blend-out to hand back to walking. I scope the TODO accordingly (section 12).
- Two characters turning to face each other is a dependency loop and is refused by the ratified island rules; the supported way
  is a "face each other" moment, which needs the island simulation.
- A character whose motion comes from a GenAnim take (not a Route take) is invisible to the dependency tracking, so a turn aimed
  at it would never go stale. Refused with a reason in v1.

---

## 0. What exists today

| Piece | State | Evidence |
|---|---|---|
| Bake refusal of montage beats | `BuildPlaySteps` refuses lookAround / sitOn / standUp BEFORE timing ("the character simulation has no montage playback yet") | `TheatreRouteTiming.cpp:60-63` (`IsAnimationDriven`), `:474-477` |
| lookAt refusal | Disabled in the registry; the bake refuses every `disabled_beats` entry by name | `Content/Direction/direction_kinds.json:11`; baker StartRouteBake, loop over `disabled_beats` |
| moment refusal | NotTimed in the plan; the bake refuses any island with > 1 member / moments / groups | `TheatreRouteTiming.cpp:231-235`; baker StartRouteBake "is not on its own: its island has ..." |
| Leg events (vault / hurdle / mantle) | Refused ("montage playback is not built yet") | baker StartRouteBake, mark loop, "leg event %s (%s)" |
| Place-ref marks | Refused ("places are not resolved for bakes yet") - the mark view's `location` is null | baker StartRouteBake "mark %s has no location"; `_route_take.py:797-798`; preview refuses too, `querylib/_route_solve_preview.py:48-51` |
| Target turns | Plan: UnknownUntilBaked ("only a world knows"); bake refuses via BuildPlaySteps | `TheatreRouteTiming.cpp:159-164`, `:486-489`; doc 82 section 1.3 |
| Hook for a resolved target | `FBeatInput::FaceYawDeg` already accepts "a target a caller with a world resolved" | `TheatreRouteTiming.h:84` |
| Preview clip length | `ResolveClipFromVariant`: only a `variant` that is an object path; play length / rate scale | `TheatreRouteSolvePreview.cpp:105-130` |
| Bake clip length | Not wired ("No ResolveAnimDuration ... a clip's length is moot") | baker StartRouteBake, comment above `BaseSolverMarks` |
| Beat queue (doc 82) | Per-mark queue of Hold / Turn steps; GenAnim = one "solver action" entry | baker header "BEAT PLAYBACK"; `TheatreRouteTiming.h:228-256` |
| Providers registry | Every beat's `providers` is `[]`; Python carries them unenforced ("informational in v1") | `direction_kinds.json:5-11`; `_direction_kinds.py:7-8`; RULED 65-R5 (doc 66 section 8) |
| Beat schema | sitOn: `place_ref` + `place_slot` (the seat slot); standUp, lookAround: duration / elastic / untilShotEnd / provider / variant; lookAt + turn: `target` = prim path or `place:<id>` | `_route_take.py:171-179`, `:516-517`, `:586-589`; ADR 69 rows (doc 69:90-94): "The mark's own `placeRef` is the approach point" |
| Posture rules | **None.** The validator accepts standUp without a sitOn, a turn after a sitOn, leaving a mark seated | grep of `_route_take.py` / `_route_beats.py`: no seated / posture logic |
| Places | Built in Python (ADR 67, slice A4): create / move / set slots / delete, anchor frame, `place_view` with world slot location + facing | `_direction_places.py:1-29`, `:300-324`; atoms in `stagelib/` |
| Seat height probe (R67-1) | **Not built.** The hash requires a probed seat height per used sit slot; missing = take reads UNVERIFIED, never FRESH | `_route_shot.py:20-26`, `:295-302`; projection passes no probes, `TheatreRouteTake.cpp:368-369` |
| Bake states accepted | NEVER_BAKED, MISSING_ARTIFACT, STALE, FRESH - so an UNVERIFIED (sitting) take is refused today | baker StartRouteBake `Bakeable[]`; snapshot kwargs carry no `probed` |
| Place validator / `sit.json` | Not built (E2); `sit.json` is M1's output (lead-owned) and `Content/Direction/` holds only the registry | doc 75 E2 / G-M rows; `ls Content/Direction` |
| Surface pick | Built (`PickSurface`, launcher) | `ITheatreViewportService.h:434`; RUN-STATE "PickSurface DONE" |
| Montage player | **Spike only** (`TheatreMontageSpike.cpp`, "Throwaway", 6316 lines). Production has the proxy pieces only: pawn seam (P1), dual mesh (P2), visible-mesh capture (P3), ragdoll + get-up API | `TheatreMontageSpike.cpp:198`; `TheatreCharacterProxy.h:61-80`, `:347-380`, `:437-453` |
| Get-up consumer | Spike only (`TheatreRagdollSpike.cpp`); the proxy says "the caller consumes the montage's root motion" | `TheatreCharacterProxy.h:437-441`; grep: `ExitRagdollToGetUp` called only from the two spikes |
| Island rule | A turn / look-at target never joins an island; it creates a dependency edge to the target's island; same-island targets are co-simulated | `_route_islands.py:6-17` |
| Dependency drivers | Route takes only (`model.takes`); a GenAnim-driven prim is not a driver | `_route_shot.py:315-320`, `:330-348` |
| Baked trajectory readers | `querylib.get_route_trajectory` (Route artifact root joint, in UE cm, any take state) and `querylib.get_gen_anim_root_trajectory` | `querylib/get_route_trajectory.py:7-33` |

Content (asset-file listing + name-table grep, UNVERIFIED beyond that):
- Bench set: `M_interaction_bench_into_{F,BL,BR,L_090,R_090}_{L,R}foot_Montage` (10), `..._idle_loop_Montage`, `..._out_to_stand_Montage`
  under `TheatreLocomotion/Content/Characters/UEFN_Mannequin/Animations/Interactions/Bench/`.
- No asset is named "look around". The nearest candidates are the idle-break **sequences** `M_{Neutral,Relaxed}_Stand_Idle_Break_v0N`
  (`.../Animations/Idle/`). They are referenced only by the experimental state-machine choosers
  (`CHT_CMCCharacterAnimations`, `CHT_MoverCharacterAnimations_PoseMatch`), not by the motion-matching databases. Whether they carry
  root motion, and whether any of them reads as "looking around", is unknown.

## 1. What the montage spikes proved, and what they did not

| Proven (spike logs) | Number | Source |
|---|---|---|
| Root-motion hand-off in the fixed-step editor-world bake, live and kinematic consumers | P2 0.0000 cm live / 0.0011 kinematic; P6 determinism 0.000000 | RUN-STATE "SP1 BUILT + RUN 1" |
| Warp onto the seat (PrecomputedWarp) | 0.11 cm / 0.06 deg | RUN-STATE "SP1b RUN" |
| Bench sit, approach entry (hand-off while walking at 395.65 cm, walk-in 165 cm/s), crossfaded chain into -> idle_loop -> out_to_stand, no blink | G-S1 PASSED, lead visual "looked fine, no more blinks" | RUN-STATE "SP1b RUN" |
| Bench sit, standing entry (start into at its turn, pos ~2.1 s) | numbers only: 0.79 cm / 0.94 deg at 2.125; 0.62 deg at 2.0972 after the engine rounding fix | RUN-STATE "S1-V RUN 1"; checkpoint 10-09 LATEST (P0) |
| Read-back of a montage bake through the cache writer | P7 PASS, 0.058 cm (paler_1) | RUN-STATE "SP1b RUN" |
| Crossfade chaining = start the next montage before the current ends, with the incoming asset's blend settings | mechanism cited to engine source | `TheatreMontageSpike.cpp:158-166` |
| The ABP must see "Traversing" while a montage owns the root | P1 seam, ABP read-back 0 mismatches | checkpoint 10-09 LATEST; `TheatreCharacterProxy.h:61-80` |
| Visible-mesh capture, dual rig, determinism incl. visible pelvis / hands | identical | checkpoint 10-09 "Vault" item 2 |

| NOT proven | Why it matters here |
|---|---|
| Any montage played **inside the session / baker** (the spike runs its own clock and actors) | Steps 5, 8, 9 are the first time; the B-gate md5 must be re-checked after each |
| A montage at an **interior** mark followed by more route (the spike's RECLAIM issues its own new walk) | Step 9 breaks the baker's "one polyline, one move request" rule (baker header "DRIVING") |
| Standing entry under the lead's eye | Only the approach entry had a lead visual |
| idle_loop looping for long holds | The spike holds 2 s; it warns "not looping?" if the montage stops early (`TheatreMontageSpike.cpp:4527`) |
| Any look-around clip | No spike ever played one |
| Determinism of a dynamic montage made from a sequence (`PlaySlotAnimationAsDynamicMontage`) | Look-around candidates are sequences, not montages |

The vault / climb proofs (P4 descent, the `SetNativeFunc` wrapper on GASP's blend-out notify) are leg-event work, not beat work. The
wrapper is a spike mechanism (`TheatreMontageSpike.cpp:100-119`) and must not be ported for beats: bench and look-around clips keep
the root on the ground (UNVERIFIED for every bench entry direction; the production montage mode keeps the P4 hand-back height check
as a **refusal guard** instead of the wrapper).

## 2. Pushback on the brief

1. **Montages before the creep fix is backwards.** A beat starts at "arrival". Today a STOP stalls ~5 cm short and creeps ~2 s to
   rest, and the record disagrees with itself about when arrival is (checkpoint 10-12 night, findings 2-3). A sit at a creeping
   stop starts ~2 s late in the bake and on time in the preview. Rule on those first (already queued as NEXT item 2).
2. **"Disable montage auto blend-out" is mis-scoped as written.** The ledger entry (RUN-STATE 2026-10-12, SP2 fix, "Production must
   do the same when it plays a ragdoll-tagged montage") and doc 79:426 both say *ragdoll-tagged victim montages*. Applied to every
   montage it would leave a look-around clip at full weight forever and remove out_to_stand's hand-back. Scoped in section 12.
3. **Moments are mostly island work, not montage work.** talk / faceEachOther are timing-only (`direction_kinds.json:19-20`) and need
   two proxies in one session with synced arrivals (F1). shove / takedown / tackle need SP3 (MMI, lead-owned, not started) and F2b.
   The montage mode built here is reused by them; it does not unblock them.
4. **"A moving target character in a multi-character island" has two different meanings in Theatre's model.** Facing another
   character does NOT put the two in one island (`_route_islands.py:6-10`); it makes the turner *depend on* the target's bake. Only a
   moment or a group joins an island. So: target in another island = read its baked motion (buildable now); target in the same
   island = live co-simulation (needs F1). Section 9 builds the first and leaves a slot for the second.
5. **The preview's clip length is wrong for chained montages.** `ResolveClipFromVariant` returns play length / rate. A crossfaded
   chain hands over before the end (into: settle at 9.7253 s of a 10.58 s clip, standing entry starting at ~2.1 s). The bake will
   not play "play length". One shared clip-facts function must replace it (step 3).
6. **A sitting take cannot bake today even with a montage player**: no seat probe -> state UNVERIFIED -> refused (section 0). And the
   timeline's activation gate is FRESH-only, so the probe must be identical in the projection, the preview and the bake, or a fresh
   bake reads UNVERIFIED the moment the timeline refreshes and activation fails.

## 3. The montage mode: two kinds, built in two steps

| | In-place overlay (look around) | Root-owning (sit, stand up; later vault / moments) |
|---|---|---|
| Who moves the root | The nav driver, in a standing **Hold** (zero velocity) | The clip's root motion, consumed at the world post-tick |
| Driver | Unchanged: a normal standing action, PathFollowing paused and block detection suppressed exactly as for an idle (doc 82 R5-R6) | Tick disabled for the montage (the spike's `StartInto`, `TheatreMontageSpike.cpp:3691`; re-enabled at RECLAIM, `:3846-3862`) |
| Pawn seam | Not set (the character is on the ground; foot placement should stay on) | Traversing while the montage owns the root (`SetAnimStateOverride`, `TheatreCharacterProxy.h:373-380`) |
| Root motion in the clip | Discarded (consume-and-discard, the spike's control-mode technique, `TheatreMontageSpike.cpp:121-136` (MODES block)), with a refusal if the clip's root track moves more than a tolerance | Live consumer (CMC-equivalent) + warp adapter push (`TheatreMontageSpike.cpp:138-157`, consumption order) |
| Ends | Hold budget runs out = clip end; the montage's own auto blend-out returns the pose to locomotion | Crossfade to the next clip, or RECLAIM (driver back on) |
| New code in the baker | One play-step kind (`MontageOverlay`) in the beat queue | MONTAGE phase in the per-step body, consumer, RECLAIM, re-issue of the route (step 9) |

Starting with the overlay is the point of the order: it ships a montage beat without the root-motion consumer, and it proves
"montage inside the baker" (start on a fixed step, determinism, read-back, md5 unchanged) on the smallest surface.

Live vs kinematic consumer for root-owning clips: both passed S1. Recommend **live** (the CMC-equivalent; the vault / climb gates
ran through the same consumer). Two-way.

## 4. Look around

- **Plays:** a full-body clip in DefaultSlot (the ABP's only slot, RUN-STATE SP-R) over a standing Hold.
- **Duration rule (two-way default):** beat time = max(authored duration, clip time), like a turn; the clip plays first, the slack
  is stood *after* it (a turn stands its slack *before*, D16(5) - that rule exists for parity with GenAnim turns, which a
  look-around has no reason to copy).
- **Preview:** the clip-facts function gives clip time (play length / rate for an un-chained clip); `ResolveAnimDuration` is wired in
  both the preview and the bake to the same resolver, so a look-around becomes `modeled`.
- **Bake measures:** begin = the step the montage starts (the queue entry's begin), end = the Hold's last step. Both are steps the
  queue controls, so preview and bake agree to the step (after the creep fix).
- **Refusals:** a clip whose root track moves > 2 cm, a sequence that will not build a dynamic montage, no clip resolvable.

## 5. Clip choice

- **Today:** only a `variant` that is an asset path identifies a clip; providers are empty by ruling (65-R5: "providers are empty
  until the content stages define them").
- **Smallest step:** fill `providers` for `lookAround` with clip paths (strings - the registry's current schema accepts a list of
  strings, `_direction_kinds.py:102-105`, so no schema version bump). The bench set goes in `Content/Direction/profiles/sit.json`,
  where doc 66 section 8.1 already puts sit data.
- **Selection (two-way):** lookAround - the first provider (deterministic) unless the beat's `variant` names one; sit - by approach
  direction relative to the seat facing (F / BL / BR / L_090 / R_090), **lead foot fixed per direction**. Choosing the foot from the
  gait phase at hand-off would be correct visually but the preview cannot predict a foot phase, so preview and bake would pick
  different clips with different lengths.
- **Persistence (lead decision 2):** the chosen clip is a bake output, written per beat into the bake record (additive attribute),
  shown on the card; the registry's sha256 and the chosen paths go into the Route fingerprint (a soft drift badge). The kinds
  registry is not hashed into any islandHash today (`_route_shot.py`, `_route_hash.py`: no reference), so without the fingerprint
  entry a registry edit would change a re-bake with nothing reading stale.
- **Gap stated:** re-cutting a clip asset in place changes nothing anyone hashes (same class as re-measuring the gait profile).

## 6. Places, sit down, stand up

**What a sit needs, in order:**
1. **The seat**: the beat's `place_ref` / `place_slot` -> `place_view` world slot location + facing (`_direction_places.py:300-324`),
   with the seat height re-found by the R67-1 probe (vertical trace against the anchor prim only).
2. **The approach point** (lead decision 1): derived = seat pose composed with the inverse of the chosen entry clip's root displacement
   from its start position (standing entry: the turn, ~2.1 s) to its warp-window end. One C++ function (step 3's clip facts) feeds the
   preview and the bake. The Python mark view keeps `location: null` for a place-ref mark; the C++ side fills it.
3. **Posture rules** (lead decision 3): standing -> sitOn -> seated; idle while seated = seated idle loop; standUp -> standing;
   anything else while seated refused; a seated character may not leave its mark. Python validator, so every writer obeys it.
4. **Anchor must not move** (ADR 67 / 73-A6 allows a Route-driven anchor that is stationary until seated). v1: refuse a sit whose
   anchor has any driving take; moving anchors later.

**Entry (two-way default): standing entry** (stop on the derived approach mark, then into from its turn). It keeps the mark / beat
model as is: the mark is a STOP, the beat starts at arrival. The approach entry (hand off while walking at the clip's 165 cm/s,
395.65 cm out) is prettier and is the one you saw, but it replaces the end of the leg with the clip, i.e. leg-event machinery
(H1). Later.

**Step 8 - sit at the GOAL, seated to the end** (no stand-up, no route after it):
- Queue: into (from turn pos, warped to the seat) -> crossfade at into's settle point -> idle_loop for the rest of the sim range.
- **Settle rule (two-way):** today the range ends at max(last + 5 s, settle) and settle needs "no montage active" (73-A1). A seated
  idle loop never stops, so every seated take would run to the hard cap (last + 15 s) with a warning. Treat "seated idle loop until
  shot end" as at rest, the way a walk-on is excluded from the settle test (Q11, `TheatreShotSimCommon.h:171-182`).
- Preview: into time = settle pos - start pos from clip facts; the GOAL departure is open-ended (untilShotEnd) as now.
- Bake measures: into begin step, crossfade step, seated root vs probed seat height (doc 66 section 7.5: within 1 cm).

**Step 9 - stand up and walk on:**
- out_to_stand ends with the root wherever the clip puts it (seat pose x out clip displacement), not on the approach mark. The bake
  re-issues the remaining route as a new move from that point at RECLAIM (what the spike does). The solver must time the next leg
  from the predicted reclaim point, so the preview needs the same prediction (clip facts again).
- This changes the baker's "one polyline, one move request at t = 0" invariant for Route takes only; GenAnim never reaches it.

## 7. Look at (ruled: after the montage work)

Blocked on SP4 (doc 79 section 3; lead-owned, not started; `direction_kinds.json:11` stays disabled until it passes). If SP4 passes:
an upper-body layer in the ABP driven per step from the target. If it fails on root / feet invariance: an offline aim solve in the
cache writer (doc 71 S4 fallback). Either way the target position over the beat window comes from section 9's resolver, which is
why the resolver returns a track (position at any time), not one value.

## 8. Moments

Order once the island simulation (F1) exists: timing-only moments (talk, faceEachOther: hold in slot for the authored duration, synced
arrivals) -> MMI moments (F2b, after SP3 / G-S3). The ragdoll TODOs (section 12) belong to the MMI step. Nothing in steps 2-9 blocks
them; the montage mode and the clip-facts function are reused.

## 9. Face-a-target turns: the resolver

**Target kinds and what each resolves to (position at time t, UE cm):**

| Target | Resolution | Buildable now? |
|---|---|---|
| `place:<id>`, world or static anchor | The place's world location (`place_view`), constant | Yes |
| Prim not driven by any take | Composed world position (static over the shot) | Yes |
| Prim driven by a Route take in **another island** | That take's **active** bake, root track sampled at t (character: root joint, the same read as `get_route_trajectory`; prop: composed xform while its artifact is active). The dependency edge already puts that bake's identity in the turner's inputHash (`_route_shot.py:330-348`), so re-baking the target stales the turner | Yes |
| Prim co-simulated in the **same island** (via a moment / group) | The other proxy's live position at the beat's begin step; preview: the other member's own predicted track | No - needs F1 |
| Prim driven by a GenAnim take | Refused: GenAnim takes are not dependency drivers (`_route_shot.py:315-320`), so the turn would never go stale | Refused (lift when GenAnim merges into Route, 64-R7) |
| Target with no active bake / not FRESH | Refused, naming the take to bake first | - |
| Self, a sub-prim under a driven character, < 1 cm away horizontally | Refused (v1 aims at the character's slot prim) | - |

**When the angle is taken (the brief: at the time the beat begins):**
- **Preview:** predicted begin = predicted mark arrival + the beat's offset. Resolution runs in mark order then beat order, because a
  begin time depends only on earlier legs and earlier beats. After pass 1, later arrivals shift by the sum of earlier hold changes
  (doc 82 R11: the path does not depend on hold sizes; additivity of times is UNVERIFIED and is asserted by the final solve, which
  must reproduce the shifted times within 1e-6 s or the preview reports it). Solve count stays at two.
- **Bake (two-way default): at the measured begin step**, from a target track sampled once at StartRouteBake (no TOCTOU), linearly
  interpolated between stored frames. The character turns to where the target really is when the turn starts. Preview and bake can
  then differ in angle (by however much the arrival differs) - recorded per beat (resolved yaw, additive record attribute) so the card
  shows it. The alternative (bake uses the predicted time) keeps them identical but aims at where the target was supposed to be.
- During the turn the target keeps moving; v1 does not track it (the brief's rule). Tracking is a later option.

**Consequence you should know:** A faces B while B faces A is a dependency cycle and is refused at plan time (`_route_islands.py:12-20`).
The supported version is the faceEachOther moment (island, F1).

## 10. Timing: predicted (preview) vs measured (bake)

| Beat | Preview predicts (TheatreRouteTiming + clip facts) | Bake measures |
|---|---|---|
| lookAround | max(authored, clip time) | montage start step, Hold end step |
| sitOn (standing entry) | into settle pos - into start pos | into start step, crossfade step; seated root height |
| idle while seated | authored duration (or open-ended to the shot end) | crossfade / next montage step |
| standUp | out_to_stand start -> its hand-back (auto blend-out start) | out start step, RECLAIM step; reclaim point vs predicted |
| leg after standUp | from the predicted reclaim point | arrival as today |
| turn to target | |angle at predicted begin| / turn rate, max with duration | resolved angle at measured begin; turn end as today |
| lookAt | after SP4 | after SP4 |

All bake rows inherit the arrival rule (section 2 item 1).

## 11. Determinism risks

1. A montage must start on a fixed step at a position the clip-facts function computed with the same step rounding in both modes;
   the rounding rule lives in one place.
2. Dynamic montages from sequences (look-around) are new: UNVERIFIED determinism; step 5's acceptance includes the 0.001 cm root gate
   and the pose floor (0.047 deg, pre-existing non-bit-stable pose up to 0.063 deg, checkpoint 10-09 LATEST).
3. The warp depends on the THEATRE EDIT in `RootMotionModifier_PrecomputedWarp.cpp:192` (doc 77 P0). It is not in any fingerprint; an
   engine without it changes sit poses silently. Recommend printing the engine edit's marker into the Route fingerprint.
4. GASP notifies on bench / out clips that read pawn state (doc 66 E2): log every notify begin / end in step 8's first run, as S1 did.
5. Foot choice by gait phase would be unpredictable -> fixed per direction (section 5).
6. Target tracks are sampled once from the snapshot; interpolation is deterministic; the determinism re-run reads the same samples.

## 12. Production TODOs (from the checkpoints), placed

| TODO | Scope as logged | Where it lands |
|---|---|---|
| Disable montage auto blend-out | **Ragdoll-tagged** montages (the shove victim blends out at 1.0833 s, before its 1.1026 s notify; RUN-STATE SP2 fix; doc 79:426). Per instance (`FAnimMontageInstance::bEnableAutoBlendOut`), asset untouched | The montage mode exposes a per-play flag (step 8). It is set only by the MMI-moment work. Look-around and out_to_stand keep auto blend-out |
| Previous-pose capture | The proxy self-captures the previous pose while a ragdoll trigger is pending (momentum hand-off; RUN-STATE SP2 status line) | Ragdoll falls inside MMI moments, with the auto blend-out flag. Not needed by any beat |

## 13. GenAnim gate impact

None by construction, under these conditions (each slice's acceptance re-runs the gate block, md5 5ec6733d under LegacyRange 1):
- Every new branch is keyed on the take kind (Route); GenAnim queues hold only the solver-action entry (doc 82 section 3).
- No new `Theatre.GenAnim.*` / `Theatre.Nav.*` CVar (the GenAnim fingerprint enumerates them); new constants go into the Route
  fingerprint token only (`ComputeRouteFingerprint`, baker).
- `BeginMarkAction`, the solver defaults and the proxy are not touched by steps 5-6. Step 8 uses the existing driver tick switch and
  pawn seam.
- Separate from this doc: fixing the stop creep changes the gate md5 by design (your call, already pending).

## 14. Slices (one agent each)

| # | What | Who / model | Depends | Acceptance (the lead runs) |
|---|---|---|---|---|
| MB0 | Lead rulings: stop creep, arrival rule | lead | - | - |
| MB1 | Research, read-only: look-around candidates (root track, length, blend-out, dynamic-montage path), idle_loop looping section, GASP notifies on bench clips, the spike functions to lift (`ComputeRootNumbers`, `LoadMontage`, `PlayMontage`, `Reclaim`, consumer) | unreal-engineer, sonnet | - | findings with file:line, plus one short console probe for the lead |
| MB2 | Clip facts: new pure-ish `TheatreMontageClip.{h,cpp}` (length, rate, blend in / out, auto blend-out start, settle / turn / warp-window-end positions, root displacement), lifted from the spike | unreal-engineer, sonnet | MB1 | automation on the bench set reproduces the spike's CLIP NUMBERS (395.65 cm, 165.00 cm/s, 2.0972, 9.7253, 0.7361) |
| MB3 | Clip lists: lookAround providers (paths from the lead) + `profiles/sit.json` bench set; Python carry-through; C++ resolver (variant pin, else selector) | python-engineer + unreal-engineer, sonnet | MB1, lead content answer | pytest; resolver automation |
| MB4 | Look around end to end: `MontageOverlay` play step, resolver wired into preview and bake, refusal lifted for lookAround only, per-beat clip in the record | unreal-engineer, **opus** | MB0, MB2, MB3 | Route bake with [lookAround] at a STOP: beat lines within 1 frame of preview, READBACK PASS, determinism 0.0000, md5 5ec6733d |
| MB5a | `querylib` track reader for a target prim (active Route or static; GenAnim refused) | python-engineer, sonnet | - (parallel) | pytest |
| MB5b | Target resolver + sequential preview resolution + measured-time bake resolution + refusals + resolved yaw in the record | unreal-engineer, **opus** | MB0, MB4 (baker file), MB5a | preview and bake on a take facing a static prim, a place, and another island's baked character; cycle refused; md5 |
| MB6 | Seat probe shared by projection / preview / baker, passed as `probed`; Python posture rules | unreal-engineer + python-engineer, sonnet | lead decision 3 | a sit take reads FRESH in the timeline and in the snapshot; posture violations refused with the beat named |
| MB7 | Root-owning montage mode + sit at the GOAL, seated to end (approach point derivation, settle rule, auto-blend-out flag plumbed but unused) | unreal-engineer, **opus** | MB2, MB3, MB6, lead decision 1 | doc 75 E gate subset: seated root within 1 cm of the probed seat, no pop, determinism 0.0000, READBACK PASS, md5 |
| MB8 | Stand up + route re-issued from the reclaim point; preview predicts it | unreal-engineer, **opus** | MB7 | reclaim point within 2 cm of prediction; next arrival within 1 frame; md5 |
| MB9 | lookAt | per SP4 outcome | SP4 (lead), MB5b | per doc 71 S4 |
| MB10 | Moments | per F1 / F2b | F1, SP3 | doc 75 F gate |

## 15. Lead decisions (one-way doors)

| # | Decision | Why one-way | Recommendation |
|---|---|---|---|
| L1 | Approach mark for a sit: derived from seat + clip, or hand-authored | Defines what a place-ref mark's position means in every stored take, what the hash must cover, and what agents author | **Derived.** Hand-placed approach points far from the clip's distance made the legs walk in place (S1 run 1: 393 cm squashed into 40) |
| L2 | Clip choice: bake output in the record (variant = manual override), or authored into the take | Fixes the record format and the staleness meaning of a registry edit | **Bake output**, registry sha + chosen paths in the Route fingerprint |
| L3 | Posture rules in the validator | Tightening a validator later invalidates more stored takes and agent habits | **Add now** |

## 16. Two-way defaults taken here (reversible)

1. Look-around is an overlay on a standing Hold; slack after the clip.
2. Live root-motion consumer for root-owning clips.
3. Standing entry for sits in v1; approach entry later (H1-style).
4. Foot fixed per entry direction.
5. Seated idle loop until shot end counts as settled.
6. Target angle taken at the measured begin step in the bake; resolved yaw recorded.
7. Targets: slot prims only; GenAnim-driven targets and moving anchors refused in v1.
8. P4's descent wrapper not ported; a hand-back above the ground is a refusal for beats.
9. Seat probe window: a named constant until `sit.json` exists (it is not hashed; the probed height is).

## 17. Not verified

- Root motion, length and suitability of the idle-break clips as "look around".
- That idle_loop loops for arbitrary holds.
- Root height during every bench entry direction (only F_Rfoot was run).
- That solver arrival times shift additively with hold changes (asserted by the final solve).
- Dynamic-montage determinism in the fixed-step bake.
- Standing entry under the lead's eye.
