// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteSync.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 129 ("Loosen a group", lead 2026-11-23), the Unreal half - pure parts only (no world):
 *    Theatre.Route.Loose.OldTakeUnchanged          a view without Loose fields: nothing parsed, the timing marks untouched, no pace, the
 *                                                  fingerprint string exactly the old one.
 *    Theatre.Route.Loose.PaceBand                  TheatreRouteSync::PacedGaitTable: x (1 + p / 100), clamped inside each gait's own band
 *                                                  (gait index never changes, sprint never above stock, walk below stock allowed); the
 *                                                  re-time's limits follow the paced table.
 *    Theatre.Route.Loose.DelayHold                 ParseLooseJson + ApplyLooseDelays + PlanTake / BuildPlaySteps: the delay stands after the
 *                                                  beats and the elastic slack as ONE departure-hold step, the kind is unchanged, a PASS /
 *                                                  GOAL delay is ignored with LOOSE_DELAY_IGNORED, it ADDS to a takedown departure delay,
 *                                                  INVALID values are reported and applied nowhere.
 *    Theatre.Route.Sync.LooseAllowance.*           the allowance inside RetimeForSyncs (reference solve, carried + clamped).
 *    Theatre.ShotSim.CompareFingerprints.LooseIsCodeKey, Theatre.Route.Loose.FingerprintOnlyWhenCarried.
 *  The course / gait table is the sync tests' (TheatreRouteSyncTest.cpp): walk 200 cm/s (accel 500 / decel 100), run 500 (700 / 300),
 *  sprint 700 (450 / 500); run from 350, sprint from 600; straight lines along X.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Loose; Automation RunTests Theatre.Route.Sync.LooseAllowance; Automation RunTests Theatre.ShotSim.CompareFingerprints.Loose; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the LooseTest prefix.
	namespace LooseTestGS = TheatreGenAnimSolver;
	namespace LooseTestRS = TheatreRouteSync;
	namespace LooseTestRT = TheatreRouteTiming;

	constexpr double GLooseTestFrame = 1.0 / 24.0;

	LooseTestGS::FSolveParams LooseTestParams()
	{
		LooseTestGS::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		Params.bAutoGaitCarriesThroughPass = true;
		Params.bTimedLegMayCruiseBelowCarryIn = true;
		return Params;
	}

	/** Marks every 1000 cm along X, named m000.., with the given holds (a hold > 0 on an interior mark = a STOP). */
	LooseTestRS::FFollowerSolve LooseTestFollower(const TArray<double>& Holds, const TArray<bool>& Elastic = {})
	{
		LooseTestRS::FFollowerSolve F;
		F.Params = LooseTestParams();
		for (int32 I = 0; I < Holds.Num(); ++I)
		{
			LooseTestGS::FMarkInput M;
			M.LocationUE = FVector(1000.0 * I, 0.0, 0.0);
			M.HoldSeconds = Holds[I];
			F.Marks.Add(M);
			F.MarkWaypointIndex.Add(F.PathedPoints.Add(M.LocationUE));
			F.MarkHasElasticBeat.Add(Elastic.IsValidIndex(I) && Elastic[I]);
			F.MarkNames.Add(FString::Printf(TEXT("m%03d"), I));
		}
		return F;
	}

	/** F loosened by Delays (added to its holds, LooseDelaySeconds) with cap Cap. */
	LooseTestRS::FFollowerSolve LooseTestLoosen(LooseTestRS::FFollowerSolve F, const TArray<double>& Delays, double Cap)
	{
		F.LooseDelaySeconds.Init(0.0, F.Marks.Num());
		for (int32 I = 0; I < Delays.Num() && I < F.Marks.Num(); ++I)
		{
			F.Marks[I].HoldSeconds += Delays[I];
			F.LooseDelaySeconds[I] = Delays[I];
		}
		F.LooseCapSeconds = Cap;
		return F;
	}

	double LooseTestArrival(const LooseTestRS::FFollowerSolve& F, int32 Mark)
	{
		const LooseTestGS::FSolveResult R = LooseTestGS::Solve(F.Marks, F.PathedPoints, F.MarkWaypointIndex, TConstArrayView<float>(), F.Params);
		return R.bOk && R.Marks.IsValidIndex(Mark) ? R.Marks[Mark].ArrivalTimeSec : -1.0;
	}

	LooseTestRS::FSyncRequest LooseTestRequest(int32 Mark, double Target)
	{
		LooseTestRS::FSyncRequest R;
		R.MarkIndex = Mark;
		R.TargetArrivalSeconds = Target;
		R.LeaderName = TEXT("Manny1");
		return R;
	}

	LooseTestRS::FRetimeResult LooseTestRetime(const LooseTestRS::FFollowerSolve& F, const TArray<LooseTestRS::FSyncRequest>& Requests)
	{
		LooseTestRS::FSyncOptions Options;
		Options.Fps = 24.0;
		return LooseTestRS::RetimeForSyncs(F, Requests, Options);
	}

	const LooseTestRS::FSyncOutcome* LooseTestFind(const LooseTestRS::FRetimeResult& R, int32 Mark, int32 Nth = 0)
	{
		for (const LooseTestRS::FSyncOutcome& O : R.Syncs)
		{
			if (O.MarkIndex == Mark && Nth-- == 0)
			{
				return &O;
			}
		}
		return nullptr;
	}

	TArray<TSharedPtr<FJsonValue>> LooseTestArray(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	TSharedPtr<FJsonObject> LooseTestObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	/** A four-mark view: START, STOP m001 [elastic idle 1 s], PASS m002, GOAL m003; Extra spliced into each mark (index -> fields). */
	FString LooseTestMarksJson(const TArray<FString>& Extra, bool bWithKind = true)
	{
		const TCHAR* Kinds[4] = { TEXT("START"), TEXT("STOP"), TEXT("PASS"), TEXT("GOAL") };
		TArray<FString> Marks;
		for (int32 I = 0; I < 4; ++I)
		{
			const FString Beats = I == 1 ? TEXT("[{\"name\":\"b001\",\"kind\":\"idle\",\"duration_seconds\":1.0,\"elastic\":true}]") : TEXT("[]");
			const FString Kind = bWithKind ? FString::Printf(TEXT("\"kind\":\"%s\","), Kinds[I]) : FString();
			const FString More = Extra.IsValidIndex(I) && !Extra[I].IsEmpty() ? TEXT(",") + Extra[I] : FString();
			Marks.Add(FString::Printf(TEXT("{\"name\":\"m%03d\",%s\"beats\":%s%s}"), I, *Kind, *Beats, *More));
		}
		return TEXT("[") + FString::Join(Marks, TEXT(",")) + TEXT("]");
	}

	bool LooseTestHasCode(const TArray<FString>& Lines, const TCHAR* Code)
	{
		return Lines.ContainsByPredicate([Code](const FString& L) { return L.StartsWith(Code); });
	}
}

#define ROUTE_LOOSE_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ---- the plain solve: parse, delays, pace ------------------------------------------------------------------------------------------

ROUTE_LOOSE_TEST(FTheatreRouteLooseOldTakeUnchangedTest, "Theatre.Route.Loose.OldTakeUnchanged")
bool FTheatreRouteLooseOldTakeUnchangedTest::RunTest(const FString&)
{
	const FString MarksJson = LooseTestMarksJson({});
	const TArray<TSharedPtr<FJsonValue>> Marks = LooseTestArray(MarksJson);
	const TSharedPtr<FJsonObject> Take = LooseTestObject(FString::Printf(TEXT("{\"body\":\"character\",\"marks\":%s}"), *MarksJson));
	if (!TestTrue(TEXT("fixture parses"), Marks.Num() == 4 && Take.IsValid()))
	{
		return false;
	}
	LooseTestRT::FLooseValues Loose;
	LooseTestRT::ParseLooseJson(Take, Marks, Loose);
	TestFalse(TEXT("nothing carried"), Loose.bCarried || LooseTestRT::TakeCarriesLoose(Take));
	TestFalse(TEXT("no pace"), Loose.PacePercent.IsSet());
	TestEqual(TEXT("no delay array at all"), Loose.DelaySeconds.Num(), 0);
	TestTrue(TEXT("no warning, nothing invalid"), Loose.Warnings.Num() == 0 && Loose.Invalid.Num() == 0 && !Loose.AppliesAny());

	// The timing marks (what both the preview and the bake feed FRouteSolveRequest::TimingMarks) are exactly ParseMarksJson's.
	TArray<LooseTestRT::FMarkInput> Before, After;
	FString Error;
	TestTrue(TEXT("marks parse"), LooseTestRT::ParseMarksJson(Marks, Before, Error) && LooseTestRT::ParseMarksJson(Marks, After, Error));
	LooseTestRT::ApplyLooseDelays(Loose, After);
	bool bSame = Before.Num() == After.Num();
	for (int32 I = 0; bSame && I < Before.Num(); ++I)
	{
		bSame = Before[I].DepartureHoldSeconds == After[I].DepartureHoldSeconds && After[I].DepartureHoldSeconds == 0.0
			&& After[I].LooseDepartureSeconds == 0.0 && Before[I].ElasticSlackSeconds == After[I].ElasticSlackSeconds;
	}
	TestTrue(TEXT("timing marks untouched"), bSame);
	const LooseTestRT::FTakePlan PlanBefore = LooseTestRT::PlanTake(Before, LooseTestRT::FOptions());
	const LooseTestRT::FTakePlan PlanAfter = LooseTestRT::PlanTake(After, LooseTestRT::FOptions());
	bool bSamePlan = PlanBefore.Marks.Num() == PlanAfter.Marks.Num();
	for (int32 I = 0; bSamePlan && I < PlanBefore.Marks.Num(); ++I)
	{
		bSamePlan = PlanBefore.Marks[I].SolverHoldSeconds == PlanAfter.Marks[I].SolverHoldSeconds && PlanBefore.Marks[I].RouteKind == PlanAfter.Marks[I].RouteKind
			&& PlanAfter.Marks[I].DepartureHoldSeconds == 0.0;
	}
	TestTrue(TEXT("the plan is bit for bit the old one"), bSamePlan);

	// A request built the callers' way has no pace (the measured gait table is then used untouched - never x 1.0).
	TheatreRouteTraversal::FRouteSolveRequest Request;
	Request.PacePercent = Loose.PacePercent;
	TestFalse(TEXT("request: no pace"), Request.PacePercent.IsSet());

	// An unloosened follower: no reference solve is even possible.
	TestFalse(TEXT("follower not loosened"), LooseTestFollower({ 0.0, 1.0, 0.0, 0.0 }).IsLoosened());

	// The fingerprint: exactly the old string.
	const FString Route = TheatreGenAnim::ComputeRouteSolverFingerprint(false);
	TestEqual(TEXT("fingerprint unchanged"), TheatreGenAnim::WithRouteLoosePart(Route, Loose.bCarried), Route);
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteLoosePaceBandTest, "Theatre.Route.Loose.PaceBand")
bool FTheatreRouteLoosePaceBandTest::RunTest(const FString&)
{
	const LooseTestGS::FGaitTable Stock = LooseTestParams().Gaits;
	struct FCase { double Pace; double Walk; double Run; double Sprint; };
	// walk 200 / run 500 / sprint 700; run from 350, sprint from 600 (margin 1 cm/s).
	const FCase Cases[] = {
		{ +5.0, 210.0, 525.0, 700.0 },   // sprint never above stock
		{ -5.0, 190.0, 475.0, 665.0 },
		{ +15.0, 230.0, 575.0, 700.0 },
		{ -15.0, 170.0, 425.0, 600.0 },  // walk below stock is allowed; sprint stops at its band edge (595 -> 600)
	};
	for (const FCase& C : Cases)
	{
		const LooseTestGS::FGaitTable Paced = LooseTestRS::PacedGaitTable(Stock, C.Pace);
		TestTrue(FString::Printf(TEXT("%+.0f %%: walk %.1f run %.1f sprint %.1f"), C.Pace, Paced.Rows[0].NominalCruiseCmS, Paced.Rows[1].NominalCruiseCmS,
			Paced.Rows[2].NominalCruiseCmS),
			FMath::IsNearlyEqual(Paced.Rows[0].NominalCruiseCmS, C.Walk, 1e-9) && FMath::IsNearlyEqual(Paced.Rows[1].NominalCruiseCmS, C.Run, 1e-9)
			&& FMath::IsNearlyEqual(Paced.Rows[2].NominalCruiseCmS, C.Sprint, 1e-9));
		for (int32 G = 0; G < 3; ++G)
		{
			TestEqual(FString::Printf(TEXT("%+.0f %%: gait %d keeps its index"), C.Pace, G), Paced.ClassifySpeed(Paced.Rows[G].NominalCruiseCmS), G);
			TestTrue(TEXT("accel / decel untouched"), Paced.Rows[G].StartAccelCmS2 == Stock.Rows[G].StartAccelCmS2 && Paced.Rows[G].StopDecelCmS2 == Stock.Rows[G].StopDecelCmS2);
		}
		TestTrue(TEXT("band edges never scaled"), Paced.RunFromCmS == Stock.RunFromCmS && Paced.SprintFromCmS == Stock.SprintFromCmS);
		TestTrue(TEXT("sprint never above stock"), Paced.Rows[2].NominalCruiseCmS <= Stock.Rows[2].NominalCruiseCmS);
	}

	// Clamped at the band edges: a walk near the run edge and a run near the sprint edge stay in their own gait.
	LooseTestGS::FGaitTable Edgy = Stock;
	Edgy.Rows[0].NominalCruiseCmS = 340.0;
	Edgy.Rows[1].NominalCruiseCmS = 580.0;
	const LooseTestGS::FGaitTable EdgyPaced = LooseTestRS::PacedGaitTable(Edgy, 10.0);
	TestEqual(TEXT("walk clamped under run's edge"), EdgyPaced.Rows[0].NominalCruiseCmS, 349.0);
	TestEqual(TEXT("run clamped under sprint's edge"), EdgyPaced.Rows[1].NominalCruiseCmS, 599.0);
	LooseTestGS::FGaitTable SlowRun = Stock;
	SlowRun.Rows[1].NominalCruiseCmS = 360.0;
	TestEqual(TEXT("run clamped at its own floor"), LooseTestRS::PacedGaitTable(SlowRun, -10.0).Rows[1].NominalCruiseCmS, 350.0);

	// The re-time's limits follow the paced table: a -5 % walker's floor is 190, so a re-time never "corrects" it back to stock.
	double Lo = 0.0, Hi = 0.0;
	LooseTestRS::GaitSpeedLimits(LooseTestRS::PacedGaitTable(Stock, -5.0), 0, Lo, Hi);
	TestTrue(FString::Printf(TEXT("paced walk floor 190 (%.1f)"), Lo), FMath::IsNearlyEqual(Lo, 190.0, 1e-9) && Hi == 349.0);

	// Absent = untouched: a view without pace_percent sets no pace (the world solve then never calls PacedGaitTable).
	LooseTestRT::FLooseValues Loose;
	LooseTestRT::ParseLooseJson(LooseTestObject(TEXT("{\"loose\":{\"pace_percent\":null,\"depart_delays\":{},\"cap_seconds\":0}}")), {}, Loose);
	TestTrue(TEXT("null pace: carried, nothing applied"), Loose.bCarried && !Loose.PacePercent.IsSet() && !Loose.AppliesAny());
	LooseTestRT::ParseLooseJson(LooseTestObject(TEXT("{\"loose\":{\"pace_percent\":-4.5,\"depart_delays\":{},\"cap_seconds\":0.45}}")), {}, Loose);
	TestTrue(TEXT("a pace parses"), Loose.PacePercent.IsSet() && Loose.PacePercent.GetValue() == -4.5);
	TestTrue(TEXT("the cap: 10 s x 4.5 %"), FMath::IsNearlyEqual(LooseTestRS::LooseCapSeconds(0.0, -4.5), 0.45, 1e-12)
		&& FMath::IsNearlyEqual(LooseTestRS::LooseCapSeconds(0.5, 5.0), 1.0, 1e-12));
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteLooseStandingStartIgnoredTest, "Theatre.Route.Loose.StandingStartIgnored")
bool FTheatreRouteLooseStandingStartIgnoredTest::RunTest(const FString&)
{
	// A lone START (the take's only mark) has no departure: the delay is ignored with LOOSE_DELAY_IGNORED, applied nowhere (so not in the
	// cap), and the START's beat stays LAST in the queue (no trailing departure hold - a fall / paired / takedown beat relies on it).
	for (const bool bWithKind : { true, false })
	{
		const FString Tag = bWithKind ? TEXT("view kind") : TEXT("derived kind");
		const FString Kind = bWithKind ? TEXT("\"kind\":\"START\",") : FString();
		const TArray<TSharedPtr<FJsonValue>> Marks = LooseTestArray(FString::Printf(
			TEXT("[{\"name\":\"m000\",%s\"beats\":[{\"name\":\"b001\",\"kind\":\"idle\",\"duration_seconds\":1.0}],\"depart_delay_seconds\":0.5}]"), *Kind));
		LooseTestRT::FLooseValues Loose;
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), Marks, Loose);
		TestTrue(Tag + TEXT(": carried (it is stored) but nothing applied"), Loose.bCarried && !Loose.HasDelay() && !Loose.AppliesAny() && Loose.Invalid.Num() == 0);
		TestTrue(Tag + TEXT(": one LOOSE_DELAY_IGNORED warning"), Loose.Warnings.Num() == 1 && Loose.Warnings[0].StartsWith(LooseTestRT::GCodeLooseDelayIgnored));

		TArray<LooseTestRT::FMarkInput> Timing;
		FString Error;
		if (!TestTrue(Tag + TEXT(": mark parses"), LooseTestRT::ParseMarksJson(Marks, Timing, Error) && Timing.Num() == 1))
		{
			return false;
		}
		LooseTestRT::ApplyLooseDelays(Loose, Timing);
		TestTrue(Tag + TEXT(": no departure hold, no loose departure (the cap sees none)"),
			Timing[0].DepartureHoldSeconds == 0.0 && Timing[0].LooseDepartureSeconds == 0.0);
	}
	// The same START with a second mark after it is a real departure again.
	{
		const TArray<TSharedPtr<FJsonValue>> Marks = LooseTestArray(LooseTestMarksJson({ TEXT("\"depart_delay_seconds\":0.5") }));
		LooseTestRT::FLooseValues Loose;
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), Marks, Loose);
		TestTrue(TEXT("a multi-mark take's START delay still applies"), Loose.DelaySeconds.Num() == 4 && Loose.DelaySeconds[0] == 0.5 && Loose.Warnings.Num() == 0);
	}
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteLooseDelayHoldTest, "Theatre.Route.Loose.DelayHold")
bool FTheatreRouteLooseDelayHoldTest::RunTest(const FString&)
{
	for (const bool bWithKind : { true, false })
	{
		// START +0.5, STOP m001 +0.3, PASS m002 +0.2 (ignored), GOAL m003 +0.4 (ignored). Without "kind" it is derived the same way.
		const TArray<TSharedPtr<FJsonValue>> Marks = LooseTestArray(LooseTestMarksJson({ TEXT("\"depart_delay_seconds\":0.5"),
			TEXT("\"depart_delay_seconds\":0.3"), TEXT("\"depart_delay_seconds\":0.2"), TEXT("\"depart_delay_seconds\":0.4") }, bWithKind));
		LooseTestRT::FLooseValues Loose;
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), Marks, Loose);
		const FString Tag = bWithKind ? TEXT("view kind") : TEXT("derived kind");
		TestTrue(Tag + TEXT(": carried, no pace"), Loose.bCarried && !Loose.PacePercent.IsSet() && Loose.Invalid.Num() == 0);
		TestTrue(Tag + TEXT(": START and STOP applied, PASS / GOAL not"), Loose.DelaySeconds.Num() == 4 && Loose.DelaySeconds[0] == 0.5
			&& Loose.DelaySeconds[1] == 0.3 && Loose.DelaySeconds[2] == 0.0 && Loose.DelaySeconds[3] == 0.0);
		TestTrue(Tag + TEXT(": two LOOSE_DELAY_IGNORED warnings"), Loose.Warnings.Num() == 2
			&& Loose.Warnings[0].StartsWith(LooseTestRT::GCodeLooseDelayIgnored) && Loose.Warnings[1].StartsWith(LooseTestRT::GCodeLooseDelayIgnored));

		TArray<LooseTestRT::FMarkInput> Timing;
		FString Error;
		if (!TestTrue(TEXT("marks parse"), LooseTestRT::ParseMarksJson(Marks, Timing, Error) && Timing.Num() == 4))
		{
			return false;
		}
		Timing[1].ElasticSlackSeconds = 0.25; // an arrive-with wait in m001's elastic idle
		LooseTestRT::ApplyLooseDelays(Loose, Timing);
		const LooseTestRT::FTakePlan Plan = LooseTestRT::PlanTake(Timing, LooseTestRT::FOptions());
		TestTrue(Tag + TEXT(": kinds unchanged"), Plan.Marks[0].RouteKind == TEXT("START") && Plan.Marks[1].RouteKind == TEXT("STOP")
			&& Plan.Marks[2].RouteKind == TEXT("PASS") && Plan.Marks[3].RouteKind == TEXT("GOAL"));
		TestTrue(Tag + TEXT(": the PASS holds nothing"), Plan.Marks[2].SolverHoldSeconds == 0.0 && Plan.Marks[2].DepartureHoldSeconds == 0.0);
		TestTrue(Tag + TEXT(": m001 = idle 1 s + slack 0.25 s + delay 0.3 s"), FMath::IsNearlyEqual(Plan.Marks[1].SolverHoldSeconds, 1.55, 1e-12)
			&& Plan.Marks[1].DepartureHoldSeconds == 0.3);

		TArray<LooseTestRT::FPlayStep> Steps;
		FString Refusal;
		TestTrue(Tag + TEXT(": m001 plays"), LooseTestRT::BuildPlaySteps(Plan.Marks[1], 120.0, Steps, Refusal));
		TestTrue(Tag + TEXT(": [idle 1.25 s (slack inside), departure hold 0.3 s] - the delay last, never elastic"), Steps.Num() == 2
			&& Steps[0].BeatIndex == 0 && FMath::IsNearlyEqual(Steps[0].BudgetSeconds, 1.25, 1e-12)
			&& Steps[1].Kind == LooseTestRT::EPlayStep::Hold && Steps[1].BeatIndex == INDEX_NONE
			&& Steps[1].BeatKind == LooseTestRT::GDepartureHoldKind && Steps[1].BudgetSeconds == 0.3);
		Steps.Reset();
		TestTrue(Tag + TEXT(": a bare START plays its delay alone"), LooseTestRT::BuildPlaySteps(Plan.Marks[0], 120.0, Steps, Refusal) && Steps.Num() == 1
			&& Steps[0].BeatKind == LooseTestRT::GDepartureHoldKind && Steps[0].BudgetSeconds == 0.5);
	}

	// ADDS to a takedown attacker's own departure delay (whichever comes first), never replaces it.
	{
		TArray<LooseTestRT::FMarkInput> Timing;
		Timing.SetNum(2);
		Timing[0].DepartureHoldSeconds = 0.2;
		LooseTestRT::FLooseValues Loose;
		Loose.DelaySeconds = { 0.3, 0.0 };
		LooseTestRT::ApplyLooseDelays(Loose, Timing);
		TestTrue(TEXT("0.2 + 0.3, the Loose part kept apart"), FMath::IsNearlyEqual(Timing[0].DepartureHoldSeconds, 0.5, 1e-12) && Timing[0].LooseDepartureSeconds == 0.3);
	}

	// INVALID values: reported with their code, applied nowhere.
	{
		LooseTestRT::FLooseValues Loose;
		LooseTestRT::ParseLooseJson(LooseTestObject(TEXT("{\"loose\":{\"pace_percent\":20}}")), {}, Loose);
		TestTrue(TEXT("pace 20 %: LOOSE_VALUE_RANGE, no pace"), LooseTestHasCode(Loose.Invalid, LooseTestRT::GCodeLooseValueRange) && !Loose.PacePercent.IsSet());
		LooseTestRT::ParseLooseJson(LooseTestObject(TEXT("{\"loose\":{\"pace_percent\":0}}")), {}, Loose);
		TestTrue(TEXT("pace 0: LOOSE_VALUE_RANGE (never written)"), LooseTestHasCode(Loose.Invalid, LooseTestRT::GCodeLooseValueRange) && !Loose.PacePercent.IsSet());
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), LooseTestArray(LooseTestMarksJson({ FString(), TEXT("\"depart_delay_seconds\":3.5") })), Loose);
		TestTrue(TEXT("delay 3.5 s: LOOSE_VALUE_RANGE, not applied"), LooseTestHasCode(Loose.Invalid, LooseTestRT::GCodeLooseValueRange) && !Loose.HasDelay());
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), LooseTestArray(LooseTestMarksJson({ FString(), TEXT("\"depart_delay_seconds\":0") })), Loose);
		TestTrue(TEXT("delay 0: LOOSE_VALUE_RANGE"), LooseTestHasCode(Loose.Invalid, LooseTestRT::GCodeLooseValueRange) && !Loose.HasDelay());
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(),
			LooseTestArray(LooseTestMarksJson({ TEXT("\"depart_delay_seconds\":0.4,\"start_seconds\":-1.0") })), Loose);
		TestTrue(TEXT("START delay + pre-shot start: LOOSE_DELAY_WITH_PRESHOT, not applied"),
			LooseTestHasCode(Loose.Invalid, LooseTestRT::GCodeLooseDelayWithPreshot) && !Loose.HasDelay());
		LooseTestRT::ParseLooseJson(MakeShared<FJsonObject>(), LooseTestArray(LooseTestMarksJson({ FString(), TEXT("\"depart_delay_seconds\":3.0") })), Loose);
		TestTrue(TEXT("the 3.0 s edge is valid"), Loose.Invalid.Num() == 0 && Loose.DelaySeconds.IsValidIndex(1) && Loose.DelaySeconds[1] == 3.0);
	}
	return true;
}

