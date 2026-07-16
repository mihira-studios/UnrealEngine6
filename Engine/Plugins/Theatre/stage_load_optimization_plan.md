# Stage Load Optimization — Persistent Root + Three-Mode Machine

## Context

Every TheatreTimeline user action (create shot, activate/deactivate take, save animation, switch mode) today triggers 3–4 full USD stage reloads, because Python handlers call `Usd.Stage.Open` directly and C++ call sites force `SetRootLayer`. With heavy assets each reload costs seconds.

The fix is an architectural shift driven by the user's preferred workflow: **the master layer is the permanent authoring target**, and mode switches become sublayer mutations on a single, persistent stage. UE's `AUsdStageActor` already emits a **scoped resync** (not a full rebuild) when sublayers change on the loaded stage — see `Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp:1064-1117` (`OnSdfLayersChanged`) and `:1304+` (`OnUsdObjectsChanged` → `RebuildCacheForSubtrees` → `UpdatePrim(bIsResync=true)`). Current code defeats this by explicitly detaching and reattaching `RootLayer`.

Outcome: the editor starts blank; "Open Stage" loads a thin on-disk root with master sublayered and never touches `SetRootLayer` again for the session. Three explicit modes are expressed purely as sublayer mutations inside `Sdf.ChangeBlock`s.

Scope covers all three phases. Phase 0 is Python-only hot-fixes that ship independently. Phase 1 is the architectural core. Phase 2 is an optional MuteLayer refinement for takes.

**Out of scope by user direction**: the timeline lock in Shot mode. Shot double-click behavior while already in Shot mode is explicitly excluded from this plan.

---

## Target Topology

**Root**: `{seq}_scene.usda` — thin on-disk file, contains only a sublayer list, authored once at stage creation.

**Why thin on-disk over anonymous root**: `AUsdStageActor.RootLayer` is an `FFilePath` — the UE level file persists it between editor sessions. Anonymous layer identifiers (`anon:0xNNN:`) don't survive reopen; the actor's serialized path would point at a stale ID. A thin file also lets external DCCs (usdview/Houdini) inspect the assembled scene. Cost: one ~200-byte file per sequence.

**Authoring target (`Stage.SetEditTarget`)**: `{seq}_master.usda` at all times *except* Shot mode, where it is the shot's lay layer.

**Sublayer stack per mode** (index 0 = strongest):

| Mode | `RootLayer.subLayerPaths` | Edit target |
|---|---|---|
| MasterEdit | `[{seq}_master.usda]` | master |
| SceneDesign | `[{seq}_scene_clips.usda, {seq}_master.usda]` | master |
| Shot | `[{seq}_{shot}_lay_vNNN.usda, {seq}_master.usda]` | lay |

**Transitions** (all inside one `Sdf.ChangeBlock`, no `SetRootLayer`):

- `OpenStage` (one-time per session): create/find `{seq}_scene.usda` with `[{seq}_master.usda]`; call `SetRootLayer` once → lands in **MasterEdit**.
- `EnterSceneDesign`: if `{seq}_scene_clips.usda` missing, create empty; insert at index 0.
- `EnterShot(shot)`: remove scene_clips sublayer, insert shot lay at index 0.
- `ExitShot`: save lay (+ its sublayers) → offline-bake lay into a value clip → upsert the clip entry into `{seq}_scene_clips.usda` → remove lay sublayer → re-insert scene_clips → land in **SceneDesign**.

---

## Phase 0 — Python Hot-Fixes (ship first, ~1–2 days)

Plumbing cleanups. Independent of Phase 1. Still correct after it lands.

### 0.1 `Content/Python/scripts/animlib/activate_take.py`

**Before** (lines 29–44): detaches `RootLayer`, mutates, reattaches on next tick.

```python
    stage_actor = _find_stage_actor()
    current_root = stage_actor.get_editor_property("RootLayer") if stage_actor else None

    if stage_actor:
        stage_actor.set_editor_property("RootLayer", "")

    with Sdf.ChangeBlock():
        layout_lyr.subLayerPaths.insert(0, rel)

    layout_lyr.Save()

    if stage_actor and current_root:
        def _reload(dt, _actor=stage_actor, _root=current_root):
            _actor.set_editor_property("RootLayer", _root)

        unreal.register_slate_post_tick_callback(_reload)
```

**After**: drop detach/reattach; the UE listener auto-resyncs on sublayer change.

```python
    with Sdf.ChangeBlock():
        layout_lyr.subLayerPaths.insert(0, rel)

    layout_lyr.Save()
```

Remove unused `import unreal` and `_find_stage_actor()` helper from this file.

### 0.2 `Content/Python/scripts/animlib/deactivate_take.py`

**Before** (lines 30–45): same detach/reattach pattern.

```python
    stage_actor = _find_stage_actor()
    current_root = stage_actor.get_editor_property("RootLayer") if stage_actor else None

    if stage_actor:
        stage_actor.set_editor_property("RootLayer", "")

    paths.remove(rel)
    layout_lyr.subLayerPaths = paths

    layout_lyr.Save()

    if stage_actor and current_root:
        def _reload(dt, _actor=stage_actor, _root=current_root):
            _actor.set_editor_property("RootLayer", _root)

        unreal.register_slate_post_tick_callback(_reload)
```

**After**:

```python
    paths.remove(rel)
    layout_lyr.subLayerPaths = paths

    layout_lyr.Save()
```

Remove unused `import unreal` and `_find_stage_actor()` helper.

### 0.3 `Content/Python/scripts/animlib/save_animation.py`

**Before** (lines 118–139):

```python
    if take_rel not in list(layout_lyr.subLayerPaths):
        stage_actor = _find_stage_actor()
        current_root = stage_actor.get_editor_property("RootLayer") if stage_actor else None

        if stage_actor:
            stage_actor.set_editor_property("RootLayer", "")

        with Sdf.ChangeBlock():
            layout_lyr.subLayerPaths.insert(0, take_rel)

        layout_lyr.Save()

        # After modifying the layout layer, regenerate the flattened value clip
        # we need for playback.
        from ..stagelib.flatten_stage_for_clip import flatten_stage_for_clip
        flatten_stage_for_clip(layout_layer_path)

        if stage_actor and current_root:
            def _reload(dt, _actor=stage_actor, _root=current_root):
                _actor.set_editor_property("RootLayer", _root)

            unreal.register_slate_post_tick_callback(_reload)
```

**After**:

```python
    if take_rel not in list(layout_lyr.subLayerPaths):
        with Sdf.ChangeBlock():
            layout_lyr.subLayerPaths.insert(0, take_rel)

        layout_lyr.Save()

        from ..stagelib.flatten_stage_for_clip import flatten_stage_for_clip
        flatten_stage_for_clip(layout_layer_path)
```

Remove unused `import unreal` and `_find_stage_actor()` helper.

### 0.4 `Content/Python/scripts/stagelib/create_shot.py:137-150`

**Before**: opens the composed stage just to author metadata.

