# 120 - Architecture: previz export (Blender, Maya) - checker, package, import contract

**Status: RATIFIED 2026-11-30 with the lead's changes** (lead: "mostly ratifying the doc; here are the digressions"),
revised the same day by the main agent to match brief 119 as revised (one DCC scene = the whole sequence, Theatre owns
the cut) and Blender as the first DCC. The rows that revision added as *proposal (main agent)* (new checker rules,
Blender mappings, the character section) were ratified the same day: lead "yes to all of 'em. let's treat blender
rudra as canonical". The *proposal* labels below are kept only to show who wrote them.

Lead rulings recorded here (verbatim, 2026-11-30):
- (a) package: "pacakge folder can go to an intermediary location in c:\projects\<proj_name>\interim_packs (next to
  publish). easier to ingest there. agree on the shared assets bit."
- (b) code home: "own repo. feel free to create it. will be distributed as add ons to theatre"
- (c) rule set: "agree on all"
- (d) pick lists: "ok" (dropped: superseded by brief 119 decision 7)
- Earlier the same day (brief 119, "Lead rulings 2026-11-30"): one core with per-app adapters; crowds = every instance
  its own castable character; vehicles = skeletal assets with rigid binding; build order checker+cameras+shots first;
  joints choreoGRAPH does not drive are held at rest and animated by imported clips.

Scope: the checker, the adapters, context, the package format, and the contract Theatre's importer reads. The Theatre
importer and the character conversion are designed here only as far as the package needs them.

Related: 119 (brief), 105 (scene format: Theatre reads every older format), 113 (previz versioning: built, switched
OFF), 118 (animation import by copy, R1 unbuilt), memory `project_gen63_blender_previz` (census of the gen63 scenes).

---

## 1. Pushback on the brief (original review, with outcomes)

| # | Assumption | Outcome |
|---|---|---|
| 1 | Structural groups have identity transforms. | Kept: XF-001 ERROR. In Blender collections carry no transform, so XF-001 is Maya-only. |
| 2 | "Names unique within a group" is a real check. | Kept: NAM-002 is case-insensitive. |
| 3 | The importer can tell a move from a content change. | Kept: per-asset content hash. |
| 4 | Asset geometry is written in a sensible space. | Kept: asset-local geometry, placement separate. |
| 5 | Scope / shot pick lists exist. | Resolved by brief 119 decision 7: free-text names that pass the naming rule; the guard is Theatre's import ("creates new sc_03" / "updates sc_02"). Decision (d) dropped. |
| 6 | A Manny reference exists. | Superseded: characters are converted once onto Manny's skeleton (section 7); the reference is Epic's SKM_Manny. |
| 7 | Scene content is plain. | Kept: explicit rules for every odd case (section 5c), plus Blender's (instances, library overrides, bone parents). |
| 8 | "New path = slot in every shot" is safe. | Resolved by brief 119 decision 5: a new path gets a master slot and per-shot sampling decides where it is visible. |
| 9 | One asset per slot. | Ruled: **shared assets.** Copies of one source (a Blender collection instanced 11 times, a Maya reference) are one asset; each copy is its own slot. |
| 10 | Time is implicit. | Kept: the manifest carries fps and every shot's range. |
| 11 | A reserved container string selects layout mode. | Obsolete: there are no per-shot exports and no layout mode. One export = the whole sequence. |
| 12 | An empty role group is harmless. | Kept: missing role group ERROR, empty role group WARNING naming the consequence. |

---

## 2. Architecture

```
 DCC session (Blender 5.2 / Maya 2026)
 ┌───────────────────────────────────────────────────────────────────────────────┐
 │ adapter (bpy or maya.cmds, thin)                 core (pure Python, no DCC/pxr)│
 │  snapshot_scene()  ─── SceneSnapshot ──────────▶ checker.run(snapshot, rules)  │
 │  select(nodes)     ◀── CheckReport ──────────── findings (rule, sev, msg, nodes)
 │  shots()           ─── [Shot(name, camera, start, end)]                        │
 │  sample(items, shots) ─ world matrices per frame ▶ classify (master / placement│
 │                                                    / take / hidden per shot)   │
 │  bake_skeletal(item, shot) ─ joint locals ─────▶ units (basis, TRS, lens)      │
 │  [Check] [Create groups] [Export]                context.resolve(...)          │
 │                                                  package writer (pxr)          │
 └───────────────────────────────────────────────────────────────────────────────┘
        │  {root}/{proj}/interim_packs/<proj>_<scope>_<UTC>/
        ▼
 Theatre: "Import previz" (theatre_py importer + Unreal action) -> add_asset, previz publish, take writers
```

