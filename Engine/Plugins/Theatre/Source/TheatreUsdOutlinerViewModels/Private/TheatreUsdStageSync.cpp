// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreUsdStageSync.h"

#include "TheatreTagPalette.h"
#include "TheatreSceneCamera.h"

#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"
#include "TheatreVmPrimSource.h"
#include "TheatreVmReconciler.h"
#include "TheatreVmTypes.h"

#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "UsdWrappers/UsdStage.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <atomic>

DEFINE_LOG_CATEGORY(LogTheatreVm);

// =====================================================================================
// MEASUREMENT ONLY — notice-shape probe (off by default, no behavioural change).
//
// Answers "is the resync really at / , and how much does each notice batch carry?" for the
// stage-recompose cost investigation. This module already owns the plugin's sole FUsdListener
// (BindListener below), so the probe is free and plugin-local — no engine edit.
//
// Deliberate limits, per this module's ADR-05 (CollectObjectsChanged runs on ANY thread —
// a TBB notice worker):
//   * NO USD reads and NO store access from the collector. Only the notice's own plain data
//     is touched: path strings, the FPrimChangeFlags bitfield and FSdfChangeListEntry::
//     SubLayerChanges (USDListener.h:79-86 — all FString/bool, no pxr objects).
//   * FFieldChange::OldValue/NewValue (UE::FVtValue) are NOT touched — stringifying a
//     VtValue is a pxr call and has no business on a notice worker.
//   * NO locks are added. UE_LOG is thread-safe; the sequence counter is a relaxed atomic.
//   * NO prim counts here. A real per-resync-path prim count is a stage traversal, i.e.
//     exactly the USD read ADR-05 forbids off the game thread. The game-thread drain
//     (ApplyPending) logs the reconciler's own materialised node counts instead — see the
//     probe there.
// =====================================================================================
static TAutoConsoleVariable<int32> CVarTheatreRecomposeLogNotices(
	TEXT("Theatre.Recompose.LogNotices"),
	0,
	TEXT("Measurement only — off by default.\n")
	TEXT("1 = log every USD notice batch seen by Theatre's listener (resync/info entry counts,\n")
	TEXT("    an explicit root-resync boolean, sublayer add/remove identifiers) plus a\n")
	TEXT("    game-thread drain summary, under LogTheatreVm at Log verbosity.\n")
	TEXT("2 = additionally log the per-path change flags for the first paths of each batch."),
	ECVF_Default);

/** Max paths printed per list before truncating. The root-resync boolean is printed separately. */
static constexpr int32 GTheatreRecomposeMaxLoggedPaths = 16;

