// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/** One assignable colour tag (ADR 65). */
struct FTheatreTagColour
{
	/** Stable palette key stored in USD, e.g. "chr.06". */
	FString Key;
	/** "chr" | "prp" | "env" — the slot folder this colour may be used under. */
	FString Kind;
	/** Display name, e.g. "Apricot". */
	FString Name;
	/** As authored in the palette file (sRGB). */
	FColor SRGB = FColor::White;
	/** SRGB converted to linear, for rendering (outline, Matte View, TagColour layer). */
	FLinearColor Linear = FLinearColor::White;
	/** 1-based position across the whole palette (chr first, then prp, then env); 0 is "untagged". Stable per palette file. */
	int32 GlobalIndex = 0;
};

/**
 * The colour-tag palette, loaded once from Content/Resources/ColourTagPalette.json — the single
 * place colours are defined (ADR 65). The USD attribute stores only the key, so the palette can
 * be retuned without re-tagging. Game-thread-only reads after first use; the file is read lazily.
 */
class THEATRE_API FTheatreTagPalette
{
public:
	static const FTheatreTagPalette& Get();

	/** The USD attribute that holds a slot's tag key. */
	static const TCHAR* GetAttributeName() { return TEXT("theatre:tagColor"); }

	/** Matte View stamps GlobalIndex into the 8-bit custom-depth stencil and reserves 255 for "untagged". */
	static constexpr int32 MaxColours = 254;

	/** The kind a slot prim path can be tagged with ("chr" | "prp" | "env"), or empty if the path is not a taggable slot. */
	static FString GetSlotKind(FStringView PrimPath);
	/** The slot (/world/{scope}/{kind}/{slot}) at or above PrimPath, or empty if PrimPath is not inside one. */
	static FString GetSlotPath(FStringView PrimPath);

	bool IsLoaded() const { return Colours.Num() > 0; }
	const FTheatreTagColour* Find(FStringView Key) const;
	/** The colours of one kind, in grid order. */
	TArray<const FTheatreTagColour*> GetColours(FStringView Kind) const;
	const TArray<FTheatreTagColour>& GetAll() const { return Colours; }

	const FLinearColor& GetUntaggedLinear() const { return UntaggedLinear; }
	float GetUntaggedOpacity() const { return UntaggedOpacity; }
	/** Selection outline for untagged slots (Theatre purple), so it never mixes with the warm palette. */
	const FColor& GetUntaggedOutlineSRGB() const { return UntaggedOutlineSRGB; }

private:
	FTheatreTagPalette();
	void Load();

	TArray<FTheatreTagColour> Colours;
	FLinearColor UntaggedLinear = FLinearColor(FColor(0x9E, 0x9E, 0x9E));
	float UntaggedOpacity = 0.3f;
	FColor UntaggedOutlineSRGB = FColor(0x8B, 0x5C, 0xF6);
};
