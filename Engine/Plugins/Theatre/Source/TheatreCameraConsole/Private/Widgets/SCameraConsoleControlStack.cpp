// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleControlStack.h"

#include "CameraFinderGeometry.h"
#include "CameraShotTypeBindings.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"
#include "Widgets/SCameraLensPill.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#include "CameraConsoleCameraAccess.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"

#define LOCTEXT_NAMESPACE "SCameraConsoleControlStack"

namespace
{
	// STheatreIconButton's Label is a construction-time-only SLATE_ARGUMENT (no _Lambda/_Attribute
	// setter exists for it), so it can't show live, changing text like "Body & Sensor" chip's current
	// selection or the Aspect chip's active preset. This is the smallest widget that CAN: same glass-
	// chip look (rounded, low-opacity fill) via a raw SButton+SBorder+STextBlock instead.
	TSharedRef<SWidget> MakeReactiveChipButton(TAttribute<FText> TextAttr, FOnClicked OnClicked)
	{
		static const FSlateBrush ChipBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor(1.f, 1.f, 1.f, 0.06f), 15.f);
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.f)
			.Cursor(EMouseCursor::Default)
			.OnClicked(OnClicked)
			[
				SNew(SBox)
				.HeightOverride(32.f)
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(&ChipBrush)
					.Padding(FMargin(11.f, 0.f))
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(TextAttr)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					]
				]
			];
	}

	TSharedRef<SWidget> MakeDivider()
	{
		return SNew(SBox).WidthOverride(1.f).HeightOverride(22.f)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(1.f, 1.f, 1.f, 0.1f))
			];
	}

	// Theatre.Overlay.Panel.Background's corner radius (12px) is tuned for the panel's normal,
	// wide, many-chip size -- reads as a nice rounded rect there. Collapsed down to just the
	// leading/trailing toggle button, that SAME fixed 12px radius is far smaller than half the
	// panel's now-tiny height, so the button's own (correctly circular) corners poke out past the
	// panel's visibly-squarer ones -- the "messed up" corner look. A large radius here (clamped to
	// half the panel's actual, small, collapsed size) forces a clean circle/stadium instead, same
	// fill colour as the shared panel brush so it doesn't visually jump.
	const FSlateBrush& GetCollapsedPanelBrush()
	{
		static const FSlateBrush Brush = FTheatreAppStyle::MakeRoundedBrush(
			FLinearColor(FColor::FromHex(TEXT("#101119"))).CopyWithNewOpacity(0.96f), 100.f);
		return Brush;
	}
}

void SCameraConsoleControlStack::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	OnOpenSheetRequested = InArgs._OnOpenSheetRequested;
	OnOpenScrubRequested = InArgs._OnOpenScrubRequested;

	// No centre Record button any more -- the timeline bar's own (SCameraConsoleTimelineBar::
	// MakeRecordButton, right next to Stop) is now the ONLY record control, matching the design's
	// current layout; SCameraConsoleViewfinder wires that one directly to the same OnRecordClicked/
	// IsRecordingNow this widget used to receive.
	LeftPillWidget = MakeLeftPill();
	RightPillWidget = MakeRightPill();

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Bottom)
		[
			LeftPillWidget.ToSharedRef()
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		[
			RightPillWidget.ToSharedRef()
		]
	];
}

void SCameraConsoleControlStack::SetState(TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	// Re-sync each toggle's visual state from the (possibly-remembered, if this camera was console'd
	// before) new State -- see this method's header comment for why SetToggled rather than a rebuild.
	if (ActionSafeToggle.IsValid()) ActionSafeToggle->SetToggled(State->bActionSafe, /*bBroadcast*/ false);
	if (TitleSafeToggle.IsValid()) TitleSafeToggle->SetToggled(State->bTitleSafe, /*bBroadcast*/ false);
	if (LetterboxToggle.IsValid()) LetterboxToggle->SetToggled(State->bLetterbox, /*bBroadcast*/ false);
	if (FinderHudToggle.IsValid()) FinderHudToggle->SetToggled(State->bFinderHudEnabled, /*bBroadcast*/ false);
	if (LensPill.IsValid()) LensPill->SetState(State.ToSharedRef());
}

