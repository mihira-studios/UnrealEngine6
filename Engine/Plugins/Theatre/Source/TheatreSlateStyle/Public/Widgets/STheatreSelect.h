// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

DECLARE_DELEGATE_OneParam(FOnSingleSelectionChanged, const FString&)
DECLARE_DELEGATE_OneParam(FOnMultiSelectionChanged, const TArray<FString>&)

class THEATRESLATESTYLE_API STheatreSelect : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreSelect)
		: _Width(200.f)
		, _Height(32.f)
		, _CornerRadius(8.0f)
		, _DefaultColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"))
		, _bMultiSelect(false)
		{}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultColor)
		SLATE_ARGUMENT(TArray<FString>, Options)
		SLATE_ARGUMENT(bool, bMultiSelect)
		SLATE_ARGUMENT(FText, PlaceholderText)
		SLATE_EVENT(FOnSingleSelectionChanged, OnSingleSelectionChanged)
		SLATE_EVENT(FOnMultiSelectionChanged, OnMultiSelectionChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void SetOptions(TArray<FString> NewOptions);
	void ClearSelection();

private:
	TSharedRef<SWidget> MakeMenuContent();
	FText GetButtonLabel() const;
	FReply HandleButtonClicked();
	void HandleSingleOptionClicked(const FString& Option);
	void HandleMultiOptionToggled(const FString& Option, ECheckBoxState NewState);

	TArray<FString> Options;
	bool bMultiSelect = false;
	FText PlaceholderText;
	float StoredWidth = 200.f;

	FString SingleSelction;
	TArray<FString> MultiSelection;

	TSharedPtr<SMenuAnchor> MenuAnchor;
	FButtonStyle ComputedButtonStyle;

	FOnSingleSelectionChanged OnSingleSelectionChanged;
	FOnMultiSelectionChanged OnMultiSelectionChanged;
};
