// Copyright Mihira Visual Labs

#include "Statics/TheatreStageRefreshLibrary.h"

#include "TheatreStatics.h"
#include "Physics/TheatreStageCollision.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "CoreGlobals.h"
#include "Misc/ITransaction.h"
#include "Templates/UnrealTemplate.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreStageRefresh, Log, All);

namespace TheatreStageRefresh
{
	static FString StageStateToString(EUsdStageState State)
	{
		if (const UEnum* Enum = StaticEnum<EUsdStageState>())
		{
			return Enum->GetNameStringByValue(static_cast<int64>(State));
		}
		return FString::FromInt(static_cast<int32>(State));
	}
}

bool UTheatreStageRefreshLibrary::RetranslateStageActor(AUsdStageActor* StageActor, FString& OutMessage)
{
	OutMessage.Reset();

	if (!IsInGameThread())
	{
		OutMessage = TEXT("RetranslateStageActor must run on the game thread.");
		return false;
	}

	if (!IsValid(StageActor))
	{
		OutMessage = TEXT("No valid AUsdStageActor.");
		return false;
	}

	// Held for the whole round-trip. It is the identity we verify against below, and as a strong ref it
	// also guarantees the pxr stage (with every unsaved edit in its layers) cannot be destroyed even if
	// something unexpected closed it on the actor mid-call.
	const UE::FUsdStage StageBefore = StageActor->GetBaseUsdStage();
	if (!StageBefore)
	{
		OutMessage = TEXT("Stage actor has no open stage; nothing to retranslate.");
		return false;
	}

	if (StageActor->StageState != EUsdStageState::OpenedAndLoaded)
	{
		// Opened: nothing is translated, so there is nothing to rebuild. Closed: no stage. Either way the
		// round-trip below would CHANGE the user's chosen state, which a refresh must never do.
		OutMessage = FString::Printf(
			TEXT("Stage actor is in StageState=%s; retranslate only applies to OpenedAndLoaded. Nothing was changed."),
			*TheatreStageRefresh::StageStateToString(StageActor->StageState));
		return false;
	}

	const float SavedTime = StageActor->GetTime();
	const FString RootLayerId = StageBefore.GetRootLayer() ? StageBefore.GetRootLayer().GetIdentifier() : FString();

	{
		// See the header: keep the respawned components out of any caller's open transaction.
		TGuardValue<ITransaction*> SuppressUndo(GUndo, nullptr);

		// UnloadUsdStage() + OpenUsdStage(); the latter early-returns because UsdStage is still valid
		// (USDStageActor.cpp:2956). No CloseUsdStage on this path (:2490-2494).
		StageActor->SetStageState(EUsdStageState::Opened);

		if (!(StageActor->GetBaseUsdStage() == StageBefore))
		{
			// Should be unreachable per the source cited above. If a future engine changes that, stop
			// here rather than load whatever the actor now holds. Deliberately NOT forcing the state back
			// to OpenedAndLoaded: that could translate a stage re-read from disk and present it as the
			// user's in-memory one. StageBefore still pins the original stage, so nothing is lost yet.
			OutMessage = FString::Printf(
				TEXT("ABORTED: after unloading, the stage actor no longer holds the same stage (root '%s'). ")
				TEXT("Actor left in StageState=Opened; set it back to OpenedAndLoaded by hand after checking layers."),
				*RootLayerId);
			UE_LOG(LogTheatreStageRefresh, Error, TEXT("%s"), *OutMessage);
			return false;
		}

		// LoadUsdStage(true): the `!UsdStage && bOpenIfNeeded` guard skips OpenUsdStage (:3208) and the
		// load translates the live in-memory stage (:3245).
		StageActor->SetStageState(EUsdStageState::OpenedAndLoaded);
	}

	if (!(StageActor->GetBaseUsdStage() == StageBefore))
	{
		OutMessage = FString::Printf(
			TEXT("Stage identity changed during retranslate (root '%s'). Unexpected - check the Output Log."), *RootLayerId);
		UE_LOG(LogTheatreStageRefresh, Error, TEXT("%s"), *OutMessage);
		return false;
	}

	// LoadUsdStage resets Time to the root layer's StartTimeCode (USDStageActor.cpp:3271-3274).
	StageActor->SetTime(SavedTime);

	// LoadUsdStage broadcasts neither AUsdStageActor::OnActorLoaded nor OnPrimChanged, so FTheatreModule's
	// gizmo hooks (Theatre.cpp HandleUsdStageActorLoaded / HandleUsdPrimChanged) never see the new
	// cameras. Kick the same refresh they would have run.
	UTheatreStatics::RefreshCameraGizmos(StageActor);
	// ...and the stage-asset collision pass (doc 78 §3 B), which those hooks also run. Synchronous: the retranslate is done.
	TheatreStageCollision::ApplyComplexAsSimple(StageActor, TEXT("retranslate"));

	OutMessage = FString::Printf(TEXT("Retranslated '%s' from the in-memory stage; time restored to %g."), *RootLayerId, SavedTime);
	UE_LOG(LogTheatreStageRefresh, Log, TEXT("%s"), *OutMessage);
	return true;
}

