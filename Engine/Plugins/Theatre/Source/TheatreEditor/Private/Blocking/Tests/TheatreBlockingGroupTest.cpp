// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBlockingMode.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE selection rules of choreoGRAPH's "several characters selected" UI state (doc 94 15.10 slice 1): the selection is a
 *  subset of the cast, the leader is always a member (the first ticked by default), removing the leader picks the next member, one
 *  member is not a group, and the sync choice / spacing defaults and guards. No world, no Python, no mode instance.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Blocking.Group, or
 *       -ExecCmds="Automation RunTests Theatre.Blocking.Group; Quit"
 */

namespace
{
	FTheatreBlockingShellState GroupStateWithCast()
	{
		FTheatreBlockingShellState S;
		S.CastPrims = { TEXT("/world/s/chr/a"), TEXT("/world/s/chr/b"), TEXT("/world/s/chr/c"), TEXT("/world/s/chr/d") };
		return S;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGroupSelectionRulesTest, "Theatre.Blocking.Group.SelectionRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGroupSelectionRulesTest::RunTest(const FString& /*Parameters*/)
{
	const FString A = TEXT("/world/s/chr/a");
	const FString B = TEXT("/world/s/chr/b");
	const FString C = TEXT("/world/s/chr/c");
	const FString D = TEXT("/world/s/chr/d");

	// Defaults (lead 2026-10-24 rulings 1 and 4; "every mark" is the main agent's default).
	{
		const FTheatreBlockingShellState S;
		TestTrue(TEXT("default sync: every mark"), S.SyncPolicy == TheatreRouteRow::ESyncPolicy::EveryMark);
		TestTrue(TEXT("default spacing: 100 cm"), S.RowSpacingCm == 100.0);
		TestFalse(TEXT("empty: not a group"), S.IsGroup());
		TestTrue(TEXT("empty: no leader"), S.GroupLeader.IsEmpty());
	}

	// Ticking: subset of the cast, each once, first ticked leads; one member is not a group.
	{
		FTheatreBlockingShellState S = GroupStateWithCast();
		TestFalse(TEXT("a prim not in the cast is refused"), S.AddGroupMember(TEXT("/world/s/prp/box")));
		TestFalse(TEXT("an empty prim is refused"), S.AddGroupMember(FString()));
		TestTrue(TEXT("tick b"), S.AddGroupMember(B));
		TestEqual(TEXT("first ticked leads"), S.GroupLeader, B);
		TestFalse(TEXT("one member is not a group"), S.IsGroup());
		TestTrue(TEXT("... so no leader is offered"), S.GetLeaderIfGroup().IsEmpty());
		TestFalse(TEXT("ticking b twice is refused"), S.AddGroupMember(B));
		TestTrue(TEXT("tick a"), S.AddGroupMember(A));
		TestTrue(TEXT("two members: a group"), S.IsGroup());
		TestEqual(TEXT("the leader stays the first ticked"), S.GetLeaderIfGroup(), B);
		TestTrue(TEXT("order as ticked"), S.SelectedGroup == TArray<FString>({ B, A }));
	}

	// Leader choice: only a member.
	{
		FTheatreBlockingShellState S = GroupStateWithCast();
		S.AddGroupMember(A);
		S.AddGroupMember(B);
		TestFalse(TEXT("a non-member cannot lead"), S.SetGroupLeader(C));
		TestEqual(TEXT("... the leader is unchanged"), S.GroupLeader, A);
		TestTrue(TEXT("a member can"), S.SetGroupLeader(B));
		TestEqual(TEXT("... b leads"), S.GroupLeader, B);
		TestFalse(TEXT("setting the same leader changes nothing"), S.SetGroupLeader(B));
	}

	// Removing the leader picks the next member (the one ticked after it; the first when it was last).
	{
		FTheatreBlockingShellState S = GroupStateWithCast();
		S.AddGroupMember(A);
		S.AddGroupMember(B);
		S.AddGroupMember(C);
		S.SetGroupLeader(B);
		TestTrue(TEXT("remove the leader b"), S.RemoveGroupMember(B));
		TestEqual(TEXT("-> c (ticked after b) leads"), S.GroupLeader, C);
		TestTrue(TEXT("remove the leader c (last)"), S.RemoveGroupMember(C));
		TestEqual(TEXT("-> wraps to the first, a"), S.GroupLeader, A);
		TestFalse(TEXT("one member left: not a group"), S.IsGroup());
		TestTrue(TEXT("remove a non-leader that is not selected: refused"), !S.RemoveGroupMember(D));
		TestTrue(TEXT("remove the last member"), S.RemoveGroupMember(A));
		TestTrue(TEXT("-> no leader"), S.GroupLeader.IsEmpty());
		TestEqual(TEXT("-> empty"), S.SelectedGroup.Num(), 0);
	}
	{
		// Removing a non-leader keeps the leader.
		FTheatreBlockingShellState S = GroupStateWithCast();
		S.AddGroupMember(A);
		S.AddGroupMember(B);
		S.AddGroupMember(C);
		S.RemoveGroupMember(B);
		TestEqual(TEXT("non-leader removed: a still leads"), S.GroupLeader, A);
		TestTrue(TEXT("clear"), S.ClearGroup());
		TestTrue(TEXT("cleared: nothing selected, no leader"), S.SelectedGroup.Num() == 0 && S.GroupLeader.IsEmpty());
		TestFalse(TEXT("clearing twice changes nothing"), S.ClearGroup());
	}

	// Normalising (after the cast changed, or after loading): the rules hold again.
	{
		FTheatreBlockingShellState S = GroupStateWithCast();
		S.SelectedGroup = { A, TEXT(""), B, A, TEXT("/world/s/chr/gone"), C };
		S.GroupLeader = B;
		S.CastPrims.Remove(B); // the leader left the cast
		TestTrue(TEXT("normalise changes it"), S.NormalizeGroup());
		TestTrue(TEXT("empty, duplicate and non-cast members dropped"), S.SelectedGroup == TArray<FString>({ A, C }));
		TestEqual(TEXT("the leader left: the member after it (c) leads"), S.GroupLeader, C);
		TestFalse(TEXT("normalising again changes nothing"), S.NormalizeGroup());
	}
	{
		FTheatreBlockingShellState S = GroupStateWithCast();
		S.SelectedGroup = { C, D };
		S.GroupLeader = TEXT("/world/s/chr/nobody");
		S.NormalizeGroup();
		TestEqual(TEXT("a leader that is not a member -> the first member"), S.GroupLeader, C);
		S.SelectedGroup = { C };
		S.GroupLeader.Reset();
		S.NormalizeGroup();
		TestEqual(TEXT("members but no leader -> the first member"), S.GroupLeader, C);
		S.CastPrims.Reset();
		S.NormalizeGroup();
		TestTrue(TEXT("no cast -> no group, no leader"), S.SelectedGroup.Num() == 0 && S.GroupLeader.IsEmpty());
	}

	// Spacing: finite and > 0 only.
	{
		FTheatreBlockingShellState S;
		TestTrue(TEXT("150 cm accepted"), S.SetRowSpacingCm(150.0));
		TestTrue(TEXT("... stored"), S.RowSpacingCm == 150.0);
		TestFalse(TEXT("0 refused"), S.SetRowSpacingCm(0.0));
		TestFalse(TEXT("negative refused"), S.SetRowSpacingCm(-20.0));
		TestFalse(TEXT("NaN refused"), S.SetRowSpacingCm(std::numeric_limits<double>::quiet_NaN()));
		TestTrue(TEXT("... still 150"), S.RowSpacingCm == 150.0);
		S.RowSpacingCm = -5.0; // a bad persisted value
		S.NormalizeGroup();
		TestTrue(TEXT("normalise restores the default spacing"), S.RowSpacingCm == TheatreRouteRow::GDefaultSpacingCm);
	}

	// The sync choice's persisted words are the row-sync atomic's ("every" | "stops", doc 94 15.6).
	{
		TheatreRouteRow::ESyncPolicy P = TheatreRouteRow::ESyncPolicy::EveryMark;
		TestEqual(TEXT("every"), FString(TheatreRouteRow::LexToString(TheatreRouteRow::ESyncPolicy::EveryMark)), FString(TEXT("every")));
		TestEqual(TEXT("stops"), FString(TheatreRouteRow::LexToString(TheatreRouteRow::ESyncPolicy::StopsAndGoal)), FString(TEXT("stops")));
		TestTrue(TEXT("parse stops"), TheatreRouteRow::TryParseSyncPolicy(TEXT("stops"), P) && P == TheatreRouteRow::ESyncPolicy::StopsAndGoal);
		TestFalse(TEXT("parse junk refused"), TheatreRouteRow::TryParseSyncPolicy(TEXT("STOPS"), P));
		TestTrue(TEXT("... unchanged"), P == TheatreRouteRow::ESyncPolicy::StopsAndGoal);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
