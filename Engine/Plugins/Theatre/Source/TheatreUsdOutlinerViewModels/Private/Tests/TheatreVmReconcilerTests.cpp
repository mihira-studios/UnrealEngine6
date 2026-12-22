// Copyright Mihira Visual Labs Pvt Ltd.

// Reconciler + identity-index automation tests (migration step 3). Editor context,
// synthetic ITheatreVmPrimSource, NO live stage — the reconciler is pure logic and the
// store-level tests use FTheatreUsdStageSync::InstallForTest (no listener, no pre-tick,
// no actor wiring), so every test is deterministic.
//
// Test matrix source (normative): .crew/design/03-migration-plan.md, step 3.
// Contract source: .crew/design/02-architecture.md ADR-03/ADR-04/ADR-06/ADR-07.
//
// Run: UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Theatre.Vm" ...

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TheatreUsdStageSync.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmPrimSource.h"
#include "TheatreVmReconciler.h"
#include "TheatreVmTypes.h"

#include "Misc/ScopeLock.h"

// Sanctioned test seam — friend of FTheatreUsdStageSync (Private header, module-internal).
struct FTheatreVmTestAccess
{
	static void ApplyResolved(
		FTheatreUsdStageSync& Sync, FPendingChanges&& Pending, const ITheatreVmPrimSource* Source, bool bStageIdentityChanged)
	{
		Sync.ApplyResolved(MoveTemp(Pending), Source, bStageIdentityChanged);
	}

	static void Drain(FTheatreUsdStageSync& Sync)
	{
		Sync.Drain();
	}

	static int32 NumDeferredMutations(const FTheatreUsdStageSync& Sync)
	{
		return Sync.DeferredMutations.Num();
	}

	static const FTheatreVmTree& GetTree(const FTheatreUsdStageSync& Sync)
	{
		return Sync.Tree;
	}

	/** Drive the REAL any-thread collector with synthetic notice maps (step-4 downgrade tests). */
	static void Collect(FTheatreUsdStageSync& Sync,
		const UsdUtils::FObjectChangesByPath& InfoChanges, const UsdUtils::FObjectChangesByPath& ResyncChanges)
	{
		Sync.CollectObjectsChanged(InfoChanges, ResyncChanges);
	}

	/** Swap the collector's pending set out (as the drain does) for inspection/replay. */
	static FPendingChanges TakePending(FTheatreUsdStageSync& Sync)
	{
		FScopeLock Lock(&Sync.PendingLock);
		FPendingChanges Out;
		Swap(Out, Sync.Pending);
		Sync.bStageDirty = false;
		Sync.bAnyPending.store(false, std::memory_order_release);
		return Out;
	}

	// --- step-4 mutation-routing seams ---
	static void SetSessionBackend(FTheatreUsdStageSync& Sync, FTheatreVmTestSessionBackend&& Backend)
	{
		Sync.TestSessionBackend = MoveTemp(Backend);
	}

	static void SetStagePathOverride(FTheatreUsdStageSync& Sync, const FString& Path)
	{
		Sync.TestStagePathOverride = Path;
	}

	static void SetDispatchOverride(
		FTheatreUsdStageSync& Sync, TFunction<FString(const FString&, const TArray<FString>&)> Override)
	{
		Sync.TestDispatchOverride = MoveTemp(Override);
	}
};

namespace TheatreVmTest
{
	using namespace TheatreVm;
	using TheatreVm::FChange;	 // unity-build ambiguity guard vs the engine's global ::FChange (see TheatreVmReconciler.cpp)
	using FPrimRead = ITheatreVmPrimSource::FPrimRead;

	// Mirrors real UsdGeomXformable inheritance for the type tokens these tests use.
	// Xform/Mesh/Sphere/Camera/SkelRoot/DistantLight/SphereLight/RectLight all derive from
	// UsdGeomXformable; Scope derives from UsdGeomImageable directly and is NOT Xformable;
	// a typeless prim is not Xformable. This distinction is the entire reason the field
	// exists — the category folders themselves are Scopes, their placed-asset children
	// are Xformables, and only the latter are counted.
	//
	// Chains verified against the engine's own bundled USD headers
	// (Engine/Plugins/Runtime/USDCore/.../include/pxr/usd/): Sphere→Gprim→Boundable→Xformable,
	// Mesh→PointBased→Gprim→Boundable→Xformable, Camera→Xformable, SkelRoot→Boundable→Xformable,
	// DistantLight→NonboundableLightBase→Xformable, Sphere/RectLight→BoundableLightBase→
	// Boundable→Xformable, Scope→Imageable (stops there).
	static bool IsXformableTestType(const FString& Type)
	{
		static const TSet<FString> XformableTypes = {
			TEXT("Xform"), TEXT("Mesh"), TEXT("Sphere"), TEXT("Camera"), TEXT("SkelRoot"),
			TEXT("DistantLight"), TEXT("SphereLight"), TEXT("RectLight")
		};
		return XformableTypes.Contains(Type);
	}

	/**
	 * Synthetic prim source. Insertion order == stage order (tests add parents before
	 * children). All path handling is case-sensitive, matching the production index.
	 */
	class FTestPrimSource final : public ITheatreVmPrimSource
	{
	public:
		FTestPrimSource()
		{
			AddPrim(TEXT("/"), TEXT(""));
		}

		FTestPrimSource& AddPrim(const FString& Path, const FString& Type, bool bVisible = true)
		{
			FPrimRead Read;
			Read.Path = Path;
			Read.Name = FName(*TheatreVmPaths::LeafName(Path));
			Read.TypeName = FName(*Type);
			Read.bComputedVisible = bVisible;
			Read.bHasVisibilityAttr = !Type.IsEmpty();
			Read.bIsCamera = Type == TEXT("Camera");
			Read.bIsXformable = IsXformableTestType(Type);
			Order.Add(Path);
			Prims.Add(Path, MoveTemp(Read));
			return *this;
		}

		FTestPrimSource& RemovePrim(const FString& Path)
		{
			for (int32 Index = Order.Num() - 1; Index >= 0; --Index)
			{
				if (Order[Index].Equals(Path, ESearchCase::CaseSensitive)
					|| TheatreVmPaths::IsProperDescendant(Order[Index], Path))
				{
					Prims.Remove(Order[Index]);
					Order.RemoveAt(Index);
				}
			}
			return *this;
		}

		/** Rewrites Path + descendants (cross-parent moves too); sibling order positions preserved. */
		FTestPrimSource& RenamePrim(const FString& OldPath, const FString& NewPath)
		{
			for (FString& Entry : Order)
			{
				if (Entry.Equals(OldPath, ESearchCase::CaseSensitive)
					|| TheatreVmPaths::IsProperDescendant(Entry, OldPath))
				{
					FPrimRead Read;
					Prims.RemoveAndCopyValue(Entry, Read);
					FString NewEntry = NewPath + Entry.Mid(OldPath.Len());
					Read.Path = NewEntry;
					Read.Name = FName(*TheatreVmPaths::LeafName(NewEntry));
					Prims.Add(NewEntry, MoveTemp(Read));
					Entry = MoveTemp(NewEntry);
				}
			}
			return *this;
		}

		FTestPrimSource& SetVisible(const FString& Path, bool bVisible)
		{
			Prims.FindChecked(Path).bComputedVisible = bVisible;
			return *this;
		}

		FTestPrimSource& SetType(const FString& Path, const FString& Type)
		{
			FPrimRead& Read = Prims.FindChecked(Path);
			Read.TypeName = FName(*Type);
			Read.bIsCamera = Type == TEXT("Camera");
			Read.bIsXformable = IsXformableTestType(Type);
			return *this;
		}

		FTestPrimSource& SetPayload(const FString& Path, bool bHasPayload, bool bLoaded)
		{
			FPrimRead& Read = Prims.FindChecked(Path);
			Read.bHasAuthoredPayloads = bHasPayload;
			Read.bPayloadLoaded = bLoaded;
			return *this;
		}

		FTestPrimSource& SetTagColor(const FString& Path, const FString& Key)
		{
			Prims.FindChecked(Path).TagColor = Key;
			return *this;
		}

		/**
		 * DELIBERATE invariant violation, for the defensive bIsXformable compare only: diverges
		 * bIsXformable from TypeName WITHOUT changing TypeName, so a node that still matches on
		 * (parent, name, type) — ADR-04 — can be made to disagree with its snapshot. Real USD
		 * cannot produce this; the compare in DeltaCompareFields exists so that if the matching
		 * rule is ever relaxed the field is signalled rather than going silently stale.
		 */
		FTestPrimSource& ForceXformableForTest(const FString& Path, bool bXformable)
		{
			Prims.FindChecked(Path).bIsXformable = bXformable;
			return *this;
		}

		virtual bool ReadPrim(FStringView Path, FPrimRead& Out) const override
		{
			if (const FPrimRead* Found = Prims.Find(FString(Path)))
			{
				Out = *Found;
				return true;
			}
			return false;
		}

		virtual void ReadChildren(FStringView Path, TArray<FPrimRead>& Out) const override
		{
			Out.Reset();
			const FString ParentPath(Path);
			for (const FString& Candidate : Order)
			{
				if (TheatreVmPaths::ParentPath(Candidate).Equals(ParentPath, ESearchCase::CaseSensitive))
				{
					Out.Add(Prims.FindChecked(Candidate));
				}
			}
		}

	private:
		TArray<FString> Order;
		UsdUtils::TCaseSensitiveStringMap<FPrimRead> Prims;
	};

	static int32 PhaseRank(EChangeType Type)
	{
		switch (Type)
		{
			case EChangeType::NodeRenamed:
			case EChangeType::NodeMoved: return 0;
			case EChangeType::NodeRemoved: return 1;
			case EChangeType::NodeAdded: return 2;
			case EChangeType::ChildrenReordered: return 3;
			case EChangeType::FieldsChanged: return 4;
			default: return 5;
		}
	}

	/** ADR-03 ordering rules 1-6, asserted on every batch every test sees. */
	static void ValidateOrderingRules(FAutomationTestBase& Test, const TArray<FChange>& Changes)
	{
		// Rule 1: StoreReset, if present, is the ONLY record in its batch.
		const bool bHasReset = Changes.ContainsByPredicate(
			[](const FChange& Change) { return Change.Type == EChangeType::StoreReset; });
		if (bHasReset)
		{
			Test.TestEqual(TEXT("Rule 1: StoreReset is alone in its batch"), Changes.Num(), 1);
			return;
		}

		// Rule 2: renames/moves → removes → adds → reorders → fields.
		int32 LastRank = -1;
		for (const FChange& Change : Changes)
		{
			const int32 Rank = PhaseRank(Change.Type);
			Test.TestTrue(TEXT("Rule 2: record phases are ordered (renames, removes, adds, reorders, fields)"), Rank >= LastRank);
			LastRank = FMath::Max(LastRank, Rank);
		}

		// Rule 3: NodeAdded parent-before-child.
		TSet<FNodeId> AllAdded;
		for (const FChange& Change : Changes)
		{
			if (Change.Type == EChangeType::NodeAdded)
			{
				AllAdded.Add(Change.Node);
			}
		}
		TSet<FNodeId> AddedSoFar;
		for (const FChange& Change : Changes)
		{
			if (Change.Type == EChangeType::NodeAdded)
			{
				if (AllAdded.Contains(Change.NewParent))
				{
					Test.TestTrue(TEXT("Rule 3: added parent precedes added child"), AddedSoFar.Contains(Change.NewParent));
				}
				AddedSoFar.Add(Change.Node);
			}
		}

		// Rule 5: at most one FieldsChanged per node.
		TSet<FNodeId> FieldNodes;
		for (const FChange& Change : Changes)
		{
			if (Change.Type == EChangeType::FieldsChanged)
			{
				bool bAlready = false;
				FieldNodes.Add(Change.Node, &bAlready);
				Test.TestFalse(TEXT("Rule 5: one FieldsChanged per node per batch"), bAlready);
			}
		}

		// Rule 6: no node appears as both NodeRemoved and NodeAdded.
		TSet<FNodeId> Removed;
		for (const FChange& Change : Changes)
		{
			if (Change.Type == EChangeType::NodeRemoved)
			{
				Removed.Add(Change.Node);
			}
		}
		for (const FNodeId Id : AllAdded)
		{
			Test.TestFalse(TEXT("Rule 6: a node is never removed and added in one batch"), Removed.Contains(Id));
		}
	}

	/**
	 * The identity-index invariant (armed suite-wide after the pass-2 two-phase remap fix):
	 * every live node's snapshot path resolves to its own ID, bijectively. The historical
	 * corruption (different-typed sibling name swap) left a live node unresolvable by path
	 * while PathToId still had the right SIZE-minus-one — hence the per-node check.
	 */
	static void ValidateIndexIntegrity(FAutomationTestBase& Test, const FTheatreVmTree& Tree)
	{
		Test.TestEqual(TEXT("Index invariant: PathToId and Nodes are the same size"), Tree.PathToId.Num(), Tree.Nodes.Num());
		for (const TPair<FNodeId, FNodeSnapshot>& Node : Tree.Nodes)
		{
			const FNodeId* Found = Tree.PathToId.Find(Node.Value.Path);
			Test.TestTrue(
				FString::Printf(TEXT("Index invariant: live node %llu's path '%s' resolves to its ID"),
					Node.Key, *Node.Value.Path),
				Found && *Found == Node.Key);
		}
	}

	static int32 CountType(const TArray<FChange>& Changes, EChangeType Type)
	{
		int32 Count = 0;
		for (const FChange& Change : Changes)
		{
			if (Change.Type == Type)
			{
				++Count;
			}
		}
		return Count;
	}

	static const FChange* FindByType(const TArray<FChange>& Changes, EChangeType Type, int32 Occurrence = 0)
	{
		for (const FChange& Change : Changes)
		{
			if (Change.Type == Type && Occurrence-- == 0)
			{
				return &Change;
			}
		}
		return nullptr;
	}

	/** Pure-reconciler fixture: standalone tree + synthetic source, no store machinery. */
	struct FReconcilerFixture
	{
		FAutomationTestBase& Test;
		FTheatreVmTree Tree;
		FTestPrimSource Source;

		explicit FReconcilerFixture(FAutomationTestBase& InTest)
			: Test(InTest)
		{
		}

		void BuildInitial()
		{
			FTheatreVmReconciler::ReconcileFullTree(Tree, Source);
			// MINOR-A: the index invariant is armed on full-tree paths too, not just on
			// scoped reconciles (Reconcile below).
			ValidateIndexIntegrity(Test, Tree);
		}

		FNodeId IdOf(const FString& Path) const
		{
			const FNodeId* Found = Tree.PathToId.Find(Path);
			return Found ? *Found : InvalidNodeId;
		}

		FTheatreVmReconcileOutcome Reconcile(FAutomationTestBase& InTest, FPendingChanges&& Pending)
		{
			FTheatreVmReconcileOutcome Outcome = FTheatreVmReconciler::Reconcile(Tree, Source, MoveTemp(Pending));
			ValidateOrderingRules(InTest, Outcome.Changes);
			ValidateIndexIntegrity(InTest, Tree);
			return Outcome;
		}
	};

	/**
	 * Expected-error registration for the ensureAlways tripwires. A handled ensure emits
	 * multiple log lines, and in this engine build the FORMATTED MESSAGE line is Verbose —
	 * invisible to expected-error matching, which only sees Error/Warning — while the
	 * scaffolding ("=== Handled ensure: ===", "Stack:", the callstack, blank separators)
	 * arrives as Errors. So: require the scaffolding at least once (Occurrences = 0 proves
	 * the ensure actually fired) and silently ignore the rest (Occurrences = -1) — the
	 * engine's own pattern for expected ensures (SSAMCoreTests.cpp:712-729).
	 * MessageFragment is registered too in case a future engine build logs it as an Error.
	 */
	static void ExpectVmEnsure(FAutomationTestBase& Test, const TCHAR* MessageFragment)
	{
		Test.AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, /*Occurrences*/ 0, /*IsRegex*/ false);
		Test.AddExpectedError(MessageFragment, EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ false);
		Test.AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ false);
		Test.AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ false);
		Test.AddExpectedError(TEXT("[Callstack]"), EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ false);
		// ensure emits blank Error lines as separators; "^$" as regex matches ONLY empty
		// lines (a plain-string Contains "" would swallow every error and mask real failures).
		Test.AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ true);
	}
}	 // namespace TheatreVmTest

