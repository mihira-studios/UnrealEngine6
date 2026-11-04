// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraScrubStrip.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraScrubStrip"

void SCameraScrubStrip::Construct(const FArguments& InArgs)
{
	Label = InArgs._Label;
	AxisTag = InArgs._AxisTag;
	Suffix = InArgs._Suffix;
	MinValue = InArgs._MinValue;
	MaxValue = InArgs._MaxValue;
	StepSize = InArgs._StepSize;
	StepperMultiplier = InArgs._StepperMultiplier;
	Value = InArgs._Value;
	OnValueChanged = InArgs._OnValueChanged;

	static const FSlateBrush ValueBoxBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor(1.f, 1.f, 1.f, 0.06f), 8.f);

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f)
		[
			SNew(STextBlock)
			.Text(AxisTag)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.MinDesiredWidth(70.f)
			.Cursor(EMouseCursor::ResizeLeftRight)
			[
				SNew(SBorder)
				.BorderImage(&ValueBoxBrush)
				.Padding(FMargin(8.f, 5.f))
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return GetFormattedValue(); })
					.Justification(ETextJustify::Right)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(26.f)
			.Height(26.f)
			.CornerRadius(8.f)
			.Label(LOCTEXT("Minus", "-"))
			.OnClicked(this, &SCameraScrubStrip::OnDecrementClicked)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f, 0.f, 0.f)
		[
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(26.f)
			.Height(26.f)
			.CornerRadius(8.f)
			.Label(LOCTEXT("Plus", "+"))
			.OnClicked(this, &SCameraScrubStrip::OnIncrementClicked)
		]
	];
}

FReply SCameraScrubStrip::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = true;
		DragValue = Value.Get(0.f);
		// Without PreventThrottling, Slate's OWN mouse-down handling (SlateApplication.cpp) enters
		// its global "responsive mode" for the duration of the button press, which gates the
		// editor viewport's realtime rendering off (see EditorViewportClient.cpp's
		// SetRealtimeUpdate(...&& FSlateThrottleManager::IsAllowingExpensiveTasks())) -- so the
		// live camera value WAS being written every OnMouseMove, but the viewport simply didn't
		// repaint to show it until the button was released. This is the sanctioned per-reply
		// opt-out (see FReply::PreventThrottling's own doc comment) for exactly this "interactive
		// action that needs a live viewport" case.
		return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
	}
	return FReply::Unhandled();
}

FReply SCameraScrubStrip::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SCameraScrubStrip::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && HasMouseCapture())
	{
		const float Range = MaxValue.Get(1.f) - MinValue.Get(0.f);
		// 640px of drag for the full [Min,Max] span (was 320) -- less sensitive, more controllable.
		const float DeltaValue = MouseEvent.GetCursorDelta().X * (Range / 640.f);
		DragValue = FMath::Clamp(DragValue + DeltaValue, MinValue.Get(0.f), MaxValue.Get(1.f));
		CommitValue(DragValue);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

float SCameraScrubStrip::RoundToStep(float InValue) const
{
	// Matches the design spec exactly: step < 1 rounds to 1 decimal, everything else to an integer.
	if (StepSize < 1.f)
	{
		return FMath::RoundToFloat(InValue * 10.f) / 10.f;
	}
	return FMath::RoundToFloat(InValue);
}

void SCameraScrubStrip::CommitValue(float NewValue)
{
	NewValue = RoundToStep(FMath::Clamp(NewValue, MinValue.Get(0.f), MaxValue.Get(1.f)));
	OnValueChanged.ExecuteIfBound(NewValue);
}

FReply SCameraScrubStrip::OnDecrementClicked()
{
	CommitValue(Value.Get(0.f) - StepSize * StepperMultiplier);
	return FReply::Handled();
}

FReply SCameraScrubStrip::OnIncrementClicked()
{
	CommitValue(Value.Get(0.f) + StepSize * StepperMultiplier);
	return FReply::Handled();
}

FText SCameraScrubStrip::GetFormattedValue() const
{
	const float V = Value.Get(0.f);
	const FString Formatted = StepSize < 1.f ? FString::Printf(TEXT("%.1f"), V) : FString::Printf(TEXT("%d"), FMath::RoundToInt(V));
	return FText::FromString(Formatted + Suffix.ToString());
}

#undef LOCTEXT_NAMESPACE
