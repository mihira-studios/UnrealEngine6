// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreCameraConsoleModule.h"

//#include "CameraSensorDB.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreCameraContextStack.h"
#include "Contexts/FCameraLiveOperationContext.h"
#include "Contexts/FCameraTakeRecordingContext.h"
#include "Widgets/SCameraConsoleViewfinder.h"
#include "Widgets/SCameraHudOverlay.h"
#include "Widgets/STheatreToast.h"

#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "CameraFinderGeometry.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "CameraConsoleCameraAccess.h"
#include "CameraConsolePersistence.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "CineCameraComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "TheatreStatics.h"
#include "TheatreSceneCamera.h"
#include "HAL/PlatformTime.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SCameraLensPill.h"
#include "Widgets/SCameraLensScrubBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/NativeWidgetHost.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Layout/SBox.h"
#include "Components/TextBlock.h"
#include "Components/PanelWidget.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/SCameraFinderFrame.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "CineCameraActor.h"

#define LOCTEXT_NAMESPACE "TheatreCameraConsole"

// Diagnostics for "the viewfinder doesn't update to the selected camera" -- every decision point
// that can silently no-op the pilot call (bad prim resolve, missing viewport service, the
// recording guard) logs here, so a report of that symptom can be pinned to an exact cause from the
// Output Log instead of guessed at. Always on (Display), not gated behind a CVar: this path is rare
// enough (once per console open/retarget) that always logging it costs nothing.
DEFINE_LOG_CATEGORY_STATIC(LogTheatreCameraConsolePilot, Display, All);

void FTheatreCameraConsoleModule::StartupModule()
{
	SensorDB = MakeUnique<FCameraSensorDB>();
	SensorDB->Load(); // logs + degrades gracefully if Content/Resources/CameraSensorDB.json is absent

	IModularFeatures::Get().RegisterModularFeature(ITheatreCameraHandlerFactory::GetFeatureName(), this);

	// A save must include a console camera move released a moment ago (still inside the idle window).
	PreSaveStageHandle = UTheatreStatics::OnPreSaveStage.AddRaw(this, &FTheatreCameraConsoleModule::FlushPendingCameraWriteBacks);

	// Give each new VCam the console's framing for its camera (delivery aspect + guides).
	VCamSessionStartedHandle = UTheatreVCamTake::OnSessionStarted().AddRaw(this, &FTheatreCameraConsoleModule::ApplyConsoleFramingToVCam);

	// Console changes are saved as they happen (lens, per-camera settings, operator preferences).
	SavedOperatorSettingsJson = CameraConsolePersistence::LoadOperatorSettings();
	// ...and edits still inside their idle window land before a shot / mode switch changes the edit layer.
	PreStageRecomposeHandle = UTheatreStatics::OnPreStageRecompose.AddRaw(this, &FTheatreCameraConsoleModule::FlushPendingCameraWriteBacks);
	PersistenceTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FTheatreCameraConsoleModule::TickConsolePersistence), 0.1f);
}

namespace
{
	/** How long a console change must sit still before it is saved: a slider drag or stick zoom is one write,
	 *  not one per tick (same window as the console's camera-move write-back). */
	constexpr double ConsolePersistIdleSeconds = 0.35;
	/** A failed write (stage mid-transition, handler error) keeps the edit and tries again after this long. */
	constexpr double ConsolePersistRetrySeconds = 2.0;

	/** What the persistence tick knows about one camera (keyed by prim path, like StateByPrimPath). */
	struct FConsolePersistWatch
	{
		/** The actor the lens baseline was taken from; a regenerated actor re-baselines. */
		TWeakObjectPtr<AActor> Actor;
		/** Lens as USD holds it: last read after a USD-driven change, or last saved. */
		CameraConsolePersistence::FLensValues Baseline;
		CameraConsolePersistence::FLensValues Pending;
		double LensChangedAt = 0.0;
		bool bLensDirty = false;
		bool bHasBaseline = false;
		bool bFocusWasDriven = false;
		float StageTime = 0.f;
		/** Edit target the baseline was taken under. A pending edit is never written into a different layer. */
		FString EditTarget;
		/** The baseline was taken in scene view, where lens changes are preview only (IsSceneView). */
		bool bPreviewOnly = false;
		/** The "preview only" toast was shown for this camera during the current scene-view visit. */
		bool bPreviewNoticeShown = false;

		/** Stage (root layer) whose stored settings were read into the state; empty until that succeeds. Camera
		 *  settings are never written before it, so defaults cannot overwrite settings not read yet. */
		FString RestoredForStage;
		FString SavedCameraJson;
		FString PendingCameraJson;
		double CameraJsonChangedAt = 0.0;
	};
	/** Shared refs: a reference into the map must survive the Python dispatches made while holding it. */
	TMap<FString, TSharedRef<FConsolePersistWatch>> GPersistWatch;

	TSharedRef<FConsolePersistWatch> WatchFor(const FString& PrimPath)
	{
		if (const TSharedRef<FConsolePersistWatch>* Found = GPersistWatch.Find(PrimPath))
		{
			return *Found;
		}
		return GPersistWatch.Add(PrimPath, MakeShared<FConsolePersistWatch>());
	}

	/** Prim paths the stage actor re-read from USD since the last persistence tick (OnUsdPrimChanged). A camera's
	 *  lens changing because USD changed is not an edit to save - it moves the baseline instead. */
	TArray<FString> GUsdChangedPrimPaths;

	FString GPendingOperatorJson;
	double GOperatorChangedAt = 0.0;

