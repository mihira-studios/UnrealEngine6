// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FTheatreAsset;

/**
 * "Generate It" (doc 135, the contract for the Generate It window): the pure, testable half that lives in the asset
 * library, plus the hook through which the library opens the window.
 *
 * WHY THE SPLIT. The window needs the agent chat request / NDJSON helpers (TheatreAgentChatShared.h, private to
 * TheatreEditor) and an editor viewport, so it lives in TheatreEditor. The library's menu must still open it and ask
 * whether a version is building - but TheatreEditor depends on TheatreAssetLibrary and never the reverse, so the
 * library exposes FTheatreGenerateWindowHooks and TheatreEditor fills them at startup. Everything here is free of HTTP,
 * Slate and USD: the session / row parsers, the NDJSON -> progress-step mapper and the theatre_py calls.
 */

/** A version row's state, session.json `state` (doc 135 section 2). */
enum class ETheatreGenerateState : uint8
{
	Building,
	Ready,
	Failed,
	Stopped,
};

/** One row of `versions` (session.json, plus the two paths generate_session_open adds). */
struct THEATREASSETLIBRARY_API FTheatreGenerateVersion
{
	/** 1-based; folder v{NNN}. */
	int32 Version = 0;
	/** The user's direction for this version ("" = built from the description only). */
	FString Direction;
	ETheatreGenerateState State = ETheatreGenerateState::Building;
	/** UTC ISO text, shown as is. */
	FString Created;
	/** `bounds_cm` [w, d, h] in UE cm, UE basis; only meaningful when bHasBounds (the row's value is null otherwise). */
	bool bHasBounds = false;
	FVector BoundsCm = FVector::ZeroVector;
	/** Absolute path of v{NNN}/draft.usda. Empty in generate_version_finish's row when the handler omits it. */
	FString DraftLayer;
	/** `preview_layer` (abs path | null). Parsed and kept; the window does not use it (it previews DraftLayer). */
	FString PreviewLayer;
};

/** `asset` of generate_session_open. */
struct THEATREASSETLIBRARY_API FTheatreGenerateAssetInfo
{
	FString Name;
	FString Code;
	FString Type;
	FString Category;
	FString Description;
	/** "dsql" | "mongo" | "none". */
	FString DescriptionSource;
};

/** generate_session_open's whole reply. */
struct THEATREASSETLIBRARY_API FTheatreGenerateSession
{
	FTheatreGenerateAssetInfo Asset;
	/** The `asset` object exactly as received: the chat request's context.asset forwards it verbatim (doc 135 s4). */
	TSharedPtr<FJsonObject> AssetJson;
	bool bAllowed = false;
	FString Refusal;
	/** Sorted newest first (highest version number first). */
	TArray<FTheatreGenerateVersion> Versions;
	FString WorkDir;
	FString PublishDirLocal;
	FString PublishDirSite;

	const FTheatreGenerateVersion* FindVersion(int32 Version) const;
	/** Highest version number + 1 (1 when there are none). */
	int32 NextVersionNumber() const;
	/** The version the window shows by default: the newest `ready` one, else the newest of any state, else 0. */
	int32 DefaultShownVersion() const;
};

namespace TheatreGenerateJson
{
	/** "building|ready|failed|stopped" -> state. False for anything else. */
	THEATREASSETLIBRARY_API bool ParseState(const FString& Text, ETheatreGenerateState& OutState);
	THEATREASSETLIBRARY_API FString StateToString(ETheatreGenerateState State);

	/**
	 * One version row. Required: `version` (integer >= 1) and `state` (a known value). `direction`, `created`,
	 * `draft_layer`, `preview_layer` are optional strings; `bounds_cm` is null / absent or an array of three numbers.
	 * A malformed field fails the row with a message naming it - never a silent default.
	 */
	THEATREASSETLIBRARY_API bool ParseVersionRow(const TSharedPtr<FJsonObject>& Row, FTheatreGenerateVersion& Out, FString& OutError);

	/** A version row as a JSON text (generate_version_finish's return). */
	THEATREASSETLIBRARY_API bool ParseVersionRowText(const FString& Json, FTheatreGenerateVersion& Out, FString& OutError);

	/** generate_session_open's reply. Required: `asset` (object) and `allowed` (bool); `versions` may be absent (none). */
	THEATREASSETLIBRARY_API bool ParseSession(const FString& Json, FTheatreGenerateSession& Out, FString& OutError);

	/** generate_version_begin's reply: `version` (>= 1) and a non-empty `draft_layer`. */
	THEATREASSETLIBRARY_API bool ParseBegin(const FString& Json, int32& OutVersion, FString& OutDraftLayer, FString& OutError);

	/** generate_approve's reply: `local_interface` and `site_interface`, both non-empty. */
	THEATREASSETLIBRARY_API bool ParseApprove(const FString& Json, FString& OutLocalInterface, FString& OutSiteInterface, FString& OutError);

	/** generate_discard_all's reply: `removed`, an array of version numbers. */
	THEATREASSETLIBRARY_API bool ParseDiscard(const FString& Json, TArray<int32>& OutRemoved, FString& OutError);

	/** The chat request's conversation id, doc 135 s4: `generate:<proj>:<type>/<category>/<code>`. */
	THEATREASSETLIBRARY_API FString MakeConversationId(const FString& Proj, const FString& Type, const FString& Category, const FString& Code);
}

/** One line of the window's "Agent progress" list. */
struct THEATREASSETLIBRARY_API FTheatreGenerateStep
{
	enum class EKind : uint8 { Tool, Text };

