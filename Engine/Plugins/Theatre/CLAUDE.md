# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Building

Theatre is a UE5 editor plugin. Build it through the Unreal Build Tool from the engine root:

```bash
# Windows — rebuild the Theatre plugin (Editor target)
Engine/Build/BatchFiles/Build.bat UnrealEditor Win64 Development -Project="<path-to-.uproject>" -Plugin="Engine/Plugins/Theatre/Theatre.uplugin"
```

There is no standalone test runner. The plugin is editor-only (`Type: "Editor"`); all eight modules load at `PostEngineInit` (except `TheatreSlateStyle`, which loads at `Default`).

To test Python-side changes, use the console command registered by `FTheatreModule`:
```
Theatre.TheatreExecutePythonCmd <PythonCmd> <Args> <KeyArgs>
```
This lets you call into the dispatch path directly from the UE console without recompiling. You can also call `theatre_dispatch('<base64-payload>')` straight from the UE Python console.

## Module Overview

Ten C++ modules in `Source/`:

| Module | Purpose |
|---|---|
| `Theatre` | Core actors, components, USD helper statics, Python bridge |
| `TheatreEditor` | Editor UI, Slate widgets, toolbar/menu actions, agent chat panel |
| `TheatreAgentBridge` | Localhost HTTP server that forwards external-agent tool calls into `theatre_dispatch` |
| `TheatreUsdOutliner` | View-support for tree panels: `STheatreUsdOutlinerTreeView` template + `FTheatreVmTreeBinder` (batch→STreeView application) |
| `TheatreUsdOutlinerViewModels` | The VM store (`FTheatreUsdStageVm`): sole USD-notice listener, reconciler with stable uint64 node IDs, transaction-scoped batch delegate, shared selection channel, session/structural mutation routing. Public headers are pxr-free; consumers bind via RAII `FTheatreVmBinding`. Design: `.crew/design/02-architecture.md` |
| `TheatreAssetLibrary` | Asset browser UI, HTTP-based asset catalog |
| `TheatreTimeline` | Timeline/sequence editor UI |
| `TheatreSlateStyle` | Shared Slate styling/theming |
| `TheatreMeshTranslator` | USD mesh translator: eligibility gates (draw-mode, collision-mesh detection) via raw `pxr::` C++ API; pxr confined to `Private/`, RTTI-enabled like `TheatreUsdOutlinerViewModels` |
| `TheatreCameraConsole` | Live camera-operation console UI: Slate widgets, HUD overlay, prim-path camera resolution, `CameraSensorDB.json`-driven sensor data |

Dependency direction: `TheatreEditor` → `Theatre` → Unreal USD/Mover/VCam plugins. `TheatreAgentBridge` → `Theatre` + `PythonScriptPlugin` + `HTTPServer`.

## C++↔Python Bridge

All USD manipulation goes through a single dispatch path:

1. **C++ side** — `UTheatreStatics::TheatreExecutePythonCmd()` (`Source/Theatre/Public/TheatreStatics.h`) serializes a command + args to JSON, base64-encodes it, and calls the Python plugin.
2. **Python side** — `theatre_dispatch(b64_str)` in `Content/Python/scripts/theatre_dispatch.py` decodes and routes to a registered handler.

**Kwargs wiring fix.** `TheatreExecutePythonCmd` builds a `kwargs` JSON object from its `KeyArgs` map but, until this session, never attached it to the outgoing payload — every kwarg passed by the plugin's own C++ call sites was silently dropped and every handler ran on its declared defaults regardless of what C++ asked for. Now fixed: the object is attached whenever `KeyArgs` is non-empty; a call with no kwargs still emits a payload with no `"kwargs"` member at all, byte-identical to the old wire format. `TheatreAgentBridge` was never affected by this bug — it builds its own `{"cmd","args","kwargs"}` payload independently and forwards it verbatim.

### Adding a new command (auto-discovery — no manual registry)

Handlers are discovered automatically by `theatre_dispatch._build_index()`, which appends the `THEATRE_PY_API` environment variable to `sys.path` and walks the lib subpackages in `_LIBS = ("primlib", "animlib", "assetlib", "stagelib", "querylib")` inside the **external `theatre_py` repo** (see "Python Scripts" below — the libs do not live in this plugin). There is **no** `_REGISTRY` and no thin wrappers — that older pattern is gone.

1. Create `theatre_py/python/<lib>/<cmd_name>.py` in the appropriate subpackage of the `theatre_py` repo. The module **stem must match the public function name** (`add_camera.py` → `def add_camera(...)`); the dispatcher resolves `cmd → theatre_py.python.<lib>.<cmd>.<cmd>`. Modules/files starting with `_` are skipped.
2. Commands are callable bare (`add_camera`) or namespaced (`primlib.add_camera`). If the same stem exists in two libs, the bare name becomes ambiguous and the dispatcher raises — callers must use the `lib.cmd` form.
3. (Optional) Add a `static` method on `UTheatreStatics` that calls `TheatreExecutePythonCmd` with the new `cmd` string, if C++ needs to invoke it directly.

`_build_index()` is filesystem-only (`pkgutil.iter_modules`) — it does **not** execute module bodies. Module bodies are imported lazily on first dispatch. All `pxr` imports must still be lazy (inside the handler body), not at module level.

**Generated artifacts.** On import, `theatre_dispatch` calls `scripts.tools.gen_theatre_api` to regenerate `theatre_api.pyi` (IDE stub) and `theatre_tools.json` (OpenAI function-calling tool spec for the agent's `bind_tools()`) whenever a lib module is newer than the artifacts. `theatre_tools.json` is committed to git; **`theatre_api.pyi` is NOT tracked in git** — do not assume a changed tool surface shows up as a diff on the `.pyi`.

**The auto-regeneration cannot be relied on to keep `theatre_tools.json` current.** The committed file was found **five weeks stale** on 2026-09-11 (dated 2026-08-06, 88 tools, containing none of the blockout surface) despite five weeks of `theatre_py` work landing in between; regenerating brought it to **94 tools**, adding `ensure_dprim`, `list_blockout_tags`, `plan_blockout_sweep`, `apply_blockout_sweep`, `set_prim_transform_on_layer` and `unbind_skel_topology_from_master`. Treat the committed spec as possibly stale and re-run `generate()` deliberately rather than trusting the mtime check to have caught it.

### Type encoding (`TheatreStatics.h` — `TheatreJson::Val` overloads)

C++ types are serialized to JSON with a `__type__` discriminator that Python's `_decode()` reconstructs:

| C++ type | `__type__` | Python result |
|---|---|---|
| `FVector` | `vec3` | `Gf.Vec3f` |
| `FQuat` / `FRotator` | `quatf` | `Gf.Quatf` |
| `FTransform` | `transform` | expanded into `location`, `rotation`, `scale` kwargs |
| `TMap<FFrameNumber, T>` | *(plain dict)* | `{int: decoded_value}` via `_decode_time_samples()` |

`FRotator` is sent as the raw `FQuat` of the rotator — no handedness flip on the C++ side. All UE↔USD coordinate conversion happens in Python (`theatre_py/python/utils/usd_conversion_utils.py`).

## Agent Surface — UE Coords Contract

**Every value crossing the `theatre_dispatch` boundary as a handler arg or return value is in UE conventions.** Internal USD code holds USD-native values; conversion happens in handler entry/exit. This is a hard architectural commitment, not a per-handler choice — the agent surface is exclusively UE.

| Quantity | UE convention on the agent surface |
|---|---|
| Locations / positions | `[x, y, z]` cm, Z-up, left-handed |
| Camera rotations | `Gf.Quatf` in UE camera convention (+X fwd, +Z up) |
| Non-camera rotations | `Gf.Quatf` in UE world convention |
| Directions | `[x, y, z]` UE basis (length-irrelevant for direction args) |
| Distances / scalar lengths | UE cm |
| Lens / focal / aperture | mm |
| AABBs | `{"min": [x,y,z], "max": [x,y,z]}` UE cm |
| Yaw / pitch | degrees, UE convention (yaw=0 looks +X, pitch+ looks up) |
| Scale | `[sx, sy, sz]`, dimensionless, indexed in the **UE basis** (x fwd, y right, z up) |

Scale is **dimensionless but NOT basis-invariant** — a per-axis triple is indexed by axis and must be permuted like any other axis-indexed quantity, the same as a position or direction. On a Y-up stage, UE `(x,y,z)` maps to USD `(x,z,y)`. This was a latent bug: `set_prim_transform` / `get_prim_transform` passed scale straight through with no permutation, on the reasoning that "scale is dimensionless — pass it through," which is true and irrelevant, because the permutation is not a unit change. A pillar authored `[0.4, 0.4, 3.0]` came out lying on its side, at the right volume, with no error anywhere — latent only because nothing exercised non-uniform scale until the blockout sweep. Fixed per ADR 45 (`.crew/design/45-ADR-ue-basis-scale-on-the-agent-surface.md`).

All conversions live in `theatre_py/python/utils/usd_conversion_utils.py`:

| Helper | Purpose |
|---|---|
| `ue_loc_to_usd` / `usd_loc_to_ue` | Position vectors |
| `ue_dir_to_usd` / `usd_dir_to_ue` | Direction vectors (no length scaling) |
| `ue_rot_to_usd_cam` / `usd_cam_rot_to_ue` | Camera orientations (includes local-axis remap) |
| `ue_rot_to_usd_world` / `usd_world_rot_to_ue` | Non-camera orientations (handedness flip only) |
| `usd_aabb_to_ue` | Axis-aligned bounds |
| `usd_length_to_ue_cm`, `ue_mm_to_usd_length`, `usd_length_to_ue_mm` | Scalar lengths |
| `ue_scale_to_usd` / `usd_scale_to_ue` | Scale triples — basis permutation only, no unit scaling, no sign handling |

When writing a new handler that takes or returns spatial data, **convert at the boundary**: decode UE inputs into USD-native at the top of the function, do all USD work in USD-native, encode USD outputs back to UE just before returning. Camera-aware paths (`set_prim_transform`, `get_prim_transform`) branch on `prim.IsA(UsdGeom.Camera)` to pick the right rotation conversion.

## Agent Stack

The autonomous-agent flow has two halves that talk over localhost HTTP:

- **Editor → agent host (outbound).** The in-editor chat panel (`STheatreAgentChat` / `STheatreViewportAgentChat` in `TheatreEditor`, tab wired in `TheatreTabFactory`) POSTs user prompts to `UTheatreAgentSettings::ChatBackendUrl`. The host streams back **NDJSON** (one JSON object per line) with `type` ∈ `assistant_text`, `tool_call`, `tool_result`, `delegate`, `error`, `final`. A `final` carries `status: "ok"` or `status: "clarification_needed"` (human-in-the-loop — the panel renders the `clarification.questions` and waits for the user).
- **Agent host → editor (inbound tools).** `TheatreAgentBridge` (`FTheatreAgentBridgeModule`) runs an HTTP server on `UTheatreAgentSettings::ToolBridgePort` (localhost) exposing `POST /exec` (`{"cmd","args","kwargs"}` → forwarded verbatim to `theatre_dispatch`, wrapped as `{"ok","result"}`) and `GET /healthz`. Every `/exec` call hops to the **game thread** via `AsyncTask` before touching Python/USD — they are not thread-safe.

Both URLs/ports are configured under **Project Settings → Plugins → Theatre Agents** (`UTheatreAgentSettings`, `Config = Editor`).

**Local testing without a real agent:** run `Content/Python/scripts/tools/mock_agent_server.py [port]` (default 8765), point `ChatBackendUrl` at `http://localhost:<port>/chat`, and drive scripted responses (normal / tool-call / clarification / error) from the control panel at `http://localhost:<port>/control`.

Agent names seen in the protocol (`Jeeves`, `Niepce`, …) are individual agents in the host's multi-agent graph; `delegate` events represent one handing a subtask to another.

## Agent Camera Moves (Niepce) — takes, never the edit target

An agent-built camera move is a **camera take**, exactly like a controller (gamepad) recording —
never time samples in the stage's edit target. Both edit targets are wrong: master puts the move
under every shot outside the value clips; the shot's `edits` layer is worse, because time samples
outrank the default in the same spec, so every later viewport drag of that camera is silently ignored.

| Handler | Role |
|---|---|
| `animlib.build_camera_move` | The agent's one call: `add_camera` (static, first pose) → `author_camera_move_take` → `register_camera_take`. `shot` is optional — omitted = the entered shot (agent hosts don't know Theatre shot names; Niepce plan ids are camera setups, not shots). If registration fails it **deactivates** the take and raises. |
| `animlib.author_camera_move_take` | Pure pxr. Look-at samples → UE quats → `save_animation(prefix="niepce")`: versioned take under `takes/<cam>/niepce/`, sublayer 0 of `lay`, clip re-flattened. Frames must be **shot-local** (inside `[ShotStartFrame=1001, EndFrame]`). |
| `animlib.register_camera_take` | Editor-only, via `utils/ue_bridge.py` → C++ `UTheatreCameraTakeLibrary::AdoptCameraTake`. |

