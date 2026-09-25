# 53-mock-usd — what the GenAnimTake pipeline would author

Hand-written `.usda`, companion to `../53-architecture-gen-anim-take.md`. Composes standalone: open
`sequences/sq02/sh001/sq02_sh001.usda`. All asset paths are relative. Directory shape mirrors
`{proj_root}/{proj}/publish/sequences/...` from `stagelib/create_shot.py:37-48` (the `{proj_root}/{proj}/publish`
prefix is dropped). Example: character `hero1_1` (`/world/sq02/chr/hero1_1`), shot `sh001`, sequence `sq02`, one
take with 4 marks, **after one Record, take active**.

## Files

| File | Layer role | What GenAnimTake puts there |
|---|---|---|
| `sequences/sq02/sh001/sq02_sh001.usda` | shot root (`create_shot`) | nothing - subLayers `[lay, ../master]` + stage metadata |
| `sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001.usda` | lay | **only** `over "Animation" (prepend payload = @cache@</Animation>)` - by the existing `load_skel_anim_to_layer` (D8) |
| `sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001_edits.usda` | edits (edit target) | the `takes` scope, the take prim, 4 mark prims, the bake record |
| `sequences/sq02/master/sq02_master.usda` | master | **nothing new** - minimal stand-in for what `add_asset` + `bind_skel_topology_to_master` author today (slot, `theatre:skelRootSuffix`, static `joints`, `skel:animationSource`). The slot's real payload to the Manny dprim is omitted; a `def SkelRoot "manny"` stands in for its content. |
| `sequences/sq02/sh001/takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda` | baked cache (payload target) | **STUB** `SkelAnimation "Animation"`: 6 joints, 8 samples, root motion in the `root` joint only |

Naming mirrors real code: layer names from `utils/shot_layout_shape.py:89-94`; the cache path is
`save_animation.py:237-244`'s shape with prefix `genanim_<8hex>` and `next_take_version`'s `_v001`.

## Coordinate conversion (UE cm -> USD) — applied exactly, not invented

Helper: `ue_loc_to_usd`, `C:\dev\python\theatre_py\python\utils\usd_conversion_utils.py:24-30`:
`s = metersPerUnit * 100`; on a Y-up stage returns `Gf.Vec3f(x/s, z/s, y/s)`.
Stage values: **upAxis = "Y", metersPerUnit = 1.0** (`create_shot.py:75` -> `set_stage_metadata`; the real
`T:\bb3\publish\sequences\sq01\master\sq01_master.usda:5,7` agrees). So `s = 100`.
The helper returns `Gf.Vec3f` (float32), so positions are authored as `point3f`.

| Mark | Kind (derived) | UE cm (x, y, z) | USD (x/100, z/100, y/100) | Source of the UE value |
|---|---|---|---|---|
| m001 | START | (4109.77, 229.93, -0.5) | (41.0977, -0.005, 2.2993) | brief mock |
| m002 | PASS | (5454.6, 347.6, -0.5) | (54.546, -0.005, 3.476) | brief mock |
| m003 | STOP | (5480.0, 900.0, -0.5) | (54.8, -0.005, 9.0) | **INVENTED by the architect** (brief gives none): 553 cm from m002 so that 1.2 s at a run is tight enough to show a D4 warning |
| m004 | GOAL | (5367.4, 1343.8, -0.5) | (53.674, -0.005, 13.438) | brief mock |

**Turn**: m003 `turnDegrees = -90` is stored **as authored, with no conversion**. The attribute is defined
semantically (+ = a turn to the character's own right, the UE yaw sign and `FTheatreNavAction::TurnDeltaDeg`'s
definition, `TheatreNavAction.h:52-54`), so it is basis-independent and needs no helper. There is no scalar-yaw helper
in `usd_conversion_utils.py`, and none was invented.

