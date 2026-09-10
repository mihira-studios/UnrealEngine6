// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockoutKit.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBlockoutKit, Log, All);

namespace
{
	/** Kit root, relative to the Theatre plugin's Content dir. */
	const TCHAR* BlockoutKitFolder = TEXT("BlockoutKit");
	const TCHAR* BlockoutKitManifest = TEXT("kit.json");
}

void FTheatreBlockoutKit::EnsureLoaded() const
{
	if (bLoaded)
	{
		return;
	}
	// Set FIRST: every failure path below leaves an empty kit, and none of them should be retried on
	// every accessor call (GetAssetsForCategory runs on each category switch and each search commit).
	bLoaded = true;

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LogTheatreBlockoutKit, Warning, TEXT("BlockoutKit: could not resolve the Theatre plugin -- kit left empty."));
		return;
	}

	KitRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetContentDir(), BlockoutKitFolder));
	const FString ManifestPath = FPaths::Combine(KitRoot, BlockoutKitManifest);

	if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*ManifestPath))
	{
		// Expected in a checkout where the kit content has not landed yet. Degrade to an empty
		// shelf category, never a crash - the catalog half of the library must keep working.
		UE_LOG(LogTheatreBlockoutKit, Warning, TEXT("BlockoutKit: %s not found -- kit left empty."), *ManifestPath);
		return;
	}

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *ManifestPath))
	{
		UE_LOG(LogTheatreBlockoutKit, Warning, TEXT("BlockoutKit: failed to read %s -- kit left empty."), *ManifestPath);
		return;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogTheatreBlockoutKit, Warning, TEXT("BlockoutKit: %s is not valid JSON -- kit left empty."), *ManifestPath);
		return;
	}

	Root->TryGetStringField(TEXT("kitVersion"), KitVersion);

	const TArray<TSharedPtr<FJsonValue>>* ItemsArray = nullptr;
	if (!Root->TryGetArrayField(TEXT("items"), ItemsArray) || !ItemsArray)
	{
		UE_LOG(LogTheatreBlockoutKit, Warning, TEXT("BlockoutKit: %s has no 'items' array -- kit left empty."), *ManifestPath);
		return;
	}

	Items.Reserve(ItemsArray->Num());
	Rows.Reserve(ItemsArray->Num());

	// Item 5: a duplicate 'name' is REFUSED, not merely logged. FindItem resolves the first match,
	// so serving both rows paints two distinguishable tiles where clicking the second places the
	// first's geometry - and KitThumbnails.Add would silently overwrite, so it even shows the
	// first's thumbnail. Logging cannot prevent a wrong placement; refusing to serve the row can.
	TSet<FString> SeenNames;
	SeenNames.Reserve(ItemsArray->Num());

	for (const TSharedPtr<FJsonValue>& ItemValue : *ItemsArray)
	{
		// A JSON array may legally contain a null element, which deserializes to an invalid
		// TSharedPtr - dereferencing it would crash on malformed input, which is exactly what this
		// whole loader is written not to do.
		if (!ItemValue.IsValid())
		{
			UE_LOG(LogTheatreBlockoutKit, Warning,
				TEXT("BlockoutKit: skipping a null entry in the 'items' array of %s."), *ManifestPath);
			continue;
		}

		const TSharedPtr<FJsonObject>* ItemObjPtr = nullptr;
		if (!ItemValue->TryGetObject(ItemObjPtr) || !ItemObjPtr)
		{
			continue;
		}
		const TSharedPtr<FJsonObject> ItemObj = *ItemObjPtr;

		FString Name, Type, DisplayName, RelativeUsda, RelativeThumbnail;
		ItemObj->TryGetStringField(TEXT("name"), Name);
		ItemObj->TryGetStringField(TEXT("type"), Type);
		ItemObj->TryGetStringField(TEXT("displayName"), DisplayName);
		ItemObj->TryGetStringField(TEXT("usda"), RelativeUsda);
		ItemObj->TryGetStringField(TEXT("thumbnail"), RelativeThumbnail);

		// name / type / usda are load-bearing: name identifies the item across the dispatch
		// boundary, type drives the category->types map, and usda is what kit_source_dir is derived
		// from. Skip-with-a-log rather than admitting a half-formed row that would place nothing.
		if (Name.IsEmpty() || Type.IsEmpty() || RelativeUsda.IsEmpty())
		{
			UE_LOG(LogTheatreBlockoutKit, Warning,
				TEXT("BlockoutKit: skipping an item in %s -- 'name', 'type' and 'usda' are all required (name='%s', type='%s', usda='%s')."),
				*ManifestPath, *Name, *Type, *RelativeUsda);
			continue;
		}

		if (SeenNames.Contains(Name))
		{
			UE_LOG(LogTheatreBlockoutKit, Error,
				TEXT("BlockoutKit: duplicate item name '%s' in %s -- the later entry is DROPPED. Every name must be unique; lookups resolve by name and cannot distinguish two rows that share one."),
				*Name, *ManifestPath);
			continue;
		}

		FItem Item;
		Item.Name = Name;
		Item.Type = Type;

		// kit_source_dir is the DIRECTORY holding the item's .usda, derived as the parent of the
		// kit-relative "usda" path - kit.json has no explicit directory field. This assumes the
		// frozen schema's one-folder-per-item layout ("props/cube/cube.usda").
		//
		// Item 4: A FLAT PATH ("cube.usda") RESOLVES TO THE KIT ROOT, AND THAT IS FATAL FOR THE ROW.
		// The Python copy step does shutil.copytree(kit_source_dir, ...), so kit_source_dir ==
		// KitRoot copies the ENTIRE BlockoutKit tree - every prim plus kit.json - into the project
		// as though it were one asset. Silent, plausible-looking, and wrong. The pairwise
		// shared-directory detector below structurally CANNOT catch it: a single flat item yields a
		// unique SourceDir, so its count is 1 and nothing fires. Refuse the row here instead; a
		// fallback to KitRoot would only make the damage look intentional.
		const FString RelativeDir = FPaths::GetPath(RelativeUsda);
		if (RelativeDir.IsEmpty())
		{
			UE_LOG(LogTheatreBlockoutKit, Error,
				TEXT("BlockoutKit: skipping item '%s' in %s -- its 'usda' path '%s' has no directory component, so its source directory would be the kit root and placing it would copy the WHOLE kit. Give the item its own folder (e.g. \"props/%s/%s\")."),
				*Name, *ManifestPath, *RelativeUsda, *Name, *RelativeUsda);
			continue;
		}

		Item.SourceDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(KitRoot, RelativeDir));

		// Belt-and-braces for the general form of the same defect: a "usda" path that walks back out
		// to the kit root (e.g. "props/../cube.usda") has a non-empty RelativeDir but still resolves
		// to KitRoot after normalisation. Same blast radius, same refusal.
		if (Item.SourceDir == KitRoot)
		{
			UE_LOG(LogTheatreBlockoutKit, Error,
				TEXT("BlockoutKit: skipping item '%s' in %s -- its 'usda' path '%s' resolves to the kit root, so placing it would copy the WHOLE kit."),
				*Name, *ManifestPath, *RelativeUsda);
			continue;
		}

		if (!RelativeThumbnail.IsEmpty())
		{
			Item.ThumbnailPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(KitRoot, RelativeThumbnail));
		}

		// Shelf row. FIELD INVERSION, AND IT IS DELIBERATE - it mirrors what the catalog already
		// does (assetlib/fetch_assets.py fills DisplayName with the raw asset code and Name with
		// the human-readable one), so the widget needs no kit-specific branch:
		//   Row.DisplayName = kit "name"        -> the identifier; what the card's Code detail row
		//                                          shows, and what is passed to AddAssetToStage as
		//                                          AssetName and on to the Python handler.
		//   Row.Name        = kit "displayName" -> the human label painted on the card
		//                                          (MakeTileViewWidget uses Asset->Name).
		FTheatreAsset Row;
		Row.Category = CategoryName();
		Row.Type = Type;
		Row.DisplayName = Name;
		Row.Name = DisplayName.IsEmpty() ? Name : DisplayName;
		// Bounds is left at its FVector(100) default on purpose: kit.json carries no bounds field
		// and nothing downstream of the drop reads it - the real size is read from the USD at
		// placement time by the Python side.
		// AssetPreview stays null here; the subsystem loads and OWNS the texture.

		SeenNames.Add(Name);
		Items.Add(MoveTemp(Item));
		Rows.Add(MoveTemp(Row));
	}

	// Loud on a shared source directory: two items under one folder means placing either one copies
	// the other's files, silently. Log-only, unlike the kit-root case above - a shared *sub*folder
	// still copies a bounded, kit-authored set of neighbours rather than the entire kit, and which
	// of the colliding items to drop is not this loader's call to make.
	//
	// (Duplicate NAMES are handled in the loop above by dropping the later row, so there is no
	// post-pass for them: by construction no two entries in Items can share a name.)
	TMap<FString, int32> DirCounts;
	for (const FItem& Item : Items)
	{
		++DirCounts.FindOrAdd(Item.SourceDir);
	}
	for (const TPair<FString, int32>& Pair : DirCounts)
	{
		if (Pair.Value > 1)
		{
			UE_LOG(LogTheatreBlockoutKit, Error,
				TEXT("BlockoutKit: %d items share the source directory '%s'. kit_source_dir is derived as the parent of each item's 'usda' path, so a shared directory means placing one item copies the others' files. Give each item its own folder."),
				Pair.Value, *Pair.Key);
		}
	}

	UE_LOG(LogTheatreBlockoutKit, Log, TEXT("BlockoutKit: loaded %d item(s) from %s (kitVersion '%s')."),
		Items.Num(), *ManifestPath, *KitVersion);
}

