// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAssetGenerate.h"

#include "TheatreAssetDefinition.h"
#include "TheatreAssetLibraryLog.h"
#include "TheatreStatics.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreAssetGenerateImpl
{
	bool ParseObject(const FString& Json, TSharedPtr<FJsonObject>& Out, const TCHAR* What, FString& OutError)
	{
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Out) || !Out.IsValid())
		{
			OutError = FString::Printf(TEXT("%s: the reply is not a JSON object: %s"), What, *Json.Left(200));
			return false;
		}
		return true;
	}

	/** A JSON number that is a whole value in int32 range. */
	bool TryGetInteger(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, int32& Out)
	{
		double Number = 0.0;
		if (!Obj->TryGetNumberField(Field, Number))
		{
			return false;
		}
		if (FMath::Frac(Number) != 0.0 || Number < MIN_int32 || Number > MAX_int32)
		{
			return false;
		}
		Out = static_cast<int32>(Number);
		return true;
	}

	/** Optional string: absent or null -> "", a string -> it, anything else -> false. */
	bool TryGetOptionalString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, FString& Out)
	{
		Out.Reset();
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Field);
		if (!Value.IsValid() || Value->IsNull())
		{
			return true;
		}
		return Value->TryGetString(Out);
	}
}

// --- FTheatreGenerateSession -----------------------------------------------------------------------------------------

const FTheatreGenerateVersion* FTheatreGenerateSession::FindVersion(int32 Version) const
{
	return Versions.FindByPredicate([Version](const FTheatreGenerateVersion& Row) { return Row.Version == Version; });
}

int32 FTheatreGenerateSession::NextVersionNumber() const
{
	int32 Highest = 0;
	for (const FTheatreGenerateVersion& Row : Versions)
	{
		Highest = FMath::Max(Highest, Row.Version);
	}
	return Highest + 1;
}

int32 FTheatreGenerateSession::DefaultShownVersion() const
{
	int32 NewestReady = 0;
	int32 Newest = 0;
	for (const FTheatreGenerateVersion& Row : Versions)
	{
		Newest = FMath::Max(Newest, Row.Version);
		if (Row.State == ETheatreGenerateState::Ready)
		{
			NewestReady = FMath::Max(NewestReady, Row.Version);
		}
	}
	return NewestReady > 0 ? NewestReady : Newest;
}

// --- TheatreGenerateJson ---------------------------------------------------------------------------------------------

bool TheatreGenerateJson::ParseState(const FString& Text, ETheatreGenerateState& OutState)
{
	if (Text == TEXT("building")) { OutState = ETheatreGenerateState::Building; return true; }
	if (Text == TEXT("ready"))    { OutState = ETheatreGenerateState::Ready;    return true; }
	if (Text == TEXT("failed"))   { OutState = ETheatreGenerateState::Failed;   return true; }
	if (Text == TEXT("stopped"))  { OutState = ETheatreGenerateState::Stopped;  return true; }
	return false;
}

FString TheatreGenerateJson::StateToString(ETheatreGenerateState State)
{
	switch (State)
	{
	case ETheatreGenerateState::Building: return TEXT("building");
	case ETheatreGenerateState::Ready:    return TEXT("ready");
	case ETheatreGenerateState::Failed:   return TEXT("failed");
	case ETheatreGenerateState::Stopped:  return TEXT("stopped");
	}
	return TEXT("building");
}

