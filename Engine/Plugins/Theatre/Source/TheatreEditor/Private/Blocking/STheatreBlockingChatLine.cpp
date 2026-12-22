// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingChatLine.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreBlockingProposal.h"
#include "Blocking/TheatreRouteEdit.h"
#include "FTheatreAppStyle.h"
#include "TheatreAgentChatShared.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/TheatreAgentChatLook.h"
#include "Widgets/TheatreAgentClarification.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingChatLine"

// Named, not anonymous: TheatreEditor builds in unity blobs, where every anonymous namespace in the blob is one and the
// same, so generic names in one would collide with another file's.
namespace TheatreBlockingChat
{
	enum class ERole : uint8
	{
		User,
		Agent,
		/** A muted activity line: tool calls / results, delegations, errors, request failures (the panels' System rows). */
		Activity,
	};

	struct FEntry
	{
		ERole Role = ERole::User;
		FString Text;
	};

	/** The history store: one per editor session, for the shot it was written on (see the class comment). */
	struct FStore
	{
		FString ShotKey;
		/** The host conversation this shot's chat is (ChatRequest.conversation_id). Its own, never the docked / viewport
		 *  chat's: the host keeps model history and a pending clarification per conversation, so sharing one would mix a
		 *  choreoGRAPH turn into the main chat's memory and let one panel's reply consume the other's questions. New with
		 *  every shot, like the transcript. */
		FString ConversationId;
		TArray<FEntry> Entries;
		/** A `clarification_needed` final's questions, waiting on the user; empty = none. Cleared by the next send. */
		TArray<FClarificationQuestion> PendingClarification;
		/** Picked answers, by question key. */
		TMap<FString, FClarificationAnswer> ClarificationAnswers;
		/** A request is in flight (set by the chat line; the conversation shows the busy row from it). */
		bool bBusy = false;
		double BusyStartSeconds = 0.0;
		/** The host has heartbeated during the current request: the busy row may claim "still working". */
		bool bHeartbeatSeen = false;
		/** Fired after Entries changes (an append, or the clear on a shot change). The conversation view listens. */
		FSimpleMulticastDelegate OnChanged;
		/** The one chat window, while it is open. */
		TWeakPtr<SWindow> Window;
		/** choreoGRAPH's OnExiting, bound while the window is open: it closes the window (a shot change exits the mode). */
		FDelegateHandle ExitingHandle;
	};

	FStore& Store()
	{
		static FStore Instance;
		return Instance;
	}