/** Monotonic batch id shared by the collector and drain probes so log lines can be ordered. */
static uint64 TheatreRecomposeNextNoticeSeq()
{
	static std::atomic<uint64> Counter{0};
	return Counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

namespace TheatreVmSyncImpl
{
	/** The colour-tag attribute (ADR 65); its notices map to ENodeField::TagColor. */
	static const TCHAR* const TagColorAttrName = FTheatreTagPalette::GetAttributeName();

	/**
	 * Strip embedded variant selections: "/root/child{set=sel}/leaf" → "/root/child/leaf".
	 * Rename old-paths can arrive with selections embedded (USDTransactor.cpp:350-353
	 * finding, de-risk §2.3) and Epic strips them everywhere it consumes paths.
	 */
	static FString StripVariantSelections(const FString& InPath)
	{
		if (!InPath.Contains(TEXT("{")))
		{
			return InPath;
		}

		FString Out;
		Out.Reserve(InPath.Len());
		bool bInSelection = false;
		for (const TCHAR Ch : InPath)
		{
			if (Ch == TCHAR('{'))
			{
				bInSelection = true;
			}
			else if (Ch == TCHAR('}'))
			{
				bInSelection = false;
			}
			else if (!bInSelection)
			{
				Out.AppendChar(Ch);
			}
		}
		return Out;
	}

	/** "/foo/bar.visibility" → ("/foo/bar", "visibility"); prim paths → (path, ""). */
	static void SplitPropertyPath(const FString& InPath, FString& OutPrimPath, FString& OutPropertyName)
	{
		int32 DotIndex = INDEX_NONE;
		if (InPath.FindLastChar(TCHAR('.'), DotIndex))
		{
			OutPrimPath = InPath.Left(DotIndex);
			OutPropertyName = InPath.Mid(DotIndex + 1);
		}
		else
		{
			OutPrimPath = InPath;
			OutPropertyName.Reset();
		}
	}

	/** Collect bDidRename + OldPath hints from a path's change entries (strip + dedupe). */
	static void CollectRenameHints(
		const TArray<UsdUtils::FSdfChangeListEntry>& Entries, const FString& NewPath, FPendingChanges& Delta)
	{
		for (const UsdUtils::FSdfChangeListEntry& Entry : Entries)
		{
			if (Entry.Flags.bDidRename && !Entry.OldPath.IsEmpty())
			{
				FString OldPath = StripVariantSelections(Entry.OldPath);

				// Every resync key is passed here as NewPath, so a rename entry whose old
				// path equals the (stripped) new path would enqueue a degenerate old→old
				// hint — skip it (case-sensitive compare per ADR-04).
				if (OldPath.Equals(NewPath, ESearchCase::CaseSensitive))
				{
					continue;
				}

				// One rename can produce multiple entries per prim (multiple specs on one
				// layer — USDTransactor.cpp:367-372 finding); AddRenameHintUnique dedupes them.
				FPendingChanges::AddRenameHintUnique(Delta.RenameHints, MoveTemp(OldPath), FString(NewPath));
			}
		}
	}

	// --- MEASUREMENT ONLY (Theatre.Recompose.LogNotices) -----------------------------------

	/** Compact "A|B|C" of the set FPrimChangeFlags bits. Plain bitfield reads — no pxr, no locks. */
	static FString PrimChangeFlagsToString(const UsdUtils::FPrimChangeFlags& F)
	{
		TArray<const TCHAR*, TInlineAllocator<8>> Set;
		auto Add = [&Set](bool bBit, const TCHAR* Name)
		{
			if (bBit)
			{
				Set.Add(Name);
			}
		};

		Add(F.bDidChangeIdentifier, TEXT("ChangeIdentifier"));
		Add(F.bDidChangeResolvedPath, TEXT("ChangeResolvedPath"));
		Add(F.bDidReplaceContent, TEXT("ReplaceContent"));
		Add(F.bDidReloadContent, TEXT("ReloadContent"));
		Add(F.bDidReorderChildren, TEXT("ReorderChildren"));
		Add(F.bDidReorderProperties, TEXT("ReorderProperties"));
		Add(F.bDidRename, TEXT("Rename"));
		Add(F.bDidChangePrimVariantSets, TEXT("ChangeVariantSets"));
		Add(F.bDidChangePrimInheritPaths, TEXT("ChangeInherits"));
		Add(F.bDidChangePrimSpecializes, TEXT("ChangeSpecializes"));
		Add(F.bDidChangePrimReferences, TEXT("ChangeReferences"));
		Add(F.bDidChangeAttributeTimeSamples, TEXT("ChangeTimeSamples"));
		Add(F.bDidChangeAttributeConnection, TEXT("ChangeConnection"));
		Add(F.bDidChangeRelationshipTargets, TEXT("ChangeRelTargets"));
		Add(F.bDidAddTarget, TEXT("AddTarget"));
		Add(F.bDidRemoveTarget, TEXT("RemoveTarget"));
		Add(F.bDidAddInertPrim, TEXT("AddInertPrim"));
		Add(F.bDidAddNonInertPrim, TEXT("AddNonInertPrim"));
		Add(F.bDidRemoveInertPrim, TEXT("RemoveInertPrim"));
		Add(F.bDidRemoveNonInertPrim, TEXT("RemoveNonInertPrim"));
		Add(F.bDidAddPropertyWithOnlyRequiredFields, TEXT("AddPropertyRequiredFields"));
		Add(F.bDidAddProperty, TEXT("AddProperty"));
		Add(F.bDidRemovePropertyWithOnlyRequiredFields, TEXT("RemovePropertyRequiredFields"));
		Add(F.bDidRemoveProperty, TEXT("RemoveProperty"));

		return Set.IsEmpty() ? FString(TEXT("<none>")) : FString::Join(Set, TEXT("|"));
	}

	static const TCHAR* SubLayerChangeTypeToString(UsdUtils::ESubLayerChangeType Type)
	{
		switch (Type)
		{
			case UsdUtils::SubLayerAdded: return TEXT("ADDED");
			case UsdUtils::SubLayerRemoved: return TEXT("REMOVED");
			case UsdUtils::SubLayerOffset: return TEXT("OFFSET");
			default: return TEXT("<unknown>");
		}
	}

	/**
	 * Log the shape of one notice batch. ANY THREAD — reads only the notice's plain data
	 * (path strings, flag bits, sublayer identifiers). No USD reads, no store access, no
	 * locks; see the header comment on CVarTheatreRecomposeLogNotices.
	 *
	 * The root-resync boolean and all totals are computed over the FULL maps BEFORE the
	 * path list is truncated, so the kill-shot answer ("is the resync at /?") can never be
	 * lost to truncation.
	 */
	static void LogNoticeBatchShape(
		int32 Verbosity,
		uint64 Seq,
		const UsdUtils::FObjectChangesByPath& InInfoChanges,
		const UsdUtils::FObjectChangesByPath& InResyncChanges)
	{
		const double Timestamp = FPlatformTime::Seconds();

		bool bRootResync = false;
		int32 ResyncEntryCount = 0;
		int32 SubLayerChangeCount = 0;
		for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : InResyncChanges)
		{
			// Compare against the RAW key as well as the variant-stripped form the collector
			// uses, and treat the empty key as pseudo-root: USDListener.cpp uses an empty path
			// as the "layer added/removed" convention, which the collector already folds into
			// bStageLevelReset.
			const FString Stripped = StripVariantSelections(Pair.Key);
			if (Pair.Key.IsEmpty() || Pair.Key == TEXT("/") || Stripped.IsEmpty() || Stripped == TEXT("/"))
			{
				bRootResync = true;
			}
			ResyncEntryCount += Pair.Value.Num();
			for (const UsdUtils::FSdfChangeListEntry& Entry : Pair.Value)
			{
				SubLayerChangeCount += Entry.SubLayerChanges.Num();
			}
		}

		int32 InfoEntryCount = 0;
		for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : InInfoChanges)
		{
			InfoEntryCount += Pair.Value.Num();
		}

		UE_LOG(LogTheatreVm, Log,
			TEXT("[notice seq=%llu t=%.6f thread=%s] resyncPaths=%d (entries=%d) infoPaths=%d (entries=%d) ")
			TEXT("ROOT_RESYNC=%s subLayerChanges=%d"),
			Seq, Timestamp, IsInGameThread() ? TEXT("game") : TEXT("worker"),
			InResyncChanges.Num(), ResyncEntryCount, InInfoChanges.Num(), InfoEntryCount,
			bRootResync ? TEXT("YES") : TEXT("no"), SubLayerChangeCount);

		// Sublayer add/remove is the direct evidence for "root-layer-stack mutation": log every
		// one of these unconditionally, they are few and they are the point.
		for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : InResyncChanges)
		{
			for (const UsdUtils::FSdfChangeListEntry& Entry : Pair.Value)
			{
				for (const TPair<FString, UsdUtils::ESubLayerChangeType>& SubLayerChange : Entry.SubLayerChanges)
				{
					UE_LOG(LogTheatreVm, Log, TEXT("[notice seq=%llu]   sublayer %s on \"%s\": \"%s\""),
						Seq, SubLayerChangeTypeToString(SubLayerChange.Value), *Pair.Key, *SubLayerChange.Key);
				}
			}
		}

		auto LogPathList = [Verbosity, Seq](
			const TCHAR* Kind, const UsdUtils::FObjectChangesByPath& Changes)
		{
			int32 Logged = 0;
			for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : Changes)
			{
				if (Logged >= GTheatreRecomposeMaxLoggedPaths)
				{
					UE_LOG(LogTheatreVm, Log, TEXT("[notice seq=%llu]   %s ... %d more path(s) not shown"),
						Seq, Kind, Changes.Num() - Logged);
					break;
				}

				if (Verbosity >= 2)
				{
					FString Flags;
					for (const UsdUtils::FSdfChangeListEntry& Entry : Pair.Value)
					{
						if (!Flags.IsEmpty())
						{
							Flags += TEXT(" , ");
						}
						Flags += PrimChangeFlagsToString(Entry.Flags);
					}
					UE_LOG(LogTheatreVm, Log, TEXT("[notice seq=%llu]   %s[%d]=\"%s\" entries=%d flags=%s"),
						Seq, Kind, Logged, *Pair.Key, Pair.Value.Num(), *Flags);
				}
				else
				{
					UE_LOG(LogTheatreVm, Log, TEXT("[notice seq=%llu]   %s[%d]=\"%s\" entries=%d"),
						Seq, Kind, Logged, *Pair.Key, Pair.Value.Num());
				}

				++Logged;
			}
		};

		LogPathList(TEXT("resync"), InResyncChanges);
		LogPathList(TEXT("info"), InInfoChanges);
	}

	static const TCHAR* AttachStateToString(ETheatreVmAttachState State)
	{
		switch (State)
		{
			case ETheatreVmAttachState::Detached: return TEXT("Detached");
			case ETheatreVmAttachState::Attaching: return TEXT("Attaching");
			case ETheatreVmAttachState::Live: return TEXT("Live");
			default: return TEXT("<unknown>");
		}
	}
}	 // namespace TheatreVmSyncImpl

// =====================================================================================
// FTheatreUsdStageSync — lifecycle
// =====================================================================================

FTheatreUsdStageSync::FTheatreUsdStageSync() = default;

FTheatreUsdStageSync::~FTheatreUsdStageSync()
{
	// The module tears us down explicitly on the game thread (Teardown, from ShutdownModule)
	// BEFORE dropping its store reference, precisely because the weak-pin lambda discipline
	// makes the destructor's thread unpredictable: a TBB notice callback's TSharedPtr pin
	// keeps the store (and this object) alive until the handler returns, and when that pin
	// is the LAST reference this destructor runs on the TBB worker. In that (already-torn-
	// down) case there is no game-thread-only work left to do here.
	if (!bTornDown.load(std::memory_order_acquire))
	{
		// Not torn down: destruction is only legal on the game thread (a store that never
		// went through the module singleton / teardown-less test code).
		check(IsInGameThread());
		TeardownInternal();
	}
}

void FTheatreUsdStageSync::Install(const TSharedRef<FTheatreUsdStageVm>& Store)
{
	check(IsInGameThread());
	checkf(!Store->Sync, TEXT("FTheatreUsdStageSync::Install called twice on the same store"));

	Store->Sync = MakeUnique<FTheatreUsdStageSync>();
	Store->Sync->Initialize(Store);
}

