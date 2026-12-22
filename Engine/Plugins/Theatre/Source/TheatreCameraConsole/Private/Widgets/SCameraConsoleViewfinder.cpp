// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleViewfinder.h"

#include "CameraFinderGeometry.h"
#include "CameraShotTypeBindings.h"
#include "FTheatreAppStyle.h"
#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraConsoleControlStack.h"
#include "Widgets/SCameraConsoleSheetHost.h"
#include "Widgets/SCameraConsoleTimelineBar.h"
#include "Widgets/SCameraFinderFrame.h"
#include "Widgets/SCameraLensScrubBar.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Editor.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"

#define LOCTEXT_NAMESPACE "SCameraConsoleViewfinder"

void SCameraConsoleViewfinder::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SOverlay)
		// Base layer: paints NOTHING. BeginConsolePilot (TheatreCameraConsoleModule.cpp) already
		// points the 3D viewport's view at this camera and forces Game View on before this widget
		// is mounted, so the viewport underneath is already rendering exactly what the camera sees --
		// an opaque background here would paint straight over that render. Left hit-test VISIBLE (no
		// SelfHitTestInvisible), not invisible, so SetDockBlockingOverlay's input-swallowing behavior
		// over the rest of the chip dock/viewport is preserved -- only the PAINT is removed, not the
		// hit-test footprint.
		+ SOverlay::Slot()
		
		[
			SNew(SBox)
		]
		// Frame layer (Phase 2): sensor frame, guides, safe areas, letterbox -- drawn over the live
		// feed, under everything else. SelfHitTestInvisible: purely decorative, no interactive
		// elements of its own; clicks over it fall through to the base layer above, which is what
		// actually swallows input for SetDockBlockingOverlay's benefit.
		+ SOverlay::Slot()
		[
			SAssignNew(FinderFrame, SCameraFinderFrame)
			// Hidden while a VCam phone HUD draws the same frame over this viewport (see
			// FTheatreCameraConsoleModule::IsFinderFrameOnVCamHud) -- otherwise it would draw twice.
			.Visibility_Lambda([]()
			{
				return FTheatreCameraConsoleModule::Get().IsFinderFrameOnVCamHud() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible;
			})
			.SensorAspectRatio(this, &SCameraConsoleViewfinder::GetSensorAspectRatio)
			.bGuideThirds_Lambda([this]() { return State.IsValid() && State->bGuideThirds; })
			.bGuidePhi_Lambda([this]() { return State.IsValid() && State->bGuidePhi; })
			.bGuideCentralCross_Lambda([this]() { return State.IsValid() && State->bGuideCentralCross; })
			.bGuideHorizonLevel_Lambda([this]() { return State.IsValid() && State->bGuideHorizonLevel; })
			.bActionSafe_Lambda([this]() { return State.IsValid() && State->bActionSafe; })
			.bTitleSafe_Lambda([this]() { return State.IsValid() && State->bTitleSafe; })
			.SelectedDeliveryAspects_Lambda([this]() { return State.IsValid() ? State->SelectedDeliveryAspects : TArray<EDeliveryAspectPreset>(); })
			.ActiveDeliveryAspectIndex_Lambda([this]() { return State.IsValid() ? State->ActiveDeliveryAspectIndex : INDEX_NONE; })
			.GuideOpacityPercent_Lambda([this]() { return State.IsValid() ? State->OverlayLookOpacity : 62.f; })
			.GuideWeightPx_Lambda([this]() { return State.IsValid() ? State->OverlayLookWeight : 3.f; })
			.GuideColorOverride_Lambda([this]() { return State.IsValid() ? State->OverlayLookColor : FLinearColor(0.925f, 0.941f, 0.961f, 1.f); })
			.AspectRatioOpacityPercent_Lambda([this]() { return State.IsValid() ? State->AspectRatioOpacity : 100.f; })
			.AspectRatioWeightPx_Lambda([this]() { return State.IsValid() ? State->AspectRatioWeight : 3.f; })
			.AspectRatioColorOverride_Lambda([this]() { return State.IsValid() ? State->AspectRatioColor : FLinearColor(0.68f, 0.42f, 1.f, 1.f); })
			.bAspectRatioFill_Lambda([this]() { return State.IsValid() && State->bAspectRatioFill; })
			.AspectRatioFillOpacityPercent_Lambda([this]() { return State.IsValid() ? State->AspectRatioFillOpacity : 45.f; })
		]
		// Finder HUD readout (Phase 5): SENS/HFOV/DOF/FOCUS/SHOT, live off the bound camera and
		// State->SelectedShotType (GetFinderHudReadoutText/CameraFinderGeometry's HFOV/DOF math).
		// Gated on the left pill's Finder HUD toggle (bFinderHudEnabled), which previously flipped a
		// bool nothing ever read. Top-left, not bottom-left, so it doesn't collide with the bottom
		// control stack's left pill. The dev-only prim-path readout (below it) is a separate,
		// always-on debugging aid, not part of this real readout.
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(8.f)
		[
			SNew(SBorder)
			.Visibility_Lambda([this]() { return GetFinderHudVisibility(); })
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return GetFinderHudReadoutText(); })
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(8.f, 34.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return FText::FromString(CameraPrimPath); })
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, 0.25f))
		]
		// Look Lock debug readout (per explicit user request, "make an overlay custom debug", then
		// repositioned top-left below the dev-only prim-path readout above) -- see
		// GetLookLockDebugReadoutText's own comment for why the engine's own
		// bDrawDebugLookAtTrackingPosition box can't be trusted as a diagnostic when viewed through
		// the very camera it's describing.
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(8.f, 54.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.Visibility_Lambda([this]() { return GetLookLockDebugVisibility(); })
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return GetLookLockDebugReadoutText(); })
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.85f, 0.3f))) // matches the engine debug box's own yellow
			]
		]
		// Bottom timeline bar (Phase 4): the true bottom-most element, matching the design's own
		// vf-bottom-stack ordering (sheet/scrub row, then the pill rows, then the timeline bar last,
		// closest to the screen edge).
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(16.f, 0.f, 16.f, 16.f))
		[
			SAssignNew(TimelineBar, SCameraConsoleTimelineBar)
			.Visibility(this, &SCameraConsoleViewfinder::GetTimelineBarVisibility)
			.OnRecordClicked(this, &SCameraConsoleViewfinder::OnRecordClicked)
			.bIsRecording(this, &SCameraConsoleViewfinder::IsRecordingNow)
			.CrumbPrimPath_Lambda([this]() { return CameraPrimPath; })
			// Doc 66 §9A.4 seam, passing exactly today's behaviour: one row for the bound camera
			// (label empty = the bar derives "[camera]/[take]" itself), Controller take, camera
			// transport lock, no pre/post-roll, Save enabled. Rows/PrePostRoll are consumed in U1b.
			.Rows_Lambda([this]()
			{
				FTheatreTimelineBarRow Row;
				Row.PrimPath = CameraPrimPath;
				Row.bSelected = true;
				return TArray<FTheatreTimelineBarRow>{ MoveTemp(Row) };
			})
			.AddTakeClass(UTheatreCameraTake::StaticClass())
			.bIsCamera(true)
			.bTransportLocked_Lambda([]()
			{
				return UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
					|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown();
			})
			.SaveEnabled(true)
		]
		// Bottom control stack: left pill (Body&Sensor/Aspect/Guides sheet openers + safe-area/
		// letterbox/HUD toggles) + right-side Lens/Mode/Direction/Shot pills. No Record button of
		// its own -- the timeline bar's is the only one now. Bottom padding tracks the timeline
		// bar's OWN current height (GetControlStackBottomClearance) -- collapsing it via its
		// header's Hide button now pulls these pills down to sit just above it instead of leaving
		// them floating at their expanded-height position.
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(TAttribute<FMargin>::CreateSP(this, &SCameraConsoleViewfinder::GetControlStackMargin))
		[
			SAssignNew(ControlStack, SCameraConsoleControlStack, MakeShared<FCameraConsoleState>())
			.OnOpenSheetRequested(this, &SCameraConsoleViewfinder::OnOpenSheetRequested)
			.OnOpenScrubRequested(this, &SCameraConsoleViewfinder::OnOpenLensScrubRequested)
			.OnFormatPillCollapsed(this, &SCameraConsoleViewfinder::OnFormatPillCollapsed)
			.OnLensPillCollapsed(this, &SCameraConsoleViewfinder::OnLensPillCollapsed)
		]
		// Sheet host (Phase 3): sits directly above whichever pill opened it (left pill for Body &
		// Sensor/Delivery Aspect/Guides, right pill for Focus/Direction/Shot/Advanced -- see
		// IsLeftSheet), matching that pill's own width, per explicit user request. The slot itself is
		// HAlign_Fill so the wrapping SheetHostBox can be pinned left or right within it -- SBox's
		// HAlign is an imperative setter (SetHAlign), not an attribute, so OnOpenSheetRequested flips
		// it there rather than here. The width match itself is done by SCameraConsoleSheetHost's OWN
		// DesiredWidth attribute (its top-level SBox's WidthOverride), NOT by a WidthOverride on this
		// wrapping SheetHostBox -- SheetHostBox's ChildSlot alignment is Left/Right (non-Fill), and
		// AlignChild for a non-Fill child always sizes off the CHILD's own GetDesiredSize(), never off
		// this box's WidthOverride; a WidthOverride here would be silently inert. Putting it one level
		// down, on the widget that actually reports the desired size AlignChild reads, is what makes it
		// real.
		// The Lens-pill scrub bar (Phase 3b) mounts in the SAME bottom slot -- matching the design's
		// own `scrub`/`sheet` overlay, which occupy the same spot in its bottom-stack column -- so
		// both widgets collapse to zero size when closed and only one is ever visible at a time
		// (enforced by OnOpenSheetRequested/OnOpenLensScrubRequested closing the other). It's always
		// right-pinned (fixed HAlign_Right, no flipping needed) since its fields only open from the
		// right pill. Width-matching is wired the SAME way as the sheet host above (SCameraLensScrubBar's
		// own DesiredWidth attribute, not this wrapping SBox's WidthOverride) -- that widget used to
		// additionally hardcode WidthOverride(400.f) on its own top-level SBox regardless of what this
		// wrapper did, which was the more direct of the two reasons it never matched the pill.
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(TAttribute<FMargin>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetMargin))
		[
			SAssignNew(SheetHostBox, SBox)
			.HAlign(HAlign_Left)
			[
				SAssignNew(SheetHost, SCameraConsoleSheetHost, MakeShared<FCameraConsoleState>())
				.DesiredWidth(TAttribute<FOptionalSize>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetHostWidth))
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(TAttribute<FMargin>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetMargin))
		[
			SNew(SBox)
			.HAlign(HAlign_Right)
			[
				SAssignNew(LensScrubBar, SCameraLensScrubBar, MakeShared<FCameraConsoleState>())
				.DesiredWidth(TAttribute<FOptionalSize>::CreateSP(this, &SCameraConsoleViewfinder::GetLensScrubBarWidth))
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(16.f)
		[
			SNew(STheatreIconButton)
			.bFlat(false)
			.Width(34.f)
			.Height(34.f)
			// Per explicit user request: rounded rectangle, not the circle a radius equal to half the
			// button's own size (17) would draw here -- matches every other icon button in the camera
			// console.
			.CornerRadius(10.f)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
			.OnClicked(this, &SCameraConsoleViewfinder::OnExitClicked)
		]
	];
}