	/** Scene root + shot id of the current shot (the same pair every Blocking Python call uses); empty = no shot. */
	FString CurrentShotKey()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			return FString();
		}
		FString StagePath, ShotId, Error;
		if (TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, Error))
		{
			FString Full = FPaths::ConvertRelativePathToFull(StagePath);
			FPaths::NormalizeFilename(Full);
			return Full.ToLower() + TEXT("|") + ShotId;
		}
		return Shot->GetPathName();
	}

	/** Clears the history when it was written on another shot. True when it was cleared. */
	bool SyncStoreToCurrentShot()
	{
		FStore& S = Store();
		const FString Key = CurrentShotKey();
		if (Key == S.ShotKey)
		{
			return false;
		}
		S.ShotKey = Key;
		S.ConversationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		S.Entries.Reset();
		S.PendingClarification.Reset();
		S.ClarificationAnswers.Reset();
		S.OnChanged.Broadcast();
		return true;
	}

	/** Append one history row. bBroadcast false when the caller broadcasts once for several rows. */
	void Append(ERole Role, const FString& Text, bool bBroadcast = true)
	{
		FStore& S = Store();
		S.Entries.Add({Role, Text});
		if (bBroadcast)
		{
			S.OnChanged.Broadcast();
		}
	}

	/**
	 * A clarification can be submitted when every required question has an answer and at least one question does - an
	 * all-skipped reply would be an empty prompt (the user can type a reply instead).
	 */
	bool CanSubmitClarification()
	{
		const FStore& S = Store();
		if (S.PendingClarification.IsEmpty() || S.ClarificationAnswers.IsEmpty())
		{
			return false;
		}
		for (const FClarificationQuestion& Q : S.PendingClarification)
		{
			if (!Q.bOptional && !S.ClarificationAnswers.Contains(Q.Key))
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * The choreoGRAPH context, as the agent host's ChatRequest.context (mihira_agents server/app.py ChatContext; the host
	 * cross-checks it in agents/choreograph/context.py - an unknown shot or another stage refuses the turn, cast / selected
	 * / take outside the shot are dropped with a warning). Field names are the host's, verbatim. There is no slot for the
	 * proposal REVISION: proposal_id is a hint, and the agent reads the live revision itself (get_blocking_proposal).
	 *
	 *   surface      "choreograph" - routes the turn to choreoGRAPH inside Jeeves' host (agents/jeeves/router.py).
	 *   stage_path   the live stage actor's root layer (TheatreGenAnim::GetDispatchContext) - the same value the host's
	 *                get_current_usd_stage reads, so its equality check holds.
	 *   shot         the shot id every Blocking Python call takes.
	 *   cast         the tray's whole cast: characters, props and cameras (2026-11-05, lead: the agent sets up vehicles and
	 *                cameras too). The host classifies each through Theatre's list_blocking_cast(bodies=...).
	 *   selected     the selected tab's prim, any body; empty for the Scene tab.
	 *   take         the Route take the tray shows for that prim (UTheatreRouteEditService::GetChosenTakeForPrim);
	 *                omitted when none.
	 *   proposal_id  the open proposal the tray shows (UTheatreBlockingProposalService); omitted when none.
	 *
	 * False + OutError when there is no shot to describe (nothing is sent then).
	 */
	bool BuildContext(const TSharedRef<FJsonObject>& OutContext, FString& OutError)
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			OutError = LOCTEXT("NoShot", "Not sent: no shot is open. choreoGRAPH works on the open shot.").ToString();
			return false;
		}
		FString StagePath, ShotId, DispatchError;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, DispatchError))
		{
			OutError = FText::Format(LOCTEXT("NoShotContext", "Not sent: the shot's stage could not be resolved ({0})."),
				FText::FromString(DispatchError)).ToString();
			return false;
		}

		TArray<TSharedPtr<FJsonValue>> Cast;
		FString Selected;
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			// 2026-11-05: characters, props AND cameras (the host classifies each with list_blocking_cast(bodies=...)
			// and drops the scene camera / anything outside the shot with a warning).
			for (const FString& Prim : Mode->GetCast())
			{
				Cast.Add(MakeShared<FJsonValueString>(Prim));
			}
			Selected = Mode->GetState().SelectedTab;	// empty for the Scene tab
		}
		TArray<TSharedPtr<FJsonValue>> SelectedArr;
		if (!Selected.IsEmpty())
		{
			SelectedArr.Add(MakeShared<FJsonValueString>(Selected));
		}

		FString Take;
		if (!Selected.IsEmpty())
		{
			if (const UTheatreRouteEditService* Routes = UTheatreRouteEditService::Get())
			{
				Take = Routes->GetChosenTakeForPrim(Shot, Selected);
			}
		}

		FString ProposalId;
		if (const UTheatreBlockingProposalService* Proposals = UTheatreBlockingProposalService::Get())
		{
			const FTheatreProposalView& View = Proposals->GetView();
			if (View.bValid)
			{
				ProposalId = View.ProposalId;
			}
		}

		OutContext->SetStringField(TEXT("surface"), TEXT("choreograph"));
		OutContext->SetStringField(TEXT("stage_path"), StagePath);
		OutContext->SetStringField(TEXT("shot"), ShotId);
		OutContext->SetArrayField(TEXT("cast"), Cast);
		OutContext->SetArrayField(TEXT("selected"), SelectedArr);
		if (!Take.IsEmpty())
		{
			OutContext->SetStringField(TEXT("take"), Take);
		}
		if (!ProposalId.IsEmpty())
		{
			OutContext->SetStringField(TEXT("proposal_id"), ProposalId);
		}
		return true;
	}

	/**
	 * A `proposed` final: the agent left a proposal in the tray. The tray already follows it - every proposal op notifies
	 * the editor (theatre_py _blocking_proposal._notify -> UTheatreBlockingProposalLibrary::NotifyProposalChanged ->
	 * UTheatreBlockingProposalService::HandleNotify -> RequestRefresh -> the panel and the ghosts). This asks the SAME
	 * service for one more coalesced re-read, in case a notification was lost (the notifier never fails its op, it only
	 * prints). Next tick, like HandleNotify: never re-enter Python from inside an HTTP callback.
	 */
	void ScheduleProposalRefresh()
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
		{
			if (UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get())
			{
				Service->RequestRefresh();
			}
			return false;
		}), 0.f);
	}

	/** Per-request stream state, shared by the request's progress and completion callbacks. */
	struct FStreamState
	{
		TheatreAgentChatShared::FNdjsonCursor Cursor;
		TSharedPtr<FJsonObject> PendingClarification;
		/** Set by a `heartbeat` line; the progress callback moves it into the store. */
		bool bSawHeartbeat = false;
		/** This request's agent turn; a terminal line ends it (EndTurnIfTerminal). */
		TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn;
		/** The store's shot key at send. A reply for a conversation the store has since cleared writes nothing. */
		FString ShotKey;
		/** The agent bubble this request's assistant_text is growing; it closes as soon as anything else is appended. */
		int32 OpenAgentIndex = INDEX_NONE;
	};

	/** One NDJSON event -> history rows (the same event vocabulary as the docked / viewport chats). */
	void HandleStreamEvent(const TSharedPtr<FJsonObject>& Event, FStreamState& State)
	{
		TheatreAgentChatShared::EndTurnIfTerminal(Event, State.Turn);
		if (!Event.IsValid() || Store().ShotKey != State.ShotKey)
		{
			return;
		}

		FString Type;
		Event->TryGetStringField(TEXT("type"), Type);

		if (Type == TEXT("heartbeat"))
		{
			// Keep-alive: no history row. Any OTHER unknown type falls through every branch and is ignored.
			State.bSawHeartbeat = true;
		}
		else if (Type == TEXT("assistant_text"))
		{
			// The viewport chat's rule (UTheatreAgentChatHistory::AppendAgentStream): consecutive text grows this request's
			// open agent bubble, so a host that streams deltas (the mock server does) reads as one message. The real host
			// sends one whole block per model response (core/loop.py _emit_text), separated by tool lines - one bubble each.
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			if (Text.IsEmpty())
			{
				return;
			}
			FStore& S = Store();
			if (S.Entries.IsValidIndex(State.OpenAgentIndex) && State.OpenAgentIndex == S.Entries.Num() - 1)
			{
				S.Entries[State.OpenAgentIndex].Text += Text;
				S.OnChanged.Broadcast();
			}
			else if (!Text.TrimStartAndEnd().IsEmpty())
			{
				Append(ERole::Agent, Text);
				State.OpenAgentIndex = S.Entries.Num() - 1;
			}
		}
		else if (Type == TEXT("tool_call"))
		{
			Append(ERole::Activity, TheatreAgentChatShared::FormatToolCallLine(Event));
		}
		else if (Type == TEXT("tool_result"))
		{
			Append(ERole::Activity, TheatreAgentChatShared::FormatToolResultLine(Event));
		}
		else if (Type == TEXT("delegate"))
		{
			Append(ERole::Activity, TheatreAgentChatShared::FormatDelegateLine(Event));
		}
		else if (Type == TEXT("ask_user"))
		{
			// As both panels: shown, not answerable mid-turn from here (no reply channel is wired in any panel).
			FString Question;
			Event->TryGetStringField(TEXT("question"), Question);
			if (!Question.IsEmpty())
			{
				Append(ERole::Agent, Question);
			}
		}
		else if (Type == TEXT("final"))
		{
			// The conclusion. Skipped when it only repeats the last agent bubble (the viewport chat's rule: a final normally
			// repeats the streamed text). Unlike the viewport, a DIFFERENT final is its own bubble rather than glued onto the
			// last one - the host's final is the summary (+ the Accept line), not a continuation of the prose.
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			const TArray<FEntry>& Entries = Store().Entries;
			const bool bRepeat = Entries.Num() > 0 && Entries.Last().Role == ERole::Agent
				&& Entries.Last().Text.TrimStartAndEnd() == Text.TrimStartAndEnd();
			if (!Text.TrimStartAndEnd().IsEmpty() && !bRepeat)
			{
				Append(ERole::Agent, Text);
			}

			FString Status;
			Event->TryGetStringField(TEXT("status"), Status);
			if (Status == TEXT("clarification_needed"))
			{
				const TSharedPtr<FJsonObject>* ClarObj = nullptr;
				if (Event->TryGetObjectField(TEXT("clarification"), ClarObj) && ClarObj && ClarObj->IsValid())
				{
					State.PendingClarification = *ClarObj;
				}
			}
			else if (Status == TEXT("proposed"))
			{
				// doc 86 UE1: the proposal is in the tray as ghosts; the final's text already ends with the host's
				// "Press Accept in the choreoGRAPH tray ..." line.
				ScheduleProposalRefresh();
			}
		}
		else if (Type == TEXT("error"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			Append(ERole::Activity, Text.IsEmpty() ? LOCTEXT("HostErrorNoText", "The agent host reported an error.").ToString() : Text);
		}
	}

	void DrainAvailable(const FHttpResponsePtr& Response, FStreamState& State)
	{
		TheatreAgentChatShared::DrainNdjson(Response, State.Cursor,
			[&State](const TSharedPtr<FJsonObject>& Event) { HandleStreamEvent(Event, State); });
	}

	/**
	 * Chat window client size. Wider than the ~460 first asked for, because both rows have a hard floor: the pill is
	 * 466 wide at its narrowest (card padding 16 + badge 42 + input gaps 16 + input padding 24 + InputMinWidth 280 +
	 * Send 88), and a full-width bubble is 470 (padding 20 + icon 22 + gap 8 + BubbleMaxTextWidth 420). Plus the panel's
	 * own 24 of padding and the scrollbar, 520 is the narrowest width at which neither is clipped - so it is also the
	 * minimum the window can be resized to.
	 */
	constexpr float ChatWindowWidth = 520.f;
	constexpr float ChatWindowHeight = 380.f;
	constexpr float ChatWindowMinHeight = 240.f;

	/** Gap between the conversation and the chat line - the viewport chat's gap between its transcript and its pill. */
	constexpr float ChatLineGap = 8.f;

	/** Clarification option buttons: the viewport cards' radius with tighter padding - wrapping chips, not a card row. */
	constexpr float OptionRadius = 10.f;
	const FMargin OptionPadding(12.f, 6.f);

	/** Drop the store's hold on the window and stop listening for choreoGRAPH's exit. Safe inside OnExiting's broadcast. */
	void ForgetWindow()
	{
		FStore& S = Store();
		S.Window.Reset();
		if (S.ExitingHandle.IsValid())
		{
			if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
			{
				Mode->OnExiting.Remove(S.ExitingHandle);
			}
			S.ExitingHandle.Reset();
		}
	}
}

