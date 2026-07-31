// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Theatre-styled replacement for the stock editor slow-task dialog (the private SSlowTaskWidget in
 * UnrealEd's FeedbackContextEditor.cpp, which is not subclassable and carries almost no style tokens).
 * Hosted in its own modal SWindow by FTheatreFeedbackContext - see that class for why the window has
 * to stay a separate top-level window rather than becoming a viewport overlay.
 *
 * Progress is PUSHED in via SetProgress rather than read from the feedback context's scope stack: the
 * context hands us the interpolated fraction and message directly, so this widget needs no access to
 * engine internals and cannot desynchronise from them.
 *
 * DELIBERATE SIMPLIFICATION: the stock widget renders up to three nested "secondary" BARS for
 * sub-tasks. This shows one bar plus the deepest sub-task's message as a subtitle. The sub-message is
 * kept because it is the genuinely informative part ("Cleaning up old assets" tells you what is
 * happening); the extra bars are not, since a nested fraction is rarely meaningful on its own.
 */
class STheatreProgressDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreProgressDialog)
		: _ShowCancelButton(false)
		{
		}
		/** Task name from StartSlowTask; shown until/unless a more specific message arrives. */
		SLATE_ARGUMENT(FText, Title)
		/** Cancel is only offered when the originating slow task asked for it. */
		SLATE_ARGUMENT(bool, ShowCancelButton)
		SLATE_EVENT(FSimpleDelegate, OnCancelClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Push the latest progress. Fraction is 0..1. An empty MESSAGE is ignored rather than blanking the
	 * line - the engine reports empty messages routinely between real status updates, and clearing the
	 * text on each one makes the dialog flicker.
	 *
	 * SubMessage is the deepest active sub-task's text and IS allowed to clear: it legitimately goes
	 * away when a sub-task ends, and holding a stale one would misreport what is happening.
	 */
	void SetProgress(float InFraction, const FText& InMessage, const FText& InSubMessage);

private:
	FText GetMessageText() const;
	FText GetSubMessageText() const;
	FText GetPercentText() const;
	TOptional<float> GetProgressFraction() const;
	EVisibility GetSubMessageVisibility() const;

	/** Built once in Construct from Theatre tokens; SProgressBar holds the style by pointer. */
	FProgressBarStyle ProgressStyle;

	FText Title;
	FText Message;
	FText SubMessage;
	float Fraction = 0.f;
};
