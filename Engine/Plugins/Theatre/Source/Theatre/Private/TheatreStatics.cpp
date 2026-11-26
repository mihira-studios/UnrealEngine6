// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreStatics.h"
#include "Blocking/TheatreGenAnimDispatch.h"	// TheatreGenAnim::UnescapePythonStrRepr (TheatreExecutePythonCmdString)
#include "Statics/TheatreStageRefreshLibrary.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "USDStageActor.h"
#include "Containers/StringConv.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "UnrealUSDWrapper.h"
#include "USDClassesModule.h"
#include "USDConversionUtils.h"
#include "USDErrorUtils.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "Actions/TheatreOpenUsdStage.h"
#include "Engine/Blueprint.h"
#include "Editor.h"
#include "Systems/TheatreTimeline.h"
#include "ScopedTransaction.h"
#include "Misc/ITransaction.h"
#include "Engine/World.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
// FTransformInfo is forward-declared in TheatreStatics.h (reference params
// only); CaptureCineIntrinsics/BuildCameraIntrinsicTracks touch its members, so
// the definition is needed here.
#include "TimelineObjects/TheatreSection.h"
#include "Selection.h"
#include "ITheatreViewportService.h"
#include "LevelEditorViewport.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "TheatreStageSettings.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "EngineUtils.h"
#include "Widgets/STheatreToast.h"
#include "Framework/Application/SlateApplication.h"
#include "TheatreRecomposeMetrics.h"	// measurement only — gated by Theatre.Recompose.LogTimings
#include "Usd/TheatreSceneFormat.h"
#include "Sync/TheatreSync.h"


FString UTheatreStatics::TheatreExecutePythonCmd(const FString& PythonCmd, const TArray<FPythonArg>& Args, const TMap<FString, FPythonArg>& KeyArgs)
{
	TArray<TSharedPtr<FJsonValue>> JsonArgs;
	JsonArgs.Reserve(Args.Num());
	for (const FPythonArg& A : Args)
	{
		JsonArgs.Add(A.JsonValue);
	}
	
	TMap<FString, TSharedPtr<FJsonValue>> JsonKeyArgs;
	for (const auto& Pair : KeyArgs)
	{
		JsonKeyArgs.Add(Pair.Key, Pair.Value.JsonValue);
	}
	
	return TheatreExecutePythonCmd_Internal(PythonCmd, JsonArgs, JsonKeyArgs);
}


bool UTheatreStatics::TheatreExecutePythonCmdJson(const FString& PythonCmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutResultOrError)
{
	if (!IPythonScriptPlugin::Get())
	{
		OutResultOrError = TEXT("PythonScriptPlugin not loaded.");
		return false;
	}

	// Mirrors TheatreExecutePythonCmd_Internal's payload shape exactly (cmd/args/kwargs, base64 JSON,
	// theatre_dispatch(...) under EvaluateStatement) — duplicated rather than shared so this method can
	// report bSuccess + the real CommandResult without changing that method's existing contract for
	// every other caller. See this method's header comment (TheatreStatics.h) for why.
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("cmd"), *PythonCmd);
	Payload->SetArrayField(TEXT("args"), TArray<TSharedPtr<FJsonValue>>());
	// Attached as-is: FJsonObject::Values is keyed by the JSON module's shared-string type in this engine,
	// not FString, so taking a TMap<FString, ...> here did not compile at the call site.
	if (Kwargs->Values.Num() > 0)
	{
		Payload->SetObjectField(TEXT("kwargs"), Kwargs);
	}

	FString JsonStr;
	{
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonStr);
		FJsonSerializer::Serialize(Payload, Writer);
	}

	FTCHARToUTF8 Utf8Converter(*JsonStr);
	const TArray<uint8> Utf8Bytes(
		reinterpret_cast<const uint8*>(Utf8Converter.Get()),
		Utf8Converter.Length()
	);
	const FString B64Payload = FBase64::Encode(Utf8Bytes);

	FPythonCommandEx CmdEx;
	CmdEx.Command = FString::Printf(TEXT("theatre_dispatch('%s')"), *B64Payload);
	CmdEx.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;

	const bool bSuccess = IPythonScriptPlugin::Get()->ExecPythonCommandEx(CmdEx);
	OutResultOrError = CmdEx.CommandResult;
	if (!bSuccess)
	{
		UE_LOG(LogTemp, Error, TEXT("TheatreDispatch (json) Failed - cmd: %s payload %s error: %s"), *PythonCmd, *JsonStr, *OutResultOrError);
	}
	return bSuccess;
}


bool UTheatreStatics::IsValidBlockoutTag(const FString& Tag)
{
	// USD identifier rule, applied by hand rather than by regex: this runs on a drag-start /
	// drop path, and FRegexMatcher would be both heavier and less obvious than a range test.
	//
	// EXPLICIT ASCII RANGES, NOT FChar::IsAlpha/IsAlnum. Those forward to iswalpha/iswalnum for
	// WIDECHAR and are LOCALE-DEPENDENT: they accept accented and non-Latin letters, which USD's
	// SdfPath identifier grammar does not. Letting an accented or CJK tag through would author a
	// prim name USD rejects - precisely the silent failure this check exists to prevent.
	auto IsAsciiAlpha = [](TCHAR Ch)
	{
		return (Ch >= TEXT('A') && Ch <= TEXT('Z')) || (Ch >= TEXT('a') && Ch <= TEXT('z'));
	};
	auto IsAsciiDigit = [](TCHAR Ch) { return Ch >= TEXT('0') && Ch <= TEXT('9'); };

	if (Tag.IsEmpty())
	{
		return false;
	}
	if (!(IsAsciiAlpha(Tag[0]) || Tag[0] == TEXT('_')))
	{
		return false;
	}
	for (const TCHAR Ch : Tag)
	{
		if (!(IsAsciiAlpha(Ch) || IsAsciiDigit(Ch) || Ch == TEXT('_')))
		{
			return false;
		}
	}
	return true;
}

FString UTheatreStatics::ResolveBlockoutRootPath(const FTheatreBlockoutPlacement& Blockout)
{
	// A caller-supplied value wins; otherwise the project setting. See the header for why this
	// resolution is C++-side and must never be re-derived from PROJECTS_ROOT_DIR in Python.
	if (!Blockout.RootPath.IsEmpty())
	{
		return Blockout.RootPath;
	}
	return GetDefault<UTheatreStageSettings>()->RootPath.Path;
}

