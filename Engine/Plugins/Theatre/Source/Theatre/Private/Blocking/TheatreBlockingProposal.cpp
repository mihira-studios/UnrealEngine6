// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreBlockingProposal.h"

#include "Actors/TheatreGhostActor.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreMarkStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "USDStageActor.h"

#include "Components/LineBatchComponent.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBlockingProposal, Log, All);

#define LOCTEXT_NAMESPACE "TheatreBlockingProposal"

namespace
{
	// BA3b item 3 (ghost path) is debounced and costs a navmesh solve per touched character take on the game thread.
	// A CVar so the lead can switch it off while measuring the propose cost, and tune the debounce.
	TAutoConsoleVariable<int32> CVarProposalPathPreview(
		TEXT("Theatre.Blocking.ProposalPathPreview"), 1,
		TEXT("1 = draw the BA1 solve-preview path of the open choreoGRAPH proposal (debounced). 0 = marks and straight chords only."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarProposalPreviewDebounce(
		TEXT("Theatre.Blocking.ProposalPreviewDebounceSeconds"), 0.6f,
		TEXT("Seconds a proposal revision must stay unchanged (and no mouse button down) before its path preview is solved."),
		ECVF_Default);

	const FLinearColor ColourAdded(0.20f, 0.85f, 0.45f, 0.45f);
	const FLinearColor ColourChanged(0.95f, 0.70f, 0.15f, 0.45f);

	// ---------------------------------------------------------------------------------------------------------
	// small helpers
	// ---------------------------------------------------------------------------------------------------------

	FString ShotKey(const FString& StagePath, const FString& ShotId)
	{
		return StagePath.Replace(TEXT("\\"), TEXT("/")).ToLower() + TEXT("|") + ShotId;
	}

	bool IsMouseDown()
	{
		return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Num() > 0;
	}

	FString LastSegment(const FString& Path)
	{
		FString Head, Tail;
		return Path.Split(TEXT("/"), &Head, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Tail : Path;
	}

	FString BpStr(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		FString Out;
		if (Obj.IsValid())
		{
			Obj->TryGetStringField(Field, Out);
		}
		return Out;
	}

	bool BpReadVec(const TSharedPtr<FJsonValue>& Value, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Value.IsValid() && Value->TryGetArray(Array) && Array && Array->Num() >= 3)
		{
			Out = FVector((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber(), (*Array)[2]->AsNumber());
			return true;
		}
		return false;
	}

	void BpReadStrings(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, TArray<FString>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Obj.IsValid() && Obj->TryGetArrayField(Field, Array) && Array)
		{
			for (const TSharedPtr<FJsonValue>& V : *Array)
			{
				if (V.IsValid())
				{
					Out.Add(V->AsString());
				}
			}
		}
	}

	TSharedPtr<FJsonObject> BpAsObject(const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		return (Value.IsValid() && Value->TryGetObject(Obj) && Obj) ? *Obj : nullptr;
	}

	void PostNotification(const FText& Message, bool bFailure, float DurationSeconds = 6.f)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = DurationSeconds;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bFailure ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
		}
	}

	/** PARTIAL_SAVE (doc 80b section 6 ruling 7): memory holds the whole accepted state, disk is partial. Persistent
	 *  until the user dismisses it, because it is a LINK_BROKEN-class condition they must act on. */
	void PostPartialSave(const FString& Detail)
	{
		FNotificationInfo Info(FText::Format(
			LOCTEXT("PartialSave", "choreoGRAPH proposal accepted, but some files could not be saved:\n{0}\nThe accepted state is in memory; save the shot again or fix the files before closing."),
			FText::FromString(Detail)));
		Info.bFireAndForget = false;
		Info.ExpireDuration = 0.f;
		Info.bUseSuccessFailIcons = true;
		Info.bUseLargeFont = false;
		TSharedPtr<TWeakPtr<SNotificationItem>> WeakHolder = MakeShared<TWeakPtr<SNotificationItem>>();
		Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("PartialSaveDismiss", "Dismiss"), FText::GetEmpty(),
			FSimpleDelegate::CreateLambda([WeakHolder]()
			{
				if (TSharedPtr<SNotificationItem> Item = WeakHolder->Pin())
				{
					Item->SetCompletionState(SNotificationItem::CS_None);
					Item->ExpireAndFadeout();
				}
			}), SNotificationItem::CS_Fail));
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			*WeakHolder = Item;
			Item->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}

	// ---------------------------------------------------------------------------------------------------------
	// per-shot undo-history invalidation (copy of GenAnim's per-take pattern, keyed by shot)
	// ---------------------------------------------------------------------------------------------------------

	TMap<FString, int32>& GetShotUndoGenerations()
	{
		static TMap<FString, int32> Generations;
		return Generations;
	}

	int32 GetShotUndoGeneration(const FString& Key)
	{
		const int32* Found = GetShotUndoGenerations().Find(Key);
		return Found ? *Found : 0;
	}

	/** UE's undo buffer has already moved when Apply/Revert run, so a REFUSED restore (an edit landed in between, or the
	 *  restore would add a cycle) leaves buffer and USD out of step for every older Accept of this shot too. Bump the
	 *  generation: every step recorded under an older one reports HasExpired and UE skips it silently. */
	void InvalidateShotUndoHistory(const FString& Key, const FString& ShotId, const FString& Why)
	{
		++GetShotUndoGenerations().FindOrAdd(Key);
		UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("Blocking proposal undo history for %s cleared: %s"), *ShotId, *Why);
		PostNotification(FText::Format(
			LOCTEXT("UndoHistoryCleared", "Undo history for choreoGRAPH proposals on {0} was cleared: {1}"),
			FText::FromString(ShotId), FText::FromString(Why)), /*bFailure*/ true, 8.f);
	}

	bool ResolveCurrentShot(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId)
	{
		OutShot = nullptr;
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			return false;
		}
		FString Error;
		if (!TheatreGenAnim::GetDispatchContext(Shot, OutStagePath, OutShotId, Error))
		{
			return false;
		}
		OutShot = Shot;
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// Accept's ONE undo step (doc 80b section 0: PF6 generalised from one GenAnim take to N Route/direction files)
	// ---------------------------------------------------------------------------------------------------------

	struct FLayerSnapshot
	{
		FString Path;
		FString Kind;
		int32 Order = 0;
		FString BeforeText;
		FString AfterText;
		FString BeforeKey;
		FString AfterKey;
	};

	class FTheatreBlockingAcceptChange : public FCommandChange
	{
	public:
		FString StagePath;
		FString ShotId;
		FString Label;
		TArray<FLayerSnapshot> Layers;
		/** GetShotUndoGeneration(ShotKey) when recorded; a later refusal bumps it and expires this step. */
		int32 Generation = 0;

		virtual void Apply(UObject* /*Object*/) override
		{
			// Redo: restore(target = after, expected = before_key).
			EnqueueRestore(/*bToAfter*/ true, TEXT("redo"));
		}

		virtual void Revert(UObject* /*Object*/) override
		{
			// Undo: restore(target = before, expected = after_key).
			EnqueueRestore(/*bToAfter*/ false, TEXT("undo"));
		}

		virtual bool HasExpired(UObject* /*Object*/) const override
		{
			if (GetShotUndoGeneration(ShotKey(StagePath, ShotId)) != Generation)
			{
				return true;
			}
			// During a bake the whole editor is on fake time: steps are skipped, never applied (a skipped step replayed
			// later is harmless: restore treats "already at the target" as a no-op).
			if (TheatreGenAnim::Edit::IsLocked(nullptr))
			{
				return true;
			}
			UTheatreShots* Shot = nullptr;
			FString CurStagePath, CurShotId;
			if (!ResolveCurrentShot(Shot, CurStagePath, CurShotId))
			{
				return true;
			}
			return ShotKey(CurStagePath, CurShotId) != ShotKey(StagePath, ShotId);
		}

		virtual FString ToString() const override
		{
			return TEXT("choreoGRAPH proposal ") + Label;
		}

		virtual SIZE_T GetSize() const override
		{
			SIZE_T Total = StagePath.GetAllocatedSize() + ShotId.GetAllocatedSize() + Label.GetAllocatedSize();
			for (const FLayerSnapshot& L : Layers)
			{
				Total += L.Path.GetAllocatedSize() + L.Kind.GetAllocatedSize() + L.BeforeText.GetAllocatedSize()
					+ L.AfterText.GetAllocatedSize() + L.BeforeKey.GetAllocatedSize() + L.AfterKey.GetAllocatedSize();
			}
			return Total;
		}

	private:
		/** Never runs inline: Apply/Revert are called from inside UTransBuffer::Undo/Redo, i.e. while GIsTransacting is
		 *  true (doc 55 F-2). RunOutsideTransaction's gate guarantees the queued branch there. */
		void EnqueueRestore(bool bToAfter, const TCHAR* Verb) const
		{
			const FString CapturedStagePath = StagePath;
			const FString CapturedShotId = ShotId;
			const FString Key = ShotKey(StagePath, ShotId);
			const FString VerbStr = Verb;

			FString LockedWhy;
			if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
			{
				// Normally unreachable (HasExpired is true while locked): the buffer moved without the restore.
				InvalidateShotUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: %s"), *VerbStr, *LockedWhy));
				return;
			}

			// Build the restore payload now: {path, kind, order, target_text, expected_key} per layer, in `order`.
			TArray<TSharedPtr<FJsonValue>> LayerValues;
			for (const FLayerSnapshot& L : Layers)
			{
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("path"), L.Path);
				Entry->SetStringField(TEXT("kind"), L.Kind);
				Entry->SetNumberField(TEXT("order"), L.Order);
				Entry->SetStringField(TEXT("target_text"), bToAfter ? L.AfterText : L.BeforeText);
				Entry->SetStringField(TEXT("expected_key"), bToAfter ? L.BeforeKey : L.AfterKey);
				LayerValues.Add(MakeShared<FJsonValueObject>(Entry));
			}

			TheatreGenAnim::Edit::RunOutsideTransaction([CapturedStagePath, CapturedShotId, Key, VerbStr, LayerValues](bool /*bWasDeferred*/)
			{
				UTheatreShots* Shot = nullptr;
				FString CurStagePath, CurShotId;
				if (!ResolveCurrentShot(Shot, CurStagePath, CurShotId) || ShotKey(CurStagePath, CurShotId) != Key)
				{
					InvalidateShotUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: the shot changed"), *VerbStr));
					return;
				}

				const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
				Kwargs->SetStringField(TEXT("stage_path"), CapturedStagePath);
				Kwargs->SetStringField(TEXT("shot"), CapturedShotId);
				Kwargs->SetArrayField(TEXT("layers"), LayerValues);

				check(GUndo == nullptr && !GIsTransacting);
				const double T0 = FPlatformTime::Seconds();
				TSharedPtr<FJsonValue> Result;
				FString PyError;
				const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.restore_blocking_layers"), Kwargs, Result, PyError);
				const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
				if (!bOk)
				{
					// Refused: an edit landed in between, or the restore would add a cycle/deadlock. Nothing was
					// written; USD is at neither this step's expected state nor its target.
					InvalidateShotUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: %s"), *VerbStr, *PyError));
				}
				else
				{
					bool bChanged = false;
					if (const TSharedPtr<FJsonObject> Obj = BpAsObject(Result))
					{
						Obj->TryGetBoolField(TEXT("changed"), bChanged);
						const TArray<TSharedPtr<FJsonValue>>* Unsaved = nullptr;
						if (Obj->TryGetArrayField(TEXT("unsaved"), Unsaved) && Unsaved && Unsaved->Num() > 0)
						{
							FString Detail;
							for (const TSharedPtr<FJsonValue>& U : *Unsaved)
							{
								const TSharedPtr<FJsonObject> UO = BpAsObject(U);
								Detail += FString::Printf(TEXT("%s: %s\n"), *BpStr(UO, TEXT("path")), *BpStr(UO, TEXT("error")));
							}
							UE_LOG(LogTheatreBlockingProposal, Error, TEXT("Blocking proposal %s: %d file(s) could not be saved: %s"), *VerbStr, Unsaved->Num(), *Detail);
							PostPartialSave(Detail);
						}
					}
					UE_LOG(LogTheatreBlockingProposal, Log, TEXT("Blocking proposal %s for %s: restore_blocking_layers changed=%s (%d layer(s), %.1f ms)"),
						*VerbStr, *CapturedShotId, bChanged ? TEXT("True") : TEXT("False"), LayerValues.Num(), Ms);
				}

				// Refresh either way (the refusal paths also leave the projection stale).
				TheatreRoute::RefreshProjection(Shot);
				if (UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get())
				{
					Service->RequestRefresh();
				}
			});
		}
	};

	// ---------------------------------------------------------------------------------------------------------
	// parsing
	// ---------------------------------------------------------------------------------------------------------

	FString TakeLabel(const FTheatreProposalView& View, const FString& TakeRef)
	{
		for (const FTheatreProposalTake& T : View.Takes)
		{
			if (T.TakeRef == TakeRef)
			{
				return LastSegment(T.PrimPath);
			}
		}
		return TakeRef;
	}

	FString FormatChange(const FTheatreProposalView& View, const TSharedPtr<FJsonObject>& C)
	{
		const FString Kind = BpStr(C, TEXT("change"));
		const FString TakeRef = BpStr(C, TEXT("take_ref"));
		const FString Ref = BpStr(C, TEXT("ref"));
		const FString Label = TakeRef.IsEmpty() ? FString() : TakeLabel(View, TakeRef);

		if (Kind == TEXT("take_created"))
		{
			return FString::Printf(TEXT("New take on %s"), *LastSegment(BpStr(C, TEXT("prim_path"))));
		}
		if (Kind == TEXT("mark_added"))
		{
			FVector Loc;
			const bool bLoc = BpReadVec(C->TryGetField(TEXT("location")), Loc);
			const FString Gait = BpStr(C, TEXT("gait"));
			return FString::Printf(TEXT("Add mark %s to %s%s%s"), *Ref, *Label,
				bLoc ? *FString::Printf(TEXT(" at (%.0f, %.0f, %.0f)"), Loc.X, Loc.Y, Loc.Z) : TEXT(""),
				Gait.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", %s"), *Gait));
		}
		if (Kind == TEXT("mark_changed"))
		{
			TArray<FString> Fields;
			BpReadStrings(C, TEXT("fields"), Fields);
			return FString::Printf(TEXT("Change mark %s of %s: %s"), *Ref, *Label, *FString::Join(Fields, TEXT(", ")));
		}
		if (Kind == TEXT("mark_removed"))
		{
			return FString::Printf(TEXT("Remove mark %s from %s"), *Ref, *Label);
		}
		if (Kind == TEXT("marks_reordered"))
		{
			return FString::Printf(TEXT("Reorder the marks of %s"), *Label);
		}
		FString Pretty = Kind.Replace(TEXT("_"), TEXT(" "));
		if (!Label.IsEmpty())
		{
			Pretty += TEXT(" on ") + Label;
		}
		if (!Ref.IsEmpty())
		{
			Pretty += TEXT(" ") + Ref;
		}
		return Pretty;
	}

	// ---------------------------------------------------------------------------------------------------------
	// take-level settings, in plain words, from the op list
	//
	// The Python diff (`changes`) compares marks / beats / events only: a follow, bank, camera follow, ground clearance or
	// camera aim set on a take shows no line there (a camera follow is not even in the take view). The op list carries
	// exactly what the user would accept, so these lines are read from it. Per (setting, take[, mark]) only the LAST op
	// is shown: each of these setters replaces what an earlier one set.
	// ---------------------------------------------------------------------------------------------------------

	FString CmAbs(double V)
	{
		return FString::Printf(TEXT("%.0f cm"), FMath::Abs(V));
	}

	/** {"forward", "right", "up"} cm in a vehicle's frame -> "800 cm behind, 250 cm up". */
	FString VehicleFramePhrase(const TSharedPtr<FJsonObject>& O)
	{
		double F = 0.0, R = 0.0, U = 0.0;
		if (O.IsValid())
		{
			O->TryGetNumberField(TEXT("forward"), F);
			O->TryGetNumberField(TEXT("right"), R);
			O->TryGetNumberField(TEXT("up"), U);
		}
		TArray<FString> Parts;
		if (FMath::Abs(F) >= 0.5) { Parts.Add(CmAbs(F) + (F < 0.0 ? TEXT(" behind") : TEXT(" ahead"))); }
		if (FMath::Abs(R) >= 0.5) { Parts.Add(CmAbs(R) + (R < 0.0 ? TEXT(" left") : TEXT(" right"))); }
		if (FMath::Abs(U) >= 0.5) { Parts.Add(CmAbs(U) + (U < 0.0 ? TEXT(" down") : TEXT(" up"))); }
		return Parts.IsEmpty() ? FString(TEXT("on its pivot")) : FString::Join(Parts, TEXT(", "));
	}

	/** A prim path -> its name; 'place:<id>' / handles stay as they are. */
	FString TargetLabel(const FString& Target)
	{
		return Target.StartsWith(TEXT("/")) ? LastSegment(Target) : Target;
	}

	/** 'animlib.set_route_follow' -> 'set_route_follow'. */
	FString ShortCmd(const FString& Cmd)
	{
		FString Lib, Name;
		return Cmd.Split(TEXT("."), &Lib, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Name : Cmd;
	}

	/** One plain line for a take-level setting op, and its "last one wins" key. False = not such an op. */
	bool FormatSettingOp(const FTheatreProposalView& View, const FString& Cmd, const TSharedPtr<FJsonObject>& Kw, FString& OutKey, FString& OutLine)
	{
		const FString Name = ShortCmd(Cmd);
		const FString TakePath = BpStr(Kw, TEXT("take_path"));
		const FString Who = TakePath.IsEmpty() ? FString(TEXT("?")) : TakeLabel(View, TakePath);
		double Num = 0.0;
		bool bFlag = false;

		if (Name == TEXT("set_route_follow") || Name == TEXT("remove_route_follow"))
		{
			OutKey = TEXT("follow|") + TakePath;
			if (Name == TEXT("remove_route_follow"))
			{
				OutLine = FString::Printf(TEXT("%s stops following and goes back to its own marks"), *Who);
				return true;
			}
			FString How;
			if (Kw->TryGetNumberField(TEXT("spacing_cm"), Num))
			{
				How = FString::Printf(TEXT("%s behind along its path"), *CmAbs(Num));
			}
			else if (Kw->TryGetNumberField(TEXT("delay_seconds"), Num))
			{
				How = FString::Printf(TEXT("%.1f s behind along its path"), Num);
			}
			else
			{
				How = TEXT("spacing unchanged");
			}
			if (Kw->TryGetNumberField(TEXT("lateral_cm"), Num))
			{
				How += FMath::Abs(Num) >= 0.5 ? FString::Printf(TEXT(", %s to the %s"), *CmAbs(Num), Num < 0.0 ? TEXT("left") : TEXT("right"))
					: FString(TEXT(", no side offset"));
			}
			OutLine = FString::Printf(TEXT("%s follows %s: %s"), *Who, *TargetLabel(BpStr(Kw, TEXT("leader"))), *How);
			return true;
		}

		if (Name == TEXT("set_route_bank"))
		{
			OutKey = TEXT("bank|") + TakePath;
			Kw->TryGetNumberField(TEXT("strength"), Num);
			if (Num <= 0.0)
			{
				OutLine = FString::Printf(TEXT("%s no longer leans into turns"), *Who);
				return true;
			}
			double MaxDeg = 0.0;
			OutLine = FString::Printf(TEXT("%s leans into turns (strength %.2g%s)"), *Who, Num,
				Kw->TryGetNumberField(TEXT("max_deg"), MaxDeg) ? *FString::Printf(TEXT(", at most %.0f deg"), MaxDeg) : TEXT(""));
			return true;
		}

		if (Name == TEXT("set_route_camera_follow") || Name == TEXT("clear_route_camera_follow"))
		{
			OutKey = TEXT("camfollow|") + TakePath;
			if (Name == TEXT("clear_route_camera_follow") || (Kw->TryGetBoolField(TEXT("clear"), bFlag) && bFlag))
			{
				OutLine = FString::Printf(TEXT("%s stops following its vehicle (its START keeps aiming at it)"), *Who);
				return true;
			}
			const TSharedPtr<FJsonObject> Offset = BpAsObject(Kw->TryGetField(TEXT("offset")));
			FString Line = FString::Printf(TEXT("%s follows %s from %s"), *Who, *TargetLabel(BpStr(Kw, TEXT("vehicle"))),
				Offset.IsValid() ? *VehicleFramePhrase(Offset) : TEXT("its current offset (a new follow starts 800 cm behind, 250 cm up)"));
			if (const TSharedPtr<FJsonObject> Aim = BpAsObject(Kw->TryGetField(TEXT("aim_offset"))))
			{
				Line += TEXT(", looking at a point ") + VehicleFramePhrase(Aim) + TEXT(" from its pivot");
			}
			if (Kw->TryGetNumberField(TEXT("lag_seconds"), Num))
			{
				Line += Num > 0.0 ? FString::Printf(TEXT(", trailing by %.2g s"), Num) : FString(TEXT(", rigid"));
			}
			if (Kw->TryGetBoolField(TEXT("follow_pitch_roll"), bFlag))
			{
				Line += bFlag ? TEXT(", tilting with its pitch and roll") : TEXT(", turning with its heading only");
			}
			OutLine = Line;
			return true;
		}

		if (Name == TEXT("set_route_camera_clearance"))
		{
			OutKey = TEXT("clearance|") + TakePath;
			Kw->TryGetNumberField(TEXT("clearance_cm"), Num);
			OutLine = Num <= 0.0
				? FString::Printf(TEXT("%s: ground clearance off (the camera may go low)"), *Who)
				: FString::Printf(TEXT("%s is kept at least %s above the ground"), *Who, *CmAbs(Num));
			return true;
		}

		if (Name == TEXT("set_route_camera_aim"))
		{
			const FString Mark = BpStr(Kw, TEXT("mark_name"));
			OutKey = TEXT("aim|") + TakePath + TEXT("|") + Mark;
			if (Kw->TryGetBoolField(TEXT("clear"), bFlag) && bFlag)
			{
				OutLine = FString::Printf(TEXT("%s at %s: aim removed (it holds the aim of an earlier mark)"), *Who, *Mark);
				return true;
			}
			const FString Mode = BpStr(Kw, TEXT("mode"));
			FString What;
			FVector V;
			if (Mode == TEXT("target"))
			{
				const FString Joint = BpStr(Kw, TEXT("joint"));
				What = TEXT("looks at ") + TargetLabel(BpStr(Kw, TEXT("target"))) + (Joint.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *Joint));
			}
			else if (Mode == TEXT("point") && BpReadVec(Kw->TryGetField(TEXT("point")), V))
			{
				What = FString::Printf(TEXT("looks at the point (%.0f, %.0f, %.0f)"), V.X, V.Y, V.Z);
			}
			else if (Mode == TEXT("direction") && BpReadVec(Kw->TryGetField(TEXT("direction")), V) && !V.IsNearlyZero())
			{
				// UE basis, the agent-surface convention: yaw 0 looks +X, pitch + looks up.
				const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(V.Y, V.X));
				const double Pitch = FMath::RadiansToDegrees(FMath::Atan2(V.Z, FMath::Sqrt(V.X * V.X + V.Y * V.Y)));
				What = FString::Printf(TEXT("turns to yaw %.0f deg, pitch %.0f deg"), Yaw, Pitch);
			}
			else
			{
				What = TEXT("aim set (") + Mode + TEXT(")");
			}
			OutLine = FString::Printf(TEXT("%s at %s %s"), *Who, *Mark, *What);
			return true;
		}
		return false;
	}

	void AppendSettingChanges(const TSharedPtr<FJsonObject>& Root, FTheatreProposalView& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Ops = nullptr;
		if (!Root->TryGetArrayField(TEXT("ops"), Ops) || !Ops)
		{
			return;
		}
		TArray<TTuple<FString, FString, FString>> Rows; // key, kind, line
		for (const TSharedPtr<FJsonValue>& OV : *Ops)
		{
			const TSharedPtr<FJsonObject> Op = BpAsObject(OV);
			const TSharedPtr<FJsonObject> Kw = Op.IsValid() ? BpAsObject(Op->TryGetField(TEXT("kwargs"))) : nullptr;
			if (!Kw.IsValid())
			{
				continue;
			}
			const FString Cmd = BpStr(Op, TEXT("cmd"));
			FString Key, Line;
			if (FormatSettingOp(Out, Cmd, Kw, Key, Line))
			{
				Rows.RemoveAll([&Key](const TTuple<FString, FString, FString>& R) { return R.Get<0>() == Key; });
				Rows.Emplace(Key, ShortCmd(Cmd), Line);
			}
		}
		for (const TTuple<FString, FString, FString>& R : Rows)
		{
			Out.Changes.Add({ R.Get<1>(), R.Get<2>() });
		}
	}

	void ParseView(const TSharedPtr<FJsonObject>& Root, FTheatreProposalView& Out)
	{
		Out = FTheatreProposalView();
		Out.bValid = true;
		Out.ProposalId = BpStr(Root, TEXT("proposal_id"));
		Out.Summary = BpStr(Root, TEXT("summary"));
		Root->TryGetNumberField(TEXT("revision"), Out.Revision);
		Root->TryGetBoolField(TEXT("accept_ready"), Out.bAcceptReady);
		BpReadStrings(Root, TEXT("accept_blockers"), Out.AcceptBlockers);
		BpReadStrings(Root, TEXT("base_changed"), Out.BaseChanged);

		const TArray<TSharedPtr<FJsonValue>>* Ops = nullptr;
		if (Root->TryGetArrayField(TEXT("ops"), Ops) && Ops)
		{
			Out.NumOps = Ops->Num();
		}
		if (const TSharedPtr<FJsonObject> Broken = BpAsObject(Root->TryGetField(TEXT("broken"))))
		{
			double Seq = 0;
			Broken->TryGetNumberField(TEXT("seq"), Seq);
			Out.Broken = FString::Printf(TEXT("op %d: %s"), static_cast<int32>(Seq), *BpStr(Broken, TEXT("error")));
		}
		Out.bReplayed = BpAsObject(Root->TryGetField(TEXT("integrity"))).IsValid();

		const TArray<TSharedPtr<FJsonValue>>* Takes = nullptr;
		if (Root->TryGetArrayField(TEXT("takes"), Takes) && Takes)
		{
			for (const TSharedPtr<FJsonValue>& TV : *Takes)
			{
				const TSharedPtr<FJsonObject> T = BpAsObject(TV);
				if (!T.IsValid())
				{
					continue;
				}
				FTheatreProposalTake Take;
				Take.TakeRef = BpStr(T, TEXT("take_ref"));
				Take.TakePath = BpStr(T, TEXT("take_path"));
				Take.PrimPath = BpStr(T, TEXT("prim_path"));
				Take.Body = BpStr(T, TEXT("body"));
				T->TryGetBoolField(TEXT("created"), Take.bCreated);
				const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
				if (T->TryGetArrayField(TEXT("marks"), Marks) && Marks)
				{
					for (const TSharedPtr<FJsonValue>& MV : *Marks)
					{
						const TSharedPtr<FJsonObject> M = BpAsObject(MV);
						if (!M.IsValid())
						{
							continue;
						}
						FTheatreProposalMark Mark;
						Mark.Ref = BpStr(M, TEXT("ref"));
						Mark.Name = BpStr(M, TEXT("name"));
						Mark.Status = BpStr(M, TEXT("status"));
						Mark.Gait = BpStr(M, TEXT("gait"));
						M->TryGetNumberField(TEXT("index"), Mark.Index);
						Mark.bHasLocation = BpReadVec(M->TryGetField(TEXT("location")), Mark.Location);
						Take.Marks.Add(MoveTemp(Mark));
					}
				}
				Out.Takes.Add(MoveTemp(Take));
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
		if (Root->TryGetArrayField(TEXT("changes"), Changes) && Changes)
		{
			for (const TSharedPtr<FJsonValue>& CV : *Changes)
			{
				const TSharedPtr<FJsonObject> C = BpAsObject(CV);
				if (C.IsValid())
				{
					Out.Changes.Add({ BpStr(C, TEXT("change")), FormatChange(Out, C) });
				}
			}
		}
		// After `takes` (TakeLabel reads them) and only when the replay produced takes: a BROKEN proposal's ops would name
		// handles nothing resolves, and its blocker line already says what is wrong.
		if (Out.bReplayed)
		{
			AppendSettingChanges(Root, Out);
		}
	}

	void ParsePreviews(const TSharedPtr<FJsonObject>& Root, TArray<FTheatreProposalPathPreview>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Previews = nullptr;
		if (!Root->TryGetArrayField(TEXT("previews"), Previews) || !Previews)
		{
			return;
		}
		for (const TSharedPtr<FJsonValue>& PV : *Previews)
		{
			const TSharedPtr<FJsonObject> P = BpAsObject(PV);
			if (!P.IsValid())
			{
				continue;
			}
			FTheatreProposalPathPreview Row;
			Row.TakeRef = BpStr(P, TEXT("take_ref"));
			Row.PrimPath = BpStr(P, TEXT("prim_path"));
			Row.Body = BpStr(P, TEXT("body"));
			Row.Skipped = BpStr(P, TEXT("skipped"));
			BpReadStrings(P, TEXT("mark_refs"), Row.MarkRefs);
			if (const TSharedPtr<FJsonObject> K = BpAsObject(P->TryGetField(TEXT("kinematic"))))
			{
				// A prop / camera take (incl. a convoy follower and a follow camera): querylib.preview_route_kinematic's
				// shape, evaluated on the PROPOSED state. `polyline` is the path it would record (a follower's / a lifted
				// camera's is the per-frame one), so it is the ghost path as it is.
				Row.bKinematic = true;
				if (Row.Body.IsEmpty())
				{
					Row.Body = BpStr(K, TEXT("body"));
				}
				K->TryGetBoolField(TEXT("bakeable"), Row.bOk);
				if (!Row.bOk)
				{
					Row.Message = BpStr(K, TEXT("reason"));
				}
				const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
				if (K->TryGetArrayField(TEXT("polyline"), Poly) && Poly)
				{
					for (const TSharedPtr<FJsonValue>& V : *Poly)
					{
						FVector Pt;
						if (BpReadVec(V, Pt))
						{
							Row.Polyline.Add(Pt);
						}
					}
				}
				// Arrivals per mark, in mark order. The schedule names marks by their (transient) replay name; the row's
				// mark_refs map index -> the proposal's ref when it has one per mark.
				const TArray<TSharedPtr<FJsonValue>>* Schedule = nullptr;
				const bool bRefsMatch = K->TryGetArrayField(TEXT("schedule"), Schedule) && Schedule && Schedule->Num() == Row.MarkRefs.Num();
				TArray<FString> ScheduleRefs;
				if (Schedule)
				{
					for (int32 I = 0; I < Schedule->Num(); ++I)
					{
						const TSharedPtr<FJsonObject> S = BpAsObject((*Schedule)[I]);
						double Arrive = 0.0;
						if (S.IsValid())
						{
							S->TryGetNumberField(TEXT("arrive_seconds"), Arrive);
						}
						ScheduleRefs.Add(bRefsMatch ? Row.MarkRefs[I] : BpStr(S, TEXT("mark")));
						Row.ArriveSeconds.Add(Arrive);
						Row.ArriveUnsynchronised.Add(false);
					}
				}
				Row.MarkRefs = MoveTemp(ScheduleRefs);
				// The take's length as the evaluation ran it: last returned frame (from the shot's first frame) / fps.
				double Fps = 0.0;
				K->TryGetNumberField(TEXT("fps"), Fps);
				const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
				if (Fps > 0.0 && K->TryGetArrayField(TEXT("frames"), Frames) && Frames && Frames->Num() > 0)
				{
					Row.TotalSeconds = Frames->Last()->AsNumber() / Fps;
				}
				static const TCHAR* const SummaryBlocks[] = { TEXT("clearance"), TEXT("bank") };
				for (const TCHAR* Block : SummaryBlocks)
				{
					const FString Summary = BpStr(BpAsObject(K->TryGetField(Block)), TEXT("summary"));
					if (!Summary.IsEmpty())
					{
						Row.Notes.Add(Summary);
					}
				}
				BpReadStrings(K, TEXT("warnings"), Row.Notes);
				// Optional: a follower / follow camera evaluated against its leader's PROPOSED path (no recording yet), the
				// same "plan" basis the Arrive-with preview uses. Say so: Record replays the leader's RECORDING.
				if (BpStr(K, TEXT("basis")) == TEXT("plan"))
				{
					Row.Notes.Add(TEXT("path predicted from its leader's proposed marks; it records only after the leader is recorded"));
				}
			}
			else if (const TSharedPtr<FJsonObject> R = BpAsObject(P->TryGetField(TEXT("result"))))
			{
				R->TryGetBoolField(TEXT("ok"), Row.bOk);
				if (!Row.bOk)
				{
					Row.Message = FString::Printf(TEXT("%s: %s"), *BpStr(R, TEXT("failed_stage")), *BpStr(R, TEXT("message")));
				}
				R->TryGetNumberField(TEXT("predicted_total_seconds"), Row.TotalSeconds);
				const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
				if (R->TryGetArrayField(TEXT("driven_polyline"), Poly) && Poly)
				{
					for (const TSharedPtr<FJsonValue>& V : *Poly)
					{
						FVector Pt;
						if (BpReadVec(V, Pt))
						{
							Row.Polyline.Add(Pt);
						}
					}
				}
				const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
				if (R->TryGetArrayField(TEXT("marks"), Marks) && Marks)
				{
					for (const TSharedPtr<FJsonValue>& MV : *Marks)
					{
						const TSharedPtr<FJsonObject> M = BpAsObject(MV);
						double Arrive = 0.0;
						if (M.IsValid())
						{
							M->TryGetNumberField(TEXT("predicted_arrive_seconds"), Arrive);
						}
						TArray<FString> Caveats;
						BpReadStrings(M, TEXT("arrive_caveats"), Caveats);
						Row.ArriveSeconds.Add(Arrive);
						Row.ArriveUnsynchronised.Add(Caveats.Contains(TEXT("unsynchronised")));
					}
				}
			}
			Out.Add(MoveTemp(Row));
		}
	}

	/** RAII timer + stage-notice counter around one proposal-related Python call (doc 80b: "instrument the propose cost"). */
	class FProposalProbe
	{
	public:
		FProposalProbe(UTheatreBlockingProposalService* InService, const TCHAR* InLabel, int32 InNoticeCounter)
			: Service(InService), Label(InLabel), T0(FPlatformTime::Seconds()), NoticesAtStart(InNoticeCounter)
		{
		}
		void Finish(int32 NoticeCounterNow)
		{
			if (Service)
			{
				Service->RecordCall(Label, (FPlatformTime::Seconds() - T0) * 1000.0, NoticeCounterNow - NoticesAtStart);
				Service = nullptr;
			}
		}

	private:
		UTheatreBlockingProposalService* Service;
		const TCHAR* Label;
		double T0;
		int32 NoticesAtStart;
	};
}

// =========================================================================================================
// Library
// =========================================================================================================

void UTheatreBlockingProposalLibrary::NotifyProposalChanged(const FString& StagePath, const FString& Shot, const FString& ProposalId, int32 Revision, const FString& Status)
{
	if (UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get())
	{
		Service->HandleNotify(StagePath, Shot, ProposalId, Revision, Status);
	}
}

// =========================================================================================================
// Service
// =========================================================================================================

UTheatreBlockingProposalService* UTheatreBlockingProposalService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreBlockingProposalService>() : nullptr;
}

