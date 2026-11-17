# 120 - Architecture: Maya previz export - checker, context, package format

**Status: PROPOSED. Nothing here is ratified.** Every choice below is a proposal (architect) unless it restates a
decision already made in the brief, `119-brief-maya-previz-export.md`.

**Provenance rule.** Only decisions written in doc 119 count as made. Everything else - severities, tolerances,
schema fields, code home, list sources - is labelled *proposal (architect)* and waits for the lead. There are no
lead quotes in this doc.

**Scope in:** the scene checker, the "create empty role groups" button, context resolution, and the package
FORMAT (manifest + on-disk layout + conversion conventions).
**Scope out (design only as "what the manifest must carry"):** Theatre-side asset import and previz versioning
(waits on docs 113 + 111), character animation import (waits on doc 118's take-import slice,
`animlib.import_anim_take`), animated-camera import, the Unreal "Import Maya previz" action.

Related: 105 (scene format: Theatre reads every older format, writes only the current), 113 (previz version
pinning, PROPOSED), 111 (show-sync store), 118 (take import).

---

## 1. Pushback on the brief

**Steelman.** One fixed structure, checked rather than inferred, with the Maya path as the prim identity, is the
right shape: it makes re-export deterministic, keeps the artist in control of their scene, and keeps Theatre the
only writer of its own format (Maya produces a neutral package; Theatre's importer turns it into Theatre USD
through the same writers everything else uses). I tried to break each of those three properties; they hold. The
problems are in what the brief leaves unsaid.

