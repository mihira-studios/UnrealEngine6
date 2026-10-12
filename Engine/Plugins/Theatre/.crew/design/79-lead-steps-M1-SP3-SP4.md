# 79 - Lead steps: ragdoll get-up reads, M1 (measurement data), SP4 (upper-body layer), SP3 (pure MMI, two pawns)

Status: **STEPS FOR THE LEAD**, written 2026-10-12 (docs-writer). No code, content or git was touched writing this.
Why this doc exists: ledger 2026-10-12, "RULED (lead): M1, SP4, SP3 -> the lead does them himself from a steps doc".

Inputs read: docs 75 (gates G-S3 / G-S4 / G-M, section 3 table, section 7a, OQ13), 71 (S3 / S4 criteria and failure
responses), 66 (sections 6.4, 7.1, 7.5, 8, 8.1), 67 (R67-1), 73 (A5, Q10), 77a, 77c, 78 (section 4.3), the ledger and the
2026-10-12 checkpoint, plus the name tables and engine headers named below.

## 0. How to read this doc

**Editor to use (lead, 2026-10-12): the full UnrealEditor** for every Blueprint/ABP read and edit in sections 1, 3 and 4 —
Theatre.exe cannot open them. The spike runs and the baseline bake stay in Theatre.exe (that is where they have always run);
where the M1 measurement scripts run depends on how the agent writes them — the M1 ask should say which editor.

**Evidence labels** (same as doc 78):
- **VERIFIED** = read on 2026-10-12 in a file on disk (asset name table, source, header) at the path given.
- **INFERRED** = reasoned from names or comments. A name table holds names, comment text and pin literals, **not wires**.
- **UNVERIFIED** = could not be confirmed. Every one is also listed in section 6.

**Who does what.** Each section splits "YOU" (editor reads/edits/runs) from "AGENT" (code an unreal-engineer writes: harness,
getters, scripts). Agents never build; you build and run. Every agent handback must end with one COMPLETE pasteable command
block (doc 75 section 1).

**Current gate state (from the ledger and checkpoint):**

| Gate | State | Consequence here |
|---|---|---|
| G-S1 (approach entry), G-S1V (vault), G-S1C (high climb) | PASSED | SP3 may start (G-S3 only needed "after S1"). The 1 m mantle's S1C-P4/P5 are still unrun. |
| G-S2 (ragdoll) | everything except the get-up | Q1 read (section 1) unblocks the get-up. S3-P7 can already use the notify-trigger path. |
| B2 | S4 passed, S5 next | SP3/SP4 code must not touch `TheatreGenAnimBaker.cpp` / `TheatreShotSimSession.*` (OQ13, doc 75). |
| G-M, G-S3, G-S4 | NOT STARTED | These are the three items below. |

