// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreUassetExport.h"

#include "Usd/TheatreSceneData.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

#include <charconv>
#include <cmath>
#include <system_error>

#if USE_USD_SDK
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/path.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

DEFINE_LOG_CATEGORY_STATIC(LogTheatreUassetExport, Log, All);

namespace TheatreSceneData
{
	const TCHAR* const UassetExportSchema = TEXT("theatre_uasset_export/1");

	namespace
	{
		/** Streams JSON exactly as Python's json.dumps(obj, indent=2, ensure_ascii=False) lays it out: one item per line,
		 *  two spaces per level, "key": value, empty containers as [] / {}. The caller adds keys in the contract's order. */
		class FPyJsonWriter
		{
		public:
			void BeginObject() { Value(); Out += TEXT('{'); Stack.Push(true); }
			void EndObject() { Close(TEXT('}')); }
			void BeginArray() { Value(); Out += TEXT('['); Stack.Push(true); }
			void EndArray() { Close(TEXT(']')); }
			void Key(const TCHAR* Name)
			{
				Item();
				Out += QuotePythonJsonString(Name);
				Out += TEXT(": ");
				bAfterKey = true;
			}
			void String(const FString& V) { Value(); Out += QuotePythonJsonString(V); }
			void Int(int32 V) { Value(); Out += FString::Printf(TEXT("%d"), V); }
			void Float(double V) { Value(); Out += FormatPythonFloat(V); }
			void Bool(bool V) { Value(); Out += V ? TEXT("true") : TEXT("false"); }
			void Null() { Value(); Out += TEXT("null"); }
			FString Finish()
			{
				Out += TEXT('\n');
				return MoveTemp(Out);
			}

		private:
			void Value()
			{
				if (bAfterKey)
				{
					bAfterKey = false;
					return;
				}
				Item();
			}
			void Item()
			{
				if (Stack.IsEmpty())
				{
					return;
				}
				if (!Stack.Last())
				{
					Out += TEXT(',');
				}
				Stack.Last() = false;
				NewLine(Stack.Num());
			}
			void NewLine(int32 Depth)
			{
				Out += TEXT('\n');
				for (int32 Level = 0; Level < Depth; ++Level)
				{
					Out += TEXT("  ");
				}
			}
			void Close(TCHAR Bracket)
			{
				const bool bEmpty = Stack.Pop();
				if (!bEmpty)
				{
					NewLine(Stack.Num());
				}
				Out += Bracket;
			}

			FString Out;
			TArray<bool> Stack;	   // per open container: no item written yet
			bool bAfterKey = false;
		};

		/** The registry type token of a uasset take; null for GenAnim / Route (USD projections) and unknown classes. */
		const TCHAR* ExportTypeOf(const UTheatreTakeBase& Take)
		{
			if (Take.IsA<UTheatreVCamTake>())
			{
				return TakeTypeToken(ETheatreSceneDataTakeType::VCam);
			}
			if (Take.IsA<UTheatreCameraTake>())
			{
				return TakeTypeToken(ETheatreSceneDataTakeType::Camera);
			}
			if (Take.IsA<UTheatreWaypointTake>())
			{
				return TakeTypeToken(ETheatreSceneDataTakeType::Waypoint);
			}
			if (Take.IsA<UTheatreAnimTake>())
			{
				return TakeTypeToken(ETheatreSceneDataTakeType::Anim);
			}
			return nullptr;
		}

		/** What theatre_py's scene_data._prim_path accepts: "/..." that Sdf parses as a prim path. */
		bool IsAbsolutePrimPath(const FString& Path)
		{
			if (!Path.StartsWith(TEXT("/")))
			{
				return false;
			}
#if USE_USD_SDK
			FScopedUsdAllocs UsdAllocs;
			const std::string Utf8(TCHAR_TO_UTF8(*Path));
			if (!pxr::SdfPath::IsValidPathString(Utf8))
			{
				return false;
			}
			return pxr::SdfPath(Utf8).IsPrimPath();
#else
			return true;
#endif	  // USE_USD_SDK
		}

		FString NormalisedDir(const FString& Dir)
		{
			FString Out = FPaths::ConvertRelativePathToFull(Dir);
			FPaths::NormalizeFilename(Out);
			while (Out.EndsWith(TEXT("/")))
			{
				Out.LeftChopInline(1);
			}
			return Out;
		}