bool TheatreGenerateJson::ParseVersionRow(const TSharedPtr<FJsonObject>& Row, FTheatreGenerateVersion& Out, FString& OutError)
{
	Out = FTheatreGenerateVersion();
	if (!Row.IsValid())
	{
		OutError = TEXT("version row: not an object");
		return false;
	}
	if (!TheatreAssetGenerateImpl::TryGetInteger(Row, TEXT("version"), Out.Version) || Out.Version < 1)
	{
		OutError = TEXT("version row: `version` must be an integer >= 1");
		return false;
	}
	FString StateText;
	if (!Row->TryGetStringField(TEXT("state"), StateText) || !ParseState(StateText, Out.State))
	{
		OutError = FString::Printf(TEXT("version row v%d: unknown `state` '%s' (expected building|ready|failed|stopped)"), Out.Version, *StateText);
		return false;
	}
	if (!TheatreAssetGenerateImpl::TryGetOptionalString(Row, TEXT("direction"), Out.Direction)
		|| !TheatreAssetGenerateImpl::TryGetOptionalString(Row, TEXT("created"), Out.Created)
		|| !TheatreAssetGenerateImpl::TryGetOptionalString(Row, TEXT("draft_layer"), Out.DraftLayer)
		|| !TheatreAssetGenerateImpl::TryGetOptionalString(Row, TEXT("preview_layer"), Out.PreviewLayer))
	{
		OutError = FString::Printf(TEXT("version row v%d: direction / created / draft_layer / preview_layer must be strings"), Out.Version);
		return false;
	}

	const TSharedPtr<FJsonValue> Bounds = Row->TryGetField(TEXT("bounds_cm"));
	if (Bounds.IsValid() && !Bounds->IsNull())
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Bounds->TryGetArray(Values) || !Values || Values->Num() != 3)
		{
			OutError = FString::Printf(TEXT("version row v%d: `bounds_cm` must be null or [w, d, h]"), Out.Version);
			return false;
		}
		double WDH[3] = { 0.0, 0.0, 0.0 };
		for (int32 Index = 0; Index < 3; ++Index)
		{
			// Type check first: FJsonValueString::TryGetNumber accepts a numeric STRING ("2"), which the contract refuses.
			if (!(*Values)[Index].IsValid() || (*Values)[Index]->Type != EJson::Number
				|| !(*Values)[Index]->TryGetNumber(WDH[Index]))
			{
				OutError = FString::Printf(TEXT("version row v%d: `bounds_cm` must hold three numbers"), Out.Version);
				return false;
			}
		}
		Out.bHasBounds = true;
		Out.BoundsCm = FVector(WDH[0], WDH[1], WDH[2]);
	}
	return true;
}

bool TheatreGenerateJson::ParseVersionRowText(const FString& Json, FTheatreGenerateVersion& Out, FString& OutError)
{
	TSharedPtr<FJsonObject> Row;
	if (!TheatreAssetGenerateImpl::ParseObject(Json, Row, TEXT("generate_version_finish"), OutError))
	{
		return false;
	}
	return ParseVersionRow(Row, Out, OutError);
}

