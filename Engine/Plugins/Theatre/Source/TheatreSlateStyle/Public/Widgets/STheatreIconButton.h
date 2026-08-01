// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Styling/SlateColor.h"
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
		, _ButtonStyle(nullptr)
		, _bFlat(false)
		, _CornerRadius(20.f)
		, _DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		, _IconColor(FSlateColor(FLinearColor::White))
		, _IconSize(0.f)
		, _IsFocusable(true)
		, _ContentPadding(FMargin(12.f, 4.f))
		{
		}
		/** Fixed width in Slate units; <= 0 auto-sizes to content (icon/label) plus ContentPadding. */
		SLATE_ARGUMENT(float, Width)
		/** Fixed height in Slate units; <= 0 auto-sizes to content (icon/label) plus ContentPadding. */
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FText, Label)
		/** Icon brush - attribute so callers can drive a state-dependent icon (e.g. visibility toggle). */
		SLATE_ATTRIBUTE(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(const FButtonStyle*, ButtonStyle)
		SLATE_ARGUMENT(bool, bFlat)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultBtnColor)
		/**
		 * Tint applied to the icon. Defaults to white (icon's native monochrome fill).
		 *
		 * An ATTRIBUTE, not an argument, so a caller can bind it to state - e.g. the viewport toolbar
		 * drives it to white while a button is active, because the default TextPrimary tint has too
		 * little contrast against the accent pill shown behind a selected button. Plain values still
		 * bind, so existing callers are unaffected.
		 */
		SLATE_ATTRIBUTE(FSlateColor, IconColor)
		/** Explicit icon square size; 0 = derive from Height (Height * 0.75). */
		SLATE_ARGUMENT(float, IconSize)
		/**
		 * Passthrough to the inner SButton's IsFocusable. Defaults to true (SButton's own default),
		 * so every existing caller is unchanged. Set false for buttons that must NOT grab Slate
		 * keyboard focus on click - e.g. the viewport overlay controls, which would otherwise steal
		 * focus from the viewport and kill its F / P / gizmo shortcuts.
		 */
		SLATE_ARGUMENT(bool, IsFocusable)
		/** Space around the content on whichever axis is auto-sizing (Width and/or Height <= 0). Has no effect on a fixed axis. */
		SLATE_ARGUMENT(FMargin, ContentPadding)
		SLATE_EVENT(FOnClicked, OnClicked)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

private:
	FButtonStyle ComputedButtonStyle;
};
