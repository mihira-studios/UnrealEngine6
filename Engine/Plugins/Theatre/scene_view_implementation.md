# Theatre — Scene View: Value Clips + Camera Switching
## Implementation Reference

All code changes and new files required to implement scene-mode value clips and viewport camera switching. Includes three prerequisite bug fixes.

---

## Table of Contents

1. [Bug Fixes — TheatreTimeline.cpp](#1-bug-fixes--theatretimelinecpp)
2. [TheatreTimeline.h — New Declarations](#2-theatretimelineh--new-declarations)
3. [TheatreTimeline.cpp — New Implementations](#3-theatretimelinecpp--new-implementations)
4. [TheatreStatics.h — UpdateMasterClips](#4-theatrestaticsh--updatemasterclips)
5. [TheatreStatics.cpp — UpdateMasterClips](#5-theatrestaticscpp--updatemasterclips)
6. [STheatreTimeline.cpp — Scene Mode Integration](#6-stheatretimelinecpp--scene-mode-integration)
7. [update_master_clips.py — New Python Script](#7-update_master_clipspy--new-python-script)
8. [theatre_dispatch.py — Registration](#8-theatre_dispatchpy--registration)
9. [Build.cs Notes](#9-buildcs-notes)

---

## 1. Bug Fixes — TheatreTimeline.cpp

### Bug 1 — SetStartFrame / SetEndFrame not persisted for scenes

**File**: `Source/Theatre/Private/Systems/TheatreTimeline.cpp`

**Current code** (lines 127–152):
```cpp
void UTheatreTimeline::SetStartFrame(FFrameNumber NewStartFrame)
{
    StartFrame = NewStartFrame;
    if (CurrentShot)
    {
        CurrentShot->StartFrame = NewStartFrame;
    }
    else if (CurrentScene)
    {
        CurrentScene->SetStartFrame(NewStartFrame);  // ← only in-memory; never saved
    }
}

void UTheatreTimeline::SetEndFrame(FFrameNumber NewEndFrame)
{
    EndFrame = NewEndFrame;
    if (CurrentShot)
    {
        CurrentShot->ShotDuration = (NewEndFrame - CurrentShot->StartFrame).Value / TargetFrameRate;
        CurrentShot->SetEndFrame();
    }
    else if (CurrentScene)
    {
        CurrentScene->SetEndFrame(NewEndFrame);      // ← only in-memory; never saved
    }
}
```

**Fixed code**:
```cpp
void UTheatreTimeline::SetStartFrame(FFrameNumber NewStartFrame)
{
    StartFrame = NewStartFrame;
    if (CurrentShot)
    {
        CurrentShot->StartFrame = NewStartFrame;
    }
    else if (CurrentScene)
    {
        CurrentScene->Modify();
        CurrentScene->SetStartFrame(NewStartFrame);
        SaveScene();
    }
}

void UTheatreTimeline::SetEndFrame(FFrameNumber NewEndFrame)
{
    EndFrame = NewEndFrame;
    if (CurrentShot)
    {
        CurrentShot->ShotDuration = (NewEndFrame - CurrentShot->StartFrame).Value / TargetFrameRate;
        CurrentShot->SetEndFrame();
    }
    else if (CurrentScene)
    {
        CurrentScene->Modify();
        CurrentScene->SetEndFrame(NewEndFrame);
        SaveScene();
    }
}
```

---

### Bug 3 — CreateShot does not extend scene EndFrame

**File**: `Source/Theatre/Private/Systems/TheatreTimeline.cpp`

**Current code** (lines 623–628):
```cpp
    CurrentScene->Modify();
    CurrentScene->AddShot(NewShot);
    
    SaveScene();
    
    return NewShot;
```

**Fixed code** — replace those lines with:
```cpp
    CurrentScene->Modify();
    CurrentScene->AddShot(NewShot);

    // Extend timeline + scene EndFrame to cover the new shot.
    // Recompute from ShotDuration directly to avoid stale StartFrame values.
    FFrameNumber NewTotal = 0;
    for (UTheatreShots* Shot : CurrentScene->GetShots())
    {
        NewTotal.Value += (int32)(Shot->ShotDuration * TargetFrameRate);
    }
    EndFrame = NewTotal;
    CurrentScene->SetEndFrame(NewTotal);

    SaveScene();

    // Keep the scene clips file in sync whenever a new shot is added.
    UTheatreStatics::UpdateMasterClips(CurrentScene);

    return NewShot;
```

> **Include** required at top of `TheatreTimeline.cpp`:
> ```cpp
> #include "TheatreStatics.h"
> ```

---

## 2. TheatreTimeline.h — New Declarations

**File**: `Source/Theatre/Public/Systems/TheatreTimeline.h`

Add the following `#include` near the top (after existing includes):
```cpp
#include "Engine/Scene.h"          // ACameraActor forward decl support
```

Add these forward declarations before the class definition:
```cpp
class ACameraActor;
class AUsdStageActor;
```

Add to the **public** section:
```cpp
public:
    /**
     * Recompute in-memory Shot->StartFrame for every shot in CurrentScene
     * by accumulating ShotDuration * TargetFrameRate.
     * Must NOT trust persisted StartFrame values — call before any frame-offset math.
     */
    void RecomputeShotStartFrames();

    /**
     * Returns the shot whose [StartFrame, StartFrame+duration) covers Frame,
     * or nullptr if none matches (e.g. frame is beyond the last shot).
     */
    UTheatreShots* GetShotForMasterFrame(FFrameNumber Frame) const;

    /**
     * Switch the USD stage actor to SceneStagePath, spawn/find the proxy camera,
     * lock the viewport to it, and register the per-frame camera-update delegate.
     * Call from STheatreTimeline after UpdateMasterClips succeeds.
     */
    void EnterSceneMode(const FString& SceneStagePath);

    /**
     * Undo everything EnterSceneMode did: remove delegate, release viewport lock.
     * Call when the user opens a shot from scene mode.
     */
    void ExitSceneMode();
```

Add to the **private** section:
```cpp
private:
    /** Per-frame handler: drives SceneProxyCameraActor's transform from the
     *  active camera of whichever shot is currently playing. */
    void OnSceneModeFrameChanged(FFrameNumber OldFrame, FFrameNumber NewFrame);

    /** Lock / unlock the first perspective viewport to the given actor.
     *  Pass nullptr to release the lock. */
    void SwitchViewportToActor(AActor* Actor);

    /** Single proxy camera actor kept alive for the duration of scene mode.
     *  Its transform is updated every frame; the viewport is locked to it. */
    UPROPERTY(Transient)
    TObjectPtr<ACameraActor> SceneProxyCameraActor;

    /** Handle returned by OnTheatreTimeChanged.AddUObject() in EnterSceneMode,
     *  stored so ExitSceneMode can remove the exact binding. */
    FDelegateHandle SceneModeTimeHandle;

    /** Cached USD stage actor set in EnterSceneMode for use in OnSceneModeFrameChanged. */
    UPROPERTY(Transient)
    TObjectPtr<AUsdStageActor> SceneStageActor;
```

---

## 3. TheatreTimeline.cpp — New Implementations

**File**: `Source/Theatre/Private/Systems/TheatreTimeline.cpp`

Add these includes at the top:
```cpp
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "LevelEditorViewportClient.h"   // FLevelEditorViewportClient
#include "TheatreStatics.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfPath.h"
```

Add the following implementations (e.g., after `UnloadShot`):

```cpp
// ---------------------------------------------------------------------------
// RecomputeShotStartFrames
// ---------------------------------------------------------------------------
void UTheatreTimeline::RecomputeShotStartFrames()
{
    if (!CurrentScene)
        return;

    int32 Accumulated = 0;
    for (UTheatreShots* Shot : CurrentScene->GetShots())
    {
        if (!Shot)
            continue;
        Shot->StartFrame = FFrameNumber(Accumulated);
        Accumulated += (int32)(Shot->ShotDuration * TargetFrameRate);
    }
}

// ---------------------------------------------------------------------------
// GetShotForMasterFrame
// ---------------------------------------------------------------------------
UTheatreShots* UTheatreTimeline::GetShotForMasterFrame(FFrameNumber Frame) const
{
    if (!CurrentScene)
        return nullptr;

    for (UTheatreShots* Shot : CurrentScene->GetShots())
    {
        if (!Shot)
            continue;

        const FFrameNumber ShotEnd =
            Shot->StartFrame + FFrameNumber((int32)(Shot->ShotDuration * TargetFrameRate));

        if (Frame >= Shot->StartFrame && Frame < ShotEnd)
            return Shot;
    }

    return nullptr;
}

// ---------------------------------------------------------------------------
// SwitchViewportToActor
// ---------------------------------------------------------------------------
void UTheatreTimeline::SwitchViewportToActor(AActor* Actor)
{
    for (FLevelEditorViewportClient* VC : GEditor->GetLevelViewportClients())
    {
        if (VC && VC->IsPerspective())
        {
            VC->SetActorLock(Actor);
            VC->UpdateViewForLockedActor();
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// EnterSceneMode
// ---------------------------------------------------------------------------
void UTheatreTimeline::EnterSceneMode(const FString& SceneStagePath)
{
    if (!CurrentScene)
        return;

    // 1. Recompute in-memory shot start offsets
    RecomputeShotStartFrames();

    // 2. Find / cache the USD stage actor
    SceneStageActor = nullptr;
    for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
    {
        SceneStageActor = *It;
        CurrentUsdStage = *It;
        break;
    }

    if (!SceneStageActor)
    {
        UE_LOG(LogTemp, Error, TEXT("EnterSceneMode: no AUsdStageActor found in world"));
        return;
    }

    // 3. Point the stage actor at the scene .usda
    //    NOTE: AUsdStageActor::RootLayer is a UPROPERTY(EditAnywhere) FFilePath.
    //    Setting it + posting a property-change event triggers a full stage reload.
    SceneStageActor->Modify();
    SceneStageActor->RootLayer.FilePath = SceneStagePath;
    {
        FProperty* Prop = FindFieldChecked<FProperty>(
            AUsdStageActor::StaticClass(),
            GET_MEMBER_NAME_CHECKED(AUsdStageActor, RootLayer));
        FPropertyChangedEvent PropEvent(Prop);
        SceneStageActor->PostEditChangeProperty(PropEvent);
    }

    // 4. Update timeline frame range
    StartFrame = FFrameNumber(0);
    FFrameNumber NewTotal = 0;
    for (UTheatreShots* Shot : CurrentScene->GetShots())
    {
        if (Shot)
            NewTotal.Value += (int32)(Shot->ShotDuration * TargetFrameRate);
    }
    EndFrame = NewTotal;
    SetViewRange(FFrameNumberRange(FFrameNumber(-50), NewTotal + FFrameNumber(50)));
    SetCurrentTime(StartFrame);

    // 5. Spawn proxy camera if it doesn't exist
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!IsValid(SceneProxyCameraActor))
    {
        FActorSpawnParameters SpawnParams;
        SpawnParams.Name = TEXT("Theatre_SceneProxyCamera");
        SpawnParams.SpawnCollisionHandlingOverride =
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        SceneProxyCameraActor = World->SpawnActor<ACameraActor>(
            ACameraActor::StaticClass(), FTransform::Identity, SpawnParams);
    }

    // 6. Lock the first perspective viewport to the proxy camera
    SwitchViewportToActor(SceneProxyCameraActor);

    // 7. Register per-frame delegate
    if (SceneModeTimeHandle.IsValid())
        OnTheatreTimeChanged.Remove(SceneModeTimeHandle);

    SceneModeTimeHandle = OnTheatreTimeChanged.AddUObject(
        this, &UTheatreTimeline::OnSceneModeFrameChanged);
}

// ---------------------------------------------------------------------------
// ExitSceneMode
// ---------------------------------------------------------------------------
void UTheatreTimeline::ExitSceneMode()
{
    // Remove per-frame delegate
    if (SceneModeTimeHandle.IsValid())
    {
        OnTheatreTimeChanged.Remove(SceneModeTimeHandle);
        SceneModeTimeHandle.Reset();
    }

    // Release viewport lock
    SwitchViewportToActor(nullptr);

    SceneStageActor = nullptr;
}

// ---------------------------------------------------------------------------
// OnSceneModeFrameChanged  (called every frame in scene mode during playback)
// ---------------------------------------------------------------------------
void UTheatreTimeline::OnSceneModeFrameChanged(FFrameNumber OldFrame, FFrameNumber NewFrame)
{
    if (!IsValid(SceneProxyCameraActor) || !IsValid(SceneStageActor))
        return;

    UTheatreShots* Shot = GetShotForMasterFrame(NewFrame);
    if (!Shot || Shot->GetActiveCamera().IsEmpty())
        return;

    // The scene USD stage actor generates UE actors for each prim in the active clip.
    // Look up the camera prim's generated UObject list and copy its transform.
    //
    // NOTE: AUsdStageActor::GetGeneratedObjects(UE::FUsdPrim) is the correct API.
    // If the engine version you target exposes a different signature (e.g. by FString
    // prim path), adjust accordingly.
    UE::FUsdStage Stage = SceneStageActor->GetUsdStage();
    if (!Stage)
        return;

    const UE::FSdfPath CamPrimPath(*Shot->GetActiveCamera());
    UE::FUsdPrim CamPrim = Stage.GetPrimAtPath(CamPrimPath);
    if (!CamPrim)
        return;

    TArray<UObject*> Generated = SceneStageActor->GetGeneratedObjects(CamPrim);
    for (UObject* Obj : Generated)
    {
        if (UCameraComponent* CamComp = Cast<UCameraComponent>(Obj))
        {
            if (AActor* CamActor = CamComp->GetOwner())
            {
                SceneProxyCameraActor->SetActorTransform(CamActor->GetActorTransform());
                break;
            }
        }
    }
}
```

---

## 4. TheatreStatics.h — UpdateMasterClips

**File**: `Source/Theatre/Public/TheatreStatics.h`

Add `FromJson` to `FPythonArg` (after the existing `From<T>` template):
```cpp
// Direct wrapper for a pre-built JSON value (used when building complex types
// like arrays of JSON objects that don't map to a single C++ type).
static FPythonArg FromJson(TSharedPtr<FJsonValue> JsonValue)
{
    FPythonArg A;
    A.JsonValue = JsonValue;
    return A;
}
```

Add a forward declaration before the `UCLASS()`:
```cpp
class UTheatreScene;
```

Add to the `UTheatreStatics` public section (alongside the other static methods):
```cpp
/**
 * Recompute master frame offsets from each shot's ShotDuration,
 * serialize the full shot list as JSON, and call the Python
 * update_master_clips handler to create/update
 *   {seq}_scene.usda   and
 *   {seq}_scene_clips.usda
 * at the sequence root on disk.
 *
 * Returns the absolute path to {seq}_scene.usda, or an empty string on failure.
 * Does NOT trust Shot->StartFrame — computes offsets independently from ShotDuration.
 */
static FString UpdateMasterClips(const UTheatreScene* Scene);
```

---

## 5. TheatreStatics.cpp — UpdateMasterClips

**File**: `Source/Theatre/Private/TheatreStatics.cpp`

Add this include near the top:
```cpp
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
```

Add this implementation:
```cpp
FString UTheatreStatics::UpdateMasterClips(const UTheatreScene* Scene)
{
    if (!Scene)
        return FString();

    // Gather context from environment (same as other handlers).
    const FString ProjRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJ_ROOT"));
    const FString Proj     = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJ"));
    const FString SeqName  = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));

    if (ProjRoot.IsEmpty() || Proj.IsEmpty() || SeqName.IsEmpty())
    {
        UE_LOG(LogTemp, Error,
            TEXT("UpdateMasterClips: missing env vars (MVL_PROJ_ROOT / MVL_PROJ / MVL_SCOPE)"));
        return FString();
    }

    // Build the shots JSON array.
    // Recompute master frame offsets from ShotDuration — do NOT use Shot->StartFrame.
    TArray<TSharedPtr<FJsonValue>> ShotArray;
    int32 MasterOffset = 0;
    const float FrameRate = 24.f; // TODO: thread TargetFrameRate through here if it varies

    for (const UTheatreShots* Shot : Scene->GetShots())
    {
        if (!Shot)
            continue;

        const int32 DurationFrames = (int32)(Shot->ShotDuration * FrameRate);

        TSharedPtr<FJsonObject> ShotObj = MakeShared<FJsonObject>();
        ShotObj->SetStringField(TEXT("path"),         Shot->UsdStagePath);
        ShotObj->SetNumberField(TEXT("master_start"), static_cast<double>(MasterOffset));
        ShotObj->SetNumberField(TEXT("shot_start"),   static_cast<double>(Shot->ShotStartFrame.Value));
        ShotObj->SetNumberField(TEXT("shot_end"),     static_cast<double>(Shot->GetEndFrame().Value));

        ShotArray.Add(MakeShared<FJsonValueObject>(ShotObj));
        MasterOffset += DurationFrames;
    }

    // Positional args: proj_root, proj, seq_name, shots[]
    TArray<FPythonArg> Args;
    Args.Add(FPythonArg::From(ProjRoot));
    Args.Add(FPythonArg::From(Proj));
    Args.Add(FPythonArg::From(SeqName));
    Args.Add(FPythonArg::FromJson(MakeShared<FJsonValueArray>(ShotArray)));

    FString Result = TheatreExecutePythonCmd(TEXT("update_master_clips"), Args, {});

    // EvaluateStatement wraps string returns in double-quotes — strip them.
    if (Result.StartsWith(TEXT("\"")) && Result.EndsWith(TEXT("\"")))
        Result = Result.Mid(1, Result.Len() - 2);

    return Result;
}
```

---

## 6. STheatreTimeline.cpp — Scene Mode Integration

**File**: `Source/TheatreTimeline/Private/Widgets/STheatreTimeline.cpp`

Add include at top:
```cpp
#include "TheatreStatics.h"
```

### Replace `OnSceneButtonClicked`

**Current** (lines 59–67):
```cpp
FReply STheatreTimeline::OnSceneButtonClicked()
{
    UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
    TSS->UnloadShot();
    
    bIsInShotMode = false;
    BuildWidget();
    return FReply::Handled();
}
```

**New**:
```cpp
FReply STheatreTimeline::OnSceneButtonClicked()
{
    UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
    if (!TSS)
        return FReply::Handled();

    TSS->UnloadShot();

    // Generate / update the scene clips file and load the scene stage.
    if (const UTheatreScene* Scene = TSS->GetScene())
    {
        const FString SceneStagePath = UTheatreStatics::UpdateMasterClips(Scene);
        if (!SceneStagePath.IsEmpty())
        {
            TSS->EnterSceneMode(SceneStagePath);
        }
        else
        {
            UE_LOG(LogTemp, Warning,
                TEXT("STheatreTimeline: UpdateMasterClips returned empty path; scene stage not loaded"));
        }
    }

    bIsInShotMode = false;
    BuildWidget();
    return FReply::Handled();
}
```

### Replace `OpenShot`

**Current** (lines 554–558):
```cpp
void STheatreTimeline::OpenShot(UTheatreShots* Shot)
{
    bIsInShotMode = true;
    BuildWidget();
}
```

**New**:
```cpp
void STheatreTimeline::OpenShot(UTheatreShots* Shot)
{
    // Release viewport lock and remove per-frame scene-mode delegate
    // before switching to shot mode.
    if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
    {
        TSS->ExitSceneMode();
    }

    bIsInShotMode = true;
    BuildWidget();
}
```

---

## 7. update_master_clips.py — New Python Script

**File**: `Content/Python/scripts/update_master_clips.py`

```python
"""
update_master_clips.py
======================
Creates or regenerates the value-clips files for a sequence:

    {seq_dir}/{seq_name}_scene_clips.usda   ← clip metadata on /world (always overwritten)
    {seq_dir}/{seq_name}_scene.usda         ← scene root  (created once; sublayers stable)

Called by UTheatreStatics::UpdateMasterClips via the theatre_dispatch bridge.

Arguments (positional, decoded from JSON):
    proj_root  : str  – e.g. "C:/projects"
    proj       : str  – e.g. "my_project"
    seq_name   : str  – e.g. "sq01"
    shots      : list of dicts, each:
        {
            "path":         str   – absolute path to the shot's root .usda
            "master_start": int   – master timeline frame at which this shot begins
            "shot_start":   int   – shot-internal start timecode (e.g. 1001)
            "shot_end":     int   – shot-internal end timecode (inclusive, e.g. 1120)
        }

Returns:
    str – absolute path to {seq_name}_scene.usda, or "" on failure.
"""

from __future__ import annotations
from pathlib import Path


def update_master_clips(proj_root: str, proj: str, seq_name: str, shots: list) -> str:
    """
    Create or regenerate scene value-clip files for the given sequence.
    Returns the absolute path to {seq_name}_scene.usda.
    """
    from pxr import Sdf, Usd  # lazy import — pxr may not be on sys.path at module load

    seq_dir    = Path(proj_root) / proj / "publish" / "sequences" / seq_name
    clips_path = seq_dir / f"{seq_name}_scene_clips.usda"
    scene_path = seq_dir / f"{seq_name}_scene.usda"

    seq_dir.mkdir(parents=True, exist_ok=True)

    if not shots:
        return ""

    # ------------------------------------------------------------------ #
    # 1. Build clip metadata lists
    # ------------------------------------------------------------------ #
    asset_paths: list[str] = []
    active:      list[tuple[float, float]] = []
    times:       list[tuple[float, float]] = []

    for i, shot in enumerate(shots):
        shot_usda_path = Path(shot["path"])
        rel_path = _relative_to(shot_usda_path, seq_dir)

        asset_paths.append(rel_path)
        active.append((float(shot["master_start"]), float(i)))

        master_start = float(shot["master_start"])
        shot_start   = float(shot["shot_start"])
        shot_end     = float(shot["shot_end"])
        duration     = shot_end - shot_start          # duration in shot-internal frames
        master_end   = master_start + duration        # exclusive end on master timeline

        times.append((master_start, shot_start))
        times.append((master_end,   shot_end))

    # ------------------------------------------------------------------ #
    # 2. Write (overwrite) the clips layer
    # ------------------------------------------------------------------ #
    # Always create fresh to guarantee clean state.
    if clips_path.exists():
        clips_path.unlink()

    clips_layer = Sdf.Layer.CreateNew(str(clips_path))
    if not clips_layer:
        return ""

    with Sdf.ChangeBlock():
        world_spec = Sdf.PrimSpec(clips_layer, "world", Sdf.SpecifierOver)

        # Build the clips dictionary value.
        # USD ClipsAPI stores clip metadata as a custom VtDictionary on the prim.
        # The cleanest way from Python is to use Usd.ClipsAPI on a temporary stage.

    clips_layer.Save()

    # Open a temporary in-memory stage pointing at clips_layer so we can
    # use the Usd.ClipsAPI high-level interface.
    tmp_stage = Usd.Stage.Open(str(clips_path))
    if not tmp_stage:
        return ""

    world_prim = tmp_stage.GetPrimAtPath("/world")
    if not world_prim:
        world_prim = tmp_stage.DefinePrim("/world")

    clips_api = Usd.ClipsAPI(world_prim)

    # Set asset paths (Sdf.AssetPath list)
    clips_api.SetClipAssetPaths(
        [Sdf.AssetPath(p) for p in asset_paths],
        "default"
    )

    # Set active [(master_frame, clip_index), ...]
    clips_api.SetClipActive(active, "default")

    # Set times [(master_frame, clip_frame), ...]
    clips_api.SetClipTimes(times, "default")

    # ClipSets must explicitly name the set
    clips_api.SetClipSets(["default"])

    tmp_stage.GetRootLayer().Save()

    # ------------------------------------------------------------------ #
    # 3. Create scene root layer (once; stable sublayers)
    # ------------------------------------------------------------------ #
    master_usda_rel = f"master/lay/layout/{seq_name}_master.usda"
    clips_rel       = f"{seq_name}_scene_clips.usda"

    if not scene_path.exists():
        scene_layer = Sdf.Layer.CreateNew(str(scene_path))
        if not scene_layer:
            return ""

        # Total duration = last shot's master_end
        last_shot    = shots[-1]
        total_frames = (
            float(last_shot["master_start"])
            + float(last_shot["shot_end"]) - float(last_shot["shot_start"])
        )

        scene_layer.subLayerPaths = [clips_rel, master_usda_rel]
        scene_layer.defaultPrim   = "world"
        scene_layer.startTimeCode = 0.0
        scene_layer.endTimeCode   = total_frames
        scene_layer.timeCodesPerSecond = 24.0
        scene_layer.metersPerUnit  = 1.0
        scene_layer.upAxis         = "Y"
        scene_layer.Save()
    else:
        # Layer exists — just refresh endTimeCode so it matches the current shot list.
        scene_layer = Sdf.Layer.FindOrOpen(str(scene_path))
        if scene_layer:
            last_shot    = shots[-1]
            total_frames = (
                float(last_shot["master_start"])
                + float(last_shot["shot_end"]) - float(last_shot["shot_start"])
            )
            scene_layer.endTimeCode = total_frames
            scene_layer.Save()

    return str(scene_path)


# --------------------------------------------------------------------------- #
# Helpers
# --------------------------------------------------------------------------- #

def _relative_to(target: Path, base: Path) -> str:
    """
    Return a forward-slash relative path from base directory to target.
    Falls back to the absolute path (with forward slashes) if the paths
    are on different drives.
    """
    try:
        return target.relative_to(base).as_posix()
    except ValueError:
        return target.as_posix()
```

---

## 8. theatre_dispatch.py — Registration

**File**: `Content/Python/scripts/theatre_dispatch.py`

Add the handler function (alongside the other `_xxx` wrappers):
```python
def _update_master_clips(proj_root: str, proj: str, seq_name: str, shots: list) -> str:
    from scripts.update_master_clips import update_master_clips
    return update_master_clips(proj_root, proj, seq_name, shots)
```

Register in `_REGISTRY`:
```python
_REGISTRY = {
    # ... existing entries ...
    "update_master_clips": _update_master_clips,
}
```

---

## 9. Build.cs Notes

| Module | Change needed |
|---|---|
| `Theatre.Build.cs` | None — already has `LevelEditor`, `CinematicCamera`, `Engine`, `USDStage`. |
| `TheatreTimeline.Build.cs` | None — calls `UTheatreTimeline::EnterSceneMode` and `UTheatreStatics::UpdateMasterClips`, both in the `Theatre` module which is already `PublicDependencyModuleNames`. |

---

## Verification Checklist

1. **Env vars present**: `MVL_PROJ_ROOT`, `MVL_PROJ`, `MVL_SCOPE` must be set by the shell launcher before UE starts.
2. **Bug fix 1**: Open a scene, change EndFrame via the timeline UI, close and reopen the project → EndFrame should be restored correctly.
3. **Bug fix 3**: Create a new shot via the scene timeline → timeline EndFrame should extend automatically; `{seq}_scene_clips.usda` should be regenerated on disk.
4. **Clips file**: After `OnSceneButtonClicked`, verify `{seq_dir}/{seq}_scene_clips.usda` exists and contains correct `active` / `times` entries.
5. **Scene stage load**: USD stage actor's root layer should switch to `{seq}_scene.usda`; prim hierarchy from both shots should be visible.
6. **Proxy camera**: A `Theatre_SceneProxyCamera` actor should appear in the world outliner when scene mode is active.
7. **Viewport lock**: First perspective viewport should be locked to the proxy camera.
8. **Camera switching**: During playback across the shot boundary, `SceneProxyCameraActor`'s transform should update to the new shot's active camera.
9. **Exit scene mode**: Opening a shot should call `ExitSceneMode()` → viewport unlocked, per-frame delegate removed.

---

## Known Caveats

### `AUsdStageActor::RootLayer` property trigger

Setting `RootLayer.FilePath` and posting a property-change event is the canonical C++ equivalent of the Python `set_editor_property("RootLayer", path)`. If the editor version you target uses a different mechanism (e.g. `OpenUsdStage(path)`), replace that block in `EnterSceneMode`.

### `AUsdStageActor::GetGeneratedObjects`

The generated-object lookup in `OnSceneModeFrameChanged` uses `GetGeneratedObjects(UE::FUsdPrim)`. Verify against the actual `USDStageActor.h` header — the signature may differ (e.g. it may take `const FString&` instead of `UE::FUsdPrim`). The pattern of finding a `UCameraComponent` in the result and reading its owner's transform is correct regardless of which overload is available.

### USD ClipsAPI and `SetClipActive` value types

`Usd.ClipsAPI.SetClipActive` expects a `VtArray<GfVec2d>` in C++. From Python it accepts a list of `(float, float)` tuples. Verify this works in the version of pxr bundled with your UE5 install — older builds may require `Vt.Vec2dArray(active)` explicitly.
