# 53-mock-usd — what the GenAnimTake pipeline would author

**2026-09-25 — updated to doc 51 D17** (take + mark data in their own per-character file, REFERENCED into edits).
The take `genAnim_7c1e4a90` and marks `m001`–`m004` moved out of `..._lay_v001_edits.usda` into the new
`sh001/takes/hero1_1/sq02_sh001_hero1_1_genanim.usda` (defaultPrim `hero1_1`, a `Scope`). Edits now holds only
`def Scope "takes" { def "hero1_1" (prepend references = @../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda@) }`.
Composed take path: **`/world/sq02/takes/hero1_1/genAnim_7c1e4a90`** (was `/world/sq02/takes/genAnim_7c1e4a90`).
Three consequences found by testing, not assumed (doc 53 §4.2–§4.3):
- The take's `rel theatre:genAnim:character = </world/sq02/chr/hero1_1>` **does not survive** the move: authored in a
  referenced file its target is outside the reference's namespace and USD drops it — with **no composition error**
  (V29). Replaced by `string theatre:genAnim:characterPath` on the file's root prim (Architect proposal, OW2 change).
- `bake:cache` now anchors to the genanim file: `@./genanim_7c1e4a90/…@` (was `@../../../takes/hero1_1/genanim_7c1e4a90/…@`).
- `takes` is `def Scope` in edits, not D17's literal `over "takes"` — an over-only parent hides every take from
  traversal (V30).
V21's hash is **unchanged** (the `character` input is the same string, now read from `characterPath`). Checks V24–V30
are new; V3, V6, V11, V18 changed to the new paths. The validator now scores every check mechanically.

**2026-09-25 — earlier: doc 51 D16(5)** (turn happens INSIDE the hold): m003 `bake:leaveSeconds` 12.9 -> 12.1, m004
15.9 -> 15.1, cache timeSamples re-timed (1311 dropped; 1383/1395 -> 1363/1375), `bake:endFrame` 1395 -> 1375.

Hand-written `.usda`, companion to `../53-architecture-gen-anim-take.md`. Composes standalone: open
`sequences/sq02/sh001/sq02_sh001.usda`. All asset paths are relative. Directory shape mirrors
`{proj_root}/{proj}/publish/sequences/...` from `stagelib/create_shot.py:37-48` (the `{proj_root}/{proj}/publish`
prefix is dropped). Example: character `hero1_1` (`/world/sq02/chr/hero1_1`), shot `sh001`, sequence `sq02`, one
take with 4 marks, **after one Record, take active**.

## Files

| File | Layer role | What GenAnimTake puts there |
|---|---|---|
| `sequences/sq02/sh001/sq02_sh001.usda` | shot root (`create_shot`) | nothing - subLayers `[lay, ../master]` + stage metadata |
| `sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001.usda` | lay | **only** `over "Animation" (prepend payload = @cache@</Animation>)` - by the existing `load_skel_anim_to_layer` (D8). Unchanged by D17. |
| `sequences/sq02/sh001/lay/layout/v001/sq02_sh001_lay_v001_edits.usda` | edits (edit target) | **only** `def Scope "takes"` + one `def "hero1_1" (prepend references = @../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda@)` - authored once, nothing else (D17) |
| `sequences/sq02/sh001/takes/hero1_1/sq02_sh001_hero1_1_genanim.usda` | **genanim file** (referenced; NOT in the layer stack) | **NEW (D17).** defaultPrim `def Scope "hero1_1"` + `string theatre:genAnim:characterPath`; the take prim, 4 mark prims, the bake record. The only file any GenAnimTake writer touches. |
| `sequences/sq02/master/sq02_master.usda` | master | **nothing new** - minimal stand-in for what `add_asset` + `bind_skel_topology_to_master` author today (slot, `theatre:skelRootSuffix`, static `joints`, `skel:animationSource`). The slot's real payload to the Manny dprim is omitted; a `def SkelRoot "manny"` stands in for its content. |
| `sequences/sq02/sh001/takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda` | baked cache (payload target) | **STUB** `SkelAnimation "Animation"`: 6 joints, 7 samples, root motion in the `root` joint only |

