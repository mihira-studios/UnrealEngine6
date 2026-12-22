// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): the pure parts of the victim's get-up choice.
 *    Theatre.Fight.GetUp.Decide            IsGetsUp / DecideVictimAfter / GetUpHoldsSettle (the bake's choice and its settle hold)
 *    Theatre.Fight.GetUp.Fingerprint       WithRouteGetUpPart: only a get-up take carries ";getup=", last; a stays-down takedown keeps
 *                                          its exact string; "getup" is a CODE key in CompareSolverFingerprints
 *    Theatre.Route.Timing.PairAfterParsed  ParseMarksJson reads pairAfter from get_route_take's nested "takedown" and from the
 *                                          preview payload's flat pair; absent = empty (= stays down)
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Fight.GetUp; Automation RunTests Theatre.Route.Timing.PairAfterParsed; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TArray<TSharedPtr<FJsonValue>> PairGetUpTestMarks(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightGetUpDecideTest, "Theatre.Fight.GetUp.Decide",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightGetUpDecideTest::RunTest(const FString&)
{
	using namespace TheatreFightPairs;
	TestTrue(TEXT("getsUp"), IsGetsUp(TEXT("getsUp")));
	for (const TCHAR* Other : { TEXT(""), TEXT("staysDown"), TEXT("getsup"), TEXT("GetsUp"), TEXT("up") })
	{
		TestFalse(FString::Printf(TEXT("'%s' stays down"), Other), IsGetsUp(Other));
	}
	TestTrue(TEXT("absent: stays down"), DecideVictimAfter(TEXT("ragdoll"), FString()) == EVictimAfter::StaysDown);
	TestTrue(TEXT("staysDown: stays down"), DecideVictimAfter(TEXT("ragdoll"), TEXT("staysDown")) == EVictimAfter::StaysDown);
	TestTrue(TEXT("getsUp on a ragdoll ending: gets up"), DecideVictimAfter(TEXT("ragdoll"), TEXT("getsUp")) == EVictimAfter::GetsUp);
	TestTrue(TEXT("getsUp on a standing ending: refused"), DecideVictimAfter(TEXT("standing"), TEXT("getsUp")) == EVictimAfter::NotRagdoll);
	TestTrue(TEXT("stays down never refuses, whatever the ending"), DecideVictimAfter(TEXT("standing"), FString()) == EVictimAfter::StaysDown);

	// The settle hold: only while owed (asked, ragdolled, neither done nor refused).
	TestFalse(TEXT("stays down: never held"), GetUpHoldsSettle(false, true, false, false));
	TestFalse(TEXT("not ragdolled yet: not held"), GetUpHoldsSettle(true, false, false, false));
	TestTrue(TEXT("ragdolled, getting up: held"), GetUpHoldsSettle(true, true, false, false));
	TestFalse(TEXT("stood up: released"), GetUpHoldsSettle(true, true, true, false));
	TestFalse(TEXT("refused: released (it stays down)"), GetUpHoldsSettle(true, true, false, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightGetUpFingerprintTest, "Theatre.Fight.GetUp.Fingerprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightGetUpFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=x;route=y");
	const FString Paired = TheatreGenAnim::WithRoutePairsPart(Base, true);
	TestEqual(TEXT("stays down: the paired string, byte-identical"), TheatreGenAnim::WithRouteGetUpPart(Paired, false), Paired);
	TestEqual(TEXT("unpaired: byte-identical"), TheatreGenAnim::WithRouteGetUpPart(Base, false), Base);
	const FString GetsUp = TheatreGenAnim::WithRouteGetUpPart(Paired, true);
	TestEqual(TEXT("gets up: appended LAST"), GetsUp, Paired + TEXT(";getup=") + TheatreShotSim::GRouteGetUpCodeVersion);
	TestTrue(TEXT("has-getup reads it"), TheatreGenAnim::RouteFingerprintHasGetUp(GetsUp) && !TheatreGenAnim::RouteFingerprintHasGetUp(Paired));
	TestTrue(TEXT("still reads as paired"), TheatreGenAnim::RouteFingerprintHasPairs(GetsUp));

	// A get-up code bump = BAKE CODE CHANGED, and only on get-up takes; a stays-down takedown never drifts on the new key.
	const TheatreGenAnim::FSolverDrift Bump = TheatreGenAnim::CompareSolverFingerprints(Paired + TEXT(";getup=route-getup/0"), Paired + TEXT(";getup=route-getup/1"));
	TestTrue(TEXT("getup is a CODE key"), Bump.bDrift && Bump.bBakeCodeChanged);
	TestFalse(TEXT("a stays-down takedown is unchanged"), TheatreGenAnim::CompareSolverFingerprints(Paired, TheatreGenAnim::WithRouteGetUpPart(Paired, false)).bDrift);
	// The projection recomputes the part only when the record carries it, so a record without it compares against a string without it.
	const FString Projected = TheatreGenAnim::WithRouteGetUpPart(Paired, TheatreGenAnim::RouteFingerprintHasGetUp(Paired));
	TestEqual(TEXT("projection of a stays-down record = the record"), Projected, Paired);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingPairAfterParsedTest, "Theatre.Route.Timing.PairAfterParsed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingPairAfterParsedTest::RunTest(const FString&)
{
	struct FCase
	{
		const TCHAR* Name;
		FString Json;
		FString Want;
	};
	const TArray<FCase> Cases = {
		{ TEXT("nested (bake), getsUp"), TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [{\"name\": \"b001\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"after\": \"getsUp\",")
			TEXT(" \"takedown\": {\"kind\": \"takedown\", \"direction\": \"back\", \"entry\": \"stand\", \"variant\": null, \"after\": \"getsUp\"}}}]}]"), TEXT("getsUp") },
		{ TEXT("nested (bake), default spelled out"), TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [{\"name\": \"b001\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"after\": null,")
			TEXT(" \"takedown\": {\"kind\": \"takedown\", \"direction\": \"back\", \"entry\": \"stand\", \"variant\": null, \"after\": \"staysDown\"}}}]}]"), TEXT("staysDown") },
		{ TEXT("flat (preview), getsUp"), TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [{\"name\": \"b001\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"kind\": \"takedown\",")
			TEXT(" \"direction\": \"back\", \"entry\": \"stand\", \"variant\": null, \"after\": \"getsUp\"}}]}]"), TEXT("getsUp") },
		{ TEXT("flat (a pre-get-up payload): absent"), TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [{\"name\": \"b001\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"kind\": \"takedown\",")
			TEXT(" \"direction\": \"back\", \"entry\": \"stand\"}}]}]"), FString() },
	};
	for (const FCase& C : Cases)
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks;
		FString Error;
		const bool bOk = TheatreRouteTiming::ParseMarksJson(PairGetUpTestMarks(C.Json), Marks, Error);
		if (!TestTrue(FString::Printf(TEXT("%s: parses (%s)"), C.Name, *Error), bOk && Marks.Num() == 1 && Marks[0].Beats.Num() == 1))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s: pairAfter"), C.Name), Marks[0].Beats[0].PairAfter, C.Want);
		TestEqual(FString::Printf(TEXT("%s: the rest of the intent still reads"), C.Name), Marks[0].Beats[0].PairDirection, FString(TEXT("back")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
