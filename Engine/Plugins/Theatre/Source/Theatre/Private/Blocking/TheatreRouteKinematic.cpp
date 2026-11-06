// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteKinematic.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreAgentActivity.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRouteKinematic, Log, All);

namespace TheatreRouteKinematic
{
	// ---- preview bookkeeping (game thread only) ------------------------------------------------------------------------

	struct FKeptPreview
	{
		FString PrimPath;
		FString StagePath;
		FString InputHash;
	};

	static TMap<FString, FKeptPreview> GKept;                // take path -> what is shown
	static TWeakObjectPtr<UTheatreShots> GWatchShot;
	static TWeakObjectPtr<UTheatreTimeline> GWatchTimeline;
	static FDelegateHandle GProjectionHandle;
	static FDelegateHandle GShotLoadedHandle;
	static FDelegateHandle GShotUnloadedHandle;
	static int32 GQuietDepth = 0;

	FScopedQuietPreviewWatch::FScopedQuietPreviewWatch() { ++GQuietDepth; }
	FScopedQuietPreviewWatch::~FScopedQuietPreviewWatch() { --GQuietDepth; }
	bool IsPreviewWatchQuiet() { return GQuietDepth > 0; }

	static void UpdateWatch();

	/** Python removes the marked session specs of PrimPath (empty = every preview). Never inside a transaction. */
	static void ClearInUsd(const FString& StagePath, const FString& PrimPath, const FString& Why)
	{
		auto Clear = [StagePath, PrimPath, Why]()
		{
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			if (!PrimPath.IsEmpty())
			{
				Kwargs->SetStringField(TEXT("prim_path"), PrimPath);
			}
			TSharedPtr<FJsonValue> Result;
			FString Error;
			FScopedQuietPreviewWatch Quiet;
			if (TheatreGenAnim::CallPython(TEXT("animlib.clear_route_kinematic_preview"), Kwargs, Result, Error))
			{
				UE_LOG(LogTheatreRouteKinematic, Log, TEXT("Route.Kinematic.Preview DISCARD %s (%s)"), PrimPath.IsEmpty() ? TEXT("all") : *PrimPath, *Why);
			}
			else
			{
				UE_LOG(LogTheatreRouteKinematic, Warning, TEXT("Route.Kinematic.Preview DISCARD %s failed: %s"), *PrimPath, *Error);
			}
		};
		if (GUndo == nullptr && !GIsTransacting)
		{
			Clear();
			return;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Clear](float) -> bool
		{
			if (GUndo != nullptr || GIsTransacting)
			{
				return true; // wait for the transaction to close
			}
			Clear();
			return false;
		}));
	}

	static void Discard(const FString& TakePath, const FString& Why)
	{
		const FKeptPreview* Found = GKept.Find(TakePath);
		if (!Found)
		{
			return;
		}
		const FKeptPreview Copy = *Found;
		GKept.Remove(TakePath);
		ClearInUsd(Copy.StagePath, Copy.PrimPath, Why);
		UpdateWatch();
	}

	void DiscardAllPreviews(const FString& Why)
	{
		if (GKept.Num() == 0)
		{
			return;
		}
		TArray<FString> Takes;
		GKept.GetKeys(Takes);
		for (const FString& Take : Takes)
		{
			Discard(Take, Why);
		}
	}

	void ForgetPreview(const FString& TakePath)
	{
		if (GKept.Remove(TakePath) > 0)
		{
			UpdateWatch();
		}
	}

	bool HasPreview(const FString& TakePath)
	{
		return GKept.Contains(TakePath);
	}

	static void HandleProjectionChanged()
	{
		const UTheatreShots* Shot = GWatchShot.Get();
		TArray<TPair<FString, FString>> Stale;
		for (const TPair<FString, FKeptPreview>& Pair : GKept)
		{
			const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, Pair.Key) : nullptr;
			if (!Take)
			{
				Stale.Emplace(Pair.Key, TEXT("the take is gone from the shot"));
			}
			else if (Take->GetInputHash() != Pair.Value.InputHash)
			{
				Stale.Emplace(Pair.Key, TEXT("the take was edited"));
			}
		}
		for (const TPair<FString, FString>& S : Stale)
		{
			Discard(S.Key, S.Value);
		}
	}

	static void UpdateWatch()
	{
		UTheatreTimeline* Timeline = GWatchTimeline.Get();
		if (GKept.Num() == 0)
		{
			if (Timeline)
			{
				Timeline->OnShotLoaded.Remove(GShotLoadedHandle);
				Timeline->OnShotUnloaded.Remove(GShotUnloadedHandle);
			}
			if (UTheatreShots* Old = GWatchShot.Get())
			{
				Old->OnRouteTakesChanged.Remove(GProjectionHandle);
			}
			GShotLoadedHandle.Reset();
			GShotUnloadedHandle.Reset();
			GProjectionHandle.Reset();
			GWatchTimeline.Reset();
			GWatchShot.Reset();
			return;
		}
		if (!GShotLoadedHandle.IsValid())
		{
			Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			if (Timeline)
			{
				GWatchTimeline = Timeline;
				// The stage (and its session layer) is the SCENE's, shared by every shot: a preview left in place would play in the next.
				GShotLoadedHandle = Timeline->OnShotLoaded.AddLambda([](UTheatreShots*) { DiscardAllPreviews(TEXT("the shot changed")); });
				GShotUnloadedHandle = Timeline->OnShotUnloaded.AddLambda([](UTheatreShots*) { DiscardAllPreviews(TEXT("the shot changed")); });
			}
		}
		UTheatreTimeline* Current = GWatchTimeline.Get();
		UTheatreShots* WantShot = Current ? Current->GetCurrentShot() : nullptr;
		if (GWatchShot.Get() != WantShot)
		{
			if (UTheatreShots* Old = GWatchShot.Get())
			{
				Old->OnRouteTakesChanged.Remove(GProjectionHandle);
			}
			GProjectionHandle.Reset();
			GWatchShot = WantShot;
			if (WantShot)
			{
				GProjectionHandle = WantShot->OnRouteTakesChanged.AddStatic(&HandleProjectionChanged);
			}
		}
	}

	// ---- guards --------------------------------------------------------------------------------------------------------

	FString RecordRefusal(const FRecordGuards& Guards)
	{
		if (Guards.TakePath.IsEmpty())
		{
			return TEXT("no take path given");
		}
		if (Guards.TakePath.Contains(TEXT("/sq01/")))
		{
			return FString::Printf(TEXT("take %s is under sq01 - sq01 is never written"), *Guards.TakePath);
		}
		if (!Guards.bHasShot)
		{
			return TEXT("no current shot - enter the take's shot first");
		}
		if (Guards.bTimelinePlaying)
		{
			return TEXT("the timeline is playing - stop it first");
		}
		if (Guards.bBakeRunning && !Guards.bFromBatch)
		{
			return FString::Printf(TEXT("a bake of %s is running - record after it finishes"),
				Guards.RunningBakeTake.IsEmpty() ? TEXT("a take") : *Guards.RunningBakeTake);
		}
		if (Guards.bAgentTurnActive)
		{
			return FString::Printf(TEXT("an agent turn is open (%s) - let the agent finish first"), *Guards.AgentTurnWho);
		}
		if (Guards.bTransactionOpen)
		{
			return TEXT("an editor transaction is open - try again when it closes");
		}
		return FString();
	}

	static FString GatherRefusal(UTheatreShots* Shot, const FString& TakePath, bool bFromBatch)
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		FRecordGuards Guards;
		Guards.TakePath = TakePath;
		Guards.bFromBatch = bFromBatch;
		Guards.bHasShot = Shot != nullptr;
		Guards.bTimelinePlaying = Timeline && Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing;
		Guards.bBakeRunning = TheatreAgentActivity::IsGenAnimBakeRunning(&Guards.RunningBakeTake);
		Guards.bAgentTurnActive = TheatreAgentActivity::IsAgentTurnActive(&Guards.AgentTurnWho);
		Guards.bTransactionOpen = GUndo != nullptr || GIsTransacting;
		return RecordRefusal(Guards);
	}

	static TArray<FString> StringArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		TArray<FString> Out;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Obj.IsValid() && Obj->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& V : *Values)
			{
				Out.Add(V.IsValid() ? V->AsString() : FString());
			}
		}
		return Out;
	}

	// ---- Record --------------------------------------------------------------------------------------------------------

	bool Record(UTheatreShots* Shot, const FString& TakePath, bool bFromBatch, FOutcome& Out)
	{
		Out = FOutcome();
		Out.Error = GatherRefusal(Shot, TakePath, bFromBatch);
		if (!Out.Error.IsEmpty())
		{
			Out.bSkipped = true;
			return false;
		}
		FString StagePath, ShotId;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, Out.Error))
		{
			Out.Error = FString::Printf(TEXT("GetDispatchContext: %s"), *Out.Error);
			return false;
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		Kwargs->SetBoolField(TEXT("refusals_as_result"), true);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		bool bOk = false;
		ForgetPreview(TakePath); // Python clears the USD side before it writes the take
		// In a batch the refresh is owed, not run: the baker flushes it once (before a character take, and at the batch's end).
		// Marked BEFORE the write, so the notices the write raises do not schedule a refresh of their own.
		const bool bDeferred = bFromBatch && TheatreRoute::DeferRefresh(Shot);
		{
			FScopedQuietPreviewWatch Quiet;
			bOk = TheatreGenAnim::CallPython(TEXT("animlib.record_route_kinematic_take"), Kwargs, Result, PyError);
		}
		// Refresh either way: a refusal writes nothing, but a failure after the take file was written must still show.
		if (!bDeferred)
		{
			TheatreRoute::RefreshProjection(Shot);
		}
		if (!bOk)
		{
			Out.Error = PyError;
			return false;
		}
		const TSharedPtr<FJsonObject> Obj = Result.IsValid() ? Result->AsObject() : nullptr;
		if (!Obj.IsValid())
		{
			Out.Error = TEXT("record_route_kinematic_take returned no object");
			return false;
		}
		bool bRecorded = false;
		Obj->TryGetBoolField(TEXT("recorded"), bRecorded);
		if (!bRecorded)
		{
			Out.bSkipped = true;
			Obj->TryGetStringField(TEXT("skipped_reason"), Out.Error);
			return false;
		}
		FString Body, Outcome;
		Obj->TryGetStringField(TEXT("artifact"), Out.Artifact);
		Obj->TryGetStringField(TEXT("body"), Body);
		Obj->TryGetStringField(TEXT("outcome"), Outcome);
		TArray<FString> Notes = StringArray(Obj, TEXT("warnings"));
		for (const FString& Prim : StringArray(Obj, TEXT("cleared_nudges")))
		{
			// Lead ruling 2026-10-23 (doc 93 D12): Record clears the per-shot viewport nudge and NAMES the prim.
			Notes.Add(FString::Printf(TEXT("cleared the viewport nudge on %s"), *Prim));
		}
		Out.Summary = FString::Printf(TEXT("%s take %s recorded (%s) -> %s%s%s"), *Body, *TakePath, *Outcome, *Out.Artifact,
			Notes.Num() > 0 ? TEXT(" | ") : TEXT(""), *FString::Join(Notes, TEXT(" | ")));
		return true;
	}

	// ---- Play ----------------------------------------------------------------------------------------------------------

	bool Play(UTheatreShots* Shot, const FString& TakePath, bool bFromBatch, const TMap<FString, FString>& ArtifactOverrides, FOutcome& Out)
	{
		Out = FOutcome();
		Out.Error = GatherRefusal(Shot, TakePath, bFromBatch);
		if (!Out.Error.IsEmpty())
		{
			Out.bSkipped = true;
			return false;
		}
		FString StagePath, ShotId;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, Out.Error))
		{
			Out.Error = FString::Printf(TEXT("GetDispatchContext: %s"), *Out.Error);
			return false;
		}
		const UTheatreRouteTake* Take = TheatreRoute::FindTakeByPath(Shot, TakePath);
		const FString PrimPath = Take ? Take->GetRoutePrimPath() : FString();
		AUsdStageActor* StageActor = Shot->GetUsdStageActor();
		if (PrimPath.IsEmpty() || !StageActor)
		{
			Out.bSkipped = true;
			Out.Error = PrimPath.IsEmpty() ? TEXT("the take is not in the shot's Route projection") : TEXT("the shot has no stage actor");
			return false;
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		if (ArtifactOverrides.Num() > 0)
		{
			const TSharedRef<FJsonObject> Overrides = MakeShared<FJsonObject>();
			for (const TPair<FString, FString>& O : ArtifactOverrides)
			{
				Overrides->SetStringField(O.Key, O.Value);
			}
			Kwargs->SetObjectField(TEXT("artifact_overrides"), Overrides);
		}

		// The resync probe, as the character preview's (TheatreGenAnimBaker.cpp, doc 92 P2): the stage actor handles a notice
		// synchronously when no transaction is open and broadcasts OnPrimChanged, so whatever it does happens inside the call.
		TArray<FString> Covering;
		const FDelegateHandle Probe = StageActor->OnPrimChanged.AddLambda([&Covering, &PrimPath](const FString& Changed, bool bResync)
		{
			if (Changed == TEXT("/") || PrimPath == Changed || PrimPath.StartsWith(Changed + TEXT("/")))
			{
				Covering.Add(FString::Printf(TEXT("%s (%s)"), *Changed, bResync ? TEXT("resync") : TEXT("info")));
			}
		});
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		bool bOk = false;
		{
			FScopedQuietPreviewWatch Quiet;
			bOk = TheatreGenAnim::CallPython(TEXT("animlib.preview_route_kinematic_session"), Kwargs, Result, PyError);
		}
		StageActor->OnPrimChanged.Remove(Probe);
		if (!bOk)
		{
			Out.Error = PyError;
			return false;
		}
		const TSharedPtr<FJsonObject> Obj = Result.IsValid() ? Result->AsObject() : nullptr;
		bool bPreviewed = false, bComposed = false;
		FString Reason, Detail;
		if (Obj.IsValid())
		{
			Obj->TryGetBoolField(TEXT("previewed"), bPreviewed);
			Obj->TryGetBoolField(TEXT("composed"), bComposed);
			Obj->TryGetStringField(TEXT("reason"), Reason);
			Obj->TryGetStringField(TEXT("detail"), Detail);
		}
		if (!bPreviewed)
		{
			Out.bSkipped = true;
			Out.Error = Reason.IsEmpty() ? TEXT("it cannot be previewed") : Reason;
			return false;
		}
		const bool bResynced = Covering.Num() > 0;
		const bool bGo = bComposed && bResynced;
		// THE go / no-go line for the kinematic session-layer playback (doc 93 K8). Grep key: "Route.Kinematic.Preview PLAYBACK".
		const FString Verdict = FString::Printf(TEXT("=== Route.Kinematic.Preview PLAYBACK %s %s | %s in the SESSION layer | %s | stage actor resync: %s ==="),
			bGo ? TEXT("GO") : TEXT("NO-GO"), *TakePath, *PrimPath, *Detail,
			bResynced ? *FString::Printf(TEXT("YES - OnPrimChanged %s"), *FString::Join(Covering, TEXT(", "))) : TEXT("NO - no OnPrimChanged covered the prim during the edit"));
		if (!bGo)
		{
			UE_LOG(LogTheatreRouteKinematic, Error, TEXT("%s"), *Verdict);
			// Doc 93 D14 fallback: never leave a preview the viewport may not show - remove it and skip with the reason.
			ClearInUsd(StagePath, PrimPath, TEXT("its playback was NO-GO"));
			Out.bSkipped = true;
			Out.Error = FString::Printf(TEXT("its Play preview is not shown by the viewport (session-layer playback NO-GO: %s)"),
				bComposed ? TEXT("the stage actor did not resync the prim") : *Detail);
			return false;
		}
		UE_LOG(LogTheatreRouteKinematic, Log, TEXT("%s"), *Verdict);
		FKeptPreview& Kept = GKept.FindOrAdd(TakePath);
		Kept.PrimPath = PrimPath;
		Kept.StagePath = StagePath;
		Kept.InputHash = Take->GetInputHash();
		UpdateWatch();
		Out.Summary = FString::Printf(TEXT("%s previewed (not recorded)"), *TakePath);
		return true;
	}

	// ---- batch order ---------------------------------------------------------------------------------------------------

	TArray<FString> OrderForBatch(const TArray<FString>& TakePaths, const TMap<FString, int32>& BodyRank)
	{
		TArray<FString> Out;
		for (int32 Rank = 0; Rank <= 2; ++Rank)
		{
			for (const FString& Take : TakePaths)
			{
				const int32* Found = BodyRank.Find(Take);
				const int32 R = Found ? FMath::Clamp(*Found, 0, 2) : 0;
				if (R == Rank)
				{
					Out.Add(Take);
				}
			}
		}
		return Out;
	}
}