Naming mirrors real code: layer names from `utils/shot_layout_shape.py:89-94`; the cache path is
`save_animation.py:237-244`'s shape with prefix `genanim_<8hex>` and `next_take_version`'s `_v001`; the genanim file
name is D17's (`{seq}_{shot}_{slot}_genanim.usda`, provisional).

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


## Which FILE and prim path changes on each user action (post-D17)

Composed paths: `T = /world/sq02/takes/hero1_1/genAnim_7c1e4a90`, `A = /world/sq02/chr/hero1_1/manny/Animation`.
**G** = `sh001/takes/hero1_1/sq02_sh001_hero1_1_genanim.usda`; G-local paths are written `G:/hero1_1/…`
(= composed `/world/sq02/takes/hero1_1/…`). **E** = edits, **L** = lay. Every G write is via Sdf on G-local paths,
never the stage edit target (doc 53 §4.1 HARD RULE), preceded by the shadow guard (doc 53 §4.4 (i)). G save policy
is OPEN (doc 53 §4.4 (iii); proposal: write-through, each writer saves G).

| Action | G (genanim file) | E (edits) | L (lay) | other disk | take state after |
|---|---|---|---|---|---|
| Create take (first on hero1_1) | **new file**: `G:/hero1_1` (`def Scope`, `characterPath`), `G:/hero1_1/genAnim_7c1e4a90` (identity, `markOrder=["m001"]`, `nextMarkSerial=2`), `…/m001` (position = slot location, hold 0, turn 0) | **once**: `def Scope "takes"` (if absent) + `def "hero1_1" (prepend references = @../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda@)`; must be saved (doc 53 §4.4 (iii) "arc persistence") | — | — | NEVER_BAKED (1 mark, not bakeable) |
| Add mark | new `G:…/genAnim_7c1e4a90/mNNN` (position, hold 0, gait "auto", turn 0); `markOrder` += name; `nextMarkSerial` += 1 | — | — | — | STALE if previously baked |
| Drag mark | `G:…/mNNN.theatre:genAnim:position` only — **one** `set_gen_anim_mark` dispatch on mouse-up; never a UE transform edit on the stage (would land in E and shadow G) | — | — | — | STALE |
| Reorder rows | `G:…/genAnim_7c1e4a90.theatre:genAnim:markOrder` only (START stays first; no prim renamed) | — | — | — | STALE |
| Edit hold / turn | `G:…/mNNN.holdSeconds` / `.turnDegrees` (may flip derived kind PASS <-> STOP) | — | — | — | STALE |
| Set / clear travel | author / **remove the spec of** `G:…/mNNN.travelSeconds` | — | — | — | STALE |
| Set gait | `G:…/mNNN.gait` token | — | — | — | STALE |
| Remove mark | delete `G:…/mNNN` + its `markOrder` entry (one `Sdf.ChangeBlock`); serial never reused | — | — | — | STALE |
| Rename take | `G:…/genAnim_7c1e4a90.displayName` | — | — | — | unchanged (not hashed) |
| **Record / bake** | `G:…/genAnim_7c1e4a90.bake:*` replaced (cache = `@./genanim_7c1e4a90/genanim_7c1e4a90_v{NNN+1}/…@`, inputHash = the hash the solve started from, solverFingerprint, start/end frame, substeps, warnings, bakedAt) + every mark's `bake:arriveSeconds/leaveSeconds`; G saved by `record_gen_anim_bake` | — | `A` payload asset path swapped to `_v{NNN+1}` (D8 activation, `load_skel_anim_to_layer`: remove + add; L saved by `add_payload`) | new immutable `genanim_7c1e4a90_v{NNN+1}/…usd[c]` (written first); old versions kept | FRESH, ACTIVE |
| Activate another take on hero1_1 | — | — | `A` payload asset path swapped to that take's cache | — | this take: FRESH, now inactive (derived) |
| Second take on hero1_1 | new `G:/hero1_1/genAnim_<8hex2>` + its own `m001…` (**same file**; mark names are per take) | — | nothing unless activated | after its first Record: `takes/hero1_1/genanim_<8hex2>/…_v001/…` | NEVER_BAKED |
| Second character (e.g. hero2_1) | **new file** `takes/hero2_1/sq02_sh001_hero2_1_genanim.usda` (`G2:/hero2_1`, `characterPath = "/world/sq02/chr/hero2_1"`, its take + marks) | **one new arc**: `def "hero2_1" (prepend references = @../../../takes/hero2_1/sq02_sh001_hero2_1_genanim.usda@)` under the existing `takes` | its own `over ".../hero2_1/<skelRoot>/Animation"` payload when activated | its own caches under `takes/hero2_1/` | NEVER_BAKED |
| Drag the character itself (existing viewport path) | — | existing `over "hero1_1" { xformOp… }` under `/world/sq02/chr` (not under `takes`) | — | — | STALE (`characterXform` in hash); baked performance moves rigidly with the slot |
| Agent `set_gen_anim_mark` via dispatch | same as the matching card edit | — | — | — | STALE, visible in the card via the USD-change refresh (UNVERIFIED that UE sees a notice from a referenced layer, doc 53 §4.4 (ii)) |
| Delete take | remove `G:/hero1_1/genAnim_7c1e4a90` (and its marks); the arc and file stay (possibly empty of takes) | — | if it was active: `A` payload removed (`unload_skel_anim_from_layer`) | caches kept | — |
| New layout version (out-of-band copy, doc 53 §13.2) | **shared**, not copied: `edits_v002`'s carried arc resolves to the same G | copied arc | copied payload (per version from then on) | — | shared across versions; after a re-Record in one version the other derives INACTIVE (doc 53 §4.4 (iv), OPEN) |

