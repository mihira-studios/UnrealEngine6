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
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "CameraConsoleCameraAccess.h"
#include "CineCameraComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "TheatreStatics.h"
#include "HAL/PlatformTime.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectGlobals.h"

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
}

void FTheatreCameraConsoleModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(ITheatreCameraHandlerFactory::GetFeatureName(), this);

	UTheatreStatics::OnPreSaveStage.Remove(PreSaveStageHandle);
	PreSaveStageHandle.Reset();
	if (CameraWriteBackTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CameraWriteBackTickerHandle);
		CameraWriteBackTickerHandle.Reset();
	}
	PendingCameraWriteBacks.Reset(); // no USD writes during module teardown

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
		(*Existing)->CameraActor = CameraActor;
		return *Existing;
	}

	TSharedRef<FCameraConsoleState> NewState = MakeShared<FCameraConsoleState>();
	NewState->CameraActor = CameraActor;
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

	UTheatreCameraTake* CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
	if (CamTake && !CamTake->IsTakeEmpty())
	{
		// A take with recorded sections already exists -- do not overwrite it.
		STheatreToast::Show(FText::FromString("A recorded take already exists for this camera."));
		return;
	}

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