```python
    # ------------------------------------------------------------------
    # Stage metadata — open the composed stage and author into root layer
    # ------------------------------------------------------------------
    stage = Usd.Stage.Open(str(sht_lyr_path))
    if not stage:
        raise RuntimeError(f"Could not open composed stage for: {sht_lyr_path}")

    stage.SetStartTimeCode(float(start_frame))
    stage.SetEndTimeCode(float(end_frame))
    stage.SetTimeCodesPerSecond(fps)
    UsdGeom.SetStageMetersPerUnit(stage, 1.0)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)

    stage.GetRootLayer().Save()
```

**After**: author directly on the already-in-scope `sht_lyr`. No stage composition.

```python
    # ------------------------------------------------------------------
    # Stage metadata — author directly onto the shot root layer.
    # No Stage.Open required; Sdf.Layer has all the metadata setters.
    # ------------------------------------------------------------------
    sht_lyr.startTimeCode       = float(start_frame)
    sht_lyr.endTimeCode         = float(end_frame)
    sht_lyr.timeCodesPerSecond  = float(fps)
    sht_lyr.framesPerSecond     = float(fps)
    sht_lyr.metersPerUnit       = 1.0
    sht_lyr.upAxis              = "Y"

    sht_lyr.Save()
```

Remove the `from pxr import Usd, UsdGeom` and keep `from pxr import Sdf` only (UsdGeom no longer needed here).

### 0.5 `Content/Python/scripts/stagelib/flatten_stage_for_clip.py:17`

**Before**:

```python
    stage = Usd.Stage.Open(stage_path)
    if not stage:
        raise RuntimeError(f"Could not open stage at {stage_path}")
```

**After**: route through cache.

```python
    from ..utils.usd_utils import get_stage
    stage = get_stage(stage_path)
```

### 0.6 `Content/Python/scripts/stagelib/update_master_clips.py:86`

**Before**: re-opens the clips layer by path after just creating it.

```python
    # Open as a stage so we can use the Usd.ClipsAPI high-level interface.
    tmp_stage = Usd.Stage.Open(str(clips_path))
    if not tmp_stage:
        return ""
```

**After**: open the already-in-scope `clips_layer` directly.

```python
    tmp_stage = Usd.Stage.Open(clips_layer)
    if not tmp_stage:
        return ""
```

(`Usd.Stage.Open(Sdf.Layer)` is the layer-overload — no filesystem round trip.)

### 0.7 `Content/Python/scripts/stagelib/update_master_clips.py:99`

**Before**: duplicate layers hit `FindOrOpen` repeatedly.

```python
    clip_layers = [Sdf.Layer.FindOrOpen(str(seq_dir / p)) for p in asset_paths]
```

**After**: dedup by realpath while preserving `asset_paths` ordering (positions are meaningful — `SetClipActive` indexes by position, so `asset_paths` must stay). Only the `clip_layers` list passed to `GenerateClipManifestFromLayers` gets deduped:

```python
    # Dedup layers by realpath (manifest generation doesn't care about order,
    # only the union of prims). asset_paths itself must stay 1:1 with `active`
    # since SetClipActive is position-indexed.
    seen: set[str] = set()
    clip_layers = []
    for p in asset_paths:
        lyr = Sdf.Layer.FindOrOpen(str(seq_dir / p))
        if not lyr:
            continue
        key = lyr.realPath or lyr.identifier
        if key in seen:
            continue
        seen.add(key)
        clip_layers.append(lyr)
```

### 0.8 `Content/Python/scripts/primlib/delete_asset.py` + `duplicate_asset.py`

**Before** (both files): direct `Usd.Stage.Open`.

```python
    stage = Usd.Stage.Open(src_stage)
    if not stage:
        raise RuntimeError(f"Could not open stage at {src_stage}")
```

**After** (both files):

```python
    from ..utils.usd_utils import get_stage
    stage = get_stage(src_stage)
```

Drop the import of `Usd` where no longer needed; keep `Sdf`.

### Phase 0 impact

A `create_shot → activate_take → save_animation` sequence drops from ~6–7 rebuilds to ~2.

---

## Phase 1 — Three-Mode State Machine + Persistent Root (~4–6 days)

### 1.0 Empirical gate — CONFIRMED (2026-04-24)

Verified on the live editor: mutating `RootLayer.subLayerPaths` on an already-loaded stage triggers a scoped resync — UE materializes the new sublayer's prims as components without any `SetRootLayer` call. Phase 1's architectural premise holds.

Reference experiment (for reproduction if engine version changes):

```python
import unreal
from pxr import Sdf, Usd

stage_actor = next(a for a in unreal.EditorLevelLibrary.get_all_level_actors()
                   if isinstance(a, unreal.UsdStageActor))
root_layer = Sdf.Layer.FindOrOpen(stage_actor.get_editor_property("RootLayer").file_path)

with Sdf.ChangeBlock():
    root_layer.subLayerPaths.insert(0, "<relative_path_to_shot_lay>.usda")
root_layer.Save()
# UE materializes the shot's prims without SetRootLayer.
```

### 1.1 Data model — `UTheatreScene`

File: `Source/Theatre/Public/TimelineObjects/TheatreScene.h:20-66`

Today it holds only `FString UsdStagePath`. Extend:

```cpp
UCLASS()
class THEATRE_API UTheatreScene : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category="Theatre|Layers")
    FString SceneRootPath;      // {seq}_scene.usda (thin persistent root)

    UPROPERTY(EditAnywhere, Category="Theatre|Layers")
    FString MasterPath;         // {seq}_master.usda (authoring target)

    UPROPERTY(EditAnywhere, Category="Theatre|Layers")
    FString SceneClipsPath;     // {seq}_scene_clips.usda

    // DEPRECATED: retained for migration; aliased to SceneRootPath in PostLoad.
    UPROPERTY(EditAnywhere, Category="Theatre|Layers", meta=(DeprecatedProperty))
    FString UsdStagePath;

    // ... existing shot-list, frame range, name members ...

    virtual void PostLoad() override;
};
```

**Migration (`TheatreScene.cpp`)**: on first load of an older asset, derive the split paths by convention:

```cpp
void UTheatreScene::PostLoad()
{
    Super::PostLoad();

    if (SceneRootPath.IsEmpty() && !UsdStagePath.IsEmpty())
    {
        SceneRootPath = UsdStagePath;
        const FString SeqDir = FPaths::GetPath(UsdStagePath);
        const FString SeqName = FPaths::GetBaseFilename(UsdStagePath);
        // Convention: <seq_dir>/<seq>_scene.usda, <seq>_scene_clips.usda,
        //             <seq_dir>/master/lay/layout/<seq>_master.usda
        MasterPath      = FPaths::Combine(SeqDir, TEXT("master"), TEXT("lay"), TEXT("layout"),
                                          FString::Printf(TEXT("%s_master.usda"),
                                                          *SeqName.LeftChop(FString(TEXT("_scene")).Len())));
        SceneClipsPath  = FPaths::Combine(SeqDir, FString::Printf(TEXT("%s_clips.usda"),
                                          *SeqName));
        MarkPackageDirty();
    }
}
```

### 1.2 Mode enum + state removal

File: `Source/Theatre/Public/Systems/TheatreTimeline.h`