/**
 * The window's conversation: the viewport chat's transcript, row for row - the same bubbles, icon plates, wrap width
 * and row spacing (all TheatreAgentChatLook); tool calls, delegations and errors are its muted activity lines. Below
 * the rows: the busy line while a request runs, and a pending clarification's questions with their options. Rebuilds
 * on every store change, so it follows the conversation live, and scrolls to the newest message each time.
 */
class STheatreBlockingChatConversation : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatConversation) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& /*InArgs*/)
	{
		namespace Look = TheatreAgentChatLook;

		BubbleBrush = Look::MakeBubbleBrush();
		AgentIconPlateBrush = Look::MakeAgentIconPlateBrush();
		UserIconPlateBrush = Look::MakeUserIconPlateBrush();

		OptionStyle = FTheatreAppStyle::MakeRoundedButtonStyle(Look::Col("Theatre.Colours.ButtonDefault"), TheatreBlockingChat::OptionRadius);
		OptionStyle.SetNormalPadding(TheatreBlockingChat::OptionPadding).SetPressedPadding(TheatreBlockingChat::OptionPadding);
		// Picked = the accent-tinted fill the badge plates use, so "chosen" reads in the same accent as "the agent".
		OptionSelectedStyle = FTheatreAppStyle::MakeRoundedButtonStyle(Look::IconBadgeFill(), TheatreBlockingChat::OptionRadius);
		OptionSelectedStyle.SetNormalPadding(TheatreBlockingChat::OptionPadding).SetPressedPadding(TheatreBlockingChat::OptionPadding);

		ChildSlot
		[
			SAssignNew(Scroller, SScrollBox)
		];

		ChangedHandle = TheatreBlockingChat::Store().OnChanged.AddSP(this, &STheatreBlockingChatConversation::Rebuild);
		Rebuild();
	}

	virtual ~STheatreBlockingChatConversation() override
	{
		TheatreBlockingChat::Store().OnChanged.Remove(ChangedHandle);
	}

