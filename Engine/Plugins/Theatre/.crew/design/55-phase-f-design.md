# 55 — TheatreGenAnimTake Phase F design addendum (card, timeline bar, marks/path, settings, undo, prune)

Status: DESIGN, written 2026-09-26 by architect (TIER=hard). Nothing here is built.
Authority: only decisions that cite a doc 51 number (D2, D8, D10, D11, D13, D15, D16(n), D17, D19) are lead rulings.
The lead's 2026-09-26 scope ruling (persistent solver settings folded into F) is quoted from the dispatch brief.
Everything labelled **PFn** is an ARCHITECT decision; the lead may veto any of them.
This document is self-contained: an implementer does not need docs 51-54 open.

Rules for every implementer (unchanged from Phases 3-4): sq01 is sacrosanct; no writes under `C:\projects\` or `T:`
(tests use temp copies); NO git; NO builds or compile checks (the lead builds); code-reviewer OFF; match each file's
line endings (section 12); no invented lead quotes.

Paths: `P/` = `C:\dev\UnrealEngine\Engine\Plugins\Theatre\`, `PY/` = `C:\dev\python\theatre_py\python\`.

---

## 0. Findings from source that change the brief (read these first)

F-1. **The USD transactor does NOT record edits made outside a transaction.** `UUsdTransactor::Update` converts and
logs every notice (the "Recorded the addition of prim ..." line is emitted inside `ConvertFieldValueMap`,
`Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDTransactor.cpp:199-205`) but then stores it only if
a transaction is open: `FUsdTransactorImpl::Update` returns at `if (!GUndo) return;` (`USDTransactor.cpp:931-936`).
So the 2026-09-25 reading "UE logged Recorded the addition ... so Ctrl+Z may undo the arc" is wrong: that log line
prints whether or not anything was recorded. An arc authored with no transaction open cannot be undone.

F-2. **If a GenAnim Python write DID happen inside a transaction, undo would corrupt the take.** The transactor replays
recorded field changes through the composed stage into the edit target recorded at notice time
(`USDTransactor.cpp:732-746`, `ApplyAttributeChange` via `Stage.SetEditTarget(EditTarget)`), which for an entered
shot is the edits layer. Replaying a genanim-file change there writes `/world/{scope}/takes/...` specs into edits,
which is exactly the SHADOWED state (D19). **Hard rule for Phase F: no GenAnim Python write may ever run while
`GUndo != nullptr` or `GIsTransacting`** (PF6). This is why the handle commit (which can arrive inside the gizmo's own
transaction) is deferred, not run inline.

F-3. **The solver fingerprint can be preserved byte-for-byte without touching `ComputeSolverFingerprint`.** It prints
`Name=Var->GetString()` for every `Theatre.Nav.*`/`Theatre.GenAnim.*` variable (`P/Source/Theatre/Private/Blocking/
TheatreGenAnimBaker.cpp:411-447`). Float CVars print `FString::Printf(TEXT("%g"), Value)` and int32 CVars `"%d"`
(`Engine/Source/Runtime/Core/Private/HAL/ConsoleManager.cpp:1286-1289, 1304-1308`). The recorded fingerprint of
genAnim_ab484029 (read from `C:\projects\bb3\publish\sequences\sq02\sh001\takes\hero1_1\sq02_sh001_hero1_1_genanim.usda:17`,
read-only) contains `Theatre.Nav.AgentHeightCm=180;...AgentMaxClimbCm=35;...AgentMaxSlopeDeg=44;...AgentRadiusCm=34`
and every other CVar at its C++ default. If persistent settings push their values INTO the same CVars (PF8), the
fingerprint after a restart is identical to the one recorded. The orchestrator's resolver + sentinel-change design
(OP5) is therefore unnecessary and is overturned (PF8).

F-4. **Pruning the highest version folder would re-issue a version number.** `next_take_version` returns `max+1`
(`PY/animlib/next_take_version.py:18-28`), and `new_gen_anim_cache_path` relies on it (`PY/animlib/
new_gen_anim_cache_path.py:37-43`). Deleting `_v003` would make the next bake `_v003` again - a reused immutable
version. Prune must always keep the highest-numbered folder of each take (PF10).

F-5. **The flattened clip inlines the animation but still names the cache.** `sq02/sh001/clip/sq02_sh001_clip.usda`
carries the takes subtree including `theatre:genAnim:bake:cache = @C:/.../genanim_ab484029_v003/...usdc@` (line 22) and an
inline `def SkelAnimation "Animation"` (line 81); no payload arc. The clip does not need the cache file at runtime, but
prune treats any asset path it names as a reference (conservative, PF10). Side observation for doc 53: flatten copies the
whole `/world/{scope}/takes` subtree into the clip; the manifest filter keeps it inert. Not a Phase F change.

F-6. **Doc 53 §6's premise ("a rebuilt projection") does not hold for the Phase C code.** `RefreshProjectionInternal`
REUSES the existing `UTheatreGenAnimTake` object for a GUID it already holds (`P/Source/Theatre/Private/TimelineObjects/
TheatreGenAnimTake.cpp:651-659`); only new GUIDs get a new object. A section struct that is a MEMBER of the take object is
therefore address-stable for the take's lifetime. PF4 uses that, with a guard so a stale selection is never dereferenced.

F-7. **The mock's dirty state shows no path at all**, only mark discs (`genanim-mock/project/Main.dc.html:28-46`), which
matches D15 ("the path is drawn after the next navmesh solve"). OP8's dashed straight segments for dirty takes contradict
both; overturned (PF12).

F-8. **The mock's Turn column offers "Rel / Abs / Face prim"** (`Main.dc.html:91`). The data model has only a relative
`turn_degrees` (+ = right; `PY/animlib/_gen_anim.py:954-958`). Abs and Face-prim are not built (PF14).

F-9. **GOAL predicted-vs-measured is already logged for every mark** (`TheatreGenAnimBaker.cpp:1961-1975`) and stored as a
bake warning only when it exceeds one frame. Nothing persists the prediction, so the card cannot show it for an in-tolerance
bake (PF13 adds it).

F-10. **Latent bug fixed by PF2:** `STimelineOutliner::CreateTakeRowWidgets` hands `SListView` a raw pointer into
`UTheatreShots::ActorTakesMap` (`P/Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp:704-706`), and
`OnTakesMapUpdated` only calls `RebuildList()` on the same pointer (`:882-889`) after `BuildTakesMap` may have reallocated
the map. PF2's outliner-owned arrays remove that pointer.

---

## 1. Decisions (PF1..PF18)

| # | Decision | Justification | Door | Lead may veto |
|---|---|---|---|---|
| PF1 | New Editor module `TheatreGenAnimEditor` (PostEngineInit) holds the card, editor subsystem, handles, path/ghost component, proximity. Placement input, handle and path component are COPY-ADAPTED from `TheatreWaypointEditor` with a comment naming the source file; extraction into a shared location is ticketed, not done. | OP1 holds after scrutiny: the two features have different selection types, different write paths (USD handlers vs shot uasset) and different lifetimes; refactoring a shipped, lead-verified feature with no build available is pure risk. | two-way | yes |
| PF2 | Timeline bar = one transient `FTheatreGenAnimSection` (USTRUCT, derives `FTheatreSectionBase`) held as a MEMBER of each `UTheatreGenAnimTake`, exposed as the take's single section. Rendered by a NEW widget `STimelineGenAnimSection` (not `STimelineSection`). The outliner owns per-prim merged take arrays (`ActorTakes` for the prim + that prim's GenAnimTakes), rebuilt on `OnTakesMapUpdated` and `OnGenAnimTakesChanged`. | OP2 holds with two changes: (a) a dedicated widget, because `STimelineSection`'s layout is fixed in `Construct` (`STimelineSection.cpp:36-72`) and hatching/progress need custom paint; (b) BAKING n% is read from the baker each paint (PF2b), not copied into the projection, so a missed delegate can never leave a stale "BAKING 99%". | two-way | yes |
| PF3 | GenAnim rows never reach `UTheatreShots::RemoveTake/ActivateTakeForPrim/SaveShot/AddTakeForPrim`. Delete routes to `TheatreGenAnim::Edit::DeleteTake` (confirm dialog), activate to `TheatreGenAnim::ActivateTake`, Add Section is hidden. New takes are created from the prim row's Add Take menu ("GenAnim (marks)"). | D16(14)/OD1: those paths serialise into the shot uasset and force-save it. | two-way | yes |
| PF4 | A selected timeline section is resolved to a take by POINTER MATCH against the live takes' `BarSection` addresses, then `SectionId == TakeGuid` is checked. A selected view that matches no live take is ignored and never dereferenced. | F-6: the address is stable per GUID; pointer-matching a live address is safe, dereferencing a stale view is not. | two-way | no |
| PF5 | Mark handles are transient actors spawned WITHOUT `RF_Transactional` (`SpawnParams.ObjectFlags = RF_Transient`, assignment, not `|=`). Commit exactly once on drag end (stock editor `PostEditMove(true)`; shell `OnObjectPropertyChanged`). Handles exist only while their take's card is open; otherwise marks are drawn templated and non-selectable (D15). | OP3 holds. A transactional handle would give Ctrl+Z a "Move Actor" step that moves the handle without the mark. | two-way | yes |
| PF6 | Undo = snapshot, recorded as an engine `FCommandChange` (`Engine/Source/Runtime/Core/Public/Misc/Change.h:133-152`) stored with `GUndo->StoreUndo(Service, Change)` inside a `FScopedTransaction` opened AFTER the Python write. Revert = restore(Before, expected=After); Apply = restore(After, expected=Before). All Python writes (edits AND restores) run only when `GUndo == nullptr && !GIsTransacting`; otherwise they queue FIFO to the next core tick. Take create/delete are NOT undoable in v1. | Overturns OP4's transactional-record + `PostEditUndo` design: the command-pattern change gives undo/redo direction explicitly, needs no record lifetime management, and its `expected_current` pairing refuses to undo past an agent/console edit without an epoch scheme (section 6.4). The deferral is required by F-2. | two-way | yes |
| PF7 | The in-memory edits arc is not undoable (F-1): create runs outside any transaction. Any other loss of the arc (layer reload, stage reopened without save) is repaired by OD4's notice/load-driven `stagelib.ensure_gen_anim_arcs` (`TheatreGenAnimTake.cpp:527-603`). | Source-verified; the Phase C Ctrl+Z smoke expectation rested on a misread log line. | n/a | no |
| PF8 | Persistent settings: `UTheatreGenAnimSettings : UDeveloperSettings`, `Config=Theatre, DefaultConfig` (same hierarchy as `UTheatreStageSettings`, `P/Source/Theatre/Public/TheatreStageSettings.h:17`), pushed INTO the existing CVars at `ECVF_SetByProjectSetting` on module startup and on every settings edit, via the engine's own `UDeveloperSettings::ExportValuesToConsoleVariables` (`Engine/Source/Runtime/DeveloperSettings/Private/Engine/DeveloperSettings.cpp:138-193`). Any higher-priority set (console, `-ExecCmds`, ini `[ConsoleVariables]`) is the session override. No CVar default, no CVar read site, and no fingerprint code changes. | Overturns OP5's resolver + sentinel change: F-3 makes the fingerprint identical by construction; the ~10 read sites (SolveWorld, BakeCommon, Harness, NavGroup, NavDrive, BakeSpike, driver AnyThread reads) stay untouched, so there is no thread-safety change on the driver's worker-thread CVar read. `DefaultConfig` = project-shared, so one artist's bake does not read as drift on another's machine. | two-way (settings) | yes |
| PF9 | Fingerprint invariant: Phase F adds NO console VARIABLE whose name starts `Theatre.Nav.` or `Theatre.GenAnim.` (console COMMANDS are fine: `AsVariable()` is null for them), and does NOT bump `GCodeVersion` (`TheatreGenAnimBaker.cpp:102`) or change any driver CDO default. | Any new variable under those prefixes changes every current fingerprint and flips every existing bake to SOLVER_DRIFT. | two-way | no |
| PF10 | Prune rules: a version folder is kept if ANY scanned file names a path inside it (composition arcs, asset-valued attributes, clip metadata), scanning the slot's genanim file, every lay + `_edits` layer of every layout version (disk AND in-memory, union), and the shot's clip file; the highest version folder of each take is always kept (F-4); a folder whose layer is open in this process is skipped; unexpected content refuses. Dry-run default; sq01 refused. | Deletes are irreversible; every ambiguity resolves to "keep". | the tool is two-way; each apply is one-way (lead-run) | yes |
| PF11 | D10 proximity: the carded take (if it has a cache) vs each OTHER character's ACTIVE baked take, per frame, horizontal centre distance; warn below `ProximityWarnCm` (default `-1` = derive `2 x` effective `Theatre.Nav.AgentRadiusCm` = 68 today, capsules touching). Message states both the centre distance and the capsule overlap. | OP7's threshold holds after scrutiny: it is derived, not invented, and the message makes the meaning unambiguous. Comparing against non-active alternatives would warn about takes that never play together. | two-way | yes |
| PF12 | Path drawing: FRESH / SOLVER_DRIFT = baked root trajectory, solid. STALE / NEVER_BAKED / MISSING_CACHE = no path, marks only (D15, F-7). While baking = the running bake's solved polyline. Card closed = every character's ACTIVE take drawn templated (grey, dashed path, non-selectable; `Unselected.dc.html`). Ghosts = other characters' active takes drawn dim while a card is open (toggle on the card). | D15 + mock; overturns OP8's dashed straight segments for dirty takes. | two-way | yes |
| PF13 | Persist the solver's prediction next to the measurement: two additive attributes per mark, `theatre:genAnim:bake:predictedArriveSeconds` / `predictedLeaveSeconds` (Double), written by `record_gen_anim_bake`, exposed as `baked.predicted_*`. `schemaVersion` stays 1 (old readers ignore unknown attributes; not an inputHash input). Plus one grep-able `GOALTIMING` log line per bake. | Lets the card show GOAL predicted vs measured for every bake, not only those > 1 frame off (F-9). Additive and ignorable, so not a one-way door. | two-way | yes |
| PF14 | Turn is a numeric field (degrees, [-180, 180], + = right, blank/"—" = 0). The mock's Abs° and Face-prim options are not built. | F-8: no data model for them in v1. | two-way | yes |
| PF15 | Card docks bottom-right, 12 px from the right edge, its bottom edge at the Media Panel's bottom edge, computed by mirroring the bottom-left stack's padding math (section 4.9). | D15 asks for it; no service exposes the Media Panel's geometry. | two-way | yes |
| PF16 | Two-character check = bake-with-verify ordering plus a small root probe console command `Theatre.GenAnim.ProbeRoot` (section 10). | The post-bake verify only checks the take just baked; the probe checks every active take at the current frame. | two-way | yes |
| PF17 | A NEVER_BAKED take's bar spans a PREDICTED range from the pure solver on straight mark-to-mark legs (no navmesh), labelled "predicted". STALE and MISSING_CACHE bars span the RECORDED bake range (the old cache is what plays, D16(4)). | OP2's prediction holds, narrowed: a recorded range is truth when one exists. | two-way | yes |
| PF18 | The card opens only when the timeline selection contains one or more GenAnim sections and NO other section type; it shows the LAST GenAnim section in the selection. Otherwise it closes. | Prevents the waypoint panel and the card mounting on top of each other on a shift-multi-select. | two-way | yes |

---

## 2. File plan and ownership partition

Four disjoint sets. No file is owned by two sets. "Consumes" lists the only cross-set symbols each set may use.

### W-PY (python-engineer) — theatre_py + tool spec
| File | New/Edit | EOL |
|---|---|---|
| `PY/querylib/get_gen_anim_marks_snapshot.py` | new | LF |
| `PY/animlib/restore_gen_anim_marks.py` | new | LF |
| `PY/animlib/_gen_anim_snapshot.py` (non-dispatchable: canonical encode/decode shared by the two above) | new | LF |
| `PY/animlib/prune_gen_anim_caches.py` | new | LF |
| `PY/animlib/record_gen_anim_bake.py` (optional predicted keys, PF13) | edit | LF |
| `PY/animlib/_gen_anim.py` (A_PRED_ARRIVE/A_PRED_LEAVE constants + `_TYPES`, `read_marks_raw`, `mark_view.baked`) | edit | CRLF |
| `C:\dev\python\theatre_py\tests\test_gen_anim_phase_f.py` | new | CRLF (matches `test_gen_anim_take.py`) |
| `P/Content/Python/scripts/theatre_tools.json` (regenerate via `scripts.tools.gen_theatre_api.generate()`; do not trust the mtime check) | edit | CRLF - verify after regen; convert if the generator emits LF |

### W-CORE (unreal-engineer) — Theatre module: settings, edit service/undo, baker accessors, console tools
| File | New/Edit | EOL |
|---|---|---|
| `P/Source/Theatre/Public/TheatreGenAnimSettings.h` | new | LF (matches `TheatreStageSettings.h`) |
| `P/Source/Theatre/Private/TheatreGenAnimSettings.cpp` | new | LF |
| `P/Source/Theatre/Public/Blocking/TheatreGenAnimEdit.h` | new | LF |
| `P/Source/Theatre/Private/Blocking/TheatreGenAnimEdit.cpp` (service subsystem, queue, `FTheatreGenAnimSnapshotChange`) | new | LF |
| `P/Source/Theatre/Private/Blocking/TheatreGenAnimConsole.cpp` (`Theatre.GenAnim.Prune`, `.ProbeRoot`, `.Settings.Dump`, `.Settings.Reapply`) | new | LF |
| `P/Source/Theatre/Private/Theatre.cpp` (StartupModule: `ApplyToConsoleVariables()` once) | edit | CRLF |
| `P/Source/Theatre/Public/Blocking/TheatreGenAnimBaker.h` (progress accessors) | edit | LF |
| `P/Source/Theatre/Private/Blocking/TheatreGenAnimBaker.cpp` (accessor storage, predicted mark results, GOALTIMING, settings dump at bake start) | edit | LF |

W-CORE does NOT touch `ComputeSolverFingerprint`'s body, `GCodeVersion`, any `TAutoConsoleVariable` declaration, SolveWorld, BakeCommon, CornerRounding, the driver, NavHarness, NavGroup, NavDrive or the spikes.

### W-TL (unreal-engineer) — timeline bar + the take projection
| File | New/Edit | EOL |
|---|---|---|
| `P/Source/Theatre/Public/TimelineObjects/TheatreGenAnimTake.h` | edit | LF |
| `P/Source/Theatre/Private/TimelineObjects/TheatreGenAnimTake.cpp` | edit | LF |
| `P/Source/TheatreTimeline/Public/Widgets/STimelineGenAnimSection.h` | new | CRLF |
| `P/Source/TheatreTimeline/Private/Widgets/STimelineGenAnimSection.cpp` | new | CRLF |
| `P/Source/TheatreTimeline/Public/Widgets/STimelineOutliner.h` | edit | CRLF |
| `P/Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp` | edit | CRLF |
| `P/Source/TheatreTimeline/Public/Widgets/STakeRow.h` | edit | CRLF |
| `P/Source/TheatreTimeline/Private/Widgets/STakeRow.cpp` | edit | CRLF |

`TheatreTimeline.Build.cs` already depends on Theatre (public) - no change expected.

### W-UI (unreal-engineer) — new module
All new, CRLF (matches the sibling `TheatreWaypointEditor`, every file of which is CRLF):
`P/Source/TheatreGenAnimEditor/TheatreGenAnimEditor.Build.cs`, `Public/TheatreGenAnimEditorModule.h`,
`Private/TheatreGenAnimEditorModule.cpp`, `Public/TheatreGenAnimEditorSubsystem.h`, `Private/TheatreGenAnimEditorSubsystem.cpp`
(placement `IInputProcessor` file-local), `Private/TheatreGenAnimLog.h`, `Private/TheatreGenAnimMarkHandle.{h,cpp}`,
`Private/TheatreGenAnimPathComponent.{h,cpp}`, `Private/TheatreGenAnimTrajectoryCache.{h,cpp}`,
`Private/TheatreGenAnimProximity.{h,cpp}`, `Private/Widgets/STheatreGenAnimCard.{h,cpp}`.
Edit: `P/Theatre.uplugin` (CRLF) - add `{ "Name": "TheatreGenAnimEditor", "Type": "Editor", "LoadingPhase": "PostEngineInit" }`.
Build.cs: mirror `P/Source/TheatreWaypointEditor/TheatreWaypointEditor.Build.cs:12-43` and add `"TheatreTimeline"` (for
`STheatreMediaPanel::PanelHeight`, PF15) and `"Json"`.

### Consumes
- W-TL consumes from W-CORE: `TheatreGenAnim::Edit::CreateTake`, `::DeleteTake`, `UTheatreGenAnimBaker::GetActiveFraction/GetActiveTakePath/IsBaking`.
- W-UI consumes from W-CORE: all of `TheatreGenAnimEdit.h`, the baker accessors, `UTheatreGenAnimSettings::Get()` + `GetEffectiveProximityWarnCm()`.
- W-UI consumes from W-TL: the `UTheatreGenAnimTake` accessors of section 3.3 and `TheatreGenAnim::FindTakeBySectionView`.
- W-UI consumes from W-PY: `querylib.get_gen_anim_root_trajectory` (exists) and `baked.predicted_*` in the take view.
- W-CORE consumes from W-PY: `get_gen_anim_marks_snapshot`, `restore_gen_anim_marks`, `prune_gen_anim_caches`, predicted keys in `record_gen_anim_bake`.
- **Landing order at F2:** W-PY's optional-key change to `record_gen_anim_bake` must be live before the C++ baker that sends `predicted_*` runs, or every bake is refused (the current handler requires the exact key set, `record_gen_anim_bake.py:121-123`). Python is live-loaded, so landing W-PY first is sufficient.

---

## 3. Cross-set contracts

### 3.1 Python handlers (W-PY). UE conventions at the boundary; times in seconds.

**`querylib.get_gen_anim_marks_snapshot(stage_path: str, shot: str, take_path: str) -> str`** — scope `read`.
Guards exactly like every reader (`ga.open_take`, which raises for SHADOWED/ORPHANED/UNREFERENCED). Returns the canonical
string below (the dispatcher passes `str` raw; `TheatreGenAnim::CallPython` already un-escapes it).

Canonical form, `v = 1` — pinned:
```
json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False)
obj = {
  "v": 1,
  "take_path": "<composed take path>",
  "take_id": "<theatre:genAnim:takeId>",
  "display_name": <str> | null,            # null = attribute unauthored
  "mark_order": ["m001", ...],             # theatre:genAnim:markOrder, verbatim
  "marks": {
    "<name>": {
      "position": [<hex>, <hex>, <hex>],   # float(Gf.Vec3f[i]).hex() of the AUTHORED USD-native point3f
      "hold":   <hex> | null,              # null = attribute unauthored (NOT the same as 0.0)
      "travel": <hex> | null,
      "gait":   <str> | null,
      "turn":   <hex> | null
    }, ...
  }
}
```
`<hex>` = `float(v).hex()` with NO `-0.0` normalisation (exact bits round-trip; the inputHash's own `-0.0` rule is not applied here).
Excluded: every `theatre:genAnim:bake:*` attribute (take- and mark-level, including PF13's predicted attributes),
`nextMarkSerial`, `schemaVersion`, `takeType`, `characterPath`. Two snapshots are compared as strings.

**`animlib.restore_gen_anim_marks(stage_path: str, shot: str, take_path: str, snapshot: str, expected_current: str | None = None) -> dict`** — scope `write-stage`.
1. `open_take` guard. Parse `snapshot`; refuse unless `v == 1`, `take_path` and `take_id` equal the live take's.
2. `current = snapshot of the live take`. If `expected_current is not None and current != expected_current` → raise
   `GenAnimError("restore refused: <take> changed since this undo step was recorded; ...")` naming the first differing mark/field.
3. If `current == snapshot` → no write; return `take_view(...) | {"changed": False}`.
4. Validate: `mark_order` is exactly the key set of `marks`; `mark_order[0]` equals the live START name (START never changes
   for a take's life: remove refuses START, reorder keeps it first); every name matches `m\d{3,}` and its serial is
   `< nextMarkSerial`; position has 3 finite components; `gait in GAITS` or null; START has `travel == null` and `gait == null`;
   hold >= 0, travel > 0, turn in [-180, 180] when not null (reuse `_finite` / the `validate_mark_params` bounds on `float.fromhex`).
5. One `Sdf.ChangeBlock` on file-local specs: delete mark prims absent from the snapshot; create missing ones
   (`Sdf.PrimSpec(take, name, Sdf.SpecifierDef)`); for each of position/hold/travel/gait/turn: null → `clear_attr`, else
   `set_attr` with the exact value (`Gf.Vec3f(*map(float.fromhex, ...))` for position); set `markOrder`; set or clear
   `displayName`. Never touch any `bake:*` attribute of a surviving mark or of the take; never modify `nextMarkSerial`.
6. `save_layer` (D19). Return `take_view(...) | {"changed": True}`.
Known consequence (documented, accepted): a mark re-created by a restore has no `bake:arriveSeconds/leaveSeconds`, so a take
that hashes FRESH again after undoing a mark removal shows "—" in that mark's Arrives cell until the next bake.

**`animlib.prune_gen_anim_caches(stage_path: str, shot: str, slot: str | None = None, dry_run: bool = True) -> dict`** — scope `write-asset`. Full rules in section 8.

**`animlib.record_gen_anim_bake`** (edit, PF13): each `mark_results` entry may additionally carry BOTH
`predicted_arrive_seconds` and `predicted_leave_seconds` (finite, >= 0) or NEITHER; any other extra key is still refused.
Author them as `theatre:genAnim:bake:predictedArriveSeconds/predictedLeaveSeconds` (Double, add to `_TYPES`); a result
without them CLEARS any predicted attributes left on that mark by an older bake.

**`querylib.get_gen_anim_take`** (via `_gen_anim.mark_view`, edit): `baked` becomes
`{"arrive_seconds", "leave_seconds", "predicted_arrive_seconds": float|None, "predicted_leave_seconds": float|None}`.

**`querylib.get_gen_anim_root_trajectory`** (exists, unchanged): `{frames:[int], locations:[[x,y,z] UE cm], yaw_degrees:[float], forward:[[x,y,z]], cache:str}`.

### 3.2 Edit service (W-CORE) — `P/Source/Theatre/Public/Blocking/TheatreGenAnimEdit.h`
```cpp
#pragma once
#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreGenAnimEdit.generated.h"

