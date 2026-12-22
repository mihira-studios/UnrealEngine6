// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentBridge.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentSettings.h"
#include "TheatreRenderChild.h"

#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "IPAddress.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreAgentBridge, Log, All);

namespace
{
	// Game-thread only. Wraps the same b64-encoded theatre_dispatch invocation
	// that UTheatreStatics::TheatreExecutePythonCmd_Internal uses, but accepts
	// an already-built JSON payload so the bridge can forward agent calls
	// without rebuilding TheatreJson::Val typed args.
	// Calls theatre_dispatch_agent, not theatre_dispatch: every /exec caller is an agent, and
	// the agent entry refuses writes to the scene camera cam_<scope> before dispatching.
	// The last non-empty line of a Python traceback: "ProposalError: blocking_proposal: no open Blocking proposal ...".
	FString LastTracebackLine(const FString& Trace)
	{
		TArray<FString> Lines;
		Trace.ParseIntoArrayLines(Lines, /*InCullEmpty=*/true);
		for (int32 I = Lines.Num() - 1; I >= 0; --I)
		{
			const FString Line = Lines[I].TrimStartAndEnd();
			if (!Line.IsEmpty())
			{
				return Line;
			}
		}
		return FString();
	}

	// OutError (failure only): the Python exception, so the agent gets Theatre's reason instead of an empty ok=false.
	// 2026-10-26 (main agent): the choreoGRAPH agent opens a proposal only after get_blocking_proposal says "no open Blocking
	// proposal"; with the text dropped here it could not tell "none open yet" from a real failure and gave up.
	FString RunDispatch(const FString& PayloadJson, FString& OutError)
	{
		OutError.Reset();
		if (!IPythonScriptPlugin::Get())
		{
			UE_LOG(LogTheatreAgentBridge, Error, TEXT("PythonScriptPlugin not loaded; /exec rejected."));
			OutError = TEXT("PythonScriptPlugin is not loaded in the editor");
			return FString();
		}

		auto Utf8 = StringCast<UTF8CHAR>(*PayloadJson);
		const TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		const FString B64 = FBase64::Encode(Bytes);
		// Self-importing, so the call never depends on which names Theatre.cpp's startup import put
		// into the console namespace (it only binds `theatre_dispatch`; the bare name raised NameError
		// on every /exec). EvaluateStatement takes ONE expression, so `from ...; f()` is a SyntaxError:
		// __import__ with fromlist returns the submodule. sys.modules makes it free after the first call.
		const FString PythonCmd = FString::Printf(
			TEXT("__import__('scripts.theatre_dispatch', fromlist=['theatre_dispatch_agent']).theatre_dispatch_agent('%s')"), *B64);

		FPythonCommandEx Ex;
		Ex.Command = PythonCmd;
		Ex.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;

		const bool bOk = IPythonScriptPlugin::Get()->ExecPythonCommandEx(Ex);
		if (!bOk)
		{
			// On failure CommandResult holds the Python exception trace (PythonScriptTypes.h FPythonCommandEx::CommandResult).
			const FString Last = LastTracebackLine(Ex.CommandResult);
			OutError = Last.IsEmpty() ? FString(TEXT("theatre_dispatch failed (no Python error text was returned)")) : Last;
			UE_LOG(LogTheatreAgentBridge, Error, TEXT("theatre_dispatch failed: %s | %s"), *PayloadJson, *OutError);
			return FString();
		}
		return Ex.CommandResult;
	}

	// Mirrors theatre_dispatch.REFUSED_PREFIX. A refused call comes back as a normal return
	// value (an exception cannot carry text through ExecPythonCommandEx), repr-quoted like
	// every other result, so strip one layer of quotes before matching.
	bool TryExtractRefusal(const FString& Result, FString& OutMessage)
	{
		static const FString Prefix = TEXT("THEATRE_REFUSED:");
		FString Probe = Result;
		if (Probe.Len() > 1 && (Probe[0] == TEXT('\'') || Probe[0] == TEXT('"')))
		{
			Probe.RightChopInline(1);
			if (Probe.Len() > 0 && (Probe[Probe.Len() - 1] == TEXT('\'') || Probe[Probe.Len() - 1] == TEXT('"')))
			{
				Probe.LeftChopInline(1);
			}
		}
		if (!Probe.StartsWith(Prefix))
		{
			return false;
		}
		OutMessage = Probe.RightChop(Prefix.Len()).TrimStartAndEnd();
		return true;
	}

