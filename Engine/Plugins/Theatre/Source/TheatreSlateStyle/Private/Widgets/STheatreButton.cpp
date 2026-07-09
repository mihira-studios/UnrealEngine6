// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreButton.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"

void STheatreButton::Construct(const FArguments& InArgs)
{
	Icon = InArgs._Icon;
	Label = InArgs._Label;
	CornerRadius = InArgs._CornerRadius;
	bFlat = InArgs._bFlat;
	bIsToggled = InArgs._bIsToggled;
	DefaultBtnColor = InArgs._DefaultBtnColor;
	ToggledColor = InArgs._ToggledColor;
	OnClickedDelegate = InArgs._OnClicked;
	OnToggledDelegate = InArgs._OnToggled;

	NormalStyle = bFlat
		? FTheatreAppStyle::MakeFlatButtonStyle(DefaultBtnColor, CornerRadius)
		: FTheatreAppStyle::MakeRoundedButtonStyle(DefaultBtnColor, CornerRadius);

	ToggledStyle = FTheatreAppStyle::MakeRoundedButtonStyle(ToggledColor, CornerRadius);
	ToggledStyle.Disabled = FTheatreAppStyle::MakeRoundedBrush(FTheatreAppStyle::Disabled(ToggledColor), CornerRadius);

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (Icon)
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(4.f, 0.f))
		[
			SNew(SImage)
			.Image(Icon)
			.ColorAndOpacity(this, &STheatreButton::GetForegroundColor)
		];
	}

	if (!Label.IsEmpty())
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(4.f, 0.f))
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
		];
	}

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(InArgs._Width)
		.HeightOverride(InArgs._Height)
		[
			SAssignNew(Button, SButton)
			.ButtonStyle(bIsToggled ? &ToggledStyle : &NormalStyle)
			.ContentPadding(FMargin(0.f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.OnClicked(this, &STheatreButton::HandleClicked)
			[
				Content
			]
		]
	];
}

FReply STheatreButton::HandleClicked()
{
	if (OnToggledDelegate.IsBound())
	{
		bIsToggled = !bIsToggled;
		if (Button.IsValid())
		{
			Button->SetButtonStyle(bIsToggled ? &ToggledStyle : &NormalStyle);
		}
		OnToggledDelegate.Execute(bIsToggled);
	}

	if (OnClickedDelegate.IsBound())
	{
		return OnClickedDelegate.Execute();
	}

	return FReply::Handled();
}

FSlateColor STheatreButton::GetForegroundColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
}