Replace `bool bIsInSceneMode = true;` (line 202) with an explicit enum:

```cpp
UENUM(BlueprintType)
enum class ETheatreEditorMode : uint8
{
    None        UMETA(DisplayName="None (no stage loaded)"),
    MasterEdit  UMETA(DisplayName="Master Edit"),
    SceneDesign UMETA(DisplayName="Scene Design"),
    Shot        UMETA(DisplayName="Shot"),
};

UCLASS()
class THEATRE_API UTheatreTimeline : public UEditorSubsystem
{
    GENERATED_BODY()
public:
    // ...
    UPROPERTY(BlueprintReadOnly, Category="Theatre|Mode")
    ETheatreEditorMode CurrentMode = ETheatreEditorMode::None;

    // Delegate fired when CurrentMode changes — toolbar listens on this
    // to refresh the mode label/buttons.
    DECLARE_MULTICAST_DELEGATE_OneParam(FOnTheatreModeChanged, ETheatreEditorMode);
    FOnTheatreModeChanged OnModeChanged;
    // ...
};
```

Delete the unused `bool bIsInSceneMode = true;` and `bool bEvaluatingScene = false;` — they were never referenced in the .cpp.

### 1.3 New mode-switch statics on `UTheatreStatics`

File: `Source/Theatre/Public/TheatreStatics.h` — add after `OpenStage` (around line 237):

```cpp
    /** Find-or-create {seq}_scene.usda with [master] sublayered, set as RootLayer
     *  exactly once for the session. Lands the editor in MasterEdit mode.
     *  Returns the resolved scene root path, or an empty string on failure.   */
    static FString OpenStage(AUsdStageActor* StageActor,
                             const FString& SceneRootPath,
                             const FString& MasterPath);

    /** Strip scene_clips / shot lay (if any), leave [master]. Edit target = master. */
    static void EnterMasterEdit(AUsdStageActor* StageActor,
                                const FString& MasterPath);

    /** Sublayer stack = [scene_clips, master]. Creates scene_clips if missing.
     *  Edit target = master.                                                   */
    static void EnterSceneDesign(AUsdStageActor* StageActor,
                                 const FString& MasterPath,
                                 const FString& SceneClipsPath);

    /** Remove scene_clips, insert shot lay. Edit target = shot lay.            */
    static void EnterShotMode(AUsdStageActor* StageActor,
                              const FString& ShotLayPath,
                              const FString& SceneClipsPath,
                              const FString& MasterPath);

    /** Save lay + its sublayers, bake lay → value clip, upsert into scene_clips,
     *  remove lay sublayer, insert scene_clips, edit target = master. Returns to
     *  SceneDesign mode.                                                       */
    static void ExitShotMode(AUsdStageActor* StageActor,
                             const FString& ShotLayPath,
                             const FString& SceneClipsPath,
                             const FString& MasterPath);
```

Rewrite `OpenStage` is a redeclaration of the existing single-arg `OpenStage(const FString&)` (line 237) — either delete the old one or keep as a shim that calls the new form.

### 1.4 `UTheatreStatics` implementation

File: `Source/Theatre/Private/TheatreStatics.cpp` — each static delegates to Python via the dispatch system (pattern mirrors existing helpers like `CreateStage`). Example for `EnterShotMode`:

```cpp
void UTheatreStatics::EnterShotMode(AUsdStageActor* StageActor,
                                    const FString& ShotLayPath,
                                    const FString& SceneClipsPath,
                                    const FString& MasterPath)
{
    if (!StageActor)
    {
        UE_LOG(LogTemp, Error, TEXT("EnterShotMode: null StageActor"));
        return;
    }

    TheatreExecutePythonCmd(
        TEXT("enter_shot"),
        {
            FPythonArg::From(ShotLayPath),
            FPythonArg::From(SceneClipsPath),
            FPythonArg::From(MasterPath),
        },
        {}
    );

    // Edit target — pick the lay layer from the live layer stack.
    UE::FUsdStage Stage = StageActor->GetUsdStage();
    for (const UE::FSdfLayer& Layer : Stage.GetLayerStack())
    {
        if (Layer.GetIdentifier().EndsWith(FPaths::GetCleanFilename(ShotLayPath)))
        {
            Stage.SetEditTarget(Layer);
            break;
        }
    }
}
```

`ExitShotMode`, `EnterSceneDesign`, `EnterMasterEdit` follow the same shape: one `TheatreExecutePythonCmd` call for the sublayer mutation + disk work, then a UE-side `SetEditTarget` loop over `GetLayerStack()`.

The `OpenStage` two-arg form is the only one that keeps a `SetRootLayer` call — and only on first-time open:

```cpp
FString UTheatreStatics::OpenStage(AUsdStageActor* StageActor,
                                   const FString& SceneRootPath,
                                   const FString& MasterPath)
{
    if (!StageActor)
        return FString();

    // Python step: find-or-create SceneRootPath with [MasterPath] as sublayers.
    const FString ResolvedPath = TheatreExecutePythonCmd(
        TEXT("open_stage"),
        { FPythonArg::From(SceneRootPath), FPythonArg::From(MasterPath) },
        {}
    );

    // Only call SetRootLayer if not already pointing at the scene root.
    const FString CurrentRoot = StageActor->RootLayer.FilePath;
    if (CurrentRoot != ResolvedPath)
    {
        StageActor->GetUsdStage().GetRootLayer().Save();
        StageActor->SetRootLayer(ResolvedPath);
        StageActor->SetStageState(EUsdStageState::OpenedAndLoaded);
    }

    // Edit target = master, even on first open.
    UE::FUsdStage Stage = StageActor->GetUsdStage();
    for (const UE::FSdfLayer& Layer : Stage.GetLayerStack())
    {
        if (Layer.GetIdentifier().EndsWith(FPaths::GetCleanFilename(MasterPath)))
        {
            Stage.SetEditTarget(Layer);
            break;
        }
    }

    return ResolvedPath;
}
```

### 1.5 Rewrite `RefreshStage`

File: `Source/Theatre/Private/TheatreStatics.cpp:604-614`

**Before**: forces a full reload by calling `SetRootLayer` with the same path.

```cpp
void UTheatreStatics::RefreshStage(AUsdStageActor* Stage)
{
    if (!Stage) return;

    const FString RootLayerPath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
    if (RootLayerPath.IsEmpty()) return;

    Stage->SetRootLayer(RootLayerPath);
}
```

**After**: reload the layer directly (picks up on-disk changes without the full stage rebuild).

```cpp
void UTheatreStatics::RefreshStage(AUsdStageActor* Stage)
{
    if (!Stage) return;

    UE::FUsdStage UsdStage = Stage->GetUsdStage();
    if (!UsdStage) return;

    UE::FSdfLayer RootLayer = UsdStage.GetRootLayer();
    if (!RootLayer) return;

    RootLayer.Reload();
    // The listener at USDStageActor.cpp:1064 picks up the reload and emits a
    // scoped resync for the affected subtrees. No SetRootLayer needed.
}
```

### 1.6 Remove post-create-shot `SetRootLayer`

File: `Source/Theatre/Private/TimelineObjects/TheatreShots.cpp:309-316`