	// Agent <-> GenAnim bake lock, half 2 (TheatreAgentActivity.h). Game thread only: called inside the /exec
	// AsyncTask hop, right before dispatch, so it is ordered against UTheatreGenAnimBaker::StartBake (also game
	// thread) - a call either runs entirely before the bake starts or is refused. Checking on the HTTP thread
	// instead would race: a bake could start between the check and the hop.
	//
	// Refuses EVERY call, queries included: the bake drives the editor on fake time and moves a proxy through
	// the stage, so a read is as wrong as a write.
	//
	// Who this protects:
	//  - The in-editor chat (STheatreAgentChat / STheatreViewportAgentChat): its turn already blocks a bake from
	//    starting (half 1), so normally no turn is open during a bake; this catches a prompt sent DURING a bake.
	//  - The external MCP path (theatre-http MCP server on 8090 -> this bridge on 7878, see CLAUDE.md "Agent
	//    Stack"). It has no turn concept and never registers one, so half 1 cannot see it: a bake can start
	//    between two MCP calls, and the next call lands here and is refused. Accepted by design - the
	//    MCP client gets an ok=false answer it can relay, the stage is never touched mid-bake.
	//
	// Logged once per bake (calls can be frequent), every rejection at Verbose.
	bool TryRefuseDuringBake(const FString& Cmd, FString& OutMessage)
	{
		check(IsInGameThread());
		FString TakePath;
		uint32 BakeSerial = 0;
		if (!TheatreAgentActivity::IsGenAnimBakeRunning(&TakePath, &BakeSerial))
		{
			return false;
		}

		OutMessage = TEXT("Theatre is baking a character take; stage edits and queries are paused until it finishes.");

		static uint32 LastLoggedBakeSerial = 0;
		if (BakeSerial != LastLoggedBakeSerial)
		{
			LastLoggedBakeSerial = BakeSerial;
			UE_LOG(LogTheatreAgentBridge, Warning,
				TEXT("[Theatre] GenAnim bake of %s running: refusing every /exec call until it finishes (first: %s)."),
				*TakePath, *Cmd);
		}
		UE_LOG(LogTheatreAgentBridge, Verbose, TEXT("[Theatre] %s refused: GenAnim bake running."), *Cmd);
		return true;
	}

	// ---- Open-transaction gate (2026-10-12, lead "yes"; doc 80b section 8 item 1) ----------------------------------
	// An agent write that lands while an editor transaction is open (a viewport drag, any ScopedTransaction) is recorded
	// INTO that transaction: Ctrl+Z then replays the agent's USD write into the edits layer and the take reads SHADOWED
	// (doc 55 F-1/F-2). GenAnim's own edits already wait for the same gate (TheatreGenAnimEdit.cpp IsGateOpen / RunOrDefer).
	// /exec now does too: a call arriving with GUndo set or GIsTransacting waits in a FIFO, drained from the core ticker
	// once the transaction closes; FIFO, so a later call never overtakes an earlier one still waiting. Reads wait as well
	// (one rule, and a read during a drag would observe a half-applied edit). A call still waiting after
	// GExecTransactionWaitSeconds is answered with a refusal, never dropped.
	constexpr double GExecTransactionWaitSeconds = 60.0;

	struct FDeferredExec
	{
		FString Cmd;
		TFunction<void()> Run;
		TFunction<void(const FString&)> Refuse;
		double EnqueuedAt = 0.0;
	};

	TArray<FDeferredExec>& GetDeferredExecs()
	{
		static TArray<FDeferredExec> Queue;
		return Queue;
	}

	FTSTicker::FDelegateHandle& GetDeferredExecTicker()
	{
		static FTSTicker::FDelegateHandle Handle;
		return Handle;
	}

	bool IsTransactionGateOpen()
	{
		return GUndo == nullptr && !GIsTransacting;
	}

