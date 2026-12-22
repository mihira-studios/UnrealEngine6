// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SEditableText;
class IHttpRequest;
class FJsonObject;
class FTheatreAgentTurn;

/**
 * The choreoGRAPH agent's own little window, opened from the chat button in the tray header (lead, 2026-10-13: "remove
 * it from within this interface ... pop this up in its own little window, with the same kind of styling").
 *
 * The window is the conversation (the viewport chat's transcript rows) with this chat line pinned under it. Single
 * instance: opening it again restores / brings the open one to the front. A native child of the editor's root window,
 * so it does not drop behind the editor. Closed when choreoGRAPH exits - which a shot change always causes.
 */
struct FTheatreBlockingChatWindow
{
	/** Open the window, or restore and focus the one already open. */
	static void OpenOrFocus();

	/** Close the window if it is open. */
	static void Close();
};

/**
 * The chat line inside that window: the viewport agent chat's pill. Same look by construction - every brush, metric and
 * font comes from TheatreAgentChatLook.h, which the viewport pill (STheatreViewportAgentChat) reads too. What the pill
 * animates, this does not: there is no collapsed state and no open/close animation, the line is always open.
 *
 * Input behaves as the pill's: a single-line SEditableText, so Enter sends - and Shift+Enter sends as well, because a
 * single-line edit box has no newline to insert. Unlike the pill, keyboard focus stays in the input after Enter, so a
 * second message can be typed straight away.
 *
 * Sending: POSTs to the EXISTING chat backend - Jeeves, at UTheatreAgentSettings::ChatBackendUrl, the same endpoint and
 * request shape as the docked / viewport agent chats (TheatreAgentChatShared) - with the choreoGRAPH context attached
 * under `context` (the host's ChatContext: surface "choreograph", stage path, shot, cast, selected, take, proposal_id).
 * Never to the choreoGRAPH agent directly: the host routes a "choreograph" surface to it inside Jeeves. The streamed
 * NDJSON lands in this window's history as it arrives. While a request runs the action button is Stop; a pending
 * clarification turns it into Submit (or the user types a reply instead). Sending is disabled while a bake runs.
 *
 * History lifetime: per editor session, per shot. It lives in a file-level store (not in a widget), so it survives the
 * window closing and reopening, the tray collapsing / expanding and leaving / re-entering choreoGRAPH on the same shot.
 * It is cleared - with the host conversation id and any pending clarification - when the current shot differs from the
 * one it was written on (checked when the window opens and on every send). Never written to disk.
 *
 * Closing the window mid-request stops the request (as closing the docked panel does): the host sees the disconnect
 * and cancels the turn; work it already did is not undone.
 */
class STheatreBlockingChatLine : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatLine) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreBlockingChatLine() override;

	/** The input box, so the window can put keyboard focus in it when it activates. */
	TSharedPtr<SWidget> GetInputWidget() const;

private:
	/** The one action button: Stop while busy, Submit for a pending clarification with an empty input, else Send. */
	FReply HandleActionClicked();
	bool IsActionEnabled() const;
	FText GetActionLabel() const;
	FText GetActionToolTip() const;

	/** Why nothing can be sent right now (a bake is running), or empty. Shown above the pill while non-empty. */
	FText GetBlockedReason() const;
	EVisibility GetBlockedReasonVisibility() const;

	bool HasTypedInput() const;

	/** Send the typed text. With a clarification pending it goes as the reply to it, in prose (the host passes a
	 *  message that is not a card reply through to the agent as-is). */
	void SendTyped();

	/** Send the clarification's picked answers as `key: value` lines, and record each question + answer in the history. */
	void SubmitClarification();

	/** Abort the in-flight request. bReport: say so in the history (Stop); the destructor passes false. */
	void CancelRequest(bool bReport);

	/**
	 * THE SEAM. POST Prompt to the chat backend (Jeeves at ChatBackendUrl) with the choreoGRAPH context, and stream the
	 * reply into the history. Refuses (an error line, nothing sent) when there is no shot to give as context.
	 */
	void SendToAgent(const FString& Prompt);

	/** SendToAgent with a context the caller already built (TheatreBlockingChat::BuildContext succeeded) - for a caller that must know
	 *  the send can go out BEFORE it changes anything (SubmitClarification: review fix 2026-10-14). */
	void SendToAgentWithContext(const FString& Prompt, const TSharedRef<FJsonObject>& Context);

	TSharedPtr<SEditableText> InputBox;

	/** The request SendToAgent started; held so Stop / the destructor can cancel it. */
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveRequest;

	/** Bumped on send and on cancel. A completion whose serial no longer matches belongs to an abandoned request. */
	uint32 RequestSerial = 0;

	/** Cancel flag shared with the active request's callbacks; readable without the widget alive (a cancel from the
	 *  destructor can fire the completion synchronously, when the weak self no longer pins). */
	TSharedPtr<bool, ESPMode::ThreadSafe> ActiveCancelled;

	/** The agent turn (TheatreAgentActivity.h) the active request holds open; while it is, bakes are refused. Ended on
	 *  `final` / `error`, on completion (any outcome), on Stop and in the destructor. */
	TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> ActiveTurn;

	/** Brushes / styles are held by raw pointer in Slate, so they are members. All from TheatreAgentChatLook. */
	FSlateBrush  InputBgBrush;
	FSlateBrush  IconBadgeBrush;
	FButtonStyle ActionButtonStyle;
};
