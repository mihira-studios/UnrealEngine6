// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteTiming.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 slice C2 (the remainder): the pairs catalogue, the start correction, the paired beat's timing and play steps, the
 *  paired fingerprint part.
 *    Theatre.Fight.Catalogue.*    ParsePairCatalogue (mirrors theatre_py _pair_catalogue.py), SelectPair, the canonical hash text
 *    Theatre.Fight.Align.*        PlanStartCorrection / StartCorrectionFraction
 *    Theatre.Fight.Pairs.*        the LEAD'S catalogue file and the stand_B PSIA (assets: TheatreLocomotion must be mounted)
 *    Theatre.Fight.Fingerprint.*  WithRoutePairsPart / CompareSolverFingerprints
 *    Theatre.Route.Timing.Paired* the paired beat in TheatreRouteTiming (PlanTake + BuildPlaySteps), with a stub resolver
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Fight; Automation RunTests Theatre.Route.Timing.Paired; Quit"
 */

#define FIGHT_PAIRS_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Fight." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
#define FIGHT_PAIRED_TIMING_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Timing." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.

	/** One entry as the lead writes it; Extra is spliced in before the closing brace (",\"key\": value"). */
	FString FightPairsTestEntry(const TCHAR* Id, const TCHAR* Direction, const TCHAR* Extra = TEXT(""), const TCHAR* Contact = TEXT("0.64"))
	{
		return FString::Printf(TEXT("{\"id\": \"%s\", \"label\": \"L %s\", \"strike\": \"punch\", \"psia\": \"/Game/P/PSIA_%s.PSIA_%s\", \"direction\": \"%s\", \"entry\": \"stand\", \"contactSeconds\": %s, \"victimEnds\": \"ragdoll\", \"attackerEnds\": \"standing\"%s}"),
			Id, Id, Id, Id, Direction, Contact, Extra);
	}

	FString FightPairsTestFile(const FString& Entries, const TCHAR* Kind = TEXT("takedown"))
	{
		return FString::Printf(TEXT("{\"schemaVersion\": 1, \"beats\": {}, \"pairs\": {\"%s\": [%s]}}"), Kind, *Entries);
	}

	TheatreFightPairs::ECatalogueStatus FightPairsTestStatus(const FString& Json, FString* OutProblem = nullptr)
	{
		TheatreFightPairs::FPairCatalogue C;
		TheatreFightPairs::ParsePairCatalogue(Json, TEXT("test.json"), C);
		if (OutProblem)
		{
			*OutProblem = C.Problem;
		}
		return C.Status;
	}

	/** A stub pair resolver: victim clip 1.9 s, attacker clip 4.0 s, contact 0.8 s after the clip start. */
	bool FightPairsTestResolver(const TheatreRouteTiming::FBeatInput& Beat, TheatreRouteTiming::FPairBeatClip& Out, FString&)
	{
		Out.ClipId = TEXT("takedown_stand_back");
		Out.Label = TEXT("Rear punch and knee");
		Out.Strike = TEXT("punch, knee");
		Out.ObjectPath = Beat.PairRole == TEXT("victim") ? TEXT("/Game/V.V") : TEXT("/Game/A.A");
		Out.Seconds = Beat.PairRole == TEXT("victim") ? 1.9 : 4.0;
		Out.ContactSeconds = 0.8;
		Out.Hits = { TPair<FString, double>(TEXT("punch"), 0.8), TPair<FString, double>(TEXT("knee"), 1.7) };
		return true;
	}

	TheatreRouteTiming::FBeatInput FightPairsTestBeat(const TCHAR* Role, TOptional<double> TargetYaw = TOptional<double>())
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = TEXT("b002");
		B.Kind = TEXT("paired");
		B.PairRole = Role;
		B.PairKind = TEXT("takedown");
		B.PairDirection = TEXT("back");
		B.PairEntry = TEXT("stand");
		B.PairTargetYawDeg = TargetYaw;
		return B;
	}

	TheatreRouteTiming::FOptions FightPairsTestOptions()
	{
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 120.0;
		O.ResolvePairClip = &FightPairsTestResolver;
		return O;
	}
}

// ---- Catalogue ----------------------------------------------------------------------------------------------------------------

