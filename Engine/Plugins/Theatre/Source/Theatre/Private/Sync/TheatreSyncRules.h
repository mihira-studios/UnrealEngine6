// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

/**
 * Show sync, Theatre side (slice D1, plugin doc 115 row D1; doc 111 sections 9.5, 12, 13 and "Store format version").
 * PURE rules: strings in, decisions out, no files, no USD, no editor. TheatreSync.cpp does the I/O.
 *
 * Every rule here has a Python twin and a shared fixture, so the two languages cannot drift silently:
 *   Decide          = showsync worktree/checkout.py decide()  = theatre_py utils/sync_lock.decide
 *                     fixture showsync tests/fixtures/checkout/cases.json (test Theatre.Sync.CheckoutCases)
 *   ParseSession /  = showsync worktree/session.py parse_session / decide_session
 *   DecideSession     fixture showsync tests/fixtures/session/cases.json (test Theatre.Sync.SessionCases)
 *   ExpectedSceneUnit, Describe = theatre_py utils/sync_access (same wording)
 */
namespace TheatreSyncRules
{
	/** checkout.json format this build reads (showsync CHECKOUT_FORMAT_VERSION). */
	constexpr int32 CheckoutFormatVersion = 1;
	/** session.json / clean-marker format this build WRITES (showsync SESSION_FORMAT_VERSION / MARKER_FORMAT_VERSION). */
	constexpr int32 SessionFormatVersion = 1;
	constexpr int32 MarkerFormatVersion = 1;

	/** The identity contract with the launcher (ONE-WAY: the launcher sets these on the Theatre process it spawns). */
	inline const TCHAR* EnvSub() { return TEXT("MVL_COGNITO_SUB"); }
	inline const TCHAR* EnvMachineId() { return TEXT("MVL_MACHINE_ID"); }

	struct FDecision
	{
		bool bWritable = true;
		/** showsync reason codes: unmanaged, held_by_you, no_checkout, unparseable, newer_format, lock_broken, not_held,
		 *  no_identity, other_user, other_machine; Theatre adds wrong_unit and open_elsewhere. */
		FString Reason;
	};

	/** showsync decide(), same rules in the same order. CheckoutText null = no checkout.json. Sub / MachineId empty =
	 *  unknown. */
	FDecision Decide(bool bSyncDirExists, const FString* CheckoutText, const FString& Sub, const FString& MachineId);

	/** What a checkout.json says, for display (never an access decision). Unreadable fields stay empty. */
	struct FCheckoutInfo
	{
		FString Unit, State, HolderName, HolderOsUser, HolderMachine, AcquiredUtc;
		FString BrokenBy, BrokenReason, BrokenUtc;
		int64 BaseVersion = INDEX_NONE;
	};
	FCheckoutInfo ReadCheckoutInfo(const FString& CheckoutText);

	/** `{proj}/scene/{seq}` for `{root}/{proj}/publish/sequences/{seq}`; empty for any other layout (the unit is then
	 *  not checked). Folder names "publish" / "sequences" compared case-insensitively. */
	FString ExpectedSceneUnit(const FString& SequenceDir);

	/** Decide + the unit check: a writable decision whose checkout names another unit (case-insensitive) becomes
	 *  read-only "wrong_unit". ExpectedUnit empty = not checked. */
	FDecision DecideForSequence(bool bSyncDirExists, const FString* CheckoutText, const FString& Sub, const FString& MachineId,
		const FString& ExpectedUnit);

	/** The sentence after "This scene is open READ-ONLY: " for a read-only Reason (same wording as theatre_py
	 *  sync_access.describe). */
	FString Describe(const FString& Reason, const FCheckoutInfo& Info, const FString& ExpectedUnit);

	/** One line for the badge: "Checked out by you" / "READ-ONLY - checked out by Jane Doe on WS-042 since ...". */
	FString BadgeText(const FDecision& Decision, const FCheckoutInfo& Info);

	// --- session.json + the clean-close marker (Theatre WRITES them; the launcher reads) ----------------------------

	/** [A-Za-z0-9_-]{1,64}. */
	bool IsValidSessionId(const FString& Id);

	struct FSessionRecord
	{
		FString SessionId;
		FString Unit;			  // empty = null
		int64 Pid = 0;
		uint64 ProcessStart = 0;  // Windows FILETIME of the process's creation; written as a decimal STRING
		FString OsUser, Machine, Sub, MachineId;	// Sub / MachineId empty = null
		FString Access, Reason;
		FString OpenedUtc;
		int32 TheatreBuild = 0;
		/** Relative to .theatre_sync/; empty = sessions/<SessionId>.clean. */
		FString Marker;
	};

	FString MarkerRelativePath(const FString& SessionId);

	/** Canonical session.json text (sorted keys, no whitespace; what showsync's golden file looks like). */
	FString BuildSessionJson(const FSessionRecord& Record);

	/** showsync parse_session: true + the record, or false + why. */
	bool ParseSession(const FString& Text, FSessionRecord& OutRecord, FString& OutWhy);

	enum class ELiveness : uint8 { Alive, Dead, Unknown };
	enum class ESessionState : uint8 { None, Unknown, Open, ClosedClean, Crashed };
	const TCHAR* LexSessionState(ESessionState State);

	/** showsync decide_session. Text null = no session.json. */
	ESessionState DecideSession(const FString* Text, TFunctionRef<bool(const FString& MarkerRelative)> MarkerExists,
		TFunctionRef<ELiveness(int64 Pid, uint64 ProcessStart)> Probe, FSessionRecord* OutRecord = nullptr);

	struct FMarkerRecord
	{
		FString SessionId;
		FString ClosedUtc;
		FString SavePrompt;	   // saved | discarded | none_dirty | not_asked
		TArray<FString> UnsavedLayers;	// relative to the unit root
		bool bDepsWritten = false;
	};
	FString BuildMarkerJson(const FMarkerRecord& Record);

	/** `-TheatreSessionMarker="{seq}/.theatre_sync/sessions/<id>.clean"` -> the sequence directory and <id>. False when
	 *  the path is not that shape. */
	bool ParseMarkerArgument(const FString& MarkerPath, FString& OutSequenceDir, FString& OutSessionId);

	/** Normalised (forward slashes, no trailing slash), case-preserving. */
	FString NormaliseDir(const FString& Path);
	bool SameDir(const FString& A, const FString& B);
}
