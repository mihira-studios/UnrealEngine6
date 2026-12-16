// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Animation/CurveSequence.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/TheatreAgentClarification.h"

class SBorder;
class SButton;
class SEditableText;
class SHorizontalBox;
class SVerticalBox;
class SScrollBox;
class STextBlock;
class SWidgetSwitcher;

/** All declared in TheatreAgentChatHistory.h; forward-declared here to keep this header UHT-free. The
 *  enums carry a fixed underlying type, which is what makes declaring them ahead of the definition legal. */
enum class ETheatreAgentChatRole : uint8;
enum class ETheatreConclusionRating : uint8;
struct FTheatreAgentChatEntry;
class IHttpRequest;
class FTheatreAgentTurn;

// FClarificationOption / FClarificationQuestion / FClarificationAnswer live in TheatreAgentClarification.h, shared with
// the choreoGRAPH chat window (STheatreBlockingChatLine).

/**
 * Which stage of a clarification the widget is in. Named once, because FOUR places used to work it out
 * for themselves from CurrentQuestionIndex / bReturnToReview / bOptional - the action button's label,
 * its enabled rule, and the input's placeholder among them. They drifted: the button read "Done" while
 * the placeholder still told the user to press "Next".
 *
 * Each consumer switches over this and supplies its OWN complete sentence. Deliberately not composed
 * from the button's label ("press {0}"): interpolating one piece of UI copy into another leaves a
 * translator guessing at the whole sentence, and word order does not survive the trip.
 */
enum class EClarificationStage : uint8
{
	/** A question that must be answered before moving on. */
	Answering,
	/** An optional question with no answer yet - moving on skips it. */
	AnsweringOptional,
	/** Opened from the review card to change one answer; answering returns straight to review. */
	EditingFromReview,
	/** Every question settled, waiting on Submit. */
	Review,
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

	// ── Reference files (drag and drop, the attach button) ─────────────────────
	//
	// The web chat's file drop, in the editor: files of any kind dropped on the panel (or picked with +) wait beside
	// the input and go with the next Send as the host's ChatRequest.attachments. To an agents server on this machine
	// each goes by its path ({name, media_type, path}) and the server copies it into the project's refs folder, any
	// size; to one elsewhere, as bytes ({name, media_type, data_base64}). The project pipeline reads them from there.
	// Anything else dropped here (an asset from the content browser) is left to whatever else handles it.
	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

private:
	/** The files (absolute paths) waiting for the next Send, in the order they were added. */
	TArray<FString> PendingAttachments;
	/** True while picture files are dragged over the panel: the input's hint says to drop them. */
	bool bPictureDragOver = false;

	/** The picture files among Files added (duplicates and non-pictures skipped, at most MaxAttachments). How many. */
	int32 AddAttachments(const TArray<FString>& Files);
	/** The image files a drag carries, or none when it carries no picture file. */
	static TArray<FString> PictureFilesOf(const FDragDropEvent& DragDropEvent);
	FReply HandleAttachClicked();
	FReply HandleClearAttachmentsClicked();
	FText GetAttachmentsLabel() const;
	FText GetAttachmentsTooltip() const;
	EVisibility GetAttachmentsVisibility() const;
	/** {"attachments": [...]} for the waiting pictures, or null with OutError set when one can't be sent. */
	TSharedPtr<FJsonObject> BuildAttachmentsJson(FString& OutError) const;

public:

	// ── Collapsed / expanded pill ────────────────────────────────────────────
	//
	// A second, outer collapse: the whole pill retracts to a circle carrying just the leading badge.
	// Deliberately the SAME card at the SAME height and corner radius - a circle is a stadium with no
	// middle - so only its WIDTH differs between the two states. That is what will let it be animated
	// later without the shape having to change mid-flight.
	//
	// The width itself is applied by the overlay wrapper in TheatreEditor.cpp, which reads
	// IsPillCollapsed(); this widget only decides the state and hides the contents that would
	// otherwise hold the card open.

	/** Circle diameter when collapsed. Equals the expanded pill's height, which is what keeps the ends identical. */
	static float GetCollapsedSize();

	/** True while retracted to the circle. Read by the overlay wrapper to size the box around it. */
	bool IsPillCollapsed() const { return bPillCollapsed; }

	/**
	 * How far the pill has grown, 0..1. The overlay wrapper turns this into a width and keeps the pill
	 * centred at every step, so it opens outward in both directions from where the circle sat.
	 *
	 * Kept as progress rather than pixels because only the wrapper knows how wide the open pill is
	 * allowed to be - it depends on the window and on what else is on the bottom edge.
	 */
	float GetPillGrowAlpha() const;

private:
	FReply HandleSendClicked();
	bool IsSendEnabled() const;

