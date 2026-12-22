// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreDetailTooltip.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreDetailTooltipPrivate
{
	/**
	 * Width the heading wraps at. Without it a long name makes the tooltip as wide as the name is, which for the very
	 * names a tooltip exists to reveal is the worst case.
	 */
	constexpr float HeadingWrapAt = 260.f;

	/** Gutter between a row's label column and its value column. */
	constexpr float ColumnGap = 14.f;

	constexpr float RowGap = 2.f;
	constexpr float HeadingGap = 6.f;
}

void STheatreDetailTooltip::Construct(const FArguments& InArgs)
{
	using namespace TheatreDetailTooltipPrivate;

	bHasHeadingOrRows = !InArgs._Heading.IsEmpty() || InArgs._Rows.Num() > 0;
	TextAttribute = InArgs._Text;

	TSharedRef<SGridPanel> RowGrid = SNew(SGridPanel);

	// Grid rather than a stack of horizontal boxes so the value column lines up across rows instead of sitting at a
	// different offset per row depending on its label's width.
	int32 RowIndex = 0;
	for (const FTheatreTooltipRow& Row : InArgs._Rows)
	{
		RowGrid->AddSlot(0, RowIndex)
			.Padding(0.f, 0.f, ColumnGap, RowGap)
			[
				SNew(STextBlock)
				.Text(Row.Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			];

		RowGrid->AddSlot(1, RowIndex)
			.Padding(0.f, 0.f, 0.f, RowGap)
			[
				SNew(STextBlock)
				.Text(Row.Value)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			];

		++RowIndex;
	}

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

	if (!InArgs._Heading.IsEmpty())
	{
		Body->AddSlot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, HeadingGap)
			[
				SNew(STextBlock)
				.Text(InArgs._Heading)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				// No OverflowPolicy: the heading is shown whole.
				.WrapTextAt(HeadingWrapAt)
			];
	}

	if (TextAttribute.IsBound() || !TextAttribute.Get().IsEmpty())
	{
		Body->AddSlot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, InArgs._Rows.Num() > 0 ? HeadingGap : 0.f)
			[
				SNew(STextBlock)
				.Text(TextAttribute)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				.WrapTextAt(HeadingWrapAt)
			];
	}

	if (InArgs._Rows.Num() > 0)
	{
		Body->AddSlot()
			.AutoHeight()
			[
				RowGrid
			];
	}

	// Theatre.Toast.Background is the plugin's floating-overlay card tone (and carries its own corner radius), which
	// is exactly what a tooltip is - hover chrome and the toast share one surface.
	SToolTip::Construct(SToolTip::FArguments()
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
		.TextMargin(FMargin(12.f, 10.f))
		[
			Body
		]);
}

TSharedPtr<IToolTip> STheatreDetailTooltip::MakeText(const TAttribute<FText>& Text)
{
	const TSharedRef<STheatreDetailTooltip> ToolTip = SNew(STheatreDetailTooltip).Text(Text);
	return ToolTip;
}

bool STheatreDetailTooltip::IsEmpty() const
{
	return !bHasHeadingOrRows && TextAttribute.Get().IsEmpty();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