- **The core is shared and pure Python** (3.11+, so it runs in mayapy 3.11 and Blender's 3.13): structure, scene
  snapshot, rule engine, context resolver, unit and basis conversion, per-shot classification, content hash.
- **Adapters only read the DCC:** snapshot, selection, shots, sampling (the DCC evaluates constraints, drivers, bone
  parents and instances; the core never sees them), and skeletal baking.
- **The package writer uses `pxr`.** Blender 5.2 bundles USD 0.26.3 (verified 2026-11-30), the same as the Theatre
  editor. Maya uses MayaUSD's 0.24 / 0.25; the package must not rely on 0.26-only behaviour so both writers agree.
  *Proposal (main agent):* the writer lives in core behind a lazy `pxr` import, so Blender and Maya share it.
- **Check and Export share one entry point** `run_check(snapshot, ctx)`. Export takes a fresh snapshot, re-runs the
  identical checker, stops on any error, else writes from that same snapshot in the same call. Warnings are copied
  into the manifest.
- **Group creation** creates only missing structural groups/collections, one undo step, touches nothing else.
- **Context** is stored on the scene: a `network` node in Maya, a custom property on the Blender scene
  (*proposal (main agent):* `scene["theatre_previz"]`, a JSON string).

---

## 3. Context (replaces the old state table)

Per brief 119 decision 7:

| Field | Source | Refusal |
|---|---|---|
| project | rez `MVL_PROJECT`, else stored, else picked from the warehouse list | not in the warehouse; warehouse unreachable; rez and stored disagree (both shown) |
| scope | the scene group name (`world/<scope>`) | rez `MVL_SCOPE` set and different (both shown); name fails the naming rule |
| shots | the DCC's shot data (section 6) | handled by the SHOT rules |
| project root | rez `MVL_PROJ_ROOT`, else the add-on preference (default `C:/projects`) | folder missing; resolves to `T:` or under `publish/` |

No container, no target, no layout mode. The import, not the exporter, says whether the scene and each shot are new
or existing.

---

## 4. Conversion conventions

Target (verified): Theatre stages and published assets are Y-up, `metersPerUnit = 1`. Maya, Blender and USD are all
right-handed: no handedness flip. `f` = metres per source unit; `C` = -90 deg about X, `C(x,y,z) = (x, z, -y)`,
`qC` its quaternion; for a Y-up source `C` = identity.

| Quantity | Formula | Notes |
|---|---|---|
| Unit factor `f` | Maya: from the linear unit (mm 0.001 ... mi 1609.344). Blender: `scale_length` (1.0 = metres). | Maya trap: `cmds` returns UI units, the API internal cm; the snapshot carries `matrix_unit`. Blender display units (feet, inches) are irrelevant; only `scale_length` counts. |
| Up axis | Maya: preference. **Blender: always Z-up.** | Every Blender scene takes the `C` path, so it must be tested, not refused. |
| Asset geometry | `p' = f * C(p)`, asset-local | |
| Asset placement | `t' = f * C(t)` (double), `q' = qC * q * qC^-1`, Z-up scale `(sx, sz, sy)` | ADR 45 lesson: scale permutes with the basis. |
| Camera placement | `t' = f * C(t)`, `q' = qC * q` (no right conjugation) | Maya, Blender and USD cameras all look down local -Z with +Y up. |
| Decomposition | world matrix -> translate / orient / scale, recompose and compare (1e-6 relative); residual = shear -> XF-002 | Read evaluated matrices, never channels. |
| Op order | `[translate, orient, scale]` | Theatre scene format 2+. |
| Focal length | `usd = mm / (metersPerUnit * 100)` | Maya and Blender both give mm. |
| Aperture | Maya: `inches * 25.4 / 100`. Blender: `sensor mm / 100`, resolved through `sensor_fit` and the render resolution (AUTO = the larger image side gets `sensor_width`). | *Proposal (main agent).* |
| Skeletal joints | Joint locals converted in the skeleton's own frame; the skel root carries `C`. | *Proposal (main agent);* the old refusal of Z-up characters (CHR-003) is dropped. Golden test required before characters ship. |
| Time | timeCode = DCC frame; `timeCodesPerSecond = fps` | The importer maps each shot's start to 1001. |

Every value is stamped in the manifest `units` block.

---

## 5. Decisions (ratified)

### (a) Package format - RATIFIED

**Location (lead).** `{project root}/{proj}/interim_packs/<proj>_<scope>_<YYYYMMDDTHHMMSSZ>/`, next to `publish/`
(gen63: `C:/projects/gen63/interim_packs/...`). Written to a temp sibling and renamed on success; never overwritten.
Refused on `T:` and anywhere under `publish/`. Theatre's import lists the packs in that folder. *Proposal (main
agent):* the project root is never a literal in code (section 3).

