// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreUsdStageVm — the VM store's public surface. Declarations only in migration
// step 1; implementation lands in steps 2-4. Contract source:
// .crew/design/02-architecture.md, Appendix A + ADR-06 §D (selection channel, R7) +
// ADR-07 (mutation routing, R5). This header is pxr-free, game-thread-only, and
// compiles against Core alone.

#include "CoreMinimal.h"
#include "TheatreVmTypes.h"

class FTheatreVmBinding;
class FTheatreUsdStageSync;	   // Private/ sync engine — never exposed on the public surface

// --- Shared prim-selection channel (ADR-06 §D, R7) ---
enum class ESelectionSource : uint8 { User, ViewportSync, Programmatic, StorePrune };
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVmSelectionChanged,
	const TArray<TheatreVm::FNodeId>&, ESelectionSource);

// --- Structural/authored ops: async, dispatch-routed, notice-confirmed (ADR-07, R5) ---
struct FVmOpResult { bool bOk = false; FString Error; FString PayloadJson; };
DECLARE_DELEGATE_OneParam(FOnVmOpCompleted, const FVmOpResult&);

// TheatreUsdStageVm.h — public, pxr-free, game-thread-only
class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdStageVm
	: public TSharedFromThis<FTheatreUsdStageVm>
{
public:
	// Created by the module singleton (FTheatreUsdOutlinerViewModelsModule::GetStageVm()),
	// which installs the private sync engine before handing the store out (ADR-06 §A).
	FTheatreUsdStageVm();
	~FTheatreUsdStageVm();

	FTheatreUsdStageVm(const FTheatreUsdStageVm&) = delete;
	FTheatreUsdStageVm& operator=(const FTheatreUsdStageVm&) = delete;

	// --- observation ---
	TheatreVm::FOnVmBatch& OnBatch();
	FOnVmSelectionChanged& OnSelectionChanged();
	uint64 GetStageEpoch() const;
	bool   IsLive() const;                       // Detached/Attaching/Live state machine

	// --- reads (post-batch-consistent during broadcasts) ---
	TheatreVm::FNodeId            GetRoot() const;
	const TheatreVm::FNodeSnapshot* FindNode(TheatreVm::FNodeId) const;
	const TheatreVm::FNodeSnapshot* FindRemovedNode(TheatreVm::FNodeId) const; // valid during the removing broadcast only; always nullptr during StoreReset (ADR-03)
	TheatreVm::FNodeId            ResolveByPath(FStringView PrimPath) const;
	void GetChildren(TheatreVm::FNodeId, TArray<TheatreVm::FNodeId>& Out) const;

	// --- consumers ---
	TSharedRef<FTheatreVmBinding> CreateBinding(FName DebugName);

	// --- selection (shared channel) ---
	void SetSelection(TConstArrayView<TheatreVm::FNodeId>, ESelectionSource);
	const TArray<TheatreVm::FNodeId>& GetSelection() const;

	// --- session ops (direct C++, synchronous, echo-safe) ---
	bool SetVisibility(TheatreVm::FNodeId, bool bVisible);
	bool SetPayloadLoaded(TheatreVm::FNodeId, bool bLoaded);

	// --- structural ops (dispatch-routed, notice-confirmed) ---
	void RequestDefinePrim(TheatreVm::FNodeId Parent, const FString& Name,
	                       const FString& TypeName, FOnVmOpCompleted = {});
	void RequestDelete(TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
	void RequestDuplicate(TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
	void RequestRename(TheatreVm::FNodeId, const FString& NewName, FOnVmOpCompleted = {});

private:
	// Private sync engine (pimpl; listener/collector/drain/tree — pxr stays in Private/).
	// Installed by FTheatreUsdStageSync::Install() immediately after construction.
	friend class FTheatreUsdStageSync;
	FTheatreUsdStageSync& GetSyncChecked() const;
	TUniquePtr<FTheatreUsdStageSync> Sync;

	// --- binding hooks (step 5, ADR-06 §B) ---
	// FTheatreVmBinding calls back into these on acquire/release; both are re-entrancy-safe
	// (deferred FIFO if called mid-broadcast, matching every other mutation in this class —
	// ADR-03 M1) and defined in TheatreUsdStageSync.cpp alongside FTheatreVmBinding's bodies.
	friend class FTheatreVmBinding;
	void Binding_AddMaterializationHold(TheatreVm::FNodeId Id);
	void Binding_ReleaseMaterializationHold(TheatreVm::FNodeId Id);
	void Binding_ReleaseMaterializationHolds(TArray<TheatreVm::FNodeId>&& Ids);
};