void UTheatreStatics::AddAssetToStage(const AUsdStageActor* Stage, const FString& AssetType, const FString& AssetCategory, const FString& AssetName,
	FVector Location, const FTheatreBlockoutPlacement& Blockout)
{
	// Return if the stage isn't valid
	if (!Stage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage actor found."));
		return;	
	}

	// Get the path to the stage
	const FString StagePath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage provided."));
		return;
	}

	// INVARIANT, not a UI concern: a blockout prim is named <Tag>_N at birth and is never renamed,
	// so an empty tag has no name to be born with. Refuse rather than author something that would
	// need the rename this design exists to remove. The USER-VISIBLE refusal lives at the drop site
	// (FAssetLibraryDataDragDropOp::OnDrop) - this is the backstop for every other caller
	// (AddUSDStage, the agent bridge, tests), which is why it only logs.
	if (Blockout.bIsBlockout && Blockout.Tag.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("AddAssetToStage: refusing blockout placement of '%s' - the blockout tag is empty."), *AssetName);
		return;
	}

	// SAME ONE-WAY DOOR, SAME REFUSAL. The tag becomes the prim name, and USD prim names must be
	// [A-Za-z_][A-Za-z0-9_]* - "My Pillar!" and "2x4" are not legal names. Trimming whitespace at
	// capture time (STheatreAssetLibrary::GetCurrentBlockoutTag) does not make a tag an identifier.
	// Refused, never sanitised: a rewritten tag would be permanent, invisible, and unattributable.
	if (Blockout.bIsBlockout && !IsValidBlockoutTag(Blockout.Tag))
	{
		UE_LOG(LogTemp, Error,
			TEXT("AddAssetToStage: refusing blockout placement of '%s' - the blockout tag '%s' is not a valid USD prim name (letters, digits and underscore only; cannot start with a digit)."),
			*AssetName, *Blockout.Tag);
		return;
	}

	// Convert the given arguments to arguments
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(AssetType));
	Args.Add(FPythonArg::From(AssetCategory));
	Args.Add(FPythonArg::From(AssetName));
	Args.Add(FPythonArg::From(Location));

	// The ONE place that knows the blockout kwarg key spellings. Empty for a catalog asset, so the
	// existing add_asset path is byte-identical to what it was.
	TMap<FString, FPythonArg> KeyArgs;
	if (Blockout.bIsBlockout)
	{
		// The project root crosses the boundary EXPLICITLY. The Python handlers must not read
		// PROJECTS_ROOT_DIR or derive it from get_context() - that env var points at the network
		// published-asset store, and blockout copies would silently land on the network drive.
		// Resolved in ResolveBlockoutRootPath so this backstop and the drop site's user-facing
		// refusal read the setting through one shared path. A caller-supplied value wins.
		const FString ProjRoot = ResolveBlockoutRootPath(Blockout);

		// FATAL, NOT A WARNING - and this used to fall through and dispatch anyway. The Python side
		// raises on an empty root, so the only thing the old warn-and-continue bought the user was a
		// traceback in the Output Log with no notification and nothing placed. Same class of defect
		// as an empty tag, so it gets the same treatment: refuse here. The USER-VISIBLE refusal
		// lives at the drop site (FAssetLibraryDataDragDropOp::OnDrop).
		if (ProjRoot.IsEmpty())
		{
			UE_LOG(LogTemp, Error,
				TEXT("AddAssetToStage: refusing blockout placement of '%s' - no project root (Project Settings -> Theatre Stage Settings -> RootPath is unset). The Python handler has nowhere to copy the kit item to."),
				*AssetName);
			return;
		}

		// name_base yields prim names <tag>_1, <tag>_2, ... on the Python side.
		KeyArgs.Add(TEXT("name_base"), FPythonArg::From(FString::Printf(TEXT("%s_"), *Blockout.Tag)));
		KeyArgs.Add(TEXT("blockout_tag"), FPythonArg::From(Blockout.Tag));
		KeyArgs.Add(TEXT("kit_source_dir"), FPythonArg::From(Blockout.KitSourceDir));
		KeyArgs.Add(TEXT("proj_root"), FPythonArg::From(ProjRoot));
	}

	// BUILD-COALESCE: the Python add_asset handler authors the asset across several independent,
	// un-transacted USD ops. With no active UE transaction GUndo is null, so AUsdStageActor's notice
	// listener takes the immediate-drain branch (USDStageActor.cpp: `if (GHandleNoticesImmediately ||
	// !GUndo)`) once PER op — each a full RegenerateAssets re-parse of the same tree. Wrapping the
	// dispatch in an FScopedTransaction sets GUndo!=null for the whole authoring window, so the notices
	// ACCUMULATE (AccumulatedInfo/ResyncChanges) instead of draining, and are flushed exactly ONCE at
	// PreTransactionFinalized (UTransBuffer::End -> AUsdStageActor::HandleTransactionStateChanged),
	// where the path-deduped PrimsToUpdate collapses the repeated same-prim parses into a single pass.
	// This is the engine's own intended pattern (see USD.HandleNoticesImmediately cvar doc + the
	// "put their Python USD changes within a UE scoped transaction" comment in USDStageActor.cpp).
	//
	// Verified against engine source (UE5.8): UTransBuffer::End() broadcasts PreTransactionFinalized
	// unconditionally on the ActiveCount==1/GUndo!=null state, independent of whether any UObject was
	// recorded — so the accumulated notices drain at close even for an otherwise-empty transaction.
	// The Stage->Modify() below is belt-and-suspenders: it records the actor into the transaction so the
	// entry is non-empty and the drop is a single, clean undo step (HandleAccumulatedNotices itself also
	// calls Modify() during the drain, so this is consistent with the engine's own flow).
	//
	// MEASUREMENT (Theatre.Recompose.LogTimings): the timer is declared OUTSIDE the block that
	// owns the transaction so its destructor runs strictly after the transaction's — the notice
	// drain (HandleAccumulatedNotices) happens in the transaction dtor, so a timer that closed
	// any earlier would report only the Python authoring time. See TheatreRecomposeMetrics.h.
	FTheatreScopedRecomposeTimer RecomposeTimer(TEXT("AddAssetToStage"), AssetName);
	{
		FScopedTransaction Transaction(NSLOCTEXT("Theatre", "TheatreAddAssetToStage", "Add Asset to Stage"));
		if (AUsdStageActor* MutableStage = const_cast<AUsdStageActor*>(Stage))
		{
			MutableStage->Modify();
		}

		// Execute the python command
		TheatreExecutePythonCmd(TEXT("add_asset"), Args, KeyArgs);
		RecomposeTimer.MarkAuthoringDone();
	}	// transaction destructs here -> PreTransactionFinalized -> HandleAccumulatedNotices
}

void UTheatreStatics::AddCameraToStage(const AUsdStageActor* Stage, FVector Location, FRotator Rotation)
{
	// Return if the stage isn't valid
	if (!Stage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage actor found."));
		return;
	}

	// Get the path to the stage
	const FString StagePath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage provided."));
		return;
	}
	
	const FQuat CamQuat = Rotation.Quaternion();
	//CamQuat = GetUSDOrientation(CamQuat, true);

	// Convert the given arguments to arguments
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(Location));
	Args.Add(FPythonArg::From(CamQuat));
	
	// Initially, we need to import pxr libraries as we need these to safely call the Gf.Quat
	FString Cmd = FString::Printf(TEXT("from pxr import Usd, Sdf, UsdGeom, Gf, Vt"));
	
	FPythonCommandEx CmdEx;
	CmdEx.Command = Cmd;
	CmdEx.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;

	const bool bSuccess = IPythonScriptPlugin::Get()->ExecPythonCommandEx(CmdEx);
	if (!bSuccess)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to execute Python command: from pxr import Usd, Sdf, UsdGeom, Gf, Vt"));
		return;
	}

	// Execute the python command
	TheatreExecutePythonCmd(TEXT("add_camera"), Args, TMap<FString, FPythonArg>());
}

void UTheatreStatics::AddLightToStage(const AUsdStageActor* Stage, const FString& Type, FVector Location, bool bShotOnly)
{
	// Return if the stage isn't valid
	if (!Stage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage actor found."));
		return;
	}

	// Get the path to the stage
	const FString StagePath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage provided."));
		return;
	}

	// Convert the given arguments to arguments
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(Type));
	Args.Add(FPythonArg::From(Location));

	TMap<FString, FPythonArg> KeyArgs;
	if (bShotOnly)
	{
		KeyArgs.Add(TEXT("shot_only"), FPythonArg::From(true));
	}

	// Execute the python command
	TheatreExecutePythonCmd(TEXT("add_light"), Args, KeyArgs);
}

void UTheatreStatics::DeleteSelected(const AUsdStageActor* Stage, TArray<UE::FUsdPrim> SelectedPrims)
{
	// Return if the stage isn't valid
	if (!Stage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage actor found."));
		return;	
	}

	// Get the path to the stage
	const FString StagePath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage provided."));
		return;
	}

	// BUILD-COALESCE (see AddAssetToStage): one transaction across all per-prim delete_asset ops so
	// their USD notices accumulate and drain once at PreTransactionFinalized rather than immediately
	// per op. Non-empty via Modify() -> single undoable step.
	FScopedTransaction Transaction(NSLOCTEXT("Theatre", "TheatreDeleteSelected", "Delete Selected Prims"));
	if (AUsdStageActor* MutableStage = const_cast<AUsdStageActor*>(Stage))
	{
		MutableStage->Modify();
	}

	for (UE::FUsdPrim Prim : SelectedPrims)
	{
		const FString PrimPath = Prim.GetPrimPath().GetString();

		TArray<FPythonArg> DupPosArgs;
		DupPosArgs.Add(FPythonArg::From(StagePath));
		DupPosArgs.Add(FPythonArg::From(PrimPath));

		TheatreExecutePythonCmd(TEXT("delete_asset"), DupPosArgs, TMap<FString, FPythonArg>());
	}
}

FSimpleMulticastDelegate UTheatreStatics::OnPreSaveStage;
FSimpleMulticastDelegate UTheatreStatics::OnPreStageRecompose;