The first take's cache stays on disk untouched when a second take on the same character is activated, and becomes
inactive by derivation (its `bake:cache` no longer equals the lay payload). Ghosts of the inactive take read its cache
directly. Activation swaps the **same single** `A` payload (one active take per prim,
`UTheatreShots::ActivateTakeForPrim`).

## Validation expectations

For the validator (usd-core / rez `OpenUSD-25.05`). Open `sequences/sq02/sh001/sq02_sh001.usda` with
`Usd.Stage.Open`. `E` = edits, `L` = lay, `M` = master, `G` = the genanim file, `C` = the cache layer.
`T = /world/sq02/takes/hero1_1/genAnim_7c1e4a90`. Where a check needs the theatre_py helpers, import
`theatre_py.python.utils.usd_conversion_utils` with `C:\dev\python` on `sys.path` (the module imports only `pxr`).

- **V1** Stage opens with no composition errors and every asset path resolves (`UsdUtils.ComputeAllDependencies`
  reports no unresolved paths; 6 layers incl. G). Root layer stack order: shot root, `L`, `E`, `M` (G is referenced,
  not in the stack).
- **V2** Stage metadata: upAxis `"Y"`, metersPerUnit `1`, timeCodesPerSecond `24`, startTimeCode `1001`, endTimeCode `1400`.
- **V3** `/world/sq02/takes` is defined, typeName `"Scope"`; `/world/sq02/takes/hero1_1` is defined, typeName
  `"Scope"` (authored only in G).
- **V4** `T` is defined, typeName `""` (typeless). `theatre:takeType == "TheatreGenAnimTake"`,
  `schemaVersion == 1`, `takeId == "7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b"`, `displayName == "Take 1"`,
  `nextMarkSerial == 5`.
- **V5** `takeId.replace("-", "")[:8] == "7c1e4a90"` == prim-name suffix.
- **V6** (D17 form) `/world/sq02/takes/hero1_1.theatre:genAnim:characterPath == "/world/sq02/chr/hero1_1"`, that
  prim is valid, and its name == the arc prim's name == G's `defaultPrim` == G's slot directory (`hero1_1`); no
  `theatre:genAnim:character` rel exists anywhere under the arc.
- **V7** `markOrder == ["m001","m002","m003","m004"]`; `T`'s children are exactly those four (as a set);
  `nextMarkSerial` > 4.