void UTheatreBlockingProposalService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UTheatreBlockingProposalService::Deinitialize()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	DestroyGhosts();
	if (AActor* Holder = PathHolder.Get())
	{
		Holder->Destroy();
	}
	UnbindNoticeCounter();
	OnViewChanged.Clear();
	Super::Deinitialize();
}

// ---- observing ----------------------------------------------------------------------------------------

void UTheatreBlockingProposalService::BeginObserving()
{
	if (++ObserverCount == 1)
	{
		if (!TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreBlockingProposalService::TickWork), 0.f);
		}
		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (ResolveContext(Shot, StagePath, ShotId))
		{
			BindNoticeCounter(Shot);
		}
		RequestRefresh();
	}
}

void UTheatreBlockingProposalService::EndObserving()
{
	if (ObserverCount > 0 && --ObserverCount == 0)
	{
		DestroyGhosts();
		DrawPaths(); // flushes (View is left as is; ObserverCount == 0 draws nothing)
		if (AActor* Holder = PathHolder.Get())
		{
			Holder->Destroy();
		}
		PathHolder.Reset();
		PathLines.Reset();
		UnbindNoticeCounter();
		bPreviewPending = false;
	}
}

bool UTheatreBlockingProposalService::ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const
{
	return ResolveCurrentShot(OutShot, OutStagePath, OutShotId);
}

