// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetAdvanced.h"

#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"
#include "Widgets/SCameraScrubStrip.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraSheetAdvanced"

void SCameraSheetAdvanced::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	auto Section = [](const FText& Title)
	{
		return SNew(STextBlock)
			.Text(Title)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")));
	};

	// "Line colour" label + the same 4 swatches for whichever colour field ColorField targets --
	// shared shape for the Overlay Look and Aspect Ratio Outlines sections below.
	auto MakeSwatchRow = [this](FLinearColor FCameraConsoleState::* ColorField)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("LineColour", "Line colour"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.925f, 0.941f, 0.961f, 1.f), LOCTEXT("BoneWhite", "Bone white"), ColorField) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.655f, 0.486f, 0.98f, 1.f), LOCTEXT("Violet", "Violet"), ColorField) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.909f, 0.702f, 0.51f, 1.f), LOCTEXT("Amber", "Amber"), ColorField) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.498f, 0.831f, 0.757f, 1.f), LOCTEXT("Mint", "Mint"), ColorField) ]
			];
	};

	// Per explicit user request: a debug toggle each for the focus plane and the aperture/DOF
	// range -- same self-contained label+toggle idiom SCameraSheetGuides' MakeToggle already uses
	// (STheatreIconToggleButton's own colour change is enough feedback; no separate row label).
	auto MakeDebugToggle = [this](const FText& Label, bool FCameraConsoleState::* Field)
	{
		return SNew(STheatreIconToggleButton)
			.bFlat(true)
			.Width(0.f)
			.Height(32.f)
			// Per explicit user request: rounded rectangle, not an oval pill -- same fix as
			// SCameraSheetGuides' identical MakeToggle idiom.
			.CornerRadius(8.f)
			.Label(Label)
			.bIsToggled(State.IsValid() ? State.Get()->*Field : false)
			.OnToggled_Lambda([this, Field](bool bNewValue)
			{
				if (State.IsValid())
				{
					State.Get()->*Field = bNewValue;
				}
			});
	};

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("SpeedSection", "SPEED · MOVEMENT, ROTATION & FOCUS")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("MovementSpeed", "Movement speed"))
			// Per explicit user request: a multiplier capped at 5x (against
			// FCameraLiveOperationContext's fixed 200cm/s base), same shape as Zoom speed below --
			// D-Pad Left/Right steps it by +-0.25x (FCameraLiveOperationContext::StepMovementSpeed),
			// StepSize here matches so the slider and the physical D-Pad always land on the same values.
			.MinValue(0.2f).MaxValue(5.f).StepSize(0.25f)
			.Suffix(LOCTEXT("MultiplierSuffix", "x"))
			.Value_Lambda([this]() { return State.IsValid() ? State->MovementSpeedMultiplier : 1.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->MovementSpeedMultiplier = FMath::Clamp(V, 0.2f, 5.f); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("RotationSpeed", "Rotation speed"))
			// Per explicit user request: replaces the old 5-step GearIndex/GearSpeeds scheme (whose
			// fine-grained +-0.05 stepper clicks were getting silently swallowed by the snap-to-
			// nearest-of-5 logic -- that's why this row's own +/- buttons looked disconnected) with a
			// plain continuous multiplier, capped at 5x, same shape as Movement/Zoom speed.
			.MinValue(0.2f).MaxValue(5.f).StepSize(0.25f)
			.Suffix(LOCTEXT("MultiplierSuffix", "x"))
			.Value_Lambda([this]() { return State.IsValid() ? State->RotationSpeedMultiplier : 1.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->RotationSpeedMultiplier = FMath::Clamp(V, 0.2f, 5.f); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			// Per explicit user request: repurposes the old "Zoom speed" slider (dead since Zolly's
			// dolly-zoom became unconditional, per its own field comment in CameraConsoleState.h) --
			// now scales the manual Focus rack's base rate (ApplyFocusNearFar's X/Y buttons) instead.
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("FocusSpeed", "Focus speed"))
			.MinValue(0.25f).MaxValue(4.f).StepSize(0.25f)
			.Suffix(LOCTEXT("MultiplierSuffix", "x"))
			.Value_Lambda([this]() { return State.IsValid() ? State->FocusSpeedMultiplier : 1.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->FocusSpeedMultiplier = V; })
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[ SNew(SSeparator) ]

		// Per explicit user request: joystick dead zone -- a radial fraction of each stick's centre
		// travel that reads as exactly zero (compensating for worn/drifting sticks), rescaled so full
		// deflection still reaches +-1 -- see CameraConsoleState.h's ApplyStickDeadZone comment for
		// the exact formula and FCameraLiveOperationContext::GetChannelValue for where it's applied.
		// Capped at 50% in the UI (not just clamped in the setter) -- beyond that the stick would be
		// unusably dead over most of its travel.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("ControllerSection", "CONTROLLER · JOYSTICK DEAD ZONE")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("LeftStickDeadZone", "Left stick dead zone"))
			.MinValue(0.f).MaxValue(50.f).StepSize(1.f)
			.Suffix(LOCTEXT("PercentSuffix", "%"))
			.Value_Lambda([this]() { return State.IsValid() ? State->LeftStickDeadZone * 100.f : 15.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->LeftStickDeadZone = FMath::Clamp(V, 0.f, 50.f) / 100.f; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("RightStickDeadZone", "Right stick dead zone"))
			.MinValue(0.f).MaxValue(50.f).StepSize(1.f)
			.Suffix(LOCTEXT("PercentSuffix", "%"))
			.Value_Lambda([this]() { return State.IsValid() ? State->RightStickDeadZone * 100.f : 15.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->RightStickDeadZone = FMath::Clamp(V, 0.f, 50.f) / 100.f; })
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[ SNew(SSeparator) ]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("AxisLimitsSection", "AXIS LIMITS · CLAMP TRAVEL PER AXIS")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Pan, LOCTEXT("PanRange", "Pan range"), 5.f, 180.f, 5.f, LOCTEXT("DegSuffix", "°")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Tilt, LOCTEXT("TiltRange", "Tilt range"), 5.f, 90.f, 5.f, LOCTEXT("DegSuffix", "°")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Roll, LOCTEXT("RollRange", "Roll range"), 0.f, 45.f, 1.f, LOCTEXT("DegSuffix", "°")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Dolly, LOCTEXT("DollyTravel", "Dolly travel"), 1.f, 40.f, 0.5f, LOCTEXT("MetreSuffix", " m")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Truck, LOCTEXT("TruckTravel", "Truck travel"), 1.f, 40.f, 0.5f, LOCTEXT("MetreSuffix", " m")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeAxisLimitRow(ELogicalParam::Pedestal, LOCTEXT("PedestalTravel", "Pedestal travel"), 0.5f, 8.f, 0.5f, LOCTEXT("MetreSuffix", " m")) ]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[ SNew(SSeparator) ]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("OverlayLookSection", "OVERLAY LOOK · HOW GUIDES DRAW IN THE FINDER")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("Opacity", "Opacity"))
			.MinValue(10.f).MaxValue(100.f).StepSize(2.f)
			.Suffix(LOCTEXT("PercentSuffix", "%"))
			.Value_Lambda([this]() { return State.IsValid() ? State->OverlayLookOpacity : 62.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->OverlayLookOpacity = V; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("LineWeight", "Line weight"))
			// Per explicit user request: default 3px, capped at 4px.
			.MinValue(1.f).MaxValue(4.f).StepSize(1.f)
			.Suffix(LOCTEXT("PxSuffix", " px"))
			.Value_Lambda([this]() { return State.IsValid() ? State->OverlayLookWeight : 3.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->OverlayLookWeight = V; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			MakeSwatchRow(&FCameraConsoleState::OverlayLookColor)
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[ SNew(SSeparator) ]

		// Per explicit user request: same Opacity/Weight/Colour idea as Overlay Look above, scoped
		// to the delivery-aspect outlines (SCameraFinderFrame's amber/violet boxes) instead.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("AspectRatioSection", "ASPECT RATIO OUTLINES · HOW DELIVERY BOXES DRAW")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("AspectOpacity", "Opacity"))
			.MinValue(10.f).MaxValue(100.f).StepSize(2.f)
			.Suffix(LOCTEXT("PercentSuffix", "%"))
			.Value_Lambda([this]() { return State.IsValid() ? State->AspectRatioOpacity : 100.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->AspectRatioOpacity = V; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("AspectWeight", "Line weight"))
			// Per explicit user request: default 3px, capped at 4px.
			.MinValue(1.f).MaxValue(4.f).StepSize(1.f)
			.Suffix(LOCTEXT("PxSuffix", " px"))
			.Value_Lambda([this]() { return State.IsValid() ? State->AspectRatioWeight : 3.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->AspectRatioWeight = V; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			MakeSwatchRow(&FCameraConsoleState::AspectRatioColor)
		]
		// Per explicit user request ("make the aspect ratio outer film a tat bit more transparent
		// ... give a settings in advanced settings for the opacity"): the translucent fill OUTSIDE
		// the active delivery-aspect outline (SCameraConsoleControlStack's toggle next to
		// Letterbox) -- was a flat, hardcoded 60% alpha; now adjustable, default 45%.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("AspectFillOpacity", "Fill opacity"))
			.MinValue(0.f).MaxValue(100.f).StepSize(2.f)
			.Suffix(LOCTEXT("PercentSuffix", "%"))
			.Value_Lambda([this]() { return State.IsValid() ? State->AspectRatioFillOpacity : 45.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->AspectRatioFillOpacity = V; })
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[ SNew(SSeparator) ]

		// Per explicit user request: FStop otherwise had no visible effect (see
		// SyncDepthOfFieldPreviewVolume's comment -- fixed unconditionally, not behind a toggle
		// here) -- these two ARE toggles: a persistent focus-plane pin (in place of the existing
		// touch-then-2s-decay behaviour) and a custom near/far DOF-range visualization with no
		// stock engine equivalent.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("DebugSection", "DEBUG · FOCUS & APERTURE VISUALIZATION")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)[ MakeDebugToggle(LOCTEXT("DebugFocusPlane", "Focus plane"), &FCameraConsoleState::bDebugFocusPlaneEnabled) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)[ MakeDebugToggle(LOCTEXT("DebugAperturePlane", "Aperture / DOF range"), &FCameraConsoleState::bDebugAperturePlaneEnabled) ]
			// Per explicit user request: solid-box visualization of Look Lock's actual aim point
			// (ACineCameraActor::LookatTrackingSettings.bDrawDebugLookAtTrackingPosition, a stock
			// engine draw) -- added to give unambiguous ground truth for whether the Focus sheet's
			// target-offset sliders are moving anything, independent of camera distance/scale/easing.
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)[ MakeDebugToggle(LOCTEXT("DebugLookAtPoint", "Look-at point"), &FCameraConsoleState::bDebugLookAtPointEnabled) ]
			// Per explicit user request: a COMPACT icon toggle (was a text button wide enough to
			// overflow the sheet) -- an A/B toggle between the symmetric paraxial approximation this
			// console has always used for the aperture/DOF debug range and the textbook asymmetric
			// hyperfocal formula real lenses actually follow (see CameraConsoleCameraAccess.h's
			// ComputeDepthOfFieldRangeMm comment for both formulas). Originally spec'd as a keyboard-
			// triggered hidden overlay, but every key tried (`~`, 'R', F10) got intercepted by
			// something above this plugin's own input handling before ever reaching it -- a plain
			// toggle here sidesteps that whole class of problem: a click on an already-open sheet has
			// no input-arbitration ambiguity to get wrong. Meaning lives in the tooltip, not a label
			// -- same square-icon shape as SCameraConsoleControlStack's Letterbox/Safe Area toggles.
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STheatreIconToggleButton)
				.bFlat(true)
				.Width(32.f)
				.Height(32.f)
				.CornerRadius(8.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Forte"))
				.ToolTipText(LOCTEXT("DebugAsymmetricFormulaTooltip", "Real aperture formula (asymmetric)"))
				.bIsToggled(State.IsValid() ? State->bUseAsymmetricHyperfocalFormula : false)
				.OnToggled_Lambda([this](bool bNewValue)
				{
					if (State.IsValid())
					{
						State->bUseAsymmetricHyperfocalFormula = bNewValue;
					}
				})
			]
		]
	];
}

TSharedRef<SWidget> SCameraSheetAdvanced::MakeAxisLimitRow(ELogicalParam Param, const FText& Label, float Min, float Max, float Step, const FText& Suffix)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f).VAlign(VAlign_Center)
		[
			// Per explicit user request: an actual lock/unlock glyph instead of a plain accent-
			// coloured dot (STheatreIconToggleButton's Icon argument is construction-time-only, so it
			// can't show a DIFFERENT icon per state -- STheatreIconButton's Icon is a live attribute,
			// same idiom the outliner's own eye icon uses). Locked = this axis is clamped to the
			// range on the right (GetAxisEnabled/OnAxisEnabledToggled -- unchanged functionality,
			// this only swaps the glyph); enforcement itself lives in ApplyMovementAndRotation.
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(22.f)
			.Height(22.f)
			.CornerRadius(5.f)
			.IconSize(14.f)
			.Icon_Lambda([this, Param]() -> const FSlateBrush*
			{
				return FAppStyle::Get().GetBrush(GetAxisEnabled(Param) ? "PropertyWindow.Locked" : "PropertyWindow.Unlocked");
			})
			.IconColor_Lambda([this, Param]() -> FSlateColor
			{
				return GetAxisEnabled(Param)
					? FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
					: FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));
			})
			.OnClicked(this, &SCameraSheetAdvanced::OnAxisEnabledToggled, Param)
		]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(Label)
			.MinValue(Min)
			.MaxValue(Max)
			.StepSize(Step)
			.Suffix(Suffix)
			.Value_Lambda([this, Param]() { return GetAxisMagnitude(Param); })
			.OnValueChanged_Lambda([this, Param](float V) { SetAxisMagnitude(Param, V); })
		];
}