	/** The input is locked while a clarification is open - the agent is waiting on a specific answer. */
	bool IsInputReadOnly() const;

	/** Placeholder text, which carries the instruction for whichever stage the clarification is in. */
	FText GetInputHintText() const;
	/**
	 * POST the prompt to the agent host and stream the reply back.
	 *
	 * Structured, when given, has its fields written alongside `prompt` in the same body - the reply
	 * channel for anything that is more than a sentence, such as an approval verdict. The prompt should
	 * still READ as that answer, so a host that ignores the extra field is not left guessing.
	 */
	void DispatchPrompt(const FString& Prompt, const TSharedPtr<FJsonObject>& Structured = nullptr);

	// ── Approval ──────────────────────────────────────────────────────────────
	//
	// The host decides what needs approving. This only renders the request, reports the verdict, and
	// keeps the verdict on the ENTRY so a rebuild cannot revive answered buttons.

	/** The approval bubble: request, then Approve / Deny, then the settled verdict in their place. */
	TSharedRef<SWidget> MakeApprovalRow(const FTheatreAgentChatEntry& Entry);

	/** Settle the approval and tell the host. Shared by both buttons - they differ only in the verdict. */
	FReply HandleApprovalClicked(FString EventId, bool bApproved);

	// ── Conclusion & feedback ─────────────────────────────────────────────────
	//
	// A turn that ends in `final` is its conclusion, so its LAST agent bubble carries a rating footer
	// rather than a bubble of its own - the text would otherwise be printed twice.
	//
	// The form's in-progress contents live HERE and not on the entry: they are a draft, not history, and
	// the transcript rebuilds from history on every change. Keeping the draft in the widget is also what
	// lets typed text survive the rebuild that opening the form itself causes.

	/** Helpful / Not helpful, or the acknowledgement once feedback has been given. */
	TSharedRef<SWidget> MakeConclusionFooter(const FTheatreAgentChatEntry& Entry, int32 EntryIndex);

	/** The form behind a rating: category chips, free text, project-rule toggle, Submit. */
	TSharedRef<SWidget> MakeFeedbackForm(int32 EntryIndex);

	/** Record the rating and open the form. Clicking the ACTIVE rating again closes it, leaving the
	 *  rating recorded - the rating is worth keeping on its own, without any of the detail. */
	FReply HandleRatingClicked(int32 EntryIndex, ETheatreConclusionRating Rating);

	FReply HandleFeedbackSubmit(int32 EntryIndex);
	void   ResetFeedbackDraft();

	void SyncDisplay();

	/**
	 * Clear the transcript and re-add one row per history entry. Returns false if the history is
	 * empty, which is the caller's cue to keep the panel collapsed.
	 *
	 * Every display state rebuilds through here, so the transcript reads the same whether the agent is
	 * idle, working or waiting on a clarification; state-specific content is appended afterwards.
	 */
	bool RebuildTranscript();

	/**
	 * One transcript row. User and Agent become bubbles (right- and left-aligned); System becomes a
	 * muted activity line - which is how a tool call, a delegation or an ERROR becomes visible at all,
	 * since none of them are Agent-role.
	 *
	 * Takes the whole ENTRY rather than a role and a string: a row's controls and their state (an
	 * approval's verdict, a conclusion's rating) live on the entry, because the transcript is rebuilt
	 * from the history list and nothing the widget remembers survives that. EntryIndex is how a control
	 * addresses its own entry back in the history.
	 */
	TSharedRef<SWidget> MakeMessageRow(const FTheatreAgentChatEntry& Entry, int32 EntryIndex);

	// ── Clarification (HITL), rendered in the PANEL ───────────────────────────
	//
	// The options used to be chips inside the pill; they are cards in the transcript now, which frees
	// the pill to stay an input. The QUESTION and each ANSWER are appended to history as the exchange
	// happens, so the conversation still reads correctly once the live cards are gone - which means
	// nothing here re-renders them.