const FTheatreBlockoutKit::FItem* FTheatreBlockoutKit::FindItem(const FString& ItemName) const
{
	EnsureLoaded();
	return Items.FindByPredicate([&ItemName](const FItem& Item) { return Item.Name == ItemName; });
}

const TArray<FTheatreAsset>& FTheatreBlockoutKit::GetRows() const
{
	EnsureLoaded();
	return Rows;
}

TArray<FString> FTheatreBlockoutKit::GetTypeNames() const
{
	EnsureLoaded();

	TArray<FString> TypeNames;
	for (const FItem& Item : Items)
	{
		TypeNames.AddUnique(Item.Type);
	}
	return TypeNames;
}

FString FTheatreBlockoutKit::GetItemSourceDir(const FString& ItemName) const
{
	const FItem* Item = FindItem(ItemName);
	return Item ? Item->SourceDir : FString();
}

FString FTheatreBlockoutKit::GetItemThumbnailPath(const FString& ItemName) const
{
	const FItem* Item = FindItem(ItemName);
	return Item ? Item->ThumbnailPath : FString();
}

bool FTheatreBlockoutKit::Contains(const FString& Type, const FString& Category, const FString& ItemName) const
{
	if (Category != CategoryName())
	{
		return false;
	}

	const FItem* Item = FindItem(ItemName);
	return Item != nullptr && Item->Type == Type;
}

const FString& FTheatreBlockoutKit::GetKitRoot() const
{
	EnsureLoaded();
	return KitRoot;
}

const FString& FTheatreBlockoutKit::GetKitVersion() const
{
	EnsureLoaded();
	return KitVersion;
}