	EKind Kind = EKind::Tool;
	/** Tool steps: the humanized tool name. Text steps: the agent's text so far (grows with streamed deltas). */
	FString Text;
	/** Consecutive calls of the same tool fold into one step; shown as "(x3)". */
	int32 Count = 1;
	bool bDone = false;
	/** A tool_result for this step said is_error. */
	bool bError = false;

	/** The text the list shows: tool label (+ count) or the text's first line, cut at MaxChars. */
	FString DisplayLabel(int32 MaxChars = 140) const;
};

/**
 * NDJSON events (the agent host's stream: assistant_text, tool_call, tool_result, delegate, heartbeat, error, final)
 * -> the progress steps and the version's outcome. Pure: no HTTP, no Slate, so the mapping is unit-tested.
 *
 * Doc 135 s4: `final` with status ok -> Ready; `error` -> Failed. Decisions the contract leaves open (recorded in the
 * window's report):
 *  - The FIRST terminal line decides; anything after it is ignored (a host that keeps talking after `error` does not
 *    flip the version back to ready).
 *  - `final` with any other status (e.g. clarification_needed: this window has no question-and-answer UI) -> Failed,
 *    the reason carrying the agent's text and questions so the user can put the answer into the next direction.
 *  - A stream that ends with no terminal line -> Failed via MarkInterrupted (the caller says why).
 */
class THEATREASSETLIBRARY_API FTheatreGenerateStreamMapper
{
public:
	/** Answered = the agent answered a question and built nothing (host final status "answered"; doc 140 s5). */
	enum class EOutcome : uint8 { Running, Ready, Failed, Answered };

	/** Apply one event. Returns true when the steps or the outcome changed (the window repaints). */
	bool HandleEvent(const TSharedPtr<FJsonObject>& Event);

	/** The stream ended (or failed) without a terminal line. No-op once an outcome is set. */
	void MarkInterrupted(const FString& Reason);

	EOutcome GetOutcome() const { return Outcome; }
	bool IsRunning() const { return Outcome == EOutcome::Running; }
	/** Why the version failed (Failed only). */
	const FString& GetFailureReason() const { return FailureReason; }
	/** The `final` line's text (Ready or Failed-by-final). */
	const FString& GetFinalText() const { return FinalText; }
	/** The agent finished with status "partial": the host only allows it on a measured, non-empty draft, so the
	 *  version is Ready, and the agent's own caveat (FinalText) is shown with it. */
	bool WasPartial() const { return bPartial; }
	const TArray<FTheatreGenerateStep>& GetSteps() const { return Steps; }

	/** "primlib.add_assembly_part" -> "Add assembly part". */
	static FString HumanizeToolName(const FString& ToolName);

private:
	void CloseOpenStep();
	void Finish(EOutcome InOutcome, const FString& Reason);

	TArray<FTheatreGenerateStep> Steps;
	EOutcome Outcome = EOutcome::Running;
	FString FailureReason;
	FString FinalText;
	bool bPartial = false;
	/** The last event was assistant_text: the next text delta grows the same step. */
	bool bTextOpen = false;
};

/** What the asset library's menu needs to know from generate_session_open. */
struct THEATREASSETLIBRARY_API FTheatreGenerateGate
{
	bool bAllowed = false;
	/** Refusal text from theatre_py, or why the question could not be asked (shown as the menu entry's tooltip). */
	FString Reason;
};

/** Filled by TheatreEditor (the window's module) at startup and reset at shutdown. Unset = the window is unavailable. */
struct THEATREASSETLIBRARY_API FTheatreGenerateWindowHooks
{
	/** Open the window for an asset, or bring its existing window forward. */
	TFunction<void(const FTheatreAsset& Asset)> OpenWindow;
	/** True while a window for this key (TheatreAssetGenerate::MakeKey) has a version building. */
	TFunction<bool(const FString& Key)> IsBuilding;

	static FTheatreGenerateWindowHooks& Get();
};

namespace TheatreAssetGenerate
{
	/** "type|category|code" - the one key for "this asset" across the library and the window registry. */
	THEATREASSETLIBRARY_API FString MakeKey(const FString& Type, const FString& Category, const FString& Code);
	THEATREASSETLIBRARY_API FString MakeKey(const FTheatreAsset& Asset);

	/**
	 * The four kwargs every generate_* handler takes (doc 135 s3): asset_type, category, asset_code (the listing's
	 * DisplayName) and proj_root (UTheatreStageSettings::RootPath via UTheatreStatics::ResolveBlockoutRootPath).
	 * False with OutError when the Root Path setting is empty: the handlers would otherwise get "" and the work area
	 * would land relative to the editor's working directory.
	 */
	THEATREASSETLIBRARY_API bool MakeKwargs(const FString& AssetType, const FString& Category, const FString& AssetCode,
		TSharedPtr<FJsonObject>& OutKwargs, FString& OutError);

	/** One theatre_py call that returns a JSON string. Game thread. OutError = the Python exception text. */
	THEATREASSETLIBRARY_API bool CallHandler(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson, FString& OutError);

	/**
	 * May the menu offer "Generate It" for this asset? Asks generate_session_open (C++ keeps no list of its own, doc
	 * 135 s1) once per asset per editor session and remembers the answer: the type rule cannot change under a running
	 * editor, and the call also reads the catalog description from the warehouse, which must not run on every
	 * right-click. A failed call is NOT remembered (it is retried on the next menu).
	 */
	THEATREASSETLIBRARY_API FTheatreGenerateGate QueryGate(const FTheatreAsset& Asset);
}
