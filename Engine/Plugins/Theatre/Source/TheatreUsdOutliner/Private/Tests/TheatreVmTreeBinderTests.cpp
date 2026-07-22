// Copyright Mihira Visual Labs Pvt Ltd.

// FTheatreVmTreeBinder automation tests (migration step 5, ADR-06 §B). Fully headless: no
// live FTheatreUsdStageVm/FTheatreVmBinding is constructed anywhere in this file — both
// require either a real editor stage actor or TheatreUsdOutlinerViewModels' Private/
// InstallForTest test seam, which is unreachable from this (downstream) module. Every
// store/widget touchpoint the binder needs is injected via the fully-injected constructor,
// driven here by a small in-test fake adjacency table and synthetic TheatreVm::FBatch
// objects — exactly the seam TheatreVmTreeBinder.h documents.
//
// Run: UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Theatre.Vm.TreeBinder" ...

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Widgets/TheatreVmTreeBinder.h"

namespace TheatreVmTreeBinderTest
{
	using namespace TheatreVm;
	using TheatreVm::FChange;	 // unity-build ambiguity guard vs the engine's global ::FChange (see TheatreVmReconciler.cpp)

	/** In-test data source: a plain adjacency table the test mutates directly. */
	struct FFakeTreeData
	{
		FNodeId RootId = 1;
		TMap<FNodeId, TArray<FNodeId>> ChildrenById;
		TSet<FNodeId> Expanded;

		void SetChildren(FNodeId Parent, TArray<FNodeId> Children)
		{
			ChildrenById.Add(Parent, MoveTemp(Children));
		}
	};

	static FTheatreVmTreeBinder::FGetChildrenFn MakeGetChildren(FFakeTreeData& Data)
	{
		return [&Data](FNodeId Id, TArray<FNodeId>& Out)
		{
			Out.Reset();
			if (const TArray<FNodeId>* Found = Data.ChildrenById.Find(Id))
			{
				Out = *Found;
			}
		};
	}

	static FTheatreVmTreeBinder::FGetRootIdFn MakeGetRootId(FFakeTreeData& Data)
	{
		return [&Data]() { return Data.RootId; };
	}

	static FTheatreVmTreeBinder::FIsExpandedFn MakeIsExpanded(FFakeTreeData& Data)
	{
		return [&Data](FNodeId Id) { return Data.Expanded.Contains(Id); };
	}

	static FChange MakeAdd(FNodeId Node, FNodeId NewParent, int32 Index)
	{
		FChange Change;
		Change.Type = EChangeType::NodeAdded;
		Change.Node = Node;
		Change.NewParent = NewParent;
		Change.IndexInParent = Index;
		return Change;
	}

	static FChange MakeRemove(FNodeId Node)
	{
		FChange Change;
		Change.Type = EChangeType::NodeRemoved;
		Change.Node = Node;
		return Change;
	}

	static FChange MakeMove(FNodeId Node, FNodeId OldParent, FNodeId NewParent, int32 Index)
	{
		FChange Change;
		Change.Type = EChangeType::NodeMoved;
		Change.Node = Node;
		Change.OldParent = OldParent;
		Change.NewParent = NewParent;
		Change.IndexInParent = Index;
		return Change;
	}

	static FChange MakeReorder(FNodeId Parent)
	{
		FChange Change;
		Change.Type = EChangeType::ChildrenReordered;
		Change.Node = Parent;
		return Change;
	}

	static FChange MakeRename(FNodeId Node)
	{
		FChange Change;
		Change.Type = EChangeType::NodeRenamed;
		Change.Node = Node;
		Change.OldPath = TEXT("/old");
		Change.NewPath = TEXT("/new");
		return Change;
	}

	static FChange MakeFieldsChanged(FNodeId Node)
	{
		FChange Change;
		Change.Type = EChangeType::FieldsChanged;
		Change.Node = Node;
		Change.Fields = ENodeField::ComputedVisible;
		return Change;
	}

	static FChange MakeStoreReset()
	{
		FChange Change;
		Change.Type = EChangeType::StoreReset;
		return Change;
	}
}	 // namespace TheatreVmTreeBinderTest