FIGHT_PAIRS_TEST(FFightCatalogueGoodTest, "Catalogue.ParsesAndKeepsOrder")
bool FFightCatalogueGoodTest::RunTest(const FString&)
{
	const FString Hits = TEXT(", \"hits\": [{\"strike\": \"punch\", \"seconds\": 0.64}, {\"strike\": \"knee\", \"seconds\": 1.37}], \"notes\": \"\"");
	TheatreFightPairs::FPairCatalogue C;
	const bool bOk = TheatreFightPairs::ParsePairCatalogue(
		FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), *Hits) + TEXT(",") + FightPairsTestEntry(TEXT("b"), TEXT("back"))), TEXT("test.json"), C);
	TestTrue(TEXT("ok"), bOk && C.Status == TheatreFightPairs::ECatalogueStatus::Ok);
	const TArray<TheatreFightPairs::FPairEntry>* Rows = C.ByKind.Find(TEXT("takedown"));
	TestTrue(TEXT("two entries in file order"), Rows && Rows->Num() == 2 && (*Rows)[0].Id == TEXT("a") && (*Rows)[1].Id == TEXT("b"));
	if (Rows && Rows->Num() == 2)
	{
		TestEqual(TEXT("hits read"), (*Rows)[0].Hits.Num(), 2);
		TestEqual(TEXT("no hits: one implied by the contact"), (*Rows)[1].HitsOrContact().Num(), 1);
		TestTrue(TEXT("implied hit = contactSeconds"), FMath::IsNearlyEqual((*Rows)[1].HitsOrContact()[0].Seconds, 0.64));
	}
	TestTrue(TEXT("no pairs section: NoSection, not an error"),
		FightPairsTestStatus(TEXT("{\"schemaVersion\": 1, \"beats\": {}}")) == TheatreFightPairs::ECatalogueStatus::NoSection);
	return true;
}

FIGHT_PAIRS_TEST(FFightCatalogueMalformedTest, "Catalogue.MalformedMirrorsPython")
bool FFightCatalogueMalformedTest::RunTest(const FString&)
{
	using TheatreFightPairs::ECatalogueStatus;
	struct FCase { const TCHAR* What; FString Json; };
	const FString Missing = TEXT("{\"id\": \"a\", \"label\": \"L\", \"strike\": \"s\", \"psia\": \"/G/P.P\", \"direction\": \"back\", \"entry\": \"stand\", \"victimEnds\": \"ragdoll\", \"attackerEnds\": \"standing\"}");
	const FCase Cases[] = {
		{ TEXT("not JSON"), TEXT("{nope") },
		{ TEXT("pairs not an object"), TEXT("{\"pairs\": []}") },
		{ TEXT("a kind not a list"), TEXT("{\"pairs\": {\"takedown\": {}}}") },
		{ TEXT("an entry not an object"), FightPairsTestFile(TEXT("3")) },
		{ TEXT("missing contactSeconds"), FightPairsTestFile(Missing) },
		{ TEXT("unknown key (a typo of an optional one)"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"offsetOveride\": {}"))) },
		{ TEXT("label with padding"), FightPairsTestFile(FightPairsTestEntry(TEXT("a "), TEXT("back"))) },
		{ TEXT("psia not an object path"), FightPairsTestFile(TEXT("{\"id\": \"a\", \"label\": \"L\", \"strike\": \"s\", \"psia\": \"Game/P\", \"direction\": \"back\", \"entry\": \"stand\", \"contactSeconds\": 1, \"victimEnds\": \"r\", \"attackerEnds\": \"s\"}")) },
		{ TEXT("direction is case-sensitive"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("Back"))) },
		{ TEXT("contact 0"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(""), TEXT("0"))) },
		{ TEXT("contact a bool"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(""), TEXT("true"))) },
		{ TEXT("contact a string"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(""), TEXT("\"0.6\""))) },
		{ TEXT("offsetOverride missing yawDeg"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"offsetOverride\": {\"xCm\": 1, \"yCm\": 2}"))) },
		{ TEXT("notes not a string"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"notes\": 3"))) },
		{ TEXT("hits empty"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"hits\": []"))) },
		{ TEXT("first hit is not contactSeconds"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"hits\": [{\"strike\": \"p\", \"seconds\": 0.7}]"))) },
		{ TEXT("hits not increasing"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"hits\": [{\"strike\": \"p\", \"seconds\": 0.64}, {\"strike\": \"k\", \"seconds\": 0.64}]"))) },
		{ TEXT("a hit with an extra key"), FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"hits\": [{\"strike\": \"p\", \"seconds\": 0.64, \"x\": 1}]"))) },
		{ TEXT("an id twice across kinds"), FString::Printf(TEXT("{\"pairs\": {\"takedown\": [%s], \"shove\": [%s]}}"), *FightPairsTestEntry(TEXT("a"), TEXT("back")), *FightPairsTestEntry(TEXT("a"), TEXT("front"))) },
	};
	for (const FCase& C : Cases)
	{
		FString Problem;
		TestTrue(FString::Printf(TEXT("%s -> malformed"), C.What), FightPairsTestStatus(C.Json, &Problem) == ECatalogueStatus::Malformed);
		TestTrue(FString::Printf(TEXT("%s -> a sentence"), C.What), Problem.Contains(TEXT("cannot be used")));
	}
	// A good offsetOverride and an empty notes string are fine.
	TestTrue(TEXT("offsetOverride + empty notes accepted"), FightPairsTestStatus(FightPairsTestFile(FightPairsTestEntry(TEXT("a"), TEXT("back"),
		TEXT(", \"offsetOverride\": {\"xCm\": -90, \"yCm\": 0, \"yawDeg\": 0}, \"notes\": \"\"")))) == ECatalogueStatus::Ok);
	return true;
}

