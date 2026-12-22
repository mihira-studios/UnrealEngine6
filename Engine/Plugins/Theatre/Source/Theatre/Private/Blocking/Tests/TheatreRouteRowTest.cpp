// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteRow.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE row rules behind choreoGRAPH's multi-character authoring (doc 94 section 15, slice 2): where each character's mark
 *  of a new row goes (direction of travel, right = (-dir.Y, dir.X) in UE, left to right as they stand, centred slots at the spacing, the
 *  degenerate fallbacks), which marks form a row (sync links, the ordinal pass rule and its refusal), and re-pointing a star of links to a
 *  new leader with exact offsets (refused for a chain or mixed leaders). No world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Row, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Row; Quit"
 */

namespace
{
	using namespace TheatreRouteRow;

	bool RowNear(const FVector& A, const FVector& B, double Tolerance = 1e-6)
	{
		return A.Equals(B, Tolerance);
	}

	FRowMarkInput RowMark(const TCHAR* Name, const TCHAR* LeaderTake = TEXT(""), const TCHAR* LeaderMark = TEXT(""), double Offset = 0.0)
	{
		FRowMarkInput Mark;
		Mark.Name = Name;
		Mark.SyncLeaderTakePath = LeaderTake;
		Mark.SyncLeaderMark = LeaderMark;
		Mark.SyncOffsetSeconds = Offset;
		return Mark;
	}

	FRowMemberInput RowMember(const TCHAR* Take, const TCHAR* Name, const TArray<FRowMarkInput>& Marks)
	{
		FRowMemberInput Member;
		Member.TakePath = Take;
		Member.DisplayName = Name;
		Member.Marks = Marks;
		return Member;
	}

	FRowLayoutInput RowLayoutInput(const TArray<FVector>& Anchors, const FVector& Click, double SpacingCm = GDefaultSpacingCm)
	{
		FRowLayoutInput In;
		In.AnchorLocations = Anchors;
		In.Click = Click;
		In.SpacingCm = SpacingCm;
		return In;
	}