// ---- notify -------------------------------------------------------------------------------------------

void UTheatreBlockingProposalService::HandleNotify(const FString& StagePath, const FString& Shot, const FString& ProposalId, int32 Revision, const FString& Status)
{
	const int32 NoticesSincePrev = NoticeCount - NoticesAtLastNotify;
	NoticesAtLastNotify = NoticeCount;
	UE_LOG(LogTheatreBlockingProposal, Verbose, TEXT("notify: %s rev %d %s (shot %s); %d stage prim notice(s) since the previous notify"),
		*ProposalId, Revision, *Status, *Shot, NoticesSincePrev);

	const FString Key = ShotKey(StagePath, Shot);
	FKnownProposal& K = Known.FindOrAdd(Key);
	K.ProposalId = ProposalId;
	K.Revision = Revision;
	K.bOpen = Status.Equals(TEXT("open"), ESearchCase::IgnoreCase);

	// Never re-enter Python from inside the notify (it fires mid-propose/accept): broadcast on the next tick.
	if (!bNotifyTickQueued)
	{
		bNotifyTickQueued = true;
		TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float)
		{
			if (UTheatreBlockingProposalService* Self = WeakThis.Get())
			{
				Self->bNotifyTickQueued = false;
				Self->RequestRefresh();
			}
			return false;
		}), 0.f);
	}
}

