# Plan: Remove Environment-Variable Dependencies from Theatre

## Context

Theatre currently requires 8 environment variables to be set before the editor is functional: `PROJECTS_ROOT_DIR`, `MVL_PROJECT`, `MVL_SCOPE`, `MVL_CONTAINER`, `MVL_STEP`, `MVL_task`, `MVL_TYPE`, plus a one-off misspelling `MVL_PROJ`. They're read from 13 C++ sites and 4 Python sites. An end-user can't launch the editor directly — they have to go through `mvlShell`, which injects these vars. That fails for anyone not using the MVL shell, breaks debugging, and makes the plugin unshippable outside MVL.

Every one of these values has a natural home in data we already control: the host project, the scene/shot uassets, USD stage metadata, or `UTheatreStageSettings`. This plan eliminates the env-var reads wholesale and wires each consumer to the right source.

---

## Decisions (locked)

| Env var | New source | Rationale |
|---|---|---|
| `PROJECTS_ROOT_DIR` | `UTheatreStageSettings.RootPath` | Already partially migrated. Per-user developer setting. |
| `MVL_PROJECT` | `FApp::GetProjectName()` | The `.uproject` filename is the project name. Zero configuration. |
| `MVL_SCOPE` | `UTheatreScene.Name` (primary), `_master.usda` defaultPrim child (fallback) | Scene uasset is per-sequence; USD fallback covers first-time creation. |
| Shot name | `UTheatreShots.ShotName` | Already held on the shot uasset. No change to source, just to callers. |
| `MVL_CONTAINER` | *eliminated* | Only gated a check for `== "master"`. Drop the gate entirely — Theatre is always master-shot-editing. |
| `MVL_STEP` | *eliminated* | Only gated `== "lay"`. Drop the gate — "lay" is hardcoded elsewhere anyway. |
| `MVL_task` | *eliminated* | Read, logged, never actually used in control flow. |
| `MVL_TYPE` | *eliminated* | In `Context` but no consumer actually reads `.ast_type`. |
| `MVL_PROJ` (variant) | *eliminated* — was a typo of `MVL_PROJECT` | Consolidate with `MVL_PROJECT`'s new source. |

Python's `config.py` and its `Context` dataclass **are deleted**. C++ passes explicit args through the dispatch payload per-call.

---

## Current Env-Var Footprint (complete inventory)

**C++ sites (13)**:

| File:line | Var | Use |
|---|---|---|
| `Source/Theatre/Private/Systems/TheatreTimeline.cpp:416` | `MVL_SCOPE` | `LoadScene()` asset path |
| `Source/Theatre/Private/Systems/TheatreTimeline.cpp:464` | `MVL_SCOPE` | `CreateScene()` asset path |
| `Source/Theatre/Private/Systems/TheatreTimeline.cpp:568` | `MVL_SCOPE` | `CreateShot()` asset path |
| `Source/Theatre/Private/TheatreStatics.cpp:387` | `MVL_PROJECT` | `GetAssetPath` dispatch arg |
| `Source/Theatre/Private/TheatreStatics.cpp:623-624` | `MVL_PROJECT`, `MVL_SCOPE` | `UpdateMasterClips` dispatch args |
| `Source/Theatre/Private/TimelineObjects/TheatreAnimTake.cpp:44` | `MVL_PROJ` | Anim take path (typo for `MVL_PROJECT`) |
| `Source/TheatreAssetLibrary/Private/AssetLibraryDragDropHelpers.cpp:149` | `MVL_SCOPE` | Drag-drop USD prim path `/world/{scope}/...` |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1191` | `MVL_PROJECT` | `OpenFile()` validation |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1192` | `MVL_SCOPE` | `OpenFile()` validation |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1193` | `MVL_CONTAINER` | `OpenFile()` gate: must be `"master"` |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1207` | `MVL_STEP` | `OpenFile()` gate: must be `"lay"` |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1208` | `MVL_task` | `OpenFile()` non-empty check (unused) |
| `Source/TheatreEditor/Private/TheatreEditor.cpp:1184` | `PROJECTS_ROOT_DIR` | *commented out* — already migrated |

**Python sites (4)**:

| File:line | Var(s) | Use |
|---|---|---|
| `Content/Python/scripts/config.py:26` | all via `get_env()` helper | populates `Context` dataclass |
| `Content/Python/scripts/config.py:36-42` | `PROJECTS_ROOT_DIR`, `MVL_PROJECT`, `MVL_TYPE`, `MVL_SCOPE`, `MVL_CONTAINER`, `MVL_task`, `MVL_STEP` | `get_context()` assembly |
| `Content/Python/scripts/stagelib/create_shot.py:50-52` | `PROJECTS_ROOT_DIR`, `MVL_PROJECT`, `MVL_SCOPE` | direct fallbacks (redundant with `get_context`) |

**Python `get_context()` consumers (8 files)** — all to be rewritten to take explicit args:
- `assetlib/fetch_assets.py`
- `assetlib/fetch_assets_for_type.py`
- `primlib/add_asset_to_stage.py`
- `primlib/add_camera.py`
- `primlib/add_light_to_stage.py`
- `stagelib/create_stage.py`
- `stagelib/ensure_env_assembly.py`
- `stagelib/remove_sublayer.py`

---

## Target Architecture

```
┌──────────────────────────────────────────────────────────────────┐
│ UE side — single helper surface on UTheatreStatics               │
│                                                                  │
│   GetProjectName()          → FApp::GetProjectName()             │
│   GetProjectRoot()          → UTheatreStageSettings::Get().RootPath
│   GetSceneName(Scene)       → Scene->Name (or USD fallback)      │
│   GetSceneNameFromUsd(path) → parses {seq}_master.usda           │
│                                                                  │
│ Every existing env-var read calls one of these four.             │
└──────────────────────────────────────────────────────────────────┘
                              ↓  dispatch payload (explicit args)