	const FSyncEdit* RowFindEdit(const FReLeaderResult& Result, int32 Member, const TCHAR* MarkName)
	{
		return Result.Edits.FindByPredicate([Member, MarkName](const FSyncEdit& E) { return E.MemberIndex == Member && E.MarkName == MarkName; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowSlotsTest, "Theatre.Route.Row.Slots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowSlotsTest::RunTest(const FString& /*Parameters*/)
{
	// N = 1..4 characters standing on a line across +X (centred on the origin), walking to a click 500 cm ahead: slots centred on the
	// click, spacing apart.
	const FVector Click(500.0, 0.0, 20.0);
	for (int32 N = 1; N <= 4; ++N)
	{
		TArray<FVector> Anchors;
		for (int32 I = 0; I < N; ++I)
		{
			Anchors.Add(FVector(0.0, (I - 0.5 * (N - 1)) * 80.0, 0.0));
		}
		for (const double Spacing : { GDefaultSpacingCm, 150.0 })
		{
			const FRowLayout Layout = LayoutRow(RowLayoutInput(Anchors, Click, Spacing));
			TestEqual(FString::Printf(TEXT("N=%d: one slot per member"), N), Layout.SlotOfMember.Num(), N);
			TestTrue(FString::Printf(TEXT("N=%d: travel direction"), N), Layout.Source == EDirectionSource::Travel);
			FVector Sum = FVector::ZeroVector;
			for (int32 I = 0; I < N; ++I)
			{
				// Member I stands at y = (I - (N-1)/2) x 80: already left to right, so it takes slot I.
				const FVector Expected(500.0, (I - 0.5 * (N - 1)) * Spacing, 20.0);
				TestTrue(FString::Printf(TEXT("N=%d spacing %.0f: member %d at %s"), N, Spacing, I, *Expected.ToString()),
					RowNear(Layout.SlotOfMember[I], Expected));
				Sum += Layout.SlotOfMember[I];
			}
			TestTrue(FString::Printf(TEXT("N=%d: centred on the click"), N), RowNear(Sum / static_cast<double>(N), Click));
			if (N >= 2)
			{
				TestTrue(FString::Printf(TEXT("N=%d: neighbours exactly the spacing apart"), N),
					FMath::IsNearlyEqual(FVector::Dist(Layout.SlotOfMember[1], Layout.SlotOfMember[0]), Spacing, 1e-6));
			}
		}
	}
	TestTrue(TEXT("the default spacing is the lead's 100 cm"), GDefaultSpacingCm == 100.0);
	TestEqual(TEXT("no members -> no slots"), LayoutRow(RowLayoutInput(TArray<FVector>(), Click)).SlotOfMember.Num(), 0);
	TestTrue(TEXT("slot helper: the middle of three is the centre"), RowNear(SlotLocation(Click, FVector(0, 1, 0), 1, 3, 100.0), Click));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowRightIsUePlusYTest, "Theatre.Route.Row.RightIsUePlusY",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowRightIsUePlusYTest::RunTest(const FString& /*Parameters*/)
{
	// UE: Z-up, +X forward, +Y right (left-handed). Forward (1,0) -> right (0,1).
	TestTrue(TEXT("forward +X -> right +Y"), RowNear(RightOf(FVector(1, 0, 0)), FVector(0, 1, 0)));
	TestTrue(TEXT("forward +Y -> right -X"), RowNear(RightOf(FVector(0, 1, 0)), FVector(-1, 0, 0)));
	TestTrue(TEXT("forward -X -> right -Y"), RowNear(RightOf(FVector(-1, 0, 0)), FVector(0, -1, 0)));
	TestTrue(TEXT("length and height ignored"), RowNear(RightOf(FVector(300, 0, 80)), FVector(0, 1, 0)));
	TestTrue(TEXT("a vertical direction has no right"), RightOf(FVector(0, 0, 1)).IsNearlyZero());
	TestTrue(TEXT("DirectionFromRight inverts RightOf"), RowNear(RightOf(DirectionFromRight(FVector(0.6, 0.8, 0))), FVector(0.6, 0.8, 0)));

	// The character standing on the +Y side of a +X walk takes the right-hand (+Y) slot.
	const FRowLayout Layout = LayoutRow(RowLayoutInput({ FVector(0, 40, 0), FVector(0, -40, 0) }, FVector(400, 0, 0)));
	TestTrue(TEXT("right axis is +Y"), RowNear(Layout.Right, FVector(0, 1, 0)));
	TestTrue(TEXT("+Y stander -> the +Y slot"), RowNear(Layout.SlotOfMember[0], FVector(400, 50, 0)));
	TestTrue(TEXT("-Y stander -> the -Y slot"), RowNear(Layout.SlotOfMember[1], FVector(400, -50, 0)));
	TestTrue(TEXT("left to right = member 1 then member 0"), Layout.LeftToRight == TArray<int32>({ 1, 0 }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowOrderAsTheyStandTest, "Theatre.Route.Row.OrderAsTheyStand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowOrderAsTheyStandTest::RunTest(const FString& /*Parameters*/)
{
	// Walking +X (centroid on the x axis); members out of member order across the walk: y = +50, -80, +30 -> left to right 1, 2, 0.
	{
		const FRowLayout Layout = LayoutRow(RowLayoutInput({ FVector(0, 50, 0), FVector(0, -80, 0), FVector(0, 30, 0) }, FVector(600, 0, 0)));
		TestTrue(TEXT("order by where they stand"), Layout.LeftToRight == TArray<int32>({ 1, 2, 0 }));
		TestTrue(TEXT("member 1 leftmost"), RowNear(Layout.SlotOfMember[1], FVector(600, -100, 0)));
		TestTrue(TEXT("member 2 centre"), RowNear(Layout.SlotOfMember[2], FVector(600, 0, 0)));
		TestTrue(TEXT("member 0 rightmost"), RowNear(Layout.SlotOfMember[0], FVector(600, 100, 0)));
	}
	// A 90-degree left turn: they stood across +X walking +X (member 0 on the left at y = -50); the next row is toward +Y from there.
	// Facing +Y, right is -X; member 0 must stay on the LEFT of the new row (largest x is leftmost) - nobody crosses lanes.
	{
		const FRowLayout Layout = LayoutRow(RowLayoutInput({ FVector(-50, 0, 0), FVector(50, 0, 0) }, FVector(0, 500, 0)));
		TestTrue(TEXT("turn: right is -X"), RowNear(Layout.Right, FVector(-1, 0, 0)));
		TestTrue(TEXT("turn: x = +50 stander is leftmost"), Layout.LeftToRight == TArray<int32>({ 1, 0 }));
		TestTrue(TEXT("turn: it takes the left (+X) slot"), RowNear(Layout.SlotOfMember[1], FVector(50, 500, 0)));
	}
	// Equal offsets keep member order (stable).
	TestTrue(TEXT("ties keep member order"), OrderLeftToRight({ FVector(0, 0, 0), FVector(100, 0, 0), FVector(-30, -5, 0) }, FVector(0, 1, 0))
		== TArray<int32>({ 2, 0, 1 }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowDegenerateDirectionTest, "Theatre.Route.Row.DegenerateDirection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowDegenerateDirectionTest::RunTest(const FString& /*Parameters*/)
{
	const TArray<FVector> Anchors = { FVector(0, -50, 0), FVector(0, 50, 0) }; // centroid at the origin
	{
		// Within 10 cm of the centroid, a previous row exists: its across axis.
		FRowLayoutInput In = RowLayoutInput(Anchors, FVector(6, 0, 0));
		In.PreviousRight = FVector(0, 2, 0);
		In.CameraRight = FVector(1, 0, 0);
		const FRowLayout Layout = LayoutRow(In);
		TestTrue(TEXT("previous row's axis"), Layout.Source == EDirectionSource::PreviousRow);
		TestTrue(TEXT("... its right kept"), RowNear(Layout.Right, FVector(0, 1, 0)));
		TestTrue(TEXT("... travel +X"), RowNear(Layout.Direction, FVector(1, 0, 0)));
	}
	{
		// No previous row: the camera's right (its height ignored).
		FRowLayoutInput In = RowLayoutInput(Anchors, FVector(0, 0, 0));
		In.CameraRight = FVector(1, 0, -0.3);
		const FRowLayout Layout = LayoutRow(In);
		TestTrue(TEXT("camera right"), Layout.Source == EDirectionSource::CameraRight);
		TestTrue(TEXT("... right = +X"), RowNear(Layout.Right, FVector(1, 0, 0)));
		TestTrue(TEXT("... travel -Y"), RowNear(Layout.Direction, FVector(0, -1, 0)));
		TestTrue(TEXT("... slots centred on the click across +X"), RowNear(Layout.SlotOfMember[0], FVector(-50, 0, 0))
			|| RowNear(Layout.SlotOfMember[0], FVector(50, 0, 0)));
	}
	{
		// A previous axis with no horizontal length is no axis: the camera.
		FRowLayoutInput In = RowLayoutInput(Anchors, FVector(0, 0, 0));
		In.PreviousRight = FVector(0, 0, 1);
		In.CameraRight = FVector(0, 1, 0);
		TestTrue(TEXT("vertical previous axis -> camera"), LayoutRow(In).Source == EDirectionSource::CameraRight);
	}
	{
		// Nothing horizontal anywhere: +X travel, +Y right.
		FRowLayoutInput In = RowLayoutInput(Anchors, FVector(0, 0, 0));
		In.CameraRight = FVector(0, 0, 1);
		const FRowLayout Layout = LayoutRow(In);
		TestTrue(TEXT("world default"), Layout.Source == EDirectionSource::WorldDefault);
		TestTrue(TEXT("... right +Y"), RowNear(Layout.Right, FVector(0, 1, 0)));
	}
	// The boundary: exactly 10 cm (2D; height ignored) is degenerate, just over is a direction.
	{
		FRowLayoutInput In = RowLayoutInput(Anchors, FVector(10, 0, 500));
		In.CameraRight = FVector(0, 1, 0);
		TestTrue(TEXT("10 cm, 5 m up: degenerate"), LayoutRow(In).Source == EDirectionSource::CameraRight);
		In.Click = FVector(10.5, 0, 0);
		TestTrue(TEXT("10.5 cm: travel"), LayoutRow(In).Source == EDirectionSource::Travel);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowMembershipSyncedTest, "Theatre.Route.Row.MembershipSynced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowMembershipSyncedTest::RunTest(const FString& /*Parameters*/)
{
	const TCHAR* TA = TEXT("/t/a");
	const TCHAR* TB = TEXT("/t/b");
	const TCHAR* TC = TEXT("/t/c");
	// "Every mark" shape: B and C arrive with each of A's marks.
	const FRowMemberInput A = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")) });
	const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")),
		RowMark(TEXT("m002"), TA, TEXT("m002"), 0.5) });
	const FRowMemberInput C = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m003"), TA, TEXT("m001")),
		RowMark(TEXT("m004"), TA, TEXT("m002")) });
	{
		const FRowMembership M = ComputeMembership({ A, B, C });
		TestEqual(TEXT("two synced rows"), M.Rows.Num(), 2);
		if (M.Rows.Num() == 2)
		{
			TestTrue(TEXT("row 0 = everyone's first mark"), M.Rows[0].MarkIndexByMember == TArray<int32>({ 1, 1, 1 }));
			TestTrue(TEXT("row 1 = everyone's second mark"), M.Rows[1].MarkIndexByMember == TArray<int32>({ 2, 2, 2 }));
			TestTrue(TEXT("synced source"), M.Rows[0].Source == ERowSource::Synced);
		}
		TestEqual(TEXT("START is in no row"), M.FindRow(0, 0), INDEX_NONE);
		TestEqual(TEXT("FindRow: C's m004 is row 1"), M.FindRow(2, 2), 1);
		TestEqual(TEXT("no mismatch"), M.Mismatches.Num(), 0);
	}
	{
		// Partial selection: the leader is NOT selected - B's and C's marks naming the same leader mark are still a row.
		const FRowMembership M = ComputeMembership({ B, C });
		TestEqual(TEXT("leader outside: rows of the followers"), M.Rows.Num(), 2);
		if (M.Rows.Num() == 2)
		{
			TestTrue(TEXT("... B m001 with C m003"), M.Rows[0].MarkIndexByMember == TArray<int32>({ 1, 1 }));
		}
	}
	{
		// A superset: D has no links; it simply has no mark in the synced rows (and its loose marks find no partner).
		const FRowMemberInput D = RowMember(TEXT("/t/d"), TEXT("Manny4"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")) });
		const FRowMembership M = ComputeMembership({ A, B, D });
		TestEqual(TEXT("superset: still two rows"), M.Rows.Num(), 2);
		if (M.Rows.Num() == 2)
		{
			TestEqual(TEXT("... D absent"), M.Rows[0].MarkIndexByMember[2], INDEX_NONE);
		}
	}
	{
		// A chain C -> B -> A at one spot is ONE row (connected links).
		const FRowMemberInput B2 = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")) });
		const FRowMemberInput C2 = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TB, TEXT("m001")) });
		const FRowMemberInput A2 = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")) });
		const FRowMembership M = ComputeMembership({ A2, B2, C2 });
		TestEqual(TEXT("chain: one row"), M.Rows.Num(), 1);
		if (M.Rows.Num() == 1)
		{
			TestTrue(TEXT("... of all three"), M.Rows[0].MarkIndexByMember == TArray<int32>({ 1, 1, 1 }));
		}
	}
	{
		// Two of B's marks arrive with the same leader mark: no row, both listed as ambiguous with the leader's.
		const FRowMemberInput B3 = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")),
			RowMark(TEXT("m002"), TA, TEXT("m001")) });
		const FRowMembership M = ComputeMembership({ A, B3 });
		TestEqual(TEXT("ambiguous: no row"), M.Rows.Num(), 0);
		TestEqual(TEXT("... three marks listed"), M.AmbiguousMarks.Num(), 3);
	}
	TestEqual(TEXT("one member is not a group: no rows"), ComputeMembership({ A }).Rows.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowMembershipOrdinalMismatchTest, "Theatre.Route.Row.MembershipOrdinalMismatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowMembershipOrdinalMismatchTest::RunTest(const FString& /*Parameters*/)
{
	const TCHAR* TA = TEXT("/t/a");
	const TCHAR* TB = TEXT("/t/b");
	// "Stops and goal" shape: A START, pass, pass, STOP (synced), pass (goal side); B the same with its STOP arriving with A's.
	const FRowMemberInput A = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")),
		RowMark(TEXT("m003")), RowMark(TEXT("m004")) });
	const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")),
		RowMark(TEXT("m005"), TA, TEXT("m003")), RowMark(TEXT("m006")) });
	{
		const FRowMembership M = ComputeMembership({ A, B });
		// Interval 0 (START .. the synced row): two pass marks each -> two ordinal rows; after the synced row: one each -> one more.
		TestEqual(TEXT("1 synced + 3 ordinal rows"), M.Rows.Num(), 4);
		TestEqual(TEXT("A m001 with B m001"), M.FindRow(0, 1), M.FindRow(1, 1));
		TestEqual(TEXT("A m002 with B m002"), M.FindRow(0, 2), M.FindRow(1, 2));
		TestEqual(TEXT("A m004 with B m006"), M.FindRow(0, 4), M.FindRow(1, 4));
		TestTrue(TEXT("pass rows are ordinal"), M.FindRow(0, 1) != INDEX_NONE && M.Rows[M.FindRow(0, 1)].Source == ERowSource::Ordinal);
		TestTrue(TEXT("the STOP row is synced"), M.FindRow(0, 3) != INDEX_NONE && M.Rows[M.FindRow(0, 3)].Source == ERowSource::Synced);
		TestEqual(TEXT("no mismatch"), M.Mismatches.Num(), 0);
		TestTrue(TEXT("rows in route order"), M.FindRow(0, 1) < M.FindRow(0, 2) && M.FindRow(0, 2) < M.FindRow(0, 3) && M.FindRow(0, 3) < M.FindRow(0, 4));
	}
	{
		// B gains an extra pass mark before the STOP: counts 2 vs 3 -> those marks are in NO row, said once; the rest unaffected.
		const FRowMemberInput BExtra = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")),
			RowMark(TEXT("m007")), RowMark(TEXT("m005"), TA, TEXT("m003")), RowMark(TEXT("m006")) });
		const FRowMembership M = ComputeMembership({ A, BExtra });
		TestEqual(TEXT("one mismatch"), M.Mismatches.Num(), 1);
		if (M.Mismatches.Num() == 1)
		{
			TestEqual(TEXT("... in the first interval"), M.Mismatches[0].IntervalIndex, 0);
			TestTrue(TEXT("... counts 2 and 3"), M.Mismatches[0].UnsyncedCountByMember == TArray<int32>({ 2, 3 }));
		}
		TestEqual(TEXT("A m001: no row"), M.FindRow(0, 1), INDEX_NONE);
		TestEqual(TEXT("B m007: no row"), M.FindRow(1, 3), INDEX_NONE);
		TestTrue(TEXT("the synced STOP row survives"), M.FindRow(0, 3) != INDEX_NONE && M.FindRow(0, 3) == M.FindRow(1, 4));
		TestTrue(TEXT("the interval after it still pairs"), M.FindRow(0, 4) != INDEX_NONE && M.FindRow(0, 4) == M.FindRow(1, 5));
	}
	{
		// Two full rows in opposite orders on the two routes: no ordinal rows at all.
		const FRowMemberInput A2 = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")),
			RowMark(TEXT("m003")) });
		const FRowMemberInput B2 = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m003")),
			RowMark(TEXT("m002")), RowMark(TEXT("m003"), TA, TEXT("m001")) });
		const FRowMembership M = ComputeMembership({ A2, B2 });
		TestTrue(TEXT("crossed"), M.bFullRowsCrossed);
		TestEqual(TEXT("only the two synced rows"), M.Rows.Num(), 2);
		TestEqual(TEXT("A m002 alone"), M.FindRow(0, 2), INDEX_NONE);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowReLeaderOffsetsTest, "Theatre.Route.Row.ReLeaderOffsets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowReLeaderOffsetsTest::RunTest(const FString& /*Parameters*/)
{
	const TCHAR* TA = TEXT("/t/a");
	const TCHAR* TB = TEXT("/t/b");
	const TCHAR* TC = TEXT("/t/c");
	// A leads; B is 0.5 s after A at m001, on time at m002; C is 0.2 s after A at m001, on time at m002, and follows X (outside) at m003.
	const FRowMemberInput A = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")) });
	const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001"), 0.5),
		RowMark(TEXT("m002"), TA, TEXT("m002")) });
	const FRowMemberInput C = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m004"), TA, TEXT("m001"), 0.2),
		RowMark(TEXT("m005"), TA, TEXT("m002")), RowMark(TEXT("m006"), TEXT("/t/x"), TEXT("m009"), 1.0) });
	const TArray<FRowMemberInput> Members = { A, B, C };

	const FReLeaderResult R = ReLeader(Members, 1);
	TestTrue(TEXT("a star: allowed"), R.bOk);
	TestEqual(TEXT("old leader named"), R.OldLeaderTakePath, FString(TA));
	TestEqual(TEXT("2 clears + 2 on the old leader + 2 on C"), R.Edits.Num(), 6);
	if (const FSyncEdit* E = RowFindEdit(R, 1, TEXT("m001")))
	{
		TestTrue(TEXT("B m001 cleared"), E->IsClear());
	}
	else
	{
		AddError(TEXT("B m001 has no edit"));
	}
	if (const FSyncEdit* E = RowFindEdit(R, 0, TEXT("m001")))
	{
		TestEqual(TEXT("A m001 -> B's m001"), E->LeaderMark, FString(TEXT("m001")));
		TestEqual(TEXT("... on B's take"), E->LeaderTakePath, FString(TB));
		TestTrue(TEXT("... off(A->B) = -off(B->A) = -0.5"), FMath::IsNearlyEqual(E->OffsetSeconds, -0.5, 1e-12));
	}
	else
	{
		AddError(TEXT("A m001 has no edit"));
	}
	if (const FSyncEdit* E = RowFindEdit(R, 0, TEXT("m002")))
	{
		// 0 stays 0 - never "-0.00".
		TestEqual(TEXT("A m002: 0 stays 0"), FString::Printf(TEXT("%.2f"), E->OffsetSeconds), FString(TEXT("0.00")));
	}
	else
	{
		AddError(TEXT("A m002 has no edit"));
	}
	if (const FSyncEdit* E = RowFindEdit(R, 2, TEXT("m004")))
	{
		TestEqual(TEXT("C m004 -> B's m001"), E->LeaderMark, FString(TEXT("m001")));
		TestTrue(TEXT("... off(C->B) = 0.2 - 0.5 = -0.3"), FMath::IsNearlyEqual(E->OffsetSeconds, -0.3, 1e-12));
	}
	else
	{
		AddError(TEXT("C m004 has no edit"));
	}
	if (const FSyncEdit* E = RowFindEdit(R, 2, TEXT("m005")))
	{
		TestEqual(TEXT("C m005 -> B's m002, 0 stays 0"), FString::Printf(TEXT("%s %.2f"), *E->LeaderMark, E->OffsetSeconds), FString(TEXT("m002 0.00")));
	}
	else
	{
		AddError(TEXT("C m005 has no edit"));
	}
	TestNull(TEXT("C's link to a character outside the selection is untouched"), RowFindEdit(R, 2, TEXT("m006")));
	TestTrue(TEXT("clears come first"), R.Edits.Num() >= 2 && R.Edits[0].IsClear() && R.Edits[1].IsClear());

	// Round trip: back to A gives the original offsets.
	{
		TArray<FRowMemberInput> After = Members;
		for (const FSyncEdit& E : R.Edits)
		{
			FRowMarkInput& Mark = After[E.MemberIndex].Marks[E.MarkIndex];
			Mark.SyncLeaderTakePath = E.LeaderTakePath;
			Mark.SyncLeaderMark = E.LeaderMark;
			Mark.SyncOffsetSeconds = E.OffsetSeconds;
		}
		const FReLeaderResult Back = ReLeader(After, 0);
		TestTrue(TEXT("back to A: allowed"), Back.bOk);
		const FSyncEdit* CBack = RowFindEdit(Back, 2, TEXT("m004"));
		TestTrue(TEXT("back to A: C is 0.2 s after A again"), CBack && CBack->LeaderTakePath == TA && FMath::IsNearlyEqual(CBack->OffsetSeconds, 0.2, 1e-12));
		const FSyncEdit* BBack = RowFindEdit(Back, 1, TEXT("m001"));
		TestTrue(TEXT("back to A: B is 0.5 s after A again"), BBack && FMath::IsNearlyEqual(BBack->OffsetSeconds, 0.5, 1e-12));
	}

	// Already the leader / no links: allowed, nothing to do.
	{
		const FReLeaderResult Same = ReLeader(Members, 0);
		TestTrue(TEXT("already the leader: OK, no edits"), Same.bOk && Same.Edits.Num() == 0);
		const FRowMemberInput Loose = RowMember(TEXT("/t/d"), TEXT("Manny4"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")) });
		const FReLeaderResult None = ReLeader({ A, Loose }, 1);
		TestTrue(TEXT("no links: OK, no edits"), None.bOk && None.Edits.Num() == 0 && None.OldLeaderTakePath.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowReLeaderRefusesChainTest, "Theatre.Route.Row.ReLeaderRefusesChain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowReLeaderRefusesChainTest::RunTest(const FString& /*Parameters*/)
{
	const TCHAR* TA = TEXT("/t/a");
	const TCHAR* TB = TEXT("/t/b");
	const TCHAR* TC = TEXT("/t/c");
	const FRowMemberInput A = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")), RowMark(TEXT("m002")) });
	{
		// Chain: B -> A, C -> B.
		const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")) });
		const FRowMemberInput C = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TB, TEXT("m001")) });
		for (int32 NewLeader = 0; NewLeader < 3; ++NewLeader)
		{
			const FReLeaderResult R = ReLeader({ A, B, C }, NewLeader);
			TestFalse(FString::Printf(TEXT("chain refused (new leader %d)"), NewLeader), R.bOk);
			TestTrue(TEXT("... with the reason"), R.RefusedReason.Contains(TEXT("different leaders")));
			TestEqual(TEXT("... and nothing to write"), R.Edits.Num(), 0);
		}
	}
	{
		// Mixed leaders: B -> A at m001, B -> C at m002.
		const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")),
			RowMark(TEXT("m002"), TC, TEXT("m001")) });
		const FRowMemberInput C = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m001")) });
		const FReLeaderResult R = ReLeader({ A, B, C }, 2);
		TestFalse(TEXT("mixed leaders refused"), R.bOk);
		TestTrue(TEXT("... with the reason"), R.RefusedReason.Contains(TEXT("different leaders")));
	}
	{
		// A star, but C follows a leader mark the new leader B does not arrive with: refused whole, naming who.
		const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")) });
		const FRowMemberInput C = RowMember(TC, TEXT("Manny3"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")),
			RowMark(TEXT("m002"), TA, TEXT("m002")) });
		const FReLeaderResult R = ReLeader({ A, B, C }, 1);
		TestFalse(TEXT("new leader missing from a row: refused"), R.bOk);
		TestTrue(TEXT("... naming it"), R.RefusedReason.Contains(TEXT("Manny2 has no mark")));
		TestEqual(TEXT("... nothing half-done"), R.Edits.Num(), 0);
	}
	{
		// The old leader's mark already follows someone outside the selection: re-pointing would overwrite that link.
		const FRowMemberInput A2 = RowMember(TA, TEXT("Manny1"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TEXT("/t/x"), TEXT("m003")) });
		const FRowMemberInput B = RowMember(TB, TEXT("Manny2"), { RowMark(TEXT("m000")), RowMark(TEXT("m001"), TA, TEXT("m001")) });
		const FReLeaderResult R = ReLeader({ A2, B }, 1);
		TestFalse(TEXT("old leader's mark already synced outside: refused"), R.bOk);
		TestTrue(TEXT("... saying so"), R.RefusedReason.Contains(TEXT("already arrives with")));
	}
	TestFalse(TEXT("an index outside the selection: refused"), ReLeader({ A }, 3).bOk);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
