// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/TheatreGenerateBuildService.h"

#include "Generate/TheatreGenerateHost.h"
#include "SetDesign/TheatreDressingProposal.h"
#include "SetDesign/TheatreDressingView.h"

#include "Blocking/TheatreGenAnimEdit.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentChatShared.h"
#include "TheatreRenderChild.h"
#include "TheatreStatics.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenerateBuild, Log, All);

#define LOCTEXT_NAMESPACE "TheatreGenerateBuildService"

namespace TheatreGenerateBuildServiceImpl
{
	/** Agent-turn source (TheatreAgentActivity.h): a running generation blocks a bake from starting, like a chat turn. */
	FName TurnSource() { return FName(TEXT("GenerateWindow")); }

	constexpr float WatchSeconds = 2.f;

	void Notify(const FString& Text, bool bFailure, float Seconds = 8.f)
	{
		FNotificationInfo Info(FText::FromString(Text));
		Info.ExpireDuration = Seconds;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bFailure ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
		}
	}

	TSharedPtr<FJsonObject> ReadObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
		return (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid()) ? Root : nullptr;
	}

	FString WriteJson(const TSharedRef<FJsonObject>& Obj, bool bPretty = false)
	{
		FString Out;
		if (bPretty)
		{
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
			FJsonSerializer::Serialize(Obj, Writer);
		}
		else
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Obj, Writer);
		}
		return Out;
	}

	/** The last non-empty line of a Python error (the message without the traceback). */
	FString LastLine(const FString& Error)
	{
		TArray<FString> Lines;
		Error.ParseIntoArrayLines(Lines, true);
		for (int32 I = Lines.Num() - 1; I >= 0; --I)
		{
			const FString L = Lines[I].TrimStartAndEnd();
			if (!L.IsEmpty())
			{
				return L;
			}
		}
		return Error;
	}

	/** Saved/Theatre/GenerateScriptProps.json: {"schema": 1, "sequences": {"<seq dir>": [{type, category, code, name}]}}. */
	FString ScriptPropsFile()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Theatre"), TEXT("GenerateScriptProps.json"));
	}

	FString SequenceKey(const FString& SequenceDir)
	{
		FString Key = SequenceDir.Replace(TEXT("\\"), TEXT("/")).ToLower();
		while (Key.EndsWith(TEXT("/")))
		{
			Key.LeftChopInline(1);
		}
		return Key;
	}

	TSharedRef<FJsonObject> ReadScriptPropsFile()
	{
		FString Text;
		if (FFileHelper::LoadFileToString(Text, *ScriptPropsFile()))
		{
			if (TSharedPtr<FJsonObject> Root = ReadObject(Text))
			{
				return Root.ToSharedRef();
			}
			UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("%s is not JSON; starting a new one"), *ScriptPropsFile());
		}
		TSharedRef<FJsonObject> Fresh = MakeShared<FJsonObject>();
		Fresh->SetNumberField(TEXT("schema"), 1);
		Fresh->SetObjectField(TEXT("sequences"), MakeShared<FJsonObject>());
		return Fresh;
	}

	TArray<FTheatreGenerateTarget> ReadTargets(const TArray<TSharedPtr<FJsonValue>>& Array)
	{
		TArray<FTheatreGenerateTarget> Out;
		for (const TSharedPtr<FJsonValue>& V : Array)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			if (V.IsValid() && V->TryGetObject(O) && O)
			{
				FTheatreGenerateTarget T;
				(*O)->TryGetStringField(TEXT("type"), T.Type);
				(*O)->TryGetStringField(TEXT("category"), T.Category);
				(*O)->TryGetStringField(TEXT("code"), T.Code);
				(*O)->TryGetStringField(TEXT("name"), T.Name);
				if (T.IsValid())
				{
					Out.Add(MoveTemp(T));
				}
			}
		}
		return Out;
	}

	int32 GJobCounterForLog = 0;
}

// =========================================================================================================
// Lifetime
// =========================================================================================================

UTheatreGenerateBuildService* UTheatreGenerateBuildService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenerateBuildService>() : nullptr;
}

void UTheatreGenerateBuildService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WatchTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UTheatreGenerateBuildService::TickWatchSequence), TheatreGenerateBuildServiceImpl::WatchSeconds);

	SwapCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("Theatre.Generate.Swap"),
		TEXT("Theatre.Generate.Swap <category> <code>: swap the open sequence's stand-ins of a PUBLISHED props asset through the ")
		TEXT("blockout tag sweep (what Approve does after publishing; for a Shot Design approve, re-run it in Set Design)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 2)
			{
				UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("usage: Theatre.Generate.Swap <category> <code>"));
				return;
			}
			FTheatreGenerateTarget Target;
			Target.Type = TEXT("props");
			Target.Category = Args[0];
			Target.Code = Args[1];
			SweepAfterApprove(Target);
		}),
		ECVF_Default);
}

void UTheatreGenerateBuildService::Deinitialize()
{
	// Editor exit (doc 140 s2: "Engine exit: cancel"). No Python here: the row stays `building` and the next tab open
	// marks it stopped (FinishStaleBuildingRows). The queue is dropped: nothing pending has begun a version.
	if (Active.IsValid())
	{
		UE_LOG(LogTheatreGenerateBuild, Log, TEXT("exit: cancelling the build of %s v%d (marked stopped on the next open)"),
			*Active->Target.Key(), Active->Version);
	}
	ReleaseRequest(/*bCancelHttp*/ true);
	Active.Reset();
	ActiveKwargs.Reset();
	Queue.Reset();
	PendingRequests.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(StartTicker);
	FTSTicker::GetCoreTicker().RemoveTicker(WatchTicker);
	StartTicker.Reset();
	WatchTicker.Reset();
	if (SwapCommand)
	{
		IConsoleManager::Get().UnregisterConsoleObject(SwapCommand);
		SwapCommand = nullptr;
	}
	Super::Deinitialize();
}