┌──────────────────────────────────────────────────────────────────┐
│ Python side — handlers receive project/scope/root as args        │
│                                                                  │
│   No os.environ reads.                                           │
│   No config.py. No Context dataclass. No get_context().          │
└──────────────────────────────────────────────────────────────────┘
```

---

## Phase 1 — C++ Helper Surface (~0.5 day)

### 1.1 New statics on `UTheatreStatics`

File: `Source/Theatre/Public/TheatreStatics.h` — add below the existing utility block (around line 285):

```cpp
    /** Host project name — equivalent to the .uproject filename. */
    static FString GetProjectName();

    /** Project root directory — from UTheatreStageSettings::RootPath. */
    static FString GetProjectRoot();

    /** Scene/sequence name for the given UTheatreScene. Falls back to parsing
     *  the scene's _master.usda if the asset's Name is empty (first-time
     *  creation window). Returns empty string if both sources fail. */
    static FString GetSceneName(const UTheatreScene* Scene);

    /** Parse the scene name out of a _master.usda path on disk. Expected
     *  filename form: {seq}_master.usda. Used as fallback during bootstrap.  */
    static FString GetSceneNameFromUsd(const FString& MasterUsdPath);
```

### 1.2 Implementations

File: `Source/Theatre/Private/TheatreStatics.cpp` — append:

```cpp
FString UTheatreStatics::GetProjectName()
{
    return FApp::GetProjectName();
}

FString UTheatreStatics::GetProjectRoot()
{
    const UTheatreStageSettings* Settings = GetDefault<UTheatreStageSettings>();
    return Settings ? Settings->RootPath.Path : FString();
}

FString UTheatreStatics::GetSceneName(const UTheatreScene* Scene)
{
    if (Scene && !Scene->Name.IsNone())
        return Scene->Name.ToString();

    // Fallback: parse from the scene's master USDA.
    if (Scene && !Scene->MasterPath.IsEmpty())   // MasterPath added in the stage-load plan
        return GetSceneNameFromUsd(Scene->MasterPath);

    return FString();
}

FString UTheatreStatics::GetSceneNameFromUsd(const FString& MasterUsdPath)
{
    // Convention: {seq}_master.usda. Strip the trailing "_master" off the
    // base filename — no USD open needed for the common case.
    const FString Base = FPaths::GetBaseFilename(MasterUsdPath);
    const FString Suffix = TEXT("_master");
    if (Base.EndsWith(Suffix))
        return Base.LeftChop(Suffix.Len());
    return FString();
}
```

Include `#include "Misc/App.h"` at the top of `TheatreStatics.cpp` for `FApp::GetProjectName()`.

---

## Phase 2 — Rewire C++ Call Sites (~1 day)

