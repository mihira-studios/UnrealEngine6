# 71 — Spike plan: montage hand-off (R2), ragdoll fall (R8), two coupled characters, upper-body layer

Status: **PLAN ONLY** (Architect, 2026-10-06). The lead runs the spikes (RULED 65-R2 / 65-R8 make S1 and S2 gates;
lead owns builds and visual QA). The unreal-engineer writes each spike's console command block later, as one
complete pasteable block (memory: full command blocks, never deltas). Architecture: doc 66 §7. Every threshold below
is an **Architect proposal** unless it cites a ruling; the lead may change any of them before a run.

**Revision 2 (2026-10-06): folds in doc 73.** Adds **S0-D** (ground-probe diagnostic, 73-A2) as the first run;
**S3 re-scoped to pure MMI** (RULED 73-A5); spikes that bake a full take use the 73-A1 sim range.

**Revision 3 (2026-10-08): SP-R findings + lead rulings. These amendments WIN over the body below.**
- **R71-3a (RULED, the lead: "yes"): new spike row S1-V, vault**, run AFTER S1 passes. It replaces the body's
  unmeasured "Variant V" (S1 setup step 4).
  - Scope: the GASP vault/hurdle montages (TheatreLocomotion `Traversal/Vault`, `Hurdle`). Theatre picks the montage
    and sets the warp targets itself (FrontLedge / BackLedge / BackFloor as each montage's name table lists them),
    replacing GASP's `AC_TraversalLogic` ledge traces + `CHT_TraversalMontages_Mover` chooser, which need a
    Mover/CMC component the proxy lacks. The leg's Path = direct over a ~0.9 m box (the H gate obstacle).
  - Pass:
    - **S1V-P1** each warp target is reached ≤ 2.0 cm / 2.0° at its window end;
    - **S1V-P2** the root never passes below the box top inside its footprint (clearance);
    - **S1V-P3** the landing hand-off has the S1-P4 continuity;
    - **S1V-P4** determinism ≤ 0.001 cm;
    - **S1V-P5** the read-back verify passes.
- **R71-3b (RULED, the lead: "yes"): S2-P5 amended.** GASP picks the get-up by pose search (`CHT_GetUpMontages` +
  `PSD_GetUp`, schema `PSS_Ragdoll`), NOT by face-up/face-down orientation. New pass: for each of the 4 trials,
  Theatre's chosen get-up montage AND start time equal what GASP's own chooser/pose-search returns for the same
  final ragdoll pose.
- **SP-R facts the spikes must use** (detail in `.crew/RUN-STATE-directed-blocking.md`, "SP-R DONE"):
  - the proxy has NO movement component, so the root-motion consumer is Theatre's;
  - one ABP slot, `DefaultSlot`;
  - GASP content lives in the TheatreLocomotion plugin;
  - the sim mesh is SKM_UEFN_Mannequin (from `UTheatreStageSettings::SimulationSkeletalMesh`), not SKM_Manny;
  - the ragdoll uses PhysicsControl in GASP, and the proxy has none;
  - `UPoseSearchInteractionSubsystem` may not tick in the editor world (S3 kill-shot candidate, inference).

**Common setup for all**
- Stage: `cor` greenfield, `sc_01` (memory: fair game; **bb3 sq01 is off-limits**).
- Bake harness: the existing fixed-step machinery of `UTheatreGenAnimBaker` — `FFixedStepClock` engaged at
  fps × 3 = 72 Hz (`TheatreGenAnimBaker.cpp:1110`, D16(11)), proxy spawned **one core tick after** the fixed step is
  on (doc 53 §12.9 req 1), strict off-dt abort (`:1480-1486`), step/sample alignment assert (`:1504-1510`),
  capture via `CaptureSourceFrame` (`:1511`), ground traces excluding stand-ins (§12.9 req 4).
- Proxy: `ATheatreCharacterProxy` (`APawn`, `TheatreCharacterProxy.h:53`) via `SimulationProxyClass` = the BP child,
  SKM_Manny, `SandboxCharacter_Mover_ABP`, thread-safe update on.
- Per-step log line, every spike: step, sim time, driver mode, montage name + position + blend weight, root-motion
  delta extracted / consumed (translation cm, yaw deg), actor transform, pelvis world position, **every notify and
  notify-state begin/end by class name** (E2: `BP_AnimNotify_TriggerRagdoll`,
  `BP_NotifyState_OverrideCapsuleCollision`, `BP_NotifyState_OverrideMovementMode`,
  `BP_NotifyState_MMI_MotionWarping`, `BP_NotifyState_MMI_IK` — record whether each fires and whether it changes
  anything on our pawn).
- Determinism diagnostic (D12/D14): two runs in one process, **root trajectory only**, ≤ 0.001 cm, except inside
  ragdoll windows (RULED 65-R8 accepts variance there).
- Run S0-D first: every later spike's ground heights are untrustworthy until the sphere mechanism is confirmed or
  killed. Until the S0-D fix lands, S1–S4 place no mark/socket handles near a measured foot (spawn from console
  coordinates, not from handles).
- Sim range for any spike that bakes a whole take: `[first − 5 s, max(last + 5 s, settle)]`, hard cap `last + 15 s`
  (RULED 73-A1). Record whether the cap was hit.

---

## S0-D — Ground-probe diagnostic: does the driver stand on the mark spheres? (73-A2, accepted; run FIRST)

**Mechanism under test (read from source, not observed):** mark handles are `QueryOnly` + `ECR_Ignore`
(`TheatreGenAnimMarkHandle.cpp:36-37`), but the driver's ground probe is `LineTraceSingleByObjectType`
(`TheatreNavDriverComponent.cpp:676`), which ignores channel responses; the ignore list is only the owner and
characters (`:655-664`). Predicted symptom (the lead's report): a small drop at the start mark and a small rise at
the goal.

**Setup.** One GenAnim take (today's code — Route does not exist yet) on cor sc_01: START and GOAL marks with handles
spawned (card open), a 300 cm leg. Bake once with handles present; bake again with the card closed (handles
destroyed) as the control.

**Measurement.** On every settle/ground trace: log `Hit.GetActor()`, `Hit.GetComponent()`, hit Z, and the ground Z
of a second trace restricted to the USD stage actor's components. Plus the baked root height at START and GOAL vs
that stage-ground Z.

| ID | Pass condition (= mechanism confirmed) |
|---|---|
| S0-D-P1 | With handles present, at least one settle hit at START/GOAL names a mark-handle actor/component |
| S0-D-P2 | Root height at START/GOAL exceeds stage ground by roughly the sphere's top (≈ 15 cm, `TheatreGenAnimMarkHandle.cpp:18`) with handles, and is within 1 cm without them |

**Outcome.** Confirmed → implement doc 66 §7.5 (stage-geometry-only probe, `NoCollision` handles, 1 cm root-height
regression check in the bake). Killed (no handle hits) → the drop/rise has another cause; the log's actor names
are the next lead; §7.5's allow-list probe still ships (it removes the whole class), but the bug stays open.
**Also record (doc 66 Q9):** whether the Theatre.exe shell can still select and drag a handle whose collision is
`NoCollision` (hit-proxy selection) — one manual click-and-drag test in the shell on the first build that carries
the `NoCollision` change, before that change is accepted.

---

## S1 — Montage root-motion hand-off in the fixed-step editor-world bake (RULED 65-R2 gate; answers 64-Q5)

**Why it is the kill shot.** Sit, stand, every leg event and every moment depend on it. Today nothing in `Source/`
consumes montage root motion (no `ConsumeExtractedRootMotion` / `RootMotionMode` anywhere), and the proxy has no
movement component, so a montage would most likely **play in place with no error** — the silent failure this spike
must rule out.

**Hypothesis.** On the proxy, in the 72 Hz world-ticked bake, a montage played through the locomotion ABP's slot
yields extractable root motion each step; the driver can consume and apply it (MONTAGE mode), steer it to a target
through a Theatre `UMotionWarpingBaseAdapter` subclass (the engine's adapter seam, `MotionWarpingAdapter.h:16,53`),
and hand the transform back (RECLAIM) without a visible pop.

**Minimal setup.**
1. Leg: walk 300 cm (PATH) → stop on a mark (STANDING, 0.5 s idle).
2. `M_interaction_bench_into_F_Rfoot_Montage` with warp target = a seat slot 40 cm ahead, on a blockout box whose
   top is at the bench clip's seat height (height read from the clip, not guessed).
3. `M_interaction_bench_idle_loop_Montage` 2.0 s → `M_interaction_bench_out_to_stand_Montage` → RECLAIM → walk
   200 cm → stop.
4. Variant V: a direct leg over a 100 cm box with `AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot` warped to the
   crossing point.
5. Control run: same montages with root motion **ignored** (the fallback below), for comparison.

**Pass / fail measurements.**
| ID | Measurement | Pass |
|---|---|---|
| S1-P1 | ABP slot reachable: montage blend weight in the ABP, and max bone delta vs the no-montage pose | weight ≥ 0.99 within the montage's blend-in; bone delta > 10 cm somewhere |
| S1-P2 | Root motion extracted: Σ consumed translation over the into-sit montage, **unwarped run**, vs the montage's own root track displacement (offline `ExtractRootMotion`) | ≤ 1.0 cm, ≤ 1.0° |
| S1-P3 | Warping: final root vs warp target at the montage's warp-window end | ≤ 2.0 cm, ≤ 2.0° |
| S1-P4 | Hand-off continuity: pelvis world displacement on the PATH→MONTAGE and MONTAGE→RECLAIM steps vs the max per-step displacement in the 0.5 s around them | ≤ 1.5× ; root yaw ≤ 2°/step |
| S1-P5 | Fixed step | 0 off-dt ticks; alignment assert never fires |
| S1-P6 | Determinism diagnostic | root ≤ 0.001 cm across two runs |
| S1-P7 | Capture: existing read-back verify (doc 53 §12.9 thresholds) through the montage windows | passes |
| S1-P8 | Notify census | every listed notify recorded as fired / not fired / effect |

**If it fails — the design's response.**
| Failure | Response |
|---|---|
| P1 (no usable slot) | Theatre-owned ABP variant adding a `DefaultSlot` (or a linked layer) — a content change the lead approves; until then every montage beat/event/moment resolves to a PLACEHOLDER (doc 66 §8). |
| P2 (root motion not extractable / not consumable on a pawn without a movement component) | **"Kinematic montage" fallback**: Theatre extracts the montage's root track offline, plays the montage with root motion ignored, and drives the actor transform itself from that track (time-warped and skewed to hit the target). This keeps the 2026-09-22 "C++ owns the transform" ruling intact for the montage too, and is deterministic. The design's MONTAGE mode keeps its interface; only its root source changes. |
| P3 (warp misses) | Do warping in Theatre's own code on the extracted track (same fallback); the adapter is optional. |
| P4 (pop) | Add an inertialization/blend window at both hand-offs; if still > threshold, warn on the card with the frame, never hide it. |
| P6 (divergence) | A defect to investigate (D12), not "variance": most likely root-motion consumption ordering vs the thread-safe update. |

---

## S2 — Ragdoll fall captured in the bake, then a get-up montage (RULED 65-R8 gate)

**Known blocker going in (verified).** `BP_AnimNotify_TriggerRagdoll` casts its owner to
`SandboxCharacter_Mover_Ragdoll` (asset name table: `K2Node_DynamicCast_AsSandbox_Character_Mover_Ragdoll`,
`TriggerRagdoll`, `Stop Active Montages`). Theatre's proxy is an `APawn` subclass of nothing in GASP, so on our pawn
the cast fails and the body would **freeze mid-fall** (doc 65's inference, consistent with the asset). The spike
therefore triggers ragdoll **from Theatre code** at the time read off the montage's notify track, never through
the notify.

**Hypothesis.** During the bake, the editor world can simulate the proxy mesh's physics bodies on the fixed step;
`CaptureSourceFrame` records the simulated pose; at rest, the actor can be re-seated under the pelvis and a get-up
montage started without a visible pop.

**Precondition probes (log before anything else).** `UWorld::bShouldSimulatePhysics` for Theatre.exe's editor
world (`World.h:1290`; editor worlds are typically created without physics simulation — UNVERIFIED for this world);
the physics asset on SKM_Manny (UNVERIFIED that one is assigned); the physics delta the Chaos solver actually uses
per step under `FApp` fixed time.

**Minimal setup.**
1. One proxy standing. Run R-a: play `AM_M_relaxed_ragdoll_shove_stand_F_V`; at the `BP_AnimNotify_TriggerRagdoll`
   time read from its notify track, Theatre stops the montage and enables simulation on all bodies below the root.
   (If the world does not simulate, the spike sets `bShouldSimulatePhysics` for the bake only and restores it.)
2. Rest: pelvis speed < 2 cm/s for 0.5 s.
3. Choose the get-up from the pelvis orientation using **GASP's own rule, read from
   `SandboxCharacter_Mover_Ragdoll`'s graph** (not invented); re-seat the actor (location = pelvis projected to the
   ground, yaw per that rule); play the chosen `AM_M_ragdoll_getup_{roll_L,roll_R,stand_F,stand_B}`.
4. Runs R-b..R-d: shove B/L/R victims, to exercise all four get-ups.

**Pass / fail measurements.**
| ID | Measurement | Pass |
|---|---|---|
| S2-P1 | Physics runs: pelvis drop within 1.0 s of the trigger | ≥ 50 cm |
| S2-P2 | Capture of the physics pose: read-back verify (doc 53 §12.9 thresholds) across the fall | passes |
| S2-P3 | Fixed step: off-dt count; physics dt per step | 0; == 1/72 s |
| S2-P4 | Get-up continuity: pelvis world jump on the re-seat + get-up start step | ≤ 5.0 cm |
| S2-P5 | Selection: R-a..R-d each pick the get-up GASP's rule names for that orientation | 4/4 |
| S2-P6 | Cleanup: world physics flag and every body's simulate flag restored after finish / cancel / abort | restored on all exit paths |
| info | Root/pelvis trajectory difference between two runs | logged, not judged (R8: variance acceptable) |

**If it fails.**
| Failure | Response |
|---|---|
| P1 (no simulation even with the flag) | Lead decision: fall endings become a non-physics placeholder (victim holds the montage's last pose, labelled), or an engine-side investigation. R8 cannot ship as ruled. |
| P2 (pose not captured) | Capture from the physics bodies' world transforms directly and convert to bone locals in the recorder. |
| P4 (pop at get-up) | Pose-snapshot blend into the get-up (requires an ABP snapshot node — content change, lead approves) or a longer inertialization window. |
| P5 (rule unreadable / ambiguous) | Expose the get-up as a director choice on the victim role (provider variant), default by a documented rule. |

---

## S3 — Pure Motion Matched Interactions for two Theatre pawns on one clock (re-scoped by RULED 73-A5)

**Why.** Doc 65 kill shot 2, narrowed by the lead's ruling: *"for v1 i would like to go with pure MM"*. The
directed/hybrid variants are deferred, so this spike tests MMI only.

**Question (73-A5, verbatim scope).** Can MMI pair selection **and its warping** run for two **Theatre pawns** (not
the GASP Mover pawn) inside the fixed-step editor-world bake, via the ABP's `Get_MMIResult` /
`Update_MMIConstraints` BPI path?

**First log line (UNVERIFIED going in):** what the GASP character does each tick to make itself available for an
interaction (which BPI calls / PoseSearch interaction calls its Blueprint makes) — the proxy's BP child must do the
same, and must implement `Get/Set_InteractionTransform`. Record also which constraints `Update_MMIConstraints`
accepts: this decides whether the moment's **preferred direction / entry** (ADR 68) can be fed to MMI or stay
display-only.

**Minimal setup.** One world, two proxies (BP child with the MMI calls added), shove intent (`kind = shove`,
preferred direction front, entry stand). V stands on slot V; A walks 300 cm to slot A; the moment becomes eligible
when both are in slot (doc 66 §6.4) and Theatre enables MMI from that step. Two runs in one process, then one more
with the spawn order swapped. Offline pre-step: from each candidate PSIA's A/V montages, the relative root transform
at interaction start and the clip's alignment tolerance (this is also `profiles/paired_spacing.json`).

**Pass / fail measurements.**
| ID | Measurement | Pass |
|---|---|---|
| S3-P1 | MMI runs at all on Theatre pawns: `Get_MMIResult` reports a selected pair for both within the eligibility window (doc 66 Q10, proposal 2.0 s) | yes, both, same step |
| S3-P2 | **Same choice twice** (73-A5 pass criterion): chosen PSIA asset + variant identical across the two same-process runs | identical |
| S3-P3 | **Same alignment twice**: both roots' trajectories across the two runs, pre-ragdoll window (D14 root-only diagnostic) | ≤ 0.001 cm |
| S3-P4 | **Within the clip's alignment tolerance** (73-A5 pass criterion): each root at interaction start vs the offline A↔V relative transform for the chosen asset | within that clip's tolerance (if the asset defines none: ≤ 2.0 cm, ≤ 2.0°, proposal) |
| S3-P5 | Warping applied on our pawns: live root at the warp window's end vs MMI's interaction transform | ≤ 2.0 cm, ≤ 2.0° |
| S3-P6 | Order independence: swapped spawn order vs baseline, both roots, pre-ragdoll | ≤ 0.001 cm — a failure means a cross-character race in the thread-safe update |
| S3-P7 | V's ragdoll start (Theatre-triggered, S2) vs the notify-track time of the asset MMI chose | ± 1 step |
| S3-P8 | Recording: MMI's chosen asset, variant, start time, alignment error land in the island bake record — and nowhere in the authored moment (ADR 68 door rule) | as stated |

**If it fails.**
| Failure | Response |
|---|---|
| P1 (MMI never selects on our pawns) | Escalate to the lead: pure MMI cannot ship as ruled. Options to put to him: replicate more of the GASP pawn's interaction plumbing on the BP child; or un-defer the hybrid/directed solver (no data migration, by the ADR 68 door rule). Moments meanwhile resolve to labelled PLACEHOLDERs. |
| P2 or P3 (non-deterministic choice/alignment) | A determinism defect to investigate (D12); most likely the thread-pool RNG / tie-break class of D14's finding. If unfixable, escalate: D12 makes rebakes non-reproducible anyway, but an island diagnostic that can never pass hides real races. |
| P4 / P5 (misaligned) | Card warning with the miss in cm/deg from the bake record; tune slot spacing from the profile (ADR 67 unaffected). |
| P6 (order-dependent) | Explicit tick prerequisites between island members (deterministic order); re-run. |

---

## S4 — Upper-body layer over the motion-matching ABP (65 non-goal gate for look-at / talk / watch)

**Hypothesis.** An upper-body layer (layered blend per bone from `spine_01`, or a head/neck look-at) can run over
`SandboxCharacter_Mover_ABP` without changing the root trajectory or the lower body, and it is captured by the bake.

**Minimal setup.** The doc 54 Part (c) 72 Hz L path, one proxy, two runs: (a) no layer; (b) layer on. Layer content:
there is no talk/gesture content (doc 65 facts), so use (i) a head/neck look-at toward a fixed world point, and
(ii) any arm-only clip available in the project played in an upper-body slot. Both need a Theatre-owned ABP variant
(the shipped ABP has no upper-body layer — UNVERIFIED, the spike's first log line checks it).

**Pass / fail measurements.**
| ID | Measurement | Pass |
|---|---|---|
| S4-P1 | Root invariance (a) vs (b) | ≤ 0.001 cm — the layer must not reach pose-search inputs |
| S4-P2 | Lower body: `foot_l`, `foot_r` component-space positions (a) vs (b) | ≤ 0.5 cm max |
| S4-P3 | Layer applied: look-at — head forward within 5° of the target direction when inside neck limits; arm clip — spine_03/clavicle rotations within 2° of the clip | as stated |
| S4-P4 | Captured: read-back of the bake shows S4-P3 in the cache | as stated |

**If it fails.**
| Failure | Response |
|---|---|
| P1 or P2 | Apply upper-body layers **after** the bake, in the cache writer, as an offline additive on the baked pose (look-at by an aim solve on baked joints). Deterministic, cannot disturb locomotion; costs any interaction between the layer and the gait. |
| P3 / P4 | ABP/content work; `lookAt` beats and talk gestures stay timing-only placeholders (doc 66 §8). |

---

## Order and what each unblocks
| Spike | Unblocks (doc 66 §12) | Run order |
|---|---|---|
| S0-D | the §7.5 ground-probe fix; a trustworthy baseline for B's regression gate and every later height measurement | **1st** — one run |
| S1 | E (sit/stand), H (leg events); its root-motion consumption is reused by MMI moments | 2nd |
| S2 | F (fall endings) | after S1 (needs the notify-time scheduling) |
| S3 | F (moments, pure MMI) | after S1 (uses the same root-motion consumption) |
| S4 | `lookAt` beats, talk beyond timing | independent; any time |