	AUsdStageActor* FindEditorStageActor()
	{
		UWorld* World = (GEditor && !GEditor->PlayWorld) ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	/** A take is being recorded: the camera prim is not written until it is over (the take owns the lens). */
	bool IsTakeRecording()
	{
		return UTheatreCameraTake::bIsRecording() || UTheatreVCamTake::IsRecording();
	}

	/** Theatre camera prims all live under /world; anything else is the actor-path fallback key (non-USD actor). */
	bool IsUsdCameraKey(const FString& Key)
	{
		return Key.StartsWith(TEXT("/world/"));
	}

	/** cam_<scope>, the scene camera each shot's clip bakes its active camera onto (UTheatreTimeline::GetSceneCameraPrimPath). */
	bool IsSceneCameraKey(const FString& Key)
	{
		const FString Scope = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
		return !Scope.IsEmpty() && Key == FString::Printf(TEXT("/world/%s/cameras/cam_%s"), *Scope, *Scope);
	}

	/** Whether the stage actor re-reads this camera prim on a time change: it does for prims with a time-varying
	 *  attribute (its own transform, lens, or clip-sourced values), and leaves every other prim's component alone. */
	bool IsCameraPrimTimeVarying(AUsdStageActor& StageActor, const FString& PrimPath)
	{
		const UE::FUsdPrim Prim = StageActor.GetUsdStage().GetPrimAtPath(UE::FSdfPath(*PrimPath));
		if (!Prim)
		{
			return true; // unknown: re-baseline, as before
		}
		for (const UE::FUsdAttribute& Attr : Prim.GetAttributes())
		{
			if (Attr.ValueMightBeTimeVarying())
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Scene view: Shot Design with no shot open - the scene clips compose over master and master is the edit
	 * target. A lens written there lands in master, where every shot with its own lens value (keyed into its clip)
	 * overrides it, so the change would look like it reverts as soon as the playhead moves. Lens changes in scene
	 * view are therefore preview only (user decision 2026-10-21); set lenses in Set Design or inside a shot.
	 * Decided from the composition itself, not the timeline's current shot, so the flush at the start of a shot
	 * switch (OnPreStageRecompose) still sees the mode the edit was made in.
	 */
	bool IsSceneView(AUsdStageActor& StageActor)
	{
		const UE::FUsdStage& Stage = StageActor.GetUsdStage();
		if (!Stage || !Stage.GetEditTarget().GetIdentifier().EndsWith(TEXT("_master.usda")))
		{
			return false;
		}
		for (const FString& SubLayer : Stage.GetRootLayer().GetSubLayerPaths())
		{
			if (SubLayer.EndsWith(TEXT("_scene_clips.usda")))
			{
				return true;
			}
		}
		return false;
	}

	FString StageRootPath(AUsdStageActor& StageActor)
	{
		const UE::FUsdStage& Stage = StageActor.GetUsdStage();
		return Stage ? Stage.GetRootLayer().GetRealPath() : FString();
	}

	FString EditTargetPath(AUsdStageActor& StageActor)
	{
		const UE::FUsdStage& Stage = StageActor.GetUsdStage();
		return Stage ? Stage.GetEditTarget().GetIdentifier() : FString();
	}

	/** Reads the camera's stored console settings (theatre:cameraConsole) from the current stage into State. False
	 *  while that is not possible yet (prim not composed); the persistence tick retries. */
	bool RestoreCameraSettings(AUsdStageActor& StageActor, const FString& PrimPath, FCameraConsoleState& State, FConsolePersistWatch& Watch)
	{
		using namespace CameraConsolePersistence;

		const FString Root = StageRootPath(StageActor);
		if (Root.IsEmpty() || !StageActor.GetUsdStage().GetPrimAtPath(UE::FSdfPath(*PrimPath)))
		{
			return false;
		}

		const FString Stored = ReadCameraSettings(StageActor, PrimPath);
		UCineCameraComponent* Cine = GetCineCameraComponent(State);
		if (!Stored.IsEmpty())
		{
			ApplyCameraSettingsJson(State, Stored);
			// Letterbox is the camera's own bConstrainAspectRatio (the viewfinder reads it back into State on open).
			if (Cine)
			{
				Cine->bConstrainAspectRatio = State.bLetterbox;
			}
			UE_LOG(LogTheatreCameraConsolePilot, Display, TEXT("[Persistence] Restored Camera Console settings of %s."), *PrimPath);
		}
		else if (Cine)
		{
			State.bLetterbox = Cine->bConstrainAspectRatio;
		}

		// What is stored now: only a later change is written.
		Watch.RestoredForStage = Root;
		Watch.SavedCameraJson = CameraSettingsToJson(State);
		Watch.PendingCameraJson.Reset();
		return true;
	}
}

void FTheatreCameraConsoleModule::RestoreSavedSettings(const FString& PrimPath, FCameraConsoleState& State)
{
	CameraConsolePersistence::ApplyOperatorSettingsJson(State, SavedOperatorSettingsJson);
	if (!IsUsdCameraKey(PrimPath))
	{
		return;
	}

	const TSharedRef<FConsolePersistWatch> Watch = WatchFor(PrimPath);
	Watch->RestoredForStage.Reset();
	Watch->bHasBaseline = false;
	Watch->bLensDirty = false;
	if (AUsdStageActor* StageActor = FindEditorStageActor())
	{
		RestoreCameraSettings(*StageActor, PrimPath, State, *Watch);
	}
}

bool FTheatreCameraConsoleModule::TickConsolePersistence(float /*DeltaTime*/)
{
	PersistConsoleState(/*bIgnoreIdle*/ false);
	return true;
}

void FTheatreCameraConsoleModule::FlushConsolePersistence()
{
	PersistConsoleState(/*bIgnoreIdle*/ true);
}

void FTheatreCameraConsoleModule::PersistConsoleState(bool bIgnoreIdle)
{
	using namespace CameraConsolePersistence;

	TArray<FString> UsdChanged = MoveTemp(GUsdChangedPrimPaths);
	GUsdChangedPrimPaths.Reset();
	if (StateByPrimPath.IsEmpty())
	{
		return;
	}
	AUsdStageActor* StageActor = FindEditorStageActor();
	if (!StageActor || !StageActor->GetUsdStage())
	{
		return;
	}
	// So OnUsdPrimChanged reports USD-driven camera changes even before the console was ever opened.
	EnsureBoundToStage(StageActor);

	const bool bRecording = IsTakeRecording();
	const double Now = FPlatformTime::Seconds();
	const float StageTime = StageActor->GetTime();
	const FString StageRoot = StageRootPath(*StageActor);
	const FString EditTarget = EditTargetPath(*StageActor);
	const bool bLensPreviewOnly = IsSceneView(*StageActor);

	// --- Operator preferences: one set for every camera. ---
	bool bOperatorChanged = false;
	for (const TPair<FString, TSharedRef<FCameraConsoleState>>& Pair : StateByPrimPath)
	{
		const FString Json = OperatorSettingsToJson(*Pair.Value);
		if (Json != SavedOperatorSettingsJson)
		{
			bOperatorChanged = true;
			if (Json != GPendingOperatorJson)
			{
				GPendingOperatorJson = Json;
				GOperatorChangedAt = Now;
			}
			break;
		}
	}
	if (!bOperatorChanged)
	{
		GPendingOperatorJson.Reset(); // changed and changed back inside the idle window: nothing to save
	}
	else if (bIgnoreIdle || Now - GOperatorChangedAt >= ConsolePersistIdleSeconds)
	{
		SaveOperatorSettings(GPendingOperatorJson);
		SavedOperatorSettingsJson = GPendingOperatorJson;
		for (const TPair<FString, TSharedRef<FCameraConsoleState>>& Pair : StateByPrimPath)
		{
			ApplyOperatorSettingsJson(*Pair.Value, SavedOperatorSettingsJson);
		}
		GPendingOperatorJson.Reset();
		UE_LOG(LogTheatreCameraConsolePilot, Verbose, TEXT("[Persistence] Saved Camera Console operator preferences."));
	}

	// A copy: the writes below dispatch into Python, and nothing may add a state mid-iteration.
	const TArray<TPair<FString, TSharedRef<FCameraConsoleState>>> States = StateByPrimPath.Array();
	for (const TPair<FString, TSharedRef<FCameraConsoleState>>& Pair : States)
	{
		const FString& PrimPath = Pair.Key;
		if (!IsUsdCameraKey(PrimPath))
		{
			continue;
		}
		FCameraConsoleState& State = *Pair.Value;
		const TSharedRef<FConsolePersistWatch> WatchRef = WatchFor(PrimPath);
		FConsolePersistWatch& Watch = *WatchRef;
		AActor* Actor = State.CameraActor.Get();
		UCineCameraComponent* Cine = GetCineCameraComponent(State);
		if (!Actor || !Cine)
		{
			Watch.bHasBaseline = false;
			Watch.bLensDirty = false;
			continue;
		}

		// --- Per-camera console settings -> theatre:cameraConsole in master. Only once this stage's stored
		// settings have been read, and not mid-take (the camera prim is left alone while a take records). ---
		if (Watch.RestoredForStage == StageRoot || RestoreCameraSettings(*StageActor, PrimPath, State, Watch))
		{
			const FString CameraJson = CameraSettingsToJson(State);
			if (CameraJson != Watch.SavedCameraJson)
			{
				if (CameraJson != Watch.PendingCameraJson)
				{
					Watch.PendingCameraJson = CameraJson;
					Watch.CameraJsonChangedAt = Now;
				}
				if (!bRecording && (bIgnoreIdle || Now >= Watch.CameraJsonChangedAt + ConsolePersistIdleSeconds))
				{
					if (WriteCameraSettings(*StageActor, PrimPath, CameraJson))
					{
						Watch.SavedCameraJson = CameraJson;
					}
					else
					{
						Watch.CameraJsonChangedAt = Now + ConsolePersistRetrySeconds;
					}
				}
			}
		}

		// The stage actor writes a camera prim back from its component whenever the camera is moved (console move
		// write-back, gizmo drag) and takes 'fStop' from the post-process depth-of-field override, which the camera
		// never updates from its aperture (GetCameraView overrides it on the view only). Kept equal to the live
		// aperture, or that write-back would put back the aperture USD held when the camera was last read.
		if (Cine->PostProcessSettings.bOverride_DepthOfFieldFstop
			&& !FMath::IsNearlyEqual(Cine->PostProcessSettings.DepthOfFieldFstop, Cine->CurrentAperture))
		{
			Cine->PostProcessSettings.DepthOfFieldFstop = Cine->CurrentAperture;
		}

		// --- Lens -> the camera prim, in the stage's edit target. ---
		// Never cam_<scope>: every shot's clip bakes its active camera onto it, so a value written to it shows nowhere.
		if (IsSceneCameraKey(PrimPath))
		{
			Watch.bHasBaseline = false;
			Watch.bLensDirty = false;
			continue;
		}
		FLensValues Live = FLensValues::Capture(*Cine);
		const bool bUsdChanged = UsdChanged.ContainsByPredicate([&PrimPath](const FString& Changed)
		{
			return Changed == TEXT("/") || PrimPath == Changed || PrimPath.StartsWith(Changed + TEXT("/"));
		});
		// A new stage time re-reads the camera from USD only when its prim is animated; otherwise the camera keeps
		// whatever the console set, and re-baselining would swallow an edit made during playback or a scrub.
		if (Watch.bHasBaseline && Watch.StageTime != StageTime && !IsCameraPrimTimeVarying(*StageActor, PrimPath))
		{
			Watch.StageTime = StageTime;
		}
		if (!Watch.bHasBaseline || Watch.Actor.Get() != Actor || Watch.StageTime != StageTime || bUsdChanged
			|| bRecording || Watch.EditTarget != EditTarget || Watch.bPreviewOnly != bLensPreviewOnly)
		{
			// USD (a scrub, a take switch, a resync, a new edit target) or a recording now owns the lens. An edit
			// still waiting out its idle window was made before that: keep it, but only into the layer it was made
			// for. (Shot and mode switches flush first - OnPreStageRecompose - so that drop is a last resort.)
			if (Watch.bHasBaseline && Watch.bLensDirty && Watch.Actor.Get() == Actor && !bRecording)
			{
				if (Watch.bPreviewOnly)
				{
					// Made in scene view: preview only, never written.
				}
				else if (Watch.EditTarget == EditTarget)
				{
					WriteLens(*StageActor, PrimPath, Watch.Pending.DiffAsIntrinsics(Watch.Baseline, /*bSkipFocus*/ false));
				}
				else
				{
					UE_LOG(LogTheatreCameraConsolePilot, Warning, TEXT("[Persistence] Lens edit of %s dropped: the edit layer changed before it was saved."), *PrimPath);
				}
			}
			Watch.Baseline = Live;
			Watch.bHasBaseline = true;
			Watch.bLensDirty = false;
			Watch.Actor = Actor;
			Watch.StageTime = StageTime;
			Watch.EditTarget = EditTarget;
			if (Watch.bPreviewOnly != bLensPreviewOnly)
			{
				Watch.bPreviewNoticeShown = false; // a new scene-view visit tells the user again
			}
			Watch.bPreviewOnly = bLensPreviewOnly;
			Watch.bFocusWasDriven = false;
			continue;
		}

		// Focus that Focus Lock tracking (same gate as ApplyFocusLockDistance), the console's own self-heal, or the
		// shot-load 250 m fix-up set is not an edit: a baseline focus of 0 is "unknown", and while tracking drives
		// focus - and once more as it stops - the baseline just follows it.
		const bool bFocusDriven = State.bFocusLocked && !State.bFocusTouchOverride && State.TrackingTargetActor.IsValid();
		if (bFocusDriven || Watch.bFocusWasDriven || Watch.Baseline.FocusDistanceCm <= 0.f)
		{
			Watch.Baseline.FocusDistanceCm = Live.FocusDistanceCm;
		}
		Watch.bFocusWasDriven = bFocusDriven;

		if (Live.NearlyEquals(Watch.Baseline))
		{
			Watch.bLensDirty = false;
			continue;
		}
		if (!Watch.bLensDirty || !Live.NearlyEquals(Watch.Pending))
		{
			Watch.Pending = Live;
			Watch.LensChangedAt = Now;
			Watch.bLensDirty = true;
		}
		if (Watch.bPreviewOnly)
		{
			// Scene view: keep the change on the live camera as a preview, write nothing, and say so once.
			if (bIgnoreIdle || Now >= Watch.LensChangedAt + ConsolePersistIdleSeconds)
			{
				if (!Watch.bPreviewNoticeShown)
				{
					Watch.bPreviewNoticeShown = true;
					STheatreToast::Show(FText::FromString(TEXT("Scene view: lens changes are a preview and are not saved. Set the lens in Set Design (all shots) or inside a shot.")), 6.f);
				}
				UE_LOG(LogTheatreCameraConsolePilot, Display, TEXT("[Persistence] Lens of %s changed in scene view: preview only, not saved."), *PrimPath);
				Watch.Baseline = Live;
				Watch.bLensDirty = false;
			}
		}
		else if (bIgnoreIdle || Now >= Watch.LensChangedAt + ConsolePersistIdleSeconds)
		{
			if (WriteLens(*StageActor, PrimPath, Live.DiffAsIntrinsics(Watch.Baseline, /*bSkipFocus*/ false)))
			{
				Watch.Baseline = Live;
				Watch.bLensDirty = false;
			}
			else
			{
				Watch.LensChangedAt = Now + ConsolePersistRetrySeconds;
			}
		}
	}
}

namespace
{
	/** Everything the console pushes to a VCam, as last pushed -- so the live sync only writes what
	 *  changed in Theatre and never overwrites a value the operator dialled on the phone in between. */
	struct FVCamFramingSnapshot
	{
		float Aspect = 0.f;
		double GridDivisions = 0.0;
		bool bLetterbox = false;
		float FillOpacity = -1.f; // 0..1 alpha of the dimming outside the delivery aspect; 0 = fill off
		FString BodyName;
		float SensorWidth = 0.f, SensorHeight = 0.f;
		float FocalLength = 0.f, Aperture = 0.f, FocusDistance = 0.f;
	};

	TWeakObjectPtr<AActor> GSyncedVCam;
	FVCamFramingSnapshot GLastPushed;
	FTSTicker::FDelegateHandle GVCamSyncTicker;

	/** How often Theatre-side changes are pushed to the VCam while a session is up. Frame-ish rate:
	 *  the phone's lens chips/ruler edit Theatre's camera, and the VCam must follow a drag smoothly. */
	constexpr float VCamSyncIntervalSeconds = 1.f / 30.f;

	/** The Camera Console's own lens chips (FOCAL / STOP / FOCUS) and ruler scrub bar, mounted into the
	 *  phone's live VCam HUD -- the same Slate widgets bound to the same per-camera console state, so
	 *  the phone and the console show and edit one set of values (Theatre's shot camera; the sync above
	 *  carries it to the VCam). Mounted at runtime into each MvlVCamHUD instance's root overlay: nothing
	 *  in the HUD asset changes, and it can never drift from the console's version. */
	struct FVCamLensControls
	{
		TWeakObjectPtr<UUserWidget> Hud;
		TSharedPtr<SCameraLensPill> Pill;
		TSharedPtr<SCameraLensScrubBar> Bar;
		TWeakPtr<FCameraConsoleState> State;
		/** Collapsed to just the lens button (by request: the chips can be tucked away). */
		TSharedPtr<bool> bCollapsed;
		/** Framing panel (guides / safe areas / letterbox / aspect), bottom-left, collapsible too. */
		TSharedPtr<bool> bFramingCollapsed;
		/** Its toggles, re-synced from State so a change made in the console shows on the phone. */
		TArray<TPair<TSharedPtr<STheatreIconToggleButton>, bool FCameraConsoleState::*>> FramingToggles;
		/** HUD widgets already hidden / resized (see TidyHud) -- only for logging once. */
		TSet<FName> Tidied;
		/** Theatre's finder frame painter, and the HUD root overlay whose Slate widget it sits in. */
		TSharedPtr<SWidget> Frame;
		TWeakObjectPtr<UOverlay> RootOverlay;
		TWeakPtr<SOverlay> FrameOverlay;
	};
	TArray<FVCamLensControls> GVCamLensControls;
	FTSTicker::FDelegateHandle GVCamHudTicker;
	/** While the console is open: follows its camera's active take (see OpenConsoleForCamera). */
	FTSTicker::FDelegateHandle GConsoleTakeWatch;
	/** Size of the lens and framing panels on the phone HUD (by request: bigger). Whatever the phone
	 *  HUD draws is also drawn in Theatre at the same size -- the phone shows Theatre's viewport as-is. */
	constexpr float VCamLensControlsScale = 2.0f;
	constexpr float VCamLensScrubBarWidth = 360.f;
	/** Finger drag (viewport px) across the whole Focal/Stop/Focus range on the phone ruler -- about
	 *  three times the console's 640, so a swipe makes fine changes (by request: less sensitive). */
	constexpr float VCamScrubDragPxPerFullRange = 2000.f;
	/** The HUD's centre crosshair (Epic VCamReticle), dimmed to just visible (by request). */
	constexpr float VCamReticleOpacity = 0.12f;
	/** The HUD's record button (Epic VCamRecordButton): just the red dot (its 1.0x time-scale readout
	 *  hidden), a bit larger than stock. */
	constexpr float VCamRecordButtonScale = 1.3f;
	/** Guide and safe-area lines on the phone HUD's finder frame, thicker than the console's (by request). */
	constexpr float VCamFrameLineScale = 1.5f;

	/** Which ruler is open, kept the same on the phone HUD and in the Camera Console: whichever side
	 *  changed since last time wins, and the other follows. Values need no mirroring -- both edit the
	 *  same camera. */
	EConsoleLensField GLastConsoleLensField = EConsoleLensField::None;
	EConsoleLensField GLastPhoneLensField = EConsoleLensField::None;

	void MirrorLensFields(SCameraConsoleViewfinder* Console)
	{
		const EConsoleLensField ConsoleField = Console ? Console->GetOpenLensField() : EConsoleLensField::None;
		EConsoleLensField PhoneField = GLastPhoneLensField;
		for (const FVCamLensControls& Controls : GVCamLensControls)
		{
			if (Controls.Bar.IsValid() && Controls.Bar->GetActiveField() != GLastPhoneLensField)
			{
				PhoneField = Controls.Bar->GetActiveField(); // opened/closed on the phone
				break;
			}
		}

		EConsoleLensField Field = PhoneField;
		if (ConsoleField != GLastConsoleLensField)
			Field = ConsoleField; // changed in the console (wins a same-tick tie)
		else if (Console && PhoneField != ConsoleField)
			Console->OpenLensField(PhoneField);

		for (FVCamLensControls& Controls : GVCamLensControls)
		{
			if (Controls.Bar.IsValid())
			{
				if (Field != EConsoleLensField::None && Controls.bCollapsed.IsValid())
					*Controls.bCollapsed = false; // opened from the console: show the phone's ruler too
				Controls.Bar->OpenField(Field);
			}
		}
		GLastConsoleLensField = Console ? Console->GetOpenLensField() : EConsoleLensField::None;
		GLastPhoneLensField = Field;
	}

	/** Strip the stock HUD down to what Theatre doesn't already draw (runtime only; the asset is
	 *  unchanged). Re-applied every pass: the HUD's own Show/Hide logic may reset visibility.
	 *  - the black info panels: upper-left / upper-right corners and bottom centre (focal, filmback,
	 *    focus, iris, and the pan / tilt / roll readouts) -- by request;
	 *  - the VCam's own crop mask, sensor mask and grid overlay -- Theatre's finder frame (guides,
	 *    safe areas, delivery-aspect outline + fill) is drawn instead, so they'd double up;
	 *  - the stock lens dials (left / right): they pop up a yellow manual-focus-distance readout every
	 *    time focus changes -- every frame during a tap focus lock -- and the lens controls replace them;
	 *  - the record button, enlarged by request (scaled about its right edge, where it sits). */
	void TidyHud(FVCamLensControls& Controls)
	{
		UUserWidget* Hud = Controls.Hud.Get();
		if (!Hud || !Hud->WidgetTree)
			return;
		for (const TCHAR* Name : { TEXT("ScaleBox_UpperLeft"), TEXT("ScaleBox_UpperRight"), TEXT("ScaleBox_BottomCenter"),
			TEXT("SubMask"), TEXT("SensorMask"), TEXT("Overlay"), TEXT("SizeBox_LeftDial"), TEXT("SizeBox_RightDial") })
		{
			UWidget* Widget = Hud->WidgetTree->FindWidget(FName(Name));
			if (!Widget)
			{
				if (!Controls.Tidied.Contains(FName(Name)))
				{
					UE_LOG(LogTemp, Warning, TEXT("VCam: HUD widget '%s' not found - left as is."), Name);
					Controls.Tidied.Add(FName(Name));
				}
				continue;
			}
			if (Widget->GetVisibility() != ESlateVisibility::Collapsed)
				Widget->SetVisibility(ESlateVisibility::Collapsed);
			if (!Controls.Tidied.Contains(FName(Name)))
			{
				Controls.Tidied.Add(FName(Name));
				UE_LOG(LogTemp, Log, TEXT("VCam: phone HUD '%s' hidden."), Name);
			}
		}
		Hud->WidgetTree->ForEachWidget([&Controls](UWidget* Widget)
		{
			// Centre crosshair (Epic VCamReticle): dimmed, not hidden.
			if (Widget && Widget->GetClass()->GetName().StartsWith(TEXT("VCamReticle")))
			{
				if (!FMath::IsNearlyEqual(Widget->GetRenderOpacity(), VCamReticleOpacity))
					Widget->SetRenderOpacity(VCamReticleOpacity);
				if (!Controls.Tidied.Contains(Widget->GetFName()))
				{
					Controls.Tidied.Add(Widget->GetFName());
					UE_LOG(LogTemp, Log, TEXT("VCam: phone HUD crosshair %s dimmed to %.0f%%."), *Widget->GetName(), VCamReticleOpacity * 100.f);
				}
				return;
			}
			// The black corners (and top frame strips) round the screen: Epic's VCamHUDBorder.
			if (Widget && Widget->GetClass()->GetName().StartsWith(TEXT("VCamHUDBorder")))
			{
				if (Widget->GetVisibility() != ESlateVisibility::Collapsed)
					Widget->SetVisibility(ESlateVisibility::Collapsed);
				if (!Controls.Tidied.Contains(Widget->GetFName()))
				{
					Controls.Tidied.Add(Widget->GetFName());
					UE_LOG(LogTemp, Log, TEXT("VCam: phone HUD border %s (black corners) hidden."), *Widget->GetName());
				}
				return;
			}
			if (!Widget || !Widget->GetClass()->GetName().StartsWith(TEXT("VCamRecordButton")))
				return;
			// Just the red dot: hide the "1.0x" time-scale readout. It's nested two user widgets deep
			// (VCamRecordButton > VCamTimeScaleRecord > VCamTimeScale) -- ForEachWidget doesn't enter
			// nested user widgets, so walk them. VCamTimeScaleRecord itself holds the red button: keep it.
			TFunction<void(UUserWidget*)> HideTimeScale = [&Controls, &HideTimeScale](UUserWidget* Outer)
			{
				if (!Outer || !Outer->WidgetTree)
					return;
				Outer->WidgetTree->ForEachWidget([&Controls, &HideTimeScale](UWidget* Inner)
				{
					if (!Inner)
						return;
					const FString ClassName = Inner->GetClass()->GetName();
					if (ClassName == TEXT("VCamTimeScale_C") || Inner->GetName() == TEXT("VCamTimeScale"))
					{
						if (Inner->GetVisibility() != ESlateVisibility::Collapsed)
							Inner->SetVisibility(ESlateVisibility::Collapsed);
						if (!Controls.Tidied.Contains(Inner->GetFName()))
						{
							Controls.Tidied.Add(Inner->GetFName());
							UE_LOG(LogTemp, Log, TEXT("VCam: phone HUD record time-scale readout %s (%s) hidden."), *Inner->GetName(), *ClassName);
						}
						return;
					}
					HideTimeScale(Cast<UUserWidget>(Inner));
				});
			};
			HideTimeScale(Cast<UUserWidget>(Widget));
			if (!Widget->GetRenderTransform().Scale.Equals(FVector2D(VCamRecordButtonScale)))
			{
				Widget->SetRenderTransformPivot(FVector2D(1.f, 0.5f));
				Widget->SetRenderScale(FVector2D(VCamRecordButtonScale));
				if (!Controls.Tidied.Contains(Widget->GetFName()))
				{
					Controls.Tidied.Add(Widget->GetFName());
					UE_LOG(LogTemp, Log, TEXT("VCam: phone HUD record button %s scaled x%.1f."), *Widget->GetName(), VCamRecordButtonScale);
				}
			}
		});
	}

	/** (Re)attach the finder frame under the HUD root overlay's other children. Slate-level, so it is
	 *  lost if UMG rebuilds that overlay -- checked every pass and re-added to the new one. */
	void EnsureFinderFrameMounted(FVCamLensControls& Controls)
	{
		UOverlay* Root = Controls.RootOverlay.Get();
		TSharedPtr<SOverlay> Overlay = Root ? StaticCastSharedPtr<SOverlay>(Root->GetCachedWidget()) : nullptr;
		if (!Controls.Frame.IsValid() || !Overlay.IsValid() || Controls.FrameOverlay.Pin() == Overlay)
			return;
		if (TSharedPtr<SOverlay> Old = Controls.FrameOverlay.Pin())
			Old->RemoveSlot(Controls.Frame.ToSharedRef());
		Overlay->AddSlot(-1000)[ Controls.Frame.ToSharedRef() ];
		Controls.FrameOverlay = Overlay;
	}

	/** Keep the phone's framing toggles showing State (changes made in the console, or elsewhere). */
	void SyncFramingToggles(const FCameraConsoleState& State)
	{
		for (FVCamLensControls& Controls : GVCamLensControls)
		{
			for (const auto& Toggle : Controls.FramingToggles)
			{
				const bool bOn = State.*(Toggle.Value);
				if (Toggle.Key.IsValid() && Toggle.Key->IsToggled() != bOn)
					Toggle.Key->SetToggled(bOn, /*bBroadcast*/ false);
			}
		}
	}

}

bool FTheatreCameraConsoleModule::IsFinderFrameOnVCamHud() const
{
	return UTheatreVCamTake::IsSessionActive() && GVCamLensControls.ContainsByPredicate([](const FVCamLensControls& C)
	{
		return C.Hud.IsValid() && C.FrameOverlay.IsValid();
	});
}

void FTheatreCameraConsoleModule::ApplyConsoleFramingToVCam(AActor* VCamActor, const FString& CameraPrimPath)
{
	// Session start: push everything once (bForce), then keep the VCam in step while it lives.
	GSyncedVCam = VCamActor;
	GLastPushed = FVCamFramingSnapshot();
	SyncVCamFraming(VCamActor, CameraPrimPath, /*bForce*/ true);

	if (!GVCamSyncTicker.IsValid())
	{
		GVCamSyncTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			AActor* VCam = UTheatreVCamTake::GetSessionVCamActor();
			UTheatreVCamTake* Take = UTheatreVCamTake::GetSessionTake();
			if (!VCam || !Take || VCam != GSyncedVCam.Get())
			{
				GVCamSyncTicker.Reset();
				return false; // session over (a new one re-arms this via ApplyConsoleFramingToVCam)
			}
			SyncVCamFraming(VCam, Take->GetParentPrimPath(), /*bForce*/ false);
			MirrorLensFields(ConsolePanel.Get());
			if (AActor* CameraActor = ResolveActorForPrimPath(Take->GetParentPrimPath()))
				SyncFramingToggles(*GetOrCreateState(CameraActor));
			return true;
		}), VCamSyncIntervalSeconds);
	}

