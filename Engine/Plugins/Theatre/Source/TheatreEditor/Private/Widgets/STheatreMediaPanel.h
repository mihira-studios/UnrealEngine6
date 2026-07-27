// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Floating playback panel over the level viewport (bottom-left) — rewind, play/pause,
 * stop, a live timestamp, and the target FPS. Wires directly to UTheatreTimeline; the
 * filter/save/speed/playback-range row this doesn't cover stays in the Timeline panel's
 * own header for now (see Docs/UI_System_Decisions.md § In Progress, "Timeline row-2
 * content").
 */
class STheatreMediaPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMediaPanel)
		: _Width(0.f)
		{
		}
		/** Fixed panel width in Slate units; 0 = size to content. */
		SLATE_ARGUMENT(float, Width)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply OnPlayPauseClicked();
	FReply OnRewindClicked();
	FReply OnStopClicked();

	const FSlateBrush* GetPlayPauseIcon() const;
	FText GetTimestampText() const;
	FText GetFPSText() const;

	FButtonStyle PlayPauseButtonStyle;
};