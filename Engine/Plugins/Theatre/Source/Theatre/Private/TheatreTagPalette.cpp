// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreTagPalette.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTagPalette, Log, All);

namespace TheatreTagPaletteImpl
{
	/** Grid order of the kinds; also the order GlobalIndex counts in. Foliage is out of scope (ADR 65). */
	static const TCHAR* const Kinds[] = { TEXT("chr"), TEXT("prp"), TEXT("env") };

	static bool IsKind(FStringView Segment)
	{
		for (const TCHAR* Kind : Kinds)
		{
			if (Segment.Equals(Kind, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	/** Split "/world/sq01/chr/kattap1/geo" into its segments; empty segments are kept so malformed paths fail the checks. */
	static void SplitPath(FStringView PrimPath, TArray<FStringView>& Out)
	{
		Out.Reset();
		if (!PrimPath.StartsWith(TEXT('/')))
		{
			return;
		}
		int32 Start = 1;
		for (int32 Index = 1; Index <= PrimPath.Len(); ++Index)
		{
			if (Index == PrimPath.Len() || PrimPath[Index] == TEXT('/'))
			{
				Out.Add(PrimPath.Mid(Start, Index - Start));
				Start = Index + 1;
			}
		}
	}

	static bool ParseHex(const FString& Hex, FColor& Out)
	{
		if (Hex.Len() != 7 || Hex[0] != TEXT('#'))
		{
			return false;
		}
		for (int32 Index = 1; Index < 7; ++Index)
		{
			if (!FChar::IsHexDigit(Hex[Index]))
			{
				return false;
			}
		}
		Out = FColor::FromHex(Hex);
		Out.A = 255;
		return true;
	}
}

const FTheatreTagPalette& FTheatreTagPalette::Get()
{
	static const FTheatreTagPalette Palette;
	return Palette;
}

FTheatreTagPalette::FTheatreTagPalette()
{
	Load();
}

FString FTheatreTagPalette::GetSlotKind(FStringView PrimPath)
{
	TArray<FStringView> Parts;
	TheatreTagPaletteImpl::SplitPath(PrimPath, Parts);
	if (Parts.Num() != 4 || !Parts[0].Equals(TEXT("world"), ESearchCase::CaseSensitive)
		|| Parts[1].IsEmpty() || Parts[3].IsEmpty() || !TheatreTagPaletteImpl::IsKind(Parts[2]))
	{
		return FString();
	}
	return FString(Parts[2]);
}

FString FTheatreTagPalette::GetSlotPath(FStringView PrimPath)
{
	TArray<FStringView> Parts;
	TheatreTagPaletteImpl::SplitPath(PrimPath, Parts);
	if (Parts.Num() < 4)
	{
		return FString();
	}
	FString Slot;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Slot += TEXT("/");
		Slot += Parts[Index];
	}
	return GetSlotKind(Slot).IsEmpty() ? FString() : Slot;
}

const FTheatreTagColour* FTheatreTagPalette::Find(FStringView Key) const
{
	// Called from Slate attribute lambdas every frame per Outliner row: no allocation. 22 entries, so a
	// case-sensitive scan is cheaper than hashing (USD keys are case-sensitive; TMap<FString> is not).
	for (const FTheatreTagColour& Colour : Colours)
	{
		if (FStringView(Colour.Key).Equals(Key, ESearchCase::CaseSensitive))
		{
			return &Colour;
		}
	}
	return nullptr;
}

TArray<const FTheatreTagColour*> FTheatreTagPalette::GetColours(FStringView Kind) const
{
	TArray<const FTheatreTagColour*> Out;
	for (const FTheatreTagColour& Colour : Colours)
	{
		if (FStringView(Colour.Kind).Equals(Kind, ESearchCase::CaseSensitive))
		{
			Out.Add(&Colour);
		}
	}
	return Out;
}

void FTheatreTagPalette::Load()
{
	using namespace TheatreTagPaletteImpl;

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: could not resolve the Theatre plugin -- no colour tags available."));
		return;
	}

	const FString JsonPath = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Content/Resources/ColourTagPalette.json"));
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *JsonPath))
	{
		UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: failed to read %s -- no colour tags available."), *JsonPath);
		return;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: %s is not valid JSON -- no colour tags available."), *JsonPath);
		return;
	}

	const TSharedPtr<FJsonObject>* KindsObject = nullptr;
	if (!Root->TryGetObjectField(TEXT("kinds"), KindsObject))
	{
		UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: %s has no 'kinds' object -- no colour tags available."), *JsonPath);
		return;
	}

	for (const TCHAR* Kind : Kinds)
	{
		const TSharedPtr<FJsonObject>* KindObject = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!(*KindsObject)->TryGetObjectField(Kind, KindObject) || !(*KindObject)->TryGetArrayField(TEXT("colours"), Entries))
		{
			UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: kind '%s' missing or has no colours."), Kind);
			continue;
		}
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* EntryObject = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(EntryObject))
			{
				continue;
			}
			FTheatreTagColour Colour;
			FString Hex;
			(*EntryObject)->TryGetStringField(TEXT("key"), Colour.Key);
			(*EntryObject)->TryGetStringField(TEXT("name"), Colour.Name);
			(*EntryObject)->TryGetStringField(TEXT("hex"), Hex);
			if (!Colour.Key.StartsWith(FString(Kind) + TEXT("."), ESearchCase::CaseSensitive) || !ParseHex(Hex, Colour.SRGB)
				|| Find(Colour.Key) != nullptr)
			{
				UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: skipping bad entry key='%s' hex='%s' under '%s'."), *Colour.Key, *Hex, Kind);
				continue;
			}
			if (Colours.Num() >= MaxColours)
			{
				UE_LOG(LogTheatreTagPalette, Warning, TEXT("Tag palette: more than %d colours; skipping key='%s' (the Matte View stencil is 8-bit)."), MaxColours, *Colour.Key);
				continue;
			}
			Colour.Kind = Kind;
			Colour.Linear = FLinearColor(Colour.SRGB);	// FLinearColor(FColor) converts sRGB -> linear
			Colour.GlobalIndex = Colours.Num() + 1;
			Colours.Add(MoveTemp(Colour));
		}
	}

	const TSharedPtr<FJsonObject>* Untagged = nullptr;
	if (Root->TryGetObjectField(TEXT("untagged"), Untagged))
	{
		FString Hex;
		FColor SRGB;
		double Opacity = UntaggedOpacity;
		if ((*Untagged)->TryGetStringField(TEXT("hex"), Hex) && ParseHex(Hex, SRGB))
		{
			UntaggedLinear = FLinearColor(SRGB);
		}
		if ((*Untagged)->TryGetNumberField(TEXT("opacity"), Opacity))
		{
			UntaggedOpacity = FMath::Clamp(static_cast<float>(Opacity), 0.f, 1.f);
		}
	}
	const TSharedPtr<FJsonObject>* UntaggedOutline = nullptr;
	if (Root->TryGetObjectField(TEXT("untaggedOutline"), UntaggedOutline))
	{
		FString Hex;
		if ((*UntaggedOutline)->TryGetStringField(TEXT("hex"), Hex))
		{
			ParseHex(Hex, UntaggedOutlineSRGB);
		}
	}

	UE_LOG(LogTheatreTagPalette, Log, TEXT("Tag palette: %d colours loaded from %s."), Colours.Num(), *JsonPath);
}