	// Lens chips + ruler on the phone HUD (see FVCamLensControls). The HUD appears once the stream is
	// up and is rebuilt if the phone reconnects, so keep looking for unmounted instances.
	GVCamLensControls.Reset();
	GLastConsoleLensField = GLastPhoneLensField = EConsoleLensField::None;
	if (!GVCamHudTicker.IsValid())
	{
		GVCamHudTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			AActor* VCam = UTheatreVCamTake::GetSessionVCamActor();
			UTheatreVCamTake* Take = UTheatreVCamTake::GetSessionTake();
			if (!VCam || !Take)
			{
				GVCamLensControls.Reset();
				GVCamHudTicker.Reset();
				return false; // session over
			}
			AActor* CameraActor = ResolveActorForPrimPath(Take->GetParentPrimPath());
			if (!CameraActor)
				return true;
			const TSharedRef<FCameraConsoleState> State = GetOrCreateState(CameraActor);

			GVCamLensControls.RemoveAll([](const FVCamLensControls& C) { return !C.Hud.IsValid(); });
			for (FVCamLensControls& Controls : GVCamLensControls)
			{
				if (Controls.Pill.IsValid() && Controls.State.Pin() != State)
				{
					Controls.Pill->SetState(State);
					Controls.Bar->SetState(State);
					Controls.State = State;
				}
				if (Controls.Pill.IsValid())
				{
					TidyHud(Controls);
					EnsureFinderFrameMounted(Controls);
				}
			}

			for (TObjectIterator<UUserWidget> It; It; ++It)
			{
				UUserWidget* Hud = *It;
				if (!IsValid(Hud) || Hud->HasAnyFlags(RF_ClassDefaultObject) || !Hud->WidgetTree
					|| Hud->GetClass()->GetName() != TEXT("MvlVCamHUD_C")
					|| GVCamLensControls.ContainsByPredicate([Hud](const FVCamLensControls& C) { return C.Hud.Get() == Hud; }))
				{
					continue;
				}
				FVCamLensControls Controls;
				Controls.Hud = Hud;

				UOverlay* Root = Cast<UOverlay>(Hud->WidgetTree->FindWidget(TEXT("Overlay_1")));
				if (!Root)
					Root = Cast<UOverlay>(Hud->WidgetTree->RootWidget);
				if (!Root)
				{
					UE_LOG(LogTemp, Warning, TEXT("VCam: %s has no root overlay - lens controls not added to the phone HUD."), *Hud->GetName());
					GVCamLensControls.Add(MoveTemp(Controls)); // no widgets: just don't retry this instance
					continue;
				}

				Controls.State = State;
				Controls.Bar = SNew(SCameraLensScrubBar, State)
					.DesiredWidth(FOptionalSize(VCamLensScrubBarWidth))
					.DragPxPerFullRange(VCamScrubDragPxPerFullRange);
				TWeakPtr<SCameraLensScrubBar> WeakBar = Controls.Bar;
				Controls.Pill = SNew(SCameraLensPill, State)
					.OnOpenScrubRequested_Lambda([WeakBar](EConsoleLensField Field)
					{
						if (TSharedPtr<SCameraLensScrubBar> Bar = WeakBar.Pin())
							Bar->ToggleField(Field);
					});

				// Bottom-right, collapsible: [chips][lens button], ruler above. Collapsed = just the button.
				Controls.bCollapsed = MakeShared<bool>(false);
				TSharedPtr<bool> bCollapsed = Controls.bCollapsed;
				auto ExpandedVisibility = [bCollapsed]() { return *bCollapsed ? EVisibility::Collapsed : EVisibility::Visible; };
				TSharedRef<SWidget> Content = SNew(SDPIScaler)
					.DPIScale(VCamLensControlsScale)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.f, 0.f, 0.f, 6.f)
						[
							SNew(SBox)
							.Visibility_Lambda(ExpandedVisibility)
							[
								Controls.Bar.ToSharedRef()
							]
						]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
						[
							SNew(SBorder)
							.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
							.Padding(FMargin(4.f))
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SBox)
									.Visibility_Lambda(ExpandedVisibility)
									[
										Controls.Pill.ToSharedRef()
									]
								]
								+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
								[
									SNew(STheatreIconButton)
									.bFlat(true)
									.Width(32.f)
									.Height(32.f)
									.CornerRadius(8.f)
									.IsFocusable(false)
									.Icon_Lambda([bCollapsed]()
									{
										return FTheatreAppStyle::Get().GetBrush(*bCollapsed ? "Theatre.Icons.Lenses" : "Theatre.Icons.ChevronDown");
									})
									.OnClicked_Lambda([bCollapsed, WeakBar]()
									{
										*bCollapsed = !*bCollapsed;
										if (*bCollapsed)
										{
											if (TSharedPtr<SCameraLensScrubBar> Bar = WeakBar.Pin())
												Bar->CloseField(); // the console's ruler follows (MirrorLensFields)
										}
										return FReply::Handled();
									})
								]
							]
						]
					];

				UNativeWidgetHost* Host = Hud->WidgetTree->ConstructWidget<UNativeWidgetHost>(UNativeWidgetHost::StaticClass(), TEXT("TheatreLensControls"));
				Host->SetContent(Content);
				if (UOverlaySlot* Slot = Root->AddChildToOverlay(Host))
				{
					Slot->SetHorizontalAlignment(HAlign_Right);
					Slot->SetVerticalAlignment(VAlign_Bottom);
					Slot->SetPadding(FMargin(0.f, 0.f, 24.f, 24.f));
				}
				UTheatreVCamTake::AddTapFocusExclusion(Content);

				// Framing panel, bottom-left (mirrors the console's left pill): aspect chip, the four
				// guides, both safe areas, letterbox and aspect fill. Collapsible like the lens panel.
				TWeakPtr<FCameraConsoleState> WeakState = State;
				Controls.bFramingCollapsed = MakeShared<bool>(false);
				TSharedPtr<bool> bFramingCollapsed = Controls.bFramingCollapsed;
				// No aspect chip: the delivery aspect is set from Theatre only (by request).
				TSharedRef<SHorizontalBox> FramingRow = SNew(SHorizontalBox);
				auto AddToggle = [&Controls, &FramingRow, WeakState](const FText& Label, const FSlateBrush* Icon, bool FCameraConsoleState::* Field, TFunction<void(FCameraConsoleState&, bool)> Also = nullptr)
				{
					TSharedPtr<FCameraConsoleState> S = WeakState.Pin();
					TSharedRef<STheatreIconToggleButton> Toggle = SNew(STheatreIconToggleButton)
						.bFlat(true)
						.Width(Icon ? 32.f : 0.f)
						.Height(32.f)
						.CornerRadius(8.f)
						.Label(Label)
						.Icon(Icon)
						.ContentPadding(FMargin(8.f, 4.f))
						.bIsToggled(S.IsValid() && (*S).*Field)
						.OnToggled_Lambda([WeakState, Field, Also](bool bOn)
						{
							if (TSharedPtr<FCameraConsoleState> Pinned = WeakState.Pin())
							{
								(*Pinned).*Field = bOn;
								if (Also)
									Also(*Pinned, bOn);
							}
						});
					FramingRow->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(2.f)[ Toggle ];
					Controls.FramingToggles.Emplace(Toggle, Field);
				};
				AddToggle(FText::FromString(TEXT("Thirds")), nullptr, &FCameraConsoleState::bGuideThirds);
				AddToggle(FText::FromString(TEXT("Phi")), nullptr, &FCameraConsoleState::bGuidePhi);
				AddToggle(FText::FromString(TEXT("Cross")), nullptr, &FCameraConsoleState::bGuideCentralCross);
				AddToggle(FText::FromString(TEXT("Horizon")), nullptr, &FCameraConsoleState::bGuideHorizonLevel);
				AddToggle(FText::GetEmpty(), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.SafeAreaAction"), &FCameraConsoleState::bActionSafe);
				AddToggle(FText::GetEmpty(), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.SafeAreaTitle"), &FCameraConsoleState::bTitleSafe);
				// Letterbox drives the shot camera's real aspect constraint, exactly like the console's
				// button (SCameraConsoleControlStack); SyncVCamFraming carries it to the VCam.
				AddToggle(FText::GetEmpty(), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Letterbox"), &FCameraConsoleState::bLetterbox,
					[](FCameraConsoleState& S, bool bOn)
					{
						if (ACineCameraActor* Cine = Cast<ACineCameraActor>(S.CameraActor.Get()))
						{
							if (UCineCameraComponent* CineComp = Cine->GetCineCameraComponent())
							{
								CineComp->bConstrainAspectRatio = bOn;
								ApplyLetterboxAspectAxisConstraint(CineComp);
							}
						}
					});
				AddToggle(FText::GetEmpty(), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Layers"), &FCameraConsoleState::bAspectRatioFill);

				TSharedRef<SWidget> FramingContent = SNew(SDPIScaler)
					.DPIScale(VCamLensControlsScale)
					[
						SNew(SBorder)
						.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
						.Padding(FMargin(4.f))
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(STheatreIconButton)
								.bFlat(true)
								.Width(32.f)
								.Height(32.f)
								.CornerRadius(8.f)
								.IsFocusable(false)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.FormatToggle"))
								.OnClicked_Lambda([bFramingCollapsed]()
								{
									*bFramingCollapsed = !*bFramingCollapsed;
									return FReply::Handled();
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(SBox)
								.Visibility_Lambda([bFramingCollapsed]() { return *bFramingCollapsed ? EVisibility::Collapsed : EVisibility::Visible; })
								[
									FramingRow
								]
							]
						]
					];
				UNativeWidgetHost* FramingHost = Hud->WidgetTree->ConstructWidget<UNativeWidgetHost>(UNativeWidgetHost::StaticClass(), TEXT("TheatreFramingControls"));
				FramingHost->SetContent(FramingContent);
				if (UOverlaySlot* Slot = Root->AddChildToOverlay(FramingHost))
				{
					Slot->SetHorizontalAlignment(HAlign_Left);
					Slot->SetVerticalAlignment(VAlign_Bottom);
					Slot->SetPadding(FMargin(24.f, 0.f, 0.f, 24.f));
				}
				UTheatreVCamTake::AddTapFocusExclusion(FramingContent);

				// Recording timer, top-centre (by request: the operator sees the countdown and the running REC
				// time on the phone, like Theatre's own "Recording in N" / "● REC" message, which lives in
				// Theatre's window and never reaches the phone). Display only -- taps pass through.
				TSharedRef<SWidget> TimerContent = SNew(SDPIScaler)
					.DPIScale(VCamLensControlsScale)
					.Visibility(EVisibility::HitTestInvisible)
					[
						SNew(SBorder)
						.Visibility_Lambda([]()
						{
							return UTheatreVCamTake::IsCountingDown() || UTheatreVCamTake::IsRecording() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
						})
						.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
						.Padding(FMargin(14.f, 6.f))
						[
							SNew(STextBlock)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
							.ColorAndOpacity_Lambda([]()
							{
								return UTheatreVCamTake::IsRecording()
									? FSlateColor(FLinearColor(1.f, 0.22f, 0.2f))
									: FSlateColor(FLinearColor::White);
							})
							.Text_Lambda([]()
							{
								const float Countdown = UTheatreVCamTake::GetCountdownRemaining();
								if (Countdown >= 0.f)
									return FText::FromString(FString::Printf(TEXT("Recording in %d"), FMath::Max(1, FMath::CeilToInt(Countdown))));
								const double Elapsed = UTheatreVCamTake::GetRecordingElapsedSeconds();
								if (Elapsed < 0.0)
									return FText::GetEmpty();
								const int32 Total = FMath::FloorToInt32(Elapsed);
								// Blinking dot, like a camera's REC tally.
								const TCHAR* Dot = FMath::Fmod(Elapsed, 1.0) < 0.5 ? TEXT("●") : TEXT("○");
								return FText::FromString(FString::Printf(TEXT("%s REC  %02d:%02d"), Dot, Total / 60, Total % 60));
							})
						]
					];
				UNativeWidgetHost* TimerHost = Hud->WidgetTree->ConstructWidget<UNativeWidgetHost>(UNativeWidgetHost::StaticClass(), TEXT("TheatreRecTimer"));
				TimerHost->SetContent(TimerContent);
				TimerHost->SetVisibility(ESlateVisibility::HitTestInvisible);
				if (UOverlaySlot* Slot = Root->AddChildToOverlay(TimerHost))
				{
					Slot->SetHorizontalAlignment(HAlign_Center);
					Slot->SetVerticalAlignment(VAlign_Top);
					Slot->SetPadding(FMargin(0.f, 24.f, 0.f, 0.f));
				}

				// Theatre's finder frame (sensor frame, delivery-aspect outline + fill, guides, safe
				// areas) -- the console's own painter on the same state, so the phone frames exactly
				// like the console. Under every HUD control: added straight to the overlay's Slate
				// widget at a low Z order (UMG would stack a new child on top). The VCam's own masks
				// and grid are hidden by TidyHud. The console hides its copy while this one shows
				// (IsFinderFrameOnVCamHud) -- the HUD is drawn in Theatre's viewport too.
				Controls.Frame = SNew(SCameraFinderFrame)
					.Visibility(EVisibility::HitTestInvisible)
					.LineScale(VCamFrameLineScale)
					.SensorAspectRatio_Lambda([WeakState]()
					{
						TSharedPtr<FCameraConsoleState> S = WeakState.Pin();
						const ACineCameraActor* Cine = S.IsValid() ? Cast<ACineCameraActor>(S->CameraActor.Get()) : nullptr;
						const UCineCameraComponent* CineComp = Cine ? Cine->GetCineCameraComponent() : nullptr;
						return CineComp && CineComp->Filmback.SensorHeight > 0.f ? CineComp->Filmback.SensorWidth / CineComp->Filmback.SensorHeight : 16.f / 9.f;
					})
					.bGuideThirds_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bGuideThirds; })
					.bGuidePhi_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bGuidePhi; })
					.bGuideCentralCross_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bGuideCentralCross; })
					.bGuideHorizonLevel_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bGuideHorizonLevel; })
					.bActionSafe_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bActionSafe; })
					.bTitleSafe_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bTitleSafe; })
					.SelectedDeliveryAspects_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->SelectedDeliveryAspects : TArray<EDeliveryAspectPreset>(); })
					.ActiveDeliveryAspectIndex_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->ActiveDeliveryAspectIndex : INDEX_NONE; })
					.GuideOpacityPercent_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->OverlayLookOpacity : 62.f; })
					.GuideWeightPx_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->OverlayLookWeight : 3.f; })
					.GuideColorOverride_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->OverlayLookColor : FLinearColor(0.925f, 0.941f, 0.961f, 1.f); })
					.AspectRatioOpacityPercent_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->AspectRatioOpacity : 100.f; })
					.AspectRatioWeightPx_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->AspectRatioWeight : 3.f; })
					.AspectRatioColorOverride_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->AspectRatioColor : FLinearColor(0.68f, 0.42f, 1.f, 1.f); })
					.bAspectRatioFill_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() && S->bAspectRatioFill; })
					.AspectRatioFillOpacityPercent_Lambda([WeakState]() { TSharedPtr<FCameraConsoleState> S = WeakState.Pin(); return S.IsValid() ? S->AspectRatioFillOpacity : 45.f; });
				Controls.RootOverlay = Root;
				EnsureFinderFrameMounted(Controls);

				GVCamLensControls.Add(MoveTemp(Controls));
				UE_LOG(LogTemp, Log, TEXT("VCam: lens + framing controls and finder frame added to the phone HUD %s."), *Hud->GetName());
			}
			return true;
		}), 0.5f);
	}
}