- **V8** For each mark, `position` (typeName `point3f`) equals **exactly** `ue_loc_to_usd(UE_value, stage)`; and
  `usd_loc_to_ue(position, stage)` is within 0.001 cm of the UE value on every axis.
- **V9** Mark params: `m001`: hold 3.0, turn 0.0, **no** `travelSeconds`, **no** `gait`. `m002`: hold 0.0, **no**
  `travelSeconds`, gait `"auto"`, turn 0.0. `m003`: hold 1.0, travelSeconds 1.2, gait `"run"`, turn -90.0.
  `m004`: hold 0.0, **no** `travelSeconds`, gait `"auto"`, turn 0.0.
- **V10** Derived kinds == `[START, PASS, STOP, GOAL]`.
- **V11** Prim-spec provenance: `/world/sq02/takes` from `E` only; `/world/sq02/takes/hero1_1` from `{E, G}`; `T` and
  every mark from `G` only. No `theatre:genAnim:*` property authored in `L`, `M`, `C` or `E`.
- **V12** `A` has typeName `"SkelAnimation"` and exactly one payload arc, introduced in `L`, target layer `C`, target
  prim `/Animation`.
- **V13** `joints` on `A` resolves from **master**; composed `joints` == `C`'s == master's (6 names, same order).
- **V14** `translations` resolves from `C` (TimeSamples) with samples `[1001,1073,1239,1267,1291,1363,1375]`;
  `rotations` from `C` with `[1001, 1375]`.
- **V15** `scales` resolves from `C` only, static, 6 x `(1,1,1)`.
- **V16** Slot `xformOp:translate` static, `(41.0977, -0.005, 2.2993)`, authored only in `M`.
- **V17** Root motion: `usd_loc_to_ue(slot translate + translations(f)[0])` within 0.01 cm of START at 1001/1073,
  m002 at 1239, m003 at 1267/1291, m004 at 1363/1375.
- **V18** `T.bake:cache` (authored `./…`, anchored to **G**) resolves to an existing file equal to `A`'s payload
  target (=> ACTIVE).
- **V19** No `joints`/`scales`/`skel:animationSource` spec in `L`, `E` or `G`; `L` has no property specs at all.
- **V20** `skel:animationSource` targets `[A]`; slot `theatre:skelRootSuffix == "/manny"` (in `M`); slot + suffix +
  `/Animation` == `A`.
- **V21** (report only) `inputHash` per doc 53 §8.2, `character` = V6's `characterPath`; report blob + hash and
  compare with the pre-D17 value.
- **V22** `bake:startFrame/endFrame/substeps == 1001/1375/3`; per-mark arrive/leave frames 1001/1073, 1239/1239,
  1267/1291, 1363/1363, all cache sample frames.
- **V23** `bake:inputHash` starts `sha256:PLACEHOLDER`, `bake:solverFingerprint` starts `sha256:MOCK`.
- **V24** (a) `E` holds exactly one arc per character and no take/mark specs: `E:/world/sq02/takes` is `def Scope`
  with exactly one child `hero1_1`, which is typeless and carries exactly one reference (asset
  `../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda`, defaultPrim target) and no payload; `E` has **no** prim
  spec below the arc and **no** property spec anywhere under `/world/sq02/takes`.
- **V25** (b) `T` and `T/m001…m004` are defined at the composed paths, are visited by default `stage.Traverse()`, have
  specs in G at `/hero1_1/…`, and **no layer of the root layer stack (session included) holds any spec below the arc**
  (the doc 53 §4.4 (i) shadow guard, run mechanically).
- **V26** (c) `A`'s payload still resolves to the cache v001 file (exists), G's `bake:cache` resolves to the same file,
  and the 7 root samples compose on `A`.
- **V27** (d) the character reference is intact after composition: `characterPath` resolves to a valid Xformable
  prim, and no relationship anywhere on the stage has authored-but-dropped targets.
- **V28** (e) `stage.GetCompositionErrors()` is empty. **Not sufficient on its own** — see V29.
- **V29** Negative control (in-memory, not the mock): a take `rel theatre:genAnim:character = </world/sq02/chr/hero1_1>`
  authored inside a referenced file composes with `HasAuthoredTargets() == True`, `GetTargets() == []` and
  `GetCompositionErrors() == []` — the target is dropped silently (only a TF warning at query time). PASS = the trap
  reproduces (so the design must not rely on the rel).
