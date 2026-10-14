// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/TheatreAgentChatLook.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace TheatreAgentChatLook
{
	FLinearColor   Col(const FName& Token)  { return FTheatreAppStyle::Get().GetColor(Token); }
	FSlateFontInfo Font(const FName& Token) { return FTheatreAppStyle::Get().GetFontStyle(Token); }

	FLinearColor Surface() { return Col("Theatre.Colours.ToastBackground"); }
	FLinearColor Accent()  { return Col("Theatre.Colours.Accent"); }

	FSlateColor TextPrimary()   { return FSlateColor(Col("Theatre.Colours.TextPrimary")); }
	FSlateColor TextSecondary() { return FSlateColor(Col("Theatre.Colours.TextSecondary")); }
	FSlateColor TextMuted()     { return FSlateColor(Col("Theatre.Colours.TextMuted")); }

	FSlateBrush MakeInputBrush()
	{
		return FTheatreAppStyle::MakeRoundedBrush(Col("Theatre.Colours.InputDefault"), 16.f);
	}

	FButtonStyle MakeActionButtonStyle()
	{
		FButtonStyle Style = FTheatreAppStyle::MakeRoundedButtonStyle(Col("Theatre.Colours.ButtonDefault"), 20.f);
		Style.SetNormalPadding(FMargin(18.f, 8.f)).SetPressedPadding(FMargin(18.f, 8.f));
		return Style;
	}

	FLinearColor IconBadgeFill()
	{
		return FTheatreAppStyle::Blend(Surface(), Accent(), 0.28f);
	}

	FSlateBrush MakeBubbleBrush()
	{
		return FTheatreAppStyle::MakeRoundedBrush(Col("Theatre.Colours.ButtonDefault"), FTheatreAppStyle::ToastBackgroundRadius);
	}

	FSlateBrush MakeAgentIconPlateBrush()
	{
		return FTheatreAppStyle::MakeRoundedBrush(FTheatreAppStyle::Blend(Surface(), Accent(), 0.28f), BubbleIconRadius);
	}

	FSlateBrush MakeUserIconPlateBrush()
	{
		return FTheatreAppStyle::MakeRoundedBrush(Col("Theatre.Colours.InputDefault"), BubbleIconRadius);
	}

	TSharedRef<SWidget> MakeBubbleText(const FString& Text)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(Font("Theatre.Font.Body"))
			.ColorAndOpacity(TextPrimary())
			.WrapTextAt(BubbleMaxTextWidth);
	}

	TSharedRef<SWidget> MakeBubbleRow(bool bIsUser, const FSlateBrush* BubbleBrush, const FSlateBrush* PlateBrush,
		const TSharedRef<SWidget>& Content)
	{
		const TSharedRef<SWidget> Bubble =
			SNew(SBorder)
			.BorderImage(BubbleBrush)
			.Padding(BubblePadding)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Top)
				.Padding(FMargin(0.f, 0.f, BubbleIconGap, 0.f))
				[
					SNew(SBox)
					.WidthOverride(BubbleIconSize)
					.HeightOverride(BubbleIconSize)
					[
						SNew(SBorder)
						.BorderImage(PlateBrush)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
							.Image(FTheatreAppStyle::Get().GetBrush(
								bIsUser ? "Theatre.Icons.Person" : "Theatre.Icons.Sparkles"))
							.DesiredSizeOverride(FVector2D(BubbleIconGlyph, BubbleIconGlyph))
							.ColorAndOpacity(bIsUser
								? TextSecondary()
								: FSlateColor(Accent()))
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					Content
				]
			];

		// A bubble hugs its content, so the row is what places it: the FillWidth spacer goes on whichever side should
		// collapse - leading for the user (pushing the bubble right), trailing for the agent.
		const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		if (bIsUser)
		{
			Row->AddSlot().FillWidth(1.f);
		}
		Row->AddSlot().AutoWidth()[ Bubble ];
		if (!bIsUser)
		{
			Row->AddSlot().FillWidth(1.f);
		}
		return Row;
	}

	TSharedRef<SWidget> MakeActivityLine(const FString& Text)
	{
		return SNew(SBox)
			// Indented to the bubbles' text column, so the activity reads as belonging under them.
			.Padding(FMargin(BubbleIconSize + BubbleIconGap, 2.f, 0.f, 2.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Text))
				.Font(Font("Theatre.Font.BodyItalic"))
				.ColorAndOpacity(TextMuted())
				.WrapTextAt(BubbleMaxTextWidth)
			];
	}
}