namespace
{
	/**
	 * The unsaved layers of the sequence the stage is open on, which Save writes besides the edit target: every
	 * dirty, non-anonymous layer under the scene root's folder (master, a shot's lay and edits, takes, scene clips,
	 * manifest). Never the scene root - its sublayer list is runtime wiring (scene_clips or a shot's lay is inserted
	 * on entering a mode) and must never reach disk - nor the session layer, nor anything outside the sequence folder
	 * (published assets). bAllUsedLayers adds clip and payload layers to the search; false looks at the layer stack
	 * only, which is cheap enough to ask every tick.
	 */
	TArray<UE::FSdfLayer> CollectUnsavedSequenceLayers(const UE::FUsdStage& UsdStage, bool bAllUsedLayers)
	{
		TArray<UE::FSdfLayer> Out;
		if (!UsdStage)
		{
			return Out;
		}
		const FString RootPath = FPaths::ConvertRelativePathToFull(UsdStage.GetRootLayer().GetRealPath());
		if (RootPath.IsEmpty())
		{
			return Out;
		}
		FString SequenceDir = FPaths::GetPath(RootPath);
		FPaths::NormalizeDirectoryName(SequenceDir);
		SequenceDir += TEXT("/");
		const UE::FSdfLayer SessionLayer = UsdStage.GetSessionLayer();

		const TArray<UE::FSdfLayer> Layers = bAllUsedLayers ? UsdStage.GetUsedLayers() : UsdStage.GetLayerStack(/*bIncludeSessionLayers*/ false);
		for (const UE::FSdfLayer& Layer : Layers)
		{
			if (!Layer || Layer.IsAnonymous() || !Layer.IsDirty() || Layer == SessionLayer)
			{
				continue;
			}
			FString LayerPath = FPaths::ConvertRelativePathToFull(Layer.GetRealPath());
			FPaths::NormalizeFilename(LayerPath);
			if (LayerPath.IsEmpty() || FPaths::IsSamePath(LayerPath, RootPath) || !LayerPath.StartsWith(SequenceDir, ESearchCase::IgnoreCase))
			{
				continue;
			}
			Out.Add(Layer);
		}
		return Out;
	}
}

bool UTheatreStatics::HasUnsavedStageChanges(const AUsdStageActor* Stage)
{
	if (!Stage)
	{
		return false;
	}
	const UE::FUsdStage& UsdStage = Stage->GetUsdStage();
	if (!UsdStage)
	{
		return false;
	}
	const UE::FSdfLayer EditTarget = UsdStage.GetEditTarget();
	return (EditTarget && EditTarget.IsDirty()) || !CollectUnsavedSequenceLayers(UsdStage, /*bAllUsedLayers*/ false).IsEmpty();
}

void UTheatreStatics::SaveStage(const AUsdStageActor* Stage)
{
	// Scene view is view-only (lead 2026-11-05): its edit target is master, and anything dirty there was never meant
	// to be written from this view. Every USD save (toolbar Save, autosave, timeline Save, SaveScene) comes through here.
	if (IsShotDesignSceneView())
	{
		UE_LOG(LogTemp, Display, TEXT("[save] scene view is view-only - nothing saved (enter a shot or use Set Design)."));
		return;
	}

	// A scene made with a newer Theatre is open read-only (slice A0): the layers refuse Save() too, this is the logged refusal.
	if (TheatreSceneFormat::IsStageReadOnly(Stage))
	{
		TheatreSync::LogSaveRefused(Stage, TEXT("SaveStage"));	  // newer format OR show sync read-only (slice D1); throttled for autosave
		return;
	}

	// Pending, not-yet-authored edits (e.g. a console camera move released under 0.35s ago) land first.
	OnPreSaveStage.Broadcast();

	// Return if the stage isn't valid
	if (!Stage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage actor found."));
		return;	
	}

	// Get the path to the stage
	const FString StagePath = Stage->GetUsdStage().GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No stage provided."));
		return;
	}

	TArray<FPythonArg> DupPosArgs;
	DupPosArgs.Add(FPythonArg::From(StagePath));
	TheatreExecutePythonCmd(TEXT("save_root_layer"), DupPosArgs, TMap<FString, FPythonArg>());

	// Then every other unsaved layer of the sequence, so Save leaves nothing of it in memory.
	for (const UE::FSdfLayer& Layer : CollectUnsavedSequenceLayers(Stage->GetUsdStage(), /*bAllUsedLayers*/ true))
	{
		const bool bSaved = Layer.Save();
		UE_LOG(LogTemp, Log, TEXT("SaveStage: saved %s (%s)"), *FPaths::GetCleanFilename(Layer.GetRealPath()), bSaved ? TEXT("ok") : TEXT("FAILED"));
	}
}


void UTheatreStatics::CreateSceneStage(const FString& StagePath, const FString& EnvironmentName/* = ""*/, const TArray<FString>& Characters/* = TArray<FString>()*/)
{
	TArray<FPythonArg> DupPosArgs;
	DupPosArgs.Add(FPythonArg::From(StagePath));
	
	if (!EnvironmentName.IsEmpty())
		DupPosArgs.Add(FPythonArg::From(EnvironmentName));
	
	if (!Characters.IsEmpty())
		DupPosArgs.Add(FPythonArg::From(Characters));
	
	TheatreExecutePythonCmd(TEXT("create_scene_stage"), DupPosArgs, TMap<FString, FPythonArg>());

	OpenStage(StagePath);
}


void UTheatreStatics::OpenStage(const FString& StagePath)
{
	FTheatreOpenUsdStage OpenStageAction = FTheatreOpenUsdStage(StagePath);
	OpenStageAction.Execute();
}

FString UTheatreStatics::AddAnimationToLayer(const FString& LayerPath, const FString& PrimPath, const FString& SourceFilePath, float ShotStartFrame, float TimeOffset)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	Args.Add(FPythonArg::From(SourceFilePath));

	FString Cmd;
	TMap<FString, FPythonArg> KeyArgs;
	if (TimeOffset != 0.f)
	{
		// 4.0.1: neither import_camera_take nor load_skel_anim_to_layer accepts time_offset, so sending it (since the
		// KeyArgs wiring fix) made every take with a non-zero offset fail to activate. Before that fix the kwarg was
		// silently dropped; keep that behaviour, but say so. Implementing the offset is a separate change.
		UE_LOG(LogTemp, Warning, TEXT("AddAnimationToLayer: TimeOffset %.3f on %s is not supported yet and is ignored."), TimeOffset, *PrimPath);
	}
	if (IsCameraPrim(PrimPath))
	{
		Args.Add(FPythonArg::From(ShotStartFrame));
		Cmd = TEXT("import_camera_take");
		// 4.0.1: at scene format 3 import_camera_take registers its take on the shot (agent / script imports were invisible
		// on the timeline). Not this call: the calling camera Animation take IS the take's timeline row, and each of its
		// activations imports a new version. Needs the 4.0.1 theatre_py (shipped with this build; an older one rejects
		// the argument).
		KeyArgs.Add(TEXT("register_take"), FPythonArg::From(false));
	}
	else
	{
		Cmd = TEXT("load_skel_anim_to_layer");
	}

	// EvaluateStatement hands back Python's repr() of the handler's result (see
	// PythonScriptPlugin.cpp: PyObjectToUEStringRepr / PyObject_Repr) -- for
	// import_camera_take's string return this arrives single-quote-wrapped with
	// backslashes escaped, e.g. 'C:\\foo\\bar.usda' (same contract documented in
	// SaveAnimationForPrim/CreateAnimTake above). Only the camera branch's result
	// is ever consumed downstream -- callers cache it as
	// UTheatreAnimTake::LastImportedTakeFilePath and pass it back into
	// UnloadAnimationFromLayer for an exact-path sublayer eviction -- so it must
	// be unwrapped the same way, otherwise the eviction call silently no-ops
	// against a mangled path and reproduces the exact bug this plumbing exists to
	// fix. For the non-camera branch this normalizes load_skel_anim_to_layer's
	// stringified bool ("True"/"False"), which no caller reads; the normalization
	// is a no-op on that string.
	FString RetVal = TheatreExecutePythonCmd(Cmd, Args, KeyArgs);
	RetVal.TrimStartAndEndInline();
	if ((RetVal.StartsWith(TEXT("'")) && RetVal.EndsWith(TEXT("'"))) ||
		(RetVal.StartsWith(TEXT("\"")) && RetVal.EndsWith(TEXT("\""))))
	{
		RetVal = RetVal.Mid(1, RetVal.Len() - 2);
	}
	FPaths::NormalizeFilename(RetVal);      // '\' -> '/', collapsing the escaped '\\' to '//'
	FPaths::RemoveDuplicateSlashes(RetVal); // '//' -> '/'
	return RetVal;
}

void UTheatreStatics::UnloadAnimationFromLayer(const FString& LayerPath, const FString& PrimPath, const FString& TakeFilePathToRemove)
{
	TArray<FPythonArg> Args;
	FString Cmd;
	if (IsCameraPrim(PrimPath) && !TakeFilePathToRemove.IsEmpty())
	{
		// Camera takes accumulate as sublayers (import_camera_take never evicts
		// a prior one) -- unload_skel_anim_from_layer is a no-op against a
		// camera prim path (no theatre:skelRootSuffix attr), so evict by the
		// exact take file path instead.
		Args.Add(FPythonArg::From(LayerPath));
		Args.Add(FPythonArg::From(TakeFilePathToRemove));
		Cmd = TEXT("remove_camera_take_sublayer");
	}
	else
	{
		Args.Add(FPythonArg::From(LayerPath));
		Args.Add(FPythonArg::From(PrimPath));
		Cmd = TEXT("unload_skel_anim_from_layer");
	}

	TheatreExecutePythonCmd(Cmd, Args, TMap<FString, FPythonArg>());
}

