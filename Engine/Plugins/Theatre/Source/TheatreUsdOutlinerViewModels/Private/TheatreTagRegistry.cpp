// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreTagRegistry.h"

#include "TheatreTagPalette.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmReconciler.h"	// LogTheatreVm

FTheatreTagRegistry::FTheatreTagRegistry(const TSharedRef<FTheatreUsdStageVm>& InStore)
	: Store(InStore)
{
	check(IsInGameThread());
	BatchHandle = InStore->OnBatch().AddRaw(this, &FTheatreTagRegistry::HandleBatch);
	Rebuild();
}

FTheatreTagRegistry::~FTheatreTagRegistry()
{
	if (const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin())
	{
		Pinned->OnBatch().Remove(BatchHandle);
	}
}

FTheatreTagRegistry& FTheatreTagRegistry::Get()
{
	return FTheatreUsdOutlinerViewModelsModule::Get().GetTagRegistry();
}

FString FTheatreTagRegistry::FindKeyForPrim(FStringView PrimPath) const
{
	const FString Slot = FTheatreTagPalette::GetSlotPath(PrimPath);
	if (Slot.IsEmpty())
	{
		return FString();
	}
	const FString* Key = Tags.Find(Slot);
	return Key ? *Key : FString();
}

namespace TheatreTagRegistryImpl
{
	/** Path depth: "/world" = 1, a slot "/world/{scope}/{kind}/{slot}" = 4. */
	static int32 PathDepth(FStringView Path)
	{
		int32 Depth = 0;
		for (const TCHAR Char : Path)
		{
			Depth += Char == TEXT('/') ? 1 : 0;
		}
		return Depth;
	}

	constexpr int32 SlotDepth = 4;
}

void FTheatreTagRegistry::HandleBatch(const TheatreVm::FBatch& Batch)
{
	using namespace TheatreTagRegistryImpl;
	const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin();

	// Only changes at slot depth or above can add, drop or reorder slots, so a payload load or resync deep inside an
	// asset (hundreds of NodeAdded records) no longer triggers a rebuild. When a path cannot be resolved, rebuild:
	// a spurious rebuild is cheap, a missed one leaves Matte View and the outline stale.
	const auto IsAtOrAboveSlot = [](const FString* Path, int32 MaxDepth)
	{
		return !Path || PathDepth(*Path) <= MaxDepth;
	};
	const auto NodePath = [&Pinned](TheatreVm::FNodeId Id, bool bRemoved) -> const FString*
	{
		const TheatreVm::FNodeSnapshot* Node = !Pinned.IsValid() ? nullptr
			: bRemoved ? Pinned->FindRemovedNode(Id) : Pinned->FindNode(Id);
		return Node ? &Node->Path : nullptr;
	};

	bool bRelevant = false;
	for (const TheatreVm::FChange& Change : Batch.Changes)
	{
		switch (Change.Type)
		{
		case TheatreVm::EChangeType::StoreReset:
			bRelevant = true;
			break;
		case TheatreVm::EChangeType::FieldsChanged:
			bRelevant = EnumHasAnyFlags(Change.Fields, TheatreVm::ENodeField::TagColor);
			break;
		case TheatreVm::EChangeType::NodeAdded:
			bRelevant = IsAtOrAboveSlot(NodePath(Change.Node, /*bRemoved*/ false), SlotDepth);
			break;
		case TheatreVm::EChangeType::NodeRemoved:
			bRelevant = IsAtOrAboveSlot(NodePath(Change.Node, /*bRemoved*/ true), SlotDepth);
			break;
		case TheatreVm::EChangeType::NodeMoved:
		case TheatreVm::EChangeType::NodeRenamed:
			bRelevant = PathDepth(Change.OldPath) <= SlotDepth || PathDepth(Change.NewPath) <= SlotDepth;
			break;
		case TheatreVm::EChangeType::ChildrenReordered:
			// Node is the parent: slot order changes when a kind folder (depth 3) or anything above reorders.
			bRelevant = IsAtOrAboveSlot(NodePath(Change.Node, /*bRemoved*/ false), SlotDepth - 1);
			break;
		default:
			bRelevant = true;
			break;
		}
		if (bRelevant)
		{
			break;
		}
	}
	if (bRelevant && Rebuild())
	{
		TagsChanged.Broadcast();
	}
}

bool FTheatreTagRegistry::Rebuild()
{
	const TSharedPtr<FTheatreUsdStageVm> Pinned = Store.Pin();
	FTheatreTagMap NewTags;
	TArray<FString> NewSlots;

	if (Pinned.IsValid())
	{
		const FTheatreTagPalette& Palette = FTheatreTagPalette::Get();
		const TheatreVm::FNodeId World = Pinned->ResolveByPath(TEXT("/world"));
		TArray<TheatreVm::FNodeId> Scopes, Folders, Slots;
		if (World != TheatreVm::InvalidNodeId)
		{
			Pinned->GetChildren(World, Scopes);
		}
		// Slots are exactly /world/{scope}/{kind}/{slot}: three child walks, no deep traversal.
		for (const TheatreVm::FNodeId Scope : Scopes)
		{
			Pinned->GetChildren(Scope, Folders);
			for (const TheatreVm::FNodeId Folder : Folders)
			{
				Pinned->GetChildren(Folder, Slots);
				for (const TheatreVm::FNodeId SlotId : Slots)
				{
					const TheatreVm::FNodeSnapshot* Slot = Pinned->FindNode(SlotId);
					if (Slot && !FTheatreTagPalette::GetSlotKind(Slot->Path).IsEmpty())
					{
						NewSlots.Add(Slot->Path);
					}
					if (!Slot || Slot->TagColor.IsEmpty())
					{
						continue;
					}
					const FString Kind = FTheatreTagPalette::GetSlotKind(Slot->Path);
					const FTheatreTagColour* Colour = Palette.Find(Slot->TagColor);
					if (Kind.IsEmpty() || !Colour || !Colour->Kind.Equals(Kind, ESearchCase::CaseSensitive))
					{
						const FString WarnKey = Slot->Path + TEXT("=") + Slot->TagColor;
						if (!WarnedInvalid.Contains(WarnKey))
						{
							WarnedInvalid.Add(WarnKey);
							UE_LOG(LogTheatreVm, Warning, TEXT("Colour tag '%s' on %s is not a valid %s colour -- treated as untagged."),
								*Slot->TagColor, *Slot->Path, Kind.IsEmpty() ? TEXT("slot") : *Kind);
						}
						continue;
					}
					NewTags.Add(Slot->Path, Slot->TagColor);
				}
			}
		}
	}

	// Prim paths are case-sensitive; TArray<FString>::operator== is not (it would miss Bob -> bob in one batch).
	bool bSlotsChanged = NewSlots.Num() != SlotPaths.Num();
	for (int32 Index = 0; !bSlotsChanged && Index < NewSlots.Num(); ++Index)
	{
		bSlotsChanged = !NewSlots[Index].Equals(SlotPaths[Index], ESearchCase::CaseSensitive);
	}
	bool bTagsChanged = NewTags.Num() != Tags.Num();
	for (auto It = NewTags.CreateConstIterator(); !bTagsChanged && It; ++It)
	{
		const FString* Old = Tags.Find(It->Key);	// FTheatreTagPathKeyFuncs: case-sensitive keys
		bTagsChanged = !Old || !Old->Equals(It->Value, ESearchCase::CaseSensitive);
	}
	const bool bChanged = bSlotsChanged || bTagsChanged;
	Tags = MoveTemp(NewTags);
	SlotPaths = MoveTemp(NewSlots);
	return bChanged;
}
