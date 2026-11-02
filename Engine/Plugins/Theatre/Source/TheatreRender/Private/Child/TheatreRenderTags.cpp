// Copyright Epic Games, Inc. All Rights Reserved.

#include "Child/TheatreRenderTags.h"

#include "TheatreRender.h"

#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

#include <string>

namespace TheatreRender::Child::Private
{
	struct FPalette
	{
		TMap<FString, FRenderTag> ByKey;
		FColor UntaggedSRGB = FColor(0x9E, 0x9E, 0x9E);
		float UntaggedOpacity = 0.3f;
	};

	/** Same file and schema FTheatreTagPalette reads in the editor (Theatre/Content/Resources/ColourTagPalette.json). */
	static bool LoadPalette(FPalette& Out, FString& OutError)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
		const FString Path = Plugin.IsValid() ? FPaths::Combine(Plugin->GetContentDir(), TEXT("Resources/ColourTagPalette.json")) : FString();
		FString Text;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("colour-tag palette not readable at '%s'"), *Path);
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("colour-tag palette '%s' is not valid JSON"), *Path);
			return false;
		}
		const TSharedPtr<FJsonObject>* Kinds = nullptr;
		if (Root->TryGetObjectField(TEXT("kinds"), Kinds))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Kind : (*Kinds)->Values)
			{
				const TSharedPtr<FJsonObject> KindObject = Kind.Value->AsObject();
				const TArray<TSharedPtr<FJsonValue>>* Colours = nullptr;
				if (!KindObject.IsValid() || !KindObject->TryGetArrayField(TEXT("colours"), Colours))
				{
					continue;
				}
				for (const TSharedPtr<FJsonValue>& Value : *Colours)
				{
					const TSharedPtr<FJsonObject> Colour = Value->AsObject();
					if (!Colour.IsValid())
					{
						continue;
					}
					FRenderTag Tag;
					Tag.Kind = Kind.Key;
					Tag.Key = Colour->GetStringField(TEXT("key"));
					Tag.Name = Colour->GetStringField(TEXT("name"));
					Tag.Hex = Colour->GetStringField(TEXT("hex"));
					Tag.Linear = FLinearColor(FColor::FromHex(Tag.Hex));	// sRGB -> linear
					Out.ByKey.Add(Tag.Key, Tag);
				}
			}
		}
		const TSharedPtr<FJsonObject>* Untagged = nullptr;
		if (Root->TryGetObjectField(TEXT("untagged"), Untagged))
		{
			Out.UntaggedSRGB = FColor::FromHex((*Untagged)->GetStringField(TEXT("hex")));
			Out.UntaggedOpacity = static_cast<float>((*Untagged)->GetNumberField(TEXT("opacity")));
		}
		return !Out.ByKey.IsEmpty();
	}

	static FString UsdString(const FString& In)
	{
		return In.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\""));
	}
}

bool TheatreRender::Child::CollectShotTags(const AUsdStageActor& StageActor, FShotTags& Out, FString& OutError)
{
	using namespace TheatreRender::Child::Private;

	Out = FShotTags();
	FPalette Palette;
	if (!LoadPalette(Palette, OutError))
	{
		return false;
	}

	const pxr::UsdStageRefPtr Stage{StageActor.GetUsdStage()};
	if (!Stage)
	{
		return true;	// nothing to tag; the render still runs
	}
	const pxr::UsdPrim World = Stage->GetPrimAtPath(pxr::SdfPath("/world"));
	if (!World)
	{
		return true;
	}

	const pxr::TfToken TagAttr("theatre:tagColor");
	// Slots are exactly /world/{scope}/{chr|prp|env}/{slot} (foliage is not taggable yet, ADR 65).
	for (const pxr::UsdPrim& Scope : World.GetChildren())
	{
		for (const pxr::UsdPrim& Folder : Scope.GetChildren())
		{
			const FString Kind = UTF8_TO_TCHAR(Folder.GetName().GetText());
			if (Kind != TEXT("chr") && Kind != TEXT("prp") && Kind != TEXT("env"))
			{
				continue;
			}
			for (const pxr::UsdPrim& Slot : Folder.GetChildren())
			{
				const FString SlotPath = UTF8_TO_TCHAR(Slot.GetPath().GetString().c_str());
				Out.Slots.Add(SlotPath);

				std::string Key;
				const pxr::UsdAttribute Attr = Slot.GetAttribute(TagAttr);
				if (!Attr || !Attr.Get(&Key) || Key.empty())
				{
					continue;
				}
				const FRenderTag* Tag = Palette.ByKey.Find(UTF8_TO_TCHAR(Key.c_str()));
				if (!Tag || Tag->Kind != Kind)
				{
					UE_LOG(LogTheatreRender, Warning, TEXT("Colour tag '%hs' on %s is not a valid %s colour; rendered as untagged."), Key.c_str(), *SlotPath, *Kind);
					continue;
				}
				Out.Tagged.Add(SlotPath, *Tag).Layer = Tag->Key.Replace(TEXT("."), TEXT("_"));	// "chr.02" -> "chr_02" ('.' separates layer and channel in EXR)
				Out.Layers.AddUnique(Tag->Key.Replace(TEXT("."), TEXT("_")));
			}
		}
	}
	Out.Layers.Sort();

	// The header maps each matte layer to its key and its member slots (one layer per tag colour; no colour names).
	TSharedRef<FJsonObject> Header = MakeShared<FJsonObject>();
	for (const FString& Layer : Out.Layers)
	{
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Members;
		for (const TPair<FString, FRenderTag>& Pair : Out.Tagged)
		{
			if (Pair.Value.Layer != Layer)
			{
				continue;
			}
			Members.Add(MakeShared<FJsonValueString>(Pair.Key));
			Entry->SetStringField(TEXT("key"), Pair.Value.Key);
			Entry->SetStringField(TEXT("hex"), Pair.Value.Hex);
			Entry->SetStringField(TEXT("kind"), Pair.Value.Kind);
		}
		Entry->SetArrayField(TEXT("members"), Members);
		Header->SetObjectField(Layer, Entry);
	}

	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out.HeaderJson);
	FJsonSerializer::Serialize(Header, Writer);
	UE_LOG(LogTheatreRender, Display, TEXT("Colour tags: %d of %d slot(s) tagged -> matte layer(s): %s."), Out.Tagged.Num(), Out.Slots.Num(),
		Out.Layers.IsEmpty() ? TEXT("none") : *FString::Join(Out.Layers, TEXT(", ")));
	return true;
}