private:
	void Rebuild()
	{
		namespace Look = TheatreAgentChatLook;
		using TheatreBlockingChat::ERole;

		if (!Scroller.IsValid())
		{
			return;
		}
		Scroller->ClearChildren();

		const TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
		if (S.Entries.Num() == 0 && !S.bBusy && S.PendingClarification.IsEmpty())
		{
			// Empty shot: say what the window is for, in the activity-line treatment so it does not read as a message.
			Scroller->AddSlot()
			.Padding(Look::TranscriptRowPadding)
			[
				Look::MakeActivityLine(LOCTEXT("EmptyHistory", "Nothing said in this shot yet. Tell choreoGRAPH what the cast should do, e.g. \"Bro walks to the door, waits two seconds facing Paler, then runs to the car.\"").ToString())
			];
			return;
		}

		for (const TheatreBlockingChat::FEntry& Entry : S.Entries)
		{
			if (Entry.Role == ERole::Activity)
			{
				Scroller->AddSlot()
				.Padding(Look::TranscriptRowPadding)
				[
					Look::MakeActivityLine(Entry.Text)
				];
				continue;
			}
			const bool bIsUser = Entry.Role == ERole::User;
			Scroller->AddSlot()
			.Padding(Look::TranscriptRowPadding)
			[
				Look::MakeBubbleRow(bIsUser, &BubbleBrush, bIsUser ? &UserIconPlateBrush : &AgentIconPlateBrush,
					Look::MakeBubbleText(Entry.Text))
			];
		}

		if (S.bBusy)
		{
			// Bound, so the elapsed count ticks without a rebuild. Claims liveness only once the host has heartbeated.
			Scroller->AddSlot()
			.Padding(Look::TranscriptRowPadding)
			[
				SNew(SBox)
				.Padding(FMargin(Look::BubbleIconSize + Look::BubbleIconGap, 2.f, 0.f, 2.f))
				[
					SNew(STextBlock)
					.Font(Look::Font("Theatre.Font.BodyItalic"))
					.ColorAndOpacity(Look::TextMuted())
					.Text_Lambda([]()
					{
						const TheatreBlockingChat::FStore& Now = TheatreBlockingChat::Store();
						if (Now.bHeartbeatSeen)
						{
							return FText::Format(LOCTEXT("StillWorking", "Still working ({0}s)"),
								FText::AsNumber(FMath::FloorToInt(FPlatformTime::Seconds() - Now.BusyStartSeconds)));
						}
						return LOCTEXT("Thinking", "Thinking...");
					})
				]
			];
		}
		else if (!S.PendingClarification.IsEmpty())
		{
			AddClarification(S);
		}

		Scroller->ScrollToEnd();
	}

	/** The pending clarification: each question, then its options as chips; a click picks (or un-picks) the answer. */
	void AddClarification(const TheatreBlockingChat::FStore& S)
	{
		namespace Look = TheatreAgentChatLook;

		const int32 Count = S.PendingClarification.Num();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FClarificationQuestion& Q = S.PendingClarification[Index];
			const FClarificationAnswer* Answer = S.ClarificationAnswers.Find(Q.Key);

			FString Heading = Count > 1 ? FString::Printf(TEXT("%d/%d  %s"), Index + 1, Count, *Q.QuestionText) : Q.QuestionText;
			if (Q.bOptional)
			{
				Heading += LOCTEXT("OptionalSuffix", "  (optional)").ToString();
			}

			const TSharedRef<SWrapBox> Options = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
			for (const FClarificationOption& Option : Q.Options)
			{
				const bool bPicked = Answer && !Answer->bAgentChoice && Answer->Value == Option.Value;
				FString Label = Option.Label;
				if (Option.bRecommended)
				{
					Label += LOCTEXT("RecommendedSuffix", "  (recommended)").ToString();
				}
				Options->AddSlot()
				[
					MakeOptionButton(Label, Option.Description, bPicked, Q.Key, FClarificationAnswer{Option.Value, Option.Label, false})
				];
			}
			if (Q.bAllowAgentChoice)
			{
				const FString AgentChoice = LOCTEXT("AgentChoice", "Let the agent decide").ToString();
				Options->AddSlot()
				[
					MakeOptionButton(AgentChoice, FString(), Answer && Answer->bAgentChoice, Q.Key, FClarificationAnswer{FString(), AgentChoice, true})
				];
			}

			Scroller->AddSlot()
			.Padding(FMargin(Look::BubbleIconSize + Look::BubbleIconGap, 6.f, 0.f, 2.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 0.f, 0.f, 4.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(Heading))
					.Font(Look::Font("Theatre.Font.Body"))
					.ColorAndOpacity(Look::TextPrimary())
					.WrapTextAt(Look::BubbleMaxTextWidth)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					Options
				]
			];
		}

		Scroller->AddSlot()
		.Padding(Look::TranscriptRowPadding)
		[
			Look::MakeActivityLine(LOCTEXT("ClarificationHint", "Pick your answers, then press Submit - or type a reply instead.").ToString())
		];
	}

	TSharedRef<SWidget> MakeOptionButton(const FString& Label, const FString& Description, bool bPicked, const FString& Key,
		const FClarificationAnswer& Pick)
	{
		namespace Look = TheatreAgentChatLook;

		return SNew(SButton)
			.ButtonStyle(bPicked ? &OptionSelectedStyle : &OptionStyle)
			.IsFocusable(false)
			.ToolTipText(Description.IsEmpty() ? FText::GetEmpty() : FText::FromString(Description))
			.OnClicked_Lambda([Key, Pick, bPicked]()
			{
				// Clicking the picked option again un-picks it (how an optional question goes back to skipped).
				TheatreBlockingChat::FStore& Now = TheatreBlockingChat::Store();
				if (bPicked)
				{
					Now.ClarificationAnswers.Remove(Key);
				}
				else
				{
					Now.ClarificationAnswers.Add(Key, Pick);
				}
				Now.OnChanged.Broadcast();
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(Look::Font("Theatre.Font.Label"))
				.ColorAndOpacity(bPicked ? FSlateColor(Look::Accent()) : Look::TextPrimary())
			];
	}

	TSharedPtr<SScrollBox> Scroller;
	FDelegateHandle ChangedHandle;

	FSlateBrush BubbleBrush;
	FSlateBrush AgentIconPlateBrush;
	FSlateBrush UserIconPlateBrush;
	FButtonStyle OptionStyle;
	FButtonStyle OptionSelectedStyle;
};