void UTheatreStatics::RemovePayloadFromLayer(const FString& LayerPath, const FString& PrimPath)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	
	FString RetVal = TheatreExecutePythonCmd(TEXT("remove_payload"), Args, TMap<FString, FPythonArg>()).Replace(TEXT("'"), TEXT(""));
}

void UTheatreStatics::RemovePayloadFromLayer(const FString& LayerPath, const FString& PrimPath, const FString& AnimPath)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	Args.Add(FPythonArg::From(AnimPath));
	
	FString RetVal = TheatreExecutePythonCmd(TEXT("swap_payload"), Args, TMap<FString, FPythonArg>()).Replace(TEXT("'"), TEXT(""));
}

void UTheatreStatics::CaptureCineIntrinsics(FTransformInfo& Info, const UCineCameraComponent* Cine)
{
	if (!Cine)
	{
		// Leave every field at its zero default. Python sees a constant track
		// and discards it, which is exactly right: nothing was captured.
		return;
	}
	Info.FocusDistance          = Cine->CurrentFocusDistance;
	Info.FocalLength            = Cine->CurrentFocalLength;
	Info.Aperture               = Cine->CurrentAperture;
	Info.SensorWidth            = Cine->Filmback.SensorWidth;
	Info.SensorHeight           = Cine->Filmback.SensorHeight;
	Info.SensorHorizontalOffset = Cine->Filmback.SensorHorizontalOffset;
	Info.SensorVerticalOffset   = Cine->Filmback.SensorVerticalOffset;
}

void UTheatreStatics::CaptureTimedPose(FTheatreTimedPose& Pose, const USceneComponent* Camera, const UCineCameraComponent* Cine)
{
	const USceneComponent* Source = Cine ? Cine : Camera;
	if (!Source)
	{
		return;
	}
	Pose.Location = Source->GetComponentLocation();
	Pose.Rotation = Source->GetComponentQuat();
	if (Cine)
	{
		Pose.FocusDistance = Cine->FocusSettings.ManualFocusDistance;
		Pose.FocalLength = Cine->CurrentFocalLength;
		Pose.Aperture = Cine->CurrentAperture;
		Pose.SensorWidth = Cine->Filmback.SensorWidth;
		Pose.SensorHeight = Cine->Filmback.SensorHeight;
		Pose.SensorHorizontalOffset = Cine->Filmback.SensorHorizontalOffset;
		Pose.SensorVerticalOffset = Cine->Filmback.SensorVerticalOffset;
	}
}

void UTheatreStatics::ResampleTimedPoses(const TArray<FTheatreTimedPose>& Samples, TMap<FFrameNumber, FTransformInfo>& Out, int32 ShotStartFrame)
{
	Out.Reset();
	if (Samples.Num() == 0)
	{
		return;
	}
	// CeilToInt (not Round): a first sample a hair after a frame must not claim the frame before it.
	int32 FirstFrame = FMath::CeilToInt32(Samples[0].TimeCode - UE_KINDA_SMALL_NUMBER);
	if (ShotStartFrame != INDEX_NONE && ShotStartFrame < FirstFrame && Samples[0].TimeCode - ShotStartFrame < 2.0)
	{
		FirstFrame = ShotStartFrame; // clamps to the first sample's pose (Alpha 0 below)
	}
	const int32 LastFrame = FMath::Max(FirstFrame, FMath::FloorToInt32(Samples.Last().TimeCode + UE_KINDA_SMALL_NUMBER));

	int32 Index = 0;
	for (int32 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
	{
		while (Index + 1 < Samples.Num() && Samples[Index + 1].TimeCode <= Frame)
		{
			++Index;
		}
		const FTheatreTimedPose& A = Samples[Index];
		const FTheatreTimedPose& B = Samples[FMath::Min(Index + 1, Samples.Num() - 1)];
		const double Span = B.TimeCode - A.TimeCode;
		const float Alpha = Span > UE_KINDA_SMALL_NUMBER ? (float)FMath::Clamp((Frame - A.TimeCode) / Span, 0.0, 1.0) : 0.f;

		FTransformInfo Info;
		Info.Location = FMath::Lerp(A.Location, B.Location, Alpha);
		Info.Rotation = FQuat::Slerp(A.Rotation, B.Rotation, Alpha).GetNormalized().Rotator();
		Info.FocusDistance = FMath::Lerp(A.FocusDistance, B.FocusDistance, Alpha);
		Info.FocalLength = FMath::Lerp(A.FocalLength, B.FocalLength, Alpha);
		Info.Aperture = FMath::Lerp(A.Aperture, B.Aperture, Alpha);
		Info.SensorWidth = FMath::Lerp(A.SensorWidth, B.SensorWidth, Alpha);
		Info.SensorHeight = FMath::Lerp(A.SensorHeight, B.SensorHeight, Alpha);
		Info.SensorHorizontalOffset = FMath::Lerp(A.SensorHorizontalOffset, B.SensorHorizontalOffset, Alpha);
		Info.SensorVerticalOffset = FMath::Lerp(A.SensorVerticalOffset, B.SensorVerticalOffset, Alpha);
		Out.Add(FFrameNumber(Frame), Info);
	}
}

TMap<FString, TMap<int32, float>> UTheatreStatics::BuildCameraIntrinsicTracks(
	const TMap<FFrameNumber, FTransformInfo>& Recorded, const TArray<FFrameNumber>& Keys)
{
	// USD attribute names, not UE field names -- these strings are the wire
	// contract with save_animation._INTRINSIC_SPEC, and this is the only place
	// that spells them. focusDistance is absent on purpose: it travels in its
	// own FocusKeys argument so the pre-existing camera path stays untouched.
	TMap<FString, TMap<int32, float>> Tracks;
	TMap<int32, float>& Focal  = Tracks.Add(TEXT("focalLength"));
	TMap<int32, float>& FStop  = Tracks.Add(TEXT("fStop"));
	TMap<int32, float>& HAp    = Tracks.Add(TEXT("horizontalAperture"));
	TMap<int32, float>& VAp    = Tracks.Add(TEXT("verticalAperture"));
	TMap<int32, float>& HApOff = Tracks.Add(TEXT("horizontalApertureOffset"));
	TMap<int32, float>& VApOff = Tracks.Add(TEXT("verticalApertureOffset"));

	for (const FFrameNumber& Key : Keys)
	{
		const FTransformInfo* Info = Recorded.Find(Key);
		if (!Info)
		{
			continue;
		}
		Focal .Add(Key.Value, Info->FocalLength);
		FStop .Add(Key.Value, Info->Aperture);
		HAp   .Add(Key.Value, Info->SensorWidth);
		VAp   .Add(Key.Value, Info->SensorHeight);
		HApOff.Add(Key.Value, Info->SensorHorizontalOffset);
		VApOff.Add(Key.Value, Info->SensorVerticalOffset);
	}
	return Tracks;
}

FString UTheatreStatics::SaveAnimationForPrim(const FString& StagePath, const FString& LayerPath, const FString& PrimPath,
	const TMap<int32, FVector> LocKeys, const TMap<int32, FQuat> OrientKeys, const TMap<int32, float> FocusKeys /* = {} */,
	const FString TakeType /* = FString("anim")*/, const TMap<FString, TMap<int32, float>>& IntrinsicKeys /* = {} */)
{
	// Convert the given arguments to python arguments. Order must match
	// save_animation(stage_path, layout_layer_path, prim_path, t_anim_data,
	// r_anim_data, f_anim_data, prefix, intrinsic_anim_data).
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(LayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	Args.Add(FPythonArg::From(LocKeys));
	Args.Add(FPythonArg::From(OrientKeys));
	Args.Add(FPythonArg::From(FocusKeys));
	Args.Add(FPythonArg::From(TakeType));
	Args.Add(FPythonArg::From(IntrinsicKeys));

	// Initially, we need to import pxr libraries as we need these to safely call the Gf.Quat
	FString Cmd = FString::Printf(TEXT("from pxr import Usd, Sdf, UsdGeom, Gf, Vt"));

	FPythonCommandEx CmdEx;
	CmdEx.Command = Cmd;
	CmdEx.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;

	const bool bSuccess = IPythonScriptPlugin::Get()->ExecPythonCommandEx(CmdEx);
	if (!bSuccess)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to execute Python command: from pxr import Usd, Sdf, UsdGeom, Gf, Vt"));
		return FString();
	}

	// Execute the python command — returns the absolute path to the created take file.
	// EvaluateStatement hands back the Python repr of the path, e.g. 'C:\\foo\\bar.usda'
	// — single-quote-wrapped with backslashes escaped. Strip the wrapping quote (single
	// OR double) and normalize separators, otherwise the spurious quotes + doubled '\\'
	// get stored in TakeFilePath and later break the sublayer relpath match in
	// deactivate_take (the take never gets removed from the layout).
	FString TakePath = TheatreExecutePythonCmd(TEXT("save_animation"), Args, TMap<FString, FPythonArg>());
	TakePath.TrimStartAndEndInline();
	if ((TakePath.StartsWith(TEXT("'")) && TakePath.EndsWith(TEXT("'"))) ||
		(TakePath.StartsWith(TEXT("\"")) && TakePath.EndsWith(TEXT("\""))))
	{
		TakePath = TakePath.Mid(1, TakePath.Len() - 2);
	}
	FPaths::NormalizeFilename(TakePath);       // '\' -> '/', collapsing the escaped '\\' to '//'
	FPaths::RemoveDuplicateSlashes(TakePath);  // '//' -> '/'
	return TakePath;
}


FString UTheatreStatics::CreateAnimTake(const FString& LayoutLayerPath, const FString& PrimPath, const FString& AnimFilePath)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayoutLayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	Args.Add(FPythonArg::From(AnimFilePath));

	FString TakePath = TheatreExecutePythonCmd(TEXT("create_anim_take"), Args, TMap<FString, FPythonArg>());
	if (TakePath.StartsWith(TEXT("\"")) && TakePath.EndsWith(TEXT("\"")))
		TakePath = TakePath.Mid(1, TakePath.Len() - 2);
	return TakePath;
}