void FTheatreUsdStageSync::Teardown(const TSharedRef<FTheatreUsdStageVm>& Store)
{
	check(IsInGameThread());

	if (Store->Sync.IsValid())
	{
		Store->Sync->TeardownInternal();
	}
}

#if WITH_DEV_AUTOMATION_TESTS
FTheatreUsdStageSync* FTheatreUsdStageSync::InstallForTest(const TSharedRef<FTheatreUsdStageVm>& Store)
{
	check(IsInGameThread());
	checkf(!Store->Sync, TEXT("FTheatreUsdStageSync::InstallForTest called twice on the same store"));

	Store->Sync = MakeUnique<FTheatreUsdStageSync>();
	// Deliberately NO Initialize(): no OnActorLoaded, no pre-tick drain, no USD listener.
	// Tests drive ApplyResolved()/Drain() synchronously with a synthetic prim source.
	Store->Sync->WeakOwner = Store;
	return Store->Sync.Get();
}
#endif	  // WITH_DEV_AUTOMATION_TESTS

void FTheatreUsdStageSync::TeardownInternal()
{
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed))
	{
		return;
	}

	AUsdStageActor::OnActorLoaded.Remove(OnActorLoadedHandle);
	OnActorLoadedHandle.Reset();

	if (PreTickHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPreTick().Remove(PreTickHandle);
	}
	PreTickHandle.Reset();

	UnbindActorDelegates();

	// Destroying the listener revokes the TfNotice registration — no NEW collector fires
	// begin after this. A broadcast already in flight on a TBB worker pinned the owner store
	// weakly and only touches the collector lock/flags, which stay valid for the lifetime of
	// this object regardless of teardown.
	OnObjectsChangedHandle.Reset();
	Listener.Reset();

	// Clear stage tracking and reads: a consumer holding the store TSharedRef past
	// ShutdownModule must see an empty, inert store — not a stale tree over a still-live
	// actor with the echo/drain path gone (silent divergence). The op internals also
	// early-out on bTornDown/non-Live, so nothing can author through the cleared state.
	StageActorPtr.Reset();
	AttachedStage = UE::FUsdStageWeak();
	bHasAttachedStage = false;
	Tree.Reset();
	Selection.Empty();

	AttachState.store(ETheatreVmAttachState::Detached);

	// Release-publish so an off-thread final release (see the destructor) observes the
	// completed teardown.
	bTornDown.store(true, std::memory_order_release);
}

void FTheatreUsdStageSync::Initialize(const TSharedRef<FTheatreUsdStageVm>& InOwner)
{
	check(IsInGameThread());

	WeakOwner = InOwner;
	Listener = MakeUnique<FUsdListener>();	  // unregistered until a stage attaches

	// All delegate lambdas pin the owner store weakly (the TheatreOutliner.cpp:259-295
	// weak-capture discipline, kept per ADR-05): a racing/late fire no-ops on Pin() failure,
	// and a successful pin keeps the store — and therefore this sync object — alive for the
	// duration of the callback.
	TWeakPtr<FTheatreUsdStageVm> LocalWeakOwner = WeakOwner;

	// The store, not any panel, tracks the stage actor (ADR-06 §A). OnActorLoaded is a
	// static event broadcast on the game thread.
	OnActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddLambda(
		[LocalWeakOwner](AUsdStageActor* InActor)
		{
			if (TSharedPtr<FTheatreUsdStageVm> Owner = LocalWeakOwner.Pin())
			{
				Owner->Sync->HandleActorLoaded(InActor);
			}
		});

	// Exactly one game-thread pre-tick drain (ADR-05) — same hook Epic and Theatre use
	// today (SUSDStage.cpp:383, TheatreOutliner.cpp:209).
	if (FSlateApplication::IsInitialized())
	{
		PreTickHandle = FSlateApplication::Get().OnPreTick().AddLambda(
			[LocalWeakOwner](float /*DeltaTime*/)
			{
				if (TSharedPtr<FTheatreUsdStageVm> Owner = LocalWeakOwner.Pin())
				{
					Owner->Sync->Drain();
				}
			});
	}
	else
	{
		UE_LOG(LogTheatreVm, Warning,
			TEXT("Slate is not initialized — VM store drain not registered (commandlet run?). "
				 "The store will stay Detached."));
	}

	// Attach to an already-loaded stage actor, if any — the same resolution today's panel
	// does at construct (TheatreOutliner.cpp:142-145), but owned by the store now.
	if (IUsdStageModule* UsdStageModule = FModuleManager::Get().LoadModulePtr<IUsdStageModule>(TEXT("UsdStage")))
	{
		if (UWorld* World = IUsdClassesModule::GetCurrentWorld())
		{
			if (AUsdStageActor* ExistingActor = UsdStageModule->FindUsdStageActor(World))
			{
				HandleActorLoaded(ExistingActor);
			}
		}
	}

	// RISK-4 (step-4 atomic inventory, 2026-07-22): theatre_py has define_prim/delete_prim/
	// duplicate_prim but NO rename_prim, so RequestRename ships disabled — every call fails
	// fast with bOk=false. Missing atomics are a scoped python-engineer ticket, never
	// improvised C++ USD authoring (ADR-07).
	UE_LOG(LogTheatreVm, Warning,
		TEXT("Theatre VM: RequestRename is disabled — no 'rename_prim' atomic exists in theatre_py (RISK-4); "
			 "calls fail fast with bOk=false"));

	UE_LOG(LogTheatreVm, Log, TEXT("VM store sync initialized (state=%s)"),
		TheatreVmSyncImpl::AttachStateToString(AttachState.load()));
}

void FTheatreUsdStageSync::HandleActorLoaded(AUsdStageActor* InActor)
{
	check(IsInGameThread());

	if (StageActorPtr.Get() == InActor)
	{
		return;
	}

	UnbindActorDelegates();
	StageActorPtr = InActor;
	BindActorDelegates(InActor);

	UE_LOG(LogTheatreVm, Log, TEXT("Stage actor %s — flagging stage-level reset"),
		InActor ? *InActor->GetName() : TEXT("<null>"));
	FlagStageDirty(TEXT("actor loaded/changed"));
}

void FTheatreUsdStageSync::BindActorDelegates(AUsdStageActor* InActor)
{
	check(IsInGameThread());

	if (!InActor)
	{
		return;
	}

	TWeakPtr<FTheatreUsdStageVm> LocalWeakOwner = WeakOwner;

	// Lifecycle delegates may fire off the game thread (see the TBB comment block at
	// TheatreOutliner.cpp:259-266) — they only set flags under the collector lock (ADR-05).
	OnStageChangedHandle = InActor->OnStageChanged.AddLambda(
		[LocalWeakOwner]()
		{
			if (TSharedPtr<FTheatreUsdStageVm> Owner = LocalWeakOwner.Pin())
			{
				Owner->Sync->FlagStageDirty(TEXT("OnStageChanged"));
			}
		});

	OnActorDestroyedHandle = InActor->OnActorDestroyed.AddLambda(
		[LocalWeakOwner]()
		{
			// Do not touch StageActorPtr here (off-thread hazard): the drain re-resolves the
			// TWeakObjectPtr, which reads null once the actor is destroyed.
			if (TSharedPtr<FTheatreUsdStageVm> Owner = LocalWeakOwner.Pin())
			{
				Owner->Sync->FlagStageDirty(TEXT("OnActorDestroyed"));
			}
		});
}