	/**
	 * The answer cards for one question, as a uniform grid: equal-width columns filling the panel, and
	 * a fixed home for every part of a card (index top-right, flag bottom-left, tick bottom-right) so
	 * nothing moves as the option text grows. The FIRST option is marked RECOMMENDED, standing in for a
	 * flag the host does not send yet.
	 */
	TSharedRef<SWidget> MakeOptionCards(const FClarificationQuestion& Question);
	/** The open question as the conversation's last row: the question and a button per choice (2026-12-14). */
	TSharedRef<SWidget> MakeInlineQuestion();
	/** Records a click on an inline choice: the next question, or - after the last - the answers sent. */
	FReply AnswerInline(const FString& Key, const FClarificationAnswer& Answer);
	/** The keyboard on an open question, from the input while it is empty: Up/Down move, Enter picks. */
	FReply HandleQuestionKey(const FKeyEvent& KeyEvent);
	/** The choices of the open question in order ("Let the agent decide" last, when allowed). */
	int32 InlineChoiceCount() const;
	/** Which one is highlighted: -1 until the keys move it (the recommended one, else the first). */
	int32 InlineHighlight = -1;
	/** The ring around the highlighted choice (keys or mouse). */
	FSlateBrush InlineRingBrush;
	/** A choice's row: its button inside a ring drawn live from the highlight, hover moving the highlight. */
	TSharedRef<SWidget> MakeInlineChoice(int32 Index, const FButtonStyle* Style, const FString& Key,
		const FClarificationAnswer& Answer, const TSharedRef<SWidget>& Content, const FMargin& Padding);
	int32 GetInlineHighlight() const;

	// ── "Let the agent decide" ────────────────────────────────────────────────
	//
	// Offered only when the question allows it, and deliberately NOT a card in the grid: it is not one of
	// the answers, it is a way out of choosing, and sitting among the options would read as one more
	// thing to compare against the rest. At the cards' own weight, as a full-width bar, it read as a
	// fifth enormous option; with no surface at all it was unreadable against a bright viewport. It ends
	// up a stadium strip beside the Show-chat bar - quiet through SIZE, legible through its own plate.
	//
	// It lives in the persistent tree rather than in the rebuilt clarification layer, so everything about
	// it is bound and it reads the CURRENT question at the moment it is asked.

	/** The row holding both bars. Collapsed when neither is up, so its padding goes with them. */
	EVisibility GetBarRowVisibility() const;

	EVisibility GetAgentChoiceVisibility() const;

	/** The gap between the two bars, present only when both of them are. */
	EVisibility GetAgentChoiceGapVisibility() const;

	/** Accent once chosen - the same thing the ring on a card says. */
	FSlateColor GetAgentChoiceTint() const;

	FReply HandleAgentChoiceClicked();

	/**
	 * The agent's question, as a bubble marked with the question glyph rather than the agent's.
	 *
	 * Counter ("2 of 3") rides inside the bubble; pass an empty text to omit it. It lives here rather
	 * than on its own line because the bubble is the only surface guaranteeing contrast against
	 * whatever the viewport happens to be showing.
	 */
	TSharedRef<SWidget> MakeQuestionRow(const FString& Question, const FText& Counter) const;

	/**
	 * Rebuild the floating clarification layer - question + cards, or the review card - and show or
	 * hide it. Picking an option calls THIS rather than SyncDisplay: only the choice changed, and
	 * rebuilding the transcript for it made the whole panel jump.
	 */
	void RefreshClarification();

	/**
	 * The review stage: one card listing every question and its answer, so what is about to be sent is
	 * actually on screen. Read-only - the pill's Submit is the only action.
	 */
	TSharedRef<SWidget> MakeReviewCard();

	// ── The pill's action button ──────────────────────────────────────────────
	//
	// One button, whatever the state needs: Send normally, Next / Skip / Submit while a clarification is
	// open. Nothing floats in the transcript. Typed text always wins - it is the more explicit intent -
	// so the label follows what a click will actually do.

	FText GetActionLabel() const;
	bool IsActionEnabled() const;
	FReply HandleActionClicked();

	/** Abort the in-flight request and return the pill to idle. The host's work is NOT undone. */
	void CancelAgentRequest();

	/** The busy pill's text: streamed line if any, else "Still working (Ns)" once heartbeating, else "Thinking...". */
	FString GetBusyDisplayText() const;

	/** True when the input holds something worth sending. */
	bool HasPendingInput() const;

	/** An approval is on screen and unanswered, so the agent is stopped until it is settled. */
	bool HasPendingApproval() const;

	// ── Collapsed / expanded transcript ──────────────────────────────────────
	//
	// The transcript auto-collapses when a turn ends, leaving the one-line peek plus the Show-chat bar.
	// Opening it by hand PINS it: an auto-collapse must never pull the panel out from under someone who
	// asked for it, so the dismiss countdown is suppressed while pinned.

	/**
	 * Toggle the transcript open/closed by hand, and pin or unpin it accordingly. Bound to both entry
	 * points - the Show-chat bar (only visible while closed) and the panel's own Hide button (only
	 * reachable while open) - so each one can only ever move it the one way it offers.
	 */
	FReply HandleShowChatClicked();