**Root joint**: the cache's root translations are `mark USD - slot translate (41.0977, -0.005, 2.2993)`, e.g.
m002: (13.4483, 0, 1.1767). This subtraction assumes identity SkelRoot/Skeleton transforms (stub assumption, stated
in the cache's `doc`); the real baker never does this by hand (doc 53 section 12 step 7).

## Joint names

No plaintext Manny UsdSkel joint list exists on disk that I could find: `Content/BlockoutKit/characters/manny/arg/manny_arg.usd`
is crate (compressed token table - `grep pelvis` finds nothing); no `.usda` under `C:\dev` contains `spine_01` or
`root/pelvis`. Partial sources:
- `pelvis`, `foot_l` (and `foot_r`, `hand_r`) exist on SKM_Manny: `Source/Theatre/Private/Blocking/TheatreGenAnimBakeSpike.cpp:62-64`.
- The `"root"`, `"root/pelvis"` path shape: `C:\dev\python\theatre_py\tests\test_blockout_sweep.py:90` — a **test
  fixture, not Manny data**.
- Stage Manny = 161 joints, Skeleton at `/manny/manny/root` in asset namespace: `.crew/CHECKPOINT-2026-09-24-run-review.md:90-91`.

`spine_01`, `thigh_l`, `calf_l` and the parent chain are **ASSUMED** from the UE Mannequin convention. The real list
is read from the composed master `joints` at bake time.

## Which prim paths / attributes change on each user action

Paths below: `T = /world/sq02/takes/genAnim_7c1e4a90`, `A = /world/sq02/chr/hero1_1/manny/Animation`.
"Save" = the edits layer is pinned and authored no-save; C++ saves it on card close and on Record.

| Action | edits | lay | master | disk | take state after |
|---|---|---|---|---|---|
| Create take | `/world/sq02/takes` (if absent), `T` with identity attrs, `markOrder=["m001"]`, `nextMarkSerial=2`; `T/m001` (position = slot location, hold 0, turn 0) | — | — | — | NEVER_BAKED (1 mark, not bakeable) |
| Add mark | new `T/mNNN` (position, hold 0, gait "auto", turn 0); `markOrder` += name; `nextMarkSerial` += 1 | — | — | — | STALE if previously baked (hash covers marks) |
| Drag mark | `T/mNNN.theatre:genAnim:position` only | — | — | — | STALE |
| Reorder rows | `T.theatre:genAnim:markOrder` only (START stays first; no prim renamed) | — | — | — | STALE |
| Edit hold / turn | `holdSeconds` / `turnDegrees` on that mark (may flip its derived kind PASS <-> STOP) | — | — | — | STALE |
| Set / clear travel | author / **remove the spec of** `travelSeconds` | — | — | — | STALE |
| Set gait | `gait` token | — | — | — | STALE |
| Remove mark | delete `T/mNNN` + its `markOrder` entry (one change block); serial never reused | — | — | — | STALE |
| Rename take | `T.theatre:genAnim:displayName` | — | — | — | unchanged (not hashed) |
| **Record / bake** | `T.bake:*` replaced (cache, inputHash = the hash the solve started from, solverFingerprint, start/end frame, substeps, warnings, bakedAt); every mark's `bake:arriveSeconds/leaveSeconds` | `A` payload asset path swapped to `_v{NNN+1}` (`load_skel_anim_to_layer`: remove + add; lay saved by `add_payload`) | — | new immutable `genanim_7c1e4a90_v{NNN+1}/…usd[c]`; old versions kept | FRESH, ACTIVE |
| Activate another take on hero1_1 | — | `A` payload asset path swapped to that take's cache | — | — | this take: still FRESH, now inactive (derived) |
| Drag the character itself (existing viewport path) | existing `over "hero1_1" { xformOp… }` | — | — | — | STALE (`characterXform` in hash); the baked performance moves rigidly with the slot, nothing breaks silently |
| Agent `set_gen_anim_mark` via dispatch | same as the matching card edit | — | — | — | STALE, visible in the card via the USD-change refresh |
| Delete take | remove `T` (and its marks) | if it was active: `A` payload removed (`unload_skel_anim_from_layer`) | — | caches kept | — |

### A second take on the same character

Adds, in edits, `/world/sq02/takes/genAnim_<8hex2>` with its own `takeId`, `displayName`, the same
`character` rel, and its own `m001…` marks (mark names are per take). After its first Record it adds, on disk,
`sh001/takes/hero1_1/genanim_<8hex2>/genanim_<8hex2>_v001/sq02_sh001_hero1_1_genanim_<8hex2>_v001.usd[c]`. It adds
**nothing to lay** unless activated, and activation swaps the **same single** `A` payload (one active take per prim,
`UTheatreShots::ActivateTakeForPrim`). The first take's cache stays on disk untouched and becomes inactive by
derivation (its `bake:cache` no longer equals the lay payload). Ghosts of the inactive take read its cache directly.

## Validation expectations

For the validator (usd-core / rez `OpenUSD-25.05`). Open `sequences/sq02/sh001/sq02_sh001.usda` with
`Usd.Stage.Open`. `E` = the edits layer, `L` = lay, `M` = master, `C` = the cache layer.
Where a check needs the theatre_py helpers, import `theatre_py.python.utils.usd_conversion_utils` with
`C:\dev\python` on `sys.path` (the module imports only `pxr`).

- **V1** Stage opens with no composition errors (`stage.GetCompositionErrors()` empty, if available) and every
  asset path resolves (`UsdUtils.ComputeAllDependencies` reports no unresolved paths). Root layer stack order:
  shot root, `L`, `E`, `M`.
- **V2** Stage metadata: upAxis `"Y"`, metersPerUnit `1`, timeCodesPerSecond `24`, startTimeCode `1001`, endTimeCode `1400`.
- **V3** `/world/sq02/takes` is defined, typeName `"Scope"`.
- **V4** `/world/sq02/takes/genAnim_7c1e4a90` is defined, typeName `""` (typeless). Attributes:
  `theatre:takeType == "TheatreGenAnimTake"` (token), `theatre:genAnim:schemaVersion == 1`,
  `theatre:genAnim:takeId == "7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b"`, `theatre:genAnim:displayName == "Take 1"`,
  `theatre:genAnim:nextMarkSerial == 5`.
- **V5** `takeId.replace("-", "")[:8] == "7c1e4a90"` == prim-name suffix.
- **V6** Relationship `theatre:genAnim:character` targets exactly `[/world/sq02/chr/hero1_1]`, and that prim is valid.
- **V7** `theatre:genAnim:markOrder == ["m001","m002","m003","m004"]`; the take's children are exactly those four
  (as a set); `nextMarkSerial` > the largest serial (4).
- **V8** For each mark, `theatre:genAnim:position` (typeName `point3f`) equals **exactly**
  `ue_loc_to_usd(UE_value, stage)` for the UE values in the conversion table; and `usd_loc_to_ue(position, stage)` is
  within 0.001 cm of the UE value on every axis.
- **V9** Mark params:
  `m001`: hold 3.0, turnDegrees 0.0, **no** `travelSeconds` spec, **no** `gait` spec.
  `m002`: hold 0.0, **no** `travelSeconds`, gait `"auto"`, turn 0.0.
  `m003`: hold 1.0, travelSeconds 1.2, gait `"run"`, turn -90.0.
  `m004`: hold 0.0, **no** `travelSeconds`, gait `"auto"`, turn 0.0.
- **V10** Derived kinds (doc 53 section 7: index 0 START, last GOAL, interior STOP iff hold > 0 or turn != 0, else PASS)
  == `[START, PASS, STOP, GOAL]`.
- **V11** Every prim spec for every prim under `/world/sq02/takes` comes from `E` only (`prim.GetPrimStack()`
  layers == {`E`}); no `theatre:genAnim:*` property is authored in `L`, `M` or `C`.
- **V12** `A = /world/sq02/chr/hero1_1/manny/Animation` has typeName `"SkelAnimation"`. It has exactly one payload arc
  (`Usd.PrimCompositionQuery(A)`, arc type Payload), introduced in `L`, whose target layer is `C` and target prim
  path `/Animation`.
- **V13** `joints` on `A` resolves from **master**: `A.GetAttribute("joints").GetPropertyStack(Usd.TimeCode.Default())[0]`
  is in `M`; composed `joints` == `C`'s `joints` (same list, same order) == the 6 names in the master file.
- **V14** `translations` on `A` resolves from **the cache** (`GetResolveInfo().GetSource() ==
  Usd.ResolveInfoSourceTimeSamples`, value from `C`); `GetTimeSamples() == [1001,1073,1239,1267,1291,1311,1383,1395]`.
  `rotations` resolves from `C` with samples `[1001, 1395]`.
- **V15** `scales` resolves from `C` (no opinion in `M`), static default, 6 x `(1,1,1)`.
- **V16** Slot `/world/sq02/chr/hero1_1`: `xformOp:translate` is static (no time samples), value
  `(41.0977, -0.005, 2.2993)`, authored only in `M`; no xformOp is authored on the slot in `L` or `E`.
- **V17** Root motion check: `world_root(f) = slot translate + translations(f)[0]`; `usd_loc_to_ue(world_root(f))`
  is within 0.01 cm of: START at f = 1001 and 1073; m002 at 1239; m003 at 1267, 1291, 1311; m004 at 1383 and 1395.
- **V18** `theatre:genAnim:bake:cache` resolves to an existing file, and its resolved path equals the resolved asset
  path of `A`'s payload (=> the take is ACTIVE per doc 53 section 5).
- **V19** No skel topology outside master: no `joints`, `scales` or `skel:animationSource` spec in `L` or `E`;
  `L` contains no property specs at all (payload arc + `over`s only).
- **V20** `/world/sq02/chr/hero1_1/manny.skel:animationSource` targets `[A]`; the slot carries
  `theatre:skelRootSuffix == "/manny"` (authored in `M`), and `slot path + suffix + "/Animation" == A`.
- **V21** Compute `inputHash` per doc 53 section 8.2 from this composed stage (character xform =
  `ComputeLocalToWorldTransform(1001)` of the slot; `skelJoints` from composed `A.joints`; `startTimeCode` = 1001)
  and **report** the canonical JSON blob and the resulting `sha256:…`. The authored value is a placeholder — do not
  fail on mismatch; the reported value will be patched in.
- **V22** Frame consistency: `bake:startFrame == 1001`, `bake:endFrame == 1395`, `bake:substeps == 3`; for every mark,
  `round(1001 + arriveSeconds*24)` and `round(1001 + leaveSeconds*24)` are cache sample frames
  (m001 -> 1001/1073, m002 -> 1239/1239, m003 -> 1267/1311, m004 -> 1383/1383).
- **V23** Placeholder honesty: `bake:inputHash` starts with `"sha256:PLACEHOLDER"`, `bake:solverFingerprint` starts
  with `"sha256:MOCK"` (so nobody mistakes the mock for a real bake).

## Validation output

**usd-core version**: `(0, 26, 8)` (`Usd.GetVersion()`), via the system `python` on PATH (no rez env, no pip
install — already present).

**Command run**:
```
python "C:\Users\MUKUND~2.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\f873e9ac-269f-41d4-a329-9c602ea94dc3\scratchpad\validate_53_mock.py"
```

**Script**: `C:\Users\MUKUND~2.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\f873e9ac-269f-41d4-a329-9c602ea94dc3\scratchpad\validate_53_mock.py`
(scratch, not checked in). Opens each of the 5 layers individually with `Sdf.Layer.FindOrOpen`, opens the shot
root as a stage, prints the composed layer stack, every `theatre:*` attr/rel on the take and its 4 marks,
`A`'s composed payload arcs and per-attribute `GetPropertyStack()` / `GetResolveInfo()`, the slot's
`xformOp:translate`, every take-subtree prim's `GetPrimStack()`, a scan of `lay`/`master`/`cache` for stray
`theatre:genAnim:*` specs and of `lay`/`edits` for stray skel-topology specs, the V21 canonical-hash
computation, V22 frame arithmetic, and the V17 root-motion reconstruction + `usd_conversion_utils` round trips.

**No syntax/typo fixes were needed.** All 5 layers parsed cleanly on the first `Sdf.Layer.FindOrOpen`
(`shot_root`, `lay`, `edits`, `master`, `cache` all returned valid layers, no exceptions), `stage.GetCompositionErrors()`
was `[]`, and `UsdUtils.ComputeAllDependencies` reported 0 unresolved asset paths. Nothing was edited in any
`.usda` file.

### Relevant stdout (trimmed to essentials, unedited in content)

```
STEP 1: usd-core version
(0, 26, 8)

STEP 2: open each layer individually with Sdf.Layer.FindOrOpen
  shot_root: OK
  lay: OK
  edits: OK
  master: OK
  cache: OK

STEP 4: composed layer stack (strongest to weakest)
  anon:...:sq02_sh001-session.usda                          <- auto session layer, not part of the mock
  .../sequences/sq02/sh001/sq02_sh001.usda                  <- shot root
  .../sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001.usda        <- L
  .../sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001_edits.usda  <- E
  .../sequences/sq02/master/sq02_master.usda                <- M

STEP 5: composition errors / unresolved asset paths
GetCompositionErrors(): []
ComputeAllDependencies layers: 5 assets: 0 unresolved: []

STEP 6: take prim (typeName: '') attrs
  theatre:takeType (token) = TheatreGenAnimTake
  theatre:genAnim:schemaVersion (int) = 1
  theatre:genAnim:takeId (string) = 7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b
  theatre:genAnim:displayName (string) = Take 1
  theatre:genAnim:markOrder (token[]) = [m001, m002, m003, m004]
  theatre:genAnim:nextMarkSerial (int) = 5
  theatre:genAnim:character REL -> [/world/sq02/chr/hero1_1]
  ... (bake:* attrs all present, see file)
children of takes prim (actual set): ['m001', 'm002', 'm003', 'm004']

mark attrs (authored only, per mark):
  m001: bake:arriveSeconds=0.0, bake:leaveSeconds=3.0, holdSeconds=3.0, position=(41.0977,-0.005,2.2993), turnDegrees=0.0
        (no travelSeconds, no gait authored)
  m002: bake:arriveSeconds=9.9, bake:leaveSeconds=9.9, gait=auto, holdSeconds=0.0, position=(54.546,-0.005,3.476), turnDegrees=0.0
        (no travelSeconds authored)
  m003: bake:arriveSeconds=11.1, bake:leaveSeconds=12.9, gait=run, holdSeconds=1.0, position=(54.8,-0.005,9), travelSeconds=1.2, turnDegrees=-90.0
  m004: bake:arriveSeconds=15.9, bake:leaveSeconds=15.9, gait=auto, holdSeconds=0.0, position=(53.674,-0.005,13.438), turnDegrees=0.0
        (no travelSeconds authored)

STEP 7: Animation prim (A) payload + property resolution
A valid: True typeName: SkelAnimation
payload arcs found: 1
  payload arc: introducingLayer=.../lay/layout/v001/sq02_sh001_lay_v001.usda,
               targetLayer=.../takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda,
               targetPrimPath=/Animation
  joints: propertyStack layers=[master, cache]     ResolveInfo source=Default   time samples=[]
    composed value = [root, root/pelvis, root/pelvis/spine_01, root/pelvis/thigh_l, root/pelvis/thigh_l/calf_l, root/pelvis/thigh_l/calf_l/foot_l]
  translations: propertyStack layers=[cache]       ResolveInfo source=TimeSamples
    time samples=[1001.0, 1073.0, 1239.0, 1267.0, 1291.0, 1311.0, 1383.0, 1395.0]
  rotations: propertyStack layers=[cache]           ResolveInfo source=TimeSamples
    time samples=[1001.0, 1395.0]
  scales: propertyStack layers=[cache]              ResolveInfo source=Default
    composed value = [(1,1,1)] x 6

STEP 8: slot xformOp:translate
value=(41.0977, -0.005, 2.2993)  time samples=[]  propertyStack layers=[master]

STEP 9: PrimStack of every prim under /world/sq02/takes
  genAnim_7c1e4a90, m001, m002, m003, m004: all layers={edits} only

STEP 10/11: stray theatre:genAnim:* props in lay/master/cache: []
            property specs found in L at all: []

STEP 12: skel:animationSource targets=[/world/sq02/chr/hero1_1/manny/Animation]
         theatre:skelRootSuffix = "/manny" (propertyStack layers=[master])
         skel-topology specs (joints/scales/skel:animationSource) found in E: []

STEP 13: bake:cache resolvedPath == payload arc's target-layer realPath (verified by direct
         path comparison after normalization) -> True

STEP 14: V21 canonical hash
shot_start used: 1001.0
character path: /world/sq02/chr/hero1_1
characterXform (row-major 16, via ComputeLocalToWorldTransform(1001)):
  [1,0,0,0, 0,1,0,0, 0,0,1,0, 41.0977,-0.005,2.2993,1]
composed joints (skelJoints input): [root, root/pelvis, root/pelvis/spine_01, root/pelvis/thigh_l, root/pelvis/thigh_l/calf_l, root/pelvis/thigh_l/calf_l/foot_l]
skelJoints digest: 0fb636e7fa8ad4b64f34c43ff4af11f6cf2e832af656732c6eb791674ceadd80
CANONICAL JSON BLOB:
{"character":"/world/sq02/chr/hero1_1","characterXform":["0x1.0000000000000p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x1.0000000000000p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x1.0000000000000p+0","0x0.0p+0","0x1.48c816f0068dcp+5","-0x1.47ae147ae147bp-8","0x1.264f765fd8adbp+1","0x1.0000000000000p+0"],"marks":[{"gait":"auto","hold":"0x1.8000000000000p+1","p":["0x1.48c8160000000p+5","-0x1.47ae140000000p-8","0x1.264f760000000p+1"],"travel":null,"turn":"0x0.0p+0"},{"gait":"auto","hold":"0x0.0p+0","p":["0x1.b45e360000000p+5","-0x1.47ae140000000p-8","0x1.bced920000000p+1"],"travel":null,"turn":"0x0.0p+0"},{"gait":"run","hold":"0x1.0000000000000p+0","p":["0x1.b666660000000p+5","-0x1.47ae140000000p-8","0x1.2000000000000p+3"],"travel":"0x1.3333333333333p+0","turn":"-0x1.6800000000000p+6"},{"gait":"auto","hold":"0x0.0p+0","p":["0x1.ad645a0000000p+5","-0x1.47ae140000000p-8","0x1.ae04180000000p+3"],"travel":null,"turn":"0x0.0p+0"}],"metersPerUnit":"0x1.0000000000000p+0","schema":1,"skelJoints":"0fb636e7fa8ad4b64f34c43ff4af11f6cf2e832af656732c6eb791674ceadd80","startTimeCode":"0x1.f480000000000p+9","takeType":"TheatreGenAnimTake","timeCodesPerSecond":"0x1.8000000000000p+4","upAxis":"Y"}
COMPUTED inputHash: sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83

STEP 15: V22 frame consistency
bake:startFrame=1001 bake:endFrame=1395 bake:substeps=3
cache translations sample frames: [1001.0, 1073.0, 1239.0, 1267.0, 1291.0, 1311.0, 1383.0, 1395.0]
  m001: arrive 0.0s -> 1001 (in samples: True); leave 3.0s -> 1073 (in samples: True)
  m002: arrive 9.9s -> 1239 (in samples: True); leave 9.9s -> 1239 (in samples: True)
  m003: arrive 11.1s -> 1267 (in samples: True); leave 12.9s -> 1311 (in samples: True)
  m004: arrive 15.9s -> 1383 (in samples: True); leave 15.9s -> 1383 (in samples: True)

STEP 16: V23 placeholder honesty
authored inputHash: sha256:PLACEHOLDER-validator-computes-per-doc53-section-8.2
authored solverFingerprint: sha256:MOCK-not-computable-outside-the-editor

STEP 17: V17 root motion check (world_root = slot translate + translations(f)[0], then usd_loc_to_ue)
  frame 1001 (m001): UE=[4109.769821, 229.929996, -0.500000] expected=(4109.77, 229.93, -0.5) within 0.01cm: True
  frame 1073 (m001): same as above, within 0.01cm: True
  frame 1239 (m002): UE=[5454.600143, 347.600007, -0.500000] expected=(5454.6, 347.6, -0.5) within 0.01cm: True
  frame 1267/1291/1311 (m003): UE=[5479.999924, 900.000000, -0.500000] expected=(5480.0, 900.0, -0.5) within 0.01cm: True
  frame 1383/1395 (m004): UE=[5367.399979, 1343.799973, -0.500000] expected=(5367.4, 1343.8, -0.5) within 0.01cm: True

STEP 18: V8 round trips (ue_loc_to_usd exact match / usd_loc_to_ue within 0.001cm)
  m001..m004: authored == ue_loc_to_usd(UE) exactly for all 4 marks; usd_loc_to_ue round trip within
  ~2e-4 cm of the UE source value for all 4 marks (well under the 0.001cm tolerance)

STEP 19: V10 derived kinds: ['START', 'PASS', 'STOP', 'GOAL']
```

### PASS/FAIL table (V1-V23)

| Check | Result | Observed |
|---|---|---|
| V1 | PASS | `GetCompositionErrors()` = `[]`; `ComputeAllDependencies` unresolved = `[]`; layer stack (session layer excluded) = shot root, L, E, M exactly as specified. |
| V2 | PASS | upAxis=`Y`, metersPerUnit=`1.0`, timeCodesPerSecond=`24.0`, startTimeCode=`1001.0`, endTimeCode=`1400.0`. |
| V3 | PASS | `/world/sq02/takes` defined, typeName `Scope`. |
| V4 | PASS | typeName `''`; `takeType`="TheatreGenAnimTake", `schemaVersion`=1, `takeId` matches, `displayName`="Take 1", `nextMarkSerial`=5 — all exact. |
| V5 | PASS | `"7c1e4a903b2d4f6e9a0c5b1d2e3f4a5b"[:8]` = `"7c1e4a90"` = prim suffix. |
| V6 | PASS | rel targets exactly `[/world/sq02/chr/hero1_1]`; target prim valid. |
| V7 | PASS | `markOrder` = `["m001","m002","m003","m004"]`; children set matches exactly; `nextMarkSerial`(5) > max serial(4). |
| V8 | PASS | All 4 marks: authored `position` byte-exact to `ue_loc_to_usd(UE_value, stage)`; `usd_loc_to_ue` round trip within ~2e-4 cm (< 0.001 cm tolerance) on every axis. |
| V9 | PASS | All 4 marks' hold/travel/gait/turn match the table exactly, including the 3 "no spec" assertions (m001 no travel/gait, m002/m004 no travel). |
| V10 | PASS | Derived kinds = `[START, PASS, STOP, GOAL]`. |
| V11 | PASS | Every take/mark prim's `GetPrimStack()` = `{edits}` only; no stray `theatre:genAnim:*` property spec found in L, M, or C. |
| V12 | PASS | `A` typeName `SkelAnimation`; exactly 1 payload arc; introduced in L; target layer = cache; target prim = `/Animation`. |
| V13 | PASS | `joints` `GetPropertyStack()[0]` is in M; composed joints identical (list+order) in A, master, cache (6 names). |
| V14 | PASS | `translations`: `ResolveInfoSourceTimeSamples`, source layer = cache only; samples = `[1001,1073,1239,1267,1291,1311,1383,1395]` exactly. `rotations`: `ResolveInfoSourceTimeSamples`, samples = `[1001,1395]` exactly. |
| V15 | PASS | `scales`: only in cache (no opinion in M), `ResolveInfoSourceDefault`, value = 6x`(1,1,1)`. |
| V16 | PASS | slot `xformOp:translate` static (0 time samples), value `(41.0977,-0.005,2.2993)`, propertyStack = `[master]` only; 0 property specs anywhere in L, and no skel/xform specs authored on the slot path in E. |
| V17 | PASS | `world_root = slot translate + translations(f)[0]` converted via `usd_loc_to_ue`, matches each mark's UE position within ~3e-4 cm (< 0.01 cm) at all 8 sampled frames. |
| V18 | PASS | `bake:cache` resolved path == payload arc's target-layer real path (verified by direct file-path comparison) => take is ACTIVE. |
| V19 | PASS | No `joints`/`scales`/`skel:animationSource` spec anywhere in L or E; L has 0 property specs total (payload arc + overs only). |
| V20 | PASS | `skel:animationSource` targets `[A]`; `theatre:skelRootSuffix`="/manny" authored in M; `slot + suffix + "/Animation"` == A's path exactly. |
| V21 | **REPORTED, not a pass/fail gate** (per spec — authored value is a known placeholder). Canonical JSON blob and `sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83` reported above; computed exactly per doc 53 section 8.2 (float `.hex()` encoding, row-major 16-value characterXform from `ComputeLocalToWorldTransform(1001)` of the slot, sha256 of newline-joined composed joints, marks in markOrder with mark names excluded). **Not patched into the mock files**, per instruction. |
| V22 | PASS | `bake:startFrame`=1001, `bake:endFrame`=1395, `bake:substeps`=3 all exact; every mark's `round(1001+arrive*24)`/`round(1001+leave*24)` lands on a cache sample frame and matches the doc's explicit per-mark frame list exactly (1001/1073, 1239/1239, 1267/1311, 1383/1383). |
| V23 | PASS | `bake:inputHash` = `"sha256:PLACEHOLDER-validator-computes-per-doc53-section-8.2"` (starts with `sha256:PLACEHOLDER`); `bake:solverFingerprint` = `"sha256:MOCK-not-computable-outside-the-editor"` (starts with `sha256:MOCK`). |

**Result: 22/22 hard PASS/FAIL checks PASS (V1-V20, V22-V23); V21 is a report-only check by design and is not
scored PASS/FAIL — no failures, no syntax fixes needed, nothing patched.**