- **V30** Negative control (in-memory): with D17's literal `over "takes"` instead of `def Scope`, `/world/takes` is
  undefined and `Traverse()` yields nothing below it. PASS = the trap reproduces (so the mock must, and does, use
  `def Scope`, V24).

## Validation output

**Re-run 2026-09-25 after applying doc 51 D17** (take + marks moved to G; edits reduced to the arc; character rel ->
`characterPath`; `bake:cache` re-anchored). **usd-core `(0, 26, 8)`**, system `python` on PATH.

**Command run**:
```
python "C:\Users\MUKUND~2.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\f873e9ac-269f-41d4-a329-9c602ea94dc3\scratchpad\validate_53_mock.py"
```
**Script** (scratch, not checked in): same path. Rewritten for D17: new paths (`T` under `/world/sq02/takes/hero1_1`),
the genanim layer added, **every check now scored mechanically by the script** (the pre-D17 run printed values and
was scored by hand), V24–V30 added. Pre-D17 script kept alongside as `validate_53_mock_pre_d17.py`. Full stdout in
`out_d17.txt` next to it.

**No syntax/typo fixes were needed**; all 6 layers parsed on the first `Sdf.Layer.FindOrOpen`. One edit error of my
own during authoring, fixed before the validated run: the first generated G had wrong indentation (cosmetic in usda,
fixed by hand; no value affected). The only stderr line in the run is the TF warning the V29 negative control
deliberately provokes (`… refers to a path outside the scope of the reference … Ignoring.`).

### Stdout (verbatim, check lines)