void UTheatreStatics::ActivateTake(const FString& LayoutLayerPath, const FString& TakeFilePath)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayoutLayerPath));
	Args.Add(FPythonArg::From(TakeFilePath));
	TheatreExecutePythonCmd(TEXT("activate_take"), Args, TMap<FString, FPythonArg>());
}


void UTheatreStatics::DeactivateTake(const FString& LayoutLayerPath, const FString& TakeFilePath)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(LayoutLayerPath));
	Args.Add(FPythonArg::From(TakeFilePath));
	TheatreExecutePythonCmd(TEXT("deactivate_take"), Args, TMap<FString, FPythonArg>());
}

void UTheatreStatics::RemovePrimLayerFromParentLayer(const FString& ParentLayerPath, const FString& PrimPath)
{
	// Convert the given args to PythonArgs
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(ParentLayerPath));
	Args.Add(FPythonArg::From(PrimPath));
	
	FString RetVal = TheatreExecutePythonCmd(TEXT("remove_sublayer"), Args, TMap<FString, FPythonArg>());
}

FString UTheatreStatics::GetTypeForAsset(const FString& AssetType)
{
	// Convert the given arguments to arguments
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(AssetType));

	// Execute the python command
	return TheatreExecutePythonCmd(TEXT("get_type_for_asset"), Args, TMap<FString, FPythonArg>()).Replace(TEXT("'"), TEXT(""));
}

FString UTheatreStatics::GetAssetPath(const FString& Category, const FString& Type, const FString& AssetName)
{
	// Convert the given arguments to arguments
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"))));
	Args.Add(FPythonArg::From(Category));
	Args.Add(FPythonArg::From(Type));
	Args.Add(FPythonArg::From(AssetName));

	// Execute the python command
	return TheatreExecutePythonCmd(TEXT("get_asset_path"), Args, TMap<FString, FPythonArg>()).Replace(TEXT("'"), TEXT("")).Replace(TEXT("\""), TEXT(""));
}

FString UTheatreStatics::GetAssetDetails()
{
	// Run the fetch assets script to get a string representation of the assets on the db
	return TheatreExecutePythonCmd(TEXT("fetch_assets"), TArray<FPythonArg>(), TMap<FString, FPythonArg>());
}

bool UTheatreStatics::TheatreExecutePythonCmdString(const FString& PythonCmd, FString& OutValue, FString& OutError)
{
	return TheatreExecutePythonCmdString(PythonCmd, MakeShared<FJsonObject>(), OutValue, OutError);
}

bool UTheatreStatics::TheatreExecutePythonCmdString(const FString& PythonCmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutValue, FString& OutError)
{
	OutValue.Reset();
	OutError.Reset();

	if (!IsInGameThread())
	{
		OutError = FString::Printf(TEXT("%s: must be called on the game thread"), *PythonCmd);
		return false;
	}

	FString Wire;
	if (!TheatreExecutePythonCmdJson(PythonCmd, Kwargs, Wire))
	{
		OutError = Wire.IsEmpty() ? FString::Printf(TEXT("%s raised (no message)"), *PythonCmd) : Wire;
		return false;
	}

	// theatre_dispatch always returns a Python str, so the wire text is always repr(<str>).
	return TheatreGenAnim::UnescapePythonStrRepr(Wire, OutValue, OutError);
}

TArray<FString> UTheatreStatics::ListPrimsOnStage(const FString& StagePath, const FString& PathPrefix, const FString& TypeName)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));

	TMap<FString, FPythonArg> KwArgs;
	// An empty prefix must fall through to the Python default of "/" — list_prims maps "/" to
	// the pseudo-root but treats any other value (including "") as a literal GetPrimAtPath lookup.
	if (!PathPrefix.IsEmpty())
		KwArgs.Add(TEXT("path_prefix"), FPythonArg::From(PathPrefix));
	if (!TypeName.IsEmpty())
		KwArgs.Add(TEXT("type_name"), FPythonArg::From(TypeName));

	FString ResultJson = TheatreExecutePythonCmd(TEXT("list_prims"), Args, KwArgs);

	// EvaluateStatement wraps string return values in single quotes — strip them.
	if (ResultJson.StartsWith(TEXT("'")) && ResultJson.EndsWith(TEXT("'")))
		ResultJson = ResultJson.Mid(1, ResultJson.Len() - 2);

	TArray<FString> Prims;
	TArray<TSharedPtr<FJsonValue>> JsonArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
	if (FJsonSerializer::Deserialize(Reader, JsonArray))
	{
		for (const TSharedPtr<FJsonValue>& Val : JsonArray)
		{
			FString Path;
			if (Val->TryGetString(Path) && !Path.IsEmpty())
				Prims.Add(Path);
		}
	}
	return Prims;
}


TArray<FString> UTheatreStatics::GetCategoriesForType(const FString& AssetType)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(AssetType));
	Args.Add(FPythonArg::From(FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"))));

	FString ResultJson = TheatreExecutePythonCmd(TEXT("fetch_categories_for_type"), Args, TMap<FString, FPythonArg>());
	
	if (ResultJson.StartsWith(TEXT("'")) && ResultJson.EndsWith(TEXT("'")))
		ResultJson = ResultJson.Mid(1, ResultJson.Len() - 2);

	TArray<FString> Categories;
	TArray<TSharedPtr<FJsonValue>> JsonArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
	if (FJsonSerializer::Deserialize(Reader, JsonArray))
	{
		for (const TSharedPtr<FJsonValue>& Val : JsonArray)
		{
			FString Cat;
			if (Val->TryGetString(Cat))
				Categories.Add(Cat);
		}
	}
	return Categories;
}

TArray<FString> UTheatreStatics::GetAssetsForType(const FString& AssetType)
{
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(AssetType));

	FString ResultJson = TheatreExecutePythonCmd(TEXT("fetch_assets_for_type"), Args, TMap<FString, FPythonArg>());
	
	if (ResultJson.StartsWith(TEXT("'")) && ResultJson.EndsWith(TEXT("'")))
		ResultJson = ResultJson.Mid(1, ResultJson.Len() - 2);

	TArray<FString> Assets;
	TArray<TSharedPtr<FJsonValue>> JsonArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
	if (FJsonSerializer::Deserialize(Reader, JsonArray))
	{
		for (const TSharedPtr<FJsonValue>& Val : JsonArray)
		{
			FString Cat;
			if (Val->TryGetString(Cat))
				Assets.Add(Cat);
		}
	}
	return Assets;
}

