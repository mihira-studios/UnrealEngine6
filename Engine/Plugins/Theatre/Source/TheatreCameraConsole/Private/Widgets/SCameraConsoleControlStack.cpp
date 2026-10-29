// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleControlStack.h"

#include "CameraFinderGeometry.h"
#include "CameraSensorDB.h"
#include "CameraShotTypeBindings.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"
#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraLensPill.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#include "CameraConsoleCameraAccess.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"

#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"

#define LOCTEXT_NAMESPACE "SCameraConsoleControlStack"

namespace
{
	// Per explicit user request: every button in the camera console reads as a rounded RECTANGLE,
	// not an oval/pill/circle -- both because that's the intended look, and because a button's
	// hover/pressed glow is drawn following this same corner radius (FTheatreAppStyle::Make*ButtonStyle
	// bakes it into the Hovered/Pressed brushes too), so a stadium-shaped button glows as a stadium.
	// Shared here so every icon button/toggle/chip built in this file agrees on one value.
	constexpr float ButtonCornerRadius = 8.f;

	// STheatreIconButton's Label is a construction-time-only SLATE_ARGUMENT (no _Lambda/_Attribute
	// setter exists for it), so it can't show live, changing text like "Body & Sensor" chip's current
	// selection or the Aspect chip's active preset. This is the smallest widget that CAN: same glass-
	// chip look (rounded, low-opacity fill) via a raw SButton+SBorder+STextBlock instead.
	//
	// FixedWidth (per explicit user request): pins the chip -- and therefore the whole pill, and the
	// floating sheet/scrub bar pinned to that pill's width -- to a width that never moves as the
	// selection changes. Without it each chip auto-sized to its OWN current text, so e.g. picking
	// "Zolly" (short) after "Dolly In / Out" (long) visibly shrank the entire pill and dragged the
	// open sheet's width down with it. A plain MinDesiredWidth would only be a FLOOR -- the chip
	// would still grow past it for a label wider than whatever it was measured against -- so this is
	// a real WidthOverride instead; Ellipsis is what makes that safe, truncating any future
	// catalog/preset entry that's wider than Get*ChipMinWidth's measurement rather than growing the
	// chip to fit it. 0.f (the default) means "no override" -- MakeSheetButton's own callers (Mode/
	// Direction) pass a fixed literal label that never changes, so they don't need this at all.
	// IconAttr per explicit user request: when it resolves to a non-null brush, the chip shows ONLY
	// that icon (centred, no text) instead of TextAttr's label -- used by the "Shot" chip so the
	// selected shot type's icon replaces its name entirely. Every other caller passes no IconAttr,
	// so IconAttr.Get() is always nullptr for them and this is byte-identical to the old
	// text-only behaviour.
	TSharedRef<SWidget> MakeReactiveChipButton(TAttribute<FText> TextAttr, FOnClicked OnClicked, float FixedWidth = 0.f, TAttribute<const FSlateBrush*> IconAttr = nullptr)
	{
		static const FSlateBrush ChipBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor(1.f, 1.f, 1.f, 0.06f), ButtonCornerRadius);
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.f)
			.Cursor(EMouseCursor::Default)
			.OnClicked(OnClicked)
			[
				SNew(SBox)
				.HeightOverride(32.f)
				.WidthOverride(FixedWidth > 0.f ? FOptionalSize(FixedWidth) : FOptionalSize())
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(&ChipBrush)
					.Padding(FMargin(11.f, 0.f))
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					[
						SNew(SOverlay)
						+ SOverlay::Slot().VAlign(VAlign_Center).HAlign(HAlign_Center)
						[
							SNew(SImage)
							.Visibility_Lambda([IconAttr]() { return IconAttr.Get() ? EVisibility::Visible : EVisibility::Collapsed; })
							.Image_Lambda([IconAttr]() -> const FSlateBrush* { return IconAttr.Get(); })
							.DesiredSizeOverride(FVector2D(16.f, 16.f))
							.ColorAndOpacity(FSlateColor(FLinearColor::White))
						]
						+ SOverlay::Slot().VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Visibility_Lambda([IconAttr]() { return IconAttr.Get() ? EVisibility::Collapsed : EVisibility::Visible; })
							.Text(TextAttr)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						]
					]
				]
			];
	}

	float MeasureTextWidth(const FText& Text, const FSlateFontInfo& Font)
	{
		return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font).X;
	}

	// Same 11.f-each-side padding MakeReactiveChipButton's own SBorder uses -- the measured text
	// width alone would undershoot the button's actual rendered width by exactly this much.
	constexpr float ChipHorizontalPadding = 22.f;

	// Widest label FCameraSensorDB actually contains today, measured once against the real catalog
	// data rather than guessed (a hand-picked constant would silently go stale the moment a longer
	// sensor mode name is added to CameraSensorDB.json).
	float GetBodySensorChipMinWidth()
	{
		static const float Width = []
		{
			const FSlateFontInfo Font = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
			float MaxTextWidth = MeasureTextWidth(FText::FromString(TEXT("Body & Sensor")), Font);
			for (const FCameraBodyEntry& Body : FTheatreCameraConsoleModule::Get().GetSensorCatalog())
			{
				for (const FCameraModeEntry& Mode : Body.Modes)
				{
					MaxTextWidth = FMath::Max(MaxTextWidth, MeasureTextWidth(FText::FromString(Mode.Name), Font));
				}
			}
			return MaxTextWidth + ChipHorizontalPadding;
		}();
		return Width;
	}

	// Worst case is "<label> +6" -- 7 delivery-aspect presets total, one active, up to 6 "extra".
	float GetAspectChipMinWidth()
	{
		static const float Width = []
		{
			const FSlateFontInfo Font = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
			float MaxTextWidth = MeasureTextWidth(FText::FromString(TEXT("Aspect: None")), Font);
			for (const EDeliveryAspectPreset Preset : CameraFinderGeometry::GetAllDeliveryAspectPresets())
			{
				const FString PlusSix = CameraFinderGeometry::GetDeliveryAspectLabel(Preset).ToString() + TEXT(" +6");
				MaxTextWidth = FMath::Max(MaxTextWidth, MeasureTextWidth(FText::FromString(PlusSix), Font));
			}
			return MaxTextWidth + ChipHorizontalPadding;
		}();
		return Width;
	}

	// Widest of the fixed shot-type presets (currently "Dolly In / Out").
	float GetShotChipMinWidth()
	{
		static const float Width = []
		{
			const FSlateFontInfo Font = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
			float MaxTextWidth = MeasureTextWidth(FText::FromString(TEXT("Shot")), Font);
			for (const FShotTypeDefinition& Shot : GetShotTypeDefinitions())
			{
				MaxTextWidth = FMath::Max(MaxTextWidth, MeasureTextWidth(Shot.DisplayName, Font));
			}
			return MaxTextWidth + ChipHorizontalPadding;
		}();
		return Width;
	}

	// "Mode: M" / "Mode: T" are the same length, so this is really just consistent with the other
	// reactive chips' own fixed-width treatment rather than a real jitter risk. Per explicit user
	// request, a bit wider than the bare measured text -- extra breathing room on top of the shared
	// ChipHorizontalPadding every other chip uses.
	float GetModeChipMinWidth()
	{
		static const float Width = []
		{
			const FSlateFontInfo Font = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
			const float ManualWidth = MeasureTextWidth(FText::FromString(TEXT("Mode: M")), Font);
			const float TrackingWidth = MeasureTextWidth(FText::FromString(TEXT("Mode: T")), Font);
			constexpr float ExtraWidth = 16.f;
			return FMath::Max(ManualWidth, TrackingWidth) + ChipHorizontalPadding + ExtraWidth;
		}();
		return Width;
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
	// leading/trailing toggle button, that fixed 12px radius no longer matches the button's OWN
	// (ButtonCornerRadius) corners closely enough at the panel's now-tiny collapsed size, so the two
	// visibly disagree -- the "messed up" corner look. Matching the SAME ButtonCornerRadius here
	// keeps the panel's edge flush with the button it's hugging, same fill colour as the shared
	// panel brush so it doesn't visually jump.
	const FSlateBrush& GetCollapsedPanelBrush()
	{
		static const FSlateBrush Brush = FTheatreAppStyle::MakeRoundedBrush(
			FLinearColor(FColor::FromHex(TEXT("#101119"))).CopyWithNewOpacity(0.96f), ButtonCornerRadius);
		return Brush;
	}
}