bool TheatreGenerateJson::ParseSession(const FString& Json, FTheatreGenerateSession& Out, FString& OutError)
{
	Out = FTheatreGenerateSession();
	TSharedPtr<FJsonObject> Root;
	if (!TheatreAssetGenerateImpl::ParseObject(Json, Root, TEXT("generate_session_open"), OutError))
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* AssetObj = nullptr;
	if (!Root->TryGetObjectField(TEXT("asset"), AssetObj) || !AssetObj || !AssetObj->IsValid())
	{
		OutError = TEXT("generate_session_open: `asset` is missing");
		return false;
	}
	Out.AssetJson = *AssetObj;
	(*AssetObj)->TryGetStringField(TEXT("name"), Out.Asset.Name);
	(*AssetObj)->TryGetStringField(TEXT("code"), Out.Asset.Code);
	(*AssetObj)->TryGetStringField(TEXT("type"), Out.Asset.Type);
	(*AssetObj)->TryGetStringField(TEXT("category"), Out.Asset.Category);
	TheatreAssetGenerateImpl::TryGetOptionalString(*AssetObj, TEXT("description"), Out.Asset.Description);
	(*AssetObj)->TryGetStringField(TEXT("description_source"), Out.Asset.DescriptionSource);

	if (!Root->TryGetBoolField(TEXT("allowed"), Out.bAllowed))
	{
		OutError = TEXT("generate_session_open: `allowed` is missing or not a bool");
		return false;
	}
	if (!TheatreAssetGenerateImpl::TryGetOptionalString(Root, TEXT("refusal"), Out.Refusal))
	{
		OutError = TEXT("generate_session_open: `refusal` must be a string or null");
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Versions = nullptr;
	if (Root->TryGetArrayField(TEXT("versions"), Versions) && Versions)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Versions)
		{
			const TSharedPtr<FJsonObject>* RowObj = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(RowObj) || !RowObj)
			{
				OutError = TEXT("generate_session_open: a `versions` entry is not an object");
				return false;
			}
			FTheatreGenerateVersion Row;
			if (!ParseVersionRow(*RowObj, Row, OutError))
			{
				OutError = TEXT("generate_session_open: ") + OutError;
				return false;
			}
			Out.Versions.Add(MoveTemp(Row));
		}
	}
	Out.Versions.Sort([](const FTheatreGenerateVersion& A, const FTheatreGenerateVersion& B) { return A.Version > B.Version; });

	TheatreAssetGenerateImpl::TryGetOptionalString(Root, TEXT("work_dir"), Out.WorkDir);
	TheatreAssetGenerateImpl::TryGetOptionalString(Root, TEXT("publish_dir_local"), Out.PublishDirLocal);
	TheatreAssetGenerateImpl::TryGetOptionalString(Root, TEXT("publish_dir_site"), Out.PublishDirSite);
	return true;
}

bool TheatreGenerateJson::ParseBegin(const FString& Json, int32& OutVersion, FString& OutDraftLayer, FString& OutError)
{
	OutVersion = 0;
	OutDraftLayer.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!TheatreAssetGenerateImpl::ParseObject(Json, Root, TEXT("generate_version_begin"), OutError))
	{
		return false;
	}
	if (!TheatreAssetGenerateImpl::TryGetInteger(Root, TEXT("version"), OutVersion) || OutVersion < 1)
	{
		OutError = TEXT("generate_version_begin: `version` must be an integer >= 1");
		return false;
	}
	if (!Root->TryGetStringField(TEXT("draft_layer"), OutDraftLayer) || OutDraftLayer.IsEmpty())
	{
		OutError = TEXT("generate_version_begin: `draft_layer` is missing");
		return false;
	}
	return true;
}

bool TheatreGenerateJson::ParseApprove(const FString& Json, FString& OutLocalInterface, FString& OutSiteInterface, FString& OutError)
{
	OutLocalInterface.Reset();
	OutSiteInterface.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!TheatreAssetGenerateImpl::ParseObject(Json, Root, TEXT("generate_approve"), OutError))
	{
		return false;
	}
	if (!Root->TryGetStringField(TEXT("local_interface"), OutLocalInterface) || OutLocalInterface.IsEmpty()
		|| !Root->TryGetStringField(TEXT("site_interface"), OutSiteInterface) || OutSiteInterface.IsEmpty())
	{
		OutError = TEXT("generate_approve: `local_interface` and `site_interface` are both required");
		return false;
	}
	return true;
}

bool TheatreGenerateJson::ParseDiscard(const FString& Json, TArray<int32>& OutRemoved, FString& OutError)
{
	OutRemoved.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!TheatreAssetGenerateImpl::ParseObject(Json, Root, TEXT("generate_discard_all"), OutError))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Removed = nullptr;
	if (!Root->TryGetArrayField(TEXT("removed"), Removed) || !Removed)
	{
		OutError = TEXT("generate_discard_all: `removed` is missing");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Removed)
	{
		double Number = 0.0;
		if (!Value.IsValid() || !Value->TryGetNumber(Number) || FMath::Frac(Number) != 0.0)
		{
			OutError = TEXT("generate_discard_all: `removed` must hold version numbers");
			return false;
		}
		OutRemoved.Add(static_cast<int32>(Number));
	}
	return true;
}