	bool DrainDeferredExecs(float /*DeltaTime*/)
	{
		TArray<FDeferredExec>& Queue = GetDeferredExecs();
		while (Queue.Num() > 0 && IsTransactionGateOpen())
		{
			FDeferredExec Item = MoveTemp(Queue[0]);
			Queue.RemoveAt(0);
			Item.Run(); // may enqueue nothing (gate open) - runs inline
		}
		const double Now = FPlatformTime::Seconds();
		while (Queue.Num() > 0 && Now - Queue[0].EnqueuedAt > GExecTransactionWaitSeconds)
		{
			FDeferredExec Item = MoveTemp(Queue[0]);
			Queue.RemoveAt(0);
			UE_LOG(LogTheatreAgentBridge, Warning, TEXT("[Theatre] %s refused: an editor transaction stayed open for %.0fs."), *Item.Cmd, GExecTransactionWaitSeconds);
			Item.Refuse(FString::Printf(TEXT("the editor has had an edit in progress (an open transaction, e.g. a viewport drag) for %.0fs; retry when it is finished."), GExecTransactionWaitSeconds));
		}
		if (Queue.Num() == 0)
		{
			GetDeferredExecTicker().Reset();
			return false;
		}
		return true;
	}

	/** Game thread. Runs Run() now if no transaction is open and nothing is queued ahead of it, else queues it. */
	void RunOutsideTransaction(const FString& Cmd, TFunction<void()> Run, TFunction<void(const FString&)> Refuse)
	{
		check(IsInGameThread());
		TArray<FDeferredExec>& Queue = GetDeferredExecs();
		if (Queue.Num() == 0 && IsTransactionGateOpen())
		{
			Run();
			return;
		}
		UE_LOG(LogTheatreAgentBridge, Log, TEXT("[Theatre] %s deferred: an editor transaction is open (%d call(s) already waiting)."), *Cmd, Queue.Num());
		Queue.Add(FDeferredExec{ Cmd, MoveTemp(Run), MoveTemp(Refuse), FPlatformTime::Seconds() });
		if (!GetDeferredExecTicker().IsValid())
		{
			GetDeferredExecTicker() = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&DrainDeferredExecs));
		}
	}

	void ClearDeferredExecs()
	{
		if (GetDeferredExecTicker().IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GetDeferredExecTicker());
			GetDeferredExecTicker().Reset();
		}
		TArray<FDeferredExec> Pending = MoveTemp(GetDeferredExecs());
		GetDeferredExecs().Reset();
		for (FDeferredExec& Item : Pending)
		{
			Item.Refuse(TEXT("the Theatre agent bridge is shutting down."));
		}
	}

	TUniquePtr<FHttpServerResponse> MakeJsonResponse(EHttpServerResponseCodes Code, const FString& Body)
	{
		TUniquePtr<FHttpServerResponse> Resp = FHttpServerResponse::Create(Body, TEXT("application/json"));
		Resp->Code = Code;
		return Resp;
	}

	FString DecodeUtf8Body(const TArray<uint8>& Bytes)
	{
		if (Bytes.Num() == 0)
		{
			return FString();
		}
		auto Conv = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		return FString(Conv.Length(), Conv.Get());
	}

	// The listener's bind address comes from the GLOBAL [HTTPServer.Listeners]
	// engine config (loopback by default, but shared with every other
	// FHttpServerModule consumer — a project can flip it to "any" for e.g.
	// Remote Control and silently expose this port). The bridge executes
	// arbitrary Python, so never trust the bind config: verify per request
	// that the peer really is loopback. Raw bytes, not ToString(), so IPv6
	// text formatting can't produce a false negative/positive.
	bool IsLoopbackPeer(const TSharedPtr<FInternetAddr>& Peer)
	{
		if (!Peer.IsValid())
		{
			// Peer identity unknown -> fail-closed.
			return false;
		}

		const TArray<uint8> Ip = Peer->GetRawIp();
		if (Ip.Num() == 4)
		{
			return Ip[0] == 127; // IPv4 loopback 127.0.0.0/8
		}
		if (Ip.Num() == 16)
		{
			// IPv4-mapped IPv6 ::ffff:127.0.0.0/8 (dual-stack sockets).
			bool bV4Mapped = Ip[10] == 0xFF && Ip[11] == 0xFF && Ip[12] == 127;
			// IPv6 loopback ::1.
			bool bV6Loopback = Ip[15] == 1;
			for (int32 Index = 0; Index < 10; ++Index)
			{
				bV4Mapped &= Ip[Index] == 0;
			}
			for (int32 Index = 0; Index < 15; ++Index)
			{
				bV6Loopback &= Ip[Index] == 0;
			}
			return bV4Mapped || bV6Loopback;
		}
		return false;
	}

	// Per-user location for the bridge secret. Deliberately NOT under the
	// plugin (the old path was Tools/AgentHost/, which is deprecated and will
	// be deleted) and deliberately NOT a Config/*.ini value, so the secret can
	// never land in a committable file. UserSettingsDir() is LocalAppData on
	// Windows, whose default ACL is already user-only, so the file inherits the
	// access control this secret needs without setting any itself.
	FString BridgeTokenPath()
	{
		const FString Base = FPlatformProcess::UserSettingsDir();
		if (Base.IsEmpty())
		{
			return FString();
		}
		return FString(Base) / TEXT("Theatre") / TEXT(".bridge_token");
	}

	// Re-read per request so the token can be rotated (or provisioned by a
	// later editor instance) without restarting this one. Missing or empty
	// file -> empty string -> callers reject everything (fail-closed).
	FString LoadBridgeToken()
	{
		const FString TokenPath = BridgeTokenPath();
		if (TokenPath.IsEmpty())
		{
			return FString();
		}

		FString Token;
		if (!FFileHelper::LoadFileToString(Token, *TokenPath))
		{
			return FString();
		}
		Token.TrimStartAndEndInline();
		return Token;
	}

	// Provisioning gate: has the current Windows user got a remembered MVL
	// launcher login on this machine?
	//
	// The mvl_launcher persists its refresh token into its own secrets file
	// under the APPDATA tree (MihiraLauncher/secrets.dat) ONLY when
	// "Remember me" was ticked, and deletes the entry on
	// logout (see mvl_launcher SessionStore.save/clear). So a non-empty
	// secrets.dat is already equivalent to "a remembered login exists" -- the
	// separate QSettings `auth/remember` flag is redundant here and would cost
	// a raw HKCU read behind PLATFORM_WINDOWS guards.
	//
	// This is NOT an authentication check and must not be mistaken for one. It
	// decides only whether to mint a local secret, i.e. whether to arm an
	// RCE-capable loopback endpoint on a machine where nobody has signed in.
	// Anyone who could forge this condition is already running as this user and
	// could simply read the token file. Actual API authorization stays where it
	// belongs, in assetlib._auth, which resolves and refreshes the real Cognito
	// IdToken at call time.
	//
	// The path mirrors assetlib._auth._secrets_path() deliberately -- both read
	// the APPDATA environment variable. Keep the two in sync.
	bool LauncherCredentialPresent()
	{
		const FString AppData = FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA"));
		if (AppData.IsEmpty())
		{
			return false;
		}

		const FString SecretsPath = AppData / TEXT("MihiraLauncher") / TEXT("secrets.dat");
		const int64 Size = IFileManager::Get().FileSize(*SecretsPath);
		return Size > 0;
	}

	// Mint the shared secret on first use, gated on the launcher login above.
	// Never overwrites an existing token: a second editor instance, or a client
	// already holding the value, must keep working.
	//
	// Entropy: two v4 GUIDs (CoCreateGuid on Windows, i.e. OS-provided) hex-
	// formatted to 64 characters. Stated plainly rather than claimed as a
	// CSPRNG, because the threat model does not need one -- the endpoint is
	// loopback-only and the file is user-ACLed, so any attacker positioned to
	// guess the token can read it instead. Unguessability matters only against
	// a non-local or different-user caller, and both are already refused.
	void EnsureBridgeToken()
	{
		const FString TokenPath = BridgeTokenPath();
		if (TokenPath.IsEmpty())
		{
			UE_LOG(LogTheatreAgentBridge, Warning,
				TEXT("Cannot resolve a user settings directory; bridge token not provisioned. /exec stays closed."));
			return;
		}

		if (IFileManager::Get().FileSize(*TokenPath) > 0)
		{
			return;
		}

		if (!LauncherCredentialPresent())
		{
			UE_LOG(LogTheatreAgentBridge, Log,
				TEXT("No remembered MVL launcher login found; bridge token not provisioned and /exec stays closed. ")
				TEXT("Sign in via the Mihira Launcher with \"Remember me\" ticked, then restart the editor."));
			return;
		}

		// Explicit rather than relying on the file writer to make the tree:
		// the Theatre/ subdirectory will not exist on a fresh machine.
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(TokenPath), /*Tree=*/true);

		const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits)
			+ FGuid::NewGuid().ToString(EGuidFormats::Digits);

		if (!FFileHelper::SaveStringToFile(Token, *TokenPath,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogTheatreAgentBridge, Error,
				TEXT("Failed to write bridge token to %s; /exec stays closed."), *TokenPath);
			return;
		}

		UE_LOG(LogTheatreAgentBridge, Log, TEXT("Provisioned a new bridge token at %s"), *TokenPath);
	}

	// Token comparison must not early-out on the first mismatched byte —
	// otherwise response timing lets a local attacker recover the token one
	// byte at a time. Length mismatch is folded into the accumulator instead
	// of branching, and the full provided buffer is always walked.
	bool ConstantTimeEquals(const FString& Provided, const FString& Expected)
	{
		const auto ProvidedUtf8 = StringCast<UTF8CHAR>(*Provided);
		const auto ExpectedUtf8 = StringCast<UTF8CHAR>(*Expected);
		const int32 ProvidedLen = ProvidedUtf8.Length();
		const int32 ExpectedLen = ExpectedUtf8.Length();
		if (ExpectedLen == 0)
		{
			// No configured token can never authorize (fail-closed backstop;
			// callers reject before comparing).
			return false;
		}

		const uint8* ProvidedBytes = reinterpret_cast<const uint8*>(ProvidedUtf8.Get());
		const uint8* ExpectedBytes = reinterpret_cast<const uint8*>(ExpectedUtf8.Get());

		uint32 Diff = static_cast<uint32>(ProvidedLen ^ ExpectedLen);
		for (int32 Index = 0; Index < ProvidedLen; ++Index)
		{
			Diff |= static_cast<uint32>(ProvidedBytes[Index] ^ ExpectedBytes[Index % ExpectedLen]);
		}
		return Diff == 0;
	}
}


