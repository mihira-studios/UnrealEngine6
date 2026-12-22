// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"
#include "USDStageActor.h"
#include "UsdWrappers/ForwardDeclarations.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreStatics.generated.h"


class AUsdStageActor;
class UCineCameraComponent;
struct FTheatreAssetDefinition;
struct FTransformInfo;

/** One camera pose captured during a recording, stamped with the exact (fractional) stage time the
 *  frame showed. Shared by the Controller and VCam capture workers (UTheatreStatics::ResampleTimedPoses). */
struct FTheatreTimedPose
{
	double TimeCode = 0.0;
	FVector Location = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	/** Focus distance (the operator's ManualFocusDistance) and every captured lens intrinsic. */
	float FocusDistance = 0.f;
	float FocalLength = 0.f;
	float Aperture = 0.f;
	float SensorWidth = 0.f;
	float SensorHeight = 0.f;
	float SensorHorizontalOffset = 0.f;
	float SensorVerticalOffset = 0.f;
};


namespace UE
{
	class FUsdPrim;
}

namespace TheatreJson
{
	inline TSharedPtr<FJsonValue> Val(const FString& V)
	{
		return MakeShared<FJsonValueString>(V);
	}
	
	inline TSharedPtr<FJsonValue> Val(const TCHAR* V)
	{
		return MakeShared<FJsonValueString>(FString(V));
	}

	inline TSharedPtr<FJsonValue> Val(bool V)
	{
		return MakeShared<FJsonValueBoolean>(V);
	}

	inline TSharedPtr<FJsonValue> Val(float V)
	{
		return MakeShared<FJsonValueNumber>(static_cast<double>(V));
	}

	inline TSharedPtr<FJsonValue> Val(double V)
	{
		return MakeShared<FJsonValueNumber>(V);
	}

	inline TSharedPtr<FJsonValue> Val(int32 V)
	{
		return MakeShared<FJsonValueNumber>(static_cast<double>(V));
	}

	inline TSharedPtr<FJsonValue> Val(int64 V)
	{
		return MakeShared<FJsonValueNumber>(static_cast<double>(V));
	}
	
	inline TSharedPtr<FJsonValue> Val(const FFrameNumber& V)
	{
		return MakeShared<FJsonValueNumber>(static_cast<double>(V.Value));
	}

