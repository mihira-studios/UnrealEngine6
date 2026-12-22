// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraLensScrubBar.h"

#include "CameraConsoleCameraAccess.h"
#include "FTheatreAppStyle.h"
#include "Widgets/SCameraScrubRuler.h"
#include "Widgets/STheatreIconButton.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraLensScrubBar"

namespace
{
	// 640px of drag for the full [Min,Max] span (was 320) -- less sensitive, more controllable.
	constexpr float DefaultDragPxPerFullRange = 640.f;
}

void SCameraLensScrubBar::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	DesiredWidth = InArgs._DesiredWidth;
	DragPxPerFullRange = InArgs._DragPxPerFullRange > 0.f ? InArgs._DragPxPerFullRange : DefaultDragPxPerFullRange;

	ChildSlot
	[
		SNew(SBox)
		.Visibility_Lambda([this]() { return GetBarVisibility(); })
		.WidthOverride(DesiredWidth)
		.HeightOverride(58.f)
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(0.f))
			[
				SNew(SOverlay)
				// Ruler ticks, bottom band -- purely decorative, phase-shifted by drag; the fixed
				// centre needle it draws marks the actual (committed) value at all times.
				+ SOverlay::Slot()
				.VAlign(VAlign_Bottom)
				[
					SNew(SBox)
					.HeightOverride(26.f)
					[
						SNew(SCameraScrubRuler)
						.ScrollOffsetPx_Lambda([this]() { return RulerScrollOffsetPx; })
					]
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Top)
				.Padding(12.f, 9.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return GetFieldLabel(); })
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Top)
				.Padding(0.f, 7.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return GetValueText(); })
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Top)
				.Padding(0.f, 6.f, 8.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 3.f, 0.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(22.f)
						.Height(22.f)
						.CornerRadius(7.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Undo"))
						.OnClicked(this, &SCameraLensScrubBar::OnRevertClicked)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 3.f, 0.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(22.f)
						.Height(22.f)
						.CornerRadius(7.f)
						.Label(LOCTEXT("Minus", "-"))
						.OnClicked(this, &SCameraLensScrubBar::OnDecrementClicked)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 3.f, 0.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(22.f)
						.Height(22.f)
						.CornerRadius(7.f)
						.Label(LOCTEXT("Plus", "+"))
						.OnClicked(this, &SCameraLensScrubBar::OnIncrementClicked)
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(22.f)
						.Height(22.f)
						.CornerRadius(7.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
						.OnClicked(this, &SCameraLensScrubBar::OnCloseClicked)
					]
				]
			]
		]
	];
}

void SCameraLensScrubBar::SetState(TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	CloseField();
}

void SCameraLensScrubBar::ToggleField(EConsoleLensField Field)
{
	if (ActiveField == Field)
	{
		CloseField();
		return;
	}
	ActiveField = Field;
	RulerScrollOffsetPx = 0.f;
	OpenSnapshot = GetValue();
}

void SCameraLensScrubBar::CloseField()
{
	ActiveField = EConsoleLensField::None;
	OpenSnapshot.Reset();
	bDragging = false;
}

EVisibility SCameraLensScrubBar::GetBarVisibility() const
{
	return ActiveField == EConsoleLensField::None ? EVisibility::Collapsed : EVisibility::Visible;
}

FReply SCameraLensScrubBar::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (ActiveField != EConsoleLensField::None && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = true;
		// The drag continues from the CURRENT value and from where the finger/mouse lands now. For a
		// touch, GetCursorDelta on the first move is measured from wherever the PREVIOUS touch ended
		// (the phone HUD's copy), which made the value jump on every new drag -- track it ourselves.
		LastDragScreenPos = MouseEvent.GetScreenSpacePosition();
		DragValue = GetValue();
		// See SCameraScrubStrip::OnMouseButtonDown's comment: without PreventThrottling, Slate's own
		// mouse-down handling suppresses the editor viewport's realtime rendering for the duration
		// of the drag, so the live value change wasn't visible until mouse-up.
		return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
	}
	return FReply::Unhandled();
}