void SCameraConsoleViewfinder::SetCamera(AActor* InCameraActor, const FString& InPrimPath, TSharedRef<FCameraConsoleState> InState)
{
	CameraActor = InCameraActor;
	CameraPrimPath = InPrimPath;
	State = InState;

	// Read the camera's ACTUAL current bConstrainAspectRatio into State->bLetterbox, rather than
	// leaving the button to start from FCameraConsoleState's own default -- the two must agree from
	// the moment the console opens, or the toggle's initial visual state would lie about whether the
	// native pillarbox is really on (it defaults true for a UCineCameraComponent).
	if (UCineCameraComponent* Cine = GetCineCameraComponent())
	{
		State->bLetterbox = Cine->bConstrainAspectRatio;
	}

	// ControlStack/SheetHost were built (in Construct(), before any camera existed) against a
	// throwaway FCameraConsoleState -- re-bind both to the real, shared, per-actor state now that
	// one exists.
	if (ControlStack.IsValid())
	{
		ControlStack->SetState(State.ToSharedRef());
	}
	if (SheetHost.IsValid())
	{
		SheetHost->SetState(State.ToSharedRef());
	}
	if (LensScrubBar.IsValid())
	{
		LensScrubBar->SetState(State.ToSharedRef());
	}

	// Per explicit user request ("hide as in remove it - it should not appear at all"): the timeline
	// bar is only PRESENT at all when entered from Shot Design with a shot loaded -- Set Design and
	// Shot Design with no shot loaded both remove it entirely (GetTimelineBarVisibility -> Collapsed),
	// not just collapse its ruler/TAKES rows. Computed once here (SetCamera is the "console is
	// opening for this camera" moment for this build-once-reused panel), not a live binding -- if the
	// bar IS shown, the operator's own Hide/Show toggle on it still works normally afterward.
	const bool bShotLoaded = GEditor && GEditor->GetEditorSubsystem<UTheatreTimeline>()
		&& GEditor->GetEditorSubsystem<UTheatreTimeline>()->GetCurrentShot() != nullptr;
	bTimelineBarShown = UTheatreStatics::IsShotDesignMode() && bShotLoaded;
}

