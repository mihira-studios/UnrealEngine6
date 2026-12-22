// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE parts of choreoGRAPH's Route sitOn v1 (2026-11-11, slices S1-S3; TheatreRouteSit.h's header explains them):
 *  the seat probe's pick + quantum, the bench catalogue parser, the clip choice by approach bearing (5 bins, ties, the variant pin), the
 *  approach geometry on a synthetic root track, the take shape (the GOAL's last beat only), the SeatMontage play step, the probed
 *  comparisons, the warnings, and the ";sit=" fingerprint part (only on a take that sat; a CODE key). No world, no assets: the probe
 *  trace, the clip reads and the playback are the lead's first sit bake (SIT SEAT / SIT CLIP / SIT APPROACH / SIT START /
 *  SIT WARP LANDING / SIT SEATED log lines).
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Sit, or -ExecCmds="Automation RunTests Theatre.Route.Sit; Quit"
 */

namespace TheatreRouteSitTest
{
	FString Into(const TCHAR* Dir)
	{
		return FString::Printf(TEXT("/Bench/Into_%s.Into_%s"), Dir, Dir);
	}

	/** A beat_clips.json text whose beats.sitOn is `SitOn` (raw JSON) next to a one-clip lookAround list. */
	FString ClipListWith(const FString& SitOn)
	{
		return FString::Printf(TEXT("{\"schemaVersion\": 1, \"beats\": {\"lookAround\": {\"clips\": [\"/Idle/Break.Break\"]}%s}}"),
			SitOn.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", \"sitOn\": %s"), *SitOn));
	}

	FString FiveDirections(const TCHAR* Extra = TEXT(""))
	{
		return FString::Printf(TEXT("{%s\"into\": [")
			TEXT("{\"direction\": \"F\", \"foot\": \"R\", \"clip\": \"%s\"},")
			TEXT("{\"direction\": \"BL\", \"foot\": \"R\", \"clip\": \"%s\"},")
			TEXT("{\"direction\": \"BR\", \"foot\": \"R\", \"clip\": \"%s\"},")
			TEXT("{\"direction\": \"L_090\", \"foot\": \"R\", \"clip\": \"%s\"},")
			TEXT("{\"direction\": \"R_090\", \"foot\": \"R\", \"clip\": \"%s\"}],")
			TEXT("\"idle\": \"/Bench/Idle.Idle\", \"out\": \"/Bench/Out.Out\"}"),
			Extra, *Into(TEXT("F")), *Into(TEXT("BL")), *Into(TEXT("BR")), *Into(TEXT("L_090")), *Into(TEXT("R_090")));
	}

	TArray<TSharedPtr<FJsonValue>> MarksJson(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	TSharedPtr<FJsonObject> ObjectJson(const FString& Json)
	{
		TSharedPtr<FJsonObject> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	TheatreRouteTiming::FBeatInput SitBeat(bool bResolved)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Kind = TEXT("sitOn");
		if (bResolved)
		{
			B.SitClipPath = Into(TEXT("F"));
			B.SitClipSeconds = 2.5;
			B.SitClipStartPos = 2.0972;
			B.SitStartYawDeg = 90.0;
			B.SitSeatYawDeg = -90.0;
		}
		return B;
	}

	TheatreRouteTiming::FMarkInput SitMark(const TCHAR* Name, TArray<TheatreRouteTiming::FBeatInput> Beats, TOptional<double> ArrivalYaw)
	{
		TheatreRouteTiming::FMarkInput M;
		M.Name = Name;
		M.ArrivalYawDeg = ArrivalYaw;
		for (int32 I = 0; I < Beats.Num(); ++I)
		{
			Beats[I].Name = FString::Printf(TEXT("b%03d"), I + 1);
		}
		M.Beats = MoveTemp(Beats);
		return M;
	}

	/** START -> GOAL m002 carrying `GoalBeats`, arriving at yaw 0 (the solve's heading). */
	TheatreRouteTiming::FMarkPlan GoalPlan(TArray<TheatreRouteTiming::FBeatInput> GoalBeats)
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { SitMark(TEXT("m001"), {}, 0.0), SitMark(TEXT("m002"), MoveTemp(GoalBeats), 0.0) };
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 120.0;
		return TheatreRouteTiming::PlanTake(Marks, O).Marks[1];
	}
}

