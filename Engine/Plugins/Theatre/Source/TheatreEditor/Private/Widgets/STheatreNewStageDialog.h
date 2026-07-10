// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class STheatreDropDown;
class SWindow;

/**
 * Modal Dialog shown when the master stage file does not yet exist.
 */
class THEATREEDITOR_API STheatreNewStageDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreNewStageDialog)
		{
		}
		SLATE_ARGUMENT(FString, MasterFilePath)
		SLATE_ARGUMENT(TWeakPtr<SWindow>, ParentWindow)
		SLATE_ARGUMENT(TArray<FString>, EnvOptions)
		SLATE_ARGUMENT(TArray<FString>, CharOptions)

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	
	bool                   WasConfirmed()           const { return bConfirmed;         }
	const FString&         GetSelectedEnvironment() const { return SelectedEnvironment; }
	const TArray<FString>& GetSelectedCharacters()  const { return SelectedCharacters;  }

private:
	FReply OnCreateClicked();
	FReply OnCancelClicked();
	void   OnEnvironmentSelected(const FString& Env);
	void   OnCharacterSelectionChanged(const TArray<FString>& Selection);
	bool   IsCharacterDropdownEnabled() const;

	FString            MasterFilePath;
	TWeakPtr<SWindow>  ParentWindow;

	bool            bConfirmed         = false;
	FString         SelectedEnvironment;
	TArray<FString> SelectedCharacters;

	TSharedPtr<STheatreDropDown> CharacterDropDown;
};