	inline TSharedPtr<FJsonValue> Val(const FVector& V)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("__type__"), TEXT("vec3"));
		Obj->SetNumberField(TEXT("x"), V.X);
		Obj->SetNumberField(TEXT("y"), V.Y);
		Obj->SetNumberField(TEXT("z"), V.Z);
		return MakeShared<FJsonValueObject>(Obj);
	}
	
	inline TSharedPtr<FJsonValue> Val(const FQuat& Q)
	{
		// UE FQuat stores X, Y, Z, W
		// USD Gf.Quatf wants (real=W, imag=Vec3f(X,Y,Z))
		// The dispatcher applies the same convention that was previously handled
		// by the Expr(FQuat) overload: store components and let python decide.
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("__type__"), TEXT("quatf"));
		Obj->SetNumberField(TEXT("w"), Q.W);
		Obj->SetNumberField(TEXT("x"), Q.X);
		Obj->SetNumberField(TEXT("y"), Q.Y);
		Obj->SetNumberField(TEXT("z"), Q.Z);
		return MakeShared<FJsonValueObject>(Obj);
	}

	inline TSharedPtr<FJsonValue> Val(const FRotator& R)
	{
		// Take in the rotator and for USD compatibility, write out a quaternion
		FQuat CQ = R.Quaternion();
		// CQ.X = -CQ.X;
		// CQ.Z = -CQ.Z;
		return Val(CQ);
	}

	inline TSharedPtr<FJsonValue> Val(const FTransform& T)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("__type__"), TEXT("transform"));
		Obj->SetField(TEXT("location"), Val(T.GetLocation()));
		Obj->SetField(TEXT("rotation"), Val(T.GetRotation()));
		Obj->SetField(TEXT("scale"), Val(T.GetScale3D()));
		return MakeShared<FJsonValueObject>(Obj);
	}
	
	// Array -> Python List
	template<typename T>
	inline TSharedPtr<FJsonValue> Val(const TArray<T>& Array)
	{
		TArray<TSharedPtr<FJsonValue>> Items;
		Items.Reserve(Array.Num());
		for (const auto& Item : Array)
		{
			Items.Add(Val(Item));
		}
		return MakeShared<FJsonValueArray>(Items);
	}
	
	// TimeSampled Map -> TMap<int32, T> is serialized as a JSON Object
	// with string keys so that the integer time codes survive the round trip
	// without loss of precision
	template<typename T>
	inline TSharedPtr<FJsonValue> Val(const TMap<int32, T>& TimeSamples)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		TArray<int32> Keys;
		TimeSamples.GetKeys(Keys);
		Keys.Sort();
		
		for (int32 Key : Keys)
		{
			Obj->SetField(LexToString(Key), Val(TimeSamples[Key]));
		}
		return MakeShared<FJsonValueObject>(Obj);
	}
	
	// FFrameNumber Variant for the above
	template<typename T>
	inline TSharedPtr<FJsonValue> Val(const TMap<FFrameNumber, T>& TimeSamples)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		TArray<FFrameNumber> Keys;
		TimeSamples.GetKeys(Keys);
		Keys.Sort([](const FFrameNumber& A, const FFrameNumber& B){ return A.Value < B.Value; });
		
		for (FFrameNumber& Key : Keys)
		{
			Obj->SetField(LexToString(Key.Value), Val(TimeSamples[Key]));
		}
		return MakeShared<FJsonValueObject>(Obj);
	}

	// String-keyed Map -> Python dict with STRING keys. Used for
	// {usd_attr_name: {frame: value}} intrinsic bundles; nests with the
	// TMap<int32, T> overload above, so TMap<FString, TMap<int32, float>>
	// serializes with no extra work.
	//
	// theatre_dispatch._decode (theatre_dispatch.py:105) passes a plain dict
	// through key-for-key without converting keys, which is why every Python
	// handler already does int(tc) on its time-sample keys -- the same applies
	// to the inner maps here. Nothing on the Python side needs to change.
	template<typename T>
	inline TSharedPtr<FJsonValue> Val(const TMap<FString, T>& Map)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		TArray<FString> Keys;
		Map.GetKeys(Keys);
		Keys.Sort();   // deterministic payload -> diffable, cache-friendly
		for (const FString& Key : Keys)
		{
			Obj->SetField(Key, Val(Map[Key]));
		}
		return MakeShared<FJsonValueObject>(Obj);
	}
}

// A thin wrapper around a JSON value
struct FPythonArg
{
	TSharedPtr<FJsonValue> JsonValue;
	FPythonArg() = default;

	template <typename T>
	static FPythonArg From(const T& Value)
	{
		FPythonArg A;
		A.JsonValue = TheatreJson::Val(Value);
		return A;
	}
	
	// Direct wrapper for a pre-built JSON value
	// Used when building complex types like arrays of JSON objects that don't map
	// to a single C++ type
	static FPythonArg FromJson(TSharedPtr<FJsonValue> JsonValue)
	{
		FPythonArg A;
		A.JsonValue = JsonValue;
		return A;
	}
};


// Builder for time sampled data
template <typename T>
struct FTimeSampled
{
	TMap<FFrameNumber, T> TimeSamples;
	
	FTimeSampled& Add(FFrameNumber TimeCode, const T& Value)
	{
		TimeSamples.Add(TimeCode, Value);
		return *this;
	}
	
	FPythonArg ToArg() const
	{
		FPythonArg A;
		A.JsonValue = TheatreJson::Val(TimeSamples);
		return A;
	}
};

class UTheatreScene;

