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
publish/props/<env>/<prop>/<hash16>/<prop>.usda props that belong to this terrain, incl. the dune patches
```
**Prop folders are content-named (2026-12-09, lead: "go for it" on option 3).** `<hash16>` = the first 16 hex of
`utils/content_digest.directory_digest` over the published folder (the twin of show sync's `content_digest`, same
golden vector), so show sync's check-in accepts it as a unit. The bytes are deterministic: the interface stamps only
the source content hash (no pack name), so the same asset from two packs lands in ONE folder (verified: two clean
publishes of the gen63 sc04 pack give identical folder names). Built in `.tmp.<uuid>` beside the final folder, renamed
once (`ensure_dprim._publish_tmp_dir`); an existing folder with the same digest is reused, changed content gets a NEW
folder and the old one stays (nothing placed moves until something re-points it). The env assembly references ground
props at `../../../props/<env>/<prop>/<hash16>/<prop>.usda` and stamps that set (`theatre:previz:groundProps`): a
changed ground prop is a changed environment (refused until re-import, B6). `place_previz_pack` finds the folder by
the stamped content hash (`find_published_prop`).
- **No format bump, no upgrader** (exception to doc 105, main agent's call): the flat 12-01 layout
  (`<prop>/<prop>.usda`) was never released; the only copy (gen63 sc04, one machine) is cleaned and re-imported. An
  old flat folder is REFUSED with "remove that folder and import again", never read.
- **Split with show sync:** Theatre owns the folder shape and the import; show sync's check-in must walk the env
  assembly's references so the ground-prop folders travel with the environment (else they are silently missing on
  another machine). A shared import -> check-in test belongs on the show-sync side.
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

**B5 status (2026-12-11):** written on branch `b5-characters` (theatre_py + theatre_dcc, no C++ change): pack schema 3, asset kind `character` (asset_type `characters`, `chr` slots, Manny's 161 joints + `x_*` extras, SkelRoot rotateX -90 + scale 0.01 like the kit Manny, skinned meshes), published to `publish/characters/dcc/<asset>/<hash16>/`. Headless sc04 export: Rudra, Rudley, Sethji, Assistant_03, Pilot, worst 1.26 cm vs Blender's deformed mesh. Lead re-imported it on sc04 2026-12-11: "this stuff works, beautifully" (playback). Not yet confirmed: choreoGRAPH cast + bake calibration. Open: riders (Pilot, Rudra in 071-076) come over as root-bone travel, not attached to the helicopter; every shot gets a joint take even when static (pack 386 MB); crowds.

**B5 rulings (lead 2026-12-10, "agree with your decisions"), amending the above:**
- **Converted at export, nothing stored.** The source rigs are linked from P: (never written), and the conversion is
  deterministic and cheap: Rigify DEF bones map 1:1 onto Manny joints, each mapped joint = its DEF bone's world x a
  constant offset, so linear-blend skinning reproduces Blender exactly with the weights merely renamed (no per-vertex
  refit, unlike the Maya spike). Only joints Manny has more of (spine 3 -> 5, twists) are in-between joints, for the
  choreoGRAPH retarget's sake. The "Convert character" action and CHR-011 (stale conversion) are dropped.
- **Shape-key faces out of v1** (only the Avatar* heads: Assistants, Pilot, Young_Man; none animated in sc04).
  DEF-bone faces (Rudra, Rudley, Sethji) are extra joints.
- **Crowds:** Bodyguards = one converted character placed per instance (object motion + the shared pose); Girl /
  Girl_heli are 2-bone rigs, not Rigify characters = props. After Rudra + Sethji.
- **Placement** follows the spike's best-measured HYBRID: Manny's local directions on chains, the character's own
  anatomy on the branches (thigh, clavicle, thumb_01). Rest = Manny's rest rotations (the bake's >= 95 % within 1 deg
  gate); bind = the character's own rest pose, so rest != bind for a character (the first thing to verify in UE).
- Census + research 2026-12-10: 6 heroes share one 171-DEF set (98 face); Rudley = 3 face names differ; Bodyguards =
  +38 (helpers, toes); DEF bones are parented to ORG/MCH (convert by world matrix, never DEF parenting); motion is on
  controls only (read evaluated); headless evaluation works with autoexec off. Manny reference: the kit crate
  `Content/BlockoutKit/characters/manny/arg/manny_arg.usd` (161 joints), cross-checked against
  `C:/dev/mannys/manny_skin_spike/manny_mb_skeleton.json`. Work on branch `b5-characters` (theatre_py, theatre_dcc).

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
| B7 | Individual assets (section 8a): Blender asset mode, `"kind": "assets"` pack, Theatre Import asset = local publish + site mirror + warehouse registration, versioned re-publish. Store FBX through the same path (Blender as the FBX host). | B2; B4/B5 for rigged / characters | A prop exported from its own .blend is draggable from the asset browser on another machine; a re-export with a change shows v002 everywhere it is placed. |
| M1 | Maya adapter catch-up (shots, sampling, writer reuse). | B2..B5 | Same criteria on a Maya fixture. |

**Plan revised 2026-12-09 (lead).** Order B3 -> B4 -> B5 -> B7; M1 (Maya), Houdini, no-terrain environments, lightrig
deferred until a production needs them. Rulings:
- **Cameras and shots are owned by Theatre after the import** (lead: "cameras need to be iterated on in Theatre"). No
  later import ever touches a scene's cameras, shot boundaries or anything edited in Theatre. Re-import (B6) shrinks to
  prop / vehicle / character ANIMATION and changed assets, and lands inside B4 / B5 as a new take version (like a
  re-record), never an overwrite.
- **Shot source records (lead: "go with (a)")**: the import writes, per shot, the DCC frame range it came from (start,
  end, pack, source file) into the scene data. A later animation import maps DCC frames to the shot through it, so a
  shot trimmed or moved in Theatre takes the matching slice of the new animation. Rejected: refusing re-import into a
  re-timed shot (blocks the scenes artists worked on) and mapping by raw frame number (silently offset). Written from
  B3; scenes imported before it (gen63 sc04) are backfilled from their pack while no shot has been re-timed.
- No separate "static re-import" phase: cameras are not re-imported, so it has no user.
- **Shot source records BUILT 2026-12-09 (theatre_py only, no C++).** Record key `dcc_source` = {start, end,
  local_start, fps, pack, file} on the shot's scene-data record, stored as `theatre:shot:dccSource:{start, end,
  localStart, fps, pack, file}` (`utils/scene_data.py`, the `catalog_shot_id` pattern: optional, additive, no format
  bump). Kept by every editor save (not an editor key, merged back like the catalog id), `add_take_to_shot` and a
  rename; CARRIED by a duplicate. Mapping = `scene_data.dcc_frame_for_local`, a fixed offset: Theatre's only resize
  moves a shot's END (`STimelineShotSection` end edge; local start never moves; split refused at format 3), so
  local_start <-> start never changes. Written by `place_previz_pack`; scenes imported before it are backfilled by
  `stagelib.record_previz_shot_sources(stage, pack)` (agent-refused; refused whole when any pack shot is missing or
  re-timed, or already holds a different record). C++ reads shot records by field name, so older and current builds
  ignore it. Gap: an older theatre_py that saves the shot drops it (the catalog id has the same exposure).
- **Per-shot visibility (the rest of B3)**: the gen63 pack has NO object shown in some shots and hidden in others (its
  skipped list is empty of them), so it waits for a scene that needs it; the exporter keeps skipping and listing such
  objects.
- **B4 WRITTEN 2026-12-10 (theatre_dcc + theatre_py + one C++ console command). Built and run by the lead the same day:
  `Theatre.Previz.ReimportAnim gen63_sc04_20261210T061045Z` on the already-imported sc04 (placing the vehicles the
  pre-B4 import skipped); lead: "things went well"; confirmed: joint
  animation plays in the scene view (value clips), and a vehicle with no joint take in a shot sits at its rest pose.**
  Pack schema 2 (contract `SCHEMA_VERSION = 2`; the reader takes 1 and 2). What it is:
  - **Vehicle** = a prp slot holding ONE armature. Each mesh is carried by a bone (or the rig object) through any chain
    of object parents; the carriers become joints. Asset space = the rig at REST (`bone.matrix_local`), so a re-export
    with new animation keeps the same asset and content folder. The BODY joint = the carrier with the most points;
    the slot's transform follows it (S(f) = P_body(f) inv(J_body)); every other carrier is a joint directly under it
    (L_c = inv(P_body) P_c). A part that moves relative to its bone, a deforming (armature-modifier) mesh, animated
    shape keys, changing scale, or per-shot visibility = skipped and listed. Published to
    `publish/props/vehicles/<asset>/<hash16>/` (`asset_category` in the manifest); the same source asset with
    different content (gen63: one helicopter has a hidden door, so 4 parts) gets its own name (`<slot>`, then `_2`...).
  - **Animated prop** = an object slot (with its children) that moves rigidly: a static asset + slot takes.
  - **Takes only where the shot differs from master** (master = the first DCC frame): the slot transform -> a prop
    take (`save_animation(prefix="previz", flatten=False)`); the joints -> a DCC-shaped joint take
    `takes/<slot>/anim/vNNN/{seq}_{shot}_{slot}_anim_vNNN.usdc`, re-timed to the shot's frames, payloaded by the lay
    (`load_skel_anim_to_layer`). One flatten per shot, one scene-manifest regeneration (`stagelib/_previz_anim.py`).
  - **Re-import** (`stagelib.import_previz_animation`, console `Theatre.Previz.ReimportAnim <pack>`): animation,
    every take a NEW version (`previz_vNNN`, `anim/vNNN`), never a camera / shot / existing placement. A Theatre shot
    covers DCC frames [dcc_source.start, + its length - 1] and takes the pack shot that CONTAINS them, however the new
    export cuts its shots; spanning two pack shots, no record and changed rigs (joints differ) are listed, never
    written. **Missing slots are placed** (lead 2026-12-10, "if something doesn't exist in it, allow the import"):
    published (`publish_previz_slot_assets`, never the environment), placed by the first import's own `place_slot`,
    master saved once, then their takes. A camera or ground prop the scene lacks is listed, never added. Known limit:
    a slot deleted in Theatre on purpose is placed again (no record of what an import placed). Past the last pack shot's end = the take holds its last frame (listed).
  - Verified headless on gen63 sc04 (Blender 5.2, autoexec off): 10 vehicles exported (2 helicopters, Innova, 6 Land
    Cruisers, truck); see the run note below for the playback check. Not verified: UE's binding of the rigid skin
    (constant interpolation, one joint per mesh), the scene view (value clips) of joint takes, and a shot WITHOUT a
    joint take showing the rest pose (master's `Animation` lists joints but no transforms; UsdSkel falls back to
    rest - characters rely on the same).

---

## 8a. Scope expansion (lead's whiteboard, 2026-12-09)

Source: the "previz export" whiteboard (claude.ai artifact `5nE1wo2yDBP2t7S7mzXnuw`, by the lead + "powers that be").
It adds Houdini as a third DCC, Unreal / Unity Asset Store FBX as a source, a per-asset-type export decision tree,
environment branches, warehouse-backed scene checks and a lightrig. Rulings on the main agent's pushback (lead,
2026-12-09):

- **The pack stays the boundary** (lead: "agree and we go with what we've built"). The board's scene branch ended in
  "write out shot usd compositions + scene clips" inside the exporter; that stays Theatre import's job (timeline Add
  Shot, `import_camera_take`, scene data), because those files are Theatre's versioned scene format (doc 105) and three
  DCC add-ons writing them would each have to track every format bump. Board box amended 2026-12-09.
- **Duplicate props are caught by content hash, not by naming** (lead: "agree"). The board's "props need to be named
  properly so we don't export 1000 unique props" becomes: identical geometry = one asset whatever its name (the hash
  exists since B2); names only choose the shared asset's name. Folds into B3.
- **Store assets run the individual-asset pipeline** (lead: "the import pipeline will run similar to that of an
  individual asset in a dcc"): an FBX from the Unreal / Unity store (single asset or pack -> split into assets) goes
  through the same decision tree as a DCC asset (rigged? character? -> static / USD skel / Manny). Store packs carry no
  full environments (board).
- **DCC outliner = the board's names, taken at face value** (lead: "yes, and take the board at face value. the
  internal theatre outliner asset types are a shorter version of these"):
  `<scene> / {characters, props, foliage, environments} / <category> / <asset>`, plus `<scene> / cameras` and
  `<scene> / lightrig`. The adapter maps to Theatre's short roles (`chr, prp, fol, env`); the pack, the contract
  `ROLES` and Theatre's stage keep the short names. The category level is new: the artist's category collection is
  the publish category (`publish/<asset-type>/<category>/<asset>/`), which replaces "category = env name" for props
  (for omanDesert they coincide). Supersedes section 6 "Structure = collections" once built.
- **Characters onto Manny = a research topic** (lead: "excellent research topic ... scale our characters up and down
  easily ... kids and ogre giants"). Split by the main agent: a RIGGED character's conversion is deterministic
  engineering (section 7, ratified: joints from the source rig, weights remapped by vertex group); an UNRIGGED
  character (fit Manny's skeleton, then skin) is the research. Proportion range (kids, giants) is the research's
  stated goal and its acceptance set, see the analysis in the 2026-12-09 session.

- **Blender role names (lead, 2026-12-09):** "keep our outliner in theatre. keep this in blender. build a map which
  maps chr -> character, etc. everything else stays the same". Built the same day: `core/structure.BLENDER_ROLE_NAMES`
  (`chr->characters, prp->props, fol->foliage, env->environments, cameras->cameras`), the checker reads role groups
  through `role_names(snapshot.dcc)` and words its messages in the DCC's names, Create collections makes the long
  names, export maps back; Maya, the pack, the contract and Theatre keep the short names; `world/<scope>` and "no
  category level" unchanged. Tests: core 133, Blender 7, Maya 14. Not yet re-run on the real desert file.

### Individual assets (lead, 2026-12-09: "agree" x3) - slice B7, not built

The board's "individual assets" from a DCC (and, per the lead, Unreal / Unity store FBX through the same path):

| | Layout scene (B2) | Individual asset (B7) |
|---|---|---|
| Blender outliner | `world/<scene>/props/...` | `props/<category>/<asset>` (Blender role names, no world, no scene); several assets per file allowed |
| Category | the environment name | the artist's category collection, checked against the warehouse's categories (typo near-miss) |
| Shots / cameras | markers | none |
| Placement | sampled per frame | none: asset root at the origin with identity transform (ERROR, never silently re-centred); skinned meshes at bind pose |
| Pack | full manifest | `"kind": "assets"`: assets only (same writer, same content hash) |
| Theatre side | publish + shots + place + takes | **Import asset**: publish only, needs no open scene |

Rulings:
1. **It lands on the site and in the warehouse.** A local-only publish is unusable (the browser greys out `local`
   assets and refuses their drop). Import asset publishes locally, mirrors to the site through `_generate.publish_to_site`
   (the only T: writer) and registers through the warehouse registrar `POST /http/registry/register_assets` (the client
   set dressing already uses, `assetlib/_register_dressing.py`; idempotent by registration key). Agent-refused.
2. **Changed content = a new content-named folder + an explicit re-pin** (REVISED 2026-12-09 with option 3; was
   "`geo/v00N+1` and the interface repointed, every placed copy picks it up"). Same content = the existing
   `<asset>/<hash16>/`; different = a new folder beside it, and placed copies move only when the artist (or B6
   re-import) re-points them - an in-place interface swap would change the folder's bytes and break its show-sync
   name. Consequence the lead should know: an asset fix no longer reaches every scene by itself; B7 needs a "use the
   newest" action listing the scenes that still point at an older folder. `publish_to_site` refusing an existing
   site folder is then correct (folders are immutable); a managed (`.theatre_sync`) asset still needs its lock.
3. **Layout scenes point at published assets.** A layout instance of a collection linked from a published asset's file
   (library path + content hash match) becomes a slot referencing that asset, never a second publish under
   `props/<env>/`. Lands with B3's dedupe.

### Store assets and packs (lead, 2026-12-09) - part of B7, not built

The Unreal / Unity store is an INTAKE in front of the individual-asset path: store files are loaded into Blender and
laid out as `props/<category>/<asset>`, then Check -> pack -> Import asset exactly as B7. Nothing changes in the pack
or in Theatre. Blender add-on action "Import store pack": unpack a `.unitypackage` (gzipped tar: per-GUID folders with
`asset` + `pathname`) or take a folder of FBX / GLB; import; bake mesh-node transforms into geometry (keep the mesh's
pivot); keep LOD0, drop `UCX_` / `UBX_` collision meshes (listed); sanitise names (strip `SM_` / `SK_`); size sanity
check; copy textures for the material pipe; ignore demo maps. Rigged content runs the same tree; a skeleton whose joint
names match Epic's Mannequin skips the Manny conversion.

Rulings (lead: "agree" to 1-3, "later is fine" to 5):
1. One mesh (an FBX file, or one top-level node in it) = one asset. Prefabs / Blueprints of several meshes are not
   one asset in v1 (an artist assembles them in Blender).
2. Category default = the pack name, made USD-safe (`props/desertKitPro/barrel`); the artist may rename.
3. An artist reviews in Blender before Check (the intake never publishes straight through); the artist picks which
   meshes of a pack come in.
4. Provenance (lead: "create a meta entry?", main agent's design): `customLayerData["theatre:source"]` on the published
   interface (`<asset>.usda`), copied into the pack manifest: `v` (1), `origin` (`unity_asset_store | fab | dcc`),
   `listing`, `listing_url`, `publisher`, `pack_version`, `licence` (`fab_standard | fab_personal |
   unity_standard_eula | cc0 | other`), `source_file`, `source_sha256`, `imported_utc`. Store fields are asked once per
   pack at intake; DCC assets get `origin: "dcc"` + the source file. Never the purchasing account or person. Additive:
   no format bump, older readers ignore it. Not searchable in the warehouse; copy it to the registrar if it ever takes
   free-form metadata.
5. Unreal-only (uasset) listings: later (an export-from-Unreal step).

Board items not yet built (beyond B3-B7, M1): Houdini adapter; store FBX intake; the environment no-terrain branch
("collect all props, write a scene assembly"); keeping regions the artist already split (today every terrain is
gridded); category typo check against the warehouse; project + scene info from the warehouse (today `MVL_PROJ`);
lightrig export; skinned meshes exported at bind pose.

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