#define ROUTE_SIT_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Sit." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

//------------------------------------------------------------------------------------------------
// S1: the seat top = the HIGHEST anchor hit inside the window, quantised; none = SIT_NO_SURFACE.
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitProbePickTest, "Probe.PickSeatSurface")
bool FRouteSitProbePickTest::RunTest(const FString&)
{
	using namespace TheatreRouteSit;
	TestFalse(TEXT("no hits: no surface"), PickSeatSurface({}, 75.0, 15.0).IsSet());
	TestFalse(TEXT("hits outside the window only"), PickSeatSurface({ 80.0, 10.0 }, 75.0, 15.0).IsSet());
	TestFalse(TEXT("a NaN hit is ignored"), PickSeatSurface({ std::numeric_limits<double>::quiet_NaN() }, 75.0, 15.0).IsSet());
	const TOptional<double> Top = PickSeatSurface({ 20.0, 45.004, 30.0, 90.0 }, 75.0, 15.0);
	TestTrue(TEXT("a hit inside"), Top.IsSet());
	TestEqual(TEXT("the topmost inside wins (a bench's lower rail never), quantised to 0.01 cm"), Top.Get(0.0), 45.0, 1e-9);
	TestEqual(TEXT("the window edges are inside"), PickSeatSurface({ 75.0 }, 75.0, 15.0).Get(0.0), 75.0, 1e-9);
	TestEqual(TEXT("quantum: 45.006 -> 45.01"), QuantiseSeatZ(45.006), 45.01, 1e-9);
	TestEqual(TEXT("quantum: -0.004 -> 0"), QuantiseSeatZ(-0.004), 0.0, 1e-9);
	TestEqual(TEXT("quantum is idempotent"), QuantiseSeatZ(QuantiseSeatZ(123.456789)), QuantiseSeatZ(123.456789), 0.0);
	return true;
}

//------------------------------------------------------------------------------------------------
// S1: `probed` comparisons and merges ({place: {slot: z | null}}).
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitProbedTest, "Probe.SameAndMerge")
bool FRouteSitProbedTest::RunTest(const FString&)
{
	using namespace TheatreRouteSit;
	using namespace TheatreRouteSitTest;
	const TSharedPtr<FJsonObject> A = ObjectJson(TEXT("{\"p1\": {\"0\": 45.0, \"1\": null}}"));
	TestTrue(TEXT("null == empty"), SameProbed(nullptr, MakeShared<FJsonObject>()));
	TestTrue(TEXT("the same"), SameProbed(A, ObjectJson(TEXT("{\"p1\": {\"1\": null, \"0\": 45.004}}"))));
	TestFalse(TEXT("a moved seat"), SameProbed(A, ObjectJson(TEXT("{\"p1\": {\"0\": 45.02, \"1\": null}}"))));
	TestFalse(TEXT("a surface appeared"), SameProbed(A, ObjectJson(TEXT("{\"p1\": {\"0\": 45.0, \"1\": 30.0}}"))));
	TestFalse(TEXT("a slot fewer"), SameProbed(A, ObjectJson(TEXT("{\"p1\": {\"0\": 45.0}}"))));
	TestFalse(TEXT("vs nothing"), SameProbed(A, nullptr));
	const TSharedRef<FJsonObject> M = MergeProbed(A, ObjectJson(TEXT("{\"p1\": {\"0\": 50.0}, \"p2\": {\"3\": 40.0}}")).ToSharedRef());
	TestTrue(TEXT("merge: Add wins, Base kept"), SameProbed(M, ObjectJson(TEXT("{\"p1\": {\"0\": 50.0, \"1\": null}, \"p2\": {\"3\": 40.0}}"))));
	TestTrue(TEXT("merge: Base untouched"), SameProbed(A, ObjectJson(TEXT("{\"p1\": {\"0\": 45.0, \"1\": null}}"))));
	TMap<FString, TSet<int32>> Wanted;
	CollectMissingProbes(MarksJson(TEXT("[{\"place_id\": \"p1\", \"slot\": 2}, {\"place_id\": \"p1\", \"slot\": 2.5}, {\"slot\": 1}]")), Wanted);
	TestTrue(TEXT("missing_probes: only whole slots of named places"), Wanted.Num() == 1 && Wanted.FindRef(TEXT("p1")).Num() == 1 && Wanted.FindRef(TEXT("p1")).Contains(2));
	return true;
}