/**
 * Everything the blockout-primitives placement path needs to carry across the dispatch boundary,
 * as one typed value instead of a raw TMap<FString, FPythonArg> assembled at each call site - so
 * exactly ONE place (UTheatreStatics::AddAssetToStage) knows the kwarg key spellings.
 *
 * A POD, not a USTRUCT: this module already passes plain structs around, nothing here is reflected,
 * Blueprint-exposed or serialized.
 *
 * THE TAG IS CAPTURED AT PLACEMENT AND PRIMS ARE NEVER RENAMED. A blockout prim is born as
 * <Tag>_N and keeps that name for life, which is why an empty Tag must refuse the placement
 * outright (there would otherwise be an untagged prim needing a rename later, and rename is exactly
 * the operation this design removes). The capture happens at DRAG START in the Asset Library panel,
 * never in a dialog raised from the drop - see FAssetLibraryDataDragDropOp::OnDrop.
 */
struct FTheatreBlockoutPlacement
{
	/** False for every ordinary catalog asset; the whole struct is then ignored. */
	bool bIsBlockout = false;

	/** Prim-name stem. MUST be non-empty when bIsBlockout - AddAssetToStage refuses otherwise. */
	FString Tag;

	/** Absolute directory holding the kit item's .usda, resolved from the plugin content dir. */
	FString KitSourceDir;

	/**
	 * Project root the Python side writes the blockout copy into.
	 *
	 * CROSSES THE BOUNDARY EXPLICITLY, C++ -> Python, ALWAYS. Left empty by callers and resolved in
	 * AddAssetToStage from GetDefault<UTheatreStageSettings>()->RootPath.Path (the same read
	 * UpdateMasterClips does). The Python handlers must NOT read PROJECTS_ROOT_DIR or derive this
	 * from get_context(): that env var points at the network published-asset store, and reading it
	 * would silently send blockout copies to the network drive. A non-empty value here is honoured
	 * as an explicit override.
	 */
	FString RootPath;
};

/**
 *
 */