**Why registration is mandatory:** camera takes are UObjects serialized in the shot package
(`UTheatreShots::CameraTakes`), not discovered from USD. A take written from Python alone plays but is
invisible in the timeline — no switch, no delete. `AdoptCameraTake` goes through `AddTakeForPrim`
(deactivating the prim's previous take) and `UTheatreCameraTake::AdoptSection` → `CommitSection`, the
same commit path a live recording ends with. Current shot only.
**Format-3 scenes (scene data in USD, 2026-11-19, unbuilt):** registration writes the take into `{seq}_theatre.usda` and calls
`UTheatreSceneDataLibrary::ReloadShotSceneData` to show it; it never writes the shot's ActiveCamera. `import_camera_take` does NOT yet adopt
its takes (same invisibility, pre-existing).

`save_animation` authors translate via `ue_loc_to_usd_d` (double end to end) — the old `Vec3f`
intermediate rounded positions ~1 mm at 15 km, for every take caller.

## Take-Animated Prims — the per-shot offset op

**Takes outrank `edits`.** Every take is inserted at index 0 of `lay`'s sublayers, above `edits`
(verified on `cor/sc_01/sh001`), so inside `lay` the `edits` layer is the WEAKEST opinion for anything a
take authors. UE's stock write-back of a dragged prim (`ConvertSceneComponent` → `ForceMatrixXform`)
baked every composed take sample into `edits` and rewrote `xformOpOrder` there — inert while the take
was active, then silently replaying the old animation once the take was removed. Lead ruling
2026-10-08: a nudge of a take-animated prim is a **per-shot offset**, never a re-bake.

| Piece | Where |
|---|---|
| Contract (op name, order, valueless declaration, one-sample value) | `theatre_py/python/primlib/_xform_offset.py` |
| Take writers prepend + declare it | `save_animation` via `plan_take_xform` (the single choke point for every take writer) |
| Drag → offset, bake suppressed | `Source/Theatre/Private/Usd/TheatreTakeOffsetWriteBack.cpp`, bound to the engine hook `AUsdStageActor::TransformWriteBackOverride` (THEATRE edit in `USDStageActor.h/.cpp`; helper `UnrealToUsd::GetSceneComponentRelativeTransform` in `USDPrimConversion.h/.cpp`) |

- `xformOp:transform:theatreOffset` is FIRST in the order, so it is outermost: `local = take * offset`.
- The take declares it with **no value**; an order entry with no attribute behind it is skipped with a
  warning on every evaluation. The declaration carries the manifest-override marker so Shot Design keeps it.
- The value lives in `edits` as **one time sample**, never a default: a Varying default does not survive
  value-clip templating, and a Default-time read does not see the sample (treat it as identity there).
- A take recorded before the offset op is migrated on first drag (order prepended + declaration, take
  file saved). A new take recording **clears** the prim's offset from `edits` (in memory).
- Drags are refused (with a notification) in Shot Design and when the animation is already baked into the
  edit target itself.
- **One transform convention: translate / orient / scale** (lead 2026-11-04, "do all three"). A drag of a STATIC prim also goes
  through the hook: the stock write-back runs (matrix + visibility), then `RewriteStockMatrixAsTrs` replaces the matrix on the edit
  target with `[translate, orient, scale]` from the component's own FTransform, kept only if it rebuilds the stock matrix (else the
  matrix stays, logged); gprims (Cube, ...) stay stock. Unchanged transform = nothing authored (2026-11-17; only a changed
  visibility is written): the stock path used to re-author the full transform + visibility on an undo / cancel / no-op property
  event, which put the manny asset root's own transform into cor sc_05 sh001's edits. A prim the scene manifest lists (animated in some shot) keeps the matrix
  ONLY when master's own order lists one (2026-11-05; else every Record had to upgrade it and the take read STALE after recording). `primlib.add_asset` declares a default identity `xformOp:orient` in MASTER
  (`_declare_master_orient`): the scene view (master + clips) takes its op ORDER from master only, so an op master does not list is
  dropped there (a prop take's rotation was). Existing data: `stagelib.upgrade_scene_format` (scene format 1 -> 2, next section),
  which replaces the one-off `.crew/scripts/unattended/e2e/convert_matrix_to_trs.py` + `retrofit_master_orient.py` (skip anything a
  take / clip animates: a shot whose order is a matrix leaves stale translate / orient in its clip, which master's order would revive).
- Anything that indexes xform ops **by type** must skip the offset: it is a `TypeTransform` and will
  otherwise be mistaken for "the matrix op" (see `_xform_authoring`, `_camera_xform_classify`,
  `get_prim_transform`, `animate_prim_lookat`).

## Scene format & backward compatibility

Rule and design: `.crew/design/105-scene-format-and-backward-compatibility.md` (lead 2026-11-04: "from here on, we need to ensure
proper backwards compatibility for all usds generated, esp for stuff like choreograph").

- **Theatre READS every older format, WRITES only the current one.** Every change to what Theatre authors in USD bumps a version
  (`utils/scene_format.SCENE_FORMAT_VERSION`, or the file type's own: route / direction / GenAnim schemaVersion, bake fingerprint
  code keys - doc 105 section 5) and ships an upgrade step plus an old-format fixture test in the SAME change. Upgrades are
  explicit, backed up, idempotent, never silent; agents never run them. Recordings are never rewritten: re-record to upgrade.
- **Stamp:** master `customLayerData "theatre:sceneFormat"` (int; absent = 1). Current = 2 (one transform convention). New
  sequences are stamped by `create_scene_stage`. C++ twin constant: `Theatre/Private/Usd/TheatreSceneFormat.h` `CurrentVersion`
  (= 3 since slice C1, 2026-11-18, but OFF: the session uses `ActiveVersion()`, 3 only with `Theatre.SceneFormat.Format3 1`,
  until C2's save half lands; theatre_py stays 2 except while `.crew/scripts/c1_enable_format3.py` is applied for a test).
  UPDATED 2026-11-19 (beta, doc 115 section 21): `ActiveVersion()` = min(CurrentVersion, what theatre_py writes); the
  CVar is only a kill switch (default 1). theatre_py at 3 = the whole feature on, `--revert` = off, no rebuild. At format 3
  every timeline save goes USD first (`TheatreSceneDataSave`), then refreshes the uasset (`SourceSceneDataRevision`);
  shot add / delete / rename / duplicate / move / resize go through `ApplySceneDraftToSceneData`; split is refused.
  **DEFAULT since 2026-11-19 (lead: "as a default for the beta release"): theatre_py `SCENE_FORMAT_VERSION = 3`,
  `THEATRE_BUILD_MIN = 2`** (applied with `c1_enable_format3.py`; `--revert` is now the way BACK, not the test switch).
  New sequences start at 3 with an empty sidecar; an older scene offers "Upgrade it?" on open, per scene, on the
  artist's own machine (the upgrade reads THAT machine's uassets) - never pre-upgraded centrally, never silent.
- **Upgrade:** opening an older sequence by ANY path (scene root, shot root, level load, USD Stage editor:
  `TheatreSceneFormat::Startup` hooks every editor stage actor's `OnStageChanged`) shows "made with an older Theatre. Upgrade
  it?", once per sequence per session (a "Not now" is not re-asked on shot enter); master is resolved from the opened layer
  stack by the pure `FindSequenceMasterIndex` (`D/master/{D}_master.usda`, Python's `find_sequence_dir` rule; automation test
  `Theatre.SceneFormat.MasterResolution`). Upgrade runs `stagelib.upgrade_scene_format` at once (no dry run). Console:
  `Theatre.Scene.Upgrade [stage path]`. Backups: `{seq}/.theatre_backup/<UTC time>/`. Self-verifying: every shot view + the scene
  view sampled before / after, any moved prim put back. A layer with unsaved work (master after open: the light rig) is upgraded in
  memory and in its file, its unsaved work never saved for the user. Animated prims are left as they are and listed: a persistent
  warning names those with real animation (takes), "re-record their takes (choreoGRAPH Record)".
- **Re-record upgrades them** (`primlib/_take_trs_upgrade.py`, inside `save_animation`): on a format-2 sequence a legacy-matrix prim
  is converted (this shot + master) and recorded as `[offset, translate, orient, scale]` only when every other shot view and the
  scene view prove unchanged; otherwise it records a MATRIX so the scene view (master's order) plays it. Master can serve ONE
  representation per prim; a superset order double-transforms (measured, doc 105 section 4).
- The four schema readers (route, direction, direction bakes, GenAnim) match their version EXACTLY today; the first bump of any of
  them must make it read the old version. Format-1 route fixture: `theatre_py/tests/test_route_format1_golden.py`.

## choreoGRAPH (Blocking mode) — directing the cast

"choreoGRAPH" is the user-facing name of what the code calls **Blocking mode** (`*/Blocking/` in `Theatre` and
`TheatreEditor`); tool, CVar and console names still say `blocking` / `Route`. Enter with the viewport toolbar button or
`Theatre.Blocking.Enter` (Shot Design with a shot open, Camera Console closed); leave with `Theatre.Blocking.Exit` / Esc.

- **Tray** (`STheatreBlockingTray`): one tab per cast character = the manual Route editor (`STheatreBlockingActorTab`): a row
  of **mark cards** (kind, predicted arrive, `+ Beat`, the traversal pill, beats stacked in the card), gait / travel-time pills
  between cards. It writes ONLY through `UTheatreRouteEditService` (→ `animlib.apply_manual_route_edit`); an edit applies at
  once and is one Ctrl+Z / Ctrl+Y step (lead: "yes, apply immediately").
- **Traversal pill** on every non-START card: **"Pass by: walk / vault / hurdle"** (a pass-through mark on the obstacle) or
  **"Arrive by: walk / climb / mantle"** (a mark on top). See "Traversals" below.
- **Ghost proposals** (`TheatreBlockingProposal`): agent edits are an in-memory proposal drawn as ghost marks + path. Only the
  user's **Accept** in the tray writes files (one undoable transaction); Reject drops it. The user may hand-edit ghosts first.
- **Chat**: a tray-header button opens the choreoGRAPH agent's own small window (`STheatreBlockingChatLine`). Wired 2026-10-14
  (unbuilt at the time of writing): `SendToAgent()` POSTs to **Jeeves** (`ChatBackendUrl`) with `context.surface = "choreograph"`
  (stage_path, shot, cast, selected, take, proposal_id — the host's `ChatContext` field names) and its own conversation id per shot;
  never to the choreoGRAPH agent directly. Request/NDJSON/clarification code is shared with the docked and viewport chats
  (`TheatreAgentChatShared.h`, `Widgets/TheatreAgentClarification.h`). Sending is disabled while a bake / Play / Record runs.
- **Bakes are on the timeline bar's buttons** (ruled 2026-10-14, lead: "no consoling things now"; wired in code by
  `FTheatreBlockingBakeController` — `STheatreBlockingDock` Play, `FTheatreBlockingMode::OnRecordRequested` for Record — built and
  verified 2026-10-25 by an unattended run on cor sc_02 sh003 via the console twins: Play leader-first, Record reused every Play
  result, followers re-checked after their leader). **Play** with dirty takes (never recorded, or out of date by the one fingerprint rule) simulates
  EVERY dirty take in the shot (selected character first), then plays the result; nothing is written. **Record** writes EVERY dirty
  take, reusing Play's result when nothing changed since. The sim runs slower than real time, so Play = simulate (progress, Esc
  cancels) then play — never a live sim. **Dirty** = never recorded, recording missing, edited since (STALE), or out of date —
  INCLUDING out of date only by a bake code / solver settings change (lead: "Treat it as dirty"). "Every dirty take" = ONE take per
  cast member, the one the tray shows (each record activates, so recording alternates would silently switch which plays). Leaders
  go first when characters are synced (see "Several characters"). Plan: `.crew/design/92-play-record-route-bakes-plan.md` (its
  header still says "plan, not built"). Console twins (choreoGRAPH must be open): `Theatre.Blocking.Play`, `Theatre.Blocking.Record`.
- **Single-take console bakes remain** for diagnostics, no longer the only way in: `Theatre.Route.Bake <take_path> [verify]`,
  `Theatre.Route.Bake.Cancel`, `Theatre.Route.Take.Activate <take_path>`, `Theatre.Route.Take.List`.
- **Follows pills** (BUILT 2026-11-04, lead tested OK): a PROP tab's take row has **Follows** (doc 101 convoy: a cast
  prop leads; gap = spacing cm OR delay s, new follow 1200 cm; `cm right` lateral) and a CAMERA tab's take row has **Follows**
  (doc 102: a cast prop is the vehicle; a new follow starts 800 cm behind / 250 cm up) + **Capture offset** (the camera's composed
  world at the viewport's frame vs the vehicle's RECORDING there -> `animlib.capture_route_camera_follow_offset`), `lag s`,
  `Pitch / roll`, `Clear`. A held prop cannot follow (and vice versa); Add Marks is off on a follower. Service:
  `UTheatreRouteEditService::Submit{PropFollow,RemovePropFollow,CameraFollow,ClearCameraFollow,CaptureCameraFollowOffset}`; console
  twins (`TheatreBlockingFollowConsole.cpp`): `Theatre.Blocking.Follow.Set <follower> <leader> <spacing|delay> <value> [lateral_cm]`,
  `.Follow.Clear <follower>`, `.CamFollow.Set <camera> <vehicle> [lag_seconds] [pitchroll 0|1]`, `.CamFollow.Capture <camera> [vehicle]`,
  `.CamFollow.Clear <camera>`.

- **Grouped solves / interactions / fights are DIRECTED** (lead 2026-10-14: "will have to directed. the director's word is
  gospel."): the director authors every beat (who strikes, who reacts, when); the solver only makes contact land on time and in
  place. Never emergent. Paired-clip content on hand (TheatreLocomotion `Characters/UEFN_Mannequin/Animations/Interactions/`):
  Shoves (stand, F/B/L/R, attacker/victim + ragdoll), Tackle (run, F/B/L/R x L/R foot, ragdoll), Takedowns (stand/walk/run x F/B/L/R,
  attacker `_A_` / victim `_V_`), Bench; Pose Search interaction assets `PSIA_*` + `CHT_CharacterInteractionPSDs`. No punch / kick
  clips in this GASP copy (only the Combat template's single-character AM_ComboAttack / AM_ChargedAttack).

- **Lead rulings 2026-10-23:** gait speeds stay **Neutral** until the director says Relaxed. **Prop / camera animation in
  choreoGRAPH** (BUILT 2026-10-23, K1-K9; gen63 additions 2026-11-03/04: Follow Ground doc 100, props in hand doc 99, convoy doc 101,
  follow camera doc 102, tray Follows pills): choreoGRAPH is the EDITOR; the bake writes the EXISTING take types - a registered camera take
  for cameras (as Niepce's moves, `UTheatreCameraTakeLibrary`), a prop animation take via `save_animation` for props - never a
  second animation source on the same prim. A camera's aim is set per mark by EITHER a look-at target (character / prim / point)
  OR an authored rotation. Strike clips: the lead catalogues which takedown holds which punch / kick (source of truth).
  Plan: `.crew/design/93-prop-camera-choreograph-plan.md` (decisions in its "Resolved 2026-10-23" block): authored rotation =
  new `aimMode = direction` + `aimDirection` (amends ratified ADR 70); v1 pan/tilt only (no roll until doc 72; aims within 10 deg
  of vertical refused); smooth Catmull-Rom through pass-through marks; recording a prop take clears its per-shot nudge and names it.
- **Camera ground clearance** (2026-11-04, doc 102 "As built (clearance)", `theatre_py animlib/_route_clearance.py`): EVERY camera
  kinematic take is kept >= `theatre:route:camera:clearanceCm` (take attr; unauthored = 50, 0 = off) above the env ground under it
  by a smooth lift (running max then a triangular kernel: never below what is needed, bounded vertical accel), aim re-derived from
  the lifted position (an authored rotation is kept). ON by default, so `;clear=` (C++ CODE key `clear`) and the env ground block
  made every pre-existing camera take read out of date once. Tray pill + `Theatre.Blocking.CamClearance <camera> <cm|off>`.
- **Bank into turns** (2026-11-04, doc 100 "As built (banking)", `animlib/_route_bank.py`): opt-in per prop take
  (`theatre:route:bank` strength, `bankMaxDeg` default 45): lean = strength x atan(a_side / g), clamped then smoothed, rolled about
  the forward axis through the footprint contact point, after heading + Follow Ground tilt; marks-driven and convoy followers.
  `;bank=` (CODE key `bank`) only when on; off = byte-identical. Tray toggle + `Theatre.Blocking.Bank <prop> <strength|off>`.
- **Face offset** (2026-11-17, lead "do it"; built, lead tested OK the same day; amends ADR 69, whose quatd `faceOffset` was never
  built): `theatre:route:faceOffsetDeg` double3 `[yaw, pitch, roll]` on a PROP mark, the leg into it (`faceTravel` or `fixed`), via
  `set_route_mark face_offset` (`[0, 0, 0]` = clear, never stored). Yaw joins the heading (+ = right; turns in holds, Follow Ground
  lays the footprint that way); pitch (+ nose up) then roll (+ right side down) about the prop's own axes (`_route_kinematic.
  body_tilt_quat`), blended across a hold; a zero hold snaps with a warning. Ground tilt + bank on top. Ignored (warned) on held /
  follower props. `;faceoff=` (CODE key `faceoff`) only on takes with one; additive, older builds ignore it. Tray: card's `offset`
  field next to "Faces:"; console `Theatre.Blocking.FaceOffset <prop> <mark> <yaw> <pitch> <roll>|off`.
- **Arms row** (2026-11-19, lead asked; unbuilt at the time of writing): a CHARACTER tab's manual stances / actions (doc 108 upper-body
  items), before only the agent could add them. Generic over weapons: get_route_take's `arms` (`_route_upper.arms_view`: the weapon
  held in a hand + its action names from `beat_clips.json` `upper.<weapon>`; read-only, nothing authored) drives `+ Stance` (hip /
  ads: `_route_upper.OFFERED_STANCES`) and `+ Action`, timed from the selected mark; each item row edits stance / clip, from (shot start / at / leaves a mark),
  offset, length, loop, aim, Remove - each one `add/set/remove_route_upper_item` = one Ctrl+Z. The weapon itself is still the prop
  tab's Weapon pill. Gestures are listed (timing editable) but not addable here. The choreoGRAPH agent's skill gives every weapon
  it puts in a hand a stance from the shot start (lead: "update the agent also to set this up").
  **`carry` is held back** (lead 2026-11-19, until visual sign-off): it has no stance clip, so motion matching's unarmed arms get
  both hands IK'd onto the weapon (warped). Not offered by the tray or the skill (the agent's default stance is `hip`); still
  read and baked, so takes that already have one keep playing. Re-enable = add it back to `OFFERED_STANCES` + the skill.
  **Open stance edges are held** (2026-11-20, unbuilt; `TheatreUpperBody::HoldOpenStanceEdges`, `route-upper/6`): a stance from the
  shot start (no mark, start <= 0) starts at the recording's first second with no blend-in, and one that runs to the take end lasts
  to the hard cap with no blend-out - before, the gun hold blended to the plain walk / idle on the shot's first and last 0.25 s.
  Bake only: the resolved times (preview, Python) are unchanged. Stance takes read BAKE CODE CHANGED until re-recorded.

### Route takes and the Route bake

- **One character baker, two take adapters** (lead: "accepted"; doc 81 LD-6): `UTheatreGenAnimBaker` runs both GenAnim
  (`StartBake`) and Route (`StartRouteBake`) takes; the sim code is shared, only snapshot / reserve / record / activate differ.
  Every bake lock (card edits, agent `/exec`, ActivateTake carve-out) is keyed on that one baker — never add a second baker.
- **Stored pre-shot frames** (lead: "store keys pre 1001 ... symmetric"): a Route cache stores the sim range
  `[shot start − 5 s, max(shot end + 5 s, settle)]`, capped at shot end + 15 s; a 0.5 s ABP warm-up before it is unrecorded.
  Mark/beat times stay **seconds from the shot's first frame**. At the cap the take is cut off mid-route and still written (`outcome cutOff`; no test has hit the cap yet).
- **Arrival rule** (`FSimRun::MarkArriveStep`): a STOP/GOAL arrives on the step its beat queue takes effect with the character
  on the mark, and its first beat begins on that same step — one number for mark rows, beat rows and the log. The old rest
  measurement is kept as a cross-check (normally exactly one step later); anything else is a take warning.
- **Validity, not edit blocks** (lead: "yes, go with that"): ordering / posture rules (sit–stand pairs, a lone `standUp` = starts
  seated, the fall rule) never refuse an edit. The take reads **INVALID** with a plain reason until fixed, and the bake refuses
  it (`theatre_py animlib/_route_posture.py`). A traversal the crossing cannot use is not a take INVALID: it is reported with
  its code + reason and the leg is solved walking.
- **Out of date** (`TheatreGenAnim::CompareSolverFingerprints`, the ONE rule for both take types, `TheatreShotSimCommon.cpp`):
  a recorded `bake:solverFingerprint` that differs reads `SOLVER_DRIFT` — a soft badge, the take **still plays**. A change in a
  code key (`code` = `GCodeVersion`, `route` = `GRouteCodeVersion`, `engine`) shows **BAKE CODE CHANGED**; any other key shows
  **SOLVER CHANGED**. Both version strings are **hand-bumped** in `TheatreShotSimCommon.h` whenever solve/bake semantics change.
  A Route bake that played a clip also records `beat_clips.json=<md5 of the parsed clip list>` (kinds sorted, clips in file
  order — notes/whitespace edits do not count), so editing the list reads those takes out of date; takes that played no clip
  never carry the key and never flip (lead: "yes").
- **Bakeable today** (`theatre_py animlib/_route_bakeable.py` mirrors the C++ refusals; surfaced as `bakeable` by
  `querylib.list_direction_kinds`): beats `idle`, `turn` (not toward a `target`), `lookAround` (in-place overlay clip, chosen at
  bake and recorded, `variant` overrides); leg events `vault`, `hurdle`, `mantle`, `jump` (the table says bakeable; see "Status"
  under Traversals); and **"Arrive with"** on a mark (a take mark rule, not a kind: the follower is re-timed against its leader's
  recording); **`fall`** (v1, 2026-11-11, unbuilt at the time of writing: STAYS DOWN only - the last beat of the last mark, the
  character stops on the mark then goes ragdoll with no clip, recorded to the take's end; no get-up; a fall with `provider` /
  `variant` is refused; fingerprint `;fall=route-fall/1` only on takes with a fall; `FRouteFallPlay`, `SimFallStep`, tests
  `Theatre.Route.Fall.*`). **One-mark STANDING takes** (lead 2026-11-11, unbuilt at the time of writing): a take whose only mark is
  START bakes with no route when START has no beats, only in-place beats (idle, turn not toward a target, lookAround, perform,
  fall) or ends in a takedown - ONE rule, `TheatreRouteTiming::IsStandingTakeBeats` / `IsStandingTakeJson` (bake, preview, tray,
  cast view) = theatre_py `is_standing_take` / `TAKE_RULES`. **Already down**: a fall that is a lone START's only beat may carry
  `theatre:route:beat:alreadyDown` (Bool, authored only as true; ADDITIVE - an older build ignores it and bakes a plain fall at the
  shot start; no schema bump): the ragdoll starts 3.0 s before the shot (`AlreadyDownStartStep`, inside the stored pre-roll, via
  doc 103's `DepartStep`), the bake logs `ALREADY DOWN` and the pelvis speed at t = 0 and warns when it is not at rest. Anywhere else
  it reads INVALID, `FALL_ALREADY_DOWN_NOT_START`. **`sitOn`** (v1, 2026-11-11, VERIFIED by an unattended bake on sh003 the same day: pelvis 0.13 cm from the seat point, start 0.06 cm off the approach; the plan uses the SEATED pelvis (settle pos), not the warp-end one, and SIT_APPROACH_OFF_NAV allows agent radius + 10 = 44 cm (the navmesh's erosion round the bench); the tray's sit beat arms **Pick the seat** (click the seat: the click point is the seat point, facing defaults toward the mark before) -> ONE `animlib.add_route_sit` manual edit = a sit place on the clicked prim (reused within 30 cm) + the sitOn beat, one Ctrl+Z; `FTheatreBlockingMode::GetLastPrimPickHit` gives the click point; `TheatreRouteSit`, tests
  `Theatre.Route.Sit.*` + `test_route_sit.py`): ONLY the GOAL's last beat (else `SIT_NOT_LAST`: not bakeable, not INVALID) - seat
  height probed on the anchor (`probed` kwarg, hashed; none = `SIT_NO_SURFACE`), bench clip by approach side (`beat_clips.json`
  `beats.sitOn`, outside the `beat_clips.json=` hash), the GOAL's position derived, seated idle to the end; `;sit=` only on sit takes.
  **Converted DCC characters** (B5, 2026-12-14; VERIFIED 2026-12-15 by the lead on sc04: characters stand, `Theatre.Route.Rig.*` pass, Rudra START->GOAL Play + Record bakes with feet planted): a character whose joints are the kit Manny's then
  `x_*` extras (`_route_take.rig_verdict` = `converted`) bakes through its OWN retarget, `TheatreRouteRig` (never UE's IK Retargeter:
  it assumes depth-first joint order and leaves appended `x_*` joints behind): FK from an aim-aligned reference, pelvis height scaled,
  two-bone contact IK on planted balls / hands faded over 0.25 s, every other joint rebuilt from its parent. Proven first by
  `.crew/scripts/b5_retarget_probe.py` (runs 10-11). get_route_take carries `rig`; RIG_NOT_BAKEABLE is lifted only when the PLUGIN
  reports `UTheatreRouteRigLibrary::GetRouteRigRetargetVersion() >= 1`. Its reference = the bind pose with the ROOT from rest (UE's
  reference root lies on its back for a Z-up-cm skeleton, kit Manny's too); a skeleton converted to SkelRoot `/root` > Skeleton
  `/root/skel` is resolved by `ValidateBinding` (the leaf slot+suffix may be the SkelRoot). Pack schema 4 (rotated root bind) was
  WRONG and is reverted: it laid every un-animated character on its back in UE. Fingerprint `;rig=route-rig/1` (CODE key, outermost) on converted takes only. Tests `Theatre.Route.Rig.*`.
  Not yet: `standUp`, `lookAt`, **`paired`** (takedown beat, doc 95), moments, islands
  (multi-character simulation, F1 parked). Change the table in the same change as the C++ refusal.

### Several characters (side by side, rows, takedowns)

Design: doc 94 (as built in its sections 14, 16, 17a-c), doc 95 (takedowns). This is **coordinated solo simulation**: each
character is simulated alone, leaders first, followers re-timed to arrive with them. There is no contact, pushing or avoidance:
crossing lines pass through each other (the clearance check, `TheatreRouteClearance`, default 68 cm, warns amber). Islands
(moments, groups, fights) stay unbaked.

- **"Arrive with" is the only stored tie.** Three optional attributes on the FOLLOWER's mark spec: `theatre:route:sync:leaderTakeId`
  (the leader TAKE, not the character), `leaderMark` (its mark spec name), `offsetSeconds` (+ = follower later; 0 is never
  written). Additive, no schema bump. Writers: `animlib.set_route_mark_sync` (`write-stage`, in `_MANUAL_CMDS`; no leader = clear)
  and its proposal mirror `propose_set_route_mark_sync`. **Never a group / moment / island for side by side**: an island does not
  bake (`SYNC_IN_ISLAND`). Validity, not edit blocks: `SYNC_BROKEN`, `SYNC_SAME_CHARACTER`, `SYNC_NOT_CHARACTER`, `SYNC_ON_START`,
  `SYNC_IN_ISLAND`, `DEPENDENCY_CYCLE`; a problem makes the take not bakeable. Stars and chains both work.
- **Re-time rules** (`TheatreRouteSync` pure rules, `TheatreRouteSyncPlanner`; preview and bake run the same function): tolerance
  one frame per synced mark; only legs with NO authored travel time flex. Late: speed up inside the gaits (auto up to a natural
  sprint, an explicit gait inside its own band), else amber "0.40 s late at m005 even at a sprint". Early: an **elastic beat** on the
  window's anchor (START, the previous STOP or the previous synced mark) absorbs it, else slower never below a natural walk, else
  amber "... early at m005 even at a walk - nowhere to wait". Lead on early followers: *"yep let them be amber"*: no automatic wait
  (this supersedes doc 94 5.2 step 4c, whose text still lists an implicit wait). A PASS mark and a moving START cannot wait. The gait
  a follower sped up to carries on after a synced PASS through the one carry rule (`AutoGaitCarriesThroughPass`).
- **The leader's number**: its PLAYING, FRESH recording (basis `recorded`), else its own preview (basis `plan`); per-mark
  `marks[].sync` in `preview_route_solve` carries `status` (`met | late | early | refused | not_playing | broken`) and the card
  sentence. The bake reads recordings only and refuses a follower whose leader has none playing ("record Manny1 first").
- **Cast view** (`STheatreBlockingCastView`; the tray's first chip, it replaced the Scene placeholder): one lane per cast CHARACTER
  (props / cameras are not row members), columns = rows (`TheatreBlockingCast::ComputeColumns`, pure). Select two or more by lane
  checkbox, Ctrl / Shift-click a name, or Shift-click in the viewport (`DecideViewportToggle`; unverified that Theatre.exe's
  viewport Shift-click ADDS to the selection). The header ("Together: Manny1 (leader), ...", leader drop-down, Sync, Spacing,
  **+ Row**) shows only for two or more; one lane opens that character's own tab. The UI says "Together" and "Arrive with", never
  "group". Known gap: a cell's predicted arrive and late / early badge exist only where a solve preview exists.
- **A row is derived, never stored** (`TheatreRouteRow` pure, `UTheatreRouteGroupService` writes): synced rows come from the sync
  links among the selected characters; pass-through marks between synced rows match by order only when every selected character has
  the same count there (else those marks move alone, with a one-time note); a partial selection moves only its own marks; never by
  distance. **+ Row** puts one mark per character across the direction of travel, centred on the click, left to right as they stand,
  spacing default 100 cm; any dot with no ground refuses the WHOLE row; one Ctrl+Z. **Row edits** are each one batch / one Ctrl+Z:
  drag (rigid, each mark re-dropped to the ground, re-pins), delete row, re-lay, gait, travel (the LEADER's leg only: an authored
  time on a follower never flexes, so it would switch its sync off), + Beat (idle only; elastic on followers optional), accept vault
  (per member through the shared `ComputeSuggestedPassAccept`; misses listed), change leader (a star only; offsets re-expressed).
- **"Move together while selected", no stored group** (lead's pick): with the same characters selected, dragging one row mark moves
  the row; with one selected, its marks are its own. Only the MEMBERS' handles move to the group service; a tab outside the group (a camera,
  an unticked character) keeps its own ghosts (2026-11-24, unbuilt: a remembered pair restored on Enter - the together selection is kept
  per scene + shot NAME in `Saved/Config/TheatreBlockingCast.ini`, so it survives a wiped and rebuilt sc_02 - hid every take's handles). Rows, leader, sync choice and spacing are shell-state UI only
  (`FTheatreBlockingShellState`: `SelectedGroup`, `GroupLeader`, `SyncPolicy`, `RowSpacingCm`).
- **Sync choice every / stops** (lead: *"both 1 and 2; this is the director's choice"*; default every mark is the main agent's call):
  re-applied by EVERY group edit, in Python, as the batch's last step: `animlib.apply_route_row_sync` (in `_MANUAL_CMDS`, no proposal
  mirror, no `take_path` parameter: the group service must not inject one). "Stops" = literal kinds `STOP` and `GOAL` (`GOAL_PASS` is
  not synced); an existing non-zero offset is kept only for the same leader mark; one refused mark rolls every follower back.
  Edits made with ONE character selected never re-apply it.
- **Play / Record, leaders first** (`TheatreRouteButtons::OrderCast` with `LeadersOf`; `GatherCast` in the bake controller; baker
  `TickRouteBatch`): dependency order, ties keep selected tab, then the selected group, then cast order. **Closure**: a dirty leader
  pulls its FRESH character followers (transitively) in for a re-check, not as dirty (`FollowersToRecheck`). **Re-check**: Play asks
  `querylib.get_route_take(sync_basis=...)` with the leaders' KEPT in-memory arrivals, which gives the follower's would-be input
  hash; equal to its recorded hash = it plays its recording (`UpToDate`), else it simulates against the in-memory leader.
  **Record reuse**: the leader commits first; the follower's real hash then equals the kept would-be hash, so Play's result is
  reused without a second sim. **Skipped leaders**: a leader that was skipped, failed or cancelled skips its followers ("waits for
  Manny1, which was not simulated"); never simulated against a stale leader. `StartRouteBake` takes `SyncBasis` only with
  `bSimulateOnly`; leader seconds travel as `%.17g` doubles (lossless).
- **Out of date**: the follower's input hash carries `{"sync": [leaderTakeId, leaderMark, the leader's recorded arriveSeconds]}`, so
  it goes stale only when THAT number moves (an edit after the leader's synced mark does not); `LEADER_CHANGED` is split out of
  `INPUT_CHANGED`. The **fingerprint** gets `;sync=<GRouteSyncCodeVersion>` (`route-sync/1 2026-10-24`, hand-bumped in
  `TheatreShotSimCommon.h`) ONLY on takes that baked at least one Arrive-with mark; `sync` is a CODE key, so bumping it reads those
  takes BAKE CODE CHANGED and nothing else. Unsynced Route takes and GenAnim are untouched.
- **Loosen** (cast-view header, 2+ together; design doc 129, lead ratified 2026-11-23; ALL UNBUILT at the time of writing): breaks the
  "marching band". Two optional attributes, additive, no schema / scene-format bump, absent = byte-identical:
  `theatre:route:loose:departDelaySeconds` on a START / STOP mark spec (s, 0 < v <= 3, step 0.01; "leaves +x s" after its beats and any
  elastic slack, a plain hold; never on PASS / GOAL or a one-mark take's START - ignored with `LOOSE_DELAY_IGNORED`) and
  `theatre:route:loose:pacePercent` on the take (%, -15..15, step 0.1, + = faster; scales each gait's cruise inside its own band, band
  edges unscaled, sprint never above stock; no effect on a leg with an authored travel time). 0 is never written. INVALID:
  `LOOSE_VALUE_RANGE`, `LOOSE_DELAY_WITH_PRESHOT`. **Loosen fills blanks only** (ranked + jittered from sha256 of takeId + mark name:
  delays 0-0.5 s, pace +/-5 %), never writes the leader (the group's clock), and switches the sync to "stops"; **more / less** = x / ÷1.5
  on every value incl. the leader's (less drops delay < 0.15 s and |pace| < 1.5 %; stale delays are removed); **clear** removes all;
  "stops" is never reverted. Each press = one batch, one Ctrl+Z: `animlib.apply_route_loosen` (+ `apply_route_row_sync` stops for plain
  Loosen; "more" with nothing stored acts as Loosen). Agent path: `querylib.plan_route_loosen` then `propose_set_route_loose` in one
  `propose_ops` batch. **Re-time** (`TheatreRouteSync::RetimeForSyncs`, the one function for preview and bake): follower target = leader
  arrival + offset + allowance A; A carried across synced marks = own lateness vs a reference solve (no delays, stock gaits),
  hard-clamped (beyond 1 us) to cap = biggest applied delay + 10 s x |pace|/100. **Leader departure** (lead 2026-11-23, "go with leader departure"): a synced STOP's delay d counts from the LEADER's departure - arriving A late, the follower keeps clamp(d - A, 0, d) (never more: no extra wait); before, every stop's delay piled up past the cap and leg 2 was re-timed faster (sh008: a -3.9 % follower walked 3 % faster than its leader). Re-time `LooseDelayAdjustSeconds` -> preview override -> fed timing marks; preview `loose_depart_adjust_seconds`, log `... | leaves after the leader: delay cut`. Absolute rule: a loosened leader moves the group with it. Preview
  JSON `marks[].sync` gains `loose_natural_seconds`, `loose_allowance_seconds`, `loose_capped`, `loose_cap_seconds` (`target_seconds`
  includes A); bake log key `LOOSE SYNC`. Fingerprint `;loose=route-loose/2 2026-11-23` (/2 = leader departure) (CODE key `loose`, outermost, only on takes
  carrying a value); values enter the input hash through the normal spec walk, no new sync token. Cast view shows only the selected
  characters while 2+ are together ("Show all" toggles). Tray: take-row Pace %, "leaves +x s" on START / STOP cards. Console:
  `Theatre.Blocking.Group.Loosen [more|less|clear]`, `.Group.ShowAll 0|1`, `Theatre.Blocking.Loose.Pace <name> <percent|off>`,
  `.Loose.Delay <name> <mark> <seconds|off>`; `Theatre.Route.Row.Dump` prints pace / delays / cap. Check: `.crew/scripts/loose_check.py`
  (setup / group / snapshot / measure; stride-phase drift >= 0.15 cycle with a baseline control).
- **Console**: `Theatre.Blocking.Group.Set <name|prim|all> ...` (first named leads), `.Clear`, `.Leader <name>`, `.Sync every|stops`,
  `.Spacing <cm>`; `Theatre.Route.Row.Arm [0|1]`, `.BuildAt <x> <y> <z>`, `.Dump` (prints each row's index), `.Delete <row>`,
  `.ReLay <row>`, `.Gait <row> <auto|walk|run|sprint>`, `.Travel <row> <seconds|clear>`, `.Beat <row> <kind> <dur> [elastic]`,
  `.Vault <row>`, `.Move <row> <dx> <dy>`, `.Leader.Change <name>` (writes only; follow with `Theatre.Blocking.Group.Leader`);
  `Theatre.Blocking.Play`, `Theatre.Blocking.Record`.
- **Agent**: skill `theatre_py/skills/choreograph-multi-character`. A row is ONE `propose_ops` batch: each character's `add_route_mark`
  (leader first), then each follower's `set_route_mark_sync` by `@markN` handle; a sync that names a mark created later refuses the
  whole batch. The agent never bakes, records or accepts.
- **Takedowns are a `paired` beat, not a moment** (doc 95, "As built (C1)"): the VICTIM leads (its beat holds kind / direction /
  entry, is timed by its own beats and never re-timed); the ATTACKER's paired beat is tied to it with `animlib.set_route_beat_pair` /
  `propose_set_route_beat_pair` (a `pairBeat` dependency; both stay solo takes). Last beat of the last mark, standing only, one
  attacker per victim (`PAIR_*` validity codes). **Bakes** (doc 95 C4a/C4b/C5, verified 2026-10-25 by an unattended run on cor sc_02
  sh003): the victim records first (a one-mark take whose START ends in its takedown is allowed); the attacker aims at the victim's
  RECORDING, slows down then waits so both clips start on the SAME step, and a residual up to 10 cm is corrected at the clip start (warn
  > 2 cm, refuse > 10 cm). A `victimEnds: "ragdoll"` victim goes limp at the clip's own TriggerRagdoll notify, recorded to the take's
  end (two Records within 0.5 cm / 1 deg). Fingerprint `;pair=route-pair/N;pairs=<md5 of what plays>` on paired takes only.
  **Catalogue**: `beat_clips.json` `"pairs".takedown`, the lead's 12 entries (stand / walk / run x front / back / left / right);
  `contactSeconds` and `hits` are attacker-CLIP seconds (montages play at rate 1.2). Only `stand` bakes (`PAIR_ENTRY_NOT_STAND`).
  **Attacker position**: the solve preview's per-beat `pair.derived_attacker` (C++, from the clip pair's own offset);
  `place_route_pair_attacker` / Re-place (pass `mark_name`) puts the contact mark there; > 2 cm off reads `PAIR_MARK_STALE`.
  **Get-up** (doc 95 "As built (get-up)", lead 2026-10-26: "go ahead, stays down as default."): the victim's `theatre:route:beat:pairAfter`
  (`staysDown`, never written, | `getsUp`; `pair_after` on add / set_route_beat, tray "after:" pill, `Theatre.Blocking.Pair.After <victim>
  <down|up>`) gets up after a ragdoll ending once the body is at rest (the SP2 spike's `ExitRagdollToGetUp`, time not directable) and holds
  standing; only such takes carry `;getup=route-getup/N`, so stays-down takedowns never read out of date (`PAIR_AFTER_NOT_RAGDOLL` otherwise).
  Playback note: a folded victim's pelvis can leave the mesh bounds (the read-back reports bounds-out) - not yet handled.
  A victim set to get up (`pair_after="getsUp"`) may be followed on its mark by turn / idle / lookAround only, played from where it
  stood up (a turn with `target` = its tied attacker faces that attacker's end spot, derived from the takedown, never the attacker's
  take; anything else reads `PAIR_NOT_LAST` / `PAIR_AFTER_TARGET`) - doc 95 "As built (beats after a get-up)".
  A `takedown` MOMENT does not bake.

### Traversals (vault / hurdle / mantle / climb)

Design: docs 89 (+ its "Lead rulings" block) and 89a; code `TheatreRouteCrossing` (rules, codes, storage — authoritative),
`TheatreRouteDetect` (detector), `TheatreRouteTraversal` (the one path for tray, preview and bake).

- **Walking around is the default; nothing is stored for it** (lead: "i prefer the detect and suggest method: keep the walk
  around as the default thing"). The navmesh routes legs around props.
- **Vault / hurdle = detect and suggest.** A vault-sized obstacle on a leg's straight line is SUGGESTED on the card ("vault
  available ..."); the leg keeps walking around until the director accepts. Accepting adds a **mark on the obstacle** (Pass by)
  — never automatic. That mark must carry no beats (`PASS_MARK_HAS_BEATS`) and needs a next mark beyond the far face.
- **Climb is automatic** (lead: "climb is automatic here. since this is actually intentional"): a mark on top of an obstacle
  (≥ 45 cm rise; below that it is a step) gets mantle (≤ 150 cm) or climb (> 150 cm) at preview AND bake time, nothing stored;
  the card shows "Arrive by: climb (auto, ...)". There is no `climb` kind: `mantle` picks the clip by height (lead D4).
  Leaving a top: there is no climb-down CLIP; a lower mark is an automatic DROP and another top across a gap with no walk-around an
  automatic JUMP (see the jump bullets below). A mark the planner cannot reach either way still fails the solve.
- **Stored = override.** A traversal in the route file is today's leg event on the leg INTO the obstacle mark, always pinned
  (`cross_point` = the mark, `cross_direction` = square-on into the entered face). No route-schema change (lead: storage
  option 1). A pin the marks no longer match reads `PIN_STALE`, never silently re-derived; an unpinned event is `NOT_PINNED`.
- **Sizes are guidelines** (lead: "these sizes should be a guideline and not a rule"): vault/hurdle ~70–110 cm high, ≤ ~60 cm
  deep, climb > 275 cm → amber warnings. INVALID is kept only for what the bake literally cannot do (e.g. > 45° oblique).
- **Movement input through a mantle / climb that goes on** (lead, 2026-10-14: "absolutely"): when the top mark is a PASS (a next
  mark, no beats — `TheatreRouteTraversal::ContinuesFromTop`), the bake holds a movement intent toward the next mark from the hand-off
  (`UTheatreNavDriverComponent::SetHeldInputDirection`, cleared at the hand-back), so GASP's "With Movement Input" stopper ends the
  clip at its window start, like a held stick. The planner reads the stop the same way (`FResolvedTraversal::bMovementInput`). A top
  that is the GOAL or carries beats gets no input: the clip runs to its auto blend-out.
- **Jump-across is automatic** (lead, 2026-10-14: "jump across should be automatic"), like jump-down and climb.
- **Vault-then-drop** (2026-11-11, lead: "do the vault then drop now"; UNBUILT at the time of writing): a vault / hurdle whose far floor
  (under the clip's flat landing) is more than 45 cm (`TheatreRouteJump::GVaultDropMinCm`) below the take-off plays its clip to C (its
  hand-back, root back at take-off height), then FALLS on the jump's arc seeded with the clip root's measured velocity at C
  (`TheatreRouteJump::PlanVaultDrop`; `FTraversalFacts::HandBackVelocityCs`). Piece = round(clip s / dt) + N steps. Bake:
  `UTheatreGenAnimBaker::VaultDropToFall` stops the clip on the planned step, `ReplanFromTakeOff` from the real feet, the jump owner
  flies it (seam InAir); a hurdle's BackFloor is warped to the TAKE-OFF surface. No ground / wrong level = NO_ROOM_TO_LAND, a blocked arc
  = JUMP_ARC_BLOCKED, no speed = VAULT_DROP_NO_SPEED. Decision gets `|vaultdrop=...`, fingerprint `;vaultdrop=route-vaultdrop/1 ...`
  (after `;fall=`), record rows carry the fall's numbers (theatre_py `VAULT_DROP_DECISION_MARK`). Every clip traversal now logs a
  `LANDING CHECK` (warn > 3 cm). Grep keys: `VAULT-DROP HAND-OFF`, `JUMP TOUCHDOWN`, `LANDING CHECK`. VERIFIED 2026-11-11 by an
  unattended Play of trailer_1 m013 (cor sc_02 sh002, jump then railing vault over a 350 cm drop): hand-off 2.15 cm from plan, touchdown
  0.00 cm. **Take-off off the edge** (same day, found by that run): when the approach comes along a raised floor (the mark before stands
  on the floor in front of the face) but the clip's take-off falls off that floor's edge (> 45 cm lower; the run vault takes off ~4.9 m
  out), `TheatreRouteTraversal::ResolveTraversal` re-chooses the class's STANDING clip; if even that falls off: `NO_RUN_UP`. It used to
  measure the obstacle from the street (450 cm), drop the vault and walk onto the railing. Console twin of the traversal pill:
  `Theatre.Blocking.Traversal <mark> <vault|hurdle|mantle> [obstacle]` (on the open tab's selected take; `TheatreBlockingTraversalConsole.cpp`).
- **Flight rule (REVISED 2026-10-14 after the lead saw a 375 cm walk hop):** "you need to boost the guy in the direction of travel +
  jump apex. don't worry if the jump apex carries it a little over the target area." A natural apex (~40 cm) sets the flight; the
  horizontal launch speed = max(approach speed, what the gap needs at that apex); the landing may carry past the target (planned
  exactly; if that would be off the far top, fall back to an exact landing with a flatter arc). Drops stay step-offs. The extra speed
  is BUILT ON THE RUN-UP (lead: "Build it on the run-up"; route-baker/10 replaces the interim take-off boost, "Boost now, run-up
  next"): the leg into the take-off accelerates at sprint's start accel (Neutral 456.6) to the launch speed, capped at sprint (700),
  starting (v^2 - v_leg^2)/(2 * 456.6) before the take-off; the card's gait and the authored gait are not changed. If even sprint
  can't reach it within the run-up: amber, and the momentum arc at the reachable speed onto the planned landing. After the touchdown
  the landing speed is RUN OFF (lead 2026-10-23: "Run it off") at sprint's stop decel (1660 since 2026-11-04, doc 104; was 502.8) back to the leg's cruise (~1 m from
  615 cm/s; was ~3.4 m); a STOP / GOAL or take-off inside its reach is met on its ramp at that decel. Supersedes "distance / entry speed".
- **Auto carries after a PASS** (lead 2026-10-23: "don't slow down unless the director tells it explicitly ... if the transition is
  on auto, then let it run along and get to the final mark faster"; route-baker/11): in a Route take an AUTO leg with no authored travel time that starts
  at a PASS mark (`TheatreGenAnimSolver::AutoGaitCarriesThroughPass`, the one rule) takes the gait of the leg it arrives from (transitively; the card's gait, never a run-up's sprint); the card reads
  "auto (carries <gait>)". Auto after START / a STOP still chooses by distance; GenAnim unchanged. An EXPLICITLY slower leg inside a
  run-off's reach keeps slowing at the run-off decel to that leg's cruise in the bake as in the preview (no one-step brake). A
  run -> walk change at a PASS with no run-off is still an instant speed change in both (known leftover).
- **Lead rulings 2026-10-14 (route-baker/9), answered to the main agent's questions:**
  - "Carry the speed": the bake starts the walk after a traversal clip's hand-back at the clip's exit speed
    (`FTraversalFacts::ExitSpeedCmS`, capped at the legs' cruise), never from rest (`WalkAfterHandBackStartCmS` →
    `UTheatreNavDriverComponent::SeedPlanarVelocity`). Not seeded for jumps, or for a landing that is a STOP / GOAL arrival.
    Root cause of the old drift: the bake stopped dead after every clip while the solver assumed the exit speed.
  - "Tolerate ~15%": a running clip whose reachable take-off speed is >= 85% of its entry speed is kept; below that, the standing
    clip (`GRunClipEntryToleranceFrac`). Evidence: the run mantle played at 448 of 500 cm/s and landed 2.01 cm from plan.
  - "Ease it up now": a root handed back more than 2 cm under the ground is eased up over 0.1 s (`GBuriedHandBackEaseSeconds`,
    `EaseUpOntoGround`), never popped; logged `HAND-BACK BURIED`.
  - A clip with a BackLedge / BackFloor warp window (the hurdle) has its landing measured from the last such window
    (`TheatreRouteCrossing::LandingAlongCm`) - the hurdle used to land 37.7 cm past its planned landing.
  - The vault suggestion's Accept is ONE function, `TheatreRouteTraversal::ComputeSuggestedPassAccept`, shared by the tray and the
    preview's `suggestion.accept` (the choreoGRAPH agent's way to accept a vault).
- **One obstacle reader** (`TheatreRouteTraversal::ReadObstacleBox`) for tray, preview and bake; one crossing function.
- **Status**: detector / planner / preview (slice X4) is written but awaits the lead's build. The vault/mantle bake (X5,
  `TheatreGenAnimBaker`, `TheatreRouteMontage`, record rows for events) is **landing; verify after the lead's build** — until
  then the Route bake refuses leg events and `_route_bakeable` lists them not bakeable (the table has since been flipped:
  `vault` / `hurdle` / `mantle` / `jump` read `bakeable: True`; the lead's verification is still pending). `fall` (lead D2: last beat of the last
  mark only) is ruled but not yet in `direction_kinds.json`. Jumps / drops (doc 91) bake since `route-baker/6`; the revised gap
  flight rule is `route-baker/7` (`TheatreRouteJump::ResolveJumpLeg`: apex-set flight; a faster approach carries the landing past,
  falling back to the flat momentum arc when that is off the far top; drops unchanged). `route-baker/10`: the run-up and the run-off
  (flight runup / runupshort, fingerprint `runup=<cm>`) - unbuilt at the time of writing. Same batch: the navmesh's
  "prefer the larger component within radius" swap for START / GOAL now only considers surfaces within walkableClimb of the
  anchor's own top (`TheatreNavRecast.cpp`, `LargestComponentNearMark`) - a START on a causeway used to swap to the riverbed below.

### Test conventions

- **The lead builds and runs everything; agents never build.** Hand the lead **full pasteable command blocks, never deltas**
  (a pasted console block runs in ONE frame); prefer `py "<script>"` lines over multi-line Python.
- **GenAnim gate** (the regression reference, cor `sc_02` **sh001**, take `/world/sc_02/takes/scaler_1/genAnim_9d16accf`):
  `.crew/RUNSHEET-2026-10-12.md` block 1 with `Theatre.GenAnim.Bake.LegacyRange 1` before the Bake line, then
  `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ru_gate_diff.py"`. The per-step root CSV must be byte-identical
  to **md5 `5bc2920f`** (lead ACCEPTED 2026-11-04 after the doc 104 stop-decel change; replaces `a0384c7a`, which replaced `5ec6733d`). Any work that must not change GenAnim proves it here.
- **The gate's scene no longer lives at cor sc_02** (2026-11-23: the lead cleared sc_02 and rebuilds it with one shot). The
  gate's data (old sc_02 incl. `genAnim_9d16accf` + its uassets) is archived at
  `C:/projects/_archive/cor_sc_02_genanim_gate_2026-11-23/`; running the gate means restoring that copy over sc_02 first.
- **Test shot** for everything else: cor **`sc_02` sh001** (2026-11-23: sc_02 rebuilt by the lead with a single shot), set in ONE place,
  `.crew/scripts/test_target.py` (`STAGE`, `SHOT`); live scripts read it. bb3 is no longer special (lead
  2026-11-19: "don't consider making any exceptions for it"; the old "never bb3 sq01" is lifted).

### Agent surface for choreoGRAPH

Planning runs in the agents repo (Jeeves delegates to the choreoGRAPH agent); Theatre ships tools, skills and the UI. Contract:
`.crew/design/86-choreograph-agent-skills-handoff.md`. Domain skills live in `theatre_py/skills/choreograph-*`.

- **`x-mutation-scope`**: a handler module's `THEATRE_MUTATION_SCOPE` (`read` | `proposal` | `write-stage` | `write-asset`) is
  copied into `theatre_tools.json` by `gen_theatre_api.py`. The choreoGRAPH agent gets ONLY `read` + `proposal` tools — that
  filter is the only thing keeping it off the direct `write-stage` route atomics, which `/exec` will run. Unscoped tools are
  dropped by the filter: declare a scope rather than widen it.
- **`THEATRE_AGENT_REFUSED = "<why>"`** on a handler module = user-only: `theatre_dispatch_agent` (every `/exec` / MCP call)
  refuses it and the generator leaves it out of `theatre_tools.json` (accept / restore proposal, `propose_blocking_op`, bake
  record writers). Agents never accept and never bake.
- **`animlib.propose_ops(stage_path, shot, ops, expected_revision, require_integrity=True)`**: the whole batch applies as ONE
  proposal revision or not at all. Stale `expected_revision` → `ProposalError` "STALE"; a refused op → `ProposalOpRefused`
  naming `ops[i]`; with `require_integrity` (default True, lead: "yes") a batch whose resulting proposal fails the integrity
  gate (cycle, deadlock, link problem, newly invalid take) is refused whole. Needs an open proposal (`open_blocking_proposal`).

## USD Stage Convention

Stages created by Theatre follow this prim hierarchy:
```
/world/                         ← default prim
  {scope}/                      ← shot/scene identifier from Context.scope
    chr/                        ← characters (skeletal mesh payloads)
    prp/                        ← props
    fol/                        ← foliage
    env/                        ← environment assembly
    cameras/                    ← camera prims
    lightrig/                   ← lights
```

Stage metadata defaults: Y-up axis, 1.0 metersPerUnit, 24 fps.  
UE uses Z-up/cm — coordinate conversion is handled in `theatre_py/python/utils/usd_conversion_utils.py`.

## Sequence Layer Layout & Skel Binding

A sequence is composed (at runtime — see the note below the tree) from a **scene root** that sublayers a **clips layer** (value-clip orchestration) over a **master** (rig/asset assembly). Each shot is its own layer stack pulled in via value clips.

```
sequences/{seq}/
  {seq}_scene.usda            on disk: subLayers = [master/{seq}_master.usda] only (see note below)
  {seq}_scene_clips.usda      pure Usd.ClipsAPI orchestration ("set1": assetPaths/active/times/manifest)
  {seq}_scene_manifest.usda   value-clip manifest — time-sampled attrs only (rotations, translations)
  master/{seq}_master.usda    rig/prop/env payloads + STATIC skel binding (see below)
  {shot}/{seq}_{shot}.usda    shot root; subLayers = [lay/layout/{ver}/..._lay_{ver}.usda, ../master/{seq}_master.usda]
  {shot}/lay/layout/{ver}/    ..._lay_{ver}.usda (sublayers ..._edits.usda) — per-shot anim payloads + static overrides
  {shot}/clip/{seq}_{shot}_clip.usda   flattened lay → the value-clip asset registered in scene_clips
```

**The clips layer is NOT sublayered into `{seq}_scene.usda` on disk.** Verified 2026-09-30 on `cor/sc_01`: the
file sublayers only master and authors no start/endTimeCode. `stagelib.update_master_clips` writes
`[scene_clips, master]` only when it *creates* the scene layer (`update_master_clips.py:150-155`); an existing file
is left as-is. Opening `{seq}_scene.usda` alone therefore composes the **static master — no animation, no error**.
To assemble the real scene (lead, 2026-09-30): open `{seq}_scene.usda`, then sublayer `{seq}_scene_clips.usda`
into it at index 0, on top of master — in memory, and do not save it. Do the insert **before** handing the layer
to an `AUsdStageActor` (`FindOrOpen` → insert → keep the layer object alive → `SetRootLayer`); inserting into an
already-loaded stage relies on the stage actor's sublayer-insert resync, which is unproven for this path.

**Skel-binding responsibility split (hard rule — do not remix):**

| Layer | Skel content it owns |
|---|---|
| **master** | static binding per char: `rel skel:animationSource` + `def SkelAnimation "Animation" { joints, [scales] }`. Authored by `stagelib.bind_skel_topology_to_master`, called from `primlib.add_asset` for any non-`environments` asset whose payload contains a `UsdSkelRoot` (detected by `querylib.find_skel_root_in_asset`). |
| **lay** | per-shot **payload only**: `over "Animation" (prepend payload = @cache@</Animation>)`. Authored by `animlib.load_skel_anim_to_layer` — no `rel`, no `def SkelAnimation`; those compose down from master. |
| **scene_clips** | nothing skel — pure ClipsAPI. Never author skel topology here. |

The SkelAnimation leaf prim is uniformly named **`Animation`** in every shot, so the manifest is shot-agnostic.

`add_asset` caches the detected SkelRoot suffix as a `custom string theatre:skelRootSuffix` attribute on the slot prim (via `primlib.set_custom_string_attr`, key constant `SKEL_ROOT_SUFFIX_KEY` in `animlib.load_skel_anim_to_layer`). `load_skel_anim_to_layer` reads it back to resolve the leaf; if absent it falls back to a digit-stripping naming convention (`<slot>/<asset_code>/root/Animation`).

**Manifest filtering is mandatory.** `Usd.ClipsAPI.GenerateClipManifestFromLayers` declares *every* authored attr on the clip prims, including static `joints`/`scales` baked into the flattened clip. Both `add_shot_clip` and `update_master_clips` run `stagelib._manifest_utils.filter_manifest_to_animated` (drops attrs with no time samples) then `normalize_manifest` (typeless `def` specs) before export — otherwise `joints`/`scales` resolve from clips and shadow master's static binding.

## Blockout Kit & Tag-Resolve Sweep

Placeholder ("blockout") primitives let layout start before final assets exist, tagged so a later
pass can swap each placeholder for the real published asset.

### Kit content — `Content/BlockoutKit/`

`kit.json` is the single source of truth: `{kitVersion, items: [{name, type, displayName, usda,
thumbnail}]}`, paths relative to the kit root. **No bounds field** — an item's size is read off its
*copied* dprim's authored `extent`, not off the kit. v1 ships **`props` and `characters` only** — no
`foliage`, no `environments`.

Kit items are **`def Xform` wrappers with a same-named `Mesh` child that payloads the geo crate**
(verified at `Content/BlockoutKit/props/cube/geo/cube_gpl.usda:8-14`:
```
def Xform "cube"
{
    def Mesh "cube"(
        payload = @cube_geo.usd@</cube>
    )
    {}
}
```
), never a bare gprim at the payload target. A bare gprim there composes to an **invisible**
prim: the placement slot's local `def Xform` beats the payload's own type in the type-resolution
order. Keep the Xform-wrapper shape — do not "simplify" a kit item flat.

### The `dprims` asset category

A placeholder copy is not a finished asset. It lives at
`{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{name}.usda`, where `RootPath` is
`UTheatreStageSettings::RootPath` (the project's **local** tree) — **not** `PROJECTS_ROOT_DIR`
(`T:`, the managed network publish store for finished assets, which this feature never reads).
`ensure_dprim` refuses to write if the local root resolves to the same location as `T:` (checked by
file identity, not string comparison — a `subst`'d or mapped drive can alias the two).

The payload ref authored for a placed dprim is **relative** (same-volume copy under `RootPath`); the
ref a sweep authors when swapping to a published asset is **absolute** (`T:`, a different volume).
Never derive that choice from whether the two volumes happen to match at runtime — pass it literally.

### The `previz` asset category

An **agent-emitted previz assembly** publishes to
`{RootPath}/{proj}/publish/{props|foliage}/previz/{asset}/`, where `RootPath` is
`UTheatreStageSettings::RootPath` (the project's local tree) — never `PROJECTS_ROOT_DIR` (`T:`).

`previz` occupies the **CATEGORY** slot exactly as `dprims` does, so **`get_asset_path` is
unchanged** — call it with `asset_type="props"` (or `"foliage"`) and `asset_category="previz"`.

Asset type is restricted to **`props` or `foliage`** only —
`utils.path_safety.PREVIZ_ASSET_TYPES` / `assert_previz_asset_type`.

`previz` routes **past `ensure_dprim` entirely** — an assembly is already published by its emitter
before it is ever placed, so there is no copy-on-first-use step.

**`dprims` and `previz` carry OPPOSITE policies, and this is the point of the split.** `dprims` = a
copied kit primitive that intentionally **freezes**, drifting from a newer kit (ADR 44). `previz` =
**overwrite-in-place**, and that overwrite propagates to every placed instance — correct for a
placeholder assembly, since the whole reason to overwrite one is that a human asked to change the
assembly, not one placement of it.

**Superseded by doc 113 / slice B4 (built 2026-11-18, dormant until the scene format is 3).** In
practice the overwrite was never built (`publish_assembly` refuses an existing `v000`). With
`SCENE_FORMAT_VERSION >= 3` (`_wrapper_layers.previz_versioned_layout_enabled`, the one switch):
each publish writes a new immutable `{asset}/v{NNN}/` (staged in `.tmp.v{NNN}.*`, verified, one
rename; interface stamps `customLayerData theatre:previz:layoutVersion = 2`); a managed assembly
(`{asset}/.theatre_sync/`) needs its lock (`utils/sync_lock.py`, twin of showsync's `decide`; no
user identity until slice D1, so managed = refused); the store commit is the launcher's
(`store_commit` in the return, showsync `worktree.publish_assembly_version`). dprims become
content-addressed: `dprims/{name}/{hash16}/` named by `utils/content_digest.py` (twin of showsync
`content_digest`, same golden vector). Legacy flat trees (`{asset}/{asset}.usda`, `dprims/{name}/`)
are read forever and never written again. `add_asset` refuses to place an assembly that has
versioned publishes until pinning (slice C3) exists.

`add_asset`'s blockout guard was **widened, not weakened**: a `theatre:blockoutTag` is valid for
`asset_category` in `{"dprims", "previz"}`. It still raises for any other category, because tagging a
real catalog asset would enter it into a sweep that tries to replace a finished asset.

Published assemblies use the **full studio layout with a `v000` version segment**
(`geo/base/v000/...`, `luk/base/v000/...`, `mat/base/v000/...`); **kit items and copied dprims stay
FLAT** — no `{variant}/{ver}` segments.

Design record: `.crew/design/46-brief-set-design-previz-agent-skills.md` →
`47-architecture-set-design-previz-agent-skills.md` → ADRs `48`, `49`, `50`.

### New handlers

| Handler | Purpose |
|---|---|
| `assetlib.ensure_dprim` | Copy-on-first-use of a kit item's directory into the project's local dprim tree. Never overwrites an existing copy — an already-placed dprim intentionally drifts from a newer kit. Verifies the `theatre:kitVersion` stamp and that every composition dependency resolving *inside* the copied directory actually opens (catches a half-copied/half-synced directory before it becomes an unresolvable payload). |
| `assetlib.get_asset_path` | Gained `base_root="T:"` (default unchanged, so every existing caller is byte-identical). Pass a local project root to address the dprim tree instead of the published store. |
| `primlib.set_prim_transform_on_layer` | Layer-explicit TRS write — authors into a named layer rather than the stage's ambient edit target. Used by the sweep, which must pin every write to master regardless of what the user currently has open. |
| `stagelib.unbind_skel_topology_from_master` | Removes a prior master-side skel binding (`Animation` prim + `skel:animationSource`). Idempotent. Must run before re-binding a slot to a *different* asset — re-binding alone leaves stale `scales` from the outgoing skeleton next to the incoming one's `joints`, and an orphaned `Animation` prim at the old skel-root suffix; neither errors. |
| `querylib.list_blockout_tags` | Read-only census of `theatre:blockoutTag` / `theatre:blockoutState` under `/world/{scope}`, with typo near-miss detection (case collision, one-substitution, string similarity) and an `untagged_dprims` list for prims hand-authored under a `dprims` payload path without ever being tagged. |
| `querylib.plan_blockout_sweep` | Read-only. Evaluates a `{tag: {asset_type, asset_category, asset_name, scale_policy}}` mapping against the tagged prims on a stage and returns a plan plus a `plan_token`. |
| `stagelib.apply_blockout_sweep` | The **only** writing call in the sweep. Re-points each planned prim's payload at its published asset, refreshes the master-side skel binding, optionally authors the planned scale, and marks the prim resolved. See "Mutation classification" note in `.crew/design/41-brief-theatre-mcp-cpp-server.md` — this is the mutating half of the pair. |
| `stagelib.create_assembly_draft` | Creates (or reopens) the draft layer an agent authors a previz assembly into, under `.../previz/{asset}/draft/{asset}_draft.usda`. **Requires a `ruler`** (a queried on-stage measurement or a named real-world prior, with its arithmetic) — refuses to author without one, so an assembly is never sized off nothing. |
| `primlib.add_assembly_part` | Places one blockout kit primitive into an assembly draft, sized by a **cm dimension (`size_cm`), never a scale factor** — the handler measures the copied dprim's own authored extent and solves the scale itself, with a degenerate-axis rule for kit items flat on one axis (e.g. `plane`). |
| `primlib.place_assembly_draft` | Payloads an assembly draft onto a stage as a tagged placeholder in `blockoutState="draft"`, for lead review before publish. Pruned from `list_blockout_tags`' census and excluded from `plan_blockout_sweep`'s sweepable states, so an unapproved draft can never be swept. |
| `stagelib.flatten_assembly` | Flattens an approved draft into the binary crate `publish_assembly` wraps (`Usd.Stage.Flatten()`), strips the baked per-part materials and nested `kind`, and asserts every part resolved to real, non-degenerate geometry before writing — `Flatten()` on an unresolved payload otherwise produces a valid, empty, publishable layer with nothing raising anywhere. |
| `assetlib.publish_assembly` | Publishes the flattened crate around the four-layer wrapper shape (interface → `_base` → `_luk` → `{_gpl,_mat}`) at `v000` under `previz`. Refuses to regenerate an existing `v000` publish pending a lead ruling on back-reference/safe-replace mechanics. |
| `assetlib.author_kit_item` | Wraps a lead-supplied crate into a new flat kit item under `Content/BlockoutKit/` and registers it in `kit.json`. The single most dangerous tool in this design — it is the only handler that writes into git-tracked engine content, and it `rmtree`s an existing item directory when `overwrite=True`. |
| `primlib.set_shot_instance_transform` | Instance-scoped "move/resize one placement in one shot" — the per-placement counterpart to editing the published asset itself. See below for which layer it writes to. |
| `querylib.report_asset_back_references` | Read-only census of every prim/layer under a project's local `publish/` tree that references a given asset (by `references` or `payload` arc), grouped by shot. The content of the HITL prompt before a `v000` overwrite ("this changes N prims in shot_010, M in shot_040"). See below for its under-counting caveat. |

**`set_shot_instance_transform` writes to `..._lay_{ver}_edits.usda`, not `..._lay_{ver}.usda`.**
Lead, 2026-09-11, verbatim: *"ratified, dragging assets around and editing their transforms goes into
edits"*. Reason: `edits` is a SUBLAYER of `lay` (`create_shot.py:63` does `add_sublayer(lay_path,
edits_path, index=0)`), so `lay` is strictly STRONGER, and `enter_shot.py:80` points the stage's edit
target at `edits` — writing to `lay` would silently outrank every artist viewport drag, with no error
and no log.

**`report_asset_back_references` returns `session_layers: [{path, dirty}]` and `may_undercount:
bool`,** flagging layers served from memory rather than read from disk. It deliberately does **not**
reload, because `Reload(force=True)` would discard an artist's unsaved edits. A written pipeline rule
backs this: a sequence is only ever open on ONE artist's machine, so cross-machine divergence is out
of scope; Theatre-plus-a-DCC on one machine is the real case.

Non-dispatchable (underscore-prefixed, not part of the tool surface): `primlib/_payload_authoring.py`,
`primlib/_skel_authoring.py`, `primlib/_xform_authoring.py`, `utils/extent_utils.py`,
`stagelib/_assembly_strip.py`, `stagelib/_wrapper_layers.py`, `stagelib/_shot_layer_paths.py`,
`utils/layer_registry.py`.

Design record: `.crew/design/42-brief-blockout-primitives-and-tag-resolve.md` (brief) →
`.crew/design/43-architecture-blockout-primitives-and-tag-resolve.md` (architecture) →
`.crew/design/44-ADR-dprim-copy-on-first-use-relative-payload.md` and
`.crew/design/45-ADR-ue-basis-scale-on-the-agent-surface.md` (the two one-way doors). The previz
assembly pipeline above continues the same track: `.crew/design/46-brief-set-design-previz-agent-skills.md`
(brief) → `.crew/design/47-architecture-set-design-previz-agent-skills.md` (architecture, **unreviewed —
verify its claims against source before relying on them**) → ADRs `48`, `49`, `50` (all PROPOSED, awaiting
ratification as of 2026-09-12).

## Python Scripts — plugin vs. external `theatre_py` repo

The Python code is split across two locations. **The dispatchable handler libs do NOT live in this plugin** — they live in the external `theatre_py` repo (checked out at `C:\dev\python\theatre_py` on dev machines). `theatre_dispatch._build_index()` resolves them via the **`THEATRE_PY_API` environment variable** (required — the dispatcher raises if it is unset): the variable's value is appended to `sys.path` and libs are imported as `theatre_py.python.<lib>`, so it must point at the directory *containing* the `theatre_py` package (e.g. `C:\dev\python`), not at the repo root itself.

**In the plugin (`Content/Python/scripts/`)** — dispatcher and tooling only:

| Path | Role |
|---|---|
| `theatre_dispatch.py` | The dispatch entry point (see "C++↔Python Bridge") |
| `tools/` | Non-dispatchable: `gen_theatre_api.py` (stub/tool-spec generator), `mock_agent_server.py`, smoke tests |
| `theatre_api.pyi`, `theatre_tools.json` | Generated artifacts (committed to git) |

**In `theatre_py` (`theatre_py/python/`)** — handler libs and shared support code:

| Path | Role |
|---|---|
| `primlib/` | Per-prim atomics — define/delete/duplicate, payloads, transforms, cameras, lights, look-at, custom-string attrs |
| `stagelib/` | Stage & layer ops — create/open layers, sublayers, scopes, shots, clips, metadata, master skel binding; `_manifest_utils.py` (non-dispatchable) holds the shared manifest filter/normalize helpers |
| `animlib/` | Anim takes — create/activate/version, save animation, load skel anim to layer (payload-only) |
| `querylib/` | Read-only queries — bounds, distances, raycast, LOS, camera scoring/placement, scene snapshot, skel-root detection |
| `assetlib/` | Studio asset paths, dprim copy, previz publish; catalog stubs until the warehouse (see Key Patterns) |
| `utils/` | Non-dispatchable shared helpers |

- `config.py` — `get_context()` returns a `Context` dataclass populated from MVL environment variables (`proj_root`, `proj`, `ast_type`, `scope`, `container`, `task`, `step`). Most handlers call this; it raises if required vars are missing. (Lives in `theatre_py/python/`.)
- `utils/usd_utils.py` — `get_stage()`, `create_prim()`, `find_layer()`
- `utils/usd_conversion_utils.py` — UE→USD coordinate helpers
- `utils/ue_bridge.py` — UE editor interop (e.g. `find_stage_actor()`); imports `unreal`, so keep it out of pure-USD atomics

Third-party Python packages (requests, numpy, dateutil, etc.) are bundled in `Content/Python/Lib/site-packages/`.

## Key Patterns

- **USD layer operations** are always done at the SdfLayer level (not via the stage API) when modifying sublayer lists — see `remove_sublayer.py` for the pattern.
- **Asset library = warehouse thin client** (slice 1e, 2026-11-25; contract `.crew/design/134-contract-launcher-theatre-warehouse.md`
  section 3; the records API client was deleted in slice 0). `assetlib/_warehouse.py` makes ONE call,
  `POST {MVL_WAREHOUSE_URL}/http/catalog/get_asset_browser_listing {"project_id": MVL_PROJECT_ID}` with a Cognito ID
  token minted by `assetlib/_auth.py` from the launcher's DPAPI-stored refresh token (REFRESH_TOKEN_AUTH against
  `MVL_COGNITO_REGION` / `MVL_COGNITO_CLIENT_ID`). All four variables are injected by the launcher; a missing one is an
  error naming it - no defaults, hostnames, pool / client ids or table names in theatre_py (a test greps for them). 401 =
  re-mint once + retry once; connect 5 s / read 20 s; the response is cached 30 s per process. `fetch_assets`,
  `fetch_categories_for_type`, `fetch_assets_for_type` (called by C++ by name, signatures and shapes unchanged) derive
  from it; the disk check stays client-side on `DisplayName` but NO LONGER DROPS anything (lead 2026-11-26):
  every record carries `Availability` = `published` (on `T:`), `local` (only under `local_root` =
  `UTheatreStageSettings::RootPath`, passed by C++) or `missing`; the browser greys out `local` / `missing` tiles,
  refuses their drag, and offers "Generate It" (AI Genesis, PREVIEW: badge + notification only, nothing sent) for
  `missing` and "publish it to place it" for `local` (a local-only drop would author a path only that machine has).
  `fetch_assets_for_type` (New Stage dialog) still returns only what exists on `T:`; `proj_code` args are only cross-checked against
  the listing's project (a mismatch raises). Categories come from the listing, so an EMPTY registered category is no
  longer listed. `fetch_assets` records also carry `ThumbnailPath`, and every successful fetch writes the final listing
  to `listing_<MVL_ENV>_<project_id>.json` under `MVL_ASSET_CACHE_DIR` (else `%LOCALAPPDATA%/MihiraTheatre/asset_cache`).
  Editor-only extras: `fetch_assets_cached()` (that file, no network), `fetch_assets_begin()` / `fetch_assets_poll()`
  (one daemon-thread fetch, poll returns `{state, listing, error, seconds}` once). All are agent-refused: agents use the
  warehouse's own catalog tools. `get_asset_path` / `get_type_for_asset` are studio-layout rules with no network.
  `ensure_dprim` is `write-asset` + agent-refused (`add_asset` calls it in-process).
  **Generate It** (doc 135; unbuilt at the time of writing): `generate_session_open` / `_version_begin` / `_version_finish` /
  `_discard_all` / `_approve` (all agent-refused, JSON strings; shared code `assetlib/_generate.py`, the one
  `GENERATABLE_TYPES` list and the one T: writer `publish_to_site`); description via `_warehouse.get_asset_detail`. The agent
  builds into the version's draft with `create_assembly_draft(..., draft_layer=...)` + `add_assembly_part`.
- **Nanite stage meshes collide at full resolution** (2026-11-16): UE builds a Nanite mesh's complex collision from its FALLBACK
  mesh, which the engine reduces heavily, so characters stood on a coarse surface the viewport does not draw (cor sc_05 desert:
  131k-triangle tiles, Nanite above the stage actor's `NaniteTriangleThreshold=7500`; floating over dips, sinking into rises).
  THEATRE edit in `USDImporter/.../USDGeomMeshTranslator.cpp`: CVar `USD.Nanite.FullFallbackForCollision` (engine default 0; hashed
  only when on) keeps 100% of triangles in the fallback of a Nanite mesh WITH collision; `TheatreMeshTranslatorModule` sets it to 1
  at startup and the memo digest carries `FULLFB=`. The navmesh already read the full-res source mesh (`TheatreNavGeometry.cpp`).
  Cost: those meshes' fallback is as big as the source (memory), built once per session.
- **A viewport click on a character selects its SLOT** (2026-11-17, verified on cor sc_05 sh001): UE builds three actors per
  character (slot `hero_1` with no actor of its own, asset root `hero_1/manny`, skeletal-mesh actor `root`).
  `STheatreOutliner::RedirectSkeletalMeshActorSelection` walks the PRIM path up to the OUTERMOST payload-carrying prim (assets
  nest payloads: manny's root payloads its look layer, so "nearest" stops on the asset root) and selects it with
  `SelectGeneratedComponentsAndActors`, the outliner's own call. Before, one hop selected the asset root inside the payload; a
  drag / undo then wrote its transform into the shot's edits, and the scene manifest carried it to every other shot
  (`_manifest_utils.apply_master_defaults` now loads the payloads above declared prims, so such an edit stays in its own shot).
  Outline: the skeletal mesh is on another actor, so the program's `FTheatreSelectionBridge` outlines every mesh attached BELOW a
  selected prim (cross-actor descendants, `IsInSelectedSubtree` override); before, only the click's leftover component selection
  outlined it.
- **`TheatreUsdOutlinerViewModels`** is the only module with `bUseRTTI = true` in its Build.cs — required because its `Private/` sync layer calls the raw `pxr::` OpenUSD C++ API (which relies on `dynamic_cast`/`typeid`), NOT by any UI framework. Keep pxr includes confined to that module's `Private/`; its `Public/` headers compile against `Core` alone, so no other module inherits the RTTI requirement.
- **Outliner panels never touch USD directly** — with one known exception: `STheatreOutliner`'s legacy toolbar bridge (`GetSelectedPrims`/`SetSelectedPrims`, UE wrapper reads only, no pxr, no notices) still serves the module-level duplicate/delete path; converging it onto the store's `Request*` ops is ticketed. All stage sync flows USD notices → `TheatreUsdOutlinerViewModels`' single collector/drain → reconciled batches on one store-level delegate. Panels read `FNodeSnapshot` by node ID via a `FTheatreVmBinding`; session-state edits (visibility, payload) go through `Store->SetVisibility/SetPayloadLoaded` (direct C++ in the sync layer), structural edits (add/delete/duplicate/rename) through `Store->Request*` → `theatre_dispatch` Python atomics, notice-confirmed (never optimistic). Do not add stage reads, USD listeners, or locks to panel widgets.
- **`Sdf`'s layer registry holds only WEAK references** — Theatre's deliberately no-save authoring atomics (`define_prim`, `set_custom_string_attr`, `add_sublayer`, ...) each open a layer, author in memory, and drop the reference, so chaining them lost **every** edit silently, with no exception anywhere (`theatre_py`'s "M3" bug). `stagelib.create_or_open_layer` now **pins** layers for the life of the process (`theatre_py/python/utils/layer_registry.py`): once pinned, every later `Sdf.Layer.FindOrOpen(path)` in that process returns **the same live object**, so chained no-save atomics accumulate on one layer and a single `Save()` persists all of them. **The cost, stated plainly:** a pinned layer will **not** pick up a change made to the file by another process — `layer_registry.reload_pinned` is the supported escape hatch. This is a deliberate trade of visible, recoverable staleness against silent total edit loss.
- **Import previz** (doc 120 slice B2, 2026-12-01; unbuilt at the time of writing): a DCC previz pack (exported by the
  `C:/dev/python/theatre_dcc` add-ons to `{RootPath}/{proj}/interim_packs/<proj>_<scope>_<UTC>/`) -> the open scene.
  **Import Previz button** (2026-12-16, unbuilt at the time of writing): the timeline header in the scene view; lists the
  exports (this scene's newest first, other scenes' in a submenu, Browse...), confirms, then imports - a scene with NO
  shots is built from it, one WITH shots gets its animation as new takes (`TheatrePrevizImport::CanImportNow` picks;
  public API `Theatre/Public/Systems/TheatrePrevizImport.h`, shared with the console twins).
  The same menu offers **Delete N old exports** (keeps each scene's newest 2; `PlanPrune` / `Prune`, console
  `Theatre.Previz.Prune [keep N] [apply]`): exports are regenerable from the .blend and no imported scene references
  them (checked 2026-12-16: no USD under gen63 `work/` or `publish/` names `interim_packs`).
  `Theatre.Previz.List`, `Theatre.Previz.Import <pack>` (`Systems/TheatrePrevizImport.cpp`): Shot Design, scene format 3,
  NO shots yet (re-import is B6). Steps: checks -> `assetlib.publish_previz_pack` (environment = 4x4 terrain tiles +
  assembly in `publish/environments/<env>/`, props AND ground props in content-named folders `publish/props/<env>/<asset>/<hash16>/` (2026-12-09: hash16 =
  `utils/content_digest` of the folder, show sync's name for it; changed content = a new folder, the flat 12-01 layout is
  refused, not upgraded - never released); ground props are referenced
  from the env assembly so they sit under `env/` = choreoGRAPH ground; never overwrites, same content hash reused, a
  show-sync managed environment refused) -> the timeline's own Add Shot per pack shot, ONE apply -> `stagelib.place_previz_pack`
  (master: env + static props with the DCC's exact names via `_place_asset(exact_name=)`, one camera per DCC camera; per
  shot a camera take through `import_camera_take` + the shot's active camera in the scene data; saves master, like
  `add_camera`). B2 exports cameras, shots and everything static; animated props, vehicles, characters are skipped and listed.
  No materials (lead: separate translation pipe).
  **After the import Theatre owns cameras and shots** (lead 2026-12-09): no later import touches them; re-import =
  animation as new takes (B4 / B5). Each shot's scene-data record carries `dcc_source` (`theatre:shot:dccSource:*`: the
  DCC frames it came from; `scene_data.dcc_frame_for_local` maps a local frame = fixed offset, since a resize only moves
  a shot's end); backfill for older imports: `stagelib.record_previz_shot_sources`.
  **Vehicles and animated props** (slice B4, 2026-12-10; built, and the lead re-imported gen63 sc04 with it the same day: "things went well"; scene-view joint playback and the rest pose without a joint take confirmed; pack schema 2,
  read alongside 1): a DCC prp slot holding ONE armature is a vehicle = a rigid skeletal asset (`skeletal_rigid`: a
  SkelRoot `/<asset>/root`, one root joint = the body (the carrier with the most geometry), every other part a joint
  under it, each mesh bound 100% to one joint), published to `publish/props/vehicles/<asset>/<hash16>/` and bound in
  master by `add_asset` like a character. Per shot, ONLY where the shot differs from master: the slot's transform ->
  a prop take (`save_animation(prefix="previz", flatten=False)`), the parts (wheels, rotors, doors) -> a DCC-shaped
  joint take `takes/<slot>/anim/vNNN/{seq}_{shot}_{slot}_anim_vNNN.usdc` payloaded by the lay
  (`load_skel_anim_to_layer`; listed read-only by `discover_dcc_anim_takes`). A rigidly moving object slot = an
  animated prop (static asset + slot takes). One flatten per shot, then one scene-manifest regeneration
  (`stagelib/_previz_anim.py`). **Re-import** = `stagelib.import_previz_animation` / `Theatre.Previz.ReimportAnim
  <pack>`: animation as takes, every take a NEW version, shots mapped by the pack shot CONTAINING their DCC frames
  (names ignored); changed rigs and unmapped shots are listed, never overwritten. A slot the stage LACKS (sc04's
  vehicles, skipped before B4; a prop added in the DCC since) is published and placed in master, then gets its takes
  (lead 2026-12-10: "if something doesn't exist in it, allow the import"); a missing camera or ground prop is only
  listed (cameras are Theatre's; ground props belong to the published environment). Known limit: a slot deleted in
  Theatre on purpose comes back on re-import (nothing records it was placed). Exporter: theatre_dcc
  `core/rigid.py` (math) + `blender_adapter/animated.py` (Blender evaluates drivers / constraints).
- **A drop no longer saves master** (lead 2026-11-30, "yes, apply the drop fix"): `primlib.add_asset` (every C++
  `AddAssetToStage` drop: drag-drop, asset-library statics, blockout kit) authors the payload arc and transform in memory
  (`_place_asset(save_master=False)`, now the default; `True` only for an explicit caller). Before, `add_payload` saved
  master BEFORE the transform was written, so drop -> Ctrl+Z -> quit left an orphan prim at the origin on disk, and the
  save flushed every other unsaved master edit. **Exception:** an asset whose payload holds a `UsdSkelRoot` (characters)
  still saves master through `bind_skel_topology_to_master` -> `build_prim_hierarchy_over` (below); in Shot Design that
  can still leave a character at the origin after undo + quit. Check: `.crew/scripts/dropsave_check/`.
- **`primlib.build_prim_hierarchy_over` SAVES the layer.** It is the documented exception to the house no-save contract (ratified by the lead 2026-09-11 — *"leave it. we need this; probably mark the documentation in a better way."*), not an oversight. Per its own module docstring, **nine handlers compose it and inherit the disk write**: `animlib.create_anim_take`, `animlib.import_camera_animation`, `animlib.load_skel_anim_to_layer`, `animlib.save_animation`, `animlib._bake_active_camera_to_clip`, `primlib.set_camera_intrinsics_on_layer`, `primlib.set_shot_instance_transform`, `stagelib.bind_skel_topology_to_master`, `stagelib._manifest_utils`. Anyone writing a new no-save atomic must not reach for it to build an `over` chain — author the specs directly, or accept and document the save.
  **Caveat found verifying this claim (2026-09-12): `primlib/set_shot_instance_transform.py`'s own body contradicts its inclusion in that list.** An in-code comment there states the handler deliberately does **not** call `build_prim_hierarchy_over` — calling it "would be harmful" and would "silently break this handler's documented does-NOT-save contract" (filed there as "finding F-1") — and the atomic it calls instead (`set_prim_transform_on_layer`) is itself documented as not saving. So, as shipped, `set_shot_instance_transform` does not appear to save via this path at all, which directly contradicts both `build_prim_hierarchy_over`'s own docstring listing it as a composer and this same file's own top-of-file docstring (dated the same day, 2026-09-11, claiming the opposite). This is an unresolved internal inconsistency inside `theatre_py`, not something this documentation pass could adjudicate or fix — flag it to whoever owns that repo before relying on `set_shot_instance_transform`'s save behavior either way.