// =========================================================================================================
// Queue
// =========================================================================================================

bool UTheatreGenerateBuildService::Enqueue(const FRequest& Request, FString& OutError)
{
	if (!Request.Target.IsValid())
	{
		OutError = TEXT("Generate It needs an asset type, category and code.");
		return false;
	}
	const FString Key = Request.Target.Key();
	switch (Queue.Enqueue(Key))
	{
	case FTheatreGenerateQueue::EEnqueue::AlreadyActive:
		OutError = FString::Printf(TEXT("%s is already being built."), *Request.Target.DisplayName());
		return false;
	case FTheatreGenerateQueue::EEnqueue::AlreadyQueued:
		OutError = FString::Printf(TEXT("%s is already queued."), *Request.Target.DisplayName());
		return false;
	case FTheatreGenerateQueue::EEnqueue::Queued:
		break;
	}
	PendingRequests.Add(Key, Request);
	UE_LOG(LogTheatreGenerateBuild, Log, TEXT("queued %s (%s), %d pending, in flight: %s"), *Key, Request.bSeed ? TEXT("seed") : TEXT("user"),
		Queue.NumPending(), Queue.HasActive() ? *Queue.GetActive() : TEXT("none"));
	OnBuildStateChanged.Broadcast(Key);
	ScheduleStartNext();
	return true;
}

int32 UTheatreGenerateBuildService::EnqueueSeedBuilds(const FTheatreDressingView& View, TArray<FString>* OutSkipped)
{
	using namespace TheatreGenerateBuildServiceImpl;
	const TArray<FTheatreGenerateTarget> Candidates = TheatreGenerateBuild::SeedCandidates(View);
	if (Candidates.Num() == 0)
	{
		return 0;
	}
	const FString SequenceDir = TheatreGenerateBuild::FindSequenceDir(View.StagePath,
		[](const FString& Path) { return IFileManager::Get().FileExists(*Path); });
	if (!SequenceDir.IsEmpty())
	{
		RememberScriptProps(SequenceDir, Candidates);
	}

	int32 Queued = 0;
	for (const FTheatreGenerateTarget& Target : Candidates)
	{
		const FString Key = Target.Key();
		if (Queue.IsActive(Key) || Queue.IsPending(Key))
		{
			continue;
		}
		TSharedPtr<FJsonObject> Kwargs;
		FString Error;
		if (!TheatreAssetGenerate::MakeKwargs(Target.Type, Target.Category, Target.Code, Kwargs, Error))
		{
			UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("seed: %s not queued: %s"), *Key, *Error);
			continue;
		}
		// The skip check reads session.json only: describe=False keeps the warehouse (network) out of the seed.
		Kwargs->SetBoolField(TEXT("describe"), false);
		FString Json;
		FTheatreGenerateSession Session;
		if (!CallGenerate(TEXT("generate_session_open"), Kwargs.ToSharedRef(), Json, Error) || !TheatreGenerateJson::ParseSession(Json, Session, Error))
		{
			UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("seed: %s not queued, its session could not be read: %s"), *Key, *LastLine(Error));
			continue;
		}
		Summaries.Add(Key, FTheatreGenerateKeySummary::FromVersions(Session.Versions));
		if (!Session.bAllowed)
		{
			UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("seed: %s not queued: %s"), *Key, *Session.Refusal);
			continue;
		}
		if (TheatreGenerateBuild::HasLiveVersion(Session.Versions))
		{
			UE_LOG(LogTheatreGenerateBuild, Log, TEXT("seed: %s already built (a building / ready version exists); no second v001"), *Key);
			if (OutSkipped)
			{
				OutSkipped->Add(Target.Code);
			}
			continue;
		}
		FRequest Request;
		Request.Target = Target;
		Request.bSeed = true;
		Request.SeedSequence = View.Sequence;
		Request.SeedProposalId = View.ProposalId;
		if (const FTheatreDressingEntry* Entry = View.Entries.FindByPredicate(
				[&Target](const FTheatreDressingEntry& E) { return E.Code == Target.Code; }))
		{
			Request.SeedBrief = TheatreGenerateBuild::MakeSeedBrief(Entry->Name, Entry->SizeCm, Entry->Reason);
		}
		if (Enqueue(Request, Error))
		{
			++Queued;
		}
	}
	return Queued;
}

void UTheatreGenerateBuildService::Stop(const FString& Key)
{
	if (Queue.IsActive(Key) && Active.IsValid())
	{
		Active->Mapper.MarkInterrupted(TEXT("Stopped."));
		CompleteActive(/*bStoppedByUser*/ true);
		return;
	}
	if (Queue.RemovePending(Key))
	{
		PendingRequests.Remove(Key);
		Outcomes.Add(Key, FTheatreGenerateOutcome{ TEXT("Removed from the queue before it started. Nothing was built."), false });
		OnBuildStateChanged.Broadcast(Key);
	}
}

FString UTheatreGenerateBuildService::GetActiveName() const
{
	return Active.IsValid() ? Active->Target.DisplayName() : FString();
}

bool UTheatreGenerateBuildService::IsBuildingVersion(const FString& Key, int32 Version) const
{
	return Active.IsValid() && Queue.IsActive(Key) && Active->Version == Version;
}