TSharedRef<SWidget> SCameraConsoleControlStack::MakeLeftPill()
{
	// Pointer-to-member so the 5 toggles share one lambda shape instead of 5 near-identical copies --
	// each just flips its own bool on FCameraConsoleState; SCameraFinderFrame picks up the change on
	// its next paint via the same TAttribute::CreateLambda binding SCameraConsoleViewfinder sets up.
	// Icon-only (32x32, no label), matching the design's square icon toggles exactly now that real
	// icon brushes exist for all 4 (see FTheatreAppStyle.cpp's "Camera Console viewfinder redesign"
	// block) -- Phase 2 used text labels only because no icon assets existed yet.
	auto MakeToggle = [this](TSharedPtr<STheatreIconToggleButton>& OutRef, const FSlateBrush* Icon, bool FCameraConsoleState::* Field)
	{
		return SAssignNew(OutRef, STheatreIconToggleButton)
			.bFlat(true)
			.Width(32.f)
			.Height(32.f)
			.Icon(Icon)
			.bIsToggled(State.IsValid() ? State.Get()->*Field : false)
			.OnToggled_Lambda([this, Field](bool bNewValue)
			{
				if (State.IsValid())
				{
					State.Get()->*Field = bNewValue;
				}
			});
	};

	return SNew(SBorder)
		.BorderImage_Lambda([this]() -> const FSlateBrush*
		{
			return bFormatExpanded ? FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background") : &GetCollapsedPanelBrush();
		})
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SHorizontalBox)
			// Always-visible leading toggle (design's "Format & overlays" button) -- collapses/
			// expands everything else in THIS panel; the panel's own glass background shrinks to
			// hug just this button when collapsed, since the rest below contributes zero desired
			// size while Collapsed.
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.Width(32.f)
				.Height(32.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.FormatToggle"))
				.OnClicked_Lambda([this]() { bFormatExpanded = !bFormatExpanded; return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.Visibility_Lambda([this]() { return bFormatExpanded ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)[ MakeDivider() ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetBodySensorChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::BodySensor); return FReply::Handled(); }))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetAspectChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::DeliveryAspect); return FReply::Handled(); }))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						// Opens the Guides sheet (multi-select: Thirds/Phi/Central Cross/Horizon) -- Phase 2's
						// placeholder single-toggle-to-Thirds behavior is gone now that the real sheet exists.
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(32.f)
						.Height(32.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.GuidesGrid"))
						.OnClicked_Lambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::Guides); return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeToggle(ActionSafeToggle, FTheatreAppStyle::Get().GetBrush("Theatre.Icons.SafeAreaAction"), &FCameraConsoleState::bActionSafe) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeToggle(TitleSafeToggle, FTheatreAppStyle::Get().GetBrush("Theatre.Icons.SafeAreaTitle"), &FCameraConsoleState::bTitleSafe) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						// NOT the generic MakeToggle: this button also has to drive the bound camera's REAL
						// UCameraComponent::bConstrainAspectRatio (see FCameraConsoleState::bLetterbox's
						// comment) -- it's the actual engine pillarbox, not a Slate-drawn mask, so toggling
						// only the state bool would leave the visible viewport unchanged.
						SAssignNew(LetterboxToggle, STheatreIconToggleButton)
						.bFlat(true)
						.Width(32.f)
						.Height(32.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Letterbox"))
						.bIsToggled(State.IsValid() ? State->bLetterbox : false)
						.OnToggled_Lambda([this](bool bNewValue)
						{
							if (!State.IsValid())
							{
								return;
							}
							State->bLetterbox = bNewValue;
							if (ACineCameraActor* Cine = Cast<ACineCameraActor>(State->CameraActor.Get()))
							{
								if (UCineCameraComponent* CineComp = Cine->GetCineCameraComponent())
								{
									CineComp->bConstrainAspectRatio = bNewValue;

									// Without this, turning the constraint OFF doesn't reveal more scene at the
									// edges -- it STRETCHES (or crops) the already-framed image instead, because
									// the editor's own AspectRatioAxisConstraint default keeps the wrong FOV axis
									// fixed for one of the two sensor-vs-viewport orientations. See
									// ApplyLetterboxAspectAxisConstraint's own comment for the full explanation
									// (it picks MaintainYFOV or MaintainXFOV depending on whether the sensor is
									// narrower or wider than the viewport) -- a single hardcoded choice here
									// previously fixed one orientation while breaking the other.
									ApplyLetterboxAspectAxisConstraint(CineComp);
								}
							}
						})
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeToggle(FinderHudToggle, FTheatreAppStyle::Get().GetBrush("Theatre.Icons.FinderHud"), &FCameraConsoleState::bFinderHudEnabled) ]
				]
			]
		];
}