**Before**:

```cpp
    UsdStagePath = ShotLayerPath;

    // Save whatever stage is currently open before switching
    UsdStageActor->GetUsdStage().GetRootLayer().Save();

    // Load the newly created shot stage into the actor
    UsdStageActor->SetRootLayer(UsdStagePath);
    UsdStageActor->SetStageState(EUsdStageState::OpenedAndLoaded);
```

**After**: keep the path-bookkeeping (external tools still open the shot root file), delete the `SetRootLayer` call. Stage state stays put — create_shot no longer switches the UE stage.

```cpp
    UsdStagePath = ShotLayerPath;
    // Shot root .usda is authored on disk for external tools (usdview/Houdini).
    // UE never opens it as a root — mode machinery handles composition now.
    UsdStageActor->GetUsdStage().GetRootLayer().Save();
```

### 1.7 Rewrite the `SetUsdStageActor` root-mismatch fallback

File: `Source/Theatre/Private/TimelineObjects/TheatreShots.cpp:365-397`

**Before**: if the actor's RootLayer.FilePath doesn't match `UsdStagePath`, force `SetRootLayer` to the shot.

```cpp
    if (!UsdStagePath.IsEmpty() && UsdStage->RootLayer.FilePath != UsdStagePath)
    {
        UE_LOG(LogTemp, Warning, TEXT("Incorrect USD Stage found in scene. ..."));
        UsdStage->GetUsdStage().GetRootLayer().Save();
        UsdStage->SetRootLayer(UsdStagePath);
        UsdStage->SetStageState(EUsdStageState::OpenedAndLoaded);
        UsdStage->GetOrOpenUsdStage();
    }

    UsdStageActor = UsdStage;
```

**After**: with a persistent root, the RootLayer path is the scene root, not the shot. The mismatch check is now "is the scene stage loaded?" and the remedy is `OpenStage`, not `SetRootLayer(UsdStagePath)`.

```cpp
    UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
    const UTheatreScene* Scene = Timeline ? Timeline->GetCurrentScene() : nullptr;

    if (Scene && !Scene->SceneRootPath.IsEmpty() &&
        UsdStage->RootLayer.FilePath != Scene->SceneRootPath)
    {
        UE_LOG(LogTemp, Warning,
               TEXT("SetUsdStageActor: scene root not loaded (have=%s, expected=%s). Opening."),
               *UsdStage->RootLayer.FilePath, *Scene->SceneRootPath);
        UTheatreStatics::OpenStage(UsdStage, Scene->SceneRootPath, Scene->MasterPath);
    }

    UsdStageActor = UsdStage;
```

### 1.8 Delete scene-root restore block

File: `Source/Theatre/Private/Systems/TheatreTimeline.cpp:612-626`

**Before**:

```cpp
    // OnShotLoad → LoadOrCreateShotLayer will switch CurrentUsdStage to the new shot's
    // root layer so it can create the shot's USD file structure. If we're currently in
    // scene mode (no shot loaded), that would evict the scene stage. Save the scene root
    // path now and restore it after OnShotLoad completes.
    const FString SceneRootLayerPath = (CurrentShot == nullptr && CurrentUsdStage)
        ? CurrentUsdStage->RootLayer.FilePath : FString();

    NewShot->OnShotLoad();

    // Restore the scene stage if we were in scene mode before shot creation.
    if (!SceneRootLayerPath.IsEmpty() && CurrentUsdStage)
    {
        CurrentUsdStage->SetRootLayer(SceneRootLayerPath);
        CurrentUsdStage->SetStageState(EUsdStageState::OpenedAndLoaded);
    }
```

**After**: with persistent root, `OnShotLoad` no longer evicts anything. Just call it.

```cpp
    NewShot->OnShotLoad();
```

### 1.9 Rewrite `EnterSceneMode` → `EnterSceneDesign`

File: `Source/Theatre/Private/Systems/TheatreTimeline.cpp:760-822`

**Before** (lines 783–794): forces `RootLayer.FilePath` + property-change event → full reload.

```cpp
    // Point the stage actor at the scene .usda
    // NOTE: AUsdStageActor::RootLayer is a UPROPERTY(EditAnywhere) FFilePath.
    // Setting it + posting a property-change event triggers a full stage reload.
    SceneStageActor->Modify();
    SceneStageActor->RootLayer.FilePath = SceneStagePath;
    {
        FProperty* Prop = FindFieldChecked<FProperty>(
            AUsdStageActor::StaticClass(),
            GET_MEMBER_NAME_CHECKED(AUsdStageActor, RootLayer));
        FPropertyChangedEvent PropEvent(Prop);
        SceneStageActor->PostEditChangeProperty(PropEvent);
    }
```

**After**: rename the function and replace the reload with a sublayer mutation.

```cpp
void UTheatreTimeline::EnterSceneDesign()
{
    if (!CurrentScene)
        return;

    RecomputeShotStartFrame();

    SceneStageActor = nullptr;
    for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
    {
        SceneStageActor = *It;
        CurrentUsdStage = *It;
        break;
    }

    if (!SceneStageActor)
    {
        UE_LOG(LogTemp, Error, TEXT("EnterSceneDesign: no UsdStageActor found"));
        return;
    }

    UTheatreStatics::EnterSceneDesign(SceneStageActor,
                                      CurrentScene->MasterPath,
                                      CurrentScene->SceneClipsPath);

    CurrentMode = ETheatreEditorMode::SceneDesign;
    OnModeChanged.Broadcast(CurrentMode);

    // --- frame range, proxy camera, tick delegate (unchanged) ---
    StartFrame = FFrameNumber(0);
    FFrameNumber NewTotal = 0;
    for (UTheatreShots* Shot : CurrentScene->GetShots())
        if (Shot) NewTotal.Value += (int32)(Shot->ShotDuration * TargetFrameRate);
    EndFrame = NewTotal;
    SetViewRange(FFrameNumberRange(FFrameNumber(-50), NewTotal + FFrameNumber(50)));
    SetCurrentTime(StartFrame);

    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!IsValid(SceneProxyCameraActor))
    {
        FActorSpawnParameters SpawnParams;
        SpawnParams.Name = TEXT("Theatre_SceneProxyCamera");
        SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        SceneProxyCameraActor = World->SpawnActor<ACineCameraActor>(ACineCameraActor::StaticClass(), SpawnParams);
    }
    SwitchViewportToActor(SceneProxyCameraActor);
    if (SceneModeTimeHandle.IsValid())
        OnTheatreTimeChanged.Remove(SceneModeTimeHandle);
    SceneModeTimeHandle = OnTheatreTimeChanged.AddUObject(this, &UTheatreTimeline::OnSceneModeFrameChanged);
}
```

Add corresponding `EnterMasterEdit()` and `EnterShotMode(UTheatreShots*)` / `ExitShotMode()` methods on `UTheatreTimeline` that delegate to the statics and flip `CurrentMode`. `LoadShot` now calls `EnterShotMode` instead of toggling CurrentShot alone.

### 1.10 `LoadScene` wires one-time `OpenStage`