**Shared assets (lead).** One asset per distinct source; every copy is its own slot that references it. Asset name =
the source's name (Blender: the instanced collection or linked collection; Maya: the reference or the asset group).
Two sources with the same name and different content: ERROR (ASSET-001).

**Layout.**
```
<pack>/
  manifest.json
  scene.usda                    # master: slots, shared placements, static cameras  (/world/<scope>/<role>/<name>)
  shots/<shot>.usda             # per shot: placements that differ (one time sample), visibility, animated transforms
  assets/<content_hash>.usdc    # static assets (prp / fol / env), asset-local
  skel/<content_hash>.usdc      # skeletal assets: characters (Manny skeleton + extra joints) and vehicles (rigid)
  anim/<shot>/<slot>.usdc       # UsdSkelAnimation per skeletal slot per shot, every joint of its skeleton
  textures/<sha256>.<ext>
```
Not emitted: Theatre's publish shape (variant wrapper, `kind`). That is the importer's job.

**Per-shot classification** (brief 119 decision 5), done in core from the adapter's samples, recorded per slot per
shot in the manifest: `master` (constant everywhere, same value), `placement` (constant in the shot, differs between
shots), `take` (moves in the shot), `hidden` (hidden for the shot's whole range). Tolerance 0.01 cm / 0.01 deg
(brief 119 risk list).

**Manifest (schema_version 1).**
```json
{
  "schema": "theatre.previz_package", "schema_version": 1,
  "exporter": {"name": "theatre_dcc.previz_export", "version": "0.1.0", "dcc": "blender", "dcc_version": "5.2.44",
               "usd_version": "0.26.3"},
  "checker": {"ruleset": "previz-rules", "version": 1, "errors": 0, "warnings": [{"rule": "STR-005", "message": "...", "nodes": ["world/sc_01/fol"]}]},
  "source": {"scene_file": "C:/.../Desert_seq_layout_V005.blend", "created_utc": "2026-11-30T10:22:31Z",
             "libraries": [{"path": "P:/.../Characters_Rigged.blend", "sha256": "..."}]},
  "context": {"project": "gen63", "scope": "sc_01", "resolved_from": {"project": "rez"}},
  "units": {"source_unit_factor": 1.0, "source_up_axis": "z", "basis_change": "zup_to_yup",
            "meters_per_unit": 1.0, "up_axis": "Y", "transform_ops": ["translate", "orient", "scale"]},
  "time": {"fps": 24},
  "shots": [{"name": "sh010", "camera": "cam_sh010", "start": 1, "end": 49}],
  "content_hash_algo": "theatre-previz-content/1",
  "assets": [
    {"asset_name": "wooden_box", "role": "prp", "kind": "static", "content_hash": "sha256:...", "file": "assets/3f9c....usdc"},
    {"asset_name": "land_cruiser", "role": "prp", "kind": "skeletal_rigid", "content_hash": "sha256:...", "file": "skel/91ab....usdc"},
    {"asset_name": "rudra", "role": "chr", "kind": "character", "content_hash": "sha256:...", "file": "skel/77de....usdc",
     "skeleton": {"id": "manny_ue5", "extra_joints": 41}, "conversion": {"rig_family": "rigify_human_171", "version": 1, "source_sha256": "..."}}
  ],
  "slots": [
    {"path": "/world/sc_01/prp/wooden_box_03", "source_path": "world/sc_01/prp/wooden_box_03", "role": "prp",
     "asset_name": "wooden_box", "per_shot": {"sh010": "master", "sh020": "placement", "sh030": "hidden"}},
    {"path": "/world/sc_01/chr/bodyguard_04", "role": "chr", "asset_name": "bodyguard", "per_shot": {"sh040": "take"},
     "anim": {"sh040": "anim/sh040/bodyguard_04.usdc"}},
    {"path": "/world/sc_01/cameras/cam_sh010", "role": "cameras", "kind": "camera", "per_shot": {"sh010": "take"}}
  ],
  "roles_present": ["chr", "prp", "fol", "env", "cameras"]
}
```

**Where static assets publish (lead, 2026-12-01).** NOT the `previz` category. The studio layout, with the
environment's name in the category slot (what `get_asset_path`, `add_asset` and `ensure_env_assembly` already do):
```
publish/environments/<env>/<env>/<env>.usda     assembly: one entry per tile (translate) + references to the env's
                                                 ground props (patches) in props/<env>/ (each with its transform)
publish/environments/<env>/chnk_XXYY/           a tile: chnk_XXYY.usda (variant terrType "base") -> _base.usda
                                                 -> geo/v001/chnk_XXYY_geo_v001.usdc   (same shape as gen63 `desert`)
publish/props/<env>/<prop>/<prop>.usda          props that belong to this terrain, incl. the dune patches
```
- The environments folder holds ONLY terrain tiles and the assembly (lead: "the environments folder only contains the
  terrain and assembly file"). `<env>` = the name of the collection under `env/` (gen63: **`omanDesert`**, lead; the
  published `desert` is a different, show-sync-managed terrain and is never overwritten: import refuses an existing
  managed environment).
- **Tiling (lead: "partition it into grids of 4x4").** ONE grid (default 4x4, per-export option) over the footprint of
  everything under `env/`; every terrain mesh is cut by that grid and a tile holds that cell's pieces (a per-mesh grid
  would misalign overlapping terrain). Faces go whole to the cell holding their centroid (an exact grid like
  `Sand_Dunes` 1601x1601 cuts on grid lines); seam vertices are duplicated, so no cracks. Pivot = the tile's centre.
  A mesh under `env/` smaller than one cell: WARNING ("is this a prop?").