FString TheatreGenerateJson::MakeConversationId(const FString& Proj, const FString& Type, const FString& Category, const FString& Code)
{
	return FString::Printf(TEXT("generate:%s:%s/%s/%s"), *Proj, *Type, *Category, *Code);
}

// --- FTheatreGenerateStep / FTheatreGenerateStreamMapper -------------------------------------------------------------

FString FTheatreGenerateStep::DisplayLabel(int32 MaxChars) const
{
	FString Label;
	if (Kind == EKind::Tool)
	{
		Label = Count > 1 ? FString::Printf(TEXT("%s (x%d)"), *Text, Count) : Text;
	}
	else
	{
		Label = Text.TrimStartAndEnd();
		int32 Newline = INDEX_NONE;
		if (Label.FindChar(TEXT('\n'), Newline))
		{
			Label = Label.Left(Newline).TrimEnd();
		}
	}
	if (MaxChars > 3 && Label.Len() > MaxChars)
	{
		Label = Label.Left(MaxChars - 3) + TEXT("...");
	}
	return Label;
}

FString FTheatreGenerateStreamMapper::HumanizeToolName(const FString& ToolName)
{
	FString Name = ToolName.TrimStartAndEnd();
	int32 Dot = INDEX_NONE;
	if (Name.FindLastChar(TEXT('.'), Dot))
	{
		Name = Name.Mid(Dot + 1);	// "primlib.add_assembly_part" -> "add_assembly_part"
	}
	Name.ReplaceInline(TEXT("_"), TEXT(" "));
	Name.TrimStartAndEndInline();
	if (Name.IsEmpty())
	{
		return TEXT("Working");
	}
	Name[0] = FChar::ToUpper(Name[0]);
	return Name;
}

void FTheatreGenerateStreamMapper::CloseOpenStep()
{
	if (Steps.Num() > 0)
	{
		Steps.Last().bDone = true;
	}
	bTextOpen = false;
}

void FTheatreGenerateStreamMapper::Finish(EOutcome InOutcome, const FString& Reason)
{
	Outcome = InOutcome;
	FailureReason = InOutcome == EOutcome::Failed ? Reason : FString();
	if (InOutcome == EOutcome::Ready)
	{
		for (FTheatreGenerateStep& Step : Steps)
		{
			Step.bDone = true;
		}
	}
	bTextOpen = false;
}

