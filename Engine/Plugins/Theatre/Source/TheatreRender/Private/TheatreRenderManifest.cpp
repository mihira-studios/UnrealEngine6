// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRenderManifest.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TheatreRenderManifest)

namespace
{
	// ------------------------------------------------------------------------------------------------------------
	// Strict reader (ADR 58 §1): every key is either consumed by name or reported as unknown; a missing key or a
	// wrong JSON type is an error naming the full path. Errors accumulate so one run reports everything.
	// ------------------------------------------------------------------------------------------------------------

	const TCHAR* JsonTypeName(EJson Type)
	{
		switch (Type)
		{
		case EJson::None:    return TEXT("nothing");
		case EJson::Null:    return TEXT("null");
		case EJson::String:  return TEXT("string");
		case EJson::Number:  return TEXT("number");
		case EJson::Boolean: return TEXT("boolean");
		case EJson::Array:   return TEXT("array");
		case EJson::Object:  return TEXT("object");
		}
		return TEXT("?");
	}

	void AddError(TArray<FString>& Errors, const FString& Path, const FString& Message)
	{
		Errors.Add(FString::Printf(TEXT("%s: %s"), *Path, *Message));
	}

	bool AsInt32(const TSharedPtr<FJsonValue>& Value, const FString& Path, TArray<FString>& Errors, int32& Out)
	{
		if (Value->Type != EJson::Number)
		{
			AddError(Errors, Path, FString::Printf(TEXT("expected an integer, got %s"), JsonTypeName(Value->Type)));
			return false;
		}
		const double Number = Value->AsNumber();
		if (!FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number)
			|| Number < static_cast<double>(MIN_int32) || Number > static_cast<double>(MAX_int32))
		{
			AddError(Errors, Path, FString::Printf(TEXT("expected an integer in int32 range, got %.17g"), Number));
			return false;
		}
		Out = static_cast<int32>(Number);
		return true;
	}

	class FObjectReader
	{
	public:
		FObjectReader(const TSharedPtr<FJsonObject>& InObject, const FString& InPath, TArray<FString>& InErrors)
			: JsonObject(InObject), Path(InPath), Errors(InErrors)
		{
		}

		void String(const TCHAR* Key, FString& Out)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::String))
			{
				Out = Value->AsString();
			}
		}

		void Bool(const TCHAR* Key, bool& Out)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Boolean))
			{
				Out = Value->AsBool();
			}
		}

		void Number(const TCHAR* Key, double& Out)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Number))
			{
				Out = Value->AsNumber();
			}
		}

		void Int(const TCHAR* Key, int32& Out)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Number))
			{
				AsInt32(Value, KeyPath(Key), Errors, Out);
			}
		}

		void StringArray(const TCHAR* Key, TArray<FString>& Out)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Array))
			{
				const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
				for (int32 Index = 0; Index < Items.Num(); ++Index)
				{
					if (Items[Index]->Type != EJson::String)
					{
						AddError(Errors, FString::Printf(TEXT("%s[%d]"), *KeyPath(Key), Index),
							FString::Printf(TEXT("expected string, got %s"), JsonTypeName(Items[Index]->Type)));
						continue;
					}
					Out.Add(Items[Index]->AsString());
				}
			}
		}

		void Object(const TCHAR* Key, TFunctionRef<void(FObjectReader&)> ReadFields)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Object))
			{
				FObjectReader Child(Value->AsObject(), KeyPath(Key), Errors);
				ReadFields(Child);
				Child.Finish();
			}
		}

		void ObjectArray(const TCHAR* Key, TFunctionRef<void(FObjectReader&)> ReadElement)
		{
			if (const TSharedPtr<FJsonValue> Value = Take(Key, EJson::Array))
			{
				const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
				for (int32 Index = 0; Index < Items.Num(); ++Index)
				{
					const FString ElementPath = FString::Printf(TEXT("%s[%d]"), *KeyPath(Key), Index);
					if (Items[Index]->Type != EJson::Object)
					{
						AddError(Errors, ElementPath, FString::Printf(TEXT("expected object, got %s"), JsonTypeName(Items[Index]->Type)));
						continue;
					}
					FObjectReader Element(Items[Index]->AsObject(), ElementPath, Errors);
					ReadElement(Element);
					Element.Finish();
				}
			}
		}

		/** Reports every key that no reader call consumed. Must be called once all fields are read. */
		void Finish()
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				if (!Consumed.Contains(Pair.Key))
				{
					AddError(Errors, KeyPath(*Pair.Key), TEXT("unknown field (v1 readers are strict)"));
				}
			}
		}

	private:
		FString KeyPath(const TCHAR* Key) const { return FString::Printf(TEXT("%s.%s"), *Path, Key); }

		TSharedPtr<FJsonValue> Take(const TCHAR* Key, EJson Expected)
		{
			Consumed.Add(Key);
			const TSharedPtr<FJsonValue>* Found = JsonObject->Values.Find(Key);
			if (!Found || !Found->IsValid())
			{
				AddError(Errors, KeyPath(Key), TEXT("missing required field"));
				return nullptr;
			}
			if ((*Found)->Type != Expected)
			{
				AddError(Errors, KeyPath(Key), FString::Printf(TEXT("expected %s, got %s"), JsonTypeName(Expected), JsonTypeName((*Found)->Type)));
				return nullptr;
			}
			return *Found;
		}

		TSharedPtr<FJsonObject> JsonObject;
		FString Path;
		TArray<FString>& Errors;
		TSet<FString> Consumed;
	};

	void ReadRange(FObjectReader& Reader, FTheatreRenderFrameRange& Out)
	{
		Reader.Int(TEXT("first"), Out.First);
		Reader.Int(TEXT("last"), Out.Last);
	}

	void ReadManifestFields(FObjectReader& Root, FTheatreRenderManifest& M)
	{
		Root.String(TEXT("renderId"), M.RenderId);
		Root.Object(TEXT("writer"), [&M](FObjectReader& R)
		{
			R.String(TEXT("tool"), M.Writer.Tool);
			R.String(TEXT("pluginVersion"), M.Writer.PluginVersion);
			R.String(TEXT("engineBuild"), M.Writer.EngineBuild);
			R.String(TEXT("writtenUtc"), M.Writer.WrittenUtc);
		});
		Root.Object(TEXT("project"), [&M](FObjectReader& R)
		{
			R.String(TEXT("rootPath"), M.Project.RootPath);
			R.String(TEXT("proj"), M.Project.Proj);
			R.String(TEXT("scope"), M.Project.Scope);
		});
		Root.Object(TEXT("world"), [&M](FObjectReader& R)
		{
			R.String(TEXT("map"), M.World.Map);
			R.String(TEXT("gameMode"), M.World.GameMode);
		});
		Root.Object(TEXT("stage"), [&M](FObjectReader& R)
		{
			R.String(TEXT("rootLayer"), M.Stage.RootLayer);
			R.String(TEXT("clipsLayer"), M.Stage.ClipsLayer);
			R.String(TEXT("clipSet"), M.Stage.ClipSet);
			R.String(TEXT("clipPrimPath"), M.Stage.ClipPrimPath);
			R.Int(TEXT("timeCodesPerSecond"), M.Stage.TimeCodesPerSecond);
			R.Int(TEXT("framesPerSecond"), M.Stage.FramesPerSecond);
			R.StringArray(TEXT("savedLayers"), M.Stage.SavedLayers);
		});
		Root.Object(TEXT("stageActor"), [&M](FObjectReader& R)
		{
			FTheatreRenderManifestStageActor& A = M.StageActor;
			R.StringArray(TEXT("purposes"), A.Purposes);
			R.String(TEXT("materialPurpose"), A.MaterialPurpose);
			R.String(TEXT("renderContext"), A.RenderContext);
			R.String(TEXT("initialLoadSet"), A.InitialLoadSet);
			R.String(TEXT("interpolationType"), A.InterpolationType);
			R.StringArray(TEXT("kindsToCollapse"), A.KindsToCollapse);
			R.Int(TEXT("naniteTriangleThreshold"), A.NaniteTriangleThreshold);
			R.Int(TEXT("subdivisionLevel"), A.SubdivisionLevel);
			R.String(TEXT("geometryCacheImport"), A.GeometryCacheImport);
			R.String(TEXT("rootMotionHandling"), A.RootMotionHandling);
		});
		Root.Object(TEXT("preset"), [&M](FObjectReader& R)
		{
			R.String(TEXT("id"), M.Preset.Id);
			R.String(TEXT("movie"), M.Preset.Movie);
			R.Bool(TEXT("motionBlur"), M.Preset.bMotionBlur);
			R.String(TEXT("toneCurve"), M.Preset.ToneCurve);
			R.String(TEXT("beautyLayerName"), M.Preset.BeautyLayerName);
			R.String(TEXT("depthChannels"), M.Preset.DepthChannels);
			R.String(TEXT("imageFormat"), M.Preset.ImageFormat);
			R.StringArray(TEXT("passes"), M.Preset.Passes);
		});
		Root.ObjectArray(TEXT("shots"), [&M](FObjectReader& R)
		{
			FTheatreRenderManifestShot& S = M.Shots.AddDefaulted_GetRef();
			R.String(TEXT("name"), S.Name);
			R.String(TEXT("shotDir"), S.ShotDir);
			R.Object(TEXT("clip"), [&S](FObjectReader& C)
			{
				C.String(TEXT("assetPath"), S.Clip.AssetPath);
				C.Int(TEXT("index"), S.Clip.Index);
			});
			R.Object(TEXT("stageRange"), [&S](FObjectReader& C) { ReadRange(C, S.StageRange); });
			R.Object(TEXT("localRange"), [&S](FObjectReader& C) { ReadRange(C, S.LocalRange); });
			R.Object(TEXT("camera"), [&S](FObjectReader& C)
			{
				C.String(TEXT("renderPrimPath"), S.Camera.RenderPrimPath);
				C.String(TEXT("sourceActiveCamera"), S.Camera.SourceActiveCamera);
			});
			R.String(TEXT("outputDir"), S.OutputDir);
			R.Object(TEXT("output"), [&S](FObjectReader& O)
			{
				O.Object(TEXT("resolution"), [&S](FObjectReader& Res)
				{
					Res.Int(TEXT("width"), S.Output.Resolution.X);
					Res.Int(TEXT("height"), S.Output.Resolution.Y);
				});
				O.Object(TEXT("resolutionPolicy"), [&S](FObjectReader& P)
				{
					FTheatreRenderManifestResolutionPolicy& Policy = S.Output.ResolutionPolicy;
					P.String(TEXT("mode"), Policy.Mode);
					P.Int(TEXT("anchor"), Policy.Anchor);
					P.Bool(TEXT("roundToEven"), Policy.bRoundToEven);
					P.Number(TEXT("filmbackAspect"), Policy.FilmbackAspect);
				});
			});
		});
	}

	// ------------------------------------------------------------------------------------------------------------
	// Semantic validation (v1).
	// ------------------------------------------------------------------------------------------------------------

	bool OneOf(const FString& Value, std::initializer_list<const TCHAR*> Allowed)
	{
		for (const TCHAR* Token : Allowed)
		{
			if (Value.Equals(Token, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	FString JoinTokens(std::initializer_list<const TCHAR*> Allowed)
	{
		FString Joined;
		for (const TCHAR* Token : Allowed)
		{
			Joined += Joined.IsEmpty() ? FString(Token) : FString::Printf(TEXT(" | %s"), Token);
		}
		return Joined;
	}

	void RequireToken(TArray<FString>& Errors, const FString& Path, const FString& Value, std::initializer_list<const TCHAR*> Allowed)
	{
		if (!OneOf(Value, Allowed))
		{
			AddError(Errors, Path, FString::Printf(TEXT("'%s' is not one of %s"), *Value, *JoinTokens(Allowed)));
		}
	}

	void RequireExact(TArray<FString>& Errors, const FString& Path, const FString& Value, const TCHAR* Expected, const TCHAR* Why)
	{
		if (!Value.Equals(Expected, ESearchCase::CaseSensitive))
		{
			AddError(Errors, Path, FString::Printf(TEXT("'%s' must be '%s' (%s)"), *Value, Expected, Why));
		}
	}

	void RequireNonEmpty(TArray<FString>& Errors, const FString& Path, const FString& Value)
	{
		if (Value.IsEmpty())
		{
			AddError(Errors, Path, TEXT("must not be empty"));
		}
	}

	/** A forward-slash path relative to project.rootPath that cannot escape it. Returns its segments when valid. */
	bool ParseRelativePath(TArray<FString>& Errors, const FString& Path, const FString& Value, TArray<FString>& OutSegments)
	{
		OutSegments.Reset();
		if (Value.IsEmpty())
		{
			AddError(Errors, Path, TEXT("must not be empty"));
			return false;
		}
		if (Value.Contains(TEXT("\\")))
		{
			AddError(Errors, Path, FString::Printf(TEXT("'%s' must use forward slashes"), *Value));
			return false;
		}
		if (Value.StartsWith(TEXT("/")) || (Value.Len() >= 2 && Value[1] == TEXT(':')))
		{
			AddError(Errors, Path, FString::Printf(TEXT("'%s' must be relative to project.rootPath"), *Value));
			return false;
		}
		Value.ParseIntoArray(OutSegments, TEXT("/"), /*InCullEmpty*/ false);
		for (const FString& Segment : OutSegments)
		{
			if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT(".."))
			{
				AddError(Errors, Path, FString::Printf(TEXT("'%s' has an empty, '.' or '..' segment (path escape)"), *Value));
				OutSegments.Reset();
				return false;
			}
		}
		return true;
	}

	bool IsVersionSegment(const FString& Segment)
	{
		if (Segment.Len() < 4 || Segment[0] != TEXT('v'))
		{
			return false;
		}
		for (int32 Index = 1; Index < Segment.Len(); ++Index)
		{
			if (!FChar::IsDigit(Segment[Index]))
			{
				return false;
			}
		}
		return true;
	}

	void ValidateShot(const FTheatreRenderManifest& M, const FString& Seq, int32 ShotIndex, TArray<FString>& Errors)
	{
		const FTheatreRenderManifestShot& S = M.Shots[ShotIndex];
		const FString P = FString::Printf(TEXT("$.shots[%d]"), ShotIndex);

		RequireNonEmpty(Errors, P + TEXT(".name"), S.Name);

		TArray<FString> Segments;
		if (ParseRelativePath(Errors, P + TEXT(".shotDir"), S.ShotDir, Segments) && !Seq.IsEmpty() && !S.Name.IsEmpty())
		{
			const FString Expected = FString::Printf(TEXT("%s/publish/sequences/%s/%s"), *M.Project.Proj, *Seq, *S.Name);
			if (S.ShotDir != Expected)
			{
				AddError(Errors, P + TEXT(".shotDir"), FString::Printf(TEXT("'%s' must be '%s'"), *S.ShotDir, *Expected));
			}
		}

		// v3: a user-chosen render folder, written absolute: {folder}/{seq}/{shot}/v\d{3,}, forward slashes, no escape.
		if (TheatreRender::IsAbsoluteOutputDir(S.OutputDir))
		{
			TArray<FString> AbsSegments;
			S.OutputDir.ParseIntoArray(AbsSegments, TEXT("/"), /*InCullEmpty*/ true);
			bool bSegmentsOk = !S.OutputDir.Contains(TEXT("\\"));
			for (const FString& Segment : AbsSegments)
			{
				bSegmentsOk &= Segment != TEXT(".") && Segment != TEXT("..");
			}
			const int32 N = AbsSegments.Num();
			const bool bShapeOk = bSegmentsOk && N >= 4 && !Seq.IsEmpty() && AbsSegments[N - 3] == Seq && AbsSegments[N - 2] == S.Name
				&& IsVersionSegment(AbsSegments[N - 1]);
			if (!bShapeOk)
			{
				AddError(Errors, P + TEXT(".outputDir"), FString::Printf(TEXT("'%s' must be an absolute forward-slash {folder}/%s/%s/v###"),
					*S.OutputDir, *Seq, *S.Name));
			}
		}
		// ADR 59 (Q9): exactly {proj}/renders/{seq}/{shot}/v\d{3,}; never under publish/ or the shot dir.
		else if (ParseRelativePath(Errors, P + TEXT(".outputDir"), S.OutputDir, Segments) && !Seq.IsEmpty() && !S.Name.IsEmpty())
		{
			const bool bShapeOk = Segments.Num() == 5 && Segments[0] == M.Project.Proj && Segments[1] == TEXT("renders")
				&& Segments[2] == Seq && Segments[3] == S.Name && IsVersionSegment(Segments[4]);
			if (!bShapeOk)
			{
				AddError(Errors, P + TEXT(".outputDir"), FString::Printf(TEXT("'%s' must be exactly %s/renders/%s/%s/v### (ADR 59)"),
					*S.OutputDir, *M.Project.Proj, *Seq, *S.Name));
			}
		}

		RequireNonEmpty(Errors, P + TEXT(".clip.assetPath"), S.Clip.AssetPath);
		if (S.Clip.Index < 0)
		{
			AddError(Errors, P + TEXT(".clip.index"), FString::Printf(TEXT("%d is negative"), S.Clip.Index));
		}

		// Ranges: inclusive, ordered, and the two time bases differ by one constant offset (clip-times slope exactly 1).
		if (S.StageRange.First > S.StageRange.Last)
		{
			AddError(Errors, P + TEXT(".stageRange"), FString::Printf(TEXT("first %d > last %d"), S.StageRange.First, S.StageRange.Last));
		}
		if (S.LocalRange.First > S.LocalRange.Last)
		{
			AddError(Errors, P + TEXT(".localRange"), FString::Printf(TEXT("first %d > last %d"), S.LocalRange.First, S.LocalRange.Last));
		}
		if (S.LocalRange.First - S.StageRange.First != S.LocalRange.Last - S.StageRange.Last)
		{
			AddError(Errors, P + TEXT(".localRange"), FString::Printf(
				TEXT("offset to stageRange differs at first (%d) and last (%d); clip times must have slope exactly 1"),
				S.LocalRange.First - S.StageRange.First, S.LocalRange.Last - S.StageRange.Last));
		}

		if (!S.Camera.RenderPrimPath.StartsWith(TEXT("/")))
		{
			AddError(Errors, P + TEXT(".camera.renderPrimPath"), FString::Printf(TEXT("'%s' is not an absolute prim path"), *S.Camera.RenderPrimPath));
		}
		if (!S.Camera.SourceActiveCamera.StartsWith(TEXT("/")))
		{
			AddError(Errors, P + TEXT(".camera.sourceActiveCamera"), FString::Printf(TEXT("'%s' is not an absolute prim path"), *S.Camera.SourceActiveCamera));
		}

		// Resolution: validated, never recomputed from the aspect (ADR 58 §3, Q8').
		const FIntPoint Res = S.Output.Resolution;
		const FTheatreRenderManifestResolutionPolicy& Policy = S.Output.ResolutionPolicy;
		if (Res.X <= 0 || Res.Y <= 0)
		{
			AddError(Errors, P + TEXT(".output.resolution"), FString::Printf(TEXT("%d x %d is not positive"), Res.X, Res.Y));
		}
		else if (Policy.bRoundToEven && (Res.X % 2 != 0 || Res.Y % 2 != 0))
		{
			AddError(Errors, P + TEXT(".output.resolution"), FString::Printf(TEXT("%d x %d is odd while resolutionPolicy.roundToEven is true"), Res.X, Res.Y));
		}
		RequireToken(Errors, P + TEXT(".output.resolutionPolicy.mode"), Policy.Mode, { TEXT("fitWidth"), TEXT("fitHeight"), TEXT("explicit") });
		if (!FMath::IsFinite(Policy.FilmbackAspect) || Policy.FilmbackAspect <= 0.0)
		{
			AddError(Errors, P + TEXT(".output.resolutionPolicy.filmbackAspect"), FString::Printf(TEXT("%f is not a positive number"), Policy.FilmbackAspect));
		}
	}
}

bool TheatreRender::ParseManifest(const FString& JsonText, FTheatreRenderManifest& OutManifest, TArray<FString>& OutErrors)
{
	OutManifest = FTheatreRenderManifest();
	const int32 ErrorsBefore = OutErrors.Num();

	TSharedPtr<FJsonObject> RootObject;
	const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid())
	{
		AddError(OutErrors, TEXT("$"), FString::Printf(TEXT("not a JSON object (%s)"), *JsonReader->GetErrorMessage()));
		return false;
	}

	// Version first: a reader must not interpret the rest of a version it does not know.
	{
		const TSharedPtr<FJsonValue>* Version = RootObject->Values.Find(TEXT("manifestVersion"));
		int32 VersionValue = 0;
		if (!Version || !Version->IsValid())
		{
			AddError(OutErrors, TEXT("$.manifestVersion"), TEXT("missing required field"));
			return false;
		}
		if (!AsInt32(*Version, TEXT("$.manifestVersion"), OutErrors, VersionValue))
		{
			return false;
		}
		if (VersionValue != FTheatreRenderManifest::CurrentVersion)
		{
			AddError(OutErrors, TEXT("$.manifestVersion"), FString::Printf(TEXT("version %d is not supported (this reader reads %d only)"),
				VersionValue, FTheatreRenderManifest::CurrentVersion));
			return false;
		}
		OutManifest.ManifestVersion = VersionValue;
	}

	FObjectReader Root(RootObject, TEXT("$"), OutErrors);
	int32 IgnoredVersion = 0;
	Root.Int(TEXT("manifestVersion"), IgnoredVersion);   // consumed above; marks the key as known
	ReadManifestFields(Root, OutManifest);
	Root.Finish();

	if (OutErrors.Num() != ErrorsBefore)
	{
		return false;   // structural errors make semantic checks noise
	}
	return ValidateManifest(OutManifest, OutErrors);
}

bool TheatreRender::LoadManifestFile(const FString& FilePath, FTheatreRenderManifest& OutManifest, TArray<FString>& OutErrors)
{
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *FilePath))
	{
		AddError(OutErrors, TEXT("$"), FString::Printf(TEXT("cannot read manifest file '%s'"), *FilePath));
		return false;
	}
	return ParseManifest(JsonText, OutManifest, OutErrors);
}