const FTheatreGenerateActiveJob* UTheatreGenerateBuildService::GetActiveJob(const FString& Key) const
{
	return Active.IsValid() && Queue.IsActive(Key) ? Active.Get() : nullptr;
}

void UTheatreGenerateBuildService::NoteSession(const FString& Key, const TArray<FTheatreGenerateVersion>& Versions)
{
	Summaries.Add(Key, FTheatreGenerateKeySummary::FromVersions(Versions));
}

const TArray<FString>& UTheatreGenerateBuildService::GetReferences(const FString& Key) const
{
	static const TArray<FString> None;
	const TArray<FString>* Found = References.Find(Key);
	return Found ? *Found : None;
}

void UTheatreGenerateBuildService::SetReferences(const FString& Key, TArray<FString> Paths)
{
	if (Paths.Num() == 0)
	{
		References.Remove(Key);
	}
	else
	{
		References.Add(Key, MoveTemp(Paths));
	}
}

void UTheatreGenerateBuildService::ScheduleStartNext()
{
	// Next tick, never inline: Enqueue may be called from a seed / click handler, and a job's end from inside its own
	// HTTP callback; starting the next request there would nest Python and HTTP work in someone else's frame.
	if (StartTicker.IsValid() || Queue.HasActive() || Queue.NumPending() == 0)
	{
		return;
	}
	StartTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UTheatreGenerateBuildService::TickStartNext), 0.f);
}

bool UTheatreGenerateBuildService::TickStartNext(float)
{
	StartTicker.Reset();
	if (!IsEngineExitRequested())
	{
		StartNext();
	}
	return false;
}

void UTheatreGenerateBuildService::FailBeforeRequest(const FString& Key, const FString& Reason, bool bError)
{
	UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("%s not built: %s"), *Key, *Reason);
	Outcomes.Add(Key, FTheatreGenerateOutcome{ Reason, bError });
	Active.Reset();
	ActiveKwargs.Reset();
	Queue.FinishActive();
	OnBuildStateChanged.Broadcast(Key);
	ScheduleStartNext();
}

void UTheatreGenerateBuildService::StartNext()
{
	using namespace TheatreGenerateBuildServiceImpl;
	const FString Key = Queue.StartNext();
	if (Key.IsEmpty())
	{
		return;
	}
	FRequest Request;
	if (!PendingRequests.RemoveAndCopyValue(Key, Request))
	{
		FailBeforeRequest(Key, TEXT("internal: the queued request was lost."));
		return;
	}
	Active = MakeUnique<FTheatreGenerateActiveJob>();
	Active->Target = Request.Target;

	TSharedPtr<FJsonObject> BaseKwargs;
	FString Error;
	if (!TheatreAssetGenerate::MakeKwargs(Request.Target.Type, Request.Target.Category, Request.Target.Code, BaseKwargs, Error))
	{
		FailBeforeRequest(Key, Error);
		return;
	}
	ActiveKwargs = BaseKwargs;
	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT")).TrimStartAndEnd();
	if (Proj.IsEmpty())
	{
		FailBeforeRequest(Key, TEXT("MVL_PROJECT is not set, so the agent's conversation cannot be named (doc 135: generate:<proj>:...). Start Theatre from the launcher."));
		return;
	}

	// describe=True here and only here (doc 140 s2): the request forwards context.asset, description included.
	const TSharedRef<FJsonObject> OpenKwargs = MakeShared<FJsonObject>();
	OpenKwargs->Values = BaseKwargs->Values;
	FString Json;
	FTheatreGenerateSession Session;
	if (!CallGenerate(TEXT("generate_session_open"), OpenKwargs, Json, Error) || !TheatreGenerateJson::ParseSession(Json, Session, Error))
	{
		FailBeforeRequest(Key, FString::Printf(TEXT("generate_session_open failed: %s"), *LastLine(Error)));
		return;
	}
	Summaries.Add(Key, FTheatreGenerateKeySummary::FromVersions(Session.Versions));
	if (!Session.bAllowed)
	{
		FailBeforeRequest(Key, Session.Refusal.IsEmpty() ? FString(TEXT("This asset cannot be generated here.")) : Session.Refusal);
		return;
	}
	if (Request.bSeed && TheatreGenerateBuild::HasLiveVersion(Session.Versions))
	{
		// Built (or started by the user) between the seed and now: the seed never adds a second version.
		FailBeforeRequest(Key, TEXT("Already built: the set dressing seed did not start another version."), /*bError*/ false);
		return;
	}

	FString Direction = Request.Direction.TrimStartAndEnd();
	if (Request.bSeed)
	{
		Direction = TheatreGenerateBuild::MakeSeedDirection(Request.SeedSequence, Request.SeedProposalId, Session.Asset.Description, Request.SeedBrief);
	}

	const TSharedRef<FJsonObject> BeginKwargs = MakeShared<FJsonObject>();
	BeginKwargs->Values = BaseKwargs->Values;
	BeginKwargs->SetStringField(TEXT("direction"), Direction);
	int32 Version = 0;
	FString DraftLayer;
	if (!CallGenerate(TEXT("generate_version_begin"), BeginKwargs, Json, Error) || !TheatreGenerateJson::ParseBegin(Json, Version, DraftLayer, Error))
	{
		FailBeforeRequest(Key, FString::Printf(TEXT("generate_version_begin failed: %s"), *LastLine(Error)));
		return;
	}
	Active->Version = Version;
	Active->Direction = Direction;
	Active->DraftLayer = DraftLayer;
	{
		// The row as begin recorded it, so the panel says "building" before the next session read.
		FTheatreGenerateKeySummary& Summary = Summaries.FindOrAdd(Key);
		Summary.bKnown = true;
		Summary.LatestVersion = FMath::Max(Summary.LatestVersion, Version);
		Summary.LatestState = ETheatreGenerateState::Building;
	}
	UE_LOG(LogTheatreGenerateBuild, Log, TEXT("job %d: %s v%d started (%s): %s"), ++GJobCounterForLog, *Key, Version,
		Request.bSeed ? TEXT("seed") : TEXT("user"), *Direction);
	OnBuildStateChanged.Broadcast(Key);

	FString SendError;
	if (!SendRequest(Request, Session.AssetJson.IsValid() ? Session.AssetJson.ToSharedRef() : MakeShared<FJsonObject>(),
		BaseKwargs->GetStringField(TEXT("proj_root")), SendError))
	{
		Active->Mapper.MarkInterrupted(SendError);
		CompleteActive(/*bStoppedByUser*/ false);
	}
}

