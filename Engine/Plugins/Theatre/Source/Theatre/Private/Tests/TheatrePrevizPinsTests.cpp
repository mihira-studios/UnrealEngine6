// Copyright Mihira Visual Labs Pvt Ltd.

// TheatrePrevizPins (doc 113 section 4, slice D2): the pure rules of the on-open previz check. Everything the check
// SAYS is theatre_py's (querylib.check_previz_pins, tested there); these are the editor's own rules: an offer is asked
// once per asset version per sequence per session, errors stay until dismissed, a read-only scene shows why it cannot
// update. Pure: strings only, no USD, no files, no Python.

#include "Usd/TheatrePrevizPins.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatrePrevizPinsRulesTest,
	"Theatre.PrevizPins.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatrePrevizPinsRulesTest::RunTest(const FString&)
{
	using namespace TheatrePrevizPins;

	const FString Master = TEXT("C:/projects/cor/publish/sequences/sc_02/master/sc_02_master.usda");
	const FString KeyA = OfferSessionKey(Master, TEXT("props/brownstone@v004"));
	TestEqual(TEXT("same master, other spelling -> same key"),
		OfferSessionKey(TEXT("C:\\Projects\\cor\\publish\\sequences\\sc_02\\master\\SC_02_master.usda"), TEXT("props/brownstone@v004")), KeyA);
	TestNotEqual(TEXT("a newer version is a new offer"), OfferSessionKey(Master, TEXT("props/brownstone@v005")), KeyA);

	TSet<FString> Asked;
	TestTrue(TEXT("first ask"), MarkFirstAsk(Asked, KeyA));
	TestFalse(TEXT("'Not now' is not re-asked this session"), MarkFirstAsk(Asked, KeyA));
	TestTrue(TEXT("another asset version is asked"), MarkFirstAsk(Asked, OfferSessionKey(Master, TEXT("props/brownstone@v005"))));

	TestTrue(TEXT("error -> persistent"), ClassifyAlarm(TEXT("error")) == EAlarmDisplay::Persistent);
	TestTrue(TEXT("warning -> toast"), ClassifyAlarm(TEXT("warning")) == EAlarmDisplay::Toast);
	TestTrue(TEXT("info -> log"), ClassifyAlarm(TEXT("info")) == EAlarmDisplay::LogOnly);
	TestTrue(TEXT("unknown -> log, never dropped silently from the log"), ClassifyAlarm(TEXT("")) == EAlarmDisplay::LogOnly);

	TestEqual(TEXT("writable: Python's message as is"), OfferText(TEXT("v004 is available."), true, TEXT("x")), FString(TEXT("v004 is available.")));
	TestEqual(TEXT("read-only: the reason is shown"), OfferText(TEXT("v004 is available."), false, TEXT("Check it out.")),
		FString(TEXT("v004 is available.\nCheck it out.")));
	TestTrue(TEXT("read-only with no reason still says read-only"), OfferText(TEXT("m"), false, FString()).Contains(TEXT("read-only")));
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