Every `GetEnvironmentVariable` call below becomes a helper call. No behavior change beyond source-of-truth swap.

### 2.1 `TheatreTimeline.cpp:414-422` (`LoadScene`)

**Before**:

```cpp
bool UTheatreTimeline::LoadScene()
{
    const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));

    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
        return false;
    }
```

**After** — use the currently-loaded level's world to derive a sequence name from whatever scene asset is findable; if none, bail with a user-friendly message.

```cpp
bool UTheatreTimeline::LoadScene()
{
    // Scene/sequence name must be known. Two viable sources, in order:
    //   1. A UTheatreScene asset already referenced by this subsystem (CurrentScene).
    //   2. Parse it out of the USD stage actor's currently-loaded master layer.
    FString SeqName;
    if (CurrentScene)
    {
        SeqName = UTheatreStatics::GetSceneName(CurrentScene);
    }
    if (SeqName.IsEmpty())
    {
        // Bootstrap path: no scene asset yet. Try the USD stage actor.
        for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
        {
            const FString RootPath = It->RootLayer.FilePath;
            SeqName = UTheatreStatics::GetSceneNameFromUsd(RootPath);
            if (!SeqName.IsEmpty()) break;
        }
    }
    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("LoadScene: no sequence name resolvable. Open a stage first or pick a UTheatreScene asset."));
        return false;
    }
```

### 2.2 `TheatreTimeline.cpp:462-469` (`CreateScene`)

**Before**:

```cpp
bool UTheatreTimeline::CreateScene(const FString& SceneAssetPath)
{
    const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
        return false;
    }
```

**After** — take `SeqName` from the asset path that was passed in (that path already encodes the sequence per the naming convention at line 428):

```cpp
bool UTheatreTimeline::CreateScene(const FString& SceneAssetPath)
{
    // SceneAssetPath looks like /Game/sequences/{SeqName}/{SeqName}_master.
    // Strip the package prefix off the last segment.
    const FString AssetLeaf = FPackageName::ObjectPathToObjectName(SceneAssetPath);
    FString SeqName;
    if (!AssetLeaf.Split(TEXT("_master"), &SeqName, nullptr))
        SeqName = AssetLeaf;

    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("CreateScene: could not derive sequence name from asset path '%s'"), *SceneAssetPath);
        return false;
    }
```

### 2.3 `TheatreTimeline.cpp:566-574` (`CreateShot`)

**Before**:

```cpp
TObjectPtr<UTheatreShots> UTheatreTimeline::CreateShot(const FName& ShotName, float ShotDuration)
{
    const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
        return nullptr;
    }
```

**After**:

```cpp
TObjectPtr<UTheatreShots> UTheatreTimeline::CreateShot(const FName& ShotName, float ShotDuration)
{
    const FString SeqName = UTheatreStatics::GetSceneName(CurrentScene);
    if (SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("CreateShot: no current scene. Load or create a scene first."));
        return nullptr;
    }
```

### 2.4 `TheatreStatics.cpp:383-394` (`GetAssetPath`)

**Before**:

```cpp
FString UTheatreStatics::GetAssetPath(const FString& Category, const FString& Type, const FString& AssetName)
{
    TArray<FPythonArg> Args;
    Args.Add(FPythonArg::From(FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"))));
    Args.Add(FPythonArg::From(Category));
    Args.Add(FPythonArg::From(Type));
    Args.Add(FPythonArg::From(AssetName));

    return TheatreExecutePythonCmd(TEXT("get_asset_path"), Args, TMap<FString, FPythonArg>())
        .Replace(TEXT("'"), TEXT("")).Replace(TEXT("\""), TEXT(""));
}
```

**After**:

```cpp
FString UTheatreStatics::GetAssetPath(const FString& Category, const FString& Type, const FString& AssetName)
{
    TArray<FPythonArg> Args;
    Args.Add(FPythonArg::From(GetProjectName()));
    Args.Add(FPythonArg::From(Category));
    Args.Add(FPythonArg::From(Type));
    Args.Add(FPythonArg::From(AssetName));

    return TheatreExecutePythonCmd(TEXT("get_asset_path"), Args, TMap<FString, FPythonArg>())
        .Replace(TEXT("'"), TEXT("")).Replace(TEXT("\""), TEXT(""));
}
```

