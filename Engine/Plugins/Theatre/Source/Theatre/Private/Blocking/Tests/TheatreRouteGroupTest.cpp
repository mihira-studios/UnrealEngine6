// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteGroup.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE "+ Row" builder of choreoGRAPH's multi-character authoring (doc 94 section 15, slice 4): TheatreRouteGroup::PlanRow
 *  turns the selected characters' takes and a click into ONE batch - an add_route_mark per member take (explicit take_path, leader first),
 *  then apply_route_row_sync with NO take_path (doc 94 section 16 point 5) - names predicted from each take's serial, refused as a whole
 *  (never a partial row) with one message naming everyone and why. Ground is a fake function; no world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Row.BuildSteps, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Row.BuildSteps; Quit"
 *  Slices 6-8 (drag, row edits, row vault) are at the bottom: Theatre.Route.Row.DragSteps, .EditSteps.*, .VaultAcceptPartial.
 */

namespace
{
	using namespace TheatreRouteGroup;
	using TheatreRouteRow::FRowMarkInput;
	using TheatreRouteRow::ESyncPolicy;

	FRowMarkInput GrpMark(const TCHAR* Name, const FVector& At, const TCHAR* Kind, const TCHAR* LeaderTake = TEXT(""), const TCHAR* LeaderMark = TEXT(""))
	{
		FRowMarkInput Mark;
		Mark.Name = Name;
		Mark.Location = At;
		Mark.Kind = Kind;
		Mark.SyncLeaderTakePath = LeaderTake;
		Mark.SyncLeaderMark = LeaderMark;
		return Mark;
	}

	/** A readable character take standing at (X, Y, 0) with a START and one GOAL there, next serial Serial. */
	FRowMember GrpMember(const TCHAR* Name, const TCHAR* Take, double Y, int32 Serial)
	{
		FRowMember M;
		M.DisplayName = Name;
		M.TakePath = Take;
		M.Body = TEXT("character");
		M.NextSerial = Serial;
		M.Marks = { GrpMark(TEXT("m001"), FVector(0.0, Y, 0.0), TEXT("START")), GrpMark(TEXT("m002"), FVector(100.0, Y, 0.0), TEXT("GOAL")) };
		M.Anchor = FVector(100.0, Y, 0.0);
		return M;
	}

	FRowPlanInput GrpThree(ESyncPolicy Policy = ESyncPolicy::EveryMark)
	{
		FRowPlanInput In;
		In.Members = { GrpMember(TEXT("Manny1"), TEXT("/t/a"), -100.0, 3), GrpMember(TEXT("Manny2"), TEXT("/t/b"), 0.0, 7), GrpMember(TEXT("Manny3"), TEXT("/t/c"), 100.0, 12) };
		In.LeaderIndex = 1; // Manny2 leads: proves the leader's add goes first, not member 0's
		In.Policy = Policy;
		In.Click = FVector(600.0, 0.0, 30.0);
		return In;
	}

	TOptional<double> GrpFlatGround(const FVector&)
	{
		return 0.0;
	}

	FString GrpStr(const FTheatreRouteEditStep& Step, const TCHAR* Field)
	{
		FString Out;
		if (Step.Kwargs.IsValid())
		{
			Step.Kwargs->TryGetStringField(Field, Out);
		}
		return Out;
	}