TSharedRef<SWidget> SCameraConsoleControlStack::MakeRightPill()
{
	// One combined glass panel for Lens chips + Mode + Direction + Shot + Advanced gear -- matches
	// MakeLeftPill's own "one panel for the whole group" look (tight 2px gaps, same 6,4 outer
	// padding) instead of a separate bordered pill per chip cluster. Thin 1px dividers mark the 3
	// logical groups, same idiom the design itself uses between its own chip clusters. The trailing
	// toggle button (design's "Lens, motion & shot" collapse) mirrors MakeLeftPill's own leading
	// toggle -- always visible, collapses everything else in this panel.
	auto MakeSheetButton = [this](const FText& Label, EConsoleSheet Sheet)
	{
		return MakeReactiveChipButton(
			TAttribute<FText>(Label),
			FOnClicked::CreateLambda([this, Sheet]() { OnOpenSheetRequested.ExecuteIfBound(Sheet); return FReply::Handled(); }));
	};

	return SNew(SBorder)
		.BorderImage_Lambda([this]() -> const FSlateBrush*
		{
			return bLensExpanded ? FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background") : &GetCollapsedPanelBrush();
		})
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.Visibility_Lambda([this]() { return bLensExpanded ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						SAssignNew(LensPill, SCameraLensPill, State.ToSharedRef())
						.OnOpenScrubRequested(OnOpenScrubRequested)
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)[ MakeDivider() ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeSheetButton(LOCTEXT("Mode", "Mode"), EConsoleSheet::Focus) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeSheetButton(LOCTEXT("Direction", "Direction"), EConsoleSheet::Direction) ]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)[ MakeDivider() ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetShotChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::Shot); return FReply::Handled(); }))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(32.f)
						.Height(32.f)
						.IconSize(15.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Settings"))
						.OnClicked_Lambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::Advanced); return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)[ MakeDivider() ]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.Width(32.f)
				.Height(32.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.LensToggle"))
				.OnClicked_Lambda([this]() { bLensExpanded = !bLensExpanded; return FReply::Handled(); })
			]
		];
}

FText SCameraConsoleControlStack::GetBodySensorChipText() const
{
	if (State.IsValid() && !State->SelectedSensorModeName.IsEmpty())
	{
		return FText::FromString(State->SelectedSensorModeName);
	}
	return LOCTEXT("BodySensorChipDefault", "Body & Sensor");
}

FText SCameraConsoleControlStack::GetAspectChipText() const
{
	if (!State.IsValid() || State->SelectedDeliveryAspects.Num() == 0)
	{
		return LOCTEXT("AspectChipNone", "Aspect: None");
	}

	const int32 ActiveIndex = State->ActiveDeliveryAspectIndex;
	const EDeliveryAspectPreset ActivePreset = State->SelectedDeliveryAspects.IsValidIndex(ActiveIndex)
		? State->SelectedDeliveryAspects[ActiveIndex]
		: State->SelectedDeliveryAspects.Last();
	const int32 Extra = State->SelectedDeliveryAspects.Num() - 1;

	return Extra > 0
		? FText::Format(LOCTEXT("AspectChipPlusN", "{0} +{1}"), CameraFinderGeometry::GetDeliveryAspectLabel(ActivePreset), Extra)
		: CameraFinderGeometry::GetDeliveryAspectLabel(ActivePreset);
}

FText SCameraConsoleControlStack::GetShotChipText() const
{
	const FName SelectedId = State.IsValid() ? State->SelectedShotType : FName(TEXT("Free"));
	for (const FShotTypeDefinition& Shot : GetShotTypeDefinitions())
	{
		if (Shot.Id == SelectedId)
		{
			return Shot.DisplayName;
		}
	}
	return LOCTEXT("ShotChipDefault", "Shot");
}

#undef LOCTEXT_NAMESPACE
