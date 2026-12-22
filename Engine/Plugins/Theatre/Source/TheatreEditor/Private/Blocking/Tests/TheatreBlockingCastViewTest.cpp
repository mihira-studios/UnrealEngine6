// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreRouteRow.h"
#include "../TheatreBlockingCastLayout.h"

#include <cmath>

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  PURE tests for choreoGRAPH's Cast view and "Arrive with" pill (doc 94 15.10 slices 5 and 9, slice S5): the column layout over rows,
 *  the pill / status / badge sentences, and the viewport Shift-click toggle rule. No world, no Python, no widgets.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Blocking.Cast; Automation RunTests Theatre.Route.Edit.SyncPillText;
 *       Automation RunTests Theatre.Blocking.Group.ViewportToggleRules; Quit"
 */

namespace
{
	TheatreRouteRow::FRow CastTestRow(std::initializer_list<int32> ByMember)
	{
		TheatreRouteRow::FRow Row;
		Row.Source = TheatreRouteRow::ERowSource::Synced;
		Row.MarkIndexByMember = TArray<int32>(ByMember);
		return Row;
	}

	/** Every mark of every member (index < count) appears in exactly one column, and each member's marks read left to right in order. */
	bool CastEveryMarkOnceInOrder(const TArray<TheatreBlockingCast::FCastColumn>& Columns, const TArray<int32>& Counts)
	{
		for (int32 M = 0; M < Counts.Num(); ++M)
		{
			TArray<int32> Seen;
			for (const TheatreBlockingCast::FCastColumn& C : Columns)
			{
				if (C.MarkIndexByMember.IsValidIndex(M) && C.MarkIndexByMember[M] != INDEX_NONE)
				{
					Seen.Add(C.MarkIndexByMember[M]);
				}
			}
			if (Seen.Num() != Counts[M])
			{
				return false;
			}
			for (int32 I = 0; I < Seen.Num(); ++I)
			{
				if (Seen[I] != I)
				{
					return false;
				}
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingCastColumnLayoutTest, "Theatre.Blocking.Cast.ColumnLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingCastColumnLayoutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingCast;

	// A: S a1 a2 a3; B: S b1 b2. Rows {a1,b1}, {a3,b2}; a2 in no row -> START, row 0, a2 alone, row 1.
	{
		TheatreRouteRow::FRowMembership Membership;
		Membership.Rows.Add(CastTestRow({ 1, 1 }));
		Membership.Rows.Add(CastTestRow({ 3, 2 }));
		const TArray<int32> Counts = { 4, 3 };
		const TArray<FCastColumn> Cols = ComputeColumns(Counts, Membership, 0);
		TestEqual(TEXT("4 columns"), Cols.Num(), 4);
		if (Cols.Num() == 4)
		{
			TestTrue(TEXT("column 0 = START of both"), Cols[0].Kind == EColumnKind::Start && Cols[0].MarkIndexByMember == TArray<int32>({ 0, 0 }));
			TestTrue(TEXT("column 1 = row 0"), Cols[1].Kind == EColumnKind::Row && Cols[1].RowIndex == 0 && Cols[1].MarkIndexByMember == TArray<int32>({ 1, 1 }));
			TestTrue(TEXT("column 2 = a2 alone, blank for B"), Cols[2].Kind == EColumnKind::Single && Cols[2].MarkIndexByMember == TArray<int32>({ 2, INDEX_NONE }) && !Cols[2].bOutOfOrder);
			TestTrue(TEXT("column 3 = row 1"), Cols[3].Kind == EColumnKind::Row && Cols[3].RowIndex == 1 && Cols[3].MarkIndexByMember == TArray<int32>({ 3, 2 }));
		}
		TestTrue(TEXT("every mark once, in route order"), CastEveryMarkOnceInOrder(Cols, Counts));
	}

	// Marks in no row, ready at the same time: the leader's first, then member order.
	{
		const TheatreRouteRow::FRowMembership None;
		const TArray<int32> Counts = { 2, 2 };
		const TArray<FCastColumn> LeaderA = ComputeColumns(Counts, None, 0);
		const TArray<FCastColumn> LeaderB = ComputeColumns(Counts, None, 1);
		TestEqual(TEXT("no rows: START + one column per mark"), LeaderA.Num(), 3);
		if (LeaderA.Num() == 3 && LeaderB.Num() == 3)
		{
			TestTrue(TEXT("leader A: a1 first"), LeaderA[1].MarkIndexByMember == TArray<int32>({ 1, INDEX_NONE }));
			TestTrue(TEXT("leader B: b1 first"), LeaderB[1].MarkIndexByMember == TArray<int32>({ INDEX_NONE, 1 }));
		}
	}

	// A partial row (a member absent from it) and a member whose take did not read (0 marks: blank everywhere).
	{
		TheatreRouteRow::FRowMembership Membership;
		Membership.Rows.Add(CastTestRow({ 1, INDEX_NONE, 1 }));
		const TArray<int32> Counts = { 2, 0, 2 };
		const TArray<FCastColumn> Cols = ComputeColumns(Counts, Membership, 0);
		TestEqual(TEXT("START + the row"), Cols.Num(), 2);
		if (Cols.Num() == 2)
		{
			TestTrue(TEXT("unread member blank at START"), Cols[0].MarkIndexByMember == TArray<int32>({ 0, INDEX_NONE, 0 }));
			TestTrue(TEXT("row has a and c only"), Cols[1].MarkIndexByMember == TArray<int32>({ 1, INDEX_NONE, 1 }));
		}
		TestTrue(TEXT("every mark once"), CastEveryMarkOnceInOrder(Cols, Counts));
	}

	// Crossed rows: A's a1 rows with B's b2, A's a2 with B's b1. Nothing is ready: the leader's next mark goes alone, flagged.
	{
		TheatreRouteRow::FRowMembership Membership;
		Membership.Rows.Add(CastTestRow({ 1, 2 }));
		Membership.Rows.Add(CastTestRow({ 2, 1 }));
		const TArray<int32> Counts = { 3, 3 };
		const TArray<FCastColumn> Cols = ComputeColumns(Counts, Membership, 0);
		TestEqual(TEXT("START, a1 apart, row 1, rest of row 0"), Cols.Num(), 4);
		if (Cols.Num() == 4)
		{
			TestTrue(TEXT("a1 laid out apart, out of row order, naming row 0"),
				Cols[1].Kind == EColumnKind::Single && Cols[1].bOutOfOrder && Cols[1].RowIndex == 0 && Cols[1].MarkIndexByMember == TArray<int32>({ 1, INDEX_NONE }));
			TestTrue(TEXT("row 1 whole"), Cols[2].Kind == EColumnKind::Row && Cols[2].RowIndex == 1 && Cols[2].MarkIndexByMember == TArray<int32>({ 2, 1 }));
			TestTrue(TEXT("row 0 with B's mark only"), Cols[3].Kind == EColumnKind::Row && Cols[3].RowIndex == 0 && Cols[3].MarkIndexByMember == TArray<int32>({ INDEX_NONE, 2 }));
		}
		TestTrue(TEXT("crossed: still every mark once, in route order"), CastEveryMarkOnceInOrder(Cols, Counts));
	}

	// Nothing read: no columns at all.
	{
		TestEqual(TEXT("no members"), ComputeColumns({}, TheatreRouteRow::FRowMembership(), INDEX_NONE).Num(), 0);
		TestEqual(TEXT("members with no marks"), ComputeColumns({ 0, 0 }, TheatreRouteRow::FRowMembership(), 0).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditSyncPillTextTest, "Theatre.Route.Edit.SyncPillText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteEditSyncPillTextTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingCast;

	FTheatreRouteSyncView None;
	TestEqual(TEXT("on its own"), SyncPillLabel(None), FString(TEXT("Arrive with: (on its own)")));
	TestTrue(TEXT("no status line without a sync"), SyncStatusLine(None).Text.IsEmpty());
	TestTrue(TEXT("no badge without a sync"), SyncCellBadge(None).Text.IsEmpty());

	FTheatreRouteSyncView S;
	S.bSet = true;
	S.LeaderCharacter = TEXT("Manny1");
	S.LeaderMark = TEXT("m004");
	TestEqual(TEXT("together"), SyncPillLabel(S), FString(TEXT("Arrive with Manny1 at m004")));
	S.OffsetSeconds = 0.5;
	TestEqual(TEXT("after"), SyncPillLabel(S), FString(TEXT("Arrive 0.5 s after Manny1 at m004")));
	TestEqual(TEXT("badge after"), SyncCellBadge(S).Text, FString(TEXT("with Manny1 +0.5 s")));
	S.OffsetSeconds = -0.25;
	TestEqual(TEXT("before"), SyncPillLabel(S), FString(TEXT("Arrive 0.25 s before Manny1 at m004")));
	S.OffsetSeconds = 0.0;

	// Status: no preview yet, met, late (amber), not playing (amber), refused (red), a stored problem wins (red).
	TestEqual(TEXT("predicting"), SyncStatusLine(S).Text, FString(TEXT("predicting...")));
	S.bHasPreview = true;
	S.Status = TEXT("met");
	S.Message = TEXT("keeps up with Manny1: arrives 3.20 s");
	TestTrue(TEXT("met: the preview's sentence, neutral"), SyncStatusLine(S).Text == S.Message && SyncStatusLine(S).Tone == ESyncTone::Neutral);
	TestEqual(TEXT("met badge"), SyncCellBadge(S).Text, FString(TEXT("with Manny1")));
	S.Status = TEXT("late");
	S.LateSeconds = 0.4;
	S.Message = TEXT("0.40 s late at m005 even at a sprint");
	TestTrue(TEXT("late: amber, the preview's sentence"), SyncStatusLine(S).Tone == ESyncTone::Warning && SyncStatusLine(S).Text == S.Message);
	TestTrue(TEXT("late badge: amber seconds"), SyncCellBadge(S).Text == TEXT("0.4 s late") && SyncCellBadge(S).Tone == ESyncTone::Warning);
	S.Message.Reset();
	TestEqual(TEXT("late without a sentence: fallback"), SyncStatusLine(S).Text, FString(TEXT("0.4 s late at this mark")));
	S.Status = TEXT("early");
	S.LateSeconds = 0.0;
	S.EarlySeconds = 0.6;
	TestEqual(TEXT("early badge"), SyncCellBadge(S).Text, FString(TEXT("0.6 s early")));
	S.Status = TEXT("not_playing");
	TestTrue(TEXT("not playing: amber"), SyncStatusLine(S).Tone == ESyncTone::Warning);
	S.Status = TEXT("refused");
	TestTrue(TEXT("refused: red"), SyncStatusLine(S).Tone == ESyncTone::Problem);
	TestTrue(TEXT("refused badge: broken"), SyncCellBadge(S).Text == TEXT("broken"));
	S.Status = TEXT("met");
	S.Problems.Add(TEXT("m005 arrives with Manny1's m004, but that mark no longer exists."));
	TestTrue(TEXT("a stored problem wins, red"), SyncStatusLine(S).Tone == ESyncTone::Problem && SyncStatusLine(S).Text == S.Problems[0]);
	S.Problems.Reset();

	// Basis line.
	S.Basis = TEXT("recorded");
	TestEqual(TEXT("recorded basis"), SyncBasisLine(S), FString(TEXT("predicted from Manny1's recording")));
	S.Basis = TEXT("plan");
	TestEqual(TEXT("plan basis"), SyncBasisLine(S), FString(TEXT("predicted from Manny1's plan (not recorded yet)")));

	// Leader-side note.
	TArray<FTheatreRouteFollowerView> Followers;
	TestTrue(TEXT("no followers: no note"), FollowedByNote(Followers).IsEmpty());
	FTheatreRouteFollowerView F;
	F.Character = TEXT("Manny2");
	Followers.Add(F);
	TestEqual(TEXT("one"), FollowedByNote(Followers), FString(TEXT("Manny2 arrives with this mark")));
	F.Character = TEXT("Manny3");
	Followers.Add(F);
	TestEqual(TEXT("two"), FollowedByNote(Followers), FString(TEXT("Manny2 and Manny3 arrive with this mark")));
	F.Character = TEXT("Manny4");
	Followers.Add(F);
	TestEqual(TEXT("three"), FollowedByNote(Followers), FString(TEXT("Manny2, Manny3 and Manny4 arrive with this mark")));

	// Offset field.
	double Offset = 99.0;
	TestTrue(TEXT("blank = 0"), ParseOffsetSeconds(TEXT(""), false, Offset) && Offset == 0.0);
	TestTrue(TEXT("0.5 after"), ParseOffsetSeconds(TEXT("0.5"), false, Offset) && Offset == 0.5);
	TestTrue(TEXT("0.5 before"), ParseOffsetSeconds(TEXT(" 0.5 "), true, Offset) && Offset == -0.5);
	TestTrue(TEXT("0 before stays 0 (never -0)"), ParseOffsetSeconds(TEXT("0"), true, Offset) && Offset == 0.0 && !std::signbit(Offset));
	TestFalse(TEXT("negative refused (after / before carries the sign)"), ParseOffsetSeconds(TEXT("-1"), false, Offset));
	TestFalse(TEXT("text refused"), ParseOffsetSeconds(TEXT("soon"), false, Offset));

	TestEqual(TEXT("seconds format 2"), FormatSeconds(2.0), FString(TEXT("2")));
	TestEqual(TEXT("seconds format 1.25"), FormatSeconds(1.25), FString(TEXT("1.25")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGroupViewportToggleRulesTest, "Theatre.Blocking.Group.ViewportToggleRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGroupViewportToggleRulesTest::RunTest(const FString& /*Parameters*/)
{
	const FString A = TEXT("/world/s/chr/a");
	const FString B = TEXT("/world/s/chr/b");
	const FString Box = TEXT("/world/s/prp/box");
	const FString Stranger = TEXT("/world/s/chr/stranger");
	FTheatreBlockingShellState S;
	S.CastPrims = { A, B, Box };
	S.AddGroupMember(A);

	TestTrue(TEXT("no Shift: nothing"), S.DecideViewportToggle(B, false, false) == ETheatreBlockingViewportToggle::None);
	TestTrue(TEXT("a pick / placement armed: nothing (one click tool at a time)"), S.DecideViewportToggle(B, true, true) == ETheatreBlockingViewportToggle::None);
	TestTrue(TEXT("not a stage prim (a mark handle): nothing"), S.DecideViewportToggle(FString(), true, false) == ETheatreBlockingViewportToggle::None);
	TestTrue(TEXT("unticked character: added"), S.DecideViewportToggle(B, true, false) == ETheatreBlockingViewportToggle::Added);
	TestTrue(TEXT("ticked character: removed"), S.DecideViewportToggle(A, true, false) == ETheatreBlockingViewportToggle::Removed);
	TestTrue(TEXT("a prop: not a character"), S.DecideViewportToggle(Box, true, false) == ETheatreBlockingViewportToggle::NotCharacter);
	TestTrue(TEXT("a character outside the cast: not in the cast"), S.DecideViewportToggle(Stranger, true, false) == ETheatreBlockingViewportToggle::NotInCast);
	TestEqual(TEXT("deciding changes nothing"), S.SelectedGroup.Num(), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
