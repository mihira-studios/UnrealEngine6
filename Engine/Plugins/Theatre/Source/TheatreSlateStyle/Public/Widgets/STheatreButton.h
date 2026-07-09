// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

DECLARE_DELEGATE_OneParam(FOnToggled, bool)

class THEATRESLATESTYLE_API STheatreButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreButton)
		: _Icon(nullptr)
		, _Width(120.f)
		, _Height(30.f)
		, _CornerRadius(5.f)
		, _bFlat(false)
		, _bIsToggled(false)
		, _DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		, _ToggledColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
		{}
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(FText, Label)
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(bool, bFlat)
		SLATE_ARGUMENT(bool, bIsToggled)
		SLATE_ARGUMENT(FLinearColor, DefaultBtnColor)
		SLATE_ARGUMENT(FLinearColor, ToggledColor)
		SLATE_EVENT(FOnClicked, OnClicked)
		SLATE_EVENT(FOnToggled, OnToggled)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply HandleClicked();
	FSlateColor GetForegroundColor() const;

	const FSlateBrush* Icon = nullptr;
	FText Label;
	float CornerRadius = 5.f;
	bool bFlat = false;
	bool bIsToggled = false;
	FLinearColor DefaultBtnColor;
	FLinearColor ToggledColor;

	TSharedPtr<SButton> Button;
	FButtonStyle NormalStyle;
	FButtonStyle ToggledStyle;

	FOnClicked OnClickedDelegate;
	FOnToggled OnToggledDelegate;
};