```
usd-core: (0, 26, 8)
layer stack: ['sq02_sh001.usda', 'sq02_sh001_lay_v001.usda', 'sq02_sh001_lay_v001_edits.usda', 'sq02_master.usda']
[V1] PASS: compErrors=[]; unresolved=[]; deps layers=6 ['sq02_master.usda', 'sq02_sh001.usda', 'sq02_sh001_hero1_1_genanim.usda', 'sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda', 'sq02_sh001_lay_v001.usda', 'sq02_sh001_lay_v001_edits.usda']; stack==[root,L,E,M]: True (G is NOT in the layer stack - it is referenced)
[V2] PASS: ('Y', 1.0, 24.0, 1001.0, 1400.0)
[V3] PASS: takes defined=True type='Scope'; /world/sq02/takes/hero1_1 defined=True type='Scope' (type authored only in G)
[V4] PASS: type='' {'takeType': 'TheatreGenAnimTake', 'genAnim:schemaVersion': 1, 'genAnim:takeId': '7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b', 'genAnim:displayName': 'Take 1', 'genAnim:nextMarkSerial': 5}
[V5] PASS: 7c1e4a90
[V6] PASS: characterPath='/world/sq02/chr/hero1_1' (on /world/sq02/takes/hero1_1) valid=True; names prim/arc/defaultPrim/dir = hero1_1/hero1_1/hero1_1/hero1_1; retired rel present on: []
[V7] PASS: markOrder=['m001', 'm002', 'm003', 'm004'] children=['m001', 'm002', 'm003', 'm004'] (token[] = names, not paths: not remapped)
[V8] PASS: m001: exact=True maxdiff=1.8e-04; m002: exact=True maxdiff=1.4e-04; m003: exact=True maxdiff=7.6e-05; m004: exact=True maxdiff=2.7e-05
[V9] PASS: (hold, travel, gait, turn) = {'m001': (3.0, None, None, 0.0), 'm002': (0.0, None, 'auto', 0.0), 'm003': (1.0, 1.2, 'run', -90.0), 'm004': (0.0, None, 'auto', 0.0)}
[V10] PASS: ['START', 'PASS', 'STOP', 'GOAL']
[V11] PASS: 7 prims checked; prim-stack mismatches=[]; theatre:genAnim:* props outside G=[] (takes scope: E only; arc prim: E+G; take + marks: G only)
[V12] PASS: type=SkelAnimation payloadArcs=1 introduced in L; target=sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda</Animation>
[V13] PASS: joints top layer=sq02_master.usda; identical in A/M/C: True
[V14] PASS: translations samples=[1001, 1073, 1239, 1267, 1291, 1363, 1375] rotations samples=[1001, 1375]
[V15] PASS: scales from cache only, 6 x (1,1,1)
[V16] PASS: value=(41.0977, -0.005, 2.2993) layers=['sq02_master.usda']
[V17] PASS: max deviation over 7 frames = 1.8e-04 cm
[V18] PASS: authored='./genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda' -> resolved (anchored to G) == payload target file: True
[V19] PASS: skel specs in L/E/G=[]; props in L=[]
[V20] PASS: animationSource -> [A]; suffix '/manny' authored in M
CANONICAL JSON BLOB:
{"character":"/world/sq02/chr/hero1_1","characterXform":["0x1.0000000000000p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x1.0000000000000p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x0.0p+0","0x1.0000000000000p+0","0x0.0p+0","0x1.48c816f0068dcp+5","-0x1.47ae147ae147bp-8","0x1.264f765fd8adbp+1","0x1.0000000000000p+0"],"marks":[{"gait":"auto","hold":"0x1.8000000000000p+1","p":["0x1.48c8160000000p+5","-0x1.47ae140000000p-8","0x1.264f760000000p+1"],"travel":null,"turn":"0x0.0p+0"},{"gait":"auto","hold":"0x0.0p+0","p":["0x1.b45e360000000p+5","-0x1.47ae140000000p-8","0x1.bced920000000p+1"],"travel":null,"turn":"0x0.0p+0"},{"gait":"run","hold":"0x1.0000000000000p+0","p":["0x1.b666660000000p+5","-0x1.47ae140000000p-8","0x1.2000000000000p+3"],"travel":"0x1.3333333333333p+0","turn":"-0x1.6800000000000p+6"},{"gait":"auto","hold":"0x0.0p+0","p":["0x1.ad645a0000000p+5","-0x1.47ae140000000p-8","0x1.ae04180000000p+3"],"travel":null,"turn":"0x0.0p+0"}],"metersPerUnit":"0x1.0000000000000p+0","schema":1,"skelJoints":"0fb636e7fa8ad4b64f34c43ff4af11f6cf2e832af656732c6eb791674ceadd80","startTimeCode":"0x1.f480000000000p+9","takeType":"TheatreGenAnimTake","timeCodesPerSecond":"0x1.8000000000000p+4","upAxis":"Y"}
[V21] REPORT: sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83 (pre-D17: sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83; identical: True)
[V22] PASS: bake start/end/substeps=(1001, 1375, 3); arrive/leave frames={'m001': (1001, 1073), 'm002': (1239, 1239), 'm003': (1267, 1291), 'm004': (1363, 1363)}
[V23] PASS: sha256:PLACEHOLDER-validator-computes-per-doc53-section-8.2 / sha256:MOCK-not-computable-outside-the-editor
[V24] PASS: E takes spec: def Scope=True; children=['hero1_1']; arcs=[('../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda', '<defaultPrim>')]; payloads=[]; prim specs below the arc=[]; property specs under takes=[]
[V25] PASS: defined=True; in default Traverse=True; G specs at /hero1_1/...=True; shadowing specs in root layer stack (incl. session)=[]
[V26] PASS: L payload -> cache v001 (exists); G's bake:cache, anchored to G, -> the same file; 7 root samples compose on A
[V27] PASS: characterPath '/world/sq02/chr/hero1_1' -> valid Xformable prim; stage-wide rels with authored-but-dropped targets=[]
[V28] PASS: []  NOTE (V29): this check cannot see a dropped rel target
[V29] PASS: rel authored in the referenced file: HasAuthoredTargets=True GetTargets=[] GetCompositionErrors=[] -> target DROPPED, surfaced only as a TF warning at query time
[V30] PASS: with `over "takes"`: takes defined=False, Traverse=['/world'] -> D17's literal `over` would hide every take; the mock authors `def Scope` (V24)
SCORED: 29/29 PASS; FAIL: []; REPORT-ONLY: ['V21']
```

