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
#include "TimelineObjects/TheatreCameraTake.h"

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
			.Visibility(EVisibility::SelfHitTestInvisible)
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
			.GuideWeightPx_Lambda([this]() { return State.IsValid() ? State->OverlayLookWeight : 1.f; })
			.GuideColorOverride_Lambda([this]() { return State.IsValid() ? State->OverlayLookColor : FLinearColor(0.925f, 0.941f, 0.961f, 1.f); })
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
		// Bottom timeline bar (Phase 4): the true bottom-most element, matching the design's own
		// vf-bottom-stack ordering (sheet/scrub row, then the pill rows, then the timeline bar last,
		// closest to the screen edge).
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(16.f, 0.f, 16.f, 16.f))
		[
			SAssignNew(TimelineBar, SCameraConsoleTimelineBar)
			.OnRecordClicked(this, &SCameraConsoleViewfinder::OnRecordClicked)
			.bIsRecording(this, &SCameraConsoleViewfinder::IsRecordingNow)
			.CameraPrimPath_Lambda([this]() { return CameraPrimPath; })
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
		]
		// Sheet host (Phase 3): sits directly above whichever pill opened it (left pill for Body &
		// Sensor/Delivery Aspect/Guides, right pill for Focus/Direction/Shot/Advanced -- see
		// IsLeftSheet), matching that pill's own width, per explicit user request. The slot itself is
		// HAlign_Fill so the wrapping SheetHostBox can be pinned left or right within it -- SBox's
		// HAlign is an imperative setter (SetHAlign), not an attribute, so OnOpenSheetRequested flips
		// it there rather than here. WidthOverride IS an attribute, so that half is reactive.
		// The Lens-pill scrub bar (Phase 3b) mounts in the SAME bottom slot -- matching the design's
		// own `scrub`/`sheet` overlay, which occupy the same spot in its bottom-stack column -- so
		// both widgets collapse to zero size when closed and only one is ever visible at a time
		// (enforced by OnOpenSheetRequested/OnOpenLensScrubRequested closing the other). It's always
		// right-pinned (fixed HAlign_Right, no flipping needed) since its fields only open from the
		// right pill.
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(TAttribute<FMargin>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetMargin))
		[
			SAssignNew(SheetHostBox, SBox)
			.HAlign(HAlign_Left)
			.WidthOverride(TAttribute<FOptionalSize>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetHostWidth))
			[
				SAssignNew(SheetHost, SCameraConsoleSheetHost, MakeShared<FCameraConsoleState>())
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(TAttribute<FMargin>::CreateSP(this, &SCameraConsoleViewfinder::GetSheetMargin))
		[
			SNew(SBox)
			.HAlign(HAlign_Right)
			.WidthOverride(TAttribute<FOptionalSize>::CreateSP(this, &SCameraConsoleViewfinder::GetLensScrubBarWidth))
			[
				SAssignNew(LensScrubBar, SCameraLensScrubBar, MakeShared<FCameraConsoleState>())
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
			.CornerRadius(17.f)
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
	const float FocusDistanceCm = Cine->CurrentFocusDistance;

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

bool SCameraConsoleViewfinder::IsRecordingNow() const
{
	// Includes the 5-second pre-recording countdown (UTheatreCameraTake::AddSection), not just
	// UTheatreCameraTake::bIsRecording() itself -- otherwise the Record button's icon stayed on its
	// idle circle for the whole countdown after being clicked, with nothing but an easy-to-miss
	// toast to show anything had happened at all.
	return UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown();
}

float SCameraConsoleViewfinder::GetControlStackBottomClearance() const
{
	// Three tiers, not two -- the timeline bar's height can shrink from EITHER of its two independent
	// collapse controls: the header's overall Hide (IsExpanded, hides the ruler+TAKES section
	// entirely) and the camera row's own chevron (IsTakeRowVisible, hides just the Take sub-row while
	// leaving the ruler/camera row showing). Missing the second one left these pills floating at the
	// fully-expanded position after collapsing just the Take row.
	if (!TimelineBar.IsValid() || !TimelineBar->IsExpanded())
	{
		return 64.f; // header only (~40px) + margin + gap
	}
	return TimelineBar->IsTakeRowVisible()
		? 150.f  // header + ruler + camera row + take row (~120px)
		: 128.f; // header + ruler + camera row, no take row (~20px shorter)
}

float SCameraConsoleViewfinder::GetSheetBottomClearance() const
{
	// Same fixed ~132px offset above the control stack's own clearance in both states (its own
	// ~56px record-button height plus a gap) -- see GetControlStackBottomClearance.
	return GetControlStackBottomClearance() + 132.f;
}

#undef LOCTEXT_NAMESPACE
