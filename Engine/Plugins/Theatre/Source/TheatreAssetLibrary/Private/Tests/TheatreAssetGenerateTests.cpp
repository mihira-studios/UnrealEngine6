// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAssetGenerate.h"

#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * The pure half of the Generate It window (doc 135): the theatre_py reply parsers and the NDJSON -> progress mapper.
 * No Python, no HTTP, no USD: every input is a literal in the shape the contract writes down.
 */
namespace TheatreAssetGenerateTestsImpl
{
	TSharedPtr<FJsonObject> Event(const FString& Json)
	{
		TSharedPtr<FJsonObject> Obj;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(Reader, Obj);
		return Obj;
	}

	const TCHAR* SessionJson = TEXT(R"JSON({
		"asset": {"name": "Basin", "code": "Basin", "type": "props", "category": "background",
		          "description": "A chipped enamel basin.", "description_source": "dsql"},
		"allowed": true,
		"refusal": null,
		"versions": [
			{"version": 1, "direction": "", "state": "ready", "created": "2026-11-26T10:00:00Z", "bounds_cm": [62, 46.5, 84],
			 "draft_layer": "C:/p/hem/work/generate/props/background/Basin/v001/draft.usda", "preview_layer": null},
			{"version": 3, "direction": "add a pedestal", "state": "failed", "created": "2026-11-26T11:00:00Z", "bounds_cm": null,
			 "draft_layer": "C:/p/hem/work/generate/props/background/Basin/v003/draft.usda", "preview_layer": null},
			{"version": 2, "direction": "narrower", "state": "ready", "created": "2026-11-26T10:30:00Z", "bounds_cm": [50, 40, 84],
			 "draft_layer": "C:/p/hem/work/generate/props/background/Basin/v002/draft.usda", "preview_layer": "C:/x.usda"}
		],
		"work_dir": "C:/p/hem/work/generate/props/background/Basin",
		"publish_dir_local": "C:/p/hem/publish/props/background/Basin",
		"publish_dir_site": "T:/hem/publish/props/background/Basin"
	})JSON");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateParseSessionTest, "Theatre.AssetLibrary.Generate.ParseSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateParseSessionTest::RunTest(const FString&)
{
	using namespace TheatreAssetGenerateTestsImpl;

	FTheatreGenerateSession Session;
	FString Error;
	if (!TestTrue(TEXT("parses"), TheatreGenerateJson::ParseSession(SessionJson, Session, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("asset name"), Session.Asset.Name, FString(TEXT("Basin")));
	TestEqual(TEXT("asset type"), Session.Asset.Type, FString(TEXT("props")));
	TestEqual(TEXT("description source"), Session.Asset.DescriptionSource, FString(TEXT("dsql")));
	TestTrue(TEXT("raw asset object kept for the chat context"), Session.AssetJson.IsValid() && Session.AssetJson->HasField(TEXT("description")));
	TestTrue(TEXT("allowed"), Session.bAllowed);
	TestTrue(TEXT("null refusal reads empty"), Session.Refusal.IsEmpty());
	TestEqual(TEXT("publish site"), Session.PublishDirSite, FString(TEXT("T:/hem/publish/props/background/Basin")));

	if (!TestEqual(TEXT("three versions"), Session.Versions.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("newest first"), Session.Versions[0].Version, 3);
	TestEqual(TEXT("then v2"), Session.Versions[1].Version, 2);
	TestEqual(TEXT("then v1"), Session.Versions[2].Version, 1);
	TestFalse(TEXT("null bounds"), Session.Versions[0].bHasBounds);
	TestTrue(TEXT("v1 bounds"), Session.Versions[2].bHasBounds);
	TestEqual(TEXT("v1 depth keeps its fraction"), Session.Versions[2].BoundsCm.Y, 46.5);
	TestEqual(TEXT("v3 failed"), Session.Versions[0].State, ETheatreGenerateState::Failed);
	TestEqual(TEXT("preview_layer kept"), Session.Versions[1].PreviewLayer, FString(TEXT("C:/x.usda")));

	TestEqual(TEXT("next version"), Session.NextVersionNumber(), 4);
	TestEqual(TEXT("shown by default = newest READY"), Session.DefaultShownVersion(), 2);
	TestNotNull(TEXT("find v1"), Session.FindVersion(1));
	TestNull(TEXT("no v9"), Session.FindVersion(9));

	FTheatreGenerateSession Empty;
	TestEqual(TEXT("first version is v1"), Empty.NextVersionNumber(), 1);
	TestEqual(TEXT("nothing to show"), Empty.DefaultShownVersion(), 0);

	// A refused asset (doc 135 s1): allowed false, refusal text, no versions field at all.
	FTheatreGenerateSession Refused;
	TestTrue(TEXT("refused parses"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {"name": "Deckard", "code": "Deckard", "type": "characters", "category": "hero"}, "allowed": false,
			"refusal": "Characters and creatures are not generated here yet."})"), Refused, Error));
	TestFalse(TEXT("refused"), Refused.bAllowed);
	TestEqual(TEXT("refusal text"), Refused.Refusal, FString(TEXT("Characters and creatures are not generated here yet.")));
	TestEqual(TEXT("no versions"), Refused.Versions.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateParseSessionRejectsTest, "Theatre.AssetLibrary.Generate.ParseSessionRejects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateParseSessionRejectsTest::RunTest(const FString&)
{
	FTheatreGenerateSession Session;
	FString Error;

	TestFalse(TEXT("not JSON"), TheatreGenerateJson::ParseSession(TEXT("Traceback ..."), Session, Error));
	TestFalse(TEXT("no asset"), TheatreGenerateJson::ParseSession(TEXT(R"({"allowed": true})"), Session, Error));
	TestFalse(TEXT("no allowed"), TheatreGenerateJson::ParseSession(TEXT(R"({"asset": {}})"), Session, Error));
	TestTrue(TEXT("error names the field"), Error.Contains(TEXT("allowed")));
	TestFalse(TEXT("unknown state"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {}, "allowed": true, "versions": [{"version": 1, "state": "done"}]})"), Session, Error));
	TestTrue(TEXT("error names the state"), Error.Contains(TEXT("done")));
	TestFalse(TEXT("fractional version"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {}, "allowed": true, "versions": [{"version": 1.5, "state": "ready"}]})"), Session, Error));
	TestFalse(TEXT("version 0"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {}, "allowed": true, "versions": [{"version": 0, "state": "ready"}]})"), Session, Error));
	TestFalse(TEXT("two-number bounds"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {}, "allowed": true, "versions": [{"version": 1, "state": "ready", "bounds_cm": [1, 2]}]})"), Session, Error));
	TestFalse(TEXT("string in bounds"), TheatreGenerateJson::ParseSession(
		TEXT(R"({"asset": {}, "allowed": true, "versions": [{"version": 1, "state": "ready", "bounds_cm": [1, "2", 3]}]})"), Session, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateParseRepliesTest, "Theatre.AssetLibrary.Generate.ParseHandlerReplies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateParseRepliesTest::RunTest(const FString&)
{
	FString Error;

	int32 Version = 0;
	FString Draft;
	TestTrue(TEXT("begin"), TheatreGenerateJson::ParseBegin(TEXT(R"({"version": 4, "draft_layer": "C:/w/v004/draft.usda"})"), Version, Draft, Error));
	TestEqual(TEXT("begin version"), Version, 4);
	TestEqual(TEXT("begin draft"), Draft, FString(TEXT("C:/w/v004/draft.usda")));
	TestFalse(TEXT("begin without draft"), TheatreGenerateJson::ParseBegin(TEXT(R"({"version": 4})"), Version, Draft, Error));

	FTheatreGenerateVersion Row;
	TestTrue(TEXT("finish row"), TheatreGenerateJson::ParseVersionRowText(
		TEXT(R"({"version": 4, "direction": "d", "state": "ready", "created": "c", "bounds_cm": [1, 2, 3]})"), Row, Error));
	TestEqual(TEXT("finish state"), Row.State, ETheatreGenerateState::Ready);
	TestEqual(TEXT("finish bounds"), Row.BoundsCm, FVector(1, 2, 3));
	TestTrue(TEXT("finish row without draft_layer is fine"), Row.DraftLayer.IsEmpty());

	FString Local, Site;
	TestTrue(TEXT("approve"), TheatreGenerateJson::ParseApprove(
		TEXT(R"({"local_interface": "C:/p/hem/publish/props/background/Basin/Basin.usda", "site_interface": "T:/hem/publish/props/background/Basin/Basin.usda"})"),
		Local, Site, Error));
	TestTrue(TEXT("approve site"), Site.StartsWith(TEXT("T:")));
	TestFalse(TEXT("approve missing site"), TheatreGenerateJson::ParseApprove(TEXT(R"({"local_interface": "x"})"), Local, Site, Error));

	TArray<int32> Removed;
	TestTrue(TEXT("discard"), TheatreGenerateJson::ParseDiscard(TEXT(R"({"removed": [1, 2, 3]})"), Removed, Error));
	TestEqual(TEXT("discard count"), Removed.Num(), 3);
	TestTrue(TEXT("discard nothing"), TheatreGenerateJson::ParseDiscard(TEXT(R"({"removed": []})"), Removed, Error));
	TestFalse(TEXT("discard without removed"), TheatreGenerateJson::ParseDiscard(TEXT(R"({})"), Removed, Error));

	TestEqual(TEXT("conversation id (doc 135 s4)"), TheatreGenerateJson::MakeConversationId(TEXT("hem"), TEXT("props"), TEXT("background"), TEXT("Basin")),
		FString(TEXT("generate:hem:props/background/Basin")));
	TestEqual(TEXT("asset key"), TheatreAssetGenerate::MakeKey(TEXT("props"), TEXT("background"), TEXT("Basin")), FString(TEXT("props|background|Basin")));
	TestEqual(TEXT("state round trip"), TheatreGenerateJson::StateToString(ETheatreGenerateState::Stopped), FString(TEXT("stopped")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateStreamStepsTest, "Theatre.AssetLibrary.Generate.StreamSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateStreamStepsTest::RunTest(const FString&)
{
	using namespace TheatreAssetGenerateTestsImpl;

	TestEqual(TEXT("humanize namespaced"), FTheatreGenerateStreamMapper::HumanizeToolName(TEXT("primlib.add_assembly_part")), FString(TEXT("Add assembly part")));
	TestEqual(TEXT("humanize bare"), FTheatreGenerateStreamMapper::HumanizeToolName(TEXT("get_bounds")), FString(TEXT("Get bounds")));
	TestEqual(TEXT("humanize empty"), FTheatreGenerateStreamMapper::HumanizeToolName(TEXT("")), FString(TEXT("Working")));

	FTheatreGenerateStreamMapper Mapper;
	TestTrue(TEXT("text step"), Mapper.HandleEvent(Event(TEXT(R"({"type": "assistant_text", "agent": "set-design", "text": "Reading the "})"))));
	TestTrue(TEXT("delta grows it"), Mapper.HandleEvent(Event(TEXT(R"({"type": "assistant_text", "text": "description."})"))));
	TestEqual(TEXT("one text step"), Mapper.GetSteps().Num(), 1);
	TestEqual(TEXT("deltas joined"), Mapper.GetSteps()[0].Text, FString(TEXT("Reading the description.")));

	TestFalse(TEXT("heartbeat is not a step"), Mapper.HandleEvent(Event(TEXT(R"({"type": "heartbeat"})"))));
	TestFalse(TEXT("delegate is not a step"), Mapper.HandleEvent(Event(TEXT(R"({"type": "delegate", "parent": "Jeeves", "child": "set-design", "task": "t"})"))));

	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "agent": "set-design", "name": "create_assembly_draft", "input": {}})")));
	TestTrue(TEXT("text step closed by the tool call"), Mapper.GetSteps()[0].bDone);
	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_result", "name": "create_assembly_draft", "result": "ok", "is_error": false})")));
	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "name": "primlib.add_assembly_part"})")));
	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "name": "primlib.add_assembly_part"})")));
	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "name": "primlib.add_assembly_part"})")));
	if (!TestEqual(TEXT("repeats fold"), Mapper.GetSteps().Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("fold count"), Mapper.GetSteps()[2].Count, 3);
	TestEqual(TEXT("fold label"), Mapper.GetSteps()[2].DisplayLabel(), FString(TEXT("Add assembly part (x3)")));
	TestFalse(TEXT("current step still running"), Mapper.GetSteps()[2].bDone);

	TestTrue(TEXT("tool error marks the step"), Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_result", "name": "add_assembly_part", "result": "bad", "is_error": true})"))));
	TestTrue(TEXT("step flagged"), Mapper.GetSteps()[2].bError);
	Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "name": "primlib.add_assembly_part"})")));
	TestEqual(TEXT("a retry after an error is its own step"), Mapper.GetSteps().Num(), 4);

	Mapper.HandleEvent(Event(TEXT(R"({"type": "assistant_text", "text": "Done.\nAll parts placed, no overlaps."})")));
	TestEqual(TEXT("text label is the first line"), Mapper.GetSteps().Last().DisplayLabel(), FString(TEXT("Done.")));

	TestTrue(TEXT("final ok"), Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "ok", "text": "Built v4."})"))));
	TestEqual(TEXT("ready"), Mapper.GetOutcome(), FTheatreGenerateStreamMapper::EOutcome::Ready);
	TestEqual(TEXT("final text"), Mapper.GetFinalText(), FString(TEXT("Built v4.")));
	bool bAllDone = true;
	for (const FTheatreGenerateStep& Step : Mapper.GetSteps())
	{
		bAllDone &= Step.bDone;
	}
	TestTrue(TEXT("every step ticked on ready"), bAllDone);

	FTheatreGenerateStep Long;
	Long.Kind = FTheatreGenerateStep::EKind::Text;
	Long.Text = FString::ChrN(300, TEXT('a'));
	TestEqual(TEXT("long label cut"), Long.DisplayLabel(140).Len(), 140);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateStreamTerminalsTest, "Theatre.AssetLibrary.Generate.StreamTerminals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateStreamTerminalsTest::RunTest(const FString&)
{
	using namespace TheatreAssetGenerateTestsImpl;
	using EOutcome = FTheatreGenerateStreamMapper::EOutcome;

	{
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "tool_call", "name": "x"})")));
		TestTrue(TEXT("error is terminal"), Mapper.HandleEvent(Event(TEXT(R"({"type": "error", "text": "model overloaded"})"))));
		TestEqual(TEXT("failed"), Mapper.GetOutcome(), EOutcome::Failed);
		TestEqual(TEXT("reason is the host's text"), Mapper.GetFailureReason(), FString(TEXT("model overloaded")));
		TestFalse(TEXT("first terminal wins: a later final ok is ignored"), Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "ok"})"))));
		TestEqual(TEXT("still failed"), Mapper.GetOutcome(), EOutcome::Failed);
		Mapper.MarkInterrupted(TEXT("connection closed"));
		TestEqual(TEXT("interrupt after a terminal changes nothing"), Mapper.GetFailureReason(), FString(TEXT("model overloaded")));
	}
	{
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "error"})")));
		TestEqual(TEXT("error with no text still says something"), Mapper.GetFailureReason(), FString(TEXT("The agent host reported an error.")));
	}
	{
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "clarification_needed", "text": "How wide?",
			"clarification": {"questions": [{"id": "q1", "question": "Wall-mounted or on a stand?", "options": []}]}})")));
		TestEqual(TEXT("clarification fails the version"), Mapper.GetOutcome(), EOutcome::Failed);
		TestTrue(TEXT("reason carries the text"), Mapper.GetFailureReason().Contains(TEXT("How wide?")));
		TestTrue(TEXT("reason carries the question"), Mapper.GetFailureReason().Contains(TEXT("Wall-mounted or on a stand?")));
	}
	{
		// The agent host's real wire value for a finished build (AgentStatus.SUCCESS); "ok" alone used to be accepted,
		// so every real build read as failed (found 2026-12-01).
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "success", "text": "Built v1."})")));
		TestEqual(TEXT("success is ready"), Mapper.GetOutcome(), EOutcome::Ready);
	}
	{
		// A partial report is only allowed on a measured, non-empty draft: ready, with the caveat kept (hem sc14).
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "partial", "text": "Built as a photo stack; size unsure."})")));
		TestEqual(TEXT("partial is ready"), Mapper.GetOutcome(), EOutcome::Ready);
		TestTrue(TEXT("marked partial"), Mapper.WasPartial());
		TestEqual(TEXT("caveat kept"), Mapper.GetFinalText(), FString(TEXT("Built as a photo stack; size unsure.")));
	}
	{
		// Doc 140 s5: a question-only turn. Never ready, never failed; the answer is the final text.
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "answered", "text": "It is Ron's study desk."})")));
		TestEqual(TEXT("answered"), Mapper.GetOutcome(), EOutcome::Answered);
		TestTrue(TEXT("no failure reason"), Mapper.GetFailureReason().IsEmpty());
		TestEqual(TEXT("the answer is kept"), Mapper.GetFinalText(), FString(TEXT("It is Ron's study desk.")));
	}
	{
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "final", "status": "proposed"})")));
		TestEqual(TEXT("any other status fails"), Mapper.GetOutcome(), EOutcome::Failed);
		TestTrue(TEXT("names the status"), Mapper.GetFailureReason().Contains(TEXT("proposed")));
	}
	{
		FTheatreGenerateStreamMapper Mapper;
		Mapper.HandleEvent(Event(TEXT(R"({"type": "assistant_text", "text": "Working"})")));
		Mapper.MarkInterrupted(TEXT("HTTP 502"));
		TestEqual(TEXT("a stream with no terminal line fails"), Mapper.GetOutcome(), EOutcome::Failed);
		TestEqual(TEXT("with the caller's reason"), Mapper.GetFailureReason(), FString(TEXT("HTTP 502")));
	}
	{
		FTheatreGenerateStreamMapper Mapper;
		TestFalse(TEXT("null event"), Mapper.HandleEvent(nullptr));
		TestTrue(TEXT("still running"), Mapper.IsRunning());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
