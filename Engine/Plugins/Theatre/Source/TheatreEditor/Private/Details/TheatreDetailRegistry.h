// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Details/TheatreDetailProperty.h"

class UStruct;

/**
 * Which rows a subject shows, keyed on what the subject is.
 *
 * Rows are registered against the type that declares the underlying property and composed by
 * walking the inheritance chain, so a spot light picks up its cone angles, the attenuation radius
 * every local light has, the intensity and colour every light has, and the transform every scene
 * component has - each written down once.
 *
 * The same walk is what makes a mixed selection behave: the rows two subjects share are the rows
 * registered at or above their nearest common ancestor, so intersecting them needs no separate
 * rule. Keyed on UStruct rather than UClass because not every subject is a UObject.
 */
class FTheatreDetailRegistry
{
public:
	/** Registration is one-shot at construction; rows are handed out as raw pointers afterwards. */
	void Register(UStruct* Type, TArray<FTheatreDetailProperty>&& Properties);

	/** Rows for Type and everything it derives from, base-most first. Empty when Type is null. */
	void CollectFor(UStruct* Type, TArray<const FTheatreDetailProperty*>& OutRows) const;

private:
	/** Shared so that the pointers CollectFor hands out survive later registrations. */
	TMap<UStruct*, TArray<TSharedRef<FTheatreDetailProperty>>> RowsByType;
};

namespace TheatreDetailRows
{
	/** Registers the rows Theatre ships with. */
	void RegisterBuiltins(FTheatreDetailRegistry& Registry);
}