FString TheatreRender::GetSequenceName(const FTheatreRenderManifest& Manifest)
{
	// {proj}/publish/sequences/{seq}/{seq}_scene.usda
	TArray<FString> Segments;
	Manifest.Stage.RootLayer.ParseIntoArray(Segments, TEXT("/"), /*InCullEmpty*/ false);
	if (Segments.Num() != 5 || Segments[1] != TEXT("publish") || Segments[2] != TEXT("sequences"))
	{
		return FString();
	}
	const FString& Seq = Segments[3];
	return !Seq.IsEmpty() && Segments[4] == Seq + TEXT("_scene.usda") ? Seq : FString();
}

bool TheatreRender::ValidateManifest(const FTheatreRenderManifest& M, TArray<FString>& OutErrors)
{
	const int32 ErrorsBefore = OutErrors.Num();

	if (M.ManifestVersion != FTheatreRenderManifest::CurrentVersion)
	{
		AddError(OutErrors, TEXT("$.manifestVersion"), FString::Printf(TEXT("%d is not %d"), M.ManifestVersion, FTheatreRenderManifest::CurrentVersion));
	}
	RequireNonEmpty(OutErrors, TEXT("$.renderId"), M.RenderId);

	// project
	if (M.Project.RootPath.IsEmpty() || FPaths::IsRelative(M.Project.RootPath) || M.Project.RootPath.Contains(TEXT("\\")))
	{
		AddError(OutErrors, TEXT("$.project.rootPath"), FString::Printf(TEXT("'%s' must be an absolute forward-slash path"), *M.Project.RootPath));
	}
	RequireNonEmpty(OutErrors, TEXT("$.project.proj"), M.Project.Proj);
	RequireNonEmpty(OutErrors, TEXT("$.project.scope"), M.Project.Scope);

	// world (Q6; the no-pawn game mode is mandatory)
	if (!M.World.Map.StartsWith(TEXT("/")))
	{
		AddError(OutErrors, TEXT("$.world.map"), FString::Printf(TEXT("'%s' is not a long package name"), *M.World.Map));
	}
	RequireNonEmpty(OutErrors, TEXT("$.world.gameMode"), M.World.GameMode);

	// stage
	TArray<FString> Segments;
	const FString Seq = GetSequenceName(M);
	if (ParseRelativePath(OutErrors, TEXT("$.stage.rootLayer"), M.Stage.RootLayer, Segments)
		&& (Seq.IsEmpty() || Segments[0] != M.Project.Proj))
	{
		AddError(OutErrors, TEXT("$.stage.rootLayer"), FString::Printf(TEXT("'%s' must be %s/publish/sequences/{seq}/{seq}_scene.usda"),
			*M.Stage.RootLayer, *M.Project.Proj));
	}
	if (ParseRelativePath(OutErrors, TEXT("$.stage.clipsLayer"), M.Stage.ClipsLayer, Segments)
		&& FPaths::GetPath(M.Stage.ClipsLayer) != FPaths::GetPath(M.Stage.RootLayer))
	{
		AddError(OutErrors, TEXT("$.stage.clipsLayer"), FString::Printf(TEXT("'%s' must sit beside stage.rootLayer"), *M.Stage.ClipsLayer));
	}
	RequireNonEmpty(OutErrors, TEXT("$.stage.clipSet"), M.Stage.ClipSet);
	if (!M.Stage.ClipPrimPath.StartsWith(TEXT("/")))
	{
		AddError(OutErrors, TEXT("$.stage.clipPrimPath"), FString::Printf(TEXT("'%s' is not an absolute prim path"), *M.Stage.ClipPrimPath));
	}
	if (M.Stage.TimeCodesPerSecond != 24 || M.Stage.FramesPerSecond != 24)
	{
		AddError(OutErrors, TEXT("$.stage"), FString::Printf(TEXT("timeCodesPerSecond %d / framesPerSecond %d: v1 requires 24 / 24 (V8)"),
			M.Stage.TimeCodesPerSecond, M.Stage.FramesPerSecond));
	}
	for (int32 Index = 0; Index < M.Stage.SavedLayers.Num(); ++Index)
	{
		ParseRelativePath(OutErrors, FString::Printf(TEXT("$.stage.savedLayers[%d]"), Index), M.Stage.SavedLayers[Index], Segments);
	}

	// stageActor (USD tokens, ADR 58 §3)
	const FTheatreRenderManifestStageActor& A = M.StageActor;
	if (!A.Purposes.Contains(TEXT("default")))
	{
		AddError(OutErrors, TEXT("$.stageActor.purposes"), TEXT("must contain 'default'"));
	}
	for (int32 Index = 0; Index < A.Purposes.Num(); ++Index)
	{
		RequireToken(OutErrors, FString::Printf(TEXT("$.stageActor.purposes[%d]"), Index), A.Purposes[Index],
			{ TEXT("default"), TEXT("proxy"), TEXT("render"), TEXT("guide") });
	}
	for (int32 Index = 0; Index < A.KindsToCollapse.Num(); ++Index)
	{
		RequireToken(OutErrors, FString::Printf(TEXT("$.stageActor.kindsToCollapse[%d]"), Index), A.KindsToCollapse[Index],
			{ TEXT("model"), TEXT("component"), TEXT("group"), TEXT("assembly"), TEXT("subcomponent") });
	}
	RequireToken(OutErrors, TEXT("$.stageActor.initialLoadSet"), A.InitialLoadSet, { TEXT("loadAll"), TEXT("loadNone") });
	RequireToken(OutErrors, TEXT("$.stageActor.interpolationType"), A.InterpolationType, { TEXT("linear"), TEXT("held") });
	RequireToken(OutErrors, TEXT("$.stageActor.geometryCacheImport"), A.GeometryCacheImport, { TEXT("never"), TEXT("onLoad"), TEXT("onSave") });
	RequireToken(OutErrors, TEXT("$.stageActor.rootMotionHandling"), A.RootMotionHandling,
		{ TEXT("noAdditionalRootMotion"), TEXT("useMotionFromSkelRoot"), TEXT("useMotionFromSkeleton") });
	if (A.NaniteTriangleThreshold < 0)
	{
		AddError(OutErrors, TEXT("$.stageActor.naniteTriangleThreshold"), TEXT("must not be negative"));
	}
	if (A.SubdivisionLevel < 0)
	{
		AddError(OutErrors, TEXT("$.stageActor.subdivisionLevel"), TEXT("must not be negative"));
	}

	// preset (fixed by theatre.shot.v1: self-description, not knobs)
	RequireExact(OutErrors, TEXT("$.preset.id"), M.Preset.Id, PresetIdV1, TEXT("the only v1 preset"));
	RequireToken(OutErrors, TEXT("$.preset.movie"), M.Preset.Movie, { TEXT("none"), TEXT("h264"), TEXT("prores") });
	RequireExact(OutErrors, TEXT("$.preset.toneCurve"), M.Preset.ToneCurve, TEXT("disabled"), TEXT("v1 beauty is scene-linear"));
	RequireExact(OutErrors, TEXT("$.preset.beautyLayerName"), M.Preset.BeautyLayerName, TEXT("beauty"), TEXT("fixed by theatre.shot.v1"));
	RequireExact(OutErrors, TEXT("$.preset.depthChannels"), M.Preset.DepthChannels, TEXT("Z"), TEXT("fixed by theatre.shot.v1"));
	RequireToken(OutErrors, TEXT("$.preset.imageFormat"), M.Preset.ImageFormat, { TEXT("exr"), TEXT("png") });
	if (M.Preset.Passes.IsEmpty())
	{
		AddError(OutErrors, TEXT("$.preset.passes"), TEXT("must name at least one pass"));
	}
	else
	{
		// A subset of the known passes, in canonical order (so the same choice always writes the same bytes).
		const TArray<FString> Known = AllPasses();
		int32 Previous = -1;
		for (int32 Index = 0; Index < M.Preset.Passes.Num(); ++Index)
		{
			const int32 Position = Known.IndexOfByKey(M.Preset.Passes[Index]);
			if (Position == INDEX_NONE)
			{
				AddError(OutErrors, FString::Printf(TEXT("$.preset.passes[%d]"), Index), FString::Printf(TEXT("'%s' is not one of beauty, depth, normal, mattes"), *M.Preset.Passes[Index]));
			}
			else if (Position <= Previous)
			{
				AddError(OutErrors, FString::Printf(TEXT("$.preset.passes[%d]"), Index), TEXT("passes must be unique and in the order beauty, depth, normal, mattes"));
			}
			else
			{
				Previous = Position;
			}
		}
	}

	// shots
	if (M.Shots.IsEmpty())
	{
		AddError(OutErrors, TEXT("$.shots"), TEXT("must name at least one shot"));
	}
	TSet<FString> Names;
	TSet<FString> AssetPaths;
	TSet<int32> ClipIndices;
	for (int32 Index = 0; Index < M.Shots.Num(); ++Index)
	{
		const FTheatreRenderManifestShot& S = M.Shots[Index];
		ValidateShot(M, Seq, Index, OutErrors);
		bool bAlreadyInSet = false;
		Names.Add(S.Name, &bAlreadyInSet);
		if (bAlreadyInSet)
		{
			AddError(OutErrors, FString::Printf(TEXT("$.shots[%d].name"), Index), FString::Printf(TEXT("'%s' is listed twice"), *S.Name));
		}
		AssetPaths.Add(S.Clip.AssetPath, &bAlreadyInSet);
		if (bAlreadyInSet)
		{
			AddError(OutErrors, FString::Printf(TEXT("$.shots[%d].clip.assetPath"), Index), FString::Printf(TEXT("'%s' is used by another shot"), *S.Clip.AssetPath));
		}
		ClipIndices.Add(S.Clip.Index, &bAlreadyInSet);
		if (bAlreadyInSet)
		{
			AddError(OutErrors, FString::Printf(TEXT("$.shots[%d].clip.index"), Index), FString::Printf(TEXT("%d is used by another shot"), S.Clip.Index));
		}
	}

	return OutErrors.Num() == ErrorsBefore;
}

