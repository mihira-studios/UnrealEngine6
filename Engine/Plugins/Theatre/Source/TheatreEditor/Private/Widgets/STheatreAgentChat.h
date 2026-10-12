// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SMultiLineEditableTextBox;
class ITableRow;
class STableViewBase;
class IHttpRequest;
class FTheatreAgentTurn;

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
	FText GetBusyText() const;

	/** Abort the in-flight request and free the panel. The host's work is NOT undone. */
	FReply HandleStopClicked();

	void AppendMessage(FAgentChatMessage::ERole Role, const FString& Text);
	void DispatchPrompt(const FString& Prompt);

	/** Rebuild the visible Messages list from the editor subsystem and refresh the view.
	 *  Called once on Construct and again on every subsystem broadcast. */
	void SyncFromHistory();

	TArray<TSharedPtr<FAgentChatMessage>> Messages;
	TSharedPtr<SListView<TSharedPtr<FAgentChatMessage>>> MessageList;
	TSharedPtr<SMultiLineEditableTextBox> InputBox;
	bool bIsAgentBusy = false;

	/** The request DispatchPrompt started; held so Stop can cancel it. Reset when it completes or is cancelled. */
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveRequest;

	/** Bumped on send and on cancel. A completion whose serial no longer matches belongs to a request the
	 *  user abandoned, and must not touch the busy state of a newer one. */
	uint32 RequestSerial = 0;

	/** Cancel flag shared with the active request's callbacks. Unlike RequestSerial it does not need the widget to be
	 *  alive to be read: a cancel from the destructor can fire the completion synchronously, when WeakSelf no longer
	 *  pins, and the callback must still see itself as cancelled and write nothing to history. */
	TSharedPtr<bool, ESPMode::ThreadSafe> ActiveCancelled;

	/** The agent turn (TheatreAgentActivity.h) the active request holds open; while it is, GenAnim bakes are refused.
	 *  Ended on `final`/`error`, on request completion (any outcome), on Stop, and in the destructor. The request's
	 *  callbacks hold a reference too, and the handle's own destructor is the last-resort close. */
	TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> ActiveTurn;

	double BusyStartSeconds = 0.0;
	/** Set by the first `heartbeat` line of the current request; switches the indicator to "still working". */
	bool bHeartbeatSeen = false;

	FDelegateHandle HistoryChangedHandle;
};