/**
 * The whole window body: one transcript-surface panel (the viewport chat's ChatBox tone and padding, square here
 * because it fills the window) with the conversation filling it and the chat line pinned at the bottom.
 */
class STheatreBlockingChatWindowBody : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingChatWindowBody) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& /*InArgs*/)
	{
		namespace Look = TheatreAgentChatLook;

		PanelBrush = FTheatreAppStyle::MakeRoundedBrush(Look::Surface(), 0.f);

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(&PanelBrush)
			.Padding(FMargin(12.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(STheatreBlockingChatConversation)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, TheatreBlockingChat::ChatLineGap, 0.f, 0.f))
				[
					SAssignNew(Line, STheatreBlockingChatLine)
				]
			]
		];
	}

	TSharedPtr<SWidget> GetInputWidget() const
	{
		return Line.IsValid() ? Line->GetInputWidget() : nullptr;
	}

private:
	TSharedPtr<STheatreBlockingChatLine> Line;
	FSlateBrush PanelBrush;
};

// --- The window ------------------------------------------------------------------------------------------------------

void FTheatreBlockingChatWindow::OpenOrFocus()
{
	TheatreBlockingChat::SyncStoreToCurrentShot();

	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
	if (const TSharedPtr<SWindow> Existing = S.Window.Pin())
	{
		if (Existing->IsWindowMinimized())
		{
			Existing->Restore();
		}
		Existing->BringToFront(/*bForce*/ true);
		return;
	}

	TSharedRef<STheatreBlockingChatWindowBody> Body = SNew(STheatreBlockingChatWindowBody);

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("ChatWindowTitle", "choreoGRAPH agent"))
		.ClientSize(FVector2D(TheatreBlockingChat::ChatWindowWidth, TheatreBlockingChat::ChatWindowHeight))
		.MinWidth(TheatreBlockingChat::ChatWindowWidth)
		.MinHeight(TheatreBlockingChat::ChatWindowMinHeight)
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true)
		[
			Body
		];

	// Every activation (first show, and each BringToFront from the tray button) lands the caret in the input.
	Window->SetWidgetToFocusOnActivate(Body->GetInputWidget());

	// Closed from its own chrome (or with the editor): forget it, so the next press opens a fresh one. Only if it is
	// still THE window - Close() has already forgotten it, and this callback runs a tick later, after which a newer
	// window may be the one the store holds.
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([](const TSharedRef<SWindow>& Closed)
	{
		if (TheatreBlockingChat::Store().Window.HasSameObject(&Closed.Get()))
		{
			TheatreBlockingChat::ForgetWindow();
		}
	}));

	// The window belongs to the shot, and a shot change exits choreoGRAPH - so exiting closes it.
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		S.ExitingHandle = Mode->OnExiting.AddStatic(&FTheatreBlockingChatWindow::Close);
	}

	// A native child of the editor's root window, so it stays above the editor instead of dropping behind it the moment
	// the user clicks back into the tray. Falls back to a plain top-level window (the log window's pattern).
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	if (Root.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, Root.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
	S.Window = Window;
}

void FTheatreBlockingChatWindow::Close()
{
	const TSharedPtr<SWindow> Window = TheatreBlockingChat::Store().Window.Pin();
	TheatreBlockingChat::ForgetWindow();
	if (Window.IsValid())
	{
		// Destruction is deferred to Slate's next tick.
		Window->RequestDestroyWindow();
	}
}

// --- The chat line ---------------------------------------------------------------------------------------------------

