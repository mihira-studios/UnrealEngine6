// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Observable-contract types for the Theatre USD outliner VM store.
// Normative contract text — see .crew/design/02-architecture.md, ADR-03 (R1, ratified
// 2026-07-21). This header is pxr-free and compiles against Core alone.

#include "CoreMinimal.h"

namespace TheatreVm
{
	/** Never derived from the path; never reused within a store's lifetime. 0 = invalid. */
	using FNodeId = uint64;
	inline constexpr FNodeId InvalidNodeId = 0;

	enum class ENodeField : uint16
	{
		None            = 0,
		Name            = 1 << 0,
		TypeName        = 1 << 1,
		HasPayload      = 1 << 2,
		PayloadLoaded   = 1 << 3,
		ComputedVisible = 1 << 4,   // resolved (inherited) visibility — what the eye icon shows
		IsCamera        = 1 << 5,
		IsXformable     = 1 << 6,   // prim.IsA("Xformable") — abstract base schema, so TypeName
		                            // cannot answer it; drives the category-folder count badge
		TagColor        = 1 << 7,   // authored theatre:tagColor key (ADR 65) — the Outliner colour chip
		All             = 0xFFFF
	};
	ENUM_CLASS_FLAGS(ENodeField)

	/** Immutable per-broadcast row snapshot. Views read this; they never touch USD. */
	struct FNodeSnapshot
	{
		FNodeId  Id = InvalidNodeId;
		FNodeId  Parent = InvalidNodeId;      // InvalidNodeId on the pseudo-root
		FString  Path;                        // current full prim path
		FName    Name;
		FName    TypeName;
		bool     bHasAuthoredPayloads = false;
		bool     bPayloadLoaded = false;
		bool     bComputedVisible = true;
		bool     bHasVisibilityAttr = false;  // UsdGeomImageable-derived
		bool     bIsCamera = false;           // prim.IsA("Camera") — timeline consumer need
		bool     bIsXformable = false;        // prim.IsA("Xformable") — outliner count-badge need
		bool     bIsPseudoRoot = false;
		FString  TagColor;                    // composed theatre:tagColor palette key ("chr.06"), empty = untagged (ADR 65)
	};

	enum class EChangeType : uint8
	{
		NodeAdded,          // Node, NewParent, IndexInParent
		NodeRemoved,        // Node (= subtree root; descendants implied, no records for them)
		NodeMoved,          // Node, OldParent, NewParent, IndexInParent, OldPath, NewPath —
		                    //   cross-parent move. Emitted today for hint-driven cases (a
		                    //   bDidRename/DidMovePrim entry whose OldPath parent != new parent);
		                    //   raw-listener reparent classification lands here later. Root-only.
		NodeRenamed,        // Node, OldPath, NewPath — parent unchanged, strictly. Root-only;
		                    //   descendant paths implied (rename/move semantics below).
		FieldsChanged,      // Node, Fields
		ChildrenReordered,  // Node = parent whose child order changed
		StoreReset          // whole tree re-read and RECONCILED (stage open/close/swap, layer
		                    //   reload, root resync) — matched IDs survive; ADR-04
	};

	struct FChange
	{
		EChangeType Type = EChangeType::StoreReset;
		FNodeId     Node = InvalidNodeId;
		FNodeId     OldParent = InvalidNodeId;
		FNodeId     NewParent = InvalidNodeId;
		int32       IndexInParent = INDEX_NONE;
		FString     OldPath;               // NodeRenamed / NodeMoved only — positional (see below)
		FString     NewPath;               // NodeRenamed / NodeMoved only — positional (see below)
		ENodeField  Fields = ENodeField::None;
		/** true when identity came from a bDidRename hint; false when the reconciler matched
		    by (name)/(type,ordinal). Consumers that care about certainty (undo bookkeeping,
		    phase-2 row animation) may treat uncertain moves as remove+add. */
		bool        bIdentityCertain = true;
	};

	struct FBatch
	{
		uint64          StageEpoch = 0;   // stage identity — bumps only on attach/detach/stage
		                                  // swap, NOT on same-stage StoreReset (ADR-04). Sole
		                                  // legal consumer use: assert it equals GetStageEpoch().
		TArray<FChange> Changes;
	};

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnVmBatch, const FBatch&);
}