void SCameraConsoleControlStack::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	OnOpenSheetRequested = InArgs._OnOpenSheetRequested;
	OnOpenScrubRequested = InArgs._OnOpenScrubRequested;
	OnFormatPillCollapsed = InArgs._OnFormatPillCollapsed;
	OnLensPillCollapsed = InArgs._OnLensPillCollapsed;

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
	SyncTogglesFromState();
	if (LensPill.IsValid()) LensPill->SetState(State.ToSharedRef());
}

void SCameraConsoleControlStack::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	SyncTogglesFromState();
}

void SCameraConsoleControlStack::SyncTogglesFromState()
{
	if (!State.IsValid())
	{
		return;
	}
	auto Sync = [](const TSharedPtr<STheatreIconToggleButton>& Toggle, bool bOn)
	{
		if (Toggle.IsValid() && Toggle->IsToggled() != bOn)
		{
			Toggle->SetToggled(bOn, /*bBroadcast*/ false);
		}
	};
	Sync(ActionSafeToggle, State->bActionSafe);
	Sync(TitleSafeToggle, State->bTitleSafe);
	Sync(LetterboxToggle, State->bLetterbox);
	Sync(AspectFillToggle, State->bAspectRatioFill);
	Sync(FinderHudToggle, State->bFinderHudEnabled);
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
			.CornerRadius(ButtonCornerRadius)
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
				.CornerRadius(ButtonCornerRadius)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.FormatToggle"))
				.OnClicked_Lambda([this]()
				{
					bFormatExpanded = !bFormatExpanded;
					if (!bFormatExpanded)
					{
						OnFormatPillCollapsed.ExecuteIfBound();
					}
					return FReply::Handled();
				})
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
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::BodySensor); return FReply::Handled(); }),
							GetBodySensorChipMinWidth())
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetAspectChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::DeliveryAspect); return FReply::Handled(); }),
							GetAspectChipMinWidth())
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						// Opens the Guides sheet (multi-select: Thirds/Phi/Central Cross/Horizon) -- Phase 2's
						// placeholder single-toggle-to-Thirds behavior is gone now that the real sheet exists.
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(32.f)
						.Height(32.f)
						.CornerRadius(ButtonCornerRadius)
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
						.CornerRadius(ButtonCornerRadius)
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
					// Per explicit user request: sits next to Letterbox -- a Slate-drawn translucent
					// fill over the area outside the ACTIVE delivery-aspect outline (SCameraFinderFrame),
					// as opposed to Letterbox's real camera-constraint crop. Plain generic MakeToggle
					// (no real camera property to drive, unlike Letterbox). Reuses the closest existing
					// icon (Layers) -- no dedicated asset for this yet.
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeToggle(AspectFillToggle, FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Layers"), &FCameraConsoleState::bAspectRatioFill) ]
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
	auto MakeSheetButton = [this](const FText& Label, EConsoleSheet Sheet, const FSlateBrush* Icon = nullptr)
	{
		return MakeReactiveChipButton(
			TAttribute<FText>(Label),
			FOnClicked::CreateLambda([this, Sheet]() { OnOpenSheetRequested.ExecuteIfBound(Sheet); return FReply::Handled(); }),
			0.f,
			TAttribute<const FSlateBrush*>(Icon));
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
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetModeChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::Focus); return FReply::Handled(); }),
							GetModeChipMinWidth())
					]
					// Per explicit user request: icon replaces the "Direction" text label entirely, same
				// idiom as the Shot chip's icon.
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)[ MakeSheetButton(LOCTEXT("Direction", "Direction"), EConsoleSheet::Direction, FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AxisGizmo")) ]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)[ MakeDivider() ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						MakeReactiveChipButton(
							TAttribute<FText>::CreateSP(this, &SCameraConsoleControlStack::GetShotChipText),
							FOnClicked::CreateLambda([this]() { OnOpenSheetRequested.ExecuteIfBound(EConsoleSheet::Shot); return FReply::Handled(); }),
							GetShotChipMinWidth(),
							TAttribute<const FSlateBrush*>::CreateSP(this, &SCameraConsoleControlStack::GetShotChipIcon))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(32.f)
						.Height(32.f)
						.CornerRadius(ButtonCornerRadius)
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
				.CornerRadius(ButtonCornerRadius)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.LensToggle"))
				.OnClicked_Lambda([this]()
				{
					bLensExpanded = !bLensExpanded;
					if (!bLensExpanded)
					{
						OnLensPillCollapsed.ExecuteIfBound();
					}
					return FReply::Handled();
				})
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

const FSlateBrush* SCameraConsoleControlStack::GetShotChipIcon() const
{
	const FName SelectedId = State.IsValid() ? State->SelectedShotType : FName(TEXT("Free"));
	for (const FShotTypeDefinition& Shot : GetShotTypeDefinitions())
	{
		if (Shot.Id == SelectedId && !Shot.IconStyleKey.IsNone())
		{
			return FTheatreAppStyle::Get().GetBrush(Shot.IconStyleKey);
		}
	}
	return nullptr;
}

FText SCameraConsoleControlStack::GetModeChipText() const
{
	const bool bTracking = State.IsValid() && State->FocusMode == EConsoleFocusMode::Tracking;
	return bTracking ? LOCTEXT("ModeChipTracking", "Mode: T") : LOCTEXT("ModeChipManual", "Mode: M");
}

#undef LOCTEXT_NAMESPACE
