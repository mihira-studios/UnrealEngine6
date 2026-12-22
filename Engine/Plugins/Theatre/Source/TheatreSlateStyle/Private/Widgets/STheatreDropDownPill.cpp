// Copyright 2026 Mihira Visual Labs

#include "Widgets/STheatreDropDownPill.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

#define LOCTEXT_NAMESPACE "STheatreDropDownPill"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

TSharedRef<SWidget> STheatreDropDownPill::MakeChevron(const FSlateColor& Colour, float Size, float AngleDegrees)
{
	return SNew(SBox)
		.WidthOverride(Size)
		.HeightOverride(Size)
		.RenderTransform(FSlateRenderTransform(FQuat2D(FMath::DegreesToRadians(AngleDegrees))))
		.RenderTransformPivot(FVector2D(0.5f, 0.5f))
		[
			SNew(SImage)
			.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
			.ColorAndOpacity(Colour)
		];
}

void STheatreDropDownPill::Construct(const FArguments& InArgs)
{
	Items = InArgs._Items;
	MenuMinWidth = InArgs._MenuMinWidth;

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	PillBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor(InArgs._bPrimary ? "Theatre.Colours.Accent" : "Theatre.Colours.ButtonDefault"), InArgs._CornerRadius);
	FlatStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), InArgs._CornerRadius);

	const bool bLarge = InArgs._bLarge;
	const FSlateColor Tint(Style.GetColor(InArgs._bEnabled ? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted"));

	ChildSlot
	[
		SAssignNew(MenuAnchor, SMenuAnchor)
		.Placement(InArgs._Placement)
		.ShowMenuBackground(false)
		.Method(EPopupMethod::UseCurrentWindow)
		.OnGetMenuContent(this, &STheatreDropDownPill::MakeMenuContent)
		[
			SNew(SBorder)
			.BorderImage(&PillBrush)
			.Padding(FMargin(0.f))
			[
				SNew(SButton)
				.ButtonStyle(&FlatStyle)
				.ContentPadding(bLarge ? FMargin(14.f, 5.f) : FMargin(10.f, 3.f))
				.IsFocusable(false)
				.IsEnabled(InArgs._bEnabled)
				.OnClicked(this, &STheatreDropDownPill::HandleClicked)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(InArgs._Label)
						.Font(Style.GetFontStyle(bLarge ? "Theatre.Font.Label" : "Theatre.Font.Small"))
						.ColorAndOpacity(Tint)
					]
					// The chevron: STheatreDropDown's slot (right, after a 4 px gap), the shared icon tinted like the label.
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(4.f, 0.f, 0.f, 0.f))
					[
						MakeChevron(Tint, ChevronSizeFor(bLarge))
					]
				]
			]
		]
	];
}

FReply STheatreDropDownPill::HandleClicked()
{
	if (MenuAnchor.IsValid())
	{
		MenuAnchor->SetIsOpen(!MenuAnchor->IsOpen());
	}
	return FReply::Handled();
}

TSharedRef<SWidget> STheatreDropDownPill::MakeMenuContent()
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	// Rows hold only a weak anchor and their own action: an action may rebuild (destroy) the pill that opened it.
	const TWeakPtr<SMenuAnchor> WeakAnchor = MenuAnchor;
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (const FTheatreDropDownPillItem& Item : Items)
	{
		const FText RowLabel = Item.bChecked ? FText::Format(LOCTEXT("MenuChecked", "* {0}"), Item.Label) : Item.Label;
		List->AddSlot().AutoHeight()
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(8.f, 5.f))
			.IsFocusable(false)
			.IsEnabled(Item.bEnabled)
			.ToolTipText(Item.Tooltip)
			.OnClicked_Lambda([Action = Item.Action, WeakAnchor]()
			{
				if (const TSharedPtr<SMenuAnchor> Anchor = WeakAnchor.Pin())
				{
					Anchor->SetIsOpen(false);
				}
				if (Action)
				{
					Action();
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(RowLabel)
				.Font(Style.GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(Style.GetColor(Item.bEnabled ? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted")))
			]
		];
	}
	return SNew(SBox)
		.Padding(FMargin(0.f, 0.f, 0.f, 8.f))
		[
			SNew(SBorder)
			.BorderImage(Style.GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(6.f))
			[
				SNew(SBox)
				.MinDesiredWidth(MenuMinWidth)
				[
					List
				]
			]
		];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE
