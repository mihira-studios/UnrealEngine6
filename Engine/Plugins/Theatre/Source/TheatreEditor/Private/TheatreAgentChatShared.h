// Copyright Mihira Visual Labs Pvt Ltd.
#pragma once

#include "Editor.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentChatHistory.h"
#include "TheatreAgentSettings.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

// Helpers shared between STheatreAgentChat, STheatreViewportAgentChat and the choreoGRAPH chat window
// (STheatreBlockingChatLine).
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
	FORCEINLINE FName BlockingChatTurnSource() { return FName(TEXT("ChoreographAgentChat")); }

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

	/**
	 * A POST to the agent host's chat endpoint (UTheatreAgentSettings::ChatBackendUrl), set up the one way every chat
	 * panel sends: JSON in, NDJSON streamed back. The caller sets the body and binds the callbacks.
	 *
	 * Agent turns (Anthropic round-trips + nested USD ops) routinely run past HttpRequestTimeout (default 30s), so BOTH
	 * timers are overridden per request:
	 *  - SetTimeout caps total request duration (otherwise HttpRequestTimeout); 0 = no total timer.
	 *  - SetActivityTimeout caps no-bytes-received gaps (otherwise HttpReceiveTimeout, ~30s by default). Without this
	 *    the connection drops mid-stream the first time the model takes more than 30s to produce a chunk.
	 * They are separate settings: a long-but-alive run (host heartbeating) must not hit a total cap, while a silent
	 * host is still cut off by the idle one.
	 */
	FORCEINLINE TSharedRef<IHttpRequest, ESPMode::ThreadSafe> CreateChatRequest()
	{
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		const UTheatreAgentSettings* Settings = GetDefault<UTheatreAgentSettings>();
		Request->SetTimeout(Settings->GetEffectiveTotalTimeOut());	// 0 = no total timer
		Request->SetActivityTimeout(Settings->GetEffectiveIdleTimeOut());
		Request->SetURL(Settings->ChatBackendUrl);
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Accept"), TEXT("application/x-ndjson"));
		return Request;
	}

	/** Per-request NDJSON read position: how much of the cumulative response is consumed, and any partial trailing
	 *  line still waiting for its '\n'. */
	struct FNdjsonCursor
	{
		int32 ConsumedChars = 0;
		FString PartialLine;
	};

	/**
	 * Drain newly-arrived bytes from the response, parse every complete line as a JSON object and hand it to OnEvent
	 * (blank and unparsable lines are skipped). Idempotent across repeated calls: the progress callback calls it on
	 * every chunk, the completion once more.
	 */
	template <typename FOnEvent>
	void DrainNdjson(const FHttpResponsePtr& Response, FNdjsonCursor& Cursor, FOnEvent&& OnEvent)
	{
		if (!Response.IsValid())
		{
			return;
		}
		const FString Cumulative = Response->GetContentAsString();
		if (Cumulative.Len() <= Cursor.ConsumedChars)
		{
			return;
		}
		FString Combined = Cursor.PartialLine + Cumulative.Mid(Cursor.ConsumedChars);
		Cursor.ConsumedChars = Cumulative.Len();

		int32 NewlineIdx;
		while (Combined.FindChar(TEXT('\n'), NewlineIdx))
		{
			const FString Line = Combined.Left(NewlineIdx).TrimStartAndEnd();
			Combined = Combined.Mid(NewlineIdx + 1);
			if (Line.IsEmpty())
			{
				continue;
			}
			TSharedPtr<FJsonObject> Event;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
			if (FJsonSerializer::Deserialize(Reader, Event) && Event.IsValid())
			{
				OnEvent(Event);
			}
		}
		Cursor.PartialLine = MoveTemp(Combined);
	}

	/** The completion's final flush: a line that arrived in the very last chunk without a trailing newline. */
	template <typename FOnEvent>
	void FlushNdjsonTail(const FNdjsonCursor& Cursor, FOnEvent&& OnEvent)
	{
		const FString Tail = Cursor.PartialLine.TrimStartAndEnd();
		if (Tail.IsEmpty())
		{
			return;
		}
		TSharedPtr<FJsonObject> Event;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Tail);
		if (FJsonSerializer::Deserialize(Reader, Event) && Event.IsValid())
		{
			OnEvent(Event);
		}
	}

	// The compact activity lines every panel shows for the host's tool / delegation events.

	/** `tool_call` -> "[agent] name({compact input})". */
	FORCEINLINE FString FormatToolCallLine(const TSharedPtr<FJsonObject>& Event)
	{
		FString Agent, Name;
		Event->TryGetStringField(TEXT("agent"), Agent);
		Event->TryGetStringField(TEXT("name"), Name);
		const TSharedPtr<FJsonObject>* InputObj = nullptr;
		Event->TryGetObjectField(TEXT("input"), InputObj);
		const FString Args = (InputObj && InputObj->IsValid()) ? FormatToolInput(*InputObj) : FString();
		return FString::Printf(TEXT("[%s] %s(%s)"), *Agent, *Name, *Args);
	}

	/** `tool_result` -> "[agent] name => result" ("!!" for an error), the result cut at 240 characters. */
	FORCEINLINE FString FormatToolResultLine(const TSharedPtr<FJsonObject>& Event)
	{
		FString Agent, Name, Result;
		bool bIsError = false;
		Event->TryGetStringField(TEXT("agent"), Agent);
		Event->TryGetStringField(TEXT("name"), Name);
		Event->TryGetStringField(TEXT("result"), Result);
		Event->TryGetBoolField(TEXT("is_error"), bIsError);
		const FString Truncated = Result.Len() > 240 ? Result.Left(240) + TEXT("...") : Result;
		return FString::Printf(TEXT("[%s] %s %s %s"),
			*Agent, *Name, bIsError ? TEXT("!!") : TEXT("=>"), *Truncated);
	}

	/** `delegate` -> "[parent -> child] task". */
	FORCEINLINE FString FormatDelegateLine(const TSharedPtr<FJsonObject>& Event)
	{
		FString Parent, Child, Task;
		Event->TryGetStringField(TEXT("parent"), Parent);
		Event->TryGetStringField(TEXT("child"), Child);
		Event->TryGetStringField(TEXT("task"), Task);
		return FString::Printf(TEXT("[%s -> %s] %s"), *Parent, *Child, *Task);
	}
}