**Suggested order:** section 1 (about 30 min, no risk) -> M1 (start now; SP3's S3-P4 needs its `paired_spacing.json`) -> SP4
(independent, any time) -> SP3 (after its reads).

**Standing traps (apply to every run):**
- A pasted console block runs in ONE frame. Cancel / kill commands go in a SEPARATE paste, at a stated moment.
- Do not touch the timeline while a read-back verify is running (ledger, S0b: it flagged `time overridden 1`).
- Baseline check after any BP edit or new build: this complete block must still give root CSV md5 `5ec6733d`
  (checkpoint 2026-10-12, "Current lead blocks"; filled in by Claude 2026-10-12):
  ```
  Theatre.GenAnim.RagdollSpike.Cancel
  Theatre.GenAnim.MontageSpike.Cancel
  Theatre.GenAnim.Settings.Reapply
  Theatre.Nav.GroundProbeDiag 0
  Theatre.Nav.DriverSpeedCmS -1
  Theatre.Nav.DriverAccelCmS2 -1
  Theatre.Nav.Group.MarkApproachDecelCmS2 -1
  Theatre.Nav.AgentRadiusCm 34
  Theatre.Nav.AgentHeightCm 180
  Theatre.GenAnim.Bake.StopHeightDiagOffsetCm 0
  Theatre.GenAnim.Bake.VerifyRootDeterminism 1
  a.ParallelAnimUpdate 1
  DDCVar.ThreadSafeAnimationUpdate.Enable 1
  a.MotionWarping.Disable 0
  a.MotionWarping.Debug 0
  a.MotionWarping.Debug.Target 0
  a.animnode.offsetrootbone.enable 1
  a.ParallelBlendPhysics 1
  Theatre.GenAnim.Take.List
  Theatre.GenAnim.Bake /world/sc_02/takes/scaler_1/genAnim_9d16accf verify
  ```
- Never save a GASP asset you only meant to read.

---

## 1. Ragdoll get-up reads (doc 78 section 4.3)

Another agent is trying to read Q1 from the uasset. **Your read is the authority.** No edits, no saves.

**Asset:** `/TheatreLocomotion/Blueprints/SandboxCharacter_Mover_Ragdoll`
(file: `C:\dev\UnrealEngine\Engine\Plugins\TheatreLocomotion\Content\Blueprints\SandboxCharacter_Mover_Ragdoll.uasset`).
Open it in the Blueprint editor (any editor that mounts the TheatreLocomotion plugin content: UNVERIFIED whether Theatre.exe
exposes a Content Browser for this; use UnrealEditor if not). Use **My Blueprint** to find the functions/events. Close without saving.

**Trap:** the PARENT `SandboxCharacter_Mover` also holds events named `TriggerRagdoll`, `ExitRagdoll`, `On_RagdollMode_Exit`
(VERIFIED: all three names are in its name table). The comment boxes ("Step 1..Step 5") are in the **Ragdoll** child's table
(VERIFIED). If an event in the child looks empty or only calls the parent, read the parent's body and say so in your report.

| Read | Where (names VERIFIED in the asset's name table) | What to look at | Report back | Unblocks |
|---|---|---|---|---|
| (a) | Function **`Get_RagdollTargetOrientation`**, and the event **`TriggerRagdoll`** ("Step 5" comment) | 1. The node chain from its inputs (pelvis bone/socket, `Ragdoll_COM_LastFrame`, `Ragdoll_COM_Velocity_X/Y/Z`, `Ragdoll_SpineVelocity`) to `MakeRotFromZX` / `Conv_VectorToRotator`.<br>2. The **`VSizeXY` threshold literal** (rolling vs not rolling) and which vector feeds the yaw in the **non-rolling** branch.<br>3. What it returns while `Ragdoll_FreezeCapsuleRotation` is true.<br>4. In `TriggerRagdoll`: the **Delay duration literal** before `Ragdoll_FreezeCapsuleRotation` is reset. | A screenshot of the function graph with pin defaults visible, plus: the threshold (cm/s), the non-rolling yaw formula in one sentence, the freeze duration (s). | **Q1: blocks the get-up** (follow yaw). Doc 78 HALTs rather than guessing it. |
| (b) | Function **`Ragdoll_UpdateBehaviors`** and event **`NPC_GetupCheck`** | The velocity that is compared (which variable, `VSize`), the threshold literal, the `RetriggerableDelay` / `Delay` duration, what happens on the re-check, and any other gate on `ExitRagdoll` (on-ground test, time since trigger). | The two numbers (cm/s, s) and the compared variable. | Q2: rest rule. Default stays doc 71's (pelvis < 2 cm/s, all bodies < 10 cm/s, 0.5 s, 6 s cap) until you say otherwise. |
| (c) | Function **`Ragdoll_PlayRollingGetups`** (returns bool; feeds `RollingGetup` in `S_CHT_GetUpMontages_IN`) | Its inputs (likely `Ragdoll_RollAmount`) and the literal(s) it compares against; any randomness. | The condition in one line. | Q3: `RollingGetup` rule. Default is "always false". |
| (d) | Event **`On_RagdollMode_Exit`** (called from `On_MovementModeChanged_PostFinalize` when the previous mode was Ragdoll) | The **FName literal on the `PoseHistoryName` pin of `OverridePoseHistoryFromOwningMesh`** (engine signature takes an `FName`: `PoseSearchLibrary.h:287`). Also: the literal on `SavePoseSnapshot` (doc 78 expects `Ragdoll`), what fills `MovementMode` in the `S_CHT_GetUpMontages_IN` Make Struct, and whether anything runs after a one-frame delay. | The `PoseHistoryName` string, the snapshot name, the MovementMode source. | Q4: history node name. C++ also refuses loudly if it guesses wrong. |
| (e) bonus, for SP3 | Event **`Try_MultiCharacterInteraction`**, same BP | The `PoseHistoryName` pin on **`MotionMatchMulti`** (probably the same string as (d)). See section 4, step SP3-R2. | The string. | SP3 harness. |

**What "report back" means:** paste the numbers/strings into the chat in a table like the one above. If a pin is driven by a
variable and not a literal, name the variable and where it is set.

---

## 2. M1 - Measurement data (`Content/Direction/profiles/{sit,traversal,paired_spacing}.json`)

### 2.1 Goal, gate, consumers

- **Goal:** three committed JSON files measured from the GASP clips, the way D9's gait profile was
  (`Content/Python/scripts/tools/measure_gait_profile.py`, VERIFIED: runs in the editor with `py "<path>"`, read-only, writes one JSON to `Saved/`).
- **Opens G-M**, which blocks E2 (place validator), H1 (leg-event offers) and F2b (moment slot spacing) (doc 75 section 2).
- **Directory state:** `Content/Direction/` holds only `direction_kinds.json`. `profiles/` does **not exist yet** (VERIFIED by Glob 2026-10-12).
  Create `C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\Direction\profiles\` when you copy the results in.
- **No consumer code exists yet.** `rg` over `theatre_py` finds no reader of `sit.json` / `traversal.json` / `paired_spacing`; the only
  trace is the C++-supplied `probed` seat heights (`querylib/get_shot_direction.py:20`). So **the field lists below are the
  proposal the E2/H1/F2b agents will read; they may amend them (bump `schemaVersion`)**. Nothing here is a ruling.
- **Fingerprint warning:** doc 66 section 6.3 lists "measured profiles content hash" as a `solverFingerprint` input. Once E2/F2b wire
  that in, editing these files drifts every take (soft badge). Regenerate deliberately; never hand-edit.

### 2.2 Split

| | |
|---|---|
| **YOU** | Run the three scripts in the editor; sanity-check against the numbers in 2.5; make the three decisions in 2.4; create `profiles/`, copy the JSON in, commit (agents do not use git). |
| **AGENT (ask for it)** | Write the scripts. Nothing else is needed from code. |

**Exact ask for the agent (unreal-engineer, sonnet per doc 75):**

> Write three read-only editor Python scripts in `Content/Python/scripts/tools/`, in the style of `measure_gait_profile.py`
> (`import unreal`, run with `py "<path>"`, non-dispatchable, one JSON per script written to `unreal.Paths.project_saved_dir()/TheatreProfiles/`,
> never into Content): `measure_sit_profile.py`, `measure_traversal_profile.py`, `measure_paired_spacing.py`. Schemas are in doc 79 section 2.3.
> Rules: (1) enumerate clips by READING the PSIA / chooser assets, never by constructing names (the names are inconsistent, see doc 79 2.6);
> (2) all vectors in the ACTOR frame (X forward, Z up, cm, degrees): the SIM mesh carries a -90 deg yaw (doc 77c), so convert from
> mesh component space and reproduce the spike's `CLIP NUMBERS` for `M_interaction_bench_into_F_Rfoot` (hand-off 395.65 cm, walk-in
> 165.00 cm/s, turn start 2.0972 s) before trusting anything else; (3) root track from the `M_...` AnimSequence with
> `AnimationLibrary.get_bone_pose_for_time(anim, "root", t, False)` (the gait script's proven call; `False` on purpose); (4) the warp windows and
> notify times come from the `AM_...` montage: if Python cannot reach `AnimMontage` notify events or `PoseSearchInteractionAsset.Items`, STOP
> and say so, and propose a C++ console command instead of guessing; (5) every JSON carries `schemaVersion`, `generatedAt`, the asset paths
> it read, and per-clip `warnings[]` (no root motion, missing bone `attach`, A/V roots further apart than 400 cm...); (6) end with a complete pasteable block.

### 2.3 Output files and fields

Units everywhere: **cm, degrees, UE basis (X forward, Y right, Z up), actor frame** (see the trap in 2.6). `schemaVersion: 1`.
Skeleton bones that exist (VERIFIED, `SKM_UEFN_Mannequin` name table): `root`, `pelvis`, `attach`, `spine_01`..`spine_05`, `neck_01`, `neck_02`, `head`, `clavicle_l`, `clavicle_r`, `foot_l`, `foot_r`.

#### `sit.json` (consumer: E2 validator; doc 66 section 8.1; ADR 67)

Source clips (VERIFIED on disk, `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Bench/`):
`M_interaction_bench_into_{F,BL,BR,L_090,R_090}_{Lfoot,Rfoot}` (+ `_Montage`), `M_interaction_bench_idle_loop` (+ `_Montage`),
`M_interaction_bench_out_to_stand` (+ `_Montage`). **Casing trap:** `BL` and `BR` use `LFoot` / `RFoot`; `F`, `L_090`, `R_090` use `Lfoot` / `Rfoot`.
There is **no straight-back (B) entry clip** (doc 66 section 8.1): a socket whose only clear approach is from behind is INVALID.

| Field | Meaning | Source |
|---|---|---|
| `entries.<F\|BL\|BR\|L_090\|R_090>.<Lfoot\|Rfoot>.clip` / `.montage` | asset names | enumerate, do not construct |
| `...walkInSpeedCmS`, `...handoffDistanceCm`, `...turnStartS`, `...settleS`, `...warpWindow {startS, endS}` | the numbers the S1 spike already logs as `CLIP NUMBERS` | root track + montage warp window |
| `...entryDisplacement {forwardCm, lateralCm, dzCm, yawDeg}` | root displacement from clip start to the warp-window end, in the **seat frame** | root track |
| `...approachPath [[x,y]...]`, `...maxLateralCm` | root path sampled every 0.1 s in the seat frame; the validator sweeps it plus agent radius for "approach clearance" | root track |
| `seat.attachZCm` | height of the `attach` bone above the root/ground at the warp-window end = the seat surface the clip was authored for | bone `attach` |
| `seat.seatedPelvisZCm`, `seat.standingPelvisZCm` | pelvis height at the end of `into`, and standing | pelvis track. Known: seated pelvis about 67.80 cm in the S1 run (ledger, SP1b) |
| `seat.depthCm` | root horizontal displacement into the sit (doc 66 "seat depth") | root track |
| `limits.verticalWarpRangeCm`, `limits.facingToleranceDeg` | how far the warp may move root vertically / rotate | **no measured source: lead decision D-M1a** |
| `anchorProbe.windowCm` | **R67-1 anchor-probe window**: the vertical probe against the anchor prim only, +/- this, around the click point | **lead decision D-M1b** |
| `source`, `warnings[]` | provenance | script |

#### `traversal.json` (consumer: H1 offers; doc 66 section 9, row C)

Source clips (VERIFIED on disk, `.../Animations/Traversal/`): `Mantle/AM_M_{Neutral,Relaxed}_Traversal_Mantle_1_0_{run,stand,walk}_F_{Lfoot,Rfoot}`,
`Vault/AM_M_Neutral_Traversal_Vault_1_0_{run_F_Lfoot, stand_F_Lfoot, walk_F_Rfoot}` (only three combinations exist), `Hurdle/AM_M_{Neutral,Relaxed}_Traversal_Hurdle_1_0_{run,walk}_F_{L,R}foot` and `..._{run,walk,stand}_F_V2_{L,R}foot`,
`Climb/AM_M_{Neutral,Relaxed}_Traversal_Climb_Start_2_5_{run,stand,walk}_F_{Lfoot,Rfoot}`, plus `Catch/...` (low/med/high; not offered in v1).
Selection logic lives in `CHT_TraversalMontages_Mover` (VERIFIED): a root chooser on `HasFrontLedge`, `HasBackLedge`, `HasBackFloor`, `ObstacleDepth`, `BackLedgeHeight`, `ActionType`, with nested choosers **`Mantles`, `Hurdles`, `Vaults`**, each keyed on **`ObstacleHeight`, `ObstacleDepth`, `Speed`, `MovementMode`**.

| Field | Meaning | Source |
|---|---|---|
| `clips.<montage>.{kind, style, entry, foot}` | kind = mantle/vault/hurdle/climb/catch; style Neutral/Relaxed; entry stand/walk/run | enumerate |
| `...attachHeightCm` | authored obstacle height = `attach` bone Z at the warp-window end, relative to ground | bone `attach`. Cross-check (ledger): vault 100.00, high climb 250.00 |
| `...windows[] {name, startS, endS}` | warp windows (vault: two `FrontLedge` windows, no `BackLedge`/`BackFloor`, ledger S1-V) | montage notify states |
| `...handoffDistanceCm`, `...entrySpeedCmS` | as in the vault run: 188.76 cm, 200 cm/s (ledger) | root track |
| `...endsOn` | `"top"` (mantle, climb) or `"landing"` (vault, hurdle) | root Z at clip end vs `attachHeightCm` |
| `offers[] {kind, minHeightCm, maxHeightCm, minDepthCm, maxDepthCm, speedBand, source}` | the offer bands H1 compares an obstacle against. **Depth is required**: the chooser keys on it, so a height-only table would offer a vault over a thick wall | read from the nested choosers |
| `spikeVerified` (per clip, bool) | true only for clips that passed a spike | from your logs (D-M1c) |

Bands already decoded (ledger, 2026-10-10, by an agent): **Mantle_1_0 (0,150], Climb_Start_2_5 (150,275]** in the `Mantles` chooser. Vault and Hurdle bands are **UNVERIFIED** (not recorded anywhere I read).
Which clips the chooser lists (VERIFIED, mixed): Relaxed mantles/hurdles/climbs (run/walk), Neutral vaults, Neutral climb `stand_F`. Spikes that passed used **Neutral** clips.

#### `paired_spacing.json` (consumers: F2b slot spacing, S3-P4; doc 66 section 8)

24 pairs (VERIFIED on disk): **shove** 4 (`PSIA_M_relaxed_ragdoll_shove_stand_{F,B,L,R}`), **tackle** 8 (`PSIA_M_relaxed_ragdoll_tackle_stand_{F,B,L,R}_{Lfoot,Rfoot}`), **takedown** 12 (`PSIA_M_relaxed_takedown_{Run,stand,Walk}_{F,B,L,R}`).
Roles are `Attacker` / `Victim` (VERIFIED in `S_CHT_CharacterInteractionPSDs_OUT`).

| Field | Meaning | Source |
|---|---|---|
| `pairs.<key>.{kind, entry, direction, foot, psia}` | key e.g. `shove_stand_F`, `tackle_run_B_Lfoot`, `takedown_walk_L`. `entry` is the **montage's** gait (tackle montages are `run`, the PSIA names say `stand`: doc 66 E1) | enumerate PSIAs |
| `...roles.<Attacker\|Victim> {animation, origin, warpWeightRotation, warpWeightTranslation}` | straight from `UPoseSearchInteractionAsset::Items[]` (`Animation`, `Role`, `Origin`, `WarpingWeightRotation/Translation`: `PoseSearchInteractionAsset.h:13-39`) | PSIA |
| `...victimInAttacker {xCm, yCm, yawDeg}`, `...distanceCm`, `...bearingDeg` | relative root transform at interaction start, from BOTH the PSIA `Origin`s and the A/V sequences' root tracks. Report both; warn if they differ by more than 1 cm | PSIA + sequences |
| `...contactTimeS` | the victim's `BP_AnimNotify_TriggerRagdoll` time where present (shove F: 1.1026 s, ledger) | victim montage notify |
| `...attackerFalls`, `...victimFalls` | tackle attackers ragdoll too (doc 78 T2); takedown/shove victims | notify scan |
| `...toleranceCm`, `...toleranceDeg`, `...toleranceSource` | **`UPoseSearchInteractionAsset` has no alignment-tolerance field (VERIFIED: `PoseSearchInteractionAsset.h:48-82`)**, so doc 71's fallback applies: 2.0 cm / 2.0 deg, source `"doc71 S3-P4 proposal"` | constant |

### 2.4 Decisions only you can make (no ruled number exists)

| # | Decision | Why it matters | Options (Claude's, not rulings) |
|---|---|---|---|
| D-M1a | `sit.json` `limits.verticalWarpRangeCm` and `facingToleranceDeg` | Doc 66 section 8.1 says "+/- the warp's vertical range / warp rotation range" but nothing measures them offline. Without them E2's height band and facing check have no limits. | (1) Conservative placeholder now (state the number in the file's `source`), tighten after a MontageSpike bench run at +/-10/20/30 cm seat heights watching S1-P3 and pelvis pop. (2) Run that bench sweep first (an extra spike run, not in M1). |
| D-M1b | `anchorProbe.windowCm` (R67-1) | Docs 66/67 only say "proposal: the profile's warp tolerance". The S1-P3 gate is 2.0 cm; a +/-2 cm window would flag any bench swept to a different height as INVALID, while the separate height band already catches too-high/low seats. | Pick a window sized for a blockout-sweep swap (the case R67-1 exists for), not for the warp's sub-centimetre error. Write the number and your reason in `source`. |
| D-M1c | Which clip styles H1 offers | Chooser lists mostly Relaxed; the passed spikes used Neutral. | Offer only `spikeVerified` clips in v1, add others after a spike each. |

### 2.5 Steps (YOU)

1. Wait for the agent's three scripts (names provisional: `measure_sit_profile.py`, `measure_traversal_profile.py`, `measure_paired_spacing.py`).
2. Open Theatre.exe or UnrealEditor with TheatreLocomotion mounted (the gait script's docstring names both).
3. In the console, ONE paste per script (each blocks the editor until done):
   `py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/Content/Python/scripts/tools/measure_sit_profile.py"` (then the other two).
4. Read the `[SitProfile]`-style summary lines in the log. Open the JSONs under `<Project>/Saved/TheatreProfiles/`.
5. **Sanity gates** (numbers already measured by spikes, ground at Z=15 on sc_02):

   | Check | Expected |
   |---|---|
   | `sit` `into_F_Rfoot` hand-off distance / walk-in speed / turn start | 395.65 cm / 165.00 cm/s / 2.0972 s |
   | `sit` seated pelvis Z | about 67.80 cm |
   | `traversal` vault `walk_F_Rfoot` `attachHeightCm`, hand-off, entry speed | 100.00 / 188.76 cm / 200 cm/s |
   | `traversal` climb 2_5 `attachHeightCm` | 250.00 |
   | `paired` `shove_stand_F` contact time | about 1.1026 s |
   | every pair | `distanceCm` between 50 and 400 (else a frame-convention bug) |

   Any mismatch beyond 0.5 cm means the frame convention is wrong: send it back, do not commit.
6. In the editor, read the nested choosers `Vaults` and `Hurdles` in `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/CHT_TraversalMontages_Mover` (double-click the asset, expand the nested chooser rows) and confirm the `offers[]` the script wrote. Those two bands are UNVERIFIED until you do.
7. Make D-M1a/b/c, then ask the agent to fill them into `source`.
8. Create `profiles/`, copy the three files in, commit.
9. Report: the three file paths, your D-M1 answers, and any warnings.

### 2.6 Risks and traps (M1)

- **Frame convention is the silent-wrong risk.** Wrong yaw gives plausible, wrong numbers (the sanity table is the guard).
- **Naming is inconsistent on purpose-built content:** takedown montages `AM_M_relaxed_takedown_Run_F_A` (capital R, F only) vs `..._run_B_A`, `..._run_L_A`, `..._run_R_A`; their sequences end `_A_` / `_V_`; tackle PSIAs say `stand`, montages say `run`; vault has only three clips. Read assets, do not build names.
- **Montage vs sequence:** root track from the `M_...` sequence; warp windows from the `AM_...` montage.
- The scripts write to `Saved/`, not Content. You copy and commit. No agent writes into `Content/Direction/profiles/`.
- Nothing here changes content or the fingerprint today; it will once the profiles hash is wired.

---

## 3. SP4 - Upper-body layer over the motion-matching ABP (gate G-S4)

### 3.1 Goal, gate, criteria

- **Goal:** show an upper-body layer can run over the locomotion ABP without changing the root or the lower body, and that the bake captures it.
- **Opens G-S4:** `lookAt` beats and talk gestures beyond timing-only. Today `lookAt` is `enabled: false` in `Content/Direction/direction_kinds.json`, with the reason "disabled until spike S4 (ADR 69)" (VERIFIED). On a pass, flipping that flag is the exit action (data change, agent or you).
- **Criteria (doc 71 S4):**

| ID | Measurement | Pass |
|---|---|---|
| S4-P1 | Root trajectory, layer off (a) vs on (b), same process | <= 0.001 cm |
| S4-P2 | `foot_l`, `foot_r` component-space positions (a) vs (b) | <= 0.5 cm max |
| S4-P3 | Layer applied: look-at, head forward within 5 deg of the target when inside neck limits; arm clip, `spine_03` / clavicle rotations within 2 deg of the clip | as stated |
| S4-P4 | Read-back of the bake shows S4-P3 in the cache | as stated |

- **If it fails (doc 71):** P1/P2 -> apply the layer AFTER the bake in the cache writer as an offline additive (look-at by an aim solve on baked joints): deterministic, cannot disturb locomotion. P3/P4 -> ABP/content work; `lookAt` and talk stay timing-only.

### 3.2 What I found that changes the plan (VERIFIED, name tables, 2026-10-12)

Doc 71 says the shipped ABP has no upper-body layer ("UNVERIFIED, the spike's first log line checks it"). Half true:

1. **`SandboxCharacter_Mover_ABP` already has an Aim Offset layer:** nodes `AimOffset`, cached pose `PreAimOffsetPose`, function `Update_AimOffset`, assets `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/AimOffset/BS_Neutral_AO_Stand_NoSmoothing` and `.../AO_Blend_Curve`. Its comment: **"Only enable the Aim Offset if the pawn is in the Strafe or Aim modes."** It is fed by `AimingRotation` (a field of `S_CharacterPropertiesForAnimation`, 77a pin list). It also has a `ControlRig` full-body IK (`CR_UEFN_Mannequin_FullBodyIK`) and several `ModifyBone` nodes.
2. **`E_RotationMode`** entries (VERIFIED): `OrientToMovement` (`NewEnumerator0`), `Strafe` (1), `Aim` (2).
3. **There is no arm/upper-body slot.** The ABP has one slot, `DefaultSlot`, full body ("Slot Node is where the traversal Animation Montages are injected", VERIFIED; SP-R said the same).
4. **`ABP_GenericRetarget`** (the VISIBLE mesh's ABP) contains only `RetargetPoseFromMesh` nodes and the `Retarget_Hand_*_BlendToSource` curves: no slot, no layered blend (VERIFIED). **No Manny-skeleton animation sequences exist** in `Characters/UE5_Mannequins` (Glob 2026-10-12), so any arm-clip test runs on the SIM (UEFN) side.
5. **UNVERIFIED and decisive for S4-P1/P2:** (i) what `BP_TheatreCharacter` currently feeds into `RotationMode` and `AimingRotation` (the Make struct has both fields; whether they are literals is not in the name table); (ii) whether switching `RotationMode` to Strafe/Aim changes the motion-matching database or gait (that would move the root and feet and fail P1/P2, which is exactly what the spike must show); (iii) whether the Aim Offset sits downstream of the pose-history collector (the cached pose name `PreAimOffsetPose` suggests so).

**Pushback on "a Theatre-owned ABP variant" as the first move:** duplicating the locomotion ABP forks a very large graph. Part A below costs zero new assets and tests look-at on the shipped layer. Part B (arm clip) is the only part that needs the variant.

### 3.3 Split

| | YOU | AGENT |
|---|---|---|
| Part A (look-at on the shipped Aim Offset) | read the two pins (3.4 step 1); rewire two pins after the agent's getters land (step 3); run | proxy getters + spike harness |
| Part B (arm clip, new slot) | duplicate the ABP, insert slot + layered blend, point a BP at it (3.5) | the same harness, `layer=slot` mode, using `PlaySlotAnimationAsDynamicMontage` |

**Exact ask for the agent (unreal-engineer, sonnet):**

> New spike file `Source/Theatre/Private/Blocking/TheatreUpperBodySpike.cpp` (+ command `Theatre.GenAnim.UpperBodySpike x y z [layer=off|aim|slot] [target=x,y,z] [runs=2]`, plus `.Cancel`), built on `TheatreGenAnimBakeCommon` like the other spikes. Do NOT edit `TheatreGenAnimBaker.cpp`, `TheatreShotSimSession.*` (B2 in flight, OQ13) or `TheatreMontageSpike.cpp`. If proxy getters are needed, keep the edit to `TheatreCharacterProxy.{h,cpp}` minimal and additive and tell me the exact lines (the ragdoll work has uncommitted edits in those files).
> Add proxy getters in the 77a style: `bool IsAimLayerActive() const` and `FRotator GetAnimAimingRotation() const` (BlueprintPure, Category "Theatre|Animation", NOT thread safe), default values identical to today's pin sources so an unset proxy is byte-identical.
> Measure and log, per step: root (a vs b), `foot_l`/`foot_r` component-space, head-forward vs target direction, `spine_03`/clavicle rotations vs the clip, notify/slot weights. First log line: whether the ABP has the aim-offset / slot nodes and what RotationMode/AimingRotation the pawn reported. Pass lines S4-P1..P4. Two runs in one process for the root diagnostic. End with a complete pasteable block.
> Trap to handle: a clip that carries root motion, played in a slot, still produces montage root motion; do not feed it to the root consumer (disable root-motion translation on the dynamic montage) or S4-P1 measures your own harness.

### 3.4 Part A steps - look-at on the shipped Aim Offset (no new asset)

**Asset:** `/TheatreLocomotion/Blueprints/BP_TheatreCharacter` (parent is `/Script/Theatre.TheatreCharacterProxy`, VERIFIED in 77a).

1. **Read first (no edit).** Open `Get_PropertiesForAnimation`. On the `Make S_CharacterPropertiesForAnimation` node, note what drives **Rotation Mode** and **Aiming Rotation** (literal? variable? a call?). Report both. This answers 3.2 item 5(i).
2. **Read the ABP gate (no edit).** Open `/TheatreLocomotion/Blueprints/SandboxCharacter_Mover_ABP`, function `Update_AimOffset`, and find where the Aim Offset is enabled (the "Strafe or Aim modes" check) and what else reads `RotationMode` (motion-matching database selection, `Get_StrafeWarpAlpha`, `Get_OrientationWarpingWarpingSpace`). Report what changes when Rotation Mode is not OrientToMovement. Close without saving.
3. **After the agent's getters exist** (they will show under **Theatre | Animation**, Target = self; pin/function names UNVERIFIED until built): in `Get_PropertiesForAnimation`, follow the 77a pattern (a bool and a Select, so enum entries are picked by NAME, never by number):
   1. Add the layer-active bool getter. Add a **Select**, drag its Return Value onto **Rotation Mode** first so it types as `E_RotationMode`.
   2. Wire the bool to the Select's Index. **False = the current source from step 1** (keep it exactly), **True = Aim** (or Strafe: pick the one step 2 shows is less disruptive; record which).
   3. Break the wire into **Aiming Rotation**, add the aiming-rotation getter, wire its Return Value there (when the layer is off it must return what the pin got before).
4. Compile, Save. **Do not tick Thread Safe** (77a section 0 applies).
5. Run the baseline gate bake (standing traps above): md5 `5ec6733d`, FRESH. If it drifts, the edit changed more than intended.
6. Run the agent's block with `layer=off` then `layer=aim`. Read S4-P1..P4.

### 3.5 Part B steps - arm clip in a new upper-body slot (only if you want talk gestures now)

This is doc 71's "Theatre-owned ABP variant". I can name the assets; I **cannot** verify where in the AnimGraph the slot belongs (the final-output chain is not readable from a name table): UNVERIFIED, you decide by looking.

1. In the Content Browser duplicate `/TheatreLocomotion/Blueprints/SandboxCharacter_Mover_ABP` to a new asset next to it (proposal: `ABP_TheatreUpperBody`; your call on the name/location).
2. Open the copy's AnimGraph. Find the node that produces the final locomotion pose (just before **Output Pose**).
3. Insert, in this order: **Layered Blend per Bone** with **Base Pose** = the existing pose, **Blend Poses 0** = a new **Slot** node named `UpperBody` whose source is the same base pose; layer setup **Bone Name = `spine_01`** (VERIFIED bone), Blend Depth 0. Keep Mesh Space Rotation Blend on.
4. Compile, Save. Do not edit the original ABP.
5. In a COPY of the BP you are testing (not `BP_TheatreCharacter`; proposal: `BP_TheatreCharacter_S4`, child of `BP_TheatreCharacter`), set **SkelComp > Animation > Anim Class** to the new ABP. The spike spawns that class by path: ask the agent for a `proxyclass=` argument so `DefaultTheatre.ini` (`SimulationProxyClass`, line 4 of `Engine/Source/Programs/TheatreEditor/Config/DefaultTheatre.ini`, VERIFIED) is NOT changed and the baseline bakes are not disturbed.
6. Test clip: no arm-only clip exists. Use any UEFN `M_...` sequence with visibly different arms, e.g. `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Shoves/M_relaxed_ragdoll_shove_stand_F_A` (VERIFIED to exist; it carries root motion, see the trap). The layered blend isolates the upper body.
7. Run `layer=slot` and read S4-P1..P4.

**Design note (alternative, not a ruling):** a procedural look-at (engine `Look At` node) on a copy of `ABP_GenericRetarget` would sit after the retarget on the VISIBLE mesh and cannot reach pose-search inputs by construction, so S4-P1/P2 hold trivially. It cannot test clips (no Manny clips). Mention it if Part A fails P1/P2 and you still want in-engine look-at.

### 3.6 Risks and traps (SP4)

- **Strafe/Aim may move the gait:** if P1/P2 fail in Part A, that is the answer (doc 71 response: post-bake additive), not a harness bug.
- **Root motion in a slot clip** (above).
- **Fingerprint:** `mesh=` and the rig parts are in the solver fingerprint (ledger, P3). A BP edit that changes the SIM mesh or rig drifts takes once; a pin rewire with value-identical getters did not drift in P1.
- **Proxy file collision:** getters touch `TheatreCharacterProxy.*`, which carries uncommitted ragdoll edits (git status). Sequence or merge deliberately.
- **Content approval:** Part A edits `BP_TheatreCharacter` (two pins). Part B adds a new ABP and a test BP. Neither touches GASP's original ABP.

---

## 4. SP3 - Pure Motion Matched Interactions for two Theatre pawns (gate G-S3)

### 4.1 Goal, gate, criteria

- **Goal (73-A5, RULED: "for v1 i would like to go with pure MM"):** can MMI pair selection **and its warping** run for two **Theatre pawns** (not the GASP Mover pawn) inside the fixed-step editor-world bake?
- **Opens G-S3**, which blocks F2b (MMI moments). Pair-search timeout **2 s RULED (Q10, "q10 2s fine")**: after eligibility, if MMI finds no pair within 2.0 s the moment fails loudly, no silent fallback.
- **Criteria (doc 71 S3):**

| ID | Measurement | Pass |
|---|---|---|
| S3-P1 | MMI runs at all: `Get_MMIResult` reports a selected pair for both within the 2.0 s window | yes, both, same step |
| S3-P2 | Same choice twice: chosen PSIA asset + variant across two same-process runs | identical |
| S3-P3 | Same alignment twice: both roots across the two runs, pre-ragdoll window | <= 0.001 cm |
| S3-P4 | Each root at interaction start vs the offline A-V relative transform for the chosen asset | within the clip tolerance (PSIA defines none: 2.0 cm / 2.0 deg, proposal) |
| S3-P5 | Live root at the warp-window end vs MMI's interaction transform | <= 2.0 cm, <= 2.0 deg |
| S3-P6 | Swapped spawn order vs baseline, both roots, pre-ragdoll | <= 0.001 cm (a failure = a cross-character race) |
| S3-P7 | V's ragdoll start (Theatre-triggered) vs the notify-track time of the chosen asset | +/- 1 step |
| S3-P8 | MMI's chosen asset, variant, start time, alignment error land in the island bake record and nowhere in the authored moment | as stated |

- **Failure responses (doc 71):** P1 (never selects) -> escalate to you (more of the GASP plumbing on the pawn, or un-defer hybrid/directed; moments stay labelled PLACEHOLDER). P2/P3 -> determinism defect (D12), escalate if unfixable. P4/P5 -> card warning, tune slot spacing from the profile. P6 -> explicit tick prerequisites between island members.
- **Scope this spike fixes:** shove (stand only), the doc 71 base case. Tackle (run only) and takedown (stand/walk/run) reuse it (doc 66 E1).

### 4.2 What I found (VERIFIED from name tables and headers, 2026-10-12) - this changes the shape of the work

Doc 71 assumed the pawn "makes itself available for an interaction each tick". That is **not** how GASP does it:

1. **GASP's MMI lives in `SandboxCharacter_Mover_Ragdoll`, not in the base Mover pawn or the ABP.** Names: `IA_Interact` -> `TryCharacterInteraction` -> `CheckForInteractableCharacters` (each tick) -> custom event **`Try_MultiCharacterInteraction`** (param `InteractionType`) -> custom event **`PlayCharacterInteractionAnimation`** (param `MultiCharacterInteractionResult`); state in `MMI_CurrentResult` and `Actors in Interaction`.
2. Its own comments (VERIFIED strings) describe the flow: evaluate the chooser for valid interaction databases ("Chooser Outputs Array contains roles which are defined on each row"); for each database build a query; add the initiator's **anim instance** with `InitiatorRoles`, each other character's anim instance with `TargetRoles`; call **`MotionMatchMulti`** and cache the result (one entry per character); for any result that is not the initiator, **set a tick prerequisite so the other actor's anim instance updates first (needed for IK) and disable collision between the actors**; then trigger a montage on each character from its result.
3. **Eligibility is GASP's own pre-filter, not MMI:** other `SandboxCharacter_Mover_Ragdoll` pawns within 2 m, within half a metre vertically, within 60 deg of forward, with a clear trace. Theatre does not need it: our eligibility is "both in slot" (doc 66 section 6.4). The pawn-type cast alone would fail on Theatre pawns.
4. **The ABP only reads the result:** it calls `Get_MMIResult` (on `BPI_SandboxCharacter_Pawn`) and uses `Result_Role`, `Result_RoleIndex`, `MMI_Constraints`, `Enable_MMI_IK`, `MMI_IK_Hand L/R Alpha/Target`, `bEnableWarp`, `bWarpUsingRootBone`, `Get_MMInterruptMode`, and implements `Update_MMIConstraints` / `Get/Set_InteractionTransform` (BPI `BPI_SandboxCharacter_ABP`). `BP_TheatreCharacter` already implements `Get_MMIResult` as a stub returning `PoseSearchBlueprintResult` (name table; stub body INFERRED).
5. **Chooser `CHT_CharacterInteractionPSDs`** (`.../Animations/Interactions/CHT_CharacterInteractionPSDs`): input struct `S_CHT_CharacterInteractionPSDs_IN {InteractionType (Name), Speed (float)}`; output `S_CHT_CharacterInteractionPSDs_OUT {InitiatorRoles = ["Attacker"], TargetRoles = ["Victim"]}`; databases `PSD_Interaction_Shove`, `PSD_Interaction_Tackle`, `PSD_Interaction_takedown_{Run,stand,Walk}`. The only Name literals seen are **`Shove`** and **`Takedown`**: whether there is a `Tackle` row is **UNVERIFIED** (read it, step SP3-R1). `Speed` selects the takedown gait, so the caller must pass the pawn's speed.
6. **The engine call is C++-reachable.** `UPoseSearchInteractionLibrary::MotionMatchMulti(TArray<FPoseSearchMotionMatchMultiQuery>, FName PoseHistoryName, FPoseSearchContinuingProperties, TArray<FPoseSearchBlueprintResult>&)` (`PoseSearchInteractionLibrary.h:98`, `POSESEARCH_API`, marked Experimental). `Theatre.Build.cs` already depends on `PoseSearch` (line 78), and doc 78 G14 established the chooser evaluation is reachable the same way. The slice of `MotionMatchMulti` I read (`PoseSearchInteractionLibrary.cpp:194-274`) does not touch `UPoseSearchInteractionSubsystem`, so the SP-R "subsystem may not tick in the editor world" kill-shot candidate **applies to the availability path (`MotionMatchInteraction`), not to GASP's `MotionMatchMulti` path** (the remainder of the function is unread: UNVERIFIED).
7. **There is no tolerance field on a PSIA** (VERIFIED, 2.3). Per-role `Origin` and warp weights are the data.

### 4.3 Decision for you: which path (2 minutes)

| | Path A (recommended) | Path B (what doc 75 literally says) |
|---|---|---|
| Mechanism | C++ harness runs chooser + `MotionMatchMulti`; the pawn stores the result in a C++ member | a **BP child** of `BP_TheatreCharacter` rebuilds GASP's `Try_MultiCharacterInteraction` node by node |
| Your content edit | ONE node in `BP_TheatreCharacter.Get_MMIResult` (return the C++ getter) | a new BP child with ~15-20 nodes copied from GASP, plus the same `Get_MMIResult` override |
| Risk | needs C++ getters on the proxy (touches files with uncommitted ragdoll edits) | wiring cannot be verified from name tables; easy to mis-copy a pin; harder to review |
| Same as precedent | yes: 77a/78 seam pattern (C++ does it, BP reads) | no |
| Pass criteria | identical | identical |

Pushback: Path B asks you to hand-copy a graph that I can only read as names. Path A keeps the logic reviewable. **Either is a lead-approved content change; the doc below gives both.** Tell the agent which you chose.

### 4.4 Split

| | YOU | AGENT |
|---|---|---|
| Reads (4.5) | all of them | none |
| Path A | the one-node BP edit (4.6) | proxy member + getter, `MotionMatchMulti` harness, montage play + root-motion consumption (reusing the S1 consumer), the 2.0 s timer, logging, determinism orchestration |
| Path B | the BP child (4.7) | same harness minus the search call; it reads the child's result |
| Runs | all (two runs + swapped order) | none |

**Exact ask for the agent (unreal-engineer, OPUS per doc 75: two coupled pawns on one clock):**

> New spike file `Source/Theatre/Private/Blocking/TheatreMmiSpike.cpp`, command `Theatre.GenAnim.MmiSpike x1 y1 z1 x2 y2 z2 [kind=shove|takedown|tackle] [speed=0] [order=ab|ba] [runs=2] [proxyclass=<path>] [trigger=notify]` plus `.Cancel`. Built on `TheatreGenAnimBakeCommon`; reuse the montage consumer's logic from the S1 spike by extracting it into a header if you must, but do NOT edit `TheatreGenAnimBaker.cpp`, `TheatreShotSimSession.*` (B2 S5-S7 in flight, OQ13) and tell me if you must edit `TheatreMontageSpike.cpp`. Keep proxy edits minimal and additive (ragdoll work is uncommitted there).
> Scenario (doc 71 S3): two proxies, V stands on slot V, A walks 300 cm to slot A and STOPS (shove is stand-only); eligible when both are in slot within 5.0 cm; from that step run the search each step until a result or **2.0 s (named constant)** then fail loudly. Search = evaluate `CHT_CharacterInteractionPSDs` with `{InteractionType, Speed}`, build one `FPoseSearchMotionMatchMultiQuery` per output row (Attacker = A's SIM anim instance, Victim = V's), `MotionMatchMulti`, `PoseHistoryName` = the string the lead reports. On a result play each role's montage through the S1 consumer at `SelectedTime`, tick prerequisites so the victim's anim instance updates first, disable collision between the two. V's ragdoll via `trigger=notify` (production path exists: `StartRagdoll`). Do NOT invent any interaction constraint: pass what `MotionMatchMulti` returns.
> Log, per step: sim time, step, each pawn's mode, chosen PSIA + variant + role + selected time, `Result_Role`/`RoleIndex`, root and pelvis, notify begin/end by class name. Pass lines S3-P1..P8. P2/P3 compare run 1 vs run 2; P6 compares `order=ab` vs `order=ba`. S3-P4 reads the lead's `paired_spacing.json` if present, else logs `S3-P4 SKIPPED (no profile)`. First log line: what the pawn BP exposes (`Get_MMIResult` return, `MMI_CurrentResult`). End with a complete pasteable block, cancel as a separate paste.

### 4.5 Reads (YOU; no edits; close without saving)

| Step | Asset | What to read | Report |
|---|---|---|---|
| SP3-R1 | `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/CHT_CharacterInteractionPSDs` | every row: InteractionType Name x Speed range -> database -> OUT roles. Is there a `Tackle` row, and what are the Speed bands for the three takedown databases? | a table (this fixes the E1 gait availability in `direction_kinds.json`, which today lists `shove` entries `["stand"]`, `takedown` `["stand","walk","run"]`, `tackle` `["run"]`, VERIFIED) |
| SP3-R2 | `SandboxCharacter_Mover_Ragdoll`, event `Try_MultiCharacterInteraction` | the `PoseHistoryName` pin on `MotionMatchMulti` and the `ContinuingProperties` input; what is stored into `MMI_CurrentResult` and `Actors in Interaction` | the string; the two answers |
| SP3-R3 | same BP, event `PlayCharacterInteractionAnimation` | how the montage is derived from the result (the cast `AsPose Search Interaction Asset`, which role's `Animation`, the starting position pin, the blend settings) | one paragraph |
| SP3-R4 | `SandboxCharacter_Mover_ABP` | where `Get_MMIResult` is called and what the ABP does with `Result_Role` / `MMI_Constraints`; **who calls `Update_MMIConstraints`** and where `Get_MMInterruptMode` comes from | one paragraph. This decides whether the pawn must implement anything besides `Get_MMIResult` (UNVERIFIED) |
| SP3-R5 | `/TheatreLocomotion/Blueprints/AnimNotifies/BP_NotifyState_MMI_MotionWarping` | what it reads to set the warp target (does it call the ABP's `Get_InteractionTransform`?) | one line. Decides how S3-P5 warping gets its target on our pawns |
| SP3-R6 | `PSIA_M_relaxed_ragdoll_shove_stand_F` (`.../Interactions/Shoves/`) | the `Items` list: Role, Animation (sequence or montage), Origin, warp weights | a screenshot. Confirms what the M1 script reads |
| SP3-R7 | `BP_TheatreCharacter` `Get_MMIResult` | what it returns today | one line |

### 4.6 Path A steps (content: one node)

**Asset:** `/TheatreLocomotion/Blueprints/BP_TheatreCharacter`.

1. Wait for the agent's proxy getter (it will appear under **Theatre | Animation**, Target = self; name UNVERIFIED until built; expected a pure `GetMMIResult` returning `PoseSearchBlueprintResult`).
2. Open function **`Get_MMIResult`** (implements `BPI_SandboxCharacter_Pawn`). Today: `FunctionEntry -> FunctionResult(Result)` with a default struct (INFERRED).
3. Add the getter, wire its Return Value into the **Result** pin of the FunctionResult node. Delete the old default only if nothing else uses it.
4. Compile, Save. Do not tick Thread Safe (same reason as 77a: the getter reads game-thread state).
5. Run the baseline gate bake: md5 `5ec6733d`. With no MMI active the getter must return the default struct, i.e. byte-identical behaviour.
6. Run the agent's block (`order=ab`, `runs=2`), then the swapped-order block.

### 4.7 Path B steps (content: a BP child)

**Asset to create:** child of `/TheatreLocomotion/Blueprints/BP_TheatreCharacter`, proposed name `BP_TheatreCharacter_MMI` in the same folder (your call). Do NOT change `SimulationProxyClass` in `DefaultTheatre.ini`; the harness takes `proxyclass=`.

1. Variables: `MMI_CurrentResult` (**PoseSearchBlueprintResult**, instance editable no), `ActorsInInteraction` (Actor array), `ChooserOutputsArray` (array of `S_CHT_CharacterInteractionPSDs_OUT`), `MotionMatchMultiQueries` (array of **PoseSearchMotionMatchMultiQuery**). Names mirror GASP's (VERIFIED).
2. Override **`Get_MMIResult`**: return `MMI_CurrentResult`.
3. Add a function `Theatre_TryMMI(InteractionType: Name, Speed: float, Others: Actor array)`. Node order from GASP's own comments (wiring INFERRED, compare against your SP3-R2 read):
   1. Make `S_CHT_CharacterInteractionPSDs_IN {InteractionType, Speed}`.
   2. **Evaluate Chooser** on `CHT_CharacterInteractionPSDs` (multi) -> fill `ChooserOutputsArray` (Make Chooser Evaluation Context, Add Object Input / Struct Input / Struct Input-Output, as in GASP).
   3. For each result row: Make `PoseSearchMotionMatchMultiQuery` with the row's Database; add `PoseSearchAnimContextRoles {AnimContext = SkelComp's anim instance, Roles = InitiatorRoles}` for self and one per other actor (their **SIM** `SkelComp` anim instance, `TargetRoles`); add to `MotionMatchMultiQueries`.
   4. **Motion Match Multi** (`MotionMatchMultiQueries`, `PoseHistoryName` = the SP3-R2 string) -> results.
   5. Cache into `MMI_CurrentResult` (this pawn's entry) and `ActorsInInteraction`.
   6. For each other pawn: add a tick prerequisite so its anim instance updates first; disable collision between the pawns.
4. The montage play and root motion stay in the harness (the proxy has no Mover; GASP's `PlayMoverMontage` path cannot run, SP-R). The harness calls `Theatre_TryMMI` by reflection.
5. Compile, Save. Baseline gate bake as in 4.6 step 5 (run with the default class: the child must not change it).

### 4.8 Steps to run (YOU, both paths)

1. Do the reads (4.5) and send the answers. Choose Path A or B. M1's `paired_spacing.json` should exist before you judge S3-P4.
2. Apply the content edit (4.6 or 4.7), build, run the baseline gate bake.
3. Run the agent's block twice in ONE editor process (S3-P2/P3), then once with `order=ba` (S3-P6). Cancel, if needed, as a separate paste.
4. Report the pass/fail lines S3-P1..P8 and, for P7, the notify time vs the ragdoll arm step.

### 4.9 Risks and traps (SP3)

- **OQ13 (doc 75):** SP1/SP3 harnesses and B2 touch the same fixed-step code. Plan default: new spike file over `TheatreGenAnimBakeCommon`, never `Baker.cpp`. B2 S5 is the next slice; if the agent needs the clock, sequence B2 first.
- **Proxy collision:** MMI result storage touches `TheatreCharacterProxy.*`, which holds uncommitted ragdoll edits. The agent must keep it additive and report the lines.
- **Determinism is the kill shot** (doc 75 section 6): two pawns on one clock; the other pawn's anim instance must update first (the prerequisite GASP adds, 4.2 item 2). A race shows up as S3-P6, not as an error.
- **MMI is Experimental in UE 5.8** (`PoseSearchInteractionLibrary.h:42`): "might be removed without warning". Record the engine version with the result.
- **The notify BPs that cast to `SandboxCharacter_Mover*` do nothing on our pawn** (doc 66 E2). The harness reads trigger/warp times off the asset; log every notify begin/end by class name (doc 71).
- **Montage auto blend-out:** for ragdoll-tagged victim montages the production consumer must disable auto blend-out (ledger 2026-10-12; deliberate deviation from GASP). The shove F victim blends out at 1.0833 s, before its 1.1026 s notify.
- **Options not in the plan:** none of the MMI preferences (direction/entry) can be fed to MMI unless `MotionMatchMulti`/the chooser accepts them; the chooser only takes `InteractionType` and `Speed`. So direction is **display-only** until a row/constraint exists (doc 66 section 8 flagged it as possible; this is now the evidence).
- **Content approval:** Path A edits `BP_TheatreCharacter` (one node). Path B adds a BP child. GASP assets are only read.

---

## 5. Report-back checklist

| Item | Send |
|---|---|
| Section 1 | the four (five) reads as a table |
| M1 | the three JSON paths, your D-M1a/b/c, sanity-check results, the Vault/Hurdle band read |
| SP4 | step 3.4.1/2 answers, then P1..P4 lines for `layer=off/aim` (and `slot` if done) |
| SP3 | SP3-R1..R7 answers, Path A or B, then P1..P8 lines |

---

## 6. UNVERIFIED items (every one)

1. ~~Whether Theatre.exe (vs a full UnrealEditor) can open the GASP Blueprints/ABPs for reading (sections 1, 3, 4).~~
   RESOLVED (lead, 2026-10-12): the reads and Blueprint/ABP edits need the **full UnrealEditor**, not Theatre.exe.
2. The text of your "preamble" for the baseline gate bake (not in any doc read).
3. Whether Python can reach montage notify/warp-window events and `UPoseSearchInteractionAsset.Items` (M1 scripts); fall back to a C++ console command.
4. M1 interaction-start definition for the A-V relative transform (t=0 vs `SelectedTime`); the script reports both.
5. Vault and Hurdle `ObstacleHeight`/`ObstacleDepth` bands and the Speed bands in `CHT_TraversalMontages_Mover` (only Mantle (0,150] and Climb (150,275] are decoded, by an earlier agent, not re-read).
6. Which foot variant the passed 1 m mantle and high-climb spike runs used (ledger names only `walk` / `high_walk`).
7. `sit.json` tolerances: `verticalWarpRangeCm`, `facingToleranceDeg`, `anchorProbe.windowCm` have no measured or ruled source (D-M1a/b).
8. What `BP_TheatreCharacter` feeds into `RotationMode` and `AimingRotation` today (SP4).
9. Whether the shipped Aim Offset sits downstream of the pose-history collector, and whether Strafe/Aim changes the gait (SP4-P1/P2).
10. Where in `SandboxCharacter_Mover_ABP`'s AnimGraph the new `UpperBody` slot belongs (SP4 Part B).
11. Whether anything beyond `Get_MMIResult` must be implemented on the Theatre pawn (who calls `Update_MMIConstraints`, source of `Get_MMInterruptMode`, what `BP_NotifyState_MMI_MotionWarping` reads) (SP3-R4/R5).
12. The `PoseHistoryName` literal(s) (reads (d) and (e)).
13. Whether `CHT_CharacterInteractionPSDs` has a Tackle row and its Speed bands (SP3-R1).
14. Whether `PSIA Items[].Animation` references sequences or montages, and what `Origin` holds in practice (SP3-R6).
15. Whether the rest of `MotionMatchMulti` (beyond `PoseSearchInteractionLibrary.cpp:274`) depends on `UPoseSearchInteractionSubsystem` ticking in the editor world.
16. Path B wiring (all node order is from comment text and names, not wires).
17. The exact names of the getters the agents will add (shown in the BP only after the build).