void SCameraConsoleViewfinder::OnOpenSheetRequested(EConsoleSheet Sheet)
{
	if (LensScrubBar.IsValid())
	{
		LensScrubBar->CloseField();
	}
	if (SheetHost.IsValid())
	{
		SheetHost->ToggleSheet(Sheet);
		if (SheetHostBox.IsValid())
		{
			SheetHostBox->SetHAlign(IsLeftSheet(SheetHost->GetActiveSheet()) ? HAlign_Left : HAlign_Right);
		}
	}
}

bool SCameraConsoleViewfinder::IsLeftSheet(EConsoleSheet Sheet)
{
	return Sheet == EConsoleSheet::BodySensor || Sheet == EConsoleSheet::DeliveryAspect || Sheet == EConsoleSheet::Guides;
}

FOptionalSize SCameraConsoleViewfinder::GetSheetHostWidth() const
{
	if (!ControlStack.IsValid() || !SheetHost.IsValid())
	{
		return FOptionalSize(320.f);
	}
	return FOptionalSize(IsLeftSheet(SheetHost->GetActiveSheet()) ? ControlStack->GetLeftPillWidth() : ControlStack->GetRightPillWidth());
}

FOptionalSize SCameraConsoleViewfinder::GetLensScrubBarWidth() const
{
	return FOptionalSize(ControlStack.IsValid() ? ControlStack->GetRightPillWidth() : 320.f);
}

