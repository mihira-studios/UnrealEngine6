// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreTagRegistry — who is tagged with which colour (ADR 65). A read-only view derived from
// the VM store's FNodeSnapshot::TagColor, so it lives next to the store; it never reads USD
// itself. Colours come from FTheatreTagPalette::Get().Find(Key) (Theatre module). pxr-free,
// game-thread-only.

#include "CoreMinimal.h"
#include "TheatreVmTypes.h"

class FTheatreUsdStageVm;

/** Prim paths are case-sensitive; TMap<FString, ...>'s default key funcs are not. */
struct FTheatreTagPathKeyFuncs : BaseKeyFuncs<TPair<FString, FString>, FString, /*bInAllowDuplicateKeys*/ false>
{
	static const FString& GetSetKey(const TPair<FString, FString>& Element) { return Element.Key; }
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};
using FTheatreTagMap = TMap<FString, FString, FDefaultSetAllocator, FTheatreTagPathKeyFuncs>;

class THEATREUSDOUTLINERVIEWMODELS_API FTheatreTagRegistry
{
public:
	explicit FTheatreTagRegistry(const TSharedRef<FTheatreUsdStageVm>& InStore);
	~FTheatreTagRegistry();

	FTheatreTagRegistry(const FTheatreTagRegistry&) = delete;
	FTheatreTagRegistry& operator=(const FTheatreTagRegistry&) = delete;

	/** The module-owned registry for the one Theatre stage (FTheatreUsdOutlinerViewModelsModule::GetTagRegistry). */
	static FTheatreTagRegistry& Get();

	/**
	 * Slot prim path (/world/{scope}/{chr|prp|env}/{slot}) -> palette key, VALID tags only: a key
	 * missing from the palette, or of another kind than the slot's folder, counts as untagged
	 * (logged once per slot and key).
	 */
	const FTheatreTagMap& GetTags() const { return Tags; }

	/** Every taggable slot on the stage (tagged or not), in store order. Matte View stamps all of them. */
	const TArray<FString>& GetSlotPaths() const { return SlotPaths; }

	/** The tag key of the slot at or above PrimPath (e.g. a mesh inside a character), or empty. */
	FString FindKeyForPrim(FStringView PrimPath) const;

	/**
	 * Fires after the tag map or the slot list changed — at most once per store batch, from inside the store's
	 * broadcast. Handlers may read the store and the registry but must not mutate the store
	 * (ADR-03 reentrancy rule; Request* calls made there are deferred with an ensure).
	 */
	FSimpleMulticastDelegate& OnTagsChanged() { return TagsChanged; }

private:
	void HandleBatch(const TheatreVm::FBatch& Batch);
	/** Re-read every slot's TagColor from the store; returns true if the map or the slot list changed. */
	bool Rebuild();

	TWeakPtr<FTheatreUsdStageVm> Store;
	FDelegateHandle BatchHandle;
	FTheatreTagMap Tags;
	TArray<FString> SlotPaths;
	TSet<FString> WarnedInvalid;
	FSimpleMulticastDelegate TagsChanged;
};