- **Dune patches are ground props:** published to `props/<env>/`, but REFERENCED FROM THE ENV ASSEMBLY, so placing the
  environment puts them under `/world/<scope>/env/` where choreoGRAPH's ground finder (`animlib/_route_ground.py`: every
  mesh under env, nothing else) sees them. As plain `prp` placements they would not be ground (`Landscape.020` rises
  16 m). `ensure_env_assembly`'s reconcile removes only its own `../<tile>/<tile>.usda` entries, so these survive.
- Vehicles are not terrain props (reused across environments; skeletal in B4): skipped and listed in B2.
- Materials: none in B2 (lead: "skip mats for now. building a separate translation pipe"). UVs and display colour are
  kept.

**Content hash.** SHA-256 over a canonical serialisation of the converted asset-local data: child paths, face
counts and indices, points quantised to 1e-5 m, primary UV set, material assignment, texture byte hashes; for
skeletal assets also joint names, rest transforms and weights (quantised 1e-4). Never the written file. Versioned
algorithm id; an unknown id = treated as changed.

### (b) Code home - RATIFIED: own repo, distributed as Theatre add-ons

- **Repo:** `C:/dev/python/theatre_dcc` (created 2026-11-30, `git init`, nothing committed). Package `previz_export`
  (`core/`, `contract/`, `blender_adapter/`, `maya_adapter/`), add-on wrappers in `addons/blender/` and `addons/maya/`.
  The staged code moved there unchanged except the package rename (`maya_previz_export` -> `previz_export`); 118 core
  tests and 14 mayapy tests pass. The plugin's staging copy was deleted 2026-11-30 (lead).
