// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * Import previz (design doc 120): a DCC previz pack -> the open scene. One code path for the timeline's Import Previz
 * button and the console twins (Theatre.Previz.List / .Import / .ReimportAnim).
 *
 * Which import a scene gets follows from the scene itself (lead 2026-12-09: after the first import Theatre owns cameras
 * and shots): a scene with NO shots gets the full import (shots, cameras, environment, props, animation); a scene WITH
 * shots gets the pack's animation as new takes, placing only slots it lacks.
 */
namespace TheatrePrevizImport
{
	/** One pack folder as the picker shows it. Read from its manifest.json; nothing is validated beyond that. */
	struct FPackInfo
	{
		FString Dir;
		/** Folder name, <proj>_<scope>_<UTC>. */
		FString Name;
		FString Project;
		FString Scope;
		/** manifest created_utc; MinValue when unreadable. */
		FDateTime CreatedUtc = FDateTime::MinValue();
		int32 NumShots = 0;
		double Fps = 0.0;
		/** Non-empty when the manifest could not be read; the pack is then listed but not importable. */
		FString Problem;
	};

	enum class EImportKind : uint8
	{
		/** The scene has no shots: build it from the pack. */
		Full,
		/** The scene has shots: the pack's animation as new takes. */
		Animation
	};

	/** {Root Path}/{MVL_PROJECT}/interim_packs, or empty when either is unset. */
	THEATRE_API FString PacksDir();

	/** Every pack in PacksDir(), newest first. */
	THEATRE_API TArray<FPackInfo> ListPacks();

	/** One pack folder's info (also for a folder picked outside PacksDir()). */
	THEATRE_API FPackInfo ReadPackInfo(const FString& PackDir);

	/**
	 * Whether the open scene can take an import now, and which kind. False with a plain reason (no scene, a shot open,
	 * unapplied scene edits, not scene format 3, Root Path unset). Checks nothing about any pack.
	 */
	THEATRE_API bool CanImportNow(EImportKind& OutKind, FText& OutReason);

	/** The open scene's name (the scope a matching pack carries), or empty. */
	THEATRE_API FString OpenSceneName();

	/** Full import (scene with no shots). False with the reason; see TheatrePrevizImport.cpp for the order of steps. */
	THEATRE_API bool Import(const FString& PackDirOrName, FString& OutReport);

	/**
	 * The pack's animation as new takes (scene with shots). bMissingOnly: only place (and animate) the slots the scene
	 * lacks; nothing already in the scene gets a new take, so its active takes (choreoGRAPH recordings) stay active.
	 */
	THEATRE_API bool ReimportAnimation(const FString& PackDirOrName, FString& OutReport, bool bMissingOnly = false);

	/** The pack's slots the open scene lacks (stagelib.list_previz_missing_slots). False with OutError on failure. */
	THEATRE_API bool ListMissingSlots(const FString& PackDirOrName, TArray<FString>& OutSlots, FString& OutError);

	/** Runs the kind CanImportNow chose, logs the report and shows it as a notification. Returns success. */
	THEATRE_API bool RunAndNotify(EImportKind Kind, const FString& PackDirOrName, bool bMissingOnly = false);

	/**
	 * Old exports to delete: every scene's exports beyond its newest KeepPerScene (by manifest time). Exports are
	 * regenerable from the .blend (re-export), and an import copies what it needs into publish/, so an old export is
	 * only disk. Exports whose manifest can't be read are never listed (they may be one being written).
	 */
	struct FPrunePlan
	{
		TArray<FPackInfo> Remove;
		int64 Bytes = 0;
	};
	THEATRE_API FPrunePlan PlanPrune(int32 KeepPerScene = 2);

	/** Deletes Plan.Remove; returns how many were deleted, OutReport says what (and what could not be). */
	THEATRE_API int32 Prune(const FPrunePlan& Plan, FString& OutReport);
}
