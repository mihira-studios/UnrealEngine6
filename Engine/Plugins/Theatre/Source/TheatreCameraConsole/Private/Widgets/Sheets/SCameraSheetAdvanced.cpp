// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetAdvanced.h"

#include "FTheatreAppStyle.h"
#include "Widgets/SCameraScrubStrip.h"
#include "Widgets/STheatreIconToggleButton.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraSheetAdvanced"

namespace CameraSheetAdvanced
{
	// Duplicated (not shared) from FCameraLiveOperationContext.h's own private table, same values --
	// this module's established convention (see FCameraTakeRecordingContext.cpp's own copy) of
	// duplicating this specific small table rather than exposing a context-internal implementation
	// detail to a widget. Keep in sync by hand if the design ever retunes the 5 gear steps.
	constexpr int32 NumGears = 5;
	constexpr float GearSpeeds[NumGears] = { 0.25f, 1.f, 3.f, 8.f, 20.f };
}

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

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 5.f)[ Section(LOCTEXT("SpeedSection", "SPEED · MOVEMENT, ROTATION & ZOOM")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeGearSpeedRow(LOCTEXT("MovementSpeed", "Movement speed"), &FCameraConsoleState::GearIndex) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)[ MakeGearSpeedRow(LOCTEXT("RotationSpeed", "Rotation speed"), &FCameraConsoleState::RotationGearIndex) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SCameraScrubStrip)
			.Label(LOCTEXT("ZoomSpeed", "Zoom speed"))
			.MinValue(0.25f).MaxValue(4.f).StepSize(0.25f)
			.Suffix(LOCTEXT("MultiplierSuffix", "x"))
			.Value_Lambda([this]() { return State.IsValid() ? State->ZoomSpeedMultiplier : 1.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->ZoomSpeedMultiplier = V; })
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
			.MinValue(1.f).MaxValue(3.f).StepSize(1.f)
			.Suffix(LOCTEXT("PxSuffix", " px"))
			.Value_Lambda([this]() { return State.IsValid() ? State->OverlayLookWeight : 1.f; })
			.OnValueChanged_Lambda([this](float V) { if (State.IsValid()) State->OverlayLookWeight = V; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("LineColour", "Line colour"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.925f, 0.941f, 0.961f, 1.f), LOCTEXT("BoneWhite", "Bone white")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.655f, 0.486f, 0.98f, 1.f), LOCTEXT("Violet", "Violet")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.909f, 0.702f, 0.51f, 1.f), LOCTEXT("Amber", "Amber")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f)[ MakeColorSwatch(FLinearColor(0.498f, 0.831f, 0.757f, 1.f), LOCTEXT("Mint", "Mint")) ]
			]
		]
	];
}

TSharedRef<SWidget> SCameraSheetAdvanced::MakeGearSpeedRow(const FText& Label, int32 FCameraConsoleState::* GearField)
{
	return SNew(SCameraScrubStrip)
		.Label(Label)
		.MinValue(CameraSheetAdvanced::GearSpeeds[0])
		.MaxValue(CameraSheetAdvanced::GearSpeeds[CameraSheetAdvanced::NumGears - 1])
		.StepSize(0.05f) // fine-grained drag feel; OnValueChanged snaps to the nearest real gear anyway
		.Suffix(LOCTEXT("MultiplierSuffix", "x"))
		.Value_Lambda([this, GearField]() { return GetGearSpeedValue(GearField); })
		.OnValueChanged_Lambda([this, GearField](float V) { SetGearSpeedValue(GearField, V); });
}

float SCameraSheetAdvanced::GetGearSpeedValue(int32 FCameraConsoleState::* GearField) const
{
	if (!State.IsValid())
	{
		return CameraSheetAdvanced::GearSpeeds[1]; // matches FCameraConsoleState::GearIndex/RotationGearIndex's own default (1)
	}
	const int32 Index = FMath::Clamp(State.Get()->*GearField, 0, CameraSheetAdvanced::NumGears - 1);
	return CameraSheetAdvanced::GearSpeeds[Index];
}

void SCameraSheetAdvanced::SetGearSpeedValue(int32 FCameraConsoleState::* GearField, float RawValue)
{
	if (!State.IsValid())
	{
		return;
	}

	// Snap to whichever of the 5 fixed gear values is closest, rather than storing RawValue directly --
	// GearIndex/RotationGearIndex are shared with the D-Pad's own discrete stepping (StepGear/
	// StepRotationGear), so this sheet and the physical D-Pad must always agree on one of exactly 5
	// values, never an in-between one only this slider could produce.
	int32 BestIndex = 0;
	float BestDelta = TNumericLimits<float>::Max();
	for (int32 Index = 0; Index < CameraSheetAdvanced::NumGears; ++Index)
	{
		const float Delta = FMath::Abs(CameraSheetAdvanced::GearSpeeds[Index] - RawValue);
		if (Delta < BestDelta)
		{
			BestDelta = Delta;
			BestIndex = Index;
		}
	}
	State.Get()->*GearField = BestIndex;
}

TSharedRef<SWidget> SCameraSheetAdvanced::MakeAxisLimitRow(ELogicalParam Param, const FText& Label, float Min, float Max, float Step, const FText& Suffix)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f).VAlign(VAlign_Center)
		[
			SNew(STheatreIconToggleButton)
			.bFlat(true)
			.Width(22.f)
			.Height(22.f)
			.CornerRadius(5.f)
			.bIsToggled(GetAxisEnabled(Param))
			.OnToggled_Lambda([this, Param](bool) { OnAxisEnabledToggled(Param); })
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

TSharedRef<SWidget> SCameraSheetAdvanced::MakeColorSwatch(const FLinearColor& Color, const FText& Name)
{
	static const FSlateBrush SwatchBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 8.f);

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.f)
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraSheetAdvanced::OnColorSwatchClicked, Color)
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

FReply SCameraSheetAdvanced::OnColorSwatchClicked(FLinearColor Color)
{
	if (State.IsValid())
	{
		State->OverlayLookColor = Color;
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