FString UTheatreBlockingProposalService::FindKnownKey(const FString& StagePath, const FString& ShotId) const
{
	const FString Exact = ShotKey(StagePath, ShotId);
	if (Known.Contains(Exact))
	{
		return Exact;
	}
	const FString Suffix = TEXT("|") + ShotId;
	FString Only;
	int32 Matches = 0;
	for (const TPair<FString, FKnownProposal>& Pair : Known)
	{
		if (Pair.Key.EndsWith(Suffix, ESearchCase::CaseSensitive))
		{
			Only = Pair.Key;
			++Matches;
		}
	}
	return Matches == 1 ? Only : FString();
}

void UTheatreBlockingProposalService::RequestRefresh()
{
	if (ObserverCount <= 0 || bRefreshQueued)
	{
		return;
	}
	bRefreshQueued = true;
	TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis](bool /*bWasDeferred*/)
	{
		if (UTheatreBlockingProposalService* Self = WeakThis.Get())
		{
			Self->bRefreshQueued = false;
			Self->DoRefresh();
		}
	});
}

void UTheatreBlockingProposalService::ClearView(const TCHAR* Why)
{
	const bool bHadView = View.bValid;
	if (bHadView)
	{
		LogProposalSummary(Why);
	}
	View = FTheatreProposalView();
	PreviewedRevision = -1;
	PreviewedProposalId.Reset();
	bPreviewPending = false;
	DestroyGhosts();
	DrawPaths();
	if (bHadView)
	{
		OnViewChanged.Broadcast();
	}
}

// ---- reading ------------------------------------------------------------------------------------------

void UTheatreBlockingProposalService::DoRefresh()
{
	check(GUndo == nullptr && !GIsTransacting);
	if (ObserverCount <= 0)
	{
		return;
	}

	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId))
	{
		ClearView(TEXT("closed (no shot)"));
		return;
	}
	BindNoticeCounter(Shot);

	// Reading replays the op list (a full in-memory write + exact rollback). Only do it when a notify told us a proposal
	// is open for this shot: asking about a shot with none raises a Python error that lands in the log every time.
	const FString KnownKey = FindKnownKey(StagePath, ShotId);
	const FKnownProposal* K = KnownKey.IsEmpty() ? nullptr : Known.Find(KnownKey);
	if (!K || !K->bOpen)
	{
		ClearView(TEXT("closed"));
		return;
	}

	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot"), ShotId);

	FProposalProbe Probe(this, TEXT("get_blocking_proposal"), NoticeCount);
	TSharedPtr<FJsonValue> Result;
	FString PyError;
	const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.get_blocking_proposal"), Kwargs, Result, PyError);
	Probe.Finish(NoticeCount);

	const TSharedPtr<FJsonObject> Root = bOk ? BpAsObject(Result) : nullptr;
	if (!Root.IsValid())
	{
		// "no open Blocking proposal": the module was reloaded / the editor restarted under a stale notify.
		Known.Remove(KnownKey);
		UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("get_blocking_proposal for %s failed, proposal view cleared: %s"), *ShotId, *PyError);
		ClearView(TEXT("closed (read failed)"));
		return;
	}

	FTheatreProposalView NewView;
	ParseView(Root, NewView);

	// A preview belongs to one (proposal, revision): keep it only while both still match.
	const bool bSameRevision = View.bValid && View.ProposalId == NewView.ProposalId && View.Revision == NewView.Revision;
	if (bSameRevision)
	{
		NewView.Previews = View.Previews;
	}
	else
	{
		SchedulePreview();
	}

	if (NewView.ProposalId != StatsProposalId)
	{
		StatsProposalId = NewView.ProposalId;
		StatsFirstSeen = FPlatformTime::Seconds();
		Stats.Reset();
	}

	View = MoveTemp(NewView);
	UE_LOG(LogTheatreBlockingProposal, Verbose, TEXT("view: %s rev %d, %d op(s), %d take(s), %d change(s), accept_ready=%s%s"),
		*View.ProposalId, View.Revision, View.NumOps, View.Takes.Num(), View.Changes.Num(),
		View.bAcceptReady ? TEXT("True") : TEXT("False"), View.Broken.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", BROKEN %s"), *View.Broken));

	SyncGhosts();
	DrawPaths();
	OnViewChanged.Broadcast();
}