void FTheatreUsdStageSync::UnbindActorDelegates()
{
	check(IsInGameThread());

	if (AUsdStageActor* Actor = StageActorPtr.Get())
	{
		Actor->OnStageChanged.Remove(OnStageChangedHandle);
		Actor->OnActorDestroyed.Remove(OnActorDestroyedHandle);
	}
	OnStageChangedHandle.Reset();
	OnActorDestroyedHandle.Reset();
}

void FTheatreUsdStageSync::BindListener(const UE::FUsdStage& Stage)
{
	check(IsInGameThread());

	// Recreate rather than re-Register(). FUsdListener::Register DOES exist and revokes the
	// previous TfNotice registration (FUsdListenerImpl::Register), so it would handle
	// stage→stage moves — but on DETACH there is no valid stage to pass it, and Register()
	// with a null stage creates a stage-AGNOSTIC TfNotice listener (notices from every live
	// stage), not a dormant one. Recreating yields a genuinely unregistered listener in both
	// cases. Own instance, never the actor's — the actor Block()s its own listener during
	// write-backs and we'd inherit its blackout windows (ADR-02, USDListener.cpp:739-742
	// finding).
	OnObjectsChangedHandle.Reset();
	Listener = Stage ? MakeUnique<FUsdListener>(Stage) : MakeUnique<FUsdListener>();

	if (Stage)
	{
		TWeakPtr<FTheatreUsdStageVm> LocalWeakOwner = WeakOwner;
		OnObjectsChangedHandle = Listener->GetOnObjectsChanged().AddLambda(
			[LocalWeakOwner](
				const UsdUtils::FObjectChangesByPath& InInfoChanges,
				const UsdUtils::FObjectChangesByPath& InResyncChanges)
			{
				if (TSharedPtr<FTheatreUsdStageVm> Owner = LocalWeakOwner.Pin())
				{
					Owner->Sync->CollectObjectsChanged(InInfoChanges, InResyncChanges);
				}
			});
	}
}

// =====================================================================================
// Collector — any thread (ADR-05: no USD reads, no store access; convert + append)
// =====================================================================================

void FTheatreUsdStageSync::CollectObjectsChanged(
	const UsdUtils::FObjectChangesByPath& InInfoChanges, const UsdUtils::FObjectChangesByPath& InResyncChanges)
{
	using namespace TheatreVmSyncImpl;

	// MEASUREMENT ONLY, off by default. Runs before collection so the log reflects the notice
	// as it arrived, not the collector's already-normalised view. Any thread — plain-data reads
	// only (ADR-05: no USD reads, no store access, no locks).
	if (const int32 NoticeLogVerbosity = CVarTheatreRecomposeLogNotices.GetValueOnAnyThread())
	{
		LogNoticeBatchShape(NoticeLogVerbosity, TheatreRecomposeNextNoticeSeq(), InInfoChanges, InResyncChanges);
	}

	FPendingChanges Delta;

	for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : InResyncChanges)
	{
		const FString Path = StripVariantSelections(Pair.Key);
		CollectRenameHints(Pair.Value, Path, Delta);

		if (Path.IsEmpty() || Path == TEXT("/"))
		{
			// Root resync: layer reload, root-layer-stack sublayer edit, or the empty-root
			// "layer added/removed" convention (USDListener.cpp:455-456) — stage-level reset.
			Delta.bStageLevelReset = true;
		}
		else
		{
			FString PrimPath;
			FString PropertyName;
			SplitPropertyPath(Path, PrimPath, PropertyName);

			if (PropertyName.Equals(TagColorAttrName, ESearchCase::CaseSensitive))
			{
				// Creating or removing the colour-tag attribute (ADR 65) is a property-path
				// resync; it is a field change on the owning slot, never a structural reconcile.
				Delta.InfoChanges.FindOrAdd(PrimPath) |= TheatreVm::ENodeField::TagColor;
			}
			else if (!PropertyName.IsEmpty())
			{
				// ADR-07 downgrade: a resync at a PROPERTY path is Epic's visibility
				// info→resync upgrade (USDListener.cpp:524-537) — map to the owning prim
				// as an ENodeField::ComputedVisible field cascade, NEVER a structural
				// reconcile. The reconciler's cascade delta-compares against the
				// snapshots, so a session op's own echo emits zero records.
				Delta.InfoChanges.FindOrAdd(PrimPath) |= TheatreVm::ENodeField::ComputedVisible;
			}
			else
			{
				Delta.ResyncRoots.Add(PrimPath);	// case-sensitive set dedupes (ADR-04)
			}
		}
	}

	for (const TPair<FString, TArray<UsdUtils::FSdfChangeListEntry>>& Pair : InInfoChanges)
	{
		const FString Path = StripVariantSelections(Pair.Key);
		CollectRenameHints(Pair.Value, Path, Delta);

		FString PrimPath;
		FString PropertyName;
		SplitPropertyPath(Path, PrimPath, PropertyName);

		// ADR-05 field mapping: only properties that back an FNodeSnapshot field survive
		// collection. Name/type/payload changes all arrive as resyncs; timesample changes
		// map to no field (disposition ledger); everything else is dropped here.
		// Case-SENSITIVE (MINOR-6 fix): USD property names are case-sensitive and the
		// UsdGeom attribute is exactly 'visibility' — FString::operator== would also match
		// a (foreign) 'Visibility' attribute and manufacture a bogus cascade.
		if (PropertyName.Equals(TEXT("visibility"), ESearchCase::CaseSensitive))
		{
			Delta.InfoChanges.FindOrAdd(PrimPath) |= TheatreVm::ENodeField::ComputedVisible;
		}
		else if (PropertyName.Equals(TagColorAttrName, ESearchCase::CaseSensitive))
		{
			Delta.InfoChanges.FindOrAdd(PrimPath) |= TheatreVm::ENodeField::TagColor;
		}
	}

	if (Delta.IsEmpty())
	{
		return;
	}

	{
		// bAnyPending is written inside the lock (here and in the drain's swap) so a
		// concurrent swap can never clear the flag after an append it did not consume
		// (lost-wakeup). The atomic exists only for the drain's lock-free early-out read.
		FScopeLock Lock(&PendingLock);
		Pending.Append(MoveTemp(Delta));
		bAnyPending.store(true, std::memory_order_release);
	}
}

void FTheatreUsdStageSync::FlagStageDirty(const TCHAR* Reason)
{
	// Any thread. Only sets flags — the drain re-resolves the actor/stage and decides
	// same-stage reset vs stage-identity change (epoch bump) on the game thread (ADR-05).
	{
		FScopeLock Lock(&PendingLock);
		bStageDirty = true;
		Pending.bStageLevelReset = true;
		// Attaching must become visible BEFORE bAnyPending (and inside the lock): a fast
		// game-thread drain that consumed this flag stores Live/Detached at the end of
		// ApplyResolved, and storing Attaching after unlock could sequence AFTER that —
		// stranding the state machine at Attaching with nothing pending (IsLive() lying
		// until the next event).
		AttachState.store(ETheatreVmAttachState::Attaching);
		bAnyPending.store(true, std::memory_order_release);	   // inside the lock — see CollectObjectsChanged
	}

	UE_LOG(LogTheatreVm, Verbose, TEXT("Stage-level reset flagged (%s)"), Reason);
}

// =====================================================================================
// Drain — game thread, Slate pre-tick
// =====================================================================================

