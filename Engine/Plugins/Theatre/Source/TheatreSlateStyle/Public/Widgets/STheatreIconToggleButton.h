// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

DECLARE_DELEGATE_OneParam(FOnTheatreToggled, bool /* bIsToggled */)

/**
 *
 */
class THEATRESLATESTYLE_API STheatreIconToggleButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreIconToggleButton)
		: _Width(80.f)
		, _Height(40.f)
		, _Label(FText::GetEmpty())
		, _Icon(nullptr)
		, _bFlat(false)
		, _CornerRadius(20.f)
		, _DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		, _ToggledColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
		, _bIsToggled(false)
		{
		}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FText, Label)
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(bool, bFlat)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultBtnColor)
		SLATE_ARGUMENT(FLinearColor, ToggledColor)
		SLATE_ARGUMENT(bool, bIsToggled)
		SLATE_EVENT(FOnTheatreToggled, OnToggled)

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	bool IsToggled() const { return bToggled; }

private:
	FReply HandleClicked();
	const FButtonStyle* GetCurrentStyle() const;

	FButtonStyle OffStyle;
	FButtonStyle OnStyle;
	bool bToggled = false;
	FOnTheatreToggled OnToggled;

	TSharedPtr<SButton> ButtonRef;
};