UCLASS()
class THEATRE_API UTheatreStatics : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Generic function to call a python command with the given positional and keyword arguments */
	static FString TheatreExecutePythonCmd(const FString& PythonCmd, const TArray<FPythonArg>& Args, const TMap<FString, FPythonArg>& KeyArgs);

	/**
	 * JSON-kwargs variant of TheatreExecutePythonCmd for callers (TheatreGenAnimDispatch::CallPython)
	 * that already hold raw TSharedPtr<FJsonValue> kwargs and need to tell a Python exception apart
	 * from a clean empty/None result — which TheatreExecutePythonCmd/_Internal cannot do: on a Python
	 * exception it collapses to a hardcoded empty string and drops the actual exception text (see
	 * TheatreExecutePythonCmd_Internal's `if (!bSuccess)` branch below).
	 *
	 * No positional args (every dispatchable handler this exists for takes kwargs only). Returns
	 * ExecPythonCommandEx's own success flag; OutResultOrError receives CmdEx.CommandResult either way
	 * (Python's repr() of the handler's return value on success, or the formatted exception text on
	 * failure — see PyUtil::LogPythonError). Callers still need to reverse the repr() escaping
	 * themselves (see TheatreGenAnimDispatch.cpp's UnescapePythonStrRepr) before treating a success
	 * result as JSON text.
	 *
	 * ADDITIVE ONLY. TheatreExecutePythonCmd/_Internal and every existing call site are unchanged; this
	 * duplicates their payload-building rather than touching that shared, heavily-used control flow.
	 */
	static bool TheatreExecutePythonCmdJson(const FString& PythonCmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutResultOrError);

	/**
	 * Function to add a given asset to a stage.
	 *
	 * Blockout is DEFAULTED so every existing catalog call site compiles and behaves untouched; a
	 * default-constructed placement has bIsBlockout == false and contributes no kwargs at all.
	 */
	static void AddAssetToStage(const AUsdStageActor* Stage, const FString& AssetType, const FString& AssetCategory, const FString& AssetName, FVector Location,
		const FTheatreBlockoutPlacement& Blockout = FTheatreBlockoutPlacement());

	/**
	 * Is Tag legal as the stem of a USD prim name?
	 *
	 * A blockout prim is born as <Tag>_N and is NEVER renamed, so the tag is a ONE-WAY DOOR on
	 * every drop: an illegal tag would author an illegal prim name that nothing in this design can
	 * later repair. USD requires prim names to match [A-Za-z_][A-Za-z0-9_]* (see
	 * SdfPath::IsValidIdentifier), and "<Tag>_N" is legal exactly when Tag itself is - appending
	 * "_N" can only add legal characters, never fix an illegal leading one.
	 *
	 * Returns false for an empty tag too, so a single call covers both refusals. Callers that want
	 * to distinguish "empty" from "malformed" for messaging purposes should test IsEmpty() first.
	 *
	 * DELIBERATELY A PREDICATE, NOT A SANITISER. The tag must be REFUSED, never silently rewritten:
	 * a rewrite would be baked into a permanent prim name that the user never saw and cannot undo.
	 */
	static bool IsValidBlockoutTag(const FString& Tag);

	/**
	 * Resolve the project root a blockout copy is written into: the caller-supplied override if it
	 * is non-empty, otherwise Theatre Stage Settings -> RootPath.
	 *
	 * THE ONE PLACE THE SETTING IS READ for the blockout path, so AddAssetToStage's backstop and the
	 * drop site's user-facing refusal can never disagree about what "no root configured" means.
	 * Returns empty when neither source supplies one - which is fatal, not a warning: the Python
	 * handler has nowhere to copy the kit item to and raises.
	 */
	static FString ResolveBlockoutRootPath(const FTheatreBlockoutPlacement& Blockout);

	/** Function to add a camera to a stage */
	static void AddCameraToStage(const AUsdStageActor* Stage, FVector Location, FRotator Rotation);

	/** Add a light to the stage (add_light). bShotOnly (inside a shot only): the light is hidden in master and shown in the open shot, so it lights that
	 *  shot alone - in the shot, in scene view and in renders (add_light's shot_only). */
	static void AddLightToStage(const AUsdStageActor* Stage, const FString& Type, FVector Location, bool bShotOnly = false);


	/** Function to delete selected assets on the stage */
	static void DeleteSelected(const AUsdStageActor* Stage, TArray<UE::FUsdPrim> SelectedPrims);

	/** Saves the stage: the edit target (save_root_layer), then every other unsaved layer of the sequence - never
	 *  the scene root, the session layer, or anything outside the sequence folder. Flushes OnPreSaveStage first. */
	static void SaveStage(const AUsdStageActor* Stage);

	/** True if SaveStage has something to write: the edit target or another layer of the sequence's layer stack
	 *  (master, a shot's lay/edits/takes) is unsaved. Cheap: looks at the layer stack only. */
	static bool HasUnsavedStageChanges(const AUsdStageActor* Stage);

	/** Broadcast at the start of every SaveStage, before anything is written: a module holding edits that have
	 *  not reached USD yet (the Camera Console's debounced camera write-back) flushes them here so the save
	 *  includes them. Game thread. */
	static FSimpleMulticastDelegate OnPreSaveStage;

	/** Broadcast at the start of EnterShot / ExitShot / EnterShotDesign / ExitShotDesign, before the layer stack or
	 *  the edit target changes: pending edits (the Camera Console's debounced lens/settings saves) flush here so they
	 *  land in the layer they were made for. Game thread. */
	static FSimpleMulticastDelegate OnPreStageRecompose;

	/** Function to create a new stage at the given path */
	static void CreateSceneStage(const FString& StagePath, const FString& EnvironmentName = "", const TArray<FString>& Characters = TArray<FString>());

	/** Function to open an existing USD stage */
	static void OpenStage(const FString& StagePath);
	
	/* Function to add an animation as a payload into the active layer. Dispatches to
	   load_skel_anim_to_layer for non-camera prims, or import_camera_take for camera
	   prims (which additionally needs ShotStartFrame to place the imported take).
	   Returns the dispatched Python call's (normalized) result. For the camera
	   branch this is the newly-created take file's absolute path -- import_camera_take
	   never evicts a prior camera take, so callers must cache this path (see
	   UTheatreAnimTake::LastImportedTakeFilePath) and hand it to
	   UnloadAnimationFromLayer to evict it later. For the non-camera branch the
	   result is load_skel_anim_to_layer's stringified bool, which no caller reads.
	   TimeOffset moves the animation by that many frames: on a skeletal cache as the payload's layer offset, on an
	   imported camera after its earliest sample is placed at ShotStartFrame. */
	static FString AddAnimationToLayer(const FString& LayerPath, const FString& PrimPath, const FString& SourceFilePath, float ShotStartFrame, float TimeOffset = 0.f);

	/* Remove the skel-anim payload from the slot's derived leaf prim. Mirrors
	   AddAnimationToLayer's leaf derivation — pass the slot PrimPath, not the leaf.
	   TakeFilePathToRemove is the exact take file path previously returned by
	   AddAnimationToLayer; when the target is a camera prim AND a path is given,
	   dispatches to remove_camera_take_sublayer to evict exactly that sublayer
	   instead of the (camera-prim no-op) unload_skel_anim_from_layer path.
	   Default-empty preserves old behavior for any caller that doesn't have a
	   take file path in hand. */
	static void UnloadAnimationFromLayer(const FString& LayerPath, const FString& PrimPath, const FString& TakeFilePathToRemove = TEXT(""));

	/* Function to remove a payload from the active layer on the given prim */
	static void RemovePayloadFromLayer(const FString& LayerPath, const FString& PrimPath);
	
	/* Function to remove the specific payload from the active layer on the given prim */
	static void RemovePayloadFromLayer(const FString& LayerPath, const FString& PrimPath, const FString& AnimPath);
	
	/* Save out an animation for a particular prim. Works for a UsdGeomCamera OR a
	   plain Xformable: the Python side detects which from the stage (prim.IsA on
	   the composed prim, the same predicate IsCameraPrim uses here) and picks the
	   matching rotation convention, so nothing on this side declares it.

	   FocusKeys and IntrinsicKeys are CAMERA-ONLY -- pass them empty for a
	   non-camera prim; a non-empty map on a non-camera prim raises in Python
	   rather than authoring UsdGeomCamera attributes nothing would read.

	   IntrinsicKeys is {usd attr name -> {frame -> UE-unit value}}; build it with
	   BuildCameraIntrinsicTracks so exactly one place knows the attr spellings.
	   Python drops any track that does not actually vary, because a flat track
	   inside a value clip shadows master's static value for the life of the take.

	   Returns the path to the created take .usda. */
	static FString SaveAnimationForPrim(const FString& StagePath, const FString& LayerPath, const FString& PrimPath,
		const TMap<int32, FVector> LocKeys, const TMap<int32, FQuat> OrientKeys,
		const TMap<int32, float> FocusKeys = TMap<int32, float>(),
		const FString TakeType = FString("anim"),
		const TMap<FString, TMap<int32, float>>& IntrinsicKeys = TMap<FString, TMap<int32, float>>());

	/* Sample every animatable cine intrinsic Theatre captures into Info. Null-safe:
	   a null Cine leaves the fields at their zero defaults, which Python then
	   discards as a constant track. Shared by the VCam and controller capture
	   workers so the two can never drift apart. */
	static void CaptureCineIntrinsics(FTransformInfo& Info, const UCineCameraComponent* Cine);

	/* Transpose per-frame FTransformInfo into the per-attribute track bundle
	   save_animation expects. THE ONLY PLACE that knows the USD attribute
	   spellings -- same principle as FBlockoutPlacement and the kwarg keys.
	   Emits every track; Python drops the ones that do not actually vary. */
	static TMap<FString, TMap<int32, float>> BuildCameraIntrinsicTracks(
		const TMap<FFrameNumber, FTransformInfo>& Recorded, const TArray<FFrameNumber>& Keys);

	/* Fill Pose from the camera as it is right now: component location / rotation (so camera shake on the
	   component is included), the operator's ManualFocusDistance (NOT the stale CurrentFocusDistance), and
	   every lens intrinsic. Null Cine = transform from Camera only, lens fields zero. */
	static void CaptureTimedPose(FTheatreTimedPose& Pose, const USceneComponent* Camera, const UCineCameraComponent* Cine);

	/* Interpolate time-stamped samples (strictly increasing TimeCode) onto every whole frame they span:
	   lerp for location / lens, slerp for rotation; a frame just outside the span clamps to the nearest
	   sample. The one resampler both capture workers use, so a take records the same way either way.
	   ShotStartFrame: when the first sample lands just after it (a render frame rarely falls exactly on
	   the first frame), the take still starts ON the shot's first frame, holding the first pose. */
	static void ResampleTimedPoses(const TArray<FTheatreTimedPose>& Samples, TMap<FFrameNumber, FTransformInfo>& Out, int32 ShotStartFrame = INDEX_NONE);

	/* Remove a sublayer associated with a prim from the parent layer */
	static void RemovePrimLayerFromParentLayer(const FString& ParentLayerPath, const FString& PrimPath);

	/* Create a take .usda file wrapping a payload ref to an animation file. Returns the take file path. */
	static FString CreateAnimTake(const FString& LayoutLayerPath, const FString& PrimPath, const FString& AnimFilePath);

	/* Activate a take by inserting its .usda into the layout layer's sublayer list. */
	static void ActivateTake(const FString& LayoutLayerPath, const FString& TakeFilePath);

	/* Deactivate a take by removing its .usda from the layout layer's sublayer list. */
	static void DeactivateTake(const FString& LayoutLayerPath, const FString& TakeFilePath);
	
	static FString GetTypeForAsset(const FString& AssetType);

	static FString GetAssetPath(const FString& Category, const FString& Type, const FString& AssetName);

	static FString GetAssetDetails();

	/**
	 * No-argument dispatch of a handler that returns a STRING, decoded: the repr() quoting/escaping that
	 * ExecPythonCommandEx adds is fully reversed (TheatreGenAnim::UnescapePythonStrRepr), so a JSON text
	 * carrying Windows paths round-trips byte-identical - a naive quote strip would double every backslash.
	 *
	 * Returns false (OutError = the Python exception text) when the handler raised, INCLUDING theatre_dispatch's
	 * "unknown command" - which is how a caller detects an older theatre_py that lacks the handler. The plain
	 * TheatreExecutePythonCmd cannot make that distinction (it collapses a failure to ""). Game thread only.
	 *
	 * Added for the asset library's cache-first listing (fetch_assets_cached / _begin / _poll). ADDITIVE ONLY.
	 */
	static bool TheatreExecutePythonCmdString(const FString& PythonCmd, FString& OutValue, FString& OutError);

	/** As above, with keyword arguments (an empty object sends none: the same wire payload as the overload above). */
	static bool TheatreExecutePythonCmdString(const FString& PythonCmd, const TSharedRef<FJsonObject>& Kwargs, FString& OutValue, FString& OutError);

	/** Return sorted category names for a given asset type name (e.g. "environments", "characters") */
	static TArray<FString> GetCategoriesForType(const FString& AssetType);
	
	/** Return sorted category names for a given asset type name (e.g. "environments", "characters") */
	static TArray<FString> GetAssetsForType(const FString& AssetType);
	
	/* Function to spawn a given actor blueprint with a specific transform in the editor */
	static AActor* SpawnActorFromBlueprint(const AUsdStageActor* Stage, const FString& PrimPath, const FString& BlueprintPath);
	
	/* Convert a UE Vector to a USD basis vector */
	static FVector GetUSDVector(const FVector& InVector);
	
	/* Functions derives a USD compatible Quaternion given the up vector and right vector of an actor */
	static FQuat GetUSDOrientation(const FQuat& InQuat, bool bIsCamera=false);
	
	/* Returns true if prim is a camera prim. If USD StageActor is not passed, uses currently open stage*/
	static bool IsCameraPrim(const FString& PrimPath, const AUsdStageActor* StageActor = nullptr);

	/**
	 * Force every USD-generated camera actor's stock editor frustum gizmo back in sync with
	 * its own Filmback settings.
	 *
	 * Root cause: Epic's own USD->UE camera translator (UsdToUnreal::ConvertGeomCamera, in
	 * Engine/Plugins/Runtime/USDCore/Source/USDUtilities/Private/USDPrimConversion.cpp) writes
	 * horizontalAperture/verticalAperture straight into CameraComponent.Filmback.SensorWidth/
	 * SensorHeight (raw struct fields) and never calls UCineCameraComponent::RecalcDerivedData().
	 * The base UCameraComponent::AspectRatio - the value UCameraComponent::UpdateDrawFrustum()
	 * actually feeds to the UDrawFrustumComponent that draws the selected-camera wireframe -
	 * is only ever refreshed inside RecalcDerivedData(), which is protected, so Filmback can be
	 * correct on inspection while the gizmo still renders the stale (often 1:1) ratio it was
	 * constructed with. Re-driving each camera's Filmback through the public SetFilmback()
	 * setter (a value no-op) forces that recalc.
	 *
	 * Bound to AUsdStageActor::OnActorLoaded / OnPrimChanged by FTheatreModule so it self-heals
	 * on stage load and on every resync (e.g. importing a DCC camera take/animation).
	 */
	static void RefreshCameraGizmos(AUsdStageActor* StageActor);

	/* Cycle editor selection through all USD camera actors in the scene. bForward=true selects next, false selects previous. */
	static void CycleCamera(bool bForward);

	/**
	 * Directly sets the stock editor's "preview selected cameras" picture-in-picture feature
	 * (ULevelEditorViewportSettings::bPreviewSelectedCameras) on or off. This is a single GLOBAL
	 * flag -- the engine has no per-camera suppress -- so callers that need to force it off for a
	 * specific reason (entering the Camera Console, explicitly piloting a camera from the Shot
	 * Timeline) should snapshot the previous value themselves if they intend to restore it later.
	 */
	static void SetCameraPreviewEnabled(bool bEnabled);

	/* Function to refresh a given USD Stage Actor */
	static void RefreshStage(AUsdStageActor* Stage);
	
	/* Sublayer {seq}_scene_clips.usda above master in the scene root. */
	static void EnterShotDesign(const FString& StagePath);

	/* Remove the {seq}_scene_clips.usda from the scene root. */
	static void ExitShotDesign(const FString& StagePath);

	/**
	 * Plain queryable mirror of FTheatreEditorModule::bIsShotDesignMode (TheatreEditor module,
	 * private -- set only by BuildModeSwitch's OnSwitched, the single place the mode changes).
	 * Exists so modules that cannot link TheatreEditor (e.g. TheatreCameraConsole, which
	 * TheatreEditor itself depends on -- linking the other way would be circular) can still gate
	 * behaviour on Set/Shot Design without a new delegate/broadcast mechanism. No change
	 * notification: callers that need to react immediately should query it from a live-bound
	 * TAttribute (re-evaluated every layout pass), the same idiom this header's other
	 * per-layout-pass queries already use -- not cache the result.
	 */
	static bool IsShotDesignMode();

	/**
	 * Shot Design's scene view: Shot Design with no shot loaded (the value clips playing back). View-only (lead
	 * 2026-11-05): nothing can be selected there and nothing is saved from it (SaveStage / SaveScene refuse).
	 */
	static bool IsShotDesignSceneView();

	/**
	 * Setter for the mirror above. Called ONLY from FTheatreEditorModule::BuildModeSwitch's
	 * OnSwitched -- calling it from anywhere else would desynchronise the mirror from the real
	 * mode owner.
	 */
	static void SetShotDesignModeFlag(bool bInShotDesignMode);

	/**
	 * Camera bodies (the editor-only camera mesh) in every Theatre viewport. Lead 2026-11-04: visible in Set Design AND inside a
	 * shot; hidden only in Shot Design's scene (clip) view, where no shot is loaded. Re-applied on a mode switch
	 * (SetShotDesignModeFlag) and on every shot load / unload (UTheatreTimeline).
	 */
	static void RefreshCameraBodyVisibility();
	
	/**
	 * Runs add_shot_clip, reporting the result: rewrites the shot root's time codes, re-flattens its clip and re-bakes
	 * ShotCam over ShotStart..ShotEnd. With bUpdatePlaylist it then upserts this shot's playlist entry and regenerates the
	 * manifest; without, they are left for a later RebuildSceneClips. Returns false if add_shot_clip raised; OutError
	 * gets Python's error text. Not atomic - it can fail part way.
	 */
	static bool UpdateShotClip(const FString& SceneRootPath, const FString& ShotName, float ShotStart, float ShotEnd, const FString& ShotCam, bool bUpdatePlaylist, FString* OutError = nullptr);

	/** Walk the stage under PathPrefix and return matching prim paths. Pass a non-empty TypeName to restrict to a specific USD type (e.g. "Camera"). */
	static TArray<FString> ListPrimsOnStage(const FString& StagePath, const FString& PathPrefix = TEXT(""), const FString& TypeName = TEXT(""));

	/* Enter Shot mode: drop scene_clips, sublayer the shot's lay layer, set edits as edit target. */
	static void EnterShot(const FString& StagePath, const FString& ShotName);

	/**
	 * Exit Shot mode: save edits, refresh clip, drop lay, restore scene_clips, edit target = master.
	 * Returns false if exit_shot raised (or there is no stage actor); OutError gets Python's error text. exit_shot is
	 * NOT atomic - it can fail after some of its steps ran - so a caller that stays in the shot on failure must
	 * re-run EnterShot to put the shot composition back (see STheatreTimeline::ExitToSceneView).
	 * ShotOrder is every shot of the sequence in playback order; the clips playlist is rebuilt from it.
	 */
	static bool ExitShot(const FString& StagePath, const FString& ShotName, float MasterStart, float ShotStart, float ShotEnd, const FString& ShotCam, const TArray<FString>& ShotOrder, FString* OutError = nullptr);

	/**
	 * Rewrite {seq}_scene_clips.usda's playlist from ShotOrder (every shot of the sequence, in playback order) via
	 * stagelib.rebuild_scene_clips. bRegenerateManifest when a clip joined, left or changed content; a reorder doesn't
	 * need it. Returns false if Python raised; OutError gets its error text. Nothing is written on failure.
	 */
	static bool RebuildSceneClips(const FString& SceneRootPath, const TArray<FString>& ShotOrder, bool bRegenerateManifest, FString* OutError = nullptr);

	/**
	 * Show a plain-words notice to the user (STheatreToast) and log it. For Python handlers that change the
	 * composition on the user's behalf and must say so (stagelib._shot_root_guard.notify_user:
	 * unreal.TheatreStatics.show_user_notice). No toast once engine exit has been requested - only the log line.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Notify")
	static void ShowUserNotice(const FString& Message, float DurationSeconds = 10.f);

	/**
	 * True if Layer is a sequence SCENE root ({seq}_scene.usda) that sublayers a shot's lay layer
	 * ({seq}_{shot}_lay_vNNN.usda) - the in-memory Shot-mode form, which must never be written to disk.
	 * A SHOT root ({seq}_{shot}.usda) sublayers its own lay by design and is never reported.
	 * C++ twin of stagelib._shot_root_guard.is_scene_root + is_shot_lay_entry; OutLayEntries gets the entries.
	 */
	static bool IsSceneRootInShotForm(const UE::FSdfLayer& Layer, TArray<FString>* OutLayEntries = nullptr);

	/**
	 * For a layer identifier / path naming a shot's lay layer ('{seq}_{shot}_lay_v<digits>.usda', never its
	 * '_edits' layer) returns its base name '{seq}_{shot}'; empty for anything else. The one C++ lay-name rule
	 * (twin of stagelib._shot_root_guard.LAY_SUBLAYER_PATTERN): IsSceneRootInShotForm and
	 * UTheatreShots::GetShotLayoutLayerPath both use it.
	 */
	static FString GetShotLayBaseName(const FString& LayerIdentifierOrPath);

	/**
	 * Recompute master frame offsets from each shot's ShotDuration
	 * serialize the full shot list as JSON, and call the python
	 * update_master_clips handler to create/update 
	 *		{seq}_scene.usda
	 *		{seq}_scene_clips.usda
	 * at the sequence root on disk.
	 */
	static FString UpdateMasterClips(const UTheatreScene* Scene);

protected:
	static FString TheatreExecutePythonCmd_Internal(const FString& PythonCmd, const TArray<TSharedPtr<FJsonValue>>& Args, const TMap<FString, TSharedPtr<FJsonValue>>& KeyArgs);
};