	/** Retract to the circle, or open back out to the pill. Bound to the leading badge in both states. */
	FReply HandlePillToggleClicked();

	/** Collapsed while retracted, so the input and Send cannot hold the card wider than the circle. */
	EVisibility GetPillExpandedVisibility() const;

	/**
	 * Pushes the pill contents' opacity while the open/close animation runs.
	 *
	 * Imperative rather than bound because RenderOpacity is a plain construction argument, not a Slate
	 * attribute, so it cannot read from a delegate. Stops itself once the sequence settles.
	 */
	EActiveTimerReturnType TickPillAnimation(double CurrentTime, float DeltaTime);

	/**
	 * Visibility for a host box wrapping a panel above the pill. Collapses with the pill, and also
	 * whenever the panel it holds is itself collapsed - otherwise the host's slot padding survives an
	 * empty panel and shows up as a gap.
	 */
	EVisibility GetPanelHostVisibility(const TSharedPtr<SWidget>& Panel) const;
	EVisibility GetTranscriptHostVisibility() const;
	EVisibility GetClarificationHostVisibility() const;
	EVisibility GetProcessHostVisibility() const;

	/** Rebuild the floating process card (the pipeline run's steps and current task) when it changed. */
	void RefreshProcessCard();

	/** Symmetric while retracted, so the badge centres in the circle; offset once the pill is open. */
	FMargin GetBadgeSlotPadding() const;

	FText GetPillToggleTooltip() const;

	/** True when the transcript is on screen. */
	bool IsTranscriptOpen() const;

	/** Conversation messages only - the User and Agent entries, not the tool/error activity lines. */
	int32 CountMessages() const;

	FText GetMessageCountText() const;
	EVisibility GetShowChatVisibility() const;

	/** The latest agent line, shortened - what the peek shows while the transcript is collapsed. */
	FText GetPeekText() const;
	EVisibility GetPeekVisibility() const;

	/** "Showing recent · N earlier messages", and the click that reveals them. */
	FText GetEarlierMessagesText() const;
	EVisibility GetEarlierMessagesVisibility() const;
	FReply HandleShowEarlierClicked();
	FReply HandleNavButtonClicked();
	FReply SubmitClarificationAnswers();

	/**
	 * The single place the clarification's stage is decided. Only meaningful while PendingClarification is
	 * non-empty; callers that also handle "no clarification at all" test that first.
	 */
	EClarificationStage GetClarificationStage() const;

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
	TSharedPtr<SScrollBox>       MessageScroller;
	TSharedPtr<SWidgetSwitcher>  PillModeSwitcher;
	TSharedPtr<STextBlock>       StatusTextWidget;
	TSharedPtr<SHorizontalBox>   DismissProgressBar;
	/** Everything past the leading badge, held together so one opacity fades all of it at once. */
	TSharedPtr<SHorizontalBox>   PillContentFade;
	/** The floating clarification layer, rebuilt on its own by RefreshClarification. */
	TSharedPtr<SVerticalBox>     ClarificationBox;
	TSharedPtr<SVerticalBox>     ProcessBox;
	int32                        ShownProcessRevision = -1;
	/** The process card's step boxes: done, running, waiting for the OK, failed, still to do. */
	FSlateBrush                  StepDoneBrush;
	FSlateBrush                  StepRunningBrush;
	FSlateBrush                  StepNextBrush;
	FSlateBrush                  StepFailedBrush;
	FSlateBrush                  StepTodoBrush;
	FSlateBrush                  StopButtonBrush;
	FDelegateHandle              HistoryChangedHandle;

	/** The user opened the transcript by hand, so nothing may auto-collapse it. */
	bool    bTranscriptPinned    = false;
	/** Retracted to the circle. Starts collapsed - the pill is opt-in, not the resting state. */
	bool    bPillCollapsed       = true;

	/**
	 * Two stages back to back: the pill grows outward from the centred circle, and only once it is open
	 * does the badge travel to the leading edge with the contents fading in behind it. Closing unwinds
	 * both. Interrupting mid-flight resumes from where it is.
	 */
	FCurveSequence PillAnim;
	FCurveHandle   PillGrowCurve;
	FCurveHandle   PillSettleCurve;
	bool           bPillAnimTimerRunning = false;
	/** Focus the input as soon as it is actually laid out - see TickPillAnimation. */
	bool           bFocusInputOnOpen     = false;
	/** How many entries the transcript renders; older ones sit behind the "N earlier messages" header. */
	int32   VisibleMessageCap    = 20;
	/** Entries the cap is currently hiding, recomputed on every rebuild. */
	int32   HiddenMessageCount   = 0;

	bool    bIsAgentBusy         = false;