namespace
{
	UTheatreShots* KinematicConsoleShot()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return Timeline ? Timeline->GetCurrentShot() : nullptr;
	}

	FAutoConsoleCommand GTheatreRouteKinematicRecordCommand(
		TEXT("Theatre.Route.Kinematic.Record"),
		TEXT("Record a PROP or CAMERA Route take of the current shot (doc 93): evaluate it over the shot and write a prop animation ")
		TEXT("take / a registered camera take. Usage: Theatre.Route.Kinematic.Record <take_path>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			TheatreRouteKinematic::FOutcome Out;
			if (TheatreRouteKinematic::Record(KinematicConsoleShot(), Args.Num() > 0 ? Args[0] : FString(), /*bFromBatch*/ false, Out))
			{
				UE_LOG(LogTheatreRouteKinematic, Display, TEXT("Theatre.Route.Kinematic.Record: %s"), *Out.Summary);
			}
			else
			{
				UE_LOG(LogTheatreRouteKinematic, Error, TEXT("Theatre.Route.Kinematic.Record: %s - %s"), Out.bSkipped ? TEXT("not recorded") : TEXT("FAILED"), *Out.Error);
			}
		}));

	FAutoConsoleCommand GTheatreRouteKinematicPreviewCommand(
		TEXT("Theatre.Route.Kinematic.Preview"),
		TEXT("Show a PROP or CAMERA Route take's evaluation on the stage without recording it (session layer, doc 93 K8). ")
		TEXT("Usage: Theatre.Route.Kinematic.Preview <take_path>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			TheatreRouteKinematic::FOutcome Out;
			if (TheatreRouteKinematic::Play(KinematicConsoleShot(), Args.Num() > 0 ? Args[0] : FString(), /*bFromBatch*/ false, TMap<FString, FString>(), Out))
			{
				UE_LOG(LogTheatreRouteKinematic, Display, TEXT("Theatre.Route.Kinematic.Preview: %s"), *Out.Summary);
			}
			else
			{
				UE_LOG(LogTheatreRouteKinematic, Error, TEXT("Theatre.Route.Kinematic.Preview: %s - %s"), Out.bSkipped ? TEXT("not previewed") : TEXT("FAILED"), *Out.Error);
			}
		}));

	FAutoConsoleCommand GTheatreRouteKinematicPreviewClearCommand(
		TEXT("Theatre.Route.Kinematic.Preview.Clear"),
		TEXT("Remove every kept prop / camera Play preview (doc 93 K8)."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			TheatreRouteKinematic::DiscardAllPreviews(TEXT("Theatre.Route.Kinematic.Preview.Clear"));
		}));
}