//------------------------------------------------------------------------------------------------
// S2: the bench catalogue (beats.sitOn) and that it never enters the beat_clips.json= hash.
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitCatalogueTest, "Catalogue.Parse")
bool FRouteSitCatalogueTest::RunTest(const FString&)
{
	using namespace TheatreRouteSit;
	using namespace TheatreRouteSitTest;
	FSitCatalogue C;
	FString Error;
	TestTrue(TEXT("absent = empty, not an error"), ParseSitCatalogue(ClipListWith(FString()), TEXT("t"), C, Error) && C.IsEmpty() && C.Md5.IsEmpty());
	TestTrue(FString::Printf(TEXT("five directions parse (%s)"), *Error), ParseSitCatalogue(ClipListWith(FiveDirections()), TEXT("t"), C, Error));
	TestEqual(TEXT("five"), C.Into.Num(), 5);
	TestEqual(TEXT("file order"), C.Into.Num() == 5 ? C.Into[3].Direction : FString(), FString(TEXT("L_090")));
	TestEqual(TEXT("idle"), C.IdlePath, FString(TEXT("/Bench/Idle.Idle")));
	TestEqual(TEXT("md5"), C.Md5.Len(), 32);
	FSitCatalogue WithNote;
	ParseSitCatalogue(ClipListWith(FiveDirections(TEXT("\"_note\": \"words\", "))), TEXT("t"), WithNote, Error);
	TestEqual(TEXT("a '_' note is not hashed"), WithNote.Md5, C.Md5);

	auto Refuses = [&](const TCHAR* Label, const FString& SitOn, const TCHAR* MustContain)
	{
		FSitCatalogue X;
		FString Why;
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), ParseSitCatalogue(ClipListWith(SitOn), TEXT("t"), X, Why));
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *Why, MustContain), Why.Contains(MustContain));
	};
	Refuses(TEXT("unknown key"), TEXT("{\"into\": [{\"direction\": \"F\", \"foot\": \"R\", \"clip\": \"/a.a\"}], \"idle\": \"/i.i\", \"bogus\": 1}"), TEXT("unknown key 'bogus'"));
	Refuses(TEXT("duplicate direction"), TEXT("{\"into\": [{\"direction\": \"F\", \"foot\": \"R\", \"clip\": \"/a.a\"}, {\"direction\": \"f\", \"foot\": \"L\", \"clip\": \"/b.b\"}], \"idle\": \"/i.i\"}"), TEXT("listed twice"));
	Refuses(TEXT("bad foot"), TEXT("{\"into\": [{\"direction\": \"F\", \"foot\": \"Rfoot\", \"clip\": \"/a.a\"}], \"idle\": \"/i.i\"}"), TEXT("foot must be"));
	Refuses(TEXT("not a path"), TEXT("{\"into\": [{\"direction\": \"F\", \"foot\": \"R\", \"clip\": \"Into_F\"}], \"idle\": \"/i.i\"}"), TEXT("object path"));
	Refuses(TEXT("no idle"), TEXT("{\"into\": [{\"direction\": \"F\", \"foot\": \"R\", \"clip\": \"/a.a\"}]}"), TEXT("'idle'"));
	Refuses(TEXT("empty into"), TEXT("{\"into\": [], \"idle\": \"/i.i\"}"), TEXT("non-empty"));

	// TheatreBeatClips accepts the shape and keeps it out of ClipsByKind, so the beat_clips.json= hash every look-around take carries is
	// byte-identical with or without it.
	TheatreBeatClips::FClipList Without, With;
	TestTrue(TEXT("clip list without sitOn parses"), TheatreBeatClips::ParseClipList(ClipListWith(FString()), TEXT("t"), Without, Error));
	TestTrue(FString::Printf(TEXT("clip list with sitOn parses (%s)"), *Error), TheatreBeatClips::ParseClipList(ClipListWith(FiveDirections()), TEXT("t"), With, Error));
	TestEqual(TEXT("canonical clip-list text unchanged by beats.sitOn"), TheatreBeatClips::CanonicalBeatClipListText(With), TheatreBeatClips::CanonicalBeatClipListText(Without));
	TestFalse(TEXT("sitOn has no clip list"), With.ClipsByKind.Contains(TEXT("sitOn")));
	TheatreBeatClips::FClipList Wrong;
	TestFalse(TEXT("a sitOn 'clips' list is refused"), TheatreBeatClips::ParseClipList(ClipListWith(TEXT("{\"clips\": [\"/a.a\"]}")), TEXT("t"), Wrong, Error));

	// The SHIPPED file: five bench directions, the R foot, montages, plus the idle loop and out_to_stand.
	FSitCatalogue Shipped;
	if (TestTrue(FString::Printf(TEXT("the shipped catalogue loads (%s)"), *Error), LoadSitCatalogue(Shipped, Error)))
	{
		TestEqual(TEXT("shipped: five directions"), Shipped.Into.Num(), 5);
		for (const FSitEntry& E : Shipped.Into)
		{
			TestTrue(FString::Printf(TEXT("shipped %s is a bench montage on the R foot"), *E.Direction),
				E.Foot == TEXT("R") && E.IntoPath.Contains(TEXT("/Interactions/Bench/M_interaction_bench_into_")) && E.IntoPath.EndsWith(TEXT("_Montage")));
		}
		TestTrue(TEXT("shipped idle loop"), Shipped.IdlePath.EndsWith(TEXT("M_interaction_bench_idle_loop_Montage")));
		TestTrue(TEXT("shipped out_to_stand"), Shipped.OutPath.EndsWith(TEXT("M_interaction_bench_out_to_stand_Montage")));
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// S2: the choice - nearest approach bearing to the side the character comes from; ties to the earlier entry; a variant pins.
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitChoiceTest, "Choice.BearingTiesAndPin")
bool FRouteSitChoiceTest::RunTest(const FString&)
{
	using namespace TheatreRouteSit;
	using namespace TheatreRouteSitTest;
	// The bearing of a point around the seat, from the seat's facing (0 = in front, + = its right; UE yaw: + = right of facing).
	const FVector Seat(100.0, 100.0, 45.0);
	TestEqual(TEXT("in front"), BearingInSeatFrame(Seat, 90.0, FVector(100.0, 300.0, 0.0)), 0.0, 1e-9);
	TestEqual(TEXT("to its right"), BearingInSeatFrame(Seat, 90.0, FVector(-100.0, 100.0, 0.0)), 90.0, 1e-9);
	TestEqual(TEXT("to its left"), BearingInSeatFrame(Seat, 90.0, FVector(300.0, 100.0, 0.0)), -90.0, 1e-9);
	TestEqual(TEXT("behind = +180, never -180"), BearingInSeatFrame(Seat, 90.0, FVector(100.0, -100.0, 0.0)), 180.0, 1e-9);
	TestEqual(TEXT("on the seat point"), BearingInSeatFrame(Seat, 90.0, Seat), 0.0, 1e-9);

	// The five bins in catalogue order F, BL, BR, L_090, R_090.
	const TArray<double> Bins = { 0.0, -135.0, 135.0, -90.0, 90.0 };
	TestEqual(TEXT("from in front: F"), ChooseEntry(Bins, 10.0), 0);
	TestEqual(TEXT("from the right: R_090"), ChooseEntry(Bins, 80.0), 4);
	TestEqual(TEXT("from the left: L_090"), ChooseEntry(Bins, -100.0), 3);
	TestEqual(TEXT("from behind-left: BL"), ChooseEntry(Bins, -150.0), 1);
	TestEqual(TEXT("tie 90 / 135: the earlier entry (BR, index 2)"), ChooseEntry(Bins, 112.5), 2);
	TestEqual(TEXT("tie -135 / 135 straight behind: the earlier entry (BL)"), ChooseEntry(Bins, 180.0), 1);
	TestEqual(TEXT("wraps: 179 is nearest 135"), ChooseEntry(Bins, 179.0), 2);
	TestEqual(TEXT("empty"), ChooseEntry({}, 0.0), static_cast<int32>(INDEX_NONE));

	FSitCatalogue C;
	FString Error;
	ParseSitCatalogue(ClipListWith(FiveDirections()), TEXT("t"), C, Error);
	TestEqual(TEXT("no variant: no pin"), FindPinnedEntry(C, TEXT("  ")), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("a direction, any case"), FindPinnedEntry(C, TEXT("br")), 2);
	TestEqual(TEXT("an asset name"), FindPinnedEntry(C, TEXT("Into_R_090")), 4);
	TestEqual(TEXT("an object path"), FindPinnedEntry(C, Into(TEXT("L_090"))), 3);
	TestEqual(TEXT("names nothing: -2 (refused, never replaced)"), FindPinnedEntry(C, TEXT("Into_B")), -2);
	return true;
}

//------------------------------------------------------------------------------------------------
// S2: the approach geometry on a synthetic root track - the pelvis lands on the seat, the actor faces the seat, the approach point
// is where the clip's turn pos puts the root.
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitGeometryTest, "Geometry.SyntheticTrack")
bool FRouteSitGeometryTest::RunTest(const FString&)
{
	using namespace TheatreRouteSit;
	// The clip walks +X 300 cm in its pos-0 root frame, turns around (root yaw 180 at the warp end) and puts the pelvis 10 cm behind
	// the root, 50 cm up. The turn pos is 100 cm in.
	FSitClipNumbers Clip;
	Clip.RootAtTurn = FTransform(FRotator(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0));
	Clip.RootAtEnd = FTransform(FRotator(0.0, 180.0, 0.0), FVector(300.0, 0.0, 0.0));
	Clip.PelvisSeated = FVector(290.0, 0.0, 50.0);
	FSeat Seat;
	Seat.Location = FVector(1000.0, 500.0, 45.0);
	Seat.YawDeg = 90.0; // a seated character looks +Y
	Seat.FloorZ = 0.0;

	const FSitGeometry G = DeriveGeometry(Clip, Seat, /*MeshYawDeg*/ 0.0);
	TestTrue(FString::Printf(TEXT("approach feet %s = (1000, 690, 0): 190 cm in front of the seat"), *G.ApproachFeet.ToString()),
		G.ApproachFeet.Equals(FVector(1000.0, 690.0, 0.0), 1e-6));
	TestEqual(TEXT("approach yaw: facing the seat (-90)"), G.ApproachYawDeg, -90.0, 1e-6);
	TestEqual(TEXT("approach bearing: straight in front"), G.BearingDeg, 0.0, 1e-6);
	TestTrue(TEXT("root at the warp end (1000, 490, 0)"), G.RootAtWindowEnd.GetLocation().Equals(FVector(1000.0, 490.0, 0.0), 1e-6));
	TestEqual(TEXT("the root target faces the seat's facing"), G.RootAtWindowEnd.GetRotation().Rotator().Yaw, 90.0, 1e-6);
	const FVector PelvisWorld = G.ClipFrame.TransformPosition(Clip.PelvisSeated);
	TestEqual(TEXT("the pelvis lands on the seat point (2D)"), FVector::Dist2D(PelvisWorld, Seat.Location), 0.0, 1e-6);

	// Any mesh yaw and seat yaw: the invariants hold (actor yaw at the warp end = the seat's facing; the pelvis is over the seat point).
	for (const double MeshYaw : { -90.0, 0.0, 37.0 })
	{
		for (const double SeatYaw : { -170.0, 0.0, 45.0, 180.0 })
		{
			FSeat S = Seat;
			S.YawDeg = SeatYaw;
			const FSitGeometry H = DeriveGeometry(Clip, S, MeshYaw);
			const double ActorYawAtEnd = H.ClipFrame.GetRotation().Rotator().Yaw + Clip.RootAtEnd.GetRotation().Rotator().Yaw - MeshYaw;
			TestEqual(FString::Printf(TEXT("mesh %.0f seat %.0f: actor faces the seat at the warp end"), MeshYaw, SeatYaw),
				FMath::FindDeltaAngleDegrees(ActorYawAtEnd, SeatYaw), 0.0, 1e-6);
			TestEqual(FString::Printf(TEXT("mesh %.0f seat %.0f: pelvis on the seat point"), MeshYaw, SeatYaw),
				FVector::Dist2D(H.ClipFrame.TransformPosition(Clip.PelvisSeated), S.Location), 0.0, 1e-6);
			TestEqual(FString::Printf(TEXT("mesh %.0f seat %.0f: approach 190 cm from the seat point"), MeshYaw, SeatYaw),
				FVector::Dist2D(H.ApproachFeet, S.Location), 190.0, 1e-6);
		}
	}

	// The warnings.
	TestTrue(TEXT("on nav within the agent radius + 10 cm (the sh003 bench: 20 cm short)"), CheckApproachOnNav(TEXT("m002"), G.ApproachFeet, G.ApproachFeet + FVector(0.0, 20.0, 0.0)).IsEmpty());
	TestTrue(TEXT("off nav beyond 44 cm"), CheckApproachOnNav(TEXT("m002"), G.ApproachFeet, G.ApproachFeet + FVector(0.0, 44.5, 0.0)).Contains(GCodeApproachOffNav));
	TestTrue(TEXT("seat height within 10 cm"), CheckSeatHeight(TEXT("place p slot 0"), 48.0, 45.0, 0.0).IsEmpty());
	const FString High = CheckSeatHeight(TEXT("place p slot 0"), 45.0, 60.0, 0.0);
	TestTrue(FString::Printf(TEXT("seat 15 cm higher than the clip: '%s'"), *High), High.Contains(GCodeSeatHeightMismatch) && High.Contains(TEXT("into")));
	return true;
}