// ---- the loose sync allowance (TheatreRouteSync::RetimeForSyncs) -------------------------------------------------------------------

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseNoneTest, "Theatre.Route.Sync.LooseAllowance.NoneIsBitIdentical")
bool FTheatreRouteSyncLooseNoneTest::RunTest(const FString&)
{
	// The sync fixtures' shape (START, STOP m001 1.5 s, PASS m002, PASS m003, GOAL m004), late and early targets. A cap alone (no delay, no
	// stock table) does not loosen: the re-time is the unloosened one, call for call.
	const LooseTestRS::FFollowerSolve Plain = LooseTestFollower({ 0.0, 1.5, 0.0, 0.0, 0.0 });
	LooseTestRS::FFollowerSolve CapOnly = Plain;
	CapOnly.LooseCapSeconds = 0.8;
	const double A2 = LooseTestArrival(Plain, 2);
	const double A3 = LooseTestArrival(Plain, 3);
	const TArray<LooseTestRS::FSyncRequest> Requests = { LooseTestRequest(2, A2 - 0.6), LooseTestRequest(3, A3 + 0.9) };
	const LooseTestRS::FRetimeResult R0 = LooseTestRetime(Plain, Requests);
	const LooseTestRS::FRetimeResult R1 = LooseTestRetime(CapOnly, Requests);
	if (!TestTrue(TEXT("both solved"), R0.bOk && R1.bOk && R0.Syncs.Num() == 2 && R1.Syncs.Num() == 2))
	{
		return false;
	}
	TestEqual(TEXT("same solver calls"), R1.SolveCalls, R0.SolveCalls);
	TestTrue(TEXT("no note"), R0.Notes.Num() == 0 && R1.Notes.Num() == 0);
	for (int32 K = 0; K < 2; ++K)
	{
		const LooseTestRS::FSyncOutcome& O0 = R0.Syncs[K];
		const LooseTestRS::FSyncOutcome& O1 = R1.Syncs[K];
		TestFalse(TEXT("not loose"), O0.bLoose || O1.bLoose);
		TestTrue(TEXT("target = the request's, exactly"), O0.TargetSeconds == Requests[K].TargetArrivalSeconds && O1.TargetSeconds == O0.TargetSeconds);
		TestTrue(TEXT("same verdict, arrival, knobs, sentence"), O0.Status == O1.Status && O0.ArrivalSeconds == O1.ArrivalSeconds && O0.Legs.Num() == O1.Legs.Num()
			&& O0.ElasticSlackSeconds == O1.ElasticSlackSeconds && O0.Message == O1.Message && O0.SolveCalls == O1.SolveCalls);
		TestFalse(TEXT("the card never says loose"), O0.Message.Contains(TEXT("loose")));
	}
	bool bSameMarks = R0.Marks.Num() == R1.Marks.Num();
	for (int32 I = 0; bSameMarks && I < R0.Marks.Num(); ++I)
	{
		bSameMarks = R0.Marks[I].TravelSeconds == R1.Marks[I].TravelSeconds && R0.Marks[I].GaitName == R1.Marks[I].GaitName
			&& R0.Marks[I].HoldSeconds == R1.Marks[I].HoldSeconds;
	}
	TestTrue(TEXT("same fed marks"), bSameMarks);
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseDelayTest, "Theatre.Route.Sync.LooseAllowance.DelayShiftsTarget")
bool FTheatreRouteSyncLooseDelayTest::RunTest(const FString&)
{
	// START, STOP m001 (1 s), PASS m002 synced, GOAL m003. The leader arrives exactly where the UNloosened follower would.
	const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 1.0, 0.0, 0.0 });
	const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 0.5 }, LooseTestRS::LooseCapSeconds(0.5, 0.0));
	const double Leader = LooseTestArrival(Ref, 2);
	const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(2, Leader) });
	const LooseTestRS::FSyncOutcome* O = LooseTestFind(R, 2);
	if (!TestTrue(TEXT("solved"), R.bOk && O != nullptr))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("natural lateness = the delay (%.6f)"), O->LooseNaturalSeconds), O->bLoose && FMath::IsNearlyEqual(O->LooseNaturalSeconds, 0.5, 1e-6));
	TestTrue(TEXT("allowance = the delay, not capped"), FMath::IsNearlyEqual(O->LooseAllowanceSeconds, 0.5, 1e-6) && !O->bLooseCapped && O->LooseCapSeconds == 0.5);
	TestEqual(TEXT("target = leader + allowance"), O->TargetSeconds, Leader + O->LooseAllowanceSeconds);
	TestTrue(TEXT("met with nothing touched (the pace survives)"), O->Status == LooseTestRS::ESyncStatus::Met && O->Legs.Num() == 0 && O->ElasticSlackSeconds == 0.0);
	TestTrue(FString::Printf(TEXT("card: %s"), *O->Message), O->Message.StartsWith(TEXT("keeps up with Manny1, 0.50 s behind (loose): arrives ")));
	TestTrue(TEXT("one extra (reference) solve"), R.SolveCalls >= 2);

	// The same follower WITHOUT the allowance is 0.5 s late and gets re-timed - what Loose exists to prevent.
	LooseTestRS::FFollowerSolve Locked = F;
	Locked.LooseDelaySeconds.Reset();
	const LooseTestRS::FRetimeResult RL = LooseTestRetime(Locked, { LooseTestRequest(2, Leader) });
	const LooseTestRS::FSyncOutcome* OL = LooseTestFind(RL, 2);
	TestTrue(TEXT("locked: re-timed toward the leader"), OL && !OL->bLoose && OL->TargetSeconds == Leader && OL->Legs.Num() > 0);
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseCapTest, "Theatre.Route.Sync.LooseAllowance.CapClampsBothSigns")
bool FTheatreRouteSyncLooseCapTest::RunTest(const FString&)
{
	{
		// Late: a 1 s delay against a 0.3 s cap -> A = +0.3, the other 0.7 s is re-timed away (sped up).
		const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 1.0, 0.0, 0.0 });
		const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 1.0 }, 0.3);
		const double Leader = LooseTestArrival(Ref, 2);
		const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(2, Leader) });
		const LooseTestRS::FSyncOutcome* O = LooseTestFind(R, 2);
		if (!TestTrue(TEXT("late: solved"), R.bOk && O != nullptr))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("late: N %.4f, A %.4f capped"), O->LooseNaturalSeconds, O->LooseAllowanceSeconds),
			O->bLoose && O->bLooseCapped && O->LooseAllowanceSeconds == 0.3 && FMath::IsNearlyEqual(O->LooseNaturalSeconds, 1.0, 1e-6));
		TestEqual(TEXT("late: target = leader + cap"), O->TargetSeconds, Leader + 0.3);
		TestTrue(TEXT("late: the excess is re-timed"), O->Legs.Num() > 0 && FMath::Abs(O->ArrivalSeconds - O->TargetSeconds) <= GLooseTestFrame + 1e-9);
		TestTrue(FString::Printf(TEXT("late: card %s"), *O->Message), O->Message.Contains(TEXT("0.30 s behind (loose, capped at 0.30 s)")));
	}
	{
		// Early: +10 % pace over 3 m of auto walk, a 0.1 s cap -> A = -0.1.
		const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 0.0, 0.0, 0.0 });
		LooseTestRS::FFollowerSolve F = Ref;
		F.StockGaits = Ref.Params.Gaits;
		F.Params.Gaits = LooseTestRS::PacedGaitTable(Ref.Params.Gaits, 10.0);
		F.LooseCapSeconds = 0.1;
		const double Leader = LooseTestArrival(Ref, 3);
		const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(3, Leader) });
		const LooseTestRS::FSyncOutcome* O = LooseTestFind(R, 3);
		if (!TestTrue(TEXT("early: solved"), R.bOk && O != nullptr))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("early: N %.4f < -0.1"), O->LooseNaturalSeconds), O->bLoose && O->LooseNaturalSeconds < -0.1);
		TestTrue(FString::Printf(TEXT("early: A %.4f = -0.1, capped"), O->LooseAllowanceSeconds), O->bLooseCapped && O->LooseAllowanceSeconds == -0.1);
		TestEqual(TEXT("early: target = leader - cap"), O->TargetSeconds, Leader - 0.1);
	}
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseCarryTest, "Theatre.Route.Sync.LooseAllowance.CarriedAcrossSyncs")
bool FTheatreRouteSyncLooseCarryTest::RunTest(const FString&)
{
	// START, STOP m001 (1 s + 0.5 s delay), PASS m002 synced, PASS m003 synced, GOAL m004. Holds are durations from arrival, so the follower
	// is 0.5 s behind at BOTH synced marks: the allowance is carried (A = 0.5 at m003), never handed back per window (which would be 0).
	const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 1.0, 0.0, 0.0, 0.0 });
	const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 0.5 }, 1.0);
	const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(2, LooseTestArrival(Ref, 2)), LooseTestRequest(3, LooseTestArrival(Ref, 3)) });
	const LooseTestRS::FSyncOutcome* O2 = LooseTestFind(R, 2);
	const LooseTestRS::FSyncOutcome* O3 = LooseTestFind(R, 3);
	if (!TestTrue(TEXT("solved"), R.bOk && O2 && O3))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("m002: A %.4f"), O2->LooseAllowanceSeconds), FMath::IsNearlyEqual(O2->LooseAllowanceSeconds, 0.5, 1e-6));
	TestTrue(FString::Printf(TEXT("m003: A %.4f carried"), O3->LooseAllowanceSeconds), FMath::IsNearlyEqual(O3->LooseAllowanceSeconds, 0.5, 1e-6));
	TestTrue(TEXT("both met untouched"), O2->Status == LooseTestRS::ESyncStatus::Met && O3->Status == LooseTestRS::ESyncStatus::Met && O2->Legs.Num() == 0 && O3->Legs.Num() == 0);

	// Clamped then carried: cap 0.3 -> A = 0.3 at both (the clamp state carries; nothing new happens between them).
	const LooseTestRS::FFollowerSolve Tight = LooseTestLoosen(Ref, { 0.0, 0.5 }, 0.3);
	const LooseTestRS::FRetimeResult RT = LooseTestRetime(Tight, { LooseTestRequest(2, LooseTestArrival(Ref, 2)), LooseTestRequest(3, LooseTestArrival(Ref, 3)) });
	const LooseTestRS::FSyncOutcome* T2 = LooseTestFind(RT, 2);
	const LooseTestRS::FSyncOutcome* T3 = LooseTestFind(RT, 3);
	TestTrue(TEXT("tight: 0.3 capped, then 0.3 carried"), T2 && T3 && T2->LooseAllowanceSeconds == 0.3 && T2->bLooseCapped
		&& FMath::IsNearlyEqual(T3->LooseAllowanceSeconds, 0.3, 1e-6));
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseElasticTest, "Theatre.Route.Sync.LooseAllowance.ElasticAbsorbsOnlyResidual")
bool FTheatreRouteSyncLooseElasticTest::RunTest(const FString&)
{
	// START, STOP m001 (0.5 s beat + 0.4 s delay, an elastic beat), PASS m002 synced, GOAL m003. The leader is 0.3 s slower than the
	// unloosened follower: the elastic beat on m001 absorbs 0.3 s - the residual - never 0.7 s (the delay is already in the plan AND the
	// target).
	const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 0.5, 0.0, 0.0 }, { false, true, false, false });
	const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 0.4 }, 0.4);
	const double Leader = LooseTestArrival(Ref, 2) + 0.3;
	const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(2, Leader) });
	const LooseTestRS::FSyncOutcome* O = LooseTestFind(R, 2);
	if (!TestTrue(TEXT("solved"), R.bOk && O != nullptr))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("A = the delay (%.4f)"), O->LooseAllowanceSeconds), FMath::IsNearlyEqual(O->LooseAllowanceSeconds, 0.4, 1e-6) && !O->bLooseCapped);
	TestTrue(FString::Printf(TEXT("the anchor waits the residual 0.3 s (%.4f)"), O->ElasticSlackSeconds), O->AnchorMarkIndex == 1
		&& FMath::IsNearlyEqual(O->ElasticSlackSeconds, 0.3, 1e-3));
	TestTrue(TEXT("met, no leg flexed"), O->Status == LooseTestRS::ESyncStatus::Met && O->Legs.Num() == 0);
	TestTrue(TEXT("the delay itself never grows: the fed hold = beat + delay + residual"), FMath::IsNearlyEqual(R.Marks[1].HoldSeconds, 0.5 + 0.4 + O->ElasticSlackSeconds, 1e-9));
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseLeaderDepartureTest, "Theatre.Route.Sync.LooseAllowance.StopDelayCountsFromLeaderDeparture")
bool FTheatreRouteSyncLooseLeaderDepartureTest::RunTest(const FString&)
{
	// 2026-11-23 (lead: "go with leader departure"). START, STOP m001 (1 s + 0.5 s delay) synced, STOP m002 (1 s + 0.4 s delay) synced,
	// GOAL m003 synced; the leader arrives where the UNloosened follower would, cap = biggest delay (0.5, pace 0).
	// m001: arrives on time (its delay is after it), A = 0, keeps the full 0.5 s. m002: arrives 0.5 s late, which already covers its 0.4 s
	// delay -> the delay is cut to 0 and it leaves straight after its beats. GOAL: still 0.5 s behind - NOT 0.9 s piled up (the old rule,
	// which hit the 0.5 cap and re-timed the last leg faster, erasing the pace).
	const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 1.0, 1.0, 0.0 });
	const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 0.5, 0.4 }, LooseTestRS::LooseCapSeconds(0.5, 0.0));
	const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(1, LooseTestArrival(Ref, 1)), LooseTestRequest(2, LooseTestArrival(Ref, 2)),
		LooseTestRequest(3, LooseTestArrival(Ref, 3)) });
	const LooseTestRS::FSyncOutcome* O1 = LooseTestFind(R, 1);
	const LooseTestRS::FSyncOutcome* O2 = LooseTestFind(R, 2);
	const LooseTestRS::FSyncOutcome* O3 = LooseTestFind(R, 3);
	if (!TestTrue(TEXT("solved, three outcomes"), R.bOk && O1 && O2 && O3 && R.LooseDelayAdjustSeconds.Num() == 4))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("m001: A %.4f = 0, delay kept (cut %.4f)"), O1->LooseAllowanceSeconds, O1->LooseDepartAdjustSeconds),
		FMath::IsNearlyEqual(O1->LooseAllowanceSeconds, 0.0, 1e-6) && O1->LooseDepartAdjustSeconds == 0.0);
	TestTrue(FString::Printf(TEXT("m002: A %.4f = 0.5, its 0.4 s delay cut to 0 (cut %.4f)"), O2->LooseAllowanceSeconds, O2->LooseDepartAdjustSeconds),
		FMath::IsNearlyEqual(O2->LooseAllowanceSeconds, 0.5, 1e-6) && FMath::IsNearlyEqual(O2->LooseDepartAdjustSeconds, -0.4, 1e-9)
		&& FMath::IsNearlyEqual(R.LooseDelayAdjustSeconds[2], -0.4, 1e-9));
	TestTrue(FString::Printf(TEXT("GOAL: A %.4f = 0.5, not capped, nothing re-timed"), O3->LooseAllowanceSeconds),
		FMath::IsNearlyEqual(O3->LooseAllowanceSeconds, 0.5, 1e-6) && !O3->bLooseCapped && O3->Legs.Num() == 0 && O3->Status == LooseTestRS::ESyncStatus::Met);
	TestTrue(TEXT("the fed hold at m002 = beats only"), FMath::IsNearlyEqual(R.Marks[2].HoldSeconds, 1.0, 1e-9));
	TestTrue(TEXT("never a cut > 0 (an early follower never waits extra)"), !R.LooseDelayAdjustSeconds.ContainsByPredicate([](double A) { return A > 0.0; }));
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLooseRefusedTest, "Theatre.Route.Sync.LooseAllowance.RefusedSyncSkipped")
bool FTheatreRouteSyncLooseRefusedTest::RunTest(const FString&)
{
	// START, STOP m001 (1 s + 0.5 s delay), PASS m002, PASS m003 synced, GOAL m004; refused requests: START, a target that is not a number,
	// and a second sync on m003. None of them gets an allowance or moves the recursion.
	const LooseTestRS::FFollowerSolve Ref = LooseTestFollower({ 0.0, 1.0, 0.0, 0.0, 0.0 });
	const LooseTestRS::FFollowerSolve F = LooseTestLoosen(Ref, { 0.0, 0.5 }, 1.0);
	const double Leader3 = LooseTestArrival(Ref, 3);
	const LooseTestRS::FRetimeResult R = LooseTestRetime(F, { LooseTestRequest(0, 0.0), LooseTestRequest(2, std::numeric_limits<double>::quiet_NaN()),
		LooseTestRequest(3, Leader3), LooseTestRequest(3, Leader3) });
	const LooseTestRS::FSyncOutcome* Start = LooseTestFind(R, 0);
	const LooseTestRS::FSyncOutcome* NaN = LooseTestFind(R, 2);
	const LooseTestRS::FSyncOutcome* M3 = LooseTestFind(R, 3, 0);
	const LooseTestRS::FSyncOutcome* Dup = LooseTestFind(R, 3, 1);
	if (!TestTrue(TEXT("solved, four outcomes"), R.bOk && R.Syncs.Num() == 4 && Start && NaN && M3 && Dup))
	{
		return false;
	}
	TestTrue(TEXT("the refused ones: refused, no allowance"), Start->Status == LooseTestRS::ESyncStatus::Refused && !Start->bLoose
		&& NaN->Status == LooseTestRS::ESyncStatus::Refused && !NaN->bLoose && Dup->Status == LooseTestRS::ESyncStatus::Refused && !Dup->bLoose);
	TestTrue(FString::Printf(TEXT("m003: A = N(m003) - N(START) = 0.5 (%.4f)"), M3->LooseAllowanceSeconds), M3->bLoose
		&& FMath::IsNearlyEqual(M3->LooseAllowanceSeconds, 0.5, 1e-6) && M3->Status == LooseTestRS::ESyncStatus::Met);
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteSyncLoosePreviewJsonTest, "Theatre.Route.Sync.LooseAllowance.PreviewJson")
bool FTheatreRouteSyncLoosePreviewJsonTest::RunTest(const FString&)
{
	TheatreRouteSyncPreview::FMarkOutcome Plain;
	Plain.Status = TheatreRouteSyncPreview::EStatus::Met;
	Plain.TargetSeconds = 4.2;
	const TSharedRef<FJsonObject> J0 = TheatreRouteSyncPreview::OutcomeToJson(Plain);
	TestFalse(TEXT("unloosened: no loose_* field (the sync object exactly as before)"), J0->HasField(TEXT("loose_natural_seconds"))
		|| J0->HasField(TEXT("loose_allowance_seconds")) || J0->HasField(TEXT("loose_capped")) || J0->HasField(TEXT("loose_cap_seconds")));

	TheatreRouteSyncPreview::FMarkOutcome Loose = Plain;
	Loose.bLoose = true;
	Loose.LooseNaturalSeconds = 1.0;
	Loose.LooseAllowanceSeconds = 0.8;
	Loose.bLooseCapped = true;
	Loose.LooseCapSeconds = 0.8;
	const TSharedRef<FJsonObject> J1 = TheatreRouteSyncPreview::OutcomeToJson(Loose);
	TestTrue(TEXT("loosened: the four fields"), J1->GetNumberField(TEXT("loose_natural_seconds")) == 1.0 && J1->GetNumberField(TEXT("loose_allowance_seconds")) == 0.8
		&& J1->GetBoolField(TEXT("loose_capped")) && J1->GetNumberField(TEXT("loose_cap_seconds")) == 0.8);
	return true;
}