### 2.5 `TheatreStatics.cpp:616-630` (`UpdateMasterClips`)

**Before**:

```cpp
FString UTheatreStatics::UpdateMasterClips(const UTheatreScene* Scene)
{
    if (!Scene) return FString();

    const UTheatreStageSettings* StageSettings = GetDefault<UTheatreStageSettings>();
    const FString ProjRoot = StageSettings->RootPath.Path;
    const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
    const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));

    if (ProjRoot.IsEmpty() || Proj.IsEmpty() || SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("UpdateMasterClips: missing env vars: MVL_PROJ_ROOT / MVL_PROJECT / MVL_SCOPE"))
        return FString();
    }
    // ... dispatch to python "update_master_clips" with (ProjRoot, Proj, SeqName, Shots) ...
```

**After**:

```cpp
FString UTheatreStatics::UpdateMasterClips(const UTheatreScene* Scene)
{
    if (!Scene) return FString();

    const FString ProjRoot = GetProjectRoot();
    const FString Proj     = GetProjectName();
    const FString SeqName  = GetSceneName(Scene);

    if (ProjRoot.IsEmpty() || SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error,
               TEXT("UpdateMasterClips: missing data — ProjRoot=%s Proj=%s Seq=%s"),
               *ProjRoot, *Proj, *SeqName);
        return FString();
    }
    // ... rest unchanged ...
```

`Proj` from `FApp::GetProjectName()` cannot be empty at editor runtime, so the check collapses to ProjRoot + SeqName.

### 2.6 `TheatreAnimTake.cpp:44`

**Before**:

```cpp
const FString ProjName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJ"));
```

**After** (note: this site was reading a TYPO of `MVL_PROJECT`, which always returned empty in practice — replacing with the intended value):

```cpp
const FString ProjName = UTheatreStatics::GetProjectName();
```

### 2.7 `AssetLibraryDragDropHelpers.cpp:149`

**Before**:

```cpp
FString Path = DraggedItems.Num() > 0
    ? "/world" / FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"))
             / UTheatreStatics::GetTypeForAsset(DraggedItems[0]->Type)
             / (DraggedItems[0]->DisplayName + "1") / "geo"
    : "";
```

**After** — reach into the active `UTheatreTimeline` subsystem for the current scene:

```cpp
FString ScopeName;
if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
    ScopeName = UTheatreStatics::GetSceneName(Timeline->GetCurrentScene());

FString Path = (DraggedItems.Num() > 0 && !ScopeName.IsEmpty())
    ? "/world" / ScopeName
             / UTheatreStatics::GetTypeForAsset(DraggedItems[0]->Type)
             / (DraggedItems[0]->DisplayName + "1") / "geo"
    : "";
```

Add `#include "Systems/TheatreTimeline.h"` and `#include "TheatreStatics.h"` at the top of the .cpp.

### 2.8 `TheatreEditor.cpp:1178-1220` (`OpenFile`)

**Before**:

```cpp
FString FTheatreEditorModule::OpenFile() const
{
    IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();

    const UTheatreStageSettings* StageSettings = GetDefault<UTheatreStageSettings>();
    const FString ProjRoot = StageSettings->RootPath.Path;
    /*const FString ProjRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECTS_ROOT_DIR"));*/
    if (ProjRoot == TEXT("") || ProjRoot.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("No project root defined."));
        return TEXT("");
    }

    const FString ProjName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
    const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
    const FString ShtName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_CONTAINER"));

    if (ProjName.IsEmpty() || SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
        return TEXT("");
    }

    if (ShtName != TEXT("master"))
    {
        UE_LOG(LogTemp, Error, TEXT("We can currently only use Theatre to edit master shots."));
        return TEXT("");
    }

    const FString Step = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_STEP"));
    const FString Task = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_task"));

    if (Step != "lay")
    {
        UE_LOG(LogTemp, Error, TEXT("We can only do layouts in Theatre"));
        return TEXT("");
    }

    if (Task.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Task not set in context."));
        return TEXT("");
    }
    // ... uses ProjRoot + ProjName + SeqName to build default open-dialog path ...
```