### Supporting probes (scratch, not part of the scored run)

- `reltest/probe_rel.py` — first reproduction of the rel drop on files on disk (same result as V29; also showed an
  *internal* rel `</hero1_1/genAnim_x/m001>` IS remapped correctly to `/world/sq02/takes/hero1_1/genAnim_x/m001`, and a
  `string` path and `token[]` pass through untouched).
- `probe_shadow.py` — doc 53 §4.4 (i), in memory, never saved (layers reloaded afterwards; mock files verified
  unchanged): a composed-stage `Set` on `m002.position` with E as edit target authored an `over` chain in E; a
  subsequent Sdf write of `(9,9,9)` to G left the composed value at E's `(1,2,3)` — silently. The V25 guard lists the
  three offending specs.
- `savetest/` (a scratch **copy** of the mock, deleted after the test) — `Usd.Stage.Save()` saved a dirty G (a referenced layer, not in the
  stack). Note: a WebFetch summary of the UsdStage docs claimed the opposite ("local layer stack only"); the verbatim
  doc text ("all dirty layers contributing to this stage") and the test agree with each other, the summary was wrong.

### PASS/FAIL table (V1-V30)

| Check | Result | Observed |
|---|---|---|
| V1 | PASS | no composition errors, 0 unresolved, 6 dependency layers incl. G; stack = root, L, E, M |
| V2 | PASS | Y / 1.0 / 24 / 1001 / 1400 |
| V3 | PASS | `takes` Scope; `takes/hero1_1` Scope (type from G) |
| V4 | PASS | typeless; identity attrs exact |
| V5 | PASS | `7c1e4a90` |
| V6 | PASS | `characterPath` = `/world/sq02/chr/hero1_1`, valid; prim/arc/defaultPrim/dir names all `hero1_1`; no retired rel |
| V7 | PASS | markOrder and children exact |
| V8 | PASS | exact `ue_loc_to_usd` match; round trip <= 1.8e-4 cm |
| V9 | PASS | all params incl. the "no spec" assertions |
| V10 | PASS | START, PASS, STOP, GOAL |
| V11 | PASS | takes: E; arc: E+G; take + 4 marks: G only; no stray `theatre:genAnim:*` specs |
| V12 | PASS | one payload arc from L to C `</Animation>` |
| V13 | PASS | `joints` from M, identical in A/M/C |
| V14 | PASS | sample frames exact |
| V15 | PASS | `scales` from C only |
| V16 | PASS | slot translate static, from M only |
| V17 | PASS | <= 1.8e-4 cm at all 7 frames |
| V18 | PASS | `./`-relative `bake:cache` anchored to G == payload target |
| V19 | PASS | no skel topology in L/E/G; L has 0 property specs |
| V20 | PASS | binding + suffix intact |
| V21 | REPORT | `sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83` — **identical to pre-D17** (same `character` string, now from `characterPath`; no other input moved). Not patched into the mock. |
| V22 | PASS | frames exact |
| V23 | PASS | placeholders honest |
| V24 | PASS | E: `def Scope "takes"` > one typeless `hero1_1` with exactly one reference, no payload, nothing below, no properties |
| V25 | PASS | composed take + marks defined and traversed; no shadowing spec in any root-stack layer |
| V26 | PASS | payload + `bake:cache` both -> cache v001 |
| V27 | PASS | character path resolves; 0 dropped rel targets stage-wide |
| V28 | PASS | `GetCompositionErrors()` empty (insufficient alone — V29) |
| V29 | PASS | trap reproduced: rel in referenced file -> targets `[]`, composition errors `[]` |
| V30 | PASS | trap reproduced: `over "takes"` -> undefined, not traversed |

**Result: 29/29 scored checks PASS (V1-V20, V22-V30); V21 report-only, hash unchanged. No semantic failures. V29 and
V30 are negative controls: they PASS by reproducing the traps the design avoids — if a future USD release changes
either behaviour they will FAIL, which is the signal to revisit doc 53 §4.2/§4.3.**
