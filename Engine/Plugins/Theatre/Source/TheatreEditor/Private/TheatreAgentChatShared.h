// Copyright Mihira Visual Labs Pvt Ltd.
#pragma once

#include "Editor.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentChatHistory.h"
#include "TheatreAgentSettings.h"
#include "TheatreStatics.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Containers/Ticker.h"
#include "Interfaces/IHttpBase.h"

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

	// --- Who is asking (doc 139 section 10, slice P2) ---
	// Every chat POST carries the signed-in user's Cognito ID token as `Authorization: Bearer <jwt>`; the host uses it for
	// that one turn to read the warehouse MCP as the user (lead ruling 2026-11-28, answer 13). The token comes from the
	// agent-refused theatre_py calls `assetlib.get_chat_token_begin` / `_poll` (SendChatRequest, below) and is NEVER logged,
	// here or anywhere: not the header, not the calls' results. A failure (no launcher sign-in, Cognito unreachable, the 60 s cap)
	// SENDS THE POST WITHOUT the header (2026-11-30, orchestrator ruling; an earlier build sent nothing, which broke chat on
	// machines with no launcher sign-in and against the local mock agent server): the agent's data tools then refuse that turn.
	// The panel shows a line saying so and the log a short one (the Python error names the cause, never a value).
	// The launched project and sequence ids (MVL_PROJECT_ID / MVL_SEQUENCE_ID, set by the launcher for this editor) ride along as
	// plain identifiers so the host fills `project_id` / `sequence_id` for its warehouse reads; the model never chooses them.

	/** A JWT is three base64url segments joined by dots: nothing else may reach a header value (no whitespace, no CR/LF). */
	FORCEINLINE bool IsWellFormedBearerToken(const FString& Token)
	{
		constexpr int32 MaxTokenChars = 8192;
		if (Token.IsEmpty() || Token.Len() > MaxTokenChars)
		{
			return false;
		}
		int32 Dots = 0;
		for (const TCHAR Ch : Token)
		{
			if (Ch == TEXT('.'))
			{
				++Dots;
			}
			else if (!((Ch >= TEXT('A') && Ch <= TEXT('Z')) || (Ch >= TEXT('a') && Ch <= TEXT('z')) ||
				(Ch >= TEXT('0') && Ch <= TEXT('9')) || Ch == TEXT('-') || Ch == TEXT('_') || Ch == TEXT('=')))
			{
				return false;
			}
		}
		return Dots == 2;
	}

	/** The `Authorization` header value for Token, or an empty string (send no header) when it is not a well-formed JWT. */
	FORCEINLINE FString MakeAuthorizationHeaderValue(const FString& Token)
	{
		return IsWellFormedBearerToken(Token) ? FString(TEXT("Bearer ")) + Token : FString();
	}

	/** A uuid as the launcher writes it (36 characters, hex and dashes). Anything else is not sent. */
	FORCEINLINE bool IsWellFormedUuid(const FString& Id)
	{
		if (Id.Len() != 36)
		{
			return false;
		}
		for (int32 I = 0; I < Id.Len(); ++I)
		{
			const TCHAR Ch = Id[I];
			const bool bDashSlot = (I == 8 || I == 13 || I == 18 || I == 23);
			if (bDashSlot ? Ch != TEXT('-') : !FChar::IsHexDigit(Ch))
			{
				return false;
			}
		}
		return true;
	}

	/** A short, single-line reason for the log: cut at 160 characters, line breaks flattened. Never carries a token (see above). */
	FORCEINLINE FString ShortReason(const FString& Reason)
	{
		FString Flat = Reason.Left(160);
		Flat.ReplaceInline(TEXT("\r"), TEXT(" "));
		Flat.ReplaceInline(TEXT("\n"), TEXT(" "));
		return Flat;
	}

	/** Put the launched project / sequence ids on Request. The bearer token is attached later by SendChatRequest (it may
	 *  need a Cognito round trip, which must not stall the game thread). */
	FORCEINLINE void ApplyChatIds(IHttpRequest& Request)
	{
		const FString ProjectId = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT_ID")).TrimStartAndEnd();
		if (IsWellFormedUuid(ProjectId))
		{
			Request.SetHeader(TEXT("X-Theatre-Project-Id"), ProjectId);
		}
		const FString SequenceId = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SEQUENCE_ID")).TrimStartAndEnd();
		if (IsWellFormedUuid(SequenceId))
		{
			Request.SetHeader(TEXT("X-Theatre-Sequence-Id"), SequenceId);
		}
	}

	// --- The token without stalling the editor (2026-11-30) ---
	// Minting a Cognito ID token can take up to ~15 s (the first send of the hour), and Python in Unreal runs on the game
	// thread only, so theatre_py fetches it on a daemon thread: `assetlib.get_chat_token_begin` answers at once from the
	// cached token when it has >= 15 minutes left, else starts the fetch; `assetlib.get_chat_token_poll` reports it (both
	// agent-refused, read-scoped). SendChatRequest polls from a core ticker and sends the POST only once the token is on
	// it. A failure sends the POST without the header and tells the panel (OnIdentityFailed). Neither answer is ever logged:
	// they carry the token.

	enum class EChatTokenState : uint8
	{
		Idle,		// nothing in flight (poll): ask begin again, it answers from the cache or starts a fetch
		Pending,	// a fetch is running: poll again next tick
		Ready,		// Token holds a well-formed JWT
		Failed,		// Error says why (never carries a token)
	};

	struct FChatTokenAnswer
	{
		EChatTokenState State = EChatTokenState::Failed;
		FString Token;
		FString Error;
	};

	/** How long a send may wait for its token before it is given up (theatre_py's own Cognito timeouts are 5 + 10 s). */
	constexpr double ChatTokenWaitCapSeconds = 60.0;
	/** How often a waiting send polls theatre_py. */
	constexpr float ChatTokenPollIntervalSeconds = 0.1f;

	/** Pure: what a `get_chat_token_begin` / `get_chat_token_poll` JSON answer means. An error never quotes the answer. */
	FORCEINLINE FChatTokenAnswer ParseChatTokenAnswer(const FString& Json)
	{
		FChatTokenAnswer Out;
		TSharedPtr<FJsonObject> Obj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
		{
			Out.Error = TEXT("the sign-in token answer could not be read");
			return Out;
		}
		FString State;
		Obj->TryGetStringField(TEXT("state"), State);
		if (State == TEXT("ready") || State == TEXT("done"))
		{
			FString Token;
			Obj->TryGetStringField(TEXT("token"), Token);
			Token.TrimStartAndEndInline();
			if (IsWellFormedBearerToken(Token))
			{
				Out.State = EChatTokenState::Ready;
				Out.Token = MoveTemp(Token);
			}
			else
			{
				Out.Error = TEXT("the sign-in token is not usable");
			}
		}
		else if (State == TEXT("running"))
		{
			Out.State = EChatTokenState::Pending;
		}
		else if (State == TEXT("idle"))
		{
			Out.State = EChatTokenState::Idle;
		}
		else if (State == TEXT("error"))
		{
			FString Error;
			Obj->TryGetStringField(TEXT("error"), Error);
			Error.TrimStartAndEndInline();
			Out.Error = Error.IsEmpty() ? FString(TEXT("sign-in failed")) : ShortReason(Error);
		}
		else
		{
			Out.Error = TEXT("the sign-in token answer has no known state");
		}
		return Out;
	}

	/** One theatre_py call (game thread), parsed. The raw answer is dropped here: it may hold the token. */
	FORCEINLINE FChatTokenAnswer CallChatToken(const TCHAR* Cmd)
	{
		FString Json;
		FString Error;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(Cmd, Json, Error))
		{
			FChatTokenAnswer Failed;
			Failed.Error = ShortReason(Error);
			return Failed;
		}
		FChatTokenAnswer Answer = ParseChatTokenAnswer(Json);
		Json.Empty();
		return Answer;
	}

	/** The user-facing line for a send that went out WITHOUT a token (the panels show it as soon as the POST is sent). */
	FORCEINLINE FString FormatChatTokenFailure(const FString& Reason)
	{
		return FString::Printf(TEXT("No sign-in token (%s): sent without it; the agent cannot read project data this turn."), *Reason);
	}

	/** What one step of a send does next. */
	enum class EChatSendStep : uint8
	{
		SendWithToken,		// the token is ready: attach it and send
		SendWithoutToken,	// no token (failed, or the cap passed): send with no Authorization header, tell the panel
		KeepWaiting,		// a fetch is still running inside the cap
	};

	/** Pure: the next step for Answer after WaitedSeconds. OutReason is set for SendWithoutToken (never carries a token). */
	FORCEINLINE EChatSendStep DecideChatSendStep(const FChatTokenAnswer& Answer, double WaitedSeconds, FString& OutReason)
	{
		if (Answer.State == EChatTokenState::Ready)
		{
			return EChatSendStep::SendWithToken;
		}
		if (Answer.State == EChatTokenState::Failed)
		{
			OutReason = Answer.Error;
			return EChatSendStep::SendWithoutToken;
		}
		if (WaitedSeconds > ChatTokenWaitCapSeconds)
		{
			OutReason = TEXT("timed out waiting for the sign-in service");
			return EChatSendStep::SendWithoutToken;
		}
		return EChatSendStep::KeepWaiting;
	}

	/** What one waiting send carries between ticks. */
	struct FChatTokenWait
	{
		TWeakPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
		TSharedPtr<bool, ESPMode::ThreadSafe> Cancelled;
		TFunction<void(const FString& Reason)> OnIdentityFailed;
		double StartSeconds = 0.0;
	};

	/** Attach the token and send. A failing ProcessRequest fires the request's completion itself (UE 5.8 PreProcess). */
	FORCEINLINE void SendWithToken(IHttpRequest& Request, FString& Token)
	{
		Request.SetHeader(TEXT("Authorization"), MakeAuthorizationHeaderValue(Token));
		// The token is not kept past this call: only the request's header holds it.
		Token.Empty();
		Request.ProcessRequest();
	}

	/** Send with no Authorization header (the project / sequence id headers are already on): the panel's line first, then
	 *  the POST. The host's data tools refuse the turn; a host that needs no token (the mock server) just answers. */
	FORCEINLINE void SendWithoutToken(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Request, const FChatTokenWait& Wait, const FString& Reason)
	{
		UE_LOG(LogTemp, Warning, TEXT("Agent chat: no sign-in token (%s); sending without it."), *ShortReason(Reason));
		if (Wait.OnIdentityFailed)
		{
			Wait.OnIdentityFailed(Reason);
		}
		Request->ProcessRequest();
	}

	/** True when the owner gave the send up: Stop / panel closed (*Cancelled), the owner dropped the request (a reply
	 *  replaced it), or the request was cancelled or started elsewhere. */
	FORCEINLINE bool IsChatSendAbandoned(const FChatTokenWait& Wait, TSharedPtr<IHttpRequest, ESPMode::ThreadSafe>& OutRequest)
	{
		OutRequest = Wait.Request.Pin();
		return !OutRequest.IsValid() || (Wait.Cancelled.IsValid() && *Wait.Cancelled) ||
			OutRequest->GetStatus() != EHttpRequestStatus::NotStarted;
	}

	/** One tick of a waiting send. Returns false when the wait is over (sent, failed or abandoned). */
	FORCEINLINE bool TickChatTokenWait(const TSharedRef<FChatTokenWait>& Wait)
	{
		TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
		if (IsChatSendAbandoned(*Wait, Request))
		{
			return false;
		}
		FChatTokenAnswer Answer = CallChatToken(TEXT("assetlib.get_chat_token_poll"));
		if (Answer.State == EChatTokenState::Idle)
		{
			// Another waiter took the delivery (or nothing was started): begin answers from the cache or starts anew.
			Answer = CallChatToken(TEXT("assetlib.get_chat_token_begin"));
		}
		FString Reason;
		switch (DecideChatSendStep(Answer, FPlatformTime::Seconds() - Wait->StartSeconds, Reason))
		{
		case EChatSendStep::SendWithToken:
			SendWithToken(*Request, Answer.Token);
			return false;
		case EChatSendStep::SendWithoutToken:
			SendWithoutToken(Request.ToSharedRef(), *Wait, Reason);
			return false;
		default:
			return true;
		}
	}

	/**
	 * Send a CreateChatRequest POST once the user's token is on it, never blocking the game thread on Cognito. Call it
	 * where the panel used to call ProcessRequest: after binding the callbacks and storing the request.
	 *
	 * - The cached token (the common case) is attached and the POST sent before this returns.
	 * - Otherwise a core ticker polls theatre_py every 0.1 s. The request is held only WEAKLY, so the owner keeps it alive:
	 *   when the owner drops it (panel closed, a reply replaced it) or sets *Cancelled (Stop), the wait ends, no POST.
	 * - A failure (not signed in, Cognito unreachable, the 60 s cap) calls OnIdentityFailed(Reason) - the panel shows
	 *   FormatChatTokenFailure(Reason) at once - then SENDS THE POST WITHOUT the Authorization header (possibly before this
	 *   returns). The request's normal completion follows, as for any send. Abandoned sends (Stop, panel closed, request
	 *   replaced) send nothing and call nothing.
	 */
	FORCEINLINE void SendChatRequest(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Request,
		const TSharedPtr<bool, ESPMode::ThreadSafe>& Cancelled, TFunction<void(const FString& Reason)> OnIdentityFailed)
	{
		const TSharedRef<FChatTokenWait> Wait = MakeShared<FChatTokenWait>();
		Wait->Request = Request;
		Wait->Cancelled = Cancelled;
		Wait->OnIdentityFailed = MoveTemp(OnIdentityFailed);
		Wait->StartSeconds = FPlatformTime::Seconds();

		FChatTokenAnswer First = CallChatToken(TEXT("assetlib.get_chat_token_begin"));
		FString FirstReason;
		const EChatSendStep FirstStep = DecideChatSendStep(First, 0.0, FirstReason);
		if (FirstStep == EChatSendStep::SendWithToken)
		{
			SendWithToken(*Request, First.Token);
			return;
		}
		if (FirstStep == EChatSendStep::SendWithoutToken)
		{
			SendWithoutToken(Request, *Wait, FirstReason);
			return;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Wait](float)
		{
			return TickChatTokenWait(Wait);
		}), ChatTokenPollIntervalSeconds);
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
		ApplyChatIds(*Request);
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