- **Contract authority stays theatre_py**, because the importer must read every older package forever (doc 105):
  one pure, stdlib-only module (`theatre_py/python/utils/previz_package_contract.py` + `previz_package.schema.json`)
  holding `schema_version`, `WORLD`, `ROLES`, the naming rule and the hash algorithm id. `theatre_dcc` vendors a
  byte-identical copy under `previz_export/contract/` with a hash test. A contract change lands in theatre_py first,
  bumps `schema_version`, and ships the importer's old-version reader in the same change.

### (c) Checker rule set - RATIFIED ("agree on all")

Ratified rows (severity as tabled; the lead's earlier answers applied): STR-001..006, XF-001 (Maya only), XF-002,
NAM-001, NAM-002, GEO-001..005, MAT-001, CAM-001..003, SCN-001, SCN-002, UNIT-002, TIME-001 (24 fps, ERROR).

Changed by today's answers:
- **XF-003 (animated props = ERROR): removed.** Animated props, vehicles and cameras become per-shot takes.
- **STR-004 (missing role group): ERROR**, as tabled.
- **UNIT-001:** Maya as tabled (cm; m, mm warn; imperial refused). Blender: `scale_length` must be 1.0 (ERROR).
- **CHR-001 / CHR-002 / CHR-000 (HumanIK manny_hik reference, 0.1 cm / 0.1 deg): replaced** by CHR-010..013 below.
- **CHR-003 (refuse Z-up characters): removed** (section 4).
- **MAT-001 Blender list** *(proposal, main agent)*: Principled BSDF and Image Texture chains translate; anything else
  (procedural noise, ramps, Geometry-Nodes materials) is a WARNING and shows magenta.

New rows, *proposal (main agent)*, light review needed (they follow from rulings already made):

| Rule | Checks | Sev | Selects |
|---|---|---|---|
| SHOT-001 | at least one shot; every shot has a camera under `cameras` | ERR | the marker / shot node |
| SHOT-002 | shot names pass the naming rule and are unique (case-insensitive) | ERR | the markers |
| SHOT-003 | Blender: an `END` marker after the last shot | ERR | - |
| SHOT-004 | shot shorter than 12 frames | WARN | the marker |
| SHOT-005 | Blender: marker name looks like a frame label (`F_<n>`) | WARN ("name your shots, e.g. sh010") | the markers |
| ASSET-001 | two sources share an asset name with different content | ERR | both |
| INST-001 | Blender: an instance of a collection that is not itself under a role collection's source list (instanced from an unexported collection) | WARN (exported as its own asset) | the instance |
| CHR-010 | a `chr` item is a known rig family (Rigify human 171, Rigify bodyguard 209; Maya S) | ERR | the item |
| CHR-011 | its character has an up-to-date Manny conversion (source hash matches) | ERR ("Convert character first") | the item |
| CHR-012 | Blender: a `chr` item is a library override or an instance of one, never a local copy | ERR | the item |
| CHR-013 | joint names after conversion are valid and unique (Rigify `DEF-brow.B.L.001` renamed) | ERR (conversion bug) | - |
| VEH-001 | a skeletal prop has every mesh parented to a bone or fully weighted to one bone | ERR | the meshes |
| BAKE-001 | an item follows something outside the export (Child Of / parent to an object not under `world`) | WARN (baked to world, the link is lost) | the item |

### (d) Pick lists without rez - DROPPED

Superseded by brief 119 decision 7 (lead: "ok").

---

## 6. DCC mappings

### Blender (first)

- **Structure = collections:** `world / <scope> / {chr, prp, fol, env, cameras}`. An asset is a child collection or a
  single object directly in a role collection. Source path = the collection path (`world/sc_01/prp/wooden_box_03`).
  Anything outside `world` is ignored and listed (SCN-002).
- **Names:** Blender's `.001` suffixes fail NAM-001 at slot level and must be renamed by the artist. Names INSIDE an
  asset are sanitised by the writer (not identity-bearing, so "the tool never renames" holds).
- **Shots = timeline markers bound to cameras:** shot i runs from its marker to the frame before the next marker; the
  last ends at the frame before `END`. Marker name = shot name. No overlap (coverage) in v1 (lead: "fair, ceded").
- **Instances:** a collection instance (empty with `instance_collection`) = a slot referencing the shared asset. An
  instance of a CHARACTER collection = its own `chr` slot (crowds, lead: option 1), its motion = the instance's world
  transform per frame times the source rig's pose.
- **Library overrides** = the asset identity of characters and vehicles (library file + collection name).
- **Evaluation:** the adapter samples evaluated world matrices (`depsgraph`), so Child Of, bone parents (girls on the
  helicopter bone, cameras on Rudra's rig and the helicopter), drivers and rig constraints are baked; the core never
  sees them (BAKE-001 warns when the target is outside the export).
- **Vehicles (lead):** a prop whose meshes are bone-parented to an armature becomes a skeletal asset: one joint per
  bone that carries parts, every part's vertices 100% to its bone. Wheels, rotors and doors ride the skeletal take path.
- **Modifiers:** meshes are written as evaluated at rest (Solidify, Bevel, Geometry Nodes applied); armature skinning
  is read from vertex groups, never applied.

### Maya

As before: `|world|<scope>|<role>|<asset>` transforms; shots = Camera Sequencer `shot` nodes (overlap allowed);
evaluated world matrices. Characters: the Maya S family goes through the same Manny conversion (section 7) instead of
the 1:1 rebuild once that is ruled.

---

## 7. Characters (contract only; the conversion is its own work)

**Ratified 2026-11-30** (lead: "yes to all of 'em"). Characters go onto Manny's skeleton; this replaces brief 119's
1:1 rebuild. **The Blender Rigify Rudra is the canonical Rudra** (lead: "let's treat blender rudra as canonical"); the
Maya Advanced Skeleton Rudra is not exported.
- A character is converted ONCE per rig version onto Manny's skeleton: Manny joint names and exact rest rotations,
  placement "rule on chains, branches on the anatomy" (the blue skeleton of the Maya spike), weights remapped by
  vertex group. Joints Manny lacks (face) are kept as extra joints with correct rest transforms (lead, 2026-11-30).
- The conversion is a separate add-on action ("Convert character"), stored beside the source rig with the source
  file's hash; the exporter copies it into the pack (`skel/`) and refuses a stale one (CHR-011).
- Animation keyed in the DCC is baked per shot onto the converted skeleton: each Manny joint takes its mapped source
  bone's world rotation minus the rest offset; pelvis also translation; extra joints copy their local relative to
  the converted parent. Every joint is written (UsdSkel arrays cover the full joint list).
- choreoGRAPH holds extra joints at their rest locals (verified, `TheatreGenAnimCacheWriter.cpp` unmapped branch).
  The animation import must fill any joint a clip lacks with rest.

---

## 8. Build plan (lead's order: checker + cameras + shots first)

House rules: agents never build Unreal; the code reviewer runs only after the lead has tested a slice.

| # | Slice | Depends on | Done when |
|---|---|---|---|
| 1 | Staging package (core + Maya adapter) | - | **Done**, moved to `theatre_dcc` 2026-11-30. |
| 2 | Contract module in theatre_py + vendored copy + hash test; ruleset updated to (c); stale staging deleted. | - | **Done 2026-11-30**, staging copy deleted: `theatre_py/python/utils/previz_package_contract.py` + its test; vendored copy pinned by hash; `RULESET_V1`. |
| B1 | Blender adapter: snapshot from collections, selection, Create collections, shots from markers, Check panel; SHOT rules live. | 2 | **Written 2026-11-30, tested headless** (127 core, 6 Blender, 14 Maya tests). On the desert scene (never saved) it reports: no world collection, 43 frame-label marker names, no END marker, 4 shots under 12 frames, and after an in-memory rearrangement 53 names that are not USD-safe and the loose items outside world. Not yet: the geometry / material / hidden rules (GEO-002..005, MAT-001: with B3) and the character rules (B5). Awaits the lead's look in the Blender UI. |
| B2 | **Revised 2026-12-01 (lead): cameras + shots + everything static.** Package writer (scene.usda, shots/, assets/, manifest) + terrain tiler + Theatre import: publishes the environment (tiles + assembly) and the static props to the studio layout above, creates the sequence and shots in marker order and length, camera takes through the existing camera import + `register_camera_take`, places the environment and props. Anything that moves or differs between shots is skipped and listed. No materials. Instances export as separate copies (dedupe stays B3). | B1 | The desert's 43 shots open in Theatre with the right cameras and lenses against the tiled `omanDesert`, first frame 1001. **Written 2026-12-01, awaiting the lead's build + run.** Export (theatre_dcc 0.2.0): `core/tiling.py`, `writer/{plan,pack}.py`, `blender_adapter/export.py`, panel Export button; on the desert (in memory, never saved) 43 shots, 16 tiles x 160,801 points, 13 ground props, the 11 boxes as ONE shared asset (a collection holding only instances = one slot per instance), vehicles / characters / the view-layer-excluded `Block_vehicles` skipped with reasons; layout within 0.0038 cm of Blender, cameras exact (position, aim, lens); ~3 min for 2324 frames. Import: theatre_py `assetlib.publish_previz_pack` (studio layout, never overwrites, same content reused, managed env refused), `stagelib.place_previz_pack` (master: env + props + cameras; per shot a camera take via `import_camera_take` + active camera in the scene data; saves master), `utils/previz_pack.py` (reader); `primlib.add_asset._place_asset` gained `exact_name` (DCC slot names are identity; numbered names refused). C++ `Systems/TheatrePrevizImport.cpp`: `Theatre.Previz.List`, `Theatre.Previz.Import <pack>` (checks, publish, the timeline's own Add Shot x N + one apply, place). Dev harness: `theatre_dcc/tools/dev_export_gen63_desert.py`. Tests: 132 core, 7 Blender, 14 Maya (theatre_dcc); 7 new + 736 related (theatre_py). |
| B3 | Shared assets (dedupe), per-shot classification (placement / hidden cheats). | B2 | Layout matches Blender within 0.1 cm in every shot; the 11 boxes are one asset. |
| B4 | Animated props, vehicles (skeletal rigid), and the animation import (doc 118 R1, incl. fill-missing-joints and scripted callers). | B3 | Helicopter rotors, wheels and the convoy play as takes. |
| B5 | Characters: Rigify -> Manny conversion (port of the Maya spike to bpy), character bake, crowds. | B4 (section 7 ratified) | Rudra and Sethji play their Blender animation in Theatre and are castable in choreoGRAPH. |
| B6 | Re-import rules and shot source records through Theatre timeline edits (brief 119 decision 6). | B2..B5 | Brief 119 acceptance criteria. |
| M1 | Maya adapter catch-up (shots, sampling, writer reuse). | B2..B5 | Same criteria on a Maya fixture. |

---

## 9. Assumptions and open questions

- Artist machines: the add-ons are distributed with Theatre (lead); the add-on install / update path is not designed.
- Licence: none (internal tool, lead 2026-11-30). Blender's manifest requires the field, so it carries the label
  `LicenseRef-Mihira-Internal`.
- Blender's USD module is 0.26.3; MayaUSD's is 0.24 / 0.25. Golden packages from both must read identically under
  the editor's 0.26.
- 24 fps is the stage default, not a verified per-project setting (Rigged_Vehicles.blend runs at 30).
- The Theatre publish wrapper for characters and skeletal props is not built (brief 119 risk).
- `T:` / site-root rule: the importer, not the add-on, decides where previz assets publish.
- The girl rig (2 joints) may become a static mesh (lead to look).
- Rudra: the Blender Rigify rig is canonical (lead 2026-11-30).
