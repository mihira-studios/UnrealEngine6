// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class SWindow;
class UTheatreShots;

/**
 * Asks for a shot's new name and records the rename as a scene-draft edit (UTheatreTimeline::DraftRenameShot).
 * Rename stays disabled, with the reason shown, while the name is invalid or taken.
 */
class SRenameShotDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRenameShotDialog) {}
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UTheatreShots* InShot);

private:
	/** Empty when NewName can be used. */
	FText GetProblem() const;
	FReply OnRenameClicked();
	void RequestClose();

	TWeakPtr<SWindow> ParentWindow;
	TWeakObjectPtr<UTheatreShots> WeakShot;
	FString NewName;

	TSharedPtr<SEditableTextBox> NameTextBox;
	/** Rounded field style, matching the Add Shot dialog. */
	FEditableTextBoxStyle NameStyle;
};
