// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"


/**
 * Dialog which will pop up when we want to create a new shot in Theatre
 */
class THEATRETIMELINE_API SNewShotDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNewShotDialog) {}
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FString, DefaultShotName)
		SLATE_ARGUMENT(float, DefaultDuration)
		SLATE_ARGUMENT(TArray<FName>, ExistingShotNames)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	
	void FocusFirstField();
	
private:
	void RequestClose();

	/** Why ShotName can't be used, shown under the field (empty when it can, or when the field is empty). */
	FText GetNameProblem() const;
	/** GetNameProblem looks at disk; asked every frame, it answers from here until the name changes. */
	mutable TOptional<FString> CheckedName;
	mutable FText CheckedProblem;

private:
	TWeakPtr<SWindow> ParentWindow;
	FText DialogTitle;
	
	TSharedPtr<SEditableTextBox> ShotNameTextBox;

	/** Rounded style applied to the Shot Name field so it matches the Theatre numeric boxes. */
	FEditableTextBoxStyle ShotNameStyle;

	FString ShotName;
	float Duration = 0.f;
	bool bAccepted = false;
	TArray<FName> ExistingShotNames;

	/** Fixed start frame for every shot; shown greyed-out in the dialog. */
	static constexpr int32 StartFrame = 1001;
	/** Frame rate used to convert between Duration (seconds) and frame numbers. */
	static constexpr float FrameRate = 24.f;

	/** Frames spanned by the current Duration, rounded up so the end frame is always integral. */
	int32 DurationFrames() const { return FMath::CeilToInt(Duration * FrameRate); }
	/** Derived end frame = StartFrame + ceil(Duration * FrameRate). */
	int32 EndFrameValue() const { return StartFrame + DurationFrames(); }
};
