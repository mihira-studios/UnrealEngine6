# CR_Theatre_UpperBody - build script, input contract, test plan

Doc 108 section 2 (lead 2026-11-06: "go with control rig"). Stream B. Script: `build_cr_theatre_upperbody.py`.

## Run

```
py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/build_cr_theatre_upperbody.py"
```

Last line printed: `CR_Theatre_UpperBody: PASS (...)` or `CR_Theatre_UpperBody: FAIL (<reason>)`.
Add `--force` (same line, after the path) only to throw away hand edits made in the asset.

- Creates `/TheatreLocomotion/Characters/UEFN_Mannequin/Rigs/CR_Theatre_UpperBody` (a 5.8 `ControlRigRuntimeAsset`,
  the same class as `CR_UEFN_Mannequin_FullBodyIK`), bones imported from the skeleton `SK_UEFN_Mannequin`, preview mesh
  `SKM_UEFN_Mannequin`. (`SK_UEFN_Mannequin` is the Skeleton; the mesh is `SKM_`.)
- **Re-run = clean rebuild.** It deletes every node in Forwards Solve and the five contract variables, then re-creates them.
- **Hand edits are refused, not silently lost.** At each build the script stores a signature of the graph (nodes, pin
  values, links, variables; node positions excluded) in the asset's metadata. If the next run finds a different graph it
  stops with FAIL and changes nothing. Tune numbers in the script's `CONFIG` block and re-run; use `--force` to discard.
- After building it runs a **self-test on a live rig instance** in the editor (no PIE) and saves the asset either way.

## What the rig does (Forwards Solve)

```
Forwards Solve -> Branch(HandAlphaL > 0 OR HandAlphaR > 0)
                    True      -> Get Pose Cache (blend bones) -> private var Internal_InputPose
                                 -> Full Body IK (PBIK) at FULL strength, root spine_01, effectors hand_l, hand_r
                                 -> Set Pose x3, LOCAL space, weight 1 - w, toward the cached input:
                                    Blend_Spine (spine_01..05, neck_01, neck_02, head) w = max(L, R)
                                    Blend_ArmL  (clavicle_l, upperarm_l, lowerarm_l, hand_l) w = HandAlphaL
                                    Blend_ArmR  (same, _r) w = HandAlphaR
                    Completed -> 30 x Offset Transform (finger FK), weight = curl
```