void STheatreBlockingChatLine::Construct(const FArguments& /*InArgs*/)
{
	namespace Look = TheatreAgentChatLook;

	InputBgBrush = Look::MakeInputBrush();
	IconBadgeBrush = FTheatreAppStyle::MakeRoundedBrush(Look::IconBadgeFill(), Look::IconBadgeRadius);
	ActionButtonStyle = Look::MakeActionButtonStyle();

	// The pill, as STheatreViewportAgentChat builds it once open: the stadium card, the badge settled at the leading
	// edge, the input well, then the action button. No collapse control - the badge here is a plain plate. Above it, only
	// while sending is blocked, one muted line saying why.
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(Look::PillPaddingH, 0.f, Look::PillPaddingH, 6.f))
		[
			SNew(STextBlock)
			.Visibility(this, &STheatreBlockingChatLine::GetBlockedReasonVisibility)
			.Text(this, &STheatreBlockingChatLine::GetBlockedReason)
			.Font(Look::Font("Theatre.Font.BodyItalic"))
			.ColorAndOpacity(Look::TextMuted())
			.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreOverlayCard)
			.CornerRadius(Look::PillHeight * 0.5f)
			.Padding(FMargin(Look::PillPaddingH, Look::PillPaddingV))
			[
				SNew(SBox)
				.HeightOverride(Look::PillContentHeight)
				[
					SNew(SHorizontalBox)

					// Leading chat-icon badge.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(Look::BadgeSettledPadding)
					[
						SNew(SBox)
						.WidthOverride(Look::IconBadgeSize)
						.HeightOverride(Look::IconBadgeSize)
						[
							SNew(SBorder)
							.BorderImage(&IconBadgeBrush)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.Padding(FMargin(0.f))
							[
								SNew(SImage)
								.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Chat"))
								.DesiredSizeOverride(FVector2D(Look::IconBadgeGlyph, Look::IconBadgeGlyph))
								.ColorAndOpacity(FSlateColor(Look::Accent()))
							]
						]
					]

					// Input well.
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					.Padding(Look::InputSlotPadding)
					[
						SNew(SBorder)
						.BorderImage(&InputBgBrush)
						.Padding(Look::InputPadding)
						[
							SNew(SBox)
							.MinDesiredWidth(Look::InputMinWidth)
							[
								SAssignNew(InputBox, SEditableText)
								.HintText_Lambda([]()
								{
									return TheatreBlockingChat::Store().PendingClarification.IsEmpty()
										? LOCTEXT("InputHint", "Direct the cast...")
										: LOCTEXT("ClarificationInputHint", "Pick answers above and press Submit, or type a reply...");
								})
								.Font(Look::Font("Theatre.Font.Body"))
								.ColorAndOpacity(Look::TextPrimary())
								// Keep the caret here after Enter, so the next message can be typed straight away.
								.ClearKeyboardFocusOnCommit(false)
								.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitMethod)
								{
									// Enter sends (or submits); it never Stops - that is the button's job alone.
									if (CommitMethod == ETextCommit::OnEnter && !TheatreBlockingChat::Store().bBusy && IsActionEnabled())
									{
										HandleActionClicked();
									}
								})
							]
						]
					]

					// Send / Submit / Stop.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.MinDesiredWidth(Look::ActionButtonMinWidth)
						[
							SNew(SButton)
							.ButtonStyle(&ActionButtonStyle)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.IsFocusable(false)
							.IsEnabled(this, &STheatreBlockingChatLine::IsActionEnabled)
							.ToolTipText(this, &STheatreBlockingChatLine::GetActionToolTip)
							.OnClicked(this, &STheatreBlockingChatLine::HandleActionClicked)
							[
								SNew(STextBlock)
								.Text(this, &STheatreBlockingChatLine::GetActionLabel)
								.Font(Look::Font("Theatre.Font.Label"))
								.ColorAndOpacity(Look::TextPrimary())
							]
						]
					]
				]
			]
		]
	];
}

STheatreBlockingChatLine::~STheatreBlockingChatLine()
{
	// Closing the window (its chrome, choreoGRAPH exiting, a shot change) is a Stop, as closing the docked panel is: a
	// request outliving its window would have no Stop anywhere and would keep the bake lock until the host finished.
	const bool bHadRequest = ActiveRequest.IsValid();
	CancelRequest(/*bReport*/ false);
	if (bHadRequest)
	{
		// No broadcast: the conversation is being torn down with this window. A reopened window reads it from the store.
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity,
			LOCTEXT("StoppedByClose", "Request stopped: the window was closed. Work the agent already did is not undone.").ToString(),
			/*bBroadcast*/ false);
	}
}

TSharedPtr<SWidget> STheatreBlockingChatLine::GetInputWidget() const
{
	return InputBox;
}

bool STheatreBlockingChatLine::HasTypedInput() const
{
	return InputBox.IsValid() && !InputBox->GetText().ToString().TrimStartAndEnd().IsEmpty();
}

FText STheatreBlockingChatLine::GetBlockedReason() const
{
	// The bake lock, from the agent's side: the same check TheatreAgentBridge's /exec refuses on. While a Play / Record
	// batch (or a console bake) runs, every agent tool call would be refused anyway, and a new turn must not start.
	if (TheatreAgentActivity::IsGenAnimBakeRunning())
	{
		return LOCTEXT("BlockedByBake", "A bake is running (Play / Record) - sending resumes when it finishes.");
	}
	return FText::GetEmpty();
}

