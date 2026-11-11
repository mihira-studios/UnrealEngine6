# 99 — Props in hand: a character's Route take holds a prop (PLAN, not built)

Status: PLAN, 2026-11-03; H0 run, H1 + H2 BUILT in Python 2026-11-03 (see "As built" rows in section 8). Originally: nothing was built, compiled or run in the editor. No source file was edited. Every claim about
existing code has a `file:line`. `theatre_py` paths are relative to `C:\dev\python\theatre_py\python\`. Plugin paths are
relative to the plugin root. Recordings were checked with pxr (`C:\Python\Python313\python`, USD 0.26) on cor `sc_02` sh003.
**Rulings** are the lead's only, quoted from where they are recorded. Everything else is a proposal and is labelled as one.
Section 10 lists the decisions.

Stale-doc note: doc 93's header still says "PLAN, not built". K1-K9 were BUILT and passed on the lead's machine 2026-10-23
(`.crew/CHECKPOINT-2026-10-23-runup-propcam-sidebyside.md:59-68`). `CLAUDE.md:213` ("Prop / camera animation in choreoGRAPH (not
built yet)") is stale for the same reason. This plan builds on the code as it is on disk, not on doc 93's text.

## 0. Rulings this plan builds on (not re-opened)

| Ruling | Where it is recorded |
|---|---|
| One character baker (`UTheatreGenAnimBaker`), never a second one. | `CLAUDE.md:224-226` (lead: "accepted"; doc 81 LD-6) |
| choreoGRAPH writes the EXISTING take types; a prop's animation is a `save_animation` take; never a second animation source on the same prim. | lead 2026-10-23, `CLAUDE.md:213-216`; doc 93 §0 |
| Agents never bake (R3) and the agent edits characters only (R4). | `80-brief-blocking-agent.md:13-14`; `CLAUDE.md:429` |
| Validity, not edit blocks: a broken rule makes the take INVALID with a reason; the edit still goes through. | `CLAUDE.md:233` (lead: "yes, go with that") |
| Record clears the prim's per-shot nudge and names the prims (D12). | doc 93 "Resolved 2026-10-23" |
| Pose clips (prone / seated / binoculars) and rifle aim / fire clips come LATER; this feature is the attach mechanism only, testable on a standing / walking Manny. | main-agent brief 2026-11-03, from the lead's gen63 sc01 rulings (rifle anims to be raided from Lyra, not on disk yet) |

## 1. What exists (verified)

### 1.1 A Route recording stores every joint, every frame (Q1: YES)

Checked on `sc_02/sh003/takes/trailer_1_f81dfc7c/route_504489d0/route_504489d0_v005/…_v005.usdc` and
`paler_1_77fc2c32/route_c6002f2e/route_c6002f2e_v010/…_v010.usdc`:

- One prim, `/Animation` (SkelAnimation). **161 joints.** `translations` (float3[]), `rotations` (quatf[]), `scales` (half3[])
  each have **361 time samples, frames 881..1241** = the shot (from 1001) with the 5 s pre-roll and post-roll
  (`_route_shot.py:66-67`). Every sample holds all 161 joints.
- On the composed shot root (`sc_02_sh003.usda`), the character `/world/sc_02/chr/trailer_1` has ONE Skeleton,
  `…/manny/root`, and `Animation.joints == Skeleton.joints`, same order (161 = 161). The cache writer asserts the same order at
  record time (`TheatreGenAnimCacheWriter.cpp:257-275`).
- `hand_r` is animated (358 distinct local values over 361 frames, through the vault and jump of trailer_1's course).
- The composed joint frame carries the skeleton's **uniform 0.01 scale** (skel space is Z-up cm, the SkelRoot converts to the
  Y-up metre stage: `TheatreGenAnimCacheWriter.cpp:121-127`). Measured: row length of the hand's world matrix = 0.0100000.
  A writer MUST strip it before extracting a rotation, or the prop shrinks 100×.
- Hand world position at frame 1001 = UE `[-577.8, 101.5, 105.6]` cm (hand ~106 cm up; head 176 cm): plausible for Manny.
- Round trip of a held transform through the existing helpers (`usd_world_rot_to_ue` → `ue_rot_to_usd_world`,
  `usd_loc_to_ue` → `ue_loc_to_usd_d`, `utils/usd_conversion_utils.py:33, 47, 344, 365`) over 121 frames: translation error
  1.3e-15 stage units, rotation 1-|dot| 2.8e-15. `save_animation`'s inputs can carry a held pose losslessly.
- **The reader already exists.** `_route_kinematic._Targets._character` (`animlib/_route_kinematic.py:495-534`) computes a
  joint's world position per frame exactly this way: `UsdSkel.ConcatJointTransforms` over the recording's locals, times the
  Skeleton prim's `ComputeLocalToWorldTransform`. It picks the recording that PLAYS, or the Play-kept scratch cache
  (`:452-454, 503`). It returns only the translation (`:533`); a held prop needs the full matrix.
- **Not verified:** that the editor RENDERS the hand where this math says. The camera-aims-at-head path that uses the same math
  was "recorded once" and never visually checked (`CHECKPOINT-2026-10-23…md:68`). Slice H0 closes this before anything else.

### 1.2 Sockets: what is reusable

- **The USD skeleton has `weapon_r` / `weapon_l` joints** (children of `hand_r` / `hand_l`) and `ik_hand_root / ik_hand_gun /
  ik_hand_r / ik_hand_l`. In the recording, `weapon_r`'s local transform has **1 distinct value over 361 frames** (t =
  [-1.16, -1.32, -0.52] cm): a fixed child of the hand, i.e. a socket baked into the skeleton. Usable.
- **`ik_hand_gun` must NOT be used.** Its local is constant under `root`, so it does not follow the hand: its distance to
  `hand_r` varies 13-30 cm over the take. The cache writer fills unmapped bones with the USD rest pose
  (`TheatreGenAnimCacheWriter.cpp:706`); the IK bones are not driven by GASP.
- **UE socket assets are NOT reachable from Python.** Name tables (plaintext in the uasset) show:
  `TheatreLocomotion/Content/Characters/UEFN_Mannequin/Meshes/SK_UEFN_Mannequin.uasset` has `hand_r_prop_01_Socket`,
  `palm_r_Socket`, `palm_l_Socket`, `prop_01_Socket`, and joints `hand_r_prop_01` / `hand_l_prop_01`;
  `UE5_Mannequins/Meshes/SK_Mannequin.uasset` has `weapon_r_muzzle`, `foot_l_Socket`, `foot_r_Socket`. Their offsets are
  binary floats in the uasset. None of them is in the cor `manny` dprim skeleton the recordings use (the composed character
  payloads `publish/characters/dprims/manny/manny.usda`). Reading them needs the editor (`unreal` Python); not in v1.
- **MetaHumans have no `weapon_r`** (the name table of `MetaHumans/Common/…/metahuman_base_skel.uasset` lists only
  `hand_*`). So the only joints every character skeleton here shares are `hand_r` / `hand_l`.

### 1.3 The prop/camera kinematic path (doc 93, built)

- **Record** = `animlib/record_route_kinematic_take.py`: refuses non-prop/camera (`:75-76`) and sq01 (`:77-78`); clears the
  session preview first (`:80`); snapshots the model and the input / island hashes (`:83-96`); refuses a FOREIGN take that
  animates the prop, by name (`:123-130`, via `_route_kinematic_takes.foreign_takes`, `:47-61`); names the nudge it clears
  (`:132-135`); deactivates its OWN earlier versions, then `save_animation(prefix="route")` (`:141-154`); writes the bake
  record with the kinematic fingerprint (`:195-199`). `THEATRE_AGENT_REFUSED` (`:5-7`).
- **Evaluate** = `_route_kinematic.plan` (`:570-…`) returns `positions` (UE cm) + `rotations` (UE world quats) per whole frame
  of the shot. It refuses a prop whose parent carries a transform (`:596-603`).
- **Play** = `preview_route_kinematic_session.py:9-53` → `_route_kinematic_takes.author_preview` (`:108-180`): marked,
  time-sampled `over`s in the SESSION layer with `plan_take_xform`'s op order, a composition probe, and a marked-only clear
  (`:73-105`). The lead's build gave this GO for a prop (`CHECKPOINT…md:68`).
- **Fingerprint** = `code=route-kinematic/1 2026-10-23` (`_route_kinematic.py:40, 54-56`); the projection compares a FRESH
  prop take against `get_route_take`'s `kinematic_fingerprint` (`TheatreRouteTake.cpp:619-628`;
  `querylib/get_route_take.py:139-143`). `CompareSolverFingerprints`' code keys are
  `code, route, engine, sync, pair, getup` (`TheatreShotSimCommon.cpp:408`).
- **Batch** = props then cameras AFTER every character (`TheatreGenAnimBaker.cpp:9395-9408`,
  `TheatreRouteKinematic.cpp:432-448`). A kinematic Play receives the kept scratch caches of characters this Play simulated
  (`TheatreGenAnimBaker.cpp:9504-9513`). The controller pulls only CHARACTER followers in for a re-check — "MY call"
  (`TheatreBlockingBakeController.cpp:216-223`, closure at `:229`).

### 1.4 Dependencies and hashes (`animlib/_route_shot.py`)

- A take's input hash walks EVERY authored attribute and child prim of its take spec generically (`:6-8`): a new field is
  hashed with no code change. Corollary that decides §3: **anything authored on a CHARACTER take stales that character**.
- A take depends on another prim through `_uses` (`:367-405`) → `_dep_edges_and_tokens` (`:459-485`): an edge per driving
  take and a token `[takeId, islandBakeId, active artifact]` per driver. So: target re-recorded → dependent STALE; target only
  edited → nothing (doc 66 rule, `:25-30`). Dependency kinds: `_route_islands.py:37-47`. Edges surface as `depends_on`
  (`:1009`) → C++ `GetDependsOnPrims` → the batch's `LeadersOf` (`TheatreBlockingBakeController.cpp:185-192`).
- `_drivers` (`:443-447`) matches a prim AND its descendants — a prop parented under a character would be "driven" by it.

### 1.5 Take format facts that bound the schema

- Take children: only `m`-named children are marks (`_route_take.py:504-513`); the serial-name pattern is `^([mbe])(\d{3,})$`
  (`stagelib/_route_paths.py:47`); ONE serial counter `theatre:route:nextSerial` for all of them (`_route_take.py:55`).
  An unknown take-level child is ignored by today's readers (only mark names are collected), but hashed (§1.4).
- `SCHEMA_VERSION = 1` (`_route_take.py:46`), checked on open (`:1326-1329`). The sync and pair attributes were added
  additively with no bump (`CLAUDE.md:260`).
- Rename rewrite knows `cam:aimTarget`, `cam:focusTarget`, beat `target` only (`_route_rename_rewrite.py:84-95`).

### 1.6 The viewport nudge on a take-animated prop

`TheatreTakeOffsetWriteBack.cpp:179-216`: `local = take * offset`, the offset is solved so the prim lands where it was
dragged **at the current time**, and stored as ONE time sample in `edits`. For a held prop that offset is constant in the
prop's PARENT space while the hand moves: exact at the dragged frame, wrong everywhere else. `save_animation` clears it on
every Record (`save_animation.py:343-346`).

## 2. The design in one paragraph (proposal)

The **prop's own Route take** says "held by <character prim> at <joint> with <grip>". After the holder is recorded, the
existing kinematic Record evaluates the prop per frame as `grip × joint_world(f)` from the holder's playing recording, strips
the skeleton scale, and writes the result through the existing `save_animation(prefix="route")` path — the same artifact,
record, fingerprint, Play preview and D8 rules as a kinematic prop. The holder is untouched: no second baker, no character
re-simulation, one animation source on the prop. A new dependency kind makes the prop STALE when its holder is re-recorded,
and the Play / Record batch pulls held props in behind their holders.

## 3. Where the hold is stored (Q2). ONE-WAY DOOR: new stored attributes

**Steelman of "on the character take".** The director thinks "the soldier carries a rifle". The later aim / fire beats live
on the character and will need to know the weapon. One tab shows everything.

**Why not (each verifiable):**
1. The character's input hash walks its whole take spec (`_route_shot.py:6-8`). A hold authored there stales the CHARACTER,
   so nudging a grip by 1 cm costs a full re-simulation (minutes), though the character's motion did not change. Excluding
   it via `_NON_SOLVE_ATTRS` (`:74-79`) is wrong the day a rifle-carry clip makes the hold change the sim.
2. The prop's freshness would depend on another take's authored data, which the token machinery deliberately never hashes
   (`:25-30`).
3. A hand-off (v2) would split one prop's motion across two characters' takes: the prop's animation defined in N places,
   against "one animation source".
4. The prop take OWNS the artifact (`record_route_kinematic_take.py:141-150`). The definition belongs with the owner.

**Proposal: the hold lives on the PROP's Route take.** The character tab still SHOWS "Holds: rifle_1 (right hand)" by reverse
lookup (the `followed_by` pattern, `_route_shot.py:1050`). The later aim / fire beat on the character will name the prop it
fires; that is a reference from the character, not a second copy of the hold.

**Schema (proposal).** A list from day one, so v2 segments (pick up / hand off / put down) need no migration:

| Spelling | Type | Rule (proposal) |
|---|---|---|
| child prim `hNNN` of the take spec | — | `_SERIAL_NAME` becomes `^([mbeh])…`; the serial comes from the ONE counter `nextSerial`. |
| `theatre:route:holdOrder` (on the take) | TokenArray | Must equal the set of `h` children (the `markOrder` rule). |
| `theatre:route:hold:holder` | String | The holder's PRIM path (not a take id). Rewritten on rename. |
| `theatre:route:hold:joint` | Token | A joint leaf name; exactly one joint of the holder's Skeleton must match (the `aimJoint` rule, `_route_kinematic.py:517-520`). Unauthored = `hand_r`. |
| `theatre:route:hold:grip` | Matrix4d | The prop's pivot in the JOINT's local frame, in joint units (cm for every skeleton here), USD row-vector, rigid (orthonormal, det +1, checked on write). Unauthored = identity. |
| reserved, NOT authored in v1 | — | `hold:fromHolderMark` / `fromHolderBeat` / `toHolderMark` / `toHolderBeat` for v2 segments (the `pair:leader*` reference pattern). |

- **Holder = prim path, not take id.** A character may have several Route takes (alternatives). The rifle must follow the one
  that PLAYS, which is exactly what `_Targets._resolver` picks (`_route_kinematic.py:452-454`). A take id (the sync choice) would
  leave the rifle following an alternative that is switched off: a floating rifle, no error.
- **Grip as one Matrix4d** is unambiguous and USD-native. The agent / tray surface never sees it raw: in UE conventions it is
  `{location: [x,y,z] cm, forward: [...], up: [...]}` in the joint's UE bone basis (house rule: no raw quats on the surface).
  Converting a UE bone-local transform to the USD joint-local frame uses the cache writer's own conversion
  (`ConvertTransformToUsdSpace` with the Z-up cm skel space, `TheatreGenAnimCacheWriter.cpp:121-145`), golden-tested in H0
  against `weapon_r` (UE ref pose vs USD rest).
- **No schema bump** (additive, like sync). Safety by construction: a v1 held take has only a START mark, and today's
  `structural_problem` refuses a take with fewer than two marks (`_route_kinematic.py:545-546`). So an older build REFUSES a
  held take instead of recording it as a static prop.
- **Alternative (weaker):** take-level attributes `theatre:route:hold:*` (one hold, forever). Simpler now, a migration the day
  of the first pick-up.

## 4. The writer (Q3)

**Evaluation (proposal), inside `_route_kinematic.plan`, branch on "the take has a hold":**
1. Resolve the holder's recording: the playing one, or the Play-kept scratch cache (`artifact_overrides`), with the existing
   refusals ("record trailer_1 first", `_route_kinematic.py:503-506`). Generalise `_Targets._character` to return the joint's
   WORLD MATRIX; the camera path keeps taking `.ExtractTranslation()`, so camera samples stay byte-identical (tested).
2. Per whole frame of the SHOT (doc 93 D13): `P(f) = grip × J_world(f)`. Translation = `P.ExtractTranslation()`. Rotation =
   `P` with translation zeroed, `RemoveScaleShear()`, `ExtractRotationQuat()` (the 0.01 skeleton scale is stripped, §1.1).
   Convert with `usd_loc_to_ue` / `usd_world_rot_to_ue` and hand `positions` / `rotations` to the existing writers. The prop
   keeps its OWN scale: `plan_take_xform` preserves it (`primlib/_xform_op_order_plan.py:119-147`).
3. Refusals (KinematicNotBakeable, plain words): holder not a character / no Skeleton; no recording playing; joint missing or
   ambiguous; prop's parent carries a transform (the existing check, `:596-603`); prop is the holder or under it.
4. Warnings: frames outside the holder recording's stored range (a `cutOff` take): the prop holds the last pose, named.

**Writer: no new handler.** `record_route_kinematic_take` and `preview_route_kinematic_session` already call `plan()` and
consume `positions` / `rotations`; a held take flows through them unchanged: same prefix `route`, same
`takes/<prop>/route/route_vNNN/`, same offset-op declaration, same value-clip re-flatten, same bake record.

**D8 interactions (proposal).**
- A foreign take (Waypoint / controller) on the prop: Record refused by name, unchanged (`record_route_kinematic_take.py:123-130`).
- The prop's own earlier Route versions (kinematic or held): deactivated, unchanged (`:141-144`). Switching a prop from
  "flown" to "held" is an edit of the same take.
- **Never a second take for the held part.** A prop that is flown, then picked up, is ONE take whose evaluator produces one
  sample stream (v2 segments). Two Route takes on one prop already cannot both play (one slot per prim, `_route_take.py:23-27`).
- **Fingerprint:** a held take records `code=route-kinematic/1 2026-10-23;hold=route-hold/1 <date>`; `hold` joins the C++
  `CodeKeys` (`TheatreShotSimCommon.cpp:408`, one entry) so a bump reads BAKE CODE CHANGED and nothing else does.
  `rk.fingerprint()` takes the take; `get_route_take` reports the per-take value (`:141`). Non-held prop / camera takes keep
  `code=route-kinematic/1` byte-for-byte.

**v1 scope (recommendation):** ONE hold covering the whole shot. A held take with any mark after START reads INVALID
(`HOLD_WITH_MARKS`, a validity rule, `CLAUDE.md:233`). Pick-up, put-down and hand-off are v2 hold segments tied to holder
beats; their storage is reserved in §3 and nothing else is promised.

## 5. Out of date and Play (Q4)

- **New dependency kind `heldBy`** in `_route_islands.DEP_KINDS` (`:37-47`). `_uses` (`_route_shot.py:367-405`) emits
  `(DEP_HELD_BY, "hold h001 holder", <holder prim>)`. `_dep_edges_and_tokens` then gives the edge (holder before prop) and the
  token `[takeId, islandBakeId, active artifact]` with no new code. Holder RE-RECORDED → prop STALE. Holder only EDITED →
  prop FRESH until the holder is recorded (doc 66 rule).
- **Hole (proposal to plug):** the holder's Skeleton world frame at shot start is not in the token. Moving the character's slot
  in `edits` stales the CHARACTER (its env hashes its frame, `_route_shot.py:321-323`) but leaves the rifle FRESH until the
  character is re-recorded — and meanwhile the character plays from the moved slot while the rifle does not. Add the Skeleton
  prim's world matrix at shot start to the `heldBy` token only (the `_static_target_token` shape, `:488-495`). Test: every
  non-held input hash byte-identical.
- **Cycle:** a character whose turn beat targets the prop it holds makes holder → prop → holder. The existing
  `dependency_cycles` refuses it (`_route_islands.py:257`). No new rule; one test.
- **Rename:** `_route_rename_rewrite._collect_route` (`:84-95`) gains `hold:holder`.
- **Play:** the held prop's preview is the kinematic session preview, fed the kept scratch cache of a holder this Play
  simulated (the override map already passed, `TheatreGenAnimBaker.cpp:9504-9513`). Nothing new in C++ for the preview itself.
- **Known gap, not fixed in v1:** a CAMERA aimed at a held prop during Play aims at the prop's RECORDING, not its preview
  (`_route_kinematic.py:460-463` reads a session-free stage on purpose).

## 6. Grip offset: source and how a director sets it (Q5)

**Proposal: per-hold, set by capturing it from the viewport, never typed first.**
1. Set "Held by trailer_1, right hand". Grip = identity. Record (or Play): the rifle sits in the hand, probably wrongly oriented.
2. Scrub to a frame, drag / rotate the rifle into the hand. The existing write-back stores a nudge exact at that frame (§1.6).
3. **Capture grip** (tray button, new atomic `animlib.capture_route_hold_grip`, `write-stage`): reads the prop's COMPOSED world
   matrix at the current frame (nudge included) and the joint's world matrix from the same recording, writes
   `grip = P(f) × J_world(f)⁻¹` (rigid part), clears the nudge. The take reads STALE → Record.
4. Fine-tuning: numbers on the card in UE terms (cm and yaw / pitch / roll in the hand's frame, display only). **Copy grip
   from…** another hold of the same asset (16 soldiers, one rifle asset: one capture, fifteen copies).

**Nudge on a held prop at Record (proposal, D6):** Record SKIPS it with "rifle_1 has a viewport nudge that would be lost:
Capture grip or Discard nudge". Steelman of D12's "Record clears it and names it": consistent with kinematic props. Why not
here: for a held prop the nudge IS the director's grip intent, and D12 would discard it silently except for a line in a log.

**Asset default (later, not v1):** a prop asset attribute (e.g. `theatre:hold:grip:<joint>` on the asset's interface layer).
That is a published-asset contract (`write-asset`), a second one-way door; deferred until a rifle asset exists to test it on.
Lyra's weapons attach at a socket the plan cannot read yet (Lyra is not on disk); when it lands, H0's conversion golden lets
`grip = <Lyra socket offset> × weapon_r_local` be computed once.

## 7. Play / Record ordering (Q6)

- **Order is already right:** characters rank 0, props 1, cameras 2 (`TheatreGenAnimBaker.cpp:9395-9408`). A held prop runs
  after its holder; a camera aimed at a held prop runs after both.
- **Gap that must be closed (proposal, D7):** the controller pulls only CHARACTER followers into a batch
  (`TheatreBlockingBakeController.cpp:216-223`). Edit trailer_1, press Play: trailer_1 simulates, the FRESH rifle is not in
  the batch and plays its old recording — the rifle walks the old path beside the new character. Record: the rifle goes STALE
  only after trailer_1 commits, so it is not recorded in that batch either.
  **Fix:** a prop / camera whose `depends_on` names a queued prim is pulled in (`FollowersToRecheck` with kinematic takes in
  `Pullable`). In the baker's kinematic branch (`TheatreGenAnimBaker.cpp:9491-9528`) a pulled item: Play → preview (writes
  nothing, cheap); Record → record only if a leader was Written in this batch, else `UpToDate`. This also fixes the same
  existing gap for cameras aimed at characters (doc 93), as a side effect: a behaviour change for them, called out.
- **Failed / skipped holder:** the prop evaluates against whatever recording plays for the holder — the same thing the
  holder shows — so they stay together. No `BlockedByLeader` rule needed for kinematic items.

## 8. Slices, in build order

"Lead check" = buttons or a pasteable console block on cor `sc_02` sh002 (the test shot, `CLAUDE.md` Test conventions) unless
noted. Python tests run headless with Python313 (USD 0.26). C++ tests are `IMPLEMENT_SIMPLE_AUTOMATION_TEST`.

| # | Slice | Files | Tests | Lead check | Days |
|---|---|---|---|---|---|
| H0 | **Spike, no product code.** (a) Python prints `hand_r` / `weapon_r` world positions of a recorded character at 3 frames; (b) an editor `py` script prints the stage actor's skeletal mesh `GetSocketLocation('hand_r')` at the same frames; (c) UE ref-pose `weapon_r` local → USD via the cache writer's conversion vs the USD rest local. | `.crew/scripts/` only | the 3 comparisons, printed | paste one block; GO = (a)≈(b) within 0.5 cm and (c) within 1e-4. NO-GO stops the plan. | 0.5 |
| H1 | Schema + atomics: hold child, constants, `_SERIAL_NAME` `h`, read / structural validate, validity codes (`HOLD_WITH_MARKS`, `HOLD_HOLDER_NOT_CHARACTER`, `HOLD_JOINT_MISSING`, `HOLD_SELF`, `HOLD_HOLDER_MISSING`); `set_route_hold` / `remove_route_hold` (`write-stage`, UE surface); rename rewrite | `_route_take.py`, `stagelib/_route_paths.py`, new `animlib/set_route_hold.py`, `remove_route_hold.py`, `_route_rename_rewrite.py` | round trip UE↔USD grip; non-rigid grip refused; each validity code; old take files open unchanged | none | 1 |
| | **As built 2026-11-03 (H1, Python only, no build):** schema in `_route_take.py` (`A_HOLD_ORDER` `theatre:route:holdOrder` TokenArray; `hNNN` child with `theatre:route:hold:holder` String / `hold:joint` Token / `hold:grip` Matrix4d; `hold_names`, `read_holds_raw`, `validate_holds`, `write_hold_fields`; `validity_problem(..., holds=None)` returns HOLD_WITH_MARKS first; `take_view` gains `holds`). Defaults are never authored (joint `hand_r`, identity grip: one spelling, one hash). STRUCTURAL refusals: hold on a non-prop, no holder, `ik_*` joint, non-rigid / reflected grip, holdOrder mismatch, **more than one hold** (v1 reader never plays a v2 file's first segment for the whole shot). New `animlib/_route_holds.py` (grip math, holder resolve, HOLD_* problems, H2 targets / tokens, `hold_view`). Grip on the surface = `{location cm, forward, up}` (+ `right` in the view) in the joint's UE BONE basis; joint-local map hard-coded from H0 (USD joint X/Y/Z = bone forward/up/right, independent of stage up axis); prop axes through the stage basis, so `grip = SWAP · R_rel · C⁻¹` (= SWAP·R·SWAP on Y-up); location converted with the joint frame's MEASURED scale (rest pose if authored, else the Skeleton's frame) × metersPerUnit × 100. `set_route_hold(stage_path, shot, take_path, holder, joint=None, grip=None, save=True)` / `remove_route_hold(...)`: `write-stage`, no `THEATRE_AGENT_REFUSED`, no proposal mirror (D8). Holder / joint / self checks REFUSE at write and are VALIDITY after the fact (HOLD_HOLDER_MISSING / NOT_CHARACTER (= `derive_body` != character, or != 1 Skeleton) / JOINT_MISSING / SELF). Rename rewrite covers `hold:holder`. Deviation: every `ik_*` joint is refused, not only `ik_hand_*` (same rest-pose defect). Not built: Copy grip from (H6). Tests `tests/test_route_hold.py`. | | | | |
| H2 | `heldBy` dependency + skeleton-frame token | `_route_islands.py`, `_route_shot.py` | holder re-recorded → STALE; holder edited → FRESH; slot moved → STALE; cycle refused; **every existing input hash byte-identical** (fixture) | none | 0.5 |
| | **As built 2026-11-03 (H2):** `_route_islands.DEP_HELD_BY = "heldBy"` (in `DEP_KINDS`). `_route_shot.build`: `TakeInfo.holds`; HOLD_* problems into `info.problems` (so the island is not bakeable); a held take adds a `heldBy` target on the holder prim (generic edge + `{prim, active}` token: holder RE-RECORDED -> prop STALE, holder only EDITED -> FRESH) and APPENDS `{"heldBy": [hold, holder, skeleton path, Skeleton world matrix at shot start]}` (slot moved -> prop STALE at once). `take_summary` gains `held_by` and `holds_props` (the character's reverse lookup). Byte-identity proven by goldens captured against the pre-H1 code (recorded character + turn beat at a prop, two prop takes, camera aimed at the character; take blobs, island blobs and edges, temp root normalised), plus: adding a hold moves only the held take. Tested at the HASH level (a held take cannot be recorded until H3/H4: the 1-mark take is refused by `structural_problem`, and a held take with marks is INVALID). Cycle (holder turns to its own prop) -> DEPENDENCY_CYCLE. `_route_kinematic.py` untouched. | | | | |
| H3 | Evaluator: held branch of `plan`, `_Targets` returns matrices, scale strip, range warning, per-take fingerprint, `structural_problem` for held | `_route_kinematic.py`, `querylib/get_route_take.py` | golden vs H0 numbers; determinism (two runs, one digest); quaternion sign continuity; camera samples byte-identical; scratch override used | none | 1 |
| | **As built 2026-11-03 (H3, Python + one C++ line, no build):** `_route_kinematic.plan` reads + validates the holds; a held take (v1: one hold, START only) branches to `_held_samples`: `_Targets.holder_joint` picks the holder's take as an aim target's is (PLAYING recording, else the Play-kept scratch cache `artifact_overrides`) and `_character_joint` returns the joint's WORLD MATRIX per frame (+ the recording's sample span); `held_pose`: `P = grip x J_world`, translation `P.ExtractTranslation()`, rotation = P with translation zeroed, `RemoveScaleShear()`, `ExtractRotationQuat()` (0.01 stripped), then `usd_loc_to_ue` / `usd_world_rot_to_ue`; UE quats made sign-continuous frame to frame; frames outside the recording's span hold its first / last pose and are named in a warning; `polyline` = the held positions. The camera reader `_character` now takes `.ExtractTranslation()` of that same matrix: camera samples byte-identical (goldens from the pre-H3 code, head + hand_r aims, 0.01 skeleton). `structural_problem(raw, body, holds)`: a held prop with exactly its START bakes; more marks = the HOLD_WITH_MARKS sentence; hold-blind callers still see "needs a START and one more mark". HOLD_* problems from `_route_holds.resolve` refuse as "the take is INVALID: ...". Fingerprint `;hold=route-hold/1 2026-11-03` (`HOLD_CODE_VERSION`) only on held takes; C++ `CodeKeys += hold` and the `Theatre.Route.Kinematic.FingerprintCodeKeys` test landed with G4 (doc 100) - pulled forward from H4. `get_route_take.kinematic_reason` passes the holds. DEVIATION: `record_route_kinematic_take` now REFUSES a held prop ("not wired yet (doc 99 H4)") - without that guard H3 would let Record clear a held prop's nudge, against the lead's D6; H4 replaces the guard. Play (`preview_route_kinematic_session`) previews a held prop with no change (session layer only). Tests `tests/test_route_hold_eval.py` (12). Real data (cor sc_02 sh003, in memory, nothing written): trailer_1 hand_r, identity grip, frames 1010 / 1180 / 1350 -> UE cm [-570.423, 107.951, 101.813] / [-638.040, 522.263, 114.861] / [-658.069, 518.671, 102.808] (H0 to <= 0.0005 cm, i.e. H0's 3-decimal rounding); prop axes at 1010 = H0's joint axes; min consecutive quat dot 0.881; two runs one digest. Note: sh003's shot is 1001..1121 and trailer_1's recording 881..1241, so H0's 1350 is past the recording (held last pose, as the editor shows it). | | | | |
| H4 | Record / Play through the existing handlers; nudge skip (D6); C++ `CodeKeys += hold` | `record_route_kinematic_take.py`, `TheatreShotSimCommon.cpp:408` + test | writes take + record; refuses foreign take; skip on nudge; `hold` bump reads BAKE CODE CHANGED | record trailer_1 (sh003 course, has a vault), then `Theatre.Route.Kinematic.Record <rifle take>`: rifle stays in the right hand through the vault on Play | 0.5 |
| | **As built 2026-11-03 (H4, Python + no new C++; no build):** `record_route_kinematic_take` lost H3's "not wired yet" guard; a held prop records through the unchanged prop path (`plan` -> `save_animation(prefix="route")` -> bake record with `code=route-kinematic/1 2026-10-23;hold=route-hold/1 2026-11-03`), from the holder's PLAYING recording (Record passes no `artifact_overrides`, so an unrecorded holder refuses "record hero1_1 first"). **D6:** a held prop with a viewport nudge in `edits` (the same test as D12: the offset op has a time sample) is REFUSED as `KinematicNotBakeable` = the bar's SKIP, sentence `"<prop> has a viewport nudge that would be lost: Capture grip or Discard nudge first (recording a held prop never clears it, doc 99 D6)"`; checked after the state / island checks, before anything is written (the session preview is cleared first, as for every refusal). D12 for props that are NOT held is unchanged (test). **New atomic `animlib.discard_route_hold_nudge(stage_path, shot, take_path)`** (`write-stage`, held props only, in memory like Record's clear) - DEVIATION: the plan names "Discard nudge" but no slice built it; without it a nudged held prop could not record until H6. Capture grip stays H6. `theatre_tools.json` regenerated: 234 -> 235 tools (only `discard_route_hold_nudge` added; `set_camera_console_settings` / `set_tag_color` were already absent from the working copy). C++ `hold` code key + `Theatre.Route.Kinematic.FingerprintCodeKeys` landed with G4 (not redone). Byte-identity: free prop + camera RECORD outputs (take file + bake record), the H2 shot hashes (character / ground / free / camera / held) and the H3 camera samples digest-equal to goldens captured before H4. Tests `tests/test_route_hold_record.py` (8); H3's `test_record_of_a_held_prop_waits_for_h4` removed. | | | | |
| H5 | Batch closure (D7) | `TheatreBlockingBakeController.cpp`, `TheatreGenAnimBaker.cpp` (kinematic branch), `TheatreRouteButtonsTest.cpp` | pulled-kinematic table; Record writes a pulled prop only after its leader Written | edit trailer_1, bar Play: rifle follows the NEW sim; bar Record: both Written, both FRESH | 1 |
| | **As built 2026-11-03 (H5, C++ only, unbuilt):** pure `TheatreRouteButtons::IsPullableForRecheck(Action, Body)` (FRESH + known body: characters as before, props / cameras new) and `KinematicRecheck(LeaderPrims, Items, PrimOfTake, Mode)` (Run when a leader of THIS batch ended Simulated / Reused (Play) or Written (Record), else UpToDate). `FTheatreBlockingBakeController::GatherCast` uses the first (replaces "only CHARACTER takes are pulled"); `UTheatreGenAnimBaker::TickRouteBatch`'s kinematic branch asks the second for a `bRecheck` item before Play / Record (log key `Route.Batch: re-checked <prop> (<body>, kinematic) after its leader(s): ...`). Order unchanged: OrderCast (dependency) then OrderForBatch (characters, props, cameras), so a held prop runs after its holder and a camera aimed at it after both. No Python change (Play already passes the kept scratch caches as `artifact_overrides`). DEVIATION from section 7's "Play -> preview": a pulled item in Play previews only when a leader has new motion; otherwise its recording plays (the preview would equal it). As D7 says, cameras aimed at a re-recorded character are now pulled and re-recorded too. Limit: only CAST members are pulled (a held prop removed from the cast is not). Tests `Theatre.Route.Buttons.HolderPullsHeldProp`, `.CharactersOnlyPullUnchanged` (old vs new Pullable rule on 4 character-only casts x both buttons: same queue, order, re-checks), `.KinematicRecheck`. Unattended check: `.crew/scripts/unattended/plans/plan_h45.json` (cor sc_05 sh001, hero_1). | | | | |
| H6 | Tray: prop tab "Held by" pill (cast-character picker, Right hand / Left hand / Back `spine_05` / other joint), grip numbers, Capture grip, Copy grip from; character tab "Holds: …" | `STheatreBlockingActorTab.cpp`, new `animlib/capture_route_hold_grip.py` | capture math (P × J⁻¹) round trip; nudge cleared | set a hold with buttons; drag the rifle at one frame, Capture, Record: the grip holds at every frame | 1.5 |
| | **As built 2026-11-03 (H6, Python + C++; C++ NOT compiled):** **Python:** new `animlib.capture_route_hold_grip(stage_path, shot, take_path, frame, save)` (`write-stage`): prop world matrix from the COMPOSED stage at `frame` (the viewport's stage-actor time, the drag included), joint world from the evaluator's OWN reader (`_route_kinematic._Targets.holder_joint`, the holder's PLAYING recording - so the capture is the exact inverse of the next Record; DEVIATION from "the same recording" wording: a holder shown only as a Play preview is refused "record X first", as Record refuses it), `_route_holds.grip_from_world` = rigid(P) x J^-1 with J's uniform scale divided out (prop's own scale dropped; float32 recording noise below 1e-4 squared up, anything bigger / reflected / non-uniform refused), identity stored as unauthored; then the nudge is cleared from `edits` IN MEMORY, last (a refusal keeps it). New `animlib.copy_route_hold_grip(stage_path, shot, take_path, from_take_path, save)`: copies the grip AND the joint (a grip only means something at its joint; the holder stays), the stored matrix bit for bit when joint units agree, else through UE cm. NOT filtered by asset (no asset identity is cheap to read; the tooltip says so). `discard_route_hold_nudge` gained `save` (no effect) and now returns the take view + `discarded`. `apply_manual_route_edit._MANUAL_CMDS` += set / remove_route_hold, capture / copy grip, discard nudge; capture and discard are refused inside a multi-step batch (a rollback could not restore the nudge). `take_summary.held_by[]` gained `joint` (the character tab's line). `theatre_tools.json` regenerated (capture / copy added, discard changed; the file also carries other streams' follow-camera tools; `set_camera_console_settings` / `set_tag_color` absent). Tests `tests/test_route_hold_tray.py` (11; capture round trip through the real evaluator incl. a scaled drag, refusals, manual-edit path, copy). **C++:** `FTheatreRouteHoldView` + `FTheatreRouteTakeView::Holds` parsed from every take view; `UTheatreRouteTake::GetHeldBy()` from the projection; prop tab row: "Held by hero_1 - right hand" (cast characters / Not held), "at: right hand / left hand / back / Other joint..." (text field), the grip line ("grip 3.0, -2.0, 5.5 cm, turned yaw 90, pitch 0, roll 0", display only), Capture grip (frame = `AUsdStageActor::GetTime()`), Copy grip from (cast props held, their chosen take), Discard nudge; HOLD_* problems in red. Character tab: "Holds: rifle_1 (right hand)" read per paint from the projection (chosen prop takes only). Every write is ONE `SubmitEdit` = one Ctrl+Z, EXCEPT that Ctrl+Z of Capture grip restores the old grip but NOT the nudge, and Discard nudge has no undo (the nudge lives in `edits`, outside the Route undo). Test `Theatre.Route.Edit.HoldText`. Lead check still to run. | | | | |

Total ≈ 6 days. Not touched by any slice: `TheatreGenAnimSolver.*`, `TheatreRouteTiming.*`, the character Route bake. The GenAnim
gate (md5 `a0384c7a`) cannot move; re-run it after H2 and H5 because they touch shared readers and the batch.

## 9. Risks I could not close here

1. **Render vs math.** Nobody has seen a Python-computed joint position next to the rendered mesh (§1.1). H0 is first for that
   reason; it also closes doc 93's own open risk (camera aim at a head).
2. **Sub-frame playback.** The prop take and the skeleton are both sampled per frame, but UE interpolates a SkelAnimation and a
   prop's translate / orient differently between samples. Frame-stepped playback is exact; Shot Render with motion blur may
   show the rifle slipping a few mm. Unmeasured.
3. **Value-clip time mapping.** Both the character's payload and the prop's take sit in `lay` and go through the same flatten,
   so they should map identically. Believed, not tested.
4. **It will look like a man carrying a rifle by one hand.** With no carry / aim clip, a GASP walk swings `hand_r`; the rifle
   swings with it, and the left hand does not touch it. That is the attach mechanism working as ruled, not a bug — but storyboards
   built on v1 will show it. The "Back" preset (`spine_05`, a slung rifle) is the v1 look that reads correctly. Binoculars to
   the face and a phone at the ear need pose clips (out of scope).
5. **Sixteen soldiers = sixteen re-flattens per Record** (`save_animation.py:350`, doc 93 risk 4). Correct, slow, unmeasured.
6. **A ragdolled holder** (takedown victim) carries the prop on its ragdoll hand; no drop. Acceptable for v1, may look odd.
7. **Grip units.** "Joint units" is cm for every skeleton on disk today (Manny, MetaHuman, UEFN all cm). A skeleton authored in
   metres would make a stored grip 100× off. The atomic converts from UE cm using the joint frame's MEASURED scale, so this only
   bites a hand-edited file.

## 10. Lead decisions (recommendation first)

1. **D1 Where the hold lives.** On the PROP's Route take; the character tab shows it by reverse lookup. Alternative: on the
   character take (stales the character on every grip edit).
2. **D2 Schema (ONE-WAY DOOR).** `hNNN` hold children + `holdOrder`; `hold:holder` = prim path; `hold:joint` token, default
   `hand_r`; `hold:grip` Matrix4d, joint-local, joint units; additive, no schema bump. Alternative: take-level `hold:*`
   attributes (single hold, migrate later).
3. **D3 v1 scope.** One hold, whole shot; any mark after START = INVALID (`HOLD_WITH_MARKS`). Pick-up / put-down / hand-off later,
   as hold segments tied to holder beats.
4. **D4 Grip source.** Per hold, set by Capture grip from a viewport drag, plus Copy grip from; numbers for fine-tuning. Asset
   default deferred (a second one-way door, on the asset contract).
5. **D5 Joints offered.** Right hand / left hand / back (`spine_05`) / any named joint with exactly one match. Never `ik_hand_*`
   (shown not to follow the hand). `weapon_r` allowed by name, not the default (MetaHumans lack it).
6. **D6 Nudge on a held prop at Record.** Skip with "Capture grip or Discard nudge". Alternative: D12 as for other props (clear
   and name it).
7. **D7 Batch closure.** A holder in the batch pulls its held props in (Play: preview; Record: record after the holder is
   written). This also changes cameras aimed at a re-recorded character, which today are left out.
8. **D8 Agent.** Keep R4: no proposal tool for holds in v1; the hold atomics are `write-stage` and the record stays
   `THEATRE_AGENT_REFUSED`. Lifting R4 for "give the 16 soldiers rifles" is your call.
9. **D9 Fingerprint.** `;hold=route-hold/1 <date>` only on held takes; `hold` becomes a C++ code key. Non-held takes unchanged.

## Resolved 2026-11-03
- LEAD: D1 + D2 hold stored on the PROP's take (hNNN entries, no schema bump); D6 Record SKIPS a held prop with a viewport
  nudge until it is captured or discarded (an exception to the 2026-10-08 clear-on-record rule, for held props only).
- LEAD: test scene = a new cor scene with the desert, preferably sc_05 (lead sets it up). H0 spike runs on sh003; the main
  agent may build and run the editor for it (lead, 2026-11-03).
- MAIN-AGENT defaults (not yet objected to): D3 one hold per shot; D4 Capture grip + copy; D5 hand_r / hand_l / spine_05 /
  named joint, never ik_hand_*; D7 holders pull their held props into the batch; D8 keep R4; D9 `;hold=route-hold/1`.

## H0 result 2026-11-03 (main agent, unattended run on cor sc_02 sh003): GO
- `.crew/scripts/unattended/e2e/h0_hand_probe.py` + `plans/plan_h0.json`. trailer_1 at shot frames 1010 / 1180 / 1350 (hand moved
  ~4 m): pxr UsdSkel joint world (editor's own composed stage, `usd_loc_to_ue`) vs the generated SkeletalMeshComponent's
  GetSocketLocation: hand_r 0.000 cm, weapon_r 0.000 cm, head <= 0.0014 cm at every frame.
- Axes: USD joint X = UE bone forward, USD joint Y = UE bone up, USD joint Z = UE bone right (dot products 1.0 at every frame).
- (c) superseded: weapon_r's WORLD position already agrees to 0.000 cm; the parent-bone-space read in the probe returned
  nonsense (~1.3 m) and is not used.
- Trap found: the scene stage has no time range; set stage time to SHOT frames (1001+) while the shot is loaded.