	/** rows[RowIndex] of a row-sync step: (leader_mark, [(take_path, mark_name)]). */
	bool GrpRow(const FTheatreRouteEditStep& Step, int32 RowIndex, FString& OutLeaderMark, TArray<TPair<FString, FString>>& OutFollowers)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Step.Kwargs.IsValid() || !Step.Kwargs->TryGetArrayField(TEXT("rows"), Rows) || !Rows || !Rows->IsValidIndex(RowIndex))
		{
			return false;
		}
		const TSharedPtr<FJsonObject> Row = (*Rows)[RowIndex]->AsObject();
		OutLeaderMark = Row->GetStringField(TEXT("leader_mark"));
		OutFollowers.Reset();
		for (const TSharedPtr<FJsonValue>& F : Row->GetArrayField(TEXT("followers")))
		{
			const TSharedPtr<FJsonObject> FO = F->AsObject();
			OutFollowers.Emplace(FO->GetStringField(TEXT("take_path")), FO->GetStringField(TEXT("mark_name")));
		}
		return true;
	}

	int32 GrpNumRows(const FTheatreRouteEditStep& Step)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		return (Step.Kwargs.IsValid() && Step.Kwargs->TryGetArrayField(TEXT("rows"), Rows) && Rows) ? Rows->Num() : -1;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsOrderTest, "Theatre.Route.Row.BuildSteps.Order",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsOrderTest::RunTest(const FString& /*Parameters*/)
{
	const FRowPlan P = PlanRow(GrpThree(), GrpFlatGround);
	TestTrue(TEXT("planned"), P.bOk);
	if (!TestEqual(TEXT("three adds + one row sync"), P.Steps.Num(), 4))
	{
		return false;
	}
	TestEqual(TEXT("step 0 adds"), P.Steps[0].Cmd, FString(TEXT("animlib.add_route_mark")));
	TestEqual(TEXT("leader (Manny2) first"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/b")));
	TestEqual(TEXT("then Manny1"), GrpStr(P.Steps[1], TEXT("take_path")), FString(TEXT("/t/a")));
	TestEqual(TEXT("then Manny3"), GrpStr(P.Steps[2], TEXT("take_path")), FString(TEXT("/t/c")));
	TestEqual(TEXT("row sync LAST (kinds are judged after the adds)"), P.Steps[3].Cmd, FString(TEXT("animlib.apply_route_row_sync")));
	TestEqual(TEXT("policy every"), GrpStr(P.Steps[3], TEXT("policy")), FString(TEXT("every")));
	TestEqual(TEXT("one row under every"), GrpNumRows(P.Steps[3]), 1);

	// Slots: the click is the row's centre, 100 cm apart across +X travel, left to right as they stand (Manny1 at -Y is leftmost).
	TestTrue(TEXT("Manny1 at y -100"), P.Slots[0].Grounded.IsSet() && P.Slots[0].Grounded->Equals(FVector(600.0, -100.0, 0.0), 1e-6));
	TestTrue(TEXT("Manny2 at the click, dropped to the ground"), P.Slots[1].Grounded.IsSet() && P.Slots[1].Grounded->Equals(FVector(600.0, 0.0, 0.0), 1e-6));
	TestTrue(TEXT("Manny3 at y +100"), P.Slots[2].Grounded.IsSet() && P.Slots[2].Grounded->Equals(FVector(600.0, 100.0, 0.0), 1e-6));
	const TArray<TSharedPtr<FJsonValue>>* Location = nullptr;
	TestTrue(TEXT("the add carries the grounded slot"), P.Steps[1].Kwargs->TryGetArrayField(TEXT("location"), Location) && Location && Location->Num() == 3
		&& (*Location)[0]->AsNumber() == 600.0 && (*Location)[1]->AsNumber() == -100.0 && (*Location)[2]->AsNumber() == 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsTakePathsTest, "Theatre.Route.Row.BuildSteps.ExplicitTakePaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsTakePathsTest::RunTest(const FString& /*Parameters*/)
{
	const FRowPlan P = PlanRow(GrpThree(), GrpFlatGround);
	if (!TestTrue(TEXT("planned"), P.bOk && P.Steps.Num() == 4))
	{
		return false;
	}
	for (int32 I = 0; I < 3; ++I)
	{
		TestTrue(FString::Printf(TEXT("add %d names its take (SubmitSteps would otherwise fill the TRAY's take)"), I), P.Steps[I].Kwargs->HasField(TEXT("take_path")));
	}
	// Doc 94 section 16 point 5: apply_route_row_sync has no take_path parameter - an injected one is a TypeError and refuses the batch.
	TestFalse(TEXT("the row sync carries NO take_path"), P.Steps[3].Kwargs->HasField(TEXT("take_path")));
	TestEqual(TEXT("the row sync names the leader's take"), GrpStr(P.Steps[3], TEXT("leader_take_path")), FString(TEXT("/t/b")));
	FString LeaderMark;
	TArray<TPair<FString, FString>> Followers;
	TestTrue(TEXT("row 0 readable"), GrpRow(P.Steps[3], 0, LeaderMark, Followers));
	TestEqual(TEXT("two followers (the leader is not its own follower)"), Followers.Num(), 2);
	if (Followers.Num() == 2)
	{
		TestEqual(TEXT("follower 0 is Manny1's take"), Followers[0].Key, FString(TEXT("/t/a")));
		TestEqual(TEXT("follower 1 is Manny3's take"), Followers[1].Key, FString(TEXT("/t/c")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsNamesTest, "Theatre.Route.Row.BuildSteps.NamesFromSerials",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsNamesTest::RunTest(const FString& /*Parameters*/)
{
	TestEqual(TEXT("serial 7 -> m007"), PredictMarkName(7), FString(TEXT("m007")));
	TestEqual(TEXT("serial 12 -> m012"), PredictMarkName(12), FString(TEXT("m012")));
	TestEqual(TEXT("serial 1000 -> m1000 (%03d is a minimum width)"), PredictMarkName(1000), FString(TEXT("m1000")));
	TestEqual(TEXT("no serial -> no name"), PredictMarkName(0), FString());

	const FRowPlan P = PlanRow(GrpThree(), GrpFlatGround);
	if (!TestTrue(TEXT("planned"), P.bOk && P.Steps.Num() == 4))
	{
		return false;
	}
	TestTrue(TEXT("new mark names per member"), P.NewMarkNames == TArray<FString>{ TEXT("m003"), TEXT("m007"), TEXT("m012") });
	FString LeaderMark;
	TArray<TPair<FString, FString>> Followers;
	GrpRow(P.Steps[3], 0, LeaderMark, Followers);
	TestEqual(TEXT("the row's leader mark = the leader's predicted name"), LeaderMark, FString(TEXT("m007")));
	TestTrue(TEXT("followers' marks = their predicted names"), Followers.Num() == 2 && Followers[0].Value == TEXT("m003") && Followers[1].Value == TEXT("m012"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsRefusalTest, "Theatre.Route.Row.BuildSteps.WholeRowRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsRefusalTest::RunTest(const FString& /*Parameters*/)
{
	// One slot over the void: the WHOLE row is refused (no steps at all), the message names who; the layout is still there for the preview.
	{
		const FRowPlan P = PlanRow(GrpThree(), [](const FVector& Slot) { return Slot.Y > 50.0 ? TOptional<double>() : TOptional<double>(0.0); });
		TestFalse(TEXT("void: refused"), P.bOk);
		TestEqual(TEXT("void: no steps"), P.Steps.Num(), 0);
		TestEqual(TEXT("void: no names"), P.NewMarkNames.Num(), 0);
		TestTrue(TEXT("void: names Manny3"), P.RefusedReason.Contains(TEXT("Manny3 has no stage ground")));
		TestFalse(TEXT("void: does not blame Manny1"), P.RefusedReason.Contains(TEXT("Manny1")));
		TestTrue(TEXT("void: slots still laid out (the red preview disc)"), P.Slots.Num() == 3 && !P.Slots[2].Grounded.IsSet() && P.Slots[0].Grounded.IsSet());
	}
	// Every problem at once, in one message.
	{
		FRowPlanInput In = GrpThree();
		In.Members[0].TakePath.Reset();
		In.Members[2].Body = TEXT("prop");
		const FRowPlan P = PlanRow(In, GrpFlatGround);
		TestFalse(TEXT("several: refused"), P.bOk);
		TestTrue(TEXT("several: Manny1 has no take"), P.RefusedReason.Contains(TEXT("Manny1 has no Route take")));
		TestTrue(TEXT("several: Manny3 is not a character"), P.RefusedReason.Contains(TEXT("Manny3 is a prop take")));
		TestEqual(TEXT("several: no steps"), P.Steps.Num(), 0);
	}
	// Unreadable take, missing serial, no anchor.
	{
		FRowPlanInput In = GrpThree();
		In.Members[0].ReadError = TEXT("ORPHANED");
		In.Members[1].NextSerial = 0;
		In.Members[2].Anchor.Reset();
		const FRowPlan P = PlanRow(In, GrpFlatGround);
		TestFalse(TEXT("broken: refused"), P.bOk);
		TestTrue(TEXT("broken: unreadable named with Python's reason"), P.RefusedReason.Contains(TEXT("Manny1's take cannot be read (ORPHANED)")));
		TestTrue(TEXT("broken: no serial"), P.RefusedReason.Contains(TEXT("Manny2's take reports no mark counter")));
		TestTrue(TEXT("broken: no anchor"), P.RefusedReason.Contains(TEXT("Manny3's take has no mark with a location")));
	}
	// One member is not a row; a leader outside the selection.
	{
		FRowPlanInput In = GrpThree();
		In.Members.SetNum(1);
		In.LeaderIndex = 0;
		TestFalse(TEXT("one member: refused"), PlanRow(In, GrpFlatGround).bOk);
		FRowPlanInput Bad = GrpThree();
		Bad.LeaderIndex = 5;
		TestFalse(TEXT("bad leader: refused"), PlanRow(Bad, GrpFlatGround).bOk);
	}
	// Two members on one take.
	{
		FRowPlanInput In = GrpThree();
		In.Members[2].TakePath = In.Members[0].TakePath;
		const FRowPlan P = PlanRow(In, GrpFlatGround);
		TestFalse(TEXT("shared take: refused"), P.bOk);
		TestTrue(TEXT("shared take: named"), P.RefusedReason.Contains(TEXT("Manny3 shares its take")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsStopsTest, "Theatre.Route.Row.BuildSteps.StopsReappliesPreviousGoal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsStopsTest::RunTest(const FString& /*Parameters*/)
{
	// The previous row: Manny1's and Manny3's GOAL (m002) arrive with Manny2's m002. Appending turns those GOALs into pass-through marks.
	FRowPlanInput In = GrpThree(ESyncPolicy::StopsAndGoal);
	In.Members[0].Marks[1].SyncLeaderTakePath = TEXT("/t/b");
	In.Members[0].Marks[1].SyncLeaderMark = TEXT("m002");
	In.Members[2].Marks[1].SyncLeaderTakePath = TEXT("/t/b");
	In.Members[2].Marks[1].SyncLeaderMark = TEXT("m002");
	{
		const FRowPlan P = PlanRow(In, GrpFlatGround);
		if (!TestTrue(TEXT("stops: planned"), P.bOk && P.Steps.Num() == 4))
		{
			return false;
		}
		TestEqual(TEXT("stops: policy string"), GrpStr(P.Steps[3], TEXT("policy")), FString(TEXT("stops")));
		TestEqual(TEXT("stops: the new row + the row whose kinds changed"), GrpNumRows(P.Steps[3]), 2);
		FString LeaderMark;
		TArray<TPair<FString, FString>> Followers;
		TestTrue(TEXT("stops: row 1 readable"), GrpRow(P.Steps[3], 1, LeaderMark, Followers));
		TestEqual(TEXT("stops: re-applied against the leader mark they arrive with"), LeaderMark, FString(TEXT("m002")));
		TestTrue(TEXT("stops: both followers' old goals"), Followers.Num() == 2 && Followers[0] == TPair<FString, FString>(TEXT("/t/a"), TEXT("m002"))
			&& Followers[1] == TPair<FString, FString>(TEXT("/t/c"), TEXT("m002")));
	}
	// "every": that row is not re-sent (no kind change alters an "every" answer; a sync cleared with the pill stays cleared).
	{
		FRowPlanInput Every = In;
		Every.Policy = ESyncPolicy::EveryMark;
		const FRowPlan P = PlanRow(Every, GrpFlatGround);
		TestTrue(TEXT("every: planned"), P.bOk);
		TestEqual(TEXT("every: only the new row"), P.Steps.Num() == 4 ? GrpNumRows(P.Steps[3]) : -1, 1);
	}
	// A follower whose last mark arrives with a character OUTSIDE the selection is never re-pointed by a row build.
	{
		FRowPlanInput Other = In;
		Other.Members[2].Marks[1].SyncLeaderTakePath = TEXT("/t/outsider");
		const FRowPlan P = PlanRow(Other, GrpFlatGround);
		FString LeaderMark;
		TArray<TPair<FString, FString>> Followers;
		TestTrue(TEXT("outsider: planned"), P.bOk && P.Steps.Num() == 4 && GrpRow(P.Steps[3], 1, LeaderMark, Followers));
		TestTrue(TEXT("outsider: only Manny1 re-applied"), Followers.Num() == 1 && Followers[0].Key == TEXT("/t/a"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsClimbHintTest, "Theatre.Route.Row.BuildSteps.ClimbHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsClimbHintTest::RunTest(const FString& /*Parameters*/)
{
	// Manny3's spot is on a 60 cm box top: it lands there (the ground drop), the preview hint says it climbs, and nothing is refused.
	const FRowPlan P = PlanRow(GrpThree(), [](const FVector& Slot) { return TOptional<double>(Slot.Y > 50.0 ? 60.0 : 0.0); });
	TestTrue(TEXT("planned (validity, not edit blocks)"), P.bOk);
	TestTrue(TEXT("Manny3 on the box top"), P.Slots.Num() == 3 && P.Slots[2].Grounded.IsSet() && P.Slots[2].Grounded->Z == 60.0);
	TestTrue(TEXT("Manny3 climbs"), P.Slots.Num() == 3 && P.Slots[2].bClimbs);
	TestTrue(TEXT("Manny1 does not"), P.Slots.Num() == 3 && !P.Slots[0].bClimbs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowBuildStepsMemberFromViewTest, "Theatre.Route.Row.BuildSteps.MemberFromView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowBuildStepsMemberFromViewTest::RunTest(const FString& /*Parameters*/)
{
	FTheatreRouteTakeView View;
	View.bValid = true;
	View.TakePath = TEXT("/t/a");
	View.Body = TEXT("character");
	View.NextSerial = 9;
	FTheatreRouteMarkView Start;
	Start.Name = TEXT("m001");
	Start.Kind = TEXT("START");
	Start.bHasLocation = true;
	Start.Location = FVector(1.0, 2.0, 3.0);
	FTheatreRouteMarkView Goal;
	Goal.Name = TEXT("m004");
	Goal.Kind = TEXT("GOAL");
	Goal.bHasLocation = true;
	Goal.Location = FVector(10.0, 20.0, 0.0);
	Goal.Sync.bSet = true;
	Goal.Sync.LeaderTakePath = TEXT("/t/b");
	Goal.Sync.LeaderMark = TEXT("m003");
	Goal.Sync.OffsetSeconds = 0.5;
	FTheatreRouteMarkView NoLocation;
	NoLocation.Name = TEXT("m005");
	View.Marks = { Start, Goal, NoLocation };

	const FRowMember M = MemberFromView(View, TEXT("Manny1"));
	TestEqual(TEXT("name"), M.DisplayName, FString(TEXT("Manny1")));
	TestEqual(TEXT("serial"), M.NextSerial, 9);
	TestEqual(TEXT("marks"), M.Marks.Num(), 3);
	TestTrue(TEXT("anchor = last mark WITH a location"), M.Anchor.IsSet() && M.Anchor->Equals(FVector(10.0, 20.0, 0.0)));
	TestTrue(TEXT("sync carried"), M.Marks.Num() == 3 && M.Marks[1].SyncLeaderTakePath == TEXT("/t/b") && M.Marks[1].SyncLeaderMark == TEXT("m003")
		&& M.Marks[1].SyncOffsetSeconds == 0.5);
	TestFalse(TEXT("START has no sync"), M.Marks[0].HasSync());
	return true;
}

// =====================================================================================================================================
// Slices 6-8: the row edits' pure plans (Theatre.Route.Row.DragSteps / .EditSteps.* / .VaultAcceptPartial). Three takes: Manny1 /t/a
// (y -100), Manny2 /t/b (y 0, the LEADER), Manny3 /t/c (y +100); each START m001 (x 0), m002 (x 100), m003 (x 200), next serial 4; the
// followers' m002 / m003 arrive with Manny2's m002 / m003 - so row 0 = the m002s, row 1 = the m003s. Ground and re-pin are fakes.
// Run: -ExecCmds="Automation RunTests Theatre.Route.Row; Quit"
// =====================================================================================================================================

namespace
{
	FTheatreRouteMarkView RgtMark(const TCHAR* Name, int32 Index, const FVector& At, const TCHAR* Kind, const TCHAR* LeaderTake = TEXT(""),
		const TCHAR* LeaderMark = TEXT(""))
	{
		FTheatreRouteMarkView Mark;
		Mark.Name = Name;
		Mark.Index = Index;
		Mark.Kind = Kind;
		Mark.bHasLocation = true;
		Mark.Location = At;
		if (FCString::Strlen(LeaderTake) > 0)
		{
			Mark.Sync.bSet = true;
			Mark.Sync.LeaderTakePath = LeaderTake;
			Mark.Sync.LeaderMark = LeaderMark;
		}
		return Mark;
	}

	FRowEditMember RgtMember(const TCHAR* Name, const TCHAR* Take, double Y, bool bFollower)
	{
		FRowEditMember M;
		M.DisplayName = Name;
		M.View.bValid = true;
		M.View.TakePath = Take;
		M.View.Body = TEXT("character");
		M.View.NextSerial = 4;
		M.View.bSyncResolved = true;
		const TCHAR* Leader = bFollower ? TEXT("/t/b") : TEXT("");
		M.View.Marks = {
			RgtMark(TEXT("m001"), 0, FVector(0.0, Y, 0.0), TEXT("START")),
			RgtMark(TEXT("m002"), 1, FVector(100.0, Y, 0.0), TEXT("PASS"), Leader, bFollower ? TEXT("m002") : TEXT("")),
			RgtMark(TEXT("m003"), 2, FVector(200.0, Y, 0.0), TEXT("GOAL"), Leader, bFollower ? TEXT("m003") : TEXT("")),
		};
		return M;
	}

	void RgtRecompute(FRowEditInput& In)
	{
		In.Membership = TheatreRouteRow::ComputeMembership(MembershipInputs(In.Members));
	}

	FRowEditInput RgtThree(ESyncPolicy Policy = ESyncPolicy::EveryMark)
	{
		FRowEditInput In;
		In.Members = { RgtMember(TEXT("Manny1"), TEXT("/t/a"), -100.0, true), RgtMember(TEXT("Manny2"), TEXT("/t/b"), 0.0, false),
			RgtMember(TEXT("Manny3"), TEXT("/t/c"), 100.0, true) };
		In.LeaderIndex = 1;
		In.Policy = Policy;
		RgtRecompute(In);
		return In;
	}

	TOptional<double> RgtFlat(const FVector&)
	{
		return 0.0;
	}

	bool RgtLocation(const FTheatreRouteEditStep& Step, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* L = nullptr;
		if (!Step.Kwargs.IsValid() || !Step.Kwargs->TryGetArrayField(TEXT("location"), L) || !L || L->Num() != 3)
		{
			return false;
		}
		Out = FVector((*L)[0]->AsNumber(), (*L)[1]->AsNumber(), (*L)[2]->AsNumber());
		return true;
	}

	/** Every step but the row sync names its take (SubmitSteps would otherwise fill the TRAY's take); the row sync names none. */
	bool RgtTakePathsExplicit(const TArray<FTheatreRouteEditStep>& Steps)
	{
		for (const FTheatreRouteEditStep& Step : Steps)
		{
			const bool bHas = Step.Kwargs.IsValid() && Step.Kwargs->HasField(TEXT("take_path"));
			if (bHas == (Step.Cmd == TEXT("animlib.apply_route_row_sync")))
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowDragStepsTest, "Theatre.Route.Row.DragSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowDragStepsTest::RunTest(const FString& /*Parameters*/)
{
	TArray<FString> RepinLog;
	auto Repin = [&RepinLog](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>&)
	{
		const FTheatreRouteMarkView* Moved = After.FindMark(Names.Num() > 0 ? Names[0] : FString());
		RepinLog.Add(FString::Printf(TEXT("%s:%s@%.0f"), *After.TakePath, *FString::Join(Names, TEXT(",")), Moved ? Moved->Location.X : -1.0));
	};
	FRowEditInput In = RgtThree();
	if (!TestEqual(TEXT("two synced rows"), In.Membership.Rows.Num(), 2) || !TestEqual(TEXT("row 0 = the m002s"), In.Membership.Rows[0].MarkIndexByMember[0], 1))
	{
		return false;
	}

	// A drag of Manny1's m002 by (+50, 0, +30): the whole row moves by that offset, each re-dropped to the ground (Z 0), one batch.
	{
		RepinLog.Reset();
		const FRowEditPlan P = PlanRowMove(In, { FMovedMark{ 0, TEXT("m002"), FVector(150.0, -100.0, 30.0) } }, RgtFlat, Repin);
		TestTrue(TEXT("row: planned"), P.bOk);
		TestEqual(TEXT("row: three moves, no row sync under 'every'"), P.Steps.Num(), 3);
		TestTrue(TEXT("row: explicit take paths"), RgtTakePathsExplicit(P.Steps));
		const TCHAR* Takes[] = { TEXT("/t/a"), TEXT("/t/b"), TEXT("/t/c") };
		const double Ys[] = { -100.0, 0.0, 100.0 };
		for (int32 I = 0; I < 3 && I < P.Steps.Num(); ++I)
		{
			FVector At;
			TestEqual(FString::Printf(TEXT("row: step %d set_route_mark"), I), P.Steps[I].Cmd, FString(TEXT("animlib.set_route_mark")));
			TestEqual(FString::Printf(TEXT("row: step %d take"), I), GrpStr(P.Steps[I], TEXT("take_path")), FString(Takes[I]));
			TestEqual(FString::Printf(TEXT("row: step %d mark"), I), GrpStr(P.Steps[I], TEXT("mark_name")), FString(TEXT("m002")));
			TestTrue(FString::Printf(TEXT("row: step %d same offset, dropped to the ground"), I), RgtLocation(P.Steps[I], At) && At.Equals(FVector(150.0, Ys[I], 0.0), 1e-6));
		}
		// Re-pin per member against the moved view: the moved mark and the mark after it, with the member's own take.
		TestTrue(TEXT("row: re-pins per member, moved mark + next, own take"), RepinLog == TArray<FString>{ TEXT("/t/a:m002,m003@150"), TEXT("/t/b:m002,m003@150"), TEXT("/t/c:m002,m003@150") });
		TestEqual(TEXT("row: label"), P.Label, FString(TEXT("Move row (3 marks)")));
	}
	// "stops": the moved row is re-applied last (no take_path, the leader's take, its two followers).
	{
		const FRowEditPlan P = PlanRowMove(RgtThree(ESyncPolicy::StopsAndGoal), { FMovedMark{ 1, TEXT("m002"), FVector(100.0, 40.0, 0.0) } }, RgtFlat, Repin);
		TestTrue(TEXT("stops: planned"), P.bOk && P.Steps.Num() == 4);
		if (P.Steps.Num() == 4)
		{
			TestEqual(TEXT("stops: row sync last"), P.Steps[3].Cmd, FString(TEXT("animlib.apply_route_row_sync")));
			FString LeaderMark;
			TArray<TPair<FString, FString>> Followers;
			TestTrue(TEXT("stops: row readable"), GrpRow(P.Steps[3], 0, LeaderMark, Followers));
			TestEqual(TEXT("stops: leader mark"), LeaderMark, FString(TEXT("m002")));
			TestEqual(TEXT("stops: two followers"), Followers.Num(), 2);
			TestEqual(TEXT("stops: leader take"), GrpStr(P.Steps[3], TEXT("leader_take_path")), FString(TEXT("/t/b")));
		}
		TestTrue(TEXT("stops: explicit take paths"), RgtTakePathsExplicit(P.Steps));
	}
	// Two handles of the SAME row moved in one pass (a multi-select gizmo drag): still one move per mark, one batch.
	{
		const FRowEditPlan P = PlanRowMove(In, { FMovedMark{ 0, TEXT("m003"), FVector(260.0, -100.0, 0.0) }, FMovedMark{ 2, TEXT("m003"), FVector(260.0, 100.0, 0.0) } },
			RgtFlat, Repin);
		TestTrue(TEXT("multi: planned, three moves"), P.bOk && P.Steps.Num() == 3);
	}
	// No ground under one new spot: the WHOLE drag is refused (the service snaps every handle back), naming who.
	{
		const FRowEditPlan P = PlanRowMove(In, { FMovedMark{ 0, TEXT("m002"), FVector(150.0, -100.0, 0.0) } },
			[](const FVector& At) { return At.Y > 50.0 ? TOptional<double>() : TOptional<double>(0.0); }, Repin);
		TestFalse(TEXT("void: refused"), P.bOk);
		TestEqual(TEXT("void: no steps"), P.Steps.Num(), 0);
		TestTrue(TEXT("void: names Manny3"), P.RefusedReason.Contains(TEXT("Manny3 has no stage ground")));
	}
	// A mark in no row moves alone; a ragged pass-through interval (Manny1 has an extra unsynced mark after the last full row) says so.
	{
		FRowEditInput Ragged = RgtThree();
		Ragged.Members[0].View.Marks.Add(RgtMark(TEXT("m004"), 3, FVector(300.0, -100.0, 0.0), TEXT("GOAL")));
		RgtRecompute(Ragged);
		TestEqual(TEXT("ragged: one mismatch"), Ragged.Membership.Mismatches.Num(), 1);
		const FRowEditPlan P = PlanRowMove(Ragged, { FMovedMark{ 0, TEXT("m004"), FVector(320.0, -90.0, 0.0) } }, RgtFlat, Repin);
		TestTrue(TEXT("ragged: planned, the dragged mark alone"), P.bOk && P.Steps.Num() == 1);
		TestEqual(TEXT("ragged: one note"), P.RaggedNotes.Num(), 1);
		TestEqual(TEXT("ragged: label"), P.Label, FString(TEXT("Move mark m004")));
		// A START (never in a row, never ragged) also moves alone, with no note.
		const FRowEditPlan S = PlanRowMove(In, { FMovedMark{ 2, TEXT("m001"), FVector(-20.0, 100.0, 0.0) } }, RgtFlat, Repin);
		TestTrue(TEXT("start: alone, no note"), S.bOk && S.Steps.Num() == 1 && S.RaggedNotes.Num() == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsDeleteTest, "Theatre.Route.Row.EditSteps.Delete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsDeleteTest::RunTest(const FString& /*Parameters*/)
{
	TArray<FString> RepinLog;
	auto Repin = [&RepinLog](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>&)
	{
		RepinLog.Add(FString::Printf(TEXT("%s:%s:%d"), *After.TakePath, *FString::Join(Names, TEXT(",")), After.Marks.Num()));
	};
	// The last row (the GOALs), "stops": followers removed first, the leader last; the row before re-applied (its marks become the GOALs).
	{
		FRowEditInput In = RgtThree(ESyncPolicy::StopsAndGoal);
		FTheatreRouteFollowerView Outsider;
		Outsider.TakePath = TEXT("/t/x");
		Outsider.DisplayName = TEXT("Manny9");
		Outsider.FollowerMark = TEXT("m007");
		FTheatreRouteFollowerView Inside;
		Inside.TakePath = TEXT("/t/a");
		Inside.FollowerMark = TEXT("m003");
		In.Members[1].View.Marks[2].FollowedBy = { Inside, Outsider };
		RepinLog.Reset();
		const FRowEditPlan P = PlanDeleteRow(In, 1, Repin);
		TestTrue(TEXT("last: planned"), P.bOk);
		if (TestEqual(TEXT("last: three removes + the row sync"), P.Steps.Num(), 4))
		{
			TestEqual(TEXT("last: Manny1 first"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/a")));
			TestEqual(TEXT("last: Manny3 next"), GrpStr(P.Steps[1], TEXT("take_path")), FString(TEXT("/t/c")));
			TestEqual(TEXT("last: the leader last"), GrpStr(P.Steps[2], TEXT("take_path")), FString(TEXT("/t/b")));
			TestEqual(TEXT("last: removes"), P.Steps[0].Cmd, FString(TEXT("animlib.remove_route_mark")));
			TestEqual(TEXT("last: the m003s"), GrpStr(P.Steps[2], TEXT("mark_name")), FString(TEXT("m003")));
			FString LeaderMark;
			TArray<TPair<FString, FString>> Followers;
			TestTrue(TEXT("last: row sync of the row before"), P.Steps[3].Cmd == TEXT("animlib.apply_route_row_sync") && GrpRow(P.Steps[3], 0, LeaderMark, Followers)
				&& LeaderMark == TEXT("m002") && Followers.Num() == 2);
		}
		TestEqual(TEXT("last: nothing after the GOALs to re-pin"), RepinLog.Num(), 0);
		TestTrue(TEXT("last: explicit take paths"), RgtTakePathsExplicit(P.Steps));
		TestTrue(TEXT("last: the outsider's broken link is noted, the deleted follower's is not"), P.Notes.Num() == 1 && P.Notes[0].Contains(TEXT("Manny9")));
		TestEqual(TEXT("last: label"), P.Label, FString(TEXT("Delete row (3 marks)")));
	}
	// A middle row, "every": no row sync; each member's next mark re-pinned against the take without the deleted mark.
	{
		RepinLog.Reset();
		const FRowEditPlan P = PlanDeleteRow(RgtThree(), 0, Repin);
		TestTrue(TEXT("middle: three removes only"), P.bOk && P.Steps.Num() == 3);
		TestTrue(TEXT("middle: re-pin of each next mark (2 marks left)"), RepinLog == TArray<FString>{ TEXT("/t/b:m003:2"), TEXT("/t/a:m003:2"), TEXT("/t/c:m003:2") });
	}
	// Refusals: no such row; an unread member in the row.
	{
		TestFalse(TEXT("bad row: refused"), PlanDeleteRow(RgtThree(), 5, Repin).bOk);
		FRowEditInput Unread = RgtThree();
		Unread.Members[2].View.bValid = false; // the membership still names its mark (computed before the read went away)
		const FRowEditPlan P = PlanDeleteRow(Unread, 1, Repin);
		TestTrue(TEXT("unread: refused naming Manny3"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("Manny3")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsReLayTest, "Theatre.Route.Row.EditSteps.ReLay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsReLayTest::RunTest(const FString& /*Parameters*/)
{
	auto Repin = [](const FTheatreRouteTakeView&, const TArray<FString>&, TArray<FTheatreRouteEditStep>&) {};
	// The m003 row ragged across (y -130, 0, +130; Manny3 also 20 cm up a slope): travel +X (previous marks at x 100 -> row centroid x 200),
	// re-laid 100 cm apart along +Y, centred, left to right as they stand, each re-dropped.
	FRowEditInput In = RgtThree();
	In.Members[0].View.Marks[2].Location = FVector(200.0, -130.0, 0.0);
	In.Members[2].View.Marks[2].Location = FVector(200.0, 130.0, 20.0);
	const FRowEditPlan P = PlanReLayRow(In, 1, [](const FVector& At) { return TOptional<double>(At.Y > 50.0 ? 20.0 : 0.0); }, Repin);
	TestTrue(TEXT("relay: planned"), P.bOk);
	if (!TestEqual(TEXT("relay: three moves, no sync under 'every'"), P.Steps.Num(), 3))
	{
		return false;
	}
	TMap<FString, FVector> ByTake;
	for (const FTheatreRouteEditStep& Step : P.Steps)
	{
		FVector At;
		if (RgtLocation(Step, At))
		{
			ByTake.Add(GrpStr(Step, TEXT("take_path")), At);
		}
	}
	TestTrue(TEXT("relay: Manny1 left"), ByTake.Contains(TEXT("/t/a")) && ByTake[TEXT("/t/a")].Equals(FVector(200.0, -100.0, 0.0), 1.0));
	TestTrue(TEXT("relay: Manny2 centre"), ByTake.Contains(TEXT("/t/b")) && FMath::IsNearlyEqual(ByTake[TEXT("/t/b")].Y, 0.0, 1.0));
	TestTrue(TEXT("relay: Manny3 right, on its ground"), ByTake.Contains(TEXT("/t/c")) && FMath::IsNearlyEqual(ByTake[TEXT("/t/c")].Y, 100.0, 1.0)
		&& ByTake[TEXT("/t/c")].Z == 20.0);
	TestTrue(TEXT("relay: explicit take paths"), RgtTakePathsExplicit(P.Steps));
	// "stops": the row is re-applied last.
	FRowEditInput Stops = In;
	Stops.Policy = ESyncPolicy::StopsAndGoal;
	const FRowEditPlan S = PlanReLayRow(Stops, 1, RgtFlat, Repin);
	TestTrue(TEXT("relay stops: row sync last"), S.bOk && S.Steps.Num() == 4 && S.Steps[3].Cmd == TEXT("animlib.apply_route_row_sync"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsGaitTest, "Theatre.Route.Row.EditSteps.Gait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsGaitTest::RunTest(const FString& /*Parameters*/)
{
	const FRowEditPlan P = PlanRowGait(RgtThree(ESyncPolicy::StopsAndGoal), 0, TEXT("run"));
	TestTrue(TEXT("gait: planned, one set_route_mark per member, no row sync (no kind changes)"), P.bOk && P.Steps.Num() == 3);
	for (const FTheatreRouteEditStep& Step : P.Steps)
	{
		TestEqual(TEXT("gait: cmd"), Step.Cmd, FString(TEXT("animlib.set_route_mark")));
		TestEqual(TEXT("gait: value"), GrpStr(Step, TEXT("gait")), FString(TEXT("run")));
		TestEqual(TEXT("gait: the row's mark"), GrpStr(Step, TEXT("mark_name")), FString(TEXT("m002")));
	}
	TestTrue(TEXT("gait: explicit take paths"), RgtTakePathsExplicit(P.Steps));
	const FRowEditPlan Jog = PlanRowGait(RgtThree(), 0, TEXT("jog"));
	TestTrue(TEXT("gait: 'jog' refused (set_route_mark's GAITS are auto / walk / run / sprint)"), !Jog.bOk && Jog.Steps.Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsTravelTest, "Theatre.Route.Row.EditSteps.Travel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsTravelTest::RunTest(const FString& /*Parameters*/)
{
	FRowEditInput In = RgtThree();
	In.Members[2].View.Marks[1].TravelSeconds = 3.0; // Manny3 has its own time on the leg into its m002
	{
		const FRowEditPlan P = PlanRowTravel(In, 0, 4.5);
		TestTrue(TEXT("set: ONE step, the leader's leg only"), P.bOk && P.Steps.Num() == 1);
		if (P.Steps.Num() == 1)
		{
			TestEqual(TEXT("set: leader's take"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/b")));
			TestEqual(TEXT("set: leader's row mark"), GrpStr(P.Steps[0], TEXT("mark_name")), FString(TEXT("m002")));
			double Seconds = 0.0;
			TestTrue(TEXT("set: travel_seconds"), P.Steps[0].Kwargs->TryGetNumberField(TEXT("travel_seconds"), Seconds) && Seconds == 4.5);
		}
		TestTrue(TEXT("set: Manny3's own time is noted"), P.Notes.Num() == 1 && P.Notes[0].Contains(TEXT("Manny3")));
	}
	{
		const FRowEditPlan P = PlanRowTravel(In, 0, TOptional<double>());
		const TArray<TSharedPtr<FJsonValue>>* Clear = nullptr;
		TestTrue(TEXT("clear: clear = [travel_seconds]"), P.bOk && P.Steps.Num() == 1 && P.Steps[0].Kwargs->TryGetArrayField(TEXT("clear"), Clear) && Clear
			&& Clear->Num() == 1 && (*Clear)[0]->AsString() == TEXT("travel_seconds") && !P.Steps[0].Kwargs->HasField(TEXT("travel_seconds")));
	}
	TestFalse(TEXT("zero: refused"), PlanRowTravel(In, 0, 0.0).bOk);
	{
		// A row without the leader (hand-made membership: Manny1 and Manny3 only): the time has no leg to go on.
		FRowEditInput NoLeader = RgtThree();
		NoLeader.Membership.Rows[0].MarkIndexByMember = { 1, INDEX_NONE, 1 };
		const FRowEditPlan P = PlanRowTravel(NoLeader, 0, 4.0);
		TestTrue(TEXT("no leader: refused naming the leader"), !P.bOk && P.RefusedReason.Contains(TEXT("Manny2")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsBeatTest, "Theatre.Route.Row.EditSteps.Beat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsBeatTest::RunTest(const FString& /*Parameters*/)
{
	{
		const FRowEditPlan P = PlanRowBeat(RgtThree(ESyncPolicy::StopsAndGoal), 0, TEXT("idle"), 2.0, /*bElasticOnFollowers*/ true);
		TestTrue(TEXT("stops: three beats + the row sync (a beat makes a PASS a STOP)"), P.bOk && P.Steps.Num() == 4);
		if (P.Steps.Num() == 4)
		{
			TestEqual(TEXT("leader first"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/b")));
			TestEqual(TEXT("add_route_beat"), P.Steps[0].Cmd, FString(TEXT("animlib.add_route_beat")));
			TestEqual(TEXT("kind"), GrpStr(P.Steps[1], TEXT("kind")), FString(TEXT("idle")));
			double Duration = 0.0;
			TestTrue(TEXT("duration"), P.Steps[1].Kwargs->TryGetNumberField(TEXT("duration_seconds"), Duration) && Duration == 2.0);
			bool bElastic = false;
			TestFalse(TEXT("the leader's beat is not elastic"), P.Steps[0].Kwargs->HasField(TEXT("elastic")));
			TestTrue(TEXT("a follower's beat is elastic"), P.Steps[1].Kwargs->TryGetBoolField(TEXT("elastic"), bElastic) && bElastic);
			TestEqual(TEXT("row sync last"), P.Steps[3].Cmd, FString(TEXT("animlib.apply_route_row_sync")));
		}
		TestTrue(TEXT("explicit take paths"), RgtTakePathsExplicit(P.Steps));
	}
	{
		const FRowEditPlan P = PlanRowBeat(RgtThree(), 1, TEXT("lookAround"), 0.0, false);
		TestTrue(TEXT("every: three beats, no row sync"), P.bOk && P.Steps.Num() == 3);
		TestTrue(TEXT("dur 0 = no duration_seconds (natural length)"), P.Steps.Num() == 3 && !P.Steps[0].Kwargs->HasField(TEXT("duration_seconds")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowEditStepsChangeLeaderTest, "Theatre.Route.Row.EditSteps.ChangeLeader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowEditStepsChangeLeaderTest::RunTest(const FString& /*Parameters*/)
{
	{
		const FRowEditPlan P = PlanChangeLeader(RgtThree(), 0); // Manny1 leads now
		TestTrue(TEXT("star: planned"), P.bOk);
		if (TestEqual(TEXT("star: 2 clears + 2 old-leader sets + 2 follower sets"), P.Steps.Num(), 6))
		{
			for (const FTheatreRouteEditStep& Step : P.Steps)
			{
				TestEqual(TEXT("star: set_route_mark_sync"), Step.Cmd, FString(TEXT("animlib.set_route_mark_sync")));
			}
			TestEqual(TEXT("star: clears on the new leader first"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/a")));
			TestFalse(TEXT("star: a clear sends no leader"), P.Steps[0].Kwargs->HasField(TEXT("leader_take_path")));
			TestFalse(TEXT("star: a clear sends no offset"), P.Steps[0].Kwargs->HasField(TEXT("offset_seconds")));
			TestEqual(TEXT("star: then the old leader"), GrpStr(P.Steps[2], TEXT("take_path")), FString(TEXT("/t/b")));
			TestEqual(TEXT("star: to the new leader's take"), GrpStr(P.Steps[2], TEXT("leader_take_path")), FString(TEXT("/t/a")));
			TestEqual(TEXT("star: then the other follower"), GrpStr(P.Steps[5], TEXT("take_path")), FString(TEXT("/t/c")));
		}
	}
	{
		const FRowEditPlan P = PlanChangeLeader(RgtThree(), 1);
		TestTrue(TEXT("already leader: OK, no steps, a note"), P.bOk && P.Steps.Num() == 0 && P.Notes.Num() == 1);
	}
	{
		// A chain (Manny3 follows Manny1, Manny1 follows Manny2): two leaders - refused with ReLeader's sentence.
		FRowEditInput Chain = RgtThree();
		Chain.Members[2].View.Marks[1].Sync.LeaderTakePath = TEXT("/t/a");
		Chain.Members[2].View.Marks[2].Sync.LeaderTakePath = TEXT("/t/a");
		RgtRecompute(Chain);
		const FRowEditPlan P = PlanChangeLeader(Chain, 2);
		TestTrue(TEXT("chain: refused"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("different leaders")));
	}
	{
		// Doc 94 17d: the row travel time follows the leader. Manny2 (/t/b, leading) has the row's 3.0 s on its leg into m002 (row 0);
		// Manny1 (/t/a) becomes the leader: the 3.0 s moves to Manny1's m002 and is cleared on Manny2's, in the same batch, after the six
		// re-points. Row 1 (m003) has no time: nothing moves there. A follower's own time (Manny3's m003) is in no re-pointed leader mark
		// and is never touched.
		FRowEditInput In = RgtThree();
		In.Members[1].View.Marks[1].TravelSeconds = 3.0;
		In.Members[2].View.Marks[2].TravelSeconds = 5.0;
		const FRowEditPlan P = PlanChangeLeader(In, 0);
		TestTrue(TEXT("travel: planned"), P.bOk);
		if (TestEqual(TEXT("travel: 6 re-points + set on the new leader + clear on the old"), P.Steps.Num(), 8))
		{
			for (int32 I = 0; I < 6; ++I)
			{
				TestEqual(TEXT("travel: the re-points come first"), P.Steps[I].Cmd, FString(TEXT("animlib.set_route_mark_sync")));
			}
			TestEqual(TEXT("travel: set_route_mark"), P.Steps[6].Cmd, FString(TEXT("animlib.set_route_mark")));
			TestEqual(TEXT("travel: on the new leader's take"), GrpStr(P.Steps[6], TEXT("take_path")), FString(TEXT("/t/a")));
			TestEqual(TEXT("travel: on its mark in that row"), GrpStr(P.Steps[6], TEXT("mark_name")), FString(TEXT("m002")));
			double Seconds = 0.0;
			TestTrue(TEXT("travel: the row's 3.0 s"), P.Steps[6].Kwargs->TryGetNumberField(TEXT("travel_seconds"), Seconds) && Seconds == 3.0);
			const TArray<TSharedPtr<FJsonValue>>* Clear = nullptr;
			TestEqual(TEXT("travel: cleared on the old leader's take"), GrpStr(P.Steps[7], TEXT("take_path")), FString(TEXT("/t/b")));
			TestEqual(TEXT("travel: its row mark"), GrpStr(P.Steps[7], TEXT("mark_name")), FString(TEXT("m002")));
			TestTrue(TEXT("travel: clear = [travel_seconds]"), P.Steps[7].Kwargs->TryGetArrayField(TEXT("clear"), Clear) && Clear && Clear->Num() == 1
				&& (*Clear)[0]->AsString() == TEXT("travel_seconds") && !P.Steps[7].Kwargs->HasField(TEXT("travel_seconds")));
		}
		TestTrue(TEXT("travel: explicit take paths"), RgtTakePathsExplicit(P.Steps));
		TestTrue(TEXT("travel: label says so"), P.Label.Contains(TEXT("1 row travel time(s) moved")));
		TestEqual(TEXT("travel: no note (Manny1 had no time of its own)"), P.Notes.Num(), 0);
	}
	{
		// The new leader already had its own (follower) time on that leg: the row's time replaces it, with a note.
		FRowEditInput In = RgtThree();
		In.Members[1].View.Marks[1].TravelSeconds = 3.0;
		In.Members[0].View.Marks[1].TravelSeconds = 4.0;
		const FRowEditPlan P = PlanChangeLeader(In, 0);
		double Seconds = 0.0;
		TestTrue(TEXT("replace: the row's time is set"), P.bOk && P.Steps.Num() == 8 && P.Steps[6].Kwargs->TryGetNumberField(TEXT("travel_seconds"), Seconds) && Seconds == 3.0);
		TestTrue(TEXT("replace: noted, naming Manny1"), P.Notes.Num() == 1 && P.Notes[0].Contains(TEXT("Manny1")) && P.Notes[0].Contains(TEXT("4.00")));
	}
	{
		// No travel time anywhere: exactly the six re-points (unchanged behaviour).
		const FRowEditPlan P = PlanChangeLeader(RgtThree(), 2);
		TestTrue(TEXT("no time: six re-points only"), P.bOk && P.Steps.Num() == 6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowPreviewKeysTest, "Theatre.Route.Row.PreviewKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowPreviewKeysTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 17d: what makes a member re-preview.
	FPreviewKeyTake Own;
	Own.TakePath = TEXT("/t/c");
	Own.InputHash = TEXT("sha256:1");
	Own.State = TEXT("NEVER_BAKED");
	FPreviewKeyTake LeaderB;
	LeaderB.TakePath = TEXT("/t/b");
	LeaderB.InputHash = TEXT("sha256:2");
	LeaderB.State = TEXT("NEVER_BAKED");
	FPreviewKeyTake LeaderA = LeaderB;
	LeaderA.TakePath = TEXT("/t/a");
	const FString Key = PreviewInputKey(Own, { LeaderB, LeaderA });
	TestEqual(TEXT("leader order never moves the key"), PreviewInputKey(Own, { LeaderA, LeaderB }), Key);
	{
		FPreviewKeyTake Edited = LeaderB;
		Edited.InputHash = TEXT("sha256:3");
		TestNotEqual(TEXT("a leader's edit moves the follower's key (its own hash did not move)"), PreviewInputKey(Own, { Edited, LeaderA }), Key);
		FPreviewKeyTake Recorded = LeaderB;
		Recorded.State = TEXT("FRESH");
		Recorded.bActive = true;
		TestNotEqual(TEXT("a leader recorded + playing moves it (recorded number replaces the plan)"), PreviewInputKey(Own, { Recorded, LeaderA }), Key);
	}
	{
		FPreviewKeyTake OwnEdited = Own;
		OwnEdited.InputHash = TEXT("sha256:9");
		TestNotEqual(TEXT("its own edit moves it"), PreviewInputKey(OwnEdited, { LeaderB, LeaderA }), Key);
	}

	// The signature: the numbers followers re-time against.
	FTheatreRouteTakeView V;
	V.bValid = true;
	V.Marks = { RgtMark(TEXT("m001"), 0, FVector::ZeroVector, TEXT("START")), RgtMark(TEXT("m002"), 1, FVector(100.0, 0.0, 0.0), TEXT("GOAL")) };
	TestTrue(TEXT("no preview: empty signature"), PreviewSignature(V).IsEmpty());
	V.bHasPreview = true;
	V.bPreviewOk = true;
	V.Marks[1].ArriveSeconds = 2.5;
	const FString Sig = PreviewSignature(V);
	TestFalse(TEXT("a preview has a signature"), Sig.IsEmpty());
	V.Marks[1].LegResolvedGait = TEXT("run");
	TestEqual(TEXT("fields followers do not use leave it"), PreviewSignature(V), Sig);
	V.Marks[1].ArriveSeconds = 2.6;
	TestNotEqual(TEXT("an arrive time moves it"), PreviewSignature(V), Sig);

	// Who re-previews when a leader's numbers move: everyone waiting for it, through other members too.
	TMap<FString, TArray<FString>> LeadersOf;
	LeadersOf.Add(TEXT("/c/manny3"), TArray<FString>({ TEXT("/c/manny2") }));
	LeadersOf.Add(TEXT("/c/manny4"), TArray<FString>({ TEXT("/c/manny3") }));
	LeadersOf.Add(TEXT("/c/manny5"), TArray<FString>({ TEXT("/c/other") }));
	TestTrue(TEXT("transitive followers, sorted"), MembersWaitingFor(TEXT("/c/manny2"), LeadersOf) == TArray<FString>({ TEXT("/c/manny3"), TEXT("/c/manny4") }));
	TestEqual(TEXT("a member nobody follows"), MembersWaitingFor(TEXT("/c/manny4"), LeadersOf).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteRowVaultAcceptPartialTest, "Theatre.Route.Row.VaultAcceptPartial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteRowVaultAcceptPartialTest::RunTest(const FString& /*Parameters*/)
{
	const FString Wall = TEXT("/world/sc_02/env/wall_02");
	TArray<FString> RepinLog;
	auto Repin = [&RepinLog](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>&)
	{
		RepinLog.Add(FString::Printf(TEXT("%s:%s"), *After.TakePath, *FString::Join(Names, TEXT(","))));
	};
	// The fake Accept: the line crosses at the leg's midpoint on an 80 cm top, unless the leg is Manny1's (y < -50) when MissManny1.
	bool bMissManny1 = false;
	auto Accept = [&bMissManny1](const FVector& From, const FVector& To, const FString&, FVaultGeometry& Out, FString&)
	{
		if (bMissManny1 && From.Y < -50.0)
		{
			return EVaultLine::Misses;
		}
		Out.MarkLocation = FVector((From.X + To.X) * 0.5, From.Y, 80.0);
		Out.CrossPoint = Out.MarkLocation;
		Out.CrossDirection = FVector(1.0, 0.0, 0.0);
		return EVaultLine::Crosses;
	};

	// Manny1 and Manny2 (the leader) are offered the wall on their legs into the m003 row; Manny3's line misses it.
	const TArray<FString> Suggested = { Wall, Wall, FString() };
	{
		RepinLog.Reset();
		const FRowEditPlan P = PlanRowVault(RgtThree(), 1, Suggested, Accept, Repin);
		TestTrue(TEXT("partial: planned"), P.bOk);
		if (TestEqual(TEXT("partial: (add + reorder + event) x 2 + the new row's sync"), P.Steps.Num(), 7))
		{
			TestEqual(TEXT("leader first: add"), P.Steps[0].Cmd, FString(TEXT("animlib.add_route_mark")));
			TestEqual(TEXT("leader first: its take"), GrpStr(P.Steps[0], TEXT("take_path")), FString(TEXT("/t/b")));
			FVector At;
			TestTrue(TEXT("the new mark on the obstacle"), RgtLocation(P.Steps[0], At) && At.Equals(FVector(150.0, 0.0, 80.0), 1e-6));
			const TArray<TSharedPtr<FJsonValue>>* Order = nullptr;
			TestTrue(TEXT("reordered before the row mark"), P.Steps[1].Cmd == TEXT("animlib.reorder_route_marks")
				&& P.Steps[1].Kwargs->TryGetArrayField(TEXT("mark_order"), Order) && Order && Order->Num() == 4
				&& (*Order)[2]->AsString() == TEXT("m004") && (*Order)[3]->AsString() == TEXT("m003"));
			TestEqual(TEXT("the pinned vault on the new mark"), P.Steps[2].Cmd, FString(TEXT("animlib.add_route_event")));
			TestEqual(TEXT("event mark = predicted name"), GrpStr(P.Steps[2], TEXT("mark_name")), FString(TEXT("m004")));
			TestEqual(TEXT("event kind"), GrpStr(P.Steps[2], TEXT("kind")), FString(TEXT("vault")));
			TestEqual(TEXT("event obstacle"), GrpStr(P.Steps[2], TEXT("obstacle_path")), Wall);
			TestEqual(TEXT("then Manny1"), GrpStr(P.Steps[3], TEXT("take_path")), FString(TEXT("/t/a")));
			FString LeaderMark;
			TArray<TPair<FString, FString>> Followers;
			TestTrue(TEXT("the new pass marks are a row"), P.Steps[6].Cmd == TEXT("animlib.apply_route_row_sync") && GrpRow(P.Steps[6], 0, LeaderMark, Followers)
				&& LeaderMark == TEXT("m004") && Followers.Num() == 1 && Followers[0] == TPair<FString, FString>(TEXT("/t/a"), TEXT("m004")));
		}
		TestTrue(TEXT("Manny3 is listed walking around"), P.Notes.Num() == 1 && P.Notes[0].Contains(TEXT("Manny3's line misses wall_02")));
		TestTrue(TEXT("each vaulting member's row mark is re-pinned (its previous mark changed)"), RepinLog == TArray<FString>{ TEXT("/t/b:m003"), TEXT("/t/a:m003") });
		TestTrue(TEXT("explicit take paths"), RgtTakePathsExplicit(P.Steps));
	}
	// Manny1's straight line misses too: only the leader vaults - no row sync (nobody to follow it), both others listed.
	{
		bMissManny1 = true;
		const FRowEditPlan P = PlanRowVault(RgtThree(), 1, Suggested, Accept, Repin);
		TestTrue(TEXT("leader alone: three steps, no row sync"), P.bOk && P.Steps.Num() == 3);
		TestEqual(TEXT("leader alone: two listed"), P.Notes.Num(), 2);
		bMissManny1 = false;
	}
	// The leader walks around, two followers vault: their pass marks run loose (no row sync, a note says so).
	{
		const FRowEditPlan P = PlanRowVault(RgtThree(), 1, { Wall, FString(), Wall }, Accept, Repin);
		TestTrue(TEXT("leaderless: six steps, no row sync"), P.bOk && P.Steps.Num() == 6 && !P.Steps.ContainsByPredicate([](const FTheatreRouteEditStep& S)
			{ return S.Cmd == TEXT("animlib.apply_route_row_sync"); }));
		TestTrue(TEXT("leaderless: the loose marks are noted"), P.Notes.ContainsByPredicate([](const FString& N) { return N.Contains(TEXT("run loose")); }));
	}
	// Nobody offered a vault, or nobody's line crosses: refused, nothing written.
	{
		TestFalse(TEXT("none offered: refused"), PlanRowVault(RgtThree(), 1, { FString(), FString(), FString() }, Accept, Repin).bOk);
		auto Never = [](const FVector&, const FVector&, const FString&, FVaultGeometry&, FString&) { return EVaultLine::Misses; };
		const FRowEditPlan P = PlanRowVault(RgtThree(), 1, Suggested, Never, Repin);
		TestTrue(TEXT("none cross: refused, no steps, everyone named"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("Manny1"))
			&& P.RefusedReason.Contains(TEXT("Manny3")));
	}
	// The suggestion reader (the solve preview's marks[].traversal.suggestion.obstacle_path; JSON null = none).
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Marks;
		{
			const TSharedRef<FJsonObject> Traversal = MakeShared<FJsonObject>();
			Traversal->SetField(TEXT("suggestion"), MakeShared<FJsonValueNull>());
			const TSharedRef<FJsonObject> Mark = MakeShared<FJsonObject>();
			Mark->SetStringField(TEXT("name"), TEXT("m002"));
			Mark->SetObjectField(TEXT("traversal"), Traversal);
			Marks.Add(MakeShared<FJsonValueObject>(Mark));
		}
		{
			const TSharedRef<FJsonObject> Suggestion = MakeShared<FJsonObject>();
			Suggestion->SetStringField(TEXT("obstacle_path"), Wall);
			const TSharedRef<FJsonObject> Traversal = MakeShared<FJsonObject>();
			Traversal->SetObjectField(TEXT("suggestion"), Suggestion);
			const TSharedRef<FJsonObject> Mark = MakeShared<FJsonObject>();
			Mark->SetStringField(TEXT("name"), TEXT("m003"));
			Mark->SetObjectField(TEXT("traversal"), Traversal);
			Marks.Add(MakeShared<FJsonValueObject>(Mark));
		}
		Root->SetArrayField(TEXT("marks"), Marks);
		TestEqual(TEXT("reader: suggested"), ReadSuggestionObstacle(Root, TEXT("m003")), Wall);
		TestEqual(TEXT("reader: null suggestion"), ReadSuggestionObstacle(Root, TEXT("m002")), FString());
		TestEqual(TEXT("reader: no such mark"), ReadSuggestionObstacle(Root, TEXT("m009")), FString());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