FIGHT_PAIRS_TEST(FFightCatalogueSelectTest, "Catalogue.SelectMirrorsPython")
bool FFightCatalogueSelectTest::RunTest(const FString&)
{
	TheatreFightPairs::FPairCatalogue C;
	TheatreFightPairs::ParsePairCatalogue(FightPairsTestFile(FightPairsTestEntry(TEXT("front1"), TEXT("front")) + TEXT(",") + FightPairsTestEntry(TEXT("back1"), TEXT("back"))
		+ TEXT(",") + FightPairsTestEntry(TEXT("back2"), TEXT("back"))), TEXT("test.json"), C);
	TheatreFightPairs::FPairEntry E;
	FString Why;
	TestTrue(TEXT("default = the FIRST for (kind, direction, entry)"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("stand"), FString(), E, Why) && E.Id == TEXT("back1"));
	TestTrue(TEXT("variant = an id"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("stand"), TEXT("back2"), E, Why) && E.Id == TEXT("back2"));
	TestFalse(TEXT("a variant from another direction is refused, never re-aimed"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("stand"), TEXT("front1"), E, Why));
	TestTrue(TEXT("  and says why"), Why.Contains(TEXT("pick a matching variant")));
	TestFalse(TEXT("an unknown variant is refused"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("stand"), TEXT("nope"), E, Why));
	TestFalse(TEXT("no entry for left"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("left"), TEXT("stand"), FString(), E, Why));
	TestFalse(TEXT("no entry for a walk takedown"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("walk"), FString(), E, Why));
	// 2026-10-25: a proposal attacker read "no  from  () is listed ..." - the missing fields are NAMED.
	TestFalse(TEXT("no side / entry"), TheatreFightPairs::SelectPair(C, TEXT("takedown"), FString(), FString(), FString(), E, Why));
	TestTrue(TEXT("  names the side and the entry"), Why.Contains(TEXT("does not say its side, entry")) && !Why.Contains(TEXT("  ")));
	TestFalse(TEXT("no kind, even with a variant"), TheatreFightPairs::SelectPair(C, FString(), TEXT("back"), TEXT("stand"), TEXT("back2"), E, Why));
	TestTrue(TEXT("  names the kind"), Why.Contains(TEXT("does not say its kind")));
	TheatreFightPairs::FPairCatalogue Broken;
	TheatreFightPairs::ParsePairCatalogue(TEXT("{nope"), TEXT("test.json"), Broken);
	TestFalse(TEXT("a malformed catalogue selects nothing"), TheatreFightPairs::SelectPair(Broken, TEXT("takedown"), TEXT("back"), TEXT("stand"), FString(), E, Why));
	return true;
}

FIGHT_PAIRS_TEST(FFightCatalogueHashTest, "Catalogue.HashCoversWhatPlaysOnly")
bool FFightCatalogueHashTest::RunTest(const FString&)
{
	auto Canonical = [](const FString& Entry)
	{
		TheatreFightPairs::FPairCatalogue C;
		TheatreFightPairs::ParsePairCatalogue(FightPairsTestFile(Entry), TEXT("test.json"), C);
		return TheatreFightPairs::CanonicalPairCatalogue(C);
	};
	const FString Base = Canonical(FightPairsTestEntry(TEXT("a"), TEXT("back")));
	TestEqual(TEXT("notes do not change it"), Canonical(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"notes\": \"x\""))), Base);
	TestNotEqual(TEXT("contactSeconds changes it"), Canonical(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(""), TEXT("0.7"))), Base);
	TestNotEqual(TEXT("an offsetOverride changes it"), Canonical(FightPairsTestEntry(TEXT("a"), TEXT("back"), TEXT(", \"offsetOverride\": {\"xCm\": 1, \"yCm\": 0, \"yawDeg\": 0}"))), Base);
	return true;
}

// ---- Align (the start correction, doc 95 3.3) ---------------------------------------------------------------------------------

FIGHT_PAIRS_TEST(FFightAlignRampEndsExactTest, "Align.RampEndsExact")
bool FFightAlignRampEndsExactTest::RunTest(const FString&)
{
	TheatreFight::FContactPose Actual, Target;
	Actual.FeetCm = FVector(100.0, 0.0, 0.0);
	Actual.YawDeg = 179.0;
	Target.FeetCm = FVector(103.0, 4.0, 0.0);
	Target.YawDeg = -178.0; // 3 deg the short way across +-180
	const TheatreFight::FStartCorrection C = TheatreFight::PlanStartCorrection(Actual, Target, 0.8);
	TestFalse(TEXT("within limits"), C.bRefused);
	TestTrue(TEXT("5 cm planar"), FMath::IsNearlyEqual(C.DistanceCm, 5.0, 1e-9));
	TestTrue(TEXT("+3 deg, wrapped"), FMath::IsNearlyEqual(C.DeltaYawDeg, 3.0, 1e-9));
	// Summing per-step increments at 72 Hz lands EXACTLY on the full delta at the ramp's end.
	const double Dt = 1.0 / 72.0;
	double Sum = 0.0, Prev = 0.0;
	for (int32 K = 1; K <= 20; ++K)
	{
		const double F = TheatreFight::StartCorrectionFraction(C, K * Dt);
		Sum += F - Prev;
		Prev = F;
	}
	TestEqual(TEXT("fraction at 0"), TheatreFight::StartCorrectionFraction(C, 0.0), 0.0);
	TestEqual(TEXT("fraction exactly 1 after the ramp"), TheatreFight::StartCorrectionFraction(C, 0.2), 1.0);
	TestTrue(TEXT("the increments sum to 1"), FMath::IsNearlyEqual(Sum, 1.0, 1e-12));
	TestTrue(TEXT("halfway"), FMath::IsNearlyEqual(TheatreFight::StartCorrectionFraction(C, 0.1), 0.5, 1e-12));
	return true;
}

FIGHT_PAIRS_TEST(FFightAlignRefusesTest, "Align.RefusesOverLimit")
bool FFightAlignRefusesTest::RunTest(const FString&)
{
	TheatreFight::FContactPose A, T;
	T.FeetCm = FVector(10.5, 0.0, 0.0);
	TestTrue(TEXT("10.5 cm refused"), TheatreFight::PlanStartCorrection(A, T, 0.8).bRefused);
	T.FeetCm = FVector(10.0, 0.0, 0.0);
	TestFalse(TEXT("exactly 10 cm is allowed"), TheatreFight::PlanStartCorrection(A, T, 0.8).bRefused);
	T.FeetCm = FVector::ZeroVector;
	T.YawDeg = 10.5;
	TestTrue(TEXT("10.5 deg refused"), TheatreFight::PlanStartCorrection(A, T, 0.8).bRefused);
	T.YawDeg = 1.0;
	const TheatreFight::FStartCorrection Early = TheatreFight::PlanStartCorrection(A, T, 0.15);
	TestTrue(TEXT("a first hit before the blend ends is refused"), Early.bRefused);
	TestTrue(TEXT("  with a sentence"), Early.Why.Contains(TEXT("first hit")));
	return true;
}

// ---- Fingerprint --------------------------------------------------------------------------------------------------------------

