// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * The autosave card: a countdown before Theatre saves the stage, with the two escapes the engine's own
 * autosave notification offers - skip this one, or bring it forward - and a brief confirmation once the
 * save has run.
 *
 * A countdown rather than a silent save because an autosave writes the user's layer underneath them:
 * they need the chance to say "not now" (mid-blocking, mid-take) before it lands, not a report
 * afterwards. Both states live in ONE widget rather than two, so the confirmation appears exactly where
 * the countdown was and the whole thing reads as one card changing state.
 *
 * Purely presentational: it owns no timer and decides nothing. The seconds it shows and the mode it is
 * in are attributes, and both buttons are delegates - the schedule lives in FTheatreEditorModule, which
 * is also what shows and hides this card.
 */
class STheatreAutoSaveToast : public SCompoundWidget
{
public:
	enum class EMode : uint8
	{
		/** Counting down to the save; both buttons live. */
		Countdown,
		/** The save has run; buttons gone, confirmation only. */
		Saved
	};

	SLATE_BEGIN_ARGS(STheatreAutoSaveToast)
		{
		}
		SLATE_ATTRIBUTE(EMode, Mode)
		/** Whole seconds left on the countdown. Read every paint, so it needs no tick of its own. */
		SLATE_ATTRIBUTE(int32, SecondsRemaining)
		/** "Save Now" - run the pending autosave immediately. */
		SLATE_EVENT(FSimpleDelegate, OnSaveNow)
		/** "Skip" - drop this one and start the interval again, mirroring the engine's Cancel. */
		SLATE_EVENT(FSimpleDelegate, OnSkip)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	EMode GetMode() const;

	TAttribute<EMode> Mode;
	TAttribute<int32> SecondsRemaining;
	FSimpleDelegate OnSaveNow;
	FSimpleDelegate OnSkip;
};