	/** The request DispatchPrompt started; held so Stop can cancel it. Reset when it completes or is cancelled. */
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveRequest;
	/** Bumped on send and on cancel. A completion whose serial no longer matches belongs to an abandoned
	 *  request and must not touch the busy state of a newer one. */
	uint32  RequestSerial        = 0;
	/** Cancel flag shared with the active request's callbacks; readable without the widget (see STheatreAgentChat.h). */
	TSharedPtr<bool, ESPMode::ThreadSafe> ActiveCancelled;
	/** The agent turn the active request holds open (blocks GenAnim bakes); lifecycle as in STheatreAgentChat.h.
	 *  A pending clarification or approval does NOT hold it - the request has completed and the agent is waiting
	 *  on the user; the answer's POST opens a new turn. */
	TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> ActiveTurn;
	double  BusyStartSeconds     = 0.0;
	/** Set by the first `heartbeat` line of the current request. */
	bool    bHeartbeatSeen       = false;
	bool    bStatusAnimRunning   = false;
	bool    bIsDismissing        = false;
	bool    bDismissTimerRunning = false;
	int32   CurrentQuestionIndex = 0;
	/**
	 * The current question was opened from the REVIEW card to change one answer, so answering it returns
	 * straight to review instead of walking forward through the questions after it. Cleared the moment it
	 * is used, and wherever the flow resets, so it can never leak into a fresh set of questions.
	 */
	bool    bReturnToReview      = false;
	int32   StatusTextIndex      = 0;
	int32   CurrentPillMode      = -1;  // tracks active SWidgetSwitcher slot to avoid redundant rebuilds
	float   DismissProgress      = 1.f;
	FString CurrentBusyText;

	TArray<FClarificationQuestion>        PendingClarification;
	TMap<FString, FClarificationAnswer>   ClarificationAnswers;

	/** Which conclusion has its feedback form open; INDEX_NONE when none has. The RATING is not kept
	 *  here - it is written to the entry the moment it is clicked, and the form reads it back from
	 *  there, so the two cannot disagree about what was picked. */
	int32         FeedbackEntryIndex = INDEX_NONE;
	TSet<FString> FeedbackCategories;
	FString       FeedbackText;
	bool          bFeedbackProjectRule = false;

	FSlateBrush  ChatBgBrush;
	/** Transcript chrome: the bubble fill, plus the icon plate behind an agent / user mark. */
	FSlateBrush  BubbleBrush;
	FSlateBrush  AgentIconPlateBrush;
	FSlateBrush  UserIconPlateBrush;
	/** Stadium strip behind the peek line and the Show-chat bar, and the accent count badge. */
	FSlateBrush  BarBrush;
	FSlateBrush  CountBadgeBrush;
	FButtonStyle BarButtonStyle;
	/** The leading badge as a button: same fill as the plate it replaces, with hover/press derived. */
	FButtonStyle PillToggleStyle;
	/** Answer cards: plain and picked. Selection is shown by fill, RECOMMENDED by its own badge. */
	FButtonStyle CardButtonStyle;
	FButtonStyle CardSelectedButtonStyle;
	FSlateBrush  RecommendedBadgeBrush;
	/** Approval bubbles. The destructive pair says "this cannot be undone" through colour alone - there
	 *  is no destructive icon in the set yet, so the glyph is shared with the ordinary variant. */
	FSlateBrush  DestructiveBubbleBrush;
	FSlateBrush  DestructiveIconPlateBrush;
	/** The affirmative accent button - Approve on an approval, Submit on the feedback form. */
	FButtonStyle ApproveButtonStyle;
	/** Conclusion footer and feedback form: flat rating / project-rule buttons, and the chips. */
	FButtonStyle RatingButtonStyle;
	FButtonStyle FeedbackChipStyle;
	FButtonStyle DestructiveApproveButtonStyle;
	FButtonStyle DenyButtonStyle;
	/** "Let the agent decide" - no surface at rest, so it never competes with the cards above it. */
	FButtonStyle AgentChoiceButtonStyle;
	FSlateBrush  QuestionIconPlateBrush;
	/** The review card's surface and row divider, and the pill action button's style. */
	FSlateBrush  ReviewCardBrush;
	FSlateBrush  DividerBrush;
	FButtonStyle ActionButtonStyle;
	/** Review answer rows: flat at rest, filling on hover, so each row reads as editable. */
	FButtonStyle ReviewRowButtonStyle;
	FSlateBrush  InputBgBrush;
	FSlateBrush  ProgressFilledBrush;
	/** Circular plate behind the pill's leading chat icon. */
	FSlateBrush  IconBadgeBrush;
};