// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatrePipController.h"

#include "STheatreChipDock.h"
#include "STheatreViewport.h"
#include "TheatreCameraUtils.h"
#include "TheatreViewportClient.h"

#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"
#include "Layout/Visibility.h"
#include "Selection.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Widgets/Layout/SBox.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatrePip, Log, All);

namespace
{
	// PIP inset knobs. Tunable against a heavy bb3/SM6 stage if the second render is too costly.
	// NOTE: screen percentage scales the RASTER only - Lumen scene tracing does not scale with it, so
	// the inset is cheaper than the main view but not free.
	constexpr int32 GPipScreenPercentage = 50;
	constexpr float GPipWidth = 480.0f;   // 16:9 inset
	constexpr float GPipHeight = 270.0f;
	constexpr float GPipMargin = 24.0f;   // gap from the viewport's bottom-right corner

	// How often the "previews allowed" flag is re-read. The flag has no change event (the console writes the
	// settings CDO directly), and 4 Hz is plenty for an inset that only toggles when the console opens/closes.
	constexpr float GPipGatePollSeconds = 0.25f;

	/** The Camera Console turns this off while it is open (and restores it on close); it is also the stock
	 *  "Preview Selected Cameras" editor preference. */
	bool ArePreviewsAllowed()
	{
		const ULevelEditorViewportSettings* Settings = GetDefault<ULevelEditorViewportSettings>();
		return Settings && Settings->bPreviewSelectedCameras;
	}
}

void FTheatrePipController::Initialize(const TSharedRef<STheatreViewport>& InMainViewport,
	const TSharedRef<FTheatreViewportClient>& InMainClient,
	const TSharedPtr<STheatreChipDock>& InChipDock)
{
	if (bInitialized)
	{
		return;
	}

	MainViewport = InMainViewport;
	MainClient = InMainClient;
	ChipDock = InChipDock;

	// Same selection event FTheatreSelectionBridge listens on - we only READ the selection here.
	SelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FTheatrePipController::OnSelectionChanged);

	// Pilot changes (P hotkey) must reconcile too, so entering pilot on the previewed camera suppresses
	// the now-redundant inset and exiting pilot brings it back for the still-selected camera.
	PilotChangedHandle = InMainClient->OnPilotActorChanged.AddRaw(this, &FTheatrePipController::Reconcile);

	// Console open/close flips the previews-allowed flag without any selection or pilot change.
	bLastPreviewsAllowed = ArePreviewsAllowed();
	GateTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float) -> bool
	{
		const bool bAllowed = ArePreviewsAllowed();
		if (bAllowed != bLastPreviewsAllowed)
		{
			bLastPreviewsAllowed = bAllowed;
			Reconcile();
		}
		return true;
	}), GPipGatePollSeconds);

	bInitialized = true;

	// Reconcile once in case a camera is already selected at startup.
	Reconcile();
}

void FTheatrePipController::Shutdown()
{
	if (!bInitialized)
	{
		return;
	}

	if (SelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
		SelectionChangedHandle.Reset();
	}

	if (TSharedPtr<FTheatreViewportClient> Client = MainClient.Pin())
	{
		Client->OnPilotActorChanged.Remove(PilotChangedHandle);
	}
	PilotChangedHandle.Reset();

	if (GateTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GateTickerHandle);
		GateTickerHandle.Reset();
	}

	TearDownPip();

	MainViewport.Reset();
	MainClient.Reset();
	bInitialized = false;
}

void FTheatrePipController::OnSelectionChanged(UObject* /*SelectionObject*/)
{
	Reconcile();
}

void FTheatrePipController::Reconcile()
{
	TSharedPtr<STheatreViewport> Main = MainViewport.Pin();
	TSharedPtr<FTheatreViewportClient> Client = MainClient.Pin();
	if (!Main.IsValid() || !Client.IsValid())
	{
		return;
	}

	// Camera Console open (it owns a dedicated viewfinder) or the preference is off: no inset at all.
	if (!ArePreviewsAllowed())
	{
		TearDownPip();
		return;
	}

	AActor* SelectedCamera = TheatreCameraUtils::ResolveMostRecentlySelectedCameraActor();

	// Suppression: nothing to preview if no camera is selected, or if the selected camera is the one the
	// main view is ALREADY piloting (the main view is that exact frame - a PIP would double-render it).
	if (SelectedCamera == nullptr || SelectedCamera == Client->GetPilotActor())
	{
		TearDownPip();
		return;
	}

	// Already previewing this exact camera - leave the inset as-is.
	if (PipViewport.IsValid() && PipCameraActor.Get() == SelectedCamera)
	{
		return;
	}

	// New/different camera: rebuild the inset for it.
	TearDownPip();
	MountPip(SelectedCamera);
}