class UTheatreShots;

/** One mark edit. Unset = unchanged. UE conventions: cm, degrees (+ = right), seconds. */
struct THEATRE_API FTheatreGenAnimMarkEdit
{
	TOptional<FVector> LocationUE;
	TOptional<double> HoldSeconds;      // >= 0
	TOptional<double> TravelSeconds;    // > 0; not combinable with bClearTravel
	bool bClearTravel = false;          // blank Travel = natural pace for the gait
	TOptional<FString> Gait;            // "auto" | "walk" | "run" | "sprint"
	TOptional<double> TurnDegrees;      // [-180, 180]
	bool IsEmpty() const;
};

struct THEATRE_API FTheatreGenAnimEditResult
{
	bool bOk = false;
	FString Error;          // non-empty iff !bOk; Python's exception text verbatim when it came from Python
	FString TakePath;       // always the take edited; CreateTake: the new composed take path
	FString MarkName;       // AddMark: the new mark ("m004")
	bool bUndoable = false; // an undo step was recorded (false for no-op edits and for Create/Delete)
	bool bDeferred = false; // ran on a later tick because a transaction was open when submitted
};

DECLARE_DELEGATE_OneParam(FOnTheatreGenAnimEditDone, const FTheatreGenAnimEditResult&);

/** Owns the deferral queue and is the UObject every FTheatreGenAnimSnapshotChange is stored against. */
UCLASS()
class THEATRE_API UTheatreGenAnimEditService : public UEditorSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// queue + ticker are private (.cpp)
};

