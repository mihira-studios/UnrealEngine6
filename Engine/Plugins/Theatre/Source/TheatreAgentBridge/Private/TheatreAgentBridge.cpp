// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentBridge.h"
#include "TheatreAgentSettings.h"

#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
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

				const FString Result = RunDispatch(Body);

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
		FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback& OnComplete) -> bool
		{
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