AActor* UTheatreStatics::SpawnActorFromBlueprint(const AUsdStageActor* Stage, const FString& PrimPath, const FString& BlueprintPath)
{
	if (PrimPath.IsEmpty())
		return nullptr;
	
	if (BlueprintPath.IsEmpty())
		return nullptr;
	
	if (!Stage)
		return nullptr;
	
	if (!GEditor)
		return nullptr;
	
	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
	if (!EditorWorld)
	{
		UE_LOG(LogTemp, Error, TEXT("EditorWorld is NULL"));
		return nullptr;
	}
	
	TSet<USceneComponent*> SelectedComponents;
	if (USceneComponent* GenComp = Stage->GetGeneratedComponent(PrimPath))
	{
		SelectedComponents.Add(GenComp);
	}
	
	TSet<AActor*> SelectedActors;
	for (TSet<USceneComponent*>::TIterator It(SelectedComponents); It; ++It)
	{
		if (AActor* Owner = (*It)->GetOwner())
		{
			// We always need the parent actor of the component to be selected
			SelectedActors.Add(Owner);

			// If we're going to select a root component, select the actor instead. This is useful
			// because if we later press "F" to focus on the prim, having the actor selected will use the entire
			// actor's bounding box and focus on something. If all we have selected is an empty scene component
			// however, the camera won't focus on anything
			if (*It == Owner->GetRootComponent())
			{
				It.RemoveCurrent();
			}
		}
	}
	if (SelectedActors.IsEmpty())
		return nullptr;
	
	// Get the USD Generated Actor	
	TArray<AActor*> ProxyActors = SelectedActors.Array();
	AActor* ProxyActor = ProxyActors[0];
	if (!ProxyActor)
		return nullptr;
	
	// Load the blueprint asset
	UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *BlueprintPath);
	if (!Blueprint)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to load Blueprint %s."), *BlueprintPath);
		return nullptr;
	}
	
	if (!Blueprint->GeneratedClass)
	{
		UE_LOG(LogTemp, Error, TEXT("Blueprint has no generated class %s"), *BlueprintPath);
		return nullptr;
	}
	
	// Spawn Parameters
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.bNoFail = true;
	
	// Spawn the actor
	AActor* SpawnedActor = EditorWorld->SpawnActor<AActor>(
		Blueprint->GeneratedClass,
		ProxyActor->GetActorLocation(),
		ProxyActor->GetActorRotation(),
		SpawnParams
	);
	if (!SpawnedActor)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to SpawnActor %s."), *BlueprintPath);
		return nullptr;
	}
	
	// For now, we will be trying to sett a property called "LinkedPrim" on the spawned actor.
	// This is an FString Property; but we could always set others this way too. 
	// Need to generalize this
	FProperty* LinkedPrimProp = SpawnedActor->GetClass()->FindPropertyByName(TEXT("LinkedPrim"));
	if (LinkedPrimProp)
	{
		if (FStrProperty* StrProp = CastField<FStrProperty>(LinkedPrimProp))
		{
			StrProp->SetPropertyValue_InContainer(SpawnedActor, PrimPath);
		}
	}
	
	// Hide the ProxyActor
	ProxyActor->SetHidden(true);
	return SpawnedActor;
}

FVector UTheatreStatics::GetUSDVector(const FVector& InVector)
{
	return FVector(InVector.X, -InVector.Y, InVector.Z);
}


FQuat UTheatreStatics::GetUSDOrientation(const FQuat& InQuat, bool bIsCamera/*=false*/)
{
	// UE Camera basis in world:
	const FVector UEFwd = InQuat.GetForwardVector();
	const FVector UEUp = InQuat.GetUpVector();
			
	// Convert into USD Scene basis
	const FVector Fwd = FVector(UEFwd.X, -UEFwd.Y, UEFwd.Z).GetSafeNormal();
	const FVector Up = FVector(UEUp.X, -UEUp.Y, UEUp.Z).GetSafeNormal();
	
	FMatrix M = FMatrix::Identity;
	
	if (bIsCamera)
	{
		// USD Camera Convention
		// local -Z = forward
		// local +Y = up
		// local +X = right
		const FVector ZAxis = (-Fwd).GetSafeNormal();
		const FVector XAxis = FVector::CrossProduct(Fwd, Up).GetSafeNormal(); // right
		const FVector YAxis = FVector::CrossProduct(ZAxis, XAxis).GetSafeNormal();
			
		// Build UE matrix from basis vectors
		M.SetAxis(0, XAxis);
		M.SetAxis(1, YAxis);
		M.SetAxis(2, ZAxis);
	}
	else
	{
		// Get the UE Basis Vectors
		const FVector XAxis = GetUSDVector(InQuat.GetAxisX()).GetSafeNormal();
		const FVector YAxis = GetUSDVector(InQuat.GetAxisY()).GetSafeNormal();
		const FVector ZAxis = GetUSDVector(InQuat.GetAxisZ()).GetSafeNormal();
		
		// Build the UE matrix from basis vectors
		M.SetAxis(0, XAxis);
		M.SetAxis(1, YAxis);
		M.SetAxis(2, ZAxis);
	}
	
	return FQuat(M);
}

bool UTheatreStatics::IsCameraPrim(const FString& PrimPath, const AUsdStageActor* StageActor)
{
	if (!StageActor)
	{
		IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
		StageActor = &UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	}
	const UE::FUsdPrim UsdPrim = StageActor ? StageActor->GetUsdStage().GetPrimAtPath(UE::FSdfPath(*PrimPath)) : UE::FUsdPrim();
	
	return UsdPrim.IsValid() ? UsdPrim.IsA(TEXT("Camera")) : false;
}

void UTheatreStatics::RefreshCameraGizmos(AUsdStageActor* StageActor)
{
	if (!IsValid(StageActor))
		return;

	UWorld* World = StageActor->GetWorld();
	if (!World)
		return;

	for (TActorIterator<ACineCameraActor> It(World); It; ++It)
	{
		ACineCameraActor* CamActor = *It;

		// Only touch actors this stage actor actually generated from a USD camera prim -
		// leaves user-placed cameras and take-recording VCam actors (TheatreVCamTake) alone.
		if (StageActor->GetSourcePrimPath(CamActor).IsEmpty())
			continue;

		if (UCineCameraComponent* CineComp = CamActor->GetCineCameraComponent())
		{
			// Re-set the same Filmback we already have: SetFilmback() is the public entry
			// point that calls the protected RecalcDerivedData(), which is what actually
			// refreshes AspectRatio/Filmback.SensorAspectRatio (see header comment on the
			// declaration for the full story). This is a value no-op, purely a recalc kick.
			CineComp->SetFilmback(CineComp->Filmback);
		}
	}
}

void UTheatreStatics::CycleCamera(bool bForward)
{
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor* StageActor = &UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	if (!IsValid(StageActor)) return;

	const FString StagePath = StageActor->RootLayer.FilePath;
	TArray<FString> AllPrims = ListPrimsOnStage(StagePath);

	TArray<FString> CameraPrims;
	for (const FString& PrimPath : AllPrims)
	{
		if (IsCameraPrim(PrimPath, StageActor))
			CameraPrims.Add(PrimPath);
	}

	if (CameraPrims.IsEmpty()) return;

	CameraPrims.Sort();

	TArray<ACineCameraActor*> CameraActors;
	for (const FString& PrimPath : CameraPrims)
	{
		if (USceneComponent* Comp = StageActor->GetGeneratedComponent(PrimPath))
		{
			if (ACineCameraActor* Cam = Cast<ACineCameraActor>(Comp->GetOwner()))
				CameraActors.Add(Cam);
		}
	}

	if (CameraActors.IsEmpty()) return;

	int32 CurrentIndex = INDEX_NONE;
	for (int32 i = 0; i < CameraActors.Num(); ++i)
	{
		if (GEditor->GetSelectedActors()->IsSelected(CameraActors[i]))
		{
			CurrentIndex = i;
			break;
		}
	}

	const int32 N = CameraActors.Num();
	const int32 NextIndex = (CurrentIndex == INDEX_NONE) ? 0 : (CurrentIndex + (bForward ? 1 : -1) + N) % N;

	GEditor->SelectNone(false, true);
	GEditor->SelectActor(CameraActors[NextIndex], true, true);
}

void UTheatreStatics::SetCameraPreviewEnabled(bool bEnabled)
{
	if (ULevelEditorViewportSettings* Settings = GetMutableDefault<ULevelEditorViewportSettings>())
	{
		Settings->bPreviewSelectedCameras = bEnabled;
	}
}

