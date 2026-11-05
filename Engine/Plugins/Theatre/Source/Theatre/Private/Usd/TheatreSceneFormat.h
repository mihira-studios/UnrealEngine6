// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;

/**
 * Theatre's scene-format version (doc 105, .crew/design/105-scene-format-and-backward-compatibility.md).
 *
 * Each sequence's master layer carries customLayerData "theatre:sceneFormat" (int; absent = 1, legacy). Opening a scene
 * whose sequence is older than CurrentVersion offers the upgrade (lead 2026-11-04: "ask, but we don't need a dry run.
 * just update and move on"): one notice with an Upgrade button that runs stagelib.upgrade_scene_format at once (it backs
 * up every file it rewrites), then a summary; if it left animated prims alone, a persistent warning naming them.
 * Console twin: Theatre.Scene.Upgrade [stage path].
 */
namespace TheatreSceneFormat
{
	/** Must match theatre_py utils/scene_format.SCENE_FORMAT_VERSION / LEGACY_SCENE_FORMAT. */
	constexpr int32 CurrentVersion = 2;
	constexpr int32 LegacyVersion = 1;

	/** Which of a stage's layers (real paths, strongest first) is its sequence's master: the first that is
	 *  D/master/{D's folder name}_master.usda - the rule theatre_py utils/scene_format.find_sequence_dir uses, so the
	 *  offer and stagelib.upgrade_scene_format always mean the same sequence. Works for whatever was opened (scene root,
	 *  shot root, a scene root with a shot entered): each sublayers master. INDEX_NONE when none matches (an anonymous
	 *  layer, a take or a file merely named *_master.usda outside that layout never does). Pure: paths only, no USD. */
	int32 FindSequenceMasterIndex(TConstArrayView<FString> LayerRealPaths);

	/** The scene format of the sequence the actor shows: its master layer's stamp (FindSequenceMasterIndex over the
	 *  root layer stack), LegacyVersion when absent, INDEX_NONE when the stage has no sequence master or the stamp is
	 *  not an int. OutMasterPath gets master's real path. */
	int32 ReadSceneFormat(const AUsdStageActor& StageActor, FString* OutMasterPath = nullptr);

	/** Show the upgrade notice when the actor's sequence is older than CurrentVersion. Once per master (= sequence) per
	 *  editor session: the master is remembered when the notice is POSTED, so "Not now", or ignoring it, is not asked
	 *  again until the next session (Theatre.Scene.Upgrade upgrades on demand). Never in the render child. Game thread. */
	void OfferUpgradeIfOlder(AUsdStageActor* StageActor);

	/** Offer on EVERY way a stage gets opened, not only Theatre's scene open: binds AUsdStageActor::OnActorLoaded and
	 *  each editor-world stage actor's OnStageChanged (SetRootLayer from any caller - scene open, a shot root,
	 *  UTheatreShots, a level load restoring the actor, the stock USD Stage editor), and offers one tick later (one
	 *  SetRootLayer broadcasts several times). Called from FTheatreModule. */
	void Startup();
	void Shutdown();

	/** Run stagelib.upgrade_scene_format on StagePath and post the result notices (and log every entry). Game thread.
	 *  True when the sequence is current afterwards. */
	bool RunUpgrade(const FString& StagePath);
}
