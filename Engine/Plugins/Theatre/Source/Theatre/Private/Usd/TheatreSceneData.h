// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "TimelineObjects/TheatreSceneDataTypes.h"

class FJsonObject;

/**
 * Scene data in USD, the READ half of slice C2 (doc 112 section S4, doc 115 row C2; research: doc 116 c2-read-path).
 *
 * Pure rules only: parse querylib.get_scene_data's JSON, map it to the shot / take model, and diff that against what
 * this machine's uassets hold. No UObject, no USD, no files - the automation tests (Theatre.SceneData.*) run on these
 * alone. The UObject side (building the in-memory timeline objects, the warnings) is TheatreSceneDataLoad.h.
 */
namespace TheatreSceneData
{
	/** "camera" / "vcam" / "anim" / "waypoint". */
	const TCHAR* TakeTypeToken(ETheatreSceneDataTakeType Type);
	bool ParseTakeType(const FString& Token, ETheatreSceneDataTakeType& OutType);

	/** A path as get_scene_data reports it ("./sh010/..." relative to the sequence directory, or absolute) made
	 *  absolute, forward slashes, ".." collapsed. Empty in, empty out. */
	FString ResolveSequencePath(const FString& SequenceDir, const FString& Stored);

	/** The comparison key for a file path: absolute, forward slashes, lower case (Windows paths are case-insensitive;
	 *  theatre_py compares with os.path.normcase). */
	FString PathKey(const FString& Path);

	/** A take name as the editor shows and compares it, from one stored in scene data or made by FName::ToString: "None"
	 *  (any case: FName's None) reads as empty. 4.0.1: applied on READ only, on both sides of every comparison. Every
	 *  C++ writer still stores "None" for an unnamed take - 4.0.0's theatre_py refuses an empty take name (save and the
	 *  upgrade export) and 4.0.0's diff compares the stored text with FName::ToString, so writing "" would make a 4.0.0
	 *  build refuse or report a difference. Pure. */
	FString TakeNameFromStored(const FString& Stored);

	/** One entry of get_scene_data's "problems", or a note the C++ mapping adds. */
	struct FProblem
	{
		FString Code;
		FString Message;
		FString Shot;
		FString Take;
		FString File;
	};

	/** One shot as get_scene_data reports it. Frames are shot-local. */
	struct FShotData
	{
		FString Name;
		/** The sidecar's permanent shot id (theatre:shot:id; lead ruling 2026-11-13, doc 115 section 15.2). Invalid =
		 *  not stored yet: not an error (the C1 upgrade assigns one). */
		FGuid Id;
		/** The shot has a window in the scene clips layer ("window" not null). */
		bool bHasWindow = false;
		TOptional<int32> ShotStartFrame;
		TOptional<int32> ShotEndFrame;
		/** end - start (exclusive), as theatre_py derives it. */
		TOptional<int32> DurationFrames;
		/** false = the sidecar stores no ShotPrims for the shot (null), not "an empty list". */
		bool bShotPrimsStored = false;
		TArray<FString> ShotPrims;
		/** Empty = not stored. */
		FString ActiveCamera;
		TArray<FTheatreSceneDataTake> Takes;
		TArray<FTheatreSceneDataTake> UnregisteredActive;
		TArray<FTheatreFoundTakeFile> FoundOnDisk;
		/** DCC anim takes on disk ("dcc_anim_takes"), shown read-only; never registered. */
		TArray<FTheatreSceneDataAnimFile> DccAnimTakes;
	};

	struct FSceneData
	{
		FString Sequence;
		FString SequenceDir;
		TOptional<int32> SceneFormat;
		bool bWritable = false;
		/** "sidecar" when the registry was read from the sidecar, "none" otherwise. */
		FString RegistrySource;
		FString SidecarRevision;
		FString SidecarSource;
		/** The shot list comes from the scene clips layer ("shot_list_source": "clips"), so a shot folder with no window
		 *  is not a shot. False only for a sequence with no clips layer ("folders"). When an older theatre_py does not
		 *  say, inferred: true when any shot has a window. */
		bool bShotListFromClips = false;
		TArray<FShotData> Shots;
		TArray<FProblem> Problems;

		bool UsesSidecar() const { return RegistrySource == TEXT("sidecar"); }
	};

	/** Parse get_scene_data's return value. False (OutError says why) when it is not the documented shape; individual
	 *  takes / found files that cannot be used (unknown type, no prim) are skipped and listed in Out.Problems. */
	bool ParseSceneData(const FJsonObject& Root, FSceneData& Out, FString& OutError);

	/** What one shot of the in-memory model is built from. */
	struct FShotModel
	{
		FString Name;
		/** The permanent shot id; invalid = not stored yet. */
		FGuid Id;
		int32 ShotStartFrame = 1001;
		/** Frames the shot plays, both ends included (UTheatreShots::GetFrameCount): shot root end - start + 1. */
		int32 FrameCount = 1;
		bool bShotPrimsStored = false;
		TArray<FString> ShotPrims;
		/** Empty = not stored (the builder then applies CreateShot's default-camera rule). */
		FString ActiveCamera;
		/** Registered takes, then unregistered sublayered files, display-active resolved. Never anim takes (below). */
		TArray<FTheatreSceneDataTake> Takes;
		/** Found on disk; never anim-typed (below). */
		TArray<FTheatreFoundTakeFile> FoundOnDisk;
		/** DCC anim takes on disk with a known prim (DccAnimTakesToShow picks the ones this machine's uasset lacks). */
		TArray<FTheatreSceneDataAnimFile> DccAnimTakes;
	};

