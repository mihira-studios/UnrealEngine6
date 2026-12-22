# ADR 29 — Two-Bone Analytic IK for End-Effector Correction (Rev of ADR 28 D3)

**Status:** Proposed — awaiting lead ratification. **Supersedes D3 only** of
`28-ADR-skeleton-retarget-and-layer-placement-rev2-bone-map-fk-transfer.md`. ADR 28's D1 (bone-map FK
transfer), D2 (rest-pose proportional root scaling), and D4 (biped-only v1 scope) are INHERITED verbatim
— restated below for context, not reopened.
**Forcing ruling (project lead, 2026-08-17):** the two-bone analytic IK solve ADR 28 D3 named as a
possible *future* upgrade trigger is now the actual v1 correction mechanism, not deferred. Direct call
to `AnimationCore`'s two-bone IK math (native UE, no Control Rig asset, no AnimBP, no persistence) —
consistent with the same "no persistent .uasset" constraint already enforced against IK Retargeter in
ADR 28's Verification section.
**Context version:** UE 5.8.0, this checkout. Verification performed 2026-08-17 by `unreal-engineer`
against `Engine/Source/Runtime/AnimationCore` and `Engine/Source/Runtime/AnimGraphRuntime`.

## Verification

1. **`AnimationCore::SolveTwoBoneIK`** — `Engine/Source/Runtime/AnimationCore/Public/TwoBoneIK.h:29`
   (position-only overload), impl `Engine/Source/Runtime/AnimationCore/Private/TwoBoneIK.cpp:70-184`.
   Pure analytic vector math: takes `const FVector&` `RootPos, JointPos, EndPos, JointTarget, Effector`
   plus `double` limb-length/stretch params, returns `OutJointPos`/`OutEndPos` by reference. **No
   `FBoneContainer`, no `USkeletalMeshComponent`, no ticking context anywhere** — safely callable from a
   batch/offline Python bake pass with plain position data, exactly the constraint this design needs.
   - `JointTarget` semantics, header comment `TwoBoneIK.h:21`: *"Joint Target position (where joint is
     facing while creating plane between joint pos, joint target, root pos (rotate-plane ik))"* — a
     **world-space point**, not a bend-plane normal; the impl derives the plane from it
     (`JointPlaneNormal = DesiredDir ^ JointTargetDelta`, `TwoBoneIK.cpp:106`).
   - **Unreachable target:** clamps analytically, never NaN — `TwoBoneIK.cpp:147-151`: if
     `DesiredLength >= MaxLimbLength`, positions are set directly along `DesiredDir` at full extension.
   - **Degenerate/collinear case:** handled internally, not a caller obligation —
     `TwoBoneIK.cpp:99-123`: if `JointTarget` coincides with `RootPos`, hardcodes a `(0,1,0)` bend
     direction; if the joint-plane normal is near-zero (pole collinear with root→effector), calls
     `DesiredDir.FindBestAxisVectors(...)` to pick an arbitrary-but-valid perpendicular. Always produces
     a valid bend, never a crash — but the chosen bend side in the collinear case is arbitrary, not
     anatomically informed. This is named as D3's one real new limitation below.

2. **`UKismetAnimationLibrary::K2_TwoBoneIK`** — `Engine/Source/Runtime/AnimGraphRuntime/Public/KismetAnimationLibrary.h:36-48`,
   impl `Engine/Source/Runtime/AnimGraphRuntime/Private/KismetAnimationLibrary.cpp:30-33`. `UFUNCTION(BlueprintPure)`
   on `UKismetAnimationLibrary : public UBlueprintFunctionLibrary` — the exact shape UE's Python plugin
   auto-exposes with zero extra C++. Body is a **direct passthrough** to `AnimationCore::SolveTwoBoneIK`
   — same pure-position parameters, no bone indices, no component reference, no `FBoneContainer`.
   **Module: `AnimGraphRuntime`** — a core Engine runtime module, not a `.uplugin`, therefore **not
   subject to Theatre.exe's `EnablePlugins` allowlist gate at all** (that gate governs `.uplugin`
   descriptors only — the exact trap ADR 25 got burned checking for `IKRig`). Confirmed unconditionally
   loaded: `Engine.Build.cs:265-267` (`DynamicallyLoadedModuleNames.Add("AnimGraphRuntime")`, comment
   "needs to be listed in an always-included module") and `LaunchEngineLoop.cpp:4452`
   (`FModuleManager::Get().LoadModule(TEXT("AnimGraphRuntime"))`), on the exact `GEngineLoop.PreInit`
   path Theatre.exe calls (`TheatreEditorRun.cpp:508`). This is a strictly stronger availability
   guarantee than IKRig ever had — no plugin-allowlist question exists here at all.