void SCameraConsoleViewfinder::OnOpenLensScrubRequested(EConsoleLensField Field)
{
	if (SheetHost.IsValid())
	{
		SheetHost->CloseSheet();
	}
	if (LensScrubBar.IsValid())
	{
		LensScrubBar->ToggleField(Field);
	}
}

EConsoleLensField SCameraConsoleViewfinder::GetOpenLensField() const
{
	return LensScrubBar.IsValid() ? LensScrubBar->GetActiveField() : EConsoleLensField::None;
}

void SCameraConsoleViewfinder::OpenLensField(EConsoleLensField Field)
{
	if (Field != EConsoleLensField::None && SheetHost.IsValid())
	{
		SheetHost->CloseSheet();
	}
	if (LensScrubBar.IsValid())
	{
		LensScrubBar->OpenField(Field);
	}
}

void SCameraConsoleViewfinder::OnFormatPillCollapsed()
{
	// Only the 3 sheets this pill's own chips open (BodySensor/DeliveryAspect/Guides -- see
	// IsLeftSheet) are affected; a right-pill sheet stays open since its own pill is untouched.
	if (SheetHost.IsValid() && IsLeftSheet(SheetHost->GetActiveSheet()))
	{
		SheetHost->CloseSheet();
	}
}

void SCameraConsoleViewfinder::OnLensPillCollapsed()
{
	// The right pill owns both the 4 Mode/Direction/Shot/Advanced sheets AND the Lens pill's own
	// Focal/Stop/Focus scrub fields -- collapsing it must close whichever of the two is open.
	if (SheetHost.IsValid() && SheetHost->GetActiveSheet() != EConsoleSheet::None && !IsLeftSheet(SheetHost->GetActiveSheet()))
	{
		SheetHost->CloseSheet();
	}
	if (LensScrubBar.IsValid())
	{
		LensScrubBar->CloseField();
	}
}

