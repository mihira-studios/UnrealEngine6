// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// SPIKE - doc 53 Phase B, the OW4 root-motion gate. Proves a baked root-motion SkelAnimation cache,
// written by UE's own exporter, reads back through the STAGE ACTOR visible and correctly placed for the
// whole path. Every console command here is LEAD-RUN: agents never execute them (they write live files).
//
//   Theatre.GenAnim.ReadbackSpike.Record <slotPrimPath> <cacheOutPath> <seconds> x1 y1 z1 s1 [x2 y2 z2 s2 ...]
//   Theatre.GenAnim.ReadbackSpike.Verify [frameStep=1]
//   Theatre.GenAnim.ReadbackSpike.Restore
//   Theatre.GenAnim.RegistryProbe.Arm <primPathPrefix>
//   Theatre.GenAnim.RegistryProbe.Read <primPath> <attrName> [layerPath]
//   Theatre.GenAnim.RegistryProbe.Disarm
//
// SAFETY. Refuses any path with an `sq01` component (C:\projects\bb3\publish\sequences\sq01 is sacrosanct),
// any cache path not inside <shot>/takes/**/genanim_readback_spike/, an existing cache, a non-empty spike
// folder, a lay layer that is dirty in memory (C++ OR Python registry), and a second run before Restore.
// The lay is backed up byte-for-byte BEFORE activation; Restore puts those bytes back if the D8
// deactivation did not already, and deletes only the spike folder.
//
// Throwaway harness around a production-intended writer (TheatreGenAnimCacheWriter). Delete once doc 53
// has consumed the answer.
// =====================================================================================

#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Blocking/TheatreGenAnimRecordHooks.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IPythonScriptPlugin.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TheatreStageSettings.h"
#include "TheatreStatics.h"
#include "USDAssetUserData.h"
#include "USDListener.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK && WITH_EDITOR

#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/errorMark.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/base/vt/dictionary.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreReadbackSpike, Log, All);

namespace TheatreGenAnimReadbackSpike
{
	using namespace TheatreGenAnim;

	static constexpr float GRecordHz = 72.0f;            // doc 51 D16(11): FApp fixed dt 1/72, k = 3 substeps per 24 fps frame
	static constexpr double GGateCm = 0.1;               // doc 53 section 12 gate
	static const TCHAR* GSpikeFolderName = TEXT("genanim_readback_spike");