void FTheatrePipController::MountPip(AActor* CameraActor)
{
	TSharedPtr<STheatreViewport> Main = MainViewport.Pin();
	if (!Main.IsValid() || !CameraActor)
	{
		return;
	}

	// A real second viewport (not SceneCaptureComponent2D): renders the editor world with full Lumen and
	// reuses the exact pilot/DoF path the main view uses, so the inset gets the cine look for free.
	TSharedRef<STheatreViewport> Pip = SNew(STheatreViewport);
	PipViewport = Pip;

	if (TSharedPtr<FTheatreViewportClient> PipClient = Pip->GetTheatreViewportClient())
	{
		// Throttle the inset's render cost. SetPreviewScreenPercentage alone is a silent no-op (it is
		// gated on the previewing flag), so SetPreviewingScreenPercentage(true) is required for the
		// fraction to actually apply.
		if (PipClient->SupportsPreviewResolutionFraction())
		{
			PipClient->SetPreviewingScreenPercentage(true);
			PipClient->SetPreviewScreenPercentage(GPipScreenPercentage);
			UE_LOG(LogTheatrePip, Verbose,
				TEXT("[pip] preview screen %% requested=%d previewing=%d"),
				GPipScreenPercentage, PipClient->IsPreviewingScreenPercentage() ? 1 : 0);
		}

		// Pilot-lock the inset to the selected camera (transform + FOV + DoF via the controlling-actor path).
		PipClient->SetPilotActor(CameraActor);
	}

	PipCameraActor = CameraActor;

	// Fixed-size inset docked bottom-right. HIT-TEST INVISIBLE so it is a display-only monitor: it never
	// steals viewport navigation or the P hotkey - all input stays with the main viewport.
	//
	// The bottom inset RIDES the dock's bottom edge rather than being a fixed corner margin: the inset
	// must sit above whatever is docked there - the Asset Library in Set Design, the Timeline in Shot
	// Design - and drop back down when that drawer is collapsed. GetEdgeChromeExtent answers that
	// without this controller knowing either panel's Id, and also reports a collapsed drawer TAB, so on
	// a narrow window the inset clears the centred tab instead of clipping its top edge. Bound as an
	// attribute and re-read every layout pass, so it tracks the drawer with no invalidation plumbing.
	TWeakPtr<STheatreChipDock> WeakDock = ChipDock;
	TSharedRef<SBox> Overlay =
		SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding_Lambda([WeakDock]() -> FMargin
		{
			float BottomInset = GPipMargin;
			if (TSharedPtr<STheatreChipDock> Dock = WeakDock.Pin())
			{
				const float Occupied = Dock->GetEdgeChromeExtent(ETheatreDockEdge::Bottom);
				// Never tighter than the inset's own corner margin, so an empty bottom edge looks exactly
				// as it did before this became dynamic.
				BottomInset = FMath::Max(GPipMargin, Occupied + Dock->GetChromeGap());
			}
			return FMargin(GPipMargin, GPipMargin, GPipMargin, BottomInset);
		})
		[
			SNew(SBox)
			.WidthOverride(GPipWidth)
			.HeightOverride(GPipHeight)
			[
				Pip
			]
		];
	Overlay->SetVisibility(EVisibility::HitTestInvisible);

	Main->AddOverlayWidget(Overlay);
	PipOverlayWidget = Overlay;

	UE_LOG(LogTheatrePip, Display, TEXT("[pip] mounted inset for camera '%s'."), *CameraActor->GetName());
}

void FTheatrePipController::TearDownPip()
{
	if (TSharedPtr<STheatreViewport> Main = MainViewport.Pin())
	{
		if (PipOverlayWidget.IsValid())
		{
			Main->RemoveOverlayWidget(PipOverlayWidget.ToSharedRef());
		}
	}

	const bool bWasMounted = PipViewport.IsValid();

	// Dropping the inset viewport's shared ref tears down its FSceneViewport + client, which stops the
	// second scene render.
	PipOverlayWidget.Reset();
	PipViewport.Reset();
	PipCameraActor.Reset();

	if (bWasMounted)
	{
		UE_LOG(LogTheatrePip, Display, TEXT("[pip] inset torn down."));
	}
}
