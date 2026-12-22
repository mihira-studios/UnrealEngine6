# 95 - Directed contact v1: two-character takedowns without a shared simulation (plan)

Status: PLAN, 2026-10-24. Research pass only; no source edited, nothing built or run. Author: unreal-engineer (main agent's brief).
Nothing below is a lead ruling unless it is quoted with its source. Every other call is MINE and says so.
Evidence labels: **VERIFIED** = read in source or in an asset's name table at the cited place. **INFERRED** = reasoned from names,
byte patterns or engine behaviour, not seen running.

---

## Lead answers 2026-10-24 (AskUserQuestion, options chosen as worded by the main agent)

- Q1: **"Build ragdoll (Recommended)"** - the option text named the risk: physics in the editor world is untried in Theatre, so the
  probe (C0) tests that ragdoll runs AND records in the editor world before anything is built on it.
- Q2: **"Slow down, then wait (Recommended)"** - contact only: slower first (never below a walk), the rest a visible wait at the
  contact spot, amber over 1 s. Side by side keeps "let them be amber".
- Q3: **"Standing takedowns, last beat (Recommended)"**.
- Timeline (lead, verbatim): *"you ensure we get the side by side plus group editing done today, and i'll get the fight catalogs to
  you first thing tomorrow. either way, we complete this by tomorrow"*.
- Victim anchor (main agent's call, put to the lead as "a takedown is anchored on the victim; the attacker is placed from the
  victim's position; a standing victim usually never leaves its start mark, which can't be synced or moved"): lead, verbatim,
  *"agree on all three, go"*. The catalogue needs no measured offsets (read from the PSIA).

---

## Open questions for the lead (short list, each with my recommendation)

**Q1. The victim's fall. Ragdoll in this beta, or a frozen pose?** Every takedown victim clip hands the victim to a ragdoll part-way
through (section 1.3). With no ragdoll, the victim takes the hit, then either blends back to a standing idle or freezes in whatever
pose the clip is in when the ragdoll should start.
- (a) Build the ragdoll: at the clip's ragdoll notify the victim goes limp and stays down to the end of the take. This reuses the
  code already lifted from the ragdoll spike. About +0.5 to 1 agent-day, and the riskiest slice in this plan.
- (b) Freeze: the victim holds the pose from the ragdoll notify to the end of the take. About an hour of work.
- **Recommendation: (a).** A victim frozen half-standing will read as a bug in a beta. If the day runs out, ship (b) with the card
  saying so: "falls: held pose (ragdoll not in this beta)". Slice C0 measures how high the pelvis is at the notify, so you can decide
  with numbers.

**Q2. An early attacker waits at the contact spot. Is that OK?** The two clips must start on the same step, so an attacker who gets
there early has to stand and wait. That is an automatic wait, and on 2026-10-24 you ruled that early side-by-side followers stay
amber rather than wait. **Recommendation: allow the wait for contact only.** Contact cannot happen without it. The card says it out
loud ("Hero waits 0.40 s behind Guard"), and turns amber over 1.0 s so you can slow a leg. Side by side does not change.

**Q3. v1 scope: standing takedowns only, as the last thing both characters do.** A beat on a mark makes it a stop, so the attacker
always arrives standing. Walk and run takedowns need the attacker moving into the clip, which is the traversal hand-off path and a
later slice. Nothing plays after the takedown yet: no walk-away, no get-up. **Recommendation: yes for the beta.**

---

## 0. Summary (plain words)

**Does the main agent's hypothesis hold?** Partly. I tried to break each piece:

| Piece of the hypothesis | Verdict |
|---|---|
| No shared simulation: each character stays a solo Route take | **HOLDS after scrutiny.** The clip pair is relative motion authored in advance. GASP itself only warps the two characters toward each other; it does not simulate them touching. If we place the second character exactly, solo takes are enough. The one physical loss: the victim's ragdoll cannot bump into the attacker, because they are in different worlds (risk R9). |
| "Arrive with" (the sync, offset 0) brings both to the contact point at the same moment | **BREAKS.** (1) A synced take cannot bake until doc 94 S6 lands: it reads `SYNC_NOT_BAKED_YET` (`_route_bakeable.py:89-95`). (2) "Met" means within ONE FRAME (`TheatreRouteSync.h:63-64`), which is 3 sim steps at 72 Hz (`TheatreShotSimCommon.h:31`). Hands closing at 300-500 cm/s move 12-20 cm in that time. (3) Nobody has measured the gap between when the solver says a character arrives and when the sim gets there (doc 94 section 5.4 defers it). (4) Arriving is not the same as the beat starting: a victim who idles 4 s first gets hit 4 s after arriving. |
| ...then a paired beat on both marks starts on the same frame | **Holds, if we change how the start is set.** The follower's clip start is **pinned to the leader's RECORDED clip-start step**. Both bakes of a shot use the same step grid, so the two starts line up exactly (section 3). "Arrive with" is not needed at all. |
| The victim's mark is placed and faced from the attacker's | **Reversed (MY call).** The VICTIM is the anchor and the leader; the ATTACKER's mark is derived. Reasons in section 2.1: a standing victim usually never leaves START, which cannot be synced or moved; F/B/L/R is measured from the victim's facing; and the leader must be solvable alone, while the victim's clip is chosen from intent stored with the victim. |
| Ragdoll is out of v1 | **BREAKS the look, not the design.** All 12 takedown victim clips contain a ragdoll trigger (doc 78:62; name tables, section 1.3). The victim clip is about 1.9 s long and the attacker clip about 4.4 s (stand_F). The fall to the ground is the ragdoll's job, not the clip's. That is Q1. |
| Done in about one day of agent work | **Not honestly.** Smallest honest version: about 2.5 agent-days without ragdoll. With 2 agents working in parallel (Python and C++), that is about 1.5 days of elapsed time, plus at least two of your build-and-run rounds. Ragdoll adds 0.5-1 day (section 8). |

**What is new code, and what is reused.** The paired beat is an animation that moves the character's root while it stands on a mark.
The Route bake cannot do that today; it is exactly why `sitOn` / `standUp` are refused (`_route_bakeable.py:25,50`). The traversal
bake already does it in the middle of a leg (`FRootMotionConsumer`, release the driver, hand it back:
`TheatreGenAnimBaker.cpp:383-386, 4631, 4774`), so that is the code to reuse. The pair geometry does NOT need hand-measured numbers:
the engine's own pose-search sampler gives each role's root from the interaction asset (section 1.2).

---

## 1. Findings

### 1.1 Where the content is (VERIFIED, on disk)

`C:\dev\UnrealEngine\Engine\Plugins\TheatreLocomotion\Content\Characters\UEFN_Mannequin\Animations\Interactions\`
(mount `/TheatreLocomotion/...`; the montage spike already loads clips from there, `TheatreMontageSpike.cpp:288-290`):

| Folder | Montages (`AM_*`) and sequences (`M_*`) | Pose Search |
|---|---|---|
| `Takedowns/` | `AM_M_relaxed_takedown_{stand,walk,run}_{F,B,L,R}_{A,V}`. Spelling is inconsistent: `AM_M_relaxed_takedown_Run_F_A` has a capital R, and the sequences end in `_A_` / `_V_` (doc 79:224). | `PSIA_M_relaxed_takedown_{stand,Walk,Run}_{F,B,L,R}` (12), `PSD_Interaction_takedown_{stand,Walk,Run}` |
| `Shoves/` | `AM_M_relaxed_ragdoll_shove_stand_{F,B,L,R}_{A,V}` | `PSIA_..._shove_stand_{F,B,L,R}`, `PSD_Interaction_Shove` |
| `Tackle/` | `AM_M_relaxed_ragdoll_tackle_run_{F,B,L,R}_{L,R}foot_{A,V}` | `PSIA_..._tackle_stand_*` (the asset names say "stand", the montages say "run": doc 79:182) |
| (root) | | `CHT_CharacterInteractionPSDs` (chooser: interaction type + speed -> database; roles Attacker / Victim, doc 79:342) |

Engine is UE 5.8 (`++UE5+Release-5.8` in every name table). The clips are on `SK_UEFN_Mannequin`, the simulation mesh, so the sim
needs no retargeting.

### 1.2 Can the relative offset and facing between A and V be read? Yes, from the engine, at run time.

- `PSIA_M_relaxed_takedown_stand_F` name table (VERIFIED): `PoseSearchInteractionAssetItem`, `Items`, `Animation`, `Role`,
  `Attacker`, `Victim`, `Origin` (`Transform`: `Translation`, `Rotation`, `Scale3D`), `WarpingWeightRotation/Translation`, and both
  montages `AM_..._stand_F_A` / `_V`. The struct is `PoseSearchInteractionAsset.h:13-39` (VERIFIED): `Animation`, `Role`, warping
  weights, and `FTransform Origin`.
- `Origin` is saved for both roles. The translation doubles I could read are all zero and the scale is (1,1,1) (INFERRED from a byte
  scan; I did not decode the rotation). So the two clips' relative placement most likely lives in the clips' own root tracks at
  frame 0, with each `Origin` an identity transform.
- The engine computes each role's root the same way whatever `Origin` holds:
  `FAnimationAssetSampler(Item.Animation, Item.Origin).ExtractRootTransform(Time)` (`PoseSearchInteractionAsset.cpp:356-358`,
  VERIFIED); `GetOrigin(Role)` is at `:273-283`. Theatre already links PoseSearch (`Theatre.Build.cs:78`). So:
  **victim-in-attacker = inverse(rootA(0)) * rootV(0)**, both from that sampler. That is exactly what GASP aligns to, read in C++,
  with no catalogue numbers.
- **Fallback (MY call):** an optional per-pair `offsetOverride {xCm, yCm, yawDeg}` in the catalogue, used only if slice C0's
  printout disagrees with what the lead sees in the asset editor. Doc 79:185 asked for the same cross-check (PSIA vs sequences,
  warn above 1 cm).

### 1.3 The clips depend on runtime systems we do not run (VERIFIED names; times INFERRED)

- **Ragdoll.** Takedown victim montages carry `BP_AnimNotify_TriggerRagdoll_C` (seen in `stand_F_V`, `run_B_V`; doc 78:62 lists all
  12). For reference, the shove victim clip is 1.333 s and ragdolls at 1.1026 s; the shove's 1.1026 s matches the ledger value
  (doc 79:186), which shows the byte read works. Takedown stand_F: victim clip 1.9 s, attacker clip 4.367 s. The ragdoll trigger
  is about 1.3-2.3 s by the same byte pattern (stand_B_V 2.184 s, walk_F_V 2.335 s; INFERRED). So **the victim's fall is the
  ragdoll's job**, while the attacker animates for about 2.5 s more.
- **Interaction warping.** Both A and V montages carry `BP_NotifyState_MMI_MotionWarping_C` + `RootMotionModifier_SkewWarp`, with
  socket pairs between the roles (`hand_l`, `hand_r`, `head`, `spine_02`, `FromSocketRole` / `ToSocketRole`). The notify Blueprint
  asks the pawn for a pose-search interaction result (`Get_MMIResult`, `CalculateFullAlignedTransform`,
  `AddOrUpdateWarpTargetFromLocationAndRotation`). A solo sim has no interaction search, so it should get no warp target. A warp
  modifier with no target turns itself off (`RootMotionModifier.cpp:400-408`, VERIFIED), so the clips should play unwarped. That
  is what we want, since we place the characters exactly. Whether the Blueprint fails quietly is INFERRED (risk R3).
- Root motion is on and the root is locked (`bEnableRootMotion`, `bForceRootLock` in the sequences), so the absolute root offset at
  frame 0 is dropped when the clip plays. That is why the actor itself must be placed at the pair offset.

### 1.4 How beats play clips today (VERIFIED)

- **Which clip.** `Content/Direction/beat_clips.json` lists clips per beat kind. It is read only by C++ (`TheatreBeatClips`). One
  resolver (`TheatreBeatClips.h:124`, `ResolveBeatClip`) serves both the preview and the bake, so they time the same clip. The rule:
  the beat's `variant` if set, else the first clip in the list. The bake writes the chosen clip into the record (`bake:clip`,
  `_route_bake_records.py:10-16`). A bake that played a clip also records an md5 of the clip list, so editing the list marks those
  takes out of date (CLAUDE.md).
- **lookAround** is an in-place overlay (`EPlayStep::Montage`, `TheatreRouteTiming.h:258+`). The driver holds the character on its
  mark while the clip plays, and any clip whose root moves more than 2 cm is refused. The baker starts it at
  `TheatreGenAnimBaker.cpp:3312-3332`; if the character is still gliding onto its mark, the start waits for the glide to end
  (`DeferredOverlay*`).
- **What the bake does not have:** an animation that moves the root at a mark (sitOn / standUp refused,
  `_route_bakeable.py:25,50`), the `fall` beat (refused, `:54`), and any ragdoll call (none in `TheatreGenAnimBaker.cpp`). The
  ragdoll helpers exist and were checked in the spike (`TheatreRouteMontage.h:27-29`; `StartRagdollAtTrigger`
  `TheatreRouteMontage.cpp:1363`; auto blend-out off per play `:1358`). They are just not wired into the bake.
- **An existing design that does not bake:** `direction_kinds.json` already has a `takedown` MOMENT (entries stand / walk / run).
  Moments join their takes into one island, and islands do not bake (`_route_islands.py:6-10`, `_route_bakeable.py` `_ISLAND`).
  The moment rule "store intent only; the bake chooses the asset" (`_direction_moments.py:6-11`) is right, and v1 keeps it (section
  2.2).

### 1.5 Timing in the bake (VERIFIED unless marked)

- The sim runs at 72 Hz (`GSubsteps = 3` at 24 fps, `TheatreShotSimCommon.h:31`; `R->Dt = 1/(Fps*GSubsteps)`,
  `TheatreGenAnimBaker.cpp:1792`). Record steps are sim steps; the cache samples every third step.
- **The arrival rule** (`FSimRun::MarkArriveStep`, `TheatreGenAnimBaker.cpp:335-343, 5860-5876`): a stop arrives on the step its beat
  queue takes effect, and the first beat begins on that same step. Each beat's begin step is kept (`BeatBeginStep`, `:331-332`) and
  recorded as `arriveSeconds` per beat (`_route_bake_records.py:10`).
- Both takes of a shot use the same range rule (`ResolveSteps`, `TheatreShotSimCommon.h:165`) and the same Dt. So record step k is
  the same shot time in both bakes (INFERRED from the code; slice C4 prints one line to prove it).

### 1.6 Space in the bake (VERIFIED)

- A stop comes to rest within 5 cm (`GMarkToleranceCm`, `TheatreShotSimCommon.h:35`). The settle glide puts the character onto the
  mark; the approach ramp has ended ON the mark since genanim-baker/2 (`:28`). So the real error is usually well under the 5 cm bound.
- Precedents for a small correction: the buried hand-back is eased up over 0.1 s (`GBuriedHandBackEaseSeconds`,
  `TheatreGenAnimBaker.cpp:4418, 4653`), and traversal clips are warped onto ledge targets (`BuildWarpTargets`,
  `TheatreRouteMontage.h`). **So a small correction at clip start is house practice. I accept it for contact, bounded (section 3.3).**

---

## 2. Data model (MY design)

### 2.1 Who leads: the victim anchors, the attacker follows

- The **victim's** take is the leader. Its paired beat sits on any of its marks, START included, and its timing is the victim's own:
  whatever beats come before it on that mark ("Guard idles 4 s, then is taken down"). Directed: the director sets when.
- The **attacker's** take is the follower. Its contact mark is placed and faced from the victim's pose at the moment the clip
  starts, and its clip start is pinned to the victim's.
- Why this direction: (1) a standing victim usually never leaves START, and START cannot be synced or derived (doc 94 `SYNC_ON_START`;
  START is the slot's placement); (2) the clip names' F/B/L/R are relative to the victim; (3) the leader must be solvable alone,
  and the victim's clip, and so its timing, comes from intent stored on the victim's beat; (4) bake order "leader first" then
  records the victim, and the attacker is placed against what was actually recorded.

### 2.2 Storage: the tie lives on the follower's BEAT (doc 94 put it on the mark; this follows the same idea)

Doc 94 put "arrive with" on the follower's mark because what it ties is an arrival. Here the tie is a beat start, and a mark can hold
several beats, so the tie goes one level down, on the follower's paired beat. It still has one owner (the follower), is still saved
with the take's input hash by the existing walk over the take's specs, and still goes through the manual-edit / undo / proposal path
unchanged.

New beat kind **`paired`** (one line in `direction_kinds.json` "beats"; enabled).

On the **victim's** paired beat (the intent; one owner):

| Attribute | Type | Meaning |
|---|---|---|
| `theatre:route:beat:kind` | `paired` | |
| `theatre:route:beat:pairKind` | token | `takedown` (v1). `shove` / `tackle` later |
| `theatre:route:beat:pairRole` | token | `victim` |
| `theatre:route:beat:pairDirection` | token | `front` / `back` / `left` / `right`: where the attacker comes from, relative to the victim's facing |
| `theatre:route:beat:pairEntry` | token | `stand` (v1 bakes stand only, Q3) |
| `theatre:route:beat:variant` | string | existing field: picks a specific catalogue entry; unset = the first entry for (kind, direction, entry) |

On the **attacker's** paired beat (the tie):

| Attribute | Type | Meaning |
|---|---|---|
| `theatre:route:beat:kind` | `paired` | |
| `theatre:route:beat:pairRole` | token | `attacker` |
| `theatre:route:pair:leaderTakeId` | string (GUID) | the victim take, same id style as `theatre:route:sync:leaderTakeId` (`_route_take.py:85`) |
| `theatre:route:pair:leaderMark` | token | the victim's mark spec name, e.g. `m002` |
| `theatre:route:pair:leaderBeat` | token | the victim's beat spec name, e.g. `b003` |

- The attacker's contact **mark location is stored like any mark's** and written by the "Place attacker" edit. It is checked, never
  silently re-derived: if it is more than 2 cm / 2° from where the victim's planned pose puts it, the take reads `PAIR_MARK_STALE`.
  The 2 cm / 2° is doc 79:187's tolerance (the doc 71 S3-P4 proposal). This is the `PIN_STALE` pattern from traversals. A leader-mark
  edit through the tray re-places the attacker's mark in the same undo step.
- **Dependency:** a new edge kind `pairBeat` in `_route_islands.py` (beside `syncMark`). It depends, it never joins an island (the
  73-round-6 rule `_route_islands.py:6-10` already states). Record order is leaders first. The cast-order code ("OrderCast") needs its
  "leaders of" map filled from these edges; the checkpoint notes it is passed empty today.
- **Additive, no schema version bump** (MY call; readers ignore unknown attributes).
- **Moments are untouched.** The `takedown` moment kind stays as it is, with a note in `_route_bakeable` ("does not bake; use a paired
  beat") so agents are pointed the right way.

### 2.3 Atomics (theatre_py)

- `animlib.set_route_beat_pair(stage_path, shot, take_path, mark_name, beat_name, leader_take_path | None, leader_mark | None,
  leader_beat | None, save=True)`, scope `write-stage`; `None` clears the tie. Plus `propose_set_route_beat_pair` (`make_mirror`,
  scope `proposal`), added to `_MANUAL_CMDS`. The intent fields go through the existing `set_route_beat` (new keys in `BEAT_FIELDS` /
  the `paired` kind's allowed-field set, `_route_take.py:189-226`).
- `animlib.place_route_pair_attacker(...)`, scope `write-stage`: in ONE undo step, adds or moves the attacker's contact mark to the
  derived pose, writes the paired beat and the tie, and makes it the last beat of the last mark. The tray's "Place attacker" button and
  the agent both use it. Its proposal mirror is scope `proposal`.
- Read side: `get_route_take` gives each paired beat `pair: {role, kind, direction, entry, leader | followed_by, derived_pose,
  status, problems}`.
- `theatre_tools.json` regenerated deliberately.

### 2.4 Validity (the take shows a plain sentence and does not bake; edits always go through)

| Code | Plain sentence |
|---|---|
| `PAIR_BROKEN` | "Hero's takedown follows Guard's beat b003 on m002, but that beat (or take) no longer exists." |
| `PAIR_LEADER_NOT_VICTIM` | "Hero's takedown must follow a victim's takedown beat; b003 on Guard's m002 is not one." |
| `PAIR_SAME_CHARACTER` / `PAIR_NOT_CHARACTER` | "A takedown needs two different characters." |
| `PAIR_TWICE` | "Two attackers follow Guard's takedown; v1 allows one." |
| `PAIR_NOT_LAST` | "The takedown must be the last beat of the last mark: nothing plays after it yet." (both roles, Q3) |
| `PAIR_ENTRY_NOT_STAND` | "Only standing takedowns bake in this beta; walk and run takedowns need the attacker moving into the clip." |
| `PAIR_NO_CLIP` | "No takedown from behind (stand) is listed in the clip catalogue." / "variant X is not in the catalogue." |
| `PAIR_MARK_STALE` | "Hero's takedown mark is 14 cm / 6° from where Guard's takedown needs him. Press Re-place." |
| `PAIR_IN_ISLAND` | "Guard and Hero are in one moment or group, which is the multi-character simulation; that is not built." |
| `DEPENDENCY_CYCLE` | existing, now naming pair links too |

Not validity; these are solve or bake outcomes (amber on the card, and the bake refuses where stated):
- **late**: "Hero gets there 0.60 s after Guard's takedown starts. Give Guard 0.60 s more before it, or shorten Hero's route." The
  bake refuses.
- **long wait**: "Hero waits 1.40 s behind Guard" (amber over 1.0 s; still bakes, Q2).
- **leader not recorded**: the bake refuses with "Record Guard first (Record does both, Guard first)."
- **misplaced at bake**: more than 10 cm / 10° to correct at clip start (section 3.3). The bake refuses with the numbers.

---

## 3. Solve and bake

### 3.1 Preview (no simulation)

1. Victim: solve as today. The paired beat is timed with its clip's length, from the same resolver. Its start time is the beat
   offset already in the plan (`FBeatPlan::OffsetSeconds`). Its pose at that start is the mark position plus the facing after the
   previous beat (`FacingYawAfterDeg`; START uses the slot yaw).
2. Derived attacker pose = VictimPose * inverse(VictimInAttacker): a pure function, shared with the bake.
3. Attacker: solve as today to its contact mark. Its paired beat's planned steps are: turn to the derived yaw (an existing Turn
   step; skipped under 1°), then wait until the victim's clip start, then the clip. The card shows "turns 35°, waits 0.40 s,
   takedown" or the late sentence.
4. The stale check against the stored attacker mark (2.2).

### 3.2 Bake: the victim (leader)

- New play step `PairedMontage` (MY name). At its first step: release the driver (`TRM::ReleaseDriver`), play the montage with root
  motion applied live through the traversal consumer (`FRootMotionConsumer`), auto blend-out off (`TheatreRouteMontage.cpp:1358`),
  warp adapter not bound.
- If the character is still gliding onto its mark, the start waits for the glide to end (the same deferral as the lookAround
  overlay).
- At the ragdoll notify: Q1 (a) `StartRagdollAtTrigger` (`TheatreRouteMontage.cpp:1363`), held to the end of the take with no
  get-up; or (b) pause the montage at that position and hold.
- **Record (additive, in the bake namespace):** `bake:clipStartSeconds` (from the step the montage ACTUALLY started) and
  `bake:clipStartPose` (x, y, z, yaw in UE cm / deg) on the paired beat, next to the existing `bake:clip`.

### 3.3 Bake: the attacker (follower)

1. Refuse unless the victim take is the one playing and has a fresh recording with `clipStartSeconds`. Pin step
   P = round(clipStartSeconds / Dt), converted the same way the record wrote it.
2. Walk to the contact mark as usual. The paired beat: Turn to the target yaw (target = recorded victim pose * inverse(offset),
   **from the RECORDING, not the plan**), then **hold until step P - 1**, then start the montage on step P. The victim's montage
   started on P too, through the same code, so any start latency is identical on both sides and cancels out. If the hold is already
   past P when the turn ends: abort with the late sentence and real numbers.
3. **Start correction (MY numbers, two-way):** whatever is left between where the attacker actually stands and the target (position
   and yaw) is blended into the actor's root over the first 0.2 s of the clip, alongside the root motion. This is pure math, tested
   on its own. Limits: at most 10 cm and 10°, and it must finish before the catalogue's `contactSeconds`; beyond that the bake
   refuses. Expected residual: the follower's settle error (usually under 1 cm, never over 5 cm) plus the turn's error.
4. After the clip: auto blend-out to idle where the clip left the attacker, the driver takes the root back there
   (`HandRootToDriver`), and the take ends (last beat, Q3).
5. **Record:** `bake:pairLeaderClipStartSeconds`, `bake:pairLeaderPose` (what it aimed at), and the correction applied (cm, °), plus
   a warning if the correction was over 2 cm / 2°.

### 3.4 Out of date

- The attacker is out of date when the victim's recorded `clipStartSeconds` or `clipStartPose` no longer matches what the
  attacker's record aimed at. This compares values, not "the leader was re-recorded", in the spirit of doc 94 section 6. The reason
  is shown as a plain sentence, not as SOLVER CHANGED.
- Catalogue edits mark both takes out of date through the existing `beat_clips.json` md5, as long as the pairs section is part of
  the parsed list it hashes (MY call: put the pairs in `beat_clips.json`, not in a new file).
- A sync-code version key in the fingerprint only on paired takes (doc 94's pattern), never a Route code bump.

### 3.5 Expected error

| | Value |
|---|---|
| Start time difference between the two clips | **0 steps by construction** (same step grid, pinned start). Without the pin, using only "arrive with": up to 3 steps from the one-frame tolerance, plus an unmeasured solver-vs-sim gap. |
| Position at clip start | victim: exactly what it recorded (it is the reference). Attacker: corrected to under 0.1 cm by the end of the 0.2 s blend, provided the starting residual is within 10 cm / 10°. |
| Drift during the clip | none from timing. Uneven ground and differences in foot contact between the two worlds remain (R7). |

---

## 4. The catalogue: what the lead should write tomorrow

Put it as a `"pairs"` section in `Content/Direction/beat_clips.json`. One entry per playable pair:

```json
"pairs": {
  "takedown": [
    {
      "id": "takedown_stand_back_choke",
      "label": "Rear choke",
      "strike": "choke",
      "psia": "/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Takedowns/PSIA_M_relaxed_takedown_stand_B.PSIA_M_relaxed_takedown_stand_B",
      "direction": "back",
      "entry": "stand",
      "contactSeconds": 0.80,
      "victimEnds": "ragdoll",
      "attackerEnds": "standing",
      "notes": ""
    }
  ]
}
```

| Field | Required | Meaning / why |
|---|---|---|
| `id` | yes | Stable name. This is what the beat's `variant` names and what the record stores. |
| `label` | yes | What the director picks from in the tray, in words ("Rear choke"). |
| `strike` | yes | The lead's "which takedown holds which punch / kick" (CLAUDE.md, 2026-10-23): `punch` / `kick` / `choke` / `slam` / ... free text. |
| `psia` | yes | The interaction asset's full object path. The tool reads both clips and the offset from it. Never build names (doc 79:224). |
| `direction` | yes | Where the attacker is relative to the victim's facing: front / back / left / right. C0 checks it against the measured offset and prints any disagreement. |
| `entry` | yes | stand / walk / run (v1 bakes stand). |
| `contactSeconds` | yes | Attacker-clip time when the hit lands. Used to check that the start correction ends before contact, and for the timeline tick. |
| `victimEnds` / `attackerEnds` | yes | `ragdoll` / `ground` / `standing` / `kneeling`: the pose each clip leaves the character in. Used for Q1 and for later walk-away work. |
| `attacker` / `victim` | no | Montage object paths, only to override the PSIA's roles. |
| `offsetOverride {xCm, yCm, yawDeg}` | no | Only if the measured offset is wrong. Leave it out otherwise. |
| `notes` | no | Free text. |

Order matters as in the rest of the file: the first entry for a (kind, direction, entry) combination is the default. The lead does
NOT need to measure any distances or angles.

---

## 5. Risks and my answer to each

| # | Risk | Answer |
|---|---|---|
| R1 | The victim pops back to standing (no ragdoll) | Q1. C0 measures pelvis height at the notify first. |
| R2 | The PSIA offset reads wrong, or `Origin` is not identity | Use the engine's own sampler with `Origin` composed (`PoseSearchInteractionAsset.cpp:356-358`). C0 prints both the sampler offset and the raw root-track offset; `offsetOverride` is the escape hatch. |
| R3 | The interaction-warp Blueprint notify errors in a solo sim | Expected: no warp target, so the modifier turns itself off (`RootMotionModifier.cpp:400-408`). On the first run, log every notify begin and end (doc 84's practice). If it is noisy, do not bind the warp adapter for paired beats. |
| R4 | The two takes' step grids differ | One log line per bake: the shot time of record step 0. Refuse if the two differ. |
| R5 | The attacker arrives late | The preview predicts it and the bake refuses with numbers. A later slice can feed the doc 94 re-time (S3) a target of "clip start minus a margin". |
| R6 | The attacker's path walks through the victim (they are in separate worlds) | The clearance check (doc 94 S7/S8) flags it. Exempt only the pair's contact window. The director adds a mark. |
| R7 | Contact on a slope or a step | Amber if the two contact points differ in height by more than 5 cm (MY number). Flat ground only in v1. |
| R8 | Final characters are not mannequin-sized, so hands miss | Known limit; out of v1. |
| R9 | The ragdoll cannot collide with the attacker | Accepted. The victim falls where physics puts it, and the attacker's last 2.5 s may strike air. |
| R10 | The GenAnim gate changes | New code runs only behind the paired-beat branch. Re-run the gate (sh001, md5 `a0384c7a`) after every C++ slice. |
| R11 | Collisions with the agents working on S4 / S6 / the group tray | C1, C2 and C4 do not touch `TheatreRouteEdit.*`, `TheatreRouteSolvePreview.*` or `TheatreRouteSync.*`. C3 (preview + tray) starts after S4 lands. |
| R12 | Agents author a takedown MOMENT (does not bake) | `_route_bakeable` note, and the choreograph skill tells agents to use `paired`. |
| R13 | `bake:clipStartSeconds` round-trips to the wrong step | Store the seconds exactly as computed from the step. The test asserts round(s / Dt) gets the step back for the whole range. |

---

## 6. Slices, in build order (each half a day or less)

C1 and C2 can run in parallel with C0. C3 waits for S4. C4b waits for C4a. **Total: about 2.5 agent-days, about 1.5 days elapsed
with two agents**, plus C5 if Q1 is (a).

| # | What | Tests | Size |
|---|---|---|---|
| **C0** | Editor probe script `.crew/scripts/contact_pair_probe.py` (one `py "..."` line for the lead). For each takedown PSIA: roles and clips, clip lengths, root at frame 0 for each role with `Origin` composed, victim-in-attacker (x, y, yaw), ragdoll-notify time, and pelvis height at the notify. Writes JSON to the scratchpad, used as test fixtures by C2. Check the exact Python API names against the docs before relying on them. | The lead runs it once; the output is the fixture. | 2 h + 5 min for the lead |
| **C1** | theatre_py: the `paired` kind, beat fields, tie attributes, `set_route_beat_pair` + `place_route_pair_attacker` + proposal mirrors, `_MANUAL_CMDS`, the validity codes (2.4), the `pairBeat` dependency edge, the `_route_bakeable` entry, `get_route_take` read side, `theatre_tools.json` regeneration. | pytest (Python313): each code; cycle naming; propose-batch handles; hash changes when the tie changes; a takedown moment stays unbakeable. | 0.5 d |
| **C2** | C++, pure: the pairs section parser in `TheatreBeatClips` (+ md5), `FPairFacts` from the PSIA via `FAnimationAssetSampler`, `TheatreContact::AttackerPoseFromVictim`, the start-correction blend, `TheatreRouteTiming` timing for `paired` + `BuildPlaySteps` (Turn, PinnedHold, PairedMontage). | `Theatre.Contact.PoseRoundTrip`, `.OffsetMatchesProbe` (C0 fixture, 1 cm / 1°), `.AlignRampEndsExact`, `.AlignRefusesOverLimit`, `Theatre.Route.Timing.PairedSteps`, `.StepRoundTrip` (R13). | 0.5 d |
| **C4a** | Bake, victim side: the `PairedMontage` step through `FRootMotionConsumer`; glide deferral; Q1 (b) freeze; record `clipStartSeconds` / `clipStartPose`; step-0 log (R4); notify log (R3). | The lead runs: Guard at START, idle 3 s, takedown from behind. Clip starts at 3.000 s ± 1 step; root motion plays; record fields present; GenAnim gate. | 0.5 d |
| **C4b** | Bake, attacker side: refusals; pin to step P; turn; start correction; hand-back; record fields + out-of-date compare; OrderCast leaders map from `pairBeat` edges. | The lead runs Record on both: the two clips start on the same step (log both). Correction under 2 cm on a clean run. Moving Guard's mark 20 cm reads `PAIR_MARK_STALE`. Re-recording Guard marks Hero out of date. GenAnim gate. | 0.5 d |
| **C3** | Preview + tray (after S4): derived pose and card lines (3.1); a "Takedown..." picker on a victim beat (labels from the catalogue); "Place attacker" / "Re-place". | `Theatre.Contact.PreviewWaitLate` (pure), plus the lead's visual check. | 0.5 d |
| **C5** | (Q1 = a) Victim ragdoll at the notify, held to the end, recorded into the cache. Reuses `StartRagdollAtTrigger`; the determinism gate is the ruled 0.5 cm / 1° (`TheatreRouteMontage.h`). | Two Records of the same victim: pelvis within 0.5 cm / 1°. | 0.5-1 d |

The test shot is cor `sc_02` sh002 (`.crew/scripts/test_target.py`). Each run gets a full pasteable command block for the lead, never
a delta.

---

## 7. What v1 cannot do (said plainly)

- Walk or run takedowns, shoves and tackles. Shove and tackle need ragdoll for both roles, and tackle needs a moving attacker.
- Anything after the takedown: walk-away, get-up.
- More than one attacker per victim, and chains of contacts.
- Strikes (punch / kick) as separate beats. Only the strikes baked into the takedown clips the lead catalogues.
- Contact on uneven ground, and non-mannequin proportions.

## 8. Assumptions recorded (MINE)

- The victim leads (2.1). Two-way only before C1 ships: it decides which take stores what.
- The tie is on the follower's beat (2.2). A one-way door once takes are saved with it; additive, so a change later means a
  migration, not a crash.
- Start correction: 0.2 s, at most 10 cm / 10° (3.3). Two-way.
- Long-wait amber at 1.0 s (2.4); slope amber at 5 cm (R7). Two-way.
- The pairs live in `beat_clips.json` so the existing md5 covers them (3.4). Two-way.
- The relative offset comes from the PSIA, not from the catalogue (1.2). Two-way: `offsetOverride` exists.

---

## As built (C1) - 2026-10-25, python-engineer (theatre_py + registry + tools spec; no C++ touched, nothing built or run in UE)

Every call below not quoted from the lead is MINE and says so. Tests: `C:\Python\Python313\python -m pytest` in
`theatre_py\tests` (never rez). Full suite: **2610 passed, 1 failed** - the known, unrelated
`test_author_kit_item.py::test_generated_item_structurally_matches_real_cube` (baseline was 2530 + that 1; the +80 are
`test_route_pair.py`). ruff clean on every touched file.

### What landed

| Piece | Where |
|---|---|
| `paired` beat kind (enabled, roles victim / attacker) | `Content/Direction/direction_kinds.json` (one line) |
| Beat attributes (2.2, names exactly as the doc): `theatre:route:beat:pairKind / pairRole / pairDirection / pairEntry` (Token), `theatre:route:pair:leaderTakeId` (String GUID), `theatre:route:pair:leaderMark / leaderBeat` (Token). Shape rules, `beat_view["pair"]` | `animlib/_route_take.py` (`_validate_pair`, `pair_view`) |
| Intent fields on the existing atomics: `pair_role`, `pair_kind`, `pair_direction`, `pair_entry` | `add_route_beat`, `set_route_beat` (new keyword params, appended just before `save`), `_route_beats.beat_values` |
| The tie atomic | `animlib/set_route_beat_pair.py` + `propose_set_route_beat_pair.py` |
| "Place attacker" / "Re-place" | `animlib/place_route_pair_attacker.py` + `propose_place_route_pair_attacker.py` |
| Both in `_MANUAL_CMDS` and the proposal `WHITELIST`; `leader_beat` handle rewriting (`@beatN` of a proposal-created victim beat) | `apply_manual_route_edit.py`, `_blocking_proposal.py` |
| Validity codes + `pairBeat` edge + read rows | `animlib/_route_pairs.py` (new), wired in `_route_shot.build` step 3c; `_route_islands.DEP_PAIR_BEAT = "pairBeat"` |
| Catalogue reader (the `"pairs"` section) | `animlib/_pair_catalogue.py` (new) |
| Bake table: `paired` NOT bakeable; the `takedown` MOMENT note points at `paired` (R12) | `animlib/_route_bakeable.py` |
| Posture: `paired` = standing only, posture unchanged after (PAIR_NOT_LAST owns "nothing after") | `animlib/_route_posture.py` |
| Read side: every beat's `pair`, top-level `pairs` | `querylib/get_route_take.py`; `_route_shot.take_summary["pairs"]` |
| Ghost / unsaved marks carry the pair fields into the validator | `querylib/_route_solve_preview._raw_rows` (NOT forwarded to the C++ payload: C2 / C3) |
| Tool spec regenerated deliberately | `Content/Python/scripts/theatre_tools.json`: 227 -> 231 tools (+`set_route_beat_pair`, `place_route_pair_attacker`, both `propose_*`); changed entries are exactly `add_route_beat`, `set_route_beat`, their two mirrors, `get_route_take` |
| Tests | `theatre_py/tests/test_route_pair.py` (80), fixture `tests/data/pair_catalogue_fixture.json` (invented ids - NOT the lead's catalogue); pins updated in `test_route_bakeable.py`, `test_route_islands.py` |

### Atomics

```
animlib.set_route_beat_pair(stage_path, shot, take_path, mark_name, beat_name,
                            leader_take_path=None, leader_mark=None, leader_beat=None, save=True)      # write-stage
animlib.place_route_pair_attacker(stage_path, shot, take_path, leader_take_path, leader_mark, leader_beat,
                                  location, mark_name=None, save=True)                                  # write-stage
animlib.propose_set_route_beat_pair(...same minus save)          # proposal
animlib.propose_place_route_pair_attacker(...same minus save)    # proposal; handle = the CONTACT MARK (@markN)
```

Refusals are malformed input only (no such mark / beat, a tie on a non-paired or a VICTIM beat, the victim take / mark / beat
not existing, a partial leader triple; Place: START, not the last mark, a place-ref mark, a bad location). Everything else is
validity.

### Validity codes (problems on the take, never edit refusals; any one makes it not bakeable)

`PAIR_BROKEN` (untied attacker - MY call: "follows nobody" uses this code; victim take / mark / beat gone or unreadable),
`PAIR_LEADER_NOT_VICTIM`, `PAIR_SAME_CHARACTER`, `PAIR_NOT_CHARACTER`, `PAIR_TWICE` (on every attacker AND the victim),
`PAIR_NOT_LAST` (both roles), `PAIR_ENTRY_NOT_STAND` (victim), `PAIR_NO_CLIP` (victim), `PAIR_IN_ISLAND` (attacker),
`DEPENDENCY_CYCLE` (existing; a cycle through a tie names "mark mNNN beat bNNN takedown"), and **`PAIR_NOT_BAKED_YET`** on every
paired beat (MY call, the doc 94 `SYNC_NOT_BAKED_YET` precedent, so `bakeable` is honest; delete it in the same change that flips
`_route_bakeable`'s `paired` row when C4a/C4b land). `PAIR_MARK_STALE` is declared in the code list but **never emitted by
Python** - see "pushback" below.

### MY calls (all two-way unless marked)

1. **contactSeconds = ATTACKER-CLIP seconds** (the main agent's call, pending the lead): the montages are authored at RateScale
   1.2, so clip seconds = 1.2 x real seconds; the C++ consumer divides by the montage rate. Python only checks finite > 0.
2. Catalogue location: `beat_clips.json` beside the registry (`$THEATRE_BEAT_CLIPS` overrides, for tests). Never raises: missing
   file / no `"pairs"` section / malformed are a status + one sentence, surfaced as PAIR_NO_CLIP on every victim.
3. **Any malformed entry makes the whole `pairs` section unusable** (skipping it would silently move "the first entry for
   (kind, direction, entry)", i.e. the default takedown). Unknown keys are malformed (catches `offsetOveride`). `victimEnds` /
   `attackerEnds` / `strike` are any non-empty string (not a closed list), so a new word from the lead does not block.
4. `variant` on a paired beat = a catalogue `id` only (not an object path). A variant whose entry disagrees with the beat's
   direction / entry is PAIR_NO_CLIP, never silently re-aimed.
5. Shape: `pairKind` is structurally `takedown` only (shove / tackle = a code change); `pairEntry` walk / run are storable and
   read PAIR_ENTRY_NOT_STAND. The victim's kind / direction / entry are REQUIRED (no defaults: one spelling, one hash).
6. **No hash token in C1.** The tie is three attributes on the attacker's own beat spec, so the generic spec walk already moves
   the attacker's inputHash on a tie change; a take with no paired beat hashes byte-identically (pinned against
   `test_route_sync`'s pre-sync golden, which is also pre-C1). Comparing the victim's RECORDED clip start / pose (3.4) is C4b's,
   once `bake:clipStartSeconds` / `bake:clipStartPose` exist; C4b adds that token.
7. Place never computes the contact location: it is an ARGUMENT (the C++-derived pose). Re-place = pass the contact mark's name
   (must be the last mark, not START, not a place mark); its last beat is re-tied if it is already an attacker paired beat,
   otherwise one is appended. The facing is not stored (the attacker turns at plan time).
8. Followers are listed by character name, then takeId.

### Pushback for the lead / the C++ slices (not fixed here, by design)

- **The C1 row asks Python for things only C++ can know.** `derived_pose` and `PAIR_MARK_STALE` need the victim's facing at clip
  start (the C++ beat schedule) and the PSIA offset (C++ sampler). Python inventing either would print a plausible, wrong pose,
  so `derived_pose` is always None from `get_route_take` and PAIR_MARK_STALE is C3's to emit. Consequence: **an agent cannot use
  `place_route_pair_attacker` meaningfully until the C3 preview exposes the derived pose** (it can tie with
  `set_route_beat_pair`, and add the contact mark by hand).
- **A lone-START victim does not bake today.** `_route_bakeable.TAKE_RULES` (mirroring the C++ refusal) says a bake needs at least
  two marks, but C4a's test plan is "Guard at START, idle 3 s, takedown", and the takedown must be the last beat of the last mark.
  C4a must lift the 2-mark refusal for this case (and the table with it), or the test plan changes.
- The C++ preview payload (`_route_solve_preview._payload_marks`) does not forward the pair fields yet, and the C++ timing reads
  `paired` as "not timed: unknown beat kind 'paired'" (safe: the bake refuses it; the preview loses the time). C2 owns both.

### Waiting on the catalogue (content only - no code waits on it)

- The lead's `"pairs"` section in `Content/Direction/beat_clips.json`. Until it lands every victim reads PAIR_NO_CLIP "the clip
  catalogue ... has no "pairs" section yet"; the moment it lands (no restart: cached per mtime) victims resolve `clip` and the code
  clears. Nothing else in C1 depends on its content.
- After it lands: run `test_route_pair.py` (it reads only the fixture, so it cannot break) and eyeball one `get_route_take` of a
  victim for the right `clip.id` / `label`. If the lead's file is malformed, every victim names the exact entry and key.

---

## As built (C3, tray + picker) - 2026-10-25, unreal-engineer (TheatreEditor only; nothing built or run)

Every call below not quoted from the lead is MINE and says so. Nothing compiled: the main agent builds after both agents finish.

### BLOCKER: one small Theatre-module change this slice needs and does not own

The tray never reads JSON rows: it reads `FTheatreRouteBeatView` (TheatreRouteEdit.h), filled by `RteParseBeat` (get_route_take /
an edit's view) and `MergeSolvePreview` (the solve preview). Both DROP any `pair` object today, so neither get_route_take's resolved
pair (C1) nor the C++ preview's `pair` (C2/C3 contract) can reach the tray or the Cast view. The tray code is written against two
new fields and reads them in ONE place (`TheatreBlockingPair::AuthoredOf` / `PreviewOf`); **it does not compile until they exist**
(a loud failure, on purpose - a silent fallback would show "predicting..." forever). The change (TheatreRouteEdit.h / .cpp, ~15 lines):

- `FTheatreRouteBeatView`: `TSharedPtr<FJsonObject> PairJson;` (authored, after `DisabledReason`) and `TSharedPtr<FJsonObject>
  PreviewPairJson;` (preview, after `PreviewDurationSeconds`).
- `RteParseBeat`: `B->TryGetObjectField(TEXT("pair"), ...)` -> `Out.PairJson` (valid objects only; JSON null = none).
- `MergeSolvePreview`, beats loop: reset, then the beat row's `pair` object -> `Beat->PreviewPairJson`.
- `RteCarryPreview`: `Beat.PreviewPairJson = OldBeat->PreviewPairJson;` - `RteClearPreview`: `Beat.PreviewPairJson.Reset();`

### What landed

| Piece | Where |
|---|---|
| Pure parse + words + decisions (catalogue read, pair parse, card lines, problem lines, Cast badge, Place / Re-place, tie candidates) | `Source/TheatreEditor/Private/Blocking/TheatreBlockingPairText.h/.cpp` (new, namespace `TheatreBlockingPair`) |
| `+ Beat` > **Takedown...** and **Attack (tie to a takedown)...**, greyed with the reason off the last mark / when the take has one | `STheatreBlockingActorTab.cpp` `MakeMarkCard` |
| Takedown picker (side, then the catalogue's standing takedowns: label + strike line; current one highlighted on Change) | `MakeTakedownForm` / `OpenTakedownForm` / `SubmitTakedown` |
| Tie picker (other cast characters' victim beats; looping characters left out with a line; a takedown another take already attacks is greyed with who; Untie) | `MakeTieForm` / `OpenTieForm` / `SubmitTie` |
| Paired beat card: lines, red problems, amber "Not recordable yet", Change takedown / Tie / Place attacker / Re-place | `MakePairBlock`, `SubmitPlace`; `MakeBeatRow` shows "takedown" / "attack" and hides length + Advanced on a paired beat |
| Cast view badge "takedown by Manny2" / "takedown of Manny1" (+ card lines in the tooltip) | `STheatreBlockingCastView.cpp` `MakeCell` |
| Test `Theatre.Route.Edit.PairCardText` | `Source/TheatreEditor/Private/Blocking/Tests/TheatreBlockingPairTextTest.cpp` (new) |

Writes (each one Ctrl+Z, all through `UTheatreRouteEditService`): new takedown = `add_route_beat` (kind paired, role victim, kind
takedown, side, entry stand, variant = catalogue id); change = `set_route_beat`; tie an existing attacker beat = `set_route_beat_pair`;
tie with no attacker beat yet = `SubmitSteps[add_route_beat (attacker), set_route_beat_pair (beat b%03d of next_serial)]`; untie =
`set_route_beat_pair` with no leader; Re-place = `place_route_pair_attacker` with `mark_name`; Place = `SubmitSteps[remove_route_beat
(this beat), place_route_pair_attacker (no mark_name)]`.

### MY calls (all two-way)

1. **The picker reads `beat_clips.json` itself** (TheatreBeatClips is private to the Theatre module): same path rule as the C++
   resolver; lenient - an entry missing id / label / direction / entry is skipped and named on the picker. Python stays the judge (a
   rejected pick reads PAIR_NO_CLIP on the card). Re-read every time the picker opens. `$THEATRE_BEAT_CLIPS` is NOT honoured (C++
   does not honour it either).
2. **"Not recordable yet" = the beat carries PAIR_NOT_BAKED_YET** (C1 removes that code in the same change that flips
   `_route_bakeable`'s `paired` row). The tray reads only EVENT kinds from list_direction_kinds, so there was no beat `bakeable` to
   reuse; this follows the bake table without a hard-coded flag. The `+ Beat` items carry no "(won't bake yet)" for the same reason.
3. **Hit times are shot seconds.** `hits_real[].seconds` is read as seconds from the shot's first frame: the brief's example
   "hit 3.86 s, 4.73 s" is exactly the "back" entry (1.03 / 2.08 clip-seconds at rate 1.2) from a clip starting at 3.00 s.
   `contact_seconds_real` is not read (its base is not pinned and nothing needs it).
4. **No "waits 0.4 s" number is derived.** The contract carries no wait field; the attacker card shows the preview's own `message`
   ("Manny2 waits 1.40 s behind Manny1"), toned by `status`. Arrival = the contact mark's predicted arrive time. If a separate wait
   number is wanted, the preview contract needs a `wait_seconds`.
5. **A stale preview counts as "predicting..."** on the card (no hit times or arrival from before the last edit); Place is disabled
   while the preview is stale, has no `derived_attacker`, or its partner is not the stored tie.
6. **Place (not Re-place) moves the attack onto the new mark**: the old attacker beat is removed in the same batch, so the take never
   holds two attacks on one takedown (PAIR_TWICE). Re-place only when the beat is the last beat of the take's last mark, not START,
   not at a place (place_route_pair_attacker's own rules).
7. **Re-read after pair edits.** The service does not re-read after its own edits, and an edit's view carries no catalogue entry,
   partner names or problems; the tab calls `RequestReload()` after every edit of a take that has (or gets) a paired beat. The
   service runs it once no edit is in flight. Cost: one get_route_take (~0.3 s) per such edit. Until it lands the card says
   "checking the takedown...".
8. One paired beat per character (both items greyed "(has one already)"), matching v1's one-takedown scope.
9. Cast cell: the takedown badge takes the badge line; an "Arrive with" badge on the same mark moves to the tooltip.
10. Words: sides read "from the front / from behind / from the left / from the right"; the beat kind reads "takedown" (victim) /
    "attack" (attacker), never "paired".

### Not verified without a compile / a run

- Everything compiles only once the Theatre change above is in. APIs used were read in headers (UE 5.8 source in this tree):
  `STextBlock::Font` is an attribute (`Font_Lambda`), `FTheatreDropDownPillItem::bEnabled`, `SubmitSteps`, `RequestReload`,
  `TheatreRoute::FindTakeByPath`, `IPluginManager::FindPlugin`.
- Whether the drop-down shows a disabled item's tooltip (the label suffix carries the short reason either way).
- The preview side (other agent): `pair` on `marks[].beats[]`, `derived_attacker` present on the ATTACKER's beat (Place reads it
  there), and a preview at all for a lone-START victim (the take preview needs two marks today, so such a victim shows no hit times).
- The tie picker's loop rule uses each take's `depends_on` (`GetDependsOnPrims`); that pairBeat edges reach it is C1's claim, not
  checked here.

---

## As built (C2 remainder + the preview contract) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

Backups of every edited file: `scratchpad\wave7_base\bake\` (relative paths kept). No lead quote below is new; every call not
quoted is MINE and says so.

### What landed

| Piece | Where |
|---|---|
| Pairs catalogue parser (mirrors `_pair_catalogue.py` check for check: NoSection is not an error, any bad entry = whole section unusable, unknown keys malformed, ids unique across kinds, `hits` first == contactSeconds), `SelectPair` (mirrors `select`), canonical text + `PairCatalogueHash` | new `Source/Theatre/Private/Blocking/TheatreFightPairs.h/.cpp` |
| `FPairFacts` from the PSIA: both role montages (catalogue `attacker` / `victim` overrides honoured, Origin kept), offset by the gasp model (MeshToActor = the proxy CDO's sim mesh, as the baker reads it), `offsetOverride`, rate, contact / hits in REAL seconds after the clip start, the victim's ragdoll trigger, warnings (offset direction vs the catalogue's, tilt, ragdoll end with no trigger) | `TheatreFightPairs::ReadPairFacts` |
| `paired` timing: victim = its clip; attacker = turn onto `PairTargetYawDeg` (skipped under 1 deg) + its clip; the WAIT is outside the beat | `TheatreRouteTiming` (`FBeatInput::Pair*`, `FPairBeatClip`, `FOptions::ResolvePairClip`, `FBeatPlan::Pair*`) |
| Play steps: victim `[PairedMontage]`; attacker `[Turn?, PinnedHold, PairedMontage]` | `TheatreRouteTiming::BuildPlaySteps`, `EPlayStep::PinnedHold / PairedMontage` |
| Start correction (0.2 s linear, <= 10 cm / 10 deg, must end before the first hit) + stale constants (2 cm) | `TheatreFightMath` (`PlanStartCorrection`, `StartCorrectionFraction`, `GPairMarkStale*`) |
| Fingerprint: `;pair=<GRoutePairCodeVersion>;pairs=<md5>` on paired takes only; `pair` is a CODE key, `pairs` a settings key | `TheatreShotSimCommon.h/.cpp`, `TheatreGenAnimBaker.h` (`WithRoutePairsPart`, `RouteFingerprintHasPairs`) |
| Preview `pair` object (contract below), standing one-mark victim preview, attacker slow-down re-solve | `TheatreRouteSolvePreview.cpp/.h` |
| Baker: refuses PinnedHold / PairedMontage steps by name (belt and braces; it has no pair resolver yet, so a paired beat is untimed there anyway) | `TheatreGenAnimBaker.cpp` (StartRouteBake step 3) |
| theatre_py payload: `pair` intent on every paired beat; `character`, `start_yaw_deg` (slot facing) and partner numbers ONLY on a take with a paired beat; an attacker's victim numbers come from the victim take's OWN preview (cached per input hash); one-mark take allowed when its last beat is paired | `querylib/_route_solve_preview.py` |

`GRouteCodeVersion` NOT bumped (unpaired semantics unchanged). `BeatClipListHash` untouched (beats only).

### The preview contract (per paired beat, `marks[].beats[].pair`)

`{role, clip_id, label, strike, contact_seconds_real, hits_real: [{strike, seconds}], partner_take_path, partner_mark,
partner_beat, derived_attacker: {location: [x,y,z], yaw_deg} | null, status: ok|amber|refused, message, wait_seconds}`
- `wait_seconds`: ATTACKER only (main agent's request): seconds standing at the mark between the turn and the clip start; null when unknown, 0 when late.
- `_real` = SHOT seconds = the VICTIM's clip start + clip seconds / the attacker montage's rate (e.g. 3.00 + 1.03 / 1.2 = 3.86). MY call:
  the clip start is the victim's on BOTH roles (the attacker's clip is pinned to it).
- `derived_attacker`: victim row = computed here (mark location + facing at the clip start, gasp offset); attacker row = the victim's
  value passed through (that is where "Place attacker" reads it).
- Status (worst wins): victim refused = no clip / offset unreadable; amber = facing unknown, a facts warning, no attacker tied ("Place
  attacker"). Attacker refused = no victim numbers (Python's sentence), `PAIR_MARK_STALE: ...` (> 2 cm), late ("gets there X s after
  ... Give ... more before it, or shorten ... route"); amber = wait > 1 s. MY call: the stale message is PREFIXED with the code
  (the brief: "emit PAIR_MARK_STALE as the message/status"), status refused; distance only (the attacker mark stores no facing).
- Additive top level: `standing_take: true` (one-mark victim), legs `travel_source "pair"` + `pair_slowed` (slowed attacker leg).

### MY calls

1. Python sends the slot's rig-convention yaw (`_gen_anim.facing_from_matrix`) as START's facing in the preview; the bake measures its own
   (warns > 2 deg apart). Unpaired takes still get no start yaw (byte-identical payload).
2. The slow-down re-solve: ONE extra planner call, only for an early attacker whose leg can be slowed; skipped (with a warning) when the leg
   is also synced. The residue lands in the wait.
3. Catalogue hash covers what PLAYS only (label / strike / notes / hit names do not flip takes).
4. A catalogue hit past the attacker clip's end refuses the pair (wrong data, said loudly).
5. Ghost (proposal) attackers whose victim is a proposal take are resolved against the victim ON DISK (no K8 ghost-leader path yet).

### Tests (C++ unbuilt; Python run)

- C++ (new `Tests/TheatreFightPairsTest.cpp`): `Theatre.Fight.Catalogue.{ParsesAndKeepsOrder, MalformedMirrorsPython, SelectMirrorsPython,
  HashCoversWhatPlaysOnly}`, `Theatre.Fight.Align.{RampEndsExact, RefusesOverLimit}`, `Theatre.Fight.Fingerprint.PairsPartOnPairedTakesOnly`,
  `Theatre.Fight.Pairs.{LeadCatalogueParses, OffsetMatchesProbe}` (content: the real file + stand_B PSIA, 91.4 +- 1 cm, Back, rate 1.2),
  `Theatre.Route.Timing.PairedSteps.{Victim, Attacker}`. Existing `Theatre.Fight.Pin.StepRoundTrip` covers R13.
- theatre_py: new `tests/test_route_solve_preview_pairs.py` (8).

### Log lines to grep

`Theatre.Route.PreviewSolve <take>` prints `      PAIR <role> <clip_id> [<status>]: contact .., wait .., derived attacker .., partner .. - <message>`;
`pair: <note>` when a slow-down was skipped / failed.

### Not verifiable without a compile / run

Every new C++ API use was read in its header (FJsonSerializer value overload, UAnimSequence::ExtractRootTrackTransform const,
FPoseSearchInteractionAssetItem, ReadRagdollTrigger, CheckSkeleton); the role read is the probe's (which compiled and ran). Not run:
any of it. `FRouteSolveResult` move-assignment in the preview is assumed (the sync re-time already replaces it).

### Remaining (C4a, C4b, C5, flip) - and one question

- **Question for the main agent (blocks C4a):** "a victim take whose ONLY beat is a takedown on its START mark" vs doc 95's C4a test
  "Guard at START, idle 3 s, takedown". Literal "only beat" refuses the doc's own test. My reading for C4a: a ONE-mark take whose START's
  LAST beat is the victim's takedown (earlier beats allowed). The preview already uses that reading. Confirm or correct.
- The take projection (`TheatreRouteTake.cpp`, not in my files) must recompute `WithRoutePairsPart` when the record carries `;pair=`
  (as it does for `;sync=`) once C4 records paired takes, or every paired take reads permanently out of date. One line beside line 642.

---

## As built (C4a, the victim bake) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

Backups of every edited file: `scratchpad\wave8_base\` (relative paths kept; `theatre_py\...` for the Python side). No new lead quote
below; every call not quoted is MINE and says so. The one-mark reading is the main agent's (confirmed in the C4a brief).

### What landed

| Piece | Where |
|---|---|
| The one-mark victim bakes: "< 2 marks" lifted for exactly a single START whose LAST beat is `paired` (earlier beats allowed). No navmesh, no solve, no path request: the preview's synthesized plan + one driven point; the run stands at START and plays START's queue; START's queue running out is the goal. Determinism re-run copies run 0's plan. | `TheatreGenAnimBaker.cpp` (`IsStandingPairTakeJson`, `FTheatreGenAnimBakeRun::bStandingTake`, StartRouteBake / PrepareSimRun / SpawnSimProxy / SimStep step 0) |
| `TimingOptions.ResolvePairClip` in the bake (the preview's resolver) - only a paired beat ever calls it | StartRouteBake |
| The victim's `PairedMontage` step: catalogue entry + facts resolved ONCE (`TheatreFightPairs::ResolvePairForBeat`, checked against the plan: clip path, play seconds, catalogue id); `ReadMontageFacts` for the player; refused when the clip has no root motion, or when the takedown is not the last beat of the last mark (belt and braces for PAIR_NOT_LAST) | StartRouteBake step 3 (`FRoutePairPlay`, `R.PairPlays`, `FMarkQueueEntry::PairIndex`) |
| The ATTACKER is still refused by name (PinnedHold, or a PairedMontage whose role is not victim): C4b | StartRouteBake step 3 |
| Playback: the step begins as a standing HOLD of the clip's length (the driver holds the character on its mark and finishes any glide - the arrival rule and the queue run unchanged); the clip starts in `SimPairedStep` once `!IsSettlingOntoMark()` (glide deferral): driver released, `Montage_Play` through the root-motion consumer (Kinematic, unwarped), the Traversing seam each step; HAND-BACK when the montage stops being active (its own blend-out began, or it ended): kinematic source dropped, `HandRootToDriver`, the hold ended with a no-op standing action, seam cleared - the completion block leaves the mark next step | `BeginPlayStep` (new `PairIndex` param), `SimPairedStep` (new, called after `SimTraversalStep`), the completion block (waits while a clip is pending / active) |
| Consumer on a take with a paired clip and no traversal: `EnsureMontageRootMotionExtracted`, `Configure(Kinematic, bInWarp=false)`, `BeginRun(proxy, no adapter)`; drained every tick (pre-roll too) as for traversals | `SpawnSimProxy`, `SimSample`, `SimPreRollStep` |
| `PlayMontage(..., bWarpThisClip = true)`: a paired clip plays unwarped even on a warping consumer (a take with a traversal AND a takedown). Default = the traversal path, unchanged | `TheatreRouteMontage.h/.cpp` (`bKinWarp`) |
| Record: on the paired beat's timing row, `pair_clip` (montage path), `pair_clip_id`, `clip_start_seconds` = `StepToSeconds(play-call step)`, `clip_start_pose` = [x, y, z, yaw] (feet UE cm + actor yaw deg on that step). Stored as `theatre:route:bake:pairClip / pairClipId / clipStartSeconds / clipStartPose` on the BEAT; required on a reached paired beat of a complete bake; cleared on every re-bake | `FinalizeRoute`; theatre_py `_route_bake_records.py` (`PAIR_TIMING_ATTRS`, `_check_pair_fields`, writer, `timing_rows` reader) |
| Fingerprint `;pair=...;pairs=<md5>` on takes with a paired clip (bake, Play-kept reuse check, Record-reuse recompute); the projection recomputes it when the record carries `;pair=` | `StartRouteBake`, `FTheatreRoutePreviewKept::bFingerprintWithPairs`, `TheatreRouteTake.cpp` (the one line beside the `;sync=` handling) |
| `ParseMarksJson` reads the pair intent from get_route_take's nested `pair.takedown` (what the BAKE parses) or the preview's flat `pair` - theatre_py `_payload_pair_intent`'s rule. Without it the bake's paired beat read no kind / direction / entry and never resolved | `TheatreRouteTiming.cpp` |
| theatre_py: PAIR_NOT_BAKED_YET now only on ATTACKER beats (the victim bakes); `paired` stays `bakeable: False` (an attacker does not) with the note saying the victim side bakes; TAKE_RULES' "fewer than two marks" names the one exception | `_route_pairs.py`, `_route_bakeable.py` |
| Test scripts for the lead / main agent | `.crew/scripts/c4a_victim_bake.py`, `c4a_victim_check.py` |

### MY calls (two-way unless marked)

1. **Not `clip` (one-way-ish: the record attribute names).** A `clip` on any timing row makes the projection fingerprint the doc-84 beat clip
   list (`RecordNamesAClip`), which the paired bake does not - the take would read out of date forever. Hence `pair_clip` etc.
2. **Kinematic, not live.** The probe applied the extracted root motion live; the bake uses the traversal consumer's kinematic clock (the
   root from the clip's own track on the bake step - deterministic, and the same code path as the clips already baking). Same curve.
3. **`clip_start_seconds` = the PLAY-CALL step** (TheatreFight::PinFollowerStart's contract), never the first-advance step.
4. **Hand-back at "not active"** (the montage's own auto blend-out start), as the traversal clips do. INTERIM until C5: the victim plays
   the whole clip and blends back to the standing idle where the clip left it (doc 95 R1, the pop the ragdoll replaces). The hand-back line
   logs how far the stage ground is under the feet (the driver snaps onto it when it ticks again).
5. **Hold-then-release** for the step: the hold keeps the arrival rule / glide / queue machinery untouched; it is ended at the hand-back with a
   no-op `BeginStandingAction` (the driver's block-detection restore is private; harmless after the GOAL).
6. **Standing take spawns in the walk gait** (forced 0), what a STOP's beats stand in.
7. **The R3 notify log** is an ASSET census at the clip start (montage track + each segment's sequence) plus a line per montage-track notify
   the clip position crosses. Segment-sequence notifies are listed, not tracked per step. Blueprint errors from the interaction-warp notify
   (if any) are UE's own log lines right after the START line.

### Tests

- theatre_py (Python313): `test_route_bake_record.py` +10 (round trip, re-bake clears, required on a complete bake, optional on a cut-off,
  refusals, together-or-none, names); `test_route_pair.py`: the clean-pair test now expects the victim bakeable / no code and the attacker
  PAIR_NOT_BAKED_YET; new `test_a_lone_start_victim_is_bakeable`.
- C++ (unbuilt): new `Tests/TheatrePairBakeTest.cpp` - `Theatre.Route.Timing.PairIntentNested` (nested and flat `pair` parse the same),
  `Theatre.Fight.Pin.ClipStartRecord` (StepToSeconds / SecondsToStep over -5 s .. +45 s).

### Log lines to grep (all `LogTheatreGenAnimBake`)

- BEGIN: `  standing take (doc 95): ...` (one-mark only); `  PAIR <mark>/<beat>: victim of takedown <id> ... | planned clip start <s>`;
  `  PAIR <mark>/<beat> facts: <warning>`.
- t=0: `  PAIR STEP0 take=<path>: record step 0 = shot frame <f> (t=0.000s), dt <dt>s (72 Hz), ...` (R4 - compare the victim's and the
  attacker's in C4b).
- Playback: `    t=<s> mark <m> beat <b> (paired): hold <s>s at yaw ... - the victim takedown clip <path> (<id>, <s>s, root motion) starts once ...`;
  `    t=<s> PAIRED CLIP START <m>/<b> (victim, <id>): Montage_Play called on record step <k> = clip_start_seconds <s> | ...`;
  `      PAIR NOTIFY census of <montage>: ...`; `    t=<s> PAIR NOTIFY BEGIN|FIRE|END ...` (R3);
  `    t=<s> PAIRED CLIP HAND-BACK <m>/<b>: the clip stopped being active at pos <p> ... moved <cm> / <deg> from the clip start | stage ground ...`.
- Finalize: `  PAIR <m>/<b> PLAYED: victim <id> | beat began t=<s>, clip_start_seconds <s> (record step <k>; planned <s>, <+f> frames) | start pose ... | hand-back ...`.

### How to test (the main agent)

1. Enter the test shot (`.crew/scripts/test_target.py`), then `py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c4a_victim_bake.py"`
   (makes paler_1's take `m001 = [idle 3 s, paired victim, back, stand]` once, then bakes it with verify; `new` = always a fresh take).
2. After `=== Route.Bake END`: `py ".../c4a_victim_check.py"` - clip start 3.000 s +- 1 step, the four record fields, `;pair=` in the
   fingerprint, FRESH. Also look at the timeline: the take must NOT read out of date (the projection's `;pair=` recompute).
3. GenAnim gate (sh001, md5 `a0384c7a`) - nothing on that path changed (every new branch is keyed on `PairPlays` / `bStandingTake`).
4. A Route take without a paired beat: the same calls as before (fingerprint, spawn, consumer, record kwargs).

### Not verifiable without a compile / run

Every API was read in its header (UE 5.8 tree): `FAnimNotifyEvent::{Notify, NotifyStateClass, NotifyName, GetTriggerTime, GetEndTriggerTime}`,
`FAnimSegment::StartPos`, `UTheatreNavDriverComponent::{BeginStandingAction, IsSettlingOntoMark}`, `FTheatreNavAction` (default = no-op),
the solver / route-solve result fields synthesized for the standing take. Not run: whether the takedown montage's auto blend-out is on (the
hand-back point), whether the MMI warp notify logs errors in a solo sim (R3), the ground pop at the hand-back (C5 removes it).

### Next (C4b, C5, flip) - for whoever continues

- C4b: the attacker. `get_route_take` must give the attacker's beat the VICTIM's recorded `clip_start_seconds` / `clip_start_pose` and
  the attacker's input hash a token of them (`_route_pairs` / `get_route_take`), the bake derives the target from the RECORDING, PinFollowerStart,
  PlanStartCorrection by absolute amount, OrderCast leaders from `pairBeat`, the Play re-check / Record reuse.
- C5: ragdoll at `Facts.RagdollTriggerClipSeconds` (montage time) in `SimPairedStep`, instead of the C4a hand-back for the victim.
- Not mine, flagged: `querylib/get_route_take.py`'s docstring and `skills/choreograph-multi-character/SKILL.md` still say every paired beat
  carries PAIR_NOT_BAKED_YET; CLAUDE.md's "Bakeable today" still lists `paired` as not yet.

---

## As built (C4b, the attacker bake + the flip) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

Backups: `scratchpad\wave8_base\` (C4a-state copies: `TheatreGenAnimBaker.C4a.cpp`, `_route_pairs.C4a_partial.py`; `_route_shot.py`,
`TheatreRouteButtons.cpp` untouched copies). No new lead quote; every call not quoted is MINE.

**Order deviation (MY call): the flip landed WITH C4b, not after C5.** CLAUDE.md's rule is "change the table in the same change as the C++
refusal": C4b removes the C++ attacker refusal, so `_route_bakeable`'s `paired` row is True and PAIR_NOT_BAKED_YET is gone in this same
change. It also makes C4b testable (an attacker carrying PAIR_NOT_BAKED_YET is not bakeable, so Record would never reach the new code).
C5 changes only how the victim's clip ENDS; it adds no refusal.

### What landed

| Piece | Where |
|---|---|
| The attacker's aim, from the victim's RECORDING: `AimAttackerFromRecording` reads the snapshot's `pair.leader.recorded_clip_start_seconds / recorded_clip_start_pose / recorded_from / state`, refuses "record Guard first" (no recording playing, or a recording not FRESH; a Play batch's kept victim counts), resolves the catalogue entry from `pair.takedown`, derives the target (`AttackerPoseFromVictim`), checks the stored contact mark against it, and writes `leader_derived_attacker` into the beat so TheatreRouteTiming plans the turn onto the RECORDING's yaw | `TheatreGenAnimBaker.cpp` (StartRouteBake, before any navmesh work) |
| Mark check: > 10 cm (the start correction's limit) refuses `PAIR_MARK_STALE: ...`; 2..10 cm is a take warning and the clip start corrects it | StartRouteBake (MY call, below) |
| "Slow down, then wait" against the RECORDED clip start: late refuses with the doc's sentence and numbers; early slows the last leg by ONE extra solve (skipped with a note when the mark is also an "Arrive with"); amber warning over 1 s | StartRouteBake, after the solve (the preview's PreviewPairApproach rule, the same pure function) |
| The attacker's steps share one `FRoutePairPlay` (Role attacker, attacker montage + clip, `LeaderPlayStep` = SecondsToStep(recorded start), `LeaderPose`, `Target`) | StartRouteBake step 3 (the pair-step block, checked against the BEAT's plan - the pinned hold carries no clip) |
| PINNED HOLD: on dispatch, `PinFollowerStart(P, this step)`: late aborts with numbers; on time = nothing to hold (the clip starts in the same post-tick); early = a hold the new pinned block in SimStep ends ON step P, so the clip's `Montage_Play` lands on P - never a float timer | `BeginPlayStep`, `SimStep` (pinned block before the completion block), `FSimRun::PinnedPair` |
| Start: the attacker's clip refuses unless it starts exactly on P (a glide that ran past it is late); `PlanStartCorrection(actual, target, first hit)` refused = abort with its sentence; the correction is applied in SimSample after the clip's root motion, by the ABSOLUTE amount (`StartCorrectionFraction`) | `SimPairedStep`, `SimSample` |
| Hand-back: as the victim's (C4a) - the attacker ends standing where the clip leaves it | `SimPairedStep` |
| Record (attacker rows only, required there): `pair_leader_clip_start_seconds`, `pair_leader_clip_start_pose`, `pair_correction` [dx, dy, dz, dyaw]; warning over 2 cm / 2 deg | `FinalizeRoute`; theatre_py `_route_bake_records.py` (`PAIR_ATTACKER_TIMING_ATTRS`, `_check_attacker_fields`) |
| Out of date: one inputHash token per ATTACKER beat, the victim's recorded clip start + pose from its PLAYING record (null otherwise) - re-recording the victim with other numbers stales the attacker, the same numbers do not (3.4: values). Victims and takes without an attacker beat hash as before | theatre_py `_route_pairs.tokens / recorded_clip`, `_route_shot.build` step 4 |
| Play re-check / Record reuse: the kept victim's clip start + pose ride in the existing sync basis as `"<mark>/<beat>/<field>"` keys (fields `clip_start_seconds, x, y, z, yaw`); `_route_pairs.apply_basis` swaps them into the attacker's token (would-be hash), the leader row says `recorded_from: "sync_basis"`. `BuildKeptSyncBasis` adds them from the kept timings | theatre_py `_route_shot.normalise_sync_basis / _check_sync_basis / build`; `TheatreGenAnimBaker.cpp` `BuildKeptSyncBasis` |
| Leaders: `GetDependsOnPrims` already carries the `pairBeat` edge (every depends_on edge) - OrderCast / FollowersToRecheck need no change. Rule 5 (`BlockedByLeader`) now also lists an attacker's victim | `TickRouteBatch` |
| The flip: `paired` bakeable True (note rewritten), PAIR_NOT_BAKED_YET removed (constant, code list, emission) | `_route_bakeable.py`, `_route_pairs.py` |
| Scripts | `.crew/scripts/c4b_attacker_bake.py <attacker prim> [new]`, `c4b_attacker_check.py <attacker prim>` |

### MY calls

1. **Bake mark check at 10 cm, warning at 2 cm.** Re-place puts the mark where the victim's PLAN derives it; the recording differs from
   the plan by the victim's settle (usually < 1 cm, up to 5). Refusing at 2 cm would refuse takes the start correction exists to fix.
2. **The pair basis rides in `sync_basis`** (`"<mark>/<beat>/<field>"` keys). A mark key has no '/', so they cannot collide; no second
   channel through `FTheatreGenAnimBakeOptions`, the kept result or the reuse check. Internal wire format only (nothing persisted).
3. **The pinned hold ends on step P by the step index**, not a float countdown (a 1-step error = 4-7 cm of hand travel, silently).
4. **Out of date = INPUT_CHANGED** (no LEADER_CHANGED-style split for pairs yet). The card says the take changed, not that the victim moved.
5. **`_route_shot.py` edited** (not in my file list): the token and the basis keys have to live where the hash is built. Four small hunks.

### Tests

theatre_py (Python313): 293 passed across test_route_bake_record / test_route_pair / test_route_bakeable / test_route_solve_preview_pairs /
test_route_sync (new: the attacker reads the victim's PLAYING recording and hashes it (moves on new numbers, holds on the same), the victim
hash has no token, a sync_basis gives the would-be hash, pair basis keys are checked; updated: the flip, the clean pair, the read side).
ruff clean. C++: brace / paren balance only (not compiled).

### Log lines to grep (LogTheatreGenAnimBake)

`  PAIR AIM <m>/<b>: attacker of <V>'s takedown | victim clip_start_seconds <s> (record|sync_basis), pose ... -> target feet ... | stored mark <cm> from it`;
`  PAIR APPROACH <m>/<b>: arrive .. + turn .. = ready .. | victim clip start .. | <slowed / own pace> | planned wait ..`;
`    t=.. mark <m> beat <b> (paired): PINNED HOLD - ready at step k, <V>'s recorded clip start = step P (..s): holds N step(s) | on time | LATE ...`;
`    t=.. PINNED HOLD END <m>/<b>: step P = the victim's recorded play step P`;
`    t=.. PAIR START CORRECTION <m>/<b>: <cm> cm (<vec>) / <deg> deg ...`; `PAIRED CLIP START` / `HAND-BACK` (as C4a);
`  PAIR <m>/<b> ATTACKER: clip play step P vs <V>'s recorded play step P (+0) | correction .. cm / .. deg | ready t=.., held N step(s)`;
`  PAIR STEP0 take=...` on both bakes (R4: compare the two).

### How to test

1. C4a first: `c4a_victim_bake.py`, then `c4a_victim_check.py` (the victim RECORDED and playing).
2. `py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c4b_attacker_bake.py" /world/sc_02/chr/<another character>` - Place
   attacker at the preview's derived pose, then the attacker's bake with verify.
3. `py ".../c4b_attacker_check.py" /world/sc_02/chr/<same>` - same play step for both clips, the attacker aimed at the victim record's
   numbers, correction under 2 cm / 2 deg, `;pair=`, FRESH.
4. By hand: Record (choreoGRAPH bar / `Theatre.Blocking.Record`) with both dirty runs the victim first (pairBeat edge); move the victim's
   START 20 cm -> attacker preview PAIR_MARK_STALE, bake refuses past 10 cm; re-record the victim with another idle length -> the
   attacker reads STALE. GenAnim gate (sh001, a0384c7a).

### Not verifiable without a compile / run

All APIs read in headers (`TheatreFight::{PinFollowerStart, PlanStartCorrection, StartCorrectionFraction, SecondsToStep, SlowdownFloorRow,
PlanSlowDownThenWait}`, `FGaitTable::ParseGaitName`, `FLegResult` fields, `AActor::SetActorLocationAndRotation`). Not run: the clips' real
contact with the victim, a glide that pushes the attacker past P (refused by design), the Play re-check with a kept victim end to end.

**Note for the main agent:** the C4b report could not be handed back through the tool (one hand-back per agent run). This section, and
the C5 one below, are the report. Tests at C4b: theatre_py 293 passed (pair / record / bakeable / preview-pairs / sync), ruff clean.

---

## As built (C5, the victim's ragdoll) - 2026-10-25, unreal-engineer (written, NOT built or run)

Backups: `scratchpad\wave8_base\Source\Theatre\Private\Blocking\TheatreGenAnimBaker.C4b.cpp` (baker before C5), `TheatreShotSimCommon.h`.

| Piece | Where |
|---|---|
| Victims whose catalogue entry says `victimEnds: "ragdoll"` get a ragdoll trigger at StartRouteBake: the clip's own `BP_AnimNotify_TriggerRagdoll` (`ReadRagdollTrigger`), else (MY fallback, the brief) the first hit - attacker-clip seconds / attacker rate x victim rate = victim montage time; neither = refused | StartRouteBake (`FRoutePairPlay::bRagdoll / Ragdoll / RagdollFrom`) |
| Auto blend-out OFF on that clip's instance (the ragdoll spike's rule) | `SimPairedStep` START |
| Every step before the trigger: `CaptureRagdollPrevPose` (momentum hand-off); on the first step whose montage position is at / after it (`ReachedRagdollTrigger`): `StartRagdollAtTrigger` (refused = abort), the kinematic source dropped, the driver stays released, the queue's hold ended so the mark is left (goal done) - the ragdoll runs and is RECORDED to the end of the take (the extended range: last + 5 s at least). No hand-back, no get-up. A clip that ends before its trigger hands back as in C4a, with a take warning | `SimPairedStep` RUNNING |
| Determinism gate (RULED 0.5 cm / 1 deg): the sim pelvis on the take's last step is compared with the PREVIOUS simulation of the same take in this editor session; `PAIR RAGDOLL ... -> PASS / FAIL` (FAIL also a take warning). Two Records of the victim = the gate | `SimPairedStep` (pelvis), `FinalizeRoute` |
| `StopRagdoll` before the proxy is destroyed (releases the editor physics stepper) | `ReleaseSimProxy` (no-op without a ragdoll) |
| `GRoutePairCodeVersion` -> `route-pair/2 2026-10-25`: paired takes recorded with C4a's ending read BAKE CODE CHANGED. Only `;pair=` takes carry it | `TheatreShotSimCommon.h` |
| `victimEnds` anything but `ragdoll`: the C4a ending (blend back to idle) | |

Log lines: BEGIN `  PAIR <m>/<b>: victim ... | victim ragdoll trigger ... - RAGDOLL at clip pos <p> (notify | first hit ...), held to the end`;
`    t=.. PAIR RAGDOLL <m>/<b>: clip pos .. >= trigger .. -> StartRagdoll accepted, N steps after the clip start`;
finalize `  PAIR RAGDOLL <m>/<b>: started t=.. | trigger .. | last-step pelvis .. | vs the previous simulation ..: x cm / y deg -> PASS|FAIL`.

Test: `c4a_victim_bake.py` twice (the second bake logs PASS / FAIL against the first), `c4a_victim_check.py` after each (now checks the
fall and prints the gate). Then C4b again (the attacker is out of date: route-pair/2 and the victim's new record).

MY calls: the ragdoll is keyed on the catalogue's `victimEnds: "ragdoll"` (the catalogue's own word; doc 95 4); the gate compares within
one editor session (a static map keyed by take path), which is what "two Records of the same victim" means in practice.

Not verifiable without a run: physics in the bake's fixed step alongside the Route sim (the probe proved it in its own harness: L3-L5),
how the record looks after the fall (the probe's L5 says the visible mesh follows the bodies).

---

## As built (C4b reuse fix) - 2026-10-25, unreal-engineer (written, NOT built or run)

**Symptom (main agent, Play -> Record, victim paler_1 rt_c6002f2e idle 3.0 -> 3.5 s, attacker trailer_1 rt_504489d0):** Record reused the
victim's Play result, re-checked the attacker (real hash = Play's would-be 8056a0...), then RE-SIMULATED it instead of reusing.

**Cause (diagnosed from the code + a Python reproduction; the Record log's own line will confirm it):** the kept attacker was DISCARDED
before its re-check, by `HandlePreviewProjectionChanged`. Committing the victim runs record_route_bake (writes + saves the route file)
and then `TheatreRoute::ActivateTake`, which REFRESHES the projection before it activates. At that refresh the victim's NEW record is
written but not playing yet (the lay still composes the old artifact), so `_route_pairs.recorded_clip` (like `_recorded_arrive` for
"Arrive with") reads nothing playing and the attacker's token goes null: a THIRD hash, neither the kept would-be hash (8056a0) nor the
snapshot-time projection hash (8edfac). The drop rule accepted only those two, so the attacker read "edited" and its kept result was
removed; once activation finished the real hash was the would-be one again (the re-check line), but nothing was kept to reuse. Python
reproduction: `test_route_pair.py::test_mid_commit_the_attacker_shows_a_third_hash_and_the_basis_still_matches`. The sync followers
of doc 94 go through the same window (their token reads `_recorded_arrive`, gated the same way) whenever the leader's arrival moves; the
fix covers them too. Grep to confirm on the old build: `Route.Preview DISCARD .*rt_504489d0 (the take was edited)` during the victim's
commit, and no `Route.Preview reuse check .*rt_504489d0` line before the attacker's StartRouteBake.

**Fix:** a kept result simulated against kept leaders (`SyncBasis` non-empty - sync or pair keys) whose projection shows a hash outside
the two known ones is decided by ONE get_route_take with the SAME basis: its would-be hash unchanged = not edited (kept; the new projection
hash is remembered so the next refresh needs no query), changed (or unreadable) = edited (dropped). A kept result without a basis keeps the
old rule exactly. The decision is pure: `TheatreRouteButtons::KeptOnProjection` (Keep / Drop / AskWouldBe), used by
`UTheatreGenAnimBaker::HandlePreviewProjectionChanged`.

| Piece | Where |
|---|---|
| `EKeptOnProjection`, `KeptOnProjection(projection, kept would-be, kept snapshot, has basis, would-be now?)` | `TheatreRouteButtons.h/.cpp` |
| The projection handler asks it; queries the AskWouldBe ones after the loop; log `Route.Preview projection check <take>: the projection shows <h> (kept would-be <w>, snapshot <s>); against its kept leaders (<basis>) it hashes <x> -> KEPT (not edited: its leaders are mid-commit) / dropped (edited)` | `TheatreGenAnimBaker.cpp` |
| Pure test `Theatre.Route.Buttons.KeptOnProjection` | `Tests/TheatrePairBakeTest.cpp` |
| Python: the mid-commit third hash, and the basis hash unchanged through it | `tests/test_route_pair.py` (passes) |

Not touched: the reuse key / EvaluateReuse (the pair basis keys are already in the would-be vs real comparison - the re-check line showed
8056a0 both times), the fingerprint (`recorded_from` and `leader_derived_attacker` are in neither the hash nor the fingerprint: the hash
reads only the route file and the victim's record; the derived pose lives in the bake's in-memory JSON).

Expected Record log after the fix: `Route.Preview projection check .../rt_504489d0: ... -> KEPT ...` during the victim's commit, then
`Route.Batch: reused Play result for trailer_1 (...) - simulated against its leader's kept arrival (c6002f2e ... m001/b003/clip_start_seconds=...)`,
and Record finishing "paler_1 (as played), trailer_1 (as played)".

MY call: the extra query runs only for kept followers with a basis whose projection shows an unknown hash (a Record batch's commit window,
or a real edit) - one get_route_take each, at most once per distinct projection hash.

## As built (tray layout + takedown setup) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

The lead (2026-10-25, verbatim): *"the manual system works; it's just pretty cumbersome to setup. especially getting the takedown location
right. i had to use multiple tries to get the location right, and when i tried to place trailer 1 to the right of the paler, and tried to
ask for a right side attack, it simply refused. more importantly; the current mark + beat cards are leaking ALL over the place, and in some
cases, if i have one beat on, but it's a long-ish beat, i never get a scroll bar, and i can't literally go down in the card"* and *"also,
it's not just text. sometimes i see the drop down box exeeding the card's drawing area. i feel our messages there are too verbose."*
The design is the main agent's; refinements not quoted are MINE. Backups: `scratchpad\wave10_base\tray\`. theatre_py untouched.

### Why Re-place was never used (finding)

INVISIBLE, not broken. The Re-place button sat at the bottom of the takedown block inside the beat card (`STheatreBlockingActorTab.cpp`
old :3797-3828), and a card scrolled its beat stack ONLY when it held two or more items (old :1281-1288, :1465-1469). trailer_1's contact
mark held one tall beat (the attack: up to four sentence lines, the problem line, "Not recordable yet", the actions), so the block ran past
the card's bottom edge with no scroll bar - the lead's "i can't literally go down in the card". With the button out of reach, hand drags were
the only way, and each Play refused PAIR_MARK_STALE until one landed within 10 cm. No side edit reached the write path because the side
lives on the VICTIM's beat and the attacker's tie picker could only tie to it as it was.

### Defects, before -> after (old line numbers from the backup)

| # | Before | After |
|---|---|---|
| L1 | Only a beat stack of >= 2 items scrolled (:1281-1288, :1465-1469); pickers (Arrive with / takedown / tie / draft, :1207-1255) were AutoHeight outside any scroll; the prop / camera card had no scroll at all (:2912-2914). Anything taller than the tray ran off the card. | Every card = fixed header + one vertical scroll box holding everything else (buttons, sync, notes, pickers, beats); the beat stack has no scroller of its own (a nested one would size to content); the card clips to its bounds; the scroll offset survives rebuilds (the existing per-mark save / restore). Same for prop / camera cards. |
| L2 | "BEATS (n)  -  what it does while waiting here, top to bottom" (:1443), ~60 chars, no wrap: wider than the 320 px card. | "BEATS (n)"; the explanation is its tooltip. |
| L3 | Pills (`MakePill`, :567-595) sized to their label: the Arrive-with pill (:3162), tie candidates ("Manny1: Rear punch and knee, from behind (m001 / b002)", :4192), "+ New take". | Clamped to the card (`GCardContentWidth` 296 px): the label is elided with "..." to the exact pixel width (Slate's font measure, `TheatreBlockingCast::ElideToWidth`), the full label joins the tooltip. |
| L4 | Drop-down buttons (`MakeMenuPill`, :597-610) likewise: "Pass by: vault over <obstacle> (set)" / "Arrive by: mantle (auto, ~100 cm onto ...)" (:1615-1619), "Aim: rotation (yaw .., pitch ..)" (:2829), the take selector. | The BUTTON is clamped + elided (chevron kept); the popup keeps its own width (it draws over the viewport). `STheatreDropDownPill` itself untouched (TheatreSlateStyle is not mine) - an additive `MaxLabelWidth` there would be the cleaner home later. |
| L5 | Full sentences on the card (sync status + basis line :3191 / :3213, followed-by :3219, traversal notes / verdict / leave-by :1553 / :1739 / :1841, clearance :1234, beat status :2061, takedown lines :3697, problems :3734, not recordable :3759, Place reason :3845, obstacle missing :1896). | One short line each, the sentence in the tooltip (wording table below). Short forms: `TheatreBlockingCast::Shorten` (first clause, word boundary, "..."), `ShortSyncStatus`, `ShortFollowedByNote`, `TheatreBlockingPair::ShortVictimLines / ShortAttackerLines / ShortProblemLine(s)`. The long forms stay (the Cast view cell tooltip, these tooltips). |
| L6 | Re-place at the bottom of the takedown block (:3797) - below the card edge (L1). | An amber "Re-place trailer_1  14 cm off" banner at the TOP of the contact-mark card, outside the scroll, shown only while the mark is > 2 cm off the preview's derived spot (bound - a preview landing shows it without a rebuild). The old Place / Re-place pill stays in the block (now reachable). |
| L7 | The side lived only on the victim; the attacker's "Attack (tie to a takedown)" tied to it as it was. | "Attack from: front / behind / left / right" on the tied attacker's beat (task 3 below). |

### Wording, before -> after (card text; the "before" is now the tooltip)

| Where | Before | After |
|---|---|---|
| Beats header / empty | "BEATS (2)  -  what it does while waiting here, top to bottom" / "No beats: the character does not wait here. Add one with + Beat." | "BEATS (2)" / "no beats - doesn't wait here" |
| Arrive with status | "0.40 s late at m005 even at a sprint" + "predicted from Manny1's plan (not recorded yet)"; "keeps up with Manny1: arrives 3.20 s" | "late 0.4 s"; "with Manny1"; "early 1.1 s"; "Manny1 not playing"; "problem: SYNC_BROKEN" |
| Leader side | "Manny2 and Manny3 arrive with this mark" | "leads Manny2, Manny3" |
| Victim takedown | "Takedown from behind: Rear punch and knee" / "punch, knee - hit 3.86 s, 4.73 s" / "Manny2 attacks from behind" | "takedown: Rear punch and knee" / "from behind - by Manny2" (amber "from behind - no attacker yet") / "hits 3.86, 4.73 s" |
| Attacker | "attacks Manny1 from behind - arrives 3.21 s" / "Rear punch and knee (punch, knee) - hit ..." / the preview sentence | "attacks Manny1 from behind" / "takedown: Rear punch and knee" / "arrive 3.2 s, waits 1.4 s, leaves 0.4 s later" / "mark off the spot - Re-place" (PAIR_MARK_STALE) / "long wait 1.4 s" / the preview sentence cut to its first clause |
| Problems | the theatre_py sentence | "mark off the spot - Re-place", "tie broken - tie again", "must be the last beat", "two attackers - one only", "standing only", "no clip in the catalogue", "needs two characters", "in a moment / group", "loop - takes wait on each other" |
| Not recordable | "Not recordable yet: the takedown is stored and checked, but Record cannot play it yet." | "not recordable yet" |
| Place reason | "Place attacker: Add a contact mark at the end of the route, on the spot the takedown needs, ..." | first clause, <= 40 chars |
| Obstacle | "Obstacle missing: X is not on the stage. Pick another obstacle, or choose back to auto." | "obstacle missing: X" |
| Traversal / leave-by / clearance / beat status | full sentences ("Warning: ...", "INVALID PIN_STALE: ...") | first clause, <= 44 chars |

### One-action takedown placement

- **(a) Tie also places.** `SubmitTie` queues `FTheatreBlockingTieService::RequestContactReplace(attacker, "after the tie")`: once the tie has
  landed (nothing in flight + 0.5 s), ONE fresh read + solve preview (`UTheatreRouteGroupService::ReadAndPreviewTake`, new public static: the
  same `get_route_take` + `preview_route_take_solve` the tray uses) and `DecidePlace` -> Re-place (the attack on the last, non-START mark) or
  Place (remove + new contact mark), as its own labelled undo step "Re-place trailer_1 for the takedown (after the tie)". **MY call (deviates
  from "in the SAME undo step"):** the spot is computed by the C++ solve preview from the victim's pose and the clip pair's offset
  (`TheatreRouteSolvePreview` / `TheatreFightMath`, not mine) and exists only once the tie is stored, so it cannot be in the tie's own batch
  without guessing - a guessed spot would read stale at the next preview. One action for the director; two Ctrl+Z to undo both.
- **(b) The contact mark is DERIVED - refused, not re-placed on release (MY call):** a release that silently moves the mark elsewhere reads as
  a bug and writes an undo step for a drag that "did nothing"; snap back + say why tells the director what decides it. New minimal hook
  `UTheatreRouteEditService::SetMarkLock(take, mark, reason)` / `ClearMarkLocks` / `GetMarkLockReason` (UI state, nothing written): the drag-end
  poll snaps a locked handle back and toasts the reason. The tie service sets the locks for every tied attacker's contact mark (the take's last
  mark, not START) while choreoGRAPH is up: "paler_1's takedown decides where trailer_1 stands - change the side (Attack from) or move
  paler_1." The group service's row drag honours the same locks (whole drag refused). Re-place / the tray still move it through edits.
- **(c)** the amber banner (L6).
- **(d) Play / Record re-place first** (`FTheatreBlockingBakeController::ReplaceStaleContactsFirst`): every tied attacker (from the tie graph -
  no extra read for anyone else) that the button would RUN (dirty by the one rule; MY call: a FRESH attacker's recording already aimed at
  its victim's recording, re-placing it would make it dirty for nothing) and is > 2 cm off is re-placed in ONE batch "Re-place trailer_1 for
  the takedown (before Play)", logged `Play: takedown contact check: trailer_1: m002 re-placed (14.2 cm off)` (or why not), toast; the button
  then runs again by itself once the edit has landed. Cost: one read + preview per tied attacker per press.

### Attack side from the attacker's tab (task 3)

`MakeAttackSideRow`: "Attack from:" + one pill per side (front / behind / left / right); the current side is on; the side NEAREST to where
this character comes from is marked " *"; each pill's tooltip carries its catalogue label + strikes (MY call: the label in the tooltip, not
the pill - four labels do not fit a 320 px card). Nearest: the victim's facing at its clip start is recovered from the preview's derived spot
for the side it is set to (`VictimFacingFromDerived`); "where it comes from" = the contact mark when it is off the spot (the user put it
there), else the mark before it (`NearestSide`, exact ties front > right > left > back - MY call). Choosing a side
(`FTheatreBlockingTieService::ChangeAttackSide`): ONE `set_route_beat` on the VICTIM's take (explicit take_path; pair_direction, pair_entry
stand, variant = the side's first standing catalogue entry) = one Ctrl+Z, then the automatic Re-place (its own step, same reason as (a)).
The victim's "Change takedown..." picker now also queues the automatic Re-place for every attacker tied to it. Standing entries only.

### The preview's `departure_delay_seconds`

Parsed (`FPreview::DepartureDelaySeconds`, with `wait_seconds` -> `WaitSeconds`) and shown in the attacker's timing line as "leaves N s later"
when present (>= 0.05 s).

### Console twins

`Theatre.Blocking.Pair.Side <attacker> <front|back|left|right>`, `Theatre.Blocking.Pair.Replace <attacker>` (no staleness check - always
re-places); log category `LogTheatreBlockingTies` ("takedown: ..."). Play / Record's check logs under `LogTheatreBlockingBake`.

### Tests (pure, unbuilt)

`Theatre.Route.Edit.PairCardText` extended: short victim / attacker lines (+ tooltips), wait + departure delay timing, "long wait", the stale
status, short problems; side words, `NearestSide` (all four sides, the three diagonals, a turned victim, on top of the victim, the lead's
right-side case), `VictimFacingFromDerived`, `ContactOffCm` (horizontal only), `DefaultEntryFor`. New `Theatre.Blocking.Tray.Layout`:
`Shorten`, `ElideToWidth`, `ShortSyncStatus`, `ShortFollowedByNote`.

### Needs the lead's eyes

- The scroll inside each card (one scroll bar per card) vs the old "stack only" scroll; the amber banner's weight.
- Two undo steps for tie / side (the edit + the automatic Re-place) - acceptable, or should the spot be precomputable in C++ (the preview's
  pair math, another track) so it is one?
- The locked contact mark (snap back + toast) vs re-place on release.
- Whether Play / Record silently re-placing (toast + log + one undo step) is welcome, and that FRESH attackers are left alone.
- The short wording table above.

### Unverified without a build

All of it. Read in headers: `FSlateFontMeasure::Measure` (`Fonts/FontMeasure.h`), `FSlateRenderer::GetFontMeasureService`,
`SBox::MaxDesiredWidth`, `EWidgetClipping::ClipToBounds`, `STheatreDropDownPill::ChevronSizeFor`. That a horizontal scroll box still gives
each card the full row height (the old FillHeight beat stack relied on the same). That `place_route_pair_attacker` / `set_route_beat` /
`remove_route_beat` accept an explicit `take_path` (every route atomic does; the tray relied on the service filling it).

---

## As built (no wait at contact) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

**The lead (2026-10-25, verbatim, on the recorded takedown, cor sc_02 sh003):** *"is this the pause trailer_1 takes before throwing the
punch? because that's definitely not acceptable. since we have the pose info and everything, we should theoretically be able to blend to
the correct pose faster than stand about a bit and then punch."* This supersedes the visible-wait half of Q2 "Slow down, then wait" (the
slow-down half stays: never below a walk in the plan). The design is the main agent's; every refinement not quoted is MINE and says so.
Backups: `scratchpad\wave10_base\approach\` (relative paths kept). theatre_py untouched (no field needed passing through: the preview's
`pair` object reaches the tray verbatim).

**The evidence it answers** (sh003 bake): `PAIR APPROACH m002/b003: arrive 2.830s + turn 0.000s = ready 2.830s | victim clip start 3.014s |
the leg is already at the slowest allowed pace | planned wait 0.184s` and `PINNED HOLD ... holds 40 step(s) (0.556s; planned wait 0.184s)`:
0.18 s of planned slack at the walk floor + a 0.37 s plan-vs-simulation gap (the sim was ready at 2.458 s).

### The rule, one pure function for preview and bake (`TheatreFight::PlanApproach`, fed by `TheatreFightPairs::MakeApproachInput`)

slack = victim clip start - (arrive + turn). Late (< 0) refuses, as before. Otherwise:
1. **Slow** the last leg toward the walk floor (unchanged, lead Q2).
2. What is left goes **BEFORE departure** at the attacker's departure stop (`FindDepartureStop`): its elastic idle absorbs it first (doc
   94's order, `FMarkInput::ElasticSlackSeconds`), else it is stood after the stop's beats (new `TheatreRouteTiming::FMarkInput::
   DepartureHoldSeconds` -> one Hold step, kind `departureHold`, BeatIndex INDEX_NONE, the last step of that mark's queue). Re-solved ONCE
   with the slower leg + the delay (the arrive-with re-time's pattern, nothing written).
3. The plan keeps up to `GArrivalPlanMarginSeconds` (0.05 s, capped by the leg's trim capacity) as an early arrival the bake's arrival
   control walks off - so a sim a few steps SLOWER than the plan still makes the pinned step.
4. **Last resort** - no stop can wait, or the re-plan is not allowed (an "Arrive with" on the take: it owns the legs) or fails: the trim takes
   what it can (its whole capacity), only the rest is stood at contact (`WaitSec`), **amber over `GArrivalOnTimeSeconds` (0.06 s)**.

The departure stop (`FindDepartureStop`, MY reading of "the attacker's previous stop (START or a STOP mark)"): walking back from the mark
before the contact mark, the first START (unless the take starts moving) or STOP; PASS marks are walked over - unless one is an "Arrive with"
mark (a later departure would break its sync) - then none.

### The bake (`StartRouteBake` + `SimStep`)

- **Plan:** the approach block above (the old "slow down, then wait" block replaced); log `PAIR APPROACH`.
- **Run-time departure hold** (`BeginPairDepartureHold`, `TheatreFight::DepartureHoldSteps`): as the attacker LEAVES its departure stop (end
  of its queue, or step 0 for a bare START, or a STOP with nothing to play), the final plan from there predicts its ready step; the part of it
  earlier than the target that the last leg's trim cannot absorb is stood THERE. Log `PAIR DEPARTURE`.
- **Arrival control** (`ApplyPairArrivalTrim`, `TheatreFight::PlanArrivalTrim`), every step of the WALKED last leg: from the path distance
  and the steps left to the target arrival step, the cruise that lands on time, `v = a (T - sqrt(T^2 - 2d/a))` (cruise then the stop ramp
  at the gait's stop decel, the driver's own ramp), clamped to [80 % of the walk cruise, the leg's planned cruise], never dropping faster than
  the stop decel per step. Overrides `UTheatreNavDriverComponent::MaxSpeedCmS` (the per-drive top speed the run-up already drives); the
  approach shaping's stop ramp still ends the leg ON the mark. **No nav-driver change was needed.** Logs `PAIR TRIM`.
- **Target:** ready `GArrivalTargetMarginSteps` (2) before the victim's play step P; arrive the beat's offset + the planned turn before that.
- **The clip, option chosen: Montage_Play ON step P with the montage's own blend-in from the walk-in** (MY call). Clip time 0 stays on P
  (contact in sync by construction), the root is never driven by a frozen pose, and no new paused-montage machinery is needed: the stop ramp
  ends the walk at rest on the mark, the standing-takedown clip starts from standing, and its blend-in (logged on the START line) covers the
  last of the stop. The rejected option - play slightly before P with root motion suppressed until P - needs the montage held at position 0
  while the driver still moves the root (a frozen pose sliding the last 2-10 cm) and a second owner for the root during the walk-in.
- **The attacker's clip starts on P even mid-glide** (it used to abort "still gliding"): the start correction (<= 10 cm / 10 deg) takes the
  last cm. The victim keeps its glide deferral.
- **Finalize:** `PAIR ARRIVAL` (below), plus a warning with seconds when the attacker stood more than 0.06 s on its mark besides the turn.
- **Out of date:** `GRoutePairCodeVersion` -> `route-pair/3 2026-10-25`. Every paired take recorded with /2 reads BAKE CODE CHANGED -
  **the victim too** (it carries the same `pair=` key, though its bake did not change). `GRouteCodeVersion` untouched.
- **Gate safety:** every new branch is keyed on an attacker entry in `R.PairPlays` (`BeginPairDepartureHold` / `ApplyPairArrivalTrim` loop over
  it and return at once; the trim block is guarded by `R.PairPlays.Num() > 0`; the mid-glide start needs an attacker). GenAnim and every
  unpaired Route take drive exactly as before.

### The preview (`TheatreRouteSolvePreview`)

Same rule (`PreviewPairApproach` -> `PlanApproach`), one re-plan (slower leg + departure delay), skipped when the take is synced. The card
numbers are the approach plan's (made on the solve before the re-plan); "late" is judged on the solve shown. Log `pair: <m>/<b> approach: ...`.

**New optional fields on the ATTACKER's `marks[].beats[].pair`** (additive; the tray parses `departure_delay_seconds` already, see the tray
section above):
- `departure_delay_seconds`: number (0 = none), null when unknown (no victim numbers / not timed).
- `departure_mark`: the mark name it leaves later, null when none. (MY addition, for the card's words.)
- `departure_elastic`: bool, true when the delay is stood in that mark's elastic idle (the card should then say "waits N s longer in its idle",
  not "leaves N s later"). (MY addition.)
- `wait_seconds` now means the **last-resort stand at contact**: 0 normally.
- `message` (ok): e.g. "trailer_1 leaves its start (m001) 0.13 s later, arrives as the takedown starts." / "... waits 0.13 s longer in its idle
  at m003, ..." / with a turn "..., turns 35 deg, arrives as the takedown starts."; amber: "trailer_1 stands 0.40 s on its mark before the
  takedown (<why no stop can wait>): give paler_1 less before the takedown, or start trailer_1 farther away - <plan>".

### MY calls (two-way unless marked)

1. **Clip start ON P with the montage's blend-in** (above).
2. **Departure stop = the nearest START / STOP before the contact mark, walking over PASS marks**; an "Arrive with" PASS in between = none.
3. **A synced attacker take gets no re-plan** (neither slow-down nor delay) in BOTH preview and bake - the preview's old rule. The bake used to
   skip the slow-down only when the CONTACT mark itself was synced; now the two agree.
4. **Trim floor 80 % of the walk cruise, walk legs only** (a run / sprint keeps its forced cycle; running at walk speed would read as a
   slow-motion run). Authored-time walk legs ARE trimmed (the trim lands the planned arrival; it never moves what the plan promises).
5. **Plan margin 0.05 s** (capped by the trim capacity), **bake target P - 2 steps**, **on-time limit 0.06 s** (a stand up to it is invisible
   under the blend-in; above it: amber in the preview, a warning in the bake).
6. **Run-time departure hold only for what the trim cannot take** (`DepartureHoldSteps` = early steps - trim capacity steps): the trim is
   spent first, so a departure hold appears only when the early is too big for the walk to absorb. It cannot foresee a gap that arises
   DURING the walk (nothing can, before departure) - that residue is the trim's, then the last-resort stand.
7. **Turns stay.** A turn onto the derived yaw (>= 1 deg) is still a standing turn on the mark before the clip; on sh003 it was 0.
8. **A departure delay is not amber** (it is "waiting for the moment" far from the victim); only a stand at contact is.

### Tests (C++ unbuilt)

- `Theatre.Fight.Approach.*` rewritten for the new rule: `SlowsFirst`, `ThenLeavesLater` (no stand at contact; the slack is all accounted
  for), `ElasticIdleFirst`, `LastResortStandsAtContact`, `NoReplan`, `Late`, `LeavesLaterWhenItCannotSlow`, `StandIsAmberOnlyOverTheOnTimeLimit`,
  `FloorRow` (kept).
- New `Theatre.Fight.Departure.FindStop`, `Theatre.Fight.Departure.RunTimeHold`, `Theatre.Fight.Trim.ArrivalControl` (T(v) round trip, rate
  limit, floor, cannot-make-it, never above the leg).
- New file `Tests/TheatreFightApproachTest.cpp`: `Theatre.Route.Timing.DepartureHold` (hold sum, offsets untouched, one Hold step, 0 = old
  steps), `Theatre.Fight.Approach.DepartureFromPlan` (`DepartureMarksFromPlan`, `ApplyDepartureDelay`, `DescribeDeparture`).
- theatre_py: nothing changed, nothing run for this slice.

### Log lines to grep (LogTheatreGenAnimBake) and what sh003 should read

- `  PAIR APPROACH m002/b003: arrive 2.830s + turn 0.000s = ready 2.830s | victim clip start 3.014s | leg: the leg is already at the slowest
  allowed pace | departure: leaves its start (m001) 0.13 s later | trim 0.050s of <C>s ... | stand at contact 0.000s` (slack 0.184 = 0.134
  delay + 0.05 margin, if START is trailer_1's previous stop).
- t=0: `mark m001 beat departureHold (departureHold): hold 0.134s at yaw ...`.
- `    t=0.13xs PAIR DEPARTURE m001: leaving on step ~10 (planned t=0.134s, +0.0 frames) - from here the plan is ready on step ~213 vs the
  target step 215 (2 before paler_1's play step 217); the last leg's trim takes up to N step(s) -> no hold`. If the 0.37 s gap comes from
  START (the leave frames off plan), this line shows it and may hold.
- `    t=..s PAIR TRIM m002/b003: arrival control on the last leg - .. cm left, target arrival step ~215 -> cruise .. cm/s (leg .., floor ..)`.
- `PINNED HOLD - ready at step ~212-215 ...: holds a few step(s)` (the glide + the 2-step margin, NOT 40), `PAIRED CLIP START ... record step 217`.
- `  PAIR ARRIVAL m002/b003: arrived step ~215 vs target 215 (+0) | planned arrival t=.. | trimmed N step(s) ..., slowest .. cm/s (..% of the
  leg's ..; floor .., M step(s) at it) | departure from m001: planned delay 0.134s, left t=0.13xs ..., run-time hold 0 step(s) | clip step 217 -
  stood 0-4 step(s) on the mark besides the 0-step turn`. **If the walk itself is 0.37 s early and the leg is short, the trim may hit its floor
  (`M step(s) at it` > 0) and the residue shows as `LAST RESORT: OVER the on-time limit` + a warning with seconds** - then the gap's source
  needs finding (grep `leg 1:` and `mark m001: LEFT` against the plan).
- Preview (`Theatre.Route.PreviewSolve`): `pair: m002/b003 approach: slack 0.184 s | ... | leaves its start (m001) 0.13 s later | trim 0.050 s of
  .. s | wait at contact 0.000 s`; `      PAIR attacker ... wait 0.000s, departure delay 0.134s at m001, ...`.

### Not verifiable without a compile / run

APIs read in headers: `UTheatreNavDriverComponent::{MaxSpeedCmS, GetGroundSpeedCmS, GetGaitStopDecelCmS2, IsSettlingOntoMark,
GetApproachStopPoint, BeginStandingAction, IsPerformingStandingAction}`, `FTheatreNavAction::HoldSeconds`, `TheatreGenAnimSolver::{FSolveResult,
FLegResult::{RoundedLengthCm, StartSpeedCmS, TravelSecondsSolved, CruiseCmS, GaitIndex, bAuthoredTravel}, FMarkResult::DepartureTimeSec,
FGaitTable::ParseGaitName, SolveTrapezoidTimeSec}`, `TheatreRouteTiming::MarkAbsorbsSlack`. Not run: whether the integrator tracks a
lowered `MaxSpeedCmS` without a visible jerk (rate-limited to the stop decel per step), the montage's real blend-in length on the attacker
clip, a mid-glide start's distance, and where the 0.37 s gap actually comes from. Brace / paren balance checked on every edited file.

### For the tray owner (not edited here)

`departure_delay_seconds` (already parsed) and the new `departure_mark` / `departure_elastic`; for an elastic departure the preview's
`message` says "waits N s longer in its idle at <mark>" - "leaves N s later" would be the wrong words there. `wait_seconds` is now the last-resort stand (0 normally); the tray's "long wait" wording keyed on 1 s is
stale - the preview's status (amber) is the rule now (over 0.06 s).

---

## As built (tray round 2) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds and re-shoots)

From the main agent's screenshot review of the round above (shots of the Cast tab, paler_1 - the one-mark victim - and trailer_1 - the
attacker, cor sc_02 sh003). The lead (2026-10-25, verbatim, carried over): *"the current mark + beat cards are leaking ALL over the place,
and in some cases, if i have one beat on, but it's a long-ish beat, i never get a scroll bar, and i can't literally go down in the card"* and
*"sometimes i see the drop down box exeeding the card's drawing area. i feel our messages there are too verbose."* Everything not quoted is
MINE. Backups: `scratchpad\wave11_base\tray\` (relative paths kept). theatre_py, the simulation / bake / preview code untouched.

### Defects, before -> after

| # | Before | After |
|---|---|---|
| 1a | The card header held name, "arrive 3.5s" and the location; the late / off-the-spot / takedown status sat in the scroll area, below the fold (trailer_1's m002: under "Pass by / Arrive by", "End", "Arrive with"). | ONE headline line under the mark name, bound: `arrive 3.5s · late 0.4 s` (red), `· stands 0.4 s at contact` / `· late 0.4 s` of an "Arrive with" / a close approach (amber), else `· takedown at 4.0s: <clip>` (victim), `· takedown: <clip>` (attacker), `· with Manny1`, `· leads Bro_1`. Every full sentence (the preview's, the sync's + basis, the clearance's) is its tooltip. Pure: `TheatreBlockingPair::CardHeadline` (+ `ShortPreviewStatus`, `ParseLateSeconds`, `DepartureWords`). The location moved into the select button's tooltip. |
| 1b | "+ Beat" and "Pass by / Arrive by" large pills, "End: stop" a large pill, then an "Arrive with: (on its own)" block with its status line and the leader note (3-4 rows). | ONE wrapping row of small pills: `+ Beat`, the traversal pill, `End: stop`, `Arrive with...` (unset) / `Arrive with Manny1 at m004`, then the short sync status and "leads Bro_1" as words (`AddSyncItems`, replacing `MakeSyncBlock`). |
| 1c | The takedown block was inside the paired beat's row, the LAST beat, under everything; "Attack from" and Place / Re-place at the bottom of that block. | A "TAKEDOWN" / "ATTACK" block FIRST in the scroll area (before the traversal verdict and "BEATS (n)"); its first rows are "Attack from: front / behind / left / right" and `[Re-place]` + why it is greyed; then the short lines, problems, "not recordable yet", `Change tie...` / `Change takedown...`. The paired beat keeps its place (last) in the beat list as one line (kind, name, Delete, its short title). |
| 1d | Tray fixed at 340 slate units (`ExpandedHeight`); a card's scroll area showed 2-3 lines. | Default **460** and **resizable**: a grip (8 units, a centred bar, resize cursor) on the tray's top edge. The dock registers the panel self-sizing (`PanelSize 0`, `FTheatreBlockingMode::MountWidgets`), so the tray owns its height - no dock change. Clamp: 240 .. (window height - 260). Remembered for the session and in `EditorPerProjectUserSettings` `[Theatre.Blocking.Tray] ExpandedHeight` on release. |
| 2 | paler_1 (START + idle + takedown, one mark) read "Add a second mark to see a predicted path." and "arrive -": `UTheatreRouteEditService::SchedulePreview` (Theatre module) refused every take with fewer than two marks before asking the preview. | `SchedulePreview` lets the standing take through - the preview's own rule (`TheatreRouteSolvePreview::IsStandingPairTake`: one mark whose LAST beat is `paired`); every other one-mark take keeps the message. Same one-line gate fix in `UTheatreRouteGroupService`'s `RgsPreviewable` (the Cast view's per-member previews; the victim leads the attacker, so it must preview). The headline then reads `arrive 0.0s · takedown at 4.0s: <clip>` (arrive + the paired beat's offset). |
| 3 | trailer_1 0.36 s late (Record refused) but the header said "arrive 3.5s"; "predicted 8.8s" in the route bar. | Headline `arrive 3.5s · late 0.4 s` in red (the preview's late sentence parsed - the preview carries no late number of its own; the words are pinned by the test). "predicted 8.8s" is `predicted_total_seconds` = `Solved.Marks.Last().DepartureTimeSec` (TheatreRouteSolvePreview) - the END of the last mark's beats (arrive 3.5 + the attack clip), not stale; relabelled `ends 8.8s` with a tooltip saying so. |
| 4 | Cast tab: "CAST", "TIES", a wrapped sentence per tie set, "No ties: ...", the Together header with the tie text three more times and a separate controls line - ONE lane visible. | "CAST" + `TIES (n)` (a collapse toggle, chevron) + one CHIP per tie on ONE wrapping line; "untied: n", "reading...", "ties unknown: n" as small words (sentences in tooltips). Together header: name + Leader + Sync + Spacing + `+ Row` on ONE wrapping line ("Moves together while selected" moved into `+ Row`'s tooltip), then ONE notes line. Cell / lane height 58 -> 50. |
| 5 | Verbose lines (below). | Short words, the sentence in the tooltip (below). |
| 6 | `departure_delay_seconds` read as "leaves N s later" always; `wait_seconds` shown as "waits N s"; amber wait = "long wait N s" (the card's own 1 s rule). | Parsed `departure_mark`, `departure_elastic`; timing line `arrive 2.8 s, leaves 0.1 s later` / `waits 0.3 s longer in its idle` (tooltip: `leaves m001 0.13 s later, so it arrives as the takedown starts`); `wait_seconds` >= 0.05 = `stands 0.4 s at contact`. Amber / red come ONLY from the preview's `status`; "long wait" is gone. |

### Wording, before -> after (card / Cast text; the "before" is now the tooltip unless noted)

| Where | Before | After |
|---|---|---|
| Ties row | "paler_1 leads Bro_1 - arrive with (1 mark) (names paler_1's other take); trailer_1 attacks paler_1 - takedown (Right knee to the ribs and left hook)" | chips `paler_1 → Bro_1 · with` [amber warning glyph] and `trailer_1 → paler_1 · takedown`; each chip's tooltip = its clause + what the glyph means + what a click does (`TheatreBlockingTies::TieChips`) |
| Together header | "Together: ..." + "Already tied: <the whole tie text>" + "paler_1 is already in trailer_1's takedown - rows can still be added" + "trailer_1 already attacks paler_1 - rows can still be added" | ONE line: `already tied - rows can still be added` / `already tied` / amber `+ Row will tie paler_1 to scaler_1` (`TogetherSummary`) |
| Rows mismatch | "These pass-through marks are no longer a row - the characters have different numbers of them (paler_1 0, trailer_1 1); they move alone." | `rows: marks don't line up` (one note however many mismatches; `RowMismatchLine`); "The rows are in a different order..." -> `rows: out of order` |
| Group service notes | the refusal / note / "X has no Route take yet: open its tab and create one." / "X's marks could not be read: ..." | first clause <= 60 chars / `X: no Route take` / `X: marks unreadable` |
| Cast hints | "Tick two or more characters (or Shift-click them in the viewport) to direct them together. Click a name to open its marks." / "Tick to direct with the others - or click the name to open its marks." | `tick two or more to direct them together` / `paler_1 ticked - tick another to direct them together` / `tick to direct together` |
| Card location | "(-682, 504, 15) cm" line | the select button's tooltip |
| "Arrive with" pill, unset | "Arrive with: (on its own)" (large) | `Arrive with...` (small) |
| Obstacle pick | "Picking the obstacle for m003: click it in the viewport (Esc cancels)." | `click the obstacle (Esc cancels)` |
| Take INVALID banner | "INVALID - this take won't bake until fixed: <reason>" | `INVALID: <reason, first clause, <= 80>` |
| Route bar | "predicted 8.8s", "Adding marks: click in the viewport to place the next one (Esc stops)" | `ends 8.8s`, `adding marks: click the viewport (Esc stops)` (one tooltip explains both) |
| Place greyed reason | "Place attacker: waiting for the takedown's prediction" on its own line under the actions | the reason alone (<= 30) beside the `Re-place` / `Place attacker` button |
| Attacker timing | "arrive 3.2 s, waits 1.4 s, leaves 0.4 s later" + "long wait 1.4 s" | `arrive 3.2 s, leaves 0.4 s later` / `..., waits 0.3 s longer in its idle` / `..., stands 0.4 s at contact` |

### MY calls

1. **Takedown block above the beats, the beat row kept in place** (deviates from a literal "first among the beats"): the list reads top to bottom in play order and the takedown must be the last beat (PAIR_NOT_LAST); moving its row would misstate the order. The block is the takedown's; the row is one line.
2. **"stands N s at contact"** for `wait_seconds` (the brief's example said "waits 0.2 s"): "waits" now means the elastic idle at the departure stop (not amber); one word for two different things would mislead.
3. **One arrow glyph (U+2192) for both tie kinds**, the kind word ("with" / "takedown") telling them apart - not a solid / dashed pair whose dashed arrow (U+21E2) may not be in the engine's default font. The warning glyph is the plugin's own `Theatre.Icons.AlertTriangle` (SVG), not a font character. U+00B7 separates.
4. **Default 460, min 240, max window - 260, persisted** in EditorPerProjectUserSettings.
5. **Cast cell / lane height 58 -> 50** (three small lines still fit), so five lanes fit the default tray with the Together header open.
6. **Headline priority**: red > amber; within a tone takedown problems, the takedown's prediction, "Arrive with", other warnings. Neutral fact: victim's takedown start, attacker's takedown, "with ...", "leads ...". An untied attack beat is amber ("attack: not tied yet").
7. **Late parsed from the preview's sentence** (`ParseLateSeconds`: " gets there N s after ... takedown starts") - the preview has no late field and its code is not mine. A changed sentence falls back to the shortened message (still red). A `late_seconds` field from the preview would be the cleaner contract.
8. **Theatre-module edits** (`TheatreRouteEdit.cpp` `SchedulePreview`, `TheatreRouteGroup.cpp` `RgsPreviewable`, one condition each): defect 2's "needs two marks" lives there, not in the tray; neither file is on the do-not-touch list. Backed up.
9. **Ties collapsed state**: session-only static, open by default.

### Tests (pure, unbuilt)

- `Theatre.Route.Edit.PairCardText`: departure parse (mark, elastic, null), `DepartureWords` short / long / elastic / under 0.05 s, the attacker timing line (leaves later; stands at contact), the amber stand worded by the preview's status (no "long wait"), an ok status with a small stand says nothing, `ParseLateSeconds` (the lead's sentence, other sentences, a garbled number), `ShortPreviewStatus` late = "late 0.4 s" red; `CardHeadline`: nothing, late attacker (red, tooltip), predicting (takedown named, neutral), stale "~", red beats amber, amber stand, the victim's "takedown at 4.0s: ...", met sync, a warning (shortened, amber, tooltip), the leader side. The old "long wait" assertion is replaced.
- `Theatre.Blocking.Ties.Wording`: `TieChips` (the lead's sh003 row: arrive-with chip with the other-take glyph and its tooltip, the takedown chip and its clause; a star; a bad index), `TogetherSummary` (tied with a takedown, not tied = amber, tied plain, one selected), `RowMismatchLine`.
- `Theatre.Blocking.Tray.Layout` unchanged (still valid).

### Not verifiable without a compile / run

Brace / paren / bracket balance checked on every edited file. Read in headers: `FGeometry::GetAccumulatedLayoutTransform`, `FGeometry::ToPaintGeometry(size, FSlateLayoutTransform)`, `SWindow::GetSizeInScreen`, `FSlateApplication::FindWidgetWindow(TSharedRef<const SWidget>)`, `FJsonObject::TryGetBoolField(FStringView, bool&)`. Not run: that the grip's capture / drag feels right and the dock grows upward with the tray; that `ETextOverflowPolicy::Ellipsis` elides the headline inside the select button (it relies on the button passing its allotted width down); that U+2192 / U+00B7 render in the default font (literal UTF-8 in `TEXT()` already compiles elsewhere in the plugin); that the Python handler behind `querylib.preview_route_take_solve` accepts a one-mark take (the brief says the preview runs and answers `standing_take`); that `GEditorPerProjectIni` is set in Theatre.exe (if empty the height is simply not persisted). Screens to re-shoot: the same three (Cast tab with paler_1 + trailer_1 ticked; paler_1; trailer_1), plus a drag of the grip.

---

## As built (arrive facing + proposal victim) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

Backups of every edited file: `scratchpad\wave11_base\approach\` (relative paths kept; theatre_py under `theatre_py\`). No new lead quote;
every call not quoted is MINE and says so.

**The evidence it answers** (sh003, victim paler_1 rt_c6002f2e, attacker trailer_1 rt_504489d0): `PAIR APPROACH ... arrive 3.525s + turn
0.852s = ready 4.377s` and `PAIR ARRIVAL ... stood 5 step(s) (0.069s) on the mark besides the 61-step turn - LAST RESORT: OVER the on-time
limit`. The lead (2026-10-25, verbatim): *"is this the pause trailer_1 takes before throwing the punch? because that's definitely not
acceptable. since we have the pose info and everything, we should theoretically be able to blend to the correct pose faster than stand about
a bit and then punch."*

### Task 1 - arrive facing the derived yaw (the implicit approach point)

ONE pure rule for preview and bake: `TheatreFightPairs::MakeContactApproach` (timing marks + solver marks -> `TheatreGenAnimSolveWorld::
FLegApproach`). The attacker's contact mark I is walked into through an implicit point `TheatreFight::ApproachPointFor(mark I, derived yaw,
ApproachDistanceCm(straight from mark I-1))` - behind the mark, opposite the yaw. The derived yaw is the victim's PLAN in the preview and its
RECORDING in the bake (the same `FBeatInput::PairTargetYawDeg` that AimAttackerFromRecording already writes). Never a mark: the route file,
the tray and the record rows are unchanged; the director never sees it.

The stitch (`StitchRouteWithTraversals`, pure, injected path queries): previous mark -> via (navmesh query), then via -> mark must be ONE
straight walkable segment (a second query that returns exactly two points). Not used - the leg pathed exactly as before, the reason in
`FLegApproachOutcome::WhyNot` - when the navmesh moves the via more than 10 cm, the straight bends, the walk would turn more than 135 deg at
the via (doubling back past the mark), or the leg is not a plain navmesh walk (traversal / landing / straight walk on a top). The via is an
ordinary interior vertex, so the corner rounding fillets it (clamped to half of each adjacent segment: at least half the approach distance is
walked dead straight on the derived heading before the stop). The timing plan's arrival heading (last segment into the mark) is then the
derived yaw, `PairTurnDeg` falls under `GTurnSkipDeg`, no Turn step is played, and the turn's time goes to the departure delay like any slack.

Plumbing (additive; empty = byte-identical): `FLegApproach` / `FLegApproachOutcome`, `FTraversalStitch::Approaches`,
`FWorldSolveOutput::Approaches`, a defaulted trailing `Approaches` parameter on `StitchRouteWithTraversals` / `StitchOnBuiltNavmesh` /
`SolveOnBuiltNavmesh` (non-empty takes the traversal stitch, identical to the plain stitch on every other leg), `FRouteSolveRequest::
Approaches` (carried by every re-plan copy, the arrive-with re-time, and the bake's determinism re-run via `FTheatreGenAnimBakeRun::
RouteApproaches`).

The on-time stand: `TheatreFight::ArrivalOnTimeSteps(Dt)` = the 2-step target margin the arrival control aims early ON PURPOSE + floor(0.06 s
/ Dt) = 6 steps at 72 Hz; `IsArrivalStandOnTime`. sh003's 5 steps are on time. The preview's `WaitSec` (the plan has no margin) keeps 0.06 s.

A turn of >= 20 deg still left on the mark (`GArrivalTurnWarnDeg`): amber on the card ("<attacker> still turns N deg on its mark before the
takedown (<why the walk-in could not line it up>) - <plan>"), a take warning and `- OVER the turn limit (amber)` in the bake.

`GRoutePairCodeVersion` -> `route-pair/4 2026-10-25` (the attacker's path changes). Every paired take recorded with /3 - the victim too -
reads BAKE CODE CHANGED. `GRouteCodeVersion` untouched; GenAnim and unpaired Route takes never build an approach (gate a0384c7a holds by
construction: nothing passes `Approaches` for them, and the plain stitch is chosen exactly as before).

### Task 2 - proposal previews see a proposed victim

theatre_py (`querylib/_route_solve_preview.py`, `animlib/_blocking_proposal.py`): `solve_marks(..., pair_context=None)`. In a proposal,
`preview()` passes `{"victim": pair_victim, "followers": ...}`: an attacker whose victim take is a take of the SAME proposal is timed against
the victim's ghost (its proposed marks, solved first - doc 94 K8's pattern, sharing `preview()`'s `rows` cache and loop guard); a victim's
partner is the proposal's tied attacker, then disk attackers the proposal does not touch. Every attacker - ghost or disk victim - now takes
its missing kind / direction / entry / variant from the VICTIM's beat (`_victim_intent`): a raw attacker row carries none (doc 95 2.2), which
is what produced the broken sentence. Still missing anywhere = `leader_unavailable` "<victim>'s takedown does not say its side, entry".
C++ `SelectPair` now names missing fields ("the takedown does not say its side, entry (stand / walk / run) (an attacker reads them off its
victim's takedown), so no clip can be picked from the clip catalogue ...") instead of "no  from  () is listed".

Skill `choreograph-multi-character` step 7: the timing is exact inside a proposal; the 150 cm/s estimate rule and the "not tied ... yet"
caveat are gone; "early" now reads departure delay / never stands; an amber turn is reported, never fixed by moving the mark. No tool
docstring changed: `theatre_tools.json` NOT regenerated (still 232 tools).

New optional field on the ATTACKER's `marks[].beats[].pair` (additive): `approach`: `{used, via: [x, y, z] | null, distance_cm | null,
corner_deg | null, turn_deg, why_not | null}`.

### MY calls (two-way unless marked)

1. **Approach point, not orientation blending.** The driver faces its velocity on purpose; facing away from it reads to motion matching as a
   strafe (a side-step into the takedown). Turning WHILE walking (at the via's fillet, under the driver's 500 deg/s velocity chase) is the
   motion a person makes.
2. **Distance = half the leg's straight, clamped 60..100 cm** (inside the main agent's 60-120): a short leg is not made to detour far.
3. **Snap limit 10 cm, corner limit 135 deg** at the via; beyond = today's path with the reason logged (a doubled-back walk would read worse
   than the turn it replaces).
4. **Always tried when the attacker has a derived yaw** (no "is the natural turn big enough" pre-gate): an already-aligned approach is a
   straight line through the via, or is refused by the corner rule and keeps today's path - one rule, no threshold.
5. **Residual turn amber at 20 deg**; residual turns of 1..20 deg stay a short standing turn (<= 0.17 s at 120 deg/s); under 1 deg goes to the
   start correction as before.
6. **On-time stand = 2 margin steps + floor(0.06 s / dt)**, judged in whole steps.
7. **Files outside the brief's list (flagged):** `TheatreGenAnimSolveWorld.h/.cpp` and `TheatreRouteTraversal.h/.cpp` - the approach has to
   live in the path stitch, which is there; every addition is a defaulted trailing parameter or an empty array. Neither is on the
   DO-NOT-TOUCH list.
8. **Victim followers in a proposal: the proposal's ties first, then disk attackers not in the proposal**; the C++ shows the first.
9. **Python `_pair_catalogue.select`'s sentence not changed** (not my file; it only ever sees a victim's full intent).

### Tests

- C++ (unbuilt): new `Theatre.Fight.Facing.{ApproachMath, OnTimeStand, MakeContactApproach, Stitch}` in `Tests/TheatreFightApproachTest.cpp`
  (the stitch test drives `StitchRouteWithTraversals` with injected straight-line queries: used, final segment heading +Y, a 108.4 deg corner;
  refused for a 20 cm snap, a bent straight, a 180 deg double-back; no approach = the plain points). `Theatre.Fight.Catalogue.SelectMirrorsPython`
  extended (missing fields are named). Brace / paren / bracket balance 0 on every edited C++ file.
- theatre_py (Python313): `tests/test_route_solve_preview_pairs.py` +6 (proposal attacker vs proposed victim, its unsolvable victim, proposal
  victim sees its attacker, a disk raw attacker takes the intent, no intent anywhere names it, `_victim_intent`).

### Log lines to grep

- Preview (`LogTheatreRoutePreview`): `pair: m002 approach point: walks in through (x, y) - N cm behind the contact spot on its takedown
  facing, a D deg turn there (navmesh snap S cm)` (or `... not used: <why>; it turns on the mark as before`), then the usual `pair: m002/b003
  approach: ...`.
- Bake (`LogTheatreGenAnimBake`): `PAIR APPROACH m002/b003: arrive A + turn 0.000s = ready ...`; `PAIR APPROACH POINT m002/b003: walks in
  through ... | turn left on the mark +0.0 deg (0.000s)`; `PAIR ARRIVAL ...: stood 0-4 step(s) (...) on the mark besides the 0-step turn (on
  time up to 6: the 2-step margin + 0.06s)` with no LAST RESORT; `PAIR m002/b003 ATTACKER: clip play step P vs paler_1's recorded play step P
  (+0) | correction < 2 cm / < 2 deg`.

### Not verifiable without a compile / run

APIs read in headers: `FMath::Acos(double)` (GenericPlatformMath.h), `FVector::Dist2D / GetSafeNormal2D`, `FVector2D::Size`,
`TArray::FindByPredicate` (const), `FJsonObject::SetField / SetArrayField / SetObjectField`. Not run: how the via's corner fillet and the
driver's curvature cap shape the real walk-in (the planned arrival heading is the straight's; a live heading more than 10 deg off would make
the start correction refuse - not expected over a >= 50 cm straight; watch the `PAIR START CORRECTION` deg); how much longer the detour makes
the walk (taken from the slack before the departure delay - a tight take can now read late where the turn used to fit; the late sentence
names the seconds); that a proposal's view takes carry the attacker beats' `pair` rows with `leader_take_id` equal to the victim's `take_id`
in the same replay (read from `pair_view` + `_diff_children`, not run against a live proposal).

## Lead rulings 2026-10-25 (evening), verbatim
- "keep the 80% walk; the 115 deg turn is acceptable." - the attacker's arrival trim may slow a walk leg to 80% of the walk cruise
  (GArrivalTrimFloorFrac 0.8; supersedes "never slower than a natural walk" for this trim only), and the arrive-facing approach point's
  walking turn (115 deg on sh003) is accepted.
- Earlier the same evening, on the visible wait before the punch: "is this the pause trailer_1 takes before throwing the punch? because
  that's definitely not acceptable. since we have the pose info and everything, we should theoretically be able to blend to the correct
  pose faster than stand about a bit and then punch." - superseded "Slow down, then wait" with: slow down, then leave later, arrive
  facing, never stand at the contact mark (As built: no wait at contact; arrive facing).

---

## As built (walking victim settles; recorded re-place) - 2026-10-26, unreal-engineer (written, NOT built or run; the lead builds)

Backups: `scratchpad\wave12_base\victim\` (relative paths kept; theatre_py under `theatre_py\`). No new lead quote; every call below
not quoted is MINE and says so.

**The evidence** (cor sc_02 sh004, victim paler_1 rt_b1e56eab, attacker trailer_1 rt_3d3b7573, log 2026-10-26 04:45): `PAIRED CLIP START
m002/b004 ... feet X=0.000 Y=-20.093 ... 20.09cm from the mark` and `mark m002 GOAL ... rest 20.09cm`; the tray's Re-place said "on the
spot (0.0 cm)" while Play / Record refused `PAIR_MARK_STALE ... 20.1 cm`.

### Root cause (NOT the paired step, NOT the glide deferral)

The victim's takedown mark m002 (0, 0, 15) is 20 cm OFF THE WALKABLE NAVMESH. The path query logged it right before the bake (and on every
preview of that take): `LogTheatreNavQuery: path: 2 waypoints over 5 polys, 680cm travelled for 700cm of separation, snap 0.0/20.0cm`
(START (0,-700) to m002: 700 cm apart, 680 cm walked - the END was snapped 20 cm onto the navmesh, to (0, -20)). The route's last driven
point (`Solved.DrivenPoints.Last()`) is that snapped point, and the bake's goal ramp + glide (`SimStep`: `Driver->SetApproachStop(Planned.Last(),
...)`; `UTheatreNavDriverComponent::TickSettleToStop`) settle onto IT, not onto the authored mark. They did, exactly: the per-step CSV
(`bake-20261026-101534.csv`) has the feet at Y=-24.33 on the dispatch step 330 ("dispatched 4.69cm out" - out from the snapped goal, not
the mark), gliding forward at a falling speed to Y=-20.0927 on step 352 and standing there (speed 0) through the idle and the clip start
(step 424). The glide ran, ran forward, and ended inside its 0.1 cm done radius. Every other STOP / GOAL in that run settles to ~0.1 cm
because its mark is ON the navmesh (snap 0.0 cm). Any STOP on an off-navmesh mark rests the same distance off: the paired step and the C4a
hold / glide deferral are innocent (the hold began after the glide; the clip started 0 steps after dispatch because nothing was gliding).

Why it bit only now: every earlier victim stood on START (one-mark take, no navmesh, no solve - the mark IS the stand point), and an unpaired
STOP 20 cm off its mark is visible to nobody. A takedown makes the stand point load-bearing: the preview derived the attacker's spot from the
BARE MARK (`TheatreRouteSolvePreview` PairJson, `Victim.FeetCm = SM.LocationUE`), the attacker's bake from the RECORDING.

### What I did NOT do, and why (a decision for the lead)

The brief asked for the victim to settle onto its mark "exactly like any STOP (rest ~0.1 cm)" so that "20 cm must become ~0". Here those two
halves disagree: like any STOP it already rests 0.1 cm from where its route ends; ~0 from the AUTHORED mark means walking 20 cm off the
navmesh. Not built (MY call, held for the lead): what makes those 20 cm unwalkable is unknown (an obstacle or a ledge edge inside the 34 cm
agent-radius erosion), walking into it can clip the character into geometry in the recorded animation with nothing reporting it, it needs a
solver change (the plan's leg would be 20 cm shorter than the walk), and it would change unpaired takes unless special-cased. Options:
(a) as built below - the takedown happens where the victim can stand, the attacker follows, and the take says why (amber + a take warning);
(b) refuse a takedown whose mark is off the floor by more than N cm until the director moves it; (c) an off-navmesh final walk for a victim's
contact mark only (bumps route-pair). My recommendation: (a), plus (b) if the lead wants the mark to mean the exact spot.

### The fix (as built)

1. **One stand point for preview and bake** - `TheatreFightPairs::VictimPlannedStandPoint(mark, Solved.DrivenPoints, bIsLastMark)`: on the
   take's last mark (where the takedown always is, PAIR_NOT_LAST) the route's END in XY with the mark's Z; else / no route points the mark
   (the standing take's one driven point IS the mark, so standing victims are unchanged). The victim's preview `derived_attacker` (plan basis)
   now uses it, so a Re-place before the victim is recorded already puts the attacker where the bake will aim (0.1 cm settle apart).
2. **Re-place agrees with the bake** - `TheatreRouteSolvePreview` `ApplyVictimRecordingToAttackers` (before the timing parse, as the bake
   writes `leader_derived_attacker` before its own): for every ATTACKER pair object, `TheatreFightPairs::ChooseDerivedBasis` picks (1) the
   victim's KEPT Play simulation that still plays (`UTheatreGenAnimBaker::GetKeptPairClipStart`, BuildKeptSyncBasis's rule - what a Play batch
   hands the attacker's bake), else (2) its playing recording when the bake would aim at it (AimAttackerFromRecording's rule mirrored: a source
   is set and a "record" source is FRESH), else (3) the plan. Recorded: the catalogue entry is resolved from the attacker's intent exactly as
   the bake does, `leader_derived_attacker` = `AttackerPoseFromVictim(recorded pose, offset)`, `leader_clip_start_seconds` = the recorded clip
   start (MY call: the start too, so the approach plan and the late check match the bake's), `leader_unavailable` cleared. The turn yaw, the
   approach point and the approach plan all follow, as in the bake. A STALE recording falls back to the plan with the reason logged (the bake
   refuses it: record the victim first).
3. **Labelled** - additive fields on every paired beat's `pair`: `derived_basis` `"recorded" | "plan"` (null without a spot) and `derived_from`
   `"kept" | "record" | "sync_basis" | "plan"` (MY addition). The preview's PAIR_MARK_STALE message ends `(spot from paler_1's recording|plan)`.
   The victim's own row is always plan (its card is not what Re-place reads). Thresholds unchanged: the preview refuses over 2 cm, the bake
   over 10 cm (2..10 = warning + start correction) - they now measure against the SAME spot, so they cannot disagree about where it is.
4. **Said plainly** - a victim whose stand point is more than 2 cm (`GPairMarkStaleCm`) from its mark: amber on its preview ("paler_1's
   takedown mark m002 is 20 cm off the walkable floor: paler_1 stops 20 cm short of it and takes the takedown there (the attacker's spot
   follows). Move the mark onto the floor to take it on the mark.") and the same sentence as a bake take warning. The bake logs
   `PAIR m002/b004 stand point: ...` at BEGIN and both distances on `PAIRED CLIP START`.
5. **theatre_py** (`querylib/_route_solve_preview.py`): the attacker's payload carries `leader_recorded_clip_start_seconds / _pose / _from /
   _state` straight from get_route_take's `pair.leader` (`_recorded_fields`; None for proposal victims and when no recording plays), and
   `leader_proposed: true` for a victim that is a take of the open proposal (the C++ then never reads the file's recording or kept
   simulation for it: its proposed marks are the truth). The C++ chooses; Python decides nothing.

**TheatreEditor: no change needed.** The tray's Re-place / auto re-place read `derived_attacker` off the ATTACKER beat's preview pair
(`TheatreBlockingPairText::ParsePreview` -> `FPreview::DerivedLocation` -> `DecidePlace` / `ContactOffCm`), now the recorded spot when the
victim is recorded; unknown fields are ignored. One cosmetic side effect: `VictimFacingFromDerived` (the "nearest side" hint) recovers the
facing from the victim's MARK, not its stand point - up to ~8 deg off for a side takedown on a 20 cm-snapped mark; only the hint uses it.

**GRoutePairCodeVersion NOT bumped** (deviation from the brief, MY call): the brief's reason was "the victim's recorded pose changes" - it
does not; no bake path changed (the bake adds log lines and one take warning; warnings are not fingerprinted). A bump would mark every paired
take BAKE CODE CHANGED for nothing. If the lead picks option (c), THAT change bumps it. GRouteCodeVersion untouched; GenAnim and unpaired
Route takes never reach a new line (every addition is keyed on `R->PairPlays` or on a paired beat's `pair` object), so the gate (sh001
a0384c7a) holds by construction.

### Tests

- C++ (unbuilt): new `Tests/TheatreFightBasisTest.cpp` - `Theatre.Fight.Basis.Choose` (kept > FRESH record / sync_basis > plan; STALE / no
  source = plan with the reason), `Theatre.Fight.Basis.StandPoint` (route end on the last mark, the mark's Z; the mark otherwise / standing /
  on the floor), `Theatre.Fight.Basis.Sh004` (the lead's numbers: recording (0, -20.093) yaw 90 + offset 137.644 / 180 -> (0, 117.551); the
  old bare-mark basis 20 cm off; the new plan basis within 2 cm of the recording's spot). No settle-before-clip rule test: the settle was
  correct (root cause above).
- theatre_py (Python313): `tests/test_route_solve_preview_pairs.py` +4 (the recording rides through, None without one, complete numbers only,
  victim / raw rows default to None).

### Log lines the lead should see after re-recording on sh004 (mark left where it is)

- Victim bake: `  PAIR m002/b004 stand point: the route ends at X=0.000 Y=-20.0.., 20.0.cm from the mark - the mark is off the walkable
  floor ...`; `  warning: takedown mark m002 is 20 cm off the walkable floor: paler_1 stops 20 cm short ...`; `PAIRED CLIP START m002/b004
  (victim, ...): ... 20.09cm from the mark (0.0xcm from its stand point, the route's end 20.0xcm from the mark: the mark is off the walkable
  floor)`. Move m002 ~25 cm toward START and both read ~0.1 cm with no warning.
- Attacker preview (`Theatre.Route.PreviewSolve <trailer_1 take>`): `pair: m002/b00x derived from the victim's RECORDED takedown (record):
  clip start 5.88.... s, pose (0.000, -20.093, 15.000) yaw 90.000 -> attacker spot (0.000, 117.551, 15.000) yaw -90.000 ...`; the PAIR line
  `derived attacker (0.0, 117.6, 15.0) yaw -90.0 [basis recorded, from record]`. Re-place moves trailer_1's m002 from Y=137.6 to Y=117.55.
- Attacker bake: `PAIR AIM ...: ... target feet ... Y=117.551 ... | stored mark 0.0x cm from it`, no `PAIR_MARK_STALE`.
- Before the victim is recorded (plan basis): `pair: ... derived from the victim's PLAN (no recording of it is playing)` and a spot at
  Y ~117.6 (from the stand point), within 2 cm of what the recording will give.

### Not verifiable without a compile / run

APIs read in headers / existing call sites: `FJsonObject::{TryGetArrayField, TryGetStringField, TryGetNumberField, SetObjectField, SetField,
SetStringField, SetNumberField}`, `GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>()`, `FTheatreRoutePreviewKept::{bDiscarded, bPlaybackGo,
Timings}`, `FSimRun::Solve`, `TheatreRouteTiming::FBeatInput::{Name, Kind, PairRole, PairKind, PairDirection, PairEntry, PairVariant}`. Brace /
paren / bracket balance 0 on every edited C++ file. Not run: whether the tray re-requests the attacker's preview after a Play (so a KEPT
victim shows as basis recorded without an edit: the attacker's input hash moves on a victim RECORD, not on a Play), and what exactly makes
(0, 0) unwalkable on sh004.

---

## As built (get-up) - 2026-10-26, unreal-engineer (written, NOT built or run; the lead builds)

Lead ruling, verbatim: "go ahead, stays down as default." (on the main agent's offer: a choice on the victim's takedown, stays down / gets
up; stays down the default so existing recorded takedowns do not change; after the get-up the victim holds where it stood - doc 78 Q6, hold
+ card note). Every other decision below is MY call and says so. Backups: `scratchpad\wave14_getup\` (relative paths kept; theatre_py under
`theatre_py\`).

### The choice (theatre_py)

| Piece | Where |
|---|---|
| `theatre:route:beat:pairAfter` (Token) on the VICTIM's paired beat: `staysDown` or `getsUp`. Absent = `staysDown`. Additive, no schema bump. Victim intent, one owner: an attacker carrying it is refused as malformed, like pairDirection (MY call - the brief said validity; every other victim-intent field on an attacker is a shape refusal). A bad value is refused | `animlib/_route_take.py` (`A_BEAT_PAIR_AFTER`, `PAIR_AFTERS`, `_validate_pair`, `pair_view` -> `after`) |
| Writers: `add_route_beat` / `set_route_beat` (+ their proposal mirrors, automatic) take `pair_after`. The default is NEVER written: `staysDown` is a clear (`beat_values`), so a take is byte-identical to one that never had the field; `clear=["pair_after"]` too | `_route_beats.beat_values`, `add_route_beat.py`, `set_route_beat.py` |
| Validity: `PAIR_AFTER_NOT_RAGDOLL` - `getsUp` on a catalogue entry whose `victimEnds` is not `ragdoll`. Kept, never refused; the take is not bakeable until fixed. `PAIR_NO_CLIP` wins (no entry, nothing to judge) | `_route_pairs.resolve` |
| Hash: nothing added. The input hash is the generic beat-spec walk, so it moves only when `getsUp` is stored; every existing take, a stays-down take and the attacker hash exactly as before (tested both ways) | `_route_shot` (unchanged) |
| Read side: `pair.after` (stored: `getsUp` or null) and `pair.takedown.after` (`staysDown` / `getsUp`, the default spelled out; also on the attacker, its victim's). The preview payload's pair intent carries `after`; `_raw_rows` maps it back | `_route_pairs.row`, `querylib/_route_solve_preview.py` |
| Bake table: `paired` gains the `pair_after` field note | `_route_bakeable.py` |
| Agent: docstrings + skill `choreograph-multi-character`: `getsUp` ONLY when the user says the victim gets up; never by default; the time is not directable | `add_route_beat.py`, `set_route_beat.py`, SKILL.md |

### The bake (C++)

| Piece | Where |
|---|---|
| `FBeatInput::PairAfter` parsed from the pair intent (`takedown.after` nested, `after` flat) | `TheatreRouteTiming` (`ParseMarksJson`) |
| Pure: `TheatreFightPairs::IsGetsUp` (exact `getsUp`), `DecideVictimAfter(victimEnds, after)` -> StaysDown / GetsUp / NotRagdoll, `GetUpHoldsSettle` | `TheatreFightPairs` |
| StartRouteBake: `FRoutePairPlay::bGetsUp` (victim, ragdoll ending). getsUp on a non-ragdoll ending REFUSES the bake (mirrors PAIR_AFTER_NOT_RAGDOLL) | `TheatreGenAnimBaker.cpp` |
| Ragdoll start, getsUp only: `SetRagdollRules(Gasp, Doc71)` right before `StartRagdollAtTrigger` (latched there), restored right after. MY call: the SP2 spike's `getup=1` defaults are the configuration that PASSED 2026-10-12 (rest doc71 = the brief's "the proxy's rest rule exactly as the spike's default"; follow yaw = GASP's `Get_RagdollTargetOrientation`, because the chooser's pose channels are component-relative and the yaw decides the get-up). Doc 78 still records Q1 (the lead accepting that bytecode read) OPEN. A stays-down victim never calls it (Off / Doc71, C5 byte for byte) | `SimPairedStep` |
| EXIT (`SimPairGetUpStep`, every post-tick after the ragdoll started): on the step `TheatreRouteMontage::ShouldExitRagdollToGetUp` says (AT REST, or the proxy's 6 s settle cap - the spike's production rule), in the same post-actor tick, `ExitRagdollToGetUp`. ONE attempt: a refusal is a take warning and the ragdoll runs on (= stays down). The cap is a take warning too. The ABP root-motion mode rule (`EnsureMontageRootMotionExtracted`) as the spike | `SimPairGetUpStep` |
| PLAYS: the get-up montage's extracted root motion (the consumer's `Drain`) is applied with `ApplyLiveRootMotion` BEFORE the root is recorded - the spike's `live` consumer; the GetUp seam gets that velocity + a live ground trace | `SimSample`, `SimPairGetUpStep` |
| END: the montage instance gone -> `EndGetUp` (seam cleared, driver tick back as it was = off, released at the clip start). No driver hand-back, no ground snap (MY call, the spike's hold): the victim holds where the montage left it (doc 78 Q6). The END line logs the stage-ground gap under the feet | `SimPairGetUpStep` |
| Range: while a get-up is OWED (ragdoll started, not ended, not refused) the run does not settle, so the post-roll records the whole get-up (end = max(last + 5 s, get-up end + the 0.5 s settle), cap last + 15 s). At the cap: what fits is recorded + a take warning (`PAIR GETUP CUT OFF`). Outcome stays `complete` (MY call: the cutOff outcome means unreached marks / beats; every mark and beat was reached - the takedown is the last beat) | `SimStep` |
| Run end: `EndGetUp` if still getting up (idempotent; the proxy's own exit paths call it too) | `ReleaseSimProxy` |
| Record-time `PAIR GETUP` line (montage, start time, rest step, exit / stand-up times, applied root motion) + `GETUP DETERMINISM` against the previous get-up simulation of the take in this editor session (same montage, start time, exit step after the ragdoll) - DIFFERENT is a take warning. The pelvis gate keys a get-up take separately (`<take>|getsUp`) so flipping the choice never reads FAIL. Not written into the record (MY call: log + warnings only; montage / start / rest step are not record fields - additive later if wanted) | `LogPairGetUpSummary` |
| Fingerprint: `;getup=<GRouteGetUpCodeVersion>` (`route-getup/1 2026-10-26`, hand-bumped, a CODE key) appended LAST, only on a take that baked a victim set to get up; the projection recomputes it when the record carries it. GRoutePairCodeVersion NOT bumped: the stays-down bake is unchanged. So NO existing takedown take (victim or attacker) reads out of date | `TheatreShotSimCommon`, `TheatreGenAnimBaker.h`, `TheatreRouteTake.cpp`, the kept-preview reuse |
| The attacker: unaffected (its bake, hash and fingerprint never see the victim's choice) | |

### Preview / card / console

- Preview: the victim's pair object gains `after` (`staysDown` / `getsUp`). Not timed: the get-up starts at rest, which only the bake knows.
- Tray: the victim's takedown block shows `after:` + two pills `stays down` / `gets up` (`TheatreBlockingPair::AfterRow`; tooltips: stays
  down to the end of the take / gets up when the body comes to rest - the time is not directable - then holds standing where it got up).
  `gets up` is greyed with the reason when the resolved entry does not end in a ragdoll, unless it is already chosen (so it can be switched
  off). One `set_route_beat`, one Ctrl+Z. `PAIR_AFTER_NOT_RAGDOLL` short line: "can't get up - no fall".
- Console twin: `Theatre.Blocking.Pair.After <victim> <down|up>` (choreoGRAPH open; `FTheatreBlockingTieService::SetVictimAfter`).

### Tests

- theatre_py (Python313): new `tests/test_route_pair_getup.py` (shape, writers, default never written, byte-identical round trip, hash,
  validity, read side, preview payload, bake table, mirror); `test_route_pair.py` one assertion (`takedown.after`).
- C++ (unbuilt): new `Tests/TheatrePairGetUpTest.cpp` - `Theatre.Fight.GetUp.Decide`, `Theatre.Fight.GetUp.Fingerprint`,
  `Theatre.Route.Timing.PairAfterParsed`; TheatreEditor `Theatre.Route.Edit.PairAfterPill`.

### Log lines (LogTheatreGenAnimBake) after Record of a victim set to get up

- BEGIN `  PAIR <m>/<b>: victim ... - RAGDOLL at clip pos <p> (...), then GETS UP at rest (pairAfter getsUp) and holds standing`
- `    t=.. PAIR RAGDOLL <m>/<b>: ... StartRagdoll accepted, N steps (..s) after the clip start; gets up at rest (pairAfter getsUp; follow yaw gasp, rest doc71)`
- proxy: `RAGDOLL [..] AT REST at ragdoll step N ...`, then `RAGDOLL [..] GETUP: AM_M_ragdoll_getup_... @ x s ...`
- `    t=.. PAIR GETUP EXIT <m>/<b>: AT REST at ragdoll step N (.. steps = ..s after the ragdoll started) -> <montage> @ x s (length .., root motion 1, ...)`
- `    t=.. PAIR GETUP END <m>/<b>: <montage> finished N steps (..s) after the exit ... | feet .. yaw .., stage ground +x.xxcm under the feet | holds standing here to the end of the take`; proxy `RAGDOLL [..] GETUP END (Route bake: the get-up montage finished) ...`
- finalize `  PAIR RAGDOLL ...` then `  PAIR GETUP <m>/<b>: <montage> @ x s (rolling 0) | rest at ragdoll step N, exit t=..s (..s after the ragdoll started) | stood up t=..s (..s), then holds to t=..s at ... | GETUP DETERMINISM first get-up simulation ...` (second Record: `... -> SAME`)
- Failure shapes: `PAIR GETUP REFUSED ...` (warning; stays down), `PAIR GETUP CUT OFF: ...` (warning), the 6 s cap warning.

### Risk: the get-up often lands after the shot's end

Measured: the SP2 shove came to rest 1.58 s after its trigger (rest step 114 at 72 Hz), the sh003 takedown victim 1.96 s (ragdoll step 141);
the cap is 6 s. Add the get-up montage from its chosen start time and the victim is standing roughly 3-5 s after the ragdoll trigger. A
takedown whose trigger is within ~4-5 s of the shot's last frame stands up in the POST-ROLL: recorded (the range waits for it, up to last +
15 s), but not on screen in the shot. Not refused or warned (MY call): it is what the director authored; the skill tells the agent to say
so when the user expects to see it. A takedown late enough that rest + get-up passes last + 15 s is cut off and warned.

### Not verifiable without a compile / run

APIs read from headers / existing call sites (`ExitRagdollToGetUp`, `EndGetUp`, `IsGettingUp`, `GetRagdollStats`, `Get/SetRagdollRules`,
`GetAnimGroundLocation`, `ApplyLiveRootMotion`, `WriteRootOwnerSeam`, `TraceGroundUnder`, `EnsureMontageRootMotionExtracted`). Not run:
whether the session's post-tick is the same frame as the proxy's pose ticks for `ExitRagdollToGetUp`'s same-frame check (the spike's
post-actor tick passed; a refusal here degrades to stays down with a warning, never a broken take), whether the get-up's choice is
deterministic across the bake's run 0 / run 1 as it was across the spike's two launches, and how the hold reads visually (feet height after
the montage: the END line logs the ground gap; no snap was added).

---

## As built (beats after a get-up) - 2026-10-26, unreal-engineer (written, NOT built or run; the lead builds)

The lead, 2026-10-26, verbatim (relayed by the main agent): "after the takedown and get up, i wanted to make paler turn towards trailer.
but this isn't simming in the engine". The design (allow in-place beats after a getsUp takedown; turn to face the tied attacker from a
derived end spot; fix the skip wording) is the main agent's; every refinement below is MY call and says so. No new lead quote. Backups:
`scratchpad\wave16_after_getup\` (relative paths kept; theatre_py under `theatre_py\`).

**Why it did not sim.** sh005's paler_1 (victim, pairAfter getsUp) got `add_route_beat(m002, turn, turn_degrees 90)` after its takedown.
`_route_pairs._own` flagged PAIR_NOT_LAST ("must be the last beat of the last mark"), the island read not bakeable, and the Play batch's
skip sentence (`TheatreRouteButtons::Classify`) said "its island has a problem the tray shows" - wrong twice: there was no island, and
the C++ projection read every problem OBJECT as the string `<object>` (`TheatreRouteTake.cpp` ReadStringArray looked only for `text`),
so the real reason could not have been named anyway. Everything tied to paler_1 then skipped behind it.

### The rule (validity; Python and C++ agree)

| Piece | Where |
|---|---|
| A VICTIM's paired beat with pairAfter `getsUp`, on the LAST mark, may be followed on that mark by `turn` / `idle` / `lookAround` only (`AFTER_GET_UP_KINDS`; C++ `TheatreRouteTiming::IsAfterGetUpKind`). Any other kind after it: PAIR_NOT_LAST, detail "... gets up, and after a get-up only turn / idle / look around can follow it on its mark: b007 is a fall beat". Any beat after a stays-down takedown keeps PAIR_NOT_LAST, the victim's detail now ending "(set the victim to get up to turn / idle / look around after it)" (attacker wording unchanged). Not the last mark: unchanged. | `animlib/_route_pairs._own` |
| New code PAIR_AFTER_TARGET: a `turn` after the get-up whose `target` is not the attacker tied to the takedown (or none is tied). Detail: "paler_1's turn m002/b005 after the get-up faces X, but after a get-up a turn can face only trailer_1, the attacker tied to this takedown - pick it, or turn by degrees / a direction". Validity, never a refusal. | `_route_pairs._check_after_targets` |
| NO dependency edge (and so no hash token) for such a turn's target: the attacker already depends on the victim (pairBeat), so an edge back would be a DEPENDENCY_CYCLE, and re-recording the attacker must not stale the victim - the bake never reads the attacker's take. Tested: the victim's input hash moves with its own beat only. | `animlib/_route_shot._uses` |
| The standing-victim shape (one mark, last paired beat followed only by turn / idle / lookAround) - ONE rule in five places: `TheatreRouteTiming::IsStandingPairBeatKinds` (baker `IsStandingPairTakeJson`, preview `IsStandingPairTake`, `UTheatreRouteEditService::SchedulePreview`, `RgsPreviewable`) and `querylib._route_solve_preview.is_standing_pair_take`. Whether it gets up is validity. | as listed |
| Bake table notes (`turn.target`, `paired.pair_after`, the one-mark TAKE_RULE); docstrings (`add_route_beat`, `set_route_beat`, `get_route_take` code list); skill `choreograph-multi-character` (rule bullet + recipe "after it gets up, <victim> turns to face <attacker>"); `theatre_tools.json` regenerated (only add / set / propose_add / propose_set_route_beat and get_route_take descriptions changed, 232 tools). | `_route_bakeable.py`, ..., SKILL.md |

### The plan (pure, `TheatreRouteTiming`)

- `FBeatInput` gains `Target` (the authored string) and `PairFollowerPrims` (a victim's `pair.followed_by[].prim_path`), parsed by
  `ParseMarksJson`. `FindAfterGetUpFrom(Mark)` = the index after the LAST paired beat when it is a victim's `getsUp` (`TheatreFightPairs::
  IsGetsUp`) and a beat follows. `PlanTake` sets `FMarkPlan::AfterGetUpFrom` on the LAST mark only.
- Those beats are planned on a SCRATCH mark (MY call): flagged `bAfterGetUp`, offset unset, facing unknown from there on, `SolverSeconds`
  0, nothing added to the mark's hold / net turn / time-lost flag (untilShotEnd still sets `bHeldUntilShotEnd`). So adding one NEVER changes
  the solve, the takedown's start or its recorded pose - the attacker's token and the arrive-with followers stay FRESH. Reason text "after
  the get-up (it starts when the get-up ends, known only at bake)" (+ "faces the tied attacker's end spot - the angle is known only at bake"
  for a target turn, "turns from the facing it stood up with" for a relative one).
- `BuildPlaySteps` stops at `AfterGetUpFrom` (a non-allowed kind there is refused "(PAIR_NOT_LAST)"). `BuildAfterGetUpSteps(Mark, From,
  StoodYawDeg, Options)` plans the tail as its own mark ARRIVED at the stood-up yaw (one planner, one playback: a relative turn turns
  from there, an absolute / target turn the SHORT way onto its yaw, chunked like any turn; played as the GOAL so untilShotEnd works) and
  returns steps whose BeatIndex indexes the whole mark.

### The bake

| Piece | Where |
|---|---|
| The last-beat refusal accepts the takedown at `AfterGetUpFrom - 1`; a tail after a victim that does not get up is refused (PAIR_NOT_LAST). `PrepareAfterGetUp` (before the session): a target turn must name a prim in the takedown's `PairFollowerPrims` (PAIR_AFTER_TARGET mirrored), the tail is built once from a placeholder yaw to refuse now what could not play later, and each look-around clip is loaded into `OverlayMontages` in step order. | `StartRouteBake`, `PrepareAfterGetUp` |
| The main queue's exhaustion at the ragdoll notes beats only up to the takedown (`MainQueueLastBeat`); the tail's begins are noted when they play. | `RunMarkQueueFrom` |
| `SimPairAfterGetUpStep` (right after `SimPairedStep`, so on the GETUP END step): `HandRootToDriver` (the driver was released at the clip start), stood-up feet / yaw read, each target turn aimed at the attacker's END spot, `BuildAfterGetUpSteps` from the stood-up yaw, the steps run as the mark's queue (`QueueOf`: `FPairRun::AfterQueue` while `S.AfterGetUpPair` is set - the existing Hold / Turn / Montage play steps, unchanged). The completion block ends it (`PAIR AFTER GETUP END`) and the mark is left again (its leave = the tail's end); the victim then holds. | `TheatreGenAnimBaker.cpp` |
| THE ATTACKER'S END SPOT (MY numbers, the main agent's rule): `TheatreFightPairs::AttackerEndPose` = `AttackerPoseFromVictim(this run's clip-start pose, the pair offset)` composed (`TheatreFight::ComposeRootMotion`, the engine's ConvertLocalRootMotionToWorld mapping through the proxy CDO's sim-mesh MeshToActor) with the attacker montage's root motion over [0, length - its auto blend-out lead] - the attacker's hand-back, where its bake drops the root motion. The attacker's take is never read. Turn = `TheatreFight::YawToward(stood-up feet, end spot)`, shortest; within 1 cm no direction (keeps its facing, take warning). | `TheatreFightPairs`, `TheatreFightMath` |
| Settle: `AfterGetUpHoldsSettle` - while the tail is owed (get-up done, not refused, not played) the run does not settle (a turn stands still). The range cap inside the tail ends its last beat at the cap ("it was still playing the beats after the get-up"). | `PairGetUpOwed`, the cap branch |
| A tail that never played (get-up refused / never at rest / still getting up at the end): take warning "the beats after the get-up did not play - ..."; its rows are written zero-length where the takedown's queue ran out (the complete-take row count is unchanged). | finalize |
| The pelvis gate key gains `|after<N>` on a take with N beats after the get-up (adding one never reads FAIL against the take without it). | finalize |

**Fingerprint / out of date: NOTHING bumped** (deviation from "bump only what you must" = there was nothing that must). No code path of a
take without beats after a get-up changed: every addition is keyed on `AfterGetUpFrom != INDEX_NONE` (GenAnim and every unpaired / stays-
down / getsUp-only take run the old lines; `QueueOf` / `MainQueueLastBeat` return exactly the old queue / MAX_int32 when `PairPlays` has no
tail). The input hash moves only for a take that gains such a beat (its own beat spec). A tail with a look-around adds the existing
`beat_clips.json` part (the overlay rule). If the tail's bake semantics change later, bump `GRouteGetUpCodeVersion` (every getsUp take reads
BAKE CODE CHANGED). The GenAnim gate (sh001 a0384c7a) is untouched by construction.

### Preview / tray / Play wording

- Preview beats after a get-up carry `after_get_up: true` and `approx_offset_seconds` = the takedown's offset + its ragdoll trigger +
  `GApproxTriggerToStoodSeconds` (4 s: the measured rests 1.58 / 1.96 s after the trigger + ~2 s of get-up, the "3-5 s" above; DISPLAY
  ONLY, never solved, baked or hashed - MY call). Card: "after the get-up (about +Ns)". A target turn's angle is not previewed (where it
  stands up is a bake fact).
- Tray: a turn after a getsUp takedown shows one pill per tied attacker, "face trailer_1" (one `set_route_beat`: target = its prim, the
  other modes cleared, one Ctrl+Z). Short problem lines: PAIR_NOT_LAST on a getsUp victim "after a get-up: turn / idle / look around";
  PAIR_AFTER_TARGET "turn faces the attacker only". `FPartner` gains `PrimPath`.
- Play / Record skip sentence: `TheatreRouteButtons::NotBakeableReason` - the take's first problem as "CODE: detail" ("(and N more)"),
  "its island has a problem the tray shows" only for an island of more than one take, else "the tray shows why". The projection now reads
  a problem object as `text`, else "CODE: detail".

### Tests

- theatre_py (Python313): new `tests/test_route_pair_after_getup.py` (13: kinds, valid tail, stays-down / other-kind / middle-mark /
  attacker PAIR_NOT_LAST, switching back, face-the-attacker valid with no edge and no cycle, PAIR_AFTER_TARGET (other prim, none tied),
  the victim's hash never hashes the attacker, the standing rule, the bake table); `test_route_solve_preview_pairs.py` one assertion
  updated ([paired, idle] is now a standing take; [paired, sitOn] is not).
- C++ (unbuilt): new `Tests/TheatrePairAfterGetUpTest.cpp` - `Theatre.Route.Timing.AfterGetUp.Plan` / `.Steps` / `.Shape`,
  `Theatre.Fight.AfterGetUp.Math`; `Theatre.Route.Buttons.Classify` (+ no "island" for a lone take, the first problem named, "island"
  for an island of 2); TheatreEditor `Theatre.Route.Edit.PairAfterPill` (+ prim path, the two short lines).

### What the lead does on sh005

On paler_1's m002 card, the turn after the takedown now shows a pill "face trailer_1": click it (it switches the existing `turn_degrees 90`
beat to `target /world/.../trailer_1`, one Ctrl+Z). Kept as degrees it also bakes now - +90 from whatever facing it stood up with. Then
Record on the timeline bar (paler_1 records first; trailer_1 / scaler_1 / Bro_1 should stay FRESH: the takedown's clip start and m002's
arrival do not move).

Log lines (LogTheatreGenAnimBake), in order, on paler_1's Record:
- `PAIR GETUP END m002/b004: ... | feet X=... Y=... yaw ...deg, stage ground ... | the beats after it begin here (doc 95)`
- `PAIR AFTER AIM m002: trailer_1's end spot (x, y) yaw ... - trailer_1's clip start derived from this takedown's (...) + the clip's root
  motion to pos ... (its hand-back); the attacker's take is never read`
- `PAIR AFTER GETUP m002: b005 (turn) from where it stood up - feet ... yaw ...deg (the driver takes the root back here)`
- `PAIR AFTER TURN m002/b005: faces trailer_1's end spot (x, y) from yaw a -> b (+d deg)` then the usual `mark m002 beat b005 (turn): hold
  0.000s then turn ...`
- `PAIR AFTER GETUP END m002: the beats after the get-up played (..s) | feet ... yaw ... | holds here to the end of the take`
- finalize: `PAIR AFTER GETUP m002: 1 beat(s) from t=.. to t=.. | from feet ... | faced trailer_1's end spot (x, y)`
- CROSS-CHECK: trailer_1's own `PAIRED CLIP HAND-BACK m002/...: ... feet X Y` (from its last recording) should be within a few cm of the
  AIM line's end spot (its clip-start correction is at most 10 cm; the hand-back is on a step).

### Risks / not verifiable without a compile / run

- The driver taking the root back after the get-up is new (the get-up ended with the driver OFF on purpose). Its ground handling under a
  stood-up pose is unproven: the END line logs the stage-ground gap; a gap of more than a couple of cm may pop on the hand-back.
- The ABP's root-motion mode the get-up forced (`EnsureMontageRootMotionExtracted`) is not restored; the turn-in-place under it is
  unproven (no other turn ran after a forced mode).
- The end spot's accuracy rests on the root-motion composition matching the consumer's integration (the math test pins the mapping, not the
  asset); the cross-check above is the measure.
- A get-up late in the shot can push the turn into the post-roll or past the cap (cut off, warned) - the turn starts when the get-up
  ends, not directable.
- APIs read, not run: `TheatreRouteMontage::{HandRootToDriver, ReadMontageFacts, ExtractRootMotion}`, `FMontageFacts::{Length,
  AutoBlendOutLead}`, `UTheatreNavDriverComponent::GetFeetLocation`. Brace / paren / bracket balance 0 on every edited C++ file.