//------------------------------------------------------------------------------------------------
// S3: the v1 shape (one sitOn, the last beat of the last mark, >= 2 marks) and the SeatMontage play step - only there.
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitShapeAndStepsTest, "Steps.SeatMontageOnlyAtGoalEnd")
bool FRouteSitShapeAndStepsTest::RunTest(const FString&)
{
	using namespace TheatreRouteSitTest;
	using TheatreRouteTiming::EPlayStep;
	using TheatreRouteTiming::FPlayStep;
	using TheatreRouteSit::IsSitAtGoalEnd;
	TestTrue(TEXT("json: sit at the GOAL end"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[]},{\"name\":\"m002\",\"beats\":[{\"kind\":\"idle\"},{\"kind\":\"sitOn\"}]}]"))));
	TestFalse(TEXT("json: a lone START"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"sitOn\"}]}]"))));
	TestFalse(TEXT("json: a seated idle after it"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[]},{\"name\":\"m002\",\"beats\":[{\"kind\":\"sitOn\"},{\"kind\":\"idle\"}]}]"))));
	TestFalse(TEXT("json: mid-route"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[]},{\"name\":\"m002\",\"beats\":[{\"kind\":\"sitOn\"},{\"kind\":\"standUp\"}]},{\"name\":\"m003\",\"beats\":[]}]"))));
	TestFalse(TEXT("json: two sits"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"sitOn\"}]},{\"name\":\"m002\",\"beats\":[{\"kind\":\"sitOn\"}]}]"))));
	TestFalse(TEXT("json: no sit"), IsSitAtGoalEnd(MarksJson(TEXT("[{\"name\":\"m001\",\"beats\":[]},{\"name\":\"m002\",\"beats\":[{\"kind\":\"idle\"}]}]"))));

	TArray<FPlayStep> Steps;
	FString Refusal;
	// Resolved, the GOAL's last beat: [turn(s) onto the clip's start facing (0 -> 90 at 120 deg/s), SeatMontage]; seated to the end.
	const TheatreRouteTiming::FMarkPlan Goal = GoalPlan({ SitBeat(true) });
	TestTrue(TEXT("the GOAL is held to the end of the take (seated)"), Goal.bHeldUntilShotEnd);
	if (TestTrue(FString::Printf(TEXT("plays (%s)"), *Refusal), TheatreRouteTiming::BuildPlaySteps(Goal, 120.0, Steps, Refusal)) && TestTrue(TEXT("steps"), Steps.Num() >= 2))
	{
		double TurnDeg = 0.0;
		for (int32 I = 0; I < Steps.Num() - 1; ++I)
		{
			TestEqual(TEXT("a turn before the clip"), static_cast<int32>(Steps[I].Kind), static_cast<int32>(EPlayStep::Turn));
			TurnDeg += Steps[I].TurnDeg;
		}
		TestEqual(TEXT("turns onto the clip's start facing"), TurnDeg, 90.0, 1e-9);
		const FPlayStep& Seat = Steps.Last();
		TestEqual(TEXT("last step: SeatMontage"), static_cast<int32>(Seat.Kind), static_cast<int32>(EPlayStep::SeatMontage));
		TestEqual(TEXT("its clip"), Seat.ClipPath, Into(TEXT("F")));
		TestEqual(TEXT("from the clip's turn pos"), Seat.ClipStartPos, 2.0972, 1e-12);
		TestEqual(TEXT("budget = the clip to the idle crossfade"), Seat.BudgetSeconds, 2.5, 1e-12);
	}
	// Already facing the clip's start: no turn, the clip at once.
	{
		TheatreRouteTiming::FBeatInput Facing = SitBeat(true);
		Facing.SitStartYawDeg = 0.5; // < 1 deg: not turned (the driver's rule)
		TestTrue(TEXT("no turn: plays"), TheatreRouteTiming::BuildPlaySteps(GoalPlan({ Facing }), 120.0, Steps, Refusal));
		TestTrue(TEXT("no turn: SeatMontage only"), Steps.Num() == 1 && Steps[0].Kind == EPlayStep::SeatMontage);
	}
	// Anywhere else / unresolved: refused, naming the mark and the beat, never a hold of its length.
	auto Refuses = [&](const TCHAR* Label, const TheatreRouteTiming::FMarkPlan& M, const TCHAR* MustContain)
	{
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), TheatreRouteTiming::BuildPlaySteps(M, 120.0, Steps, Refusal));
		TestEqual(FString::Printf(TEXT("%s: no steps"), Label), Steps.Num(), 0);
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *Refusal, MustContain), Refusal.Contains(MustContain));
	};
	TheatreRouteTiming::FBeatInput SeatedIdle;
	SeatedIdle.Kind = TEXT("idle");
	SeatedIdle.DurationSeconds = 1.0;
	Refuses(TEXT("a seated idle after the sit"), GoalPlan({ SitBeat(true), SeatedIdle }), TEXT("stand-up"));
	Refuses(TEXT("unresolved"), GoalPlan({ SitBeat(false) }), TEXT("not resolved"));
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { SitMark(TEXT("m001"), {}, 0.0), SitMark(TEXT("m002"), { SitBeat(true) }, 0.0), SitMark(TEXT("m003"), {}, 0.0) };
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 120.0;
		Refuses(TEXT("mid-route (a STOP)"), TheatreRouteTiming::PlanTake(Marks, O).Marks[1], TEXT("stand-up"));
	}
	TestTrue(TEXT("the refusal is the one sentence"), Refusal.Contains(TheatreRouteSit::NotLastOnGoalSentence()));

	// ApplyToTimingMarks: nothing for an unset plan; the plan's numbers onto its beat.
	TArray<TheatreRouteTiming::FMarkInput> Marks = { SitMark(TEXT("m001"), {}, 0.0), SitMark(TEXT("m002"), { SitBeat(false) }, 0.0) };
	TheatreRouteSit::FSitPlan Unset;
	TheatreRouteSit::ApplyToTimingMarks(Unset, Marks);
	TestTrue(TEXT("unset plan: untouched"), Marks[1].Beats[0].SitClipPath.IsEmpty());
	TheatreRouteSit::FSitPlan Plan;
	Plan.MarkIndex = 1;
	Plan.BeatIndex = 0;
	Plan.Clip.IntoPath = Into(TEXT("BL"));
	Plan.Clip.PlaySeconds = 3.0;
	Plan.Clip.TurnPos = 1.5;
	Plan.Geometry.ApproachYawDeg = 12.0;
	Plan.Seat.YawDeg = -168.0;
	TheatreRouteSit::ApplyToTimingMarks(Plan, Marks);
	const TheatreRouteTiming::FBeatInput& B = Marks[1].Beats[0];
	TestTrue(TEXT("plan applied"), B.SitClipPath == Into(TEXT("BL")) && B.SitClipSeconds == 3.0 && B.SitClipStartPos == 1.5
		&& B.SitStartYawDeg.Get(0.0) == 12.0 && B.SitSeatYawDeg.Get(0.0) == -168.0);
	return true;
}