void UTheatreBlockingProposalService::SchedulePreview()
{
	if (CVarProposalPathPreview.GetValueOnGameThread() == 0)
	{
		return;
	}
	bPreviewPending = true;
	PreviewDueTime = FPlatformTime::Seconds() + FMath::Max(0.f, CVarProposalPreviewDebounce.GetValueOnGameThread());
}

void UTheatreBlockingProposalService::RunPreview()
{
	if (!View.bValid || !View.bReplayed || ObserverCount <= 0)
	{
		return;
	}
	const FString ProposalId = View.ProposalId;
	const int32 Revision = View.Revision;
	TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, ProposalId, Revision](bool /*bWasDeferred*/)
	{
		UTheatreBlockingProposalService* Self = WeakThis.Get();
		if (!Self || Self->ObserverCount <= 0 || !Self->View.bValid || Self->View.ProposalId != ProposalId || Self->View.Revision != Revision)
		{
			return; // superseded while queued; the newer revision scheduled its own preview
		}
		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId))
		{
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);

		FProposalProbe Probe(Self, TEXT("preview_blocking_proposal"), Self->NoticeCount);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.preview_blocking_proposal"), Kwargs, Result, PyError);
		Probe.Finish(Self->NoticeCount);

		const TSharedPtr<FJsonObject> Root = bOk ? BpAsObject(Result) : nullptr;
		if (!Root.IsValid())
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("preview_blocking_proposal for %s failed: %s"), *ShotId, *PyError);
			return;
		}
		double PreviewRevision = 0;
		Root->TryGetNumberField(TEXT("revision"), PreviewRevision);
		if (static_cast<int32>(PreviewRevision) != Revision)
		{
			// The proposal moved under the preview (an external edit bumped it): the refresh it triggers re-schedules.
			Self->RequestRefresh();
			return;
		}
		ParsePreviews(Root, Self->View.Previews);
		Self->PreviewedRevision = Revision;
		Self->PreviewedProposalId = ProposalId;
		Self->DrawPaths();
		Self->OnViewChanged.Broadcast();
	});
}

bool UTheatreBlockingProposalService::TickWork(float /*DeltaTime*/)
{
	if (ObserverCount <= 0)
	{
		TickHandle.Reset();
		return false;
	}

	// Hand edits: a ghost the user dragged commits on drag END only (each propose is a full replay). "End" = the ghost
	// is off its proposed spot, no mouse button is down and no transaction is open (the gizmo drag holds one).
	if (Ghosts.Num() > 0 && !IsMouseDown() && GUndo == nullptr && !GIsTransacting)
	{
		struct FDrag { FString TakeRef; FString MarkRef; FVector Location; };
		TArray<FDrag> Drags;
		for (const FGhost& G : Ghosts)
		{
			const ATheatreGhostActor* A = G.Actor.Get();
			if (A && !G.bCommitInFlight && !A->GetActorLocation().Equals(G.Expected, 0.5))
			{
				Drags.Add({ G.TakeRef, G.MarkRef, A->GetActorLocation() });
			}
		}
		for (const FDrag& D : Drags) // CommitGhostDrag may refresh and rebuild Ghosts: iterate a copy
		{
			for (FGhost& G : Ghosts)
			{
				if (G.TakeRef == D.TakeRef && G.MarkRef == D.MarkRef)
				{
					CommitGhostDrag(G, D.Location);
					break;
				}
			}
		}
	}

	// Debounced path preview.
	if (bPreviewPending && !IsMouseDown() && !bBusy && FPlatformTime::Seconds() >= PreviewDueTime)
	{
		bPreviewPending = false;
		if (View.bValid && !(PreviewedProposalId == View.ProposalId && PreviewedRevision == View.Revision))
		{
			RunPreview();
		}
	}
	return true;
}

// ---- ghosts -------------------------------------------------------------------------------------------

void UTheatreBlockingProposalService::DestroyGhosts()
{
	for (FGhost& G : Ghosts)
	{
		if (ATheatreGhostActor* A = G.Actor.Get())
		{
			A->Destroy();
		}
	}
	Ghosts.Reset();
}

void UTheatreBlockingProposalService::SyncGhosts()
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (ObserverCount <= 0 || !View.bValid || !GEditor || !ResolveContext(Shot, StagePath, ShotId))
	{
		DestroyGhosts();
		return;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	AUsdStageActor* StageActor = Shot->GetUsdStageActor();
	if (!World)
	{
		return;
	}

	struct FWant { FString TakeRef; FString MarkRef; FString Prim; FString Status; FVector Location; };
	TArray<FWant> Want;
	for (const FTheatreProposalTake& Take : View.Takes)
	{
		// A draggable ghost of the prim's mesh for characters and props (a vehicle). None for cameras: a camera component has
		// nothing renderable (BuildFromComponentTree would fail and log per mark), and a ghost at the camera's CURRENT rotation
		// would misstate the mark's aim. Camera marks are drawn as discs + path by DrawPaths, like every other body.
		if (Take.Body != TEXT("character") && Take.Body != TEXT("prop"))
		{
			continue;
		}
		for (const FTheatreProposalMark& Mark : Take.Marks)
		{
			if (Mark.bHasLocation && (Mark.Status == TEXT("added") || Mark.Status == TEXT("changed")))
			{
				Want.Add({ Take.TakeRef, Mark.Ref, Take.PrimPath, Mark.Status, Mark.Location });
			}
		}
	}

	auto FindWant = [&Want](const FGhost& G) -> const FWant*
	{
		return Want.FindByPredicate([&G](const FWant& W) { return W.TakeRef == G.TakeRef && W.MarkRef == G.MarkRef; });
	};

	// Drop ghosts the proposal no longer has, or whose status (colour) changed.
	for (int32 Index = Ghosts.Num() - 1; Index >= 0; --Index)
	{
		const FWant* W = FindWant(Ghosts[Index]);
		if (!W || W->Status != Ghosts[Index].Status || !Ghosts[Index].Actor.IsValid())
		{
			if (ATheatreGhostActor* A = Ghosts[Index].Actor.Get())
			{
				A->Destroy();
			}
			Ghosts.RemoveAt(Index);
		}
	}

	for (const FWant& W : Want)
	{
		FGhost* Existing = Ghosts.FindByPredicate([&W](const FGhost& G) { return G.TakeRef == W.TakeRef && G.MarkRef == W.MarkRef; });
		if (Existing)
		{
			if (!Existing->bCommitInFlight)
			{
				Existing->Expected = W.Location;
				if (ATheatreGhostActor* A = Existing->Actor.Get())
				{
					A->SetActorLocation(W.Location); // snaps a refused drag back to where the proposal says the mark is
				}
			}
			continue;
		}

		// The prim's generated component, or the nearest ancestor that has one.
		USceneComponent* Slot = nullptr;
		FString Prim = W.Prim;
		for (int32 Up = 0; StageActor && !Slot && !Prim.IsEmpty() && Up < 4; ++Up)
		{
			Slot = StageActor->GetGeneratedComponent(Prim);
			Prim = Prim.Left(FMath::Max(0, Prim.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd)));
		}
		if (!Slot)
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("no ghost for %s on %s: the stage has no generated component for the prim (the mark is drawn as a marker only and cannot be dragged)"),
				*W.MarkRef, *W.Prim);
			continue;
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ATheatreGhostActor* Ghost = World->SpawnActor<ATheatreGhostActor>(ATheatreGhostActor::StaticClass(),
			FTransform(Slot->GetComponentQuat(), W.Location), SpawnParams);
		if (!Ghost)
		{
			continue;
		}
		FTheatreGhostStyle Style;
		Style.Colour = W.Status == TEXT("changed") ? ColourChanged : ColourAdded;
		Style.bSelectable = true; // the whole point: the user drags it
		if (!Ghost->BuildFromComponentTree(Slot, Style))
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("no ghost for %s on %s: nothing renderable under the prim's component"), *W.MarkRef, *W.Prim);
			Ghost->Destroy();
			continue;
		}