EVisibility STheatreBlockingChatLine::GetBlockedReasonVisibility() const
{
	return GetBlockedReason().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

bool STheatreBlockingChatLine::IsActionEnabled() const
{
	if (TheatreBlockingChat::Store().bBusy)
	{
		return true;	// Stop
	}
	if (!GetBlockedReason().IsEmpty())
	{
		return false;
	}
	return HasTypedInput() || TheatreBlockingChat::CanSubmitClarification();
}

FText STheatreBlockingChatLine::GetActionLabel() const
{
	if (TheatreBlockingChat::Store().bBusy)
	{
		return LOCTEXT("StopLabel", "Stop");
	}
	if (!HasTypedInput() && !TheatreBlockingChat::Store().PendingClarification.IsEmpty())
	{
		return LOCTEXT("SubmitLabel", "Submit");
	}
	return LOCTEXT("SendLabel", "Send");
}

FText STheatreBlockingChatLine::GetActionToolTip() const
{
	if (TheatreBlockingChat::Store().bBusy)
	{
		return LOCTEXT("StopTip", "Abort the request. Work the agent already did is not undone.");
	}
	const FText Blocked = GetBlockedReason();
	if (!Blocked.IsEmpty())
	{
		return Blocked;
	}
	return FText::GetEmpty();
}

FReply STheatreBlockingChatLine::HandleActionClicked()
{
	if (TheatreBlockingChat::Store().bBusy)
	{
		CancelRequest(/*bReport*/ true);
		return FReply::Handled();
	}
	if (!IsActionEnabled())
	{
		return FReply::Handled();
	}
	if (HasTypedInput())
	{
		SendTyped();
	}
	else
	{
		SubmitClarification();
	}
	return FReply::Handled();
}

void STheatreBlockingChatLine::SendTyped()
{
	const FString Prompt = InputBox->GetText().ToString().TrimStartAndEnd();

	// A shot change since the last send clears the old shot's conversation first.
	TheatreBlockingChat::SyncStoreToCurrentShot();
	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();

	// REVIEW FIX (2026-10-14, as SubmitClarification): the context FIRST. With no shot open / no resolvable stage nothing can be
	// sent, so nothing is cleared - the typed text and any open questions stay, and the reason is said.
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	FString ContextError;
	if (!TheatreBlockingChat::BuildContext(Context, ContextError))
	{
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity, ContextError, /*bBroadcast*/ false);
		S.OnChanged.Broadcast();
		return;
	}

	InputBox->SetText(FText::GetEmpty());
	// A typed message answers an open clarification in prose: the host passes a message that is not a card reply
	// through to the agent as-is (server/app.py expand_answers), with the questions in its own history.
	S.PendingClarification.Reset();
	S.ClarificationAnswers.Reset();
	TheatreBlockingChat::Append(TheatreBlockingChat::ERole::User, Prompt, /*bBroadcast*/ false);
	SendToAgentWithContext(Prompt, Context);
	S.OnChanged.Broadcast();
}

void STheatreBlockingChatLine::SubmitClarification()
{
	// Cleared (with its questions) if the shot changed under it: then there is nothing left to answer.
	TheatreBlockingChat::SyncStoreToCurrentShot();
	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
	if (!TheatreBlockingChat::CanSubmitClarification())
	{
		return;
	}

	// REVIEW FIX (2026-10-14): the context FIRST. With no shot open, or a stage that cannot be resolved, nothing can be sent - so
	// nothing changes: the questions and the picked chips stay up to be submitted once it can, and the reason is said. (Before, the
	// Q&A rows were written and the clarification cleared, then SendToAgent refused: the answers showed but never went out, and the
	// questions were gone.)
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	FString ContextError;
	if (!TheatreBlockingChat::BuildContext(Context, ContextError))
	{
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity, ContextError, /*bBroadcast*/ false);
		S.OnChanged.Broadcast();
		return;
	}

	// As the viewport chat's SubmitClarificationAnswers: the transcript gets each question as the agent asked it and
	// each answer by LABEL (what the user saw themselves choose); the wire gets `key: value` lines, values only.
	FString Wire;
	for (const FClarificationQuestion& Q : S.PendingClarification)
	{
		const FClarificationAnswer* Answer = S.ClarificationAnswers.Find(Q.Key);
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Agent, Q.QuestionText, /*bBroadcast*/ false);
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::User,
			Answer ? Answer->Label : LOCTEXT("SkippedAnswer", "Skipped").ToString(), /*bBroadcast*/ false);
		if (Answer)
		{
			TheatreAgentClarification::AppendAnswerLine(Wire, Q.Key, *Answer);
		}
	}
	S.PendingClarification.Reset();
	S.ClarificationAnswers.Reset();

	SendToAgentWithContext(Wire, Context);
	S.OnChanged.Broadcast();
}

void STheatreBlockingChatLine::CancelRequest(bool bReport)
{
	// Serial first: CancelRequest may fire the completion delegate re-entrantly, and that delegate must see itself as
	// stale. The cancel flag is what the completion checks when this runs from the destructor (no weak pin then).
	++RequestSerial;
	if (ActiveCancelled.IsValid())
	{
		*ActiveCancelled = true;
		ActiveCancelled.Reset();
	}
	if (ActiveRequest.IsValid())
	{
		ActiveRequest->CancelRequest();
		ActiveRequest.Reset();
	}
	// Stopping ends the turn: the host may still be finishing a tool call, but nothing here will wait for it, and the
	// bridge refuses any call that lands after a bake starts.
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
		ActiveTurn.Reset();
	}

	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
	const bool bWasBusy = S.bBusy;
	S.bBusy = false;
	S.bHeartbeatSeen = false;
	if (bReport && bWasBusy)
	{
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity,
			LOCTEXT("Stopped", "Request stopped. Work the agent already did is not undone.").ToString());
	}
}

void STheatreBlockingChatLine::SendToAgent(const FString& Prompt)
{
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	FString ContextError;
	if (!TheatreBlockingChat::BuildContext(Context, ContextError))
	{
		// The caller broadcasts.
		TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity, ContextError, /*bBroadcast*/ false);
		return;
	}
	SendToAgentWithContext(Prompt, Context);
}

