// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreHudBindingRow.h"

#include "FTheatreAppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

void STheatreHudBindingRow::Construct(const FArguments& InArgs)
{
	const bool bCompact = InArgs._bCompact;
	const FText PlaceholderText = InArgs._PlaceholderText;
	TAttribute<bool> bHeldAttr = InArgs._bHeld;
	TAttribute<FText> AssignedLabelAttr = InArgs._AssignedLabel;

	TAttribute<FText> DisplayLabel = TAttribute<FText>::CreateLambda(
		[AssignedLabelAttr, PlaceholderText]() -> FText
		{
			const FText Assigned = AssignedLabelAttr.Get(FText::GetEmpty());
			return Assigned.IsEmpty() ? PlaceholderText : Assigned;
		});

	TAttribute<FSlateColor> LabelColor = TAttribute<FSlateColor>::CreateLambda(
		[AssignedLabelAttr, bHeldAttr]() -> FSlateColor
		{
			if (bHeldAttr.Get(false))
			{
				// Held-state visual treatment: dim via Theatre.Colours.TextMuted. Slate's
				// FTextBlockStyle has no native strikethrough decoration -- chosen mechanism (see
				// the thin line-overlay below) is a manual full-row line, not a per-glyph strike;
				// disclosed in .crew/RUN-STATE-taskB.md per the task's "decide and disclose" note.
				return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"));
			}
			const bool bAssigned = !AssignedLabelAttr.Get(FText::GetEmpty()).IsEmpty();
			return FSlateColor(FTheatreAppStyle::Get().GetColor(
				bAssigned ? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted"));
		});

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STextBlock)
			.Text(InArgs._GlyphText)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(STextBlock)
				.Text(DisplayLabel)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(LabelColor)
			]
			// Held-state "strikethrough" mechanism: a thin line brush overlaid across the row,
			// vertically centered -- FTextBlockStyle has no native strikethrough decoration, and this
			// is simpler/more robust than measuring glyph run width to underline just the text.
			+ SOverlay::Slot()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.HeightOverride(1.f)
				.Visibility_Lambda([bHeldAttr]() { return bHeldAttr.Get(false) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				[
					SNew(SBox)
					.HeightOverride(1.f)
					.HAlign(HAlign_Fill)
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
					]
				]
			]
		]
	];

	// bCompact drops the HUD's separate "Held: ..." strip affordance -- this widget itself has no
	// such strip (it's built by the HUD overlay as a sibling, not by this row), so bCompact only
	// affects layout sizing elsewhere (callers size the row's container); nothing further to do
	// here beyond accepting the flag for future layout tuning.
	(void)bCompact;
}
