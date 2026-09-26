// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimEdit.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Systems/TheatreTimeline.h"

#include "CoreGlobals.h"
#include "Editor.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Templates/Function.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimEdit, Log, All);

bool FTheatreGenAnimMarkEdit::IsEmpty() const
{
	return !LocationUE.IsSet() && !HoldSeconds.IsSet() && !TravelSeconds.IsSet() && !bClearTravel
		&& !Gait.IsSet() && !TurnDegrees.IsSet();
}

namespace
{
	// =====================================================================================================
	// Raw snapshot string round-trip.
	//
	// TheatreGenAnim::CallPython (Private/Blocking/TheatreGenAnimDispatch.cpp) auto-parses any JSON-shaped
	// string result into a structured FJsonValue and does not expose the original text once it parses
	// successfully. That is exactly what happens to querylib.get_gen_anim_marks_snapshot's return value:
	// it IS JSON text (doc 55 section 3.1's canonical form, json.dumps(sort_keys=True, separators=(",",":"))),
	// so CallPython's Decoded string parses cleanly and CallPython keeps only the parsed FJsonValue.
	//
	// restore_gen_anim_marks compares two snapshot strings BYTE FOR BYTE on the Python side (current vs.
	// expected_current, both produced by the SAME canonical json.dumps call - doc 55 section 3.1). So
	// whatever this service passes back as snapshot=/expected_current= must be the untouched bytes Python
	// itself produced for an earlier snapshot: reserializing the parsed FJsonValue through UE's own JSON
	// writer would not reliably reproduce Python's key ordering or its (lack of) forward-slash escaping,
	// and any mismatch would make every restore spuriously refuse with "changed since this undo step was
	// recorded" even when nothing changed. This is a real correctness requirement, not a style choice -
	// getting it wrong does not crash, it just makes undo silently never work.
	//
	// So this fetches the raw repr() text directly via the same UTheatreStatics::TheatreExecutePythonCmdJson
	// entry point CallPython itself uses (that method's own header comment: "Callers still need to reverse
	// the repr() escaping themselves"), and reverses Python's repr() escaping with the IDENTICAL algorithm
	// CallPython uses (TheatreGenAnimDispatch.cpp's UnescapePythonStrRepr, copied verbatim below rather than
	// shared, because that function is `static` / file-local in a file outside this file's Phase F
	// ownership - TheatreGenAnimDispatch.{h,cpp} are not in the W-CORE file list for this phase).
	// =====================================================================================================
	bool UnescapePythonStrRepr(const FString& InRepr, FString& OutValue, FString& OutError)
	{
		FString Trimmed = InRepr;
		Trimmed.TrimStartAndEndInline();
		if (Trimmed.Len() < 2)
		{
			OutError = FString::Printf(TEXT("repr text too short to be a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const TCHAR Quote = Trimmed[0];
		if ((Quote != TEXT('\'') && Quote != TEXT('"')) || Trimmed[Trimmed.Len() - 1] != Quote)
		{
			OutError = FString::Printf(TEXT("repr text is not a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const int32 ContentEnd = Trimmed.Len() - 1; // exclusive; Trimmed[ContentEnd] is the closing quote
		OutValue.Reset(Trimmed.Len());

		auto HexDigit = [](TCHAR C) -> int32
		{
			if (C >= TEXT('0') && C <= TEXT('9')) return C - TEXT('0');
			if (C >= TEXT('a') && C <= TEXT('f')) return 10 + (C - TEXT('a'));
			if (C >= TEXT('A') && C <= TEXT('F')) return 10 + (C - TEXT('A'));
			return -1;
		};

		for (int32 i = 1; i < ContentEnd; ++i)
		{
			const TCHAR C = Trimmed[i];
			if (C != TEXT('\\'))
			{
				OutValue.AppendChar(C);
				continue;
			}
			++i;
			if (i >= ContentEnd)
			{
				OutError = FString::Printf(TEXT("repr text ends with a dangling backslash: '%s'"), *InRepr);
				return false;
			}
			const TCHAR Esc = Trimmed[i];
			switch (Esc)
			{
			case TEXT('\\'): OutValue.AppendChar(TEXT('\\')); break;
			case TEXT('\''): OutValue.AppendChar(TEXT('\'')); break;
			case TEXT('"'):  OutValue.AppendChar(TEXT('"'));  break;
			case TEXT('n'):  OutValue.AppendChar(TEXT('\n')); break;
			case TEXT('r'):  OutValue.AppendChar(TEXT('\r')); break;
			case TEXT('t'):  OutValue.AppendChar(TEXT('\t')); break;
			case TEXT('a'):  OutValue.AppendChar(static_cast<TCHAR>(0x07)); break;
			case TEXT('b'):  OutValue.AppendChar(static_cast<TCHAR>(0x08)); break;
			case TEXT('f'):  OutValue.AppendChar(static_cast<TCHAR>(0x0C)); break;
			case TEXT('v'):  OutValue.AppendChar(static_cast<TCHAR>(0x0B)); break;
			case TEXT('0'):  OutValue.AppendChar(static_cast<TCHAR>(0x00)); break;
			case TEXT('x'):
				{
					if (i + 2 >= ContentEnd)
					{
						OutError = FString::Printf(TEXT("truncated \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					const int32 Hi = HexDigit(Trimmed[i + 1]);
					const int32 Lo = HexDigit(Trimmed[i + 2]);
					if (Hi < 0 || Lo < 0)
					{
						OutError = FString::Printf(TEXT("malformed \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					OutValue.AppendChar(static_cast<TCHAR>((Hi << 4) | Lo));
					i += 2;
					break;
				}
			default:
				OutValue.AppendChar(TEXT('\\'));
				OutValue.AppendChar(Esc);
				break;
			}
		}
		return true;
	}

	bool FetchRawSnapshotString(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutSnapshot, FString& OutError)
	{
		OutSnapshot.Reset();
		OutError.Reset();
		check(IsInGameThread());

		FString Wire;
		const bool bSuccess = UTheatreStatics::TheatreExecutePythonCmdJson(Cmd, Kwargs, Wire);
		if (!bSuccess)
		{
			OutError = FString::Printf(TEXT("%s: Python exception: %s"), *Cmd, *Wire);
			return false;
		}
		FString UnescapeError;
		if (!UnescapePythonStrRepr(Wire, OutSnapshot, UnescapeError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Cmd, *UnescapeError);
			return false;
		}
		if (OutSnapshot.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s: handler returned None"), *Cmd);
			return false;
		}
		return true;
	}

	// ---- misc small helpers ---------------------------------------------------------------------------

	UTheatreGenAnimTake* FindTakeInHolder(UTheatreShots* Shot, const FString& TakePath)
	{
		if (!Shot)
		{
			return nullptr;
		}
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			if (Pair.Value && Pair.Value->GetTakePath() == TakePath)
			{
				return Pair.Value;
			}
		}
		return nullptr;
	}

	bool IsWritableState(ETheatreGenAnimTakeState State)
	{
		switch (State)
		{
		case ETheatreGenAnimTakeState::Shadowed:
		case ETheatreGenAnimTakeState::Orphaned:
		case ETheatreGenAnimTakeState::Unreferenced:
		case ETheatreGenAnimTakeState::Unknown:
			return false;
		default:
			return true;
		}
	}

	FString LastPathComponent(const FString& Path)
	{
		FString Head, Tail;
		return Path.Split(TEXT("/"), &Head, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Tail : Path;
	}

	void RefreshIfPossible(UTheatreShots* Shot)
	{
		if (Shot)
		{
			TheatreGenAnim::RefreshProjection(Shot);
		}
	}

	/** Submission-time-only refusal (never queued): the whole editor is on fake time while a bake runs
	 *  (doc 55 section 3.2: "items submitted while locked are refused, not held"). Distinct from the
	 *  GUndo/GIsTransacting deferral below, which DOES queue. */
	bool RefuseIfLocked(UTheatreShots* Shot, const TCHAR* VerbLabel, const FString& LogContext, FTheatreGenAnimEditResult& OutResult)
	{
		FString Why;
		if (!TheatreGenAnim::Edit::IsLocked(&Why))
		{
			return false;
		}
		OutResult.Error = FString::Printf(TEXT("refused: %s"), *Why);
		UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: %s"), VerbLabel, *LogContext, *OutResult.Error);
		RefreshIfPossible(Shot);
		return true;
	}

	// ---- deferral queue (doc 55 section 3.2 "Deferral" / section 6, PF6) ------------------------------
	//
	// Owned in behaviour by UTheatreGenAnimEditService (its Initialize/Deinitialize own the ticker
	// registration's lifetime); the storage itself is a file-local static because every free function in
	// namespace TheatreGenAnim::Edit needs to reach it and there is exactly one process-wide queue, same
	// as the baker's "one bake at a time, process-wide" FFixedStepClock pattern elsewhere in this module.

	TArray<TFunction<void()>>& GetPendingQueue()
	{
		static TArray<TFunction<void()>> Queue;
		return Queue;
	}

	FTSTicker::FDelegateHandle GEditServiceTickerHandle;

	/** GUndo/GIsTransacting/IsLocked all clear: safe for a Python write to run RIGHT NOW. */
	bool IsGateOpen()
	{
		return GUndo == nullptr && !GIsTransacting && !TheatreGenAnim::Edit::IsLocked(nullptr);
	}

	bool DrainPendingQueue(float /*DeltaTime*/)
	{
		// Drain everything currently runnable, not just one item per tick - each queued item is a small,
		// synchronous, already-validated closure (it re-resolves its own Shot/Take by weak pointer and
		// re-checks every refusal condition at run time), so there is no reason to spread N queued edits
		// over N frames once the gate opens.
		while (GetPendingQueue().Num() > 0 && IsGateOpen())
		{
			TFunction<void()> Work = MoveTemp(GetPendingQueue()[0]);
			GetPendingQueue().RemoveAt(0);
			Work();
		}
		return true; // keep ticking for the subsystem's lifetime; Deinitialize removes the ticker itself.
	}

	/** Runs Work(bWasDeferred) synchronously right now if the gate is open and nothing is already ahead
	 *  of it in the FIFO, else appends it (bWasDeferred = true) to run from the core ticker later. FIFO
	 *  ordering is why a non-empty queue always defers even when the gate happens to be open at that
	 *  instant - a later submission must never overtake an earlier one still waiting. */
	void RunOrDefer(TFunction<void(bool /*bWasDeferred*/)> Work)
	{
		if (GetPendingQueue().Num() == 0 && IsGateOpen())
		{
			Work(false);
		}
		else
		{
			GetPendingQueue().Add([Work]() { Work(true); });
		}
	}

	// ---- FTheatreGenAnimSnapshotChange (doc 55 section 3.2 / 6.3) --------------------------------------

	class FTheatreGenAnimSnapshotChange : public FCommandChange
	{
	public:
		FString StagePath;
		FString ShotId;
		FGuid TakeGuid;
		FString TakePath;
		FString Before;
		FString After;
		FString Label;

		virtual void Apply(UObject* /*Object*/) override
		{
			// Redo: restore(After, expected=Before).
			EnqueueRestore(After, Before, TEXT("redo"));
		}

		virtual void Revert(UObject* /*Object*/) override
		{
			// Undo: restore(Before, expected=After).
			EnqueueRestore(Before, After, TEXT("undo"));
		}

		virtual bool HasExpired(UObject* /*Object*/) const override
		{
			UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
			if (!Shot)
			{
				return true;
			}
			FString CurStagePath, CurShotId, Err;
			if (!TheatreGenAnim::GetDispatchContext(Shot, CurStagePath, CurShotId, Err))
			{
				return true;
			}
			if (CurStagePath != StagePath || CurShotId != ShotId)
			{
				return true;
			}
			return !Shot->GenAnimTakes.Contains(TakeGuid);
		}

		virtual FString ToString() const override
		{
			return TEXT("GenAnim snapshot ") + TakePath;
		}

		virtual SIZE_T GetSize() const override
		{
			return StagePath.GetAllocatedSize() + ShotId.GetAllocatedSize() + TakePath.GetAllocatedSize()
				+ Before.GetAllocatedSize() + After.GetAllocatedSize() + Label.GetAllocatedSize();
		}

	private:
		/** Never runs inline: Apply/Revert are called from inside UTransBuffer::Undo/Redo, i.e. while
		 *  GIsTransacting is true (doc 55 F-2) - a Python write here would replay through the USD
		 *  transactor into the wrong edit target. RunOrDefer's own gate (!GIsTransacting) guarantees this
		 *  always takes the queued branch when called from real undo/redo playback. */
		void EnqueueRestore(const FString& Target, const FString& Expected, const TCHAR* Verb) const
		{
			const FString CapturedStagePath = StagePath;
			const FString CapturedShotId = ShotId;
			const FString CapturedTakePath = TakePath;
			const FString CapturedTarget = Target;
			const FString CapturedExpected = Expected;
			const FString VerbStr = Verb;

			// F2 integration: undo/redo pressed DURING a bake is refused and logged (doc 55 section 6.5 /
			// 6.6 step 7), never held. W-CORE's version queued it behind IsGateOpen's IsLocked() term,
			// so the restore ran silently the moment the bake finished and immediately turned the
			// just-baked take STALE. The undo-buffer position still moves (FTransBuffer has already
			// committed to the step); a later redo/undo of this step is then guarded by expected_current
			// like any other out-of-sync step.
			FString LockedWhy;
			if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
			{
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("GenAnim %s refused for %s: %s"), *VerbStr, *CapturedTakePath, *LockedWhy);
				return;
			}

			RunOrDefer([CapturedStagePath, CapturedShotId, CapturedTakePath, CapturedTarget, CapturedExpected, VerbStr](bool /*bWasDeferred*/)
			{
				const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
				Kwargs->SetStringField(TEXT("stage_path"), CapturedStagePath);
				Kwargs->SetStringField(TEXT("shot"), CapturedShotId);
				Kwargs->SetStringField(TEXT("take_path"), CapturedTakePath);
				Kwargs->SetStringField(TEXT("snapshot"), CapturedTarget);
				Kwargs->SetStringField(TEXT("expected_current"), CapturedExpected);

				check(GUndo == nullptr && !GIsTransacting);
				TSharedPtr<FJsonValue> Result;
				FString PyError;
				const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.restore_gen_anim_marks"), Kwargs, Result, PyError);
				if (!bOk)
				{
					UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("GenAnim %s refused for %s: %s"), *VerbStr, *CapturedTakePath, *PyError);
				}
				else
				{
					bool bChanged = false;
					if (Result.IsValid() && Result->Type == EJson::Object)
					{
						Result->AsObject()->TryGetBoolField(TEXT("changed"), bChanged);
					}
					UE_LOG(LogTheatreGenAnimEdit, Log, TEXT("GenAnim %s for %s: restore ... changed=%s"),
						*VerbStr, *CapturedTakePath, bChanged ? TEXT("True") : TEXT("False"));
				}

				// Refresh either way (must-have: refusal paths still RefreshProjection).
				UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
				RefreshIfPossible(Timeline ? Timeline->GetCurrentShot() : nullptr);
			});
		}
	};

	// ---- shared undoable-verb runner (AddMark/SetMark/RemoveMark/ReorderMarks/SetDisplayName) ---------

	void ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots> WeakShot, FString TakePath, FString VerbLabel,
		FString PythonCmd, TSharedRef<FJsonObject> VerbKwargs, FString ResultMarkNameField, FOnTheatreGenAnimEditDone OnDone)
	{
		RunOrDefer([WeakShot, TakePath, VerbLabel, PythonCmd, VerbKwargs, ResultMarkNameField, OnDone](bool bWasDeferred) mutable
		{
			FTheatreGenAnimEditResult Result;
			Result.TakePath = TakePath;
			Result.bDeferred = bWasDeferred;

			UTheatreShots* Shot = WeakShot.Get();
			if (!Shot)
			{
				Result.Error = TEXT("shot unloaded before this edit could run");
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: %s"), *VerbLabel, *TakePath, *Result.Error);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			FString StagePath, ShotId, CtxError;
			if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
			{
				Result.Error = CtxError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: %s"), *VerbLabel, *TakePath, *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			UTheatreGenAnimTake* Take = FindTakeInHolder(Shot, TakePath);
			if (!Take)
			{
				Result.Error = FString::Printf(TEXT("no GenAnimTake at %s on the current shot"), *TakePath);
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s: %s"), *VerbLabel, *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			if (!IsWritableState(Take->GetGenAnimState()))
			{
				Result.Error = FString::Printf(TEXT("%s is not in a writable state (Orphaned/Shadowed/Unreferenced/Unknown)"), *TakePath);
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s: %s"), *VerbLabel, *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			// ---- 1. Before snapshot -------------------------------------------------------------------
			const TSharedRef<FJsonObject> SnapKwargs = MakeShared<FJsonObject>();
			SnapKwargs->SetStringField(TEXT("stage_path"), StagePath);
			SnapKwargs->SetStringField(TEXT("shot"), ShotId);
			SnapKwargs->SetStringField(TEXT("take_path"), TakePath);

			FString Before, SnapError;
			if (!FetchRawSnapshotString(TEXT("querylib.get_gen_anim_marks_snapshot"), SnapKwargs, Before, SnapError))
			{
				Result.Error = SnapError;
				UE_LOG(LogTheatreGenAnimEdit, Error, TEXT("%s %s: before-snapshot failed: %s"), *VerbLabel, *TakePath, *SnapError);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			// ---- 2. ONE dispatch -----------------------------------------------------------------------
			VerbKwargs->SetStringField(TEXT("stage_path"), StagePath);
			VerbKwargs->SetStringField(TEXT("shot"), ShotId);
			VerbKwargs->SetStringField(TEXT("take_path"), TakePath);

			check(GUndo == nullptr && !GIsTransacting); // F-2: never write while a transaction is open
			TSharedPtr<FJsonValue> DispatchResult;
			FString DispatchError;
			if (!TheatreGenAnim::CallPython(PythonCmd, VerbKwargs, DispatchResult, DispatchError))
			{
				Result.Error = DispatchError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: %s"), *VerbLabel, *TakePath, *DispatchError);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}
			if (!ResultMarkNameField.IsEmpty() && DispatchResult.IsValid() && DispatchResult->Type == EJson::Object)
			{
				FString MarkName;
				if (DispatchResult->AsObject()->TryGetStringField(ResultMarkNameField, MarkName))
				{
					Result.MarkName = MarkName;
				}
			}

			// ---- 3. After snapshot ----------------------------------------------------------------------
			FString After;
			if (!FetchRawSnapshotString(TEXT("querylib.get_gen_anim_marks_snapshot"), SnapKwargs, After, SnapError))
			{
				// The edit stands (step 2 already succeeded); just not undoable (doc 55 section 3.2's
				// documented degraded path).
				Result.bOk = true;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: applied but not undoable: %s"), *VerbLabel, *TakePath, *SnapError);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			// ---- 4. Undo step, only if something actually changed (a no-op edit records no step) --------
			if (After != Before)
			{
				UTheatreGenAnimEditService* Service = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimEditService>() : nullptr;
				if (Service)
				{
					FScopedTransaction Transaction(FText::Format(
						NSLOCTEXT("TheatreGenAnimEdit", "GenAnimEditTransaction", "GenAnim: {0} ({1})"),
						FText::FromString(VerbLabel), FText::FromString(LastPathComponent(Take->GetParentPrimPath()))));
					TUniquePtr<FTheatreGenAnimSnapshotChange> Change = MakeUnique<FTheatreGenAnimSnapshotChange>();
					Change->StagePath = StagePath;
					Change->ShotId = ShotId;
					Change->TakeGuid = Take->GetTakeGuid();
					Change->TakePath = TakePath;
					Change->Before = Before;
					Change->After = After;
					Change->Label = VerbLabel;
					GUndo->StoreUndo(Service, MoveTemp(Change));
					Result.bUndoable = true;
				}
				else
				{
					UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("%s %s: applied but not undoable: edit service subsystem unavailable"), *VerbLabel, *TakePath);
				}
			}

			// ---- 5/6. Refresh + done ---------------------------------------------------------------------
			Result.bOk = true;
			RefreshIfPossible(Shot);
			OnDone.ExecuteIfBound(Result);
		});
	}
}

// =========================================================================================================
// UTheatreGenAnimEditService
// =========================================================================================================

void UTheatreGenAnimEditService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	GEditServiceTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&DrainPendingQueue));
}

void UTheatreGenAnimEditService::Deinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(GEditServiceTickerHandle);
	GEditServiceTickerHandle.Reset();
	// Shutdown: drop anything still pending rather than run a Python write during module/editor teardown.
	GetPendingQueue().Empty();
	Super::Deinitialize();
}

// =========================================================================================================
// TheatreGenAnim::Edit free functions
// =========================================================================================================

namespace TheatreGenAnim::Edit
{
	bool IsLocked(FString* OutWhy)
	{
		check(IsInGameThread());
		if (GEditor)
		{
			if (UTheatreGenAnimBaker* Baker = GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>())
			{
				if (Baker->IsBaking())
				{
					if (OutWhy)
					{
						*OutWhy = FString::Printf(TEXT("a bake of %s is running - the whole editor is on fake time"), *Baker->GetActiveTakePath());
					}
					return true;
				}
			}
		}
		return false;
	}

	int32 NumPending()
	{
		check(IsInGameThread());
		return GetPendingQueue().Num();
	}

	void CreateTake(UTheatreShots* Shot, const FString& CharacterPrimPath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("CreateTake %s: %s"), *CharacterPrimPath, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("CreateTake"), CharacterPrimPath, PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		TWeakObjectPtr<UTheatreShots> WeakShot(Shot);
		RunOrDefer([WeakShot, CharacterPrimPath, DisplayName, OnDone](bool bWasDeferred)
		{
			FTheatreGenAnimEditResult Result;
			Result.bDeferred = bWasDeferred;

			UTheatreShots* Shot = WeakShot.Get();
			if (!Shot)
			{
				Result.Error = TEXT("shot unloaded before CreateTake could run");
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("CreateTake %s: %s"), *CharacterPrimPath, *Result.Error);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			FString StagePath, ShotId, CtxError;
			if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
			{
				Result.Error = CtxError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("CreateTake %s: %s"), *CharacterPrimPath, *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
			if (!Plugin)
			{
				Result.Error = TEXT("could not find the Theatre plugin via IPluginManager");
				UE_LOG(LogTheatreGenAnimEdit, Error, TEXT("CreateTake: %s"), *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}
			const FString KitManny = FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetContentDir(), TEXT("BlockoutKit"), TEXT("characters"), TEXT("manny")));
			if (!FPaths::DirectoryExists(KitManny))
			{
				Result.Error = FString::Printf(TEXT("kit Manny directory not found at %s"), *KitManny);
				UE_LOG(LogTheatreGenAnimEdit, Error, TEXT("CreateTake: %s"), *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			Kwargs->SetStringField(TEXT("shot"), ShotId);
			Kwargs->SetStringField(TEXT("character_prim_path"), CharacterPrimPath);
			if (!DisplayName.IsEmpty())
			{
				Kwargs->SetStringField(TEXT("display_name"), DisplayName);
			}
			Kwargs->SetStringField(TEXT("kit_source_dir"), KitManny);

			check(GUndo == nullptr && !GIsTransacting);
			TSharedPtr<FJsonValue> DispatchResult;
			FString DispatchError;
			if (!TheatreGenAnim::CallPython(TEXT("animlib.create_gen_anim_take"), Kwargs, DispatchResult, DispatchError))
			{
				Result.Error = DispatchError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("CreateTake %s: %s"), *CharacterPrimPath, *DispatchError);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}
			if (DispatchResult.IsValid() && DispatchResult->Type == EJson::Object)
			{
				FString NewTakePath;
				if (DispatchResult->AsObject()->TryGetStringField(TEXT("take_path"), NewTakePath))
				{
					Result.TakePath = NewTakePath;
				}
			}

			// Not undoable (PF6): the in-memory edits arc CreateTake authors runs outside any transaction (F-1).
			Result.bOk = true;
			RefreshIfPossible(Shot);
			OnDone.ExecuteIfBound(Result);
		});
	}

	void DeleteTake(UTheatreShots* Shot, const FString& TakePath, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("DeleteTake %s: %s"), *TakePath, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("DeleteTake"), TakePath, PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		TWeakObjectPtr<UTheatreShots> WeakShot(Shot);
		RunOrDefer([WeakShot, TakePath, OnDone](bool bWasDeferred)
		{
			FTheatreGenAnimEditResult Result;
			Result.TakePath = TakePath;
			Result.bDeferred = bWasDeferred;

			UTheatreShots* Shot = WeakShot.Get();
			if (!Shot)
			{
				Result.Error = TEXT("shot unloaded before DeleteTake could run");
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("DeleteTake %s: %s"), *TakePath, *Result.Error);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			FString StagePath, ShotId, CtxError;
			if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
			{
				Result.Error = CtxError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("DeleteTake %s: %s"), *TakePath, *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			if (!FindTakeInHolder(Shot, TakePath))
			{
				Result.Error = FString::Printf(TEXT("no GenAnimTake at %s on the current shot"), *TakePath);
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("DeleteTake: %s"), *Result.Error);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			Kwargs->SetStringField(TEXT("shot"), ShotId);
			Kwargs->SetStringField(TEXT("take_path"), TakePath);

			check(GUndo == nullptr && !GIsTransacting);
			TSharedPtr<FJsonValue> DispatchResult;
			FString DispatchError;
			if (!TheatreGenAnim::CallPython(TEXT("animlib.delete_gen_anim_take"), Kwargs, DispatchResult, DispatchError))
			{
				Result.Error = DispatchError;
				UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("DeleteTake %s: %s"), *TakePath, *DispatchError);
				RefreshIfPossible(Shot);
				OnDone.ExecuteIfBound(Result);
				return;
			}

			// Not undoable (PF6).
			Result.bOk = true;
			RefreshIfPossible(Shot);
			OnDone.ExecuteIfBound(Result);
		});
	}

	void AddMark(UTheatreShots* Shot, const FString& TakePath, const FVector& LocationUE, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("AddMark %s: %s"), *TakePath, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("AddMark"), TakePath, PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		TArray<TSharedPtr<FJsonValue>> Location;
		Location.Add(MakeShared<FJsonValueNumber>(LocationUE.X));
		Location.Add(MakeShared<FJsonValueNumber>(LocationUE.Y));
		Location.Add(MakeShared<FJsonValueNumber>(LocationUE.Z));
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetArrayField(TEXT("location"), Location);

		ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots>(Shot), TakePath, TEXT("Add mark"),
			TEXT("animlib.add_gen_anim_mark"), Kwargs, TEXT("mark_name"), OnDone);
	}

	void SetMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, const FTheatreGenAnimMarkEdit& Edit, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		PreResult.MarkName = MarkName;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("SetMark %s %s: %s"), *TakePath, *MarkName, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (Edit.IsEmpty())
		{
			PreResult.Error = TEXT("nothing to change - every field is unset");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("SetMark %s %s: %s"), *TakePath, *MarkName, *PreResult.Error);
			RefreshIfPossible(Shot);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("SetMark"), FString::Printf(TEXT("%s %s"), *TakePath, *MarkName), PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("mark_name"), MarkName);
		if (Edit.LocationUE.IsSet())
		{
			TArray<TSharedPtr<FJsonValue>> Location;
			Location.Add(MakeShared<FJsonValueNumber>(Edit.LocationUE->X));
			Location.Add(MakeShared<FJsonValueNumber>(Edit.LocationUE->Y));
			Location.Add(MakeShared<FJsonValueNumber>(Edit.LocationUE->Z));
			Kwargs->SetArrayField(TEXT("location"), Location);
		}
		if (Edit.HoldSeconds.IsSet())
		{
			Kwargs->SetNumberField(TEXT("hold_seconds"), Edit.HoldSeconds.GetValue());
		}
		if (Edit.TravelSeconds.IsSet())
		{
			Kwargs->SetNumberField(TEXT("travel_seconds"), Edit.TravelSeconds.GetValue());
		}
		if (Edit.bClearTravel)
		{
			Kwargs->SetBoolField(TEXT("clear_travel"), true);
		}
		if (Edit.Gait.IsSet())
		{
			Kwargs->SetStringField(TEXT("gait"), Edit.Gait.GetValue());
		}
		if (Edit.TurnDegrees.IsSet())
		{
			Kwargs->SetNumberField(TEXT("turn_degrees"), Edit.TurnDegrees.GetValue());
		}

		ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots>(Shot), TakePath, TEXT("Set mark"),
			TEXT("animlib.set_gen_anim_mark"), Kwargs, FString(), OnDone);
	}

	void RemoveMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		PreResult.MarkName = MarkName;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("RemoveMark %s %s: %s"), *TakePath, *MarkName, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("RemoveMark"), FString::Printf(TEXT("%s %s"), *TakePath, *MarkName), PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("mark_name"), MarkName);

		ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots>(Shot), TakePath, TEXT("Remove mark"),
			TEXT("animlib.remove_gen_anim_mark"), Kwargs, FString(), OnDone);
	}

	void ReorderMarks(UTheatreShots* Shot, const FString& TakePath, const TArray<FString>& NewOrder, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("ReorderMarks %s: %s"), *TakePath, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("ReorderMarks"), TakePath, PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		TArray<TSharedPtr<FJsonValue>> OrderValues;
		OrderValues.Reserve(NewOrder.Num());
		for (const FString& Name : NewOrder)
		{
			OrderValues.Add(MakeShared<FJsonValueString>(Name));
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetArrayField(TEXT("mark_order"), OrderValues);

		ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots>(Shot), TakePath, TEXT("Reorder marks"),
			TEXT("animlib.reorder_gen_anim_marks"), Kwargs, FString(), OnDone);
	}

	void SetDisplayName(UTheatreShots* Shot, const FString& TakePath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone)
	{
		check(IsInGameThread());
		FTheatreGenAnimEditResult PreResult;
		PreResult.TakePath = TakePath;
		if (!Shot)
		{
			PreResult.Error = TEXT("no shot");
			UE_LOG(LogTheatreGenAnimEdit, Warning, TEXT("SetDisplayName %s: %s"), *TakePath, *PreResult.Error);
			OnDone.ExecuteIfBound(PreResult);
			return;
		}
		if (RefuseIfLocked(Shot, TEXT("SetDisplayName"), TakePath, PreResult))
		{
			OnDone.ExecuteIfBound(PreResult);
			return;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("display_name"), DisplayName);

		ExecuteUndoableVerb(TWeakObjectPtr<UTheatreShots>(Shot), TakePath, TEXT("Rename take"),
			TEXT("animlib.set_gen_anim_take_info"), Kwargs, FString(), OnDone);
	}
}
