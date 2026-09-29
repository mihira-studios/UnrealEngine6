# Spike 53 / D16(1): root-motion read-back test

Throwaway and test-scoped. Gate from doc 51 D16(1): *"the first phase-2 task is a read-back test (stub cache
with real Manny joints, root walking tens of metres, loaded through the TheatreAnimTake path, visible +
correctly placed for the whole path) and nothing builds on the door until it passes."*

No C++ and no build needed. The spike itself changes nothing under `Source\`. The binding fix it
depends on (doc 51 D18) lives in `C:\dev\python\theatre_py\` and is described below.

## Read this first: the master is ALREADY repaired (doc 51 D18)

**Updated 2026-09-25.** The first version of this spike found that the literal TheatreAnimTake path could
not move hero1_1 at all, for a reason unrelated to root motion: the master skel binding was on the wrong
prim. doc 51 D18 (lead, 2026-09-25: "YES") is the ruling that this gets fixed. What shipped is not what
the first draft of this file described:

- **The source fix** is in `theatre_py.python.querylib.find_skel_root_in_asset`: it now returns the first
  Skeleton under the SkelRoot that authors its own `skel:animationSource` (else the SkelRoot itself, as
  before), so any *future* bind (a fresh `add_asset`, a re-bind) caches the correct
  `theatre:skelRootSuffix` from the start.
- **The standalone repair tool that this file originally called for** (`stagelib._repair_skel_binding`,
  with a dry-run/apply/`--editor-closed` workflow and its own `.skelfix_*.bak` backups) was **scrapped and
  reverted** - it no longer exists in theatre_py. Do not look for it; every command below that invoked it
  has been removed.
- **The already-published live data was repaired directly by the main session, 2026-09-25, editor
  closed**: the kit Manny dprim was refreshed to kitVersion 1.2.0, and both sq02's and sq03's masters were
  rebound at the Skeleton. Backups are next to the originals: `sequences/sq02/master/_backup_sq02_master_
  2026-09-25.usda`, `sequences/sq03/master/_backup_sq03_master_2026-09-25.usda`,
  `characters/dprims/_backup_manny_2026-09-25/`.

That means **this repair step is ALREADY DONE. There is nothing to run before the read-back test.**

| Prim (composed sh001 stage) | `skel:animationSource` BEFORE repair | AFTER repair (current, live) |
|---|---|---|
| `/world/sq02/chr/hero1_1/manny` (SkelRoot) | `.../manny/Animation` (master; **dead**) | none |
| `/world/sq02/chr/hero1_1/manny/root` (Skeleton) | `.../manny/root/Animation` (crate `manny_arg.usd`) | `.../manny/root/Animation` (**master**, strongest; crate's still under it) |
| master `theatre:skelRootSuffix` on hero1_1/hero2_1/hero3_1 | `"/manny"` | `"/manny/root"` |

`skel:animationSource` is inherited, so the one on the Skeleton wins. Before the repair,
`load_skel_anim_to_layer` read `"/manny"` and put the take on `.../manny/Animation`, which UsdSkel does
not bind (UE uses the same query: `USDSkelSkeletonTranslator.cpp:1780`, `SkeletonQuery.Get().GetAnimQuery()`),
so the take composed and drove nothing. After the repair it reads `"/manny/root"` and targets
`.../manny/root/Animation`, the prim UsdSkel binds.

So now **the two variants must behave identically**:

- **`literal`**: `animlib.load_skel_anim_to_layer(lay, slot, cache)`. These are the same arguments
  `UTheatreStatics::AddAnimationToLayer` passes for a non-camera TheatreAnimTake. This is the real
  activation path (D8).
- **`bound`**: the same three atomics `load_skel_anim_to_layer` runs after it resolves the leaf
  (`build_prim_hierarchy_over` -> `remove_payload` -> `add_payload(target_prim_path="/Animation",
  make_relative=True)`), aimed at the leaf resolved from the stage with UsdSkel, not hard-coded.

Both write byte-identical lay text and read back identical rows (checked by the selftest, below). The
spike keeps both so a disagreement in UE would show up immediately. `generate` **refuses** an
unrepaired master (it re-derives "repaired" itself from the live stage - see `genanim_readback.py`'s
module docstring - it does not call any repair tool). `--allow-unrepaired` (standalone) or
`g.generate(allow_unrepaired=True)` reproduces the pre-fix comparison (literal static, bound moving) if
that is ever needed again, e.g. against an older unrepaired copy.

sq01 was already correct (bound on the Skeleton by older code) and was left untouched.

**This harness writes sh001's `lay` layer (reversibly - it always restores from a backup it makes on
`generate`, see `restore`/`ue_restore` below) and is LEAD-RUN ONLY. Do not run `apply`/`ue_apply` against
production outside a lead-run session.**

## Joint source (read with pxr, usd-core 0.26.8)

- Stage: `C:\projects\bb3\publish\sequences\sq02\sh001\sq02_sh001.usda`. `RootPath=C:/projects` comes from
  `C:\dev\UnrealEngine\Engine\Source\Programs\TheatreEditor\Config\DefaultTheatre.ini`.
- Skeleton prim: `/world/sq02/chr/hero1_1/manny/root`. Its `joints`, `restTransforms` and
  `bindTransforms` are authored in `C:\projects\bb3\publish\characters\dprims\manny\arg\manny_arg.usd`.
- **161 joints**. First is `root`, last is `root/center_of_mass`. The master's static
  `Animation.joints` (at `.../manny/Animation` before the repair, `.../manny/root/Animation` after)
  matches the Skeleton's list exactly, in the same order.
- Root rest is identity. bind != rest (the stub uses rest, as asked).
- Skel suffix (master `theatre:skelRootSuffix`): `/manny` before the D18 repair, `/manny/root` after.
- Stage: upAxis `Y`, metersPerUnit `1.0`, 24 tcps, shot range 1001-1121.
- Slot placement (master `xformOp:transform`, which is the only op in `xformOpOrder`): translate
  `(41.0977, -0.0050, 2.2993)` plus a 90 deg rotation about Y. The SkelRoot adds `rotateXYZ(-90,0,0)` and
  `scale 0.01`. That makes skeleton space Z-up and in cm. Master also has a stale `xformOp:translate
  (37.60, -0.005, 5.60)` that is not in `xformOpOrder` and has no effect.
- Character forward is taken from the data, not assumed: heel->toe in rest pose is **skeleton -Y**,
  which is **UE +X** in the world. The "Maya rig +Y forward" convention would have made it walk backwards.

## What the stub is

`...sh001/takes/hero1_1/genanim_readback/genanim_readback_v{NNN}/sq02_sh001_hero1_1_genanim_readback_v{NNN}.usda`.
A new version is written on every `generate`, and caches are never overwritten.

- `def SkelAnimation "Animation"`, defaultPrim `Animation`. Metadata is copied from the stage.
- 161 joints in master order. 97 samples, one per frame, 1001-1097. `scales` are static rest scales.
- Every non-root joint is held at `restTransforms` (decomposed with `UsdSkel.DecomposeTransforms`).
- Root joint local = inverse of the composed Skeleton local-to-world, applied to the wanted world point.
  pxr does all the math and no UE/USD convention is invented. Motion (offsets from shot start):
  - 0-12: hold at the slot placement (this is the time-origin check)
  - 12-96: 20 m in a straight line along the character's forward, projected onto the ground plane
  - 48-52: root yaws +90 deg about skeleton up. That is a turn to the character's left. The translation
    keeps its straight line, so after frame 52 it **crab-walks sideways, on purpose**.
- The expected numbers are read back by composing the stage with the payload in the in-memory session
  layer and evaluating `UsdSkel` world joint transforms. They are converted to UE with theatre_py's
  `usd_loc_to_ue` / `usd_dir_to_ue`.
- The 20 m corridor (UE y about 230, x 4110 -> 6110) is clear of every USD prim in the stage except hero1_1.
  hero2_1 is about 1 m to the side. Terrain in the UE level is not in USD and I could not check it. If the
  ground is not flat at z = -0.5, the character will float or sink. That is not a door failure.

## Expected values (bound variant), UE world cm, stage actor at identity

| Shot offset | Frame | root (x, y, z) | pelvis (x, y, z) | facing yaw (heel->toe) |
|---|---|---|---|---|
| 0 | 1001 | 4109.77, 229.94, -0.50 | 4112.05, 229.94, 95.40 | 0.0 |
| 12 | 1013 | 4109.77, 229.94, -0.50 | 4112.05, 229.94, 95.40 | 0.0 |
| 24 | 1025 | 4395.48, 229.93, -0.50 | 4397.76, 229.93, 95.40 | 0.0 |
| 48 | 1049 | 4966.91, 229.93, -0.50 | 4969.19, 229.93, 95.40 | 0.0 |
| 72 | 1073 | 5538.34, 229.93, -0.50 | 5538.34, 227.65, 95.40 | -90.0 |
| 96 | 1097 | 6109.77, 229.93, -0.50 | 6109.77, 227.65, 95.40 | -90.0 |

From frame 1013 on, it moves 23.81 cm per frame (2000 cm / 84 frames). Frame 1014 should be x = 4133.58.
After 1097 it holds (the shot runs to 1121). Facing yaw 0 = UE +X. -90 = UE -Y, which is the character's
left. The y drift of 0.004 cm over 20 m comes from the rest-pose toe line being 1.9e-6 off skeleton -Y,
and is expected.

After the D18 repair the `literal` variant must match this table exactly, the same as `bound`
(before the repair it stayed at `4109.77, 229.94, -0.50`, facing 0, for every frame).

## Steps for the lead

Order: **reopen the shot -> read-back test -> cleanup.** (The repair is already done - see above; there
is no dry-run/apply step left to run.)

Prerequisites: Theatre on bb3 with `THEATRE_PY_API` set, as usual. **Restart the editor once** before this
session if it has been open since before the `find_skel_root_in_asset` fix landed - an editor that already
had the old module imported would still bind any *newly-placed* slot on the SkelRoot (the already-placed
sq02 data is unaffected either way, since it was repaired on disk, not by re-running the binder). **Save
the stage** before step 2.

1. **Reopen shot sh001** of sq02 in Theatre (Shot mode), so the stage actor translates the already-repaired
   master from a clean state.
2. **Read-back test:**
   1. Generate (terminal, system python; the editor can be open):
      ```
      python "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\53-root-motion-readback\genanim_readback.py" generate
      ```
      This writes the cache, a pristine copy of `sq02_sh001_lay_v001.usda` to `state\backup\`, and
      `state\plan.json` (with the expected table). It refuses if sh001's lay has unsaved in-memory edits, or
      if the master is not repaired. `master_repaired_d18` must be `true`, and `expected.literal` must equal
      `expected.bound`, matching the Expected table above. The same works from the UE console as
      `g.generate()` after the next step.
   2. UE **Output Log -> Python** (one line):
      ```
      import sys; sys.path.append(r"C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\53-root-motion-readback"); import genanim_readback as g; g.ue_preflight()
      ```
      This prints the stage actor root layer, the actor transform (should be identity) and
      `root_motion_handling` (should be `NO_ADDITIONAL_ROOT_MOTION`). It raises if sh001's lay is not in the stage.
   3. **Run 1, literal (the real TheatreAnimTake path, the D8 test):** `g.ue_apply("literal")`. Wait for the
      stage to re-translate. For each offset in 0, 12, 24, 48, 72, 96, enter `g.ue_goto(N)`, then
      `g.ue_check()` **as a separate command**. Each check prints root, pelvis, facing, bounds, and
      PASS/FAIL against the table (tolerance 1 cm and 2 deg). **Expected now: PASS**, identical to bound.
      Run `g.ue_audit()` (lay: `property_specs: []`, exactly one payload, on `.../manny/root/Animation`).
      Then `g.ue_unapply()`.
      *Optional UI version:* in the timeline, add an Anim take on hero1_1, Add Section, and pick the cache from
      2.1. It is the same handler with the same arguments, but it also writes a take entry into
      `sq02_sh001.uasset`. Remove the take afterwards, then run `g.ue_unapply()`.
   4. **Run 2, bound:** `g.ue_apply("bound")`, the same goto/check sequence and `g.ue_audit()`. It must give
      the same numbers as run 1. If run 1 fails and run 2 passes, that is a real finding. It is not expected.
      If the Theatre timeline overrides the stage time, scrub the timeline to the frame instead. `ue_check`
      reports the actual stage time it read.
3. **Cleanup:**
   ```
   g.ue_restore()
   ```
   This puts lay back **in place on the live layer**, byte-identical to the backup, and saves it. It deletes
   `sh001\takes\hero1_1\genanim_readback\` and removes the `takes\` directories if they are empty (they did not
   exist before). Before overwriting, the live lay content is snapshotted to
   `state\backup\lay_before_reset_*.usda`, so nothing is lost. After that, delete `state\` by hand. The
   terminal equivalent is `python ...genanim_readback.py restore`. If you used the UI take, also remove the
   take from sh001. **This harness never touches the master, so there is no master repair to undo here.**
   The main session's own repair backups (`_backup_sq02_master_2026-09-25.usda`,
   `_backup_sq03_master_2026-09-25.usda`, `_backup_manny_2026-09-25/`) are a separate, already-settled
   matter - keep or delete them per the lead's own judgment, not as part of this spike's cleanup.

## Checklist (both variants after the repair), and what a failure means

| Check | How to look | Failure looks like | Would mean |
|---|---|---|---|
| Literal plays at all | Run 1, scrub 1001->1097 | Stands still | The live repair did not take after all (re-check with pxr: hero1_1's `theatre:skelRootSuffix` should be `/manny/root` and the Skeleton's `skel:animationSource` should point at `.../manny/root/Animation`), or the editor had the pre-fix `find_skel_root_in_asset` loaded and something re-ran `add_asset` on the slot, re-binding it on the SkelRoot. It is not a root-motion failure. |

The rest applies to both runs:

| Check | How to look | Failure looks like | Would mean |
|---|---|---|---|
| Plays | Scrub 1001->1097 | Stands still | UE did not pick up the payload or the time samples. Check Output Log for USD translator errors and try a stage reload. If it stays static and there are no errors, the door fails at UE translation. |
| Visible along the WHOLE path | Put a far camera about 30 m out so the whole corridor is in frame, then look close at 1085-1097 (end is 20 m from the slot origin). `ue_check` also prints `root outside bounds box`. | Character pops out or disappears when its slot origin leaves the frustum, or `root outside bounds box: True` near the end | Component bounds do not follow the root joint (doc 53 §13.1, UNVERIFIED cost). The door survives, but it costs a bounds fix (bounds from bones / physics asset / bounds scale), probably in C++. |
| Positions at listed frames | `ue_check` at offsets 0/12/24/48/72/96 vs the table | Error grows with distance | x100: unit error (m vs cm). Y mirrored: handedness. Path rotated 90 deg: slot rotation composed wrong. Constant offset: SkelRoot/slot transform applied twice (`root_motion_handling` is not `NoAdditionalRootMotion`). |
| Time origin | At 1013 still at start, at 1014 x = 4133.58, at 1025 x = 4395.48 | Already moving at 1001-1013, or reaching the end early or late | UE maps USD time to shot time with an offset. The baker would have to shift samples (doc 53 §12 step 7, UNVERIFIED time origin). |
| Facing before and after the yaw | `ue_check` yaw and viewport: before 1049 facing along +X (direction of travel), after 1053 facing -Y (turned left, now crab-walking) | 180 deg off (walks backwards), or +90 instead of -90 | 180: forward axis differs from UE's skeleton import. +90: handedness flip of root rotation in UE's conversion. That is exactly the conversion `UnrealToUsd::ConvertAnimSequence` must get right in the baker. |
| No skel topology outside master | `g.ue_audit()`; also read the lay file | Any property spec, `joints`, `scales`, `skel:animationSource`, or a non-`over` prim in lay | The activation path is writing topology into lay, which breaks the layer rule. (Standalone run: clean, see below.) |

Joint-source note, after the repair (verified with pxr directly on a repaired copy, standalone verification
below - the `tests/test_skel_binding_d18.py` unit test this used to cite was part of the scrapped D18
rewrite and no longer exists): master now has a local opinion on `.../manny/root/Animation`, so
`joints` resolves from **master**, then the cache, then the crate. That is the "master's joints shadow the
cache" property doc 53 §4/§12 step 7 assumes, which the pre-repair bound variant did not have.
`translations`, `rotations` and `scales` resolve from the **cache** (the direct lay payload), then the
crate (the slot's ancestral payload). The corollary: a take whose joint list or order differs from the
Skeleton's is silently reinterpreted in master's order. Here the joints are identical by construction.

## Standalone verification (against a fresh copy of the already-repaired live data, not production)

Re-run on 2026-09-25, after the D18 rewrite was scrapped and the live data repaired directly (see above).
There is no repair step left to reproduce here - production is already correct, so this is just: copy,
then run the harness's own `selftest` step, unmodified.

The copy was `publish/{sequences/sq02/{master,sh001}, characters/dprims/manny}` only, read from
`C:\projects\bb3\publish` into a scratch directory, byte-identical to production at copy time. `sq01` was
never opened or copied (it is out of scope and, separately, off-limits). No `props` junction was set up
this time - `sq02_master.usda` also references several `/world/sq02/prp/*` prop payloads
(`palace_gate`, `palace_wall`, `road_*`, `temple_stupa_*`, kit `slab` dprims) that this copy does not
include, so `Usd.Stage.Open` prints 280 "Could not open asset" warnings for those prims. All 280 are
confined to `/world/sq02/prp/*` - none touch `chr/hero1_1`, `hero2_1` or `hero3_1` - and they do not affect
this test, which only reads the `chr` scope.

1. `python "...\genanim_readback.py" selftest --publish-root <copy>\publish --state-dir <scratch>\state`:
   **exit code 0**. Full log (280 payload warnings plus the harness's own JSON/text output): `selftest_output.log`.
   Condensed:

```
GENERATE: master_repaired_d18 true, joint_count 161, first root, last root/center_of_mass, character_forward_ue [1, 0, 0]
RIG: bound_anim_path  /world/sq02/chr/hero1_1/manny/root/Animation
     master_leaf_path /world/sq02/chr/hero1_1/manny/root/Animation  (skel_root_suffix "/manny/root")
     master_joints_equal true, rest_is_identity_at_root true
EXPECTED literal == EXPECTED bound: both bound_anim .../manny/root/Animation, joint time samples [1001, 1097, 97]
     rows (root UE cm, yaw): 0/12 -> 4109.768,229.935,-0.5  0 | 24 -> 4395.482  0 | 48 -> 4966.911  0
                             72 -> 5538.339,229.932  -90 | 96 -> 6109.768,229.931  -90   (== Expected table, to rounding)
VERIFY literal (real load_skel_anim_to_layer on the copy's lay): payload_drives_skeleton true,
     leaf translations from [cache, manny_arg.usd], lay_audit clean (1 payload, 0 property specs)
VERIFY bound: identical
POST-D18: literal and bound identical (lay text, rows, both drive the skeleton): True
RESET x2 and RESTORE: lay byte-identical to backup: True; cache dir removed; sh001 = {clip, lay, sq02_sh001.usda}
```

Rows match the Expected table above exactly (the 3rd-decimal figures here round to the table's 2-decimal
ones, e.g. `4109.768` -> `4109.77`).

**Correction, 2026-09-25 (this pass): the "Manny has no skinning" note below was WRONG/stale by the time
this file was last touched, and is corrected here rather than quietly dropped.** Direct pxr checks against
both live production and this fresh copy (`manny_geo` under `/world/sq02/chr/hero1_1/manny`) now show
`primvars:skel:jointIndices` / `primvars:skel:jointWeights` **authored** (390232 values, elementSize 8 -
i.e. 8 influences/vertex over ~48779 verts), bound via `skel:skeleton` to `.../manny/root`. The kit refresh
to Manny (kitVersion 1.2.0, same refresh that fixed the skel-root suffix) evidently also added mesh skin
weights that a prior pass of this file found absent. So: **the skeleton is not the only thing moving in
USD/Hydra any more - the mesh itself should deform.** What I could not verify (anything UE does, listed
next) still applies unchanged; only the "USD side has no skin data" premise is now false, and the previously
stated conclusion "in USD/Hydra only the skeleton moves" no longer holds.

What I could not verify: anything UE does. That covers the translator, AnimSequence time mapping, bounds
and culling, whether `get_socket_location` matches USD joint space on this import, whether the Theatre
timeline drives `set_time`, and whether UE's translator actually renders the mesh as a deforming skeletal
mesh from this skin data (rather than, say, importing it as a rigid static mesh and ignoring the skinning
schema). The bounds/visibility checklist row covers the deformation-observable part of that.

## Blocks / decisions for the lead

1. **The binding defect: RESOLVED.** Fixed at the source in `querylib.find_skel_root_in_asset` (so future
   binds are correct from the start) and the already-published sq02 **and sq03** masters were repaired
   directly by the main session, 2026-09-25 (see "Read this first" above). The door is testable end to end
   right now - no repair step remains before the read-back test.
2. The stub is hand-authored in USD skeleton space. The baker's actual risk, `ConvertAnimSequence` axis and
   time handling, is still only covered by doc 53 §12's own gate. This spike checks UE reading USD, not UE
   writing it. The joint-order corollary above also applies to the baker: its `joints` must equal the
   Skeleton's list, in order.