// =========================================================================================================
// The agent stream (moved from STheatreGenerateWindow; behaviour unchanged)
// =========================================================================================================

bool UTheatreGenerateBuildService::SendRequest(const FRequest& Request, const TSharedRef<FJsonObject>& AssetJson, const FString& ProjRoot, FString& OutError)
{
	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT")).TrimStartAndEnd();
	const FTheatreGenerateTarget& Target = Active->Target;

	// Doc 135 s4: the existing chat request (the host's ChatRequest: prompt, conversation_id, context), surface "generate".
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	Context->SetStringField(TEXT("surface"), TEXT("generate"));
	Context->SetObjectField(TEXT("asset"), AssetJson);
	Context->SetField(TEXT("version"), MakeShared<FJsonValueNumberString>(FString::FromInt(Active->Version)));
	Context->SetStringField(TEXT("draft_layer"), Active->DraftLayer);
	Context->SetStringField(TEXT("proj_root"), ProjRoot);
	// Doc 140 s6: the reference strip's images, absolute paths. Sent ONLY when there are some, so a request without them is
	// byte-identical to the doc 135 wire format (an older agent host that refuses unknown fields keeps working).
	if (Request.ReferenceImages.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> Images;
		for (const FString& Path : Request.ReferenceImages)
		{
			Images.Add(MakeShared<FJsonValueString>(Path));
		}
		Context->SetArrayField(TEXT("reference_images"), Images);
	}

	FString AssetType, AssetCategory, AssetCode;
	AssetJson->TryGetStringField(TEXT("type"), AssetType);
	AssetJson->TryGetStringField(TEXT("category"), AssetCategory);
	AssetJson->TryGetStringField(TEXT("code"), AssetCode);

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	// The direction IS the message. An empty one reads as the version row's own label for it.
	Body->SetStringField(TEXT("prompt"), Active->Direction.IsEmpty() ? FString(TEXT("From the description only.")) : Active->Direction);
	Body->SetStringField(TEXT("conversation_id"), TheatreGenerateJson::MakeConversationId(Proj,
		AssetType.IsEmpty() ? Target.Type : AssetType, AssetCategory.IsEmpty() ? Target.Category : AssetCategory, AssetCode.IsEmpty() ? Target.Code : AssetCode));
	Body->SetObjectField(TEXT("context"), Context);
	FString BodyText;
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&BodyText);
		FJsonSerializer::Serialize(Body, Writer);
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest = TheatreAgentChatShared::CreateChatRequest();
	const FString Url = HttpRequest->GetURL();
	if (Url.IsEmpty())
	{
		OutError = TEXT("Project Settings > Plugins > Theatre Agents > Chat Backend Url is empty.");
		return false;
	}
	HttpRequest->SetContentAsString(BodyText);

	const TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn = FTheatreAgentTurn::Begin(TheatreGenerateBuildServiceImpl::TurnSource());
	const TSharedRef<TheatreAgentChatShared::FNdjsonCursor, ESPMode::ThreadSafe> Cursor = MakeShared<TheatreAgentChatShared::FNdjsonCursor, ESPMode::ThreadSafe>();
	const TSharedRef<bool, ESPMode::ThreadSafe> Cancelled = MakeShared<bool, ESPMode::ThreadSafe>(false);
	const TWeakObjectPtr<UTheatreGenerateBuildService> WeakSelf(this);
	const uint32 Serial = ++RequestSerial;

	// HTTP delegates complete on the game thread (the engine default, as the chat panels rely on), so the service and the
	// Python calls below are only ever touched there. Nothing here cancels the request from inside its own callback.
	HttpRequest->OnRequestProgress64().BindLambda(
		[WeakSelf, Cursor, Cancelled, Serial](FHttpRequestPtr Req, uint64, uint64)
		{
			UTheatreGenerateBuildService* Live = WeakSelf.Get();
			if (*Cancelled || !Live || Live->RequestSerial != Serial)
			{
				return;
			}
			TheatreAgentChatShared::DrainNdjson(Req->GetResponse(), *Cursor,
				[Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });
		});

	HttpRequest->OnProcessRequestComplete().BindLambda(
		[WeakSelf, Cursor, Cancelled, Serial, Turn, Url](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
			Turn->End();	// every completion ends the turn, before any early-out (idempotent)
			UTheatreGenerateBuildService* Live = WeakSelf.Get();
			if (*Cancelled || !Live || Live->RequestSerial != Serial || IsEngineExitRequested())
			{
				return;
			}
			TheatreAgentChatShared::DrainNdjson(Response, *Cursor,
				[Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });
			TheatreAgentChatShared::FlushNdjsonTail(*Cursor,
				[Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });

			// HandleStreamEvent may have completed the job (and even started none yet: the next starts on a later tick).
			if (Live->RequestSerial == Serial && Live->Active.IsValid() && Live->Active->Mapper.IsRunning())
			{
				FString Reason;
				if (!bSuccess || !Response.IsValid())
				{
					Reason = FString::Printf(TEXT("No response from the agent service at %s. Is the agent host running? (Project Settings > Plugins > Theatre Agents > Chat Backend Url)"), *Url);
				}
				else if (Response->GetResponseCode() < 200 || Response->GetResponseCode() >= 300)
				{
					const FString Detail = Response->GetContentAsString().TrimStartAndEnd().Left(300);
					Reason = Detail.IsEmpty()
						? FString::Printf(TEXT("The agent service returned HTTP %d."), Response->GetResponseCode())
						: FString::Printf(TEXT("The agent service returned HTTP %d: %s"), Response->GetResponseCode(), *Detail);
				}
				else
				{
					Reason = TEXT("The agent stream ended without a final line, so the version was not finished.");
				}
				Live->Active->Mapper.MarkInterrupted(Reason);
				Live->CompleteActive(/*bStoppedByUser*/ false);
			}
			if (Live->RequestSerial == Serial)
			{
				Live->ActiveRequest.Reset();
				Live->ActiveCancelled.Reset();
				Live->ActiveTurn.Reset();
			}
		});

	ActiveRequest = HttpRequest;
	ActiveCancelled = Cancelled;
	ActiveTurn = Turn;
	const FString Key = Target.Key();
	// Sent once the sign-in token is on it, never stalling the editor. With no token it is sent without one (the tab's
	// banner says so); a ProcessRequest that refuses fires the completion itself, which marks the version interrupted.
	TheatreAgentChatShared::SendChatRequest(HttpRequest, Cancelled,
		[WeakSelf, Key](const FString& Reason)
		{
			if (UTheatreGenerateBuildService* Live = WeakSelf.Get())
			{
				Live->Outcomes.Add(Key, FTheatreGenerateOutcome{ TheatreAgentChatShared::FormatChatTokenFailure(Reason), true });
				Live->OnJobStepsChanged.Broadcast(Key);
			}
		});
	return true;
}