- **Hand IK**: PBIK root `spine_01`, `RootBehavior = PinToInput` (spine_01 stays on the input pose; pelvis and legs are
  outside the solve). Effector 0 = `hand_l`, 1 = `hand_r`: `Transform` = the goal pin; `PositionAlpha`, `RotationAlpha`
  and `StrengthAlpha` are 1 when that hand's alpha > 0 and 0 otherwise (a hand at alpha 0 is not pulled). The alpha
  itself is applied AFTER the solve by blending back to the cached input pose (main-agent review 2026-11-06: an on/off
  PBIK pops at 0 -> 0.01, because PBIK's output need not equal its input).
- **Why the blend is in local space, not per-bone global** (deviation from the review's wording, kept deliberately):
  with mixed weights (right hand 1, left 0) a global blend would hold the left clavicle/arm where they were in
  component space while the solved chest moves - the arm detaches from the shoulder. Local blend keeps each chain's
  input LOCAL pose and lets it ride on the spine; Set Pose writes parents first with children following
  (`URigHierarchy::SetPose`, `bAffectChildren = true`). At w = 1 Set Pose's weight is 0 and it returns untouched
  (exact solve); at w = 0 it writes the input exactly.
- **Why the input pose goes through a variable**: Get Pose Cache is a pure node and RigVM evaluates pure nodes next to
  the node that consumes them - feeding it straight into Set Pose would read the SOLVED pose. The variable setter is
  in the execution chain before PBIK, so the capture happens before the solve. Spine rotation stiffness 0.85 / 0.80 / 0.75 / 0.70 (spine_02..05),
  clavicles free, elbows get a preferred angle (60 deg) in the bend direction measured from the skeleton's ref pose.
  Iterations 20, no stretch, pull chain 1.0 (as the reference rig). The reference rig `CR_UEFN_Mannequin_FullBodyIK`
  (name table read) roots at `pelvis`, effectors hand_l / hand_r, `PinToInput`, 20 iterations, and has **no** bone
  settings - so there was nothing to copy for stiffness; ours are starting values.
- **Fingers**: per finger 3 phalanges (`thumb_01..03`, `index_01..03`, `middle_`, `ring_`, `pinky_`; metacarpals untouched),
  each rotated about its curl axis by `curl x max` - max per joint: thumb 25/45/60 deg, others 75/95/65 deg. The
  rotation is applied on top of the input pose (post-multiplied in the bone's local frame). The curl axis is derived at
  build time from the ref pose (hinge of 01->02->03, oriented so + deepens the existing bend, snapped to the nearest
  local axis within 25 deg); the log prints each axis. `CURL_AXIS_OVERRIDE` in CONFIG overrides it per finger.
- **Head effector**: not built. Room left: it is effector index 2 (`EFFECTOR_BONES`), plus a `HeadGoal`/`HeadAlpha`
  pair appended AFTER the current pins (never reorder the frozen ones).

### Alpha 0 is a no-op (and why the Branch is needed)

PBIK copies **every** bone's global transform back into the hierarchy after solving (`RigUnit_PBIK.cpp`, the
`SetGlobalTransform` loop), whatever the effector weights - a round trip through the solver, not a guaranteed identity.
So PBIK is not executed at all unless at least one hand alpha is > 0. The finger nodes need no gate: Offset Transform
returns before touching the hierarchy when its weight is < `SMALL_NUMBER` (`RigUnit_OffsetTransform.cpp:15`).
Result: both alphas 0 and all curls 0 -> the rig writes nothing; the output is the input, bit for bit.
The self-test checks this on a deliberately non-reference input pose.

Blend-in continuity: at alpha 0.01 the output is 99 % the input in local space, so 0 -> 0.01 cannot pop whatever PBIK
does. The cost: at partial alpha the hand is "partway in joint space", not on the straight line to the goal; at alpha 1
it is the full solve. Bones PBIK changes outside the three groups (none expected - fingers, twist bones and legs ride
rigidly) are not blended; the no-pop self-test checks every bone, so it would catch one.

## Input contract (FROZEN - copied into doc 108 section 2)

Pins on the AnimGraph Control Rig node, in this order. All are public, writable rig variables.

| # | Pin | Type | Space / units | Default | Meaning |
|---|---|---|---|---|---|
| 1 | `HandGoalL` | Transform | component space (= Control Rig global space), cm | identity | where the `hand_l` **bone** should be (its own bone axes, not a palm frame) |
| 2 | `HandGoalR` | Transform | same | identity | same for `hand_r` |
| 3 | `HandAlphaL` | float | 0..1 (driver clamps) | 0 | left hand IK weight: blends goal position, rotation and pull strength |
| 4 | `HandAlphaR` | float | 0..1 | 0 | right hand |
| 5 | `FingerCurls` | array of float, **exactly 10** | 0 = open (input pose) .. 1 = max curl | 10 zeros | `[L thumb, L index, L middle, L ring, L pinky, R thumb, R index, R middle, R ring, R pinky]` |

Rules for the driver (stream C):
- Component space = the **SkeletalMeshComponent's** space, not the actor's. `BP_TheatreCharacter`'s mesh is normally
  yawed relative to the actor - build goals with the mesh component's transform.
- (2026-11-06/10, lead's hand-built rig) The editor makes rig floats DOUBLE (`HandAlpha*` double, `FingerCurls` `TArray<double>`). Scalars convert fine through Property Access, ARRAYS DO NOT: binding a `TArray<float>` getter to the double-array pin crashed the editor (assert in `UBlueprintTypeConversions::execConvertArrayType`, null source property for a function return). So the driver's `GetFingerCurls` returns `TArray<double>` (2026-11-10) - same type, no conversion.
- `FingerCurls` must always have 10 entries, as `TArray<float>` (not double): the node copies arrays only when the
  property types match exactly (`ControlRigVariableMappings.cpp`, `ensure(ArrayProperty->SameType(...))`), and a
  short array leaves the missing fingers' values stale (RigVM `ArrayGetAtIndex` does not write on a bad index).
- Values outside 0..1 are not clamped by the rig.

**Array pin - verified in source, not in the editor.** `UAnimGraphNode_ControlRig::CreateCustomPins` builds pins from
`RigVMTypeUtils::PinTypeFromExternalVariable`, which sets `EPinContainerType::Array` for array variables;
`FControlRigIOMapping::GetVariables` takes every public, non-read-only variable as an input, with no type filter; the
runtime copy (`FControlRigVariableMappings`) has an `FArrayProperty` branch; Property Access has an `Array` copy type.
So one `FingerCurls` array is used, as the brief asked.

### Lead's AnimGraph steps for this node (replaces doc 108 section 5 steps 5-6)

1. Add a **Control Rig** node LAST (after foot placement, just before Output Pose); Control Rig Class =
   `CR_Theatre_UpperBody`.
2. Node Details -> **Input**: tick the box next to each of the five variables (new pins are hidden by default -
   `FControlRigIOMapping::RebuildExposedProperties` only keeps pins that were already shown).
3. Bind each pin with Property Access to the driver's thread-safe getters (stream C names them).
   Until the driver exists, leave the pins unbound: defaults are alpha 0 / curls 0 = the rig does nothing.

## What the self-test checks (in the editor, on build)

| Test | Pass when |
|---|---|
| `alpha0_noop` | input pose perturbed off the ref pose; alphas 0, curls 0, far-away goals -> every bone bit-identical |
| `reach_accuracy` | right hand goal 25 % of the way toward spine_05, same rotation: hand within 2 cm / 5 deg |
| `lower_body_untouched` | pelvis, thighs, calves, feet, balls, spine_01 within 0.001 cm / 0.001 deg |
| `repeatability` | reach A, then a different reach B, then A again on the same instance: A bit-identical both times |
| `finger_curl_1.0` / `_0.5` | index_01_l rotates curl x 75 deg (+-1), the bend at index_02_l grows by curl x 95 deg (+-2) toward the palm, right hand untouched |
| `no_pop_alpha_0.01_R` / `_LR` | perturbed input, alpha 0.01 (right only; both): every bone within 0.5 cm / 0.5 deg of the input |
| `idle_hand_on_input` | right hand at alpha 1, left at 0: left clavicle..hand LOCAL transforms unchanged (< 0.001) |

Info lines: how far spine_05 rotated for the reach (the "chest share"), how far the alpha-0 left hand moved with it.

## Tuning

Change `SPINE_STIFFNESS`, `ELBOW_PREFERRED_DEG`, `MAX_CURL_DEG`, `CURL_AXIS_OVERRIDE` in the script and re-run. Target:
a reach bends the chest ~20-30 %, hips never. The reach info line gives the spine_05 rotation to compare.

## What could not be verified without the editor

- That every RigVM call in the script behaves as its source reads (no editor was run). The script fails loudly at the
  first refused call (`add_*` returns None / `add_link` False) and names it.
- That the AnimGraph node really shows and binds the array pin (source path verified end to end; not clicked).
- The finger curl axes and the elbow bend direction: derived from the ref-pose geometry. If the ref pose has straight
  fingers or a straight elbow the script says so (WARN) and the thumb in particular may need `CURL_AXIS_OVERRIDE`.
  Look at a fist (`FingerCurls` all 1) in the rig editor preview once.
- PBIK convergence quality and whether the stiffness values give the wanted chest share.
- Whether `execute('Forwards Solve')` on an editor-created instance runs the graph the same as the AnimGraph node does
  (the self-test says so explicitly if the harness, not the rig, is the problem).

## Test plan for the C++ automation (`Theatre.UpperBody.*`, stream B/C, later)

Run on `SK_UEFN_Mannequin` through the real path: a `UControlRig` instance of `CR_Theatre_UpperBody` driven like the
AnimGraph node does (input pose in, variables set, Forwards Solve, read bones), plus one test through the ABP on the
sim proxy.

1. **Alpha-0 no-op** (`Theatre.UpperBody.AlphaZeroNoOp`): for N = 20 random input poses (seeded; spine/arm/finger local
   rotations up to +-30 deg) with alphas 0, curls 0 and random goals, every bone's component transform equals the input
   **bit for bit** (`FTransform` memcmp of rotation/translation/scale). Also through the ABP: a take with no upper-body
   items bakes byte-identical to the same take with the node removed (GenAnim gate md5 `5bc2920f` unchanged).
2. **Reach accuracy** (`Theatre.UpperBody.Reach`): a grid of goals inside the driver's reach envelope (in front, side,
   overhead, across the chest), alpha 1: hand position error < 1 cm, rotation < 3 deg; pelvis / legs / spine_01
   unchanged (< 0.001 cm); spine_05 rotation share 20-30 % of the reach (report; assert a band once tuned). Alpha 0.5:
   error is a smooth function of alpha (no jumps across 0.0..1.0 in 0.05 steps; max step change < 2 cm).
3. **Finger angles** (`Theatre.UpperBody.Fingers`): each finger alone at curl 1 and 0.5 - each phalanx's local rotation
   delta equals curl x max (+-0.5 deg) about the configured local axis, sign toward the palm; other fingers and the other
   hand bit-identical; curls combine with hand IK (fingers run after PBIK).
4. **Bake repeatability** (`Theatre.UpperBody.Repeatable`): bake the same Route take with an upper-body gesture twice in
   fresh sessions -> per-step bone CSV identical (same md5), as the GenAnim gate does. Plus the in-process check A,B,A
   (history independence), and preview == bake for the same sim seconds.
5. **Continuity** (`Theatre.UpperBody.BlendIn`): alpha 0 -> 0.01 -> 0.1 changes the pose by at most proportional amounts
   (no pop when PBIK switches on): every bone within 0.5 cm / 0.5 deg at 0.01. Plus: one hand at 1, the other at 0 ->
   the idle arm's local pose equals its input.

**Fallback if PBIK is not repeatable / pops at small alpha** (the doc 108 risk 3 fallback, now in Control Rig terms):
replace the PBIK node with two **Basic IK** units (`RigUnit_TwoBoneIKSimplePerItem`) - upperarm -> lowerarm -> hand per
arm, pole from the ref-pose elbow bend, effector = the goal - each blended by its hand alpha (Basic IK's own `Weight`
pin), **spine untouched** (no chest share). One pass, closed form, no iterations, no carried state: repeatable by
construction, and weight 0 is still gated by the same Branch. Same five pins - the contract does not change.

Units added for the blend-back, all verified in source: `RigUnit_HierarchyGetPoseItemArray` ("Get Pose Cache") and
`RigUnit_HierarchySetPoseItemArray` (`Units/Execution/RigUnit_Hierarchy.h`, weight lerp in `URigHierarchy::SetPose`),
`RigVMFunction_MathBoolToFloat`, `RigVMFunction_MathFloatMax`, `RigVMFunction_MathFloatSub`, variable setter nodes
(`AddVariableNode` with `bIsGetter = false`, pin `ExecuteContext`). Private variable type: `FRigPose`.