File: `Source/Theatre/Private/Systems/TheatreTimeline.cpp:432-459`

**Before**: finds the actor, leaves RootLayer wherever it was.

**After**: ensure the actor's root is the scene root. Insert before `SetViewRange`:

```cpp
    // Set the CurrentUsdStage
    for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
    {
        CurrentUsdStage = *It;
        break;
    }

    if (!CurrentUsdStage)
    {
        UE_LOG(LogTemp, Error, TEXT("No USD Stage Actor found in scene"));
    }
    else if (CurrentUsdStage->RootLayer.FilePath != CurrentScene->SceneRootPath)
    {
        // First LoadScene in this editor session, or stale RootLayer.
        UTheatreStatics::OpenStage(CurrentUsdStage,
                                   CurrentScene->SceneRootPath,
                                   CurrentScene->MasterPath);
        CurrentMode = ETheatreEditorMode::MasterEdit;
        OnModeChanged.Broadcast(CurrentMode);
    }

    Shots = CurrentScene->GetShots();
    StartFrame = CurrentScene->GetStartFrame();
    EndFrame = CurrentScene->GetEndFrame();
    SetViewRange(FFrameNumberRange(StartFrame - 50, EndFrame + 50));
    return true;
```

### 1.11 Python — new `open_stage.py`

File: `Content/Python/scripts/stagelib/open_stage.py` (new).

```python
from __future__ import annotations

import os
from pathlib import Path

from ..utils.usd_utils import get_stage


def open_stage(scene_root_path: str, master_path: str) -> str:
    """
    Find-or-create the thin on-disk scene root at scene_root_path.
    The only content of this layer is [master_path] as its sole sublayer.
    Returns the absolute path of the scene root.

    Called once per editor session (C++ guards against redundant calls).
    """
    from pxr import Sdf

    root = Path(scene_root_path)
    root.parent.mkdir(parents=True, exist_ok=True)

    if root.exists():
        scene_layer = Sdf.Layer.FindOrOpen(str(root))
    else:
        scene_layer = Sdf.Layer.CreateNew(str(root))
        if not scene_layer:
            raise RuntimeError(f"open_stage: cannot create scene root at {root}")

    master_rel = os.path.relpath(master_path, str(root.parent)).replace("\\", "/")

    with Sdf.ChangeBlock():
        paths = list(scene_layer.subLayerPaths)
        if master_rel not in paths:
            # Thin root: master is the ONLY sublayer in this state.
            # Any prior contents (from a stale run) get wiped.
            scene_layer.subLayerPaths = [master_rel]
        scene_layer.defaultPrim        = "world"
        scene_layer.upAxis             = "Y"
        scene_layer.metersPerUnit      = 1.0
        scene_layer.timeCodesPerSecond = 24.0
        scene_layer.framesPerSecond    = 24.0

    scene_layer.Save()
    return str(root).replace("\\", "/")
```

### 1.12 Python — `enter_scene_design.py`

File: `Content/Python/scripts/stagelib/enter_scene_design.py` (new).

```python
from __future__ import annotations

import os
from pathlib import Path

from ..utils.usd_utils import get_stage


def enter_scene_design(master_path: str, scene_clips_path: str) -> None:
    """
    Transition to SceneDesign mode on the already-loaded scene stage.
    Ensures {seq}_scene_clips.usda exists (creates empty if missing),
    then inserts it as subLayerPaths[0] of the stage's root.

    Resulting stack: [scene_clips, master]
    """
    from pxr import Sdf

    clips = Path(scene_clips_path)
    clips.parent.mkdir(parents=True, exist_ok=True)

    if not clips.exists():
        clips_layer = Sdf.Layer.CreateNew(str(clips))
        if not clips_layer:
            raise RuntimeError(f"enter_scene_design: cannot create {clips}")
        # Minimal valid clips layer: define /world so the clips resolver has
        # a prim to attach to when shots are added later.
        with Sdf.ChangeBlock():
            Sdf.PrimSpec(clips_layer, "world", Sdf.SpecifierDef)
        clips_layer.Save()

    # The stage is already loaded — reach it through the cache.
    # Scene root is the layer whose subLayerPaths we need to mutate; find it
    # by walking the cache and picking the stage whose root sublayers contain
    # the master path.
    from pxr import Usd, UsdUtils
    master_name = Path(master_path).name
    scene_stage = None
    for s in UsdUtils.StageCache.Get().GetAllStages():
        root = s.GetRootLayer()
        if any(master_name in sp for sp in root.subLayerPaths):
            scene_stage = s
            break

    if not scene_stage:
        raise RuntimeError("enter_scene_design: scene stage not loaded")

    scene_root = scene_stage.GetRootLayer()
    scene_root_dir = Path(scene_root.realPath).parent
    clips_rel = os.path.relpath(str(clips), str(scene_root_dir)).replace("\\", "/")

    with Sdf.ChangeBlock():
        paths = list(scene_root.subLayerPaths)
        # Strip any previously-sublayered lay layer (defensive; normally none).
        paths = [p for p in paths if not p.endswith("_lay_v" + p.split("_lay_v")[-1])
                 or "lay/layout" not in p]
        if clips_rel in paths:
            paths.remove(clips_rel)
        paths.insert(0, clips_rel)
        scene_root.subLayerPaths = paths

    scene_root.Save()
```

### 1.13 Python — `enter_shot.py`

File: `Content/Python/scripts/stagelib/enter_shot.py` (new).

```python
from __future__ import annotations

import os
from pathlib import Path


def enter_shot(shot_lay_path: str, scene_clips_path: str, master_path: str) -> None:
    """
    Transition from SceneDesign to Shot mode:
      1. Remove {seq}_scene_clips.usda from the scene root's sublayers.
      2. Insert the shot's layout layer at subLayerPaths[0].

    Resulting stack: [shot_lay, master]
    """
    from pxr import Sdf, UsdUtils

    master_name = Path(master_path).name
    scene_stage = None
    for s in UsdUtils.StageCache.Get().GetAllStages():
        root = s.GetRootLayer()
        if any(master_name in sp for sp in root.subLayerPaths):
            scene_stage = s
            break

    if not scene_stage:
        raise RuntimeError("enter_shot: scene stage not loaded")

    scene_root    = scene_stage.GetRootLayer()
    scene_root_dir = Path(scene_root.realPath).parent
    clips_rel     = os.path.relpath(scene_clips_path, str(scene_root_dir)).replace("\\", "/")
    lay_rel       = os.path.relpath(shot_lay_path,    str(scene_root_dir)).replace("\\", "/")

    with Sdf.ChangeBlock():
        paths = list(scene_root.subLayerPaths)
        if clips_rel in paths:
            paths.remove(clips_rel)
        if lay_rel in paths:
            paths.remove(lay_rel)
        paths.insert(0, lay_rel)
        scene_root.subLayerPaths = paths

    scene_root.Save()
```

### 1.14 Python — `exit_shot.py`

File: `Content/Python/scripts/stagelib/exit_shot.py` (new).

