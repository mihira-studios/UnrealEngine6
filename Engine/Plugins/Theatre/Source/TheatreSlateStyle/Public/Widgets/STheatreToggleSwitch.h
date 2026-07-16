// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

/**
 * Fired when the active segment changes.
 *   bRightActive == false  -> the LEFT segment is now active.
 *   bRightActive == true   -> the RIGHT segment is now active.
 */
DECLARE_DELEGATE_OneParam(FOnTheatreSwitched, bool /* bRightActive */)

/**
 * A generic two-segment "pill" switch (segmented control): two labelled, optionally-iconed
 * segments in a rounded container; the ACTIVE segment is filled with the accent colour, the
 * inactive one is transparent so the pill shows through. Exactly one side is active at a time.
 *
 * Architecturally a sibling of STheatreIconButton / STheatreIconToggleButton: an SCompoundWidget
 * styled entirely through FTheatreAppStyle, with no knowledge of what the two sides MEAN - callers
 * supply the labels/icons and handle OnSwitched. (E.g. the editor toolbar uses it for
 * "Set Design | Shot Design", but nothing about that is baked in here.)
 */
class THEATRESLATESTYLE_API STheatreToggleSwitch : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreToggleSwitch)
		: _SegmentWidth(120.f)
		, _Height(34.f)
		, _LeftLabel(FText::GetEmpty())
		, _RightLabel(FText::GetEmpty())
		, _LeftIcon(nullptr)
		, _RightIcon(nullptr)
		, _CornerRadius(17.f)
		, _ActiveColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
		, _InactiveColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		, _bRightActive(false)
		, _IsFocusable(true)
		{
		}
		/** Width of EACH segment (the whole pill is ~2x this plus padding). */
		SLATE_ARGUMENT(float, SegmentWidth)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FText, LeftLabel)
		SLATE_ARGUMENT(FText, RightLabel)
		SLATE_ARGUMENT(const FSlateBrush*, LeftIcon)
		SLATE_ARGUMENT(const FSlateBrush*, RightIcon)
		SLATE_ARGUMENT(float, CornerRadius)
		/** Fill colour of the active segment (accent by default, per the mockup). */
		SLATE_ARGUMENT(FLinearColor, ActiveColor)
		/** Fill colour of the pill behind the segments (inactive side shows this through). */
		SLATE_ARGUMENT(FLinearColor, InactiveColor)
		/** Initial state: false = LEFT active, true = RIGHT active. */
		SLATE_ARGUMENT(bool, bRightActive)
		/**
		 * Passthrough to both segment SButtons' IsFocusable. Defaults to true (SButton's own
		 * default). Set false where the switch must NOT grab Slate keyboard focus on click - e.g.
		 * the viewport mode switch, which otherwise steals focus from the viewport and kills its
		 * F / P / gizmo shortcuts until the viewport is clicked again.
		 */
		SLATE_ARGUMENT(bool, IsFocusable)
		SLATE_EVENT(FOnTheatreSwitched, OnSwitched)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	/** true when the RIGHT segment is the active one. */
	bool IsRightActive() const { return bRightActive; }

	/**
	 * Programmatically set which side is active. No-op (and no delegate fire) if the side is
	 * already active. Set bBroadcast=false to change state silently (e.g. syncing from elsewhere).
	 */
	void SetRightActive(bool bInRightActive, bool bBroadcast = true);

private:
	FReply HandleSegmentClicked(bool bRight);

	/** Push ActiveStyle/InactiveStyle onto the two segment buttons for the current state. */
	void ApplyStyles();

	/** Build one segment's inner content (optional icon + optional label), mirroring STheatreIconButton. */
	TSharedRef<SWidget> MakeSegmentContent(const FText& Label, const FSlateBrush* Icon, float InHeight) const;

	FButtonStyle ActiveStyle;
	FButtonStyle InactiveStyle;
	/** Rounded background of the whole pill; held as a member so its address stays valid for SBorder. */
	FSlateBrush PillBrush;

	bool bRightActive = false;
	FOnTheatreSwitched OnSwitched;

	TSharedPtr<SButton> LeftButton;
	TSharedPtr<SButton> RightButton;
};