void FTheatreCameraConsoleModule::SyncVCamFraming(AActor* VCamActor, const FString& CameraPrimPath, bool bForce)
{
	// Re-resolved every time: a USD resync regenerates the camera actor (camera4_4 -> camera4_5).
	AActor* CameraActor = ResolveActorForPrimPath(CameraPrimPath);
	if (!VCamActor || !CameraActor)
	{
		return;
	}
	// Same per-camera state the console edits (defaults if the console never opened on this camera).
	const TSharedRef<FCameraConsoleState> ConsoleState = GetOrCreateState(CameraActor);
	UCineCameraComponent* ShotCine = CameraActor->FindComponentByClass<UCineCameraComponent>();
	UCineCameraComponent* VCamCine = VCamActor->FindComponentByClass<UCineCameraComponent>();

	FVCamFramingSnapshot Now;
	if (ConsoleState->SelectedDeliveryAspects.IsValidIndex(ConsoleState->ActiveDeliveryAspectIndex))
	{
		Now.Aspect = CameraFinderGeometry::GetDeliveryAspectRatio(ConsoleState->SelectedDeliveryAspects[ConsoleState->ActiveDeliveryAspectIndex]);
	}
	// The VCam grid overlay only draws an evenly divided grid: Thirds = 3, Central Cross = 2 (the
	// halving lines), otherwise 1 (frame border only). Phi / Horizon Level have no stock equivalent.
	Now.GridDivisions = ConsoleState->bGuideThirds ? 3.0 : (ConsoleState->bGuideCentralCross ? 2.0 : 1.0);
	Now.bLetterbox = ConsoleState->bLetterbox;
	// Theatre dims outside the active delivery aspect with black at AspectRatioFillOpacity percent, toggled
	// by bAspectRatioFill (SCameraFinderFrame). The VCam does the same with its SubMask modifier.
	Now.FillOpacity = ConsoleState->bAspectRatioFill ? FMath::Clamp(ConsoleState->AspectRatioFillOpacity / 100.f, 0.f, 1.f) : 0.f;
	if (SensorDB.IsValid() && !ConsoleState->SelectedBodyId.IsEmpty())
	{
		for (const FCameraBodyEntry& Body : SensorDB->GetBodies())
		{
			if (Body.Id == ConsoleState->SelectedBodyId)
			{
				Now.BodyName = FString::Printf(TEXT("%s %s"), *Body.Manufacturer, *Body.Model).TrimStartAndEnd();
				if (!ConsoleState->SelectedSensorModeName.IsEmpty())
					Now.BodyName += TEXT(" - ") + ConsoleState->SelectedSensorModeName;
				break;
			}
		}
	}
	if (ShotCine)
	{
		Now.SensorWidth = ShotCine->Filmback.SensorWidth;
		Now.SensorHeight = ShotCine->Filmback.SensorHeight;
		Now.FocalLength = ShotCine->CurrentFocalLength;
		Now.Aperture = ShotCine->CurrentAperture;
		Now.FocusDistance = ShotCine->FocusSettings.ManualFocusDistance;
	}

	const FVCamFramingSnapshot& Was = GLastPushed;

	// Delivery aspect -> the VCam's crop mask (SubMask, shown on the HUD as e.g. 1.778) and guide frame.
	if (bForce || !FMath::IsNearlyEqual(Now.Aspect, Was.Aspect))
	{
		if (Now.Aspect > 0.f)
		{
			UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("SubMask"), TEXT("CustomAspectRatio"), Now.Aspect);
			UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Overlay"), TEXT("CustomAspectRatio"), Now.Aspect);
		}
	}
	if (bForce || Now.GridDivisions != Was.GridDivisions)
	{
		UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Overlay"), TEXT("Vertical Rows"), Now.GridDivisions);
		UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Overlay"), TEXT("Horizontal Rows"), Now.GridDivisions);
		UE_CLOG(ConsoleState->bGuideThirds && ConsoleState->bGuideCentralCross, LogTemp, Log,
			TEXT("VCam: Thirds and Central Cross are both on; the VCam grid can show one - using Thirds."));
		UE_CLOG(ConsoleState->bGuidePhi || ConsoleState->bGuideHorizonLevel, LogTemp, Log,
			TEXT("VCam: Phi / Horizon Level guides have no VCam equivalent - not shown on the phone."));
	}
	// Letterbox -> the VCam camera's own engine letterbox (the same bConstrainAspectRatio the console
	// toggles on the shot camera).
	if ((bForce || Now.bLetterbox != Was.bLetterbox) && VCamCine)
	{
		VCamCine->bConstrainAspectRatio = Now.bLetterbox;
		// Same as the console's own Letterbox toggle: pick the FOV axis to keep so turning the letterbox
		// off reveals more scene instead of stretching the image (MaintainY/XFOV by sensor shape).
		ApplyLetterboxAspectAxisConstraint(VCamCine);
		UE_LOG(LogTemp, Log, TEXT("VCam: letterbox %s."), Now.bLetterbox ? TEXT("on") : TEXT("off"));
	}
	// Delivery-aspect fill -> the SubMask's dimming (the actor ships it at a fixed 30%, Theatre's
	// default is 45% and can be switched off).
	if (bForce || !FMath::IsNearlyEqual(Now.FillOpacity, Was.FillOpacity))
	{
		UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("SubMask"), TEXT("Mask Opacity"), Now.FillOpacity);
	}
	// Body & Sensor -> the HUD's filmback name; the sensor itself into CameraBody (which re-applies its
	// own Filmback every frame) and the VCam camera.
	if (bForce || Now.BodyName != Was.BodyName)
	{
		if (!Now.BodyName.IsEmpty())
			UTheatreVCamTake::SetVCamModifierString(VCamActor, TEXT("CameraBody"), TEXT("FilmbackName"), Now.BodyName);
	}
	if (ShotCine && (bForce || !FMath::IsNearlyEqual(Now.SensorWidth, Was.SensorWidth) || !FMath::IsNearlyEqual(Now.SensorHeight, Was.SensorHeight)))
	{
		UTheatreVCamTake::SetVCamModifierFilmback(VCamActor, TEXT("CameraBody"), ShotCine->Filmback);
		if (VCamCine)
		{
			VCamCine->SetFilmback(ShotCine->Filmback);
			// The FOV axis choice depends on the sensor's shape -- redo it, as the Body & Sensor sheet does.
			ApplyLetterboxAspectAxisConstraint(VCamCine);
		}
	}
	// Lens: only what changed in Theatre, so a focus / zoom the operator dialled on the phone survives
	// until the same value is changed in Theatre. (bForce skips these -- StartSession already copied them.)
	if (!bForce && ShotCine && VCamCine)
	{
		// Focal length is two-way. Was.FocalLength is the last value both sides agreed on: if Theatre's
		// camera moved off it, Theatre changed it -> phone; otherwise if the VCam moved off it, the phone
		// changed it (zoom dial / pinch) -> Theatre's camera, the same way the console's own focal
		// control does (straight onto the cine component). Theatre wins a same-tick tie.
		constexpr float FocalTolerance = 0.01f;
		if (!FMath::IsNearlyEqual(Now.FocalLength, Was.FocalLength, FocalTolerance))
		{
			VCamCine->SetCurrentFocalLength(Now.FocalLength);
			UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Lens"), TEXT("FocalLength"), Now.FocalLength);
		}
		else if (!FMath::IsNearlyEqual(VCamCine->CurrentFocalLength, Was.FocalLength, FocalTolerance))
		{
			const float PhoneFocal = VCamCine->CurrentFocalLength;
			ShotCine->SetCurrentFocalLength(PhoneFocal);
			Now.FocalLength = PhoneFocal;
			UE_LOG(LogTemp, Log, TEXT("VCam: focal length %.1f mm from the phone -> Theatre camera."), PhoneFocal);
		}
		// Aperture and focus are two-way the same way: the phone's own dials and tap-to-focus change the
		// VCam, and the lens chips (console and phone HUD) must show it.
		constexpr float ApertureTolerance = 0.01f;
		if (!FMath::IsNearlyEqual(Now.Aperture, Was.Aperture, ApertureTolerance))
		{
			VCamCine->SetCurrentAperture(Now.Aperture);
			UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Lens"), TEXT("Iris"), Now.Aperture);
		}
		else if (!FMath::IsNearlyEqual(VCamCine->CurrentAperture, Was.Aperture, ApertureTolerance))
		{
			const float PhoneAperture = VCamCine->CurrentAperture;
			ShotCine->SetCurrentAperture(PhoneAperture);
			Now.Aperture = PhoneAperture;
			UE_LOG(LogTemp, Log, TEXT("VCam: aperture f/%.1f from the phone -> Theatre camera."), PhoneAperture);
		}
		constexpr float FocusToleranceCm = 0.5f;
		if (!FMath::IsNearlyEqual(Now.FocusDistance, Was.FocusDistance, FocusToleranceCm))
		{
			VCamCine->FocusSettings.ManualFocusDistance = Now.FocusDistance;
			UTheatreVCamTake::SetVCamModifierNumber(VCamActor, TEXT("Lens"), TEXT("FocusDistance"), Now.FocusDistance);
		}
		else if (!FMath::IsNearlyEqual(VCamCine->FocusSettings.ManualFocusDistance, Was.FocusDistance, FocusToleranceCm))
		{
			const float PhoneFocus = VCamCine->FocusSettings.ManualFocusDistance;
			// Same as the console's own focus scrub: writing the distance is a no-op unless Manual.
			ShotCine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
			ShotCine->FocusSettings.ManualFocusDistance = PhoneFocus;
			Now.FocusDistance = PhoneFocus;
			// Verbose: a focus lock on a moving character changes this every frame.
			UE_LOG(LogTemp, Verbose, TEXT("VCam: focus %.2f m from the phone -> Theatre camera."), PhoneFocus / 100.f);
		}
	}

	GLastPushed = Now;
}

void FTheatreCameraConsoleModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(ITheatreCameraHandlerFactory::GetFeatureName(), this);

	UTheatreStatics::OnPreSaveStage.Remove(PreSaveStageHandle);
	PreSaveStageHandle.Reset();
	UTheatreStatics::OnPreStageRecompose.Remove(PreStageRecomposeHandle);
	PreStageRecomposeHandle.Reset();
	UTheatreVCamTake::OnSessionStarted().Remove(VCamSessionStartedHandle);
	VCamSessionStartedHandle.Reset();
	if (GVCamSyncTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GVCamSyncTicker);
		GVCamSyncTicker.Reset();
	}
	if (GVCamHudTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GVCamHudTicker);
		GVCamHudTicker.Reset();
	}
	GVCamLensControls.Reset();
	if (CameraWriteBackTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CameraWriteBackTickerHandle);
		CameraWriteBackTickerHandle.Reset();
	}
	PendingCameraWriteBacks.Reset(); // no USD writes during module teardown
	if (PersistenceTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PersistenceTickerHandle);
		PersistenceTickerHandle.Reset();
	}
	GPersistWatch.Empty();
	GUsdChangedPrimPaths.Empty();
	GPendingOperatorJson.Reset();

	// Explicit removal: WatchForConsoleClose is bound with CreateRaw against `this`, so a ticker still
	// registered past this point would call into a destroyed module on its next tick.
	if (ConsoleCloseWatchHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ConsoleCloseWatchHandle);
		ConsoleCloseWatchHandle.Reset();
	}
	if (ResyncRecoveryTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ResyncRecoveryTickerHandle);
		ResyncRecoveryTickerHandle.Reset();
	}
	bConsoleDrivingPilot = false;
	SavedPilotActorBeforeConsole.Reset();

	if (AUsdStageActor* StageActor = ObservedStageActor.Get())
	{
		StageActor->OnPrimChanged.Remove(PrimChangedHandle);
	}
	ObservedStageActor.Reset();
	PrimChangedHandle.Reset();

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		// Mirrors the dock-panel teardown this replaced: clear the full-viewport overlay slot so a
		// destroyed module's widget never lingers mounted.
		ViewportService->SetDockBlockingOverlay(nullptr);
	}
	bConsoleOverlayMounted = false;

	ConsolePanel.Reset();
	HudOverlay.Reset();
	SensorDB.Reset();
	StateByPrimPath.Empty();
	RootContextByActor.Empty();
}

FTheatreCameraConsoleModule& FTheatreCameraConsoleModule::Get()
{
	return FModuleManager::GetModuleChecked<FTheatreCameraConsoleModule>(TEXT("TheatreCameraConsole"));
}

FString FTheatreCameraConsoleModule::GetStateKeyForActor(AActor* CameraActor) const
{
	// Keying by prim path, not actor pointer, is the fix for a real persistence bug (Viewfinder
	// redesign): switching Set Design <-> Shot Design recomposes the USD stage (BuildModeSwitch's
	// OnSwitched calls UTheatreStatics::EnterShotDesign / removes the scene_clips sublayer), and per
	// this codebase's own established pattern -- TheatreUsdOutlinerViewModels had to invent STABLE
	// NODE IDS specifically because "stage resync deletes/renames" generated actors/components, see
	// that module's own doc comments -- a stage recomposition very likely destroys and regenerates
	// the camera actor as a new UObject. A TWeakObjectPtr<AActor> key would go stale at that exact
	// moment and silently start every console-tracked selection (guides, safe areas, letterbox,
	// sensor mode, delivery aspect, ...) over from a blank FCameraConsoleState. The prim path is
	// stable across that regeneration; the actor pointer is not.
	//
	// AUsdStageActor::GetSourcePrimPath is the official reverse of GetGeneratedComponent (already
	// used the other direction in ResolveActorForPrimPath below), and is already the sanctioned
	// idiom for exactly this actor->prim lookup elsewhere in this plugin (e.g.
	// FCameraLiveOperationContext.cpp's record-start path, FCameraTargetPickContext.cpp).
	if (CameraActor)
	{
		if (IUsdStageModule* UsdStageModule = FModuleManager::GetModulePtr<IUsdStageModule>(TEXT("USDStage")))
		{
			AUsdStageActor& UsdStageActor = UsdStageModule->GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
			const FString PrimPath = UsdStageActor.GetSourcePrimPath(CameraActor);
			if (!PrimPath.IsEmpty())
			{
				return PrimPath;
			}
		}
	}

	// Fallback for an actor that isn't USD-generated at all (e.g. a plain test camera dropped into
	// the level): falls back to actor-pointer-shaped identity via its path name. This does NOT
	// survive that actor being destroyed/recreated, same limitation as before this fix -- but that
	// was never the reported bug (USD cameras are), and there is no stable path to key on for a
	// non-USD actor anyway.
	return CameraActor ? CameraActor->GetPathName() : FString();
}

