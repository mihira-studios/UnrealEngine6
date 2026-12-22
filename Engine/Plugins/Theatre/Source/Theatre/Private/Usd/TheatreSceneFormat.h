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
 * Console twin: Theatre.Scene.Upgrade [stage path] [usd-only].
 *
 * Format 3 (slice C1, doc 112 S3): scene and shot data in USD (the `{seq}_theatre.usda` sidecar). The 2 -> 3 step needs
 * this machine's Theatre timeline data, which only C++ can read: RunUpgrade exports the scene uasset
 * (TheatreUassetExport.h) and passes the file to the upgrade; shots with no such data are built from USD alone only
 * after a SECOND confirmation (Python's USD_ONLY_CONFIRMATION_REQUIRED). theatre_py writes 3 only once its
 * SCENE_FORMAT_VERSION is 3 (the plugin's .crew/scripts/c1_enable_format3.py, run after this build); until then it
 * answers "already current" and RunUpgrade says theatre_py is behind this build.
 */
namespace TheatreSceneFormat
{
	/** Must match theatre_py utils/scene_format.SCENE_FORMAT_VERSION / LEGACY_SCENE_FORMAT. 3 = scene data in USD (slice
	 *  C1, 2026-11-18); 2 = one transform convention; 1 = legacy. */
	constexpr int32 CurrentVersion = 3;
	constexpr int32 LegacyVersion = 1;

	/** The format this session offers, upgrades to, saves and treats as current (lead 2026-11-19, beta): the lower of
	 *  CurrentVersion and the format theatre_py writes (querylib.get_scene_format_version, asked once per session through
	 *  the normal dispatch; not asked / no answer = 2, logged). So the Python install switches format 3 on
	 *  (.crew/scripts/c1_enable_format3.py) and off (--revert) with no rebuild. Theatre.SceneFormat.Format3 is a kill
	 *  switch: 1 (default) = allowed, 0 = force 2 (a format-3 scene then opens READ-ONLY as newer). Game thread for the
	 *  first ask; any thread after. */
	int32 ActiveVersion();

	/** ActiveVersion's rule. Pure. bAllowed = the kill switch; PythonFormat = theatre_py's answer (INDEX_NONE = none):
	 *  2 when not allowed or no answer, else PythonFormat clamped to [2, CurrentVersion]. */
	int32 ResolveActiveVersion(bool bAllowed, int32 PythonFormat);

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

	/** ReadSceneFormat for a path instead of a stage actor: the stamp of the master of the sequence holding
	 *  PathInSequence (TheatreSceneData::FindSequenceDir's rule; any layer in it or the directory itself). The layer
	 *  already open in this process is read when there is one (its in-memory stamp), else the file. LegacyVersion when
	 *  absent, INDEX_NONE when there is no sequence master or the stamp is not an int. (4.0.1, for the uasset-walking
	 *  shot tools' format-3 refusal.) */
	int32 ReadSequenceFormat(const FString& PathInSequence, FString* OutMasterPath = nullptr);

	/** How a sequence's stamp relates to this build's version. Unknown = no stamp could be read (no sequence master, or
	 *  ReadSceneFormat returned INDEX_NONE). Pure. */
	enum class EFormatRelation : uint8
	{
		Unknown,
		Older,	  // offer the upgrade
		Current,
		Newer,	  // made by a newer Theatre: open READ-ONLY (lead 2026-11-11, slice A0), never silently
	};
	EFormatRelation ClassifyFormat(int32 Found, int32 Current);

	/** True when Path lies inside the sequence folder of MasterPath (the folder above master/). Case-insensitive,
	 *  slash-agnostic. Pure: strings only. */
	bool IsPathInSequenceOfMaster(const FString& MasterPath, const FString& Path);

	/** True when the actor's sequence is newer than CurrentVersion (read live from its master) or was locked read-only
	 *  earlier this session. A read-only sequence stays read-only for the whole session. */
	bool IsStageReadOnly(const AUsdStageActor* StageActor);

	/** True when Path lies inside a sequence locked read-only this session. */
	bool IsPathInReadOnlySequence(const FString& Path);

	/** Save gate for Theatre's own uasset saves (UTheatreShots / UTheatreTimeline), which hold no stage reference:
	 *  true (after logging a refusal naming What) when the editor world's stage actor is read-only. */
	bool RefuseSaveIfReadOnly(const TCHAR* What);

	/** Show the upgrade notice when the actor's sequence is older than CurrentVersion. Once per master (= sequence) per
	 *  editor session: the master is remembered when the notice is POSTED, so "Not now", or ignoring it, is not asked
	 *  again until the next session (Theatre.Scene.Upgrade upgrades on demand). Never in the render child. Game thread.
	 *
	 *  A sequence NEWER than CurrentVersion is made read-only instead (every call, so layers added later are locked
	 *  too): SetPermissionToSave(false) on every layer of its stack and every used layer inside its folder, Theatre's
	 *  save paths refuse (RefuseSaveIfReadOnly, SaveStage, RunUpgrade), and one persistent notice per sequence per
	 *  session says so. It can still be edited in memory; nothing is written. */
	void OfferUpgradeIfOlder(AUsdStageActor* StageActor);

	/** Make the actor's sequence READ-ONLY for this session for a reason other than its format: the same lock as a newer
	 *  format (layers locked against saving, Theatre's save gates refuse, no upgrade offer, layers added later locked by
	 *  OfferUpgradeIfOlder) and one persistent notice per sequence per session saying Why. Slice C2: a timeline built
	 *  from the scene-data sidecar while this build cannot save scene data yet. No-op without a sequence master. */
	void LockReadOnly(AUsdStageActor& StageActor, const FText& Why);

	/** Lock against saving the layers a READ-ONLY sequence's stage composed since it was opened. Entering a shot or Shot
	 *  Design inserts sublayers (the shot's lay / edits / takes, scene_clips), and an insert never fires the stage actor's
	 *  OnStageChanged, so OfferUpgradeIfOlder's per-open lock never sees those layers. UTheatreStatics::EnterShot /
	 *  EnterShotDesign call this after their dispatch. A writable sequence: nothing happens (one stamp read). */
	void RelockReadOnlyLayers(AUsdStageActor& StageActor);

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests only: treat SequenceDir (and every path under it) as locked read-only this session, or forget it, with no
	 *  stage actor. Production never forgets a read-only sequence. */
	void SetSequenceReadOnlyForTests(const FString& SequenceDir, bool bReadOnly);
#endif

	/** Offer on EVERY way a stage gets opened, not only Theatre's scene open: binds AUsdStageActor::OnActorLoaded and
	 *  each editor-world stage actor's OnStageChanged (SetRootLayer from any caller - scene open, a shot root,
	 *  UTheatreShots, a level load restoring the actor, the stock USD Stage editor), and offers one tick later (one
	 *  SetRootLayer broadcasts several times). Called from FTheatreModule. */
	void Startup();
	void Shutdown();

	/** What RunUpgrade does when the 2 -> 3 step would build shots from USD alone (no Theatre timeline data on this
	 *  machine for them). Never decided silently: the user answers, or typed the console's explicit flag. */
	enum class EUsdOnlyConfirmation : uint8
	{
		/** A Yes / No dialog naming the shots (default No; an unattended run gets No). The notice's Upgrade button. */
		Ask,
		/** Already confirmed (Theatre.Scene.Upgrade ... usd-only): the shots are logged, then upgraded. */
		Confirmed,
		/** Not confirmed (Theatre.Scene.Upgrade without usd-only): the shots are logged with how to confirm; nothing runs. */
		Refuse,
	};

	/** Run stagelib.upgrade_scene_format on StagePath and post the result notices (and log every entry). Exports this
	 *  machine's scene uasset first (the 2 -> 3 step's input; nothing is written when the export fails). Game thread.
	 *  True when the sequence is current afterwards. */
	bool RunUpgrade(const FString& StagePath, EUsdOnlyConfirmation UsdOnly = EUsdOnlyConfirmation::Ask);

	/** The message after theatre_py's USD_ONLY_CONFIRMATION_REQUIRED token in a failed call's error text (it names the
	 *  shots with no Theatre timeline data), or empty when the error is anything else. Pure. */
	FString ExtractUsdOnlyMessage(const FString& PythonError);
}
