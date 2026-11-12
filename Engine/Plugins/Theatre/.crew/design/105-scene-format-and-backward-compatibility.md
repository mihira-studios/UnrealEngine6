# 105 - Scene format and backward compatibility

Status: Python built and tested 2026-11-04 (theatre_py suite + cor harness below). C++ written, **not built** (lead builds).

Lead rulings, 2026-11-04 (verbatim):

> "eventually, we will have to use this with the scenes which have been generated on the older flow, and they will have
> to be upgraded. put in a warning that stuff has to be re-simmed or something, if and only if they have animation.
> otherwise this one time fix only on my machine via rando py scripts is not the way to move forward. also, from here
> on, we need to ensure proper backwards compatibility for all usds generated, esp for stuff like choreograph"

> Upgrade trigger: "ask, but we don't need a dry run. just update and move on"

Main agent's calls (two-way doors): keep a backup copy of every file the upgrade rewrites; stamp in master
`customLayerData`, absent = 1, current = 2.

## 1. The rule

1. **Theatre READS every older format and WRITES only the current one.** An old file either loads as it is, or loads
   through an upgrade step. It never misbehaves and never fails silently. A file from a NEWER Theatre opens
   **READ-ONLY with a loud, persistent notice** (every layer of its stack locked against saving, Theatre's own save
   paths refusing with a log line): it cannot be read or written correctly, so nothing may be saved over it. It is
   never opened silently. *(Amended 2026-11-11, lead ruling 1 of doc 115 section 9: this replaces the earlier
   "refused" wording. Ships ahead of format 3 as slice A0, with `CurrentVersion` still 2.)*
2. **Every change to what Theatre authors in USD bumps a version**: `SCENE_FORMAT_VERSION` for sequence-wide
   authoring conventions, or the version of the file type it changes (section 5). Same change, not a follow-up.
3. **The same change ships an upgrade step and an old-format fixture test.** The fixture is a file in the OLD shape,
   checked in, that the new code must keep reading (or upgrading) correctly. Edit the fixture's expectations only with
   a migration, never its text.
4. **Upgrades are explicit, backed up, idempotent and never silent.** The user starts them; every rewritten file is
   copied first; a second run is a no-op; the result is reported (and logged prim by prim). Agents never upgrade
   files (`THEATRE_AGENT_REFUSED`).
5. **A recording made by older code is never rewritten.** If an upgrade cannot carry it, it is left as it is and
   reported as "re-record to upgrade" (the `bake:solverFingerprint` model, section 5). It keeps playing until then.

## 2. Scene format