FIGHT_PAIRS_TEST(FFightFingerprintPairsPartTest, "Fingerprint.PairsPartOnPairedTakesOnly")
bool FFightFingerprintPairsPartTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=x;route=y");
	TestEqual(TEXT("unpaired: byte-identical"), TheatreGenAnim::WithRoutePairsPart(Base, false), Base);
	const FString Paired = TheatreGenAnim::WithRoutePairsPart(Base, true);
	TestTrue(TEXT("paired: ;pair= then ;pairs="), Paired.StartsWith(Base + TEXT(";pair=")) && Paired.Contains(TEXT(";pairs=")));
	TestTrue(TEXT("has-pairs reads it"), TheatreGenAnim::RouteFingerprintHasPairs(Paired) && !TheatreGenAnim::RouteFingerprintHasPairs(Base));
	// A pair code bump = BAKE CODE CHANGED; a catalogue edit = a settings change naming "pairs".
	const TheatreGenAnim::FSolverDrift Code = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";pair=route-pair/0;pairs=abc"), Base + TEXT(";pair=route-pair/1;pairs=abc"));
	TestTrue(TEXT("pair is a CODE key"), Code.bDrift && Code.bBakeCodeChanged);
	const TheatreGenAnim::FSolverDrift Settings = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";pair=route-pair/1;pairs=abc"), Base + TEXT(";pair=route-pair/1;pairs=def"));
	TestTrue(TEXT("pairs is a settings key"), Settings.bDrift && !Settings.bBakeCodeChanged && Settings.Reason.Contains(TEXT("pairs")));
	TestFalse(TEXT("an unpaired take never drifts on the new key"), TheatreGenAnim::CompareSolverFingerprints(Base, Base).bDrift);
	return true;
}

// ---- the lead's catalogue and the stand_B asset (content checks) --------------------------------------------------------------

FIGHT_PAIRS_TEST(FFightPairsLeadCatalogueTest, "Pairs.LeadCatalogueParses")
bool FFightPairsLeadCatalogueTest::RunTest(const FString&)
{
	TheatreFightPairs::FPairCatalogue C;
	TheatreFightPairs::LoadPairCatalogue(C);
	TestTrue(FString::Printf(TEXT("Content/Direction/beat_clips.json pairs: %s %s"), TheatreFightPairs::LexToString(C.Status), *C.Problem), C.Status == TheatreFightPairs::ECatalogueStatus::Ok);
	for (const TCHAR* Dir : { TEXT("front"), TEXT("back"), TEXT("left"), TEXT("right") })
	{
		TheatreFightPairs::FPairEntry E;
		FString Why;
		TestTrue(FString::Printf(TEXT("a standing takedown from %s: %s"), Dir, *Why),
			TheatreFightPairs::SelectPair(C, TEXT("takedown"), Dir, TEXT("stand"), FString(), E, Why));
	}
	return true;
}

