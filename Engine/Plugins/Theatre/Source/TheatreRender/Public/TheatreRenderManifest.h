// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TheatreRenderManifest.generated.h"

/**
 * render_manifest.json v1 (ADR 58, RATIFIED 2026-10-01). The only contract between the lead's editor and the render
 * child, and what a future farm worker parses. One-way door: once a v1 render exists on disk, the meaning of every
 * field below is frozen. Any added, removed or re-meant field is a manifestVersion bump.
 *
 * Field names map 1:1 to the JSON keys (camelCase; bools drop the b). Enum-like fields are carried as the ADR's USD
 * tokens (e.g. "loadAll"), not UE enums, so the file is not coupled to a UE enum's numbering; the executor maps them.
 * Paths are forward-slash and relative to project.rootPath unless noted.
 */

USTRUCT()
struct FTheatreRenderFrameRange
{
	GENERATED_BODY()

	/** INCLUSIVE. Named first/last, never start/end (ADR 58 §3). */
	UPROPERTY() int32 First = 0;
	UPROPERTY() int32 Last = 0;

	int32 Num() const { return Last - First + 1; }
	bool operator==(const FTheatreRenderFrameRange& Other) const { return First == Other.First && Last == Other.Last; }
};

USTRUCT()
struct FTheatreRenderManifestWriter
{
	GENERATED_BODY()

	UPROPERTY() FString Tool;
	UPROPERTY() FString PluginVersion;
	UPROPERTY() FString EngineBuild;
	UPROPERTY() FString WrittenUtc;
};

USTRUCT()
struct FTheatreRenderManifestProject
{
	GENERATED_BODY()

	/** ABSOLUTE; the only machine-specific value (a farm remaps this one). */
	UPROPERTY() FString RootPath;
	UPROPERTY() FString Proj;
	UPROPERTY() FString Scope;
};

USTRUCT()
struct FTheatreRenderManifestWorld
{
	GENERATED_BODY()

	/** Template long package name; the child builds an UNSAVED level from it (NewMapFromTemplate(path, false)). */
	UPROPERTY() FString Map;
	/** MANDATORY no-pawn game mode class path. */
	UPROPERTY() FString GameMode;
};

USTRUCT()
struct FTheatreRenderManifestStage
{
	GENERATED_BODY()

	UPROPERTY() FString RootLayer;
	UPROPERTY() FString ClipsLayer;
	UPROPERTY() FString ClipSet;
	UPROPERTY() FString ClipPrimPath;
	UPROPERTY() int32 TimeCodesPerSecond = 24;
	UPROPERTY() int32 FramesPerSecond = 24;
	/** Layers preflight V4 saved; informational. */
	UPROPERTY() TArray<FString> SavedLayers;
};

/** Copied from the live editor AUsdStageActor, never re-derived. */
USTRUCT()
struct FTheatreRenderManifestStageActor
{
	GENERATED_BODY()

	UPROPERTY() TArray<FString> Purposes;      // default | proxy | render | guide; "default" always present
	UPROPERTY() FString MaterialPurpose;       // token; "" = allPurpose
	UPROPERTY() FString RenderContext;         // "" = universal
	UPROPERTY() FString InitialLoadSet;        // loadAll | loadNone
	UPROPERTY() FString InterpolationType;     // linear | held
	UPROPERTY() TArray<FString> KindsToCollapse;
	UPROPERTY() int32 NaniteTriangleThreshold = 0;
	UPROPERTY() int32 SubdivisionLevel = 0;
	UPROPERTY() FString GeometryCacheImport;   // never | onLoad | onSave
	UPROPERTY() FString RootMotionHandling;    // noAdditionalRootMotion | useMotionFromSkelRoot | useMotionFromSkeleton
};

USTRUCT()
struct FTheatreRenderManifestPreset
{
	GENERATED_BODY()

	UPROPERTY() FString Id;                    // v1: "theatre.shot.v1"
	UPROPERTY() FString Movie;                 // none | h264 | prores
	UPROPERTY() bool bMotionBlur = false;      // JSON "motionBlur"
	UPROPERTY() FString ToneCurve;             // v1: "disabled" only
	UPROPERTY() FString BeautyLayerName;       // v1: "beauty" only
	UPROPERTY() FString DepthChannels;         // v1: "Z" only
	/**
	 * v2: exr | png. "exr" = one multi-layer EXR per frame (ADR 59). "png" = the same frames, each layer written as its own
	 * PNG sequence under {outputDir}/png/{layer}/ (beauty sRGB 8-bit, depth 16-bit grey, normal 8-bit, tag mattes 8-bit RGBA);
	 * the EXRs are an intermediate and are deleted once their PNGs are written.
	 */
	UPROPERTY() FString ImageFormat;
	/**
	 * v3: the passes delivered, a non-empty subset of beauty | depth | normal | mattes, in that order (the render menu's
	 * checkboxes, 2026-12-04). Every pass is still rendered (the EXR conventions need beauty and depth); the ones not
	 * listed are dropped from the delivered EXR, and so from the PNGs. "depth" covers depth and depth_preview,
	 * "mattes" every tag-colour matte layer.
	 */
	UPROPERTY() TArray<FString> Passes;
};

USTRUCT()
struct FTheatreRenderManifestClip
{
	GENERATED_BODY()

	/** As authored in clips[clipSet].assetPaths (e.g. "./sh001/clip/sc_01_sh001_clip.usda"), relative to the clips layer. */
	UPROPERTY() FString AssetPath;
	/** Index into assetPaths, found by matching AssetPath, never by list position. */
	UPROPERTY() int32 Index = 0;
};