void UTheatreStatics::RefreshStage(AUsdStageActor* Stage)
{
	if (!Stage)
		return;

	// This used to call SetRootLayer(<the loaded root's own real path>), which AUsdStageActor::SetRootLayer
	// early-returns on (USDStageActor.cpp:2444-2453: the path points at the already-loaded root), so the toolbar
	// Refresh button never did anything. Now it re-translates the stage the actor already holds in memory: no layer
	// is reopened, reloaded or saved, so unsaved edits survive. The opt-in disk reload lives in stagelib.refresh_stage.
	FString Message;
	if (!UTheatreStageRefreshLibrary::RetranslateStageActor(Stage, Message))
	{
		UE_LOG(LogTemp, Warning, TEXT("Refresh Stage: %s"), *Message);
	}
}

void UTheatreStatics::EnterShotDesign(const FString& StagePath)
{
	OnPreStageRecompose.Broadcast();

	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	
	// Guard only: dispatching a layer-stack mutation is meaningless with no stage actor loaded.
	AUsdStageActor* Stage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		Stage = *It;
		break;
	}
	
	if (!Stage) return;
	
	// NO TRANSACTION — deliberate, and the opposite of the BUILD-COALESCE treatment AddAssetToStage
	// gets. This rewrites the scene root's subLayerPaths, and UUsdTransactor cannot represent a
	// layer-stack change: USD reports it as a pseudo-root info change on the `subLayers` /
	// `subLayerOffsets` fields, whose VtValues are std::vector<std::string> / SdfLayerOffsetVector.
	// UsdToUnreal::ConvertValue has no case for either and returns false (USDValueConversion.cpp),
	// and USDTransactor.cpp:234 drops that failure silently, recording an EMPTY value. Undo then
	// feeds the empty value to ApplyStageMetadataChange, which takes the IsEmpty() branch and calls
	// Stage.ClearMetadata("subLayers") (USDTransactor.cpp:673) — emptying the scene root's sublayer
	// list, i.e. dropping the master out of the composition entirely. The composition-induced
	// resync on /world is likewise replayed as a literal prim add/remove against the edit target
	// (ApplyPrimChange -> RemoveAllLocalPrimSpecs, USDTransactor.cpp:330), deleting the scope
	// hierarchy from the scene root. Both are unrecoverable in-session and autosave persists them.
	//
	// Nulling GUndo makes FUsdTransactorImpl::Update early-return (USDTransactor.cpp:933), so the
	// change is never recorded and there is nothing to replay. The guard is explicit rather than
	// relying on the absence of FScopedTransaction here, so an ambient transaction further up the
	// call stack cannot re-arm it.
	//
	// Nothing is lost by not coalescing: this authors ONE subLayerPaths assignment, so there is a
	// single notice, and it drains through the !GUndo branch of AUsdStageActor::OnUsdObjectsChanged
	// during the dispatch instead of at PreTransactionFinalized. That also collapses authoring and
	// rebuild into one window, so the timer reports a total with no authoring/drain split.
	FTheatreScopedRecomposeTimer RecomposeTimer(TEXT("EnterShotDesign"), StagePath);
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	TheatreExecutePythonCmd(TEXT("enter_shot_design"), Args, TMap<FString, FPythonArg>());

	// A read-only scene: lock the scene_clips / clip layers this just composed (a sublayer insert is not a stage change).
	TheatreSceneFormat::RelockReadOnlyLayers(*Stage);
}

void UTheatreStatics::ExitShotDesign(const FString& StagePath)
{
	OnPreStageRecompose.Broadcast();

	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	
	// Guard only: dispatching a layer-stack mutation is meaningless with no stage actor loaded.
	AUsdStageActor* Stage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		Stage = *It;
		break;
	}
	
	if (!Stage) return;
	
	// NO TRANSACTION — same layer-stack reasoning as EnterShotDesign; see the comment there.
	FTheatreScopedRecomposeTimer RecomposeTimer(TEXT("ExitShotDesign"), StagePath);
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	TheatreExecutePythonCmd(TEXT("exit_shot_design"), Args, TMap<FString, FPythonArg>());
}

namespace
{
	// Backing storage for the cross-module mode mirror (see TheatreStatics.h). Plain module-level
	// static, matching bIsShotDesignMode's own character on the TheatreEditor side: queryable state,
	// no change notification.
	bool bTheatreIsShotDesignModeMirror = false;
}

bool UTheatreStatics::IsShotDesignMode()
{
	return bTheatreIsShotDesignModeMirror;
}

bool UTheatreStatics::IsShotDesignSceneView()
{
	if (!bTheatreIsShotDesignModeMirror || !GEditor)
	{
		return false;
	}
	const UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return Timeline && Timeline->GetCurrentShot() == nullptr;
}

void UTheatreStatics::SetShotDesignModeFlag(bool bInShotDesignMode)
{
	bTheatreIsShotDesignModeMirror = bInShotDesignMode;

	RefreshCameraBodyVisibility();
}

void UTheatreStatics::RefreshCameraBodyVisibility()
{
	// Lead 2026-11-04 ("that's a regression"): camera bodies show in Set Design and inside a shot; only Shot Design's scene
	// (clip) view - no shot loaded - hides them. (The 2026-11-02 rule hid them everywhere in Shot Design.)
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const bool bInShot = Timeline && Timeline->GetCurrentShot() != nullptr;
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetCameraBodiesVisible(!bTheatreIsShotDesignModeMirror || bInShot);
	}
}

bool UTheatreStatics::UpdateShotClip(const FString& SceneRootPath, const FString& ShotName, float ShotStart, float ShotEnd, const FString& ShotCam, bool bUpdatePlaylist, FString* OutError)
{
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
	Kwargs->SetStringField(TEXT("shot_name"), ShotName);
	Kwargs->SetNumberField(TEXT("master_start"), 0.0);
	Kwargs->SetNumberField(TEXT("shot_start"), ShotStart);
	Kwargs->SetNumberField(TEXT("shot_end"), ShotEnd);
	Kwargs->SetStringField(TEXT("shot_cam"), ShotCam);
	Kwargs->SetBoolField(TEXT("update_playlist"), bUpdatePlaylist);

	// NO TRANSACTION — same layer reasoning as EnterShotDesign; see the comment there.
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	FString ResultOrError;
	const bool bOk = TheatreExecutePythonCmdJson(TEXT("add_shot_clip"), Kwargs, ResultOrError);
	if (!bOk && OutError)
	{
		*OutError = ResultOrError;
	}
	return bOk;
}

void UTheatreStatics::EnterShot(const FString& StagePath, const FString& ShotName)
{
	OnPreStageRecompose.Broadcast();

	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(ShotName));
	
	// Guard only: dispatching a layer-stack mutation is meaningless with no stage actor loaded.
	AUsdStageActor* Stage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		Stage = *It;
		break;
	}
	
	if (!Stage) return;
	
	// NO TRANSACTION — same layer-stack-insert shape as EnterShotDesign; see the comment there.
	FTheatreScopedRecomposeTimer RecomposeTimer(TEXT("EnterShot"), ShotName);
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	TheatreExecutePythonCmd(TEXT("enter_shot"), Args, TMap<FString, FPythonArg>());

	// A read-only scene: lock the shot's lay / edits / take layers this just composed (a sublayer insert is not a stage change).
	TheatreSceneFormat::RelockReadOnlyLayers(*Stage);
}

bool UTheatreStatics::ExitShot(const FString& StagePath, const FString& ShotName, float MasterStart, float ShotStart, float ShotEnd, const FString& ShotCam, const TArray<FString>& ShotOrder, FString* OutError)
{
	OnPreStageRecompose.Broadcast();

	// Guard only: dispatching a layer-stack mutation is meaningless with no stage actor loaded.
	AUsdStageActor* Stage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		Stage = *It;
		break;
	}

	if (!Stage)
	{
		if (OutError)
		{
			*OutError = TEXT("no USD stage actor loaded");
		}
		return false;
	}

	// Keyword args through the Json dispatcher: it is the one that reports success. The plain TheatreExecutePythonCmd
	// only logs a failed dispatch, and the caller then left the shot on top of a half-run exit_shot.
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot_name"), ShotName);
	Kwargs->SetNumberField(TEXT("master_start"), MasterStart);
	Kwargs->SetNumberField(TEXT("shot_start"), ShotStart);
	Kwargs->SetNumberField(TEXT("shot_end"), ShotEnd);
	Kwargs->SetStringField(TEXT("shot_cam"), ShotCam);
	Kwargs->SetField(TEXT("shot_order"), TheatreJson::Val(ShotOrder));

	// NO TRANSACTION — same layer-stack reasoning as EnterShotDesign; see the comment there.
	FTheatreScopedRecomposeTimer RecomposeTimer(TEXT("ExitShot"), ShotName);
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	FString ResultOrError;
	const bool bOk = TheatreExecutePythonCmdJson(TEXT("exit_shot"), Kwargs, ResultOrError);
	if (!bOk && OutError)
	{
		*OutError = ResultOrError;
	}
	return bOk;
}

