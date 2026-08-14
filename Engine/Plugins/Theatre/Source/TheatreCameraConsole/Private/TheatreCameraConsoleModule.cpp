// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreCameraConsoleModule.h"

//#include "CameraSensorDB.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreCameraContextStack.h"
#include "Contexts/FCameraLiveOperationContext.h"
#include "Widgets/SCameraConsolePanel.h"
#include "Widgets/SCameraHudOverlay.h"

#include "TimelineObjects/TheatreCameraTake.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Containers/Ticker.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"

#define LOCTEXT_NAMESPACE "TheatreCameraConsole"

const FName FTheatreCameraConsoleModule::ConsoleDockPanelId(TEXT("TheatreCameraConsole"));

void FTheatreCameraConsoleModule::StartupModule()
{
	SensorDB = MakeUnique<FCameraSensorDB>();
	SensorDB->Load(); // logs + degrades gracefully if Content/Resources/CameraSensorDB.json is absent

	IModularFeatures::Get().RegisterModularFeature(ITheatreCameraHandlerFactory::GetFeatureName(), this);
}

void FTheatreCameraConsoleModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(ITheatreCameraHandlerFactory::GetFeatureName(), this);

	// Explicit removal: WatchForConsoleClose is bound with CreateRaw against `this`, so a ticker still
	// registered past this point would call into a destroyed module on its next tick.
	if (ConsoleCloseWatchHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ConsoleCloseWatchHandle);
		ConsoleCloseWatchHandle.Reset();
	}
	bConsoleDrivingPilot = false;
	SavedPilotActorBeforeConsole.Reset();

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->UnregisterDockPanel(ConsoleDockPanelId);
	}

	ConsolePanel.Reset();
	HudOverlay.Reset();
	SensorDB.Reset();
	StateByActor.Empty();
	RootContextByActor.Empty();
}

FTheatreCameraConsoleModule& FTheatreCameraConsoleModule::Get()
{
	return FModuleManager::GetModuleChecked<FTheatreCameraConsoleModule>(TEXT("TheatreCameraConsole"));
}

TSharedRef<FCameraConsoleState> FTheatreCameraConsoleModule::GetOrCreateState(AActor* CameraActor)
{
	const TWeakObjectPtr<AActor> Key(CameraActor);
	if (TSharedRef<FCameraConsoleState>* Existing = StateByActor.Find(Key))
	{
		return *Existing;
	}

	TSharedRef<FCameraConsoleState> NewState = MakeShared<FCameraConsoleState>();
	NewState->CameraActor = CameraActor;
	StateByActor.Add(Key, NewState);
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

AActor* FTheatreCameraConsoleModule::ResolveActorForPrimPath(const FString& PrimPath) const
{
	IUsdStageModule* UsdStageModule = FModuleManager::GetModulePtr<IUsdStageModule>(TEXT("USDStage"));
	if (!UsdStageModule)
	{
		return nullptr;
	}

	AUsdStageActor& UsdStageActor = UsdStageModule->GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	// Same resolution idiom as UTheatreInputSubsystem::OnUsdPrimChanged (TheatreInputSubsystem.cpp).
	USceneComponent* Comp = UsdStageActor.GetGeneratedComponent(PrimPath);
	return Comp ? Comp->GetOwner() : nullptr;
}

void FTheatreCameraConsoleModule::OpenConsoleForCamera(const FString& PrimPath)
{
	AActor* CameraActor = ResolveActorForPrimPath(PrimPath);
	if (!CameraActor)
	{
		return;
	}

	TSharedRef<FCameraConsoleState> State = GetOrCreateState(CameraActor);
	
	TSharedRef<SWidget> CamConsolePanel = BuildCameraConsolePanel();
	if (!ConsolePanel.IsValid())
	{
		return;
	}

	ConsolePanel->SetCamera(CameraActor, PrimPath, State);

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockPanelOpen(ConsoleDockPanelId, true);
	}

	// Opening the console pilots the camera -- the viewport should actually LOOK THROUGH the lens,
	// not just show it gizmo-selected against the free/scene camera. Deliberately NOT hooked to
	// FCameraLiveOperationContext (constructed on every selection, console open or not) -- see this
	// module's header comment on BeginConsolePilot and .crew/RUN-STATE-taskF.md.
	BeginConsolePilot(CameraActor);
}

TSharedRef<SWidget> FTheatreCameraConsoleModule::BuildCameraConsolePanel()
{
	if (!ConsolePanel.IsValid())
	{
		ConsolePanel = SNew(SCameraConsolePanel);
	}
	
	TSharedRef<SWidget> CamPanel = SNew(SBox)
		.WidthOverride(378.f)
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(12.f))
			.Clipping(EWidgetClipping::ClipToBoundsAlways)
			[
				ConsolePanel.IsValid() ? ConsolePanel.ToSharedRef() : StaticCastSharedRef<SWidget>(SNew(SBorder))
			]
		];
	
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = ConsoleDockPanelId;
		Desc.bRegisterChip = false; // opened exclusively by the outliner row buttons (Task C) --
		// no chip, in any state; a persistent toggle button is
		// redundant chrome for a panel with only one real entry point.
		Desc.PanelEdge = ETheatreDockEdge::Right;
		Desc.bDisplaceViewport = false;
		Desc.bWrapInStrip = false; // the panel already paints its own Theatre.Panels.Background chrome
		Desc.PanelSize = 0.f;      // content self-sizes
		Desc.bInitiallyOpen = false;
		Desc.VerticalDisplacement = 65;
		ViewportService->RegisterDockPanel(Desc, CamPanel);
	}
	
	return CamPanel;
}

void FTheatreCameraConsoleModule::BeginConsolePilot(AActor* CameraActor)
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService || !CameraActor)
	{
		return; // no chip dock (e.g. outside Theatre.exe), or a stale resolve -- nothing to pilot/watch through.
	}

	// Never steal the pilot lock away from a camera that is actively recording. Mirrors the identical
	// guard in WatchForConsoleClose (see .crew/RUN-STATE-taskF.md for why this is enforced on BOTH the
	// open/retarget side and the close side, not just close as originally scoped) -- a recording take
	// is driven by whichever camera the viewport is currently piloting, so switching pilot out from
	// under it mid-take would corrupt the capture exactly as a close-triggered un-pilot would.
	if (UTheatreCameraTake::bIsRecording() && ViewportService->GetPilotActor() != CameraActor)
	{
		return;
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

		ConsoleCloseWatchHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTheatreCameraConsoleModule::WatchForConsoleClose));
	}

	// Same call as TheatreInputSubsystem.cpp's resync-restore path / TheatreStatics.cpp's pilot ops:
	// locks the viewport view to this camera's UCameraComponent, snapping to it immediately.
	ViewportService->SetPilotActor(CameraActor);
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

	if (ViewportService->IsDockPanelOpen(ConsoleDockPanelId))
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

void FTheatreCameraConsoleModule::RestoreConsolePilot()
{
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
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

	SavedPilotActorBeforeConsole.Reset();
	bSavedGameViewBeforeConsole = false;
	bConsoleDrivingPilot = false;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FTheatreCameraConsoleModule, TheatreCameraConsole)