USTRUCT()
struct FTheatreRenderManifestCamera
{
	GENERATED_BODY()

	/** What MRQ renders through: cam_<scope> on the composed scene stage (Q1). */
	UPROPERTY() FString RenderPrimPath;
	/** UTheatreShots::ActiveCamera; provenance only. */
	UPROPERTY() FString SourceActiveCamera;
};

/** Provenance of output.resolution; the child never recomputes the size from it. */
USTRUCT()
struct FTheatreRenderManifestResolutionPolicy
{
	GENERATED_BODY()

	UPROPERTY() FString Mode;                  // fitWidth | fitHeight | explicit
	UPROPERTY() int32 Anchor = 0;
	UPROPERTY() bool bRoundToEven = true;      // JSON "roundToEven"
	UPROPERTY() double FilmbackAspect = 0.0;   // hAp / vAp at the shot's first frame
};

USTRUCT()
struct FTheatreRenderManifestOutput
{
	GENERATED_BODY()

	UPROPERTY() FIntPoint Resolution = FIntPoint::ZeroValue;   // JSON {"width", "height"}
	UPROPERTY() FTheatreRenderManifestResolutionPolicy ResolutionPolicy;
};

USTRUCT()
struct FTheatreRenderManifestShot
{
	GENERATED_BODY()

	UPROPERTY() FString Name;
	UPROPERTY() FString ShotDir;
	UPROPERTY() FTheatreRenderManifestClip Clip;
	/** INCLUSIVE scene-stage time codes (the values SetTime receives). */
	UPROPERTY() FTheatreRenderFrameRange StageRange;
	/** INCLUSIVE shot-local frames (file frame numbers). */
	UPROPERTY() FTheatreRenderFrameRange LocalRange;
	UPROPERTY() FTheatreRenderManifestCamera Camera;
	/**
	 * {proj}/renders/{seq}/{shot}/v### relative to project.rootPath (ADR 59), or, v3, an ABSOLUTE {folder}/{seq}/{shot}/v###
	 * under a folder the user chose in the render menu (2026-12-04: "render straight to the chosen folder").
	 */
	UPROPERTY() FString OutputDir;
	UPROPERTY() FTheatreRenderManifestOutput Output;
};

USTRUCT()
struct FTheatreRenderManifest
{
	GENERATED_BODY()

	static constexpr int32 CurrentVersion = 3;   // 2 (2026-10-14): preset.imageFormat; 3 (2026-12-04): preset.passes, absolute outputDir

	UPROPERTY() int32 ManifestVersion = CurrentVersion;
	/** GUID; provenance only (excluded from "same inputs" comparison, doc 57 §9). */
	UPROPERTY() FString RenderId;
	UPROPERTY() FTheatreRenderManifestWriter Writer;
	UPROPERTY() FTheatreRenderManifestProject Project;
	UPROPERTY() FTheatreRenderManifestWorld World;
	UPROPERTY() FTheatreRenderManifestStage Stage;
	UPROPERTY() FTheatreRenderManifestStageActor StageActor;
	UPROPERTY() FTheatreRenderManifestPreset Preset;
	UPROPERTY() TArray<FTheatreRenderManifestShot> Shots;
};

namespace TheatreRender
{
	/** The v1 preset id and its fixed self-description values (ADR 58 §3; the reader refuses anything else). */
	inline const TCHAR* const PresetIdV1 = TEXT("theatre.shot.v1");

	/** preset.passes tokens, in their canonical order. */
	inline const TCHAR* const PassBeauty = TEXT("beauty");
	inline const TCHAR* const PassDepth = TEXT("depth");
	inline const TCHAR* const PassNormal = TEXT("normal");
	inline const TCHAR* const PassMattes = TEXT("mattes");
	inline TArray<FString> AllPasses() { return { PassBeauty, PassDepth, PassNormal, PassMattes }; }

	/** True for an outputDir written as an absolute path (a user-chosen render folder, v3) rather than ADR 59's relative one. */
	inline bool IsAbsoluteOutputDir(const FString& InOutputDir)
	{
		return InOutputDir.StartsWith(TEXT("/")) || (InOutputDir.Len() >= 2 && InOutputDir[1] == TEXT(':'));
	}

	/**
	 * Strict parse + semantic validation (ADR 58 §1). Refuses an unknown manifestVersion, an unknown field at any
	 * depth, a missing required field and a wrong type, and then runs ValidateManifest. Every error names its JSON path
	 * ("$.shots[0].output.resolution.width: ..."). All errors are collected, not just the first.
	 */
	THEATRERENDER_API bool ParseManifest(const FString& JsonText, FTheatreRenderManifest& OutManifest, TArray<FString>& OutErrors);

	/** ParseManifest on a file's contents. */
	THEATRERENDER_API bool LoadManifestFile(const FString& FilePath, FTheatreRenderManifest& OutManifest, TArray<FString>& OutErrors);

	/** The v1 semantic rules (tokens, fixed preset values, path shapes, range invariants, resolution). */
	THEATRERENDER_API bool ValidateManifest(const FTheatreRenderManifest& Manifest, TArray<FString>& OutErrors);

	/** Deterministic writer: the same struct always gives the same bytes (the manifest is byte-identical across shots). */
	THEATRERENDER_API FString WriteManifest(const FTheatreRenderManifest& Manifest);

	/** The {seq} a manifest addresses, from stage.rootLayer ({proj}/publish/sequences/{seq}/{seq}_scene.usda); empty if malformed. */
	THEATRERENDER_API FString GetSequenceName(const FTheatreRenderManifest& Manifest);
}