void FTheatreUsdStageSync::Drain()
{
	check(IsInGameThread());

	// The three gates, in this order (normative — ADR-05 drain step 1 / plan step 2):
	// 1) re-entrancy latch: a Slate tick pumped from inside the drain must no-op.
	if (bInDrain)
	{
		return;
	}
	// 2) slow-task gate: the LoadUsdStage re-entrancy fix. Slow-task dialogs pump full
	//    Slate ticks mid-load (USDStageActor.cpp:3224-3256); deferring here covers every
	//    engine slow task, not just LoadUsdStage (RISK-2).
	//    Known residual: GIsSlowTask is set only while a slow-task DIALOG exists
	//    (FeedbackContext.h:83 via FSlowTask::MakeDialog). A modal that pumps Slate
	//    OUTSIDE any slow task (e.g. an FMessageDialog raised mid-mutation by third-party
	//    code) is not gated here and won't trip the apply-entry checks either. No such
	//    path exists in the USD stack today.
	if (GIsSlowTask)
	{
		if (bAnyPending.load(std::memory_order_relaxed) && !bLoggedSlowTaskDefer)
		{
			bLoggedSlowTaskDefer = true;
			UE_LOG(LogTheatreVm, Verbose, TEXT("Drain deferred: GIsSlowTask (pending changes held until the slow task ends)"));
		}
		return;
	}
	// 3) broadcast guard (paranoia): broadcast happens inside the drain, so this is
	//    unreachable unless someone pumps Slate from a batch callback.
	if (bBroadcasting)
	{
		return;
	}

	bLoggedSlowTaskDefer = false;

	if (!bAnyPending.load(std::memory_order_acquire) && DeferredMutations.IsEmpty())
	{
		return;
	}

	TGuardValue<bool> DrainLatch(bInDrain, true);

	FPendingChanges LocalPending;
	bool bLocalStageDirty = false;
	{
		FScopeLock Lock(&PendingLock);
		Swap(LocalPending, Pending);
		bLocalStageDirty = bStageDirty;
		bStageDirty = false;
		bAnyPending.store(false, std::memory_order_release);	// inside the lock — see CollectObjectsChanged
	}

	if (!LocalPending.IsEmpty() || bLocalStageDirty)
	{
		ApplyPending(MoveTemp(LocalPending), bLocalStageDirty);
	}
	else
	{
		// Only spilled deferred mutations from a bounded cascade (ADR-03) — no rebuild.
		FlushDeferredMutations();
	}
}

void FTheatreUsdStageSync::ApplyPending(FPendingChanges&& InPending, bool bInStageDirty)
{
	// PERMANENT tripwire (plan step 2 mandates check(), not a debug-only assert): the
	// apply/reconcile path must never run inside a slow-task-pumped Slate tick — the
	// regression guard for the old TheatreOutliner.cpp:561-570 re-entrancy bug class.
	check(IsInGameThread());
	check(!GIsSlowTask);

	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreUsdStageSync::ApplyPending);

	UE_LOG(LogTheatreVm, Verbose,
		TEXT("Drain: %d resync root(s), %d info change(s), %d rename hint(s), stageLevelReset=%d, stageDirty=%d"),
		InPending.ResyncRoots.Num(), InPending.InfoChanges.Num(), InPending.RenameHints.Num(),
		InPending.bStageLevelReset ? 1 : 0, bInStageDirty ? 1 : 0);

	// MEASUREMENT ONLY (Theatre.Recompose.LogNotices), off by default. GAME THREAD — this is the
	// only place a count is safe to report. Note precisely what is being counted: `vmNodes` is
	// the number of nodes materialised in this store's FILTERED VM tree, NOT a raw USD prim
	// count and NOT the engine's PrimsToUpdate set (which lives in AUsdStageActor and cannot be
	// read from here without an engine edit). It is a stable, cheap proxy for "how much of the
	// stage this drain is reconciling"; for the authoritative per-phase prim counts read
	// AUsdStageActor's own slow-task frame counts / the Insights scopes instead.
	if (CVarTheatreRecomposeLogNotices.GetValueOnGameThread())
	{
		const int32 ResyncRootCount = InPending.ResyncRoots.Num();
		int32 Shown = 0;
		FString Roots;
		for (const FString& Root : InPending.ResyncRoots)
		{
			if (Shown >= GTheatreRecomposeMaxLoggedPaths)
			{
				Roots += FString::Printf(TEXT(" ...+%d"), ResyncRootCount - Shown);
				break;
			}
			Roots += FString::Printf(TEXT(" \"%s\""), *Root);
			++Shown;
		}

		UE_LOG(LogTheatreVm, Log,
			TEXT("[drain seq=%llu t=%.6f] resyncRoots=%d infoChanges=%d renameHints=%d ")
			TEXT("STAGE_LEVEL_RESET=%s stageDirty=%d vmNodes=%d roots:%s"),
			TheatreRecomposeNextNoticeSeq(), FPlatformTime::Seconds(),
			ResyncRootCount, InPending.InfoChanges.Num(), InPending.RenameHints.Num(),
			InPending.bStageLevelReset ? TEXT("YES") : TEXT("no"), bInStageDirty ? 1 : 0,
			Tree.Nodes.Num(), Roots.IsEmpty() ? TEXT(" <none>") : *Roots);
	}

	// Re-resolve the stage from the actor (ADR-05 drain step 3).
	AUsdStageActor* Actor = StageActorPtr.Get();
	UE::FUsdStage CurrentStage = Actor ? Actor->GetUsdStage() : UE::FUsdStage();
	const bool bCurrentStageValid = static_cast<bool>(CurrentStage);

	// Stage-identity change vs same-stage reset (ADR-04 B1/R8). bHasAttachedStage guards the
	// case where the previously attached stage already expired (weak-vs-invalid compares equal).
	const bool bStageIdentityChanged =
		(bHasAttachedStage != bCurrentStageValid) || (bHasAttachedStage && !(AttachedStage == CurrentStage));

	if (bStageIdentityChanged)
	{
		AttachedStage = UE::FUsdStageWeak(CurrentStage);
		bHasAttachedStage = bCurrentStageValid;
		BindListener(CurrentStage);
	}

	const TUniquePtr<ITheatreVmPrimSource> Source =
		bCurrentStageValid ? CreateTheatreUsdPrimSource(CurrentStage) : nullptr;

	ApplyResolved(MoveTemp(InPending), Source.Get(), bStageIdentityChanged);
}

