// Fill out your copyright notice in the Description page of Project Settings.


#include "STheatreNewStageDialog.h"

#include "Widgets/STheatreDropDown.h"
#include "Widgets/STheatreIconButton.h"
#include "FTheatreAppStyle.h"

#include "TheatreStatics.h"

#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/SWindow.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreNewStageDialog::Construct(const FArguments& InArgs)
{
	MasterFilePath = InArgs._MasterFilePath;
	ParentWindow = InArgs._ParentWindow;
	
	const TArray<FString> EnvCategories = InArgs._EnvOptions;
	const TArray<FString> CharCategories = InArgs._CharOptions;
	
	const FLinearColor LabelColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted");
	auto MakeLabel = [&](const FString& InText) -> TSharedRef<STextBlock>
		{
			return SNew(STextBlock)
				.Text(FText::FromString(InText))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(LabelColor));
		};

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(28.f)
		[
			SNew(SBox)
			.MinDesiredWidth(460.f)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,20.f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Create New Stage")))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,4.f)
				[ MakeLabel(TEXT("Master File")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,20.f)
				[
					SNew(SEditableText)
					.IsReadOnly(true)
					.Text(FText::FromString(MasterFilePath))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,18.f)
				[ SNew(SSeparator).Thickness(1.f) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,6.f)
				[ MakeLabel(TEXT("Environment")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,20.f)
				[
					SNew(STheatreDropDown)
					.Width(404.f)
					.Height(36.f)
					.CornerRadius(6.f)
					.Options(EnvCategories)
					.bMultiSelect(false)
					.PlaceholderText(FText::FromString("None"))
					.OnSingleSelectionChanged(this, &STheatreNewStageDialog::OnEnvironmentSelected)
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,6.f)
				[ MakeLabel(TEXT("Characters")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,30.f)
				[
					SAssignNew(CharacterDropDown, STheatreDropDown)
					.Width(404.f)
					.Height(36.f)
					.CornerRadius(6.f)
					.bMultiSelect(true)
					.PlaceholderText(FText::FromString("None"))
					.Options(CharCategories)
					.IsEnabled(this, &STheatreNewStageDialog::IsCharacterDropdownEnabled)
					.OnMultiSelectionChanged(this, &STheatreNewStageDialog::OnCharacterSelectionChanged)
				]
				+SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot().FillWidth(1.f)
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f,0.f,8.f,0.f)
					[
						SNew(STheatreIconButton)
						.Width(90.f)
						.Height(34.f)
						.Label(FText::FromString(TEXT("Cancel")))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
						.OnClicked(this, &STheatreNewStageDialog::OnCancelClicked)
					]
					+SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.Width(120.f)
						.Height(34.f)
						.Label(FText::FromString(TEXT("Create Stage")))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
						.OnClicked(this, &STheatreNewStageDialog::OnCreateClicked)
					]
				]
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

FReply STheatreNewStageDialog::OnCreateClicked()
{
	bConfirmed = true;
	if (TSharedPtr<SWindow> Window = ParentWindow.Pin())
		Window->RequestDestroyWindow();
	return FReply::Handled();
}

FReply STheatreNewStageDialog::OnCancelClicked()
{
	if (TSharedPtr<SWindow> Window = ParentWindow.Pin())
		Window->RequestDestroyWindow();
	return FReply::Handled();
}

void STheatreNewStageDialog::OnEnvironmentSelected(const FString& Env)
{
	SelectedEnvironment = Env;
	if (CharacterDropDown.IsValid())
		CharacterDropDown->ClearSelection();
	SelectedCharacters.Empty();
}

void STheatreNewStageDialog::OnCharacterSelectionChanged(const TArray<FString>& Selection)
{
	SelectedCharacters = Selection;
}

bool STheatreNewStageDialog::IsCharacterDropdownEnabled() const
{
	return !SelectedEnvironment.IsEmpty();
}
