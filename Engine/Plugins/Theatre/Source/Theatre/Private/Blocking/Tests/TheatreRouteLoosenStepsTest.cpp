// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteGroup.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE half of doc 129 "Loosen a group" (the editor side): TheatreRouteGroup::PlanLoosen turns the members' reads into ONE
 *  batch - animlib.apply_route_loosen (take_paths: the leader first then member order; leader_take_path; action; NO take_path - the atomic
 *  has none, like apply_route_row_sync) and, for a plain Loosen only, animlib.apply_route_row_sync (policy "stops", every row) - or refuses
 *  the whole press. Plus the lane / header words and the take view's `loose` parse. No world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Row.LoosenSteps, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Row.LoosenSteps; Quit"
 *  Three takes: Manny1 /t/a (y -100), Manny2 /t/b (y 0, the LEADER), Manny3 /t/c (y +100); each START m001, PASS m002, GOAL m003; the
 *  followers' m002 / m003 arrive with Manny2's m002 / m003, so row 0 = the m002s and row 1 = the m003s (TheatreRouteGroupTest's shape).
 *  Names are Lst-prefixed (the Blocking tests share unity blobs).
 */

namespace
{
	using namespace TheatreRouteGroup;

	FTheatreRouteMarkView LstMark(const TCHAR* Name, int32 Index, const FVector& At, const TCHAR* Kind, const TCHAR* LeaderTake = TEXT(""),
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

	FRowEditMember LstMember(const TCHAR* Name, const TCHAR* Take, double Y, bool bFollower)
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
			LstMark(TEXT("m001"), 0, FVector(0.0, Y, 0.0), TEXT("START")),
			LstMark(TEXT("m002"), 1, FVector(100.0, Y, 0.0), TEXT("PASS"), Leader, bFollower ? TEXT("m002") : TEXT("")),
			LstMark(TEXT("m003"), 2, FVector(200.0, Y, 0.0), TEXT("GOAL"), Leader, bFollower ? TEXT("m003") : TEXT("")),
		};
		return M;
	}

	/** Group mode, Manny2 leads, the shell's sync is EVERY mark (a Loosen must still send "stops"). */
	FLoosenInput LstThree()
	{
		FLoosenInput In;
		In.Edit.Members = { LstMember(TEXT("Manny1"), TEXT("/t/a"), -100.0, true), LstMember(TEXT("Manny2"), TEXT("/t/b"), 0.0, false),
			LstMember(TEXT("Manny3"), TEXT("/t/c"), 100.0, true) };
		In.Edit.LeaderIndex = 1;
		In.Edit.Policy = TheatreRouteRow::ESyncPolicy::EveryMark;
		In.Edit.Membership = TheatreRouteRow::ComputeMembership(MembershipInputs(In.Edit.Members));
		In.bGroupMode = true;
		return In;
	}

	FString LstStr(const FTheatreRouteEditStep& Step, const TCHAR* Field)
	{
		FString Out;
		if (Step.Kwargs.IsValid())
		{
			Step.Kwargs->TryGetStringField(Field, Out);
		}
		return Out;
	}

	TArray<FString> LstStrings(const FTheatreRouteEditStep& Step, const TCHAR* Field)
	{
		TArray<FString> Out;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Step.Kwargs.IsValid() && Step.Kwargs->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& V : *Values)
			{
				Out.Add(V->AsString());
			}
		}
		return Out;
	}

	int32 LstNumRows(const FTheatreRouteEditStep& Step)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		return (Step.Kwargs.IsValid() && Step.Kwargs->TryGetArrayField(TEXT("rows"), Rows) && Rows) ? Rows->Num() : -1;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsLoosenTest, "Theatre.Route.Row.LoosenSteps.Loosen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsLoosenTest::RunTest(const FString& /*Parameters*/)
{
	const FLoosenPlan P = PlanLoosen(LstThree(), ELoosenAction::Loosen);
	TestTrue(TEXT("loosen: planned, TWO steps"), P.bOk && P.Steps.Num() == 2);
	if (!P.bOk || P.Steps.Num() != 2)
	{
		return false;
	}
	const FTheatreRouteEditStep& Loosen = P.Steps[0];
	TestEqual(TEXT("loosen: step 0 is the loosen atomic"), Loosen.Cmd, FString(TEXT("animlib.apply_route_loosen")));
	TestEqual(TEXT("loosen: action word"), LstStr(Loosen, TEXT("action")), FString(TEXT("loosen")));
	TestEqual(TEXT("loosen: the leader's take is passed"), LstStr(Loosen, TEXT("leader_take_path")), FString(TEXT("/t/b")));
	TestFalse(TEXT("loosen: NO take_path (the atomic has none; SubmitSteps would otherwise inject the tray's)"), Loosen.Kwargs->HasField(TEXT("take_path")));
	const TArray<FString> Takes = LstStrings(Loosen, TEXT("take_paths"));
	TestEqual(TEXT("loosen: every member, the leader first then member order"), FString::Join(Takes, TEXT(",")), FString(TEXT("/t/b,/t/a,/t/c")));

	const FTheatreRouteEditStep& Sync = P.Steps[1];
	TestEqual(TEXT("loosen: step 1 is the row sync"), Sync.Cmd, FString(TEXT("animlib.apply_route_row_sync")));
	TestEqual(TEXT("loosen: the sync is 'stops' whatever the shell had (it had 'every')"), LstStr(Sync, TEXT("policy")), FString(TEXT("stops")));
	TestEqual(TEXT("loosen: the sync's leader"), LstStr(Sync, TEXT("leader_take_path")), FString(TEXT("/t/b")));
	TestFalse(TEXT("loosen: the row sync carries NO take_path either"), Sync.Kwargs->HasField(TEXT("take_path")));
	TestEqual(TEXT("loosen: EVERY row of the membership is re-applied (m002s, m003s)"), LstNumRows(Sync), 2);
	TestEqual(TEXT("loosen: undo label"), P.Label, FString(TEXT("Loosen together")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsMoreLessClearTest, "Theatre.Route.Row.LoosenSteps.MoreLessClear",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsMoreLessClearTest::RunTest(const FString& /*Parameters*/)
{
	struct FCase
	{
		ELoosenAction Action;
		const TCHAR* Word;
	};
	for (const FCase& Case : { FCase{ ELoosenAction::More, TEXT("more") }, FCase{ ELoosenAction::Less, TEXT("less") }, FCase{ ELoosenAction::Clear, TEXT("clear") } })
	{
		// Something stored on a member, so "more" is a real more (the nothing-stored fallback has its own test).
		FLoosenInput In = LstThree();
		In.Edit.Members[2].View.Loose.bSet = true;
		In.Edit.Members[2].View.Loose.PacePercent = 3.0;
		const FLoosenPlan P = PlanLoosen(In, Case.Action);
		TestTrue(FString::Printf(TEXT("%s: planned, ONE step (no row sync: 'stops' is never reverted or re-sent)"), Case.Word), P.bOk && P.Steps.Num() == 1);
		if (P.Steps.Num() != 1)
		{
			continue;
		}
		const FTheatreRouteEditStep& Step = P.Steps[0];
		TestEqual(TEXT("cmd"), Step.Cmd, FString(TEXT("animlib.apply_route_loosen")));
		TestEqual(TEXT("action word"), LstStr(Step, TEXT("action")), FString(Case.Word));
		TestEqual(TEXT("leader passed (more / less / clear include its own values)"), LstStr(Step, TEXT("leader_take_path")), FString(TEXT("/t/b")));
		TestFalse(TEXT("NO take_path injected"), Step.Kwargs->HasField(TEXT("take_path")));
		TestEqual(TEXT("every member listed, the leader included"), LstStrings(Step, TEXT("take_paths")).Num(), 3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsMoreFallbackTest, "Theatre.Route.Row.LoosenSteps.MoreFallsBackToLoosen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsMoreFallbackTest::RunTest(const FString& /*Parameters*/)
{
	// Nothing stored on any member: "more" is planned exactly as a plain Loosen (python's fallback) - two steps, action word "loosen",
	// "stops" row sync - and says so, so the caller also switches the shell's sync to stops.
	{
		const FLoosenPlan P = PlanLoosen(LstThree(), ELoosenAction::More);
		TestTrue(TEXT("more, nothing stored: planned, TWO steps"), P.bOk && P.Steps.Num() == 2);
		if (P.bOk && P.Steps.Num() == 2)
		{
			TestEqual(TEXT("step 0 is the loosen atomic"), P.Steps[0].Cmd, FString(TEXT("animlib.apply_route_loosen")));
			TestEqual(TEXT("sent as 'loosen', not 'more'"), LstStr(P.Steps[0], TEXT("action")), FString(TEXT("loosen")));
			TestEqual(TEXT("step 1 is the row sync"), P.Steps[1].Cmd, FString(TEXT("animlib.apply_route_row_sync")));
			TestEqual(TEXT("the sync is 'stops'"), LstStr(P.Steps[1], TEXT("policy")), FString(TEXT("stops")));
			TestEqual(TEXT("undo label is the plain Loosen's"), P.Label, FString(TEXT("Loosen together")));
		}
		TestTrue(TEXT("flagged as a fallback, effective action Loosen"), P.bMoreFellBackToLoosen && P.EffectiveAction == ELoosenAction::Loosen);
	}
	// Any stored value on any member (the leader's pace, a follower's START delay) keeps "more" a real more.
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[1].View.Loose.bSet = true;
		In.Edit.Members[1].View.Loose.PacePercent = -2.0;
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::More);
		TestTrue(TEXT("more, leader has a pace: ONE step, 'more'"),
			P.bOk && P.Steps.Num() == 1 && LstStr(P.Steps[0], TEXT("action")) == TEXT("more") && !P.bMoreFellBackToLoosen && P.EffectiveAction == ELoosenAction::More);
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[0].View.Loose.bSet = true;
		In.Edit.Members[0].View.Loose.DepartDelays.Add(TEXT("m001"), 0.25);
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::More);
		TestTrue(TEXT("more, a follower has a delay: ONE step, 'more'"), P.bOk && P.Steps.Num() == 1 && !P.bMoreFellBackToLoosen);
	}
	// Less / Clear with nothing stored are not rewritten (python no-ops them).
	{
		const FLoosenPlan P = PlanLoosen(LstThree(), ELoosenAction::Less);
		TestTrue(TEXT("less, nothing stored: still ONE step, 'less'"), P.bOk && P.Steps.Num() == 1 && LstStr(P.Steps[0], TEXT("action")) == TEXT("less"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsRefusalTest,"Theatre.Route.Row.LoosenSteps.Refusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsRefusalTest::RunTest(const FString& /*Parameters*/)
{
	{
		FLoosenInput In = LstThree();
		In.bGroupMode = false;
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Loosen);
		TestTrue(TEXT("not group mode: refused whole, no steps"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("together")));
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members.SetNum(1);
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::More);
		TestTrue(TEXT("one member is not a group: refused"), !P.bOk && P.Steps.Num() == 0);
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.LeaderIndex = INDEX_NONE;
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Clear);
		TestTrue(TEXT("no leader: refused"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("leader")));
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[2].View = FTheatreRouteTakeView(); // Manny3 not read
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Loosen);
		TestTrue(TEXT("an unread member: refused whole, naming it"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("Manny3")));
	}
	{
		FLoosenInput In = LstThree();
		In.ReadErrors = { FString(), TEXT("take file missing"), FString() };
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Less);
		TestTrue(TEXT("an unreadable member: refused whole, naming it and why"),
			!P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("Manny2")) && P.RefusedReason.Contains(TEXT("take file missing")));
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[0].View.Body = TEXT("prop");
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Loosen);
		TestTrue(TEXT("not a character: refused whole, naming it"), !P.bOk && P.Steps.Num() == 0 && P.RefusedReason.Contains(TEXT("Manny1")));
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[2].View.TakePath = In.Edit.Members[0].View.TakePath; // two members on one take
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::More);
		TestTrue(TEXT("two members on one take: refused (python would write it twice)"), !P.bOk && P.Steps.Num() == 0);
	}
	{
		FLoosenInput In = LstThree();
		In.Edit.Members[0].View.Marks[1].Sync = FTheatreRouteSyncView();
		In.Edit.Members[0].View.Marks[2].Sync = FTheatreRouteSyncView();
		In.Edit.Members[2].View.Marks[1].Sync = FTheatreRouteSyncView();
		In.Edit.Members[2].View.Marks[2].Sync = FTheatreRouteSyncView();
		In.Edit.Membership = TheatreRouteRow::ComputeMembership(MembershipInputs(In.Edit.Members));
		const FLoosenPlan P = PlanLoosen(In, ELoosenAction::Loosen);
		TestTrue(TEXT("no Arrive with links: the loosen itself still goes first (python decides what a sync-less row means)"),
			P.bOk && P.Steps.Num() >= 1 && P.Steps[0].Cmd == TEXT("animlib.apply_route_loosen"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsTextTest, "Theatre.Route.Row.LoosenSteps.Text",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsTextTest::RunTest(const FString& /*Parameters*/)
{
	ELoosenAction Parsed = ELoosenAction::Loosen;
	TestTrue(TEXT("parse: MORE (case-insensitive)"), TryParseLoosenAction(TEXT("MORE"), Parsed) && Parsed == ELoosenAction::More);
	TestTrue(TEXT("parse: clear"), TryParseLoosenAction(TEXT("clear"), Parsed) && Parsed == ELoosenAction::Clear);
	TestFalse(TEXT("parse: empty is not an action (the console maps a bare Loosen itself)"), TryParseLoosenAction(TEXT(""), Parsed));
	TestFalse(TEXT("parse: nonsense"), TryParseLoosenAction(TEXT("wiggle"), Parsed));
	TestEqual(TEXT("wire word"), FString(LexToString(ELoosenAction::Less)), FString(TEXT("less")));

	FRowEditMember Follower = LstMember(TEXT("Manny1"), TEXT("/t/a"), -100.0, true);
	Follower.View.Loose.bSet = true;
	Follower.View.Loose.PacePercent = -3.0;
	Follower.View.Loose.DepartDelays.Add(TEXT("m001"), 0.25);
	Follower.View.Loose.CapSeconds = 0.8;
	TestEqual(TEXT("pace chip"), LoosePaceChip(Follower.View.Loose), FString(TEXT("pace -3 %")));
	TestEqual(TEXT("faster (+) pace chip keeps its sign"), LoosePaceChip([]() { FTheatreRouteLooseView L; L.bSet = true; L.PacePercent = 2.5; return L; }()), FString(TEXT("pace +2.5 %")));
	TestEqual(TEXT("no pace: no chip"), LoosePaceChip(FTheatreRouteLooseView()), FString());
	TestEqual(TEXT("START delay chip"), LooseStartDelayChip(Follower.View), FString(TEXT("leaves +0.25 s")));
	TestEqual(TEXT("dump text"), LooseDumpText(Follower.View), FString(TEXT("loose: pace -3 %, leaves +0.25 s, cap 0.80 s")));
	TestEqual(TEXT("dump text, a take with none"), LooseDumpText(LstMember(TEXT("Manny3"), TEXT("/t/c"), 100.0, true).View), FString(TEXT("loose: none")));

	// A STOP delay is listed after START, with its mark.
	Follower.View.Loose.DepartDelays.Add(TEXT("m003"), 0.5);
	const TArray<FString> Parts = LooseDelayParts(Follower.View);
	TestEqual(TEXT("delay parts: START first, then the stop with its mark"), FString::Join(Parts, TEXT("|")), FString(TEXT("leaves +0.25 s|leaves +0.50 s at m003")));

	// The header's one line: 2 of 3 followers loose, the leader is the clock.
	TArray<FRowEditMember> Members = { Follower, LstMember(TEXT("Manny2"), TEXT("/t/b"), 0.0, false), LstMember(TEXT("Manny3"), TEXT("/t/c"), 100.0, true) };
	Members[2].View.Loose.bSet = true;
	Members[2].View.Loose.PacePercent = 4.0;
	TestEqual(TEXT("summary: followers loose"), LooseSummaryLine(Members, 1), FString(TEXT("Loose: 2 of 3 - leader Manny2 is the clock")));
	Members[0].View.Loose = FTheatreRouteLooseView();
	Members[2].View.Loose = FTheatreRouteLooseView();
	TestEqual(TEXT("summary: none loose"), LooseSummaryLine(Members, 1), FString(TEXT("Loose: 0 of 3 - leader Manny2 is the clock")));

	// The leader itself carries values: the whole row moves with it.
	Members[1].View.Loose.bSet = true;
	Members[1].View.Loose.PacePercent = -4.0;
	Members[1].View.Loose.DepartDelays.Add(TEXT("m001"), 0.3);
	TestEqual(TEXT("summary: a loosened leader"), LooseSummaryLine(Members, 1),
		FString(TEXT("Manny2 leads and is loosened (leaves +0.30 s, pace -4 %): the group moves with it.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLoosenStepsParseTest, "Theatre.Route.Row.LoosenSteps.ViewParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLoosenStepsParseTest::RunTest(const FString& /*Parameters*/)
{
	// get_route_take's `loose` block + marks[].depart_delay_seconds (doc 129), then the solve preview's marks[].sync loose_* fields.
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("take_path"), TEXT("/t/a"));
	Root->SetStringField(TEXT("body"), TEXT("character"));
	TArray<TSharedPtr<FJsonValue>> Marks;
	{
		const TSharedRef<FJsonObject> Start = MakeShared<FJsonObject>();
		Start->SetStringField(TEXT("name"), TEXT("m001"));
		Start->SetNumberField(TEXT("index"), 0);
		Start->SetStringField(TEXT("kind"), TEXT("START"));
		Start->SetNumberField(TEXT("depart_delay_seconds"), 0.25);
		Marks.Add(MakeShared<FJsonValueObject>(Start));
		const TSharedRef<FJsonObject> Goal = MakeShared<FJsonObject>();
		Goal->SetStringField(TEXT("name"), TEXT("m002"));
		Goal->SetNumberField(TEXT("index"), 1);
		Goal->SetStringField(TEXT("kind"), TEXT("GOAL"));
		const TSharedRef<FJsonObject> Sync = MakeShared<FJsonObject>();
		Sync->SetStringField(TEXT("leader_take_id"), TEXT("t_b"));
		Sync->SetStringField(TEXT("leader_mark"), TEXT("m002"));
		Goal->SetObjectField(TEXT("sync"), Sync);
		Marks.Add(MakeShared<FJsonValueObject>(Goal));
	}
	Root->SetArrayField(TEXT("marks"), Marks);
	{
		const TSharedRef<FJsonObject> Delays = MakeShared<FJsonObject>();
		Delays->SetNumberField(TEXT("m001"), 0.25);
		const TSharedRef<FJsonObject> Loose = MakeShared<FJsonObject>();
		Loose->SetNumberField(TEXT("pace_percent"), -3.0);
		Loose->SetObjectField(TEXT("depart_delays"), Delays);
		Loose->SetNumberField(TEXT("cap_seconds"), 0.8);
		Root->SetObjectField(TEXT("loose"), Loose);
	}

	FTheatreRouteTakeView View;
	TestTrue(TEXT("parse: ok"), UTheatreRouteEditService::ParseTakeView(Root, View));
	TestTrue(TEXT("loose block read"), View.Loose.bSet && View.Loose.PacePercent.IsSet() && FMath::IsNearlyEqual(View.Loose.PacePercent.GetValue(), -3.0));
	TestTrue(TEXT("depart delay in the loose block"), View.Loose.DepartDelays.Contains(TEXT("m001")) && FMath::IsNearlyEqual(View.Loose.DepartDelays[TEXT("m001")], 0.25));
	TestTrue(TEXT("cap read"), FMath::IsNearlyEqual(View.Loose.CapSeconds, 0.8));
	TestTrue(TEXT("mark's depart_delay_seconds"), View.Marks.Num() == 2 && View.Marks[0].DepartDelaySeconds.IsSet() && !View.Marks[1].DepartDelaySeconds.IsSet());

	// ABSENT `loose` = none.
	Root->RemoveField(TEXT("loose"));
	FTheatreRouteTakeView Plain;
	TestTrue(TEXT("parse (no loose): ok"), UTheatreRouteEditService::ParseTakeView(Root, Plain));
	TestFalse(TEXT("absent loose = not set"), Plain.Loose.bSet || Plain.Loose.HasValues());

	// The preview: loose_* fields only on a loosened follower; absent = not loose.
	const TSharedRef<FJsonObject> Preview = MakeShared<FJsonObject>();
	Preview->SetBoolField(TEXT("ok"), true);
	{
		TArray<TSharedPtr<FJsonValue>> PreviewMarks;
		const TSharedRef<FJsonObject> GoalPreview = MakeShared<FJsonObject>();
		GoalPreview->SetStringField(TEXT("name"), TEXT("m002"));
		const TSharedRef<FJsonObject> Sync = MakeShared<FJsonObject>();
		Sync->SetStringField(TEXT("status"), TEXT("met"));
		Sync->SetStringField(TEXT("message"), TEXT("keeps up with Manny2 (loose, capped at 0.80 s)"));
		Sync->SetNumberField(TEXT("loose_natural_seconds"), 3.0);
		Sync->SetNumberField(TEXT("loose_allowance_seconds"), 0.8);
		Sync->SetBoolField(TEXT("loose_capped"), true);
		Sync->SetNumberField(TEXT("loose_cap_seconds"), 0.8);
		GoalPreview->SetObjectField(TEXT("sync"), Sync);
		PreviewMarks.Add(MakeShared<FJsonValueObject>(GoalPreview));
		Preview->SetArrayField(TEXT("marks"), PreviewMarks);
	}
	UTheatreRouteEditService::MergeSolvePreview(Preview, View);
	const FTheatreRouteSyncView& S = View.Marks[1].Sync;
	TestTrue(TEXT("preview: loose fields read"), S.bHasPreview && S.bLoose && S.bLooseCapped && S.LooseNaturalSeconds.IsSet() && S.LooseAllowanceSeconds.IsSet()
		&& S.LooseCapSeconds.IsSet() && FMath::IsNearlyEqual(S.LooseAllowanceSeconds.GetValue(), 0.8));
	TestTrue(TEXT("preview: the card sentence is kept verbatim (it already says loose)"), S.Message.Contains(TEXT("loose")));

	Preview->GetArrayField(TEXT("marks"))[0]->AsObject()->GetObjectField(TEXT("sync"))->RemoveField(TEXT("loose_natural_seconds"));
	Preview->GetArrayField(TEXT("marks"))[0]->AsObject()->GetObjectField(TEXT("sync"))->RemoveField(TEXT("loose_allowance_seconds"));
	Preview->GetArrayField(TEXT("marks"))[0]->AsObject()->GetObjectField(TEXT("sync"))->RemoveField(TEXT("loose_capped"));
	Preview->GetArrayField(TEXT("marks"))[0]->AsObject()->GetObjectField(TEXT("sync"))->RemoveField(TEXT("loose_cap_seconds"));
	UTheatreRouteEditService::MergeSolvePreview(Preview, View);
	TestFalse(TEXT("preview: absent loose_* = not loose"), View.Marks[1].Sync.bLoose || View.Marks[1].Sync.bLooseCapped);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