void UTheatreGenerateBuildService::HandleStreamEvent(const TSharedPtr<FJsonObject>& Event)
{
	if (!Active.IsValid())
	{
		return;
	}
	TheatreAgentChatShared::EndTurnIfTerminal(Event, ActiveTurn);
	if (Active->Mapper.HandleEvent(Event))
	{
		OnJobStepsChanged.Broadcast(Active->Target.Key());
		if (!Active->Mapper.IsRunning())
		{
			CompleteActive(/*bStoppedByUser*/ false);
		}
	}
}

void UTheatreGenerateBuildService::ReleaseRequest(bool bCancelHttp)
{
	// Flag first: a CancelRequest may fire the completion re-entrantly, and it must see itself as abandoned.
	++RequestSerial;
	if (ActiveCancelled.IsValid())
	{
		*ActiveCancelled = true;
	}
	if (bCancelHttp && ActiveRequest.IsValid())
	{
		ActiveRequest->CancelRequest();
	}
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
	}
	ActiveRequest.Reset();
	ActiveCancelled.Reset();
	ActiveTurn.Reset();
}

void UTheatreGenerateBuildService::CompleteActive(bool bStoppedByUser)
{
	if (!Active.IsValid())
	{
		return;
	}
	const FTheatreGenerateTarget Target = Active->Target;
	const FString Key = Target.Key();
	const int32 Version = Active->Version;
	const bool bReady = !bStoppedByUser && Active->Mapper.GetOutcome() == FTheatreGenerateStreamMapper::EOutcome::Ready;
	// A question answered, nothing built: the begun version row is closed as stopped (no theatre_py change), never ready.
	const bool bAnswered = !bStoppedByUser && Active->Mapper.GetOutcome() == FTheatreGenerateStreamMapper::EOutcome::Answered;
	const FString FailureReason = Active->Mapper.GetFailureReason();
	const FString AnswerText = Active->Mapper.GetFinalText().TrimStartAndEnd();
	const bool bPartial = bReady && Active->Mapper.WasPartial();
	// Possibly inside the request's own progress callback: abandon it (callbacks become no-ops); only the user's Stop
	// cancels the HTTP request, and never from in there. A `final` ends the host's stream anyway.
	ReleaseRequest(/*bCancelHttp*/ bStoppedByUser);

	const ETheatreGenerateState State = (bStoppedByUser || bAnswered) ? ETheatreGenerateState::Stopped
		: (bReady ? ETheatreGenerateState::Ready : ETheatreGenerateState::Failed);
	FString FinishError;
	if (Version > 0 && !IsEngineExitRequested())
	{
		FinishVersion(Version, State, FinishError);
	}

	FTheatreGenerateOutcome Outcome;
	if (bStoppedByUser)
	{
		Outcome.Text = FString::Printf(TEXT("v%d stopped. Nothing more is read from the agent; the other versions are unchanged."), Version);
	}
	else if (bAnswered)
	{
		Outcome.Text = AnswerText.IsEmpty() ? FString(TEXT("The agent answered; nothing was built.")) : AnswerText;
	}
	else if (!bReady)
	{
		Outcome.Text = FString::Printf(TEXT("v%d failed: %s"), Version, *FailureReason);
		Outcome.bError = true;
	}
	else
	{
		// Read before ReleaseRequest (AnswerText / bPartial above): the request and its mapper may be gone by now.
		Outcome.Text = bPartial
			? FString::Printf(TEXT("v%d is ready; the agent marked it partial%s%s"), Version,
				AnswerText.IsEmpty() ? TEXT(".") : TEXT(": "), *AnswerText)
			: FString::Printf(TEXT("v%d is ready."), Version);
	}
	if (!FinishError.IsEmpty())
	{
		Outcome.Text += TEXT("\n") + FinishError;
		Outcome.bError = true;
	}
	Outcomes.Add(Key, Outcome);
	if (Outcome.bError)
	{
		UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("%s: %s"), *Key, *Outcome.Text);
	}
	else
	{
		UE_LOG(LogTheatreGenerateBuild, Log, TEXT("%s: %s"), *Key, *Outcome.Text);
	}

	const TSharedPtr<FJsonObject> Kwargs = ActiveKwargs;
	Active.Reset();
	ActiveKwargs.Reset();
	Queue.FinishActive();
	if (Kwargs.IsValid() && !IsEngineExitRequested())
	{
		RefreshSummary(Key, Kwargs.ToSharedRef());
	}
	OnBuildStateChanged.Broadcast(Key);
	if (bReady && FinishError.IsEmpty())
	{
		OnVersionReady.Broadcast(Target, Version);
		// Doc 140 s3: the tab appears when the version is ready, without taking focus from a busy user.
		TheatreGenerateHost::OpenInBackground(Target);
	}
	ScheduleStartNext();
}

