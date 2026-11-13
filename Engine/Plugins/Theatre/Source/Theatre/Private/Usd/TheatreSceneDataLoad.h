// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class AUsdStageActor;
class UTheatreScene;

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
 * - Guard: this build cannot write scene data, so a scene built from USD is always READ-ONLY (A0 already makes every
 *   format-3 scene read-only while CurrentVersion is 2; if it is not, TheatreSceneFormat::LockReadOnly does it). An
 *   edit can therefore never land in the uasset only and be reverted on the next load.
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
}