	/**
	 * The model for every shot, in get_scene_data's order.
	 *
	 * A shot folder with no window in the scene clips layer is NOT a shot (lead ruling 2026-11-13, doc 115 section
	 * 15.1; doc 112 section 1): when the shot list comes from the clips layer such a shot is left out and noted
	 * SHOT_FOLDER_NOT_IN_SCENE. theatre_py already drops them; this keeps the rule when an older theatre_py does not.
	 *
	 * Anim-typed REGISTRY and discovery entries are never built (lead ruling 2026-11-12, doc 115 section 12: the
	 * registry does not model anim takes). That also keeps out files theatre_py merely TYPES as anim by their prim:
	 * choreoGRAPH's prop recordings ("route" prefix), which the Route projection already shows. Each skipped registry
	 * entry is noted in OutNotes; skipped discovery files are not. DCC anim takes come separately (DccAnimTakes, read
	 * only, doc 115 section 15.4); one whose prim is unknown is skipped (theatre_py reported TAKE_PRIM_UNRESOLVED).
	 *
	 * An unregistered sublayered file becomes an active take named after its version folder ("niepce_v004") with one
	 * section spanning the shot. A shot with no frames on its root plays 1 frame from 1001 and is noted.
	 */
	TArray<FShotModel> BuildShotModels(const FSceneData& Data, TArray<FProblem>& OutNotes);

	/**
	 * Doc 115 section 15.4: which DCC anim takes on disk to build as READ-ONLY takes - those no anim take carried from
	 * this machine's uasset covers (same file, PathKey). Where the uasset has the file, its take is shown as today.
	 * UassetAnimFiles: every carried UTheatreAnimTake's file (GetTakeUsdPath). Order kept.
	 */
	TArray<FTheatreSceneDataAnimFile> DccAnimTakesToShow(const TArray<FTheatreSceneDataAnimFile>& OnDisk, const TArray<FString>& UassetAnimFiles);

	/** Doc 112 section 2.4's display rule, in place: for each prim with NO active take, its newest (last) registered
	 *  take with no file - a freshly added empty take - is shown active. Nothing is stored. A prim whose takes all have
	 *  files and none is sublayered keeps none active. */
	void ResolveDisplayedActive(TArray<FTheatreSceneDataTake>& Takes);

	/** What this machine's uasset holds for one take, for the diff. */
	struct FTakeSnapshot
	{
		ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera;
		FString Name;
		FString Prim;
		FString File;
		bool bActive = false;
		TArray<FTheatreSceneDataSection> Sections;
	};

	/** What this machine's uasset holds for one shot. Takes exclude anim takes (carried, never compared). */
	struct FShotSnapshot
	{
		FString Name;
		int32 ShotStartFrame = 1001;
		int32 FrameCount = 1;
		TArray<FString> ShotPrims;
		FString ActiveCamera;
		TArray<FTakeSnapshot> Takes;
	};

	struct FDifference
	{
		FString Shot;
		FString What;
		/** What USD has (shown). */
		FString Usd;
		/** What this machine's uasset has (not shown). */
		FString Uasset;
		/** The uasset holds something USD lacks here (a shot, a take or ShotPrims entries only the uasset has): what
		 *  "Import from older Theatre" could still bring in. Everything else is a value USD already decides. 4.0.1. */
		bool bUassetOnly = false;

		FString ToString() const;
	};

	/**
	 * Everything USD and the uasset disagree on, per shot: a shot only one side has, frame count, shot start, the
	 * active camera and ShotPrims (only where USD stores them), and takes. Takes match by file first, then by prim +
	 * type + name; per matched take: name, active state and sections (count, name, frames - not ids). Anim takes are
	 * never compared. Shot order is not compared (USD's order is derived from the clips layer).
	 */
	TArray<FDifference> DiffShots(const TArray<FShotModel>& Usd, const TArray<FShotSnapshot>& Uasset);

	/** Doc 112 section 3.4: what a uasset found next to a USD-loaded scene means. */
	enum class EDivergence : uint8
	{
		/** No uasset on this machine (AC6). */
		None,
		/** The uasset was last refreshed from this sidecar revision. */
		InStep,
		/** Refreshed from another revision: another user checked in newer USD. Normal; ignored silently (AC7). */
		Silent,
		/** No revision stamp: an older Theatre build wrote it. Compare and warn; never import automatically. */
		Warn,
	};

	/** UassetRevision: the package's SourceSceneDataRevision, written by the save half's uasset refresh (unset = empty =
	 *  an older Theatre wrote it). Applied per package by TheatreSceneDataSave.h DifferencesToReport. */
	EDivergence ClassifyDivergence(bool bUassetExists, const TOptional<FString>& UassetRevision, const FString& SidecarRevision);
}