3. **Verdict: no new `UTheatreStatics` C++ wrapper is required.** `unreal.AnimGraphLibrary.two_bone_ik(...)`
   (class `ScriptName="AnimGraphLibrary"`, function `ScriptName="TwoBoneIK"` per the header's meta tags)
   is reflected to Python today, unconditionally available, zero new C++. This is an even purer
   "Python/USD, no new engine surface" story than ADR 28's own D3 (which needed no C++ either, but this
   confirms the two-bone-IK upgrade doesn't reintroduce any C++ dependency).
   - **One honest, named gap, not silently assumed:** the exact Python call/return shape for the two
     `FVector&` out-params (`OutJointPos`, `OutEndPos`) — almost certainly a 2-tuple return in
     declaration order, but **not confirmed by reading source alone**. This is a **required
     pre-implementation check**: confirm the exact call signature and return shape at the Theatre Python
     console (`Theatre.TheatreExecutePythonCmd` or a direct `import unreal; unreal.AnimGraphLibrary.two_bone_ik(...)`
     probe) before `theatre_py` code is written against it — the same "named prerequisite, not silently
     assumed" discipline ADR 25 used for its own open items.

## Inherited from ADR 28 (D1, D2, D4 — not reopened)

**D1 (bone-map FK transfer)**, `28-ADR-...md` §D1: hand-authored per-character JSON (`schema_version`,
`root_joint`, `scale_reference`, `bone_map`, `contacts`), applied as bone-name FK rotation copy against
master's authored `joints` order. Unmapped joints hold rest pose every frame; incomplete/invalid maps
fail loudly at load time.

**D2 (rest-pose proportional root scaling)**, `28-ADR-...md` §D2: `proportion_ratio =
char_chain_length / proxy_chain_length` computed once per character pair from each skeleton's static
`restTransforms` along the declared `scale_reference` chain, applied to the root/pelvis joint's
per-frame world-space translation delta. Accumulation is anchored to the production character's own
rest-pose/scene-placed root position at frame 0 of the take — never Manny's world position. D2 fixes
gross path/stride magnitude only; it does not fix per-joint reach drift from differently-proportioned
limb segments — that gap is what D3 (this ADR) closes.

**D4 (v1 scope, unchanged)**, `28-ADR-...md` §D4: biped/human-comparable kinematic topology only
(clear hip→knee→ankle / shoulder→elbow→wrist chains), exactly one designated contact joint per limb.
Non-biped characters remain explicitly out of v1 scope.

## What this ADR replaces (ADR 28's old D3, for contrast)

Old D3 used a parent-joint translate-only nudge: capture Manny's contact-joint world positions + plant
flags during rehearsal; snap mark-arrival frames to the nearest plant-flagged frame within ±3 frames
(logged fallback if none nearby); compute `delta = target_world_position - actual_world_position` after
reading the post-D1+D2 pose; apply `delta` as a translation on the contact joint's `char_parent_joint`;
blend in/out over a few frames. **Named cost, now retired, not carried forward:** the parent-translate
approach was not a rigid transform of the parent chain — it stretched/compressed the segment between
`char_parent_joint`'s own parent and `char_parent_joint` by `|delta|`, which ADR 28 flagged as a trigger
for a future two-bone-IK upgrade. That upgrade is what this ADR now ships as v1. The stretch caveat and
the "future trigger" framing are dropped entirely — they no longer apply, because two-bone IK preserves
both limb-segment lengths exactly by construction: it solves for a position given fixed segment lengths,
it does not translate a rigid sub-chain by a delta vector.

## Decision — new D3: two-bone analytic IK correction

**Mechanism (Python/USD only, zero new C++):**

1. **Capture and correction-frame selection are unchanged from ADR 28's old D3, steps 1-2.** Manny's
   contact-joint world positions and plant flags are captured during rehearsal by the existing
   `FWaypointCaptureWorker`-style per-frame capture (extended with these fields, per ADR 28). Every
   mark's declared arrival frame is a mandatory correction frame, snapped to the nearest plant-flagged
   frame within a small window (±3 frames, two-way tunable), with a logged fallback to the literal mark
   frame if none is found nearby. This produces, for each correction frame, a `target_world_position`
   for the effector joint (foot/hand), already expressed relative to D2's corrected root position for
   that frame — identical to before. What changes is only what happens next with that target.

2. **Read the pre-correction chain geometry** (Python, via the same `UsdSkel.SkelQuery.ComputeJointWorldTransforms`
   pattern already used elsewhere in this design). After D1+D2 have produced the transferred+scaled pose
   (written to a temp/scratch stage bound to the production skeleton), read the production character's
   own three chain joint world positions at the correction frame:
   - `RootPos` — the proximal joint of the 2-bone chain (e.g. `upper_leg_L`/thigh), already fixed by
     D1+D2 and **not modified by this solve**.
   - `JointPos` — the mid joint (e.g. `lower_leg_L`/knee), the FK-copied, pre-correction position. This
     is what carries Manny's actual performed bend shape into the solve.
   - `EndPos` — the effector (e.g. `foot_L`), also pre-correction.

3. **Pole vector: `JointTarget = JointPos`** (the pre-correction mid-joint position itself), not a
   separately-derived point and not Manny's raw captured position. The pole hint must live in the same
   coordinate space as `RootPos`/`EndPos` (the production character's post-D1+D2 world space) for
   `SolveTwoBoneIK`'s plane math to be meaningful — Manny's raw captured world position lives in a
   different rig, different scale, different placement, and using it directly would require its own
   separate proxy→production space mapping just to compute a pole hint, duplicating work D1+D2 already
   did. `JointPos` is the bone-map-transferred, rest-pose-scaled result of Manny's own performed
   knee/elbow position (that is what D1's FK-copy produced), so using it directly as `JointTarget`
   reflects Manny's actual performed bend direction with no extra conversion and no new ambiguity.
   Geometric check, not hand-waved: `JointTarget` only needs to place `RootPos`, `JointTarget`, `EndPos`
   in a non-degenerate configuration to define a bend plane on the correct side, and `JointPos` — being
   the real elbow/knee position with a real bend already in it — satisfies that by construction, except
   in the vanishingly rare fully-straight-limb case named in Consequences below.

4. **Solve and apply.** Call `AnimationCore::SolveTwoBoneIK` (via `unreal.AnimGraphLibrary.two_bone_ik`)
   with `RootPos, JointPos, EndPos, JointTarget=JointPos, Effector=target_world_position`, and
   `bAllowStretching=False` (D2 already owns magnitude; there is no reason to allow stretch here). Take
   `OutJointPos, OutEndPos` and convert the two corrected world positions back into local joint
   rotations for the two proximal chain joints (`char_parent_joint` and its child, the mid joint) against
   the fixed segment lengths, and write those as the corrected local rotations for those two joints at
   the correction frame — replacing D1's raw FK-copied rotations for just those two joints, at just the
   corrected/blended frames.
   - **Position→rotation conversion must preserve twist, not just aim.** A raw look-at conversion from
     three positions determines each bone's *swing* (the direction it points) but leaves the *twist*
     (rotation about the bone's own long axis) as a free choice of "up-vector" convention — and an
     arbitrary up-vector choice would silently change the character's visible limb roll even though the
     joint *positions* are correct. The conversion must instead do a swing-twist decomposition against
     each joint's pre-correction (D1) local rotation, keep the pre-correction **twist** component
     unchanged, and replace only the **swing** component to aim at the corrected child position. This is
     a concrete addition to the mechanism beyond what a bare "convert positions to rotations" instruction
     would specify, named here so it is not silently guessed at implementation time.
   - **The effector joint's (foot/hand's) own local rotation is left completely untouched.** Two-bone IK
     by definition only repositions the two proximal joints; it never touches the end joint's own
     orientation — so the foot's FK-copied orientation (already visually consistent with ground/surface
     contact) is preserved exactly, inheriting the same property the old nudge approach had, for free.
   - **Segment-length preservation is now exact, by construction, not "bounded."** `SolveTwoBoneIK`
     solves for a position given the chain's fixed segment lengths (from `RootPos`↔`JointPos` and
     `JointPos`↔`EndPos` distances at call time) — there is no stretch/compression artifact at all,
     because the algorithm's entire contract is "find a valid pose with these exact segment lengths that
     reaches (or gets as close as analytically possible to) this target." This holds because D1's FK
     rotation-copy never alters bone lengths (only orientations change; translations are the rig's static
     rest-pose offsets) — the lengths read off `RootPos`/`JointPos`/`EndPos` are therefore the production
     character's true rest-pose segment lengths, every frame. This is why ADR 28's stretch caveat and
     "future upgrade trigger" framing are retired here, not carried forward — the upgrade already
     happened.

5. **Blend, don't pop — unchanged from ADR 28.** Ease the corrected two-joint rotations in/out over a
   short window around each correction frame; outside any blend window, the pose is pure D1+D2 (rotation
   copy + scaled root), matching Manny's swing-phase shape exactly, which remains correct since swing
   frames were never part of the mark-hitting guarantee.

**New limitations this mechanism actually has (replacing the retired stretch caveat, not leaving the ADR without a stated cost):**

- **Unreachable target → analytic clamp to full extension, not a silent miss.** `SolveTwoBoneIK` already
  guarantees no NaN/garbage when `target_world_position` is farther from `RootPos` than the chain's total
  segment length — it clamps to full extension along the direct line. Treat this as non-fatal but not
  silent: log a per-mark warning whenever the requested effector distance exceeds the chain's max reach
  by more than a small tolerance (default 1% of max reach, two-way tunable), because a clamped result
  means the corrected foot/hand does **not** actually land on the mark for that frame — a fact a human
  reviewing the bake needs surfaced, not silently absorbed. D2's proportional scaling reduces how often
  this fires but does not guarantee it never fires (an oddly-proportioned character, or a target near
  `sqrt(thigh² + calf²)`, can still exceed it at correct scale).
- **Near-collinear pole degenerates to an arbitrary (but valid, never-crashing) bend side.** If the
  corrected target drives the chain toward a fully straight configuration such that `RootPos`,
  `JointPos(=JointTarget)`, `EndPos` become collinear, `SolveTwoBoneIK`'s own internal fallback
  (`FindBestAxisVectors`) picks a stable-but-arbitrary perpendicular for the bend plane — the knee/elbow
  could in principle pop to an anatomically-unexpected side for that single frame. This is genuinely rare
  and non-systematic (unlike the old nudge approach's *constant* per-correction stretch cost, this only
  manifests in a narrow geometric edge case — a fully straight limb at a contact/mark frame is atypical
  for human stance/reach poses, and D2 already keeps the corrective delta small) — named, not hidden.
- **Twist-decomposition dependency (new, named during this review, not in the original task framing).**
  The fidelity of the corrected limb's visible roll depends on the swing-twist split described in step 4
  being implemented correctly against each joint's own local rotation axis convention (which differs by
  rig/DCC export). Get the twist axis wrong and the limb will still *reach* the mark exactly (position is
  IK-guaranteed) but may visibly roll wrong at the corrected frames. This is an implementation-detail risk,
  not a mechanism-level flaw, but it is exactly the kind of thing a "convert positions to rotations" one-
  liner would silently get wrong if under-specified, so it is called out as a concrete pre-implementation
  requirement rather than left implicit.