bool UTheatreStatics::RebuildSceneClips(const FString& SceneRootPath, const TArray<FString>& ShotOrder, bool bRegenerateManifest, FString* OutError)
{
	TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
	Kwargs->SetField(TEXT("shot_order"), TheatreJson::Val(ShotOrder));
	Kwargs->SetBoolField(TEXT("regenerate_manifest"), bRegenerateManifest);

	// NO TRANSACTION — same layer reasoning as EnterShotDesign; see the comment there.
	TGuardValue<ITransaction*> SuppressTransaction{GUndo, nullptr};

	FString ResultOrError;
	const bool bOk = TheatreExecutePythonCmdJson(TEXT("rebuild_scene_clips"), Kwargs, ResultOrError);
	if (!bOk && OutError)
	{
		*OutError = ResultOrError;
	}
	return bOk;
}

void UTheatreStatics::ShowUserNotice(const FString& Message, float DurationSeconds)
{
	UE_LOG(LogTemp, Warning, TEXT("[notice] %s"), *Message);
	// A toast mounted into a shell that is tearing down has nothing to draw on; the log line is the record.
	if (IsEngineExitRequested() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	STheatreToast::Show(FText::FromString(Message), FMath::Max(DurationSeconds, 1.f));
}

FString UTheatreStatics::GetShotLayBaseName(const FString& LayerIdentifierOrPath)
{
	// '*_lay_v<digits>.usda', never '*_lay_v<digits>_edits.usda' (stagelib._shot_root_guard.LAY_SUBLAYER_PATTERN).
	// Matched on the file name only, so a relative sublayer entry and an absolute identifier give the same answer.
	const FString Name = FPaths::GetCleanFilename(LayerIdentifierOrPath);
	if (!Name.EndsWith(TEXT(".usda")))
	{
		return FString();
	}
	const FString Stem = Name.LeftChop(5);
	int32 Index = Stem.Len();
	while (Index > 0 && FChar::IsDigit(Stem[Index - 1]))
	{
		--Index;
	}
	if (Index == Stem.Len() || !Stem.Left(Index).EndsWith(TEXT("_lay_v")))
	{
		return FString();
	}
	return Stem.Left(Index - 6);
}

bool UTheatreStatics::IsSceneRootInShotForm(const UE::FSdfLayer& Layer, TArray<FString>* OutLayEntries)
{
	if (!Layer)
	{
		return false;
	}

	// {seq}_scene.usda, {seq} = the containing directory's name (stagelib._shot_root_guard.is_scene_root).
	const FString RealPath = Layer.GetRealPath().Replace(TEXT("\\"), TEXT("/"));
	const FString SeqName = FPaths::GetCleanFilename(FPaths::GetPath(RealPath));
	if (SeqName.IsEmpty() || !FPaths::GetCleanFilename(RealPath).Equals(SeqName + TEXT("_scene.usda"), ESearchCase::IgnoreCase))
	{
		return false;
	}

	bool bFound = false;
	for (const FString& Entry : Layer.GetSubLayerPaths())
	{
		if (!GetShotLayBaseName(Entry).IsEmpty())
		{
			bFound = true;
			if (OutLayEntries)
			{
				OutLayEntries->Add(Entry);
			}
		}
	}
	return bFound;
}

FString UTheatreStatics::UpdateMasterClips(const UTheatreScene* Scene)
{
	if (!Scene)
		return FString();
	
	const UTheatreStageSettings* StageSettings = GetDefault<UTheatreStageSettings>();
	const FString ProjRoot = StageSettings->RootPath.Path;
	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	
	if (ProjRoot.IsEmpty() || Proj.IsEmpty() || SeqName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("UpdateMasterClips: missing env vars: MVL_PROJ_ROOT / MVL_PROJECT / MVL_SCOPE"))
		return FString();
	}
	
	// Build the shots JSON array
	// Recompute master frame offsets from ShotDuration - do NOT use Shot->StartFrame
	TArray<TSharedPtr<FJsonValue>> ShotArray;
	int32 MasterOffset = 0;
	const float FrameRate = 24.0f;
	
	for (const UTheatreShots* Shot : Scene->GetShots())
	{
		if (!Shot)
			continue;
		
		const int32 DurationFrames = (int32)(Shot->ShotDuration * FrameRate);

		// UsdStagePath may have been stored with surrounding double-quote chars if it came
		// from a Python EvaluateStatement return without quote-stripping. Remove them.
		FString ShotPath = Shot->UsdStagePath;
		if (ShotPath.StartsWith(TEXT("\"")) && ShotPath.EndsWith(TEXT("\"")))
			ShotPath = ShotPath.Mid(1, ShotPath.Len() - 2);
		FPaths::NormalizeFilename(ShotPath);

		TSharedPtr<FJsonObject> ShotObj = MakeShared<FJsonObject>();
		ShotObj->SetStringField(TEXT("path"), ShotPath);
		ShotObj->SetNumberField(TEXT("master_start"), static_cast<double>(MasterOffset));
		ShotObj->SetNumberField(TEXT("shot_start"), static_cast<double>(Shot->ShotStartFrame.Value));
		ShotObj->SetNumberField(TEXT("shot_end"), static_cast<double>(Shot->GetEndFrame().Value));
		
		ShotArray.Add(MakeShared<FJsonValueObject>(ShotObj));
		MasterOffset += DurationFrames;
	}
	
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(ProjRoot));
	Args.Add(FPythonArg::From(Proj));
	Args.Add(FPythonArg::From(SeqName));
	Args.Add(FPythonArg::FromJson(MakeShared<FJsonValueArray>(ShotArray)));
	
	FString Result = TheatreExecutePythonCmd(TEXT("update_master_clips"), Args, {});
	if (Result.StartsWith(TEXT("\"")) && Result.EndsWith(TEXT("\"")))
		Result = Result.Mid(1, Result.Len() - 2);

	return Result; 
}

FString UTheatreStatics::TheatreExecutePythonCmd_Internal(const FString& PythonCmd, const TArray<TSharedPtr<FJsonValue>>& Args, const TMap<FString, TSharedPtr<FJsonValue>>& KeyArgs)
{
	if (!IPythonScriptPlugin::Get())
	{
		UE_LOG(LogTemp, Error, TEXT("PythonScriptPlugin not loaded."));
		return FString::Printf(TEXT(""));
	}
	
	// Build the JSON payload
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("cmd"), *PythonCmd);
	Payload->SetArrayField(TEXT("args"), Args);
	
	// theatre_dispatch reads payload["kwargs"] (theatre_dispatch.py) and splats it into the
	// handler. The object below was previously built and then DROPPED -- never attached to
	// Payload -- so every kwarg the plugin has ever passed was silently discarded and every
	// handler ran on its declared defaults. Attaching it is the fix.
	//
	// The Num() > 0 guard is deliberate: callers that pass no kwargs keep emitting a payload
	// with no "kwargs" member at all, byte-identical to the pre-fix wire format. That bounds
	// the behaviour change to exactly the call sites that actually populate KeyArgs.
	if (KeyArgs.Num() > 0)
	{
		TSharedRef<FJsonObject> KwargsObject = MakeShared<FJsonObject>();
		for (const auto& Pair : KeyArgs)
		{
			KwargsObject->SetField(Pair.Key, Pair.Value);
		}
		Payload->SetObjectField(TEXT("kwargs"), KwargsObject);
	}

	FString JsonStr;
	{
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = 
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonStr);
		FJsonSerializer::Serialize(Payload, Writer);
	}
	
	// Base64Encode the JSON payload - makes it safe to embed in any python string literal
	FTCHARToUTF8 Utf8Converter(*JsonStr);
	const TArray<uint8> Utf8Bytes(
		reinterpret_cast<const uint8*>(Utf8Converter.Get()),
		Utf8Converter.Length()
	);
	
	const FString B64Payload = FBase64::Encode(Utf8Bytes);
	
	// Call the single python dispatcher entry point
	const FString Cmd = FString::Printf(TEXT("theatre_dispatch('%s')"), *B64Payload);
	
	FPythonCommandEx CmdEx;
	CmdEx.Command = Cmd;
	CmdEx.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;

	const bool bSuccess = IPythonScriptPlugin::Get()->ExecPythonCommandEx(CmdEx);
	if (!bSuccess)
	{
		UE_LOG(LogTemp, Error, TEXT("TheatreDispatch Failed - cmd: %s payload %s"), *PythonCmd, *JsonStr);
		return FString::Printf(TEXT(""));
	}
	
	// Command Result is a plain string from python's str() / json.dumps().
	// No need to strip surrounding quotes
	return CmdEx.CommandResult;
}