#define THEATRE_VM_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// =====================================================================================
// Reconciler — structural matrix
// =====================================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerAddSingleChildTest,
	"Theatre.Vm.Reconciler.AddSingleChild", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerAddSingleChildTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/existing"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId ExistingId = Fx.IdOf(TEXT("/world/existing"));

	Fx.Source.AddPrim(TEXT("/world/added"), TEXT("Mesh"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/added"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Added = FindByType(Outcome.Changes, EChangeType::NodeAdded);
	if (TestNotNull(TEXT("NodeAdded emitted"), Added))
	{
		TestEqual(TEXT("Added under /world"), Added->NewParent, WorldId);
		TestEqual(TEXT("Added at index 1"), Added->IndexInParent, 1);
		TestEqual(TEXT("Fresh node resolves by path"), Fx.IdOf(TEXT("/world/added")), Added->Node);
		TestNotEqual(TEXT("Fresh ID minted"), Added->Node, ExistingId);
	}
	TestEqual(TEXT("Sibling ID untouched"), Fx.IdOf(TEXT("/world/existing")), ExistingId);
	TestEqual(TEXT("No removals collected"), Outcome.RemovedNodes.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerRemoveSingleChildTest,
	"Theatre.Vm.Reconciler.RemoveSingleChild", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerRemoveSingleChildTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId GeoId = Fx.IdOf(TEXT("/world/a/geo"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));

	Fx.Source.RemovePrim(TEXT("/world/a"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/a"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record (rule 4: descendants implied)"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
	if (TestNotNull(TEXT("NodeRemoved emitted"), Removed))
	{
		TestEqual(TEXT("Removed record targets the subtree root"), Removed->Node, AId);
	}
	TestEqual(TEXT("Removed path no longer resolves"), Fx.IdOf(TEXT("/world/a")), InvalidNodeId);
	TestEqual(TEXT("Descendant path no longer resolves"), Fx.IdOf(TEXT("/world/a/geo")), InvalidNodeId);
	TestEqual(TEXT("Sibling untouched"), Fx.IdOf(TEXT("/world/b")), BId);
	TestNotNull(TEXT("Removed root snapshot retained for the broadcast"), Outcome.RemovedNodes.Find(AId));
	TestNotNull(TEXT("Removed descendant snapshot retained for the broadcast"), Outcome.RemovedNodes.Find(GeoId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerRenameSingleChildHintTest,
	"Theatre.Vm.Reconciler.RenameSingleChildWithHint", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerRenameSingleChildHintTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/geo"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId GeoId = Fx.IdOf(TEXT("/world/a/geo"));

	Fx.Source.RenamePrim(TEXT("/world/a"), TEXT("/world/c"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/a"), TEXT("/world/c"));
	Pending.ResyncRoots.Add(TEXT("/world/a"));	  // real notices resync both halves
	Pending.ResyncRoots.Add(TEXT("/world/c"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Renamed = FindByType(Outcome.Changes, EChangeType::NodeRenamed);
	if (TestNotNull(TEXT("NodeRenamed emitted"), Renamed))
	{
		TestEqual(TEXT("Renamed node keeps its ID"), Renamed->Node, AId);
		TestEqual(TEXT("OldPath"), Renamed->OldPath, FString(TEXT("/world/a")));
		TestEqual(TEXT("NewPath"), Renamed->NewPath, FString(TEXT("/world/c")));
		TestTrue(TEXT("Hint-driven identity is certain"), Renamed->bIdentityCertain);
	}
	TestEqual(TEXT("ID survives at the new path"), Fx.IdOf(TEXT("/world/c")), AId);
	TestEqual(TEXT("Descendant prefix rewritten"), Fx.IdOf(TEXT("/world/c/geo")), GeoId);
	TestEqual(TEXT("Old path dead"), Fx.IdOf(TEXT("/world/a")), InvalidNodeId);
	TestEqual(TEXT("Snapshot name follows the rename"), Fx.Tree.Nodes.FindChecked(AId).Name, FName(TEXT("c")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerRenameDuplicatePrefixSiblingsTest,
	"Theatre.Vm.Reconciler.RenameWithDuplicateSiblingNames", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerRenameDuplicatePrefixSiblingsTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Sibling names where one is a prefix of the other — the classic descendant-rewrite
	// corruption trap (/world/Rock must never drag /world/Rock2 along).
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/Rock"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/Rock/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/Rock2"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/Rock2/geo"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId RockId = Fx.IdOf(TEXT("/world/Rock"));
	const FNodeId RockGeoId = Fx.IdOf(TEXT("/world/Rock/geo"));
	const FNodeId Rock2Id = Fx.IdOf(TEXT("/world/Rock2"));
	const FNodeId Rock2GeoId = Fx.IdOf(TEXT("/world/Rock2/geo"));

	Fx.Source.RenamePrim(TEXT("/world/Rock"), TEXT("/world/Rock3"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/Rock"), TEXT("/world/Rock3"));
	Pending.ResyncRoots.Add(TEXT("/world/Rock"));
	Pending.ResyncRoots.Add(TEXT("/world/Rock3"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one NodeRenamed"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 1);
	TestEqual(TEXT("No structural fallout"), Outcome.Changes.Num(), 1);
	TestEqual(TEXT("Renamed subtree survives"), Fx.IdOf(TEXT("/world/Rock3")), RockId);
	TestEqual(TEXT("Renamed descendant survives"), Fx.IdOf(TEXT("/world/Rock3/geo")), RockGeoId);
	TestEqual(TEXT("Prefix sibling untouched"), Fx.IdOf(TEXT("/world/Rock2")), Rock2Id);
	TestEqual(TEXT("Prefix sibling's descendant untouched"), Fx.IdOf(TEXT("/world/Rock2/geo")), Rock2GeoId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerSameParentRenameOrdinalTest,
	"Theatre.Vm.Reconciler.SameParentRenameWithoutHints", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerSameParentRenameOrdinalTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/A"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/B"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/slot/A"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/slot/B"));

	// A coarse resync with no hints — e.g. an external edit — where A became C in place.
	Fx.Source.RenamePrim(TEXT("/world/slot/A"), TEXT("/world/slot/C"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/slot"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Renamed = FindByType(Outcome.Changes, EChangeType::NodeRenamed);
	if (TestNotNull(TEXT("Ordinal matching emitted NodeRenamed"), Renamed))
	{
		TestEqual(TEXT("ID preserved via (TypeName, ordinal)"), Renamed->Node, AId);
		TestEqual(TEXT("OldPath"), Renamed->OldPath, FString(TEXT("/world/slot/A")));
		TestEqual(TEXT("NewPath"), Renamed->NewPath, FString(TEXT("/world/slot/C")));
		TestFalse(TEXT("Reconciler-matched identity is NOT certain"), Renamed->bIdentityCertain);
	}
	TestEqual(TEXT("ID survives at new path"), Fx.IdOf(TEXT("/world/slot/C")), AId);
	TestEqual(TEXT("Pass-1 sibling untouched"), Fx.IdOf(TEXT("/world/slot/B")), BId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerDuplicateTypeSiblingsOrdinalTest,
	"Theatre.Vm.Reconciler.DuplicateTypeSiblingsOrdinalPairing", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerDuplicateTypeSiblingsOrdinalTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The genuinely ambiguous flavor of the plan's "duplicate sibling names" case: USD
	// forbids literally identical sibling names, so the ambiguity that matters is siblings
	// of the SAME TYPE, indistinguishable to pass-2 except by ordinal. Both rename in one
	// coarse resync with no hints; the greedy (TypeName, ordinal) pairing must map them in
	// sibling order — deterministically, with no cross-pairing, no remove+add fallout, and
	// no ID corruption on the differently-typed pass-1 sibling between them.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/A"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/A/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/slot/mid"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/slot/B"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/slot/A"));
	const FNodeId AGeoId = Fx.IdOf(TEXT("/world/slot/A/geo"));
	const FNodeId MidId = Fx.IdOf(TEXT("/world/slot/mid"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/slot/B"));

	Fx.Source.RenamePrim(TEXT("/world/slot/A"), TEXT("/world/slot/X"));
	Fx.Source.RenamePrim(TEXT("/world/slot/B"), TEXT("/world/slot/Y"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/slot"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Two NodeRenamed records"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 2);
	TestEqual(TEXT("No structural fallout"), Outcome.Changes.Num(), 2);
	for (const TheatreVm::FChange& Change : Outcome.Changes)
	{
		TestFalse(TEXT("Ordinal-matched identity is NOT certain"), Change.bIdentityCertain);
	}

	// Ordinal pairing follows sibling order: first unmatched Xform (A) → first unmatched
	// new Xform (X), second (B) → second (Y). Never A→Y / B→X.
	TestEqual(TEXT("First same-type sibling keeps its ID at the first new path"), Fx.IdOf(TEXT("/world/slot/X")), AId);
	TestEqual(TEXT("Second same-type sibling keeps its ID at the second new path"), Fx.IdOf(TEXT("/world/slot/Y")), BId);
	TestEqual(TEXT("Descendant follows its ordinal-matched parent"), Fx.IdOf(TEXT("/world/slot/X/geo")), AGeoId);
	TestEqual(TEXT("Differently-typed sibling pass-1 matched, untouched"), Fx.IdOf(TEXT("/world/slot/mid")), MidId);
	TestEqual(TEXT("Old paths dead"), Fx.IdOf(TEXT("/world/slot/A")), InvalidNodeId);
	TestEqual(TEXT("Old paths dead (second)"), Fx.IdOf(TEXT("/world/slot/B")), InvalidNodeId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerCrossParentHintMoveTest,
	"Theatre.Vm.Reconciler.CrossParentRenameHintIsNodeMoved", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerCrossParentHintMoveTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/X"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/a/X/rig"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));
	const FNodeId XId = Fx.IdOf(TEXT("/world/a/X"));
	const FNodeId RigId = Fx.IdOf(TEXT("/world/a/X/rig"));

	Fx.Source.RenamePrim(TEXT("/world/a/X"), TEXT("/world/b/X"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/a/X"), TEXT("/world/b/X"));
	Pending.ResyncRoots.Add(TEXT("/world/a/X"));
	Pending.ResyncRoots.Add(TEXT("/world/b/X"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	// M2 ruling: a cross-parent hint is a NodeMoved, never remove+add.
	TestEqual(TEXT("No NodeRemoved"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 0);
	TestEqual(TEXT("No NodeAdded"), CountType(Outcome.Changes, EChangeType::NodeAdded), 0);
	TestEqual(TEXT("Exactly one NodeMoved"), CountType(Outcome.Changes, EChangeType::NodeMoved), 1);
	// MINOR-B: pin the whole batch to that one record — a spurious ChildrenReordered (the
	// destination is empty here, so the append position is already stage order) must not
	// pass silently.
	TestEqual(TEXT("Exactly one record in the batch"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Moved = FindByType(Outcome.Changes, EChangeType::NodeMoved);
	if (TestNotNull(TEXT("NodeMoved emitted"), Moved))
	{
		TestEqual(TEXT("ID preserved"), Moved->Node, XId);
		TestEqual(TEXT("OldParent"), Moved->OldParent, AId);
		TestEqual(TEXT("NewParent"), Moved->NewParent, BId);
		TestEqual(TEXT("OldPath"), Moved->OldPath, FString(TEXT("/world/a/X")));
		TestEqual(TEXT("NewPath"), Moved->NewPath, FString(TEXT("/world/b/X")));
		TestTrue(TEXT("Hint-driven identity is certain"), Moved->bIdentityCertain);
	}
	TestEqual(TEXT("ID survives at the new path"), Fx.IdOf(TEXT("/world/b/X")), XId);
	TestEqual(TEXT("Descendant prefix rewritten"), Fx.IdOf(TEXT("/world/b/X/rig")), RigId);
	TestEqual(TEXT("Snapshot parent updated"), Fx.Tree.Nodes.FindChecked(XId).Parent, BId);
	TestTrue(TEXT("New parent's child list contains the node"), Fx.Tree.ChildrenById.FindChecked(BId).Contains(XId));
	TestFalse(TEXT("Old parent's child list released the node"), Fx.Tree.ChildrenById.FindChecked(AId).Contains(XId));

	// Review MAJOR-1 regression: POPULATED destination parent where the moved node does NOT
	// belong at the end. The hint's read-free remap appends to the new parent's child array,
	// and the notice stream resyncs the moved prim's old/new paths — never the new parent —
	// so the reconciler itself must inject the new parent as a resync root: the two-pass
	// reconcile then rebuilds the child array in stage order (pass 1 matches everything,
	// zero identity churn) and emits ChildrenReordered in the SAME batch because the append
	// position was wrong.
	{
		FReconcilerFixture Fx2(*this);
		Fx2.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
		Fx2.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
		Fx2.Source.AddPrim(TEXT("/world/a/X"), TEXT("Camera"));
		Fx2.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
		Fx2.Source.AddPrim(TEXT("/world/b/z1"), TEXT("Xform"));
		Fx2.Source.AddPrim(TEXT("/world/b/z2"), TEXT("Xform"));
		Fx2.BuildInitial();

		const FNodeId X2Id = Fx2.IdOf(TEXT("/world/a/X"));
		const FNodeId B2Id = Fx2.IdOf(TEXT("/world/b"));
		const FNodeId Z1Id = Fx2.IdOf(TEXT("/world/b/z1"));
		const FNodeId Z2Id = Fx2.IdOf(TEXT("/world/b/z2"));

		// X's stage-order slot under /world/b PRECEDES z1/z2 (the synthetic source keeps a
		// renamed entry's original position), so the hint's append lands it at the wrong end.
		Fx2.Source.RenamePrim(TEXT("/world/a/X"), TEXT("/world/b/X"));

		FPendingChanges Pending2;
		Pending2.RenameHints.Emplace(TEXT("/world/a/X"), TEXT("/world/b/X"));
		Pending2.ResyncRoots.Add(TEXT("/world/a/X"));
		Pending2.ResyncRoots.Add(TEXT("/world/b/X"));
		const FTheatreVmReconcileOutcome Outcome2 = Fx2.Reconcile(*this, MoveTemp(Pending2));

		TestEqual(TEXT("One NodeMoved"), CountType(Outcome2.Changes, EChangeType::NodeMoved), 1);
		TestEqual(TEXT("One ChildrenReordered on the new parent"),
			CountType(Outcome2.Changes, EChangeType::ChildrenReordered), 1);
		TestEqual(TEXT("No other records (injected parent resync causes zero identity churn)"), Outcome2.Changes.Num(), 2);

		const TheatreVm::FChange* Moved2 = FindByType(Outcome2.Changes, EChangeType::NodeMoved);
		const TheatreVm::FChange* Reordered2 = FindByType(Outcome2.Changes, EChangeType::ChildrenReordered);
		if (TestNotNull(TEXT("Moved emitted"), Moved2) && TestNotNull(TEXT("Reordered emitted"), Reordered2))
		{
			TestEqual(TEXT("Moved node"), Moved2->Node, X2Id);
			// Positional truth (ADR-03): at the NodeMoved's position the node IS appended at
			// the end (index 2); the ChildrenReordered later in the same batch settles the
			// real stage order.
			TestEqual(TEXT("IndexInParent true at the record's position (appended)"), Moved2->IndexInParent, 2);
			TestEqual(TEXT("Reorder targets the NEW parent"), Reordered2->Node, B2Id);
		}
		const TArray<FNodeId> ExpectedOrder{X2Id, Z1Id, Z2Id};
		TestEqual(TEXT("New parent's child array ends in stage order, not append order"),
			Fx2.Tree.ChildrenById.FindChecked(B2Id), ExpectedOrder);
		TestEqual(TEXT("Identity preserved through the order fix"), Fx2.IdOf(TEXT("/world/b/X")), X2Id);
	}
	return true;
}

// Migration step 5 (ADR-06 §B) — recorded coverage gap closed: a cross-parent rename hint
// whose destination parent exists but was never materialized (TheatreVmReconciler.cpp
// TryApplyRenameHint's "New parent exists but its children were never materialized" guard,
// ~line 395) must drop the hint and let the resync at the OLD path remove the node
// honestly — never hang it under the unmaterialized parent (that would violate the
// lazy-children invariant the whole reconciler defends elsewhere). Production never
// produces an "existing node, never-materialized children" state today (AddSubtree still
// materializes eagerly — see the caveat in TheatreVmBinding.h), so this is a deliberate
// white-box construction: BuildInitial materializes /world/b normally, then the test
// erases its ChildrenById entry directly to simulate "children never read", exactly the
// state FTheatreVmTree's own doc comment defines as the lazy-children convention.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerCrossParentHintIntoUnmaterializedParentTest,
	"Theatre.Vm.Reconciler.CrossParentHintIntoUnmaterializedParentDropsHonestly", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerCrossParentHintIntoUnmaterializedParentTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/X"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b/existing"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));
	const FNodeId XId = Fx.IdOf(TEXT("/world/a/X"));
	const FNodeId ExistingId = Fx.IdOf(TEXT("/world/b/existing"));
	TestNotEqual(TEXT("Precondition: /world/b/existing resolved by BuildInitial"), ExistingId, InvalidNodeId);

	// Simulate "/world/b's children were never materialized" (the state step 5's
	// materialization holds anticipate but production never yet produces — see caveat).
	// The FTheatreVmTree doc comment defines an ABSENT ChildrenById key as exactly this.
	Fx.Tree.ChildrenById.Remove(BId);

	Fx.Source.RenamePrim(TEXT("/world/a/X"), TEXT("/world/b/X"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/a/X"), TEXT("/world/b/X"));
	Pending.ResyncRoots.Add(TEXT("/world/a/X"));
	Pending.ResyncRoots.Add(TEXT("/world/b/X"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	// The hint is dropped (destination unmaterialized) — no NodeMoved, no phantom NodeAdded
	// under /world/b. The old-path resync removes X honestly.
	TestEqual(TEXT("No NodeMoved (hint dropped)"), CountType(Outcome.Changes, EChangeType::NodeMoved), 0);
	TestEqual(TEXT("No NodeAdded (never hung under the unmaterialized parent)"), CountType(Outcome.Changes, EChangeType::NodeAdded), 0);
	TestEqual(TEXT("Exactly one NodeRemoved"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 1);
	TestEqual(TEXT("Exactly one record in the batch"), Outcome.Changes.Num(), 1);

	const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
	if (TestNotNull(TEXT("NodeRemoved emitted"), Removed))
	{
		TestEqual(TEXT("Removed node is X"), Removed->Node, XId);
	}

	TestFalse(TEXT("X's node is gone"), Fx.Tree.Nodes.Contains(XId));
	TestEqual(TEXT("Neither old nor new path resolves"), Fx.IdOf(TEXT("/world/a/X")), InvalidNodeId);
	TestEqual(TEXT("New path never materialized"), Fx.IdOf(TEXT("/world/b/X")), InvalidNodeId);
	TestFalse(TEXT("X is gone from /world/a's children"), Fx.Tree.ChildrenById.FindChecked(AId).Contains(XId));
	// The lazy invariant holds: /world/b stays unmaterialized — no phantom row appeared, and
	// the reconciler never enumerated below it (ReconcileChildren's early-return guard).
	TestNull(TEXT("/world/b's children remain unmaterialized (no phantom materialize-on-touch)"),
		Fx.Tree.ChildrenById.Find(BId));
	TestTrue(TEXT("/world/b/existing untouched (never enumerated)"),
		Fx.Tree.Nodes.Contains(ExistingId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerAncestorDescendantRenameTest,
	"Theatre.Vm.Reconciler.AncestorAndDescendantRenamePositional", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerAncestorDescendantRenameTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Ops: rename /A → /B, then /B/c → /B/d, hints delivered in BOTH arrival orders (the
	// notice map's iteration order is not contractual). Records must be positional per
	// ADR-03: each record's OldPath resolves against a mirror that applied all earlier
	// records.
	for (int32 ArrivalOrder = 0; ArrivalOrder < 2; ++ArrivalOrder)
	{
		FReconcilerFixture Fx(*this);
		Fx.Source.AddPrim(TEXT("/A"), TEXT("Xform"));
		Fx.Source.AddPrim(TEXT("/A/c"), TEXT("Xform"));
		Fx.Source.AddPrim(TEXT("/A/c/leaf"), TEXT("Mesh"));
		Fx.BuildInitial();

		const FNodeId AId = Fx.IdOf(TEXT("/A"));
		const FNodeId CId = Fx.IdOf(TEXT("/A/c"));
		const FNodeId LeafId = Fx.IdOf(TEXT("/A/c/leaf"));

		Fx.Source.RenamePrim(TEXT("/A"), TEXT("/B"));
		Fx.Source.RenamePrim(TEXT("/B/c"), TEXT("/B/d"));

		FPendingChanges Pending;
		if (ArrivalOrder == 0)
		{
			Pending.RenameHints.Emplace(TEXT("/A"), TEXT("/B"));
			Pending.RenameHints.Emplace(TEXT("/B/c"), TEXT("/B/d"));
		}
		else
		{
			Pending.RenameHints.Emplace(TEXT("/B/c"), TEXT("/B/d"));
			Pending.RenameHints.Emplace(TEXT("/A"), TEXT("/B"));
		}
		Pending.ResyncRoots.Add(TEXT("/A"));
		Pending.ResyncRoots.Add(TEXT("/B"));
		Pending.ResyncRoots.Add(TEXT("/B/c"));
		Pending.ResyncRoots.Add(TEXT("/B/d"));

		const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

		TestEqual(TEXT("Exactly two rename records"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 2);
		TestEqual(TEXT("No structural fallout"), Outcome.Changes.Num(), 2);

		// Positional replay: a path-mirroring consumer applying records in order must find
		// every OldPath live and end at the true final paths.
		TSet<FString> Mirror;
		Mirror.Add(TEXT("/A"));
		Mirror.Add(TEXT("/A/c"));
		Mirror.Add(TEXT("/A/c/leaf"));
		for (const TheatreVm::FChange& Change : Outcome.Changes)
		{
			if (Change.Type != EChangeType::NodeRenamed)
			{
				continue;
			}
			TestTrue(FString::Printf(TEXT("Positional OldPath '%s' resolves at its record position"), *Change.OldPath),
				Mirror.Contains(Change.OldPath));
			TArray<FString> Rewritten;
			for (const FString& Path : Mirror)
			{
				if (Path.Equals(Change.OldPath, ESearchCase::CaseSensitive)
					|| TheatreVmPaths::IsProperDescendant(Path, Change.OldPath))
				{
					Rewritten.Add(Path);
				}
			}
			for (const FString& Path : Rewritten)
			{
				Mirror.Remove(Path);
				Mirror.Add(Change.NewPath + Path.Mid(Change.OldPath.Len()));
			}
		}
		TestTrue(TEXT("Mirror ends at /B"), Mirror.Contains(TEXT("/B")));
		TestTrue(TEXT("Mirror ends at /B/d"), Mirror.Contains(TEXT("/B/d")));
		TestTrue(TEXT("Mirror ends at /B/d/leaf"), Mirror.Contains(TEXT("/B/d/leaf")));

		TestEqual(TEXT("Ancestor ID survives"), Fx.IdOf(TEXT("/B")), AId);
		TestEqual(TEXT("Descendant ID survives"), Fx.IdOf(TEXT("/B/d")), CId);
		TestEqual(TEXT("Leaf ID survives"), Fx.IdOf(TEXT("/B/d/leaf")), LeafId);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerMixedSubtreeResyncTest,
	"Theatre.Vm.Reconciler.SubtreeResyncMixedAddRemoveMatch", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerMixedSubtreeResyncTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/A"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/B"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/slot/C"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/slot/C/geo"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId SlotId = Fx.IdOf(TEXT("/world/slot"));
	const FNodeId AId = Fx.IdOf(TEXT("/world/slot/A"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/slot/B"));
	const FNodeId CId = Fx.IdOf(TEXT("/world/slot/C"));
	const FNodeId CGeoId = Fx.IdOf(TEXT("/world/slot/C/geo"));

	// B (Mesh) vanishes, D (Camera) appears — distinct types so ordinal matching cannot
	// (and must not) pair them.
	Fx.Source.RemovePrim(TEXT("/world/slot/B"));
	Fx.Source.AddPrim(TEXT("/world/slot/D"), TEXT("Camera"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/slot"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("One NodeRemoved"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 1);
	TestEqual(TEXT("One NodeAdded"), CountType(Outcome.Changes, EChangeType::NodeAdded), 1);
	TestEqual(TEXT("No renames"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 0);
	TestEqual(TEXT("No reorder (relative order of survivors unchanged)"),
		CountType(Outcome.Changes, EChangeType::ChildrenReordered), 0);

	const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
	const TheatreVm::FChange* Added = FindByType(Outcome.Changes, EChangeType::NodeAdded);
	if (TestNotNull(TEXT("Removed"), Removed) && TestNotNull(TEXT("Added"), Added))
	{
		TestEqual(TEXT("B removed"), Removed->Node, BId);
		TestEqual(TEXT("D under slot"), Added->NewParent, SlotId);
		TestEqual(TEXT("D at index 2"), Added->IndexInParent, 2);
		TestNotEqual(TEXT("D got a fresh ID"), Added->Node, BId);
	}
	TestEqual(TEXT("A matched"), Fx.IdOf(TEXT("/world/slot/A")), AId);
	TestEqual(TEXT("C matched"), Fx.IdOf(TEXT("/world/slot/C")), CId);
	TestEqual(TEXT("C's child untouched"), Fx.IdOf(TEXT("/world/slot/C/geo")), CGeoId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerCopyDeleteReparentTest,
	"Theatre.Vm.Reconciler.CopyDeleteReparentIsHonestRemoveAdd", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerCopyDeleteReparentTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/X"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/a/X/rig"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId OldXId = Fx.IdOf(TEXT("/world/a/X"));
	const FNodeId OldRigId = Fx.IdOf(TEXT("/world/a/X/rig"));

	// Copy-spec + delete reparent: indistinguishable from remove+add at the Sdf level
	// (de-risk §2.3) — NO rename hint arrives. The honest outcome is remove+add with a
	// fresh ID (ADR-04 honest failure case).
	Fx.Source.RenamePrim(TEXT("/world/a/X"), TEXT("/world/b/X"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/a/X"));
	Pending.ResyncRoots.Add(TEXT("/world/b/X"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("No NodeMoved without a hint"), CountType(Outcome.Changes, EChangeType::NodeMoved), 0);
	TestEqual(TEXT("One NodeRemoved"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 1);
	TestTrue(TEXT("Adds present (subtree re-added)"), CountType(Outcome.Changes, EChangeType::NodeAdded) >= 1);

	const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
	if (TestNotNull(TEXT("Removed"), Removed))
	{
		TestEqual(TEXT("Old node removed"), Removed->Node, OldXId);
	}
	const FNodeId NewXId = Fx.IdOf(TEXT("/world/b/X"));
	TestNotEqual(TEXT("Fresh ID at the destination"), NewXId, OldXId);
	TestNotEqual(TEXT("Destination exists"), NewXId, InvalidNodeId);
	TestNotNull(TEXT("Old subtree snapshots retained for the broadcast"), Outcome.RemovedNodes.Find(OldXId));
	TestNotNull(TEXT("Old descendant snapshot retained"), Outcome.RemovedNodes.Find(OldRigId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerResyncFieldDeltasOnlyTest,
	"Theatre.Vm.Reconciler.PropertyPathResyncEmitsFieldsOnly", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerResyncFieldDeltasOnlyTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Epic upgrades visibility info-changes to property-path resyncs; the step-3 collector
	// maps those to a resync at the owning prim. A structurally-unchanged resync must emit
	// ONLY field deltas — never structural records.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/geo"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/geo/mesh"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId GeoId = Fx.IdOf(TEXT("/world/geo"));
	const FNodeId MeshId = Fx.IdOf(TEXT("/world/geo/mesh"));

	Fx.Source.SetVisible(TEXT("/world/geo"), false);
	Fx.Source.SetVisible(TEXT("/world/geo/mesh"), false);

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/geo"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Only FieldsChanged records"), CountType(Outcome.Changes, EChangeType::FieldsChanged), Outcome.Changes.Num());
	TestEqual(TEXT("Two field records"), Outcome.Changes.Num(), 2);
	for (const TheatreVm::FChange& Change : Outcome.Changes)
	{
		TestTrue(TEXT("ComputedVisible flagged"), EnumHasAnyFlags(Change.Fields, ENodeField::ComputedVisible));
	}
	TestEqual(TEXT("IDs stable"), Fx.IdOf(TEXT("/world/geo")), GeoId);
	TestEqual(TEXT("Child ID stable"), Fx.IdOf(TEXT("/world/geo/mesh")), MeshId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerVisibilityCascadeTest,
	"Theatre.Vm.Reconciler.VisibilityInfoChangeCascadesWithoutStructure", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerVisibilityCascadeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The ADR-07 downgrade classification: a ComputedVisible info change (the input shape
	// step 4's collector downgrade will produce) is a pruned field cascade — flipped nodes
	// get FieldsChanged, pinned nodes stop the descent, and NO structural reconcile runs.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/grp"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/grp/a"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/grp/a/deep"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/grp/b"), TEXT("Mesh"), /*bVisible*/ false);	  // own-invisible: pinned
	Fx.BuildInitial();

	const FNodeId GrpId = Fx.IdOf(TEXT("/world/grp"));
	const FNodeId AId = Fx.IdOf(TEXT("/world/grp/a"));
	const FNodeId DeepId = Fx.IdOf(TEXT("/world/grp/a/deep"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/grp/b"));

	// grp turns invisible; resolved visibility flips for grp, a, deep. b was already
	// invisible (own opinion) — its resolved value is unchanged and must emit nothing.
	Fx.Source.SetVisible(TEXT("/world/grp"), false);
	Fx.Source.SetVisible(TEXT("/world/grp/a"), false);
	Fx.Source.SetVisible(TEXT("/world/grp/a/deep"), false);

	FPendingChanges Pending;
	Pending.InfoChanges.Add(TEXT("/world/grp"), ENodeField::ComputedVisible);
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Only FieldsChanged records"), CountType(Outcome.Changes, EChangeType::FieldsChanged), Outcome.Changes.Num());
	TestEqual(TEXT("Exactly the flipped nodes"), Outcome.Changes.Num(), 3);

	TSet<FNodeId> Flipped;
	for (const TheatreVm::FChange& Change : Outcome.Changes)
	{
		TestEqual(TEXT("ComputedVisible only"), Change.Fields, ENodeField::ComputedVisible);
		Flipped.Add(Change.Node);
	}
	TestTrue(TEXT("grp flipped"), Flipped.Contains(GrpId));
	TestTrue(TEXT("a flipped"), Flipped.Contains(AId));
	TestTrue(TEXT("deep flipped"), Flipped.Contains(DeepId));
	TestFalse(TEXT("pinned node emitted nothing"), Flipped.Contains(BId));
	TestFalse(TEXT("Snapshot updated"), Fx.Tree.Nodes.FindChecked(GrpId).bComputedVisible);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerInfoSubsumedByResyncTest,
	"Theatre.Vm.Reconciler.InfoChangeSubsumedByResyncRoot", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerInfoSubsumedByResyncTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/x"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/x/y"), TEXT("Mesh"));
	Fx.BuildInitial();

	Fx.Source.SetVisible(TEXT("/world/x"), false);
	Fx.Source.SetVisible(TEXT("/world/x/y"), false);

	// The same prim arrives both as a resync root and as an info change (Epic's converter
	// can produce both shapes for one edit): rule 5 demands single coalesced records.
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/x"));
	Pending.InfoChanges.Add(TEXT("/world/x"), ENodeField::ComputedVisible);
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Two field records, no duplicates"), Outcome.Changes.Num(), 2);
	TestEqual(TEXT("All FieldsChanged"), CountType(Outcome.Changes, EChangeType::FieldsChanged), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerNestedRootsNormalizedTest,
	"Theatre.Vm.Reconciler.NestedResyncRootsNormalized", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerNestedRootsNormalizedTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Nested roots in one drain — an ancestor root covering queued descendant roots. TSet
	// iteration order is NOT contractual, so the same set is exercised in BOTH insertion
	// orders (small TSets iterate in insertion order): normalization must reach the same
	// outcome either way, emitting each change exactly once.
	const TArray<TArray<FString>> InsertionOrders = {
		{TEXT("/world"), TEXT("/world/a"), TEXT("/world/a/geo")},
		{TEXT("/world/a/geo"), TEXT("/world/a"), TEXT("/world")}};
	for (const TArray<FString>& InsertionOrder : InsertionOrders)
	{
		FReconcilerFixture Fx(*this);
		Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
		Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
		Fx.Source.AddPrim(TEXT("/world/a/geo"), TEXT("Mesh"));
		Fx.BuildInitial();

		const FNodeId GeoId = Fx.IdOf(TEXT("/world/a/geo"));

		Fx.Source.RemovePrim(TEXT("/world/a/geo"));

		FPendingChanges Pending;
		for (const FString& Root : InsertionOrder)
		{
			Pending.ResyncRoots.Add(Root);
		}
		const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

		TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
		const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
		if (TestNotNull(TEXT("Single NodeRemoved"), Removed))
		{
			TestEqual(TEXT("geo removed once"), Removed->Node, GeoId);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerEmptyTreeAndRootLossTest,
	"Theatre.Vm.Reconciler.EmptyTreeNoOpAndRootLossReset", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerEmptyTreeAndRootLossTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// (a) Scoped reconcile against a tree that never attached: every pending shape must
	// no-op deterministically (the "no tree at all — nothing to scope against" path).
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/a"));
	Pending.RenameHints.Emplace(TEXT("/world/a"), TEXT("/world/b"));
	Pending.InfoChanges.Add(TEXT("/world/a"), ENodeField::ComputedVisible);
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Empty tree: zero records"), Outcome.Changes.Num(), 0);
	TestEqual(TEXT("Empty tree: zero removed snapshots"), Outcome.RemovedNodes.Num(), 0);
	TestEqual(TEXT("Tree still empty"), Fx.Tree.Nodes.Num(), 0);
	TestEqual(TEXT("Root still invalid"), Fx.Tree.RootId, InvalidNodeId);

	// (b) Full-tree reconcile whose root read fails (source lost its stage): the tree
	// empties without crashing...
	Fx.BuildInitial();
	TSet<FNodeId> OldIds;
	for (const TPair<FNodeId, FNodeSnapshot>& Node : Fx.Tree.Nodes)
	{
		OldIds.Add(Node.Key);
	}
	TestTrue(TEXT("Tree built before the root loss"), OldIds.Num() > 0);

	Fx.Source.RemovePrim(TEXT("/"));
	FTheatreVmReconciler::ReconcileFullTree(Fx.Tree, Fx.Source);
	ValidateIndexIntegrity(*this, Fx.Tree);	   // MINOR-A: armed on the direct full-tree path too
	TestEqual(TEXT("Root loss empties the tree"), Fx.Tree.Nodes.Num(), 0);
	TestEqual(TEXT("Root invalid after the loss"), Fx.Tree.RootId, InvalidNodeId);

	// ...and the ID counter deliberately survives the discard: a rebuild mints only fresh
	// IDs — never reused within a store's lifetime (R2/ADR-04).
	Fx.Source.AddPrim(TEXT("/"), TEXT(""));
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.BuildInitial();
	TestTrue(TEXT("Tree rebuilt"), Fx.Tree.Nodes.Num() > 0);
	for (const TPair<FNodeId, FNodeSnapshot>& Node : Fx.Tree.Nodes)
	{
		TestFalse(TEXT("No ID reuse after a tree discard"), OldIds.Contains(Node.Key));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerRootOnlyStageTest,
	"Theatre.Vm.Reconciler.RootOnlyStageFirstAndLastChild", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerRootOnlyStageTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Root-only stage (pseudo-root, zero children) — the smallest attachable tree.
	FReconcilerFixture Fx(*this);
	Fx.BuildInitial();

	const FNodeId RootId = Fx.Tree.RootId;
	TestNotEqual(TEXT("Pseudo-root materialized"), RootId, InvalidNodeId);
	TestEqual(TEXT("Exactly the pseudo-root"), Fx.Tree.Nodes.Num(), 1);
	TestTrue(TEXT("Root children materialized (empty array, not absent key)"), Fx.Tree.ChildrenById.Contains(RootId));
	TestTrue(TEXT("Root flagged as pseudo-root"), Fx.Tree.Nodes.FindChecked(RootId).bIsPseudoRoot);

	// Same-stage full reset on a root-only tree: the root ID survives.
	FTheatreVmReconciler::ReconcileFullTree(Fx.Tree, Fx.Source);
	ValidateIndexIntegrity(*this, Fx.Tree);	   // MINOR-A: armed on the direct full-tree path too
	TestEqual(TEXT("Root ID survives a same-stage reset"), Fx.Tree.RootId, RootId);

	// The stage's first child arrives.
	Fx.Source.AddPrim(TEXT("/first"), TEXT("Xform"));
	FPendingChanges AddPending;
	AddPending.ResyncRoots.Add(TEXT("/first"));
	const FTheatreVmReconcileOutcome AddOutcome = Fx.Reconcile(*this, MoveTemp(AddPending));

	TestEqual(TEXT("One record for the first child"), AddOutcome.Changes.Num(), 1);
	const TheatreVm::FChange* Added = FindByType(AddOutcome.Changes, EChangeType::NodeAdded);
	if (TestNotNull(TEXT("NodeAdded emitted"), Added))
	{
		TestEqual(TEXT("Under the pseudo-root"), Added->NewParent, RootId);
		TestEqual(TEXT("At index 0"), Added->IndexInParent, 0);
	}
	const FNodeId FirstId = Fx.IdOf(TEXT("/first"));
	TestNotEqual(TEXT("First child resolves"), FirstId, InvalidNodeId);

	// The stage's last child leaves: back to root-only, root ID stable throughout.
	Fx.Source.RemovePrim(TEXT("/first"));
	FPendingChanges RemovePending;
	RemovePending.ResyncRoots.Add(TEXT("/first"));
	const FTheatreVmReconcileOutcome RemoveOutcome = Fx.Reconcile(*this, MoveTemp(RemovePending));

	TestEqual(TEXT("One record for the last child"), RemoveOutcome.Changes.Num(), 1);
	const TheatreVm::FChange* Removed = FindByType(RemoveOutcome.Changes, EChangeType::NodeRemoved);
	if (TestNotNull(TEXT("NodeRemoved emitted"), Removed))
	{
		TestEqual(TEXT("The first child removed"), Removed->Node, FirstId);
	}
	TestEqual(TEXT("Back to root-only"), Fx.Tree.Nodes.Num(), 1);
	TestEqual(TEXT("Root ID stable"), Fx.Tree.RootId, RootId);
	TestEqual(TEXT("Root child list empty again"), Fx.Tree.ChildrenById.FindChecked(RootId).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerChildrenReorderedTest,
	"Theatre.Vm.Reconciler.SurvivorOrderChangeEmitsChildrenReordered", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerChildrenReorderedTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Positive ChildrenReordered coverage: same children, same paths/types, new sibling
	// order — exactly one reorder record on the parent and nothing else.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/c1"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/c2"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/c3"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId C1Id = Fx.IdOf(TEXT("/world/c1"));
	const FNodeId C2Id = Fx.IdOf(TEXT("/world/c2"));
	const FNodeId C3Id = Fx.IdOf(TEXT("/world/c3"));

	// c1 moves to the end of stage order (remove + re-append in the SOURCE only — same path
	// and type, so pass 1 must match it, never remove+add it).
	Fx.Source.RemovePrim(TEXT("/world/c1"));
	Fx.Source.AddPrim(TEXT("/world/c1"), TEXT("Xform"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Reordered = FindByType(Outcome.Changes, EChangeType::ChildrenReordered);
	if (TestNotNull(TEXT("ChildrenReordered emitted"), Reordered))
	{
		TestEqual(TEXT("On the parent whose child order changed"), Reordered->Node, WorldId);
	}
	TestEqual(TEXT("Reordered child pass-1 matched (ID stable)"), Fx.IdOf(TEXT("/world/c1")), C1Id);
	const TArray<FNodeId> ExpectedOrder{C2Id, C3Id, C1Id};
	TestEqual(TEXT("Child array reflects the new stage order"), Fx.Tree.ChildrenById.FindChecked(WorldId), ExpectedOrder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerRenameChainFixpointTest,
	"Theatre.Vm.Reconciler.RenameChainIntoVacatedSiblingName", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerRenameChainFixpointTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// A→B while the old B becomes C: A's target collides with a sibling's OLD name, so the
	// A→B hint is initially blocked (occupied target) and only the fixpoint retry can apply
	// it after B→C vacates. Also runs the descendant prefix rewrite four levels deep.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/w"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/A"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/A/d1"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/A/d1/d2"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/A/d1/d2/d3"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/w/B"), TEXT("Camera"));
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/w/A"));
	const FNodeId LeafId = Fx.IdOf(TEXT("/w/A/d1/d2/d3"));
	const FNodeId BId = Fx.IdOf(TEXT("/w/B"));

	Fx.Source.RenamePrim(TEXT("/w/B"), TEXT("/w/C"));
	Fx.Source.RenamePrim(TEXT("/w/A"), TEXT("/w/B"));

	FPendingChanges Pending;
	// The blocked hint sorts FIRST (equal depth, lexicographic "/w/A" < "/w/B"), so only the
	// fixpoint retry can resolve the chain — this is the loop's coverage.
	Pending.RenameHints.Emplace(TEXT("/w/A"), TEXT("/w/B"));
	Pending.RenameHints.Emplace(TEXT("/w/B"), TEXT("/w/C"));
	Pending.ResyncRoots.Add(TEXT("/w/A"));
	Pending.ResyncRoots.Add(TEXT("/w/B"));
	Pending.ResyncRoots.Add(TEXT("/w/C"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly two records"), Outcome.Changes.Num(), 2);
	TestEqual(TEXT("Both are renames"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 2);
	const TheatreVm::FChange* First = FindByType(Outcome.Changes, EChangeType::NodeRenamed, 0);
	const TheatreVm::FChange* Second = FindByType(Outcome.Changes, EChangeType::NodeRenamed, 1);
	if (TestNotNull(TEXT("First record"), First) && TestNotNull(TEXT("Second record"), Second))
	{
		// Positional order = actual application order (ADR-03): the vacating rename must
		// precede the one that takes the vacated name.
		TestEqual(TEXT("Vacating rename first (B→C)"), First->Node, BId);
		TestEqual(TEXT("First OldPath"), First->OldPath, FString(TEXT("/w/B")));
		TestEqual(TEXT("First NewPath"), First->NewPath, FString(TEXT("/w/C")));
		TestEqual(TEXT("Chained rename second (A→B)"), Second->Node, AId);
		TestEqual(TEXT("Second OldPath"), Second->OldPath, FString(TEXT("/w/A")));
		TestEqual(TEXT("Second NewPath"), Second->NewPath, FString(TEXT("/w/B")));
		TestTrue(TEXT("Hint-driven identity certain on both"), First->bIdentityCertain && Second->bIdentityCertain);
	}
	TestEqual(TEXT("A's ID survives at the vacated name"), Fx.IdOf(TEXT("/w/B")), AId);
	TestEqual(TEXT("B's ID survives at its new name"), Fx.IdOf(TEXT("/w/C")), BId);
	TestEqual(TEXT("Deep descendant rewritten (4 levels)"), Fx.IdOf(TEXT("/w/B/d1/d2/d3")), LeafId);
	TestEqual(TEXT("Old deep path dead"), Fx.IdOf(TEXT("/w/A/d1/d2/d3")), InvalidNodeId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerSameTypeNameSwapTest,
	"Theatre.Vm.Reconciler.SameTypeNameSwapSettlesWithoutCorruption", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerSameTypeNameSwapTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// True name swap (A↔B) of same-type siblings: both hints target occupied paths, the
	// fixpoint can never progress, and BOTH must be dropped — the covering resyncs then
	// settle it honestly. With equal types pass 1 matches by path, so identity follows the
	// PATH (the documented refuse-rather-than-corrupt fallback): no structural records,
	// field deltas only, index intact.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/w"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/A"), TEXT("Xform"), /*bVisible*/ true);
	Fx.Source.AddPrim(TEXT("/w/B"), TEXT("Xform"), /*bVisible*/ false);
	Fx.BuildInitial();

	const FNodeId AId = Fx.IdOf(TEXT("/w/A"));
	const FNodeId BId = Fx.IdOf(TEXT("/w/B"));

	// Swap via a temp name; the prims' contents (here: visibility) travel with the swap.
	Fx.Source.RenamePrim(TEXT("/w/A"), TEXT("/w/__tmp"));
	Fx.Source.RenamePrim(TEXT("/w/B"), TEXT("/w/A"));
	Fx.Source.RenamePrim(TEXT("/w/__tmp"), TEXT("/w/B"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/w/A"), TEXT("/w/B"));
	Pending.RenameHints.Emplace(TEXT("/w/B"), TEXT("/w/A"));
	Pending.ResyncRoots.Add(TEXT("/w/A"));
	Pending.ResyncRoots.Add(TEXT("/w/B"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	// Negative space: an unresolvable swap must never surface as structural churn.
	TestEqual(TEXT("No renames"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 0);
	TestEqual(TEXT("No moves"), CountType(Outcome.Changes, EChangeType::NodeMoved), 0);
	TestEqual(TEXT("No removes"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 0);
	TestEqual(TEXT("No adds"), CountType(Outcome.Changes, EChangeType::NodeAdded), 0);
	TestEqual(TEXT("Two field deltas (visibility swapped between the paths)"),
		CountType(Outcome.Changes, EChangeType::FieldsChanged), 2);

	// Identity followed the path; the index survived intact.
	TestEqual(TEXT("A-path keeps its ID"), Fx.IdOf(TEXT("/w/A")), AId);
	TestEqual(TEXT("B-path keeps its ID"), Fx.IdOf(TEXT("/w/B")), BId);
	TestFalse(TEXT("A-path snapshot took the swapped-in visibility"), Fx.Tree.Nodes.FindChecked(AId).bComputedVisible);
	TestTrue(TEXT("B-path snapshot took the swapped-in visibility"), Fx.Tree.Nodes.FindChecked(BId).bComputedVisible);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerDifferentTypeNameSwapTest,
	"Theatre.Vm.Reconciler.DifferentTypeNameSwapTwoPhaseRemap", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerDifferentTypeNameSwapTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// FIX-1 regression (verified failing 2026-07-21; fixed by the two-phase pass-2 remap):
	// an EXTERNAL name swap of DIFFERENT-typed siblings arrives as one coarse resync, no
	// hints. Pass 1 refuses both (type mismatch at the same path); pass 2 cross-pairs them
	// by (TypeName, ordinal) into each other's old names. With the old per-pair remove+add,
	// remap #1's PathToId.Add overwrote the other node's live entry and remap #2's Remove
	// then deleted the entry remap #1 just wrote — "/w/bar" no longer resolved. The two-phase
	// application must keep the index bijective and preserve both IDs, descendants included.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/w"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/foo"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/w/foo/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/w/bar"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/w/bar/lens"), TEXT("Mesh"));
	Fx.BuildInitial();

	const FNodeId FooId = Fx.IdOf(TEXT("/w/foo"));
	const FNodeId FooGeoId = Fx.IdOf(TEXT("/w/foo/geo"));
	const FNodeId BarId = Fx.IdOf(TEXT("/w/bar"));
	const FNodeId BarLensId = Fx.IdOf(TEXT("/w/bar/lens"));

	// External swap (e.g. DCC edit + reload): foo:Xform <-> bar:Camera, children travel.
	Fx.Source.RenamePrim(TEXT("/w/foo"), TEXT("/w/__tmp"));
	Fx.Source.RenamePrim(TEXT("/w/bar"), TEXT("/w/foo"));
	Fx.Source.RenamePrim(TEXT("/w/__tmp"), TEXT("/w/bar"));

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/w"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	// Ordinal matching preserves BOTH ids as renames — no structural fallout, no reorder
	// (each node keeps its sibling position through the swap).
	TestEqual(TEXT("Two NodeRenamed records"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 2);
	TestEqual(TEXT("No other records"), Outcome.Changes.Num(), 2);

	// The defect's smoking gun: BOTH paths must still resolve — to the swapped IDs.
	TestEqual(TEXT("/w/bar resolves (the entry the defect vaporized) to foo's ID"), Fx.IdOf(TEXT("/w/bar")), FooId);
	TestEqual(TEXT("/w/foo resolves to bar's ID"), Fx.IdOf(TEXT("/w/foo")), BarId);
	TestEqual(TEXT("foo's descendant followed the swap"), Fx.IdOf(TEXT("/w/bar/geo")), FooGeoId);
	TestEqual(TEXT("bar's descendant followed the swap"), Fx.IdOf(TEXT("/w/foo/lens")), BarLensId);
	TestEqual(TEXT("Old descendant path dead"), Fx.IdOf(TEXT("/w/foo/geo")), InvalidNodeId);
	TestEqual(TEXT("Old descendant path dead (2)"), Fx.IdOf(TEXT("/w/bar/lens")), InvalidNodeId);
	TestEqual(TEXT("Snapshot names follow the swap"), Fx.Tree.Nodes.FindChecked(FooId).Name, FName(TEXT("bar")));
	TestEqual(TEXT("Snapshot names follow the swap (2)"), Fx.Tree.Nodes.FindChecked(BarId).Name, FName(TEXT("foo")));

	// Positional semantics for a SIMULTANEOUS swap (ADR-03): the guarantee is per-record-
	// NODE — within the pass-2 group no earlier record renames a later record's node, so
	// each record's OldPath is its node's true path at its position (all earlier records
	// applied) and NewPath its node's true path immediately after. Path uniqueness across
	// two DIFFERENT nodes holds only at batch boundaries; that residual ambiguity for pure
	// path-prefix mirrors is exactly what bIdentityCertain=false licenses them to treat as
	// remove+add.
	const TheatreVm::FChange* First = FindByType(Outcome.Changes, EChangeType::NodeRenamed, 0);
	const TheatreVm::FChange* Second = FindByType(Outcome.Changes, EChangeType::NodeRenamed, 1);
	if (TestNotNull(TEXT("First record"), First) && TestNotNull(TEXT("Second record"), Second))
	{
		// Records are in new-read order: /w/bar (ex-foo) precedes /w/foo (ex-bar) on stage.
		TestEqual(TEXT("First record is foo's"), First->Node, FooId);
		TestEqual(TEXT("First OldPath = foo's pre-batch path"), First->OldPath, FString(TEXT("/w/foo")));
		TestEqual(TEXT("First NewPath = foo's final path"), First->NewPath, FString(TEXT("/w/bar")));
		TestEqual(TEXT("Second record is bar's"), Second->Node, BarId);
		TestEqual(TEXT("Second OldPath = bar's path with the earlier record applied (bar itself unmoved yet)"),
			Second->OldPath, FString(TEXT("/w/bar")));
		TestEqual(TEXT("Second NewPath = bar's final path"), Second->NewPath, FString(TEXT("/w/foo")));
		TestFalse(TEXT("Uncertain identity (1)"), First->bIdentityCertain);
		TestFalse(TEXT("Uncertain identity (2)"), Second->bIdentityCertain);
		// Per-node positional truth against the live snapshots:
		TestEqual(TEXT("First node's snapshot ends at its NewPath"),
			Fx.Tree.Nodes.FindChecked(First->Node).Path, First->NewPath);
		TestEqual(TEXT("Second node's snapshot ends at its NewPath"),
			Fx.Tree.Nodes.FindChecked(Second->Node).Path, Second->NewPath);
	}
	// The invariant test from the defect report — "every live node's snapshot path resolves
	// to its ID" — runs on every batch via ValidateIndexIntegrity in Fx.Reconcile.
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerAllChangeTypesOneBatchTest,
	"Theatre.Vm.Reconciler.AllChangeTypesInOneBatch", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerAllChangeTypesOneBatchTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The everything-at-once drain: a hint-driven cross-parent move, a hint-driven rename,
	// a removal, an add, a sibling reorder, and a field delta all landing in ONE batch.
	// ValidateOrderingRules (via Fx.Reconcile) asserts rules 2-6 across the full mix.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/stay"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/ren"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/del"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/movesrc"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/movesrc/m"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/dst"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/o1"), TEXT("Sphere"));
	Fx.Source.AddPrim(TEXT("/world/o2"), TEXT("Sphere"));
	Fx.BuildInitial();

	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId StayId = Fx.IdOf(TEXT("/world/stay"));
	const FNodeId RenId = Fx.IdOf(TEXT("/world/ren"));
	const FNodeId DelId = Fx.IdOf(TEXT("/world/del"));
	const FNodeId MoveSrcId = Fx.IdOf(TEXT("/world/movesrc"));
	const FNodeId MId = Fx.IdOf(TEXT("/world/movesrc/m"));
	const FNodeId DstId = Fx.IdOf(TEXT("/world/dst"));
	const FNodeId O1Id = Fx.IdOf(TEXT("/world/o1"));
	const FNodeId O2Id = Fx.IdOf(TEXT("/world/o2"));
	TSet<FNodeId> PreExistingIds;
	for (const TPair<FNodeId, FNodeSnapshot>& Node : Fx.Tree.Nodes)
	{
		PreExistingIds.Add(Node.Key);
	}

	// One edit of every flavor.
	Fx.Source.RenamePrim(TEXT("/world/ren"), TEXT("/world/ren2"));
	Fx.Source.RenamePrim(TEXT("/world/movesrc/m"), TEXT("/world/dst/m"));
	Fx.Source.RemovePrim(TEXT("/world/del"));
	Fx.Source.RemovePrim(TEXT("/world/o1"));	// reorder: o1 re-appended after o2
	Fx.Source.AddPrim(TEXT("/world/o1"), TEXT("Sphere"));
	Fx.Source.AddPrim(TEXT("/world/new"), TEXT("Camera"));
	Fx.Source.SetVisible(TEXT("/world/stay"), false);

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/ren"), TEXT("/world/ren2"));
	Pending.RenameHints.Emplace(TEXT("/world/movesrc/m"), TEXT("/world/dst/m"));
	Pending.ResyncRoots.Add(TEXT("/world"));
	Pending.InfoChanges.Add(TEXT("/world/stay"), ENodeField::ComputedVisible);	  // subsumed by /world
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Six records — exactly one of each type"), Outcome.Changes.Num(), 6);
	TestEqual(TEXT("One NodeMoved"), CountType(Outcome.Changes, EChangeType::NodeMoved), 1);
	TestEqual(TEXT("One NodeRenamed"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 1);
	TestEqual(TEXT("One NodeRemoved"), CountType(Outcome.Changes, EChangeType::NodeRemoved), 1);
	TestEqual(TEXT("One NodeAdded"), CountType(Outcome.Changes, EChangeType::NodeAdded), 1);
	TestEqual(TEXT("One ChildrenReordered"), CountType(Outcome.Changes, EChangeType::ChildrenReordered), 1);
	TestEqual(TEXT("One FieldsChanged"), CountType(Outcome.Changes, EChangeType::FieldsChanged), 1);

	const TheatreVm::FChange* Moved = FindByType(Outcome.Changes, EChangeType::NodeMoved);
	if (TestNotNull(TEXT("Moved"), Moved))
	{
		TestEqual(TEXT("m kept its ID across the move"), Moved->Node, MId);
		TestEqual(TEXT("OldParent"), Moved->OldParent, MoveSrcId);
		TestEqual(TEXT("NewParent"), Moved->NewParent, DstId);
	}
	const TheatreVm::FChange* Renamed = FindByType(Outcome.Changes, EChangeType::NodeRenamed);
	if (TestNotNull(TEXT("Renamed"), Renamed))
	{
		TestEqual(TEXT("ren kept its ID"), Renamed->Node, RenId);
		TestTrue(TEXT("Hint-driven rename is certain"), Renamed->bIdentityCertain);
	}
	const TheatreVm::FChange* Removed = FindByType(Outcome.Changes, EChangeType::NodeRemoved);
	if (TestNotNull(TEXT("Removed"), Removed))
	{
		TestEqual(TEXT("del removed"), Removed->Node, DelId);
	}
	const TheatreVm::FChange* Added = FindByType(Outcome.Changes, EChangeType::NodeAdded);
	if (TestNotNull(TEXT("Added"), Added))
	{
		TestEqual(TEXT("new under /world"), Added->NewParent, WorldId);
		TestEqual(TEXT("new at stage-order index 6"), Added->IndexInParent, 6);
		TestEqual(TEXT("new resolves to the added node"), Fx.IdOf(TEXT("/world/new")), Added->Node);
		TestFalse(TEXT("new got a genuinely fresh ID"), PreExistingIds.Contains(Added->Node));
	}
	const TheatreVm::FChange* Reordered = FindByType(Outcome.Changes, EChangeType::ChildrenReordered);
	if (TestNotNull(TEXT("Reordered"), Reordered))
	{
		TestEqual(TEXT("Reorder on /world"), Reordered->Node, WorldId);
	}
	const TheatreVm::FChange* Fields = FindByType(Outcome.Changes, EChangeType::FieldsChanged);
	if (TestNotNull(TEXT("Fields"), Fields))
	{
		TestEqual(TEXT("Field delta on stay"), Fields->Node, StayId);
		TestEqual(TEXT("ComputedVisible only"), Fields->Fields, ENodeField::ComputedVisible);
	}

	// Post-state identity spot checks.
	TestEqual(TEXT("ren2 resolves to ren's ID"), Fx.IdOf(TEXT("/world/ren2")), RenId);
	TestEqual(TEXT("dst/m resolves to m's ID"), Fx.IdOf(TEXT("/world/dst/m")), MId);
	TestEqual(TEXT("o1 pass-1 matched"), Fx.IdOf(TEXT("/world/o1")), O1Id);
	TestEqual(TEXT("o2 pass-1 matched"), Fx.IdOf(TEXT("/world/o2")), O2Id);
	TestEqual(TEXT("del's path dead"), Fx.IdOf(TEXT("/world/del")), InvalidNodeId);
	TestEqual(TEXT("Only del's snapshot in RemovedNodes"), Outcome.RemovedNodes.Num(), 1);
	TestNotNull(TEXT("del snapshot retained for the broadcast"), Outcome.RemovedNodes.Find(DelId));
	return true;
}

// =====================================================================================
// Reconciler — bIsXformable (ADR-03 amendment, 2026-07-28)
//
// The outliner category-folder count badge's data dependency. IsA("Xformable") is an
// ABSTRACT base schema, so the concrete FNodeSnapshot::TypeName token cannot answer it:
// Xform/Mesh/Camera/SkelRoot/DistantLight are all Xformable, Scope is not. The field is
// immutable for the lifetime of a node ID under ADR-04's matching rule (a type change
// fails identity matching → NodeRemoved + NodeAdded with a fresh ID), so ENodeField::
// IsXformable is defensive — see the last test for the only way to make it fire.
// =====================================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerIsXformableMaterializationTest,
	"Theatre.Vm.Reconciler.IsXformablePopulatedOnMaterialization", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerIsXformableMaterializationTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Site A (AddSubtree): the field lands on every freshly materialized snapshot, and it is
	// provably NOT derivable from TypeName equality — Xform and Scope are both concrete types
	// under UsdGeomImageable; only the former derives from UsdGeomXformable.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/xf"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/scope"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/typeless"), TEXT(""));
	Fx.Source.AddPrim(TEXT("/world/mesh"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/cam"), TEXT("Camera"));
	Fx.BuildInitial();

	TestTrue(TEXT("Xform child IS Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/xf"))).bIsXformable);
	TestFalse(TEXT("Scope child is NOT Xformable (derives from Imageable directly)"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/scope"))).bIsXformable);
	TestFalse(TEXT("Typeless child is NOT Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/typeless"))).bIsXformable);
	TestTrue(TEXT("Mesh child IS Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/mesh"))).bIsXformable);
	TestTrue(TEXT("Camera child IS Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/cam"))).bIsXformable);
	TestFalse(TEXT("Typeless pseudo-root is NOT Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.Tree.RootId).bIsXformable);

	// Orthogonal to bIsCamera: a Camera is both, a Mesh is Xformable only. (If the two bits
	// were ever wired to the same read this pair goes red.)
	TestTrue(TEXT("Camera child is also flagged bIsCamera"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/cam"))).bIsCamera);
	TestFalse(TEXT("Mesh child is Xformable but not a camera"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/mesh"))).bIsCamera);

	// A node added AFTER the initial build takes the same AddSubtree path.
	Fx.Source.AddPrim(TEXT("/world/late"), TEXT("SkelRoot"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/late"));
	Fx.Reconcile(*this, MoveTemp(Pending));
	TestTrue(TEXT("Late-added SkelRoot IS Xformable"),
		Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/late"))).bIsXformable);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerIsXformableCategoryFolderShapeTest,
	"Theatre.Vm.Reconciler.IsXformableCategoryFolderCountShape", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerIsXformableCategoryFolderShapeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The badge's actual data dependency (STheatreOutliner::ComputePrimCount) over the standard
	// Theatre hierarchy /world/{scope}/{category}/: the category folders are Scopes, their
	// immediate placed-asset children are Xformables, and ONLY the latter are counted. The
	// 'notes' Scope below is exactly the overcount the unfiltered immediate-child count produced.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/shot01"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/shot01/chr"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/hero"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/hero/root"), TEXT("SkelRoot"));	// nested: NOT counted
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/sidekick"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/notes"), TEXT("Scope"));			// non-transform interloper
	Fx.Source.AddPrim(TEXT("/world/shot01/cameras"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/shot01/cameras/camA"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/shot01/cameras/camB"), TEXT("Camera"));
	Fx.BuildInitial();

	const FNodeId ShotId = Fx.IdOf(TEXT("/world/shot01"));
	const FNodeId ChrId = Fx.IdOf(TEXT("/world/shot01/chr"));
	const FNodeId CamerasId = Fx.IdOf(TEXT("/world/shot01/cameras"));

	TestFalse(TEXT("Scope ancestor 'shot01' is NOT Xformable"), Fx.Tree.Nodes.FindChecked(ShotId).bIsXformable);
	TestFalse(TEXT("Category folder 'chr' is a Scope — NOT Xformable"), Fx.Tree.Nodes.FindChecked(ChrId).bIsXformable);
	TestFalse(TEXT("Category folder 'cameras' is a Scope — NOT Xformable"),
		Fx.Tree.Nodes.FindChecked(CamerasId).bIsXformable);

	// Count exactly as the badge does: immediate children carrying bIsXformable.
	auto CountXformableChildren = [&Fx](FNodeId ParentId)
	{
		int32 Count = 0;
		for (const FNodeId ChildId : Fx.Tree.ChildrenById.FindChecked(ParentId))
		{
			if (Fx.Tree.Nodes.FindChecked(ChildId).bIsXformable)
			{
				++Count;
			}
		}
		return Count;
	};

	TestEqual(TEXT("chr has 3 immediate children..."), Fx.Tree.ChildrenById.FindChecked(ChrId).Num(), 3);
	TestEqual(TEXT("...but the badge counts 2 — the Scope interloper is excluded"), CountXformableChildren(ChrId), 2);
	TestEqual(TEXT("cameras badge count is 2"), CountXformableChildren(CamerasId), 2);
	TestEqual(TEXT("Whole-shot badge total across both category folders"),
		CountXformableChildren(ChrId) + CountXformableChildren(CamerasId), 4);

	// Every counted camera child is individually Xformable (the loop the badge would run).
	for (const FNodeId ChildId : Fx.Tree.ChildrenById.FindChecked(CamerasId))
	{
		const FNodeSnapshot& Child = Fx.Tree.Nodes.FindChecked(ChildId);
		TestTrue(FString::Printf(TEXT("Placed camera '%s' is Xformable"), *Child.Name.ToString()), Child.bIsXformable);
	}

	// The count is DERIVED state (which is why the snapshot stores the bool, not the count):
	// it must track adds and removes with no extra bookkeeping.
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/extra"), TEXT("Xform"));
	FPendingChanges AddPending;
	AddPending.ResyncRoots.Add(TEXT("/world/shot01/chr/extra"));
	Fx.Reconcile(*this, MoveTemp(AddPending));
	TestEqual(TEXT("chr badge count after an add"), CountXformableChildren(ChrId), 3);

	Fx.Source.RemovePrim(TEXT("/world/shot01/chr/hero"));
	FPendingChanges RemovePending;
	RemovePending.ResyncRoots.Add(TEXT("/world/shot01/chr/hero"));
	Fx.Reconcile(*this, MoveTemp(RemovePending));
	TestEqual(TEXT("chr badge count after a remove"), CountXformableChildren(ChrId), 2);

	// A non-transform prim dropped straight into a category folder never inflates the badge.
	Fx.Source.AddPrim(TEXT("/world/shot01/chr/moreNotes"), TEXT("Scope"));
	FPendingChanges ScopePending;
	ScopePending.ResyncRoots.Add(TEXT("/world/shot01/chr/moreNotes"));
	Fx.Reconcile(*this, MoveTemp(ScopePending));
	TestEqual(TEXT("chr has 4 immediate children after the Scope add"), Fx.Tree.ChildrenById.FindChecked(ChrId).Num(), 4);
	TestEqual(TEXT("...and the badge count is unchanged at 2"), CountXformableChildren(ChrId), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerIsXformableSurvivesRenameTest,
	"Theatre.Vm.Reconciler.IsXformableSurvivesRename", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerIsXformableSurvivesRenameTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Renaming a placed asset must not disturb the badge. The hint path is a pure index remap
	// (ADR-04 phase A) that never re-reads the source, so the field rides along on the
	// surviving snapshot — and no FieldsChanged is emitted at all.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/chr"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/chr/hero"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/chr/hero/root"), TEXT("SkelRoot"));
	Fx.Source.AddPrim(TEXT("/world/chr/notes"), TEXT("Scope"));
	Fx.BuildInitial();

	const FNodeId ChrId = Fx.IdOf(TEXT("/world/chr"));
	const FNodeId HeroId = Fx.IdOf(TEXT("/world/chr/hero"));
	const FNodeId RootId = Fx.IdOf(TEXT("/world/chr/hero/root"));
	const FNodeId NotesId = Fx.IdOf(TEXT("/world/chr/notes"));

	Fx.Source.RenamePrim(TEXT("/world/chr/hero"), TEXT("/world/chr/hero_v2"));

	FPendingChanges Pending;
	Pending.RenameHints.Emplace(TEXT("/world/chr/hero"), TEXT("/world/chr/hero_v2"));
	Pending.ResyncRoots.Add(TEXT("/world/chr/hero"));
	Pending.ResyncRoots.Add(TEXT("/world/chr/hero_v2"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Rename emits exactly one record"), Outcome.Changes.Num(), 1);
	TestEqual(TEXT("...a NodeRenamed"), CountType(Outcome.Changes, EChangeType::NodeRenamed), 1);
	TestEqual(TEXT("No FieldsChanged — the rename touched no field"),
		CountType(Outcome.Changes, EChangeType::FieldsChanged), 0);
	TestEqual(TEXT("Renamed asset keeps its ID"), Fx.IdOf(TEXT("/world/chr/hero_v2")), HeroId);
	TestTrue(TEXT("Renamed asset is STILL Xformable"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);
	TestTrue(TEXT("Its remapped descendant is still Xformable too"), Fx.Tree.Nodes.FindChecked(RootId).bIsXformable);

	// The same for the negative case: renaming the Scope category folder keeps it non-Xformable
	// (and its Xformable descendants unchanged), so the badge's parent test survives too.
	Fx.Source.RenamePrim(TEXT("/world/chr"), TEXT("/world/characters"));

	FPendingChanges FolderPending;
	FolderPending.RenameHints.Emplace(TEXT("/world/chr"), TEXT("/world/characters"));
	FolderPending.ResyncRoots.Add(TEXT("/world/chr"));
	FolderPending.ResyncRoots.Add(TEXT("/world/characters"));
	const FTheatreVmReconcileOutcome FolderOutcome = Fx.Reconcile(*this, MoveTemp(FolderPending));

	TestEqual(TEXT("Folder rename emits exactly one record"), FolderOutcome.Changes.Num(), 1);
	TestEqual(TEXT("Folder keeps its ID"), Fx.IdOf(TEXT("/world/characters")), ChrId);
	TestFalse(TEXT("Renamed Scope folder is STILL not Xformable"), Fx.Tree.Nodes.FindChecked(ChrId).bIsXformable);
	TestTrue(TEXT("Asset under the renamed folder is still Xformable"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);
	TestFalse(TEXT("Scope sibling is still not Xformable"), Fx.Tree.Nodes.FindChecked(NotesId).bIsXformable);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerIsXformableNotClobberedByFieldsChangeTest,
	"Theatre.Vm.Reconciler.IsXformableSurvivesUnrelatedFieldsChange", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerIsXformableNotClobberedByFieldsChangeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// An unrelated field delta on a MATCHED node must leave bIsXformable alone and must NOT
	// co-fire ENodeField::IsXformable. The Fields assertions below are deliberately EXACT
	// equality, matching the five pre-existing exact-equality assertions in this suite: a
	// spurious IsXformable bit would take all of them red.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/chr"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/chr/hero"), TEXT("Xform"));
	Fx.Source.SetPayload(TEXT("/world/chr/hero"), /*bHasPayload*/ true, /*bLoaded*/ true);
	Fx.BuildInitial();

	const FNodeId ChrId = Fx.IdOf(TEXT("/world/chr"));
	const FNodeId HeroId = Fx.IdOf(TEXT("/world/chr/hero"));
	TestTrue(TEXT("Precondition: hero is Xformable"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);

	// (a) Payload flip — one FieldsChanged, PayloadLoaded ONLY.
	Fx.Source.SetPayload(TEXT("/world/chr/hero"), /*bHasPayload*/ true, /*bLoaded*/ false);
	FPendingChanges PayloadPending;
	PayloadPending.ResyncRoots.Add(TEXT("/world/chr/hero"));
	const FTheatreVmReconcileOutcome PayloadOutcome = Fx.Reconcile(*this, MoveTemp(PayloadPending));

	TestEqual(TEXT("Payload flip: exactly one record"), PayloadOutcome.Changes.Num(), 1);
	const TheatreVm::FChange* PayloadFields = FindByType(PayloadOutcome.Changes, EChangeType::FieldsChanged);
	if (TestNotNull(TEXT("Payload flip: FieldsChanged emitted"), PayloadFields))
	{
		TestEqual(TEXT("Payload flip: on hero"), PayloadFields->Node, HeroId);
		TestEqual(TEXT("PayloadLoaded only — IsXformable did NOT co-fire"),
			PayloadFields->Fields, ENodeField::PayloadLoaded);
	}
	TestTrue(TEXT("Payload flip: bIsXformable NOT clobbered"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);
	TestEqual(TEXT("Payload flip: TypeName untouched"), Fx.Tree.Nodes.FindChecked(HeroId).TypeName, FName(TEXT("Xform")));

	// (b) Visibility flip via the info-change cascade — ComputedVisible ONLY.
	Fx.Source.SetVisible(TEXT("/world/chr/hero"), false);
	FPendingChanges VisPending;
	VisPending.InfoChanges.Add(TEXT("/world/chr/hero"), ENodeField::ComputedVisible);
	const FTheatreVmReconcileOutcome VisOutcome = Fx.Reconcile(*this, MoveTemp(VisPending));

	TestEqual(TEXT("Visibility flip: exactly one record"), VisOutcome.Changes.Num(), 1);
	const TheatreVm::FChange* VisFields = FindByType(VisOutcome.Changes, EChangeType::FieldsChanged);
	if (TestNotNull(TEXT("Visibility flip: FieldsChanged emitted"), VisFields))
	{
		TestEqual(TEXT("ComputedVisible only — IsXformable did NOT co-fire"),
			VisFields->Fields, ENodeField::ComputedVisible);
	}
	TestTrue(TEXT("Visibility flip: bIsXformable NOT clobbered"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);
	TestFalse(TEXT("The Scope parent is still not Xformable"), Fx.Tree.Nodes.FindChecked(ChrId).bIsXformable);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerIsXformableDefensiveDeltaTest,
	"Theatre.Vm.Reconciler.IsXformableDefensiveDeltaIsSignalled", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerIsXformableDefensiveDeltaTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Site B (DeltaCompareFields), with teeth. Under ADR-04 a matched node's Xformable-ness
	// CANNOT change — identity requires type equality — so the only way to reach the defensive
	// compare is to violate that invariant in the fake: diverge the source's bIsXformable while
	// leaving TypeName alone. Drop the site-B copy and the snapshot goes silently stale here.
	// That staleness is precisely what makes a bit-less field (see bHasVisibilityAttr:
	// snapshot-refreshed, never signalled) the wrong pattern to copy.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/chr"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/chr/hero"), TEXT("Xform"));
	Fx.BuildInitial();

	const FNodeId HeroId = Fx.IdOf(TEXT("/world/chr/hero"));
	TestTrue(TEXT("Precondition: hero is Xformable"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);

	Fx.Source.ForceXformableForTest(TEXT("/world/chr/hero"), false);

	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/chr/hero"));
	const FTheatreVmReconcileOutcome Outcome = Fx.Reconcile(*this, MoveTemp(Pending));

	TestEqual(TEXT("Exactly one record"), Outcome.Changes.Num(), 1);
	const TheatreVm::FChange* Fields = FindByType(Outcome.Changes, EChangeType::FieldsChanged);
	if (TestNotNull(TEXT("FieldsChanged emitted (not silently refreshed)"), Fields))
	{
		TestEqual(TEXT("On hero"), Fields->Node, HeroId);
		TestEqual(TEXT("IsXformable only"), Fields->Fields, ENodeField::IsXformable);
	}
	TestFalse(TEXT("Snapshot refreshed to the new value"), Fx.Tree.Nodes.FindChecked(HeroId).bIsXformable);
	TestEqual(TEXT("Identity survived (matched on unchanged type)"), Fx.IdOf(TEXT("/world/chr/hero")), HeroId);

	// Converged: a second identical reconcile emits nothing (no phantom repeat).
	FPendingChanges Again;
	Again.ResyncRoots.Add(TEXT("/world/chr/hero"));
	const FTheatreVmReconcileOutcome AgainOutcome = Fx.Reconcile(*this, MoveTemp(Again));
	TestEqual(TEXT("Converged: zero records on a repeat reconcile"), AgainOutcome.Changes.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmReconcilerTagColorInfoChangeTest,
	"Theatre.Vm.Reconciler.TagColorInfoChangeIsAFieldDelta", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmReconcilerTagColorInfoChangeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// ADR 65: a colour-tag edit arrives as an info change on the slot (the collector maps
	// theatre:tagColor to ENodeField::TagColor). It must be ONE FieldsChanged on that slot,
	// carrying only TagColor, never a structural record; and clearing it must be signalled too.
	FReconcilerFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/sq01"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/sq01/chr"), TEXT("Scope"));
	Fx.Source.AddPrim(TEXT("/world/sq01/chr/kattap1"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/sq01/chr/baahu1"), TEXT("Xform"));
	Fx.Source.SetTagColor(TEXT("/world/sq01/chr/baahu1"), TEXT("chr.01"));
	Fx.BuildInitial();

	const FNodeId KattapId = Fx.IdOf(TEXT("/world/sq01/chr/kattap1"));
	TestEqual(TEXT("Initial read carries an existing tag"), Fx.Tree.Nodes.FindChecked(Fx.IdOf(TEXT("/world/sq01/chr/baahu1"))).TagColor, FString(TEXT("chr.01")));
	TestTrue(TEXT("Untagged slot starts empty"), Fx.Tree.Nodes.FindChecked(KattapId).TagColor.IsEmpty());

	Fx.Source.SetTagColor(TEXT("/world/sq01/chr/kattap1"), TEXT("chr.06"));
	FPendingChanges Set;
	Set.InfoChanges.Add(TEXT("/world/sq01/chr/kattap1"), ENodeField::TagColor);
	const FTheatreVmReconcileOutcome SetOutcome = Fx.Reconcile(*this, MoveTemp(Set));
	TestEqual(TEXT("Set: exactly one record"), SetOutcome.Changes.Num(), 1);
	if (const TheatreVm::FChange* Fields = FindByType(SetOutcome.Changes, EChangeType::FieldsChanged))
	{
		TestEqual(TEXT("Set: on kattap1"), Fields->Node, KattapId);
		TestEqual(TEXT("Set: TagColor only"), Fields->Fields, ENodeField::TagColor);
	}
	else
	{
		AddError(TEXT("Set: no FieldsChanged record"));
	}
	TestEqual(TEXT("Set: snapshot updated"), Fx.Tree.Nodes.FindChecked(KattapId).TagColor, FString(TEXT("chr.06")));

	Fx.Source.SetTagColor(TEXT("/world/sq01/chr/kattap1"), FString());
	FPendingChanges Clear;
	Clear.InfoChanges.Add(TEXT("/world/sq01/chr/kattap1"), ENodeField::TagColor);
	const FTheatreVmReconcileOutcome ClearOutcome = Fx.Reconcile(*this, MoveTemp(Clear));
	TestEqual(TEXT("Clear: exactly one record"), ClearOutcome.Changes.Num(), 1);
	TestTrue(TEXT("Clear: snapshot emptied"), Fx.Tree.Nodes.FindChecked(KattapId).TagColor.IsEmpty());

	FPendingChanges Again;
	Again.InfoChanges.Add(TEXT("/world/sq01/chr/kattap1"), ENodeField::TagColor);
	TestEqual(TEXT("Converged: an echo emits nothing"), Fx.Reconcile(*this, MoveTemp(Again)).Changes.Num(), 0);
	return true;
}

// =====================================================================================
// Store level — StoreReset semantics, epoch, prune, reentrancy, cascade
// =====================================================================================

namespace TheatreVmTest
{
	struct FStoreFixture
	{
		FAutomationTestBase& Test;
		TSharedRef<FTheatreUsdStageVm> Store;
		FTheatreUsdStageSync* Sync = nullptr;
		FTestPrimSource Source;

		explicit FStoreFixture(FAutomationTestBase& InTest)
			: Test(InTest)
			, Store(MakeShared<FTheatreUsdStageVm>())
		{
			Sync = FTheatreUsdStageSync::InstallForTest(Store);
		}

		/** Initial attach: stage-identity change + stage-level reset, like a first drain. */
		void Attach()
		{
			FPendingChanges Pending;
			Pending.bStageLevelReset = true;
			FTheatreVmTestAccess::ApplyResolved(*Sync, MoveTemp(Pending), &Source, /*bStageIdentityChanged*/ true);
			// MINOR-A: the index invariant is armed after every store-level apply,
			// full-tree paths included.
			ValidateIndexIntegrity(Test, FTheatreVmTestAccess::GetTree(*Sync));
		}

		void ApplySameStageReset()
		{
			FPendingChanges Pending;
			Pending.bStageLevelReset = true;
			FTheatreVmTestAccess::ApplyResolved(*Sync, MoveTemp(Pending), &Source, /*bStageIdentityChanged*/ false);
			ValidateIndexIntegrity(Test, FTheatreVmTestAccess::GetTree(*Sync));	   // MINOR-A
		}

		void ApplyScoped(FPendingChanges&& Pending)
		{
			FTheatreVmTestAccess::ApplyResolved(*Sync, MoveTemp(Pending), &Source, /*bStageIdentityChanged*/ false);
			ValidateIndexIntegrity(Test, FTheatreVmTestAccess::GetTree(*Sync));	   // MINOR-A
		}

		FNodeId IdOf(const FString& Path) const
		{
			return Store->ResolveByPath(Path);
		}
	};
}	 // namespace TheatreVmTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreSameStageResetTest,
	"Theatre.Vm.Store.SameStageResetPreservesIdentity", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreSameStageResetTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Type choices matter: 'gone' (Camera) must not share a type with 'retype's NEW type
	// (Mesh), or pass-2 ordinal matching would — legitimately, per the ratified greedy
	// (TypeName, ordinal) algorithm — pair the vanished prim with the retyped one. That
	// accepted-uncertainty case is not what this test targets.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/keep"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/gone"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/retype"), TEXT("Xform"));
	Fx.Attach();

	const uint64 EpochAfterAttach = Fx.Store->GetStageEpoch();
	const FNodeId RootId = Fx.Store->GetRoot();
	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId KeepId = Fx.IdOf(TEXT("/world/keep"));
	const FNodeId GoneId = Fx.IdOf(TEXT("/world/gone"));
	const FNodeId RetypeId = Fx.IdOf(TEXT("/world/retype"));

	Fx.Store->SetSelection(TArray<FNodeId>{KeepId, GoneId}, ESelectionSource::Programmatic);

	// Simulated reload: one prim vanished, one changed type in place. Identity is
	// GUARANTEED to survive where (parent, name, type) survives; a type change or removal
	// kills it. (Pass-2 ordinal matching may additionally rescue no-hint renames — ratified
	// ADR-04 behavior — so the strict "only if" direction is deliberately not exercised.)
	Fx.Source.RemovePrim(TEXT("/world/gone"));
	Fx.Source.SetType(TEXT("/world/retype"), TEXT("Mesh"));

	TArray<FString> EventSequence;
	int32 PruneBroadcasts = 0;
	TheatreVm::FBatch CapturedBatch;
	const FNodeSnapshot* RemovedDuringReset = reinterpret_cast<const FNodeSnapshot*>(1);	// sentinel: must become nullptr

	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			EventSequence.Add(TEXT("batch"));
			CapturedBatch = Batch;
			// StoreReset is excluded from the removed-node teardown exception (ADR-03).
			RemovedDuringReset = Fx.Store->FindRemovedNode(GoneId);
		});
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& InSelection, ESelectionSource InSource)
		{
			if (InSource == ESelectionSource::StorePrune)
			{
				EventSequence.Add(TEXT("prune"));
				++PruneBroadcasts;
			}
		});

	Fx.ApplySameStageReset();

	// Batch shape + epoch (R8/B1): one StoreReset record, epoch unchanged.
	TestEqual(TEXT("StageEpoch unchanged on same-stage reset"), Fx.Store->GetStageEpoch(), EpochAfterAttach);
	TestEqual(TEXT("One StoreReset record"), CapturedBatch.Changes.Num(), 1);
	if (CapturedBatch.Changes.Num() == 1)
	{
		TestEqual(TEXT("Record type is StoreReset"), CapturedBatch.Changes[0].Type, EChangeType::StoreReset);
	}
	TestEqual(TEXT("Batch epoch matches store epoch"), CapturedBatch.StageEpoch, EpochAfterAttach);
	TestNull(TEXT("FindRemovedNode is nullptr during a StoreReset broadcast"), RemovedDuringReset);

	// Identity survival.
	TestEqual(TEXT("Root ID survives"), Fx.Store->GetRoot(), RootId);
	TestEqual(TEXT("(parent,name,type) survivor keeps its ID"), Fx.IdOf(TEXT("/world/keep")), KeepId);
	TestEqual(TEXT("Parent survivor keeps its ID"), Fx.IdOf(TEXT("/world")), WorldId);
	TestNull(TEXT("Removed prim's ID stops resolving"), Fx.Store->FindNode(GoneId));
	TestNull(TEXT("Retyped prim's old ID stops resolving (type change kills identity)"), Fx.Store->FindNode(RetypeId));
	const FNodeId NewRetypeId = Fx.IdOf(TEXT("/world/retype"));
	TestNotEqual(TEXT("Retyped prim got a fresh ID"), NewRetypeId, RetypeId);
	TestNotEqual(TEXT("Retyped prim exists"), NewRetypeId, InvalidNodeId);

	// Selection auto-prune: survivors only, exactly one StorePrune, AFTER the batch.
	TestEqual(TEXT("Selection pruned to survivors"), Fx.Store->GetSelection(), TArray<FNodeId>{KeepId});
	TestEqual(TEXT("Exactly one StorePrune notification"), PruneBroadcasts, 1);
	if (TestEqual(TEXT("Two events observed"), EventSequence.Num(), 2))
	{
		TestEqual(TEXT("Batch first"), EventSequence[0], FString(TEXT("batch")));
		TestEqual(TEXT("Prune after the batch broadcast"), EventSequence[1], FString(TEXT("prune")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreResetWithRenameHintsTest,
	"Theatre.Vm.Store.SameStageResetAppliesRenameHints", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreResetWithRenameHintsTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// FIX-3 regression (review MINOR-1, ADR-04 B1): a cross-parent move coalesced into the
	// SAME drain as a same-stage StoreReset. B1's letter — the reset runs "the same two-pass
	// reconciler" — includes the phase-A hint remap applied against the old tree before any
	// re-read. Discarding the hints on the reset path loses the moved subtree's IDs: pass 2
	// cannot rescue a cross-parent move (matching is per-parent), so /world/b/X would mint
	// a fresh ID and the ID-keyed selection on it would be pruned.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/X"), TEXT("Camera"));
	Fx.Source.AddPrim(TEXT("/world/a/X/rig"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const uint64 EpochAfterAttach = Fx.Store->GetStageEpoch();
	const FNodeId XId = Fx.IdOf(TEXT("/world/a/X"));
	const FNodeId RigId = Fx.IdOf(TEXT("/world/a/X/rig"));
	Fx.Store->SetSelection(TArray<FNodeId>{XId}, ESelectionSource::Programmatic);

	int32 BatchCount = 0;
	int32 PruneBroadcasts = 0;
	TheatreVm::FBatch CapturedBatch;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			++BatchCount;
			CapturedBatch = Batch;
		});
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& /*InSelection*/, ESelectionSource InSource)
		{
			if (InSource == ESelectionSource::StorePrune)
			{
				++PruneBroadcasts;
			}
		});

	Fx.Source.RenamePrim(TEXT("/world/a/X"), TEXT("/world/b/X"));

	// One drain: the move's hints/resyncs coalesced with a stage-level reset (e.g. a
	// root-layer-stack sublayer edit landing in the same pre-tick window).
	FPendingChanges Pending;
	Pending.bStageLevelReset = true;
	Pending.RenameHints.Emplace(TEXT("/world/a/X"), TEXT("/world/b/X"));
	Pending.ResyncRoots.Add(TEXT("/world/a/X"));
	Pending.ResyncRoots.Add(TEXT("/world/b/X"));
	Fx.ApplyScoped(MoveTemp(Pending));	  // bStageLevelReset routes it down the reset branch

	// Reset shape unchanged: one StoreReset record, epoch untouched (same stage).
	TestEqual(TEXT("One batch"), BatchCount, 1);
	TestEqual(TEXT("Epoch unchanged on a same-stage reset"), Fx.Store->GetStageEpoch(), EpochAfterAttach);
	TestEqual(TEXT("Single StoreReset record"), CapturedBatch.Changes.Num(), 1);
	if (CapturedBatch.Changes.Num() == 1)
	{
		TestEqual(TEXT("Record type is StoreReset"), CapturedBatch.Changes[0].Type, EChangeType::StoreReset);
	}

	// The point: the moved SUBTREE's IDs survive the coalesced move + reset.
	TestEqual(TEXT("Moved node keeps its ID across the reset"), Fx.IdOf(TEXT("/world/b/X")), XId);
	TestEqual(TEXT("Moved descendant keeps its ID"), Fx.IdOf(TEXT("/world/b/X/rig")), RigId);
	TestEqual(TEXT("Old path dead"), Fx.IdOf(TEXT("/world/a/X")), InvalidNodeId);
	TestNotNull(TEXT("Moved node still resolves by ID"), Fx.Store->FindNode(XId));

	// ID-keyed selection on the moved subtree survives — nothing to prune.
	TestEqual(TEXT("Selection survives the coalesced move+reset"), Fx.Store->GetSelection(), TArray<FNodeId>{XId});
	TestEqual(TEXT("No StorePrune notification"), PruneBroadcasts, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreStageIdentityChangeTest,
	"Theatre.Vm.Store.StageIdentityChangeBumpsEpoch", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreStageIdentityChangeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Attach();

	const uint64 Epoch1 = Fx.Store->GetStageEpoch();
	const FNodeId OldRootId = Fx.Store->GetRoot();
	const FNodeId OldWorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId OldAId = Fx.IdOf(TEXT("/world/a"));
	Fx.Store->SetSelection(TArray<FNodeId>{OldAId}, ESelectionSource::Programmatic);

	// Stage swap to an IDENTICAL-looking stage: identity is per stage object, not per
	// content — the old tree is discarded WITHOUT matching and no prior ID may resolve.
	FPendingChanges Pending;
	Pending.bStageLevelReset = true;
	FTheatreVmTestAccess::ApplyResolved(*Fx.Sync, MoveTemp(Pending), &Fx.Source, /*bStageIdentityChanged*/ true);

	TestEqual(TEXT("Epoch bumped"), Fx.Store->GetStageEpoch(), Epoch1 + 1);
	TestNull(TEXT("Prior world ID does not resolve"), Fx.Store->FindNode(OldWorldId));
	TestNull(TEXT("Prior child ID does not resolve"), Fx.Store->FindNode(OldAId));
	TestNotEqual(TEXT("Same path re-resolves to a FRESH ID"), Fx.IdOf(TEXT("/world")), OldWorldId);
	TestNotEqual(TEXT("Fresh ID is valid"), Fx.IdOf(TEXT("/world")), InvalidNodeId);

	// No ID reuse across the epoch bump — R2's monotonic-counter guarantee, asserted as
	// full disjointness: NO node of the new tree carries ANY ID from the old tree.
	const TSet<FNodeId> OldIds{OldRootId, OldWorldId, OldAId};
	TArray<FNodeId> NewIds{Fx.Store->GetRoot(), Fx.IdOf(TEXT("/world")), Fx.IdOf(TEXT("/world/a"))};
	for (const FNodeId NewId : NewIds)
	{
		TestNotEqual(TEXT("New node has a valid ID"), NewId, InvalidNodeId);
		TestFalse(TEXT("New tree reuses no old ID"), OldIds.Contains(NewId));
	}
	TestEqual(TEXT("Selection pruned (no prior ID survives an epoch bump)"), Fx.Store->GetSelection().Num(), 0);
	TestTrue(TEXT("Store live on the new stage"), Fx.Store->IsLive());

	// Detach (stage → none): epoch bumps again, tree empties.
	FPendingChanges DetachPending;
	DetachPending.bStageLevelReset = true;
	FTheatreVmTestAccess::ApplyResolved(*Fx.Sync, MoveTemp(DetachPending), /*Source*/ nullptr, /*bStageIdentityChanged*/ true);
	TestEqual(TEXT("Detach bumps the epoch"), Fx.Store->GetStageEpoch(), Epoch1 + 2);
	TestEqual(TEXT("Detached root is invalid"), Fx.Store->GetRoot(), TheatreVm::InvalidNodeId);
	TestFalse(TEXT("Store detached"), Fx.Store->IsLive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreGranularRemovePruneTest,
	"Theatre.Vm.Store.GranularRemovePrunesSelectionAndExposesRemovedNode", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreGranularRemovePruneTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId GeoId = Fx.IdOf(TEXT("/world/a/geo"));
	Fx.Store->SetSelection(TArray<FNodeId>{AId}, ESelectionSource::Programmatic);

	TArray<FString> EventSequence;
	int32 PruneBroadcasts = 0;
	bool bBatchWasGranular = false;
	const FNodeSnapshot* RemovedRootDuring = nullptr;
	const FNodeSnapshot* RemovedDescendantDuring = nullptr;
	const FNodeSnapshot* LiveLookupDuring = reinterpret_cast<const FNodeSnapshot*>(1);

	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			EventSequence.Add(TEXT("batch"));
			bBatchWasGranular = !Batch.Changes.ContainsByPredicate(
				[](const TheatreVm::FChange& Change) { return Change.Type == EChangeType::StoreReset; });
			ValidateOrderingRules(*this, Batch.Changes);
			// ADR-03 teardown exception: removed nodes queryable DURING the broadcast...
			RemovedRootDuring = Fx.Store->FindRemovedNode(AId);
			RemovedDescendantDuring = Fx.Store->FindRemovedNode(GeoId);
			// ...while the live index already reads post-batch state.
			LiveLookupDuring = Fx.Store->FindNode(AId);
		});
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& InSelection, ESelectionSource InSource)
		{
			if (InSource == ESelectionSource::StorePrune)
			{
				EventSequence.Add(TEXT("prune"));
				++PruneBroadcasts;
			}
		});

	Fx.Source.RemovePrim(TEXT("/world/a"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/a"));
	Fx.ApplyScoped(MoveTemp(Pending));

	TestTrue(TEXT("Granular batch (no StoreReset) for a scoped remove"), bBatchWasGranular);
	if (TestNotNull(TEXT("Removed root queryable during the broadcast"), RemovedRootDuring))
	{
		TestEqual(TEXT("Removed snapshot carries its name"), RemovedRootDuring->Name, FName(TEXT("a")));
	}
	TestNotNull(TEXT("Removed descendant queryable during the broadcast"), RemovedDescendantDuring);
	TestNull(TEXT("Live lookup reads post-batch state during the broadcast"), LiveLookupDuring);
	TestNull(TEXT("Removed snapshot freed after the broadcast"), Fx.Store->FindRemovedNode(AId));
	TestEqual(TEXT("Selection pruned"), Fx.Store->GetSelection().Num(), 0);
	TestEqual(TEXT("Exactly one StorePrune"), PruneBroadcasts, 1);
	if (TestEqual(TEXT("Two events"), EventSequence.Num(), 2))
	{
		TestEqual(TEXT("Prune fired AFTER the batch"), EventSequence[1], FString(TEXT("prune")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreReentrancyDeferTest,
	"Theatre.Vm.Store.ReentrantMutationDefersFifo", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreReentrancyDeferTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	ExpectVmEnsure(*this, TEXT("SetSelection called from inside a VM broadcast"));

	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));

	int32 SelectionBroadcasts = 0;
	int32 SelectionDuringBatch = -1;
	bool bBatchSeen = false;
	bool bSelectionAfterBatchReturned = false;

	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& /*Batch*/)
		{
			bBatchSeen = true;
			// Contract violation on purpose: mutation from inside a broadcast must ensure
			// (visible) and defer FIFO (survivable) — ADR-03 M1 ruling.
			Fx.Store->SetSelection(TArray<FNodeId>{BId}, ESelectionSource::Programmatic);
			SelectionDuringBatch = Fx.Store->GetSelection().Num();	  // not applied yet
		});
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& /*InSelection*/, ESelectionSource /*InSource*/)
		{
			++SelectionBroadcasts;
			bSelectionAfterBatchReturned = bBatchSeen;
		});

	Fx.Source.AddPrim(TEXT("/world/c"), TEXT("Mesh"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/c"));
	Fx.ApplyScoped(MoveTemp(Pending));

	TestTrue(TEXT("Batch fired"), bBatchSeen);
	TestEqual(TEXT("Mutation NOT applied during the broadcast"), SelectionDuringBatch, 0);
	TestEqual(TEXT("Deferred mutation applied after the broadcast"), Fx.Store->GetSelection(), TArray<FNodeId>{BId});
	TestEqual(TEXT("Exactly one coalesced follow-up OnSelectionChanged"), SelectionBroadcasts, 1);
	TestTrue(TEXT("Follow-up fired after the batch broadcast returned"), bSelectionAfterBatchReturned);
	TestEqual(TEXT("Queue fully drained"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreCascadeBoundSpillTest,
	"Theatre.Vm.Store.CascadeBoundSpillsToNextDrain", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreCascadeBoundSpillTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	ExpectVmEnsure(*this, TEXT("SetSelection called from inside a VM broadcast"));
	// Verbose-severity message in this build (see ExpectVmEnsure) — the bound firing is
	// asserted behaviorally below (5 broadcasts + 1 spilled mutation), not via the log.
	AddExpectedError(TEXT("cascade exceeded the ADR-03 bound"), EAutomationExpectedErrorFlags::Contains, -1, /*IsRegex*/ false);

	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));

	// A subscriber that keeps mutating from inside every selection broadcast: each of the
	// first 8 broadcasts defers one more toggle. Rounds 1-4 run in the first flush; the
	// 5th deferred mutation trips the cascade bound and spills to the next drain.
	int32 SelectionBroadcasts = 0;
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& /*InSelection*/, ESelectionSource /*InSource*/)
		{
			++SelectionBroadcasts;
			if (SelectionBroadcasts <= 8)
			{
				const FNodeId Next = (SelectionBroadcasts % 2 == 1) ? BId : AId;
				Fx.Store->SetSelection(TArray<FNodeId>{Next}, ESelectionSource::Programmatic);
			}
		});

	// Broadcast 1: [a]. Deferred toggles: M1=[b], M2=[a], M3=[b], M4=[a] (rounds 1-4),
	// M5=[b] deferred during round 4's broadcast → spilled.
	Fx.Store->SetSelection(TArray<FNodeId>{AId}, ESelectionSource::Programmatic);

	TestEqual(TEXT("Rounds 1-4 applied before the bound"), Fx.Store->GetSelection(), TArray<FNodeId>{AId});
	TestEqual(TEXT("Five broadcasts before the spill (initial + 4 rounds)"), SelectionBroadcasts, 5);
	TestEqual(TEXT("One mutation spilled, not dropped"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 1);

	// Next pre-tick drain services the spill; the subscriber stops mutating after 8
	// broadcasts, so the follow-up rounds terminate inside the bound.
	FTheatreVmTestAccess::Drain(*Fx.Sync);

	TestEqual(TEXT("Nothing dropped: every toggle applied across drains"), Fx.Store->GetSelection(), TArray<FNodeId>{AId});
	TestEqual(TEXT("All broadcasts delivered (1 + 4 + 4)"), SelectionBroadcasts, 9);
	TestEqual(TEXT("Queue empty after the follow-up drain"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreNoOpEmitsNoBatchTest,
	"Theatre.Vm.Store.NoDeltaReconcileBroadcastsNothing", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreNoOpEmitsNoBatchTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Negative space for echo suppression (the ADR-07 delta-compare shape): a scoped
	// reconcile that re-reads identical state must broadcast NO batch at all — not an
	// empty one — and no selection notification either.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Attach();

	int32 BatchCount = 0;
	int32 SelectionCount = 0;
	Fx.Store->OnBatch().AddLambda([&](const TheatreVm::FBatch& /*Batch*/) { ++BatchCount; });
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& /*InSelection*/, ESelectionSource /*InSource*/) { ++SelectionCount; });

	FPendingChanges NoOp;
	NoOp.ResyncRoots.Add(TEXT("/world/a"));
	NoOp.InfoChanges.Add(TEXT("/world"), ENodeField::ComputedVisible);
	Fx.ApplyScoped(MoveTemp(NoOp));

	TestEqual(TEXT("No batch for a no-delta reconcile"), BatchCount, 0);
	TestEqual(TEXT("No selection broadcast either"), SelectionCount, 0);

	// Sanity: the machinery still fires on a real change afterwards.
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Mesh"));
	FPendingChanges Real;
	Real.ResyncRoots.Add(TEXT("/world/b"));
	Fx.ApplyScoped(MoveTemp(Real));
	TestEqual(TEXT("A real change still broadcasts exactly one batch"), BatchCount, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStoreDeferredFifoOrderTest,
	"Theatre.Vm.Store.MultipleDeferredMutationsApplyFifoAndCoalesce", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStoreDeferredFifoOrderTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	ExpectVmEnsure(*this, TEXT("SetSelection called from inside a VM broadcast"));

	// TWO mutations deferred from inside one broadcast must apply in FIFO order (the later
	// one wins) and coalesce into ONE follow-up OnSelectionChanged (ADR-03 M1 ruling).
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));

	int32 SelectionBroadcasts = 0;
	TArray<FNodeId> LastBroadcastSelection;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& /*Batch*/)
		{
			// Two contract violations, in order: FIFO means the SECOND ends up winning
			// (LIFO would leave [a] selected).
			Fx.Store->SetSelection(TArray<FNodeId>{AId}, ESelectionSource::Programmatic);
			Fx.Store->SetSelection(TArray<FNodeId>{BId}, ESelectionSource::Programmatic);
		});
	Fx.Store->OnSelectionChanged().AddLambda(
		[&](const TArray<FNodeId>& InSelection, ESelectionSource /*InSource*/)
		{
			++SelectionBroadcasts;
			LastBroadcastSelection = InSelection;
		});

	Fx.Source.AddPrim(TEXT("/world/c"), TEXT("Mesh"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/c"));
	Fx.ApplyScoped(MoveTemp(Pending));

	TestEqual(TEXT("FIFO: the later deferred mutation wins"), Fx.Store->GetSelection(), TArray<FNodeId>{BId});
	TestEqual(TEXT("One coalesced follow-up broadcast for the whole round"), SelectionBroadcasts, 1);
	TestEqual(TEXT("The broadcast carried the round's net effect"), LastBroadcastSelection, TArray<FNodeId>{BId});
	TestEqual(TEXT("Queue fully drained"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 0);
	return true;
}

// =====================================================================================
// Step 4 — mutation routing (ADR-07/R5): collector downgrade, session ops, structural ops
// =====================================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmCollectorPropertyPathDowngradeTest,
	"Theatre.Vm.Collector.PropertyPathResyncDowngradesToVisibilityCascade", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmCollectorPropertyPathDowngradeTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The ADR-07 collector downgrade: a RESYNC at a property path (Epic's visibility
	// info→resync upgrade, USDListener.cpp:524-537) maps to the owning prim as a
	// ComputedVisible field cascade — never a structural resync root. Also pins MINOR-6:
	// the info-change 'visibility' mapping is case-SENSITIVE.
	FStoreFixture Fx(*this);	// collector-only: no attach needed, it just classifies + queues

	TArray<UsdUtils::FSdfChangeListEntry> OneEntry;
	OneEntry.AddDefaulted();

	UsdUtils::FObjectChangesByPath Resync;
	Resync.Add(TEXT("/world/grp.visibility"), OneEntry);	// property-path resync → downgrade
	Resync.Add(TEXT("/world/other"), OneEntry);				// prim-path resync → structural

	UsdUtils::FObjectChangesByPath Info;
	Info.Add(TEXT("/world/a.visibility"), OneEntry);	// mapped field
	Info.Add(TEXT("/world/b.Visibility"), OneEntry);	// MINOR-6: case mismatch → dropped
	Info.Add(TEXT("/world/c.radius"), OneEntry);		// unmapped property → dropped

	FTheatreVmTestAccess::Collect(*Fx.Sync, Info, Resync);
	FPendingChanges Pending = FTheatreVmTestAccess::TakePending(*Fx.Sync);

	TestFalse(TEXT("No stage-level reset"), Pending.bStageLevelReset);
	TestEqual(TEXT("Exactly one structural resync root"), Pending.ResyncRoots.Num(), 1);
	TestTrue(TEXT("Prim-path resync stays structural"), Pending.ResyncRoots.Contains(TEXT("/world/other")));
	TestFalse(TEXT("Property-path resync is NOT a resync root"), Pending.ResyncRoots.Contains(TEXT("/world/grp.visibility")));
	TestFalse(TEXT("...and is not mapped to a prim resync either"), Pending.ResyncRoots.Contains(TEXT("/world/grp")));

	TestEqual(TEXT("Two info-change entries survive collection"), Pending.InfoChanges.Num(), 2);
	const ENodeField* GrpFields = Pending.InfoChanges.Find(TEXT("/world/grp"));
	if (TestNotNull(TEXT("Downgraded cascade lands on the owning prim"), GrpFields))
	{
		TestTrue(TEXT("Downgrade maps to ComputedVisible"), EnumHasAnyFlags(*GrpFields, ENodeField::ComputedVisible));
	}
	TestNotNull(TEXT("Lowercase 'visibility' info change mapped"), Pending.InfoChanges.Find(TEXT("/world/a")));
	TestNull(TEXT("MINOR-6: case-mismatched property dropped"), Pending.InfoChanges.Find(TEXT("/world/b")));
	TestNull(TEXT("Unmapped property dropped"), Pending.InfoChanges.Find(TEXT("/world/c")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmSessionVisibilityEchoSuppressionTest,
	"Theatre.Vm.SessionOps.VisibilityToggleOneSyncBatchEchoSuppressed", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmSessionVisibilityEchoSuppressionTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// The step-4 DoD: SetVisibility updates the snapshots and broadcasts exactly ONE
	// synchronous FieldsChanged batch, and when the op's own notice echo comes back
	// through the collector (property-path resyncs → ADR-07 downgrade → cascade), the
	// delta-compare emits ZERO additional records. The pxr authoring is swapped for the
	// synthetic backend; the classify/downgrade/reconcile/broadcast pipeline is the real
	// production code end to end. (The pxr MakeVisible/MakeInvisible authoring itself and
	// Epic's live converter are the LIVE-ONLY remainder — see the step report.)
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/grp"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/grp/a"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/grp/b"), TEXT("Mesh"), /*bVisible*/ false);	  // own-invisible: pinned on hide
	Fx.Attach();

	const FNodeId GrpId = Fx.IdOf(TEXT("/world/grp"));
	const FNodeId AId = Fx.IdOf(TEXT("/world/grp/a"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/grp/b"));

	int32 BatchCount = 0;
	TheatreVm::FBatch LastBatch;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			++BatchCount;
			LastBatch = Batch;
			ValidateOrderingRules(*this, Batch.Changes);
		});

	// Without a backend (and with no live stage in tests) the edit is impossible: honest
	// false, zero batches (ADR-07 return contract).
	TestFalse(TEXT("No stage/backend: edit impossible returns false"), Fx.Store->SetVisibility(GrpId, false));
	TestEqual(TEXT("...and broadcasts nothing"), BatchCount, 0);

	// Install the synthetic authoring backend — force-author parity: the prim and every
	// descendant imageable take the value (legacy ToggleVisibility semantics, ADR-07
	// behavior flag).
	FTheatreVmTestSessionBackend Backend;
	Backend.Source = &Fx.Source;
	Backend.AuthorVisibility = [&Fx](const TheatreVm::FNodeSnapshot& Snapshot, bool bVisible)
	{
		Fx.Source.SetVisible(TEXT("/world/grp"), bVisible);
		Fx.Source.SetVisible(TEXT("/world/grp/a"), bVisible);
		Fx.Source.SetVisible(TEXT("/world/grp/b"), bVisible);
		return true;
	};
	FTheatreVmTestAccess::SetSessionBackend(*Fx.Sync, MoveTemp(Backend));

	// --- The op: one synchronous FieldsChanged batch, delta-compared.
	TestTrue(TEXT("SetVisibility succeeds"), Fx.Store->SetVisibility(GrpId, false));
	TestEqual(TEXT("Exactly ONE synchronous batch"), BatchCount, 1);
	TestEqual(TEXT("All records are FieldsChanged"),
		CountType(LastBatch.Changes, EChangeType::FieldsChanged), LastBatch.Changes.Num());
	TestEqual(TEXT("Exactly the flipped nodes (own-invisible child pinned)"), LastBatch.Changes.Num(), 2);
	{
		TSet<FNodeId> Flipped;
		for (const TheatreVm::FChange& Change : LastBatch.Changes)
		{
			TestEqual(TEXT("ComputedVisible only"), Change.Fields, ENodeField::ComputedVisible);
			Flipped.Add(Change.Node);
		}
		TestTrue(TEXT("grp flipped"), Flipped.Contains(GrpId));
		TestTrue(TEXT("a flipped"), Flipped.Contains(AId));
		TestFalse(TEXT("pinned b emitted nothing"), Flipped.Contains(BId));
	}
	TestFalse(TEXT("Snapshot updated synchronously"), Fx.Store->FindNode(GrpId)->bComputedVisible);

	// Invalid targets: stale ID and pseudo-root return false without a batch.
	TestFalse(TEXT("Stale ID returns false"), Fx.Store->SetVisibility(0xDEADBEEFull, false));
	TestFalse(TEXT("Pseudo-root returns false"), Fx.Store->SetVisibility(Fx.Store->GetRoot(), false));
	TestEqual(TEXT("Invalid targets broadcast nothing"), BatchCount, 1);

	// --- The echo: exactly the notice shape Epic's converter produces for the authored
	// edit — one RESYNC entry per authored prim at its property path — pushed through the
	// REAL collector, then drained against the (already-updated) tree.
	{
		TArray<UsdUtils::FSdfChangeListEntry> OneEntry;
		OneEntry.AddDefaulted();
		UsdUtils::FObjectChangesByPath EchoInfo;
		UsdUtils::FObjectChangesByPath EchoResync;
		EchoResync.Add(TEXT("/world/grp.visibility"), OneEntry);
		EchoResync.Add(TEXT("/world/grp/a.visibility"), OneEntry);
		EchoResync.Add(TEXT("/world/grp/b.visibility"), OneEntry);
		FTheatreVmTestAccess::Collect(*Fx.Sync, EchoInfo, EchoResync);

		FPendingChanges Echo = FTheatreVmTestAccess::TakePending(*Fx.Sync);
		TestTrue(TEXT("Echo carries no structural resync roots (ADR-07 downgrade)"), Echo.ResyncRoots.IsEmpty());
		TestEqual(TEXT("Echo downgraded to per-prim cascades"), Echo.InfoChanges.Num(), 3);
		Fx.ApplyScoped(MoveTemp(Echo));
	}

	// THE DoD: zero emitted FieldsChanged beyond the synchronous one.
	TestEqual(TEXT("Echo produced ZERO additional batches"), BatchCount, 1);

	// --- And back on (exercises the MakeVisible ancestor-cascade shape; force-author
	// also flips the previously own-invisible child).
	TestTrue(TEXT("SetVisibility(true) succeeds"), Fx.Store->SetVisibility(GrpId, true));
	TestEqual(TEXT("One more synchronous batch"), BatchCount, 2);
	TestEqual(TEXT("Three nodes flipped (force-author overrode b's opinion)"), LastBatch.Changes.Num(), 3);
	{
		TArray<UsdUtils::FSdfChangeListEntry> OneEntry;
		OneEntry.AddDefaulted();
		UsdUtils::FObjectChangesByPath EchoInfo;
		UsdUtils::FObjectChangesByPath EchoResync;
		EchoResync.Add(TEXT("/world/grp.visibility"), OneEntry);
		EchoResync.Add(TEXT("/world/grp/a.visibility"), OneEntry);
		EchoResync.Add(TEXT("/world/grp/b.visibility"), OneEntry);
		FTheatreVmTestAccess::Collect(*Fx.Sync, EchoInfo, EchoResync);
		Fx.ApplyScoped(FTheatreVmTestAccess::TakePending(*Fx.Sync));
	}
	TestEqual(TEXT("Second echo also suppressed"), BatchCount, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmSessionPayloadToggleTest,
	"Theatre.Vm.SessionOps.PayloadToggleSyncFieldsStructureNoticeConfirmed", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmSessionPayloadToggleTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// SetPayloadLoaded: the PayloadLoaded field flips synchronously (one FieldsChanged
	// batch); the load/unload's STRUCTURAL fallout is deliberately notice-confirmed (R5) —
	// and when that echo resync arrives, its field delta-compare finds bPayloadLoaded
	// already up to date and emits structural records ONLY.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/asset"), TEXT("Xform"));
	Fx.Source.SetPayload(TEXT("/world/asset"), /*bHasPayload*/ true, /*bLoaded*/ true);
	Fx.Source.AddPrim(TEXT("/world/asset/child"), TEXT("Mesh"));
	Fx.Attach();

	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId AssetId = Fx.IdOf(TEXT("/world/asset"));
	const FNodeId ChildId = Fx.IdOf(TEXT("/world/asset/child"));

	int32 BatchCount = 0;
	TheatreVm::FBatch LastBatch;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			++BatchCount;
			LastBatch = Batch;
			ValidateOrderingRules(*this, Batch.Changes);
		});

	FTheatreVmTestSessionBackend Backend;
	Backend.Source = &Fx.Source;
	Backend.AuthorPayload = [&Fx](const TheatreVm::FNodeSnapshot& Snapshot, bool bLoaded)
	{
		Fx.Source.SetPayload(Snapshot.Path, /*bHasPayload*/ true, bLoaded);
		if (!bLoaded)
		{
			// Unloading the payload composes the child away — in the SOURCE; the tree only
			// learns via the (notice-confirmed) resync below.
			Fx.Source.RemovePrim(TEXT("/world/asset/child"));
		}
		return true;
	};
	FTheatreVmTestAccess::SetSessionBackend(*Fx.Sync, MoveTemp(Backend));

	// No authored payloads on /world: the edit is impossible.
	TestFalse(TEXT("No payload on the target: returns false"), Fx.Store->SetPayloadLoaded(WorldId, false));
	TestEqual(TEXT("...and broadcasts nothing"), BatchCount, 0);

	// --- The op.
	TestTrue(TEXT("SetPayloadLoaded(false) succeeds"), Fx.Store->SetPayloadLoaded(AssetId, false));
	TestEqual(TEXT("One synchronous batch"), BatchCount, 1);
	TestEqual(TEXT("Exactly one record"), LastBatch.Changes.Num(), 1);
	if (LastBatch.Changes.Num() == 1)
	{
		TestEqual(TEXT("FieldsChanged on the asset"), LastBatch.Changes[0].Node, AssetId);
		TestEqual(TEXT("PayloadLoaded only"), LastBatch.Changes[0].Fields, ENodeField::PayloadLoaded);
	}
	TestFalse(TEXT("Snapshot flipped synchronously"), Fx.Store->FindNode(AssetId)->bPayloadLoaded);
	TestNotNull(TEXT("Structure NOT changed synchronously (notice-confirmed, R5)"), Fx.Store->FindNode(ChildId));

	// --- The echo: a prim resync at the asset (what load/unload produces). Field
	// delta-compare is suppressed; the structural truth lands.
	FPendingChanges Echo;
	Echo.ResyncRoots.Add(TEXT("/world/asset"));
	Fx.ApplyScoped(MoveTemp(Echo));

	TestEqual(TEXT("Echo produced exactly one confirming batch"), BatchCount, 2);
	TestEqual(TEXT("Echo batch: zero FieldsChanged (PayloadLoaded already matched)"),
		CountType(LastBatch.Changes, EChangeType::FieldsChanged), 0);
	TestEqual(TEXT("Echo batch: the child's removal"), CountType(LastBatch.Changes, EChangeType::NodeRemoved), 1);
	TestNull(TEXT("Child gone after the confirming batch"), Fx.Store->FindNode(ChildId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmSessionDeferredFollowUpBatchTest,
	"Theatre.Vm.SessionOps.DeferredDuringBroadcastAppliesAsOneFollowUpBatch", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmSessionDeferredFollowUpBatchTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	ExpectVmEnsure(*this, TEXT("SetVisibility called from inside a VM broadcast"));

	// QA carry-over from step 3: the "deferred mutation applies as one follow-up batch"
	// matrix case was untestable then (no deferrable batch-producing mutation existed).
	// SetVisibility during OnBatch is exactly that: ensure fires, the edit applies after
	// the broadcast returns, and its effects arrive as ONE follow-up FieldsChanged batch.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Mesh"));
	Fx.Attach();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));

	FTheatreVmTestSessionBackend Backend;
	Backend.Source = &Fx.Source;
	Backend.AuthorVisibility = [&Fx](const TheatreVm::FNodeSnapshot& Snapshot, bool bVisible)
	{
		Fx.Source.SetVisible(Snapshot.Path, bVisible);
		return true;
	};
	FTheatreVmTestAccess::SetSessionBackend(*Fx.Sync, MoveTemp(Backend));

	TArray<TheatreVm::FBatch> Batches;
	bool bStillVisibleDuringBroadcast = false;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& Batch)
		{
			Batches.Add(Batch);
			ValidateOrderingRules(*this, Batch.Changes);
			if (Batches.Num() == 1)
			{
				// Contract violation on purpose: session op from inside a broadcast.
				TestTrue(TEXT("Deferred SetVisibility accepted"), Fx.Store->SetVisibility(AId, false));
				// NOT applied during the broadcast — post-batch reads still see the old value.
				bStillVisibleDuringBroadcast = Fx.Store->FindNode(AId)->bComputedVisible;
			}
		});

	// Trigger any structural batch.
	Fx.Source.AddPrim(TEXT("/world/c"), TEXT("Mesh"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/c"));
	Fx.ApplyScoped(MoveTemp(Pending));

	TestTrue(TEXT("Mutation NOT applied during the broadcast"), bStillVisibleDuringBroadcast);
	TestEqual(TEXT("Exactly one follow-up batch after the triggering one"), Batches.Num(), 2);
	if (Batches.Num() == 2)
	{
		TestEqual(TEXT("Follow-up is ONE FieldsChanged record"), Batches[1].Changes.Num(), 1);
		if (Batches[1].Changes.Num() == 1)
		{
			TestEqual(TEXT("Record type"), Batches[1].Changes[0].Type, EChangeType::FieldsChanged);
			TestEqual(TEXT("On the toggled node"), Batches[1].Changes[0].Node, AId);
			TestEqual(TEXT("ComputedVisible"), Batches[1].Changes[0].Fields, ENodeField::ComputedVisible);
		}
	}
	TestFalse(TEXT("Deferred edit applied after the broadcast"), Fx.Store->FindNode(AId)->bComputedVisible);
	TestEqual(TEXT("Queue fully drained"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStructuralOpsRoutingTest,
	"Theatre.Vm.StructuralOps.DispatchRoutingAndFailurePaths", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStructuralOpsRoutingTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	// Request* → dispatch routing over a faked dispatch boundary: correct atomic names and
	// args, notice-confirmed semantics (a successful dispatch mutates NOTHING locally),
	// and every failure path invoking FOnVmOpCompleted with bOk=false and mutating nothing.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a/geo"), TEXT("Mesh"));
	Fx.Source.AddPrim(TEXT("/world/b"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId WorldId = Fx.IdOf(TEXT("/world"));
	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));
	const FNodeId GeoId = Fx.IdOf(TEXT("/world/a/geo"));
	const FNodeId BId = Fx.IdOf(TEXT("/world/b"));
	const int32 NodesBefore = FTheatreVmTestAccess::GetTree(*Fx.Sync).Nodes.Num();

	int32 BatchCount = 0;
	Fx.Store->OnBatch().AddLambda([&](const TheatreVm::FBatch& /*Batch*/) { ++BatchCount; });

	FVmOpResult Result;
	int32 Completions = 0;
	const FOnVmOpCompleted Callback = FOnVmOpCompleted::CreateLambda(
		[&](const FVmOpResult& InResult)
		{
			++Completions;
			Result = InResult;
		});

	// --- No stage resolvable (no actor, no override): fail fast, nothing dispatched.
	Fx.Store->RequestDefinePrim(WorldId, TEXT("newPrim"), TEXT("Xform"), Callback);
	TestEqual(TEXT("Completion invoked"), Completions, 1);
	TestFalse(TEXT("No stage: bOk=false"), Result.bOk);
	TestTrue(TEXT("No stage: error names the stage"), Result.Error.Contains(TEXT("stage")));

	// --- Fake the dispatch boundary.
	FTheatreVmTestAccess::SetStagePathOverride(*Fx.Sync, TEXT("T:/fake/sq01_scene.usda"));
	TArray<TPair<FString, TArray<FString>>> Calls;
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[&Calls](const FString& Cmd, const TArray<FString>& Args)
		{
			Calls.Emplace(Cmd, Args);
			return FString(TEXT("true"));
		});

	// --- Define: atomic name + arg order per primlib/define_prim.py(layer, path, type).
	Fx.Store->RequestDefinePrim(WorldId, TEXT("newPrim"), TEXT("Xform"), Callback);
	TestEqual(TEXT("Define completed"), Completions, 2);
	TestTrue(TEXT("Define bOk"), Result.bOk);
	if (TestEqual(TEXT("One dispatch"), Calls.Num(), 1))
	{
		TestEqual(TEXT("Atomic"), Calls[0].Key, FString(TEXT("define_prim")));
		if (TestEqual(TEXT("Three args"), Calls[0].Value.Num(), 3))
		{
			TestEqual(TEXT("layer_path"), Calls[0].Value[0], FString(TEXT("T:/fake/sq01_scene.usda")));
			TestEqual(TEXT("prim_path"), Calls[0].Value[1], FString(TEXT("/world/newPrim")));
			TestEqual(TEXT("prim_type"), Calls[0].Value[2], FString(TEXT("Xform")));
		}
	}
	// Notice-confirmed (R5): the dispatch mutates NOTHING locally.
	TestEqual(TEXT("No local node minted"), Fx.Store->ResolveByPath(TEXT("/world/newPrim")), InvalidNodeId);
	TestEqual(TEXT("No batch from a structural request"), BatchCount, 0);

	// --- Define failure paths: invalid name / stale parent — no dispatch fired.
	Fx.Store->RequestDefinePrim(WorldId, TEXT("9bad"), TEXT("Xform"), Callback);
	TestFalse(TEXT("Invalid name: bOk=false"), Result.bOk);
	Fx.Store->RequestDefinePrim(0xDEADBEEFull, TEXT("fine"), TEXT("Xform"), Callback);
	TestFalse(TEXT("Stale parent: bOk=false"), Result.bOk);
	TestEqual(TEXT("Neither failure dispatched"), Calls.Num(), 1);

	// --- Delete: ancestor coverage — {a, a/geo} collapses to ONE delete_prim on /world/a.
	Fx.Store->RequestDelete(TArray<FNodeId>{AId, GeoId}, Callback);
	TestTrue(TEXT("Delete bOk"), Result.bOk);
	if (TestEqual(TEXT("Exactly one more dispatch"), Calls.Num(), 2))
	{
		TestEqual(TEXT("Atomic"), Calls[1].Key, FString(TEXT("delete_prim")));
		if (TestEqual(TEXT("Two args"), Calls[1].Value.Num(), 2))
		{
			TestEqual(TEXT("src_stage"), Calls[1].Value[0], FString(TEXT("T:/fake/sq01_scene.usda")));
			TestEqual(TEXT("covered descendant dropped"), Calls[1].Value[1], FString(TEXT("/world/a")));
		}
	}
	TestNotNull(TEXT("Notice-confirmed: node still live until the echo"), Fx.Store->FindNode(AId));

	// --- Duplicate.
	Fx.Store->RequestDuplicate(TArray<FNodeId>{BId}, Callback);
	TestTrue(TEXT("Duplicate bOk"), Result.bOk);
	if (TestEqual(TEXT("One more dispatch"), Calls.Num(), 3))
	{
		TestEqual(TEXT("Atomic"), Calls[2].Key, FString(TEXT("duplicate_prim")));
	}

	// --- Stale ID in a batch op: fail fast, nothing dispatched.
	Fx.Store->RequestDelete(TArray<FNodeId>{0xDEADBEEFull}, Callback);
	TestFalse(TEXT("Stale delete target: bOk=false"), Result.bOk);
	Fx.Store->RequestDuplicate(TArray<FNodeId>(), Callback);
	TestFalse(TEXT("Empty duplicate: bOk=false"), Result.bOk);
	TestEqual(TEXT("No dispatch for invalid batch ops"), Calls.Num(), 3);

	// --- Deliberately failing dispatch (raised exception → empty result): bOk=false,
	// nothing mutated.
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[&Calls](const FString& Cmd, const TArray<FString>& Args)
		{
			Calls.Emplace(Cmd, Args);
			return FString();
		});
	Fx.Store->RequestDelete(TArray<FNodeId>{BId}, Callback);
	TestFalse(TEXT("Raising dispatch: bOk=false"), Result.bOk);
	TestTrue(TEXT("Raising dispatch: error populated"), !Result.Error.IsEmpty());

	// --- Handler-reported failure ('false', quoted as EvaluateStatement can return it).
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[](const FString& /*Cmd*/, const TArray<FString>& /*Args*/) { return FString(TEXT("'false'")); });
	Fx.Store->RequestDelete(TArray<FNodeId>{BId}, Callback);
	TestFalse(TEXT("Handler false: bOk=false"), Result.bOk);

	// --- Quoted success payload is unwrapped.
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[](const FString& /*Cmd*/, const TArray<FString>& /*Args*/) { return FString(TEXT("'/world/newPrim'")); });
	Fx.Store->RequestDefinePrim(WorldId, TEXT("newPrim"), TEXT("Xform"), Callback);
	TestTrue(TEXT("Quoted payload: bOk"), Result.bOk);
	TestEqual(TEXT("Quoted payload unwrapped"), Result.PayloadJson, FString(TEXT("/world/newPrim")));

	// --- RequestRename is disabled (RISK-4: no rename_prim atomic).
	const int32 CallsBeforeRename = Calls.Num();
	Fx.Store->RequestRename(BId, TEXT("bNew"), Callback);
	TestFalse(TEXT("Rename disabled: bOk=false"), Result.bOk);
	TestTrue(TEXT("Rename disabled: 'atomic not available'"), Result.Error.Contains(TEXT("atomic not available")));
	TestEqual(TEXT("Rename never dispatches"), Calls.Num(), CallsBeforeRename);

	// --- Unbound completion delegates must not crash.
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[](const FString& /*Cmd*/, const TArray<FString>& /*Args*/) { return FString(TEXT("true")); });
	Fx.Store->RequestDuplicate(TArray<FNodeId>{BId});
	Fx.Store->RequestRename(BId, TEXT("x"));

	// Through it all: zero batches, zero local mutation (structure changes only via notices).
	TestEqual(TEXT("Zero batches across every structural op"), BatchCount, 0);
	TestEqual(TEXT("Tree node count untouched"), FTheatreVmTestAccess::GetTree(*Fx.Sync).Nodes.Num(), NodesBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmStructuralOpsReentrancyTest,
	"Theatre.Vm.StructuralOps.DeferredDuringBroadcastDispatchesAfter", THEATRE_VM_TEST_FLAGS)
bool FTheatreVmStructuralOpsReentrancyTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTest;

	ExpectVmEnsure(*this, TEXT("RequestDelete called from inside a VM broadcast"));

	// A structural request from inside a broadcast defers its DISPATCH (ensure + FIFO);
	// the dispatch fires when the deferred round runs, produces no follow-up batch (its
	// confirmation is the notice path — ADR-07), and the completion callback still lands.
	FStoreFixture Fx(*this);
	Fx.Source.AddPrim(TEXT("/world"), TEXT("Xform"));
	Fx.Source.AddPrim(TEXT("/world/a"), TEXT("Xform"));
	Fx.Attach();

	const FNodeId AId = Fx.IdOf(TEXT("/world/a"));

	FTheatreVmTestAccess::SetStagePathOverride(*Fx.Sync, TEXT("T:/fake/sq01_scene.usda"));
	TArray<TPair<FString, TArray<FString>>> Calls;
	FTheatreVmTestAccess::SetDispatchOverride(*Fx.Sync,
		[&Calls](const FString& Cmd, const TArray<FString>& Args)
		{
			Calls.Emplace(Cmd, Args);
			return FString(TEXT("true"));
		});

	int32 BatchCount = 0;
	int32 CallsDuringBroadcast = -1;
	bool bCompleted = false;
	FVmOpResult Result;
	Fx.Store->OnBatch().AddLambda(
		[&](const TheatreVm::FBatch& /*Batch*/)
		{
			++BatchCount;
			if (BatchCount == 1)
			{
				Fx.Store->RequestDelete(TArray<FNodeId>{AId},
					FOnVmOpCompleted::CreateLambda(
						[&](const FVmOpResult& InResult)
						{
							bCompleted = true;
							Result = InResult;
						}));
				CallsDuringBroadcast = Calls.Num();
			}
		});

	Fx.Source.AddPrim(TEXT("/world/c"), TEXT("Mesh"));
	FPendingChanges Pending;
	Pending.ResyncRoots.Add(TEXT("/world/c"));
	Fx.ApplyScoped(MoveTemp(Pending));

	TestEqual(TEXT("Dispatch NOT fired during the broadcast"), CallsDuringBroadcast, 0);
	TestEqual(TEXT("Dispatch fired in the deferred round"), Calls.Num(), 1);
	if (Calls.Num() == 1)
	{
		TestEqual(TEXT("Deferred dispatch hit delete_prim"), Calls[0].Key, FString(TEXT("delete_prim")));
	}
	TestTrue(TEXT("Completion delivered"), bCompleted);
	TestTrue(TEXT("Completion bOk"), Result.bOk);
	TestEqual(TEXT("No follow-up batch from a structural op (confirmation is the notice path)"), BatchCount, 1);
	TestNotNull(TEXT("Tree untouched until the (live-only) confirming notice"), Fx.Store->FindNode(AId));
	TestEqual(TEXT("Queue fully drained"), FTheatreVmTestAccess::NumDeferredMutations(*Fx.Sync), 0);
	return true;
}

#undef THEATRE_VM_TEST_FLAGS

#endif	  // WITH_DEV_AUTOMATION_TESTS