#define THEATRE_VM_TREEBINDER_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderAddTest,
	"Theatre.Vm.TreeBinder.AddInsertsAtIndexAndAppliesExpansion", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderAddTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	Data.Expanded.Add(10);	  // node 10 is pre-expanded from the binding's point of view

	int32 RefreshCount = 0;
	TArray<TPair<FNodeId, bool>> ExpansionCalls;

	FTheatreVmTreeBinder Binder(
		MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data),
		[&RefreshCount]() { ++RefreshCount; },
		[&ExpansionCalls](const TSharedRef<FTheatreVmTreeItem>& Item, bool bExpanded) { ExpansionCalls.Emplace(Item->Id, bExpanded); });

	FBatch Batch;
	Batch.Changes.Add(MakeAdd(10, Data.RootId, 0));
	Binder.ApplyBatch(Batch);

	TestEqual(TEXT("One refresh for one add"), RefreshCount, 1);
	TestEqual(TEXT("Root has one item"), Binder.GetRootItems().Num(), 1);
	if (Binder.GetRootItems().Num() == 1)
	{
		TestEqual(TEXT("Root item is node 10"), Binder.GetRootItems()[0]->Id, FNodeId(10));
	}
	TestTrue(TEXT("Item 10 tracked"), Binder.FindItem(10).IsValid());
	TestEqual(TEXT("Expansion applied exactly once"), ExpansionCalls.Num(), 1);
	if (ExpansionCalls.Num() == 1)
	{
		TestEqual(TEXT("Expansion applied to node 10"), ExpansionCalls[0].Key, FNodeId(10));
		TestTrue(TEXT("Expansion state came from IsExpandedFn (true)"), ExpansionCalls[0].Value);
	}

	// Add a second, non-expanded child at index 0 (before the first).
	Batch.Changes.Reset();
	Batch.Changes.Add(MakeAdd(11, Data.RootId, 0));
	Binder.ApplyBatch(Batch);

	TestEqual(TEXT("Two refreshes total"), RefreshCount, 2);
	TestEqual(TEXT("Root has two items"), Binder.GetRootItems().Num(), 2);
	if (Binder.GetRootItems().Num() == 2)
	{
		TestEqual(TEXT("New child inserted at index 0"), Binder.GetRootItems()[0]->Id, FNodeId(11));
		TestEqual(TEXT("Existing child pushed to index 1"), Binder.GetRootItems()[1]->Id, FNodeId(10));
	}
	if (TestEqual(TEXT("Two expansion calls total"), ExpansionCalls.Num(), 2))
	{
		TestFalse(TEXT("Second child's expansion applied as false"), ExpansionCalls[1].Value);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderRemoveTest,
	"Theatre.Vm.TreeBinder.RemoveDropsSubtreeFromMap", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderRemoveTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	int32 RefreshCount = 0;
	FTheatreVmTreeBinder Binder(
		MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data),
		[&RefreshCount]() { ++RefreshCount; });

	FBatch AddBatch;
	AddBatch.Changes.Add(MakeAdd(20, Data.RootId, 0));
	AddBatch.Changes.Add(MakeAdd(21, 20, 0));	  // grandchild — parent-before-child, same batch
	Binder.ApplyBatch(AddBatch);
	TestTrue(TEXT("Grandchild tracked before removal"), Binder.FindItem(21).IsValid());

	FBatch RemoveBatch;
	RemoveBatch.Changes.Add(MakeRemove(20));
	Binder.ApplyBatch(RemoveBatch);

	TestEqual(TEXT("Root has no items"), Binder.GetRootItems().Num(), 0);
	TestFalse(TEXT("Removed node untracked"), Binder.FindItem(20).IsValid());
	TestFalse(TEXT("Implied descendant untracked too (no records for it)"), Binder.FindItem(21).IsValid());
	TestEqual(TEXT("Two refreshes (one per batch)"), RefreshCount, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderMoveTest,
	"Theatre.Vm.TreeBinder.MoveRelocatesAcrossParents", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderMoveTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	FTheatreVmTreeBinder Binder(MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data));

	FBatch AddBatch;
	AddBatch.Changes.Add(MakeAdd(30, Data.RootId, 0));	  // parent A
	AddBatch.Changes.Add(MakeAdd(31, Data.RootId, 1));	  // parent B
	AddBatch.Changes.Add(MakeAdd(32, 30, 0));			  // child, under A
	Binder.ApplyBatch(AddBatch);

	FBatch MoveBatch;
	MoveBatch.Changes.Add(MakeMove(32, 30, 31, 0));
	Binder.ApplyBatch(MoveBatch);

	const TSharedPtr<FTheatreVmTreeItem> A = Binder.FindItem(30);
	const TSharedPtr<FTheatreVmTreeItem> B = Binder.FindItem(31);
	if (TestTrue(TEXT("Both parents tracked"), A.IsValid() && B.IsValid()))
	{
		TestEqual(TEXT("Moved out of A"), A->CachedChildren.Num(), 0);
		TestEqual(TEXT("Moved into B"), B->CachedChildren.Num(), 1);
		if (B->CachedChildren.Num() == 1)
		{
			TestEqual(TEXT("Moved node identity"), B->CachedChildren[0]->Id, FNodeId(32));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderReorderTest,
	"Theatre.Vm.TreeBinder.ReorderMatchesAuthoritativeOrder", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderReorderTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	FTheatreVmTreeBinder Binder(MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data));

	FBatch AddBatch;
	AddBatch.Changes.Add(MakeAdd(40, Data.RootId, 0));
	AddBatch.Changes.Add(MakeAdd(41, Data.RootId, 1));
	AddBatch.Changes.Add(MakeAdd(42, Data.RootId, 2));
	Binder.ApplyBatch(AddBatch);

	// The authoritative order (what GetChildren now reports) swaps 41 and 42.
	Data.SetChildren(Data.RootId, {40, 42, 41});

	FBatch ReorderBatch;
	ReorderBatch.Changes.Add(MakeReorder(Data.RootId));
	Binder.ApplyBatch(ReorderBatch);

	const TArray<TSharedPtr<FTheatreVmTreeItem>>& Root = Binder.GetRootItems();
	if (TestEqual(TEXT("Still three roots"), Root.Num(), 3))
	{
		TestEqual(TEXT("Order[0]"), Root[0]->Id, FNodeId(40));
		TestEqual(TEXT("Order[1]"), Root[1]->Id, FNodeId(42));
		TestEqual(TEXT("Order[2]"), Root[2]->Id, FNodeId(41));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderStoreResetTest,
	"Theatre.Vm.TreeBinder.StoreResetPreservesSurvivorIdentity", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderStoreResetTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	Data.SetChildren(Data.RootId, {50, 51});
	int32 RefreshCount = 0;
	TArray<FNodeId> ExpansionAppliedTo;
	FTheatreVmTreeBinder Binder(
		MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data),
		[&RefreshCount]() { ++RefreshCount; },
		[&ExpansionAppliedTo](const TSharedRef<FTheatreVmTreeItem>& Item, bool) { ExpansionAppliedTo.Add(Item->Id); });

	FBatch ResetBatch;
	ResetBatch.Changes.Add(MakeStoreReset());
	Binder.ApplyBatch(ResetBatch);

	TestEqual(TEXT("One refresh"), RefreshCount, 1);
	TestEqual(TEXT("Two roots after first reset"), Binder.GetRootItems().Num(), 2);
	// Every node is genuinely new on the FIRST reset — expansion applied to both.
	TestEqual(TEXT("Expansion applied to both fresh nodes"), ExpansionAppliedTo.Num(), 2);

	const TSharedPtr<FTheatreVmTreeItem> SurvivorBefore = Binder.FindItem(50);
	TestTrue(TEXT("Node 50 tracked"), SurvivorBefore.IsValid());

	// Second reset: 50 survives (same ID), 51 vanishes, 52 is genuinely new.
	Data.SetChildren(Data.RootId, {50, 52});
	ExpansionAppliedTo.Reset();
	Binder.ApplyBatch(ResetBatch);

	TestEqual(TEXT("Two refreshes total"), RefreshCount, 2);
	TestEqual(TEXT("Two roots after second reset"), Binder.GetRootItems().Num(), 2);
	TestFalse(TEXT("Node 51 dropped"), Binder.FindItem(51).IsValid());

	const TSharedPtr<FTheatreVmTreeItem> SurvivorAfter = Binder.FindItem(50);
	if (TestTrue(TEXT("Node 50 still tracked"), SurvivorAfter.IsValid()))
	{
		TestTrue(TEXT("Survivor identity preserved (same FTheatreVmTreeItem instance)"), SurvivorAfter == SurvivorBefore);
	}
	// Only the genuinely new node (52) gets expansion applied on the second reset — the
	// survivor (50) must not be touched (it may already be expanded/collapsed by the user).
	if (TestEqual(TEXT("Expansion applied only to the genuinely new node"), ExpansionAppliedTo.Num(), 1))
	{
		TestEqual(TEXT("New node is 52"), ExpansionAppliedTo[0], FNodeId(52));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderPresentationOnlyBatchTest,
	"Theatre.Vm.TreeBinder.RenameAndFieldsChangedAreStructuralNoOps", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderPresentationOnlyBatchTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	int32 RefreshCount = 0;
	FTheatreVmTreeBinder Binder(
		MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data),
		[&RefreshCount]() { ++RefreshCount; });

	FBatch AddBatch;
	AddBatch.Changes.Add(MakeAdd(60, Data.RootId, 0));
	Binder.ApplyBatch(AddBatch);
	TestEqual(TEXT("One refresh for the add"), RefreshCount, 1);

	// A batch containing ONLY rename/fields-changed records is presentation-only for this
	// binder (it caches no name/path/field data — see TheatreVmTreeBinder.h) and must not
	// trigger a tree refresh.
	FBatch PresentationBatch;
	PresentationBatch.Changes.Add(MakeRename(60));
	PresentationBatch.Changes.Add(MakeFieldsChanged(60));
	Binder.ApplyBatch(PresentationBatch);

	TestEqual(TEXT("No refresh for a rename/fields-only batch"), RefreshCount, 1);
	TestEqual(TEXT("Structure unchanged"), Binder.GetRootItems().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreVmTreeBinderSingleRefreshPerBatchTest,
	"Theatre.Vm.TreeBinder.MultipleStructuralChangesYieldOneRefresh", THEATRE_VM_TREEBINDER_TEST_FLAGS)
bool FTheatreVmTreeBinderSingleRefreshPerBatchTest::RunTest(const FString& Parameters)
{
	using namespace TheatreVmTreeBinderTest;

	FFakeTreeData Data;
	int32 RefreshCount = 0;
	FTheatreVmTreeBinder Binder(
		MakeGetChildren(Data), MakeGetRootId(Data), MakeIsExpanded(Data),
		[&RefreshCount]() { ++RefreshCount; });

	FBatch SetupBatch;
	SetupBatch.Changes.Add(MakeAdd(70, Data.RootId, 0));
	SetupBatch.Changes.Add(MakeAdd(71, Data.RootId, 1));
	Binder.ApplyBatch(SetupBatch);
	TestEqual(TEXT("One refresh for the setup batch"), RefreshCount, 1);

	// ADR-03 rule 2 order within one batch: removes → adds → reorders.
	Data.SetChildren(Data.RootId, {72, 70});	 // authoritative order after this batch applies
	FBatch MixedBatch;
	MixedBatch.Changes.Add(MakeRemove(71));
	MixedBatch.Changes.Add(MakeAdd(72, Data.RootId, 0));
	MixedBatch.Changes.Add(MakeReorder(Data.RootId));
	Binder.ApplyBatch(MixedBatch);

	TestEqual(TEXT("Exactly one refresh for a batch with remove+add+reorder"), RefreshCount, 2);
	const TArray<TSharedPtr<FTheatreVmTreeItem>>& Root = Binder.GetRootItems();
	if (TestEqual(TEXT("Two roots remain"), Root.Num(), 2))
	{
		TestEqual(TEXT("Order[0]"), Root[0]->Id, FNodeId(72));
		TestEqual(TEXT("Order[1]"), Root[1]->Id, FNodeId(70));
	}
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