//------------------------------------------------------------------------------------------------
// The ";sit=" fingerprint part: only on a take that sat, last, a CODE key (a bump / a catalogue edit reads BAKE CODE CHANGED).
//------------------------------------------------------------------------------------------------
ROUTE_SIT_TEST(FRouteSitFingerprintTest, "Fingerprint.OnlyWithASit")
bool FRouteSitFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("code=x;route=y;beats=z");
	TestEqual(TEXT("no sit: byte-identical"), TheatreGenAnim::WithRouteSitPart(Base, false, TEXT("ignored")), Base);
	TestFalse(TEXT("no sit: no part"), TheatreGenAnim::RouteFingerprintHasSit(Base));
	const FString Value = TheatreRouteSit::SitFingerprintValue(TEXT("0123456789abcdef0123456789abcdef"));
	TestEqual(TEXT("value"), Value, FString::Printf(TEXT("%s|pw=%s|clips=0123456789abcdef0123456789abcdef"), TheatreRouteSit::GRouteSitCodeVersion, TheatreRouteSit::GPrecomputedWarpEditMarker));
	TestTrue(TEXT("no catalogue md5: clips=none"), TheatreRouteSit::SitFingerprintValue(FString()).EndsWith(TEXT("|clips=none")));
	const FString Sat = TheatreGenAnim::WithRouteSitPart(Base, true, Value);
	TestEqual(TEXT("sat: appended last"), Sat, Base + TEXT(";sit=") + Value);
	TestTrue(TEXT("sat: has the part"), TheatreGenAnim::RouteFingerprintHasSit(Sat));
	TestFalse(TEXT("a key merely ending in 'sit' is not it"), TheatreGenAnim::RouteFingerprintHasSit(Base + TEXT(";transit=1")));

	TestFalse(TEXT("same: no drift"), TheatreGenAnim::CompareSolverFingerprints(Sat, Sat).bDrift);
	const TheatreGenAnim::FSolverDrift Edited = TheatreGenAnim::CompareSolverFingerprints(Sat,
		TheatreGenAnim::WithRouteSitPart(Base, true, TheatreRouteSit::SitFingerprintValue(TEXT("fedcba9876543210fedcba9876543210"))));
	TestTrue(TEXT("a catalogue edit: out of date"), Edited.bDrift);
	TestTrue(TEXT("... as BAKE CODE CHANGED (sit is a code key)"), Edited.bBakeCodeChanged);
	const TheatreGenAnim::FSolverDrift Lost = TheatreGenAnim::CompareSolverFingerprints(Sat, Base);
	TestTrue(TEXT("a build without the sit part reads the take out of date"), Lost.bDrift && Lost.bBakeCodeChanged);
	return true;
}

#undef ROUTE_SIT_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