FString TheatreRender::WriteManifest(const FTheatreRenderManifest& M)
{
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> W = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);

	auto WriteStrings = [&W](const TCHAR* Key, const TArray<FString>& Values)
	{
		W->WriteArrayStart(Key);
		for (const FString& Value : Values)
		{
			W->WriteValue(Value);
		}
		W->WriteArrayEnd();
	};
	auto WriteRange = [&W](const TCHAR* Key, const FTheatreRenderFrameRange& Range)
	{
		W->WriteObjectStart(Key);
		W->WriteValue(TEXT("first"), Range.First);
		W->WriteValue(TEXT("last"), Range.Last);
		W->WriteObjectEnd();
	};

	// Key order follows ADR 58 §2.
	W->WriteObjectStart();
	W->WriteValue(TEXT("manifestVersion"), M.ManifestVersion);
	W->WriteValue(TEXT("renderId"), M.RenderId);

	W->WriteObjectStart(TEXT("writer"));
	W->WriteValue(TEXT("tool"), M.Writer.Tool);
	W->WriteValue(TEXT("pluginVersion"), M.Writer.PluginVersion);
	W->WriteValue(TEXT("engineBuild"), M.Writer.EngineBuild);
	W->WriteValue(TEXT("writtenUtc"), M.Writer.WrittenUtc);
	W->WriteObjectEnd();

	W->WriteObjectStart(TEXT("project"));
	W->WriteValue(TEXT("rootPath"), M.Project.RootPath);
	W->WriteValue(TEXT("proj"), M.Project.Proj);
	W->WriteValue(TEXT("scope"), M.Project.Scope);
	W->WriteObjectEnd();

	W->WriteObjectStart(TEXT("world"));
	W->WriteValue(TEXT("map"), M.World.Map);
	W->WriteValue(TEXT("gameMode"), M.World.GameMode);
	W->WriteObjectEnd();

	W->WriteObjectStart(TEXT("stage"));
	W->WriteValue(TEXT("rootLayer"), M.Stage.RootLayer);
	W->WriteValue(TEXT("clipsLayer"), M.Stage.ClipsLayer);
	W->WriteValue(TEXT("clipSet"), M.Stage.ClipSet);
	W->WriteValue(TEXT("clipPrimPath"), M.Stage.ClipPrimPath);
	W->WriteValue(TEXT("timeCodesPerSecond"), M.Stage.TimeCodesPerSecond);
	W->WriteValue(TEXT("framesPerSecond"), M.Stage.FramesPerSecond);
	WriteStrings(TEXT("savedLayers"), M.Stage.SavedLayers);
	W->WriteObjectEnd();

	const FTheatreRenderManifestStageActor& A = M.StageActor;
	W->WriteObjectStart(TEXT("stageActor"));
	WriteStrings(TEXT("purposes"), A.Purposes);
	W->WriteValue(TEXT("materialPurpose"), A.MaterialPurpose);
	W->WriteValue(TEXT("renderContext"), A.RenderContext);
	W->WriteValue(TEXT("initialLoadSet"), A.InitialLoadSet);
	W->WriteValue(TEXT("interpolationType"), A.InterpolationType);
	WriteStrings(TEXT("kindsToCollapse"), A.KindsToCollapse);
	W->WriteValue(TEXT("naniteTriangleThreshold"), A.NaniteTriangleThreshold);
	W->WriteValue(TEXT("subdivisionLevel"), A.SubdivisionLevel);
	W->WriteValue(TEXT("geometryCacheImport"), A.GeometryCacheImport);
	W->WriteValue(TEXT("rootMotionHandling"), A.RootMotionHandling);
	W->WriteObjectEnd();

	W->WriteObjectStart(TEXT("preset"));
	W->WriteValue(TEXT("id"), M.Preset.Id);
	W->WriteValue(TEXT("movie"), M.Preset.Movie);
	W->WriteValue(TEXT("motionBlur"), M.Preset.bMotionBlur);
	W->WriteValue(TEXT("toneCurve"), M.Preset.ToneCurve);
	W->WriteValue(TEXT("beautyLayerName"), M.Preset.BeautyLayerName);
	W->WriteValue(TEXT("depthChannels"), M.Preset.DepthChannels);
	W->WriteValue(TEXT("imageFormat"), M.Preset.ImageFormat);
	WriteStrings(TEXT("passes"), M.Preset.Passes);
	W->WriteObjectEnd();

	W->WriteArrayStart(TEXT("shots"));
	for (const FTheatreRenderManifestShot& S : M.Shots)
	{
		W->WriteObjectStart();
		W->WriteValue(TEXT("name"), S.Name);
		W->WriteValue(TEXT("shotDir"), S.ShotDir);
		W->WriteObjectStart(TEXT("clip"));
		W->WriteValue(TEXT("assetPath"), S.Clip.AssetPath);
		W->WriteValue(TEXT("index"), S.Clip.Index);
		W->WriteObjectEnd();
		WriteRange(TEXT("stageRange"), S.StageRange);
		WriteRange(TEXT("localRange"), S.LocalRange);
		W->WriteObjectStart(TEXT("camera"));
		W->WriteValue(TEXT("renderPrimPath"), S.Camera.RenderPrimPath);
		W->WriteValue(TEXT("sourceActiveCamera"), S.Camera.SourceActiveCamera);
		W->WriteObjectEnd();
		W->WriteValue(TEXT("outputDir"), S.OutputDir);
		W->WriteObjectStart(TEXT("output"));
		W->WriteObjectStart(TEXT("resolution"));
		W->WriteValue(TEXT("width"), S.Output.Resolution.X);
		W->WriteValue(TEXT("height"), S.Output.Resolution.Y);
		W->WriteObjectEnd();
		W->WriteObjectStart(TEXT("resolutionPolicy"));
		W->WriteValue(TEXT("mode"), S.Output.ResolutionPolicy.Mode);
		W->WriteValue(TEXT("anchor"), S.Output.ResolutionPolicy.Anchor);
		W->WriteValue(TEXT("roundToEven"), S.Output.ResolutionPolicy.bRoundToEven);
		W->WriteValue(TEXT("filmbackAspect"), S.Output.ResolutionPolicy.FilmbackAspect);
		W->WriteObjectEnd();
		W->WriteObjectEnd();
		W->WriteObjectEnd();
	}
	W->WriteArrayEnd();

	W->WriteObjectEnd();
	W->Close();
	return Out;
}