bool FTheatreGenerateStreamMapper::HandleEvent(const TSharedPtr<FJsonObject>& Event)
{
	if (!Event.IsValid() || Outcome != EOutcome::Running)
	{
		return false;	// the first terminal line decided
	}

	FString Type;
	Event->TryGetStringField(TEXT("type"), Type);

	if (Type == TEXT("tool_call"))
	{
		FString Name;
		Event->TryGetStringField(TEXT("name"), Name);
		const FString Label = HumanizeToolName(Name);
		if (Steps.Num() > 0 && Steps.Last().Kind == FTheatreGenerateStep::EKind::Tool && Steps.Last().Text == Label && !Steps.Last().bError)
		{
			++Steps.Last().Count;
			Steps.Last().bDone = false;
			bTextOpen = false;
			return true;
		}
		CloseOpenStep();
		FTheatreGenerateStep Step;
		Step.Kind = FTheatreGenerateStep::EKind::Tool;
		Step.Text = Label;
		Steps.Add(MoveTemp(Step));
		return true;
	}

	if (Type == TEXT("tool_result"))
	{
		bool bIsError = false;
		Event->TryGetBoolField(TEXT("is_error"), bIsError);
		if (bIsError && Steps.Num() > 0 && Steps.Last().Kind == FTheatreGenerateStep::EKind::Tool)
		{
			Steps.Last().bError = true;
			return true;
		}
		return false;
	}

	if (Type == TEXT("assistant_text"))
	{
		FString Text;
		Event->TryGetStringField(TEXT("text"), Text);
		if (Text.IsEmpty())
		{
			return false;
		}
		// The chats' rule (UTheatreAgentChatHistory::AppendAgentStream): consecutive text is one message, so a host that
		// streams deltas reads as one step.
		if (bTextOpen && Steps.Num() > 0 && Steps.Last().Kind == FTheatreGenerateStep::EKind::Text)
		{
			Steps.Last().Text += Text;
			return true;
		}
		if (Text.TrimStartAndEnd().IsEmpty())
		{
			return false;
		}
		CloseOpenStep();
		FTheatreGenerateStep Step;
		Step.Kind = FTheatreGenerateStep::EKind::Text;
		Step.Text = Text;
		Steps.Add(MoveTemp(Step));
		bTextOpen = true;
		return true;
	}

	if (Type == TEXT("final"))
	{
		FString Status;
		Event->TryGetStringField(TEXT("status"), Status);
		Event->TryGetStringField(TEXT("text"), FinalText);
		// The agent host's AgentStatus wire values: "success" is a finished build. "ok" kept for older hosts / mocks.
		if (Status == TEXT("success") || Status == TEXT("ok"))
		{
			Finish(EOutcome::Ready, FString());
			return true;
		}
		// "partial": the host's report gate requires a measured, non-empty draft for it exactly as for success, so the
		// version exists and is shown; the user reads the caveat and decides (hem sc14 2026-12-01: a built, measured
		// draft was thrown away as failed).
		if (Status == TEXT("partial"))
		{
			bPartial = true;
			Finish(EOutcome::Ready, FString());
			return true;
		}
		// A question-only turn (doc 140 s5): nothing was built; the answer is FinalText. Never a ready version.
		if (Status == TEXT("answered"))
		{
			Finish(EOutcome::Answered, FString());
			return true;
		}

		// Not ok: this window cannot answer questions, so the version did not get built. Say what the agent said.
		TArray<FString> Lines;
		if (!FinalText.TrimStartAndEnd().IsEmpty())
		{
			Lines.Add(FinalText.TrimStartAndEnd());
		}
		const TSharedPtr<FJsonObject>* Clarification = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Questions = nullptr;
		if (Event->TryGetObjectField(TEXT("clarification"), Clarification) && Clarification && Clarification->IsValid()
			&& (*Clarification)->TryGetArrayField(TEXT("questions"), Questions) && Questions)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Questions)
			{
				FString Question;
				const TSharedPtr<FJsonObject>* QuestionObj = nullptr;
				if (Value.IsValid() && Value->TryGetObject(QuestionObj) && QuestionObj && QuestionObj->IsValid())
				{
					(*QuestionObj)->TryGetStringField(TEXT("question"), Question);
				}
				else if (Value.IsValid())
				{
					Value->TryGetString(Question);
				}
				if (!Question.TrimStartAndEnd().IsEmpty())
				{
					Lines.Add(TEXT("- ") + Question.TrimStartAndEnd());
				}
			}
		}
		FString Reason = Status == TEXT("clarification_needed")
			? TEXT("The agent needs more direction before it can build this version. Answer it in your next direction.")
			: FString::Printf(TEXT("The agent finished without building the version (status '%s')."), *Status);
		if (Lines.Num() > 0)
		{
			Reason += TEXT("\n") + FString::Join(Lines, TEXT("\n"));
		}
		Finish(EOutcome::Failed, Reason);
		return true;
	}

	if (Type == TEXT("error"))
	{
		FString Text;
		Event->TryGetStringField(TEXT("text"), Text);
		Finish(EOutcome::Failed, Text.TrimStartAndEnd().IsEmpty() ? FString(TEXT("The agent host reported an error.")) : Text.TrimStartAndEnd());
		return true;
	}

	// heartbeat, delegate, ask_user and anything unknown: no step (the contract shows tool_call / assistant_text only).
	return false;
}

void FTheatreGenerateStreamMapper::MarkInterrupted(const FString& Reason)
{
	if (Outcome != EOutcome::Running)
	{
		return;
	}
	Finish(EOutcome::Failed, Reason.IsEmpty() ? FString(TEXT("The agent stream ended before the version was finished.")) : Reason);
}

