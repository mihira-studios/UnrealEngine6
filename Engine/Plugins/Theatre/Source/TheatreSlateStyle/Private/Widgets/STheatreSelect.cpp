// Copyright Mihira Visual Labs Pvt Ltd


#include "Widgets/STheatreSelect.h"

#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreSelect::Construct(const FArguments& InArgs)
{
	Options = InArgs._Options;
	bMultiSelect = InArgs._bMultiSelect;
	PlaceholderText = InArgs._PlaceholderText;
	StoredWidth = InArgs._Width;
	OnSingleSelectionChanged = InArgs._OnSingleSelectionChanged;
	OnMultiSelectionChanged = InArgs._OnMultiSelectionChanged;

	ComputedButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(InArgs._DefaultColor, InArgs._CornerRadius);

	ChildSlot
	[
		SAssignNew(MenuAnchor, SMenuAnchor)
		.Placement(MenuPlacement_ComboBox)
		.OnGetMenuContent(this, &STheatreSelect::MakeMenuContent)
		[
			SNew(SBox)
			.WidthOverride(InArgs._Width)
			.HeightOverride(InArgs._Height)
			[
				SNew(SButton)
				.ButtonStyle(&ComputedButtonStyle)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Center)
				.OnClicked(this, &STheatreSelect::HandleButtonClicked)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					.Padding(10.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock)
						.Text(this, &STheatreSelect::GetButtonLabel)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					]
					// Down Arrow Chevron
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Chr(0x25BE)))  // down-arrow chevron
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
					]
				]
			]
		]
	];
}

void STheatreSelect::SetOptions(TArray<FString> NewOptions)
{
	Options = MoveTemp(NewOptions);
	SingleSelction = Options.Contains(SingleSelction) ? SingleSelction : TEXT("");
	MultiSelection.RemoveAll([this](const FString& S) {return !Options.Contains(S);});
}

void STheatreSelect::ClearSelection()
{
	SingleSelction = TEXT("");
	MultiSelection.Empty();
	OnMultiSelectionChanged.ExecuteIfBound(MultiSelection);
}

TSharedRef<SWidget> STheatreSelect::MakeMenuContent()
{
	TSharedRef<SVerticalBox> OptionList = SNew(SVerticalBox);

	if (!bMultiSelect)
	{
		// "None" - resets single selection
		OptionList->AddSlot().AutoHeight()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "Menu.Button")
			.HAlign(HAlign_Left)
			.OnClicked_Lambda([this]()
				{
					HandleSingleOptionClicked(TEXT(""));
					return FReply::Handled();
				})
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("None")))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
		];
	}

	for (const FString& Opt : Options)
	{
		if (bMultiSelect)
		{
			FString CapturedOpt = Opt;
			OptionList->AddSlot().AutoHeight()
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "Menu.Check")
				.Padding(FMargin(6.f, 4.f))
				.IsChecked_Lambda([this, CapturedOpt]()
					{
						return MultiSelection.Contains(CapturedOpt) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([this, CapturedOpt](ECheckBoxState NewState)
					{
						HandleMultiOptionToggled(CapturedOpt, NewState);
					})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Opt))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				]
			];
		}
		else
		{
			FString CapturedOpt = Opt;
			OptionList->AddSlot().AutoHeight()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "Menu.Button")
				.HAlign(HAlign_Left)
				.OnClicked_Lambda([this, CapturedOpt]()
				{
					HandleSingleOptionClicked(CapturedOpt);
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Opt))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				]
			];
		}
	}

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(4.f)
		[
			SNew(SBox)
			.MinDesiredWidth(StoredWidth)
			[
				SNew(SScrollBox)
				+SScrollBox::Slot()
				[ OptionList ]
			]
		];
}

FText STheatreSelect::GetButtonLabel() const
{
	if (bMultiSelect)
	{
		if (MultiSelection.Num() == 0) return PlaceholderText;
		if (MultiSelection.Num() == 1) return FText::FromString(MultiSelection[0]);
		return FText::Format(INVTEXT("{0} selected"), FText::AsNumber(MultiSelection.Num()));
	}

	return SingleSelction.IsEmpty() ? PlaceholderText : FText::FromString(SingleSelction);
}

FReply STheatreSelect::HandleButtonClicked()
{
	if (MenuAnchor.IsValid())
		MenuAnchor->SetIsOpen(!MenuAnchor->IsOpen());
	return FReply::Handled();
}

void STheatreSelect::HandleSingleOptionClicked(const FString& Option)
{
	SingleSelction = Option;
	if (MenuAnchor.IsValid())
		MenuAnchor->SetIsOpen(false);
	OnSingleSelectionChanged.ExecuteIfBound(SingleSelction);
}

void STheatreSelect::HandleMultiOptionToggled(const FString& Option, ECheckBoxState NewState)
{
	if (NewState == ECheckBoxState::Checked)
		MultiSelection.AddUnique(Option);
	else
		MultiSelection.Remove(Option);
	OnMultiSelectionChanged.ExecuteIfBound(MultiSelection);
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION