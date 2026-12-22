// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Misc/Guid.h"
#include "TheatreAgentChatHistory.generated.h"

UENUM()
enum class ETheatreAgentChatRole : uint8
{
	User,
	Agent,
	System,
};

/**
 * What an entry IS, which is not the same question as who said it.
 *
 * Role already decides the shape of a spoken line - User right, Agent left, System a muted activity
 * line - so a Message needs nothing further. A kind is only added where an entry carries CONTROLS and a
 * state of its own, because those cannot be reconstructed from text.
 */
UENUM()
enum class ETheatreAgentChatKind : uint8
{
	/** A spoken line or an activity line; Role decides which. */
	Message,
	/** The agent asking permission before acting. Carries ApprovalState. */
	Approval,
};

/**
 * Where an approval has got to.
 *
 * This lives on the ENTRY, not on the widget, and that is the whole reason typed entries exist:
 * RebuildTranscript() throws every row away and rebuilds from this list, so anything the widget
 * remembers is gone by the next sync - and an answered approval would come back with live buttons.
 */
UENUM()
enum class ETheatreApprovalState : uint8
{
	Pending,
	Approved,
	Denied,
};

/** The user's verdict on a finished turn. */
UENUM()
enum class ETheatreConclusionRating : uint8
{
	None,
	Liked,
	Disliked,
};

USTRUCT()
struct FTheatreAgentChatEntry
{
	GENERATED_BODY()

	UPROPERTY()
	ETheatreAgentChatKind Kind = ETheatreAgentChatKind::Message;

	UPROPERTY()
	ETheatreAgentChatRole Role = ETheatreAgentChatRole::User;

	/** Which agent produced this, where the event said so. Empty otherwise - never inferred, because an
	 *  agent can speak without identifying itself and a carried-forward name would mislabel it. */
	UPROPERTY()
	FString AgentName;

	UPROPERTY()
	FString Text;

	/** The host's own id for what this entry refers to, quoted back when replying to it. Set on
	 *  approvals and on a concluded turn; empty when the host sent none. */
	UPROPERTY()
	FString EventId;

	// ── Approval only ────────────────────────────────────────────────────────

	/** Irreversible, so the bubble takes the destructive colour scheme. */
	UPROPERTY()
	bool bDestructive = false;

	UPROPERTY()
	ETheatreApprovalState ApprovalState = ETheatreApprovalState::Pending;

	// ── Conclusion ───────────────────────────────────────────────────────────
	//
	// Not a Kind of its own: a conclusion IS the agent message that ended the turn, drawn as an ordinary
	// agent bubble with a footer. A separate kind would duplicate the whole message-rendering path to
	// produce the same bubble.

	/** This agent message ended a turn, so it carries the like/dislike footer. */
	UPROPERTY()
	bool bConcludesTurn = false;

	UPROPERTY()
	ETheatreConclusionRating Rating = ETheatreConclusionRating::None;

	/** Feedback has already been given for this conclusion, so the form does not reopen. */
	UPROPERTY()
	bool bFeedbackGiven = false;
};

/** One step of a run's process card: what it does, who does it, where it has got to. */
USTRUCT()
struct FTheatreProcessStep
{
	GENERATED_BODY()

	UPROPERTY()
	FString Label;

	UPROPERTY()
	FString Agent;

	/** todo, running, done, failed, stopped, or next (waiting for the director's OK). */
	UPROPERTY()
	FString State;

	/** A step the one above it runs by itself (a build's review and fix rounds): drawn under it, indented. */
	UPROPERTY()
	bool bFollow = false;

	/** The running step's latest activity: what it is doing right now ("detect_boxes (17 tool calls)"). */
	UPROPERTY()
	FString Detail;

	/** What a finished step ended with ("1 images read: 19 kinds of things"). */
	UPROPERTY()
	FString Summary;

	/** A finished step's time and cost; -1 when not given. */
	UPROPERTY()
	int32 Seconds = -1;

	UPROPERTY()
	double Usd = -1.0;

	/** When the running step started (unix seconds), for its live timer; 0 when not running. */
	UPROPERTY()
	double StartedAt = 0.0;
};

/**
 * The project pipeline's live process view (the host's `pipeline_card` event): the run's steps, the steps they
 * run by themselves under them, and the current task - the web chat's step card, in the editor. Not a transcript
 * entry: it changes in place for the whole run, and the transcript is not rebuilt while a turn is busy.
 */
USTRUCT()
struct FTheatreProcessCard
{
	GENERATED_BODY()

	UPROPERTY()
	FString RunId;

	UPROPERTY()
	FString Title;

	/** running, waiting, done, failed, stopped. */
	UPROPERTY()
	FString RunState;

	UPROPERTY()
	TArray<FTheatreProcessStep> Steps;

	/** Main steps done, and how many there are (sub-steps not counted). */
	UPROPERTY()
	int32 Done = 0;

	UPROPERTY()
	int32 Total = 0;

	/** One line on what is going on now ("Reading the details is running (Inventory agent): detect_boxes ..."). */
	UPROPERTY()
	FString Footer;

	/** Bumped on every change, so a widget rebuilds only when there is something new. */
	UPROPERTY()
	int32 Revision = 0;
};

DECLARE_MULTICAST_DELEGATE(FOnTheatreAgentChatHistoryChanged);

/**
 * Holds the agent chat panel's persistent state across drawer close/reopen.
 *
 * The Slate widget is destroyed every time the drawer closes; without this
 * subsystem the message log and the conversation id would die with it. The
 * agent host is keyed off `ConversationId`, so keeping it stable here means
 * the host's history and the editor's display stay aligned for the editor's
 * lifetime.
 *
 * Mutations broadcast `OnChanged` so a live widget can sync its visible list
 * — needed when an HTTP reply lands while the drawer was reopened to a new
 * widget instance.
 *
 * Lifetime: editor session. No serialisation across editor restarts (yet).
 */
UCLASS()
class THEATREEDITOR_API UTheatreAgentChatHistory : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/** Stable id sent with every /chat request so the agent host can key its conversation history. */
	const FString& GetConversationId() const { return ConversationId; }

	const TArray<FTheatreAgentChatEntry>& GetEntries() const { return Entries; }

	void Append(ETheatreAgentChatRole Role, const FString& Text);

	/**
	 * Append streamed agent text, coalescing it into the agent message currently being spoken instead
	 * of starting a new one.
	 *
	 * The host sends `assistant_text` as DELTAS - fragments that concatenate into one reply - and then
	 * repeats the finished reply in the `final` event. Routing all of that through plain Append() stores
	 * one entry per fragment plus a duplicate, which renders as one bubble per word.
	 *
	 * Rules: text identical to the message so far is dropped (that is `final` repeating the stream);
	 * otherwise it extends the trailing agent entry, or starts a new one if the last entry is not the
	 * agent's - so a tool call or an error between two replies correctly separates them.
	 */
	void AppendAgentStream(const FString& Text);

	/**
	 * Add the agent's request for permission, as a bubble that waits on the user.
	 *
	 * EventId is the host's id for the request and is what the eventual answer quotes back. A request
	 * whose id repeats one already in the transcript is ignored, so a redelivered event cannot produce a
	 * second set of live buttons for a decision already made.
	 */
	void AppendApproval(const FString& EventId, const FString& AgentName, const FString& Text, bool bDestructive);

	/** Settle an approval. Returns false if the id is unknown or it was already answered - which is what
	 *  stops a double click, or a rebuild mid-flight, from answering the same request twice. */
	bool SetApprovalState(const FString& EventId, ETheatreApprovalState NewState);

	/** The pending approval, if one is waiting. The pill locks while it is - see IsInputReadOnly. */
	const FTheatreAgentChatEntry* FindPendingApproval() const;

	/**
	 * Mark the turn's last agent message as its conclusion, giving it the like/dislike footer.
	 *
	 * Called for a `final` that ENDED the turn - not for `clarification_needed`, where the turn is still
	 * open and waiting on the user, and not after an error. EventId is the host's id for the turn, which
	 * a rating is eventually reported against; it may be empty.
	 *
	 * A no-op when the trailing entry is not the agent's, which is what keeps a turn that ended in a
	 * tool error or produced no reply from hanging a footer on somebody else's message.
	 */
	void MarkTurnConcluded(const FString& EventId);

	/** Record the user's verdict on a concluded turn. Returns false if the index is not a conclusion. */
	bool SetConclusionRating(int32 EntryIndex, ETheatreConclusionRating Rating);

	/** Note that feedback was given, so the form does not offer itself again. */
	bool MarkFeedbackGiven(int32 EntryIndex);

	/** Wipe local display history and rotate the conversation id. The caller is responsible for
	 *  hitting /chat/reset on the host so the host's pending+history dicts also clear. */
	void Clear();

	/** Replace the run's process card (a new run's card replaces the last run's). */
	void SetProcessCard(const FTheatreProcessCard& Card);

	/** Hide the process card. */
	void ClearProcessCard();

	const FTheatreProcessCard& GetProcessCard() const { return ProcessCard; }

	FOnTheatreAgentChatHistoryChanged OnChanged;

private:
	UPROPERTY()
	TArray<FTheatreAgentChatEntry> Entries;

	UPROPERTY()
	FTheatreProcessCard ProcessCard;

	FString ConversationId;
};