bool UTheatreGenerateBuildService::CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson, FString& OutError) const
{
	return TheatreAssetGenerate::CallHandler(Command, Kwargs, OutJson, OutError);
}

void UTheatreGenerateBuildService::FinishVersion(int32 Version, ETheatreGenerateState State, FString& OutError)
{
	if (!ActiveKwargs.IsValid())
	{
		OutError = TEXT("internal: no kwargs for generate_version_finish");
		return;
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->Values = ActiveKwargs->Values;
	// Written as a bare integer (a number value could print as 4.0, and the handler names a folder from it).
	Kwargs->SetField(TEXT("version"), MakeShared<FJsonValueNumberString>(FString::FromInt(Version)));
	Kwargs->SetStringField(TEXT("state"), TheatreGenerateJson::StateToString(State));
	FString Json, Error;
	if (!CallGenerate(TEXT("generate_version_finish"), Kwargs, Json, Error))
	{
		OutError = FString::Printf(TEXT("generate_version_finish failed: %s"), *TheatreGenerateBuildServiceImpl::LastLine(Error));
		return;
	}
	FTheatreGenerateVersion Row;
	if (!TheatreGenerateJson::ParseVersionRowText(Json, Row, Error))
	{
		OutError = Error;
	}
}

void UTheatreGenerateBuildService::RefreshSummary(const FString& Key, const TSharedRef<FJsonObject>& BaseKwargs)
{
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->Values = BaseKwargs->Values;
	Kwargs->SetBoolField(TEXT("describe"), false);
	FString Json, Error;
	FTheatreGenerateSession Session;
	if (CallGenerate(TEXT("generate_session_open"), Kwargs, Json, Error) && TheatreGenerateJson::ParseSession(Json, Session, Error))
	{
		Summaries.Add(Key, FTheatreGenerateKeySummary::FromVersions(Session.Versions));
	}
}

// =========================================================================================================
// A sequence's script props: remembered on seed, their tabs rebuilt when the sequence is opened again (doc 140 s3)
// =========================================================================================================

void UTheatreGenerateBuildService::RememberScriptProps(const FString& SequenceDir, const TArray<FTheatreGenerateTarget>& Targets)
{
	using namespace TheatreGenerateBuildServiceImpl;
	const TSharedRef<FJsonObject> Root = ReadScriptPropsFile();
	TSharedPtr<FJsonObject> Sequences;
	{
		const TSharedPtr<FJsonObject>* Found = nullptr;
		Sequences = Root->TryGetObjectField(TEXT("sequences"), Found) && Found ? *Found : MakeShared<FJsonObject>();
	}
	const FString SeqKey = SequenceKey(SequenceDir);
	TArray<FTheatreGenerateTarget> Merged;
	{
		const TArray<TSharedPtr<FJsonValue>>* Old = nullptr;
		if (Sequences->TryGetArrayField(SeqKey, Old) && Old)
		{
			Merged = ReadTargets(*Old);
		}
	}
	for (const FTheatreGenerateTarget& T : Targets)
	{
		const FString Key = T.Key();
		if (!Merged.ContainsByPredicate([&Key](const FTheatreGenerateTarget& M) { return M.Key() == Key; }))
		{
			Merged.Add(T);
		}
	}
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const FTheatreGenerateTarget& T : Merged)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("type"), T.Type);
		O->SetStringField(TEXT("category"), T.Category);
		O->SetStringField(TEXT("code"), T.Code);
		O->SetStringField(TEXT("name"), T.Name);
		Array.Add(MakeShared<FJsonValueObject>(O));
	}
	Sequences->SetArrayField(SeqKey, Array);
	Root->SetObjectField(TEXT("sequences"), Sequences);
	if (!FFileHelper::SaveStringToFile(WriteJson(Root, /*bPretty*/ true), *ScriptPropsFile()))
	{
		UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("could not write %s: the script props' tabs will not come back after a restart"), *ScriptPropsFile());
	}
	// Seeded in this session: its tabs come from the builds themselves, not from a restore.
	RestoredSequences.Add(SeqKey);
}

