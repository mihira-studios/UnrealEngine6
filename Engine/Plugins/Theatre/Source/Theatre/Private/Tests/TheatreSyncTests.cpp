// Copyright Mihira Visual Labs Pvt Ltd.

// Show sync, Theatre side (slice D1): the pure rules in Sync/TheatreSyncRules against the SHARED fixtures showsync's
// reference implementation runs (doc 111 "Store format version": "Theatre's C++ reader (slice D1) must run the same
// cases in an automation test and get the same access and reason for each"). The fixtures are read from the showsync
// checkout beside theatre_py (THEATRE_PY_API is the folder holding both on dev machines); theatre_py's byte copy of the
// checkout cases is the fallback. A missing fixture FAILS the test: a contract test that silently skips proves nothing.

#include "Sync/TheatreSyncRules.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreSyncTests
{
	/** The first of Candidates (relative to THEATRE_PY_API) that loads as a JSON object. */
	TSharedPtr<FJsonObject> LoadFixture(FAutomationTestBase& Test, const TArray<FString>& Candidates)
	{
		const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("THEATRE_PY_API"));
		for (const FString& Relative : Candidates)
		{
			const FString Path = FPaths::Combine(Root, Relative);
			FString Text;
			if (!Root.IsEmpty() && FFileHelper::LoadFileToString(Text, *Path))
			{
				TSharedPtr<FJsonObject> Object;
				if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) && Object.IsValid())
				{
					Test.AddInfo(FString::Printf(TEXT("fixture: %s"), *Path));
					return Object;
				}
			}
		}
		Test.AddError(FString::Printf(TEXT("No shared fixture found under THEATRE_PY_API=%s (tried %s). Check out showsync beside theatre_py."),
			*Root, *FString::Join(Candidates, TEXT(", "))));
		return nullptr;
	}

	bool OptionalString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FString& Out)
	{
		const TSharedPtr<FJsonValue> Value = Object->TryGetField(Field);
		if (!Value.IsValid() || Value->Type == EJson::Null)
		{
			return false;
		}
		Out = Value->AsString();
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreSyncCheckoutCasesTest, "Theatre.Sync.CheckoutCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreSyncCheckoutCasesTest::RunTest(const FString&)
{
	const TSharedPtr<FJsonObject> Doc = TheatreSyncTests::LoadFixture(*this,
		{ TEXT("showsync/tests/fixtures/checkout/cases.json"), TEXT("theatre_py/tests/fixtures/showsync_checkout_cases.json") });
	if (!Doc.IsValid())
	{
		return false;
	}
	TestEqual(TEXT("fixture checkout_format = this build's"), static_cast<int32>(Doc->GetNumberField(TEXT("checkout_format"))),
		TheatreSyncRules::CheckoutFormatVersion);
	int32 Cases = 0;
	for (const TSharedPtr<FJsonValue>& Value : Doc->GetArrayField(TEXT("cases")))
	{
		const TSharedPtr<FJsonObject> Case = Value->AsObject();
		FString Text, Sub, MachineId;
		const bool bHasText = TheatreSyncTests::OptionalString(Case, TEXT("checkout_text"), Text);
		TheatreSyncTests::OptionalString(Case, TEXT("current_sub"), Sub);
		TheatreSyncTests::OptionalString(Case, TEXT("current_machine_id"), MachineId);
		const TheatreSyncRules::FDecision Got = TheatreSyncRules::Decide(Case->GetBoolField(TEXT("sync_dir_exists")), bHasText ? &Text : nullptr,
			Sub, MachineId);
		const TSharedPtr<FJsonObject> Expect = Case->GetObjectField(TEXT("expect"));
		const FString Name = Case->GetStringField(TEXT("name"));
		TestEqual(*FString::Printf(TEXT("%s: access"), *Name), Got.bWritable ? FString(TEXT("writable")) : FString(TEXT("readonly")),
			Expect->GetStringField(TEXT("access")));
		TestEqual(*FString::Printf(TEXT("%s: reason"), *Name), Got.Reason, Expect->GetStringField(TEXT("reason")));
		++Cases;
	}
	TestTrue(TEXT("the fixture has cases"), Cases >= 20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreSyncSessionCasesTest, "Theatre.Sync.SessionCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreSyncSessionCasesTest::RunTest(const FString&)
{
	using namespace TheatreSyncRules;
	const TSharedPtr<FJsonObject> Doc = TheatreSyncTests::LoadFixture(*this, { TEXT("showsync/tests/fixtures/session/cases.json") });
	if (!Doc.IsValid())
	{
		return false;
	}
	TestEqual(TEXT("fixture session_format = this build's"), static_cast<int32>(Doc->GetNumberField(TEXT("session_format"))), SessionFormatVersion);
	for (const TSharedPtr<FJsonValue>& Value : Doc->GetArrayField(TEXT("cases")))
	{
		const TSharedPtr<FJsonObject> Case = Value->AsObject();
		FString Text, Probe;
		const bool bHasText = TheatreSyncTests::OptionalString(Case, TEXT("session_text"), Text);
		TheatreSyncTests::OptionalString(Case, TEXT("probe"), Probe);
		const bool bMarker = Case->GetBoolField(TEXT("marker_exists"));
		const ESessionState Got = DecideSession(bHasText ? &Text : nullptr,
			[bMarker](const FString&) { return bMarker; },
			[&Probe](int64, uint64) { return Probe == TEXT("alive") ? ELiveness::Alive : Probe == TEXT("dead") ? ELiveness::Dead : ELiveness::Unknown; });
		TestEqual(*Case->GetStringField(TEXT("name")), FString(LexSessionState(Got)), Case->GetObjectField(TEXT("expect"))->GetStringField(TEXT("state")));
	}

	// What Theatre WRITES: the golden record, byte for byte as showsync's canonical JSON (sorted keys, no spaces).
	const FString Golden = TEXT("{\"access\":\"writable\",\"format\":1,\"machine\":\"WS-042\",\"machine_id\":\"4C4C4544-0042-3510-8048-B4C04F4E3732\",")
		TEXT("\"marker\":\"sessions/3b0d5c1e8f2a4b6c9d0e1f2a3b4c5d6e.clean\",\"opened_utc\":\"2026-11-20T10:22:03Z\",\"os_user\":\"jdoe\",\"pid\":4242,")
		TEXT("\"process_start\":\"133760123456789012\",\"reason\":\"held_by_you\",\"session_id\":\"3b0d5c1e8f2a4b6c9d0e1f2a3b4c5d6e\",")
		TEXT("\"sub\":\"7f3e9c2a-5b1d-4e8f-9a6c-0d2b4f6e8a10\",\"theatre_build\":4,\"unit\":\"cor/scene/sc_01\"}");
	FSessionRecord Parsed;
	FString Why;
	TestTrue(TEXT("golden parses"), ParseSession(Golden, Parsed, Why));
	TestTrue(TEXT("process_start survives exactly (past 2^53)"), Parsed.ProcessStart == 133760123456789012ull);
	TestEqual(TEXT("BuildSessionJson = showsync canonical golden"), BuildSessionJson(Parsed), Golden);
	FSessionRecord NoIdentity = Parsed;
	NoIdentity.Sub.Reset();
	NoIdentity.MachineId.Reset();
	NoIdentity.Unit.Reset();
	FSessionRecord Back;
	TestTrue(TEXT("nulls parse"), ParseSession(BuildSessionJson(NoIdentity), Back, Why));
	TestTrue(TEXT("null sub / machine_id / unit written as JSON null"), BuildSessionJson(NoIdentity).Contains(TEXT("\"sub\":null,")));
	TestEqual(TEXT("marker default"), MarkerRelativePath(TEXT("abc")), FString(TEXT("sessions/abc.clean")));

	FMarkerRecord Marker;
	Marker.SessionId = TEXT("abc");
	Marker.ClosedUtc = TEXT("2026-11-20T18:00:00Z");
	Marker.SavePrompt = TEXT("saved");
	FString Accented = TEXT("m");
	Accented.AppendChar(static_cast<TCHAR>(0x00e9));
	Accented += TEXT(".usda");
	Marker.UnsavedLayers = { TEXT("sh010/x.usda"), Accented };
	Marker.bDepsWritten = true;
	TestEqual(TEXT("marker JSON = showsync canonical (ASCII escapes)"), BuildMarkerJson(Marker),
		FString(TEXT("{\"closed_utc\":\"2026-11-20T18:00:00Z\",\"deps_written\":true,\"format\":1,\"save_prompt\":\"saved\",\"session_id\":\"abc\",\"unsaved_layers\":[\"sh010/x.usda\",\"m\\u00e9.usda\"]}")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreSyncRulesTest, "Theatre.Sync.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreSyncRulesTest::RunTest(const FString&)
{
	using namespace TheatreSyncRules;

	// The unit a sequence directory is (theatre_py sync_access.expected_scene_unit).
	TestEqual(TEXT("publish layout"), ExpectedSceneUnit(TEXT("C:/projects/cor/publish/sequences/sc_02")), FString(TEXT("cor/scene/sc_02")));
	TestEqual(TEXT("backslashes, trailing slash, case"), ExpectedSceneUnit(TEXT("C:\\Projects\\cor\\PUBLISH\\Sequences\\sc_02\\")),
		FString(TEXT("cor/scene/sc_02")));
	TestEqual(TEXT("scratch copy: not derivable"), ExpectedSceneUnit(TEXT("C:/scratch/a0/sc_02")), FString());

	const FString Sub = TEXT("7f3e9c2a-5b1d-4e8f-9a6c-0d2b4f6e8a10");
	const FString Mid = TEXT("4C4C4544-0042-3510-8048-B4C04F4E3732");
	const auto Held = [&](const FString& Unit)
	{
		return FString::Printf(TEXT("{\"format\":1,\"unit\":\"%s\",\"state\":\"held\",\"lock_gen\":4,\"holder\":{\"sub\":\"%s\",\"machine_id\":\"%s\",")
			TEXT("\"name\":\"Jane Doe\",\"os_user\":\"jdoe\",\"machine\":\"WS-042\"},\"acquired_utc\":\"2026-11-20T10:22:03Z\",\"broken\":null}"), *Unit, *Sub, *Mid);
	};
	const FString Mine = Held(TEXT("cor/scene/sc_02"));
	TestTrue(TEXT("held by me, right unit"), DecideForSequence(true, &Mine, Sub, Mid, TEXT("cor/scene/sc_02")).bWritable);
	TestTrue(TEXT("unit compare is case-insensitive"), DecideForSequence(true, &Mine, Sub, Mid, TEXT("COR/scene/SC_02")).bWritable);
	const FString Other = Held(TEXT("cor/scene/sc_99"));
	TestEqual(TEXT("a checkout for another unit"), DecideForSequence(true, &Other, Sub, Mid, TEXT("cor/scene/sc_02")).Reason, FString(TEXT("wrong_unit")));
	TestTrue(TEXT("unit not derivable: not checked"), DecideForSequence(true, &Other, Sub, Mid, FString()).bWritable);
	TestEqual(TEXT("unmanaged ignores everything"), DecideForSequence(false, &Other, FString(), FString(), TEXT("cor/scene/sc_02")).Reason,
		FString(TEXT("unmanaged")));

	// What the user reads (same wording as theatre_py sync_access.describe).
	const FCheckoutInfo Info = ReadCheckoutInfo(Mine);
	TestEqual(TEXT("holder name"), Info.HolderName, FString(TEXT("Jane Doe")));
	TestEqual(TEXT("other_user sentence"), Describe(TEXT("other_user"), Info, FString()),
		FString(TEXT("it is checked out by Jane Doe on WS-042 since 2026-11-20 10:22:03 UTC.")));
	TestEqual(TEXT("badge, read-only"), BadgeText(FDecision{false, TEXT("other_user")}, Info),
		FString(TEXT("READ-ONLY - checked out by Jane Doe on WS-042 since 2026-11-20 10:22:03 UTC")));
	TestEqual(TEXT("badge, held"), BadgeText(FDecision{true, TEXT("held_by_you")}, Info), FString(TEXT("Checked out by you since 2026-11-20 10:22:03 UTC")));
	TestEqual(TEXT("no badge for an unmanaged scene"), BadgeText(FDecision{true, TEXT("unmanaged")}, Info), FString());
	const FString Broken = TEXT("{\"format\":1,\"state\":\"broken\",\"broken\":{\"by\":\"Ada Admin\",\"reason\":\"on leave\",\"utc\":\"2026-11-20T11:00:00Z\"}}");
	TestTrue(TEXT("broken names who and why"), Describe(TEXT("lock_broken"), ReadCheckoutInfo(Broken), FString()).Contains(TEXT("Ada Admin (on leave)")));

	// The launcher's -TheatreSessionMarker= argument.
	FString SeqDir, Id;
	TestTrue(TEXT("marker argument parses"), ParseMarkerArgument(TEXT("\"C:/projects/cor/publish/sequences/sc_02/.theatre_sync/sessions/ab12-CD_3.clean\""), SeqDir, Id));
	TestEqual(TEXT("marker -> sequence"), SeqDir, FString(TEXT("C:/projects/cor/publish/sequences/sc_02")));
	TestEqual(TEXT("marker -> session id"), Id, FString(TEXT("ab12-CD_3")));
	TestFalse(TEXT("not under .theatre_sync/sessions"), ParseMarkerArgument(TEXT("C:/x/sessions/abc.clean"), SeqDir, Id));
	TestFalse(TEXT("bad id"), ParseMarkerArgument(TEXT("C:/x/.theatre_sync/sessions/a b.clean"), SeqDir, Id));
	TestFalse(TEXT("not .clean"), ParseMarkerArgument(TEXT("C:/x/.theatre_sync/sessions/abc.json"), SeqDir, Id));
	TestFalse(TEXT("65-char id"), IsValidSessionId(FString::ChrN(65, TEXT('a'))));
	TestTrue(TEXT("SameDir ignores case and slashes"), SameDir(TEXT("C:\\A\\b\\"), TEXT("c:/a/B")));
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
