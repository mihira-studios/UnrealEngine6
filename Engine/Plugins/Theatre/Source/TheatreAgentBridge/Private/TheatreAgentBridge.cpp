// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentBridge.h"
#include "TheatreAgentSettings.h"

#include "TheatreGeomMeshMemoStore.h"

#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "IPAddress.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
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
	FString RunDispatch(const FString& PayloadJson)
	{
		if (!IPythonScriptPlugin::Get())
		{
			UE_LOG(LogTheatreAgentBridge, Error, TEXT("PythonScriptPlugin not loaded; /exec rejected."));
			return FString();
		}

		auto Utf8 = StringCast<UTF8CHAR>(*PayloadJson);
		const TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		const FString B64 = FBase64::Encode(Bytes);
		const FString PythonCmd = FString::Printf(TEXT("theatre_dispatch('%s')"), *B64);

		FPythonCommandEx Ex;
		Ex.Command = PythonCmd;
		Ex.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;

		const bool bOk = IPythonScriptPlugin::Get()->ExecPythonCommandEx(Ex);
		if (!bOk)
		{
			UE_LOG(LogTheatreAgentBridge, Error, TEXT("theatre_dispatch failed: %s"), *PayloadJson);
			return FString();
		}
		return Ex.CommandResult;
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

	// Shared-secret contract with Tools/AgentHost: single-line UTF-8 file next
	// to the agent host, deliberately NOT a Config/*.ini value so the secret
	// can never end up in a committable file. Re-read per request so the host
	// can create/rotate the token without an editor restart. Missing or empty
	// file -> empty string -> callers reject everything (fail-closed).
	FString LoadBridgeToken()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
		if (!Plugin.IsValid())
		{
			return FString();
		}

		const FString TokenPath = Plugin->GetBaseDir() / TEXT("Tools") / TEXT("AgentHost") / TEXT(".theatre_bridge_token");
		FString Token;
		if (!FFileHelper::LoadFileToString(Token, *TokenPath))
		{
			return FString();
		}
		Token.TrimStartAndEndInline();
		return Token;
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
	StartHttpServer();
}

void FTheatreAgentBridgeModule::ShutdownModule()
{
	StopHttpServer();
}

void FTheatreAgentBridgeModule::StartHttpServer()
{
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
					TEXT("/exec rejected: bridge token file missing or empty (Tools/AgentHost/.theatre_bridge_token)."));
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

				// Mesh-translator batch scope around the synchronous dispatch, exactly as
				// UTheatreStatics::ExecPythonCommandEx does: the agent's add/duplicate/delete drives the
				// same ~5 payload-fan-out re-parses, which this scope collapses to one and then purges.
				// Constructed on the game thread (here, inside the AsyncTask) where the notices resolve.
				FString Result;
				{
					FTheatreMeshDispatchBatchScope MeshBatchScope;
					Result = RunDispatch(Body);
				}

				UE_LOG(LogTheatreAgentBridge, Log, TEXT("[Theatre] %s -> %s"),
					*Cmd, Result.IsEmpty() ? TEXT("<empty>") : *Result);

				TSharedRef<FJsonObject> Wrap = MakeShared<FJsonObject>();
				Wrap->SetBoolField(TEXT("ok"), !Result.IsEmpty());
				Wrap->SetStringField(TEXT("result"), Result);

				FString WrapStr;
				TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&WrapStr);
				FJsonSerializer::Serialize(Wrap, Writer);

				OnComplete(MakeJsonResponse(EHttpServerResponseCodes::Ok, WrapStr));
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
