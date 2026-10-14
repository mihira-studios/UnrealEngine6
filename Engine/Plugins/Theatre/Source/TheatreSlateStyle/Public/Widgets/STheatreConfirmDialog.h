// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SWindow;

/**
 * Theatre-styled yes/no confirmation: heading, message, Cancel and a confirm button. Same panel, fonts and buttons as
 * the New Shot dialog. A destructive confirm (delete, overwrite) paints its button in the Destructive colour instead
 * of the accent.
 *
 * Use Ask(): it opens the dialog as a modal window and blocks until the user answers or closes it.
 */
class THEATRESLATESTYLE_API STheatreConfirmDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreConfirmDialog)
		: _bDestructive(false)
		{
		}
		SLATE_ARGUMENT(TWeakPtr<SWindow>, ParentWindow)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, Message)
		SLATE_ARGUMENT(FText, ConfirmLabel)
		SLATE_ARGUMENT(bool, bDestructive)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** True if the user pressed the confirm button; false for Cancel, Escape or closing the window. */
	bool WasConfirmed() const { return bConfirmed; }

	/** Open as a modal window titled WindowTitle and block until answered. Returns WasConfirmed(). */
	static bool Ask(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel, bool bDestructive);

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	void Close(bool bInConfirmed);

	TWeakPtr<SWindow> ParentWindow;
	bool bConfirmed = false;
};