```python
from __future__ import annotations

import os
from pathlib import Path


def exit_shot(shot_lay_path: str, scene_clips_path: str, master_path: str) -> None:
    """
    Transition from Shot back to SceneDesign:
      1. Save the shot lay layer (and recursively any sublayers it owns).
      2. Offline-bake the lay layer into a flattened value clip.
      3. Upsert the new clip's entry into {seq}_scene_clips.usda.
      4. Remove the lay sublayer from the scene root; insert scene_clips.

    Resulting stack: [scene_clips, master]
    """
    from pxr import Sdf, UsdUtils

    # Step 1: save the lay layer and its direct sublayers.
    lay_layer = Sdf.Layer.FindOrOpen(shot_lay_path)
    if not lay_layer:
        raise RuntimeError(f"exit_shot: cannot open lay layer: {shot_lay_path}")
    lay_layer.Save()
    for sub_rel in list(lay_layer.subLayerPaths):
        sub_abs = os.path.normpath(os.path.join(os.path.dirname(shot_lay_path), sub_rel))
        sub_lyr = Sdf.Layer.Find(sub_abs)
        if sub_lyr:
            sub_lyr.Save()

    # Step 2: flatten the lay layer into its clip.
    from .flatten_stage_for_clip import flatten_stage_for_clip
    flatten_stage_for_clip(shot_lay_path)

    # Step 3: re-run update_master_clips to upsert the entry. The caller
    # (C++) must hand over the current shot list so positions stay stable.
    # In practice this is triggered from UTheatreStatics::ExitShotMode,
    # which already has access to the UTheatreScene and calls
    # UpdateMasterClips(CurrentScene) right after enter_shot → scene swap.

    # Step 4: swap lay sublayer for scene_clips.
    master_name = Path(master_path).name
    scene_stage = None
    for s in UsdUtils.StageCache.Get().GetAllStages():
        root = s.GetRootLayer()
        if any(master_name in sp for sp in root.subLayerPaths):
            scene_stage = s
            break

    if not scene_stage:
        raise RuntimeError("exit_shot: scene stage not loaded")

    scene_root    = scene_stage.GetRootLayer()
    scene_root_dir = Path(scene_root.realPath).parent
    clips_rel     = os.path.relpath(scene_clips_path, str(scene_root_dir)).replace("\\", "/")
    lay_rel       = os.path.relpath(shot_lay_path,    str(scene_root_dir)).replace("\\", "/")

    with Sdf.ChangeBlock():
        paths = list(scene_root.subLayerPaths)
        if lay_rel in paths:
            paths.remove(lay_rel)
        if clips_rel in paths:
            paths.remove(clips_rel)
        paths.insert(0, clips_rel)
        scene_root.subLayerPaths = paths

    scene_root.Save()
```

### 1.15 Python — split `create_stage.py`

File: `Content/Python/scripts/stagelib/create_stage.py`

**Before**: authors all prims + metadata into `stage_path`.

**After**: author prims + metadata into `{seq}_master.usda`; additionally author a thin `{seq}_scene.usda` alongside with `subLayerPaths = [master]`. The thin root is what `open_stage.py` later finds.

```python
from pathlib import Path
from pxr import Sdf, Usd, UsdGeom
from ..config import get_context


def create_stage(
    stage_path: str,                    # kept for back-compat; interpreted as scene root path
    environment: str | None = None,
    characters: list[str] | None = None,
) -> bool:
    """
    Author the initial layer pair for a new sequence:
      {seq}_master.usda  — prim hierarchy and metadata (authoring target)
      {seq}_scene.usda   — thin root, [master] as its only sublayer

    `stage_path` is the scene root path. The master path is derived as
    {scene_root_parent}/master/lay/layout/{seq}_master.usda to match the
    existing sequence convention.
    """
    scene_root_path = Path(stage_path)
    if scene_root_path.exists():
        raise RuntimeError(f"Stage at {scene_root_path} already exists.")

    ctx = get_context()
    seq_name = ctx.scope

    seq_dir = scene_root_path.parent
    master_path = seq_dir / "master" / "lay" / "layout" / f"{seq_name}_master.usda"
    master_path.parent.mkdir(parents=True, exist_ok=True)

    # ------------------------------------------------------------------ #
    # Master layer: prims + metadata + world defaultPrim.
    # ------------------------------------------------------------------ #
    master_stage = Usd.Stage.CreateNew(str(master_path))
    if not master_stage:
        raise RuntimeError(f"Could not create master layer at {master_path}")

    world = master_stage.DefinePrim("/world", "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}",             "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}/chr",         "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}/prp",         "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}/env",         "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}/cameras",     "Scope")
    master_stage.DefinePrim(f"/world/{seq_name}/lightrig",    "Scope")

    master_stage.SetDefaultPrim(world)
    UsdGeom.SetStageUpAxis(master_stage, UsdGeom.Tokens.y)
    UsdGeom.SetStageMetersPerUnit(master_stage, 1.0)
    master_stage.SetTimeCodesPerSecond(24)

    master_stage.GetRootLayer().Save()

    # ------------------------------------------------------------------ #
    # Thin scene root: single sublayer = master.
    # ------------------------------------------------------------------ #
    import os
    master_rel = os.path.relpath(str(master_path), str(seq_dir)).replace("\\", "/")

    scene_layer = Sdf.Layer.CreateNew(str(scene_root_path))
    if not scene_layer:
        raise RuntimeError(f"Could not create scene root at {scene_root_path}")
    scene_layer.subLayerPaths      = [master_rel]
    scene_layer.defaultPrim        = "world"
    scene_layer.upAxis             = "Y"
    scene_layer.metersPerUnit      = 1.0
    scene_layer.timeCodesPerSecond = 24.0
    scene_layer.framesPerSecond    = 24.0
    scene_layer.Save()

    # Populate env/chars — always author into master, not the scene root.
    if environment or characters:
        from ..primlib.add_asset_to_stage import add_asset_to_stage
        if environment:
            add_asset_to_stage(str(master_path), "environments", environment, environment, [0, 0, 0])
        if characters:
            for char_name in characters:
                cat, code = char_name.split("|")
                add_asset_to_stage(str(master_path), "characters", cat, code, [0, 0, 0])

    return True
```

### 1.16 Python — register new handlers

File: `Content/Python/scripts/theatre_dispatch.py` — add wrappers and registry entries.

```python
def _open_stage(scene_root_path: str, master_path: str) -> str:
    from scripts.stagelib.open_stage import open_stage  # type: ignore[import]
    return open_stage(scene_root_path, master_path)


def _enter_scene_design(master_path: str, scene_clips_path: str) -> None:
    from scripts.stagelib.enter_scene_design import enter_scene_design  # type: ignore[import]
    enter_scene_design(master_path, scene_clips_path)


def _enter_shot(shot_lay_path: str, scene_clips_path: str, master_path: str) -> None:
    from scripts.stagelib.enter_shot import enter_shot  # type: ignore[import]
    enter_shot(shot_lay_path, scene_clips_path, master_path)


def _exit_shot(shot_lay_path: str, scene_clips_path: str, master_path: str) -> None:
    from scripts.stagelib.exit_shot import exit_shot  # type: ignore[import]
    exit_shot(shot_lay_path, scene_clips_path, master_path)
```