namespace TheatreGenAnim::Edit
{
	// Game thread only. OnDone fires exactly once, synchronously when the edit can run now, else on a later tick.
	THEATRE_API void CreateTake(UTheatreShots* Shot, const FString& CharacterPrimPath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void DeleteTake(UTheatreShots* Shot, const FString& TakePath, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void AddMark(UTheatreShots* Shot, const FString& TakePath, const FVector& LocationUE, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void SetMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, const FTheatreGenAnimMarkEdit& Edit, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void RemoveMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void ReorderMarks(UTheatreShots* Shot, const FString& TakePath, const TArray<FString>& NewOrder, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void SetDisplayName(UTheatreShots* Shot, const FString& TakePath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone = {});

	/** True while every GenAnim write must be refused: a bake is running (the whole editor is on fake time). */
	THEATRE_API bool IsLocked(FString* OutWhy = nullptr);
	/** Edits + undo restores waiting for a tick with no open transaction. The card shows "busy" while > 0. */
	THEATRE_API int32 NumPending();
}
```
Semantics:
- `check(IsInGameThread())`. Refuse (bOk=false, OnDone) when `IsLocked()`, the shot is null, the take is not in
  `Shot->GenAnimTakes` (match `GetTakePath()`; W-CORE iterates the holder itself), or - for mark verbs - the projected state is
  Shadowed/Orphaned/Unreferenced/Unknown.
- **Deferral:** if the queue is non-empty, or `GUndo != nullptr`, or `GIsTransacting`, append to the FIFO. The service's core
  ticker drains the FIFO on the first tick where `GUndo == nullptr && !GIsTransacting && !IsLocked()` (items submitted while
  locked are refused, not held).
- **Undoable verbs** (AddMark, SetMark, RemoveMark, ReorderMarks, SetDisplayName), in order, all outside any transaction:
  1. `Before = CallPython("querylib.get_gen_anim_marks_snapshot", ...)`
  2. ONE dispatch: `animlib.add_gen_anim_mark` / `set_gen_anim_mark` (`clear_travel=true` for bClearTravel) / `remove_gen_anim_mark` /
     `reorder_gen_anim_marks(mark_order=...)` / `set_gen_anim_take_info(display_name=...)`. `ensure(GUndo == nullptr)` immediately before the call.
  3. `After = CallPython(snapshot)`.
  4. If `After != Before`: `{ FScopedTransaction T(FText::Format(LOCTEXT("GenAnimEdit","GenAnim: {0} ({1})"), Verb, Slot)); GUndo->StoreUndo(Service, MakeUnique<FTheatreGenAnimSnapshotChange>(...)); }` → `bUndoable = true`.
  5. `TheatreGenAnim::RefreshProjection(Shot)` (broadcasts `OnGenAnimTakesChanged`).
  6. OnDone.
  If step 2 fails: no transaction, refresh, OnDone(error). If step 1 or 3 fails after a successful step 2: the edit stands,
  no undo step, `Warning "applied but not undoable: <why>"`.
- **CreateTake** passes `kit_source_dir` exactly as the console command does (`TheatreGenAnimTake.cpp:1023-1044`: plugin
  content dir + `BlockoutKit/characters/manny`), `start_location` unset (slot location), refreshes, returns `TakePath` from
  the view's `take_path`. Not undoable (PF6).
- **DeleteTake**: `animlib.delete_gen_anim_take`; refresh. Not undoable. NOTE for the confirm dialog: deleting the ACTIVE take
  unloads its lay payload and SAVES the lay layer (`PY/animlib/delete_gen_anim_take.py:32-38`); caches stay on disk.

`FTheatreGenAnimSnapshotChange : FCommandChange` (private to `TheatreGenAnimEdit.cpp`): members `StagePath, ShotId, TakeGuid,
TakePath, Before, After, Label`. `Revert(Object)` → enqueue restore(`Before`, expected=`After`); `Apply(Object)` → enqueue
restore(`After`, expected=`Before`). Restores never run inline (they would run inside `UTransBuffer::Undo`, `GIsTransacting`,
F-2). `HasExpired(Object)` → true iff there is no current shot, or `GetDispatchContext(CurrentShot)` differs from
(StagePath, ShotId), or `TakeGuid` is not in `CurrentShot->GenAnimTakes`. `ToString()` → `"GenAnim snapshot " + TakePath`.
`GetSize()` → sum of the strings' allocated sizes. Holds no UObject references.
A restore runs `animlib.restore_gen_anim_marks(snapshot=Target, expected_current=Expected)`; on refusal log
`Warning "GenAnim undo refused for <take>: <python error>"` and leave USD unchanged; always `RefreshProjection` after.

### 3.3 Projection additions (W-TL) — `TheatreGenAnimTake.h`
```cpp
/** The single timeline bar of a GenAnimTake (PF2). A MEMBER of its take object: address-stable for the take's lifetime (F-6). */
USTRUCT()
struct THEATRE_API FTheatreGenAnimSection : public FTheatreSectionBase
{
	GENERATED_BODY()
	// Inherited: SectionId (= take GUID), Name, SectionLength (seconds), StartFrame, EndFrame (stage frames, inclusive end).
	UPROPERTY() ETheatreGenAnimTakeState State = ETheatreGenAnimTakeState::Unknown;
	UPROPERTY() bool bRangeIsPredicted = false;  // PF17
	UPROPERTY() bool bActive = false;
	UPROPERTY() int32 BakedFrameCount = 0;       // EndFrame - StartFrame + 1 when a bake record exists, else 0
	UPROPERTY() FString SlotName;                // "hero1_1"
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#8B5CF6"); }
};

struct THEATRE_API FTheatreGenAnimPrediction   // pure-solver straight-line prediction (PF17); recomputed on every ApplyFullView
{
	bool bValid = false;                 // >= 2 marks and Solve() bOk
	TArray<double> ArriveSeconds;        // per mark, seconds from shot start
	TArray<double> LeaveSeconds;
	TArray<int32> LegGaitIndex;          // per mark: gait of the leg INTO it (0 walk/1 run/2 sprint), INDEX_NONE for START
	double TotalSeconds = 0.0;           // GOAL leave
	TArray<FString> Warnings;            // solver warnings minus corner-info lines, each prefixed "(predicted) "
};
```
Additions to `FTheatreGenAnimMark`: `bool bHasPredictedBake; float BakePredictedArriveSeconds; float BakePredictedLeaveSeconds;`.
Additions to `UTheatreGenAnimTake` (all game-thread, all read-only for W-UI):
```cpp
const FTheatreGenAnimSection& GetBarSection() const;
FTheatreGenAnimSection& GetBarSectionMutable();      // for building FStructView selection keys only
bool HasBakeFrameRange() const; int32 GetBakeStartFrame() const; int32 GetBakeEndFrame() const; // bake.start_frame / end_frame
const FTheatreGenAnimPrediction& GetPrediction() const;
FString GetDisplayName() const;      // TakeName as string ("" when unset)
FString GetSlotName() const;         // last component of the character prim path
FVector GetCharacterLocation() const; float GetCharacterYawDegrees() const;
bool IsBakeable() const;             // view "bakeable" (>= 2 marks)
```
Free functions (namespace `TheatreGenAnim`, THEATRE_API):
```cpp
/** PF4: pointer match of View's memory against each live take's &BarSection, then SectionId == TakeGuid. Never dereferences a non-matching view. */
UTheatreGenAnimTake* FindTakeBySectionView(const UTheatreShots* Shot, const FStructView& View);
UTheatreGenAnimTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath);   // export of the existing static
```
Base overrides: `GetNumSections()` → 1; `GetSection(0)` / `GetSectionMutable(0)` → `F(Const)StructView(FTheatreGenAnimSection::StaticStruct(), (uint8*)&BarSection)`;
`ForEachSection` → `Fn(BarSection)`; `GetTakeLength()` → `EndFrame - StartFrame`; `AddSection` stays `INDEX_NONE`; `RemoveSection` no-op.
Bar fill at the end of `ApplyFullView` AND `ApplyPartialView`: `SectionId = TakeGuid`; `Name = "<display or GenAnimTake> · <slot>"`;
range = bake record when present; else prediction `[ShotStart, ShotStart + ceil(TotalSeconds * fps)]` with bRangeIsPredicted;
else `[ShotStart, ShotStart + fps]` predicted (1 s stub). Shot start comes from `TakeShotStartFrame`, or from
`GetParentShot()->ShotStartFrame` in the partial view (where the view carries none). `SectionLength = (EndFrame - StartFrame) / fps`.
Prediction inputs: marks → `TheatreGenAnimSolver::FMarkInput` (`TravelSeconds = bHasTravelSeconds ? v : -1`), pathed points =
the mark locations, `MarkWaypointIndex` = identity, `InMaxWalkableRadiusCm` empty; params: `StartYawDeg = CharacterYawDegrees`,
`TurnRateDegS` = the simulation proxy CDO driver's `StandingTurnRateDegS` (resolve the class exactly as the fingerprint does,
`TheatreGenAnimBaker.cpp:456-460`; 120 if none), gait table from `UTheatreNavDriverComponent::GetMeasuredGaitRow/GetGaitBandEdgesCmS`
(copy the 12 lines at `TheatreGenAnimSolveWorld.cpp:196-209` with a source comment), `CornerSettings = TheatreNavCornerRounding::ReadSettings()`.
Pure, CVar-reading only through `ReadSettings`; no navmesh; never an input to anything authored.

### 3.4 Baker accessors (W-CORE) — `TheatreGenAnimBaker.h`
```cpp
float GetActiveFraction() const;          // last OnBakeProgress fraction; -1 when idle
FText GetActivePhase() const;             // last OnBakeProgress phase; empty when idle
double GetActiveElapsedWallSeconds() const;
double GetActiveSimSeconds() const;       // run 0 simulated seconds so far (Step * Dt)
double GetActivePredictedSeconds() const; // R.PredictedSeconds once solved, else 0
bool GetActiveDrivenPolyline(TArray<FVector>& OutPoints) const;  // Sims[0].Solve.Solved.DrivenPoints once solved
```
Store the fraction/phase inside every `OnBakeProgress.Broadcast` site (a small `Broadcast` wrapper). All game thread.

### 3.5 Settings (W-CORE) — `TheatreGenAnimSettings.h`
```cpp
UCLASS(Config=Theatre, DefaultConfig, DisplayName="Theatre GenAnim & Navigation")
class THEATRE_API UTheatreGenAnimSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	static const UTheatreGenAnimSettings& Get();                 // CDO
	virtual FName GetCategoryName() const override final { return TEXT("Theatre"); }
	/** Push every CPF_Config property carrying meta=(ConsoleVariable=...) via ExportValuesToConsoleVariables (ECVF_SetByProjectSetting).
	 *  Returns the number of CVars not found. Logs one line per property: name, value pushed, and whether a higher-priority
	 *  set kept its own value (source=override). */
	int32 ApplyToConsoleVariables();
	float GetEffectiveProximityWarnCm() const;   // ProximityWarnCm >= 0 ? it : 2 * Theatre.Nav.AgentRadiusCm (effective CVar value)
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override; // Super + ExportValuesToConsoleVariables(Event.Property); warn if overridden
#endif
	// properties: section 7.1 table. Card (not CVar-backed):
	UPROPERTY(EditAnywhere, Config, Category="Card") float ProximityWarnCm = -1.f;
	UPROPERTY(EditAnywhere, Config, Category="Card") bool bShowOtherTakesByDefault = true;
};
```
Module startup (`Theatre.cpp` StartupModule): `GetMutableDefault<UTheatreGenAnimSettings>()->ApplyToConsoleVariables();`.

---

## 4. The card (W-UI) — `STheatreGenAnimCard`

### 4.1 Lifecycle
`UTheatreGenAnimEditorSubsystem` (Initialize: `Collection.InitializeDependency<UTheatreTimeline>()`, as
`TheatreWaypointEditorSubsystem.cpp:192`) binds `UTheatreTimeline::OnSectionSelectionChanged`, `OnShotLoaded` (rebind the
current shot's `OnGenAnimTakesChanged`), the baker's `OnBakeProgress/OnBakeFinished`,
`FCoreUObjectDelegates::OnObjectPropertyChanged` (shell handle commit) and `USelection::SelectionChangedEvent` (selected mark).
Selection → PF18 → PF4 resolve → mount the card via `ITheatreViewportService::AddViewportOverlay` (pattern:
`TheatreWaypointEditorSubsystem.cpp:684-732`). No GenAnim section selected → unmount, destroy handles, keep templated drawing.
A small close button calls `Timeline->ClearSectionSelection()`.

### 4.2 Widget tree (mock `Main/Baking/Baked.dc.html`: width 470, bg `#101119`, border `#262838`, radius 10, padding 12/14, gap 10, shadow)
```
SBox (overlay root, SelfHitTestInvisible, HAlign_Right, VAlign_Bottom, Padding_Lambda = section 4.9)
 └ card SBorder
    ├ Header row: "Gen Anim Take" (16 bold #F2F3F7) · "<slot> · Manny" (12 #9AA1B0, fill) · [display name inline-editable]
    │             · STATE BADGE · [secondary chips] · [x]
    ├ Tool row (hidden while baking): [Add Marks] (flex, toggle) [Delete selected mark] (36 px, trash)
    ├ Grid (opacity .45 + disabled while baking): cols 10 | 18 | 46 | 58 | 74 | 50 | 78 | fill, col gap 6, row gap 6
    │   group headers: "GETTING HERE" over Travel+Gait, "AT THIS MARK" over Hold+Turn (9 px, #B9A2FA, underline #3A3D52)
    │   column heads: (drag) # KIND TRAVEL GAIT HOLD TURN ARRIVES(right)
    │   one row per mark (4.3)
    ├ Footer: summary line + warnings list (4.7)
    ├ Progress block (only while baking): "Baking <slot> · <sim> / <pred>s sim"  |  "<x>× realtime · ~<n>s left", 6 px bar
    └ Primary button (36 px): state-driven (4.6)
```
Travel header tooltip (D15, verbatim): "Time to get here from the previous mark, counted from when it sets off. Blank = natural pace for the gait."

### 4.3 Mark row
| Cell | START (index 0) | other marks |
|---|---|---|
| drag handle | none (START is fixed) | 6-dot grip; drag-to-reorder |
| # | index | index (bold when selected) |
| Kind badge | START: text #C9CDD6, 1 px border #4A4D60 | PASS: text #B9A2FA, border #8B5CF6. STOP / GOAL: filled #8B5CF6, text #101119 |
| Travel | "—" (not editable; nothing travels into START) | numeric seconds, placeholder "auto"; blank = natural pace |
| Gait | "—" | combo: Auto (\<g\>) / Walk / Run / Sprint |
| Hold | numeric seconds, placeholder "0.0" | same |
| Turn | numeric degrees, "—" = 0 | same |
| Arrives | see 4.5 | see 4.5 |
Kind is derived and displayed, never chosen (doc 53 §7: START index 0; GOAL last; STOP interior with hold > 0 or turn != 0;
PASS otherwise) - read `FTheatreGenAnimMark::Kind`. Selected mark = white 1 px borders on its fields; selecting a row
selects its handle and vice versa.

### 4.4 Field commit semantics (one dispatch per committed edit, never per mouse-move)
- Text/number fields commit on Enter or focus loss, only if the parsed value differs from the projection. Esc reverts.
- Spin-drag (if a spin box is used) commits once on release (`OnValueCommitted`), never on `OnValueChanged`.
- Travel blank → `bClearTravel = true` (`clear_travel=True`); `<= 0` rejected in the field (red border + tooltip), no dispatch.
- Hold: `>= 0`. Turn: clamp display to [-180, 180]; out of range rejected. Accepts "90", "90°", "-90".
- Gait combo commits on selection. Labels: "Auto (Walk)" when Travel is blank (D16(2): blank = walk); when Travel is set,
  "Auto (\<gait\>)" from `GetPrediction().LegGaitIndex[i]`, or "Auto" when the prediction is invalid.
- Display name commits on Enter/focus loss via `Edit::SetDisplayName`.
- Every commit calls exactly one `TheatreGenAnim::Edit::*`; the card never calls Python directly.
- While `Edit::NumPending() > 0` show a subtle "saving…" in the header; fields stay enabled.

### 4.5 Arrives column
- FRESH / SOLVER_DRIFT (and STALE with a bake - shown dimmed with "old"): `BakeArriveSeconds` as `%.2fs`; when
  `Leave - Arrive > half a frame`, a second line "leaves %.2fs" (10 px #8A91A0). Mock: "0.00s / leaves 3.00s".
- A bake warning that begins `mark <name>:` puts an amber triangle before that row's time; the tooltip lists those warnings.
- NEVER_BAKED / STALE (no usable bake): "— dirty" (#9AA1B0); footer "N marks · arrival times appear after the next solve".
- GOAL row, when `bHasPredictedBake`: tooltip and footer line "GOAL arrived 13.11s (predicted 13.16s, −1.1 frames)".

### 4.6 State → header badge, primary button, editability
| State (§8.4 order) | Badge | Primary button | Edits |
|---|---|---|---|
| Orphaned / Shadowed / Unknown | ORPHANED / SHADOWED / UNKNOWN STATE (red #FF6B6B) + `GetReasons()` in footer | disabled | all disabled |
| Unreferenced | UNREFERENCED (grey) + "reconciling…" | disabled | disabled |
| NeverBaked | NOT BAKED (amber #F2B84B, text #101119) | "Bake & Play" (violet #8B5CF6, red record dot) - disabled unless `IsBakeable()` | enabled |
| MissingCache | CACHE MISSING (red) | "Bake & Play" | enabled |
| Stale | DIRTY (amber) | "Bake & Play" | enabled |
| SolverDrift | BAKED (green #5FD39A, text #0E2A1C) + chip "SOLVER CHANGED" (amber outline; tooltip "baked with different solver settings or code; still plays; re-bake to update", D16(6)) | "Play" + secondary "Re-bake" | enabled |
| Fresh | BAKED (green) | "Play" | enabled |
| baking (this take) | BAKING (violet, white) | "Cancel bake" (neutral #1A1B27, square icon) | locked (4.8) |
Extra chips: `IsLayoutVersionMismatch()` → "BAKED IN \<bake layout version\>" (grey; tooltip D19 "baked in another layout version");
FRESH but `!IsTakeActive()` → "NOT ACTIVE".
Button actions: "Bake & Play" / "Re-bake" → `Baker->StartBake(TakePath, {bVerifyAfterActivate=false}, Err)` (refusal → footer error); on
`OnBakeFinished(bSuccess && bActivated)` for this take → `Timeline->SetCurrentTime(ShotStartFrame)` then `Timeline->Play()`.
"Play" → if not active, `TheatreGenAnim::ActivateTake` first; then set time + Play. "Cancel bake" → `Baker->CancelBake()`.
Scrubbing a dirty take does nothing special (D15): the old cache keeps playing (D16(4)).

### 4.7 Footer / warnings list (amber #F2B84B, 11 px)
Order: (1) state reasons for hard states; (2) bake warnings (`GetBakeWarnings()`), verbatim; (3) predicted warnings
(`GetPrediction().Warnings`) only when not FRESH; (4) D10 proximity lines (section 9). Summary line: baked →
"N marks · \<total\>s · baked \<frames\> frames @ \<fps\> fps"; dirty → "N marks · arrival times appear after the next solve".

### 4.8 Lock during bake
From a successful `StartBake` (or the first `OnBakeProgress` for any take) until `OnBakeFinished`: grid disabled at .45 opacity,
tool row hidden, handles hidden and non-selectable, placement disarmed. `Edit::IsLocked()` independently refuses every
write (so console/agent-triggered card paths cannot slip through). Progress text from the baker accessors (3.4):
`sim / pred`, realtime factor `sim / wall`, ETA `(pred - sim) / (sim / wall)`.

### 4.9 Docking (PF15) — mirrors `P/Source/TheatreEditor/Private/TheatreEditor.cpp:1225-1299`
The Media Panel (transport) lives in the bottom-left stack whose bottom offset is `DockEdgeChromeExtent(Bottom) + Gap` when
the Timeline dock panel is open, else 0 with a Timeline drawer tab (height `STheatreMediaPanel::PanelHeight / 2`, gap above
it) below the Media Panel (`TheatreEditor.cpp:1161, 1239-1253, 1277-1299`). So the card's bottom padding is:
```
Gap = VS->GetDockChromeGap() > 0 ? that : 16      // TheatreEditor.cpp:156-167
Bottom = VS->IsDockPanelOpen("TheatreTimeline") ? VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom) + Gap
                                                : STheatreMediaPanel::PanelHeight * 0.5f + Gap
Right  = 12
```
Read per layout pass (Padding_Lambda), never cached. Mark the lambda with a comment naming the mirrored lines; if the stack
layout changes, this breaks visibly (misaligned), not silently.

### 4.10 Add Marks, delete, reorder
- **Add Marks** toggles placement (copy-adapt `FTheatreWaypointPlacementInput`, `TheatreWaypointEditorSubsystem.cpp:37-179`,
  registered through `UTheatreInputSubsystem`): each left click over the bare viewport (`IsCursorOverViewport` by deepest
  widget type `SViewport`) → `ResolveWorldLocation` (shell `GetDropWorldLocation`, else `SLevelViewport` trace) →
  `Edit::AddMark` (APPENDS; the new mark is GOAL, the old GOAL becomes interior - `PY/animlib/add_gen_anim_mark.py:10`). Esc
  or the button disarms. The button shows pressed + "Placing… (Esc)".
- **Delete** removes the selected mark via `Edit::RemoveMark`; disabled for START and when nothing is selected.
- **Reorder**: drag a row's grip; drop computes the new full order with START still first → ONE `Edit::ReorderMarks`.
  Dropping above START is refused (drop indicator hidden). No dispatch while dragging.

---

## 5. Timeline take bar (W-TL)

### 5.1 Row source
- `STimelineOutliner` gains `TMap<FName, TSharedRef<TArray<TObjectPtr<UTheatreTakeBase>>>> MergedTakes;` and `void RebuildMergedTakes();`.
  Per prim: copy of `*Shot->FindTakesForPrim(Prim)` (if non-null) followed by that prim's GenAnimTakes sorted by display name then GUID.
  `CreateTakeRowWidgets` uses `ListItemsSource(&MergedTakes.FindOrAdd(Prim, MakeShared<...>()).Get())` (the TSharedRef keeps the
  array address stable across map growth). Fixes F-10.
- Construct: `Shot->OnGenAnimTakesChanged.AddRaw(this, &STimelineOutliner::OnGenAnimTakesChanged)`; destructor `RemoveAll(this)`
  alongside the existing ones (`STimelineOutliner.cpp:60-63, 122-127`). Both `OnTakesMapUpdated` and `OnGenAnimTakesChanged`
  → `RebuildMergedTakes()` then `RebuildList()` on every `Take_Lists` entry. Additionally on `OnGenAnimTakesChanged`: if any
  selected section is a GenAnim-typed view whose take no longer resolves (`FindTakeBySectionView` null while
  `View.GetScriptStruct() == FTheatreGenAnimSection::StaticStruct()`), call `Timeline->ClearSectionSelection()`.
- `BuildPrimList` (`:718-797`): the row set is `ShotPrims` ∪ {character paths of `Shot->GenAnimTakes` not in `ShotPrims`}
  (display only; never written to `ShotPrims`).
- `OnAddTake` non-camera branch (`:264-289`): add entry "GenAnim (marks)" → `TheatreGenAnim::Edit::CreateTake(Shot, Prim, "", OnDone)`;
  OnDone success → `FindTakeByPath` → `Timeline->ClearSectionSelection(); Timeline->OnSectionSelected(FStructView(FTheatreGenAnimSection::StaticStruct(), (uint8*)&Take->GetBarSectionMutable()))`
  (opens the card). Failure (e.g. not a Manny) → log Error + toast if available.

### 5.2 `STimelineGenAnimSection : STrackAreaWidget` (new)
- `Construct(const FArguments&, UTheatreGenAnimTake* Take)`: holds `TWeakObjectPtr<UTheatreGenAnimTake>` and the `FStructView`
  typed `FTheatreGenAnimSection::StaticStruct()` over `&Take->GetBarSectionMutable()`. `Clipping = ClipToBounds`.
- `GetStartFrame()/GetEndFrame()` read the struct's `StartFrame/EndFrame` directly (not `SectionLength * fps`, which floors,
  `STimelineSection.cpp:80-84`). Invalid weak take → 0.
- `SetStartFrame` → no-op (dragging is disabled in `STrackAreaWidget.cpp:71-100`; a GenAnim bar must never move).
- `OnPreviewMouseButtonDown`: LMB → `TSS->OnSectionSelected(View)`; then `STrackAreaWidget::OnPreviewMouseButtonDown`.
- `IsSelected()` = `TSS->GetSelectedSections().Contains(View)`.
- Baking = `Baker->IsBaking() && Baker->GetActiveTakePath() == Take->GetTakePath()`; fraction = `Baker->GetActiveFraction()`,
  read at paint (PF2b).
- Paint (from the mock; map to `FTheatreAppStyle` tokens where they exist):

| State | Fill | Border | Label + badge |
|---|---|---|---|
| Fresh | selected `#8B5CF6`; unselected `rgba(139,92,246,.55)` | selected 1 px white; else `rgba(139,92,246,.9)` | "\<Name\>" 11 px 500 + "baked · \<N\>f" 10 px `#EDE7FF`; append " · not active" when !bActive |
| SolverDrift | as Fresh | as Fresh | + "SOLVER CHANGED" amber outline chip |
| Stale | 135° hatch, 6 px bands `rgba(139,92,246,.35)` / `.12` | white 1 px if selected | "STALE" (`#F2B84B` bg, `#101119` 10 px bold) |
| NeverBaked | hatch at half alpha | dashed if bRangeIsPredicted | "NOT BAKED · predicted" grey chip |
| MissingCache | hatch | red 1 px | "CACHE MISSING" red chip |
| baking | hatch + solid `#8B5CF6` from 0 to Fraction of the width | white 1 px | "BAKING n%" (white bg, dark text), n = round(Fraction*100) |
| Shadowed / Orphaned / Unknown | none | red 1 px | state name, red |
| Unreferenced | grey `#4A4D60` | grey | "UNREFERENCED" |
Hatching: `FSlateDrawElement::MakeLines` diagonals clipped to the bar (no new brush asset needed).

### 5.3 Guarded actions (every path that could route a GenAnim take into the shot uasset)
| Site | Today | Phase F |
|---|---|---|
| `SOutlinerTakeRow::Construct` `STakeRow.cpp:134-213` | label "Take"; `ForEachSection` builds `STimelineSection` with a BASE-typed view (`Section.StaticStruct()` is static, `:209`) | `Cast<UTheatreGenAnimTake>` → label `"<display or GenAnimTake>"`; add ONE `STimelineGenAnimSection`; collapse the Add Section (+) button; generic path unchanged for other takes |
| `SOutlinerTakeRow::DeleteTake` `STakeRow.cpp:230-236` → `UTheatreShots::RemoveTake` (`TheatreShots.cpp:256-284`: `Modify`, `RemoveAnimationPayload`, `SaveShot`, hand-off `ActivateTakeForPrim`) | would force-save the shot | GenAnim → `FMessageDialog` Yes/No ("Delete GenAnimTake '\<name\>'? Its marks are deleted; bake caches stay on disk; if it is the active take its animation is unloaded and the layout is saved. This cannot be undone.") → `Edit::DeleteTake`; `OnTakeDeleted` only on success |
| `SOutlinerTakeRow::ActivateTake` `STakeRow.cpp:251-258` → `ActivateTakeForPrim` (`TheatreShots.cpp:294-305`, `SaveShot`) | would call `SetTakeActiveState(true)` (a warning no-op on GenAnim, `TheatreGenAnimTake.cpp:138-154`) and SAVE the shot | GenAnim → `TheatreGenAnim::ActivateTake(Shot, TakePath, Err)`; error logged. Clicking an already-active GenAnim take: no-op |
| `SOutlinerTakeRow::AddSection` `STakeRow.cpp:260-270` | `GetSectionMutable(AddSection())` = `GetSectionMutable(INDEX_NONE)` | GenAnim → return Handled, nothing (button collapsed anyway) |
| `STimelineOutliner::CreateTakeOfType` `STimelineOutliner.cpp:306-313` → `AddTakeForPrim` | n/a | never offered for GenAnim (the menu entry calls `Edit::CreateTake`) |
| `STrackAreaWidget` drag `STrackAreaWidget.cpp:71-100` → `SetStartFrame` | commented out | GenAnim widget's `SetStartFrame` is a no-op regardless |
| `STheatreTimeline::MakeTakesSheetContent` (camera console dropdown) → `CreateTakeRowWidgets` | cameras only | GenAnim takes are characters; no camera prim can list one. No change |
| `SCameraConsoleTimelineBar.cpp:516, 544` (`ActivateTakeForPrim`, `RemoveTake`) | camera takes from its own list | does not use the merged arrays; no change |
Also: `DispatchEvaluations` / `GetActiveTakeForPrim` only walk `ActorTakes` (fine: GenAnim plays from USD; `Evaluate` is empty).

---

## 6. Undo (W-CORE; PF6, PF7)

### 6.1 Protocol — section 3.2.
### 6.2 Transactor finding — F-1/F-2. Consequences: (a) the edits arc authored by `CreateTake` is never in the undo buffer;
(b) GenAnim writes must be kept out of open transactions, which the queue guarantees; (c) the transactor also ignores our
restores because they run with no transaction and not during `GIsTransacting` (its `Update` early-outs while undoing/redoing,
`USDTransactor.cpp:1165-1174`).
### 6.3 Redo — `FCommandChange::Apply` → restore(After, expected=Before). Symmetric; no separate code path.
### 6.4 External edits between (agent `/exec`, console `Theatre.GenAnim.Take.SetMark`, another card instance)
Sequence T1 (S0→S1), agent (S1→A), T2 (A→S2): undo T2 = restore(A, expected S2) ✓; undo T1 = restore(S0, expected S1) but live
is A → REFUSED, logged; USD unchanged. You cannot undo past an external edit, and nothing external is ever clobbered.
Console `Take.*` commands stay direct (not undoable, not queued) - they are external edits by definition.
### 6.5 Lifetime — `HasExpired` (3.2) makes steps for an unloaded shot or a deleted take inert; returning to the shot revives
them, still guarded by `expected_current`. Undo pressed during a bake: the restore is refused by `IsLocked()` and logged.
### 6.6 Lead test sequence (use Ctrl+Z / Ctrl+Y, or the shell toolbar Undo/Redo, `STheatreViewportToolbar.cpp:140, 152`)
1. Select hero1_1's bar → card. Drag m002, release. Log: exactly one `set_gen_anim_mark` dispatch; transaction "GenAnim: Move mark (hero1_1)"; card DIRTY, bar STALE.
2. Undo → log `restore ... changed=True`; card BAKED/FRESH again (the hash matches the recorded bake); handle back at the old spot.
3. Redo → DIRTY, handle moved. Undo → FRESH.
4. Set m002 Hold 1.0 (Enter) → DIRTY. Console: `Theatre.GenAnim.Take.SetMark <take> m003 hold=2`. Undo → log "GenAnim undo refused ... changed since"; m002 hold stays 1.0, m003 hold 2.
5. Add Take menu → "GenAnim (marks)" on hero2_1 → card opens. Undo immediately → NOTHING happens to the new take; `Theatre.GenAnim.Take.List` shows it, not UNREFERENCED (PF7).
6. Exit and re-enter sh001; Undo → either skipped (expired) or refused by `expected_current`; never a silent change.
7. Start Bake & Play; press Undo during the bake → log "refused: bake running"; the bake completes normally.

---

## 7. Persistent solver settings (W-CORE; PF8, PF9)

### 7.1 Migrated parameters (setting default = the value genAnim_ab484029 was baked with; C++ CVar defaults UNCHANGED)
| Setting (Category) | CVar | Declared at | CVar default | Setting default |
|---|---|---|---|---|
| AgentRadiusCm (Agent) | Theatre.Nav.AgentRadiusCm | `TheatreNavHarness.cpp:45-48` | 0 (unset) | **34** |
| AgentHeightCm | Theatre.Nav.AgentHeightCm | `:50-53` | 0 (unset) | **180** |
| AgentMaxClimbCm | Theatre.Nav.AgentMaxClimbCm | `:55-58` | -1 (unset) | **35** |
| AgentMaxSlopeDeg | Theatre.Nav.AgentMaxSlopeDeg | `:60-63` | -1 (unset) | **44** |
| XYMarginCm (Navmesh) | Theatre.Nav.XYMarginCm | `:67` | 500 | 500 |
| ZBelowCm / ZAboveCm | Theatre.Nav.ZBelowCm / ZAboveCm | `:72, :77` | 500 / 500 | 500 / 500 |
| ObbFallbackMaxExtentCm | Theatre.Nav.ObbFallbackMaxExtentCm | `:82` | 500 | 500 |
| CellSizeCm / CellHeightCm | Theatre.Nav.CellSizeCm / CellHeightCm | `:88, :94` | 10 / 5 | 10 / 5 |
| SurfaceFuseToleranceCm | Theatre.Nav.SurfaceFuseToleranceCm | `:101` | -1 (derive) | -1 |
| bCoincidentSurfaceMerge | Theatre.Nav.CoincidentSurfaceMerge (int) | `:110` | 1 | true |
| bMarkAnchoredPruning | Theatre.Nav.MarkAnchoredPruning (int) | `:116` | 1 | true |
| bMedianFilterWalkableArea | Theatre.Nav.MedianFilterWalkableArea (int) | `:124` | 1 | true |
| SnapExtentXYCm / SnapExtentZCm | Theatre.Nav.SnapExtentXYCm / ZCm | `:156, :164` | -1 / -1 (derive) | -1 / -1 |
| bIncludeCharacters | Theatre.Nav.IncludeCharacters (int) | `:171` | 0 | false |
| bCornerRound (Corner) | Theatre.Nav.Corner.Round (int) | `TheatreNavCornerRounding.cpp:7` | 1 | true |
| CornerMinRadiusCm | Theatre.Nav.Corner.MinRadiusCm | `:12` | 50 | 50 |
| CornerLatAccelCmS2 | Theatre.Nav.Corner.LatAccelCmS2 | `TheatreNavDriverComponent.cpp:90` | 600 | 600 |
| bCornerSlowdown | Theatre.Nav.Corner.Enable (int) | `:73` | 1 | true |
| CornerMinAngleDeg | Theatre.Nav.Corner.MinAngleDeg | `:78` | 20 | 20 |
| CornerSpeedScale | Theatre.Nav.Corner.SpeedScale | `:82` | 1 | 1 |
| GaitStyle (Gait, int 0..1) | Theatre.Nav.Gait.Style (int) | `:50` | 0 | 0 |
| GaitRunFromCmS / GaitSprintFromCmS | Theatre.Nav.Gait.RunFromCmS / SprintFromCmS | `:56, :61` | -1 / -1 | -1 / -1 |
| GroundProbeUpCm / GroundProbeDownCm (Ground) | Theatre.Nav.GroundProbeUpCm / DownCm | `:125, :131` | -1 / -1 | -1 / -1 |
| GroundSnapDownRateCmS | Theatre.Nav.GroundSnapDownRateCmS | `:141` | 900 | 900 |
Property type must match the CVar type (float ↔ float; bool/int32 ↔ int32), because `ExportValuesToConsoleVariables` dispatches on
the property type (`DeveloperSettings.cpp:148-178`). Each property: `UPROPERTY(EditAnywhere, Config, Category=..., meta=(ConsoleVariable="<CVar>"))`
and a tooltip naming the CVar and its sentinel meaning.

**Not migrated (stay console-only, unchanged):** `Theatre.Nav.DriverSpeedCmS`, `DriverAccelCmS2`, `DriverDecelCmS2` (session
overrides; Speed/Accel and `Group.MarkApproachDecelCmS2` are refused at bake start, `TheatreGenAnimBaker.cpp:725`), the group
drive's formation / comfort / waypoint-hygiene CVars (`TheatreNavGroup.cpp`, `Theatre.Nav.Comfort*`, `MinWaypoint*`,
`MaxTurnAfterDropDeg`), `MaxHopDistanceCm` (harness FR3), and every Trace/Draw/Debug/Dump/Log switch. Their C++ defaults already
equal the recorded values, so a restart cannot make them drift.

"UE biped defaults" label check: the harness's own help text gives BaseEngine's biped height as **144**
(`TheatreNavHarness.cpp:211-215`), not 180. 180 is kept because it is the value the lead typed for the verified bake and the
value in its fingerprint; changing it to 144 would itself be a real config change (SOLVER_DRIFT) and changes Recast's
walkable height. Flagged, not changed.

### 7.2 Override semantics
Settings push at `ECVF_SetByProjectSetting`. Anything typed in the console (`ECVF_SetByConsole`), `-ExecCmds`, or an ini
`[ConsoleVariables]` entry is higher priority and wins for the session - that is the "explicit session override". Difference
from the orchestrator's OP5 wording (">= 0 overrides"): typing a sentinel (`Theatre.Nav.AgentRadiusCm 0`) now means UNSET and the
solve refuses (the refuse-don't-default contract of `FTheatreNavAgentParams` is intact), instead of meaning "use the setting".
To drop an override: restart, or `Theatre.GenAnim.Settings.Reapply` (sets every migrated CVar to its setting value at
`ECVF_SetByConsole`, logged). A settings edit made while a CVar is overridden logs
`Warning "<CVar> is overridden this session (<source>); the new setting applies after restart or Theatre.GenAnim.Settings.Reapply"`.
`Theatre.GenAnim.Settings.Dump` prints each migrated CVar: effective `GetString()`, setting value, `source=setting|default|override(<SetBy>)`
(from `GetFlags() & ECVF_SetByMask`). The baker prints the same dump at bake start. `source=` appears in LOGS only, never in the fingerprint.

### 7.3 Behaviour changes
- GenAnim bakes: no agent CVars need typing; bakes read the settings. Fingerprint unchanged → genAnim_ab484029 reads FRESH after restart.
- `Theatre.NavProbe`, `Theatre.NavGroupDrive`, the harness and the bake spikes read the SAME CVars, so they also stop refusing
  without typed agent dimensions and get 34/180/35/44. This reverses ADR 33 D3's "unset means refuse" for those dev tools by
  consequence (a checked-in project setting is a configured value, not an invented literal, in the harness's own terms,
  `TheatreNavHarness.cpp:37-40`). Command blocks that type the values still work and now read as `source=override` in the dump.
- Settings live in the project's `Config/DefaultTheatre.ini` (project-shared). Nothing is written until someone edits the page.

### 7.4 Fingerprint preservation argument
`ComputeSolverFingerprint` is not edited. After restart the migrated CVars hold 34.0f/180.0f/35.0f/44.0f set by the push;
`GetString()` prints `%g` → "34", "180", "35", "44", identical to the recorded lines; all other CVars sit at C++ defaults identical
to the recorded lines (checked line-by-line against `...hero1_1_genanim.usda:17`). Code version, engine version string,
compiled gait table, proxy class/mesh/ABP and driver CDO tunables are untouched by Phase F (PF9). Exact preservation holds; no
re-bake needed. If any of those assumptions breaks (e.g. an implementer adds a `Theatre.GenAnim.*` variable), the F-gate check 1
shows SOLVER_DRIFT and the fix is to remove the variable, not to re-bake.

---

## 8. Cache-version prune (W-PY handler, W-CORE console)

`animlib.prune_gen_anim_caches(stage_path, shot, slot=None, dry_run=True) -> dict`
1. Refuse if `stage_path` or the resolved shot dir has a path part equal to `sq01` or starting `sq01_` (same rule as the baker's
   `TouchesSq01`, `TheatreGenAnimBaker.cpp:142-154`). `resolve_shot` as every handler.
2. Candidate folders: for each slot dir under `{shot}/takes/` (or only `slot`), every `genanim_<8hex>/genanim_<8hex>_v\d{3,}/`
   directory - including those of DELETED takes (their caches are kept by `delete_gen_anim_take`).
3. Scanned files (union; each opened for reading with `Sdf.Layer.FindOrOpen`; if `Sdf.Layer.Find(path)` returns a live layer,
   scan BOTH the in-memory layer and a fresh read of the disk file via `Sdf.Layer.OpenAsAnonymous(path)`; never `Reload`):
   the slot's genanim file (every take's `bake:cache`); every `{shot}/lay/layout/*/*_lay_*.usda` and its `_edits` sublayer
   (every layout version, not only the current); `{shot}/clip/{seq}_{shot}_clip.usda` if present.
4. In each scanned layer collect every asset path: reference and payload list items (explicit/added/prepended/appended/deleted -
   conservative), sublayer paths, asset-valued attribute defaults and time samples, and `clips` metadata asset paths; resolve each with
   `Sdf.ComputeAssetPathRelativeToLayer`. A folder is REFERENCED if any resolved path lies inside it (`same_file` on the parent).
5. Per folder `action`: `keep:referenced` (list `referenced_by`) → `keep:latest` (highest version of that take dir, F-4) →
   `keep:open` (a file inside it is open as an Sdf layer in this process, e.g. a ghost trajectory read it) →
   `refuse:unexpected-content` (anything other than `.usd/.usda/.usdc` files and `<stem>.<random>` orphaned save temp files,
   `_gen_anim.py:45-50`) → `delete` (dry run) / `deleted` / `error:<msg>`. Empty folders (a reservation whose write was refused) are
   prunable unless latest.
6. Delete: `shutil.rmtree` only after asserting the realpath is a direct child of `{shot}/takes/{slot}/genanim_<8hex>/` and the
   name matches the take's prefix. Never touches genanim files, lay layers or anything outside those folders.
7. Return `{"stage_path", "shot", "dry_run", "scanned": [{"path", "source": "disk"|"memory+disk", "dirty": bool}],
   "versions": [{"path", "slot", "take_hex", "take_path": str|None, "version": int, "referenced_by": [{"file", "kind"}], "action"}],
   "deleted": int, "kept": int}`. `kind` ∈ `bake:cache | payload | reference | sublayer | asset-attr | clips`.
Expected on sq02/sh001/hero1_1 today: `_v001` (empty) delete, `_v002` delete, `_v003` keep:referenced (bake:cache, lay payload, clip asset-attr) + latest.

Console (W-CORE, `TheatreGenAnimConsole.cpp`): `Theatre.GenAnim.Prune [slot|*] [apply]` on the current shot; refuses while
`UTheatreGenAnimBaker::IsBaking()`; logs one line per version row plus a summary; `apply` absent = dry run. After an apply, `RefreshProjection`.

---

## 9. Proximity, path, ghosts (W-UI)

- `TheatreGenAnimTrajectoryCache`: `get_gen_anim_root_trajectory(frame_step=1)` per take, cached by (take GUID, `GetBakeCachePath()`);
  refetched only when the cache path changes; failures cached as "none" with the error (logged once).
- **Proximity (PF11):** when a card opens and on every `OnGenAnimTakesChanged` while open: if the carded take has a cache, compare
  it with each OTHER character's ACTIVE take that has a cache. Frames aligned by absolute frame number; outside a trajectory's
  range hold its first/last sample. Per frame, `d = FVector::Dist2D`. Threshold `T = Settings.GetEffectiveProximityWarnCm()`. Each
  contiguous run with `d < T` yields ONE line at its minimum:
  `"hero1_1 and hero2_1: centres 52.3 cm apart at 2.40 s (frame 1058) - capsules overlap by 15.7 cm (warn below 68 cm)"`
  (overlap = `T - d` only when T is derived from the radius; otherwise "below the 80 cm warning distance"). Shown in the card footer
  and drawn as a red line between the two ghost positions at that frame.
- **Path component** (`UTheatreGenAnimPathComponent`, copy-adapt `TheatreWaypointPathComponent` - own `FPrimitiveSceneProxy`,
  `SDPG_Foreground`, because the shell never runs component visualizers): draws polylines with style {solid, dashed, dim}, ground
  discs per mark (kind colours; selected white), and no hit proxies (templated marks are non-selectable, D15).
  Per PF12: FRESH/DRIFT solid violet trajectory; STALE/NEVER_BAKED/MISSING_CACHE marks only; baking = `GetActiveDrivenPolyline`;
  card closed = every ACTIVE take templated (grey `#C9CDD6`, dashed, alpha .7); ghosts (card open, "Show other takes" toggle,
  default `bShowOtherTakesByDefault`) = other characters' active takes dim.
- **Handles** (`ATheatreGenAnimMarkHandle`, copy-adapt `TheatreWaypointHandle.cpp`): 15 cm sphere, spawned only while the card is
  open, `SpawnParams.ObjectFlags = RF_Transient` (PF5), `bHideFromSceneOutliner`. Rebuild only when the ordered mark-name list
  changes; otherwise reposition from the projection after each refresh, except a handle mid-drag (stock editor: seen
  `PostEditMove(false)` without `true`). Commit = `Edit::SetMark(..., LocationUE = GetActorLocation())` once: stock editor
  `PostEditMove(bFinished=true)` only; shell `OnObjectPropertyChanged` for the handle or its component (drag end only,
  `TheatreWaypointEditorSubsystem.cpp:358-377`). The edit service defers it if the gizmo's transaction is still open (F-2).
  Never a stage transform write (doc 53 §4.1).
- **In-viewport labels** (mock `Baked.dc.html:46-49`, e.g. "6.00s · hold 1.0s · turn −90° → leaves 7.00s"): `UTextRenderComponent`
  on a transient label actor per mark, re-oriented each tick toward `ITheatreViewportService::GetViewTransform` (stock editor:
  `GCurrentLevelEditingViewportClient`). Optional: if unreadable in the shell, drop them (the card is authoritative).

---

## 10. Two-character check + GOAL arrival logging

Already logged: every mark's measured vs predicted arrive/leave in frames (`TheatreGenAnimBaker.cpp:1968-1970`) and a bake
warning when > 1 frame (`:1971-1975`). W-CORE adds: PF13 predicted times in `mark_results`, and after the loop one line
`GOALTIMING take=<path> measured=<a>s predicted=<p>s delta=<d> frames rest=<r>cm`. Both bakes so far arrived about 1 frame
early (−1.06 f); no hypothesis is adopted - log, compare across bakes, instrument before theorising.

W-CORE also adds `Theatre.GenAnim.ProbeRoot` (no args): for every ACTIVE GenAnimTake on the current shot, at the CURRENT timeline
frame, compare the stage actor's generated skeletal mesh component root bone world location with that take's
`get_gen_anim_root_trajectory` location at the same frame; log `PROBE <slot> frame <f> dist <cm> PASS|FAIL` (pass <= 1.0 cm).

Lead plan (sq02 sh001; hero1_1 = genAnim_ab484029 already FRESH; `<hex>` from `Theatre.GenAnim.Take.List`):
```
Theatre.GenAnim.Settings.Dump
Theatre.GenAnim.Take.List
```
1. In the card, create a GenAnimTake on hero2_1 (Add Take menu), Add Marks (3 clicks on the ground, not crossing hero1_1's path), Bake & Play.
2. Verify B with A present:
```
Theatre.GenAnim.Bake /world/sq02/takes/hero2_1/genAnim_<hex2> verify
```
   Expect `READBACK PASS`, `END OK ACTIVE`, and the importer naming a second anim asset (AS_Animation2 or similar) - note the name.
3. Re-bake A with verify while B is active:
```
Theatre.GenAnim.Bake /world/sq02/takes/hero1_1/genAnim_ab484029 verify
```
4. Scrub to frames 1050, 1150, 1250 (and one frame past the shorter take's end); at each run `Theatre.GenAnim.ProbeRoot` - expect PASS for both.
5. Restart the editor, re-enter sh001, `Theatre.GenAnim.Take.List` (both FRESH, both active) and repeat step 4.
Fail signatures: one character frozen/snapped while the other plays; ProbeRoot distance ≈ the other take's path; a verify FAIL after the other character's bake.

---

## 11. Compile risks and UNVERIFIED claims

Compile-risk hot spots (the lead's build decides):
- `FTheatreGenAnimSection` derives an API-less `FTheatreSectionBase` (`TheatreSection.h:13-40`) across a header boundary; needs `THEATRE_API` on the derived USTRUCT for `StaticStruct()` from TheatreTimeline/TheatreGenAnimEditor.
- `FStructView` over a member of a const take → use `GetBarSectionMutable()`; `FStructView` include `StructUtils/StructView.h`.
- `TMap<FName, TSharedRef<TArray<...>>>` `FindOrAdd` needs a value argument (`TSharedRef` has no default constructor).
- `GUndo->StoreUndo(UObject*, TUniquePtr<FChange>)` + `#include "Misc/Change.h"`; `FScopedTransaction` needs UnrealEd (Theatre already links it).
- `UDeveloperSettings::ExportValuesToConsoleVariables` is `WITH_EDITOR`-only and non-const (`DeveloperSettings.h:70-72`).
- `FActorSpawnParameters::ObjectFlags` assignment (not `|=`) to drop the default `RF_Transactional`.
- New module: `.uplugin` entry, Build.cs deps (UnrealEd, EditorSubsystem, Slate/SlateCore/InputCore, RenderCore, LevelEditor, Theatre,
  TheatreSlateStyle, TheatreTimeline, Json, USD set as `TheatreWaypointEditor.Build.cs:34-43` since Theatre public headers reach pxr).
- `UTextRenderComponent` (Engine) in the shell's render path.

UNVERIFIED (not run; each has a visible failure mode):
- U1 `FTransaction` applies a `FCommandChange` stored against an editor subsystem that lacks `RF_Transactional` (`StoreUndo` does not
  check flags, `EditorTransaction.cpp:745-756`; modeling tools rely on the same mechanism). If not, use a dedicated transient
  `UObject` with `RF_Transactional` as the change target.
- U2 Stock editor calls `PostEditMove(true)` while its "Move Actors" transaction is still open (handled either way by the deferral).
- U3 A gizmo drag of a non-transactional handle leaves either no undo entry or an empty one (cost at worst: one inert Ctrl+Z).
- U4 The settings CDO has loaded `DefaultTheatre.ini` by `FTheatreModule::StartupModule` (true for `UTheatreStageSettings::Get()` usage today).
- U5 No bake-path code reads the non-migrated group-drive CVars (they are in the fingerprint either way; their defaults equal the recorded values).
- U6 `get_gen_anim_root_trajectory` cost per 328-frame cache (cached per cache path; a slow first open is acceptable).
- U7 Ctrl+Z keyboard binding in Theatre.exe (the toolbar Undo/Redo buttons exist either way).
- U8 The transactor source reading of F-1/F-2 is from source only; test 6.6 step 5 confirms it.

---

## 12. Line endings (checked by counting `\r$` per file, 2026-09-26)

| File | EOL |
|---|---|
| `TheatreGenAnimTake.h/.cpp`, `TheatreGenAnimBaker.h/.cpp`, `TheatreStageSettings.h`, `TheatreGenAnimDispatch.*`, `TheatreGenAnimSolver.h`, `TheatreNavHarness.cpp` | LF |
| `Theatre.cpp`, `TheatreShots.h` | CRLF |
| TheatreTimeline: `STimelineOutliner.h/.cpp`, `STakeRow.h/.cpp`, `STimelineSection.h/.cpp`, `TheatreTimeline.Build.cs` | CRLF |
| every `TheatreWaypointEditor` file | CRLF |
| `Theatre.uplugin`, `Content/Python/scripts/theatre_tools.json` | CRLF |
| `.crew/RUN-STATE.md` | LF |
| theatre_py CRLF: `_gen_anim.py`, `create_gen_anim_take.py`, `remove_gen_anim_mark.py`, `delete_gen_anim_take.py`, `tests/test_gen_anim_take.py` | CRLF |
| theatre_py LF: `record_gen_anim_bake.py`, `set_/add_/reorder_gen_anim_*`, `new_gen_anim_cache_path.py`, `set_gen_anim_take_info.py`, all `querylib/*gen_anim*`, `stagelib/*gen_anim*`, `_gen_anim_hash.py` | LF |
New files: Theatre-module files LF (neighbours `Blocking/TheatreGenAnim*` and `TheatreStageSettings.h` are LF); TheatreTimeline and
TheatreGenAnimEditor files CRLF; new theatre_py handler modules LF; the new test file CRLF.

---

## 13. Build plan

F1-PY, F1-CORE, F1-TL, F1-UI run in parallel against sections 3-10. F2 integration (orchestrator): land W-PY first (section 2
"Landing order"), regenerate `theatre_tools.json`, cross-check every consumed symbol against section 3 signatures, line-ending
audit. F3: checkpoint + CLAUDE.md module table (add `TheatreWaypointEditor` - missing today - and `TheatreGenAnimEditor`) by
docs-writer. F-gate (lead): build; then in order - (1) restart, `Theatre.GenAnim.Settings.Dump` + `Take.List`: genAnim_ab484029
FRESH not SolverDrift, no CVars typed; (2) section 6.6; (3) card walk-through against the mock states; (4) timeline bar states
incl. BAKING n%; (5) `Theatre.GenAnim.Prune` dry run then `apply` on sq02/sh001 (expected result in section 8); (6) section 10.
