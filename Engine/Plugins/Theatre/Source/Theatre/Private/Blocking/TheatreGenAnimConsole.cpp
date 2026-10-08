// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// Phase F W-CORE console surface (doc 55 section 8 / section 10 / section 7.2):
//   Theatre.GenAnim.Prune [slot|*] [apply]   - cache-version prune (section 8)
//   Theatre.GenAnim.ProbeRoot                 - two-character root-position sanity check (section 10)
//   Theatre.GenAnim.Settings.Dump             - print every migrated CVar's effective/setting/source
//   Theatre.GenAnim.Settings.Reapply          - force every migrated CVar back to the setting's value
// All operate on the CURRENTLY LOADED shot, same convention as Theatre.GenAnim.Take.* /
// Theatre.GenAnim.Bake (TheatreGenAnimTake.cpp / TheatreGenAnimBaker.cpp).
// =====================================================================================

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "TheatreGenAnimSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Systems/TheatreTimeline.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimConsole, Log, All);

namespace
{
	UTheatreShots* CurrentShot()
	{
		if (!GEditor)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("No GEditor."));
			return nullptr;
		}
		UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("No shot is currently loaded."));
		}
		return Shot;
	}

	UTheatreGenAnimBaker* GetBaker()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	}

	/** Exactly one stage actor with an open stage, or null. Local, self-contained copy of the same tiny
	 *  pattern TheatreGenAnimBaker.cpp / TheatreGenAnimReadbackSpike.cpp each keep their own copy of -
	 *  this file does not depend on either of those (both are outside this phase's W-CORE ownership). */
	AUsdStageActor* FindStageActor(UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		AUsdStageActor* Found = nullptr;
		int32 Count = 0;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (static_cast<const AUsdStageActor*>(*It)->GetUsdStage())
			{
				Found = *It;
				++Count;
			}
		}
		if (Count != 1)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("ProbeRoot: found %d stage actors with an open stage (want exactly 1)."), Count);
			return nullptr;
		}
		return Found;
	}

	/** BFS under Root for the first USkeletalMeshComponent. ProbeRoot has no binding info of its own
	 *  (that machinery lives in TheatreGenAnimBakeCommon.h/.cpp, outside this phase's ownership) - a
	 *  character's generated component subtree has exactly one skinned mesh in practice, so this is a
	 *  self-contained, defensible substitute rather than reaching into that private header. */
	USkeletalMeshComponent* FindSkeletalMeshComponentUnder(USceneComponent* Root)
	{
		if (!Root)
		{
			return nullptr;
		}
		TArray<USceneComponent*> Queue;
		Queue.Add(Root);
		while (Queue.Num() > 0)
		{
			USceneComponent* Comp = Queue[0];
			Queue.RemoveAt(0);
			if (USkeletalMeshComponent* Skel = Cast<USkeletalMeshComponent>(Comp))
			{
				return Skel;
			}
			for (USceneComponent* Child : Comp->GetAttachChildren())
			{
				if (Child)
				{
					Queue.Add(Child);
				}
			}
		}
		return nullptr;
	}

	// ---- Theatre.GenAnim.Prune -------------------------------------------------------------------

	void PruneCommand(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (UTheatreGenAnimBaker* Baker = GetBaker())
		{
			if (Baker->IsBaking())
			{
				UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("Theatre.GenAnim.Prune: refused - a bake of %s is running."), *Baker->GetActiveTakePath());
				return;
			}
		}

		FString Slot;
		bool bApply = false;
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("apply"), ESearchCase::IgnoreCase))
			{
				bApply = true;
			}
			else if (!Arg.Equals(TEXT("*"), ESearchCase::IgnoreCase))
			{
				Slot = Arg;
			}
		}

		FString StagePath, ShotId, CtxError;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("Theatre.GenAnim.Prune: %s"), *CtxError);
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		if (!Slot.IsEmpty())
		{
			Kwargs->SetStringField(TEXT("slot"), Slot);
		}
		Kwargs->SetBoolField(TEXT("dry_run"), !bApply);

		TSharedPtr<FJsonValue> Result;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("animlib.prune_gen_anim_caches"), Kwargs, Result, PyError))
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("Theatre.GenAnim.Prune: %s"), *PyError);
			return;
		}
		if (!Result.IsValid() || Result->Type != EJson::Object)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("Theatre.GenAnim.Prune: unexpected result shape."));
			return;
		}

		const TSharedPtr<FJsonObject> Obj = Result->AsObject();
		UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("=== Theatre.GenAnim.Prune %s (%s) ==="),
			bApply ? TEXT("APPLY") : TEXT("DRY RUN"), Slot.IsEmpty() ? TEXT("*") : *Slot);

		const TArray<TSharedPtr<FJsonValue>>* Versions = nullptr;
		if (Obj->TryGetArrayField(TEXT("versions"), Versions) && Versions)
		{
			for (const TSharedPtr<FJsonValue>& VersionValue : *Versions)
			{
				if (!VersionValue.IsValid() || VersionValue->Type != EJson::Object)
				{
					continue;
				}
				const TSharedPtr<FJsonObject> V = VersionValue->AsObject();
				FString Path, TakeHex, Action;
				int32 Version = 0;
				V->TryGetStringField(TEXT("path"), Path);
				V->TryGetStringField(TEXT("take_hex"), TakeHex);
				V->TryGetStringField(TEXT("action"), Action);
				V->TryGetNumberField(TEXT("version"), Version);

				FString RefBy;
				const TArray<TSharedPtr<FJsonValue>>* ReferencedBy = nullptr;
				if (V->TryGetArrayField(TEXT("referenced_by"), ReferencedBy) && ReferencedBy)
				{
					for (const TSharedPtr<FJsonValue>& RefValue : *ReferencedBy)
					{
						if (RefValue.IsValid() && RefValue->Type == EJson::Object)
						{
							FString File, Kind;
							RefValue->AsObject()->TryGetStringField(TEXT("file"), File);
							RefValue->AsObject()->TryGetStringField(TEXT("kind"), Kind);
							if (!RefBy.IsEmpty())
							{
								RefBy += TEXT(", ");
							}
							RefBy += FString::Printf(TEXT("%s(%s)"), *Kind, *File);
						}
					}
				}
				UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("  %s  v%03d  %-24s  %s%s"),
					*TakeHex, Version, *Action, *Path, RefBy.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("  [%s]"), *RefBy));
			}
		}

		int32 Deleted = 0, Kept = 0;
		Obj->TryGetNumberField(TEXT("deleted"), Deleted);
		Obj->TryGetNumberField(TEXT("kept"), Kept);
		UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("=== Theatre.GenAnim.Prune summary: deleted=%d kept=%d (%s) ==="),
			Deleted, Kept, bApply ? TEXT("APPLIED") : TEXT("dry run - pass 'apply' to delete"));

		if (bApply)
		{
			TheatreGenAnim::RefreshProjection(Shot);
		}
	}

	// ---- Theatre.GenAnim.ProbeRoot ---------------------------------------------------------------

	void ProbeRootCommand(const TArray<FString>& /*Args*/)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		if (!Timeline)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("ProbeRoot: no UTheatreTimeline editor subsystem."));
			return;
		}
		const int32 CurrentFrame = Timeline->GetCurrentFrame().Value;

		UWorld* World = GEditor->GetEditorWorldContext().World();
		AUsdStageActor* StageActor = FindStageActor(World);
		if (!StageActor)
		{
			return; // FindStageActor already logged why.
		}

		FString StagePath, ShotId, CtxError;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("ProbeRoot: %s"), *CtxError);
			return;
		}

		int32 NumChecked = 0, NumPass = 0;
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			UTheatreGenAnimTake* Take = Pair.Value;
			if (!Take || !Take->IsTakeActive())
			{
				continue;
			}
			const FString CharacterPrimPath = Take->GetParentPrimPath();
			FString Slot;
			{
				FString Head, Tail;
				Slot = CharacterPrimPath.Split(TEXT("/"), &Head, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
					? Tail : CharacterPrimPath;
			}

			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			Kwargs->SetStringField(TEXT("shot"), ShotId);
			Kwargs->SetStringField(TEXT("take_path"), Take->GetTakePath());
			Kwargs->SetNumberField(TEXT("frame_step"), 1);

			TSharedPtr<FJsonValue> Result;
			FString PyError;
			if (!TheatreGenAnim::CallPython(TEXT("querylib.get_gen_anim_root_trajectory"), Kwargs, Result, PyError))
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: %s"), *Slot, *PyError);
				continue;
			}
			if (!Result.IsValid() || Result->Type != EJson::Object)
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: unexpected result shape."), *Slot);
				continue;
			}
			const TSharedPtr<FJsonObject> Obj = Result->AsObject();
			const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Locations = nullptr;
			if (!Obj->TryGetArrayField(TEXT("frames"), Frames) || !Frames
				|| !Obj->TryGetArrayField(TEXT("locations"), Locations) || !Locations)
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: missing frames/locations."), *Slot);
				continue;
			}

			int32 FoundIndex = INDEX_NONE;
			for (int32 i = 0; i < Frames->Num(); ++i)
			{
				if (static_cast<int32>((*Frames)[i]->AsNumber()) == CurrentFrame)
				{
					FoundIndex = i;
					break;
				}
			}
			if (FoundIndex == INDEX_NONE || !Locations->IsValidIndex(FoundIndex))
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: frame %d is outside %s's baked range."), *Slot, CurrentFrame, *Take->GetTakePath());
				continue;
			}
			const TArray<TSharedPtr<FJsonValue>>& LocArr = (*Locations)[FoundIndex]->AsArray();
			if (LocArr.Num() != 3)
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: malformed location at frame %d."), *Slot, CurrentFrame);
				continue;
			}
			const FVector Expected(LocArr[0]->AsNumber(), LocArr[1]->AsNumber(), LocArr[2]->AsNumber());

			USceneComponent* CharacterRoot = StageActor->GetGeneratedComponent(CharacterPrimPath);
			USkeletalMeshComponent* SkelComp = FindSkeletalMeshComponentUnder(CharacterRoot);
			if (!SkelComp || SkelComp->GetNumBones() == 0)
			{
				UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("PROBE %s: no generated skeletal mesh component under %s."), *Slot, *CharacterPrimPath);
				continue;
			}
			const FVector Actual = SkelComp->GetBoneLocation(SkelComp->GetBoneName(0), EBoneSpaces::WorldSpace);

			const double DistCm = FVector::Dist(Expected, Actual);
			const bool bPass = DistCm <= 1.0;
			++NumChecked;
			NumPass += bPass ? 1 : 0;
			UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("PROBE %s frame %d dist %.3fcm %s"),
				*Slot, CurrentFrame, DistCm, bPass ? TEXT("PASS") : TEXT("FAIL"));
		}

		if (NumChecked == 0)
		{
			UE_LOG(LogTheatreGenAnimConsole, Warning, TEXT("ProbeRoot: no ACTIVE GenAnimTake found on the current shot."));
		}
		else
		{
			UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("=== ProbeRoot: %d/%d PASS ==="), NumPass, NumChecked);
		}
	}

	// ---- Theatre.GenAnim.Settings.* --------------------------------------------------------------

	void SettingsDumpCommand(const TArray<FString>& /*Args*/)
	{
		UTheatreGenAnimSettings::Get().DumpToLog(TEXT("console"));
	}

	void SettingsReapplyCommand(const TArray<FString>& /*Args*/)
	{
		UTheatreGenAnimSettings* Settings = GetMutableDefault<UTheatreGenAnimSettings>();
		if (!Settings)
		{
			UE_LOG(LogTheatreGenAnimConsole, Error, TEXT("Theatre.GenAnim.Settings.Reapply: no UTheatreGenAnimSettings CDO."));
			return;
		}
		const int32 Applied = Settings->ReapplyAsConsoleOverride();
		UE_LOG(LogTheatreGenAnimConsole, Log, TEXT("Theatre.GenAnim.Settings.Reapply: forced %d CVar(s) to their setting value at ECVF_SetByConsole."), Applied);
	}

	static FAutoConsoleCommand GGenAnimPruneCmd(
		TEXT("Theatre.GenAnim.Prune"),
		TEXT("Cache-version prune (doc 55 section 8): removes a take's non-latest, unreferenced bake cache ")
		TEXT("version folders. Refuses while a bake is running. Dry-run unless 'apply' is passed. ")
		TEXT("Usage: Theatre.GenAnim.Prune [slot|*] [apply]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&PruneCommand));

	static FAutoConsoleCommand GGenAnimProbeRootCmd(
		TEXT("Theatre.GenAnim.ProbeRoot"),
		TEXT("Two-character root-position sanity check (doc 55 section 10): for every ACTIVE GenAnimTake on ")
		TEXT("the current shot, compares the stage actor's generated skeletal mesh root bone world location ")
		TEXT("against that take's baked trajectory at the current timeline frame. Usage: Theatre.GenAnim.ProbeRoot"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ProbeRootCommand));

	static FAutoConsoleCommand GGenAnimSettingsDumpCmd(
		TEXT("Theatre.GenAnim.Settings.Dump"),
		TEXT("Prints every migrated Theatre.Nav.*/Theatre.Nav.Corner.* CVar's effective value, the ")
		TEXT("UTheatreGenAnimSettings value, and source=setting|default|override(<SetBy>)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&SettingsDumpCommand));

	static FAutoConsoleCommand GGenAnimSettingsReapplyCmd(
		TEXT("Theatre.GenAnim.Settings.Reapply"),
		TEXT("Forces every migrated CVar back to UTheatreGenAnimSettings' value at ECVF_SetByConsole - the ")
		TEXT("escape hatch for dropping a session override without restarting (doc 55 section 7.2)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&SettingsReapplyCommand));
}