FReply SCameraConsoleViewfinder::OnExitClicked()
{
	FTheatreCameraConsoleModule::Get().CloseConsole();
	return FReply::Handled();
}

FReply SCameraConsoleViewfinder::OnRecordClicked()
{
	// Delegates to FTheatreCameraConsoleModule::StartOrStopRecording -- the ONE shared
	// implementation gamepad A also calls (FCameraLiveOperationContext::HandleKeyDownEvent). Per
	// explicit user request ("either the Record button or the controller's record button should
	// start recording"): this button used to ONLY silently arm the recording overlay
	// (FCameraTakeRecordingContext) without ever actually starting anything, so clicking it alone
	// looked broken -- it now starts (or, on a second press, stops) recording directly, exactly like
	// gamepad A does, and still mounts that same overlay for the duration of the capture.
	if (CameraActor.IsValid())
	{
		FTheatreCameraConsoleModule::Get().StartOrStopRecording(CameraActor.Get());
	}
	return FReply::Handled();
}

float SCameraConsoleViewfinder::GetSensorAspectRatio() const
{
	const UCineCameraComponent* Cine = GetCineCameraComponent();
	if (Cine && Cine->Filmback.SensorHeight > 0.f)
	{
		return Cine->Filmback.SensorWidth / Cine->Filmback.SensorHeight;
	}
	return 16.f / 9.f;
}

UCineCameraComponent* SCameraConsoleViewfinder::GetCineCameraComponent() const
{
	const ACineCameraActor* Cine = Cast<ACineCameraActor>(CameraActor.Get());
	return Cine ? Cine->GetCineCameraComponent() : nullptr;
}