	static FString SpikeDir()   { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("readback")); }
	static FString StatePath()  { return FPaths::Combine(SpikeDir(), TEXT("state.json")); }
	static FString ExpectedPath() { return FPaths::Combine(SpikeDir(), TEXT("expected.csv")); }

	// ---------------------------------------------------------------------------------------------------------------
	// Paths & guards
	// ---------------------------------------------------------------------------------------------------------------

	static FString NormalizePath(const FString& In)
	{
		FString P = FPaths::ConvertRelativePathToFull(In);
		FPaths::NormalizeFilename(P);
		FPaths::CollapseRelativeDirectories(P);
		FPaths::RemoveDuplicateSlashes(P);
		return P;
	}

	/** True if any '/'-separated component is "sq01" or starts with "sq01_" (files like sq01_sh010_lay_v001.usda). */
	static bool TouchesSq01(const FString& PathOrPrim)
	{
		TArray<FString> Parts;
		PathOrPrim.Replace(TEXT("\\"), TEXT("/")).ParseIntoArray(Parts, TEXT("/"), /*InCullEmpty=*/true);
		for (const FString& Part : Parts)
		{
			if (Part.Equals(TEXT("sq01"), ESearchCase::IgnoreCase) || Part.StartsWith(TEXT("sq01_"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static bool RefuseSq01(const TCHAR* What, const FString& Value)
	{
		if (TouchesSq01(Value))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: %s '%s' is under sq01 - sq01 is sacrosanct."), What, *Value);
			return true;
		}
		return false;
	}

	/** Paths are embedded in Python r'' literals; a quote could break out. */
	static bool SafeForPython(const FString& Path)
	{
		return !Path.Contains(TEXT("'")) && !Path.Contains(TEXT("\"")) && !Path.Contains(TEXT("\n"));
	}

	static AUsdStageActor* FindStageActor(UWorld* World)
	{
		AUsdStageActor* Found = nullptr;
		int32 Count = 0;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (static_cast<const AUsdStageActor*>(*It)->GetUsdStage())
			{
				Found = *It;
				++Count;
			}
		}
		if (Count != 1)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("Expected exactly one AUsdStageActor with an open stage, found %d."), Count);
			return nullptr;
		}
		return Found;
	}

	static UWorld* EditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	/** The shot's lay layer: the root layer's one sublayer named *_lay_v###.usd* that is not the edits layer. */
	static FString ResolveLayPath(const UE::FUsdStage& Stage)
	{
		const UE::FSdfLayer Root = Stage.GetRootLayer();
		TArray<FString> Hits;
		for (const FString& Sub : Root.GetSubLayerPaths())
		{
			const FString Abs = NormalizePath(UE::FSdfLayerUtils::SdfComputeAssetPathRelativeToLayer(Root, *Sub));
			const FString Name = FPaths::GetCleanFilename(Abs);
			if (Name.Contains(TEXT("_lay_v")) && !Name.Contains(TEXT("_edits")))
			{
				Hits.Add(Abs);
			}
		}
		if (Hits.Num() != 1)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("Root layer %s has %d lay sublayer candidates (need exactly 1). Is a SHOT root open?"),
				*Root.GetRealPath(), Hits.Num());
			return FString();
		}
		return Hits[0];
	}

	static FString ToFwd(const FString& P)
	{
		return P.Replace(TEXT("\\"), TEXT("/"));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Registry helpers (C++ side via pxr, Python side via the editor's embedded interpreter)
	// ---------------------------------------------------------------------------------------------------------------

	struct FCppLayerInfo
	{
		bool bLoaded = false;
		bool bDirty = false;
		FString Identifier;
		FString Comment;
		FString Nonce;
	};

	static FCppLayerInfo CppLayer(const FString& Path)
	{
		FCppLayerInfo Info;
		FScopedUsdAllocs UsdAllocs;
		pxr::TfErrorMark Mark; // Find() on an unloaded layer may post an error; this is a probe, not a failure
		const pxr::SdfLayerHandle Layer = pxr::SdfLayer::Find(std::string(TCHAR_TO_UTF8(*ToFwd(Path))));
		Mark.Clear();
		if (Layer)
		{
			Info.bLoaded = true;
			Info.bDirty = Layer->IsDirty();
			Info.Identifier = UTF8_TO_TCHAR(Layer->GetIdentifier().c_str());
			Info.Comment = UTF8_TO_TCHAR(Layer->GetComment().c_str());
			const pxr::VtDictionary Data = Layer->GetCustomLayerData();
			const auto It = Data.find("theatre:probeNonce");
			if (It != Data.end())
			{
				Info.Nonce = UTF8_TO_TCHAR(pxr::TfStringify(It->second).c_str());
			}
		}
		return Info;
	}

	static bool CppReloadIfLoaded(const FString& Path, FString& OutWhat)
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::TfErrorMark Mark;
		const pxr::SdfLayerHandle Layer = pxr::SdfLayer::Find(std::string(TCHAR_TO_UTF8(*ToFwd(Path))));
		Mark.Clear();
		if (!Layer)
		{
			OutWhat = TEXT("not loaded");
			return true;
		}
		const bool bOk = Layer->Reload(/*force=*/true);
		OutWhat = bOk ? TEXT("reloaded from disk") : TEXT("RELOAD FAILED");
		return bOk;
	}

	static bool PyEval(const FString& Expression, FString& OutResult)
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonAvailable())
		{
			OutResult = TEXT("<python unavailable>");
			return false;
		}
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;
		Command.FileExecutionScope = EPythonFileExecutionScope::Public;
		Command.Command = Expression;
		const bool bOk = Python->ExecPythonCommandEx(Command);
		OutResult = Command.CommandResult;
		OutResult.TrimStartAndEndInline();
		OutResult.ReplaceInline(TEXT("'"), TEXT(""));
		return bOk;
	}

	static const TCHAR* GPySdf = TEXT("__import__('pxr.Sdf', fromlist=['Layer'])");

	/** "NOT_LOADED" / "CLEAN" / "DIRTY" as seen by the Python pxr registry. */
	static FString PyLayerState(const FString& Path)
	{
		FString Result;
		PyEval(FString::Printf(TEXT("(lambda L: 'NOT_LOADED' if L is None else ('DIRTY' if L.dirty else 'CLEAN'))(%s.Layer.Find(r'%s'))"),
			GPySdf, *ToFwd(Path)), Result);
		return Result;
	}

	static FString PyReloadIfLoaded(const FString& Path)
	{
		FString Result;
		PyEval(FString::Printf(TEXT("(lambda L: 'NOT_LOADED' if L is None else ('RELOADED' if L.Reload(True) else 'RELOAD_FAILED'))(%s.Layer.Find(r'%s'))"),
			GPySdf, *ToFwd(Path)), Result);
		return Result;
	}

	static bool LayerDirtyAnywhere(const FString& Path, FString& OutWhy)
	{
		const FCppLayerInfo Cpp = CppLayer(Path);
		const FString Py = PyLayerState(Path);
		OutWhy = FString::Printf(TEXT("C++ registry: %s; Python registry: %s"),
			Cpp.bLoaded ? (Cpp.bDirty ? TEXT("DIRTY") : TEXT("CLEAN")) : TEXT("NOT_LOADED"), *Py);
		return (Cpp.bLoaded && Cpp.bDirty) || Py.Contains(TEXT("DIRTY"));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// State file (so Restore survives an editor restart)
	// ---------------------------------------------------------------------------------------------------------------

	struct FReadbackState
	{
		bool bActive = false;
		FString SlotPath, SkeletonPath, AnimationPath, StageRootPath, LayPath, BackupPath, CachePath, CacheDir;
		double StartTimeCode = 0.0;
		double TimeCodesPerSecond = 0.0;
		int32 NumFrames = 0;
		FTransform TargetToWorld;
		FString TargetRootBone;
	};

	static TArray<TSharedPtr<FJsonValue>> TransformToJson(const FTransform& T)
	{
		const FVector L = T.GetLocation();
		const FQuat Q = T.GetRotation();
		const FVector S = T.GetScale3D();
		TArray<TSharedPtr<FJsonValue>> A;
		for (double V : { L.X, L.Y, L.Z, Q.X, Q.Y, Q.Z, Q.W, S.X, S.Y, S.Z })
		{
			A.Add(MakeShared<FJsonValueNumber>(V));
		}
		return A;
	}

	static FTransform TransformFromJson(const TArray<TSharedPtr<FJsonValue>>& A)
	{
		if (A.Num() != 10)
		{
			return FTransform::Identity;
		}
		auto N = [&A](int32 I) { return A[I]->AsNumber(); };
		return FTransform(FQuat(N(3), N(4), N(5), N(6)), FVector(N(0), N(1), N(2)), FVector(N(7), N(8), N(9)));
	}

	static bool SaveState(const FReadbackState& S)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetBoolField(TEXT("active"), S.bActive);
		O->SetStringField(TEXT("slot"), S.SlotPath);
		O->SetStringField(TEXT("skeleton"), S.SkeletonPath);
		O->SetStringField(TEXT("animation"), S.AnimationPath);
		O->SetStringField(TEXT("stageRoot"), S.StageRootPath);
		O->SetStringField(TEXT("lay"), S.LayPath);
		O->SetStringField(TEXT("backup"), S.BackupPath);
		O->SetStringField(TEXT("cache"), S.CachePath);
		O->SetStringField(TEXT("cacheDir"), S.CacheDir);
		O->SetNumberField(TEXT("startTimeCode"), S.StartTimeCode);
		O->SetNumberField(TEXT("timeCodesPerSecond"), S.TimeCodesPerSecond);
		O->SetNumberField(TEXT("numFrames"), S.NumFrames);
		O->SetArrayField(TEXT("targetToWorld"), TransformToJson(S.TargetToWorld));
		O->SetStringField(TEXT("targetRootBone"), S.TargetRootBone);
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		return FJsonSerializer::Serialize(O, Writer) && FFileHelper::SaveStringToFile(Text, *StatePath());
	}

	static bool LoadState(FReadbackState& S)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *StatePath()))
		{
			return false;
		}
		TSharedPtr<FJsonObject> O;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) || !O.IsValid())
		{
			return false;
		}
		S.bActive = O->GetBoolField(TEXT("active"));
		S.SlotPath = O->GetStringField(TEXT("slot"));
		S.SkeletonPath = O->GetStringField(TEXT("skeleton"));
		S.AnimationPath = O->GetStringField(TEXT("animation"));
		S.StageRootPath = O->GetStringField(TEXT("stageRoot"));
		S.LayPath = O->GetStringField(TEXT("lay"));
		S.BackupPath = O->GetStringField(TEXT("backup"));
		S.CachePath = O->GetStringField(TEXT("cache"));
		S.CacheDir = O->GetStringField(TEXT("cacheDir"));
		S.StartTimeCode = O->GetNumberField(TEXT("startTimeCode"));
		S.TimeCodesPerSecond = O->GetNumberField(TEXT("timeCodesPerSecond"));
		S.NumFrames = static_cast<int32>(O->GetNumberField(TEXT("numFrames")));
		S.TargetToWorld = TransformFromJson(O->GetArrayField(TEXT("targetToWorld")));
		S.TargetRootBone = O->GetStringField(TEXT("targetRootBone"));
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// RECORD
	// ---------------------------------------------------------------------------------------------------------------

	struct FPendingRecord
	{
		bool bActive = false;
		FReadbackState State;
		FBindingInfo Binding;
		FCalibration Calibration;
		TWeakObjectPtr<AUsdStageActor> StageActor;
		TWeakObjectPtr<USkeletalMeshComponent> Target;
		int32 StepsPerFrame = 3;
		double FramesPerSecond = 0.0;
		TArray<FSourceFrame> Frames;
		TWeakObjectPtr<const USkeletalMesh> RecordedMesh;
	};
	static FPendingRecord GPending;

	static void WriteExpectedCsv(const FPendingRecord& P)
	{
		FString Csv = TEXT("frame_index,timecode,bone,x,y,z,qx,qy,qz,qw\n");
		const FCalibration& Cal = P.Calibration;
		for (int32 N = 0; N < P.Frames.Num(); ++N)
		{
			for (int32 I = 0; I < Cal.TargetBoneNames.Num(); ++I)
			{
				if (!Cal.bMapped[I])
				{
					continue;
				}
				const FTransform W = ExpectedTargetWorld(Cal, P.Frames[N], I);
				const FVector L = W.GetLocation();
				const FQuat Q = W.GetRotation().GetNormalized();
				Csv += FString::Printf(TEXT("%d,%.1f,%s,%.5f,%.5f,%.5f,%.8f,%.8f,%.8f,%.8f\n"), N, P.State.StartTimeCode + N,
					*Cal.TargetBoneNames[I].ToString(), L.X, L.Y, L.Z, Q.X, Q.Y, Q.Z, Q.W);
			}
		}
		FFileHelper::SaveStringToFile(Csv, *ExpectedPath());
	}

	static void FinishRecord(bool bOk, int32 OffDtFrames, int32 FramesRecorded)
	{
		FPendingRecord& P = GPending;
		ON_SCOPE_EXIT { P.bActive = false; P.Frames.Empty(); };
		if (!P.bActive)
		{
			return;
		}
		if (!bOk)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== ReadbackSpike.Record FAILED: the recording did not complete (%d world frames). Nothing written. ==="), FramesRecorded);
			return;
		}
		// FIXED-STEP + REMAINDER ASSERTIONS (doc 51 D16(11)).
		if (OffDtFrames != 0)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED: %d world frames ran off the fixed dt - not a fixed-step recording. Nothing written. ==="), OffDtFrames);
			return;
		}
		const int32 Remainder = (FramesRecorded - 1) % P.StepsPerFrame;
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  REMAINDER CHECK: %d world steps @ %.0f Hz, every %d-th kept -> %d stage frames, remainder %d, off-dt frames 0."),
			FramesRecorded, GRecordHz, P.StepsPerFrame, P.Frames.Num(), Remainder);
		if (Remainder != 0 || P.Frames.Num() != P.State.NumFrames)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED: remainder %d / captured %d of %d frames. Nothing written. ==="),
				Remainder, P.Frames.Num(), P.State.NumFrames);
			return;
		}
		if (P.RecordedMesh.Get() != P.Calibration.SourceMesh.Get())
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED: the proxy rendered %s but calibration used %s. Nothing written. ==="),
				*GetNameSafe(P.RecordedMesh.Get()), *GetNameSafe(P.Calibration.SourceMesh.Get()));
			return;
		}

		AUsdStageActor* StageActor = P.StageActor.Get();
		USkeletalMeshComponent* Target = P.Target.Get();
		if (!StageActor || !Target)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED: stage actor / target component went away during the recording. Nothing written. ==="));
			return;
		}
		const FTransform WcNow = Target->GetComponentTransform();
		if (!WcNow.Equals(P.Calibration.TargetToWorld, 1e-3))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED: W_c moved during the recording (%s -> %s). Nothing written. ==="),
				*Describe(P.Calibration.TargetToWorld), *Describe(WcNow));
			return;
		}

		TArray<FString> WriterLog;
		FWriteParams Params;
		Params.CacheFilePath = P.State.CachePath;
		Params.StartTimeCode = P.State.StartTimeCode;
		Params.TimeCodesPerSecond = P.State.TimeCodesPerSecond;
		Params.FramesPerSecond = P.FramesPerSecond;
		Params.Frames = P.Frames;
		if (!IFileManager::Get().MakeDirectory(*P.State.CacheDir, /*Tree=*/true)
			|| !WriteCache(*Target, StageActor->GetUsdStage(), P.Binding, P.Calibration, Params, WriterLog))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== ReadbackSpike.Record FAILED in the cache writer (above). Lay untouched. Remove %s by hand if it was created. ==="),
				*P.State.CacheDir);
			return;
		}

		WriteExpectedCsv(P);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  expected per-frame per-bone WORLD poses (T^-1 * B_p * W_p) -> %s"), *ExpectedPath());

		// Lay: clean in memory in BOTH registries, then backup, then activate.
		FString Why;
		if (LayerDirtyAnywhere(P.State.LayPath, Why))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED ACTIVATION: lay %s is dirty in memory (%s). Cache written but NOT activated; save/discard the lay, then re-run. ==="),
				*P.State.LayPath, *Why);
			return;
		}
		TArray<uint8> LayBytes, BackupBytes;
		P.State.BackupPath = FPaths::Combine(SpikeDir(), TEXT("backup"),
			FString::Printf(TEXT("%s.%s.bak"), *FPaths::GetCleanFilename(P.State.LayPath), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
		if (!FFileHelper::LoadFileToArray(LayBytes, *P.State.LayPath) || !FFileHelper::SaveArrayToFile(LayBytes, *P.State.BackupPath)
			|| !FFileHelper::LoadFileToArray(BackupBytes, *P.State.BackupPath) || BackupBytes != LayBytes)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED ACTIVATION: could not back up %s byte-for-byte to %s. ==="), *P.State.LayPath, *P.State.BackupPath);
			return;
		}
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  lay backed up byte-for-byte (%d bytes; %s) -> %s"), LayBytes.Num(), *Why, *P.State.BackupPath);

		P.State.bActive = true;
		if (!SaveState(P.State))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== REFUSED ACTIVATION: could not write %s (Restore would have nothing to go on). ==="), *StatePath());
			return;
		}

		// D8 activation - the same call TheatreAnimTake makes (load_skel_anim_to_layer: remove_payload + add_payload
		// target /Animation, make_relative). It SAVES the lay (build_prim_hierarchy_over is the documented exception).
		const FString Ret = UTheatreStatics::AddAnimationToLayer(P.State.LayPath, P.State.SlotPath, P.State.CachePath, static_cast<float>(P.State.StartTimeCode));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  ACTIVATED via UTheatreStatics::AddAnimationToLayer -> load_skel_anim_to_layer returned '%s'."), *Ret);

		// Who wins translations now, as the stage actor's own C++ stage sees it.
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::UsdStageRefPtr Stage{StageActor->GetUsdStage()};
			const pxr::UsdPrim Anim = Stage ? Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*P.State.AnimationPath))) : pxr::UsdPrim();
			const pxr::UsdAttribute Tr = Anim ? Anim.GetAttribute(pxr::TfToken("translations")) : pxr::UsdAttribute();
			const pxr::SdfPropertySpecHandleVector Stack = Tr ? Tr.GetPropertyStack(pxr::UsdTimeCode::Default()) : pxr::SdfPropertySpecHandleVector();
			std::vector<double> Samples;
			if (Tr)
			{
				Tr.GetTimeSamples(&Samples);
			}
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  composed %s.translations after activation: strongest spec in %s; %d samples%s."),
				*P.State.AnimationPath, Stack.empty() ? TEXT("<none>") : UTF8_TO_TCHAR(Stack.front()->GetLayer()->GetRealPath().c_str()),
				static_cast<int32>(Samples.size()),
				Samples.empty() ? TEXT("") : *FString::Printf(TEXT(" %.1f..%.1f"), Samples.front(), Samples.back()));
			if (Samples.empty())
			{
				UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("  The stage actor's stage does NOT see the activation yet. Either the Python write did not reach this "
					"registry or the stage has not recomposed - Verify will refuse until it does."));
			}
		}

		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("=== ReadbackSpike.Record DONE: %d frames @ %.1f..%.1f cached in %s and ACTIVE on %s. Next: Theatre.GenAnim.ReadbackSpike.Verify ==="),
			P.State.NumFrames, P.State.StartTimeCode, P.State.StartTimeCode + P.State.NumFrames - 1, *P.State.CachePath, *P.State.LayPath);
	}

	static void Record(const TArray<FString>& Args)
	{
		if (Args.Num() < 7 || (Args.Num() - 3) % 4 != 0)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning,
				TEXT("Usage: Theatre.GenAnim.ReadbackSpike.Record <slotPrimPath> <cacheOutPath> <seconds> x1 y1 z1 s1 [x2 y2 z2 s2 ...]  "
					 "(start = the slot's own placement + facing; s_i = cruise cm/s into point i; cache must be <shot>/takes/**/%s/<name>.usda)"),
				GSpikeFolderName);
			return;
		}
		if (GPending.bActive || TheatreGenAnimBakeSpike::IsRecordActive())
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("A recording is already running (Theatre.GenAnim.RecordSpike.Abort stops it)."));
			return;
		}
		FReadbackState Prior;
		if (LoadState(Prior) && Prior.bActive)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: a previous read-back is still ACTIVE on %s - run Theatre.GenAnim.ReadbackSpike.Restore first."), *Prior.LayPath);
			return;
		}

		UWorld* World = EditorWorld();
		AUsdStageActor* StageActor = World ? FindStageActor(World) : nullptr;
		if (!StageActor)
		{
			return;
		}
		const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage();

		FReadbackState S;
		S.SlotPath = Args[0];
		S.CachePath = NormalizePath(Args[1]);
		S.StageRootPath = NormalizePath(Stage.GetRootLayer().GetRealPath());
		const double Seconds = FCString::Atod(*Args[2]);
		if (RefuseSq01(TEXT("slot prim"), S.SlotPath) || RefuseSq01(TEXT("cache path"), S.CachePath) || RefuseSq01(TEXT("stage root"), S.StageRootPath))
		{
			return;
		}
		S.LayPath = ResolveLayPath(Stage);
		if (S.LayPath.IsEmpty() || RefuseSq01(TEXT("lay layer"), S.LayPath))
		{
			return;
		}
		if (!SafeForPython(S.LayPath) || !SafeForPython(S.CachePath))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: a path contains a quote character."));
			return;
		}

		// Cache placement: <shot>/takes/**/genanim_readback_spike/<file>.usd[a|c]. Shot dir = lay.parents[3]
		// (.../{shot}/lay/layout/{ver}/file), the same derivation save_animation / import_camera_animation use.
		const FString ShotDir = FPaths::GetPath(FPaths::GetPath(FPaths::GetPath(FPaths::GetPath(S.LayPath))));
		const FString TakesDir = FPaths::Combine(ShotDir, TEXT("takes"));
		S.CacheDir = FPaths::GetPath(S.CachePath);
		const FString Ext = FPaths::GetExtension(S.CachePath).ToLower();
		if (!FPaths::IsUnderDirectory(S.CachePath, TakesDir) || FPaths::GetCleanFilename(S.CacheDir) != GSpikeFolderName
			|| !(Ext == TEXT("usda") || Ext == TEXT("usd") || Ext == TEXT("usdc")))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: cache must be %s/**/%s/<name>.usda (got %s)."), *TakesDir, GSpikeFolderName, *S.CachePath);
			return;
		}
		if (IFileManager::Get().FileExists(*S.CachePath))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: %s already exists."), *S.CachePath);
			return;
		}
		if (IFileManager::Get().DirectoryExists(*S.CacheDir))
		{
			TArray<FString> Existing;
			IFileManager::Get().FindFilesRecursive(Existing, *S.CacheDir, TEXT("*"), /*Files=*/true, /*Directories=*/true);
			if (Existing.Num() > 0)
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: %s is not empty (%d entries) - Restore deletes this folder, so it must be spike-only."), *S.CacheDir, Existing.Num());
				return;
			}
		}
		FString Why;
		if (LayerDirtyAnywhere(S.LayPath, Why))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: lay %s is dirty in memory (%s). Save or discard it first."), *S.LayPath, *Why);
			return;
		}

		// Time: the stage's own start, its tcps, fixed 72 Hz with an exact integer substep count.
		pxr::UsdStageRefPtr PxrStage;
		{
			FScopedUsdAllocs UsdAllocs;
			PxrStage = pxr::UsdStageRefPtr{Stage};
		}
		// The shot range lives on the SHOT ROOT layer ({shot}/{seq}_{shot}.usda, startTimeCode 1001). In Shot mode
		// the stage actor's root is the SCENE layer with the lay inserted as a sublayer, and the scene authors no
		// range, so the composed stage reports 0..0 - authoring the cache from 0 would put it 1001 frames before
		// the shot. Read the range from the shot root; refuse rather than guess if it has none.
		const FString ShotName = FPaths::GetCleanFilename(ShotDir);
		const FString SeqName = FPaths::GetCleanFilename(FPaths::GetPath(ShotDir));
		const FString ShotRootPath = FPaths::Combine(ShotDir, SeqName + TEXT("_") + ShotName + TEXT(".usda"));
		double EndTimeCode = 0.0;
		{
			FScopedUsdAllocs UsdAllocs;
			const pxr::SdfLayerRefPtr ShotRoot = pxr::SdfLayer::FindOrOpen(std::string(TCHAR_TO_UTF8(*ShotRootPath)));
			if (!ShotRoot || !ShotRoot->HasStartTimeCode())
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: shot root %s is missing or authors no startTimeCode - cannot place the cache on the shot's time range."), *ShotRootPath);
				return;
			}
			S.StartTimeCode = ShotRoot->GetStartTimeCode();
			EndTimeCode = ShotRoot->HasEndTimeCode() ? ShotRoot->GetEndTimeCode() : S.StartTimeCode;
			S.TimeCodesPerSecond = ShotRoot->HasTimeCodesPerSecond() ? ShotRoot->GetTimeCodesPerSecond() : PxrStage->GetTimeCodesPerSecond();
		}
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  time range from shot root %s: %.1f..%.1f @ %.3f tcps (composed stage reports %.1f..%.1f)"),
			*ShotRootPath, S.StartTimeCode, EndTimeCode, S.TimeCodesPerSecond, PxrStage->GetStartTimeCode(), PxrStage->GetEndTimeCode());
		const double StepsPerFrameExact = GRecordHz / S.TimeCodesPerSecond;
		const int32 StepsPerFrame = FMath::RoundToInt(StepsPerFrameExact);
		const double FramesExact = Seconds * S.TimeCodesPerSecond;
		S.NumFrames = FMath::RoundToInt(FramesExact);
		if (StepsPerFrame < 1 || !FMath::IsNearlyEqual(StepsPerFrameExact, double(StepsPerFrame), 1e-9)
			|| !FMath::IsNearlyEqual(FramesExact, double(S.NumFrames), 1e-6) || S.NumFrames < 2)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: %.0f Hz / %.3f tcps = %.6f substeps, %.4fs x tcps = %.6f frames - both must be integers (>= 2 frames)."),
				GRecordHz, S.TimeCodesPerSecond, StepsPerFrameExact, Seconds, FramesExact);
			return;
		}
		const int32 NumSteps = StepsPerFrame * (S.NumFrames - 1) + 1; // sample steps 0, k, 2k, ... k(N-1)
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("=== ReadbackSpike.Record: %s on %s; %d stage frames %.1f..%.1f (shot range %.1f..%.1f), %d world steps @ %.0f Hz, keep every %d-th ==="),
			*S.SlotPath, *S.StageRootPath, S.NumFrames, S.StartTimeCode, S.StartTimeCode + S.NumFrames - 1, S.StartTimeCode, EndTimeCode,
			NumSteps, GRecordHz, StepsPerFrame);
		if (S.StartTimeCode + S.NumFrames - 1 > EndTimeCode)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("  %d frame(s) run past the stage endTimeCode %.1f. Verify reaches them by setting the stage actor's time directly; "
				"the Theatre timeline / level sequence will NOT play them. Kept on purpose so a >=20 m walk fits."),
				FMath::RoundToInt(S.StartTimeCode + S.NumFrames - 1 - EndTimeCode), EndTimeCode);
		}

		FBindingInfo Binding;
		TArray<FString> WriterLog;
		if (!ValidateBinding(Stage, S.SlotPath, Binding, WriterLog))
		{
			return;
		}
		S.SkeletonPath = Binding.SkeletonPath;
		S.AnimationPath = Binding.AnimationPath;
		USkeletalMeshComponent* Target = Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(Binding.SkeletonPath));
		if (!Target || !Target->GetSkeletalMeshAsset())
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: the stage actor generated no USkeletalMeshComponent (with a mesh) for %s."), *Binding.SkeletonPath);
			return;
		}

		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSkeletalMesh() : nullptr;
		USkeletalMesh* SourceMesh = UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous();
		if (!SourceMesh && CdoMesh)
		{
			SourceMesh = CdoMesh->GetSkeletalMeshAsset(); // MakeCharacter(null) keeps the Blueprint's asset
		}
		if (!SourceMesh || !CdoMesh)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: cannot determine the proxy's skeletal mesh (settings SimulationSkeletalMesh / %s CDO)."), *ProxyClass->GetName());
			return;
		}

		FCalibration Cal;
		if (!Calibrate(*Target, *SourceMesh, Stage, Binding.SkeletonPath, Cal, WriterLog))
		{
			return;
		}
		S.TargetToWorld = Cal.TargetToWorld;
		S.TargetRootBone = Cal.TargetBoneNames[0].ToString();

		// Start = the slot placement and facing MEASURED by Calibrate (proxy rest on USD rest), not typed in.
		// The actor carries the mesh at a fixed relative rotation (C++ default yaw -90), so the actor yaw is the mesh
		// yaw with that relative rotation removed: Mesh = Rel * Actor  =>  Actor = Rel^-1 * Mesh (UE order).
		const FRotator ActorRotator = (FTransform(CdoMesh->GetRelativeRotation()).Inverse() * FTransform(Cal.StartMeshToWorld.GetRotation())).Rotator();
		const FVector StartFeet = Cal.StartMeshToWorld.GetLocation();

		TheatreGenAnimBakeSpike::FHookedPathRecordParams RecordParams;
		RecordParams.Authored.Add(StartFeet);
		RecordParams.LegSpeeds.Add(0.0f);
		for (int32 A = 3; A + 3 < Args.Num(); A += 4)
		{
			RecordParams.Authored.Add(FVector(FCString::Atod(*Args[A]), FCString::Atod(*Args[A + 1]), FCString::Atod(*Args[A + 2])));
			RecordParams.LegSpeeds.Add(FMath::Max(1.0f, FCString::Atof(*Args[A + 3])));
		}
		const FVector FirstLeg = (RecordParams.Authored[1] - StartFeet).GetSafeNormal2D();
		const double LegVsFacingDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FirstLeg | ActorRotator.Vector().GetSafeNormal2D(), -1.0, 1.0)));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  start feet %s, actor yaw %.3f deg (mesh relative %s); first leg is %.2f deg off the facing%s."),
			*StartFeet.ToString(), ActorRotator.Yaw, *CdoMesh->GetRelativeRotation().ToString(), LegVsFacingDeg,
			LegVsFacingDeg > 5.0 ? TEXT("  <-- the proxy starts turning on the spot") : TEXT(""));
		RecordParams.Hz = GRecordHz;
		RecordParams.NumSteps = NumSteps;
		RecordParams.SpawnYawDeg = static_cast<float>(ActorRotator.Yaw);
		RecordParams.TimeoutSeconds = FMath::Max(120.0, 20.0 * Seconds);
		RecordParams.CsvPrefix = TEXT("readbackrecord");
		RecordParams.OnSpawned = [](ATheatreCharacterProxy* Actor)
		{
			// LOD 0 for the whole run: at LOD > 0 bones outside the LOD's required set are not evaluated.
			if (USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr)
			{
				Skel->SetForcedLOD(1);
			}
		};
		RecordParams.OnSample = [](ATheatreCharacterProxy* Actor, int32 Step)
		{
			USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
			if (!GPending.bActive || !Skel)
			{
				return;
			}
			if (Step == 0)
			{
				GPending.RecordedMesh = Skel->GetSkeletalMeshAsset();
				const FTransform& Want = GPending.Calibration.StartMeshToWorld;
				const FTransform Got = Skel->GetComponentTransform();
				UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  first sample: proxy mesh at %s vs measured slot placement %s (%.2fcm, %.2fdeg apart)."),
					*Got.GetLocation().ToString(), *Want.GetLocation().ToString(), FVector::Dist(Got.GetLocation(), Want.GetLocation()),
					FMath::RadiansToDegrees(Got.GetRotation().AngularDistance(Want.GetRotation())));
			}
			if (Step % GPending.StepsPerFrame != 0)
			{
				return;
			}
			FSourceFrame Frame;
			Frame.MeshToWorld = Skel->GetComponentTransform();
			Frame.ComponentSpace = Skel->GetComponentSpaceTransforms();
			Frame.BoneSpace = Skel->GetBoneSpaceTransforms();
			GPending.Frames.Add(MoveTemp(Frame));
		};
		RecordParams.OnComplete = &FinishRecord;

		GPending = FPendingRecord();
		GPending.bActive = true;
		GPending.State = S;
		GPending.Binding = Binding;
		GPending.Calibration = Cal;
		GPending.StageActor = StageActor;
		GPending.Target = Target;
		GPending.StepsPerFrame = StepsPerFrame;
		GPending.FramesPerSecond = PxrStage->GetFramesPerSecond();
		GPending.Frames.Reserve(S.NumFrames);

		if (!TheatreGenAnimBakeSpike::StartHookedPathRecord(MoveTemp(RecordParams)))
		{
			GPending.bActive = false;
		}
	}

	// ---------------------------------------------------------------------------------------------------------------
	// VERIFY
	// ---------------------------------------------------------------------------------------------------------------

	struct FFrameResult
	{
		int32 FrameIndex = 0;
		double MaxErrCm = 0.0;
		FName WorstBone;
		double RootErrCm = 0.0;
		double MaxRotErrDeg = 0.0;
		double RootRotErrDeg = 0.0;
		double PelvisRotErrDeg = 0.0;
		bool bRootInBounds = true;
		bool bPelvisInBounds = true;
		int32 BestOffset = 0;
		bool bTimeAmbiguous = false;
		FVector RootRead = FVector::ZeroVector;
		FVector RootExpected = FVector::ZeroVector;
	};

	struct FVerifyRun
	{
		bool bActive = false;
		FReadbackState State;
		TWeakObjectPtr<AUsdStageActor> StageActor;
		TWeakObjectPtr<USkeletalMeshComponent> Target;
		TArray<FName> Bones;
		TArray<int32> TargetIndex;
		TArray<TArray<FVector>> ExpPos; // [frame][bone]
		TArray<TArray<FQuat>> ExpRot;
		int32 RootBone = INDEX_NONE;
		int32 PelvisBone = INDEX_NONE;
		int32 MissingBones = 0;
		TArray<int32> Frames;
		int32 Cursor = 0;
		bool bAwaitingRead = false;
		int32 TimeOverridden = 0;
		float OriginalTime = 0.0f;
		int32 PreviousForcedLod = 0;
		double MaxWcDriftCm = 0.0;
		TArray<FFrameResult> Results;
		FTSTicker::FDelegateHandle Ticker;
	};
	static FVerifyRun GVerify;

	static bool LoadExpected(FVerifyRun& V)
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *ExpectedPath()) || Lines.Num() < 2)
		{
			return false;
		}
		TMap<FName, int32> BoneSlot;
		V.ExpPos.SetNum(V.State.NumFrames);
		V.ExpRot.SetNum(V.State.NumFrames);
		for (int32 L = 1; L < Lines.Num(); ++L)
		{
			TArray<FString> C;
			Lines[L].ParseIntoArray(C, TEXT(","), /*InCullEmpty=*/false);
			if (C.Num() != 10)
			{
				continue;
			}
			const int32 F = FCString::Atoi(*C[0]);
			if (!V.ExpPos.IsValidIndex(F))
			{
				return false;
			}
			const FName Bone(*C[2]);
			int32* Slot = BoneSlot.Find(Bone);
			if (!Slot)
			{
				Slot = &BoneSlot.Add(Bone, V.Bones.Add(Bone));
			}
			TArray<FVector>& Pos = V.ExpPos[F];
			TArray<FQuat>& Rot = V.ExpRot[F];
			if (Pos.Num() <= *Slot)
			{
				Pos.SetNum(*Slot + 1);
				Rot.SetNum(*Slot + 1);
			}
			Pos[*Slot] = FVector(FCString::Atod(*C[3]), FCString::Atod(*C[4]), FCString::Atod(*C[5]));
			Rot[*Slot] = FQuat(FCString::Atod(*C[6]), FCString::Atod(*C[7]), FCString::Atod(*C[8]), FCString::Atod(*C[9]));
		}
		for (const TArray<FVector>& Row : V.ExpPos)
		{
			if (Row.Num() != V.Bones.Num())
			{
				return false;
			}
		}
		return V.Bones.Num() > 0;
	}

	static void MeasureFrame(FVerifyRun& V, int32 F)
	{
		USkeletalMeshComponent* C = V.Target.Get();
		FFrameResult R;
		R.FrameIndex = F;
		const FBox Box = C->Bounds.GetBox();
		V.MaxWcDriftCm = FMath::Max(V.MaxWcDriftCm, FVector::Dist(C->GetComponentLocation(), V.State.TargetToWorld.GetLocation()));
		for (int32 B = 0; B < V.Bones.Num(); ++B)
		{
			const int32 Idx = V.TargetIndex[B];
			if (Idx == INDEX_NONE)
			{
				continue;
			}
			const FTransform W = C->GetBoneTransform(Idx);
			const double Err = FVector::Dist(W.GetLocation(), V.ExpPos[F][B]);
			const double RotErr = FMath::RadiansToDegrees(W.GetRotation().GetNormalized().AngularDistance(V.ExpRot[F][B].GetNormalized()));
			if (Err > R.MaxErrCm)
			{
				R.MaxErrCm = Err;
				R.WorstBone = V.Bones[B];
			}
			R.MaxRotErrDeg = FMath::Max(R.MaxRotErrDeg, RotErr);
			if (B == V.RootBone)
			{
				R.RootErrCm = Err;
				R.RootRotErrDeg = RotErr;
				R.RootRead = W.GetLocation();
				R.RootExpected = V.ExpPos[F][B];
				R.bRootInBounds = Box.IsInsideOrOn(W.GetLocation());
			}
			if (B == V.PelvisBone)
			{
				R.PelvisRotErrDeg = RotErr;
				R.bPelvisInBounds = Box.IsInsideOrOn(W.GetLocation());
			}
		}
		// Time-origin probe: which recorded frame does the read-back root actually sit on?
		// Offset 0 is the baseline and wins ties: while the character stands still every neighbouring frame is
		// equally close, and a -3..+3 scan keeping the FIRST best reported -3 for the whole end idle (2026-09-25:
		// "-3:35" = exactly the idle). Moving off 0 needs a real improvement; one frame of offset is ~6cm at walk
		// and ~0.4cm at the 10cm/s crawl, both far above the threshold. Frames where the root does not move across
		// the +-3 window cannot say anything about time and are counted as ambiguous instead.
		constexpr double OffsetImprovementCm = 1e-3;
		double Best = V.ExpPos.IsValidIndex(F) ? FVector::Dist(R.RootRead, V.ExpPos[F][V.RootBone]) : TNumericLimits<double>::Max();
		R.BestOffset = 0;
		for (int32 K = -3; K <= 3; ++K)
		{
			if (K != 0 && V.ExpPos.IsValidIndex(F + K))
			{
				const double D = FVector::Dist(R.RootRead, V.ExpPos[F + K][V.RootBone]);
				if (D < Best - OffsetImprovementCm)
				{
					Best = D;
					R.BestOffset = K;
				}
			}
		}
		const int32 Lo = FMath::Max(0, F - 3), Hi = FMath::Min(V.ExpPos.Num() - 1, F + 3);
		R.bTimeAmbiguous = V.ExpPos.IsValidIndex(Lo) && V.ExpPos.IsValidIndex(Hi)
			&& FVector::Dist(V.ExpPos[Lo][V.RootBone], V.ExpPos[Hi][V.RootBone]) < OffsetImprovementCm;
		V.Results.Add(R);
	}

	static void FinishVerify(const TCHAR* AbortReason)
	{
		FVerifyRun& V = GVerify;
		if (!V.bActive)
		{
			return;
		}
		V.bActive = false;
		if (AUsdStageActor* A = V.StageActor.Get())
		{
			A->SetTime(V.OriginalTime);
		}
		if (USkeletalMeshComponent* C = V.Target.Get())
		{
			C->SetForcedLOD(V.PreviousForcedLod);
		}
		if (AbortReason)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== ReadbackSpike.Verify ABORTED: %s (after %d frames). Stage time restored to %.1f. ==="),
				AbortReason, V.Results.Num(), V.OriginalTime);
			return;
		}
		if (V.Results.Num() == 0)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== ReadbackSpike.Verify: no frames measured. ==="));
			return;
		}

		const FFrameResult* Worst = &V.Results[0];
		double MaxRootErr = 0.0, MaxRotErr = 0.0;
		int32 FirstOver = INDEX_NONE, OutOfBounds = 0, FirstOutOfBounds = INDEX_NONE, OffsetFrames = 0, AmbiguousFrames = 0;
		TMap<int32, int32> OffsetHistogram;
		FVector MeanRootDelta = FVector::ZeroVector;
		for (const FFrameResult& R : V.Results)
		{
			if (R.MaxErrCm > Worst->MaxErrCm)
			{
				Worst = &R;
			}
			MaxRootErr = FMath::Max(MaxRootErr, R.RootErrCm);
			MaxRotErr = FMath::Max(MaxRotErr, R.MaxRotErrDeg);
			if (FirstOver == INDEX_NONE && R.MaxErrCm > GGateCm)
			{
				FirstOver = R.FrameIndex;
			}
			if (!R.bRootInBounds || !R.bPelvisInBounds)
			{
				++OutOfBounds;
				FirstOutOfBounds = FirstOutOfBounds == INDEX_NONE ? R.FrameIndex : FirstOutOfBounds;
			}
			if (R.bTimeAmbiguous)
			{
				++AmbiguousFrames; // stationary: says nothing about time, excluded from the offset gate
			}
			else
			{
				OffsetFrames += R.BestOffset != 0 ? 1 : 0;
				OffsetHistogram.FindOrAdd(R.BestOffset)++;
			}
			MeanRootDelta += R.RootRead - R.RootExpected;
		}
		MeanRootDelta /= double(V.Results.Num());

		// Failure-pattern discriminators over the root's own path.
		const FFrameResult& First = V.Results[0];
		const FFrameResult& Last = V.Results.Last();
		const FFrameResult& Mid = V.Results[V.Results.Num() / 2];
		const FVector De = Last.RootExpected - First.RootExpected;
		const FVector Dr = Last.RootRead - First.RootRead;
		const double Ratio = De.Size2D() > 1.0 ? Dr.Size2D() / De.Size2D() : 0.0;
		const double AngleDeg = FMath::RadiansToDegrees(FMath::Atan2(De.X * Dr.Y - De.Y * Dr.X, De.X * Dr.X + De.Y * Dr.Y));
		auto Turn = [](const FVector& A, const FVector& B, const FVector& C)
		{
			return ((B - A).X * (C - B).Y - (B - A).Y * (C - B).X);
		};
		const double TurnE = Turn(First.RootExpected, Mid.RootExpected, Last.RootExpected);
		const double TurnR = Turn(First.RootRead, Mid.RootRead, Last.RootRead);
		FString Hist;
		for (const TPair<int32, int32>& Pair : OffsetHistogram)
		{
			Hist += FString::Printf(TEXT(" %+d:%d"), Pair.Key, Pair.Value);
		}

		// Per-frame CSV.
		FString Csv = TEXT("frame_index,timecode,max_err_cm,worst_bone,root_err_cm,max_rot_err_deg,root_in_bounds,pelvis_in_bounds,best_offset,root_read_x,root_read_y,root_read_z,root_exp_x,root_exp_y,root_exp_z\n");
		for (const FFrameResult& R : V.Results)
		{
			Csv += FString::Printf(TEXT("%d,%.1f,%.5f,%s,%.5f,%.4f,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n"), R.FrameIndex, V.State.StartTimeCode + R.FrameIndex,
				R.MaxErrCm, *R.WorstBone.ToString(), R.RootErrCm, R.MaxRotErrDeg, R.bRootInBounds ? 1 : 0, R.bPelvisInBounds ? 1 : 0, R.BestOffset,
				R.RootRead.X, R.RootRead.Y, R.RootRead.Z, R.RootExpected.X, R.RootExpected.Y, R.RootExpected.Z);
		}
		const FString CsvPath = FPaths::Combine(SpikeDir(), FString::Printf(TEXT("verify-%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
		FFileHelper::SaveStringToFile(Csv, *CsvPath);

		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  frames checked %d (%.1f..%.1f); bones compared %d (missing on target %d)"),
			V.Results.Num(), V.State.StartTimeCode + First.FrameIndex, V.State.StartTimeCode + Last.FrameIndex, V.Bones.Num() - V.MissingBones, V.MissingBones);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  POSITION: max %.5fcm at frame %.1f bone %s; ROOT max %.5fcm; first frame over %.2fcm: %s"),
			Worst->MaxErrCm, V.State.StartTimeCode + Worst->FrameIndex, *Worst->WorstBone.ToString(), MaxRootErr, GGateCm,
			FirstOver == INDEX_NONE ? TEXT("none") : *FString::Printf(TEXT("%.1f"), V.State.StartTimeCode + FirstOver));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  ROTATION: max %.4fdeg over all bones; FACING root/pelvis rot err start %.4f/%.4fdeg, end %.4f/%.4fdeg"),
			MaxRotErr, First.RootRotErrDeg, First.PelvisRotErrDeg, Last.RootRotErrDeg, Last.PelvisRotErrDeg);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  TIME ORIGIN: best-matching recorded frame offset histogram {%s } (all +0 = aligned); frames off: %d; stationary (ambiguous, excluded): %d"), *Hist, OffsetFrames, AmbiguousFrames);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  BOUNDS: root/pelvis outside the component Bounds on %d frame(s)%s"),
			OutOfBounds, FirstOutOfBounds == INDEX_NONE ? TEXT("") : *FString::Printf(TEXT(", first %.1f"), V.State.StartTimeCode + FirstOutOfBounds));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  PATH: expected root displacement %.2fcm, read-back %.2fcm (ratio %.5f), heading difference %.3fdeg, "
			"turn sign expected %s / read-back %s; mean root offset (read - expected) %s; W_c drift %.4fcm"),
			De.Size2D(), Dr.Size2D(), Ratio, AngleDeg, TurnE > 1.0 ? TEXT("L") : (TurnE < -1.0 ? TEXT("R") : TEXT("straight")),
			TurnR > 1.0 ? TEXT("L") : (TurnR < -1.0 ? TEXT("R") : TEXT("straight")), *MeanRootDelta.ToString(), V.MaxWcDriftCm);

		const bool bPass = Worst->MaxErrCm <= GGateCm && MaxRotErr <= 1.0 && OutOfBounds == 0 && OffsetFrames == 0
			&& V.MissingBones == 0 && V.TimeOverridden == 0 && V.MaxWcDriftCm <= 1e-3;
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("=== READBACK %s: max %.4fcm (gate %.2f) root %.4fcm rot %.3fdeg | bounds-out %d | time-offset frames %d | missing bones %d | "
			"time overridden %d | W_c drift %.4fcm | csv %s ==="),
			bPass ? TEXT("PASS") : TEXT("FAIL"), Worst->MaxErrCm, GGateCm, MaxRootErr, MaxRotErr, OutOfBounds, OffsetFrames, V.MissingBones,
			V.TimeOverridden, V.MaxWcDriftCm, *CsvPath);
	}

	static bool VerifyTick(float /*DeltaTime*/)
	{
		FVerifyRun& V = GVerify;
		if (!V.bActive)
		{
			return false;
		}
		AUsdStageActor* A = V.StageActor.Get();
		USkeletalMeshComponent* C = V.Target.Get();
		if (!A || !C)
		{
			FinishVerify(TEXT("stage actor or its generated component went away (stage reloaded?)"));
			return false;
		}
		if (V.bAwaitingRead)
		{
			const float Want = static_cast<float>(V.State.StartTimeCode + V.Frames[V.Cursor]);
			if (!FMath::IsNearlyEqual(A->GetTime(), Want, 1e-3f))
			{
				// Something else (timeline, Sequencer) moved the stage between ticks.
				if (++V.TimeOverridden > 3)
				{
					FinishVerify(*FString::Printf(TEXT("stage time keeps being moved off %.1f (now %.3f) - close the Theatre timeline / Sequencer"), Want, A->GetTime()));
					return false;
				}
				A->SetTime(Want);
				return true;
			}
			MeasureFrame(V, V.Frames[V.Cursor]);
			V.bAwaitingRead = false;
			if (++V.Cursor >= V.Frames.Num())
			{
				FinishVerify(nullptr);
				return false;
			}
		}
		// Set this tick, read next tick: the translator updates the pose synchronously on SetTime
		// (FUsdSkelSkeletonTranslator::UpdateComponents), but reading a full tick later also catches anything deferred.
		A->SetTime(static_cast<float>(V.State.StartTimeCode + V.Frames[V.Cursor]));
		V.bAwaitingRead = true;
		return true;
	}

	static void Verify(const TArray<FString>& Args)
	{
		if (GVerify.bActive)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("Verify already running."));
			return;
		}
		const int32 FrameStep = Args.Num() > 0 ? FMath::Max(1, FCString::Atoi(*Args[0])) : 1;
		FVerifyRun V;
		if (!LoadState(V.State) || !V.State.bActive)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("No ACTIVE read-back (%s). Run ReadbackSpike.Record first."), *StatePath());
			return;
		}
		if (!LoadExpected(V))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("Could not parse %s for %d frames."), *ExpectedPath(), V.State.NumFrames);
			return;
		}
		UWorld* World = EditorWorld();
		AUsdStageActor* StageActor = World ? FindStageActor(World) : nullptr;
		if (!StageActor)
		{
			return;
		}
		USkeletalMeshComponent* Target = Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(V.State.SkeletonPath));
		if (!Target)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("No generated USkeletalMeshComponent for %s."), *V.State.SkeletonPath);
			return;
		}

		// Preconditions, as the stage actor's own C++ stage sees them.
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::UsdStageRefPtr Stage{static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage()};
			const pxr::UsdPrim Anim = Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*V.State.AnimationPath)));
			const pxr::UsdAttribute Tr = Anim ? Anim.GetAttribute(pxr::TfToken("translations")) : pxr::UsdAttribute();
			std::vector<double> Samples;
			if (Tr)
			{
				Tr.GetTimeSamples(&Samples);
			}
			const pxr::SdfPropertySpecHandleVector Stack = Tr ? Tr.GetPropertyStack(pxr::UsdTimeCode::Default()) : pxr::SdfPropertySpecHandleVector();
			const FString Strongest = Stack.empty() ? FString(TEXT("<none>")) : NormalizePath(UTF8_TO_TCHAR(Stack.front()->GetLayer()->GetRealPath().c_str()));
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  composed translations: %d samples%s, strongest layer %s"),
				static_cast<int32>(Samples.size()), Samples.empty() ? TEXT("") : *FString::Printf(TEXT(" %.1f..%.1f"), Samples.front(), Samples.back()), *Strongest);
			if (static_cast<int32>(Samples.size()) != V.State.NumFrames || !FPaths::IsSamePath(Strongest, V.State.CachePath))
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== READBACK FAIL (precondition): the stage actor's stage does not compose the cache (%d samples, strongest %s; want %d from %s). "
					"If the Python activation is invisible here, that IS the registry answer - see RegistryProbe. ==="),
					static_cast<int32>(Samples.size()), *Strongest, V.State.NumFrames, *V.State.CachePath);
				return;
			}
		}
		UAnimSequence* Played = Cast<UAnimSequence>(Target->AnimationData.AnimToPlay.Get());
		if (!Played)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== READBACK FAIL (precondition): %s plays no UAnimSequence - the translator did not rebuild the animation. ==="),
				*Target->GetPathName());
			return;
		}
		const UUsdAnimSequenceAssetUserData* UserData = Played->GetAssetUserData<UUsdAnimSequenceAssetUserData>();
		const IConsoleVariable* ForceRaw = IConsoleManager::Get().FindConsoleVariable(TEXT("a.ForceEvalRawData"));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  played anim %s: %d sampled keys, %.4fs, import framerate %.3f, compressed data valid %d (a.ForceEvalRawData=%d), "
			"StageStartOffsetSeconds %.6f -> TIME ORIGIN frame %.3f (want %.1f), scale %.4f; animation mode %d"),
			*Played->GetName(), Played->GetNumberOfSampledKeys(), Played->GetPlayLength(), Played->ImportFileFramerate, Played->IsCompressedDataValid() ? 1 : 0,
			ForceRaw ? ForceRaw->GetInt() : -1, UserData ? UserData->StageStartOffsetSeconds : -1.0f,
			UserData ? UserData->StageStartOffsetSeconds * V.State.TimeCodesPerSecond : -1.0, V.State.StartTimeCode,
			UserData ? UserData->StageScaleSeconds : -1.0f, static_cast<int32>(Target->GetAnimationMode()));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  bounds source: physics asset %s, bComponentUseFixedSkelBounds %d (no physics asset => mesh bounds shifted by the root bone's translation)"),
			*GetNameSafe(Target->GetPhysicsAsset()), Target->bComponentUseFixedSkelBounds ? 1 : 0);

		V.TargetIndex.SetNum(V.Bones.Num());
		for (int32 B = 0; B < V.Bones.Num(); ++B)
		{
			V.TargetIndex[B] = Target->GetBoneIndex(V.Bones[B]);
			V.MissingBones += V.TargetIndex[B] == INDEX_NONE ? 1 : 0;
			V.RootBone = V.Bones[B].ToString() == V.State.TargetRootBone ? B : V.RootBone;
			V.PelvisBone = V.Bones[B] == FName(TEXT("pelvis")) ? B : V.PelvisBone;
		}
		if (V.RootBone == INDEX_NONE || V.PelvisBone == INDEX_NONE)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("expected.csv lacks the root (%s) or pelvis."), *V.State.TargetRootBone);
			return;
		}
		for (int32 F = 0; F < V.State.NumFrames; F += FrameStep)
		{
			V.Frames.Add(F);
		}
		if (V.Frames.Last() != V.State.NumFrames - 1)
		{
			V.Frames.Add(V.State.NumFrames - 1); // always include the end (facing / displacement checks)
		}

		V.StageActor = StageActor;
		V.Target = Target;
		V.OriginalTime = StageActor->GetTime();
		V.PreviousForcedLod = Target->GetForcedLOD();
		Target->SetForcedLOD(1);
		V.bActive = true;
		GVerify = MoveTemp(V);
		// Move off the first frame first, so the first SetTime is a real change (SetTime early-outs on equality).
		StageActor->SetTime(static_cast<float>(GVerify.State.StartTimeCode - 1.0));
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("=== ReadbackSpike.Verify BEGIN: %d frames (step %d), %d bones, one frame per editor tick ==="),
			GVerify.Frames.Num(), FrameStep, GVerify.Bones.Num());
		GVerify.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&VerifyTick));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// RESTORE
	// ---------------------------------------------------------------------------------------------------------------

	static void Restore(const TArray<FString>& /*Args*/)
	{
		if (GVerify.bActive)
		{
			FinishVerify(TEXT("Restore requested"));
			FTSTicker::GetCoreTicker().RemoveTicker(GVerify.Ticker);
		}
		FReadbackState S;
		if (!LoadState(S) || !S.bActive)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("Nothing to restore (%s missing or inactive)."), *StatePath());
			return;
		}
		if (TouchesSq01(S.LayPath) || TouchesSq01(S.CacheDir) || FPaths::GetCleanFilename(S.CacheDir) != GSpikeFolderName)
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("REFUSED: state file names %s / %s - not a spike location. Edit nothing; inspect %s by hand."),
				*S.LayPath, *S.CacheDir, *StatePath());
			return;
		}

		// 1. Discard any unsaved (probe) edits on the cache layer, in both registries, while its file still exists.
		FString CppWhat;
		CppReloadIfLoaded(S.CachePath, CppWhat);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  cache layer: C++ %s; Python %s"), *CppWhat, *PyReloadIfLoaded(S.CachePath));

		// 2. D8 deactivation (unload_skel_anim_from_layer -> remove_payload, which saves the lay).
		UTheatreStatics::UnloadAnimationFromLayer(S.LayPath, S.SlotPath);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  DEACTIVATED via UTheatreStatics::UnloadAnimationFromLayer(%s, %s)."), *S.LayPath, *S.SlotPath);

		// 3. Byte-compare the lay with the backup; put the backup back if they differ.
		TArray<uint8> Now, Backup;
		if (!FFileHelper::LoadFileToArray(Backup, *S.BackupPath))
		{
			UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== RESTORE FAILED: backup %s unreadable. Lay left as-is. ==="), *S.BackupPath);
			return;
		}
		FFileHelper::LoadFileToArray(Now, *S.LayPath);
		if (Now == Backup)
		{
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  lay is byte-identical to the backup after deactivation (%d bytes)."), Now.Num());
		}
		else
		{
			FString Why;
			if (LayerDirtyAnywhere(S.LayPath, Why))
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== RESTORE HALTED: the lay differs from the backup AND has unsaved edits in memory (%s) - "
					"someone edited it during the spike; restoring bytes would discard that. Backup: %s ==="), *Why, *S.BackupPath);
				return;
			}
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  lay differs from the backup after deactivation (%d vs %d bytes, e.g. the over-hierarchy build_prim_hierarchy_over added) - restoring the backup bytes."),
				Now.Num(), Backup.Num());
			if (!FFileHelper::SaveArrayToFile(Backup, *S.LayPath))
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== RESTORE FAILED: could not write %s. Backup: %s ==="), *S.LayPath, *S.BackupPath);
				return;
			}
			CppReloadIfLoaded(S.LayPath, CppWhat);
			const FString PyWhat = PyReloadIfLoaded(S.LayPath);
			FFileHelper::LoadFileToArray(Now, *S.LayPath);
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  lay bytes restored (%s); in-memory lay: C++ %s, Python %s."),
				Now == Backup ? TEXT("byte-identical") : TEXT("STILL DIFFERENT"), *CppWhat, *PyWhat);
			if (Now != Backup)
			{
				UE_LOG(LogTheatreReadbackSpike, Error, TEXT("=== RESTORE FAILED: lay still differs from %s. ==="), *S.BackupPath);
				return;
			}
		}

		// 4. Delete only the spike folder.
		const bool bDeleted = IFileManager::Get().DeleteDirectory(*S.CacheDir, /*RequireExists=*/false, /*Tree=*/true);
		S.bActive = false;
		SaveState(S);
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("=== ReadbackSpike.Restore DONE: lay byte-identical to backup, spike folder %s %s. ==="),
			*S.CacheDir, bDeleted ? TEXT("deleted") : TEXT("NOT deleted (delete by hand)"));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// REGISTRY PROBE (doc 53 section 4.4(ii)): do UE's C++ USD runtime and the Python pxr share one Sdf registry?
	// ---------------------------------------------------------------------------------------------------------------

	struct FProbe
	{
		TWeakObjectPtr<AUsdStageActor> StageActor;
		FString Prefix;
		FDelegateHandle PrimChanged;
		FDelegateHandle LayersChanged;
		FDelegateHandle ObjectsChanged;
		double ArmedAt = 0.0;
	};
	static FProbe GProbe;

	static FString Stamp()
	{
		return FString::Printf(TEXT("%s +%.3fs"), *FDateTime::Now().ToString(TEXT("%H:%M:%S.%s")), FPlatformTime::Seconds() - GProbe.ArmedAt);
	}

	static void ProbeDisarm(const TArray<FString>& /*Args*/)
	{
		if (AUsdStageActor* A = GProbe.StageActor.Get())
		{
			A->OnPrimChanged.Remove(GProbe.PrimChanged);
			A->GetUsdListener().GetOnSdfLayersChanged().Remove(GProbe.LayersChanged);
			A->GetUsdListener().GetOnObjectsChanged().Remove(GProbe.ObjectsChanged);
		}
		const bool bWasArmed = GProbe.StageActor.IsValid();
		GProbe = FProbe();
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("RegistryProbe %s."), bWasArmed ? TEXT("disarmed") : TEXT("was not armed"));
	}

	static void ProbeArm(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("Usage: Theatre.GenAnim.RegistryProbe.Arm <primPathPrefix>"));
			return;
		}
		ProbeDisarm({});
		UWorld* World = EditorWorld();
		AUsdStageActor* A = World ? FindStageActor(World) : nullptr;
		if (!A)
		{
			return;
		}
		GProbe.StageActor = A;
		GProbe.Prefix = Args[0];
		GProbe.ArmedAt = FPlatformTime::Seconds();

		// (a) The stage actor's own post-processing notification.
		GProbe.PrimChanged = A->OnPrimChanged.AddLambda([](const FString& PrimPath, bool bResync)
		{
			if (PrimPath.StartsWith(GProbe.Prefix) || GProbe.Prefix.StartsWith(PrimPath))
			{
				UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  [probe %s] OnPrimChanged %s resync=%d"), *Stamp(), *PrimPath, bResync ? 1 : 0);
			}
		});
		// (b) Raw Sdf layer notices, as UE's listener received them - the most direct evidence that a write made
		// anywhere in the process reached THIS registry. Layer-space paths, so not prefix-filtered.
		GProbe.LayersChanged = A->GetUsdListener().GetOnSdfLayersChanged().AddLambda([](const UsdUtils::FLayerToSdfChangeList& Changes)
		{
			for (const TPair<UE::FSdfLayerWeak, UsdUtils::FSdfChangeList>& Layer : Changes)
			{
				for (const TPair<UE::FSdfPath, UsdUtils::FSdfChangeListEntry>& Entry : Layer.Value)
				{
					FString Fields;
					for (const UsdUtils::FFieldChange& Field : Entry.Value.FieldChanges)
					{
						Fields += Field.Field + TEXT(" ");
					}
					UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  [probe %s] SdfLayersChanged layer=%s path=%s fields=[%s]"),
						*Stamp(), *Layer.Key.GetIdentifier(), *Entry.Key.GetString(), *Fields.TrimEnd());
				}
			}
		});
		// (c) Composed-object notices (UsdNotice::ObjectsChanged), prefix-filtered.
		GProbe.ObjectsChanged = A->GetUsdListener().GetOnObjectsChanged().AddLambda(
			[](const UsdUtils::FObjectChangesByPath& Info, const UsdUtils::FObjectChangesByPath& Resync)
		{
			for (const auto& Pair : Info)
			{
				if (Pair.Key.StartsWith(GProbe.Prefix))
				{
					UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  [probe %s] ObjectsChanged INFO %s (%d entries)"), *Stamp(), *Pair.Key, Pair.Value.Num());
				}
			}
			for (const auto& Pair : Resync)
			{
				if (Pair.Key.StartsWith(GProbe.Prefix))
				{
					UE_LOG(LogTheatreReadbackSpike, Log, TEXT("  [probe %s] ObjectsChanged RESYNC %s (%d entries)"), *Stamp(), *Pair.Key, Pair.Value.Num());
				}
			}
		});
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("RegistryProbe ARMED on %s, prefix %s, at %s."), *A->GetName(), *GProbe.Prefix, *FDateTime::Now().ToString(TEXT("%H:%M:%S.%s")));
	}

	static void ProbeRead(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogTheatreReadbackSpike, Warning, TEXT("Usage: Theatre.GenAnim.RegistryProbe.Read <primPath> <attrName> [layerPath]"));
			return;
		}
		UWorld* World = EditorWorld();
		AUsdStageActor* A = World ? FindStageActor(World) : nullptr;
		if (!A)
		{
			return;
		}
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr Stage{static_cast<const AUsdStageActor*>(A)->GetUsdStage()};
		const pxr::UsdPrim Prim = Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*Args[0])));
		const pxr::UsdAttribute Attr = Prim ? Prim.GetAttribute(pxr::TfToken(TCHAR_TO_UTF8(*Args[1]))) : pxr::UsdAttribute();
		FString Value = TEXT("<no prim>");
		FString Layers;
		if (Prim && !Attr)
		{
			Value = TEXT("<no such attribute>");
		}
		else if (Attr)
		{
			pxr::VtValue V;
			Value = Attr.Get(&V, pxr::UsdTimeCode::Default()) ? FString(UTF8_TO_TCHAR(pxr::TfStringify(V).c_str())) : FString(TEXT("<no default value>"));
			for (const pxr::SdfPropertySpecHandle& Spec : Attr.GetPropertyStack(pxr::UsdTimeCode::Default()))
			{
				Layers += FString(UTF8_TO_TCHAR(Spec->GetLayer()->GetIdentifier().c_str())) + TEXT(" ; ");
			}
		}
		UE_LOG(LogTheatreReadbackSpike, Log, TEXT("[probe %s] C++ STAGE (stage actor) %s.%s = %s | opinions from: %s"),
			*Stamp(), *Args[0], *Args[1], *Value.Left(400), Layers.IsEmpty() ? TEXT("<none>") : *Layers);

		if (Args.Num() >= 3)
		{
			const FString LayerPath = NormalizePath(Args[2]);
			const FCppLayerInfo Cpp = CppLayer(LayerPath);
			bool bInStage = false;
			{
				pxr::TfErrorMark Mark;
				const pxr::SdfLayerHandle Handle = pxr::SdfLayer::Find(std::string(TCHAR_TO_UTF8(*ToFwd(LayerPath))));
				Mark.Clear();
				for (const pxr::SdfLayerHandle& Used : Stage->GetUsedLayers())
				{
					bInStage |= Handle && Used == Handle; // handle equality == the SAME SdfLayer object
				}
			}
			FString PyState = TEXT("<unsafe path>"), PyNonce = TEXT("<unsafe path>");
			if (SafeForPython(LayerPath))
			{
				PyState = PyLayerState(LayerPath);
				PyEval(FString::Printf(TEXT("(lambda L: 'NOT_LOADED' if L is None else str(L.customLayerData.get('theatre:probeNonce')))(%s.Layer.Find(r'%s'))"),
					GPySdf, *ToFwd(LayerPath)), PyNonce);
			}
			UE_LOG(LogTheatreReadbackSpike, Log, TEXT("[probe %s] C++ REGISTRY %s: %s, dirty=%d, identifier=%s, used by the stage actor's stage (same object)=%d, "
				"customLayerData theatre:probeNonce=%s | PYTHON REGISTRY: %s, nonce=%s"),
				*Stamp(), *LayerPath, Cpp.bLoaded ? TEXT("LOADED") : TEXT("NOT_LOADED"), Cpp.bDirty ? 1 : 0, *Cpp.Identifier, bInStage ? 1 : 0,
				Cpp.Nonce.IsEmpty() ? TEXT("<absent>") : *Cpp.Nonce, *PyState, *PyNonce);
		}
	}

	// ---------------------------------------------------------------------------------------------------------------

	static FAutoConsoleCommand GRecordCmd(TEXT("Theatre.GenAnim.ReadbackSpike.Record"),
		TEXT("SPIKE (doc 53 Phase B). Record the proxy from the slot's placement at 72 Hz, write the root-motion cache with UE's exporter, "
			 "back up + activate the lay. Usage: <slotPrimPath> <cacheOutPath> <seconds> x1 y1 z1 s1 [x y z s ...]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Record));

	static FAutoConsoleCommand GVerifyCmd(TEXT("Theatre.GenAnim.ReadbackSpike.Verify"),
		TEXT("SPIKE (doc 53 Phase B). Step the stage actor over every cached frame and compare its generated bones to the recording. Usage: [frameStep=1]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Verify));

	static FAutoConsoleCommand GRestoreCmd(TEXT("Theatre.GenAnim.ReadbackSpike.Restore"),
		TEXT("SPIKE (doc 53 Phase B). Deactivate (D8), restore the lay byte-for-byte from the backup if needed, delete the spike folder."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Restore));

	static FAutoConsoleCommand GProbeArmCmd(TEXT("Theatre.GenAnim.RegistryProbe.Arm"),
		TEXT("SPIKE (doc 53 4.4(ii)). Log every stage-actor prim change under a prefix, and every raw Sdf layer notice, with timestamps. Usage: <primPathPrefix>"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ProbeArm));

	static FAutoConsoleCommand GProbeReadCmd(TEXT("Theatre.GenAnim.RegistryProbe.Read"),
		TEXT("SPIKE (doc 53 4.4(ii)). Read an attribute through the stage actor's C++ stage; with a layer path, report both registries' view of it. "
			 "Usage: <primPath> <attrName> [layerPath]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ProbeRead));

	static FAutoConsoleCommand GProbeDisarmCmd(TEXT("Theatre.GenAnim.RegistryProbe.Disarm"),
		TEXT("SPIKE (doc 53 4.4(ii)). Stop the registry probe."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ProbeDisarm));
}

#endif // USE_USD_SDK && WITH_EDITOR