#if WITH_EDITOR
		Ghost->SetActorLabel(FString::Printf(TEXT("Proposal ghost %s (%s)"), *W.MarkRef, *LastSegment(W.Prim)));
#endif
		FGhost G;
		G.Actor = Ghost;
		G.TakeRef = W.TakeRef;
		G.MarkRef = W.MarkRef;
		G.Status = W.Status;
		G.Expected = W.Location;
		Ghosts.Add(MoveTemp(G));
	}
}

void UTheatreBlockingProposalService::DrawPaths()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	ULineBatchComponent* Lines = PathLines.Get();
	if (!Lines)
	{
		if (!World || ObserverCount <= 0 || !View.bValid)
		{
			return; // nothing to draw and nothing to clear
		}
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		AActor* Holder = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!Holder)
		{
			return;
		}
		Lines = NewObject<ULineBatchComponent>(Holder);
		Lines->bCalculateAccurateBounds = false; // a giant bounds: never culled while the user orbits
		Holder->SetRootComponent(Lines);
		Lines->RegisterComponent();
#if WITH_EDITOR
		Holder->SetActorLabel(TEXT("choreoGRAPH proposal path"));
#endif
		PathHolder = Holder;
		PathLines = Lines;
	}

	Lines->Flush();
	if (ObserverCount > 0 && View.bValid)
	{
		const FVector Lift(0.0, 0.0, 6.0);
		// GenAnim's look (TheatreMarkStyle.h). A proposal is not accepted yet, so its path is GenAnim's GHOST style (dimmed, dashed
		// violet) where an accepted route's is the solid line; marks are the ground rings.
		auto Emit = [Lines, Lift](const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness)
		{
			Lines->DrawLine(A + Lift, B + Lift, Colour, SDPG_Foreground, Thickness, 0.f);
		};
		for (const FTheatreProposalTake& Take : View.Takes)
		{
			const FTheatreProposalPathPreview* Preview = View.Previews.FindByPredicate(
				[&Take](const FTheatreProposalPathPreview& P) { return P.TakeRef == Take.TakeRef; });

			if (Preview && Preview->bOk && Preview->Polyline.Num() >= 2)
			{
				TheatreMarkStyle::EmitDashedPolyline(Preview->Polyline, TheatreMarkStyle::GhostDashColour(TheatreMarkStyle::GhostEntryColour()), Emit);
			}
			else
			{
				// No predicted path (not yet, the solve failed, or a prop / camera take that cannot record - a convoy follower whose
				// leader has no recording has a START only, so nothing is drawn here and the tray says why): straight chords
				// between the marks, in GenAnim's templated (grey, dashed) look.
				TArray<FVector> Chords;
				for (const FTheatreProposalMark& Mark : Take.Marks)
				{
					if (Mark.bHasLocation)
					{
						Chords.Add(Mark.Location);
					}
				}
				TheatreMarkStyle::EmitDashedPolyline(Chords, TheatreMarkStyle::TemplatedColour, Emit);
			}

			for (const FTheatreProposalMark& Mark : Take.Marks)
			{
				if (!Mark.bHasLocation)
				{
					continue;
				}
				// added / changed keep their diff colours (GenAnim has none for them); unchanged is GenAnim's neutral grey ring.
				const FLinearColor C = Mark.Status == TEXT("added") ? ColourAdded : Mark.Status == TEXT("changed") ? ColourChanged : TheatreMarkStyle::TemplatedColour;
				TheatreMarkStyle::EmitMarkDisc(Mark.Location, FLinearColor(C.R, C.G, C.B, 1.f), /*bSelected=*/false, TheatreMarkStyle::MarkDiscRadiusCm, Emit);
			}
		}
	}
	Lines->MarkRenderStateDirty(); // the batcher is only auto-updated for the WORLD's own line batchers
}

void UTheatreBlockingProposalService::CommitGhostDrag(FGhost& Ghost, const FVector& NewLocation)
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId))
	{
		return;
	}
	Ghost.bCommitInFlight = true;
	Ghost.Expected = NewLocation;

	const FString TakeRef = Ghost.TakeRef;
	const FString MarkRef = Ghost.MarkRef;
	const FString Key = ShotKey(StagePath, ShotId);
	TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);

	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, TakeRef, MarkRef, NewLocation, Key](bool /*bWasDeferred*/)
	{
		UTheatreBlockingProposalService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		auto ClearInFlight = [Self, &TakeRef, &MarkRef]()
		{
			for (FGhost& G : Self->Ghosts)
			{
				if (G.TakeRef == TakeRef && G.MarkRef == MarkRef)
				{
					G.bCommitInFlight = false;
				}
			}
		};

		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId) || ShotKey(StagePath, ShotId) != Key)
		{
			ClearInFlight();
			return; // the shot changed while this waited; the edit belonged to the old one
		}

		TArray<TSharedPtr<FJsonValue>> Location;
		Location.Add(MakeShared<FJsonValueNumber>(NewLocation.X));
		Location.Add(MakeShared<FJsonValueNumber>(NewLocation.Y));
		Location.Add(MakeShared<FJsonValueNumber>(NewLocation.Z));
		const TSharedRef<FJsonObject> OpKwargs = MakeShared<FJsonObject>();
		OpKwargs->SetStringField(TEXT("take_path"), TakeRef);   // a handle for a proposal-created take, else its take path
		OpKwargs->SetStringField(TEXT("mark_name"), MarkRef);   // a handle for a proposal-created mark, else its name
		OpKwargs->SetArrayField(TEXT("location"), Location);

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("cmd"), TEXT("animlib.set_route_mark"));
		Kwargs->SetObjectField(TEXT("kwargs"), OpKwargs);
		Kwargs->SetStringField(TEXT("source"), TEXT("user"));

		check(GUndo == nullptr && !GIsTransacting);
		FProposalProbe Probe(Self, TEXT("propose_blocking_op(hand edit)"), Self->NoticeCount);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.propose_blocking_op"), Kwargs, Result, PyError);
		Probe.Finish(Self->NoticeCount);

		ClearInFlight();
		if (!bOk)
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("hand edit of %s on %s refused: %s"), *MarkRef, *TakeRef, *PyError);
			PostNotification(FText::Format(LOCTEXT("HandEditRefused", "The proposal refused that move: {0}"), FText::FromString(PyError)), /*bFailure*/ true, 8.f);
		}
		else
		{
			UE_LOG(LogTheatreBlockingProposal, Log, TEXT("hand edit: %s of %s moved to (%.1f, %.1f, %.1f)"), *MarkRef, *TakeRef, NewLocation.X, NewLocation.Y, NewLocation.Z);
		}
		// Either way re-read: a recorded op arrives via notify too, but a refused one changes nothing and the ghost must
		// snap back to the proposal's location.
		Self->RequestRefresh();
	});
}

// ---- accept / reject ----------------------------------------------------------------------------------

