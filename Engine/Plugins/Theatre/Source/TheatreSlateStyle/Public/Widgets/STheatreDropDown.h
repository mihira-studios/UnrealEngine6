// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

DECLARE_DELEGATE_OneParam(FOnTheatreOptionSelected, const FString& /* SelectedOption */)
DECLARE_DELEGATE_OneParam(FOnTheatreMultiSelectionChanged, const TArray<FString>& /* SelectedOptions */)

/**
 * Customizable rounded drop down, styled to match STheatreIconButton.
 * Supports single and multi select modes.
 *
 * Single-Select: selecting an option closes the pop-up; "None" resets to empty.
 * Multi-Select: pop-up stays open; options show check marks; selections accumulate.
 */
class THEATRESLATESTYLE_API STheatreDropDown : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreDropDown)
		: _Width(200.f)
		, _Height(40.f)
		, _CornerRadius(8.f)
		, _DefaultColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"))
		, _PlaceholderText(INVTEXT("None"))
		, _bMultiSelect(false)
		{
		}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultColor)
		SLATE_ARGUMENT(FText, PlaceholderText)
		SLATE_ARGUMENT(TArray<FString>, Options)
		SLATE_ARGUMENT(bool, bMultiSelect)
		SLATE_EVENT(FOnTheatreOptionSelected, OnSingleSelectionChanged)
		SLATE_EVENT(FOnTheatreMultiSelectionChanged, OnMultiSelectionChanged)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	/* Replace the full option list; prunes any selectios that are no longer valid */
	void SetOptions(TArray<FString> NewOptions);

	void ClearSelection();

	const FString& GetSingleSelection() const { return SingleSelction; }
	const TArray<FString>& GetMultiSelection() const { return MultiSelection; }

private:
	TSharedRef<SWidget> MakeMenuContent();
	FText GetButtonLabel() const;
	FReply HandleButtonClicked();
	void HandleSingleOptionClicked(const FString& Option);
	void HandleMultiOptionToggled(const FString& Option, ECheckBoxState NewState);

	TArray<FString> Options;
	FString SingleSelction;
	TArray<FString> MultiSelection;
	bool bMultiSelect = false;
	float StoredWidth = 200.f;
	FText PlaceholderText;

	FButtonStyle ComputedButtonStyle;
	TSharedPtr<SMenuAnchor> MenuAnchor;

	FOnTheatreOptionSelected OnSingleSelectionChanged;
	FOnTheatreMultiSelectionChanged OnMultiSelectionChanged;
};
