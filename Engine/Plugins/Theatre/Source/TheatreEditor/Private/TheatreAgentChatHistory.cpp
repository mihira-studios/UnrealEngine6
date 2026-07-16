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

void UTheatreAgentChatHistory::Clear()
{
	Entries.Reset();
	ConversationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	OnChanged.Broadcast();
}
