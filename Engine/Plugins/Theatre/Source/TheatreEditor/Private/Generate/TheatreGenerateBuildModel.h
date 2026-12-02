// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// Generate It build service (doc 140 sections 2-4): the PURE half - no HTTP, no Python, no Slate, no UObject.
//   - FTheatreGenerateTarget:  the asset a build is for (the key's three parts + the human name).
//   - FTheatreGenerateQueue:   FIFO of keys, ONE in flight.
//   - TheatreGenerateBuild::   the on-seed candidate rule, the "already built" skip rule, the seed direction text, the
//                              set dressing panel's "Generate It: ..." status text, the seed warning -> "not offered"
//                              reason, and the sequence-directory rule used to remember a sequence's script props.
// Tested by Theatre.Generate.* (Tests/TheatreGenerateBuildTests.cpp).
// =====================================================================================

#include "CoreMinimal.h"
#include "TheatreAssetGenerate.h"

struct FTheatreDressingView;

/** The asset Generate It builds: the listing's Type, Category and DisplayName (= code) plus its human name. */
struct FTheatreGenerateTarget
{
	FString Type;
	FString Category;
	FString Code;
	FString Name;

	/** TheatreAssetGenerate::MakeKey - the same key the asset library uses (FString compares case-insensitively). */
	FString Key() const { return TheatreAssetGenerate::MakeKey(Type, Category, Code); }
	bool IsValid() const { return !Type.IsEmpty() && !Category.IsEmpty() && !Code.IsEmpty(); }
	FString DisplayName() const { return Name.IsEmpty() ? Code : Name; }
};

/** FIFO of build-job keys, at most one in flight. A key is either pending, active, or absent - never twice. */
class FTheatreGenerateQueue
{
public:
	enum class EEnqueue : uint8
	{
		Queued,
		AlreadyQueued,
		AlreadyActive,
	};

	EEnqueue Enqueue(const FString& Key);

	/** Nothing in flight and something pending: the oldest pending key becomes active and is returned. Else empty. */
	FString StartNext();

	/** The in-flight job ended (any outcome). */
	void FinishActive() { Active.Reset(); }

	/** Drops a pending key (a job that never started). False when it was not pending. */
	bool RemovePending(const FString& Key) { return Pending.Remove(Key) > 0; }

	const FString& GetActive() const { return Active; }
	bool HasActive() const { return !Active.IsEmpty(); }
	bool IsActive(const FString& Key) const { return !Active.IsEmpty() && Active == Key; }
	bool IsPending(const FString& Key) const { return Pending.Contains(Key); }
	/** 1-based place among the pending keys; 0 when not pending. */
	int32 PendingPosition(const FString& Key) const { return Pending.IndexOfByKey(Key) + 1; }
	int32 NumPending() const { return Pending.Num(); }
	const TArray<FString>& GetPending() const { return Pending; }
	void Reset()
	{
		Pending.Reset();
		Active.Reset();
	}

private:
	TArray<FString> Pending;
	FString Active;
};

/** What the service knows about a key's work area (from the last generate_session_open it or a tab read). */
struct FTheatreGenerateKeySummary
{
	bool bKnown = false;
	/** Newest version of any state; 0 = none. */
	int32 LatestVersion = 0;
	ETheatreGenerateState LatestState = ETheatreGenerateState::Building;
	/** Newest READY version; 0 = none. */
	int32 LatestReadyVersion = 0;

	static FTheatreGenerateKeySummary FromVersions(const TArray<FTheatreGenerateVersion>& Versions);
};

/** Inputs of the set dressing panel's per-row status (doc 140 s4). */
struct FTheatreScriptPropStatusInput
{
	bool bInScript = false;
	FString CatalogCategory;
	/** The view's `published`, or approved in this editor session. */
	bool bPublished = false;
	bool bBuilding = false;
	int32 BuildingVersion = 0;
	bool bQueued = false;
	int32 QueuePosition = 0;
	FTheatreGenerateKeySummary Summary;
	/** Why it is not offered (TheatreGenerateBuild::NotOfferedReason); used only when CatalogCategory is empty. */
	FString NotOfferedReason;
};

namespace TheatreGenerateBuild
{
	/** "v001" (session.json's folder name). */
	FString VersionLabel(int32 Version);

	/**
	 * The on-seed rule (doc 140 s2): every entry with in_script && catalog_category, once per code (case-insensitive),
	 * in view order, Type "props". Entries the view already reports `published` are left out (nothing to build).
	 */
	TArray<FTheatreGenerateTarget> SeedCandidates(const FTheatreDressingView& View);

	/**
	 * The "already built" skip rule (doc 140 s2): true when the session has a version in any state but failed / stopped
	 * (building or ready). A seed never starts a second v001.
	 */
	bool HasLiveVersion(const TArray<FTheatreGenerateVersion>& Versions);

	/**
	 * Doc 140 s2: "Built with the room (set dressing, <seq>, proposal <id>): <first line of the catalog description>."
	 * The first non-empty line, trimmed, its own trailing full stops dropped (one is added). No description ->
	 * "Built with the room (set dressing, <seq>, proposal <id>)." (never a dangling colon).
	 */
	FString MakeSeedDirection(const FString& Sequence, const FString& ProposalId, const FString& Description,
		const FString& Brief = FString());

	/** The proposal's own words for a script prop (name, stand-in size, research reason), for the seed direction: the
	 *  catalog description may be empty (warehouse unreachable), and the agent then had no size to build to. */
	FString MakeSeedBrief(const FString& Name, const FVector& SizeCm, const FString& Reason);

	/**
	 * The panel's line, "Generate It: ..." (doc 140 s4), empty for an entry that is not a script prop:
	 *   not offered (<reason>) | published | building vNNN | queued (n ahead) | vNNN ready | vNNN failed | vNNN stopped |
	 *   not built yet.
	 * Precedence: not offered > published > building > queued > newest ready > newest other state > not built yet.
	 */
	FString FormatScriptPropStatus(const FTheatreScriptPropStatusInput& In);

	/**
	 * The reason theatre_py's seed gave for not offering `Code` (warning "'<name>' (<code>) is in the script but <why>,
	 * so it cannot be built in Generate It."): <why>. A generic reason when no warning names the code.
	 */
	FString NotOfferedReason(const TArray<FString>& Warnings, const FString& Code);

	/**
	 * The sequence directory holding RootLayerPath (a scene root, a shot root, any layer inside a sequence): the nearest
	 * of its first 8 ancestor directories D with `D/master/{D}_master.usda` - theatre_py utils/scene_format.
	 * find_sequence_dir's rule. Empty when none has one. Forward slashes, no trailing slash.
	 */
	FString FindSequenceDir(const FString& RootLayerPath, TFunctionRef<bool(const FString& Path)> FileExists);
}
