// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "TheatreAgentChatShared.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * PURE tests for what the agent chat puts on the wire about the user (doc 139 section 10, slice P2): the bearer header value
 * and the identifiers. No Python, no HTTP, no token: the strings below are made-up JWT-shaped literals.
 *
 * Run: -ExecCmds="Automation RunTests Theatre.AgentChat; Quit"
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreAgentChatBearerHeaderTest, "Theatre.AgentChat.BearerHeader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreAgentChatBearerHeaderTest::RunTest(const FString& Parameters)
{
	const FString Jwt = TEXT("eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiJ1LTEifQ.c2ln-_bmF0dXJl");

	TestTrue(TEXT("a three-segment base64url token is accepted"), TheatreAgentChatShared::IsWellFormedBearerToken(Jwt));
	TestEqual(TEXT("the header value is 'Bearer ' and the token"), TheatreAgentChatShared::MakeAuthorizationHeaderValue(Jwt),
		FString(TEXT("Bearer ")) + Jwt);

	TestFalse(TEXT("empty: no header"), TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("")));
	TestTrue(TEXT("empty gives an empty value, so no header is set"), TheatreAgentChatShared::MakeAuthorizationHeaderValue(TEXT("")).IsEmpty());
	TestFalse(TEXT("two segments"), TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("aaa.bbb")));
	TestFalse(TEXT("four segments"), TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("aaa.bbb.ccc.ddd")));
	TestFalse(TEXT("a space cannot ride in a header value"), TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("aaa.bbb.cc c")));
	TestFalse(TEXT("a line break cannot start a second header"),
		TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("aaa.bbb.ccc\r\nX-Evil: 1")));
	TestFalse(TEXT("a Python error text is not a token"),
		TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("Traceback (most recent call last): AuthError")));
	TestFalse(TEXT("a quoted repr is not a token"), TheatreAgentChatShared::IsWellFormedBearerToken(TEXT("'aaa.bbb.ccc'")));
	TestFalse(TEXT("over the length cap"),
		TheatreAgentChatShared::IsWellFormedBearerToken(FString::ChrN(9000, TEXT('a')) + TEXT(".b.c")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreAgentChatIdentifiersTest, "Theatre.AgentChat.Identifiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreAgentChatIdentifiersTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("a lower-case uuid"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("0b6f0c1e-2d3a-4c5b-9e8f-1a2b3c4d5e6f")));
	TestTrue(TEXT("an upper-case uuid"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("0B6F0C1E-2D3A-4C5B-9E8F-1A2B3C4D5E6F")));
	TestFalse(TEXT("empty: not sent"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("")));
	TestFalse(TEXT("a project code is not an id"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("cor")));
	TestFalse(TEXT("dashes in the wrong places"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("0b6f0c1e2d3a-4c5b-9e8f-1a2b3c4d5e6f-00")));
	TestFalse(TEXT("a non-hex character"), TheatreAgentChatShared::IsWellFormedUuid(TEXT("0b6f0c1e-2d3a-4c5b-9e8f-1a2b3c4d5e6g")));

	const FString Reason = TheatreAgentChatShared::ShortReason(FString::ChrN(300, TEXT('x')) + TEXT("\nsecond line"));
	TestTrue(TEXT("the log reason is cut"), Reason.Len() <= 160);
	TestFalse(TEXT("the log reason is one line"), Reason.Contains(TEXT("\n")) || Reason.Contains(TEXT("\r")));
	TestEqual(TEXT("line breaks become spaces"), TheatreAgentChatShared::ShortReason(TEXT("a\r\nb")), FString(TEXT("a  b")));
	return true;
}

/**
 * PURE: what theatre_py's non-blocking token answers (`assetlib.get_chat_token_begin` / `_poll`) mean to a waiting send
 * (2026-11-30, the token fetch moved off the game thread). No Python, no HTTP; a made-up JWT-shaped literal.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreAgentChatTokenAnswerTest, "Theatre.AgentChat.TokenAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreAgentChatTokenAnswerTest::RunTest(const FString& Parameters)
{
	using namespace TheatreAgentChatShared;
	const FString Jwt = TEXT("eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiJ1LTEifQ.c2ln-_bmF0dXJl");

	const FChatTokenAnswer Ready = ParseChatTokenAnswer(FString::Printf(TEXT("{\"state\": \"ready\", \"token\": \"%s\"}"), *Jwt));
	TestTrue(TEXT("begin's cached answer is ready"), Ready.State == EChatTokenState::Ready);
	TestEqual(TEXT("ready carries the token"), Ready.Token, Jwt);

	const FChatTokenAnswer Done = ParseChatTokenAnswer(FString::Printf(
		TEXT("{\"state\": \"done\", \"token\": \" %s \", \"error\": null, \"seconds\": 1.2}"), *Jwt));
	TestTrue(TEXT("poll's done is ready"), Done.State == EChatTokenState::Ready);
	TestEqual(TEXT("the token is trimmed"), Done.Token, Jwt);

	TestTrue(TEXT("running = keep polling"),
		ParseChatTokenAnswer(TEXT("{\"state\": \"running\"}")).State == EChatTokenState::Pending);
	TestTrue(TEXT("idle = ask begin again"),
		ParseChatTokenAnswer(TEXT("{\"state\": \"idle\", \"token\": null, \"error\": null, \"seconds\": 0}")).State == EChatTokenState::Idle);

	const FChatTokenAnswer Error = ParseChatTokenAnswer(TEXT("{\"state\": \"error\", \"token\": null, \"error\": \"no launcher sign-in found.\"}"));
	TestTrue(TEXT("error fails"), Error.State == EChatTokenState::Failed);
	TestEqual(TEXT("error keeps the cause"), Error.Error, FString(TEXT("no launcher sign-in found.")));
	TestEqual(TEXT("an error with no text still says something"),
		ParseChatTokenAnswer(TEXT("{\"state\": \"error\"}")).Error, FString(TEXT("sign-in failed")));

	// A malformed token must never reach a header, and a failure must never quote the answer (it may hold a token).
	const FChatTokenAnswer Bad = ParseChatTokenAnswer(TEXT("{\"state\": \"done\", \"token\": \"aaa.bbb.ccc\\r\\nX-Evil: 1\"}"));
	TestTrue(TEXT("a token that could split a header fails"), Bad.State == EChatTokenState::Failed && Bad.Token.IsEmpty());
	const FChatTokenAnswer NoToken = ParseChatTokenAnswer(TEXT("{\"state\": \"ready\"}"));
	TestTrue(TEXT("ready with no token fails"), NoToken.State == EChatTokenState::Failed);
	const FChatTokenAnswer Unknown = ParseChatTokenAnswer(FString::Printf(TEXT("{\"state\": \"weird\", \"token\": \"%s\"}"), *Jwt));
	TestTrue(TEXT("an unknown state fails"), Unknown.State == EChatTokenState::Failed);
	TestFalse(TEXT("the failure does not quote the token"), Unknown.Error.Contains(Jwt));
	const FChatTokenAnswer Garbage = ParseChatTokenAnswer(FString::Printf(TEXT("not json %s"), *Jwt));
	TestTrue(TEXT("unreadable fails"), Garbage.State == EChatTokenState::Failed);
	TestFalse(TEXT("an unreadable answer is not quoted"), Garbage.Error.Contains(Jwt));

	const FString Line = FormatChatTokenFailure(TEXT("Cognito unreachable (ConnectTimeout)."));
	TestTrue(TEXT("the panel line says it was sent without a token, and why"),
		Line.StartsWith(TEXT("No sign-in token")) && Line.Contains(TEXT("sent without it")) && Line.Contains(TEXT("Cognito unreachable")));

	// The send decision (2026-11-30): a failure or the cap SENDS without the header; only a ready token is attached.
	FString Reason;
	FChatTokenAnswer Pending;
	Pending.State = EChatTokenState::Pending;
	TestTrue(TEXT("pending inside the cap keeps waiting"), DecideChatSendStep(Pending, 1.0, Reason) == EChatSendStep::KeepWaiting);
	TestTrue(TEXT("pending at the cap exactly keeps waiting"),
		DecideChatSendStep(Pending, ChatTokenWaitCapSeconds, Reason) == EChatSendStep::KeepWaiting);
	Reason.Empty();
	TestTrue(TEXT("pending past the cap sends without a token"),
		DecideChatSendStep(Pending, ChatTokenWaitCapSeconds + 0.1, Reason) == EChatSendStep::SendWithoutToken);
	TestTrue(TEXT("the give-up has a reason"), !Reason.IsEmpty());
	FChatTokenAnswer Idle;
	Idle.State = EChatTokenState::Idle;
	TestTrue(TEXT("idle past the cap sends without a token"),
		DecideChatSendStep(Idle, ChatTokenWaitCapSeconds + 1.0, Reason) == EChatSendStep::SendWithoutToken);
	FChatTokenAnswer Failed;
	Failed.Error = TEXT("no launcher sign-in found.");
	Reason.Empty();
	TestTrue(TEXT("a failure sends without a token at once"), DecideChatSendStep(Failed, 0.0, Reason) == EChatSendStep::SendWithoutToken);
	TestEqual(TEXT("the failure's reason is passed on"), Reason, Failed.Error);
	FChatTokenAnswer ReadyAnswer;
	ReadyAnswer.State = EChatTokenState::Ready;
	ReadyAnswer.Token = Jwt;
	TestTrue(TEXT("a ready token is attached"), DecideChatSendStep(ReadyAnswer, 0.0, Reason) == EChatSendStep::SendWithToken);
	TestTrue(TEXT("a ready token wins even past the cap"),
		DecideChatSendStep(ReadyAnswer, ChatTokenWaitCapSeconds + 5.0, Reason) == EChatSendStep::SendWithToken);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