bool UTheatreGenerateBuildService::TickWatchSequence(float)
{
	// A render child (-TheatreRenderManifest) is headless: no tabs to rebuild.
	if (IsEngineExitRequested() || TheatreRenderChild::IsRenderChild())
	{
		return true;
	}
	const FString RootLayer = UTheatreDressingProposalService::ResolveStagePath();
	if (RootLayer == WatchedRootLayer)
	{
		return true;
	}
	WatchedRootLayer = RootLayer;
	const FString SequenceDir = RootLayer.IsEmpty() ? FString()
		: TheatreGenerateBuild::FindSequenceDir(RootLayer, [](const FString& Path) { return IFileManager::Get().FileExists(*Path); });
	const FString SeqKey = TheatreGenerateBuildServiceImpl::SequenceKey(SequenceDir);
	if (SeqKey == WatchedSequenceDir)
	{
		return true;
	}
	WatchedSequenceDir = SeqKey;
	if (!SeqKey.IsEmpty() && !RestoredSequences.Contains(SeqKey))
	{
		RestoredSequences.Add(SeqKey);
		RestoreTabsFor(SequenceDir);
	}
	return true;
}

void UTheatreGenerateBuildService::RestoreTabsFor(const FString& SequenceDir)
{
	using namespace TheatreGenerateBuildServiceImpl;
	const TSharedRef<FJsonObject> Root = ReadScriptPropsFile();
	const TSharedPtr<FJsonObject>* Sequences = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
	if (!Root->TryGetObjectField(TEXT("sequences"), Sequences) || !Sequences || !(*Sequences)->TryGetArrayField(SequenceKey(SequenceDir), Array) || !Array)
	{
		return;
	}
	int32 Opened = 0;
	for (const FTheatreGenerateTarget& Target : ReadTargets(*Array))
	{
		const FString Key = Target.Key();
		if (Queue.IsActive(Key) || Queue.IsPending(Key) || Approved.Contains(Key))
		{
			continue;
		}
		TSharedPtr<FJsonObject> Kwargs;
		FString Error, Json;
		if (!TheatreAssetGenerate::MakeKwargs(Target.Type, Target.Category, Target.Code, Kwargs, Error))
		{
			continue;
		}
		Kwargs->SetBoolField(TEXT("describe"), false);
		FTheatreGenerateSession Session;
		if (!CallGenerate(TEXT("generate_session_open"), Kwargs.ToSharedRef(), Json, Error) || !TheatreGenerateJson::ParseSession(Json, Session, Error))
		{
			UE_LOG(LogTheatreGenerateBuild, Warning, TEXT("restore: %s skipped, its session could not be read: %s"), *Key, *LastLine(Error));
			continue;
		}
		const FTheatreGenerateKeySummary Summary = FTheatreGenerateKeySummary::FromVersions(Session.Versions);
		Summaries.Add(Key, Summary);
		// "Ready versions without an approve" (doc 140 s3). Approve writes the LOCAL publish first (doc 135 s2), so its
		// folder existing = approved. The site (T:) is deliberately not stat'ed here: an unmounted drive must not stall
		// the editor on a sequence open.
		const bool bApprovedLocally = !Session.PublishDirLocal.IsEmpty() && IFileManager::Get().DirectoryExists(*Session.PublishDirLocal);
		if (Summary.LatestReadyVersion > 0 && !bApprovedLocally)
		{
			TheatreGenerateHost::OpenInBackground(Target);
			++Opened;
		}
	}
	UE_LOG(LogTheatreGenerateBuild, Log, TEXT("restore: %s - %d Generate It tab(s) for ready, unapproved script props"), *SequenceDir, Opened);
}

// =========================================================================================================
// After Approve: the tag sweep (doc 140 s4)
// =========================================================================================================