## Rejected alternatives

**(a) Keep the parent-translate nudge (old D3) now that two-bone IK is confirmed cheap.** Rejected. Once
`SolveTwoBoneIK`'s zero-new-C++, unconditionally-available, stretch-free properties are all confirmed
(Verification §1-3), there is no remaining advantage to the nudge — it was only ever the fallback design
because a correction mechanism's engine-availability and cost were unverified at ADR-28 time. Keeping it
now would mean deliberately shipping a known, structural stretch artifact (the segment between
`char_parent_joint`'s own parent and itself compresses/stretches by `|delta|` on every correction) when a
mechanism that eliminates it entirely is confirmed available at equal implementation cost (both are
pure-Python, no new C++, no persistent asset). No plausible cost model favors the nudge anymore.

**(b) Allow `bAllowStretching=True` to soften the unreachable-target case instead of clamp+log.**
Rejected. Silently absorbing an unreachable mark by stretching the limb reintroduces exactly the
"plausible-looking but silently wrong" failure mode this whole design exists to prevent: a stretched leg
that *looks* like it reached the mark, with no signal to the reviewer that anything is off, is worse than
a clamped leg that visibly falls short and is logged. Clamp+log is honest; stretch-to-fit is not. (This
also reopens the exact stretch artifact D3 exists to eliminate, just relocated from "every correction" to
"only unreachable corrections" — a smaller blast radius, but the same category of silent error, so it is
rejected on the same grounds, not merely a lesser version accepted.)

## Consequences

**Positive**
- Segment-length preservation is now **exact, eliminated**, not "reduced" or "bounded" — `SolveTwoBoneIK`
  solves for fixed segment lengths by construction; there is no stretch/compression artifact left to
  bound.
- **Zero new C++**, a further simplification versus ADR 28's own D3 (which was already C++-free): no new
  `UTheatreStatics` entry point, no plugin-allowlist question (confirmed moot — `AnimGraphRuntime` is a
  core, always-loaded Engine module, not a `.uplugin`), nothing to build or ship beyond `theatre_py`
  changes.
- The foot/hand's own FK-copied orientation is preserved exactly at corrected frames, same as before —
  no regression on ground/surface-contact plausibility.
- Failure modes (unreachable target, near-collinear pole) are both bounded and analytically well-behaved
  (clamp or stable-arbitrary-perpendicular) — never NaN, never a crash, in either engine code or the
  Python bake pass built on top of it.

**Negative**
- Introduces a genuinely new (if rare) failure mode the old nudge did not have: near-collinear-pole bend
  ambiguity at fully-straight-limb correction frames. Named and accepted as a materially smaller cost
  than the nudge's *systematic* per-correction stretch.
- Introduces an implementation obligation the old nudge did not have: correct swing-twist decomposition
  per rig convention when converting corrected joint positions back to local rotations. Get this wrong
  and positions still land correctly (IK-guaranteed) but visible limb roll can be wrong — a subtler bug
  class than the nudge's, which had no rotation-reconstruction step at all.
- Door classification: this decision is a **two-way door** in the mechanism sense — it is pure Python
  logic over baked USD data, no schema change, no persistent asset, fully swappable for a different
  solve later without migrating anything already authored. The lead's forcing ruling elevates it from
  "future option" to "v1 default" in scheduling terms only; it does not make the choice structurally
  harder to reverse than old D3 was.

**Deferred (named, not silently dropped)**
- Exact Python call/return shape of `unreal.AnimGraphLibrary.two_bone_ik(...)` — required
  pre-implementation console probe (Verification §3).
- Swing-twist decomposition convention per rig/DCC export — required pre-implementation check against at
  least one real character's joint local-axis convention before `theatre_py` code is written against it.
- Unreachable-target tolerance (default 1% of max reach) and correction-frame snap window (±3 frames) are
  both two-way tunables carried over/introduced here; no need to block ratification on their exact values.

## Ratification checklist for the lead

1. [ ] Confirm supersession scope: this ADR replaces **D3 only** of ADR 28; D1/D2/D4 stand as ratified
   and are not reopened by this document.
2. [ ] Confirm the forcing ruling as recorded in the header (two-bone IK is v1, not deferred) is
   correctly captured.
3. [ ] Ratify the pole-vector rule: `JointTarget = JointPos` (pre-correction mid-joint world position in
   production-character post-D1+D2 space), not Manny's raw captured position and not a separately
   computed point.
4. [ ] Ratify `bAllowStretching=False` and the clamp+log policy for unreachable targets (Rejected
   Alternatives §b) over stretch-to-fit.
5. [ ] Ratify the swing-twist decomposition requirement for position→rotation conversion (Decision §4,
   Consequences/Negative) as a hard implementation requirement, not an optional nicety.
6. [ ] Acknowledge the near-collinear-pole limitation as accepted residual risk (rare, non-systematic,
   never crashes) rather than a blocking defect.
7. [ ] **Pending, not ratifiable yet:** exact Python call/return shape of
   `unreal.AnimGraphLibrary.two_bone_ik(...)` — must be confirmed at the Theatre Python console before
   `theatre_py` implementation begins; record the confirmed signature back into this ADR (or a follow-up
   note) once checked.
8. [ ] **Pending, not ratifiable yet:** swing-twist axis convention confirmed against at least one real
   production character rig before implementation begins.
9. [ ] Confirm default tunables (±3-frame snap window, 1%-of-max-reach clamp-warning tolerance) are
   acceptable defaults, understanding both are two-way and revisitable without a design change.
