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

### Adding a new command (auto-discovery — no manual registry)

Handlers are discovered automatically by `theatre_dispatch._build_index()`, which appends the `THEATRE_PY_API` environment variable to `sys.path` and walks the lib subpackages in `_LIBS = ("primlib", "animlib", "assetlib", "stagelib", "querylib")` inside the **external `theatre_py` repo** (see "Python Scripts" below — the libs do not live in this plugin). There is **no** `_REGISTRY` and no thin wrappers — that older pattern is gone.

1. Create `theatre_py/python/<lib>/<cmd_name>.py` in the appropriate subpackage of the `theatre_py` repo. The module **stem must match the public function name** (`add_camera.py` → `def add_camera(...)`); the dispatcher resolves `cmd → theatre_py.python.<lib>.<cmd>.<cmd>`. Modules/files starting with `_` are skipped.
2. Commands are callable bare (`add_camera`) or namespaced (`primlib.add_camera`). If the same stem exists in two libs, the bare name becomes ambiguous and the dispatcher raises — callers must use the `lib.cmd` form.
3. (Optional) Add a `static` method on `UTheatreStatics` that calls `TheatreExecutePythonCmd` with the new `cmd` string, if C++ needs to invoke it directly.

`_build_index()` is filesystem-only (`pkgutil.iter_modules`) — it does **not** execute module bodies. Module bodies are imported lazily on first dispatch. All `pxr` imports must still be lazy (inside the handler body), not at module level.