| | |
|---|---|
| Stamp | `customLayerData["theatre:sceneFormat"]` (int) on `{seq}/master/{seq}_master.usda`. Absent = 1. |
| Constants | Python `utils/scene_format.py`: `SCENE_FORMAT_VERSION = 2`, `LEGACY_SCENE_FORMAT = 1`, `read_scene_format`, `stamp_scene_format`. C++ `Theatre/Private/Usd/TheatreSceneFormat.h`: `CurrentVersion = 2` (must match). |
| Written | `stagelib.create_scene_stage` stamps every new master. `stagelib.upgrade_scene_format` stamps last, after every save. |
| Read | C++ on EVERY stage open (`TheatreSceneFormat::Startup` binds each editor stage actor's `OnStageChanged`: scene root, shot root, level load, USD Stage editor; plus the direct call in `FTheatreOpenUsdStage::Execute`) -> `OfferUpgradeIfOlder`; master found by `FindSequenceMasterIndex` (pure, same rule as `find_sequence_dir`). Python `primlib._take_trs_upgrade` (re-record). |

Why master: it is the one layer every view of a sequence composes (each shot root and the scene root sublayer it).

| Format | Meaning |
|---|---|
| 1 | Everything before 2026-11-04. A UE drag wrote one `xformOp:transform` matrix. Master slot prims had no default orient, so the scene view (master + clips) dropped a prop take's rotation. |
| 2 | One transform convention, translate / orient / scale: `add_asset` declares a default identity orient in master; the C++ drag writes TRS (`RewriteStockMatrixAsTrs`); takes record ops. |

## 3. The 1 -> 2 upgrade (`stagelib.upgrade_scene_format(stage_path)`)

Trigger: opening an older scene shows "This scene was made with an older Theatre ... Upgrade it?" with
**Upgrade** / **Not now** (once per sequence per editor session). "Opening" is any root the stage actor gets: the
scene root, a shot root opened directly, a level load, the USD Stage editor. The master is resolved from the opened
stack (`D/master/{D}_master.usda`, the Python rule) and remembered when the notice is posted, so a "Not now" is not
asked again on the next shot enter / shot root open of the same sequence. Upgrade runs at once, with no preview. The console
twin is `Theatre.Scene.Upgrade [stage path]`.

What it does, for the sequence holding `stage_path`:

1. Stamp >= 2 -> `{already: true}`; nothing touched.
2. Finds every layer that composes the sequence from what the files actually sublayer (`utils/scene_format.sequence_layout`):
   master, each shot root's lay, lay's edits, lay's other sublayers (the active takes), clips, manifest.
3. **Animated = left alone (rule 3).** A candidate prim is animated when the scene manifest lists any attribute of it, or
   any `xformOp:*` of it is time-sampled in any shot view. Its transform stays as it is in every layer. Reason: the scene
   view takes its op ORDER from master only and clips carry values, never orders. Changing master's order drops a matrix
   animation or revives stale clip values (cor sc_01 `cam_01_establish` moved 41 cm; sc_02 `block_211` lost its sh002
   placement). Reported with `kind`: `take` (an active take samples it), `shot_layers` (lay / edits sample it) or
   `clip_placement` (only a per-shot placement keyed into the clip). The first two "have animation". Only those get the
   warning (lead: "if and only if they have animation"); placements are logged.
4. Backs up every layer it may rewrite to `{seq}/.theatre_backup/<UTC yyyymmddThhmmssZ>/<path relative to the sequence>`.
5. In memory: converts each static `[xformOp:transform]` spec in master and every shot's lay / edits (rule 1); gives each
   master slot prim (`/world/<scope>/{prp,chr,fol,env}/<slot>`) the default orient (`utils/xform_trs.declare_master_orient`,
   the same function `add_asset` uses; rule 4 skips a prim whose master holds an unlisted translate value); declares a
   valueless scale in master for a prim converted in a shot (so that shot's scale reaches the scene view at the next
   clip regeneration, see 7.1).
6. **Self-verifying.** Samples every shot view and the scene view (default + first / middle / last frame of each window)
   before and after. Any prim that moved is put back from an in-memory snapshot and listed in `left_as_matrix` with the
   view and the distance. Example: a stale translate value in a STRONGER layer that the conversion would revive.
7. Saves, master and stamp last. A layer that holds **unsaved work** is never saved whole, and that work is never
   dropped. Master holds unsaved work after any older-scene open, because the default light rig is added to it in
   memory. Such a layer is upgraded in memory (verified there) and stays dirty. A fresh copy of its file gets the same
   final per-prim result plus the stamp, and is exported over the file. The user's next save writes their work plus the
   upgrade; a discard reads the upgraded file. A prim that the unsaved work itself touched is reported as `memory_only`:
   its upgrade reaches the file with the user's next save.

Rules (found on cor 2026-11-04, kept verbatim in `utils/xform_trs.py`): (1) convert only when translate / orient (quatf)
/ scale rebuild the matrix within 1e-5 x max(1, max scale); mirrored, zero-scale and shear stay matrices; (2) never
`m[i][j] = v` on a `Gf.Matrix4d` in Python, because it is a silent no-op; (3) leave animated prims alone; (4) never
re-list an op whose stale value the order excluded.

Return value: `converted`, `oriented`, `scaled`, `left_as_matrix [{prim, layer, why}]`,
`animated [{prim, kind, shots, takes, inactive_takes, reasons}]`, `saved`, `unsaved_kept`, `memory_only`, `backup_dir`.
The C++ posts a summary, plus a persistent warning naming the prims that have animation: "re-record their takes
(choreoGRAPH Record) to upgrade them; they play correctly until then".

## 4. Re-record upgrades an animated prim (`primlib/_take_trs_upgrade.py`, called by `save_animation`)

Every take writer goes through `save_animation`: choreoGRAPH prop / camera Record (`record_route_kinematic_take`),
waypoint, controller, Niepce moves, camera import. On a **format-2** sequence, before `plan_take_xform`:

1. Convert the prim's static `[xformOp:transform]` in this shot's lay / edits and in master (rule 1), and make master's
   order list what the take will author (orient; scale for a converted prim).
2. Verify by evaluation, in memory: this shot's view unchanged; and every OTHER shot's view, plus the scene view outside
   this shot's clip window, unchanged.
3. Pass -> save those layers and record ops `[offset, translate, orient, scale]` (`force_ops`; the composed order may
   still be an older take's matrix in this shot, and planning off it would record a matrix that master's new order
   drops). Only layers with no unsaved work are converted. The take is saved to disk and relies on them, so leaving
   the conversion in memory could pair a saved take with an unconverted file.
4. Fail (another shot still needs the matrix, a needed layer has unsaved work, or the matrix is mirrored / sheared) ->
   put everything back. If master's order is a matrix, record a MATRIX (`force_matrix`), so the scene view, which reads
   master's `[xformOp:transform]`, plays it. Before this, an ops take on a matrix master played in Shot mode and was
   silently dropped from the scene view.

Format 1 sequences: recording is unchanged.

**Why not a superset order in master.** Measured on USD 0.26 through the real manifest pipeline
(`filter_manifest_to_animated` + `apply_master_defaults`), one prim, shot A recorded as a matrix, shot B as ops:

| master order | shot A (matrix) in scene view | shot B (ops) in scene view |
|---|---|---|
| `[transform]` | correct | dropped (master pose) |
| `[translate, orient, scale]` | dropped (master pose) | correct |
| `[transform, T, O, S]`, matrix valueless, pose in T/O/S | **double transform** (translate 20 not 10, scale 4 not 2: manifest defaults fill T/O/S) | correct |
| `[transform, T, O, S]`, pose in matrix, T/O/S valueless | correct | **double transform** (manifest default fills the matrix) |

Master can serve ONE representation per prim. So a prim converts only once no other shot needs the matrix, and step 2
proves that by evaluation rather than by reading file contents. A prim that several shots animate as matrices upgrades
when the last of those shots is re-recorded.

## 5. Every versioned thing Theatre writes

| What | Where | Today's reader | What an old file must do |
|---|---|---|---|
| Scene format | master `customLayerData theatre:sceneFormat` | C++ offer on open; `read_scene_format` | Load; offer the upgrade. |
| Route take schema | route file `theatre:route:schemaVersion` = 1 (`animlib/_route_take.SCHEMA_VERSION`) | **exact match** (`_route_take.py` refuses `!= 1`) | When it becomes 2, the reader MUST still read 1 (in-memory upgrade or a per-version reader) and report "needs upgrade / re-record" in the take's state, never refuse. Fixture: `tests/test_route_format1_golden.py` (real cor shape). |
| Direction | `/_direction` `theatre:direction:schemaVersion` = 1; `theatre:bakes:schemaVersion` = 1; `direction_kinds.json` `schemaVersion` = 1 | exact match | Same as route. |
| GenAnim take | `theatre:genAnim:schemaVersion` = 1; snapshot `v` = 1 | exact match | Same. |
| Bake recordings | `bake:solverFingerprint` code keys: `GCodeVersion`, `GRouteCodeVersion`, `;sync=`, `;pair=`, `;getup=`, `;stride=`, `runup=` (C++ `TheatreShotSimCommon.h`); Python `KINEMATIC_CODE_VERSION`, `GROUND_*`, `FACE_*`, `HOLD_*`, `CONVOY_*`, `CAMFOLLOW_*`, `GROUND_INDEX_VERSION` | `CompareSolverFingerprints`: mismatch = `SOLVER_DRIFT` (BAKE CODE CHANGED / SOLVER CHANGED); the take **still plays** | Already the model for rule 5. Not a file schema: it says what produced a recording. Bump the key whenever solve / bake semantics change. |
| Blockout kit | `theatre:kitVersion` on a dprim copy | ensure_dprim verifies | Copies intentionally freeze (ADR 44). |
| Layout version folders | `lay/layout/vNNN` | latest wins | Content versions, not a schema. |

The four "exact match" readers are correct only while each version is 1. **The first bump of any of them must replace
the `!=` check with read-old-or-upgrade.** That is rule 1, and the fixture is what proves it.

## 6. Checklist for a change that alters authored USD

- [ ] Which row of section 5 does it change? Bump that version (or `SCENE_FORMAT_VERSION` plus a new row in section 2).
- [ ] Readers accept every older version (upgrade in memory, or a per-version path). A newer version opens read-only with a loud notice (2026-11-11, slice A0; C++ `TheatreSceneFormat::ClassifyFormat` / `OfferUpgradeIfOlder`), never silently and never writable.
- [ ] An upgrade step for files on disk: explicit, backed up, idempotent, reported. For the scene format, extend
      `upgrade_scene_format` with a `previous == N` step, and bump the C++ `CurrentVersion` in the same change.
- [ ] An old-format fixture test, checked in, in the real old shape.
- [ ] Recordings older code made: still play; reported as needing re-record, never rewritten.

## 7. Known gaps (not fixed in this change)

1. **`add_asset` declares orient, not scale, in master.** A Shot-mode drag that scales a static prim writes
   `[T, O, S]` to edits (the C++ drag). At the next clip regeneration the scale is keyed into the clip, but master's
   `[translate, orient]` does not list scale, so **the scene view drops it**. Proved in
   `test_upgrade_scene_format.py::test_converted_shot_scale_reaches_the_scene_view_only_because_master_lists_scale`.
   The upgrade and the re-record path declare scale where they convert. New prims still lack it. Fix:
   `declare_master_orient` also appends a valueless `xformOp:scale` (identity, verified harmless); a lead call, since it
   widens the 2026-11-04 ruling.
2. The per-shot offset op (`xformOp:transform:theatreOffset`) is not in master's order, so the scene view ignores a
   nudge. This predates format 2.
3. CLOSED 2026-11-04, by evidence, no preview code change. `_route_kinematic_takes` (the choreoGRAPH kinematic
   PREVIEW) plans off `plan_take_xform` without the re-record prep. Measured on the legacy fixture upgraded to format 2
   (a scaled + rotated legacy prop Record converts, an unscaled one, one Record keeps as a matrix): the preview's POSE
   equals the recorded pose every frame in the shot view (worst 4.4e-16); only the representation differs (matrix vs
   ops), because both carry the static non-rotation part (plan_take_xform's K = the converted scale op). Record's other
   effects (converting lay / edits / master) reach only the scene view, which a Shot-mode preview never shows. Replaying
   the prep in the preview was rejected: its verify step authors into the live layers (restoring content does not clear
   Sdf's dirty flag), so it would dirty files the user could later save; a "preview may differ" warning would be false.
   Locked by `tests/test_route_kinematic_preview_legacy_matrix.py` (parity + no file written + no layer dirtied).
   Found doing it (pre-existing, both paths alike): a MIRRORED prop loses its reflection when animated -
   `plan_take_xform` takes K from `GetOrthonormalized()`, which keeps the reflection, so K = identity.
4. Clips and the manifest are derived and are not regenerated by the upgrade. A shot-local conversion reaches the scene
   view at the next regeneration (shot exit / Shot Design entry), exactly as a fresh drag does.

## 8. Evidence (2026-11-04, `C:\Python\Python313\python`, USD 0.26.8)

- Fixture (`tests/test_upgrade_scene_format.py`, 12 tests): every Xformable in both shot views and the scene view (every
  frame and every half frame of each window): pose-identical after the upgrade, after a discard of unsaved work, and
  outside the re-recorded track after a re-record. Also covered: mirrored left as a matrix; revive case reverted;
  animated reported and untouched; idempotent; backup byte-identical to the originals; new sequences stamped; re-record
  converts when safe and forces a matrix when another shot needs it.
- Real data, a copy of `C:\projects\cor\publish\sequences` (cor itself never written):
  - pass A, as is (already converted by the one-off scripts): 1,606,198 prim-frames, 0 changed;
  - pass B, after putting 502 non-animated prims back into the legacy drag shape: the upgrade converted all 502,
    1,606,198 prim-frames, 0 changed, worst 5.7e-9.