		void WriteSections(FPyJsonWriter& W, const UTheatreTakeBase& Take, const FString& SeqName, const FString& ShotName,
			const FString& ObjectName, TFunctionRef<void(FString)> Note)
		{
			TSet<FString> ShortIds;	   // theatre_py keys a take's sections by the id's first 8 hex digits (sc_<short>)
			int32 Index = INDEX_NONE;
			W.BeginArray();
			Take.ForEachSection([&](const FTheatreSectionBase& Section)
			{
				++Index;
				const FString SectionName = Section.Name.IsNone() ? FString() : Section.Name.ToString();
				if (Section.EndFrame.Value < Section.StartFrame.Value)
				{
					Note(FString::Printf(TEXT("[%s] take %s: section %d '%s' ends (%d) before it starts (%d): left out"),
						*ShotName, *ObjectName, Index, *SectionName, Section.EndFrame.Value, Section.StartFrame.Value));
					return;
				}
				FString Id = Section.SectionId.ToString(EGuidFormats::DigitsWithHyphensLower);
				if (!Section.SectionId.IsValid() || ShortIds.Contains(Id.Left(8)))
				{
					const FString Old = Id;
					Id = FGuid::NewDeterministicGuid(FString::Printf(TEXT("theatre:uasset-export|%s|%s|%s|%d"), *SeqName, *ShotName, *ObjectName, Index))
						.ToString(EGuidFormats::DigitsWithHyphensLower);
					Note(FString::Printf(TEXT("[%s] take %s: section %d '%s' has %s id %s: exported as %s"), *ShotName, *ObjectName, Index, *SectionName,
						Section.SectionId.IsValid() ? TEXT("a repeated") : TEXT("no"), *Old, *Id));
				}
				ShortIds.Add(Id.Left(8));
				W.BeginObject();
				W.Key(TEXT("id"));
				W.String(Id);
				W.Key(TEXT("name"));
				W.String(SectionName);
				W.Key(TEXT("start_frame"));
				W.Int(Section.StartFrame.Value);
				W.Key(TEXT("end_frame"));
				W.Int(Section.EndFrame.Value);
				W.EndObject();
			});
			W.EndArray();
		}