float SCameraSheetAdvanced::GetAxisMagnitude(ELogicalParam Param) const
{
	if (State.IsValid())
	{
		if (const FConsoleAxisLimit* Limit = State->AxisLimits.Find(Param))
		{
			return Limit->Max;
		}
	}
	return 0.f;
}

void SCameraSheetAdvanced::SetAxisMagnitude(ELogicalParam Param, float NewMagnitude)
{
	if (State.IsValid())
	{
		FConsoleAxisLimit& Limit = State->AxisLimits.FindOrAdd(Param);
		Limit.Max = NewMagnitude;
		Limit.Min = -NewMagnitude;
	}
}

bool SCameraSheetAdvanced::GetAxisEnabled(ELogicalParam Param) const
{
	if (State.IsValid())
	{
		if (const FConsoleAxisLimit* Limit = State->AxisLimits.Find(Param))
		{
			return Limit->bEnabled;
		}
	}
	return false;
}

FReply SCameraSheetAdvanced::OnAxisEnabledToggled(ELogicalParam Param)
{
	if (State.IsValid())
	{
		FConsoleAxisLimit& Limit = State->AxisLimits.FindOrAdd(Param);
		Limit.bEnabled = !Limit.bEnabled;
	}
	return FReply::Handled();
}

TSharedRef<SWidget> SCameraSheetAdvanced::MakeColorSwatch(const FLinearColor& Color, const FText& Name, FLinearColor FCameraConsoleState::* ColorField)
{
	static const FSlateBrush SwatchBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 8.f);

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.f)
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraSheetAdvanced::OnColorSwatchClicked, Color, ColorField)
		[
			SNew(SBox)
			.WidthOverride(26.f)
			.HeightOverride(26.f)
			[
				SNew(SBorder)
				.BorderImage(&SwatchBrush)
				.BorderBackgroundColor(Color)
			]
		];
}

FReply SCameraSheetAdvanced::OnColorSwatchClicked(FLinearColor Color, FLinearColor FCameraConsoleState::* ColorField)
{
	if (State.IsValid())
	{
		State.Get()->*ColorField = Color;
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
