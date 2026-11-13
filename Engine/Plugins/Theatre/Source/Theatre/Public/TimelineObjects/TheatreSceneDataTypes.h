// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"

/**
 * Plain data read from a sequence's scene-data sidecar ({seq}/{seq}_theatre.usda) through querylib.get_scene_data
 * (doc 112, slice C2 read half). No UObject, no USD: the take objects are built from these, and the pure mapping /
 * diff rules (Private/Usd/TheatreSceneData.h) are tested on them alone.
 */

/** The registry's take type token (doc 112 section 2.3): "camera", "vcam", "anim", "waypoint". Never an enum integer
 *  on disk. GenAnim and Route takes are never registry entries. */
enum class ETheatreSceneDataTakeType : uint8
{
	Camera,
	VCam,
	Anim,
	Waypoint,
};

/** One section of a registered take. Frames are shot-local stage frames (1001-based), as CommitSection stores them. */
struct FTheatreSceneDataSection
{
	FGuid Id;
	FString Name;
	int32 StartFrame = 0;
	int32 EndFrame = 0;
};

/** One take as the read path builds it: a registry entry, or a take file sublayered in lay that the registry does not
 *  list (bRegistered false). File paths are absolute. */
struct FTheatreSceneDataTake
{
	/** The registry id; invalid for an unregistered file. */
	FGuid Id;
	ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera;
	FString Name;
	FString Prim;
	/** Absolute; empty = never recorded. */
	FString File;
	bool bFileExists = false;
	/** Active = the file is one of lay's sublayers (derived, never stored), or the display rule for a prim with none
	 *  (TheatreSceneData::ResolveDisplayedActive). */
	bool bActive = false;
	bool bRegistered = true;
	TArray<FTheatreSceneDataSection> Sections;
	/** Waypoint takes: every take file the take has authored (absolute). */
	TArray<FString> AuthoredFiles;
	/** Waypoint takes: the authoring payload (doc 112 section 2.5), carried as an opaque string. This build does not
	 *  interpret it: its JSON layout is defined by the uasset exporter (slice C1). Kept so the save half can write it
	 *  back unchanged. */
	FString WaypointPayload;
	int32 WaypointPayloadVersion = 0;
};

/** A take file under {shot}/takes that is neither registered, dismissed nor sublayered: shown as "Found on disk" and
 *  never added automatically (deleting a take only deactivates its file, doc 112 F5). */
struct FTheatreFoundTakeFile
{
	/** Absolute. */
	FString File;
	/** As get_scene_data reports it, relative to the sequence: "./sh010/takes/...". */
	FString RelativeFile;
	FString PrimName;
	/** Empty when get_scene_data could not tell which prim the file animates. */
	FString Prim;
	FString Prefix;
	FString Version;
	ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera;
};

/**
 * An anim take exported from a DCC (Maya) into {shot}/takes/<asset>/anim/<versionnum>/ (get_scene_data's
 * "dcc_anim_takes"). Lead rulings 2026-11-12 / 2026-11-13 (doc 115 sections 12 and 15.4): SHOWN READ-ONLY on a machine
 * whose uasset does not hold it; never registered in the sidecar, never written, moved or renamed. Told apart from
 * Theatre's own anim-typed take folders (choreoGRAPH's route_vNNN, save_animation's anim_vNNN) by theatre_py, by the
 * version folder's shape.
 */
struct FTheatreSceneDataAnimFile
{
	/** Absolute. */
	FString File;
	/** As get_scene_data reports it, relative to the sequence: "./sh010/takes/...". */
	FString RelativeFile;
	FString PrimName;
	/** The slot prim (ParentPrimPath of a UTheatreAnimTake). Empty when get_scene_data could not tell. */
	FString Prim;
	/** The version folder ("v001"). */
	FString Version;
	/** The file's base name: what UTheatreAnimTake::AddSection names its section. */
	FString Name;
	/** Lay payloads this file (how an anim take plays), derived, never stored. */
	bool bActive = false;
	/** The animation's length in the SHOT's frames, both ends included (FTheatreAnimationSection::AnimationDuration
	 *  holds frames, not seconds: UTheatreAnimTake::InitFromFile). Read from the file by theatre_py. Unset when the
	 *  file has no time range. */
	TOptional<int32> Frames;
};