		void WriteTakes(FPyJsonWriter& W, const UTheatreShots& Shot, const FString& SeqName, const FString& ShotName, const FString& SequenceDir,
			TFunctionRef<void(FString)> Note)
		{
			TSet<const UTheatreTakeBase*> SeenTakes;
			TSet<FString> SeenNames;
			W.BeginArray();
			for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Shot.ActorTakes, &Shot.CameraTakes})
			{
				for (const TObjectPtr<UTheatreTakeBase>& Ptr : *List)
				{
					const UTheatreTakeBase* Take = Ptr.Get();
					if (!Take)
					{
						Note(FString::Printf(TEXT("[%s] a null take entry: left out"), *ShotName));
						continue;
					}
					const TCHAR* Type = ExportTypeOf(*Take);
					if (!Type)
					{
						const ETheatreTakeType Kind = Take->GetTakeType();
						if (Kind != ETheatreTakeType::GenAnimTake && Kind != ETheatreTakeType::RouteTake)
						{
							Note(FString::Printf(TEXT("[%s] take %s is a %s, not a camera / vcam / anim / waypoint take: left out"),
								*ShotName, *Take->GetName(), *Take->GetClass()->GetName()));
						}
						continue;
					}
					bool bSeen = false;
					SeenTakes.Add(Take, &bSeen);
					if (bSeen)
					{
						Note(FString::Printf(TEXT("[%s] take %s is listed twice: exported once"), *ShotName, *Take->GetName()));
						continue;
					}
					const FString Prim = Take->GetParentPrimPath();
					if (!IsAbsolutePrimPath(Prim))
					{
						Note(FString::Printf(TEXT("[%s] take %s ('%s') has no valid prim path ('%s'): left out"),
							*ShotName, *Take->GetName(), *Take->GetTakeName().ToString(), *Prim));
						continue;
					}
					FString ObjectName = Take->GetName();
					if (SeenNames.Contains(ObjectName))
					{
						ObjectName = Take->GetPathName();
						Note(FString::Printf(TEXT("[%s] two takes are named %s: the second is exported as %s"), *ShotName, *Take->GetName(), *ObjectName));
					}
					SeenNames.Add(ObjectName);

					FString File = Take->GetTakeFilePath();
					if (File.IsEmpty())
					{
						// Contract: an anim take's file is LastImportedTakeFilePath when TakeFilePath is empty. For a skeletal target
						// that property holds a stringified bool ("True"), never a path: only an absolute path is taken.
						if (const UTheatreAnimTake* Anim = Cast<UTheatreAnimTake>(Take))
						{
							const FString& Last = Anim->GetLastImportedTakeFilePath();
							if (!Last.IsEmpty() && !FPaths::IsRelative(Last))
							{
								File = Last;
							}
						}
					}

					W.BeginObject();
					W.Key(TEXT("uobject_name"));
					W.String(ObjectName);
					W.Key(TEXT("type"));
					W.String(Type);
					W.Key(TEXT("name"));
					W.String(Take->GetTakeName().ToString());	 // "None" for an unnamed take, kept: 4.0.0's reader refuses "" (4.0.1)
					W.Key(TEXT("prim"));
					W.String(Prim);
					W.Key(TEXT("is_camera"));
					W.Bool(Take->GetIsCamera());
					W.Key(TEXT("is_active"));
					W.Bool(Take->IsTakeActive());
					W.Key(TEXT("file"));
					W.String(ExportFilePath(SequenceDir, File));
					W.Key(TEXT("sections"));
					WriteSections(W, *Take, SeqName, ShotName, ObjectName, Note);
					if (const UTheatreWaypointTake* Waypoint = Cast<UTheatreWaypointTake>(Take))
					{
						W.Key(TEXT("authored_files"));
						W.BeginArray();
						for (const FString& Authored : Waypoint->GetAuthoredTakePaths())
						{
							const FString Exported = ExportFilePath(SequenceDir, Authored);
							if (Exported.IsEmpty())
							{
								Note(FString::Printf(TEXT("[%s] waypoint take %s: an empty authored path: left out"), *ShotName, *ObjectName));
								continue;
							}
							W.String(Exported);
						}
						W.EndArray();
					}
					W.EndObject();
				}
			}
			W.EndArray();
		}
	}

	bool IsStorablePrimPath(const FString& Path)
	{
		return IsAbsolutePrimPath(Path);
	}

	FString QuotePythonJsonString(const FString& Value)
	{
		FString Out;
		Out.Reserve(Value.Len() + 2);
		Out += TEXT('"');
		for (const TCHAR C : Value)
		{
			switch (C)
			{
			case TEXT('"'):  Out += TEXT("\\\""); break;
			case TEXT('\\'): Out += TEXT("\\\\"); break;
			case TEXT('\n'): Out += TEXT("\\n"); break;
			case TEXT('\r'): Out += TEXT("\\r"); break;
			case TEXT('\t'): Out += TEXT("\\t"); break;
			case TEXT('\b'): Out += TEXT("\\b"); break;
			case TEXT('\f'): Out += TEXT("\\f"); break;
			default:
				if (static_cast<uint32>(C) < 0x20)
				{
					Out += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(C));
				}
				else
				{
					Out += C;
				}
			}
		}
		Out += TEXT('"');
		return Out;
	}

	FString FormatPythonFloat(double Value)
	{
		if (!std::isfinite(Value))
		{
			return TEXT("0.0");	   // never reached: callers clamp; NaN / inf are not JSON
		}
		if (Value == 0.0)
		{
			return std::signbit(Value) ? TEXT("-0.0") : TEXT("0.0");
		}
		// Shortest round-trip digits (what Python's repr picks), as d[.ddd]e+XX.
		char Buffer[64];
		const std::to_chars_result Result = std::to_chars(Buffer, Buffer + sizeof(Buffer), Value, std::chars_format::scientific);
		if (Result.ec != std::errc())
		{
			return TEXT("0.0");
		}
		const char* It = Buffer;
		const char* const End = Result.ptr;
		FString Sign;
		if (*It == '-')
		{
			Sign = TEXT("-");
			++It;
		}
		FString Digits;
		for (; It < End && *It != 'e'; ++It)
		{
			if (*It != '.')
			{
				Digits += static_cast<TCHAR>(*It);
			}
		}
		int32 Exponent = 0;
		if (It < End)	 // at 'e'
		{
			++It;
			const bool bNegative = It < End && *It == '-';
			if (It < End && (*It == '-' || *It == '+'))
			{
				++It;
			}
			for (; It < End; ++It)
			{
				Exponent = Exponent * 10 + (*It - '0');
			}
			Exponent = bNegative ? -Exponent : Exponent;
		}
		while (Digits.Len() > 1 && Digits.EndsWith(TEXT("0")))
		{
			Digits.LeftChopInline(1);
		}

		// Python's float_repr_style "short": positional when -4 < decimal point <= 16, else exponent (two digits minimum).
		const int32 DecimalPoint = Exponent + 1;
		const int32 NumDigits = Digits.Len();
		if (DecimalPoint > -4 && DecimalPoint <= 16)
		{
			if (DecimalPoint <= 0)
			{
				return Sign + TEXT("0.") + FString::ChrN(-DecimalPoint, TEXT('0')) + Digits;
			}
			if (DecimalPoint >= NumDigits)
			{
				return Sign + Digits + FString::ChrN(DecimalPoint - NumDigits, TEXT('0')) + TEXT(".0");
			}
			return Sign + Digits.Left(DecimalPoint) + TEXT(".") + Digits.RightChop(DecimalPoint);
		}
		const FString Mantissa = NumDigits > 1 ? Digits.Left(1) + TEXT(".") + Digits.RightChop(1) : Digits;
		return Sign + Mantissa + (Exponent < 0 ? TEXT("e-") : TEXT("e+")) + FString::Printf(TEXT("%02d"), FMath::Abs(Exponent));
	}

	FString ExportFilePath(const FString& SequenceDir, const FString& StoredPath)
	{
		const FString Trimmed = StoredPath.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return FString();
		}
		FString Absolute = FPaths::ConvertRelativePathToFull(Trimmed);
		FPaths::NormalizeFilename(Absolute);
		const FString Dir = NormalisedDir(SequenceDir) + TEXT("/");
		if (Dir.Len() > 1 && Absolute.Len() > Dir.Len() && Absolute.StartsWith(Dir, ESearchCase::IgnoreCase))
		{
			return TEXT("./") + Absolute.RightChop(Dir.Len());
		}
		return Absolute;
	}

	FString FindSequenceDir(const FString& Path)
	{
		if (Path.TrimStartAndEnd().IsEmpty())
		{
			return FString();
		}
		FString Dir = NormalisedDir(Path);
		if (!IFileManager::Get().DirectoryExists(*Dir))
		{
			Dir = FPaths::GetPath(Dir);	   // a file: start at its folder
		}
		// theatre_py's find_sequence_dir looks at most 8 levels up.
		for (int32 Level = 0; Level < 8 && !Dir.IsEmpty(); ++Level)
		{
			const FString Name = FPaths::GetCleanFilename(Dir);
			if (!Name.IsEmpty() && IFileManager::Get().FileExists(*(Dir / TEXT("master") / (Name + TEXT("_master.usda")))))
			{
				return Dir;
			}
			const FString Parent = FPaths::GetPath(Dir);
			if (Parent == Dir)
			{
				break;
			}
			Dir = Parent;
		}
		return FString();
	}

	FString BuildUassetExportJson(const UTheatreScene* Scene, const FString& SeqName, const FString& SequenceDir, TArray<FString>* OutNotes, int32* OutNumShots)
	{
		const auto Note = [OutNotes](FString Line)
		{
			if (OutNotes)
			{
				OutNotes->Add(MoveTemp(Line));
			}
		};
		int32 NumShots = 0;
		FPyJsonWriter W;
		W.BeginObject();
		W.Key(TEXT("schema"));
		W.String(UassetExportSchema);
		W.Key(TEXT("sequence"));
		W.String(SeqName);
		W.Key(TEXT("shots"));
		W.BeginArray();
		TSet<FString> ShotNames;
		static const TArray<TObjectPtr<UTheatreShots>> NoShots;
		const TArray<TObjectPtr<UTheatreShots>>& Shots = Scene ? Scene->GetShots() : NoShots;
		for (const TObjectPtr<UTheatreShots>& ShotPtr : Shots)
		{
			const UTheatreShots* Shot = ShotPtr.Get();
			if (!Shot)
			{
				Note(TEXT("a null entry in the scene's Shots list: left out"));
				continue;
			}
			const FString ShotName = Shot->ShotName.IsNone() ? FString() : Shot->ShotName.ToString();
			if (ShotName.IsEmpty())
			{
				Note(FString::Printf(TEXT("shot %s has no ShotName: left out"), *Shot->GetPathName()));
				continue;
			}
			bool bRepeated = false;
			ShotNames.Add(ShotName, &bRepeated);
			if (bRepeated)
			{
				Note(FString::Printf(TEXT("shot %s is listed twice in the scene (%s): the first is exported"), *ShotName, *Shot->GetPathName()));
				continue;
			}
			++NumShots;
			W.BeginObject();
			W.Key(TEXT("name"));
			W.String(ShotName);

			double Duration = static_cast<double>(Shot->ShotDuration);
			if (!std::isfinite(Duration) || Duration < 0.0)
			{
				Note(FString::Printf(TEXT("[%s] ShotDuration %f is not a duration: exported as 0 (report only)"), *ShotName, Duration));
				Duration = 0.0;
			}
			W.Key(TEXT("shot_duration_seconds"));
			W.Float(Duration);

			W.Key(TEXT("shot_prims"));
			W.BeginArray();
			for (const FString& Prim : Shot->ShotPrims)
			{
				if (IsAbsolutePrimPath(Prim))
				{
					W.String(Prim);
				}
				else
				{
					Note(FString::Printf(TEXT("[%s] ShotPrims entry '%s' is not a prim path: left out"), *ShotName, *Prim));
				}
			}
			W.EndArray();

			W.Key(TEXT("active_camera"));
			if (Shot->ActiveCamera.IsEmpty())
			{
				W.Null();
			}
			else if (IsAbsolutePrimPath(Shot->ActiveCamera))
			{
				W.String(Shot->ActiveCamera);
			}
			else
			{
				Note(FString::Printf(TEXT("[%s] ActiveCamera '%s' is not a prim path: exported as none"), *ShotName, *Shot->ActiveCamera));
				W.Null();
			}

			W.Key(TEXT("takes"));
			WriteTakes(W, *Shot, SeqName, ShotName, SequenceDir, Note);
			W.EndObject();
		}
		W.EndArray();
		W.EndObject();
		if (OutNumShots)
		{
			*OutNumShots = NumShots;
		}
		return W.Finish();
	}

	EUassetExportResult ExportUassets(const FString& SequenceDir, const FString& OutFile, FString& OutError, int32* OutNumShots)
	{
		const FString SeqName = FPaths::GetCleanFilename(NormalisedDir(SequenceDir));
		const FString AssetPackage = FString::Printf(TEXT("/Game/sequences/%s/%s_master"), *SeqName, *SeqName);
		if (SeqName.IsEmpty() || !FPackageName::IsValidLongPackageName(AssetPackage))
		{
			OutError = FString::Printf(TEXT("'%s' is not a sequence directory"), *SequenceDir);
			return EUassetExportResult::Failed;
		}
		const FString AssetObject = FString::Printf(TEXT("%s.%s_master"), *AssetPackage, *SeqName);

		// The in-memory scene first (what the timeline shows, possibly not saved yet - an unsaved scene uasset exists only
		// there); else the package on disk. Read only: nothing here modifies, dirties or saves it.
		const UTheatreScene* Scene = FindObject<UTheatreScene>(nullptr, *AssetObject);
		if (!Scene)
		{
			if (!FPackageName::DoesPackageExist(AssetPackage))
			{
				UE_LOG(LogTheatreUassetExport, Log, TEXT("%s: no scene uasset on this machine (%s)."), *SeqName, *AssetPackage);
				return EUassetExportResult::NoUasset;
			}
			Scene = LoadObject<UTheatreScene>(nullptr, *AssetObject);
			if (!Scene)
			{
				OutError = FString::Printf(TEXT("%s exists but its scene (%s) could not be loaded"), *AssetPackage, *AssetObject);
				return EUassetExportResult::Failed;
			}
		}

		TArray<FString> Notes;
		int32 NumShots = 0;
		const FString Json = BuildUassetExportJson(Scene, SeqName, SequenceDir, &Notes, &NumShots);
		for (const FString& Line : Notes)
		{
			UE_LOG(LogTheatreUassetExport, Warning, TEXT("%s export: %s"), *SeqName, *Line);
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutFile), /*Tree*/ true);
		if (!FFileHelper::SaveStringToFile(Json, *OutFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("could not write %s"), *OutFile);
			return EUassetExportResult::Failed;
		}
		UE_LOG(LogTheatreUassetExport, Log, TEXT("%s: exported %d shot(s) from %s to %s (%d note(s))."), *SeqName, NumShots, *AssetPackage, *OutFile, Notes.Num());
		if (OutNumShots)
		{
			*OutNumShots = NumShots;
		}
		return EUassetExportResult::Written;
	}
}