// Loading the PSIA pulls in TheatreLocomotion content, and a broken asset there (ST_Player_SandboxCharacter_SmartObject: "Failed to
// compile 'StateTree'", plus its callstack) logs Errors on FIRST load only. Those are not this test's failure, and an expected-error
// entry would fail whenever the asset was already loaded, so this one test ignores LOGGED errors; its own Test* checks still fail it
// (main agent 2026-10-25, after a run that measured -91.41 cm / rate 1.2 correctly and still read Fail).
class FFightAssetLoadTestBase : public FAutomationTestBase
{
public:
	FFightAssetLoadTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogErrors() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FFightPairsOffsetMatchesProbeTest, FFightAssetLoadTestBase, "Theatre.Fight.Pairs.OffsetMatchesProbe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightPairsOffsetMatchesProbeTest::RunTest(const FString&)
{
	// C0 probe run 1 (CHECKPOINT 2026-10-25): model gasp puts the stand_B attacker 91.4 cm behind the victim. Doc 95 C2: within 1 cm.
	TheatreFightPairs::FPairCatalogue C;
	TheatreFightPairs::LoadPairCatalogue(C);
	TheatreFightPairs::FPairEntry E;
	FString Why;
	if (!TheatreFightPairs::SelectPair(C, TEXT("takedown"), TEXT("back"), TEXT("stand"), FString(), E, Why))
	{
		AddError(Why);
		return false;
	}
	TheatreFightPairs::FPairFacts Facts;
	if (!TheatreFightPairs::ReadPairFacts(E, Facts, Why))
	{
		AddError(Why);
		return false;
	}
	const double Cm = Facts.PsiaOffset.AttackerInVictimCm.Size2D();
	AddInfo(FString::Printf(TEXT("stand_B offset %s yaw %.2f tilt %.2f; attacker clip %.3f s at rate %.3f, victim clip %.3f s, contact real %.3f s, ragdoll real %.3f s"),
		*Facts.PsiaOffset.AttackerInVictimCm.ToCompactString(), Facts.PsiaOffset.YawDeg, Facts.PsiaOffset.TiltDeg, Facts.AttackerClip.PlaySeconds, Facts.AttackerRate,
		Facts.VictimClip.PlaySeconds, Facts.ContactRealSeconds, Facts.RagdollTriggerRealSeconds));
	TestTrue(FString::Printf(TEXT("91.4 cm apart within 1 cm (got %.2f)"), Cm), FMath::Abs(Cm - 91.4) <= 1.0);
	TestTrue(TEXT("the attacker is behind"), TheatreFight::ClassifyDirection(Facts.PsiaOffset) == TheatreFight::EPairDirection::Back);
	TestTrue(TEXT("rate 1.2 (GASP pace)"), FMath::IsNearlyEqual(Facts.AttackerRate, 1.2, 1e-3));
	TestTrue(TEXT("contact real = 1.03 / 1.2"), FMath::IsNearlyEqual(Facts.ContactRealSeconds, 1.03 / Facts.AttackerRate, 1e-9));
	return true;
}

// ---- the paired beat in the timing ---------------------------------------------------------------------------------------------

FIGHT_PAIRED_TIMING_TEST(FRouteTimingPairedVictimTest, "PairedSteps.Victim")
bool FRouteTimingPairedVictimTest::RunTest(const FString&)
{
	TheatreRouteTiming::FMarkInput Start;
	Start.Name = TEXT("m001");
	Start.ArrivalYawDeg = 30.0;
	TheatreRouteTiming::FBeatInput Idle;
	Idle.Name = TEXT("b001");
	Idle.Kind = TEXT("idle");
	Idle.DurationSeconds = 3.0;
	Start.Beats = { Idle, FightPairsTestBeat(TEXT("victim")) };
	const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake({ Start }, FightPairsTestOptions());
	const TheatreRouteTiming::FBeatPlan& B = Plan.Marks[0].Beats[1];
	TestTrue(TEXT("timed with the victim clip"), B.Timing == TheatreRouteTiming::EBeatTiming::Timed && FMath::IsNearlyEqual(B.DurationSeconds.Get(-1.0), 1.9));
	TestTrue(TEXT("starts after the 3 s idle"), FMath::IsNearlyEqual(B.OffsetSeconds.Get(-1.0), 3.0));
	TestTrue(TEXT("its facing at the start = the arrival facing"), FMath::IsNearlyEqual(B.PairFacingAtStartDeg.Get(999.0), 30.0));
	TestEqual(TEXT("clip id carried"), B.PairClipId, FString(TEXT("takedown_stand_back")));
	TArray<TheatreRouteTiming::FPlayStep> Steps;
	FString Refusal;
	TestTrue(TEXT("plays"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[0], 120.0, Steps, Refusal));
	TestTrue(TEXT("[Hold 3 s, PairedMontage 1.9 s]"), Steps.Num() == 2 && Steps[0].Kind == TheatreRouteTiming::EPlayStep::Hold
		&& Steps[1].Kind == TheatreRouteTiming::EPlayStep::PairedMontage && Steps[1].ClipPath == TEXT("/Game/V.V") && FMath::IsNearlyEqual(Steps[1].BudgetSeconds, 1.9));
	return true;
}

FIGHT_PAIRED_TIMING_TEST(FRouteTimingPairedAttackerTest, "PairedSteps.Attacker")
bool FRouteTimingPairedAttackerTest::RunTest(const FString&)
{
	auto PlanWith = [](TOptional<double> ArrivalYaw, TOptional<double> TargetYaw)
	{
		TheatreRouteTiming::FMarkInput Start, Contact;
		Start.Name = TEXT("m001");
		Contact.Name = TEXT("m002");
		Contact.ArrivalYawDeg = ArrivalYaw;
		TheatreRouteTiming::FBeatInput B = FightPairsTestBeat(TEXT("attacker"), TargetYaw);
		B.Name = TEXT("b001");
		Contact.Beats = { B };
		return TheatreRouteTiming::PlanTake({ Start, Contact }, FightPairsTestOptions());
	};
	{
		// Arrives facing 0, the victim needs it at +90: a 0.75 s turn, then the 4 s clip; the wait is not in the beat.
		const TheatreRouteTiming::FTakePlan Plan = PlanWith(0.0, 90.0);
		const TheatreRouteTiming::FBeatPlan& B = Plan.Marks[1].Beats[0];
		TestTrue(TEXT("turn + clip"), B.Timing == TheatreRouteTiming::EBeatTiming::Timed && FMath::IsNearlyEqual(B.DurationSeconds.Get(-1.0), 0.75 + 4.0));
		TestTrue(TEXT("turn +90"), FMath::IsNearlyEqual(B.PairTurnDeg, 90.0) && FMath::IsNearlyEqual(B.PairTurnSeconds, 0.75));
		TestTrue(TEXT("faces +90 after"), FMath::IsNearlyEqual(B.FacingYawAfterDeg.Get(999.0), 90.0));
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("plays"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[1], 120.0, Steps, Refusal));
		TestTrue(TEXT("[Turn, PinnedHold, PairedMontage]"), Steps.Num() == 3 && Steps[0].Kind == TheatreRouteTiming::EPlayStep::Turn
			&& Steps[1].Kind == TheatreRouteTiming::EPlayStep::PinnedHold && Steps[2].Kind == TheatreRouteTiming::EPlayStep::PairedMontage);
		if (Steps.Num() == 3)
		{
			TestTrue(TEXT("the turn lands on +90 with no slack"), FMath::IsNearlyEqual(Steps[0].TargetYawDeg, 90.0) && FMath::IsNearlyEqual(Steps[0].BudgetSeconds, 0.75));
			TestEqual(TEXT("the pinned hold has no planned budget"), Steps[1].BudgetSeconds, 0.0);
			TestTrue(TEXT("the attacker's clip"), Steps[2].ClipPath == TEXT("/Game/A.A") && Steps[2].PairRole == TEXT("attacker"));
		}
	}
	{
		// Under GTurnSkipDeg: no Turn step, the residual is the start correction's.
		const TheatreRouteTiming::FTakePlan Plan = PlanWith(0.0, 0.6);
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("plays without a turn"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[1], 120.0, Steps, Refusal) && Steps.Num() == 2
			&& Steps[0].Kind == TheatreRouteTiming::EPlayStep::PinnedHold);
		TestTrue(TEXT("just the clip"), FMath::IsNearlyEqual(Plan.Marks[1].Beats[0].DurationSeconds.Get(-1.0), 4.0));
	}
	{
		// No victim pose: unknown, and the bake refuses it (never a made-up turn).
		const TheatreRouteTiming::FTakePlan Plan = PlanWith(0.0, TOptional<double>());
		TestTrue(TEXT("unknown until baked"), Plan.Marks[1].Beats[0].Timing == TheatreRouteTiming::EBeatTiming::UnknownUntilBaked);
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("refused"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[1], 120.0, Steps, Refusal));
	}
	{
		// No arrival facing (pass 1 of the two-pass solve): unknown, the clip time is the lower bound.
		const TheatreRouteTiming::FTakePlan Plan = PlanWith(TOptional<double>(), 90.0);
		TestTrue(TEXT("unknown, lower bound = the clip"), Plan.Marks[1].Beats[0].Timing == TheatreRouteTiming::EBeatTiming::UnknownUntilBaked
			&& FMath::IsNearlyEqual(Plan.Marks[1].Beats[0].SolverSeconds, 4.0));
	}
	{
		// No resolver / a refusing one: unknown with the reason, refused at playback.
		TheatreRouteTiming::FOptions NoPairs;
		NoPairs.TurnRateDegS = 120.0;
		TheatreRouteTiming::FMarkInput Start;
		Start.Name = TEXT("m001");
		Start.Beats = { FightPairsTestBeat(TEXT("victim")) };
		const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake({ Start }, NoPairs);
		TestTrue(TEXT("no resolver: unknown"), Plan.Marks[0].Beats[0].Timing == TheatreRouteTiming::EBeatTiming::UnknownUntilBaked);
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("no resolver: refused"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[0], 120.0, Steps, Refusal));
		TestTrue(TEXT("  naming the takedown"), Refusal.Contains(TEXT("takedown")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