TSharedRef<FCameraConsoleState> FTheatreCameraConsoleModule::GetOrCreateState(AActor* CameraActor)
{
	const FString Key = GetStateKeyForActor(CameraActor);
	if (TSharedRef<FCameraConsoleState>* Existing = StateByPrimPath.Find(Key))
	{
		// Re-point at whichever actor instance is CURRENT for this prim -- may be a freshly
		// regenerated object if a stage resync happened since this state was last touched.
		if ((*Existing)->CameraActor.Get() != CameraActor)
		{
			(*Existing)->CameraActor = CameraActor;
			// A regenerated camera starts with the engine's letterbox default; keep the console's.
			if (UCineCameraComponent* Cine = GetCineCameraComponent(**Existing))
			{
				Cine->bConstrainAspectRatio = (*Existing)->bLetterbox;
			}
		}
		return *Existing;
	}

	TSharedRef<FCameraConsoleState> NewState = MakeShared<FCameraConsoleState>();
	NewState->CameraActor = CameraActor;
	RestoreSavedSettings(Key, *NewState);
	StateByPrimPath.Add(Key, NewState);
	return NewState;
}

TSharedPtr<IInputProcessor> FTheatreCameraConsoleModule::CreateRootCameraContext(AActor* CameraActor)
{
	if (!CameraActor)
	{
		return nullptr;
	}

	TSharedRef<FCameraConsoleState> State = GetOrCreateState(CameraActor);
	TSharedRef<FCameraLiveOperationContext> Ctx = MakeShared<FCameraLiveOperationContext>(CameraActor, State);

	RootContextByActor.Add(TWeakObjectPtr<AActor>(CameraActor), Ctx);

	return Ctx;
}

void FTheatreCameraConsoleModule::PushOverlayContext(AActor* CameraActor, TSharedRef<ITheatreCameraInputContext> Ctx)
{
	if (TWeakPtr<FCameraLiveOperationContext>* Found = RootContextByActor.Find(TWeakObjectPtr<AActor>(CameraActor)))
	{
		if (TSharedPtr<FCameraLiveOperationContext> Root = Found->Pin())
		{
			Root->GetContextStack().Push(Ctx);
		}
	}
}

void FTheatreCameraConsoleModule::PopOverlayContext(AActor* CameraActor)
{
	if (TWeakPtr<FCameraLiveOperationContext>* Found = RootContextByActor.Find(TWeakObjectPtr<AActor>(CameraActor)))
	{
		if (TSharedPtr<FCameraLiveOperationContext> Root = Found->Pin())
		{
			Root->GetContextStack().Pop();
		}
	}
}

void FTheatreCameraConsoleModule::StartOrStopRecording(AActor* CameraActor)
{
	// Guarded (Doc 20 §2.1): stale Actor and a failed GetSourcePrimPath resolution surface a toast
	// instead of dereferencing a possibly-invalid actor / feeding an empty prim path into
	// Shot->AddPrimToShot -- moved verbatim from FCameraLiveOperationContext::HandleKeyDownEvent's
	// old inline FaceButton_Bottom handler, now the ONE shared implementation both gamepad A and the
	// console's own UI Record button call, so either can start/stop recording on its own.
	if (UTheatreCameraTake::bIsRecording())
	{
		UTheatreCameraTake::StopRecording(true);
		return;
	}

	// VCam takes share this button. Second press while recording stops and keeps the take; a press
	// during the countdown cancels it. Either way the VCam session (phone stream) stays up.
	if (UTheatreVCamTake::IsRecording())
	{
		UTheatreVCamTake::StopActiveRecording(true);
		return;
	}
	if (UTheatreVCamTake::IsCountingDown())
	{
		UTheatreVCamTake::CancelCountdown();
		return;
	}

	// BUG FIX (explicit user request): starting recording used to also fire from gamepad A whenever a
	// camera was simply SELECTED, console open or not. Gate strictly to "console must be open" -- and,
	// now that it's console-gated, always operate on the CONSOLE's own bound camera rather than trust
	// whatever actor a caller passes in, so the UI Record button and gamepad A can never disagree
	// about which camera is being recorded.
	if (!bConsoleOverlayMounted || !ConsolePanel.IsValid())
	{
		STheatreToast::Show(FText::FromString(TEXT("Open the Camera Console to record.")));
		return;
	}
	CameraActor = ConsolePanel->GetCameraActor();

	// A lens or setting changed just before Record (still inside its idle window) is saved now: once the take
	// records, the camera prim is left alone until it is over.
	FlushConsolePersistence();

	// A live VCam session is what Record controls, whichever camera the console happens to be open on --
	// otherwise Record on a different camera would tear down the VCam the operator just connected
	// their phone to, or start a Controller take beside it.
	if (UTheatreVCamTake* SessionTake = UTheatreVCamTake::GetSessionTake())
	{
		SessionTake->StartCapture();
		return;
	}

	if (!CameraActor)
	{
		STheatreToast::Show(FText::FromString(TEXT("No camera actor selected -- cannot start recording.")));
		return;
	}

	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = TSS ? TSS->GetCurrentShot() : nullptr;
	if (!Shot)
	{
		return;
	}

	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	const FString CameraPrim = UsdStageActor.GetSourcePrimPath(CameraActor);
	if (CameraPrim.IsEmpty())
	{
		STheatreToast::Show(FText::FromString(TEXT("Could not resolve this camera to a USD prim -- cannot start recording.")));
		return;
	}

	Shot->AddPrimToShot(CameraPrim);

	// The camera's ACTIVE take decides the mode: a VCam take (created from the Outliner's "VCam"
	// entry) records from the phone; anything else falls through to the Controller path below.
	// No session at this point (handled above) -- normally the console already started one on open;
	// StartCapture brings it up if not, then records.
	if (UTheatreVCamTake* VCamTake = Cast<UTheatreVCamTake>(Shot->GetActiveTakeForPrim(CameraPrim)))
	{
		VCamTake->StartCapture();
		return;
	}

	UTheatreCameraTake* CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
	// Recording on a take that already has a recording OVERWRITES it (by request): the new recording
	// replaces the old one only once it is committed -- UTheatreCameraTake::CommitSection drops the
	// old sections and deactivates the old USD file. Cancel / failure keeps the old recording.

	if (!CamTake)
	{
		Shot->AddTakeForPrim(CameraPrim, UTheatreCameraTake::StaticClass(), true);
		CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
	}

	if (CamTake)
	{
		CamTake->AddSection(); // kicks off the 5-second countdown; StartRecording() runs when it ends

		// Make sure the recording-time overlay (shot-type-aligned movement/zoom wiring, see
		// FCameraTakeRecordingContext's header comment) is mounted for the duration of the capture,
		// regardless of which trigger (this call, from either the UI button or gamepad A) started it.
		if (!IsOverlayActiveForCamera(CameraActor))
		{
			TSharedRef<FCameraConsoleState> State = GetOrCreateState(CameraActor);
			TSharedRef<FCameraTakeRecordingContext> Ctx = MakeShared<FCameraTakeRecordingContext>(CameraActor, State);
			PushOverlayContext(CameraActor, Ctx);
		}
	}
}

FString FTheatreCameraConsoleModule::GetOpenConsoleCameraPrimPath() const
{
	return (bConsoleOverlayMounted && ConsolePanel.IsValid()) ? ConsolePanel->GetCameraPrimPath() : FString();
}

bool FTheatreCameraConsoleModule::IsOverlayActiveForCamera(AActor* CameraActor) const
{
	if (const TWeakPtr<FCameraLiveOperationContext>* Found = RootContextByActor.Find(TWeakObjectPtr<AActor>(CameraActor)))
	{
		if (TSharedPtr<FCameraLiveOperationContext> Root = Found->Pin())
		{
			return Root->GetContextStack().Top().IsValid();
		}
	}
	return false;
}

TSharedRef<SCameraHudOverlay> FTheatreCameraConsoleModule::GetOrCreateHudOverlay()
{
	if (!HudOverlay.IsValid())
	{
		HudOverlay = SNew(SCameraHudOverlay);
	}
	return HudOverlay.ToSharedRef();
}

const TArray<FCameraBodyEntry>& FTheatreCameraConsoleModule::GetSensorCatalog() const
{
	static const TArray<FCameraBodyEntry> Empty;
	return SensorDB.IsValid() ? SensorDB->GetBodies() : Empty;
}

AActor* FTheatreCameraConsoleModule::ResolveActorForPrimPath(const FString& PrimPath)
{
	IUsdStageModule* UsdStageModule = FModuleManager::GetModulePtr<IUsdStageModule>(TEXT("USDStage"));
	if (!UsdStageModule)
	{
		return nullptr;
	}

	AUsdStageActor& UsdStageActor = UsdStageModule->GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	EnsureBoundToStage(&UsdStageActor);

	// Same resolution idiom as UTheatreInputSubsystem::OnUsdPrimChanged (TheatreInputSubsystem.cpp).
	USceneComponent* Comp = UsdStageActor.GetGeneratedComponent(PrimPath);
	return Comp ? Comp->GetOwner() : nullptr;
}

void FTheatreCameraConsoleModule::EnsureBoundToStage(AUsdStageActor* StageActor)
{
	if (!StageActor || ObservedStageActor.Get() == StageActor)
	{
		return;
	}

	if (AUsdStageActor* Previous = ObservedStageActor.Get())
	{
		Previous->OnPrimChanged.Remove(PrimChangedHandle);
	}

	ObservedStageActor = StageActor;
	PrimChangedHandle = StageActor->OnPrimChanged.AddRaw(this, &FTheatreCameraConsoleModule::OnUsdPrimChanged);
}

void FTheatreCameraConsoleModule::OnUsdPrimChanged(const FString& PrimPath, bool bResync)
{
	// The stage actor re-read this prim from USD: any camera lens under it now shows USD's value, which is not
	// an edit for the persistence tick to save.
	GUsdChangedPrimPaths.AddUnique(PrimPath);

	// BUG FIX: activating/deactivating a take (the Take sheet's dropdown, or recording starting via
	// UTheatreCameraTake::AddSection/stopping via StopRecording) dispatches into Python to (de)
	// activate that take's USD sublayer, which can resync the stage and destroy/regenerate the
	// console's piloted camera actor. Nothing used to notice, so the console's whole UI effectively
	// "went away" -- still mounted (SetDockBlockingOverlay never cleared), but piloting a stale/
	// destroyed actor with no live view through it. A plain attribute tweak (bResync=false) never
	// invalidates the actor pointer, so only a resync is worth reacting to.
	if (!bResync || !bConsoleOverlayMounted || !ConsolePanel.IsValid())
	{
		return;
	}

	// BUG FIX: a resync notice can fire *during* the stage's own recompose -- actors/components for
	// prims other than PrimPath (in particular our own camera prim) are not guaranteed to have been
	// regenerated yet. Re-resolving synchronously here was grabbing whatever stale/placeholder actor
	// GetGeneratedComponent() happened to return mid-resync (observed: the console ends up piloting
	// an unrelated default-material mesh actor, not the camera). Defer the actual recovery to the very
	// next tick, once this frame's resync has fully settled, and coalesce repeat notices in the same
	// frame into a single pending recovery.
	bPendingResyncRecovery = true;

	if (!ResyncRecoveryTickerHandle.IsValid())
	{
		ResyncRecoveryTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTheatreCameraConsoleModule::RecoverFromPendingResync),
			0.f);
	}
}

