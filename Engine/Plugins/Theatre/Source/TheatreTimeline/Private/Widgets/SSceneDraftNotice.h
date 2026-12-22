// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Animation/CurveSequence.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Covers the viewport while the scene view shows a frame the saved clip playlist has nothing for
 * (UTheatreTimeline::GetShownSceneDraftGap): a shot lengthened past its saved frames - while its end is dragged, or
 * played and scrubbed in an unapplied scene draft - or a new shot not applied yet. The view behind holds on the last
 * real frame, so it is blurred and a card says why instead. Mounted over the viewport by STheatreTimeline; fades in and
 * out on its own as the gap comes and goes.
 */
class SSceneDraftNotice : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSceneDraftNotice) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** 0 hidden .. 1 fully shown. */
	float GetReveal() const;

	EVisibility GetNoticeVisibility() const;

	FText GetTitle() const;
	FText GetFrames() const;
	FText GetBody() const;

	FCurveSequence RevealSequence;
	FCurveHandle RevealCurve;
	bool bShown = false;

	/** The last gap shown, kept so the card's text stays put while it fades out. */
	FText ShotName;
	bool bNewShot = false;
	int32 Frames = 0;

	TSharedPtr<SWidget> Card;
};
