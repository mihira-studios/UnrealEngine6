// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

class AUsdStageActor;
class UTheatreScene;
class UTheatreShots;

/**
 * Slice C2, READ half (doc 112 sections 3.1-3.4 and S4; research: doc 116 c2-read-path): build the timeline's scene,
 * shot and take objects from the sequence's scene-data sidecar ({seq}/{seq}_theatre.usda) through
 * querylib.get_scene_data, instead of from this machine's uassets.
 *
 * - No sidecar file (every format-2 scene today): returns null at once - one file-exists check, no Python call - and
 *   UTheatreTimeline::LoadScene runs its uasset path exactly as before.
 * - A sidecar theatre_py does not read (format 2: SIDECAR_IGNORED; format 3 on this unbumped build without
 *   Theatre.SceneData.PreviewFormat3 1): logged, returns null, the uasset path runs.
 * - A sidecar it reads: transient objects (the transient package; never saved, invisible to Save All) built from
 *   USD. USD wins. This machine's uasset, when there is one, is loaded only to compare: every difference is logged and
 *   one persistent notice says USD is shown (doc 112 section 3.4: a uasset with no revision stamp - all of them until
 *   the save half - is compared; a stamped one is ignored). "Import from older Theatre" is a stub (save half).
 *   UTheatreAnimTake objects are carried over from the uasset unchanged (doc 115 section 12); DCC anim takes on disk
 *   (`{shot}/takes/<asset>/anim/<ver>`) that the uasset does not hold are shown READ-ONLY (doc 115 section 15.4).
 *   A shot folder with no window in the scene clips layer is not a shot (doc 115 section 15.1).
 *   Take files on disk the registry does not list go to UTheatreShots::FoundOnDiskTakes.
 * - Saving (slice C2 save half, TheatreSceneDataSave.h): a scene built from USD saves to USD when format 3 is this
 *   session's format (TheatreSceneFormat::ActiveVersion) and theatre_py writes it; otherwise it is READ-ONLY
 *   (TheatreSceneFormat::LockReadOnly), as in the read half. Either way an edit never lands in the uasset only.
 *   Divergence is per package stamp (SourceSceneDataRevision); "Import from older Theatre" is live.
 * - Format 3 with the sidecar MISSING (doc 112 3.1 row 2): built from derivation and discovery, never from the
 *   uasset; saves are refused until "Rebuild scene data" (the same import) writes a sidecar.
 *
 * Game thread. Pure rules: TheatreSceneData.h.
 */
namespace TheatreSceneData
{
	/**
	 * The scene to install for the stage's sequence, or null = use the uasset path unchanged.
	 *
	 * CurrentScene: the timeline's scene now. When it was built from the same sequence's sidecar it is returned as it
	 * is (object identity is what CurrentShot and the widgets hold - StaticLoadObject keeps it on the uasset path too),
	 * unless bMayRebuild (no shot loaded, no scene draft) and the sidecar file or the preview setting changed since.
	 * With bMayRebuild false a scene NOT built from this sidecar is never swapped out either (null: the uasset path keeps
	 * the object it already has).
	 * DefaultActiveCamera: CreateShot's rule, for a shot whose sidecar entry stores no active camera.
	 */
	UTheatreScene* LoadSceneFromUsd(AUsdStageActor& StageActor, const FString& SeqName, UTheatreScene* CurrentScene,
		bool bMayRebuild, TFunctionRef<FString()> DefaultActiveCamera);

	struct FDifference;	 // TheatreSceneData.h

	/**
	 * 4.0.1, the upgrade's uasset refresh (TheatreSceneDataSave.h StampUassetsAfterUpgrade): a throwaway scene built from
	 * the sidecar by LoadSceneFromUsd's own builder (same shots, takes, carried anim / waypoint takes), but with no
	 * notice, no hold, no read-only lock, and the timeline's scene cache untouched. OutRevision: the sidecar revision it
	 * was built from. OutUassetOnly: what this machine's stamp-less uassets hold that USD lacks (FDifference::bUassetOnly
	 * among the differences that would warn). Null + OutError when it cannot be built (no sidecar, not readable, another
	 * sequence than MVL_SCOPE, this setup does not save format 3). Game thread.
	 */
	UTheatreScene* BuildSceneForUassetRefresh(AUsdStageActor& StageActor, const FString& SeqName, TFunctionRef<FString()> DefaultActiveCamera,
		FString& OutRevision, TArray<FDifference>& OutUassetOnly, FString& OutError);

	/**
	 * Slice C2 save half: what the save needs to know about the scene last built from scene data. One at a time (the
	 * timeline shows one scene).
	 */
	struct FSceneDataSession
	{
		TWeakObjectPtr<UTheatreScene> Scene;
		/** Master's real path: the stage_path every scene-data call passes. */
		FString MasterPath;
		/** Absolute, forward slashes. */
		FString SequenceDir;
		/** The sequence directory's name; also MVL_SCOPE (LoadSceneFromUsd refuses any other). */
		FString SequenceName;
		/** The sidecar revision last read or written (doc 112 section 2.2). Empty when there is no sidecar. */
		FString SidecarRevision;
		/** Scene-data saves may run: format 3 is this session's format, theatre_py writes it and the sidecar exists.
		 *  False = every scene-data save is refused with SaveRefusedWhy (nothing written; edits stay in memory). */
		bool bSaveAllowed = false;
		FText SaveRefusedWhy;
		/** The sidecar is missing at format 3 (doc 112 section 3.1 row 2): built from derivation and discovery alone;
		 *  "Rebuild scene data" is offered. */
		bool bSidecarMissing = false;
		/** This machine's uasset holds older-Theatre data USD lacks (doc 112 section 3.4): the uasset refresh is held -
		 *  never overwrite it - until the user imports it ("Import from older Theatre"). */
		bool bUassetRefreshHeld = false;
	};

	/** The session of Scene when Scene is the scene last built from scene data; else null. */
	FSceneDataSession* FindSceneDataSession(const UTheatreScene* Scene);

	/** The session whose scene lists Shot; else null (a uasset shot, a draft stand-in). */
	FSceneDataSession* FindSceneDataSessionForShot(const UTheatreShots* Shot);

	/** After this session's own sidecar write: remember the revision and the file's new timestamp, so the next scene
	 *  load keeps the objects instead of rebuilding them from what was just written. */
	void NoteSidecarWritten(const FString& Revision);

	/** The sidecar changed under the timeline (an import, a rebuild): the next scene load with no shot open rebuilds
	 *  from it. */
	void ForgetLoadedScene();

	/** Remember that this session imported this machine's older data for SequenceDir (PathKey): from the next build of
	 *  the scene on, its uasset is no longer held (doc 112 section 3.4: the user chose; USD stays the truth). */
	void NoteOlderDataImported(const FString& SequenceDir);
}