EVisibility SCameraConsoleViewfinder::GetFinderHudVisibility() const
{
	const bool bEnabled = State.IsValid() && State->bFinderHudEnabled;
	return (bEnabled && GetCineCameraComponent()) ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SCameraConsoleViewfinder::GetFinderHudReadoutText() const
{
	const UCineCameraComponent* Cine = GetCineCameraComponent();
	if (!Cine)
	{
		return FText::GetEmpty();
	}

	const float SensorWidthMm = Cine->Filmback.SensorWidth;
	const float SensorHeightMm = Cine->Filmback.SensorHeight;
	const float FocalLengthMm = Cine->CurrentFocalLength;
	const float Aperture = Cine->CurrentAperture;
	// NOT Cine->CurrentFocusDistance -- see FCameraCaptureWorker::SampleCamera's comment
	// (TheatreCameraTake.cpp) for why: it's only computed inside UpdateCameraLens(), which never runs
	// for a console-piloted (not view-targeted) camera, so it reads stale/0 regardless of the dial.
	const float FocusDistanceCm = Cine->FocusSettings.ManualFocusDistance;

	const float HFOVDegrees = CameraFinderGeometry::ComputeHFOVDegrees(SensorWidthMm, FocalLengthMm);

	float NearCm = 0.f, FarCm = 0.f;
	bool bFarIsInfinite = false;
	CameraFinderGeometry::ComputeDepthOfFieldRange(FocalLengthMm, Aperture, SensorWidthMm, FocusDistanceCm, NearCm, FarCm, bFarIsInfinite);

	const FString DofText = bFarIsInfinite
		? FString::Printf(TEXT("%.1fm–∞"), NearCm / 100.f)
		: FString::Printf(TEXT("%.1fm–%.1fm"), NearCm / 100.f, FarCm / 100.f);

	FText ShotTypeName;
	if (State.IsValid() && !State->SelectedShotType.IsNone())
	{
		for (const FShotTypeDefinition& Definition : GetShotTypeDefinitions())
		{
			if (Definition.Id == State->SelectedShotType)
			{
				ShotTypeName = Definition.DisplayName;
				break;
			}
		}
	}

	return FText::FromString(FString::Printf(
		TEXT("SENS %.1f×%.1fmm   HFOV %.1f°   DOF %s   FOCUS %.1fm   SHOT %s"),
		SensorWidthMm, SensorHeightMm, HFOVDegrees, *DofText, FocusDistanceCm / 100.f,
		ShotTypeName.IsEmpty() ? TEXT("—") : *ShotTypeName.ToString()));
}

EVisibility SCameraConsoleViewfinder::GetLookLockDebugVisibility() const
{
	const bool bShow = State.IsValid() && State->bDebugLookAtPointEnabled
		&& State->bLookLocked && State->TrackingTargetActor.IsValid();
	return bShow ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SCameraConsoleViewfinder::GetLookLockDebugReadoutText() const
{
	if (!State.IsValid() || !State->bLookLocked || !State->TrackingTargetActor.IsValid())
	{
		return FText::GetEmpty();
	}
	const ACineCameraActor* CineActor = Cast<ACineCameraActor>(CameraActor.Get());
	const UCineCameraComponent* Cine = GetCineCameraComponent();
	if (!CineActor || !Cine)
	{
		return FText::GetEmpty();
	}

	// Same BaseTransform.TransformPosition(RelativeOffset) GetLookatLocation() computes internally
	// (that method is protected) -- the exact world point Look Lock is currently aiming at.
	const FVector LookAtWorldPoint = State->TrackingTargetActor->GetActorTransform().TransformPosition(CineActor->LookatTrackingSettings.RelativeOffset);
	const float DistanceM = FVector::Dist(CameraActor->GetActorLocation(), LookAtWorldPoint) / 100.f;

	return FText::FromString(FString::Printf(
		TEXT("LOOK LOCK DEBUG\nOffset  R:%+.0fcm  U:%+.0fcm\nDist %.1fm   Focal %.0fmm"),
		State->LookLockOffsetRightCm, State->LookLockOffsetUpCm, DistanceM, Cine->CurrentFocalLength));
}

bool SCameraConsoleViewfinder::IsRecordingNow() const
{
	// Includes the 5-second pre-recording countdown (UTheatreCameraTake::AddSection), not just
	// UTheatreCameraTake::bIsRecording() itself -- otherwise the Record button's icon stayed on its
	// idle circle for the whole countdown after being clicked, with nothing but an easy-to-miss
	// toast to show anything had happened at all.
	return UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
		|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown();
}

float SCameraConsoleViewfinder::GetControlStackBottomClearance() const
{
	// The bar can now be entirely ABSENT (bTimelineBarShown -- Set Design, or Shot Design with no
	// shot loaded), not just collapsed to its header -- in that case the pills have nothing to clear
	// at all and should sit at the very bottom.
	if (!bTimelineBarShown || !TimelineBar.IsValid())
	{
		return 0.f;
	}

	// Two tiers now, not three -- the camera row's own chevron (which used to independently hide a
	// separate Take sub-row) is gone, per explicit user request: the camera row and Take row are one
	// merged, always-one-line row now (SCameraConsoleTimelineBar::MakeTakesSection), so only the
	// header's overall Hide (IsExpanded, hides the ruler+TAKES section entirely) still changes this
	// bar's height.
	if (!TimelineBar->IsExpanded())
	{
		return 64.f; // header only (~40px) + margin + gap
	}
	return 128.f; // header + ruler + the merged camera/take row (~90px)
}

float SCameraConsoleViewfinder::GetSheetBottomClearance() const
{
	// Per explicit user request ("the gap between the menu and the sheet should be lesser"): sit a
	// small, fixed gap directly above the pill's OWN measured height, rather than a flat guessed
	// constant -- the old 132px baked in room for a Record button this pill hasn't owned since it
	// moved to the timeline bar (see SCameraConsoleControlStack::Construct's own comment), so it was
	// leaving a much bigger gap than anything currently in this pill actually needs.
	//
	// Whichever floater is actually open right now owns the gap: a left-pill sheet measures the left
	// pill, everything else (a right-pill sheet, or the Lens-pill scrub bar, which is always
	// right-pinned) measures the right pill. The other pill's height is irrelevant since whichever
	// floater ISN'T open collapses to zero size and this margin is never seen on it.
	if (!ControlStack.IsValid())
	{
		return GetControlStackBottomClearance();
	}

	const bool bUseLeftPill = SheetHost.IsValid() && IsLeftSheet(SheetHost->GetActiveSheet());
	const float PillHeight = bUseLeftPill ? ControlStack->GetLeftPillHeight() : ControlStack->GetRightPillHeight();
	constexpr float FloaterToPillGap = 10.f;
	return GetControlStackBottomClearance() + PillHeight + FloaterToPillGap;
}

#undef LOCTEXT_NAMESPACE