FString UTheatreStageRefreshLibrary::GetBaseStageRootLayerRealPath(AUsdStageActor* StageActor)
{
	if (!IsValid(StageActor))
	{
		return FString();
	}

	const UE::FUsdStage& Stage = StageActor->GetBaseUsdStage();
	if (!Stage)
	{
		return FString();
	}

	const UE::FSdfLayer RootLayer = Stage.GetRootLayer();
	return RootLayer ? RootLayer.GetRealPath() : FString();
}

// ---------------------------------------------------------------------------------------------------------------------
// Theatre.RefreshStage [retranslate|reload]
// ---------------------------------------------------------------------------------------------------------------------
namespace TheatreStageRefresh
{
	static AUsdStageActor* FindEditorStageActor()
	{
		// Same resolution as the rest of Theatre (UTheatreStatics::EnterShotDesign, the toolbar Refresh
		// button): first AUsdStageActor in the editor world.
		if (!GEditor)
		{
			return nullptr;
		}
		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static void RefreshStageCommand(const TArray<FString>& Args)
	{
		const FString Mode = Args.Num() > 0 ? Args[0].ToLower() : FString(TEXT("retranslate"));

		if (Mode == TEXT("retranslate"))
		{
			// Direct C++ call, not via Python: the primary fix must work even when theatre_dispatch is
			// unavailable (THEATRE_PY_API unset, import failure).
			AUsdStageActor* StageActor = FindEditorStageActor();
			if (!StageActor)
			{
				UE_LOG(LogTheatreStageRefresh, Warning, TEXT("Theatre.RefreshStage: no AUsdStageActor in the editor world."));
				return;
			}
			FString Message;
			const bool bOk = UTheatreStageRefreshLibrary::RetranslateStageActor(StageActor, Message);
			UE_LOG(LogTheatreStageRefresh, Display, TEXT("Theatre.RefreshStage retranslate: %s - %s"),
				bOk ? TEXT("OK") : TEXT("FAILED"), *Message);
			return;
		}

		if (Mode == TEXT("reload"))
		{
			// Through the Python handler because only Python knows the pinned-layer registry
			// (theatre_py utils/layer_registry.py), which is part of the dirty check. discard_unsaved is
			// hard-wired false: the console has no way to discard, by design - it refuses on anything dirty.
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("mode"), TEXT("reload_from_disk"));
			Kwargs->SetBoolField(TEXT("discard_unsaved"), false);

			FString Result;
			const bool bOk = UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("stagelib.refresh_stage"), Kwargs, Result);
			if (!bOk)
			{
				UE_LOG(LogTheatreStageRefresh, Error, TEXT("Theatre.RefreshStage reload: Python dispatch failed: %s"), *Result);
				return;
			}
			// Result is the repr() of the handler's dict. A refusal is a successful call with
			// 'refused': True and the dirty list - surface it as a warning so it is not missed in the log.
			// Both spellings: the dispatch wire is repr() today, JSON if that is ever fixed.
			const bool bRefused = Result.Contains(TEXT("'refused': True")) || Result.Contains(TEXT("\"refused\": true"));
			if (bRefused)
			{
				UE_LOG(LogTheatreStageRefresh, Warning,
					TEXT("Theatre.RefreshStage reload: REFUSED - unsaved layers would be discarded. Save them first. %s"), *Result);
			}
			else
			{
				UE_LOG(LogTheatreStageRefresh, Display, TEXT("Theatre.RefreshStage reload: %s"), *Result);
			}
			return;
		}

		UE_LOG(LogTheatreStageRefresh, Warning,
			TEXT("Usage: Theatre.RefreshStage [retranslate|reload]  (unknown mode '%s')"), *Mode);
	}

	static FAutoConsoleCommand GRefreshStageCmd(
		TEXT("Theatre.RefreshStage"),
		TEXT("Rebuild the USD stage actor's UE actors/components. ")
		TEXT("'retranslate' (default): re-translate from the in-memory stage; never touches disk, keeps unsaved edits. ")
		TEXT("'reload': re-read every non-session layer-stack layer and every pinned theatre_py layer from disk, then ")
		TEXT("retranslate; REFUSES if any of them has unsaved edits (no discard option from the console). ")
		TEXT("Usage: Theatre.RefreshStage [retranslate|reload]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RefreshStageCommand));
}