**Generated artifacts.** On import, `theatre_dispatch` calls `scripts.tools.gen_theatre_api` to regenerate `theatre_api.pyi` (IDE stub) and `theatre_tools.json` (OpenAI function-calling tool spec for the agent's `bind_tools()`) whenever a lib module is newer than the artifacts. Both are committed to git, so a changed tool surface shows up as a diff — re-run `generate()` if needed.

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

All conversions live in `theatre_py/python/utils/usd_conversion_utils.py`:

| Helper | Purpose |
|---|---|
| `ue_loc_to_usd` / `usd_loc_to_ue` | Position vectors |
| `ue_dir_to_usd` / `usd_dir_to_ue` | Direction vectors (no length scaling) |
| `ue_rot_to_usd_cam` / `usd_cam_rot_to_ue` | Camera orientations (includes local-axis remap) |
| `ue_rot_to_usd_world` / `usd_world_rot_to_ue` | Non-camera orientations (handedness flip only) |
| `usd_aabb_to_ue` | Axis-aligned bounds |
| `usd_length_to_ue_cm`, `ue_mm_to_usd_length`, `usd_length_to_ue_mm` | Scalar lengths |

When writing a new handler that takes or returns spatial data, **convert at the boundary**: decode UE inputs into USD-native at the top of the function, do all USD work in USD-native, encode USD outputs back to UE just before returning. Camera-aware paths (`set_prim_transform`, `get_prim_transform`) branch on `prim.IsA(UsdGeom.Camera)` to pick the right rotation conversion.

## Agent Stack

The autonomous-agent flow has two halves that talk over localhost HTTP:

- **Editor → agent host (outbound).** The in-editor chat panel (`STheatreAgentChat` / `STheatreViewportAgentChat` in `TheatreEditor`, tab wired in `TheatreTabFactory`) POSTs user prompts to `UTheatreAgentSettings::ChatBackendUrl`. The host streams back **NDJSON** (one JSON object per line) with `type` ∈ `assistant_text`, `tool_call`, `tool_result`, `delegate`, `error`, `final`. A `final` carries `status: "ok"` or `status: "clarification_needed"` (human-in-the-loop — the panel renders the `clarification.questions` and waits for the user).
- **Agent host → editor (inbound tools).** `TheatreAgentBridge` (`FTheatreAgentBridgeModule`) runs an HTTP server on `UTheatreAgentSettings::ToolBridgePort` (localhost) exposing `POST /exec` (`{"cmd","args","kwargs"}` → forwarded verbatim to `theatre_dispatch`, wrapped as `{"ok","result"}`) and `GET /healthz`. Every `/exec` call hops to the **game thread** via `AsyncTask` before touching Python/USD — they are not thread-safe.

Both URLs/ports are configured under **Project Settings → Plugins → Theatre Agents** (`UTheatreAgentSettings`, `Config = Editor`).

**Local testing without a real agent:** run `Content/Python/scripts/tools/mock_agent_server.py [port]` (default 8765), point `ChatBackendUrl` at `http://localhost:<port>/chat`, and drive scripted responses (normal / tool-call / clarification / error) from the control panel at `http://localhost:<port>/control`.

Agent names seen in the protocol (`Jeeves`, `Niepce`, …) are individual agents in the host's multi-agent graph; `delegate` events represent one handing a subtask to another.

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

A sequence is composed from a **scene root** that sublayers a **clips layer** (value-clip orchestration) over a **master** (rig/asset assembly). Each shot is its own layer stack pulled in via value clips.

```
sequences/{seq}/
  {seq}_scene.usda            subLayers = [{seq}_scene_clips.usda, master/{seq}_master.usda]
  {seq}_scene_clips.usda      pure Usd.ClipsAPI orchestration ("set1": assetPaths/active/times/manifest)
  {seq}_scene_manifest.usda   value-clip manifest — time-sampled attrs only (rotations, translations)
  master/{seq}_master.usda    rig/prop/env payloads + STATIC skel binding (see below)
  {shot}/{seq}_{shot}.usda    shot root; subLayers = [lay/layout/{ver}/..._lay_{ver}.usda, ../master/{seq}_master.usda]
  {shot}/lay/layout/{ver}/    ..._lay_{ver}.usda (sublayers ..._edits.usda) — per-shot anim payloads + static overrides
  {shot}/clip/{seq}_{shot}_clip.usda   flattened lay → the value-clip asset registered in scene_clips
```

**Skel-binding responsibility split (hard rule — do not remix):**

| Layer | Skel content it owns |
|---|---|
| **master** | static binding per char: `rel skel:animationSource` + `def SkelAnimation "Animation" { joints, [scales] }`. Authored by `stagelib.bind_skel_topology_to_master`, called from `primlib.add_asset` for any non-`environments` asset whose payload contains a `UsdSkelRoot` (detected by `querylib.find_skel_root_in_asset`). |
| **lay** | per-shot **payload only**: `over "Animation" (prepend payload = @cache@</Animation>)`. Authored by `animlib.load_skel_anim_to_layer` — no `rel`, no `def SkelAnimation`; those compose down from master. |
| **scene_clips** | nothing skel — pure ClipsAPI. Never author skel topology here. |

The SkelAnimation leaf prim is uniformly named **`Animation`** in every shot, so the manifest is shot-agnostic.

`add_asset` caches the detected SkelRoot suffix as a `custom string theatre:skelRootSuffix` attribute on the slot prim (via `primlib.set_custom_string_attr`, key constant `SKEL_ROOT_SUFFIX_KEY` in `animlib.load_skel_anim_to_layer`). `load_skel_anim_to_layer` reads it back to resolve the leaf; if absent it falls back to a digit-stripping naming convention (`<slot>/<asset_code>/root/Animation`).

**Manifest filtering is mandatory.** `Usd.ClipsAPI.GenerateClipManifestFromLayers` declares *every* authored attr on the clip prims, including static `joints`/`scales` baked into the flattened clip. Both `add_shot_clip` and `update_master_clips` run `stagelib._manifest_utils.filter_manifest_to_animated` (drops attrs with no time samples) then `normalize_manifest` (typeless `def` specs) before export — otherwise `joints`/`scales` resolve from clips and shadow master's static binding.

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
| `assetlib/` | HTTP asset-catalog queries (types, categories, assets, paths) |
| `utils/` | Non-dispatchable shared helpers |

- `config.py` — `get_context()` returns a `Context` dataclass populated from MVL environment variables (`proj_root`, `proj`, `ast_type`, `scope`, `container`, `task`, `step`). Most handlers call this; it raises if required vars are missing. (Lives in `theatre_py/python/`.)
- `utils/usd_utils.py` — `get_stage()`, `create_prim()`, `find_layer()`
- `utils/usd_conversion_utils.py` — UE→USD coordinate helpers
- `utils/ue_bridge.py` — UE editor interop (e.g. `find_stage_actor()`); imports `unreal`, so keep it out of pure-USD atomics

Third-party Python packages (requests, numpy, dateutil, etc.) are bundled in `Content/Python/Lib/site-packages/`.

## Key Patterns

- **USD layer operations** are always done at the SdfLayer level (not via the stage API) when modifying sublayer lists — see `remove_sublayer.py` for the pattern.
- **Asset library** queries go through HTTP to an external catalog service; see `fetch_from_api.py`. The asset path root is `T:` (network drive).
- **`TheatreUsdOutlinerViewModels`** is the only module with `bUseRTTI = true` in its Build.cs — required because its `Private/` sync layer calls the raw `pxr::` OpenUSD C++ API (which relies on `dynamic_cast`/`typeid`), NOT by any UI framework. Keep pxr includes confined to that module's `Private/`; its `Public/` headers compile against `Core` alone, so no other module inherits the RTTI requirement.
- **Outliner panels never touch USD directly** — with one known exception: `STheatreOutliner`'s legacy toolbar bridge (`GetSelectedPrims`/`SetSelectedPrims`, UE wrapper reads only, no pxr, no notices) still serves the module-level duplicate/delete path; converging it onto the store's `Request*` ops is ticketed. All stage sync flows USD notices → `TheatreUsdOutlinerViewModels`' single collector/drain → reconciled batches on one store-level delegate. Panels read `FNodeSnapshot` by node ID via a `FTheatreVmBinding`; session-state edits (visibility, payload) go through `Store->SetVisibility/SetPayloadLoaded` (direct C++ in the sync layer), structural edits (add/delete/duplicate/rename) through `Store->Request*` → `theatre_dispatch` Python atomics, notice-confirmed (never optimistic). Do not add stage reads, USD listeners, or locks to panel widgets.