// --- hooks, kwargs, calls, gate --------------------------------------------------------------------------------------

FTheatreGenerateWindowHooks& FTheatreGenerateWindowHooks::Get()
{
	static FTheatreGenerateWindowHooks Hooks;
	return Hooks;
}

FString TheatreAssetGenerate::MakeKey(const FString& Type, const FString& Category, const FString& Code)
{
	return FString::Printf(TEXT("%s|%s|%s"), *Type, *Category, *Code);
}

FString TheatreAssetGenerate::MakeKey(const FTheatreAsset& Asset)
{
	return MakeKey(Asset.Type, Asset.Category, Asset.DisplayName);
}

bool TheatreAssetGenerate::MakeKwargs(const FString& AssetType, const FString& Category, const FString& AssetCode,
	TSharedPtr<FJsonObject>& OutKwargs, FString& OutError)
{
	const FString ProjRoot = UTheatreStatics::ResolveBlockoutRootPath(FTheatreBlockoutPlacement());
	if (ProjRoot.TrimStartAndEnd().IsEmpty())
	{
		OutError = TEXT("Project Settings > Theatre Stage Settings > Root Path is empty. Generate It keeps its work area under that local project root.");
		return false;
	}
	OutKwargs = MakeShared<FJsonObject>();
	OutKwargs->SetStringField(TEXT("asset_type"), AssetType);
	OutKwargs->SetStringField(TEXT("category"), Category);
	OutKwargs->SetStringField(TEXT("asset_code"), AssetCode);
	OutKwargs->SetStringField(TEXT("proj_root"), ProjRoot);
	return true;
}

bool TheatreAssetGenerate::CallHandler(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson, FString& OutError)
{
	const double Start = FPlatformTime::Seconds();
	const bool bOk = UTheatreStatics::TheatreExecutePythonCmdString(Command, Kwargs, OutJson, OutError);
	UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Generate It: %s %s in %.2f s%s%s"), *Command, bOk ? TEXT("ok") : TEXT("FAILED"),
		FPlatformTime::Seconds() - Start, bOk ? TEXT("") : TEXT(": "), bOk ? TEXT("") : *OutError);
	return bOk;
}

FTheatreGenerateGate TheatreAssetGenerate::QueryGate(const FTheatreAsset& Asset)
{
	static TMap<FString, FTheatreGenerateGate> Remembered;
	const FString Key = MakeKey(Asset);
	if (const FTheatreGenerateGate* Known = Remembered.Find(Key))
	{
		return *Known;
	}

	FTheatreGenerateGate Gate;
	TSharedPtr<FJsonObject> Kwargs;
	FString Error;
	if (!MakeKwargs(Asset.Type, Asset.Category, Asset.DisplayName, Kwargs, Error))
	{
		Gate.Reason = Error;
		return Gate;	// not remembered: fixing the setting must not need an editor restart
	}
	// describe=false: the gate only needs `allowed` / `refusal`. Without it the first right-click per asset blocked the
	// game thread on the warehouse description fetch (up to its timeouts when offline). The window asks for it.
	Kwargs->SetBoolField(TEXT("describe"), false);
	FString Json;
	if (!CallHandler(TEXT("generate_session_open"), Kwargs.ToSharedRef(), Json, Error))
	{
		Gate.Reason = FString::Printf(TEXT("Could not ask theatre_py whether this asset can be generated: %s"), *Error);
		return Gate;
	}
	FTheatreGenerateSession Session;
	if (!TheatreGenerateJson::ParseSession(Json, Session, Error))
	{
		Gate.Reason = Error;
		return Gate;
	}
	Gate.bAllowed = Session.bAllowed;
	Gate.Reason = Session.bAllowed ? FString() : (Session.Refusal.IsEmpty() ? FString(TEXT("This asset cannot be generated here.")) : Session.Refusal);
	Remembered.Add(Key, Gate);
	return Gate;
}