void UTheatreGenerateBuildService::SweepAfterApprove(const FTheatreGenerateTarget& Target)
{
	using namespace TheatreGenerateBuildServiceImpl;
	// The sweep's mapping is a props mapping (doc 140 s4); other types have no stand-ins to swap.
	if (!Target.Type.Equals(TEXT("props"), ESearchCase::IgnoreCase) || !Target.IsValid())
	{
		return;
	}
	const FString StagePath = UTheatreDressingProposalService::ResolveStagePath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTheatreGenerateBuild, Log, TEXT("sweep after approve of %s: no scene is open, nothing to swap"), *Target.Key());
		return;
	}

	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("asset_type"), TEXT("props"));
	Spec->SetStringField(TEXT("asset_category"), Target.Category);
	Spec->SetStringField(TEXT("asset_name"), Target.Code);
	Spec->SetStringField(TEXT("scale_policy"), TEXT("uniform-or-none"));
	const TSharedRef<FJsonObject> Mapping = MakeShared<FJsonObject>();
	Mapping->SetObjectField(Target.Code, Spec);
	const TSharedRef<FJsonObject> PlanKwargs = MakeShared<FJsonObject>();
	PlanKwargs->SetStringField(TEXT("stage_path"), StagePath);
	PlanKwargs->SetObjectField(TEXT("mapping"), Mapping);

	FString PlanJson, Error;
	if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("querylib.plan_blockout_sweep"), PlanKwargs, PlanJson, Error))
	{
		Notify(FString::Printf(TEXT("%s is published, but its stand-ins in this scene were not swapped: %s"), *Target.DisplayName(), *LastLine(Error)), true, 12.f);
		return;
	}
	const TSharedPtr<FJsonObject> Plan = ReadObject(PlanJson);
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	FString PlanToken;
	if (!Plan.IsValid() || !Plan->TryGetArrayField(TEXT("plan"), Entries) || !Entries || !Plan->TryGetStringField(TEXT("plan_token"), PlanToken))
	{
		Notify(FString::Printf(TEXT("%s is published, but the sweep plan could not be read, so nothing was swapped."), *Target.DisplayName()), true, 12.f);
		return;
	}

	// The sweep's own refusals: prims of this tag it will not touch, with its reasons.
	TArray<FString> Refusals;
	const TArray<TSharedPtr<FJsonValue>>* Flagged = nullptr;
	if (Plan->TryGetArrayField(TEXT("flagged"), Flagged) && Flagged)
	{
		for (const TSharedPtr<FJsonValue>& F : *Flagged)
		{
			const TSharedPtr<FJsonObject>* FO = nullptr;
			if (F.IsValid() && F->TryGetObject(FO) && FO)
			{
				FString PrimPath, Reason, Detail;
				(*FO)->TryGetStringField(TEXT("prim_path"), PrimPath);
				(*FO)->TryGetStringField(TEXT("reason"), Reason);
				(*FO)->TryGetStringField(TEXT("detail"), Detail);
				Refusals.Add(FString::Printf(TEXT("%s: %s%s%s"), *PrimPath, *Reason, Detail.IsEmpty() ? TEXT("") : TEXT(" - "), *Detail));
			}
		}
	}
	const FString RefusalText = Refusals.Num() > 0
		? FString::Printf(TEXT("\nNot swapped (the sweep refused):\n%s"), *FString::Join(Refusals, TEXT("\n"))) : FString();

	if (Entries->Num() == 0)
	{
		// No plan prims = nothing (doc 140 s4); refusals are still worth showing.
		if (Refusals.Num() > 0)
		{
			Notify(FString::Printf(TEXT("%s is published.%s"), *Target.DisplayName(), *RefusalText), true, 15.f);
		}
		UE_LOG(LogTheatreGenerateBuild, Log, TEXT("sweep after approve of %s: no stand-in to swap (%d refused)"), *Target.Key(), Refusals.Num());
		return;
	}

	FString LockedWhy;
	if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
	{
		Notify(FString::Printf(TEXT("%s is published, but its stand-ins were not swapped now (%s). Run Theatre.Generate.Swap %s %s when it is done."),
			*Target.DisplayName(), *LockedWhy, *Target.Category, *Target.Code), true, 15.f);
		return;
	}

	const FString PlanText = PlanJson;
	const FTheatreGenerateTarget Captured = Target;
	TheatreGenAnim::Edit::RunOutsideTransaction([StagePath, PlanText, PlanToken, Captured, RefusalText](bool)
	{
		AUsdStageActor* Stage = nullptr;
		if (UTheatreDressingProposalService::ResolveStagePath(&Stage) != StagePath)
		{
			Notify(FString::Printf(TEXT("%s is published; the scene changed before its stand-ins were swapped, so nothing was swapped."), *Captured.DisplayName()), true, 12.f);
			return;
		}
		FString ResultJson;
		const FTheatreDressingTransactionOutcome Outcome = TheatreDressing::RunAcceptTransaction(
			FText::Format(LOCTEXT("SwapTransaction", "Swap {0} to its published asset"), FText::FromString(Captured.DisplayName())), Stage,
			[&](FString& OutError) -> bool
			{
				const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
				Kwargs->SetStringField(TEXT("stage_path"), StagePath);
				// The WHOLE plan dict (apply_blockout_sweep needs its echoed mapping), as plan_blockout_sweep returned it.
				const TSharedPtr<FJsonObject> PlanObj = ReadObject(PlanText);
				if (!PlanObj.IsValid())
				{
					OutError = TEXT("internal: the plan could not be re-read");
					return false;
				}
				Kwargs->SetObjectField(TEXT("plan"), PlanObj);
				Kwargs->SetStringField(TEXT("plan_token"), PlanToken);
				FString PyError;
				if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("stagelib.apply_blockout_sweep"), Kwargs, ResultJson, PyError))
				{
					OutError = LastLine(PyError);
					return false;
				}
				return true;
			});
		if (!Outcome.bWorkOk)
		{
			const FString Tail = Outcome.bReverted ? FString(TEXT(" Master is unchanged.")) : FString();
			Notify(FString::Printf(TEXT("%s is published, but its stand-ins were not swapped: %s%s%s"),
				*Captured.DisplayName(), *Outcome.Error, *Tail, *RefusalText), true, 15.f);
			return;
		}
		int32 Actions = 0;
		if (const TSharedPtr<FJsonObject> Result = ReadObject(ResultJson))
		{
			double N = 0.0;
			Result->TryGetNumberField(TEXT("actions"), N);
			Actions = static_cast<int32>(N);
		}
		UE_LOG(LogTheatreGenerateBuild, Log, TEXT("sweep after approve of %s: %d stand-in(s) swapped in master"), *Captured.Key(), Actions);
		Notify(FString::Printf(TEXT("Swapped %d stand-in(s) of %s to the published asset in master (one Ctrl+Z). Not saved.%s"),
			Actions, *Captured.DisplayName(), *RefusalText), !RefusalText.IsEmpty(), 12.f);
	});
}

#undef LOCTEXT_NAMESPACE