bool FTheatreCameraConsoleModule::RecoverFromPendingResync(float)
{
	ResyncRecoveryTickerHandle.Reset(); // one-shot: this tick always unregisters itself (return false)

	if (!bPendingResyncRecovery)
	{
		return false;
	}
	bPendingResyncRecovery = false;

	if (!bConsoleOverlayMounted || !ConsolePanel.IsValid())
	{
		return false;
	}

	const FString OpenPrimPath = ConsolePanel->GetCameraPrimPath();
	if (OpenPrimPath.IsEmpty())
	{
		return false;
	}

	AActor* ResolvedActor = ResolveActorForPrimPath(OpenPrimPath);
	if (!ResolvedActor)
	{
		UE_LOG(LogTheatreCameraConsolePilot, Warning,
			TEXT("[RecoverFromPendingResync] Could not re-resolve the console's own camera ('%s'); the console may now be piloting a stale actor."),
			*OpenPrimPath);
		return false;
	}

	// Sanity check: a resync must resolve back to a camera, never to some other actor kind. Bail out
	// loudly rather than confidently piloting the wrong thing (e.g. a regenerated character actor).
	if (!ResolvedActor->FindComponentByClass<UCineCameraComponent>())
	{
		UE_LOG(LogTheatreCameraConsolePilot, Error,
			TEXT("[RecoverFromPendingResync] Resolved actor '%s' for '%s' has no UCineCameraComponent -- refusing to pilot it. Leaving the console as-is."),
			*ResolvedActor->GetName(), *OpenPrimPath);
		return false;
	}

	UE_LOG(LogTheatreCameraConsolePilot, Display,
		TEXT("[RecoverFromPendingResync] Re-resolved and re-piloting '%s' (actor '%s') so the console survives whatever regenerated it."),
		*OpenPrimPath, *ResolvedActor->GetName());

	// Same recovery OpenConsoleForCamera itself performs on a fresh open: rebind the panel, reselect
	// (so UTheatreInputSubsystem recreates FCameraLiveOperationContext for the NEW actor instance --
	// the old one's Actor weak pointer is now dead), and re-pilot the viewport.
	TSharedRef<FCameraConsoleState> State = GetOrCreateState(ResolvedActor);
	ConsolePanel->SetCamera(ResolvedActor, OpenPrimPath, State);

	if (GEditor)
	{
		GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
		GEditor->SelectActor(ResolvedActor, /*bInSelected*/ true, /*bNotify*/ true);
	}

	BeginConsolePilot(ResolvedActor);
	return false;
}

void FTheatreCameraConsoleModule::OpenConsoleForCamera(const FString& PrimPath)
{
	// The scene camera cam_<scope> (and its cameras scope) is baked by Theatre alone: nothing may open the
	// console on it, since the console pilots the actor and its gamepad context moves it.
	if (TheatreSceneCamera::RefuseProtectedPrimPath(PrimPath, TEXT("open the Camera Console")))
	{
		return;
	}

	AActor* CameraActor = ResolveActorForPrimPath(PrimPath);
	if (!CameraActor)
	{
		UE_LOG(LogTheatreCameraConsolePilot, Warning,
			TEXT("[OpenConsoleForCamera] ResolveActorForPrimPath('%s') returned null -- console NOT opened, nothing piloted."),
			*PrimPath);
		return;
	}
	UE_LOG(LogTheatreCameraConsolePilot, Display,
		TEXT("[OpenConsoleForCamera] '%s' resolved to actor '%s'"), *PrimPath, *CameraActor->GetName());

	// Gamepad camera-drive is entirely selection-driven: UTheatreInputSubsystem only spawns/registers
	// FCameraLiveOperationContext (the input processor that actually moves the actor) from
	// USelection::SelectionChangedEvent, when exactly one ACineCameraActor is selected
	// (TheatreInputSubsystem.cpp::OnActorSelectionChanged). BeginConsolePilot below only locks the
	// VIEW to this actor (ITheatreViewportService::SetPilotActor) -- it does not select it, and
	// neither outliner's "Open Camera Console" button did either, so a console opened without the
	// camera already separately selected beforehand left the stick input with no handler to reach:
	// the view snapped to the lens, but nothing was listening on the other end. Since both outliners
	// are hidden while the console is open (no way to select the camera from within the console once
	// it's up), the console itself has to make this selection happen, every open/retarget -- not
	// conditionally on "is it already selected", since SelectActor is idempotent enough that
	// reselecting the same actor is harmless, and this must also cover retargeting to a DIFFERENT
	// camera while the console stays open.
	if (GEditor)
	{
		GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
		GEditor->SelectActor(CameraActor, /*bInSelected*/ true, /*bNotify*/ true);
	}

	TSharedRef<FCameraConsoleState> State = GetOrCreateState(CameraActor);

	TSharedRef<SWidget> CamConsolePanel = BuildCameraConsolePanel();
	if (!ConsolePanel.IsValid())
	{
		UE_LOG(LogTheatreCameraConsolePilot, Warning,
			TEXT("[OpenConsoleForCamera] BuildCameraConsolePanel() failed to produce a valid ConsolePanel -- aborting before SetCamera/pilot."));
		return;
	}

	ConsolePanel->SetCamera(CameraActor, PrimPath, State);

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		// Full-viewport takeover: dock panels can never cover the chip strip/edge regions, so the
		// console is mounted as a blocking overlay instead of a registered dock panel (Viewfinder
		// redesign). Single-slot -- see SetDockBlockingOverlay's own header comment on the accepted
		// mutual exclusion with anything else that might want this slot (e.g. the slow-task progress
		// card); the console pilots the viewport and captures input regardless, so this is a
		// documented trade-off, not a bug.
		ViewportService->SetDockBlockingOverlay(CamConsolePanel);

		// The legacy per-selection HUD (SCameraHudOverlay) draws guides/tracking that the new frame
		// layer (SCameraFinderFrame, inside the viewfinder widget) now fully replaces for this camera.
		// FCameraLiveOperationContext::OnActivated already guards against re-adding it while the
		// console is open; this explicit removal handles the common case where the camera was
		// already selected (HUD already mounted) BEFORE the console opened.
		if (HudOverlay.IsValid())
		{
			ViewportService->RemoveViewportOverlay(HudOverlay.ToSharedRef());
		}
	}
	bConsoleOverlayMounted = true;

	// Opening the console pilots the camera -- the viewport should actually LOOK THROUGH the lens,
	// not just show it gizmo-selected against the free/scene camera. Deliberately NOT hooked to
	// FCameraLiveOperationContext (constructed on every selection, console open or not) -- see this
	// module's header comment on BeginConsolePilot and .crew/RUN-STATE-taskF.md.
	BeginConsolePilot(CameraActor);

	// If this camera's active take is a VCam take, bring the VCam up for connection right away:
	// spawn it, start the phone stream, show the IP. After BeginConsolePilot so the session saves
	// the console camera as the view to return to when it ends.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		if (UTheatreShots* Shot = Timeline->GetCurrentShot())
		{
			if (UTheatreVCamTake* VCamTake = Cast<UTheatreVCamTake>(Shot->GetActiveTakeForPrim(PrimPath)))
			{
				VCamTake->StartSession();
			}
		}
	}

	// ...and keep it that way while the console stays open: adding or selecting a VCam take from the
	// console's take list starts its phone session right away; switching back to a Controller take
	// ends it (the gamepad drives the camera again). Before this, a take switched inside the console
	// only took effect after closing and reopening it. Never mid-recording / countdown / armed take.
	if (GConsoleTakeWatch.IsValid())
		FTSTicker::GetCoreTicker().RemoveTicker(GConsoleTakeWatch);
	TSharedRef<TWeakObjectPtr<UTheatreTakeBase>> LastSeenTake = MakeShared<TWeakObjectPtr<UTheatreTakeBase>>();
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
		if (UTheatreShots* Shot = Timeline->GetCurrentShot())
			*LastSeenTake = Shot->GetActiveTakeForPrim(PrimPath); // handled just above
	GConsoleTakeWatch = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, PrimPath, LastSeenTake](float)
	{
		if (!bConsoleOverlayMounted || !ConsolePanel.IsValid() || ConsolePanel->GetCameraPrimPath() != PrimPath)
		{
			GConsoleTakeWatch.Reset();
			return false; // console closed, or now operating another camera (that open re-arms this)
		}
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		UTheatreTakeBase* Active = Shot ? Shot->GetActiveTakeForPrim(PrimPath) : nullptr;
		if (Active == LastSeenTake->Get())
			return true;
		if (UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown() || UTheatreVCamTake::IsCaptureArmed())
			return true; // decide once the recording is over
		*LastSeenTake = Active; // one attempt per switch (no retry loop if a start fails)

		if (UTheatreVCamTake* VCamTake = Cast<UTheatreVCamTake>(Active))
		{
			UE_LOG(LogTemp, Log, TEXT("Camera Console: VCam take %s selected - starting its phone session."), *VCamTake->GetName());
			VCamTake->StartSession();
		}
		else if (UTheatreVCamTake* SessionTake = UTheatreVCamTake::GetSessionTake(); SessionTake && SessionTake->GetParentPrimPath() == PrimPath)
		{
			UTheatreVCamTake::EndSession(TEXT("a Controller take was selected in the Camera Console"));
		}
		return true;
	}), 0.25f);
}

void FTheatreCameraConsoleModule::CloseConsole()
{
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockBlockingOverlay(nullptr);
	}
	bConsoleOverlayMounted = false;

	// Un-piloting/restoring Game View is NOT done here directly -- WatchForConsoleClose (already
	// running since BeginConsolePilot) polls bConsoleOverlayMounted and defers the actual restore
	// while a take is recording, exactly as it did for the old dock-panel-closed check. See that
	// function's comment.
}

TSharedRef<SWidget> FTheatreCameraConsoleModule::BuildCameraConsolePanel()
{
	if (!ConsolePanel.IsValid())
	{
		ConsolePanel = SNew(SCameraConsoleViewfinder);
	}

	// No 378px-wide docked-panel wrapper any more -- SCameraConsoleViewfinder IS the full viewport
	// takeover; it sizes and paints itself.
	return ConsolePanel.ToSharedRef();
}

