// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAssetListing.h"

#include "Dom/JsonObject.h"
#include "Hash/CityHash.h"
#include "JsonObjectConverter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace TheatreAssetListing
{
	uint64 HashListing(const TArray<TSharedPtr<FJsonValue>>& Listing)
	{
		FString Canonical;
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Canonical);
			FJsonSerializer::Serialize(Listing, Writer);
		}

		const FTCHARToUTF8 Utf8(*Canonical);
		return CityHash64(Utf8.Get(), static_cast<uint32>(Utf8.Length()));
	}

	bool ConvertListing(const TArray<TSharedPtr<FJsonValue>>& Listing, TArray<FTheatreAssetType>& OutTypes, uint64& OutHash, FString& OutError)
	{
		TArray<FTheatreAssetType> Types;
		FText FailReason;
		if (!FJsonObjectConverter::JsonArrayToUStruct(Listing, &Types, 0, 0, false, &FailReason))
		{
			OutError = FailReason.IsEmpty() ? FString(TEXT("listing records do not match FTheatreAssetType")) : FailReason.ToString();
			return false;
		}

		OutTypes = MoveTemp(Types);
		OutHash = HashListing(Listing);
		return true;
	}

	bool ParseListingText(const FString& JsonText, TArray<FTheatreAssetType>& OutTypes, uint64& OutHash, FString& OutError)
	{
		TArray<TSharedPtr<FJsonValue>> Listing;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Listing))
		{
			OutError = FString::Printf(TEXT("listing is not a JSON array (%s)"), *Reader->GetErrorMessage());
			return false;
		}
		return ConvertListing(Listing, OutTypes, OutHash, OutError);
	}

	bool ParsePollText(const FString& JsonText, FPollResult& Out, FString& OutError)
	{
		Out = FPollResult();

		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("poll answer is not a JSON object (%s)"), *Reader->GetErrorMessage());
			return false;
		}

		FString State;
		if (!Root->TryGetStringField(TEXT("state"), State))
		{
			OutError = TEXT("poll answer has no \"state\"");
			return false;
		}

		if (State == TEXT("idle"))         { Out.State = EFetchState::Idle; }
		else if (State == TEXT("running")) { Out.State = EFetchState::Running; }
		else if (State == TEXT("done"))    { Out.State = EFetchState::Done; }
		else if (State == TEXT("error"))   { Out.State = EFetchState::Error; }
		else
		{
			OutError = FString::Printf(TEXT("poll answer has an unknown state '%s'"), *State);
			return false;
		}

		double Seconds = 0.0;
		if (Root->TryGetNumberField(TEXT("seconds"), Seconds))
		{
			Out.Seconds = Seconds;
		}

		if (Out.State == EFetchState::Done)
		{
			const TArray<TSharedPtr<FJsonValue>>* Listing = nullptr;
			if (!Root->TryGetArrayField(TEXT("listing"), Listing) || Listing == nullptr)
			{
				OutError = TEXT("poll answer is done but carries no listing array");
				return false;
			}
			Out.Listing = *Listing;
		}
		else if (Out.State == EFetchState::Error)
		{
			// A null / absent message still has to reach the user as SOMETHING, never an empty notice.
			if (!Root->TryGetStringField(TEXT("error"), Out.Error) || Out.Error.IsEmpty())
			{
				Out.Error = TEXT("unknown error");
			}
		}

		return true;
	}

	const TCHAR* ToString(EFetchState State)
	{
		switch (State)
		{
		case EFetchState::Idle:    return TEXT("idle");
		case EFetchState::Running: return TEXT("running");
		case EFetchState::Done:    return TEXT("done");
		case EFetchState::Error:   return TEXT("error");
		}
		return TEXT("?");
	}
}
