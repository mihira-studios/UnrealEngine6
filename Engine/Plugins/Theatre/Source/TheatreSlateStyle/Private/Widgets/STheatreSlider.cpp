// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreSlider.h"

#include "Widgets/STheatreNumericBox.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Notifications/SProgressBar.h"

void STheatreSlider::Construct(const FArguments& InArgs)
{
	Value = InArgs._Value;
	OnValueChanged = InArgs._OnValueChanged;
	MinValue = InArgs._MinValue;
	MaxValue = InArgs._MaxValue;
	SliderColor = InArgs._InSliderColor;

	// Required for Tick() (the live MinValue/MaxValue push onto InnerSlider, see Tick() below) to run.
	SetCanTick(true);

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(InArgs._Width)
		[
			SNew(SVerticalBox)
			// Label + live editable value -- mirrors the reference artifact's Sld row (label left,
			// value right), except the value is a real STheatreNumericBox<float> instead of static
			// text, so typing an exact number is still possible.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(InArgs._Label)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STheatreNumericBox<float>)
					.Width(InArgs._ValueBoxWidth)
					.Height(24.f)
					.Value_Lambda([this]() { return TOptional<float>(Value.Get()); })
					.MinValue_Lambda([this]() { return TOptional<float>(MinValue.Get(0.f)); })
					.MaxValue_Lambda([this]() { return TOptional<float>(MaxValue.Get(1.f)); })
					.OnValueChanged_Lambda([this](float NewValue) { OnValueChanged.ExecuteIfBound(NewValue); })
				]
			]
			// Track + fill + thumb. See the class comment for why this is an SProgressBar (fill)
			// UNDER an SSlider (thumb/drag) rather than SSlider alone.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(16.f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					.VAlign(VAlign_Center)
					[
						// Height pinned to the SSlider style's own BarThickness (4.f, set in
						// FTheatreAppStyle.cpp) so the fill lines up with where SSlider would have
						// centred its own (now-transparent) bar.
						SNew(SBox)
						.HeightOverride(4.f)
						[
							SNew(SProgressBar)
							.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FProgressBarStyle>("Theatre.Slider.Track"))
							.Percent_Lambda([this]() { return GetFillFraction(); })
							.FillColorAndOpacity(SliderColor)
						]
					]
					+ SOverlay::Slot()
					[
						SAssignNew(InnerSlider, SSlider)
						.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FSliderStyle>("Theatre.Slider"))
						.SliderHandleColor(SliderColor)
						// No indent: keeps the thumb's travel flush with the SProgressBar's fill edge
						// above (SSlider indents the track by one thumb-width on each side by
						// default, which would make the two disagree about where "100%" is). Known
						// cosmetic trade-off: the thumb can slightly overhang the two ends -- see
						// RUN-STATE for the runtime checkpoint.
						.IndentHandle(false)
						// Fully transparent: SSlider's own bar would otherwise double-draw a second,
						// flat-coloured track on top of the SProgressBar fill below.
						.SliderBarColor(FLinearColor(0.f, 0.f, 0.f, 0.f))
						// Construction-time snapshot only -- SSlider's MinValue/MaxValue are plain
						// SLATE_ARGUMENT floats with no live-attribute binding. Tick() below is what
						// actually keeps these current every frame via SetMinAndMaxValues(); these two
						// values are just the widget's initial state before the first Tick runs.
						.MinValue(MinValue.Get(0.f))
						.MaxValue(MaxValue.Get(1.f))
						.StepSize(InArgs._StepSize)
						.Value_Lambda([this]() { return Value.Get(); })
						.OnValueChanged_Lambda([this](float NewValue) { OnValueChanged.ExecuteIfBound(NewValue); })
					]
				]
			]
		]
	];
}

TOptional<float> STheatreSlider::GetFillFraction() const
{
	const float Min = MinValue.Get(0.f);
	const float Max = MaxValue.Get(1.f);
	if (Max <= Min)
	{
		return TOptional<float>(0.f);
	}
	return TOptional<float>(FMath::Clamp((Value.Get() - Min) / (Max - Min), 0.f, 1.f));
}

void STheatreSlider::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (InnerSlider.IsValid())
	{
		const float Min = MinValue.Get(0.f);
		const float Max = MaxValue.Get(1.f);
		// Cheap: SetMinAndMaxValues is two float writes plus a Min<=Max clamp, not a rebuild -- calling
		// it unconditionally every frame (rather than diffing against the slider's own GetMinValue/
		// GetMaxValue first) keeps this simple and costs nothing measurable for a handful of visible
		// console sliders.
		InnerSlider->SetMinAndMaxValues(Min, Max);
	}
}
