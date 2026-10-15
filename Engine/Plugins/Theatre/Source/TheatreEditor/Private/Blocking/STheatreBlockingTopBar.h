// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

/**
 * The Blocking mode's top bar (doc 74 "Top bar (40 px)"): mode badge, shot, Close (Esc). There is NO Layout / Blocking /
 * Camera switch (Q14 ruled: "all we need is the close/exit button"). Reads FTheatreBlockingMode; owns no state.
 */
class STheatreBlockingTopBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingTopBar) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static constexpr float BarHeight = 40.f;

private:
	FText GetShotNameText() const;

	/** SBorder holds its brush by raw pointer, so the badge fill is a member. */
	FSlateBrush BadgeBrush;
};
