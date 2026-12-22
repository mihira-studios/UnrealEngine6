// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "TheatreAssetDefinition.h"

/**
 * Pure parsing for the asset library's cache-first listing (theatre_py assetlib fetch_assets_cached /
 * fetch_assets_begin / fetch_assets_poll). No Python, no UObject, no I/O - so it is unit-tested directly
 * (Tests/TheatreAssetLibraryStreamingTests.cpp).
 *
 * Change detection: a listing's hash is CityHash64 over its CANONICAL text - the parsed JSON re-serialized
 * condensed - so whitespace / formatting differences between the cache file and a fresh fetch never read as
 * a change, while any value change does. A spurious "changed" would only cost one shelf rebuild (a flicker),
 * never wrong data, so the canonical form only has to be stable, not minimal.
 */
namespace TheatreAssetListing
{
	enum class EFetchState : uint8
	{
		Idle,
		Running,
		Done,
		Error,
	};

	/** One fetch_assets_poll answer. */
	struct FPollResult
	{
		EFetchState State = EFetchState::Idle;

		/** The fetched listing; meaningful only when State == Done. */
		TArray<TSharedPtr<FJsonValue>> Listing;

		/** Python's message; meaningful only when State == Error. */
		FString Error;

		/** Python-side seconds: elapsed while running, the fetch's duration on done / error. */
		double Seconds = 0.0;
	};

	/** CityHash64 of the canonical text of a listing array. */
	uint64 HashListing(const TArray<TSharedPtr<FJsonValue>>& Listing);

	/** Listing array -> rows + hash. False (OutError) if a record does not convert. */
	bool ConvertListing(const TArray<TSharedPtr<FJsonValue>>& Listing, TArray<FTheatreAssetType>& OutTypes, uint64& OutHash, FString& OutError);

	/** A listing JSON text (fetch_assets_cached's answer) -> rows + hash. False (OutError) on anything but a JSON array of records. */
	bool ParseListingText(const FString& JsonText, TArray<FTheatreAssetType>& OutTypes, uint64& OutHash, FString& OutError);

	/** fetch_assets_poll's JSON text -> FPollResult. False (OutError) on malformed JSON, an unknown state, or done without a listing array. */
	bool ParsePollText(const FString& JsonText, FPollResult& Out, FString& OutError);

	/** "idle" / "running" / "done" / "error" for logs. */
	const TCHAR* ToString(EFetchState State);
}