Append to `_REGISTRY`:

```python
_REGISTRY: dict[str, Callable] = {
    # ... existing entries ...
    "open_stage":          _open_stage,
    "enter_scene_design":  _enter_scene_design,
    "enter_shot":          _enter_shot,
    "exit_shot":           _exit_shot,
}
```

### 1.17 Toolbar wiring

File: `Source/TheatreEditor/Private/TheatreEditor.cpp:298-530`

The existing "Open Stage" button (line 315) keeps its placement but its callback now routes through `UTheatreStatics::OpenStage(StageActor, SceneRootPath, MasterPath)` instead of the legacy single-arg `OpenStage(const FString&)`.

Add two new toolbar buttons (pattern: `STheatreIconButton` rows already present):

```cpp
// ---------------------------------------------------------------------
// Mode buttons (after the Open Stage icon)
// ---------------------------------------------------------------------
+ SHorizontalBox::Slot()
  .AutoWidth()
  .Padding(2.0f, 0.0f)
  [
    SNew(STheatreIconButton)
      .IconBrush(FTheatreSlateStyle::Get().GetBrush("Theatre.MasterEdit"))
      .Label(LOCTEXT("Theatre_MasterEdit", "Master Edit"))
      .OnClicked_Lambda([]()
      {
        UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
        if (Timeline) Timeline->EnterMasterEdit();
        return FReply::Handled();
      })
  ]
+ SHorizontalBox::Slot()
  .AutoWidth()
  .Padding(2.0f, 0.0f)
  [
    SNew(STheatreIconButton)
      .IconBrush(FTheatreSlateStyle::Get().GetBrush("Theatre.SceneDesign"))
      .Label(LOCTEXT("Theatre_SceneDesign", "Scene Design"))
      .OnClicked_Lambda([]()
      {
        UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
        if (Timeline) Timeline->EnterSceneDesign();
        return FReply::Handled();
      })
  ]
+ SHorizontalBox::Slot()
  .AutoWidth()
  .Padding(8.0f, 0.0f)
  [
    // Live mode indicator — subscribes to UTheatreTimeline::OnModeChanged.
    SNew(STextBlock)
      .Text_Lambda([]()
      {
        UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
        if (!Timeline) return LOCTEXT("Theatre_NoMode", "—");
        switch (Timeline->CurrentMode)
        {
          case ETheatreEditorMode::MasterEdit:  return LOCTEXT("Theatre_Mode_Master", "Mode: Master");
          case ETheatreEditorMode::SceneDesign: return LOCTEXT("Theatre_Mode_Scene",  "Mode: Scene");
          case ETheatreEditorMode::Shot:        return LOCTEXT("Theatre_Mode_Shot",   "Mode: Shot");
          default:                              return LOCTEXT("Theatre_Mode_None",   "Mode: None");
        }
      })
  ]
```

Add icon brushes `Theatre.MasterEdit` and `Theatre.SceneDesign` to `Source/TheatreSlateStyle/Private/TheatreSlateStyle.cpp`.

### 1.18 `FTheatreOpenUsdStage` adapter

File: `Source/TheatreUsdOutliner/Private/Actions/TheatreOpenUsdStage.cpp:14-56`

**Before** (line 53): direct `SetRootLayer`.

```cpp
UsdStageActor->SetRootLayer(UsdStagePath);
```

**After**: route through `UTheatreStatics::OpenStage`. Derive master path from the scene root dir per convention, or take it from the current `UTheatreScene` if loaded.

```cpp
const UTheatreScene* Scene = nullptr;
if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
    Scene = Timeline->GetCurrentScene();

if (Scene && !Scene->MasterPath.IsEmpty())
{
    UTheatreStatics::OpenStage(UsdStageActor, UsdStagePath, Scene->MasterPath);
}
else
{
    // Fallback (no UTheatreScene yet): derive master path by convention.
    const FString SeqDir  = FPaths::GetPath(UsdStagePath);
    const FString SeqName = FPaths::GetBaseFilename(UsdStagePath).LeftChop(
        FString(TEXT("_scene")).Len());
    const FString DerivedMaster = FPaths::Combine(
        SeqDir, TEXT("master"), TEXT("lay"), TEXT("layout"),
        FString::Printf(TEXT("%s_master.usda"), *SeqName));
    UTheatreStatics::OpenStage(UsdStageActor, UsdStagePath, DerivedMaster);
}
```

---

## Phase 2 — MuteLayer for Takes (~1 day, env-gated, optional)

In Shot mode, take activation currently mutates `subLayerPaths` on the lay layer. Replace with USD layer muting.

### 2.1 Take creation — author muted

File: `Content/Python/scripts/animlib/create_anim_take.py` (existing; modify to author as muted from creation).

After the take layer is authored and sublayered, mute it immediately:

```python
    layout_lyr.subLayerPaths.insert(0, take_rel)
    layout_lyr.Save()

    # Under THEATRE_USE_LAYER_MUTING, all takes are sublayered at creation
    # but muted by default. activate_take becomes UnmuteLayer; deactivate_take
    # becomes MuteLayer. No runtime subLayerPaths mutation after this point.
    if os.environ.get("THEATRE_USE_LAYER_MUTING") == "1":
        from pxr import UsdUtils
        for stage in UsdUtils.StageCache.Get().GetAllStages():
            stage.MuteLayer(take_lyr.identifier)
```

### 2.2 `activate_take.py` — Unmute branch

Wrap the existing sublayer-insert logic in an env-gate:

```python
def activate_take(layout_layer_path: str, take_file_path: str) -> None:
    import os
    if os.environ.get("THEATRE_USE_LAYER_MUTING") == "1":
        from pxr import Sdf, UsdUtils
        take_lyr = Sdf.Layer.FindOrOpen(take_file_path)
        if not take_lyr:
            raise RuntimeError(f"activate_take: cannot open take: {take_file_path}")
        for stage in UsdUtils.StageCache.Get().GetAllStages():
            stage.UnmuteLayer(take_lyr.identifier)
        return

    # --- fall through to existing subLayerPaths.insert(0, rel) path ---
    from pxr import Sdf
    layout_lyr = Sdf.Layer.FindOrOpen(layout_layer_path)
    if not layout_lyr:
        raise RuntimeError(f"activate_take: cannot open layout layer: {layout_layer_path}")
    rel = os.path.relpath(take_file_path, os.path.dirname(layout_layer_path)).replace("\\", "/")
    if rel in list(layout_lyr.subLayerPaths):
        return
    with Sdf.ChangeBlock():
        layout_lyr.subLayerPaths.insert(0, rel)
    layout_lyr.Save()
```

### 2.3 `deactivate_take.py` — Mute branch

Symmetric structure — env-gate on top, `MuteLayer` branch, fall through to the existing remove-from-subLayerPaths path.

### 2.4 Env-gate rollout

For a one-week QA window, QA runs with `THEATRE_USE_LAYER_MUTING=1`. Phase 0's sublayer-insert path remains as a fallback if anything regresses. Once green, flip the default and delete the sublayer-insert branches.

---

## Critical Files