void STheatreBlockingChatLine::SendToAgentWithContext(const FString& Prompt, const TSharedRef<FJsonObject>& Context)
{
	TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();

	if (S.ConversationId.IsEmpty())
	{
		S.ConversationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}

	// The host's ChatRequest: the panels' {prompt, conversation_id} plus `context`. No `agent` field - Jeeves' host
	// routes the "choreograph" surface itself (agents/jeeves/router.py), so Jeeves stays the only caller.
	const TSharedRef<FJsonObject> BodyObj = MakeShared<FJsonObject>();
	BodyObj->SetStringField(TEXT("prompt"), Prompt);
	BodyObj->SetStringField(TEXT("conversation_id"), S.ConversationId);
	BodyObj->SetObjectField(TEXT("context"), Context);
	FString Body;
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Body);
		FJsonSerializer::Serialize(BodyObj, Writer);
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = TheatreAgentChatShared::CreateChatRequest();
	Request->SetContentAsString(Body);
	const FString Url = Request->GetURL();

	TSharedPtr<TheatreBlockingChat::FStreamState, ESPMode::ThreadSafe> State = MakeShared<TheatreBlockingChat::FStreamState, ESPMode::ThreadSafe>();
	State->ShotKey = S.ShotKey;

	// Opens the agent turn that blocks bakes (Play / Record refuse while it is open). The action button is Stop while
	// busy, so a previous turn should already be closed; close it anyway rather than let a stray handle hold the lock.
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
	}
	const TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn = FTheatreAgentTurn::Begin(TheatreAgentChatShared::BlockingChatTurnSource());
	ActiveTurn = Turn;
	State->Turn = Turn;

	TWeakPtr<STheatreBlockingChatLine> WeakSelf = StaticCastSharedRef<STheatreBlockingChatLine>(AsShared());
	const uint32 Serial = ++RequestSerial;
	ActiveRequest = Request;
	TSharedPtr<bool, ESPMode::ThreadSafe> Cancelled = MakeShared<bool, ESPMode::ThreadSafe>(false);
	ActiveCancelled = Cancelled;

	S.bBusy = true;
	S.bHeartbeatSeen = false;
	S.BusyStartSeconds = FPlatformTime::Seconds();

	// HTTP delegates complete on the game thread (the engine's default), as the docked / viewport chats rely on too, so
	// the store and the widgets are only ever touched there.
	Request->OnRequestProgress64().BindLambda(
		[WeakSelf, State, Serial, Cancelled](FHttpRequestPtr Req, uint64 /*BytesSent*/, uint64 /*BytesReceived*/)
		{
			if (*Cancelled)
			{
				return;
			}
			TSharedPtr<STheatreBlockingChatLine> Live = WeakSelf.Pin();
			if (Live.IsValid() && Live->RequestSerial != Serial)
			{
				return;	// abandoned by Stop
			}
			TheatreBlockingChat::DrainAvailable(Req->GetResponse(), *State);
			if (State->bSawHeartbeat)
			{
				State->bSawHeartbeat = false;
				if (TheatreBlockingChat::Store().ShotKey == State->ShotKey)
				{
					TheatreBlockingChat::Store().bHeartbeatSeen = true;	// the busy line is bound; no rebuild needed
				}
			}
		});

	Request->OnProcessRequestComplete().BindLambda(
		[WeakSelf, State, Serial, Cancelled, Turn, Url](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
			// Every completion - success, HTTP error, connection failure, idle/total timeout, cancel - ends this request's
			// turn, before any early-out below. Idempotent with the `final`/`error`/Stop/destructor ends.
			Turn->End();

			if (*Cancelled)
			{
				return;	// stopped, or the window closed; CancelRequest already settled the store
			}
			TSharedPtr<STheatreBlockingChatLine> Live = WeakSelf.Pin();
			if (Live.IsValid() && Live->RequestSerial != Serial)
			{
				return;	// abandoned by Stop
			}

			// Final flush - any line that arrived in the very last chunk, with or without its trailing newline.
			TheatreBlockingChat::DrainAvailable(Response, *State);
			TheatreAgentChatShared::FlushNdjsonTail(State->Cursor,
				[&State](const TSharedPtr<FJsonObject>& Event) { TheatreBlockingChat::HandleStreamEvent(Event, *State); });

			if (Live.IsValid())
			{
				Live->ActiveRequest.Reset();
				Live->ActiveTurn.Reset();
				Live->ActiveCancelled.Reset();
			}

			TheatreBlockingChat::FStore& S = TheatreBlockingChat::Store();
			S.bBusy = false;
			S.bHeartbeatSeen = false;
			if (S.ShotKey != State->ShotKey)
			{
				S.OnChanged.Broadcast();
				return;	// the conversation this answered was cleared (shot change); nothing of it may land in the new one
			}

			if (State->PendingClarification.IsValid())
			{
				S.ClarificationAnswers.Reset();
				TheatreAgentClarification::ParseClarification(State->PendingClarification, S.PendingClarification);
			}

			if (!bSuccess || !Response.IsValid())
			{
				TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity,
					FString::Printf(TEXT("Request failed: no response from agent service at %s. Is the agent host running? (Project Settings > Plugins > Theatre Agents > Chat Backend Url)"), *Url),
					/*bBroadcast*/ false);
			}
			else
			{
				const int32 Code = Response->GetResponseCode();
				if (Code < 200 || Code >= 300)
				{
					// The body says why (e.g. a 422 naming the request field the host rejected), cut short.
					const FString Detail = Response->GetContentAsString().TrimStartAndEnd().Left(300);
					TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity,
						Detail.IsEmpty()
							? FString::Printf(TEXT("Agent service returned HTTP %d"), Code)
							: FString::Printf(TEXT("Agent service returned HTTP %d: %s"), Code, *Detail),
						/*bBroadcast*/ false);
				}
			}
			S.OnChanged.Broadcast();
		});

	// Sent once the sign-in token is on it, never stalling the editor; with no token it is sent without one and the line is shown.
	TheatreAgentChatShared::SendChatRequest(Request, Cancelled,
		[](const FString& Reason)
		{
			TheatreBlockingChat::Append(TheatreBlockingChat::ERole::Activity, TheatreAgentChatShared::FormatChatTokenFailure(Reason), /*bBroadcast*/ true);
		});
}

#undef LOCTEXT_NAMESPACE
