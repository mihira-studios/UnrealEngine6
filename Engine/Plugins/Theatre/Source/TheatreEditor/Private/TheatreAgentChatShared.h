// Copyright Mihira Visual Labs Pvt Ltd.
#pragma once

#include "Editor.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentChatHistory.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

// Helpers shared between STheatreAgentChat and STheatreViewportAgentChat.
// Defined inline to avoid ODR violations under Unity Builds.
namespace TheatreAgentChatShared
{
	FORCEINLINE UTheatreAgentChatHistory* GetChatHistory()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UTheatreAgentChatHistory>() : nullptr;
	}

	FORCEINLINE FString FormatToolInput(const TSharedPtr<FJsonObject>& Input)
	{
		if (!Input.IsValid())
		{
			return TEXT("");
		}
		FString Compact;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> W =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Compact);
		FJsonSerializer::Serialize(Input.ToSharedRef(), W);
		return Compact;
	}

	// Agent-turn sources (TheatreAgentActivity.h) - what a refused bake names as "an agent turn is running (<who>)".
	FORCEINLINE FName DockedChatTurnSource() { return FName(TEXT("DockedAgentChat")); }
	FORCEINLINE FName ViewportChatTurnSource() { return FName(TEXT("ViewportAgentChat")); }

	/**
	 * End the request's agent turn if Event is terminal for the AGENT: a `final` of any status (`ok`, or
	 * `clarification_needed` - the agent is then waiting on the human, so a bake may run while the user reads the
	 * questions; answering opens a new turn), or an `error`. The request's completion ends it again regardless
	 * (idempotent), so a stream that dies without either line still releases the bake lock.
	 *
	 * `error` is treated as terminal per the lock's design. If a host ever emits a non-fatal `error` and keeps
	 * working, the turn ends early and a bake may start under it - the bridge then refuses the agent's next tool
	 * call, so the stage is still never edited mid-bake.
	 */
	FORCEINLINE void EndTurnIfTerminal(const TSharedPtr<FJsonObject>& Event, const TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe>& Turn)
	{
		if (!Event.IsValid() || !Turn.IsValid())
		{
			return;
		}
		FString Type;
		Event->TryGetStringField(TEXT("type"), Type);
		if (Type == TEXT("final") || Type == TEXT("error"))
		{
			Turn->End();
		}
	}
}