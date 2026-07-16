// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SMultiLineEditableTextBox;
class ITableRow;
class STableViewBase;

struct FAgentChatMessage
{
	enum class ERole : uint8
	{
		User,
		Agent,
		System,
	};

	ERole Role = ERole::User;
	FString Text;
};

class STheatreAgentChat : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreAgentChat) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreAgentChat() override;

private:
	TSharedRef<ITableRow> OnGenerateMessageRow(TSharedPtr<FAgentChatMessage> Item, const TSharedRef<STableViewBase>& Owner);
	FReply HandleInputKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);
	FReply HandleSendClicked();
	bool IsSendEnabled() const;
	EVisibility GetBusyVisibility() const;

	void AppendMessage(FAgentChatMessage::ERole Role, const FString& Text);
	void DispatchPrompt(const FString& Prompt);

	/** Rebuild the visible Messages list from the editor subsystem and refresh the view.
	 *  Called once on Construct and again on every subsystem broadcast. */
	void SyncFromHistory();

	TArray<TSharedPtr<FAgentChatMessage>> Messages;
	TSharedPtr<SListView<TSharedPtr<FAgentChatMessage>>> MessageList;
	TSharedPtr<SMultiLineEditableTextBox> InputBox;
	bool bIsAgentBusy = false;

	FDelegateHandle HistoryChangedHandle;
};