// ---- the fingerprint ---------------------------------------------------------------------------------------------------------------

ROUTE_LOOSE_TEST(FTheatreShotSimCompareFingerprintsLooseTest, "Theatre.ShotSim.CompareFingerprints.LooseIsCodeKey")
bool FTheatreShotSimCompareFingerprintsLooseTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=genanim-baker/2;engine=5.6;route=route-baker/12;speed=200");
	const TheatreGenAnim::FSolverDrift Bumped = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";loose=route-loose/1 a"), Base + TEXT(";loose=route-loose/2 b"));
	TestTrue(TEXT("a loose bump drifts as BAKE CODE, naming loose"), Bumped.bDrift && Bumped.bBakeCodeChanged && Bumped.Reason.Contains(TEXT("loose")));
	const TheatreGenAnim::FSolverDrift Gained = TheatreGenAnim::CompareSolverFingerprints(Base, Base + TEXT(";loose=") + TheatreShotSim::GRouteLooseCodeVersion);
	TestTrue(TEXT("a take that gains its first value: the code key appears"), Gained.bDrift && Gained.bBakeCodeChanged);
	TestFalse(TEXT("absent on both sides: no change"), TheatreGenAnim::CompareSolverFingerprints(Base, Base).bDrift);
	return true;
}

ROUTE_LOOSE_TEST(FTheatreRouteLooseFingerprintTest, "Theatre.Route.Loose.FingerprintOnlyWhenCarried")
bool FTheatreRouteLooseFingerprintTest::RunTest(const FString&)
{
	const FString Route = TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(false, true, { TEXT("m003=stored|vault") });
	TestEqual(TEXT("no value: exactly the old string"), TheatreGenAnim::WithRouteLoosePart(Route, false), Route);
	TestFalse(TEXT("the Route base never carries loose"), TheatreGenAnim::RouteFingerprintHasLoose(Route));
	TestFalse(TEXT("GenAnim never carries loose"), TheatreGenAnim::ComputeSolverFingerprint().Contains(TEXT(";loose=")));

	// The baker's order: OUTERMOST, after the sit part.
	const FString Sat = TheatreGenAnim::WithRouteSitPart(Route, true, TEXT("route-sit/1|pw=x|clips=y"));
	const FString Loosened = TheatreGenAnim::WithRouteLoosePart(Sat, true);
	TestEqual(TEXT("carried: the part last"), Loosened, Sat + TEXT(";loose=") + TheatreShotSim::GRouteLooseCodeVersion);
	TestTrue(TEXT("detected"), TheatreGenAnim::RouteFingerprintHasLoose(Loosened));
	TestEqual(TEXT("traversal decisions still parse"), TheatreGenAnim::RouteFingerprintTraversalDecisions(Loosened),
		TheatreGenAnim::RouteFingerprintTraversalDecisions(Route));
	TestFalse(TEXT("same build: no drift"), TheatreGenAnim::CompareSolverFingerprints(Loosened, Loosened).bDrift);

	// "Carries" = the view's loose object or any mark's depart_delay_seconds - applied or not (an ignored PASS delay still carries).
	TestFalse(TEXT("no value: not carried"), TheatreRouteTiming::TakeCarriesLoose(LooseTestObject(TEXT("{\"marks\":[{\"name\":\"m000\"},{\"name\":\"m001\"}]}"))));
	TestTrue(TEXT("a pace: carried"), TheatreRouteTiming::TakeCarriesLoose(LooseTestObject(TEXT("{\"loose\":{\"pace_percent\":3.0},\"marks\":[]}"))));
	TestTrue(TEXT("an ignored PASS delay: still carried"), TheatreRouteTiming::TakeCarriesLoose(LooseTestObject(
		TEXT("{\"marks\":[{\"name\":\"m000\",\"kind\":\"START\"},{\"name\":\"m001\",\"kind\":\"PASS\",\"depart_delay_seconds\":0.2},{\"name\":\"m002\",\"kind\":\"GOAL\"}]}"))));
	return true;
}

#undef ROUTE_LOOSE_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