FReply SCameraLensScrubBar::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SCameraLensScrubBar::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && HasMouseCapture())
	{
		const FVector2D ScreenPos = MouseEvent.GetScreenSpacePosition();
		const float DeltaPx = ScreenPos.X - LastDragScreenPos.X;
		LastDragScreenPos = ScreenPos;
		RulerScrollOffsetPx += DeltaPx;

		float Min, Max;
		GetRange(Min, Max);
		// Accumulated UNROUNDED: CommitValue rounds to the step (1 mm / 0.1), so adding each small move
		// to the rounded current value lost it whenever it was under half a step -- a slow drag never
		// moved, then a fast one jumped.
		DragValue += DeltaPx * ((Max - Min) / DragPxPerFullRange);
		DragValue = ActiveField == EConsoleLensField::Focus ? FMath::Max(DragValue, Min) : FMath::Clamp(DragValue, Min, Max);
		CommitValue(DragValue);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FText SCameraLensScrubBar::GetFieldLabel() const
{
	switch (ActiveField)
	{
	case EConsoleLensField::Focal: return LOCTEXT("FocalLabel", "FOCAL LENGTH");
	case EConsoleLensField::Stop:  return LOCTEXT("StopLabel", "APERTURE");
	case EConsoleLensField::Focus: return LOCTEXT("FocusLabel", "FOCUS DISTANCE");
	default:                       return FText::GetEmpty();
	}
}

FText SCameraLensScrubBar::GetValueText() const
{
	const float V = GetValue();
	switch (ActiveField)
	{
	case EConsoleLensField::Focal: return FText::FromString(FString::Printf(TEXT("%.0f mm"), V));
	case EConsoleLensField::Stop:  return FText::FromString(FString::Printf(TEXT("f/%.1f"), V));
	case EConsoleLensField::Focus: return FText::FromString(FString::Printf(TEXT("%.1f m"), V));
	default:                       return FText::GetEmpty();
	}
}

float SCameraLensScrubBar::GetValue() const
{
	if (!State.IsValid())
	{
		return 0.f;
	}
	switch (ActiveField)
	{
	case EConsoleLensField::Focal: return GetLensFocalLength(*State);
	case EConsoleLensField::Stop:  return GetLensAperture(*State);
	case EConsoleLensField::Focus: return GetLensFocusDistanceMetres(*State);
	default:                       return 0.f;
	}
}

void SCameraLensScrubBar::SetValue(float NewValue)
{
	if (!State.IsValid())
	{
		return;
	}
	switch (ActiveField)
	{
	case EConsoleLensField::Focal: SetLensFocalLength(*State, NewValue); break;
	case EConsoleLensField::Stop:  SetLensAperture(*State, NewValue); break;
	case EConsoleLensField::Focus: SetLensFocusDistanceMetres(*State, NewValue); break;
	default: break;
	}
}

void SCameraLensScrubBar::GetRange(float& OutMin, float& OutMax) const
{
	OutMin = 0.f;
	OutMax = 1.f;
	if (!State.IsValid())
	{
		return;
	}
	switch (ActiveField)
	{
	case EConsoleLensField::Focal: GetLensFocalRange(*State, OutMin, OutMax); break;
	case EConsoleLensField::Stop:  GetLensApertureRange(*State, OutMin, OutMax); break;
	case EConsoleLensField::Focus: OutMin = TheatreLensFocusMinMetres; OutMax = TheatreLensFocusMaxMetres; break;
	default: break;
	}
}

float SCameraLensScrubBar::GetStepSize() const
{
	return (ActiveField == EConsoleLensField::Focal) ? 1.f : 0.1f;
}

float SCameraLensScrubBar::GetStepperMultiplier() const
{
	return (ActiveField == EConsoleLensField::Focus) ? 5.f : 1.f;
}

void SCameraLensScrubBar::CommitValue(float NewValue)
{
	float Min, Max;
	GetRange(Min, Max);

	if (ActiveField == EConsoleLensField::Focus)
	{
		// Per explicit user request: Focus Distance has no real-world upper limit (a lens can rack
		// focus out to any distance, unlike Focal/Aperture which ARE hard-bounded by the lens's own
		// LensSettings). TheatreLensFocusMaxMetres only sizes the ruler's drag sensitivity
		// (DragPxPerFullRange in GetRange) from here on, not a ceiling on the committed value -- only
		// the lower bound (can't focus at or behind the camera) still applies.
		NewValue = FMath::Max(NewValue, Min);
	}
	else
	{
		NewValue = FMath::Clamp(NewValue, Min, Max);
	}

	const float Step = GetStepSize();
	NewValue = (Step < 1.f) ? (FMath::RoundToFloat(NewValue * 10.f) / 10.f) : FMath::RoundToFloat(NewValue);

	SetValue(NewValue);
}

FReply SCameraLensScrubBar::OnDecrementClicked()
{
	CommitValue(GetValue() - GetStepSize() * GetStepperMultiplier());
	return FReply::Handled();
}

FReply SCameraLensScrubBar::OnIncrementClicked()
{
	CommitValue(GetValue() + GetStepSize() * GetStepperMultiplier());
	return FReply::Handled();
}

FReply SCameraLensScrubBar::OnRevertClicked()
{
	if (OpenSnapshot.IsSet())
	{
		CommitValue(OpenSnapshot.GetValue());
	}
	return FReply::Handled();
}

FReply SCameraLensScrubBar::OnCloseClicked()
{
	CloseField();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
