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

	/** The scene format of the sequence the actor shows: its *_master.usda layer's stamp, LegacyVersion when absent,
	 *  INDEX_NONE when the stage has no master layer or the stamp is not an int. OutMasterPath gets master's real path. */
	int32 ReadSceneFormat(const AUsdStageActor& StageActor, FString* OutMasterPath = nullptr);

	/** Show the upgrade notice when the actor's sequence is older than CurrentVersion. Once per master per editor
	 *  session (a declined offer comes back on the next session, or via Theatre.Scene.Upgrade). Game thread. */
	void OfferUpgradeIfOlder(AUsdStageActor* StageActor);

	/** Run stagelib.upgrade_scene_format on StagePath and post the result notices (and log every entry). Game thread.
	 *  True when the sequence is current afterwards. */
	bool RunUpgrade(const FString& StagePath);
}
