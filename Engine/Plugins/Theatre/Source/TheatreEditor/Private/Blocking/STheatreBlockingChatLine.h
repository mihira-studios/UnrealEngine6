// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SEditableText;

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
 * single-line edit box has no newline to insert. Send is enabled only with non-blank text. Unlike the pill, keyboard
 * focus stays in the input after Enter, so a second message can be typed straight away.
 *
 * UI SHELL ONLY (lead, 2026-10-13: there is no animation/blocking agent backend yet). Sending appends the user's message
 * and one fixed reply. The single seam where a real request goes is SendToAgent() - nothing else here knows how a
 * reply is produced.
 *
 * History lifetime: per editor session, per shot. It lives in a file-level store (not in a widget), so it survives the
 * window closing and reopening, the tray collapsing / expanding and leaving / re-entering choreoGRAPH on the same shot.
 * It is cleared when the current shot differs from the one it was written on (checked when the window opens and on
 * every send). Never written to disk.
 */
class STheatreBlockingChatLine : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatLine) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The input box, so the window can put keyboard focus in it when it activates. */
	TSharedPtr<SWidget> GetInputWidget() const;

private:
	FReply HandleSendClicked();
	bool IsSendEnabled() const;

	/**
	 * THE SEAM. A real send goes to the EXISTING chat backend - Jeeves, at UTheatreAgentSettings::ChatBackendUrl, the
	 * same endpoint the docked agent chat posts to - with the choreoGRAPH context attached (scene stage path, shot id,
	 * the selected cast member, the cast, the open proposal if any). Never to the choreoGRAPH agent directly: Jeeves is
	 * the only thing that invokes it. Replies are appended to the history as they arrive. Today it appends one fixed
	 * line, because no agent is connected.
	 */
	void SendToAgent(const FString& Prompt);

	TSharedPtr<SEditableText> InputBox;

	/** Brushes / styles are held by raw pointer in Slate, so they are members. All from TheatreAgentChatLook. */
	FSlateBrush  InputBgBrush;
	FSlateBrush  IconBadgeBrush;
	FButtonStyle ActionButtonStyle;
};