void UTheatreBlockingProposalService::Accept()
{
	if (bBusy || !View.bValid)
	{
		return;
	}
	if (!View.bAcceptReady)
	{
		PostNotification(LOCTEXT("AcceptNotReady", "This proposal cannot be accepted yet - see the blockers in the tray."), /*bFailure*/ true);
		return;
	}
	FString LockedWhy;
	if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
	{
		// Refused at submission, never queued (same rule as the GenAnim verbs): the editor is on fake time.
		PostNotification(FText::Format(LOCTEXT("AcceptLocked", "Cannot accept now: {0}"), FText::FromString(LockedWhy)), /*bFailure*/ true);
		return;
	}

	bBusy = true;
	OnViewChanged.Broadcast();

	const FString ProposalId = View.ProposalId;
	const int32 ShownRevision = View.Revision; // the revision the tray SHOWS: Python refuses if it moved
	TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);

	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, ProposalId, ShownRevision](bool /*bWasDeferred*/)
	{
		UTheatreBlockingProposalService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		struct FDone { UTheatreBlockingProposalService* S; ~FDone() { S->bBusy = false; S->OnViewChanged.Broadcast(); } } Done{ Self };

		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId))
		{
			PostNotification(LOCTEXT("AcceptNoShot", "Cannot accept: no shot is open."), true);
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("proposal_id"), ProposalId);
		Kwargs->SetNumberField(TEXT("expected_revision"), ShownRevision);

		check(GUndo == nullptr && !GIsTransacting);
		FProposalProbe Probe(Self, TEXT("accept_blocking_proposal"), Self->NoticeCount);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.accept_blocking_proposal"), Kwargs, Result, PyError);
		Probe.Finish(Self->NoticeCount);

		const TSharedPtr<FJsonObject> Root = bOk ? BpAsObject(Result) : nullptr;
		if (!Root.IsValid())
		{
			// Refused or failed: nothing was written (Python rolls the in-memory replay back exactly).
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("accept of %s refused: %s"), *ProposalId, *PyError);
			PostNotification(FText::Format(LOCTEXT("AcceptRefused", "The proposal was not accepted: {0}"), FText::FromString(PyError)), true, 10.f);
			Self->RequestRefresh();
			return;
		}

		const FString State = BpStr(Root, TEXT("state"));

		// ONE undo step for the whole accept: every touched file's before/after block snapshot.
		TUniquePtr<FTheatreBlockingAcceptChange> Change = MakeUnique<FTheatreBlockingAcceptChange>();
		Change->StagePath = StagePath;
		Change->ShotId = ShotId;
		Change->Label = ProposalId;
		const TArray<TSharedPtr<FJsonValue>>* LayerValues = nullptr;
		if (Root->TryGetArrayField(TEXT("layers"), LayerValues) && LayerValues)
		{
			for (const TSharedPtr<FJsonValue>& LV : *LayerValues)
			{
				const TSharedPtr<FJsonObject> L = BpAsObject(LV);
				if (!L.IsValid())
				{
					continue;
				}
				FLayerSnapshot Snap;
				Snap.Path = BpStr(L, TEXT("path"));
				Snap.Kind = BpStr(L, TEXT("kind"));
				L->TryGetNumberField(TEXT("order"), Snap.Order);
				Snap.BeforeText = BpStr(L, TEXT("before_text"));
				Snap.AfterText = BpStr(L, TEXT("after_text"));
				Snap.BeforeKey = BpStr(L, TEXT("before_key"));
				Snap.AfterKey = BpStr(L, TEXT("after_key"));
				Change->Layers.Add(MoveTemp(Snap));
			}
		}
		Change->Generation = GetShotUndoGeneration(ShotKey(StagePath, ShotId));

		const int32 NumLayers = Change->Layers.Num();
		bool bUndoable = false;
		if (NumLayers > 0)
		{
			// The transaction opens AFTER the write (doc 55 PF6): nothing of the Python write is recorded inside it.
			FScopedTransaction Transaction(FText::Format(LOCTEXT("AcceptTransaction", "Accept choreoGRAPH proposal ({0})"), FText::FromString(ShotId)));
			if (GUndo)
			{
				GUndo->StoreUndo(Self, MoveTemp(Change));
				bUndoable = true;
			}
		}
		if (!bUndoable)
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("accept of %s applied but not undoable (%s)"), *ProposalId,
				NumLayers == 0 ? TEXT("the result carried no layers") : TEXT("no transaction is available"));
		}

		if (State == TEXT("PARTIAL_SAVE"))
		{
			FString Detail;
			const TArray<TSharedPtr<FJsonValue>>* Unsaved = nullptr;
			if (Root->TryGetArrayField(TEXT("unsaved"), Unsaved) && Unsaved)
			{
				for (const TSharedPtr<FJsonValue>& U : *Unsaved)
				{
					const TSharedPtr<FJsonObject> UO = BpAsObject(U);
					Detail += UO.IsValid() ? FString::Printf(TEXT("%s: %s\n"), *BpStr(UO, TEXT("path")), *BpStr(UO, TEXT("error"))) : U->AsString() + TEXT("\n");
				}
			}
			UE_LOG(LogTheatreBlockingProposal, Error, TEXT("accept of %s: PARTIAL_SAVE, not saved:\n%s"), *ProposalId, *Detail);
			PostPartialSave(Detail);
		}
		else
		{
			PostNotification(FText::Format(LOCTEXT("Accepted", "choreoGRAPH proposal accepted ({0} file(s) written). Ctrl+Z undoes it."), FText::AsNumber(NumLayers)), false);
		}
		UE_LOG(LogTheatreBlockingProposal, Log, TEXT("accept of %s: state=%s, %d layer(s), undoable=%s"),
			*ProposalId, *State, NumLayers, bUndoable ? TEXT("True") : TEXT("False"));

		Self->Known.Remove(Self->FindKnownKey(StagePath, ShotId));
		Self->ClearView(TEXT("accepted"));
		TheatreRoute::RefreshProjection(Shot);
	});
}

void UTheatreBlockingProposalService::Reject()
{
	if (bBusy || !View.bValid)
	{
		return;
	}
	bBusy = true;
	OnViewChanged.Broadcast();

	const FString ProposalId = View.ProposalId;
	TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, ProposalId](bool /*bWasDeferred*/)
	{
		UTheatreBlockingProposalService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		struct FDone { UTheatreBlockingProposalService* S; ~FDone() { S->bBusy = false; S->OnViewChanged.Broadcast(); } } Done{ Self };

		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId))
		{
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("proposal_id"), ProposalId);

		check(GUndo == nullptr && !GIsTransacting);
		FProposalProbe Probe(Self, TEXT("reject_blocking_proposal"), Self->NoticeCount);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.reject_blocking_proposal"), Kwargs, Result, PyError);
		Probe.Finish(Self->NoticeCount);

		if (!bOk)
		{
			UE_LOG(LogTheatreBlockingProposal, Warning, TEXT("reject of %s failed: %s"), *ProposalId, *PyError);
			PostNotification(FText::Format(LOCTEXT("RejectFailed", "The proposal was not rejected: {0}"), FText::FromString(PyError)), true, 8.f);
			Self->RequestRefresh();
			return;
		}
		UE_LOG(LogTheatreBlockingProposal, Log, TEXT("reject of %s: discarded, nothing was written"), *ProposalId);
		Self->Known.Remove(Self->FindKnownKey(StagePath, ShotId));
		Self->ClearView(TEXT("rejected"));
		// Reject writes nothing and records no undo step: there is nothing to restore, so no projection refresh either.
	});
}

// ---- instrumentation ----------------------------------------------------------------------------------

void UTheatreBlockingProposalService::BindNoticeCounter(UTheatreShots* Shot)
{
	AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (StageActor == NoticeActor.Get())
	{
		return;
	}
	UnbindNoticeCounter();
	if (StageActor)
	{
		TWeakObjectPtr<UTheatreBlockingProposalService> WeakThis(this);
		NoticeHandle = StageActor->OnPrimChanged.AddLambda([WeakThis](const FString& /*PrimPath*/, bool /*bResync*/)
		{
			if (UTheatreBlockingProposalService* Self = WeakThis.Get())
			{
				++Self->NoticeCount;
			}
		});
		NoticeActor = StageActor;
	}
}

void UTheatreBlockingProposalService::UnbindNoticeCounter()
{
	if (NoticeHandle.IsValid())
	{
		if (AUsdStageActor* Prior = NoticeActor.Get())
		{
			Prior->OnPrimChanged.Remove(NoticeHandle);
		}
		NoticeHandle.Reset();
	}
	NoticeActor.Reset();
}

void UTheatreBlockingProposalService::RecordCall(const TCHAR* Label, double Ms, int32 Notices)
{
	FCallStat& S = Stats.FindOrAdd(Label);
	++S.Count;
	S.TotalMs += Ms;
	S.MaxMs = FMath::Max(S.MaxMs, Ms);
	S.Notices += Notices;
	UE_LOG(LogTheatreBlockingProposal, Verbose, TEXT("cost: %s = %.1f ms, %d stage prim notice(s)"), Label, Ms, Notices);
}

void UTheatreBlockingProposalService::LogProposalSummary(const TCHAR* Outcome)
{
	if (StatsProposalId.IsEmpty())
	{
		return;
	}
	FString Parts;
	for (const TPair<FString, FCallStat>& Pair : Stats)
	{
		Parts += FString::Printf(TEXT(" | %s x%d total %.0f ms max %.0f ms, %d notices"), *Pair.Key, Pair.Value.Count, Pair.Value.TotalMs, Pair.Value.MaxMs, Pair.Value.Notices);
	}
	UE_LOG(LogTheatreBlockingProposal, Log, TEXT("proposal %s %s after %.1f s%s"), *StatsProposalId, Outcome,
		FPlatformTime::Seconds() - StatsFirstSeen, Parts.IsEmpty() ? TEXT(" | no timed calls") : *Parts);
	StatsProposalId.Reset();
	Stats.Reset();
}

#undef LOCTEXT_NAMESPACE