void FTheatreAgentBridgeModule::StartupModule()
{
	// A render child shares the machine with the lead's editor, which already holds ToolBridgePort. Binding here
	// would either fail or, worse, steal the agent's tool calls. No token minting either - that writes a file.
	if (TheatreRenderChild::IsRenderChild())
	{
		UE_LOG(LogTheatreAgentBridge, Display, TEXT("Render child (-TheatreRenderManifest): agent bridge NOT started."));
		return;
	}

	StartHttpServer();
}

void FTheatreAgentBridgeModule::ShutdownModule()
{
	StopHttpServer();
}

void FTheatreAgentBridgeModule::StartHttpServer()
{
	// Before anything can be served: mint the shared secret if this user has a
	// remembered launcher login and no token exists yet. Runs ahead of
	// BindRoute so a client that starts with the editor finds the token ready.
	EnsureBridgeToken();

	const UTheatreAgentSettings* Settings = GetDefault<UTheatreAgentSettings>();
	BoundPort = static_cast<uint32>(FMath::Clamp(Settings->ToolBridgePort, 1024, 65535));

	FHttpServerModule& HttpServer = FHttpServerModule::Get();
	Router = HttpServer.GetHttpRouter(BoundPort);
	if (!Router.IsValid())
	{
		UE_LOG(LogTheatreAgentBridge, Error, TEXT("Failed to acquire HTTP router on port %u"), BoundPort);
		return;
	}

	ExecRouteHandle = Router->BindRoute(
		FHttpPath(TEXT("/exec")),
		EHttpServerRequestVerbs::VERB_POST,
		FHttpRequestHandler::CreateLambda([](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete) -> bool
		{
			if (!IsLoopbackPeer(Req.PeerAddress))
			{
				UE_LOG(LogTheatreAgentBridge, Warning, TEXT("/exec rejected: non-loopback peer %s"),
					Req.PeerAddress.IsValid() ? *Req.PeerAddress->ToString(true) : TEXT("<unknown>"));
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Forbidden, TEXT("{\"error\":\"loopback only\"}")));
				return true;
			}

			const FString ExpectedToken = LoadBridgeToken();
			if (ExpectedToken.IsEmpty())
			{
				// Fail-closed: without a provisioned token file nothing may
				// execute — an open fallback would be the original RCE.
				UE_LOG(LogTheatreAgentBridge, Warning,
					TEXT("/exec rejected: bridge token file missing or empty (%s). Sign in via the Mihira ")
					TEXT("Launcher with \"Remember me\" ticked, then restart the editor."), *BridgeTokenPath());
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Denied, TEXT("{\"error\":\"unauthorized\"}")));
				return true;
			}

			// Header keys are lowercased by the engine's request parser.
			const TArray<FString>* TokenHeader = Req.Headers.Find(TEXT("x-theatre-bridge-token"));
			if (!TokenHeader || TokenHeader->Num() != 1 || !ConstantTimeEquals((*TokenHeader)[0], ExpectedToken))
			{
				// Never log the presented value — a near-miss token is still a secret.
				UE_LOG(LogTheatreAgentBridge, Warning, TEXT("/exec rejected: missing or invalid X-Theatre-Bridge-Token."));
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Denied, TEXT("{\"error\":\"unauthorized\"}")));
				return true;
			}

			const FString Body = DecodeUtf8Body(Req.Body);

			TSharedPtr<FJsonObject> Parsed;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Body);
			if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
			{
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::BadRequest, TEXT("{\"error\":\"invalid json\"}")));
				return true;
			}

			FString Cmd;
			if (!Parsed->TryGetStringField(TEXT("cmd"), Cmd) || Cmd.IsEmpty())
			{
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::BadRequest, TEXT("{\"error\":\"missing 'cmd'\"}")));
				return true;
			}

			// Hop to the game thread — Python + USD stage live there.
			AsyncTask(ENamedThreads::GameThread, [Body, Cmd, Parsed, OnComplete]()
			{
				// Refusal for a call that waited too long behind an open editor transaction (same envelope as the bake refusal).
				auto Refuse = [OnComplete](const FString& Message)
				{
					TSharedRef<FJsonObject> Refused = MakeShared<FJsonObject>();
					Refused->SetBoolField(TEXT("ok"), false);
					Refused->SetBoolField(TEXT("refused"), true);
					Refused->SetStringField(TEXT("error"), Message);
					Refused->SetStringField(TEXT("result"), FString());
					FString RefusedStr;
					TSharedRef<TJsonWriter<>> RefusedWriter = TJsonWriterFactory<>::Create(&RefusedStr);
					FJsonSerializer::Serialize(Refused, RefusedWriter);
					OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Ok, RefusedStr));
				};
				// Open-transaction gate: runs now, or after the editor transaction (e.g. a viewport drag) closes - see RunOutsideTransaction.
				RunOutsideTransaction(Cmd, [Body, Cmd, Parsed, OnComplete]()
				{
					// Bake lock first, before anything is logged as a dispatch. Same envelope as the scene-camera
					// refusal below, so the agent host handles both alike.
					FString BakeRefusal;
					if (TryRefuseDuringBake(Cmd, BakeRefusal))
					{
						TSharedRef<FJsonObject> Refused = MakeShared<FJsonObject>();
						Refused->SetBoolField(TEXT("ok"), false);
						Refused->SetBoolField(TEXT("refused"), true);
						Refused->SetStringField(TEXT("error"), BakeRefusal);
						Refused->SetStringField(TEXT("result"), FString());
						FString RefusedStr;
						TSharedRef<TJsonWriter<>> RefusedWriter = TJsonWriterFactory<>::Create(&RefusedStr);
						FJsonSerializer::Serialize(Refused, RefusedWriter);
						OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Ok, RefusedStr));
						return;
					}

					// Log the call surface so the editor Output Log shows every
					// agent-driven dispatch with its arguments. We pretty-print
					// `kwargs` (the rich form most tools use) and fall back to
					// the raw payload otherwise.
					FString KwargsPretty;
					const TSharedPtr<FJsonObject>* KwargsObj = nullptr;
					if (Parsed->TryGetObjectField(TEXT("kwargs"), KwargsObj) && KwargsObj && KwargsObj->IsValid())
					{
						TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> KW =
							TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&KwargsPretty);
						FJsonSerializer::Serialize(KwargsObj->ToSharedRef(), KW);
					}
					UE_LOG(LogTheatreAgentBridge, Log, TEXT("[Theatre] dispatch %s\n%s"),
						*Cmd, KwargsPretty.IsEmpty() ? *Body : *KwargsPretty);

					const double DispatchStart = FPlatformTime::Seconds();
					FString DispatchError;
					const FString Result = RunDispatch(Body, DispatchError);

					UE_LOG(LogTheatreAgentBridge, Log, TEXT("[Theatre] %s -> %s"),
						*Cmd, Result.IsEmpty() ? TEXT("<empty>") : *Result);
					// Blocking proposal cost (doc 80b item 8): wall time of every agent dispatch, so the cost of an agent's
					// animlib.propose_* (a full op-list replay) can be read next to the editor's own hand-edit timings.
					UE_LOG(LogTheatreAgentBridge, Verbose, TEXT("[Theatre] %s wall %.1f ms"), *Cmd, (FPlatformTime::Seconds() - DispatchStart) * 1000.0);

					TSharedRef<FJsonObject> Wrap = MakeShared<FJsonObject>();
					FString RefusalMessage;
					if (TryExtractRefusal(Result, RefusalMessage))
					{
						// Scene-camera guard (theatre_dispatch_agent): a normal ok=false answer
						// naming the path. The bridge itself is unharmed.
						UE_LOG(LogTheatreAgentBridge, Warning, TEXT("[Theatre] %s refused: %s"), *Cmd, *RefusalMessage);
						Wrap->SetBoolField(TEXT("ok"), false);
						Wrap->SetBoolField(TEXT("refused"), true);
						Wrap->SetStringField(TEXT("error"), RefusalMessage);
						Wrap->SetStringField(TEXT("result"), FString());
					}
					else
					{
						Wrap->SetBoolField(TEXT("ok"), !Result.IsEmpty());
						Wrap->SetStringField(TEXT("result"), Result);
						if (!DispatchError.IsEmpty())
						{
							Wrap->SetStringField(TEXT("error"), DispatchError);
						}
					}

					FString WrapStr;
					TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&WrapStr);
					FJsonSerializer::Serialize(Wrap, Writer);

					OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Ok, WrapStr));
				}, MoveTemp(Refuse));
			});

			return true;
		})
	);

	HealthRouteHandle = Router->BindRoute(
		FHttpPath(TEXT("/healthz")),
		EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete) -> bool
		{
			// Liveness probe stays token-free (the local agent host polls it
			// before the token may exist), but never answers off-box — it
			// would fingerprint the exec port.
			if (!IsLoopbackPeer(Req.PeerAddress))
			{
				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Forbidden, TEXT("{\"error\":\"loopback only\"}")));
				return true;
			}
			OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Ok, TEXT("{\"ok\":true}")));
			return true;
		})
	);

	HttpServer.StartAllListeners();
	UE_LOG(LogTheatreAgentBridge, Log, TEXT("TheatreAgentBridge listening on http://localhost:%u"), BoundPort);
}

void FTheatreAgentBridgeModule::StopHttpServer()
{
	// Answer (refuse) any /exec still waiting behind an open transaction and drop the drain ticker before the routes go.
	ClearDeferredExecs();
	if (Router.IsValid())
	{
		if (ExecRouteHandle.IsValid())
		{
			Router->UnbindRoute(ExecRouteHandle);
			ExecRouteHandle.Reset();
		}
		if (HealthRouteHandle.IsValid())
		{
			Router->UnbindRoute(HealthRouteHandle);
			HealthRouteHandle.Reset();
		}
		Router.Reset();
	}

	if (BoundPort != 0 && FModuleManager::Get().IsModuleLoaded(TEXT("HTTPServer")))
	{
		FHttpServerModule::Get().StopAllListeners();
	}
	BoundPort = 0;
}

IMPLEMENT_MODULE(FTheatreAgentBridgeModule, TheatreAgentBridge)