| # | Unstated assumption | What breaks if it is false | Proposal (architect) |
|---|---|---|---|
| 1 | `|world|`, the scope group and role groups have identity transforms. | Placements are read as local-to-role-group. A scope group moved 2 m means every prop lands 2 m off in Theatre, no error. | Checker ERROR on any non-identity transform on a structural group (rule XF-001). Do not compose: composing hides a mismatch the artist would want to see, and Theatre's own `/world/<scope>/<role>` are identity. |
| 2 | "Names unique within a group" is a real check. | Maya already forbids identical sibling names, so the rule as written never fires. It only bites case-insensitively: `Chair_01` and `chair_01` are legal Maya siblings and legal distinct USD prims, but collide in a Windows publish folder `previz/<name>/`. | Rule NAM-002 is case-insensitive. No namespace stripping (that would be inference): a namespaced asset group just fails the identifier rule NAM-001. Cross-shot case collisions cannot be seen from one scene - the importer must check them. |
| 3 | The importer can tell "placement moved" from "asset content changed". | Without a per-item content hash, every re-export either republishes every asset as a new previz version (version spam, every pin goes stale) or misses real changes. | Manifest carries a canonical content hash per item (section 6a). Side effect the lead should know: **Freeze Transformations in Maya changes content** (points move, placement goes to identity) and so produces a new previz version. That is correct behaviour, but artists will be surprised. |
| 4 | Asset geometry is written in some sensible space. | Written in world space, a prop and its placement double-transform in Theatre or the asset is unusable in another shot. | Geometry is written in the asset group's LOCAL space; the placement is carried separately in `scene.usda`. This matches Theatre's split of master slot (placement) vs previz asset (geometry). |
| 5 | Scope/shot pick lists exist. | No source is decided. Worse: the scope comes from an artist-TYPED group name, which contradicts "pick, never free text" unless it is validated against a list. A typo `sc01` vs `sc_01` would silently create a new sequence on import. Sequence-layout mode must "name every affected shot", so it needs the shot list too, even with rez. | Decision (d). Until it is answered, the non-rez path refuses at scope validation and layout mode is unavailable. The exporter itself does NOT need the project root (it writes to an artist-chosen folder), so the "PROJECTS_ROOT_DIR unknown without rez" knock-on only matters if the list source is disk. |
| 6 | The Manny reference exists. | It does not exist anywhere yet. The chr rule can only refuse today. | Acceptable: character import is blocked anyway. The rest-pose tolerance is a magic number - proposed 0.1 cm / 0.1 deg, flagged for the lead. |
| 7 | Scene content is plain. | Maya scenes routinely hold instanced shapes, referenced (namespaced) nodes, intermediate (deformer-orig) shapes, the four startup cameras, lights, image planes, hidden nodes, keyed props. Each is a silent mistranslation if not named. | Explicit rules for every one (section 6c). Intermediate shapes are ignored silently (they are never rendered). Animated props: ERROR in v1 rather than silently exporting one frame. |
| 8 | "New path = slot added in master, every shot gets it" is safe. | Adding one prop in shot 10 makes it appear in shots 1-9 that were already approved, at the shot-10 placement. A **rename** (`chair_01` -> `chair_1`) is a delete plus an add: the old slot is hidden in this shot only and the new one appears in every shot. | Theatre-side rule, out of scope here - but it is the strongest objection in this review and the lead should re-look at it before the importer is designed (proposal: a new slot is added to master but stays inactive in every shot except the exporting one). The manifest carries the full path list either way, so the format does not depend on the answer. A cheap checker warning can catch renames once the last export's path list is stored on the context node (rule REX-001, after the writer exists). |
| 9 | One previz asset per slot. | `|prp|chair_01` and `|prp|chair_02`, the same chair placed twice, become two separate previz assets. Edit one, the other does not follow. The brief conflates slot name and asset name. | v1 keeps the brief literally (asset name = slot name), but the manifest carries `asset_name` as its own field and a content hash, so a later "share one asset" rule needs no format change. Decision (a) asks the lead. |
| 10 | Time is implicit. | The brief's manifest list has no fps or frame range. Animated cameras and characters are meaningless without them, and Maya frame 1 vs Theatre's shot start 1001 is a silent offset. | Manifest carries `time {fps, maya_time_unit, start_frame, end_frame}`. Checker ERROR if fps is not 24 (Theatre stage default; project fps source unknown - open question). The importer maps `start_frame` to the shot's first frame. |
| 11 | "An empty or reserved container = layout mode" is safe. | A magic shot string can collide with a real shot name, and an empty `MVL_CONTAINER` from rez would trigger master writes. | No reserved string at all: `target: "sequence_layout"` plus `container: null`, chosen only by an explicit pick (section 4). Rez never selects it. |
| 12 | An empty role group in a shot export is harmless. | With "path missing = hidden in that shot", an empty `|env|` (artist didn't load the heavy environment in this shot) hides the whole environment in Theatre. | Missing role group = ERROR (the button fixes it in one click, and it forces the artist to see the group); empty role group = WARNING naming the consequence (rule STR-005). |

Door classification: the manifest schema (a), the contract authority in (b), and the rule set (c) are one-way
doors (artists learn the rules, packages on disk must be readable forever per doc 105). Where the staging code
sits, window layout, and finding wording are two-way doors.

---

## 2. Architecture

```
 Maya session
 ┌─────────────────────────────────────────────────────────────────────────────┐
 │ maya_adapter (maya.cmds, thin)                core (pure Python, no maya/pxr)│
 │  snapshot_scene() ───── SceneSnapshot ──────▶ checker.run(snapshot, ruleset)│
 │  select(nodes)    ◀──── CheckReport ───────── findings (rule, sev, msg, nodes)
 │  create_role_groups(scope)                    structure (WORLD, ROLES, paths)│
 │  read/write context node ── stored ctx ─────▶ context.resolve(rez, stored,   │
 │                                                 scene scope, warehouse)      │
 │  Check window: [Check] [Create groups] [Export*]  units (factors, basis, TRS, │
 │                                                    lens)                     │
 │  [gated] writer (pxr from MayaUSD) ◀── same snapshot + resolved ctx + units  │
 └─────────────────────────────────────────────────────────────────────────────┘
          │ package folder (manifest.json + scene.usda + assets/ + characters/ + textures/)
          ▼
 Theatre (later, gated): "Import Maya previz" -> theatre_py importer -> add_asset / take writers
```

**Components.**
- `core/structure.py` - the single structure contract: `WORLD = "world"`, `ROLES = ("chr","prp","fol","env","cameras")`,
  path builders. Part of the shared contract (decision b).
- `core/scene_model.py` - a neutral `SceneSnapshot`: per DAG node long path, name, type, direct shape types,
  local matrix, intermediate flag, startup-camera flag; scene linear unit and up axis. No maya types leak out.
- `core/findings.py` - `Finding(rule_id, severity, message, nodes)`, `CheckReport.passed` = no errors.
- `core/checker.py` - engine + declarative ruleset table (section 6c). Rules are pure functions of the snapshot
  and, for CTX rules, of a context result. The ruleset has an id and version stamped into every package.
- `core/context.py` - pure resolver: `Resolved | Refusal(field, values shown) | NeedsPick(field, options)`.
  Warehouse access behind a protocol; stdlib `urllib` client with theatre_py's paging rule.
- `core/units.py` - unit factors, Z-up -> Y-up basis change, matrix -> translate/orient/scale with shear
  reported, lens conversions (section 5).
- `maya_adapter/` - snapshot, select, create groups, context node, Check window.
- *[gated on (a)]* `writer/` - package writer using the `pxr` that ships with MayaUSD.

**How Check and Export share the checker.** There is one entry point, `run_check(snapshot, ctx_result)`.
- Check = take a snapshot, resolve context, run, show findings, select on click. No writes.
- Export = take a FRESH snapshot (never reuse an earlier report), resolve context, run the identical checker.
  Any error -> show the report and stop. Pass -> the writer consumes that same snapshot and resolved context in
  the same synchronous call (Maya is single-threaded; no user edit can land in between). The checker's warning
  list is copied into the manifest, so "exported with warnings" is on record.
- Structural rules run without context, so Check works in a scene with no project chosen yet; CTX findings
  appear alongside but select only the scope group (or nothing).

**Group creation.** Creates only missing role groups under `|world|<scope>`; refuses the whole operation if a
same-path node is not a plain transform or a second scope group exists; one undo chunk; touches nothing else.
It never moves, renames or re-parents artist nodes (brief: instruct, never restructure).

**Context node.** One `network` node (name proposal: `theatrePrevizContext`) with string attributes for project,
scope, container, target, and later the last export's path list (for REX-001). Saved with the Maya scene.

---

## 3. Context resolution state table

Inputs: rez env (`MVL_PROJECT`, `MVL_SCOPE`, `MVL_CONTAINER`), the stored context node, the scene's scope group
name, the warehouse. Precedence: rez > stored > pick. "Validate" = the value must appear in the source list.
Empty env var = absent.

| Field | Rez | Stored | Scene / warehouse | Outcome |
|---|---|---|---|---|
| any | - | - | warehouse unreachable | **Refusal** "warehouse unreachable" (brief). Check still shows structural findings. |
| project | set | absent | found in warehouse | Resolved (rez); stored on export. |
| project | set | absent | not in warehouse | **Refusal** showing the rez value. |
| project | set | set, equal | - | Resolved. |
| project | set | set, different | - | **Refusal** showing both. Artist clears the stored value explicitly to accept rez; never auto-overwritten. |
| project | absent | set | found | Resolved (stored). |
| project | absent | absent | - | **NeedsPick** from warehouse `projects` rows (matched by `code`). |
| scope | - | - | no `|world|<scope>` / more than one | Structural ERROR (STR-001/002); no scope. |
| scope | set, = scene group | any equal/absent | - | Resolved. |
| scope | set, != scene group | - | - | **Refusal** showing both. |
| scope | absent | set, != scene group | - | **Refusal** showing both. |
| scope | absent | absent or equal | list source decided (d) | Validate scene group name against the list; not in list = **Refusal**. |
| scope | absent | absent or equal | (d) undecided | **Refusal** "scope cannot be validated without rez" (interim, proposal). |
| container | set | absent/equal | validate vs shot list if available | Resolved, `target = shot`. |
| container | set | different | - | **Refusal** showing both. |
| container | absent | set | - | Resolved from stored (validated if list available). |
| container | absent | absent | shot list (d) | **NeedsPick**: the scope's shots plus one entry "Sequence layout (all shots)". |
| container | absent | absent | (d) undecided | **Refusal** (interim). |
| layout | never from rez | stored `target=sequence_layout` | shot list required | Requires a confirmation dialog naming every affected shot, on EVERY export (not remembered). No shot list = unavailable. |

Normal shot export: placements become per-shot single time samples on the Theatre side (brief). Layout export:
placements write to master (brief). The package records which via `context.target`.

---

## 4. Conversion conventions

Target (verified): Theatre stages and published assets are Y-up, `metersPerUnit = 1`. Maya and USD are both
right-handed, so there is no handedness flip. Let `f` = metres per source linear unit, `C` = rotation of -90 deg
about X, `C(x,y,z) = (x, z, -y)`, `qC` = its quaternion `(w = cos45, x = -sin45, 0, 0)`. For a Y-up source,
`C` = identity.

| Quantity | Formula (proposal, architect) | Notes / trap |
|---|---|---|
| Unit factor `f` | mm 0.001, cm 0.01, m 1, km 1000, in 0.0254, ft 0.3048, yd 0.9144, mi 1609.344 | Which units are ACCEPTED is rule UNIT-001. **Trap:** `cmds` returns UI units for channels but the API (and some matrix reads) return Maya's internal cm. The adapter must state which it read and the snapshot must carry that, or `f` is applied to the wrong number (review note 1). |
| Asset geometry (prp/fol/env) | `p' = f * C(p)`, asset-local | Asset stands upright at identity placement, like Theatre's own published assets. |
| Asset placement translate | `t' = f * C(t)`, double precision | Matches Theatre's double translate (`ue_loc_to_usd_d` lesson). |
| Asset placement orient | `q' = qC * q * qC^-1` | Conjugation because the geometry was rotated by `C` too. |
| Asset placement scale | `s' = (sx, sz, sy)` on Z-up; unchanged on Y-up | Basis change permutes per-axis scale - the same bug ADR 45 fixed on the UE side. A Z-up pillar `(0.4, 0.4, 3)` must become `(0.4, 3, 0.4)`. |
| Camera placement | `t' = f * C(t)`, `q' = qC * q` (NO right conjugation) | Maya and USD cameras both look down local -Z with +Y up, so the camera's own frame must not be rotated. Using the asset formula tips every Z-up camera 90 deg. Scale must be (1,1,1) (CAM-002). |
| Decomposition | local matrix -> translate, orient (quat), scale; recompose and compare (tolerance 1e-6 relative); residual = shear -> XF-002 | Read the composed matrix, not channels, so pivots, rotate axis and rotate order are honoured. A negative determinant gives one negative scale axis with a compensating rotation - geometrically identical (memory: never trust per-channel scale recovered from a matrix; the recompose check is the guard). |
| Op order on write | `[translate, orient, scale]` | Theatre's scene format 2 convention. |
| Focal length | `usd = mm / (metersPerUnit * 100)` -> 35 mm = 0.35 | Theatre's `ue_mm_to_usd_length`. Maya `focalLength` is mm. |
| Film aperture / offset | `usd = (inches * 25.4) / 100` | Maya aperture is INCHES. |
| Focus distance, clip planes | `usd = value_in_source_units * f` | Same unit-source trap as above. |
| f-stop | unchanged | |
| Time | USD timeCode = Maya frame; `timeCodesPerSecond = fps` | Importer maps `start_frame` to the shot's first frame. |
| Characters, Z-up scene | refused in v1 (CHR-003) | Until the Manny reference exists and its up axis is pinned, a third conversion path is a silent-wrong risk with no test fixture. |

Every value above is stamped in the manifest `units` block, so a package is readable without knowing the
exporter version's defaults.

---

## 5. Decisions for the lead

### (a) Package manifest schema v1 - ONE-WAY DOOR
Blocks: the package writer, the Export button, and the Theatre importer's design.

**Options.** (1) Manifest-only JSON with all data inline - rejected, geometry in JSON is absurd. (2) USD-only,
manifest as `customLayerData` - rejected: the importer must open a 0.24/0.25-written stage just to learn whether
it can read it, and non-USD tools can't inspect it. (3) **`manifest.json` + `scene.usda` + per-asset geometry
files** - recommended: the manifest is readable with stdlib JSON before any USD opens, the placements are one
small diffable text layer, and assets dedupe by content hash.

**Layout (proposal, architect).** The artist picks a parent folder; the exporter creates
`<proj>_<scope>_<container|LAYOUT>_<YYYYMMDDTHHMMSSZ>/`, writes into a temp sibling and renames on success, never
overwrites. It refuses a folder inside `{any root}/{proj}/publish/sequences/` or on `T:` (brief: Maya never
writes into Theatre's tree, no warehouse writes).

```
<package>/
  manifest.json
  scene.usda                         # Y-up, mpu=1, placements + cameras at /world/<scope>/<role>/<name>
  assets/<content_hash>.usdc         # one per distinct asset content, asset-local space
  characters/<name>.usdc             # UsdSkel Skeleton + SkelAnimation, Manny joint names (gated on reference)
  textures/<sha256>.<ext>            # copied, so the package is self-contained
```

`scene.usda` holds each prp/fol/env item as an Xform with the placement and a reference to its
`assets/<hash>.usdc`; cameras as `UsdGeom.Camera` (time-sampled if animated); chr items as an Xform with a
reference to `characters/<name>.usdc`. It deliberately does NOT emit Theatre's publish shape (variant-set
wrapper, `kind = component`); that is the importer's job.

```json
{
  "schema": "theatre.maya_previz_package",
  "schema_version": 1,
  "exporter": {"name": "theatre_maya_previz", "version": "0.1.0"},
  "checker": {"ruleset": "maya-previz-rules", "version": 1,
              "errors": 0, "warnings": [{"rule": "STR-005", "message": "...", "nodes": ["|world|sc_01|fol"]}]},
  "source": {"maya_version": "2026", "mayausd_version": "...", "usd_version": "0.25.5",
             "scene_file": "C:/.../sh010_previz_v003.mb", "created_utc": "2026-11-16T10:22:31Z"},
  "context": {"project": "cor", "scope": "sc_01", "container": "sh010", "target": "shot",
              "resolved_from": {"project": "rez", "scope": "rez", "container": "stored"}},
  "units": {"source_linear_unit": "cm", "source_up_axis": "y", "linear_factor": 0.01,
            "basis_change": "none", "meters_per_unit": 1.0, "up_axis": "Y",
            "transform_ops": ["translate", "orient", "scale"],
            "lens": {"focal_length": "usd_tenths_of_unit", "aperture_source": "inch"}},
  "time": {"fps": 24, "maya_time_unit": "film", "start_frame": 1, "end_frame": 120},
  "skeleton": {"id": "manny_hik", "version": null},
  "content_hash_algo": "theatre-previz-content/1",
  "items": [
    {"path": "/world/sc_01/prp/chair_01", "maya_path": "|world|sc_01|prp|chair_01",
     "role": "prp", "name": "chair_01", "asset_name": "chair_01", "kind": "asset",
     "content_hash": "sha256:...", "geometry": "assets/3f9c....usdc",
     "placement": {"source": "local_matrix", "frame": 1}, "animated": false},
    {"path": "/world/sc_01/cameras/cam_a", "role": "cameras", "name": "cam_a", "kind": "camera",
     "animated": true, "frames": [1, 120]},
    {"path": "/world/sc_01/chr/hero", "role": "chr", "name": "hero", "kind": "character",
     "skeleton_check": "passed", "animation": "characters/hero.usdc", "frames": [1, 120]}
  ],
  "roles_present": ["chr", "prp", "fol", "env", "cameras"]
}
```

**Content hash (proposal).** SHA-256 over a canonical serialisation of the CONVERTED asset-local data: child
relative paths, face counts and indices, points quantised to 1e-5 m, primary UV set, material assignment, and
the SHA-256 of each referenced texture's bytes. Never hash the written USD file (writer details would flip it).
The algorithm id is versioned; an importer seeing a different algo id treats the item as changed (conservative:
an extra version, never a missed change).

**What each re-export rule needs:**

| Theatre rule (brief) | Fields |
|---|---|
| Same path = this shot's placement replaced | `context.container`, `target`, `items[].path`, placement in `scene.usda` |
| Changed content = new previz version (doc 113) | `content_hash`, `content_hash_algo`, `asset_name`, `role` (props/foliage/environments) |
| New path = slot added in master | full `items[].path` list + `role` + `asset_name` |
| Path missing = hidden in that shot | complete path list + `roles_present` (proves the role group existed) |
| Characters = new take version made active | chr item, `animation`, `skeleton`, `time` |
| Sequence-layout writes master | `target = sequence_layout`, `container = null` |
| doc 105 readability | `schema`, `schema_version`, `units`, `exporter.version` |

**Sequence-layout token.** No reserved container string: `container: null` + `target: "sequence_layout"`.
**Recommendation:** option 3 as drafted. Lead also answers: asset = slot (brief, recommended for v1) or shared
assets later? Package folder: artist-chosen parent (recommended) or a fixed location?

### (b) Where the Maya tool's code lives - contract authority is the ONE-WAY part
Blocks: moving the staging package; the writer slice; any artist rollout.

**Deployment to artist Maya sessions is unknown today** - nobody has said whether previz machines run rez, have
`THEATRE_PY_API`, or have network access to the plugin repo. I am not assuming any of them.

| Option | For | Against |
|---|---|---|
| Subpackage of theatre_py (e.g. `theatre_py/maya_previz/`, outside `_LIBS` so never dispatched) | Contract and importer in one repo; no sync problem. | theatre_py is deployed via `THEATRE_PY_API` to Theatre machines only; its tests assume USD 0.26 + Python313; `assetlib/_records.py` needs `requests` + a Cognito helper that mayapy may lack. Maya code would be one careless import away from 0.26/requests. |
| New repo / rez package (e.g. `theatre_maya`) | Matches how MVL context reaches DCCs (rez env vars); own Python/USD matrix (mayapy 3.11, USD 0.24/0.25); independent release. | A second copy of the contract. |
| Theatre plugin (`Content/Python`) | None worth having. | Ships with Unreal, not to Maya machines; engine-plugin repo for DCC code. |

**Recommendation (proposal, architect):** the tool lives in its own rez-deployable package; the **contract
authority is theatre_py**, because the importer is the side that must read every older format forever
(doc 105). theatre_py gets one pure, stdlib-only module (proposal: `theatre_py/python/utils/previz_package_contract.py`
plus `previz_package.schema.json`) holding `schema_version`, `WORLD`, `ROLES`, the identifier rule and the
content-hash algorithm id. The Maya package vendors a byte-for-byte copy under `contract/`, with a test that
compares its SHA-256 to a pinned value and to the theatre_py file when that checkout is present. Any contract
change lands in theatre_py first, bumps `schema_version`, and ships the importer's old-version reader in the same
change. The staging package already uses relative imports and no theatre_py import, so it moves with zero edits.
Fallback if the lead prefers one repo: theatre_py subpackage with an import-lint test that forbids `requests`,
Cognito and theatre_py internals from the Maya side.

### (c) The checker rule set - ONE-WAY DOOR (artists learn it)
Blocks: severities in the staging ruleset table (currently all marked proposed), artist rollout.

Severity is a proposal (architect) on every row. "Selects" = what the finding selects in Maya.

| Rule | Checks | Sev | Message | Selects |
|---|---|---|---|---|
| STR-001 | `|world|` exists at root | ERR | "There is no top-level group named world. Click Create groups or add it." | - |
| STR-002 | `|world|` has exactly one child (the scope) | ERR | "world must hold exactly one scene group; found N." | the children |
| STR-003 | scope children are only role groups | ERR | "These N nodes under sc_01 are not role groups (chr, prp, fol, env, cameras)." | the nodes |
| STR-004 | all five role groups exist | ERR | "Missing role groups: fol, env. Click Create groups (they can stay empty)." | scope group |
| STR-005 | role group is empty | WARN | "env is empty: importing hides every env item Theatre has for this shot." | the group |
| STR-006 | assets are exactly one level under a role group (no loose shapes directly in a role group) | ERR | "These N meshes are not inside an asset group under prp." | the shapes |
| XF-001 | world / scope / role groups have identity transform | ERR | "prp is moved/rotated/scaled. Structural groups must be at origin; move the assets instead." | the group |
| XF-002 | asset or camera has shear | ERR | "These N assets are sheared; Theatre can only store move/rotate/scale." | the assets |
| XF-003 | prp/fol/env asset is animated (any keyed transform in or under it) | ERR | "These N props are animated; v1 exports props static. Remove the keys." | the assets |
| NAM-001 | name matches `^[A-Za-z_][A-Za-z0-9_]*$` (Tf.IsValidIdentifier; namespaces fail) | ERR | "These N names are not valid USD names (letters, digits, underscore; no ':')." | the nodes |
| NAM-002 | no case-insensitive duplicate within a role group | ERR | "Chair_01 and chair_01 differ only by case; they collide on Windows. Rename one." | both |
| GEO-001 | prp/fol/env asset contains at least one non-intermediate mesh | ERR | "These N assets have no mesh." | the assets |
| GEO-002 | instanced shape (one shape, several parents) | WARN | "These N shapes are instanced; each asset gets its own copy." | the shapes |
| GEO-003 | referenced (file-referenced) nodes inside an asset | WARN | "These N assets contain referenced nodes; they are exported flattened." | the assets |
| GEO-004 | asset group itself is a referenced/namespaced node | ERR (via NAM-001) | "Group the referenced asset under a plain named group." | the node |
| GEO-005 | hidden asset or hidden shapes inside an asset | WARN | "These N items are hidden in Maya and will be visible in Theatre." | the nodes |
| MAT-001 | material type the writer cannot translate (anything but lambert, blinn, phong, standardSurface, aiStandardSurface, openPBRSurface) | WARN | "These N materials will show magenta in Theatre." | the shapes |
| CAM-001 | cameras child has a camera shape directly under it | ERR | "These N nodes under cameras are not cameras." | the nodes |
| CAM-002 | camera transform scale is (1,1,1) | ERR | "Camera cam_a is scaled; reset its scale to 1." | the camera |
| CAM-003 | startup cameras (persp/top/front/side) never count, wherever they are | (ignored) | - | - |
| CHR-001 | chr child has a skeleton whose joint names equal the manny_hik reference | ERR | "hero has no Manny skeleton (missing joints: ...). Retarget with HumanIK onto manny_hik and bake." | the asset |
| CHR-002 | rest pose matches the reference within 0.1 cm translation / 0.1 deg orientation per joint (magic numbers) | ERR | "hero's rest pose differs from manny_hik at N joints (worst: spine_02, 0.8 deg)." | the joints |
| CHR-000 | reference skeleton file not installed | ERR | "The studio Manny reference is not installed; characters cannot be exported yet." | the chr children |
| CHR-003 | Z-up scene with chr content | ERR | "Characters cannot be exported from a Z-up scene in v1." | chr children |
| SCN-001 | lights inside `|world|` | WARN | "These N lights are not exported in v1." | the lights |
| SCN-002 | DAG content outside `|world|` (excluding startup cameras) | WARN | "These N nodes are outside world and will not be exported." | the nodes |
| UNIT-001 | linear unit: cm accepted; m and mm accepted with a warning; in, ft, yd, mi, km refused | ERR/WARN | "Scene unit is inches; set Preferences > Settings > Linear to cm." | - |
| UNIT-002 | up axis: Y accepted; Z accepted and converted (warning naming the conversion) | WARN | "Scene is Z-up; it will be converted to Y-up." | - |
| TIME-001 | scene fps = 24 | ERR | "Scene runs at 30 fps; Theatre shots are 24 fps." | - |
| CTX-001..n | context refusals from section 3 | ERR | e.g. "Project from rez is cor, stored on this scene is bb3." | scope group |
| REX-001 | (after writer) path list vs last export: a path vanished and a new one appeared in the same role | WARN | "chair_01 is gone and chair_1 is new. Renaming creates a new slot in every shot." | the new node |

**Recommendation:** adopt as tabled. The rows I most want the lead to look at: XF-003 (error vs warning),
STR-004 (error vs warning), UNIT-001 accepted units, CHR-002 tolerance, TIME-001 (24 fps is the stage default,
not a verified project setting).

### (d) Scope and shot pick-list source without rez
Blocks: the whole non-rez export path (scope validation and the container pick), and sequence-layout mode even
WITH rez (its confirmation must name every affected shot).

| Option | For | Against |
|---|---|---|
| Theatre sequences on disk, `{root}/{proj}/publish/sequences/<scope>/<shot>/` | Exactly what Theatre knows. | Needs the project root, unknown without rez. Theatre sequences live under each Theatre artist's LOCAL `RootPath`, so a Maya artist on another machine likely cannot see them. Brief 110's show sync may change that, unbuilt. |
| The warehouse (records API) | Already the project-list source; network-reachable from anywhere; refusal-on-unreachable already exists. | Unverified whether a scopes/shots table is on the API's allowlist; if not, it must be added (server change, and the API has no authorizer). |
| Both, merged | Resilient. | Two truths that will disagree; the merge rule is itself a decision. |

**Recommendation (proposal, architect):** the warehouse as the single source, once someone confirms or adds a
shots/scopes table there. Until then, rez is required for export and the tool says so plainly. The exporter does
not need the project root for anything else.

---

## 6. Build plan

House rules: agents never build Unreal; code-reviewer runs only after the lead has tested a slice himself.

| # | Slice | Gate | Done when | Tests |
|---|---|---|---|---|
| 1 | **Ungated, dispatched now:** staging package `.crew/staging/maya_previz_export/` - `core/` (structure, scene_model, findings, checker + PROPOSED ruleset table, context resolver + urllib warehouse client, units) and `maya_adapter/` (snapshot, select, create groups, context node, Check window with Export disabled). | none | Check runs in Maya 2026 on a hand-built scene and every rule in its table fires on a fixture; Create groups is one undo step and touches nothing else. | Core under Python313/pytest with synthetic snapshots (one fixture per rule, pass and fail); context table rows as parametrised cases; units: Z-up pillar scale permutation, camera vs asset orient, inches lens; warehouse paging with a clamped fake server. Adapter under `mayapy` + `maya.standalone` if it starts headless. |
| 2 | Ruleset severities updated to the lead's answers on (c); move code to its home per (b); vendored contract + identity test. | (b), (c) | Staging deleted; contract test green in both repos. | Contract hash test; import-lint (no `requests`, no theatre_py internals on the Maya side). |
| 3 | Package writer: `scene.usda`, `assets/`, `textures/`, `manifest.json`; content hash; Export enabled. Cameras static and animated. | (a) | Export of a fixture scene produces a package whose placements, re-read with USD 0.26 in Python313, match Maya world positions within 0.1 cm, with correct scale, for cm/Y-up, m/Y-up and cm/Z-up sources. | Golden round-trip per unit/axis combination; hash stability (same scene twice = same hashes; moving an asset changes no hash; editing a vertex changes one); package written by MayaUSD's 0.24 and 0.25 both read under 0.26; magenta placeholder for an unknown material. |
| 4 | Pick lists without rez + sequence-layout mode with confirmation. | (d) | Non-rez export works end to end; layout confirmation names every shot. | Resolver cases with a fake list source. |
| 5 | Characters in the package (`characters/*.usdc`) + CHR-001/002 live. | Manny reference file exists | A HumanIK-baked character passes; a renamed joint and a 1 deg rest-pose change fail. | Fixture rigs off the reference. |
| 6 | Theatre "Import Maya previz" (theatre_py importer + Unreal action): assets via previz versions, placements per shot, layout to master, hidden-on-missing, takes for characters and cameras. | docs 113 + 111 ratified, doc 118 take import, slice 3 | Out of scope for this pass; the manifest fields in 5(a) are its input contract. | Importer reads schema_version 1 fixtures checked into theatre_py (doc 105 old-format rule). |

---

## 7. Review notes on the dispatched implementation

1. **Unit source of the local matrix.** `scene_model` carries "local matrix" and "scene linear unit" as if the
   matrix were in scene units. `cmds.xform(q=True, matrix=True)` and the API differ (UI units vs internal cm),
   and getting this wrong is silent in every non-cm scene. The snapshot should carry an explicit
   `matrix_unit` field set by the adapter, and slice 1 needs a metres-scene adapter test.
2. **Camera orient formula.** `units.py` must expose separate asset and camera basis-change functions (section 4);
   one shared "Z-up -> Y-up placement" function will be right for one and wrong for the other.
3. **Scale permutation on Z-up.** Same lesson as ADR 45; there should be a named test for it.
4. **Context resolver** should treat an empty env var as absent and must never return `sequence_layout` from rez
   (already in the contract; worth a test row).
5. Nothing else in the contract I disagree with.

---

## 8. Assumptions and open questions

- Previz machines' deployment (rez? network? MayaUSD loaded?) is unknown; decision (b) depends on it.
- The writer uses the `pxr` bundled with MayaUSD (0.24.11 / 0.25.5) and must not rely on 0.26-only behaviour;
  whether to use MayaUSD's own exporter for meshes or author meshes directly is a two-way door left to slice 3.
- Theatre project fps is assumed 24 (stage default); no per-project source is known.
- Maya playback start is assumed to map to the shot's first frame; the importer applies the offset.
- Placement frame for static items = playback start frame.
- Rest-pose and quantisation tolerances (0.1 cm / 0.1 deg; 1e-5 m) are magic numbers awaiting the lead.
- Which Theatre character asset a chr item maps to is not said by the brief; the manifest carries only the
  skeleton. Open question for the importer design.
- `environments` as a new previz type (brief) is Theatre-side; the manifest's `role: env` is enough to drive it.
- The rename warning (REX-001) needs the last export's path list on the context node; added with the writer.
- The "new slot appears in every shot" rule (pushback 8) should be re-examined before the importer is designed.
