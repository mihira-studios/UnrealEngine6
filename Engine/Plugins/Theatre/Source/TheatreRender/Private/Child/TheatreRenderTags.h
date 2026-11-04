// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;

namespace TheatreRender::Child
{
	/** One slot's colour tag, resolved against the palette (ADR 65). */
	struct FRenderTag
	{
		FString Key;	// "chr.06"
		FString Kind;	// "chr" | "prp" | "env"
		FString Name;	// "Apricot"
		FString Hex;	// "#FCAB83" (sRGB, as authored)
		FLinearColor Linear = FLinearColor::Black;
		/** The EXR matte layer of this colour: the key with '.' -> '_' ("chr.06" -> "chr_06"). Slots sharing a colour share it. */
		FString Layer;
	};

	/**
	 * The colour tags of the stage being rendered, read once per shot in the child. Tags live on the slot prims in the
	 * sequence master (`custom string theatre:tagColor`), which the launcher saves before the child starts (V4), so the
	 * child's stage holds exactly what the lead's editor showed. The palette is read from the Theatre plugin's own
	 * Content/Resources/ColourTagPalette.json; this module does not depend on the Theatre module (doc 57 boundary).
	 */
	struct FShotTags
	{
		/** Every chr/prp/env slot on the stage (/world/{scope}/{kind}/{slot}), tagged or not. */
		TArray<FString> Slots;
		/** Slot path -> its tag; valid tags only (a key missing from the palette, or of another kind, is untagged). */
		TMap<FString, FRenderTag> Tagged;
		/** Every matte layer this shot writes (one per tag colour in use), sorted. The same set in every frame. */
		TArray<FString> Layers;
		/** {"<layer>": {"key","hex","kind","members":[slot paths]}}: the `theatre/tags` EXR header (no colour names). */
		FString HeaderJson;

		bool IsEmpty() const { return Slots.IsEmpty(); }
	};

	/** Reads tags from the stage actor's stage. False (with an error) only if the palette file cannot be read. */
	bool CollectShotTags(const AUsdStageActor& StageActor, FShotTags& Out, FString& OutError);

	/** Writes {v###}/render.usda: one prim per slot at its own path, with its tag (empty key = untagged). */
	bool WriteRenderUsda(const FString& InPath, const FString& InShotName, const FShotTags& InTags, FString& OutError);
}