void FTheatreCameraConsoleModule::BeginConsolePilot(AActor* CameraActor)
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService || !CameraActor)
	{
		UE_LOG(LogTheatreCameraConsolePilot, Warning,
			TEXT("[BeginConsolePilot] Aborting: ViewportService=%s CameraActor=%s"),
			ViewportService ? TEXT("valid") : TEXT("NULL"), CameraActor ? *CameraActor->GetName() : TEXT("NULL"));
		return; // no chip dock (e.g. outside Theatre.exe), or a stale resolve -- nothing to pilot/watch through.
	}

	// Never steal the pilot lock away from a camera that is actively recording. Mirrors the identical
	// guard in WatchForConsoleClose (see .crew/RUN-STATE-taskF.md for why this is enforced on BOTH the
	// open/retarget side and the close side, not just close as originally scoped) -- a recording take
	// is driven by whichever camera the viewport is currently piloting, so switching pilot out from
	// under it mid-take would corrupt the capture exactly as a close-triggered un-pilot would.
	if (UTheatreCameraTake::bIsRecording() && ViewportService->GetPilotActor() != CameraActor)
	{
		UE_LOG(LogTheatreCameraConsolePilot, Warning,
			TEXT("[BeginConsolePilot] Aborting: a take is recording and the viewport is piloting a DIFFERENT actor ('%s') than the one requested ('%s') -- refusing to steal the pilot lock."),
			ViewportService->GetPilotActor() ? *ViewportService->GetPilotActor()->GetName() : TEXT("<none>"),
			*CameraActor->GetName());
		return;
	}

	UE_LOG(LogTheatreCameraConsolePilot, Display,
		TEXT("[BeginConsolePilot] Piloting '%s' (previous pilot was '%s', bConsoleDrivingPilot was %s)"),
		*CameraActor->GetName(),
		ViewportService->GetPilotActor() ? *ViewportService->GetPilotActor()->GetName() : TEXT("<none>"),
		bConsoleDrivingPilot ? TEXT("true") : TEXT("false"));

	// Per explicit user report: adding a take and immediately opening the Camera Console for it
	// still showed 0 Focus Distance -- BeginConsolePilot never re-ran
	// UTheatreShots::FixUpDegenerateCameraFocusDistances, so opening the console was a THIRD entry
	// point (besides shot load and STimelineOutliner::ActivateCameraForShot) that could show a
	// camera before it had ever been swept. Unconditional (not gated on bConsoleDrivingPilot), so
	// retargeting the console to a different camera while already open is covered too, same as the
	// outliner's own camera-switch fix.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		if (UTheatreShots* Shot = Timeline->GetCurrentShot())
		{
			Shot->FixUpDegenerateCameraFocusDistances();
		}
	}

	// Per explicit user report ("once we lock focus it shows tracking but when i exit and reenter
	// the console that thing is set to 250"): FixUpDegenerateCameraFocusDistances' own gate is "does
	// this camera have a RECORDED TAKE" (TheatreShots.cpp) -- Focus Lock is a live-only concept it
	// has no way to know about, so it unconditionally flattens FocusMethod back to Manual and
	// ManualFocusDistance back to 250m (or the remembered value) for a Focus-Locked camera the exact
	// same way it would for a genuinely fresh, never-touched one. Immediately re-assert Focus Lock's
	// own correct state for THIS camera right after the sweep -- same fields FCameraLiveOperationContext's
	// constructor re-applies for the analogous "target forgotten on reopen" fix; this call site fires
	// even earlier (BeginConsolePilot, before that context is even constructed), so the sweep's own
	// stomp has to be undone here too, not just there.
	{
		TSharedRef<FCameraConsoleState> PilotState = GetOrCreateState(CameraActor);
		// Not while bFocusTouchOverride is set -- must not undo a deliberate "touch focus, own
		// focus" hand-back the operator already made (CameraConsoleState.h's own comment on that
		// flag). ApplyFocusLockDistance's per-tick re-assert respects the same gate.
		if (PilotState->bFocusLocked && !PilotState->bFocusTouchOverride && PilotState->TrackingTargetActor.IsValid())
		{
			if (ACineCameraActor* CineActor = Cast<ACineCameraActor>(CameraActor))
			{
				if (UCineCameraComponent* CineComp = CineActor->GetCineCameraComponent())
				{
					// Hold current focus; ApplyFocusLockDistance racks from here (see DriveTrackingFocusAtDistance).
					DriveTrackingFocusAtDistance(CineComp, CineComp->FocusSettings.ManualFocusDistance);
				}
			}
		}
	}

	if (!bConsoleDrivingPilot)
	{
		// First engagement since the last restore -- snapshot whatever was piloted before the console
		// took over (matches TheatreInputSubsystem.cpp's OnUsdPrimChanged bRestorePilot idiom: capture
		// the prior state once, restore that exact state later, regardless of what happens in between).
		SavedPilotActorBeforeConsole = ViewportService->GetPilotActor();
		bConsoleDrivingPilot = true;

		// Same snapshot-then-force idiom, for Game View: hides camera frustums/volume wireframes/other
		// editor gizmos so composing a shot isn't fighting visual clutter the audience would never see
		// (mirrors the stock editor's "G" key). Gated on the SAME first-engagement transition as the
		// pilot snapshot above -- a same-panel retarget to a different camera while already open must
		// NOT re-snapshot (Game View is already true from our own doing by then, which would corrupt
		// the restore-to-previous-state on eventual close).
		bSavedGameViewBeforeConsole = ViewportService->IsInGameView();
		ViewportService->SetGameView(true);

		// Same snapshot-then-force idiom, for the stock "camera preview" PIP: it has no business
		// showing while the console owns a dedicated viewfinder for this exact camera.
		bSavedCameraPreviewBeforeConsole = GetDefault<ULevelEditorViewportSettings>()->bPreviewSelectedCameras;
		UTheatreStatics::SetCameraPreviewEnabled(false);

		// Same snapshot-then-force idiom, for the renderer's own DOF blur-kernel radius clamp: per
		// explicit user request ("can't see the effect" on FStop), floor
		// r.DOF.Kernel.MaxForegroundRadius/MaxBackgroundRadius to a console-usable minimum -- see this
		// header's own comment on the two Saved*RadiusBeforeConsole fields for why this otherwise
		// silently caps the optically-correct, FStop-driven blur to near-nothing at anything below
		// Epic Post Process scalability. Raised from an initial 0.05 floor to 0.15 per explicit user
		// follow-up report that the far-plane blur still wasn't prominent enough even after FStop was
		// confirmed wired correctly -- this cvar was the remaining bottleneck, not the wiring.
		if (IConsoleVariable* MaxForegroundRadiusCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.Kernel.MaxForegroundRadius")))
		{
			SavedMaxForegroundRadiusBeforeConsole = MaxForegroundRadiusCVar->GetFloat();
			MaxForegroundRadiusCVar->Set(FMath::Max(SavedMaxForegroundRadiusBeforeConsole, 0.15f), ECVF_SetByCode);
		}
		if (IConsoleVariable* MaxBackgroundRadiusCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.Kernel.MaxBackgroundRadius")))
		{
			SavedMaxBackgroundRadiusBeforeConsole = MaxBackgroundRadiusCVar->GetFloat();
			MaxBackgroundRadiusCVar->Set(FMath::Max(SavedMaxBackgroundRadiusBeforeConsole, 0.15f), ECVF_SetByCode);
		}

		ConsoleCloseWatchHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTheatreCameraConsoleModule::WatchForConsoleClose));
	}

	// A VCam session owns the viewport (it is what the phone sees), so don't pull it away -- tell the
	// session to hand the viewport to this camera when it ends instead.
	if (UTheatreVCamTake::IsSessionActive())
	{
		UE_LOG(LogTheatreCameraConsolePilot, Display,
			TEXT("[BeginConsolePilot] '%s' will be piloted once the VCam session ends; the VCam holds the viewport."), *CameraActor->GetName());
		UTheatreVCamTake::SetPilotAfterSession(CameraActor);
		return;
	}

	// Same call as TheatreInputSubsystem.cpp's resync-restore path / TheatreStatics.cpp's pilot ops:
	// locks the viewport view to this camera's UCameraComponent, snapping to it immediately.
	ViewportService->SetPilotActor(CameraActor);

	AActor* PilotAfterCall = ViewportService->GetPilotActor();
	UE_CLOG(PilotAfterCall != CameraActor, LogTheatreCameraConsolePilot, Error,
		TEXT("[BeginConsolePilot] SetPilotActor('%s') did not take -- GetPilotActor() now reports '%s'. Something downstream is overriding or rejecting the pilot."),
		*CameraActor->GetName(), PilotAfterCall ? *PilotAfterCall->GetName() : TEXT("<none>"));
}

bool FTheatreCameraConsoleModule::WatchForConsoleClose(float /*DeltaTime*/)
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		// The bus disappeared (e.g. mid-teardown) -- nothing left to restore through or watch.
		bConsoleDrivingPilot = false;
		SavedPilotActorBeforeConsole.Reset();
		return false;
	}

	if (bConsoleOverlayMounted)
	{
		return true; // still open -- keep watching
	}

	// Closed. Judgment call (disclosed in .crew/RUN-STATE-taskF.md): if the console's camera is mid
	// recording, do NOT restore now -- yanking the viewport away mid-take is worse than leaving it
	// piloted. Keep polling; StopRecording (gamepad A/B, or the panel's own commit path) makes this
	// succeed on a later tick.
	if (UTheatreCameraTake::bIsRecording())
	{
		return true;
	}
	// Same for a VCam recording: wait for it to finish. Once idle, closing the console ends the VCam
	// session (the console opened it for its camera) -- the session hands the pilot back to the
	// console camera, then the restore below unwinds the console's own state.
	if (UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
	{
		return true;
	}
	if (UTheatreVCamTake::IsSessionActive())
	{
		UTheatreVCamTake::EndSession(TEXT("Camera Console closed"));
	}

	RestoreConsolePilot();
	return false; // one-shot: the ticker system drops this registration now that we've restored
}

namespace
{
	/** How long a console-moved camera must stay still before its transform is written to USD. Long enough
	 *  that a stick move is one write, not one per tick; short enough that nothing waits on it. */
	constexpr double GConsoleCameraWriteBackIdleSeconds = 0.35;
}

void FTheatreCameraConsoleModule::NotifyCameraMovedByConsole(AActor* CameraActor)
{
	if (!CameraActor)
	{
		return;
	}
	// Set Design only: in Shot Design the camera's motion is a take's, and an authored static transform in the
	// shot's edit target would fight it. Decided at MOVE time, so a mode switch inside the idle window cannot
	// turn a Set Design move into a Shot Design write (the switch flushes first anyway).
	if (UTheatreStatics::IsShotDesignMode() || UTheatreCameraTake::bIsRecording())
	{
		return;
	}
	PendingCameraWriteBacks.Add(CameraActor, FPlatformTime::Seconds());
	if (!CameraWriteBackTickerHandle.IsValid())
	{
		CameraWriteBackTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTheatreCameraConsoleModule::TickCameraWriteBacks), 0.1f);
	}
}

bool FTheatreCameraConsoleModule::TickCameraWriteBacks(float /*DeltaTime*/)
{
	const double Now = FPlatformTime::Seconds();
	for (auto It = PendingCameraWriteBacks.CreateIterator(); It; ++It)
	{
		AActor* CameraActor = It->Key.Get();
		if (!CameraActor)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Now - It->Value < GConsoleCameraWriteBackIdleSeconds)
		{
			continue; // still moving
		}
		WriteBackCameraTransform(CameraActor);
		It.RemoveCurrent();
	}
	if (PendingCameraWriteBacks.Num() == 0)
	{
		CameraWriteBackTickerHandle.Reset();
		return false; // re-added by the next NotifyCameraMovedByConsole
	}
	return true;
}

void FTheatreCameraConsoleModule::FlushPendingCameraWriteBacks()
{
	// Lens and console settings still inside their idle window go first (pre-save, console close).
	FlushConsolePersistence();

	for (const TPair<TWeakObjectPtr<AActor>, double>& Pending : PendingCameraWriteBacks)
	{
		if (AActor* CameraActor = Pending.Key.Get())
		{
			WriteBackCameraTransform(CameraActor);
		}
	}
	PendingCameraWriteBacks.Reset();
	if (CameraWriteBackTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CameraWriteBackTickerHandle);
		CameraWriteBackTickerHandle.Reset();
	}
}

void FTheatreCameraConsoleModule::WriteBackCameraTransform(AActor* CameraActor)
{
	USceneComponent* Root = CameraActor ? CameraActor->GetRootComponent() : nullptr;
	if (!Root)
	{
		return;
	}
	// Mirrors FTheatreViewportClient::EndGizmoManipulationAndWriteBack (the Set Design gizmo path fixed
	// 2026-08-04): AUsdStageActor::OnObjectPropertyChanged authors the prim from a RelativeLocation /
	// RelativeRotation change on a component it generated, into the stage's current edit target. One
	// transaction, so the move is one undo step.
	FScopedTransaction Transaction(NSLOCTEXT("TheatreCameraConsole", "ConsoleCameraMove", "Move Camera (Console)"));
	for (const FName PropertyName : { USceneComponent::GetRelativeLocationPropertyName(), USceneComponent::GetRelativeRotationPropertyName() })
	{
		if (FProperty* Property = FindFProperty<FProperty>(USceneComponent::StaticClass(), PropertyName))
		{
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Root->PostEditChangeProperty(Event);
			FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Root, Event);
		}
	}
	UE_LOG(LogTemp, Display, TEXT("[CameraConsole] wrote %s's transform back to USD (loc %s, rot %s)"),
		*CameraActor->GetActorNameOrLabel(), *CameraActor->GetActorLocation().ToCompactString(), *CameraActor->GetActorRotation().ToCompactString());
}

void FTheatreCameraConsoleModule::RestoreConsolePilot()
{
	// Anything moved in this console session reaches USD before the pilot/view state is unwound.
	FlushPendingCameraWriteBacks();

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		// Per explicit user request: the DOF preview and the focus/aperture debug visualizations
		// only make sense while the console is actually pointed at a camera -- auto-disable them
		// here, the one-shot "console has genuinely finished closing" point (already correctly
		// deferred while a take is recording, same as the pilot restore below). GetPilotActor() is
		// still the CONSOLE's camera at this point, captured before it's switched back below.
		if (AActor* ConsoleCameraActor = ViewportService->GetPilotActor())
		{
			TSharedRef<FCameraConsoleState> ConsoleState = GetOrCreateState(ConsoleCameraActor);
			ConsoleState->bDebugFocusPlaneEnabled = false;
			ConsoleState->bDebugAperturePlaneEnabled = false;

			if (ACineCameraActor* CineActor = Cast<ACineCameraActor>(ConsoleCameraActor))
			{
				if (UCineCameraComponent* CineComp = CineActor->GetCineCameraComponent())
				{
					CineComp->FocusSettings.bDrawDebugFocusPlane = false;
				}
			}
		}
		DisableDepthOfFieldPreviewVolume();

		if (AActor* PreviousPilot = SavedPilotActorBeforeConsole.Get())
		{
			ViewportService->SetPilotActor(PreviousPilot);
		}
		else
		{
			ViewportService->ClearPilotActor();
		}

		// Restore whatever Game View state actually preceded the console's own forced-on -- not
		// unconditionally off, in case the user had already turned it on themselves before opening it.
		ViewportService->SetGameView(bSavedGameViewBeforeConsole);
	}

	// Same restore-not-reset idiom as Game View above.
	UTheatreStatics::SetCameraPreviewEnabled(bSavedCameraPreviewBeforeConsole);

	if (IConsoleVariable* MaxForegroundRadiusCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.Kernel.MaxForegroundRadius")))
	{
		MaxForegroundRadiusCVar->Set(SavedMaxForegroundRadiusBeforeConsole, ECVF_SetByCode);
	}
	if (IConsoleVariable* MaxBackgroundRadiusCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.Kernel.MaxBackgroundRadius")))
	{
		MaxBackgroundRadiusCVar->Set(SavedMaxBackgroundRadiusBeforeConsole, ECVF_SetByCode);
	}

	SavedPilotActorBeforeConsole.Reset();
	bSavedGameViewBeforeConsole = false;
	bSavedCameraPreviewBeforeConsole = true;
	SavedMaxForegroundRadiusBeforeConsole = 0.f;
	SavedMaxBackgroundRadiusBeforeConsole = 0.f;
	bConsoleDrivingPilot = false;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FTheatreCameraConsoleModule, TheatreCameraConsole)