void FTheatreUsdStageSync::ApplyResolved(
	FPendingChanges&& InPending, const ITheatreVmPrimSource* Source, bool bStageIdentityChanged)
{
	check(IsInGameThread());
	check(!GIsSlowTask);	// same tripwire as ApplyPending — tests enter here directly

	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreUsdStageSync::ApplyResolved);

	if (bStageIdentityChanged)
	{
		// Different stage object (or none): epoch bump, discard WITHOUT matching — prior IDs
		// permanently stop resolving. StageEpoch means stage identity, not ID namespace
		// (ADR-04 B1). NextNodeId survives inside Tree.Reset(): IDs are never reused.
		++StageEpoch;
		Tree.Reset();

		if (Source)
		{
			FTheatreVmReconciler::ReconcileFullTree(Tree, *Source);
			AttachState.store(ETheatreVmAttachState::Live);
		}
		else
		{
			AttachState.store(ETheatreVmAttachState::Detached);
		}

		UE_LOG(LogTheatreVm, Log, TEXT("Stage identity changed — epoch is now %llu (%s)"),
			StageEpoch, Source ? TEXT("attached") : TEXT("detached"));

		BroadcastResetBatch(PruneSelectionToLiveNodes());
		return;
	}

	if (!Source)
	{
		// Still detached and no identity change: stale/no-op pending. The tree is already
		// empty (a non-empty tree implies an attached stage); only spilled deferred
		// mutations can need service.
		FlushDeferredMutations();
		return;
	}

	if (InPending.bStageLevelReset || Tree.RootId == TheatreVm::InvalidNodeId)
	{
		// Same-stage whole-tree reset (layer reload, root resync, root-layer-stack sublayer
		// edit): reconcile against the OLD tree — matched IDs, and the ID-keyed expansion/
		// selection on them, survive (R8/B1). Epoch unchanged. Rename hints coalesced into
		// the same drain are handed through: B1's reset runs "the same two-pass reconciler",
		// which includes the phase-A hint remap before any re-read — dropping them here
		// would lose IDs the hints preserve (pass 2 cannot rescue cross-parent moves).
		FTheatreVmReconciler::ReconcileFullTree(Tree, *Source, MoveTemp(InPending.RenameHints));
		AttachState.store(ETheatreVmAttachState::Live);
		BroadcastResetBatch(PruneSelectionToLiveNodes());
		return;
	}

	// Scoped reconcile — the step-3 payoff: granular batches, no StoreReset.
	FTheatreVmReconcileOutcome Outcome = FTheatreVmReconciler::Reconcile(Tree, *Source, MoveTemp(InPending));

	const bool bSelectionPruned = PruneSelectionToLiveNodes();
	if (Outcome.Changes.IsEmpty() && !bSelectionPruned)
	{
		// Nothing really changed (e.g. echo-shaped notices with no deltas): no empty batches.
		FlushDeferredMutations();
		return;
	}

	BroadcastBatch(MoveTemp(Outcome), bSelectionPruned);
}

bool FTheatreUsdStageSync::PruneSelectionToLiveNodes()
{
	// Selection auto-prune (ADR-06 §D, M4 ruling): during batch application, BEFORE any
	// delegate fires. The StorePrune notification goes out after the batch broadcast.
	const int32 NumBefore = Selection.Num();
	Selection.RemoveAll(
		[this](TheatreVm::FNodeId Id)
		{
			return !Tree.Nodes.Contains(Id);
		});
	return Selection.Num() != NumBefore;
}

// =====================================================================================
// Broadcast / reentrancy (ADR-03)
// =====================================================================================

void FTheatreUsdStageSync::BroadcastResetBatch(bool bSelectionPruned)
{
	check(IsInGameThread());

	// The store is fully updated before the broadcast: reads observe post-batch state from
	// inside callbacks. A StoreReset batch carries exactly one record (ADR-03 ordering rule
	// 1), and FindRemovedNode returns nullptr for every ID during it (the teardown exception
	// excludes resets) — RemovedNodes stays empty here by construction.
	RemovedNodes.Reset();

	TheatreVm::FBatch Batch;
	Batch.StageEpoch = StageEpoch;
	Batch.Changes.AddDefaulted();	 // FChange defaults to EChangeType::StoreReset

	{
		TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
		OnBatchDelegate.Broadcast(Batch);
	}

	UE_LOG(LogTheatreVm, Log, TEXT("StoreReset batch broadcast: epoch=%llu nodes=%d state=%s"),
		StageEpoch, Tree.Nodes.Num(), TheatreVmSyncImpl::AttachStateToString(AttachState.load()));

	// Selection prune notification fires AFTER the batch broadcast returns, never nested
	// inside it (ADR-06 §D, M4 ruling). Consumers must not SetSelection in response.
	if (bSelectionPruned)
	{
		TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
		OnSelectionChangedDelegate.Broadcast(Selection, ESelectionSource::StorePrune);
	}

	FlushDeferredMutations();
}

void FTheatreUsdStageSync::BroadcastBatch(FTheatreVmReconcileOutcome&& Outcome, bool bSelectionPruned)
{
	check(IsInGameThread());

	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreUsdStageSync::BroadcastBatch);

	TheatreVm::FBatch Batch;
	Batch.StageEpoch = StageEpoch;
	Batch.Changes = MoveTemp(Outcome.Changes);

	// ADR-03 teardown exception: snapshots of nodes removed BY THIS BATCH stay queryable
	// via FindRemovedNode for the duration of the broadcast only.
	RemovedNodes = MoveTemp(Outcome.RemovedNodes);

	{
		TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
		OnBatchDelegate.Broadcast(Batch);
	}

	RemovedNodes.Reset();	 // freed when the broadcast returns

	UE_LOG(LogTheatreVm, Verbose, TEXT("Batch broadcast: epoch=%llu records=%d nodes=%d"),
		StageEpoch, Batch.Changes.Num(), Tree.Nodes.Num());

	// StorePrune after the batch, never nested (ADR-06 §D, M4 ruling).
	if (bSelectionPruned)
	{
		TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
		OnSelectionChangedDelegate.Broadcast(Selection, ESelectionSource::StorePrune);
	}

	FlushDeferredMutations();
}

void FTheatreUsdStageSync::FlushDeferredMutations()
{
	check(IsInGameThread());
	check(!bBroadcasting);

	// Reentrancy latch: SetSelectionInternal flushes after its own broadcast, so a deferred
	// mutation that changes selection re-enters here (mutation → SetSelectionInternal →
	// FlushDeferredMutations). The nested call must leave new deferrals queued and return —
	// the single OUTER loop below consumes them as counted rounds. Without the latch every
	// nested entry restarts CascadeRound at 0, the ADR-03 bound (4) can never fire on the
	// real path, and the failure mode is unbounded recursion (stack overflow), not a caught
	// cascade.
	if (bFlushingDeferred)
	{
		return;
	}
	TGuardValue<bool> FlushLatch(bFlushingDeferred, true);

	// ADR-03: deferred mutations apply FIFO after the broadcast returns; each round's
	// effects COALESCE into at most ONE follow-up FieldsChanged batch (session ops accrue
	// into DeferredSessionFields via ApplySessionDelta while bCoalescingDeferred) plus at
	// most one follow-up OnSelectionChanged. Deferred structural Request* calls fire their
	// dispatch inside the round — their confirmation arrives via the normal notice path,
	// never in the follow-up batch (ADR-07/R5). Cascade bound: 4 follow-up rounds; hitting
	// it fires the ensure and spills the remainder to the next pre-tick drain — nothing is
	// dropped.
	int32 CascadeRound = 0;
	while (!DeferredMutations.IsEmpty())
	{
		// ensureAlways (not plain ensure): a contract violation must stay visible on EVERY
		// occurrence — plain ensure logs once per call site per session, which would both
		// hide repeat violations and break the plan-mandated AddExpectedError tests.
		if (!ensureAlwaysMsgf(++CascadeRound <= 4,
				TEXT("VM deferred-mutation cascade exceeded the ADR-03 bound (4); spilling %d mutation(s) to the next drain"),
				DeferredMutations.Num()))
		{
			// Leave the queue intact; the next pre-tick drain flushes it.
			return;
		}

		TArray<TFunction<void()>> Round = MoveTemp(DeferredMutations);
		DeferredMutations.Reset();

		const TArray<TheatreVm::FNodeId> SelectionBefore = Selection;
		{
			TGuardValue<bool> CoalesceGuard(bCoalescingDeferred, true);
			for (TFunction<void()>& Mutation : Round)
			{
				Mutation();
			}
		}

		// The round's ONE follow-up FieldsChanged batch (deferred session ops, ADR-03).
		// Batch first, then selection — mirroring the batch-before-StorePrune order of the
		// primary broadcast path.
		if (!DeferredSessionFieldOrder.IsEmpty())
		{
			TheatreVm::FBatch Batch;
			Batch.StageEpoch = StageEpoch;
			Batch.Changes.Reserve(DeferredSessionFieldOrder.Num());
			for (const TheatreVm::FNodeId Id : DeferredSessionFieldOrder)
			{
				// Defensive: a node could die between accrual and emission only if a future
				// deferrable mutation removes nodes mid-round; keep the guard cheap and honest.
				if (const TheatreVm::ENodeField* Fields = DeferredSessionFields.Find(Id); Fields && Tree.Nodes.Contains(Id))
				{
					TheatreVm::FChange Change;
					Change.Type = TheatreVm::EChangeType::FieldsChanged;
					Change.Node = Id;
					Change.Fields = *Fields;
					Batch.Changes.Add(MoveTemp(Change));
				}
			}
			DeferredSessionFields.Reset();
			DeferredSessionFieldOrder.Reset();

			if (!Batch.Changes.IsEmpty())
			{
				// FieldsChanged-only batch: no removals, so the FindRemovedNode window is empty.
				RemovedNodes.Reset();
				TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
				OnBatchDelegate.Broadcast(Batch);
			}
		}

		if (Selection != SelectionBefore)
		{
			TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
			OnSelectionChangedDelegate.Broadcast(Selection, CoalescedSelectionSource);
		}
	}
}