**Python (modify)**:
- `Content/Python/scripts/animlib/activate_take.py` (Phase 0.1, Phase 2.2)
- `Content/Python/scripts/animlib/deactivate_take.py` (Phase 0.2, Phase 2.3)
- `Content/Python/scripts/animlib/save_animation.py` (Phase 0.3)
- `Content/Python/scripts/animlib/create_anim_take.py` (Phase 2.1)
- `Content/Python/scripts/stagelib/create_stage.py` (Phase 1.15 — split master + scene root)
- `Content/Python/scripts/stagelib/create_shot.py` (Phase 0.4)
- `Content/Python/scripts/stagelib/flatten_stage_for_clip.py` (Phase 0.5)
- `Content/Python/scripts/stagelib/update_master_clips.py` (Phase 0.6, 0.7)
- `Content/Python/scripts/primlib/delete_asset.py`, `duplicate_asset.py` (Phase 0.8)
- `Content/Python/scripts/theatre_dispatch.py` (Phase 1.16 — register new handlers)

**Python (new)**:
- `Content/Python/scripts/stagelib/open_stage.py` (Phase 1.11)
- `Content/Python/scripts/stagelib/enter_scene_design.py` (Phase 1.12)
- `Content/Python/scripts/stagelib/enter_shot.py` (Phase 1.13)
- `Content/Python/scripts/stagelib/exit_shot.py` (Phase 1.14)

**Python (reuse as-is)**:
- `Content/Python/scripts/utils/usd_utils.py:5-20` — `get_stage` (cache-aware)
- `Content/Python/scripts/utils/usd_utils.py:22-47` — `create_prim`, `find_layer`

**C++ (modify)**:
- `Source/Theatre/Public/TheatreStatics.h` (Phase 1.3)
- `Source/Theatre/Private/TheatreStatics.cpp` (Phase 1.4, 1.5)
- `Source/Theatre/Public/Systems/TheatreTimeline.h` (Phase 1.2)
- `Source/Theatre/Private/Systems/TheatreTimeline.cpp` (Phase 1.8, 1.9, 1.10)
- `Source/Theatre/Private/TimelineObjects/TheatreShots.cpp` (Phase 1.6, 1.7)
- `Source/Theatre/Public/TimelineObjects/TheatreScene.h` (Phase 1.1)
- `Source/Theatre/Private/TimelineObjects/TheatreScene.cpp` (Phase 1.1 migration)
- `Source/TheatreUsdOutliner/Private/Actions/TheatreOpenUsdStage.cpp` (Phase 1.18)
- `Source/TheatreEditor/Private/TheatreEditor.cpp` (Phase 1.17)
- `Source/TheatreSlateStyle/Private/TheatreSlateStyle.cpp` (Phase 1.17 — new icon brushes)

**C++ (read-only reference)**:
- `Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp:1064-1117` — sublayer-change listener (scoped resync)
- `Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp:1304+` — `OnUsdObjectsChanged` resync path
- `Source/Theatre/Private/TimelineObjects/TheatreShots.cpp:345-351` — `UE::FSdfLayer` wrapper usage pattern

---

## Verification

1. **Empirical gate (Phase 1 day 1)**: the scratch-editor test in §1.0. Binary pass/fail. Blocks every downstream Phase 1 change.
2. **Timing harness**: gate-in `THEATRE_PROFILE=1` env var; wrap `theatre_dispatch.py:114 theatre_dispatch()` with `time.perf_counter()`, log `handler, wall_ms`. Cheap, removable.
   ```python
   def theatre_dispatch(b64_payload: str) -> str:
       # ... decode ...
       import time, os
       profile = os.environ.get("THEATRE_PROFILE") == "1"
       t0 = time.perf_counter() if profile else None
       try:
           result = handler(*decoded_args, **decoded_kwargs)
       finally:
           if profile:
               print(f"[THEATRE_PROFILE] {cmd} wall_ms={((time.perf_counter()-t0)*1000):.1f}")
       # ...
   ```
3. **USD composition counter**: enable `LogUsd Verbose`, grep editor log for `AUsdStageActor::LoadUsdStage` occurrences per user action. Target: **1 on `OpenStage`, 0 on all subsequent mode switches**.
4. **End-to-end scripted scenario**: fresh editor → Open Stage → Enter Scene Design → create_shot → enter_shot → activate_take → save_animation → exit_shot → verify scene_clips has the new clip entry. Run 3×, take median wall time.
5. **Level reopen**: save the level while in SceneDesign; close and reopen editor; confirm `AUsdStageActor.RootLayer` still points at `{seq}_scene.usda` and the cache is warm. This is the check that justifies picking a thin file root over an anonymous one.

**Target**: 3–4 reloads → 1 on initial open + 0 per transition. Expected wall-time win on heavy assets: 60–75%.

---

## Risks

- **Empirical gate fails**: if UE doesn't do a scoped resync on sublayer insert, Phase 1's premise collapses. Fall back to Phase 0 only. Low probability per the code audit, but block everything on §1.0.
- **`bLayerReloaded` Sequencer rebuild**: `USDStageActor.cpp:1110` flags every sublayer add as a "reload" and triggers a LevelSequence rebuild. Measure during Phase 1. If hot, Phase 2's `MuteLayer` avoids this entirely.
- **`save_animation` flatten under persistent stage**: flattens a stage rooted at the layout layer. In the persistent-stage model this is a cache miss by design — transient stage exists only for flatten, dropped after. Verify output parity against current behavior before declaring Phase 1 done.
- **Shot `.usda` files vs. never-opened**: we still author `{seq}_{shot}.usda` per shot for external tools. These are never UE roots; keep the disk authoring but every C++ `SetRootLayer(shot_path)` goes away.
- **UTheatreScene migration**: existing assets hold only `UsdStagePath`. The `PostLoad` upgrader in §1.1 derives the split paths by convention. Verify on at least two legacy projects before merging.
- **Scene-clips creation on empty timeline**: `enter_scene_design` creates an empty clips file even when the scene has no shots. Intentional — the stack `[scene_clips (empty), master]` composes to the master scene, which is correct.
- **Icon assets**: the two new toolbar brushes (`Theatre.MasterEdit`, `Theatre.SceneDesign`) need SVG/PNG art or reused-from-existing glyphs; trivial but non-zero.
- **Python handler ordering**: `exit_shot`'s call to `update_master_clips` depends on C++ having the current `UTheatreScene` in hand. The sequence inside `UTheatreStatics::ExitShotMode` should be: (1) Python `exit_shot` (saves + flattens + swaps sublayers) → (2) C++ `UpdateMasterClips(CurrentScene)` (refreshes scene_clips entries). Don't run these in parallel.

---

## Effort Estimate

- **Phase 0** (Python hot-fixes): ~1–2 person-days. Ships independently.
- **Phase 1** (empirical gate + mode machine + persistent root + UI): ~4–6 person-days. Gated on the empirical test passing.
- **Phase 2** (MuteLayer for takes, env-gated): ~1 person-day.
- **Total**: ~7–9 person-days. Phase 0 is the safe immediate win; Phase 1 is the architectural payoff; Phase 2 is the take-activation polish.
