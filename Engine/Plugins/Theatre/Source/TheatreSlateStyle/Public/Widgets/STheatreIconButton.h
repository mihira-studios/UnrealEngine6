// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

/**
 *
 */
class THEATRESLATESTYLE_API STheatreIconButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreIconButton)
		: _Width(80.f)
		, _Height(40.f)
		, _Label(FText::GetEmpty())
		, _Icon(nullptr)
		, _ButtonStyle(nullptr)
		, _bFlat(false)
		, _CornerRadius(20.f)
		, _DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		, _IsFocusable(true)
		{
		}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FText, Label)
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(const FButtonStyle*, ButtonStyle)
		SLATE_ARGUMENT(bool, bFlat)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultBtnColor)
		/**
		 * Passthrough to the inner SButton's IsFocusable. Defaults to true (SButton's own default),
		 * so every existing caller is unchanged. Set false for buttons that must NOT grab Slate
		 * keyboard focus on click - e.g. the viewport overlay controls, which would otherwise steal
		 * focus from the viewport and kill its F / P / gizmo shortcuts.
		 */
		SLATE_ARGUMENT(bool, IsFocusable)
		SLATE_EVENT(FOnClicked, OnClicked)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

private:
	FButtonStyle ComputedButtonStyle;
};