bool TheatreRender::Child::WriteRenderUsda(const FString& InPath, const FString& InShotName, const FShotTags& InTags, FString& OutError)
{
	using namespace TheatreRender::Child::Private;

	// The slots as a tree, so each prim sits at its own stage path in this layer (/world/sq01/chr/baahu1 here is
	// /world/sq01/chr/baahu1 on the stage, and the Cryptomatte matte of the same name).
	TMap<FString, TMap<FString, TArray<FString>>> Tree;	// scope -> kind -> slot names (stage order)
	TArray<FString> ScopeOrder;
	for (const FString& SlotPath : InTags.Slots)
	{
		TArray<FString> Parts;
		SlotPath.ParseIntoArray(Parts, TEXT("/"));
		if (Parts.Num() != 4)
		{
			continue;
		}
		if (!Tree.Contains(Parts[1]))
		{
			ScopeOrder.Add(Parts[1]);
		}
		Tree.FindOrAdd(Parts[1]).FindOrAdd(Parts[2]).Add(Parts[3]);
	}

	FString Text;
	Text += TEXT("#usda 1.0\n(\n");
	Text += TEXT("    doc = \"\"\"Theatre shot render: the colour tag of every chr/prp/env slot in this render (ADR 65).\n");
	Text += TEXT("Each prim is at its stage path. theatre:tagColor is the palette key (empty = untagged); a tagged slot's matte is\n");
	Text += TEXT("the single-channel EXR layer theatre:matteLayer (one layer per tag colour, shared by slots of that colour).\n");
	Text += TEXT("The same map is in every EXR's theatre/tags header.\"\"\"\n");
	Text += FString::Printf(TEXT("    customLayerData = {\n        string \"theatre:shot\" = \"%s\"\n    }\n)\n\n"), *UsdString(InShotName));

	Text += TEXT("def Scope \"world\"\n{\n");
	for (const FString& Scope : ScopeOrder)
	{
		Text += FString::Printf(TEXT("    def Scope \"%s\"\n    {\n"), *Scope);
		for (const TPair<FString, TArray<FString>>& Kind : Tree[Scope])
		{
			Text += FString::Printf(TEXT("        def Scope \"%s\"\n        {\n"), *Kind.Key);
			for (const FString& Slot : Kind.Value)
			{
				const FString SlotPath = FString::Printf(TEXT("/world/%s/%s/%s"), *Scope, *Kind.Key, *Slot);
				const FRenderTag* Tag = InTags.Tagged.Find(SlotPath);
				Text += FString::Printf(TEXT("            def Scope \"%s\"\n            {\n"), *Slot);
				Text += FString::Printf(TEXT("                custom string theatre:tagColor = \"%s\"\n"), Tag ? *UsdString(Tag->Key) : TEXT(""));
				if (Tag)
				{
					Text += FString::Printf(TEXT("                custom string theatre:matteLayer = \"%s\"\n"), *UsdString(Tag->Layer));
					Text += FString::Printf(TEXT("                custom string theatre:tagHex = \"%s\"\n"), *UsdString(Tag->Hex));
					Text += FString::Printf(TEXT("                custom color3f theatre:tagLinear = (%.6f, %.6f, %.6f)\n"), Tag->Linear.R, Tag->Linear.G, Tag->Linear.B);
				}
				Text += TEXT("            }\n");
			}
			Text += TEXT("        }\n");
		}
		Text += TEXT("    }\n");
	}
	Text += TEXT("}\n");

	if (!FFileHelper::SaveStringToFile(Text, *InPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("could not write '%s'"), *InPath);
		return false;
	}
	return true;
}
