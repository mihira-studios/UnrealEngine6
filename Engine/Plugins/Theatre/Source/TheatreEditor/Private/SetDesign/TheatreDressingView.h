// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// Set dressing proposal (brief 138, lane A2): the PURE half - no world, no Python, no Slate.
//
// The proposal lives in Python memory (theatre_py stagelib/_dressing_proposal, keyed by SEQUENCE). C++ only reads its
// view ("dressing_proposal_view/1", the frozen contract in .crew/RUN-STATE.md "Orchestrator #7") and draws it:
//   - ParseView:          the view JSON -> structs. Unknown fields are ignored; a missing optional field is a default.
//   - ParseKitMesh:       assetlib.get_kit_item_mesh -> vertices / triangles / local bounds (UE basis, cm).
//   - FitPartTransform:   a kit mesh's LOCAL bounds -> the component transform that puts those bounds exactly on the
//                         part box (center_cm, size_cm, rotation_quat). The same box Accept places (Python guarantees it).
//   - RayHitsPart / PickEntry: the viewport hover test, analytic against the part boxes (no collision on ghosts).
//   - FTheatreDressingHover: which entry is hovered: console > panel row > viewport cursor.
// =====================================================================================

#include "CoreMinimal.h"

class FJsonObject;

/** One part of a stand-in: a kit item fitted to a box. UE world cm; Size is in the part's own (local) UE basis. */
struct FTheatreDressingPart
{
	FString KitItem;
	FString KitItemType = TEXT("props");
	FVector CenterCm = FVector::ZeroVector;
	FVector SizeCm = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
};

/** One proposed placement (entry_id) of one catalog dressing item (dressing_id). */
struct FTheatreDressingEntry
{
	FString EntryId;
	FString DressingId;
	FString ItemKey;
	/** Display name: what the panel and the hover label show (never the prim name). */
	FString Name;
	FString Code;
	FString Kind;
	FString Reason;
	FString Category;
	/** proposed | placed */
	FString Status;
	/** w = local UE X, d = local UE Y, h = Z. */
	FVector SizeCm = FVector::ZeroVector;
	FVector LocationCm = FVector::ZeroVector;
	double YawDeg = 0.0;
	FString StandInKind;
	FString StandInKitItem;
	FString StandInKitItemType;
	TArray<FTheatreDressingPart> Parts;
	bool bHasBox = false;
	FVector BoxCenterCm = FVector::ZeroVector;
	FVector BoxSizeCm = FVector::ZeroVector;
	double BoxYawDeg = 0.0;
	/**
	 * Script props (doc 140). `in_script` is true / false / null in the view (null = the registry could not be asked):
	 * only an explicit true counts. `catalog_category` is the listing's ONE props category for the code (null = not offered
	 * for Generate It; the seed's warning says why). `published` (added in parallel by theatre_py; absent = false) = the
	 * props interface exists on the site or the local publish (theatre_py _generate.published_interface).
	 */
	bool bInScript = false;
	FString CatalogCategory;
	bool bPublished = false;

	bool IsProposed() const { return Status.Equals(TEXT("proposed"), ESearchCase::IgnoreCase); }
};

struct FTheatreDressingRegistrationItem
{
	FString DressingId;
	/** registered | already_registered | refused */
	FString Status;
	FString ErrorCode;
	FString Message;
};

struct FTheatreDressingRegistration
{
	bool bPresent = false;
	/** none | running | registered | partial | failed */
	FString State;
	FString RegistrationKey;
	FString Message;
	FString ErrorCode;
	TArray<FTheatreDressingRegistrationItem> Items;

	/**
	 * Retry is offered only for a "failed" that is transport / request-level (no per-item answer: retry reuses the same
	 * key and can succeed). After "partial" - or a "failed" whose items the registrar refused one by one (theatre_py
	 * map_response: "refused every item") - a retry with the same key only replays the registrar's earlier answer (same
	 * key = same fingerprint), so the refused items need a NEW proposal instead.
	 */
	bool HasItemRefusals() const
	{
		return Items.ContainsByPredicate([](const FTheatreDressingRegistrationItem& I) { return I.Status.Equals(TEXT("refused"), ESearchCase::IgnoreCase); });
	}
	bool OffersRetry() const { return State == TEXT("failed") && !HasItemRefusals(); }
	bool IsPartial() const { return State == TEXT("partial"); }
};

/** The sequence's dressing proposal as the panel / ghosts read it. bValid false = nothing read (or a read failed). */
struct FTheatreDressingView
{
	bool bValid = false;
	FString Format;
	FString StagePath;
	FString Sequence;
	FString ProposalId;
	int32 Revision = 0;
	/** NONE | OPEN | ACCEPTED | REJECTED */
	FString State;
	FString Source;
	TArray<FTheatreDressingEntry> Entries;
	TArray<FString> Warnings;
	FTheatreDressingRegistration Registration;

