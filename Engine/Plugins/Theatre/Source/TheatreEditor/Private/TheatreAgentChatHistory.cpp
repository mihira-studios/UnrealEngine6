// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentChatHistory.h"

void UTheatreAgentChatHistory::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ConversationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
}

void UTheatreAgentChatHistory::Append(ETheatreAgentChatRole Role, const FString& Text)
{
	FTheatreAgentChatEntry Entry;
	Entry.Role = Role;
	Entry.Text = Text;
	Entries.Add(MoveTemp(Entry));
	OnChanged.Broadcast();
}

void UTheatreAgentChatHistory::AppendAgentStream(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return;
	}

	FTheatreAgentChatEntry* Last = Entries.Num() > 0 ? &Entries.Last() : nullptr;

	// Only ever grows a plain agent MESSAGE. Two entries are agent-role without being speech, and both
	// were being appended into before this test existed:
	//   - an APPROVAL, whose Text is the action being asked about - a reply flowing into it rewrote the
	//     request the user had just answered;
	//   - a CONCLUDED message, which is finished speech; the next turn starts its own bubble rather than
	//     reopening one already offered for rating.
	const bool bCanGrow = Last
		&& Last->Role == ETheatreAgentChatRole::Agent
		&& Last->Kind == ETheatreAgentChatKind::Message
		&& !Last->bConcludesTurn;

	if (!bCanGrow)
	{
		Append(ETheatreAgentChatRole::Agent, Text);
		return;
	}

	// `final` repeats the whole reply the deltas already built. Compared trimmed, because every delta
	// arrives with a trailing space and the final does not.
	if (Last->Text.TrimStartAndEnd() == Text.TrimStartAndEnd())
	{
		return;
	}

	Last->Text += Text;
	OnChanged.Broadcast();
}

void UTheatreAgentChatHistory::AppendApproval(const FString& EventId, const FString& AgentName,
	const FString& Text, bool bDestructive)
{
	if (Text.IsEmpty())
	{
		return;
	}

	// A repeated id is a redelivery, not a second request. Answering one is a decision, and a decision
	// already taken must not be put back on screen with live buttons.
	if (!EventId.IsEmpty())
	{
		const bool bAlreadyKnown = Entries.ContainsByPredicate(
			[&EventId](const FTheatreAgentChatEntry& E)
			{
				return E.Kind == ETheatreAgentChatKind::Approval && E.EventId == EventId;
			});
		if (bAlreadyKnown)
		{
			return;
		}
	}

	FTheatreAgentChatEntry Entry;
	Entry.Kind          = ETheatreAgentChatKind::Approval;
	Entry.Role          = ETheatreAgentChatRole::Agent;
	Entry.AgentName     = AgentName;
	Entry.Text          = Text;
	Entry.EventId       = EventId;
	Entry.bDestructive  = bDestructive;
	Entry.ApprovalState = ETheatreApprovalState::Pending;
	Entries.Add(MoveTemp(Entry));
	OnChanged.Broadcast();
}

bool UTheatreAgentChatHistory::SetApprovalState(const FString& EventId, ETheatreApprovalState NewState)
{
	for (FTheatreAgentChatEntry& Entry : Entries)
	{
		if (Entry.Kind != ETheatreAgentChatKind::Approval || Entry.EventId != EventId)
		{
			continue;
		}
		if (Entry.ApprovalState != ETheatreApprovalState::Pending)
		{
			// Already answered. Silently ignoring the second answer is deliberate: the alternative is
			// letting a stale button overwrite a verdict the host has already been told about.
			return false;
		}
		Entry.ApprovalState = NewState;
		OnChanged.Broadcast();
		return true;
	}
	return false;
}

const FTheatreAgentChatEntry* UTheatreAgentChatHistory::FindPendingApproval() const
{
	return Entries.FindByPredicate(
		[](const FTheatreAgentChatEntry& E)
		{
			return E.Kind == ETheatreAgentChatKind::Approval
				&& E.ApprovalState == ETheatreApprovalState::Pending;
		});
}

void UTheatreAgentChatHistory::MarkTurnConcluded(const FString& EventId)
{
	if (Entries.IsEmpty())
	{
		return;
	}

	FTheatreAgentChatEntry& Last = Entries.Last();
	if (Last.Role != ETheatreAgentChatRole::Agent || Last.Kind != ETheatreAgentChatKind::Message)
	{
		// The turn ended without the agent having the last word - it finished on a tool line, an error,
		// or an approval. There is nothing to conclude, and nothing to hang a rating on.
		return;
	}

	Last.bConcludesTurn = true;
	Last.EventId = EventId;
	OnChanged.Broadcast();
}

bool UTheatreAgentChatHistory::SetConclusionRating(int32 EntryIndex, ETheatreConclusionRating Rating)
{
	if (!Entries.IsValidIndex(EntryIndex) || !Entries[EntryIndex].bConcludesTurn)
	{
		return false;
	}

	Entries[EntryIndex].Rating = Rating;
	OnChanged.Broadcast();
	return true;
}

bool UTheatreAgentChatHistory::MarkFeedbackGiven(int32 EntryIndex)
{
	if (!Entries.IsValidIndex(EntryIndex) || !Entries[EntryIndex].bConcludesTurn)
	{
		return false;
	}

	Entries[EntryIndex].bFeedbackGiven = true;
	OnChanged.Broadcast();
	return true;
}

void UTheatreAgentChatHistory::SetProcessCard(const FTheatreProcessCard& Card)
{
	const int32 Next = ProcessCard.Revision + 1;
	ProcessCard = Card;
	ProcessCard.Revision = Next;
	OnChanged.Broadcast();
}

void UTheatreAgentChatHistory::ClearProcessCard()
{
	if (ProcessCard.Steps.Num() == 0)
	{
		return;
	}
	const int32 Next = ProcessCard.Revision + 1;
	ProcessCard = FTheatreProcessCard();
	ProcessCard.Revision = Next;
	OnChanged.Broadcast();
}

void UTheatreAgentChatHistory::Clear()
{
	Entries.Reset();
	ProcessCard.Steps.Reset();
	++ProcessCard.Revision;
	ConversationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	OnChanged.Broadcast();
}
