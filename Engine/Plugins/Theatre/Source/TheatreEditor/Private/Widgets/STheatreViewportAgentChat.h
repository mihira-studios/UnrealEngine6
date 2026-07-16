// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SButton;
class SEditableText;
class SHorizontalBox;
class SScrollBox;
class STextBlock;
class SWidgetSwitcher;

struct FClarificationQuestion
{
	FString Key;
	FString QuestionText;
	TArray<FString> Options;
	bool bOptional = false;
};

class STheatreViewportAgentChat : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreViewportAgentChat) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreViewportAgentChat() override;

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	FReply HandleSendClicked();
	bool IsSendEnabled() const;
	void DispatchPrompt(const FString& Prompt);

	void SyncDisplay();
	FReply HandleNavButtonClicked();
	FReply SubmitClarificationAnswers();

	bool IsInSummaryState() const;
	bool IsCurrentQuestionOptional() const;
	bool CurrentQuestionHasAnswer() const;
	bool IsNavButtonEnabled() const;
	FText GetNavButtonLabel() const;

	void StartStatusAnimation();
	EActiveTimerReturnType TickStatusAnimation(double InCurrentTime, float InDeltaTime);

	void StartDismissTimer();
	EActiveTimerReturnType TickDismissTimer(double InCurrentTime, float InDeltaTime);

	TSharedPtr<SEditableText>    InputBox;
	TSharedPtr<SBorder>          ChatBox;
	TSharedPtr<SBorder>          PillBorder;
	TSharedPtr<SScrollBox>       MessageScroller;
	TSharedPtr<SWidgetSwitcher>  PillModeSwitcher;
	TSharedPtr<STextBlock>       StatusTextWidget;
	TSharedPtr<SHorizontalBox>   PillOptionsBar;
	TSharedPtr<SHorizontalBox>   PillSummaryBar;
	TSharedPtr<SHorizontalBox>   DismissProgressBar;
	FDelegateHandle              HistoryChangedHandle;

	bool    bIsAgentBusy         = false;
	bool    bStatusAnimRunning   = false;
	bool    bIsDismissing        = false;
	bool    bDismissTimerRunning = false;
	int32   CurrentQuestionIndex = 0;
	int32   StatusTextIndex      = 0;
	int32   CurrentPillMode      = -1;  // tracks active SWidgetSwitcher slot to avoid redundant rebuilds
	float   DismissProgress      = 1.f;
	FString CurrentBusyText;

	TArray<FClarificationQuestion> PendingClarification;
	TMap<FString, FString>         ClarificationAnswers;

	FSlateBrush  PillBrush;
	FSlateBrush  ChatBgBrush;
	FSlateBrush  InputBgBrush;
	FSlateBrush  ProgressFilledBrush;
	FButtonStyle OptionButtonStyle;
	FButtonStyle OptionButtonSelectedStyle;
	FButtonStyle NavButtonStyle;
};