	bool IsOpen() const { return bValid && State.Equals(TEXT("OPEN"), ESearchCase::IgnoreCase); }
	bool IsAccepted() const { return bValid && State.Equals(TEXT("ACCEPTED"), ESearchCase::IgnoreCase); }
	const FTheatreDressingEntry* FindEntry(const FString& EntryId) const
	{
		return Entries.FindByPredicate([&EntryId](const FTheatreDressingEntry& E) { return E.EntryId == EntryId; });
	}
};

/** assetlib.get_kit_item_mesh, decoded. Triangle winding as Python sends it: (v1-v0)x(v2-v0) points OUTWARD in UE. */
struct FTheatreKitMeshData
{
	FString KitItem;
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	FBox LocalBounds = FBox(ForceInit);
};

/** registration poll (assetlib.register_dressing_poll), decoded. */
struct FTheatreDressingPoll
{
	/** idle | running | done */
	FString State;
	FString ProposalId;
	double Seconds = 0.0;
	FTheatreDressingRegistration Registration;
};

namespace TheatreDressing
{
	bool ParseView(const FString& Json, FTheatreDressingView& Out, FString& OutError);
	bool ParseViewObject(const TSharedPtr<FJsonObject>& Root, FTheatreDressingView& Out, FString& OutError);
	bool ParseRegistrationObject(const TSharedPtr<FJsonObject>& Obj, FTheatreDressingRegistration& Out);
	bool ParsePoll(const FString& Json, FTheatreDressingPoll& Out, FString& OutError);
	bool ParseKitMesh(const FString& Json, FTheatreKitMeshData& Out, FString& OutError);

	/**
	 * Component transform for a mesh whose LOCAL bounds are MeshLocalBounds so that those bounds land exactly on the part
	 * box. Per axis: scale = size / extent; an axis the mesh is flat on (extent < 0.001 cm, e.g. the kit plane) keeps
	 * scale 1 (nothing to stretch). Translation = center - R * (S * localCenter).
	 */
	FTransform FitPartTransform(const FBox& MeshLocalBounds, const FTheatreDressingPart& Part);

	/** The world-space oriented box of a part, as its 8 corners (for bounds checks and the dump). */
	FBox PartWorldBounds(const FTheatreDressingPart& Part);

	/** Ray vs the part's oriented box (a flat axis gets 0.5 cm of thickness so a plane can be hovered). Distance >= 0. */
	bool RayHitsPart(const FVector& Origin, const FVector& Direction, const FTheatreDressingPart& Part, double& OutDistance);

	/** Nearest PROPOSED entry whose part box the ray hits; empty when none. */
	FString PickEntry(const FVector& Origin, const FVector& Direction, const TArray<FTheatreDressingEntry>& Entries);

	/** One line, at most MaxChars (an ellipsis marks a cut). */
	FString TrimReason(const FString& Reason, int32 MaxChars = 60);

	/** The last non-empty line of a Python error text (the exception message without the traceback). */
	FString LastErrorLine(const FString& PythonError);

	/**
	 * The panel's catalog line: "Catalog: <state> [- message]", then - for any state with per-item refusals (partial, or a
	 * failed where the registrar refused every item) - one line per refused item (display name from Entries by
	 * dressing_id, else the dressing_id) with its message, and the hint "propose again to register refused items".
	 */
	FString FormatRegistrationText(const FTheatreDressingRegistration& Registration, const TArray<FTheatreDressingEntry>& Entries);

	/** The chat hint the panel line appends after a partial registration. */
	extern const TCHAR* const PartialRegistrationHint;

	/**
	 * The agent chat's context.surface while dressing: "dressing" only when Set Design is the mode AND the open stage's
	 * dressing proposal is OPEN; empty otherwise (the request then carries no surface, as before).
	 */
	FString ChatSurfaceFor(bool bSetDesignMode, bool bProposalOpenForStage);
}

/**
 * Which entry is hovered. Three sources, strongest first: the console (Theatre.Dressing.Hover, sticky until "none"), the
 * panel row under the mouse, the ghost under the viewport cursor. Effective() is what the ghosts and the label show.
 */
class FTheatreDressingHover
{
public:
	/** Console: an entry id, or "none" / "" to release the console's hold. */
	void SetConsole(const FString& EntryIdOrNone);
	void SetRow(const FString& EntryId) { Row = EntryId; }
	/** A row the mouse LEFT: clears only if it is still the hovered row (leave / enter can arrive out of order). */
	void ClearRow(const FString& EntryId)
	{
		if (Row == EntryId)
		{
			Row.Reset();
		}
	}
	void SetViewport(const FString& EntryId) { Viewport = EntryId; }
	/** Drops anything that names an entry no longer drawn. */
	void Prune(const TSet<FString>& LiveEntryIds);

	FString Effective() const;
	const FString& GetConsole() const { return Console; }

private:
	FString Console;
	FString Row;
	FString Viewport;
};
