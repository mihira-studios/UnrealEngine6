// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SWindow;

/** How a STheatreConfirmDialog was answered. */
enum class ETheatreConfirmChoice : uint8
{
	/** Cancel, Escape or the window closed. */
	Cancel,
	Confirm,
	/** The optional second action. */
	Secondary
};

/**
 * Theatre-styled yes/no confirmation: heading, message, Cancel and a confirm button. Same panel, fonts and buttons as
 * the New Shot dialog. A destructive confirm (delete, overwrite) paints its button in the Destructive colour instead
 * of the accent. An optional second action sits between Cancel and the confirm button.
 *
 * Use Ask() (or AskChoice() with a second action): it opens the dialog as a modal window and blocks until the user
 * answers or closes it.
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
		/** Label of the optional second action; no button when empty. */
		SLATE_ARGUMENT(FText, SecondaryLabel)
		/** Paint the second action in the Destructive colour. */
		SLATE_ARGUMENT_DEFAULT(bool, bSecondaryDestructive) { false };
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** True if the user pressed the confirm button; false for Cancel, Escape or closing the window. */
	bool WasConfirmed() const { return Choice == ETheatreConfirmChoice::Confirm; }

	ETheatreConfirmChoice GetChoice() const { return Choice; }

	/** Open as a modal window titled WindowTitle and block until answered. Returns WasConfirmed(). */
	static bool Ask(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel, bool bDestructive);

	/** Ask() with a second action labelled SecondaryLabel. Returns which button answered. */
	static ETheatreConfirmChoice AskChoice(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel,
		bool bDestructive, const FText& SecondaryLabel, bool bSecondaryDestructive);

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	void Close(ETheatreConfirmChoice InChoice);

	TWeakPtr<SWindow> ParentWindow;
	ETheatreConfirmChoice Choice = ETheatreConfirmChoice::Cancel;
};