void FTheatreUsdStageSync::SetSelectionInternal(TConstArrayView<TheatreVm::FNodeId> InSelection, ESelectionSource Source)
{
	check(IsInGameThread());

	// Stale IDs read as empty, never assert (ADR-03): drop entries that no longer resolve.
	TArray<TheatreVm::FNodeId> NewSelection;
	NewSelection.Reserve(InSelection.Num());
	for (const TheatreVm::FNodeId Id : InSelection)
	{
		const TheatreVm::FNodeSnapshot* Node = Tree.Nodes.Find(Id);
		if (!Node)
		{
			continue;
		}
		// The scene camera (cam_<scope>) and its `cameras` scope are never selectable. Dropped here, on the
		// one channel the outliner, timeline and details panel all share. Canonical predicate lives in the
		// Theatre module (this module already depends on it).
		if (TheatreSceneCamera::IsProtectedPrimPath(Node->Path))
		{
			continue;
		}
		NewSelection.AddUnique(Id);
	}

	if (NewSelection == Selection)
	{
		return;
	}

	Selection = MoveTemp(NewSelection);

	if (bCoalescingDeferred)
	{
		// Inside a deferred round: mutate silently; FlushDeferredMutations broadcasts the
		// round's net effect once (ADR-03 "at most one follow-up OnSelectionChanged").
		CoalescedSelectionSource = Source;
		return;
	}

	{
		TGuardValue<bool> BroadcastGuard(bBroadcasting, true);
		OnSelectionChangedDelegate.Broadcast(Selection, Source);
	}

	FlushDeferredMutations();
}

// =====================================================================================
// FTheatreUsdStageVm — public store surface (game-thread-only; ADR-03 thread confinement)
// =====================================================================================

FTheatreUsdStageVm::FTheatreUsdStageVm() = default;

FTheatreUsdStageVm::~FTheatreUsdStageVm() = default;

FTheatreUsdStageSync& FTheatreUsdStageVm::GetSyncChecked() const
{
	check(IsInGameThread());
	checkf(Sync.IsValid(),
		TEXT("FTheatreUsdStageVm used before FTheatreUsdStageSync::Install — create stores via "
			 "FTheatreUsdOutlinerViewModelsModule::GetStageVm()"));
	return *Sync;
}

TheatreVm::FOnVmBatch& FTheatreUsdStageVm::OnBatch()
{
	return GetSyncChecked().OnBatchDelegate;
}

FOnVmSelectionChanged& FTheatreUsdStageVm::OnSelectionChanged()
{
	return GetSyncChecked().OnSelectionChangedDelegate;
}

uint64 FTheatreUsdStageVm::GetStageEpoch() const
{
	return GetSyncChecked().StageEpoch;
}

bool FTheatreUsdStageVm::IsLive() const
{
	return GetSyncChecked().AttachState.load() == ETheatreVmAttachState::Live;
}

TheatreVm::FNodeId FTheatreUsdStageVm::GetRoot() const
{
	return GetSyncChecked().Tree.RootId;
}

const TheatreVm::FNodeSnapshot* FTheatreUsdStageVm::FindNode(TheatreVm::FNodeId Id) const
{
	// Stale/invalid IDs read as empty, never assert (ADR-03).
	return GetSyncChecked().Tree.Nodes.Find(Id);
}

const TheatreVm::FNodeSnapshot* FTheatreUsdStageVm::FindRemovedNode(TheatreVm::FNodeId Id) const
{
	// Valid during the removing broadcast only; always nullptr during StoreReset (ADR-03) —
	// the sync populates RemovedNodes for granular batches and frees it when the broadcast
	// returns.
	return GetSyncChecked().RemovedNodes.Find(Id);
}

TheatreVm::FNodeId FTheatreUsdStageVm::ResolveByPath(FStringView PrimPath) const
{
	if (const TheatreVm::FNodeId* Found = GetSyncChecked().Tree.PathToId.Find(FString(PrimPath)))
	{
		return *Found;
	}
	return TheatreVm::InvalidNodeId;
}

void FTheatreUsdStageVm::GetChildren(TheatreVm::FNodeId Id, TArray<TheatreVm::FNodeId>& Out) const
{
	Out.Reset();
	if (const TArray<TheatreVm::FNodeId>* Children = GetSyncChecked().Tree.ChildrenById.Find(Id))
	{
		Out = *Children;
	}
}

TSharedRef<FTheatreVmBinding> FTheatreUsdStageVm::CreateBinding(FName DebugName)
{
	GetSyncChecked();
	// FTheatreVmBinding's constructor is private (friend FTheatreUsdStageVm only — construct
	// via CreateBinding). MakeShareable (not MakeShared) is required: MakeShared's internal
	// allocator is not a friend of the class, so it cannot call a private constructor.
	return MakeShareable(new FTheatreVmBinding(TWeakPtr<FTheatreUsdStageVm>(AsShared()), DebugName));
}

void FTheatreUsdStageVm::Binding_AddMaterializationHold(TheatreVm::FNodeId Id)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();
	if (SyncRef.bBroadcasting)
	{
		// Acquiring a NEW hold from inside a broadcast is unusual (SetExpanded/
		// MaterializeSubtree are user/programmatic actions, not batch-handler side effects) —
		// ensure (visible) and defer FIFO, same reentrancy contract as every other mutation
		// (ADR-03 M1). Unlike release (M5), acquire is NOT exempted from the ensure.
		ensureAlwaysMsgf(false, TEXT("Binding materialization-hold acquire called from inside a VM broadcast — deferring (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, Id]()
			{
				Sync->AddMaterializationHoldInternal(Id);
			});
		return;
	}
	SyncRef.AddMaterializationHoldInternal(Id);
}

void FTheatreUsdStageVm::Binding_ReleaseMaterializationHold(TheatreVm::FNodeId Id)
{
	TArray<TheatreVm::FNodeId> Ids;
	Ids.Add(Id);
	Binding_ReleaseMaterializationHolds(MoveTemp(Ids));
}

