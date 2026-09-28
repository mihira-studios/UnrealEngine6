// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimTrajectoryCache.h"

#include "Algo/BinarySearch.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreGenAnimLog.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreGenAnimTake.h"

namespace
{
	/**
	 * Reverse CPython's str.__repr__ output back to the raw string it represents.
	 *
	 * Copy-adapted from Source/Theatre/Private/Blocking/TheatreGenAnimDispatch.cpp's file-local
	 * UnescapePythonStrRepr (that file's own top comment explains why a naive quote-strip is not
	 * enough). TheatreGenAnim::CallPython, which performs this same step, is Private to the Theatre
	 * module and not exported - doc 55 S2 "Consumes" names UTheatreStatics::TheatreExecutePythonCmdJson
	 * as this module's public route to Python reads, "and say so": this is that duplication.
	 */
	bool UnescapePythonStrRepr(const FString& InRepr, FString& OutValue, FString& OutError)
	{
		FString Trimmed = InRepr;
		Trimmed.TrimStartAndEndInline();
		if (Trimmed.Len() < 2)
		{
			OutError = FString::Printf(TEXT("repr text too short to be a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const TCHAR Quote = Trimmed[0];
		if ((Quote != TEXT('\'') && Quote != TEXT('"')) || Trimmed[Trimmed.Len() - 1] != Quote)
		{
			OutError = FString::Printf(TEXT("repr text is not a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const int32 ContentEnd = Trimmed.Len() - 1; // exclusive; Trimmed[ContentEnd] is the closing quote
		OutValue.Reset(Trimmed.Len());

		auto HexDigit = [](TCHAR C) -> int32
		{
			if (C >= TEXT('0') && C <= TEXT('9')) return C - TEXT('0');
			if (C >= TEXT('a') && C <= TEXT('f')) return 10 + (C - TEXT('a'));
			if (C >= TEXT('A') && C <= TEXT('F')) return 10 + (C - TEXT('A'));
			return -1;
		};

		for (int32 i = 1; i < ContentEnd; ++i)
		{
			const TCHAR C = Trimmed[i];
			if (C != TEXT('\\'))
			{
				OutValue.AppendChar(C);
				continue;
			}
			++i;
			if (i >= ContentEnd)
			{
				OutError = FString::Printf(TEXT("repr text ends with a dangling backslash: '%s'"), *InRepr);
				return false;
			}
			const TCHAR Esc = Trimmed[i];
			switch (Esc)
			{
			case TEXT('\\'): OutValue.AppendChar(TEXT('\\')); break;
			case TEXT('\''): OutValue.AppendChar(TEXT('\'')); break;
			case TEXT('"'):  OutValue.AppendChar(TEXT('"'));  break;
			case TEXT('n'):  OutValue.AppendChar(TEXT('\n')); break;
			case TEXT('r'):  OutValue.AppendChar(TEXT('\r')); break;
			case TEXT('t'):  OutValue.AppendChar(TEXT('\t')); break;
			case TEXT('a'):  OutValue.AppendChar(static_cast<TCHAR>(0x07)); break;
			case TEXT('b'):  OutValue.AppendChar(static_cast<TCHAR>(0x08)); break;
			case TEXT('f'):  OutValue.AppendChar(static_cast<TCHAR>(0x0C)); break;
			case TEXT('v'):  OutValue.AppendChar(static_cast<TCHAR>(0x0B)); break;
			case TEXT('0'):  OutValue.AppendChar(static_cast<TCHAR>(0x00)); break;
			case TEXT('x'):
				{
					if (i + 2 >= ContentEnd)
					{
						OutError = FString::Printf(TEXT("truncated \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					const int32 Hi = HexDigit(Trimmed[i + 1]);
					const int32 Lo = HexDigit(Trimmed[i + 2]);
					if (Hi < 0 || Lo < 0)
					{
						OutError = FString::Printf(TEXT("malformed \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					OutValue.AppendChar(static_cast<TCHAR>((Hi << 4) | Lo));
					i += 2;
					break;
				}
			default:
				// CPython's repr() of a plain str never emits an escape outside the set above. Keep
				// both characters literally - visibly wrong (breaks the JSON parse below) rather than
				// silently wrong (a dropped backslash).
				OutValue.AppendChar(TEXT('\\'));
				OutValue.AppendChar(Esc);
				break;
			}
		}
		return true;
	}
}

bool FTheatreGenAnimTrajectorySample::SampleAtFrame(int32 Frame, FVector& OutLocation) const
{
	if (Frames.Num() == 0 || LocationsUE.Num() != Frames.Num())
	{
		return false;
	}

	if (Frame <= Frames[0])
	{
		OutLocation = LocationsUE[0];
		return true;
	}
	if (Frame >= Frames.Last())
	{
		OutLocation = LocationsUE.Last();
		return true;
	}

	// Frames are sampled every frame_step frames (doc 53) - find the nearest sample at or before
	// Frame rather than interpolating, matching the "hold its first/last sample" rule at the ends.
	// Binary search (Frames is ascending): proximity calls this once per frame of the union for every
	// pair, so the old backward linear scan made each pair O(F^2).
	const int32 FirstAfter = Algo::UpperBound(Frames, Frame);  // > 0 here: Frame > Frames[0]
	OutLocation = LocationsUE[FMath::Max(FirstAfter - 1, 0)];
	return true;
}

const FTheatreGenAnimTrajectorySample& FTheatreGenAnimTrajectoryCache::Get(UTheatreGenAnimTake* Take)
{
	static const FTheatreGenAnimTrajectorySample Empty;
	if (!IsValid(Take))
	{
		return Empty;
	}

	const FGuid Guid = Take->GetTakeGuid();
	const FString CurrentCachePath = Take->GetBakeCachePath();

	if (FEntry* Existing = CacheByGuid.Find(Guid))
	{
		if (Existing->CachePathAtFetch == CurrentCachePath)
		{
			return Existing->Sample;
		}
	}

	FEntry NewEntry;
	NewEntry.CachePathAtFetch = CurrentCachePath;
	FString Error;
	if (!FetchFromPython(Take, NewEntry.Sample, Error))
	{
		NewEntry.Sample = FTheatreGenAnimTrajectorySample();
		NewEntry.Sample.bValid = false;
		NewEntry.Sample.Error = Error;
		UE_LOG(LogTheatreGenAnimEditor, Warning, TEXT("[%s] get_gen_anim_root_trajectory failed: %s"),
			*Take->GetTakePath(), *Error);
	}

	return CacheByGuid.Add(Guid, NewEntry).Sample;
}

void FTheatreGenAnimTrajectoryCache::Reset()
{
	CacheByGuid.Reset();
}

bool FTheatreGenAnimTrajectoryCache::FetchFromPython(UTheatreGenAnimTake* Take, FTheatreGenAnimTrajectorySample& OutSample, FString& OutError)
{
	FString StagePath, ShotId, ContextError;
	if (!TheatreGenAnim::GetDispatchContext(Take->GetParentShot(), StagePath, ShotId, ContextError))
	{
		OutError = ContextError;
		return false;
	}

	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot"), ShotId);
	Kwargs->SetStringField(TEXT("take_path"), Take->GetTakePath());

	FString Wire;
	if (!UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("get_gen_anim_root_trajectory"), Kwargs, Wire))
	{
		OutError = FString::Printf(TEXT("Python exception: %s"), *Wire);
		return false;
	}

	FString Decoded;
	if (!UnescapePythonStrRepr(Wire, Decoded, OutError))
	{
		return false;
	}

	if (Decoded.IsEmpty())
	{
		OutError = TEXT("handler returned None");
		return false;
	}

	TSharedPtr<FJsonValue> ResultValue;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Decoded);
	if (!FJsonSerializer::Deserialize(Reader, ResultValue) || !ResultValue.IsValid())
	{
		OutError = FString::Printf(TEXT("could not parse JSON result: %s"), *Decoded);
		return false;
	}

	const TSharedPtr<FJsonObject>* ResultObject = nullptr;
	if (!ResultValue->TryGetObject(ResultObject) || !ResultObject || !ResultObject->IsValid())
	{
		OutError = FString::Printf(TEXT("expected a JSON object result: %s"), *Decoded);
		return false;
	}

	const TSharedPtr<FJsonObject> Obj = *ResultObject;

	const TArray<TSharedPtr<FJsonValue>>* FramesArray = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LocationsArray = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* YawArray = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* ForwardArray = nullptr;

	if (!Obj->TryGetArrayField(TEXT("frames"), FramesArray) || !Obj->TryGetArrayField(TEXT("locations"), LocationsArray))
	{
		OutError = TEXT("get_gen_anim_root_trajectory result missing frames/locations");
		return false;
	}
	Obj->TryGetArrayField(TEXT("yaw_degrees"), YawArray);
	Obj->TryGetArrayField(TEXT("forward"), ForwardArray);

	OutSample = FTheatreGenAnimTrajectorySample();
	OutSample.bValid = true;
	OutSample.CachePath = Obj->GetStringField(TEXT("cache"));

	OutSample.Frames.Reserve(FramesArray->Num());
	for (const TSharedPtr<FJsonValue>& V : *FramesArray)
	{
		OutSample.Frames.Add(static_cast<int32>(V->AsNumber()));
	}

	OutSample.LocationsUE.Reserve(LocationsArray->Num());
	for (const TSharedPtr<FJsonValue>& V : *LocationsArray)
	{
		const TArray<TSharedPtr<FJsonValue>>* Triple = nullptr;
		if (V->TryGetArray(Triple) && Triple && Triple->Num() == 3)
		{
			OutSample.LocationsUE.Add(FVector((*Triple)[0]->AsNumber(), (*Triple)[1]->AsNumber(), (*Triple)[2]->AsNumber()));
		}
	}

	if (YawArray)
	{
		OutSample.YawDegrees.Reserve(YawArray->Num());
		for (const TSharedPtr<FJsonValue>& V : *YawArray)
		{
			OutSample.YawDegrees.Add(static_cast<float>(V->AsNumber()));
		}
	}

	if (ForwardArray)
	{
		OutSample.Forward.Reserve(ForwardArray->Num());
		for (const TSharedPtr<FJsonValue>& V : *ForwardArray)
		{
			const TArray<TSharedPtr<FJsonValue>>* Triple = nullptr;
			if (V->TryGetArray(Triple) && Triple && Triple->Num() == 3)
			{
				OutSample.Forward.Add(FVector((*Triple)[0]->AsNumber(), (*Triple)[1]->AsNumber(), (*Triple)[2]->AsNumber()));
			}
		}
	}

	return true;
}