**After** — drop the container/step/task gates entirely (they only enforce "we're in master-layout mode," which is Theatre's only mode):

```cpp
FString FTheatreEditorModule::OpenFile() const
{
    IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();

    const FString ProjRoot = UTheatreStatics::GetProjectRoot();
    if (ProjRoot.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("No project root defined. Set it in Project Settings → Theatre Stage Settings → RootPath."));
        return TEXT("");
    }

    const FString ProjName = UTheatreStatics::GetProjectName();
    // SeqName is unknown until a stage is opened; use an empty string to mean
    // "start the open-dialog at the project root" rather than gating on it.
    FString SeqName;
    if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
        SeqName = UTheatreStatics::GetSceneName(Timeline->GetCurrentScene());

    // ... build default path from ProjRoot / ProjName (+ SeqName if non-empty) ...
```

Delete the `ShtName`, `Step`, `Task` blocks and all four `FPlatformMisc::GetEnvironmentVariable` calls.

Add `#include "Systems/TheatreTimeline.h"` and `#include "TheatreStatics.h"` at the top.

---

## Phase 3 — Python Dispatch Plumbing (~0.5 day)

### 3.1 Delete `config.py`

File: `Content/Python/scripts/config.py` — delete the entire file. Remove all imports of `get_context` and `Context` from consumers.

### 3.2 Handler signature changes

Every handler that today calls `get_context()` takes its fields as explicit keyword-only args. Dispatcher in `theatre_dispatch.py` already passes kwargs through — no change needed to the dispatcher itself.

The C++ side is responsible for passing the right kwargs into every `TheatreExecutePythonCmd` call. To keep the call sites terse, add one helper in `TheatreStatics.h` that bundles the common fields:

```cpp
    /** Build the common {proj_root, project, scene} kwargs used by most
     *  Python handlers. Pass the scene explicitly or nullptr when unknown.   */
    static TMap<FString, FPythonArg> BuildContextKwargs(const UTheatreScene* Scene);
```

Implementation:

```cpp
TMap<FString, FPythonArg> UTheatreStatics::BuildContextKwargs(const UTheatreScene* Scene)
{
    TMap<FString, FPythonArg> Kwargs;
    Kwargs.Add(TEXT("proj_root"), FPythonArg::From(GetProjectRoot()));
    Kwargs.Add(TEXT("project"),   FPythonArg::From(GetProjectName()));
    Kwargs.Add(TEXT("scope"),     FPythonArg::From(GetSceneName(Scene)));
    return Kwargs;
}
```

Every existing `TheatreExecutePythonCmd(..., TMap<FString, FPythonArg>())` that previously relied on the handler's internal `get_context()` becomes `TheatreExecutePythonCmd(..., BuildContextKwargs(CurrentScene))`.

### 3.3 Rewrite `create_shot.py:50-58`

**Before**:

```python
def create_shot(proj_root: str,
                shot_name: str,
                start_frame: int = 1001,
                end_frame: int = 1120,
                fps: float = 24.0) -> str:
    # ...
    proj_root = os.environ.get("PROJECTS_ROOT_DIR", "") if proj_root == "" else proj_root
    proj      = os.environ.get("MVL_PROJECT",      "")
    seq_name  = os.environ.get("MVL_SCOPE",        "")

    if not (proj_root and proj and seq_name):
        raise RuntimeError(
            f"Required environment variables not set. "
            f"PROJECTS_ROOT_DIR={proj_root!r}, MVL_PROJECT={proj!r}, MVL_SCOPE={seq_name!r}"
        )
```

**After**:

```python
def create_shot(proj_root: str,
                shot_name: str,
                start_frame: int = 1001,
                end_frame: int = 1120,
                fps: float = 24.0,
                *,
                project: str,
                scope: str) -> str:
    # ...
    if not (proj_root and project and scope):
        raise RuntimeError(
            f"create_shot: missing required args — proj_root={proj_root!r}, "
            f"project={project!r}, scope={scope!r}"
        )
    seq_name = scope
    proj     = project
```

The C++ caller (`TheatreShots.cpp`) passes `project` and `scope` via `BuildContextKwargs(CurrentScene)`.

### 3.4 Rewrite the 8 `get_context()` consumers

Pattern is identical across all 8 files:

**Before** (generic shape):

```python
from ..config import get_context

def fetch_assets(...) -> ...:
    ctx = get_context()
    # uses ctx.proj, ctx.scope, etc.
```

**After**:

```python
def fetch_assets(..., *, proj_root: str, project: str, scope: str) -> ...:
    # uses project, scope directly
```

Apply to each of:
- `assetlib/fetch_assets.py` (uses `.proj`)
- `assetlib/fetch_assets_for_type.py`
- `primlib/add_asset_to_stage.py`
- `primlib/add_camera.py`
- `primlib/add_light_to_stage.py`
- `stagelib/create_stage.py` (uses `.scope` for prim hierarchy naming at line 47–52)
- `stagelib/ensure_env_assembly.py`
- `stagelib/remove_sublayer.py`

`create_stage.py`, for example, changes from:

```python
ctx = get_context()
world   = stage.DefinePrim("/world", "Scope")
seq     = stage.DefinePrim(f"/world/{ctx.scope}", "Scope")
chr     = stage.DefinePrim(f"/world/{ctx.scope}/chr", "Scope")
# ...
```

to:

```python
# scope is now an explicit kwarg
world   = stage.DefinePrim("/world", "Scope")
seq     = stage.DefinePrim(f"/world/{scope}", "Scope")
chr     = stage.DefinePrim(f"/world/{scope}/chr", "Scope")
# ...
```

### 3.5 Update `theatre_dispatch.py` wrappers

Each `_X` wrapper in `theatre_dispatch.py` forwards `**kwargs` already (via the dispatcher's kwarg-expansion at lines 135–141). Only the wrapper bodies whose inner handlers *now* require new kwargs need adjustment — they pass them through:

```python
def _create_stage(stage_path: str,
                  environment: str | None = None,
                  characters: list | None = None,
                  *,
                  proj_root: str = "",
                  project:   str = "",
                  scope:     str = "") -> None:
    from scripts.stagelib.create_stage import create_stage  # type: ignore[import]
    create_stage(stage_path, environment=environment, characters=characters,
                 proj_root=proj_root, project=project, scope=scope)
```

Same pattern for every wrapper whose handler now takes explicit context kwargs.

---

## Phase 4 — Cleanup and Validation (~0.5 day)

### 4.1 Audit sweep

Grep the entire plugin for any remaining readers:

```bash
rg "FPlatformMisc::GetEnvironmentVariable" Source/
rg "os\.environ|getenv" Content/Python/scripts/
rg "MVL_PROJ|MVL_SCOPE|MVL_CONTAINER|MVL_STEP|MVL_task|MVL_TYPE|PROJECTS_ROOT_DIR" .
rg "get_context|from.*config import" Content/Python/scripts/
```

All four must return zero hits except in docstrings/CLAUDE.md history.

### 4.2 CLAUDE.md update

File: `CLAUDE.md` — remove the paragraph documenting `config.py` and its `Context` dataclass (lines describing `get_context()` populated from MVL environment variables). Replace with a one-liner: *"Python handlers receive project/scene/shot context as explicit kwargs passed through the dispatch payload — no environment variables are read."*

### 4.3 Project-settings UX polish (optional, trivial)

In `UTheatreStageSettings`, add a `DisplayName` + `ToolTip` metadata to `RootPath` so the setting is discoverable in Project Settings:

```cpp
UPROPERTY(EditAnywhere, Config, Category = Preview,
          meta=(DisplayName="Projects Root Directory",
                ToolTip="Root directory containing all MVL projects. "
                        "Replaces the former PROJECTS_ROOT_DIR env var."))
FDirectoryPath RootPath;
```

---

## Critical Files

**C++ (modify)**:
- `Source/Theatre/Public/TheatreStatics.h` — Phase 1.1, 3.2
- `Source/Theatre/Private/TheatreStatics.cpp` — Phase 1.2, 2.4, 2.5, 3.2
- `Source/Theatre/Private/Systems/TheatreTimeline.cpp` — Phase 2.1, 2.2, 2.3
- `Source/Theatre/Private/TimelineObjects/TheatreAnimTake.cpp` — Phase 2.6
- `Source/TheatreAssetLibrary/Private/AssetLibraryDragDropHelpers.cpp` — Phase 2.7
- `Source/TheatreEditor/Private/TheatreEditor.cpp` — Phase 2.8
- `Source/Theatre/Public/TheatreStageSettings.h` — Phase 4.3 (optional)

**Python (modify)**:
- `Content/Python/scripts/stagelib/create_shot.py` — Phase 3.3
- `Content/Python/scripts/stagelib/create_stage.py` — Phase 3.4
- `Content/Python/scripts/stagelib/ensure_env_assembly.py` — Phase 3.4
- `Content/Python/scripts/stagelib/remove_sublayer.py` — Phase 3.4
- `Content/Python/scripts/assetlib/fetch_assets.py` — Phase 3.4
- `Content/Python/scripts/assetlib/fetch_assets_for_type.py` — Phase 3.4
- `Content/Python/scripts/primlib/add_asset_to_stage.py` — Phase 3.4
- `Content/Python/scripts/primlib/add_camera.py` — Phase 3.4
- `Content/Python/scripts/primlib/add_light_to_stage.py` — Phase 3.4
- `Content/Python/scripts/theatre_dispatch.py` — Phase 3.5

**Python (delete)**:
- `Content/Python/scripts/config.py` — Phase 3.1

**Documentation**:
- `CLAUDE.md` — Phase 4.2

---

## Verification

1. **Grep sweep**: after all edits, the four grep commands in §4.1 return zero hits. This is the cheapest regression guard.
2. **Fresh-shell smoke test**: launch the editor from a clean shell with NONE of the `MVL_*` env vars set. Open Stage → Create Scene → Create Shot → Save. If any of these fails with "missing env var," the sweep missed a site.
3. **Scene-name fallback test**: delete the `UTheatreScene.Name` value on a test asset (set it to NAME_None); confirm `GetSceneName(Scene)` still returns a valid name by falling back to the USD filename parse.
4. **`.uproject` correctness**: `FApp::GetProjectName()` must match the previous `MVL_PROJECT` value in an MVL project. Quick sanity: `UE_LOG` both values side-by-side in a one-off cheat during Phase 2, remove before merging.
5. **Asset-library drag-drop**: drag an asset onto the viewport while a scene is loaded; confirm the generated USD prim path still reads `/world/{scope}/...`. Before-this-plan the scope came from env; after, from `CurrentScene->Name`.

---

## Risks

- **Hidden consumer I missed**: search tools caught 13 C++ + 4 Python sites, but a code-gen or macro could be reading env vars indirectly. Phase 4's grep sweep is the backstop.
- **`MVL_PROJECT` vs `FApp::GetProjectName()` mismatch**: if MVL historically used a project code distinct from the `.uproject` filename (e.g., `.uproject` is `MihiraEditor.uproject` but `MVL_PROJECT=bhalla`), `FApp::GetProjectName()` returns the wrong value. **Verify on one MVL project before merging.** If they diverge, switch to a `ProjectCode` field on `UTheatreStageSettings` — trivial rework, the helper surface absorbs the change.
- **Scene-name timing**: `LoadScene()` today uses env var to *find* the scene asset. After the change, we need a scene asset to resolve the name — circular. Mitigated in §2.1 by falling back to the USD stage actor's currently-loaded root layer; if no scene is loaded AND no stage is open, the editor has no context and we return an error rather than hanging.
- **Gate removal behavior change**: the existing `MVL_CONTAINER == "master"`, `MVL_STEP == "lay"`, `MVL_task` checks are protective against launching Theatre in a non-master / non-lay context. Removing them lets anyone open Theatre against anything. This is desirable (Theatre should work standalone), but flag to the team before merging.
- **`AssetLibraryDragDropHelpers.cpp` scope lookup**: reaches into `UTheatreTimeline` subsystem. If the subsystem isn't ready at drag time (early editor boot), `GetCurrentScene()` returns null and the drop becomes a no-op. Matches current env-var behavior when vars are empty — no regression.
- **Config.py deletion, external callers**: if any scripts outside `Content/Python/scripts/` import `config.py` (pipeline tools, CI, one-off dev scripts), they break. Search the broader MVL codebase or deprecate with a shim (`config.py` re-exports stubs that raise) for one release cycle.

---

## Effort Estimate

- **Phase 1** (helper statics): ~0.5 person-day.
- **Phase 2** (rewire 13 C++ sites): ~1 person-day.
- **Phase 3** (Python handlers + dispatch kwargs): ~0.5 person-day.
- **Phase 4** (audit + docs): ~0.5 person-day.
- **Total**: ~2.5 person-days. Low-risk; each phase is independently revertible. Ship as a single PR after the grep sweep is clean.
