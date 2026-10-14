// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Animation/CurveSequence.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Covers the viewport while a shot is being lengthened by dragging its end: the frames past its saved end aren't in
 * the scene's clip playlist until the resize is applied, so the view behind is blurred and a card says so instead of
 * showing a frame that won't be there. Mounted over the viewport by the dragged shot block; fades in and out.
 */
class SShotExtendNotice : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SShotExtendNotice) {}
		SLATE_ARGUMENT(FText, ShotName)
		/** Frames being added past the shot's saved end. */
		SLATE_ATTRIBUTE(int32, AddedFrames)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Fade the notice in (true) or out (false). */
	void SetShown(bool bInShown);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** 0 hidden .. 1 fully shown. */
	float GetReveal() const;

	EVisibility GetNoticeVisibility() const;

	FCurveSequence RevealSequence;
	FCurveHandle RevealCurve;
	bool bShown = false;

	TSharedPtr<SWidget> Card;
};
