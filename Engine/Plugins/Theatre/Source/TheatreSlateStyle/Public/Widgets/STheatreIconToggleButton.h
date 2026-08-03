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
		, _ContentPadding(FMargin(12.f, 4.f))
		{
		}
		/** Fixed width in Slate units; <= 0 auto-sizes to content (icon/label) plus ContentPadding. */
		SLATE_ARGUMENT(float, Width)
		/** Fixed height in Slate units; <= 0 auto-sizes to content (icon/label) plus ContentPadding. */
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FText, Label)
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(bool, bFlat)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultBtnColor)
		SLATE_ARGUMENT(FLinearColor, ToggledColor)
		SLATE_ARGUMENT(bool, bIsToggled)
		/** Space around the content on whichever axis is auto-sizing (Width and/or Height <= 0). Has no effect on a fixed axis. */
		SLATE_ARGUMENT(FMargin, ContentPadding)
		SLATE_EVENT(FOnTheatreToggled, OnToggled)

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	bool IsToggled() const { return bToggled; }

	/**
	 * Sets the toggle from outside, without a click. Needed wherever a set of these buttons is
	 * mutually exclusive: each one only knows its own state, so the owner has to clear the others.
	 * Broadcasts OnToggled only when asked, so a caller already acting on the change does not
	 * re-enter itself.
	 */
	void SetToggled(bool bInToggled, bool bBroadcast = false);

private:
	FReply HandleClicked();
	const FButtonStyle* GetCurrentStyle() const;

	FButtonStyle OffStyle;
	FButtonStyle OnStyle;
	bool bToggled = false;
	FOnTheatreToggled OnToggled;

	TSharedPtr<SButton> ButtonRef;
};