void FTheatreUsdStageVm::Binding_ReleaseMaterializationHolds(TArray<TheatreVm::FNodeId>&& Ids)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();
	if (SyncRef.bBroadcasting)
	{
		// M5 ruling: destroying a binding mid-broadcast is LEGAL, sanctioned RAII teardown —
		// no ensureMsgf here (unlike every other reentrant mutation). Deferred FIFO, applied
		// after the broadcast returns; emits no records in phase 1 (see
		// ReleaseMaterializationHoldsInternal).
		SyncRef.DeferredMutations.Add(
			[this, Ids = MoveTemp(Ids)]() mutable
			{
				Sync->ReleaseMaterializationHoldsInternal(MoveTemp(Ids));
			});
		return;
	}
	SyncRef.ReleaseMaterializationHoldsInternal(MoveTemp(Ids));
}

void FTheatreUsdStageVm::SetSelection(TConstArrayView<TheatreVm::FNodeId> InSelection, ESelectionSource Source)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		// Mutation during a broadcast is a contract violation — ensure (visible) and defer
		// FIFO (survivable), identical in all builds (ADR-03, M1 ruling). ensureAlways so
		// EVERY violation is visible, not just the first per session (see the note in
		// FlushDeferredMutations).
		ensureAlwaysMsgf(false, TEXT("SetSelection called from inside a VM broadcast — deferring (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, DeferredSelection = TArray<TheatreVm::FNodeId>(InSelection), Source]()
			{
				// 'this' outlives the queue: the sync engine (and its queue) is owned by
				// this store and only flushed while the store is alive, on the game thread.
				Sync->SetSelectionInternal(DeferredSelection, Source);
			});
		return;
	}

	SyncRef.SetSelectionInternal(InSelection, Source);
}

const TArray<TheatreVm::FNodeId>& FTheatreUsdStageVm::GetSelection() const
{
	return GetSyncChecked().Selection;
}

// FTheatreUsdStageVm::SetVisibility / SetPayloadLoaded — TheatreVmSessionOps.cpp (step 4).
// FTheatreUsdStageVm::Request* — TheatreVmStructuralOps.cpp (step 4).

// =====================================================================================
// FTheatreUsdStageSync — binding materialization-hold bookkeeping (step 5, ADR-06 §B)
// =====================================================================================

void FTheatreUsdStageSync::AddMaterializationHoldInternal(TheatreVm::FNodeId Id)
{
	check(IsInGameThread());
	if (Id == TheatreVm::InvalidNodeId)
	{
		return;
	}
	int32& Count = MaterializationHoldRefCounts.FindOrAdd(Id, 0);
	++Count;
	// Phase 1: no consumer. The store already materializes the whole filtered tree eagerly
	// (see the caveat in TheatreVmBinding.h) — this refcount exists so acquire/release is
	// symmetric and a future phase can gate AddSubtree on it without touching the binding/
	// binder contract.
}

void FTheatreUsdStageSync::ReleaseMaterializationHoldsInternal(TArray<TheatreVm::FNodeId>&& Ids)
{
	check(IsInGameThread());
	for (const TheatreVm::FNodeId Id : Ids)
	{
		if (int32* Count = MaterializationHoldRefCounts.Find(Id))
		{
			if (--(*Count) <= 0)
			{
				MaterializationHoldRefCounts.Remove(Id);
			}
		}
	}
	// M5 ruling: no batch, no trimming — the store never proactively frees a de-materialized
	// subtree; trimming (if ever implemented) happens on the next reconcile that touches it.
}

// =====================================================================================
// FTheatreVmBinding — migration step 5 (ADR-06 §B)
// =====================================================================================

FTheatreVmBinding::FTheatreVmBinding(TWeakPtr<FTheatreUsdStageVm> InStore, FName InDebugName)
	: Store(MoveTemp(InStore))
	, DebugName(InDebugName)
{
	if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
	{
		StoreBatchHandle = Pinned->OnBatch().AddRaw(this, &FTheatreVmBinding::HandleStoreBatch);
	}
}

FTheatreVmBinding::~FTheatreVmBinding()
{
	if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
	{
		// Delegate unbind is immediate — legal mid-broadcast, UE multicast delegates support
		// removal while a broadcast is in progress (M5 ruling).
		Pinned->OnBatch().Remove(StoreBatchHandle);

		// Two independent channels (ADR-06 §B): a node held via BOTH SetExpanded(true) and
		// MaterializeSubtree acquired the shared refcount TWICE and must release it twice —
		// an array (not a set) preserves that multiplicity.
		TArray<TheatreVm::FNodeId> HeldIds;
		HeldIds.Reserve(ExpandedNodes.Num() + MaterializationHolds.Num());
		for (const TheatreVm::FNodeId Id : ExpandedNodes)
		{
			HeldIds.Add(Id);
		}
		for (const TheatreVm::FNodeId Id : MaterializationHolds)
		{
			HeldIds.Add(Id);
		}
		if (HeldIds.Num() > 0)
		{
			// Releasing holds IS a store mutation and rides the same FIFO defer queue as
			// every other ADR-03 mutation, applied after the broadcast returns (M5 ruling).
			Pinned->Binding_ReleaseMaterializationHolds(MoveTemp(HeldIds));
		}
	}
}

void FTheatreVmBinding::HandleStoreBatch(const TheatreVm::FBatch& Batch)
{
	// Relayed AFTER store-level state is consistent — this runs synchronously inside the
	// store's own broadcast (BroadcastBatch/BroadcastResetBatch), so consumers subscribed to
	// OwnBatchDelegate see the same batch, at the same call-stack depth, as the store's other
	// direct subscribers.
	OwnBatchDelegate.Broadcast(Batch);
}

TheatreVm::FOnVmBatch& FTheatreVmBinding::OnBatch()
{
	return OwnBatchDelegate;
}

void FTheatreVmBinding::SetExpanded(TheatreVm::FNodeId Id, bool bExpanded)
{
	if (Id == TheatreVm::InvalidNodeId)
	{
		return;
	}
	const bool bWasExpanded = ExpandedNodes.Contains(Id);
	if (bExpanded == bWasExpanded)
	{
		return;
	}

	if (bExpanded)
	{
		ExpandedNodes.Add(Id);
		if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
		{
			Pinned->Binding_AddMaterializationHold(Id);
		}
	}
	else
	{
		ExpandedNodes.Remove(Id);
		// Releases exactly the increment this SAME channel acquired above. A MaterializeSubtree
		// hold on the same ID (if any) is a SEPARATE acquisition on the shared refcount and is
		// untouched here — collapsing a row is not a search/filter release (ADR-06 §B).
		if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
		{
			Pinned->Binding_ReleaseMaterializationHold(Id);
		}
	}
}

bool FTheatreVmBinding::IsExpanded(TheatreVm::FNodeId Id) const
{
	return ExpandedNodes.Contains(Id);
}

void FTheatreVmBinding::MaterializeSubtree(TheatreVm::FNodeId Id)
{
	// For future search/filter (no consumer yet — see the caveat in TheatreVmBinding.h).
	// Non-recursive by design: nothing downstream walks descendants today, and a real
	// materialize-on-demand op belongs to the phase that actually gates on this hold.
	if (Id == TheatreVm::InvalidNodeId)
	{
		return;
	}
	bool bAlreadyHeld = false;
	MaterializationHolds.Add(Id, &bAlreadyHeld);
	if (!bAlreadyHeld)
	{
		// Independent channel from ExpandedNodes (ADR-06 §B) — acquires its own increment
		// even if this ID is already expanded; see the destructor / SetExpanded for the
		// matching release accounting.
		if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
		{
			Pinned->Binding_AddMaterializationHold(Id);
		}
	}
}
