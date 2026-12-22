// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "TimelineObjects/TheatreSceneDataTypes.h"
#include "Usd/TheatreSceneData.h"

class FJsonObject;
class UTheatreScene;
class UTheatreShots;
class UTheatreTakeBase;

/**
 * Slice C2, SAVE half (doc 112 sections 3.3 and 3.4; doc 115 row C2).
 *
 * THE ONE SAVE. UTheatreShots::SaveShot is the single entry every take add / remove / activate / commit / section edit
 * already reaches. For a shot built from the sequence's scene-data sidecar it calls TheatreSceneData::SaveShot:
 *   1. refused (logged, notice) when the scene may not be saved - read-only, format 3 not this session's format,
 *      theatre_py not writing format 3, or the sidecar missing (then "Rebuild scene data");
 *   2. USD FIRST: the shot as the editor holds it goes to stagelib.save_shot_data, which merges it into the sidecar and
 *      saves it (save-through). On failure: an error notice, the in-memory change stays, the uasset is not touched;
 *   3. THEN the downgrade uasset is refreshed (doc 112 3.3 step 3, "v1 only"): the in-memory shot is duplicated into
 *      /Game/sequences/{seq}/{seq}_{shot} and the scene into {seq}_master, each stamped with the sidecar revision just
 *      written (SourceSceneDataRevision). Also refreshed: every other shot whose uasset is missing or stamp-less. Held
 *      (skipped, logged) while this machine's uasset holds older-Theatre data USD lacks - it is never overwritten until
 *      the user runs "Import from older Theatre". A refresh failure is a warning: USD is already saved.
 * Every other shot (format 2, the uasset path) saves its package exactly as before, except that a format-3 sequence
 * whose timeline was still loaded from the uasset (just upgraded in this session) is refused: its next load comes from
 * USD, so a uasset-only edit would be silently replaced.
 *
 * DIVERGENCE (doc 112 3.4), per package: a shot uasset whose stamp is absent was written by an older Theatre: compared
 * with USD; differences give one persistent warning with "Import from older Theatre" (stagelib.import_scene_data,
 * fill-only, explicit). A stamped uasset - in step or from another revision - is never compared (AC7). Never a silent
 * overwrite either way.
 *
 * Pure rules (tested by Theatre.SceneData.Save.*) first; the UObject side after.
 */
namespace TheatreSceneData
{
	struct FSceneDataSession;	 // TheatreSceneDataLoad.h

	// --- pure ----------------------------------------------------------------------------------------------------------

	/** Where a shot's save goes. */
	enum class ESaveRoute : uint8
	{
		/** The uasset package, as before (format 2, or format 3 while it is not this session's format: read-only). */
		Uasset,
		/** The scene-data save (TheatreSceneData::SaveShot). */
		SceneData,
		/** Refused: a format-3 sequence (this session's format) whose timeline came from the uasset. */
		RefuseStaleUasset,
	};
	ESaveRoute ChooseSaveRoute(bool bShotBuiltFromSceneData, int32 SequenceFormat, int32 ActiveVersion);

	/** A scene built from scene data may be saved only when format 3 is this session's format AND theatre_py writes it
	 *  (get_scene_data "writable"); otherwise it is locked read-only (the read half's guard, unchanged). */
	bool MayBuiltSceneBeSaved(int32 ActiveVersion, bool bPythonWritable);

	/** Doc 112 section 3.1 row 2: with no sidecar, a sequence at format >= 3 is still built from USD (derivation and
	 *  discovery), never from the uasset - but only when format 3 is this session's format (else as before). */
	bool BuildsWithoutSidecar(int32 SequenceFormat, int32 ActiveVersion);

	/** One take as the editor sends it (stagelib.save_shot_data's record). */
	struct FEditorTake
	{
		/** Invalid = a take the registry does not list yet: theatre_py assigns its id. */
		FGuid Id;
		ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera;
		FString Name;
		FString Prim;
		/** Absolute; empty = never recorded. */
		FString File;
		TArray<FTheatreSceneDataSection> Sections;
		/** Waypoint takes only (sent even when empty). */
		bool bSendAuthoredFiles = false;
		TArray<FString> AuthoredFiles;
	};

	struct FEditorShotRecord
	{
		FString Name;
		TArray<FString> ShotPrims;
		/** Empty = none. */
		FString ActiveCamera;
		TArray<FEditorTake> Takes;
	};

	/** A GUID as the sidecar stores ids: lower-case 8-4-4-4-12 (round-trips with FGuid::Parse). */
	FString UuidText(const FGuid& Id);

	/** The record as save_shot_data's `record` argument. */
	TSharedRef<FJsonObject> EditorShotRecordToJson(const FEditorShotRecord& Record);

	/** In place: every invalid section id, and every id whose first 8 hex digits repeat an earlier one in the same take
	 *  (theatre_py names a section's prim sc_<8 hex> and refuses a clash), gets NewId(). Returns how many changed. */
	int32 EnsureStorableSectionIds(TArray<FGuid>& Ids, TFunctionRef<FGuid()> NewId);

	/** What save_shot_data returned. */
	struct FSaveResult
	{
		FString Revision;
		/** Per take sent, in order; invalid = refused (not stored). */
		TArray<FGuid> TakeIds;
		TArray<FString> BaseTakeIds;
		/** "name: why" per refused take. */
		TArray<FString> Refused;
		TArray<FString> KeptFromOthers;
		TArray<FString> DismissedAdded;
	};
	bool ParseSaveResult(const FJsonObject& Result, int32 NumTakesSent, FSaveResult& Out, FString& OutError);

	/**
	 * Doc 112 section 3.4, per package. Of All (DiffShots' differences), the ones to warn about: a difference in a shot
	 * the uasset holds when that shot's uasset has no stamp; one in a shot only USD has when the scene uasset has no
	 * stamp. A stamped package - this revision or another one - is never reported (another user's newer USD is the
	 * normal case, AC7). ShotStamps: per uasset shot name, its SourceSceneDataRevision (empty = no stamp).
	 */
	TArray<FDifference> DifferencesToReport(const TArray<FDifference>& All, const FString& SceneStamp, const TMap<FString, FString>& ShotStamps,
		const FString& SidecarRevision);

	/** The uasset refresh's rule: a shot's package is (re)written when it is the shot being saved, when it does not
	 *  exist, or when it has no stamp (nothing to lose: a held uasset is never refreshed at all). */
	bool ShouldRefreshShotUasset(bool bIsSavedShot, bool bUassetExists, const FString& UassetStamp);

	// --- re-reading one shot (format-3 beta blocker 1, 2026-11-19) ------------------------------------------------------

	/** One take the in-memory shot holds that the registry models (camera / VCam / waypoint, not read-only). */
	struct FHeldTake
	{
		/** Invalid = never stored. */
		FGuid Id;
		ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera;
		/** Absolute; empty = never recorded. */
		FString File;
	};

	/** What re-reading a shot does with its in-memory takes (PlanShotReload). */
	struct FShotReloadPlan
	{
		/** Per record, in order: the held take reused for it, or INDEX_NONE = build a new take object. */
		TArray<int32> HeldForRecord;
		/** Held takes kept as they are: never stored AND never recorded (a new empty take whose save failed). */
		TArray<int32> Kept;
		/** Held takes dropped from the shot's lists: no longer in USD (deleted, or deactivated and unregistered). */
		TArray<int32> Dropped;
	};

	/**
	 * The pure rule behind ReloadShotsFromSceneData. USD wins: the shot's registry-typed takes become exactly Records
	 * (the shot's model: registered takes, then sublayered files the registry does not list). A held take is reused for
	 * a record of the same type with the same id, else (unmatched so far) the same file (PathKey). Unmatched held takes
	 * are dropped, except one that was never stored and has no file (Kept): nothing on disk can say it is gone.
	 */
	FShotReloadPlan PlanShotReload(const TArray<FHeldTake>& Held, const TArray<FTheatreSceneDataTake>& Records);

	/** A shot name as the sidecar keys it: theatre_py's sanitise_leaf (stagelib/_route_paths.py), every character other
	 *  than A-Z a-z 0-9 _ becomes '_', a leading digit gets a '_' prefix, empty = "prim". Two shot names with one leaf
	 *  cannot both have a record (doc 117 risk 10: "sh010-1" and "sh010_1"). */
	FString SanitisedShotLeaf(const FString& Name);

	// --- shot structure edits at format 3 (beta blocker 2, doc 117 section 5) -------------------------------------------

	/** What a shot in the scene draft is, for PlanShotStructureApply. */
	enum class EDraftShotKind : uint8
	{
		/** On disk and in the playlist before the draft. */
		Saved,
		/** Add Shot. */
		New,
		/** Duplicate of Source. */
		Copy,
		/** Rename of Source (Source leaves the playlist). */
		Rename,
		/** Second half of a split of Source: refused at format 3. */
		Split,
	};

	struct FDraftShot
	{
		FString Name;
		EDraftShotKind Kind = EDraftShotKind::Saved;
		/** Copy / Rename / Split: the saved shot's name. */
		FString Source;
		/** Frames its files hold now: a saved shot's saved length, a copy's or rename's source's saved length, 0 new. */
		int32 SavedFrameCount = 0;
		/** Frames it has in the draft. */
		int32 FrameCount = 0;
		int32 ShotStartFrame = 1001;
		FString ActiveCamera;
		/** New only: the warehouse catalog's shot uuid of a shot created from the catalog (doc 136), stored by its
		 *  CreateRecord step as theatre:shot:catalogId. Empty = a manual Add Shot (nothing extra is sent). */
		FString CatalogShotId;
	};

	enum class EShotStepKind : uint8
	{
		/** Before the playlist (additive): */
		CreateShotFiles,	 // add_shot_clip(update_playlist=False): shot root, lay, edits, clip, camera bake
		CopyShotFiles,		 // duplicate_shot_files(Other -> Shot)
		CreateRecord,		 // stagelib.create_shot_record(Shot)
		CopyRecord,			 // stagelib.copy_shot_record(Other -> Shot): new shot / take / section ids
		MoveRecord,			 // stagelib.move_shot_record(Other -> Shot): ids kept, Other's record removed (one save)
		ResizeShotFiles,	 // add_shot_clip(update_playlist=False) at ToFrames
		/** After the playlist (deletions): */
		RemoveRecord,		 // stagelib.remove_shot_record(Shot)
		DeleteShotFolder,	 // delete_shot_files(Shot): a renamed shot's old folder
		DeleteShotUasset,	 // this machine's /Game shot uasset of a shot that left the scene
	};

	struct FShotStep
	{
		EShotStepKind Kind = EShotStepKind::CreateShotFiles;
		FString Shot;
		/** CopyShotFiles / CopyRecord / MoveRecord: the source shot. */
		FString Other;
		int32 FromFrames = 0;
		int32 ToFrames = 0;
		int32 ShotStartFrame = 1001;
		FString ActiveCamera;
		/** CreateRecord: the draft shot's CatalogShotId, sent to create_shot_record as catalog_shot_id only when set. */
		FString CatalogShotId;

		FString ToString() const;
	};

	/**
	 * Applying a scene draft to a scene whose timeline is stored in USD (doc 117 section 2: the playlist is the ONE
	 * commit point). BeforeCommit holds only additive steps - each undone, in reverse, when a later one or the playlist
	 * fails - in this order: every shot's files (new, copied, renamed: copied under the new name) in draft order; then
	 * every CreateRecord / CopyRecord; then every MoveRecord (a copy of a shot renamed in the same draft copies the old
	 * record before it moves); then every resize, in draft order (a copy / rename starts at its source's saved length).
	 * Playlist = the draft's names in order. AfterCommit holds only deletions: per saved shot that left the draft (and
	 * is not a rename's source) RemoveRecord then DeleteShotUasset; per rename DeleteShotFolder then DeleteShotUasset of
	 * the old name. bRegenerateManifest as ApplySceneDraft at format 2: anything created, resized or removed.
	 * Refused (Refused non-empty, no steps) for a split, a repeated name, or a copy / rename of a shot not saved.
	 */
	struct FShotStructurePlan
	{
		FString Refused;
		TArray<FShotStep> BeforeCommit;
		TArray<FString> Playlist;
		bool bRegenerateManifest = false;
		TArray<FShotStep> AfterCommit;
	};
	FShotStructurePlan PlanShotStructureApply(const TArray<FString>& SavedOrder, const TArray<FDraftShot>& Draft);

	/** "old id" -> "new id" (copy_shot_record's take_ids / section_ids) as GUIDs; entries that are not two UUIDs are
	 *  skipped. Keys and values round-trip through UuidText. */
	TMap<FGuid, FGuid> ParseIdMap(const FJsonObject* Map);

	// --- 4.0.1 -------------------------------------------------------------------------------------------------------

	/** Theatre.RebuildSceneClips and Theatre.RepairShotCameras walk this machine's shot objects / /Game shot uassets
	 *  (doc 117 risk 9): on a sequence that keeps its shots in its sidecar they can put a deleted or renamed shot back
	 *  in the playlist. Refused at scene format >= 3 (the sequence's STAMP, not the session's format: a format-3 scene
	 *  opened by a format-2 session is read-only, and these tools write clips anyway). Formats 1 and 2, and a stamp that
	 *  cannot be read (INDEX_NONE): allowed, exactly as before. Pure. */
	bool RefusesUassetShotTool(int32 SequenceFormat);

	/** SaveShot's repeat guard (4.0.1): a save whose request (Fingerprint: save_shot_data's kwargs as condensed JSON) is
	 *  identical - case-sensitively - to the one the last completed save left (LastFingerprint) in the SAME frame changes
	 *  nothing and is skipped. A different frame, a different request or no previous save: saved. Pure. */
	bool IsRepeatSave(const FString& Fingerprint, uint64 Frame, const FString& LastFingerprint, uint64 LastFrame);

	/** The refusal message for Tool on sequence SeqName. Pure. */
	FString UassetShotToolRefusal(const FString& Tool, const FString& SeqName);

	/** THE gate every entry of those tools goes through: reads the format of the sequence holding PathInSequence
	 *  (TheatreSceneFormat::ReadSequenceFormat); refused = an error log + a notification naming Tool, OutWhy set, true.
	 *  False (nothing logged, nothing shown) when allowed. Game thread. */
	bool RefuseUassetShotTool(const TCHAR* Tool, const FString& PathInSequence, FString* OutWhy = nullptr);

	/** After a scene upgrade's 2 -> 3 step: may this machine's uassets be refreshed from the new sidecar and stamped?
	 *  Only when the uasset holds nothing USD lacks: UassetOnly = the uasset-only differences (FDifference::bUassetOnly)
	 *  among those DifferencesToReport would warn about. Pure. */
	bool MayStampUassetsAfterUpgrade(const TArray<FDifference>& UassetOnly);

	/**
	 * 4.0.1: right after a scene upgrade that ran the 2 -> 3 step (TheatreSceneFormat::RunUpgrade, called only when this
	 * machine had a scene uasset to export), refresh this machine's downgrade uassets from the new sidecar and stamp them
	 * with its revision - RefreshUassets, the very refresh SaveShot runs (doc 112 3.3 step 3) - so the next load's
	 * ClassifyDivergence / DifferencesToReport see stamped packages and neither warn nor hold the refresh. Before 4.0.1 a
	 * take the upgrade registered from a shot's layout or from disk (never in the uasset, e.g. an import_camera_take
	 * camera) showed a persistent "older Theatre data differs" notice and held the refresh until "Import" was clicked.
	 *
	 * Skipped - false, OutWhy, logged, the uassets left unstamped exactly as 4.0.0 left them - when: a shot or a scene
	 * edit is open on the timeline; the open stage does not show StagePath's sequence (or MVL_SCOPE is another one); the
	 * scene cannot be built from the sidecar; or this machine's uassets hold something USD lacks (a shot, a take or
	 * ShotPrims only they have, e.g. a take the upgrade refused): those are left for "Import from older Theatre". A failed
	 * refresh is logged and never fails the upgrade (a package already written stays stamped; the rest behave as 4.0.0).
	 *
	 * IN-SESSION CAVEAT: the timeline loads its scene once, when its widget is built (and again when a shot is left). An
	 * upgrade run with the timeline already showing the uasset scene leaves the timeline on it - its saves stay refused
	 * until a shot is entered and left (or Theatre restarts), exactly as before 4.0.1. This refresh rewrites the packages
	 * of that same uasset scene (the shot objects are swapped for the refreshed copies, the old ones retired as SaveShot's
	 * refresh does), which is why it refuses while a shot or a scene draft is open. Game thread.
	 */
	bool StampUassetsAfterUpgrade(const FString& StagePath, FString& OutWhy);

	// --- UObject side (game thread) ------------------------------------------------------------------------------------

	/** The registry type of a take; unset for the classes the registry does not hold (anim, GenAnim, Route). */
	TOptional<ETheatreSceneDataTakeType> RegistryTypeOf(const UTheatreTakeBase& Take);

	/** True when Shot belongs to the scene last built from scene data. */
	bool IsSceneDataShot(const UTheatreShots* Shot);

	/** The one save of a shot built from scene data (steps 1-3 above). True when USD was written. */
	bool SaveShot(UTheatreShots& Shot);

	/** The uasset path's extra gate (ESaveRoute::RefuseStaleUasset): true, after a log and a notice naming What, when the
	 *  editor world's stage is a format-3 sequence (this session's format) whose timeline was loaded from the uasset. */
	bool RefuseStaleUassetSave(const TCHAR* What);

	/** Shot add / delete / rename / duplicate / move / resize on a scene whose timeline is stored in USD is refused only
	 *  when that scene may not be saved (read-only, theatre_py not writing format 3, sidecar missing): true with OutWhy
	 *  then, or for a stale uasset timeline (a format-3 sequence whose timeline came from the uasset). False = allowed
	 *  (always for a format-2 scene). Beta blocker 2, 2026-11-19; was: refused on every scene-data scene. */
	bool RefuseShotStructureEdit(const UTheatreScene* Scene, FText* OutWhy);

	/** Split: RefuseShotStructureEdit, and ALWAYS refused on a scene whose timeline is stored in USD - out of scope for
	 *  scene format 3 v1 (doc 117 section 2 recommendation; decision recorded 2026-11-19): its Python half
	 *  (split_shot_files) does not exist and anim take TimeOffset has no home in the sidecar. */
	bool RefuseShotSplit(const UTheatreScene* Scene, FText* OutWhy);

	/** Python step runner for ApplySceneDraft at format 3 (see PlanShotStructureApply). SceneRootPath: the scene root
	 *  (add_shot_clip / duplicate_shot_files / delete_shot_files); the records go through Session.MasterPath. On success
	 *  OutRevision is the sidecar revision the step wrote (empty when it wrote none) and, for CopyRecord, OutTakeIds /
	 *  OutSectionIds the old -> new id maps. False + OutError when it failed (a failed CreateShotFiles removes what it
	 *  made, as CreateNewShotAsset does). Game thread. */
	bool RunShotStep(const FSceneDataSession& Session, const FString& SceneRootPath, const FShotStep& Step, FString& OutRevision,
		TMap<FGuid, FGuid>& OutTakeIds, TMap<FGuid, FGuid>& OutSectionIds, FString& OutError);

	/** Undo a BeforeCommit step RunShotStep finished (reverse order is the caller's): files -> delete_shot_files; a
	 *  created / copied record -> remove_shot_record; a moved record -> moved back; a resize -> the old length. False +
	 *  OutError (logged) when the undo failed too. */
	bool UndoShotStep(const FSceneDataSession& Session, const FString& SceneRootPath, const FShotStep& Step, FString& OutError);

	/**
	 * Re-read Shots' records from the sidecar (one querylib.get_scene_data) into the in-memory objects, per
	 * PlanShotReload: reused take objects get the record (a waypoint take only its identity: its path lives in memory and
	 * this machine's uasset, doc 115 section 17), new ones are built as the scene load builds them, dropped ones leave
	 * the lists (no USD is touched: Python already changed it). Also: ShotPrims gains the stored prims, ActiveCamera the
	 * stored camera (a shot that stores none keeps its own), FoundOnDiskTakes, the save base (SceneDataBaseTakeIds = the
	 * registry ids now held), frames, the session's revision. Refused while a camera / VCam take records or counts down.
	 * False + OutError, nothing changed, when the scene data cannot be read or a shot is not in it. Game thread.
	 */
	bool ReloadShotsFromSceneData(FSceneDataSession& Session, const TArray<UTheatreShots*>& Shots, FString& OutError);

	/** Doc 112 3.3 step 3 after a change that did not come through SaveShot (a reload, a shot structure edit): refresh
	 *  this machine's downgrade uasset - Changed shots, every shot whose uasset is missing or stamp-less, the scene - from
	 *  the in-memory scene, stamped Revision. Skipped (true, logged) while the refresh is held. False + OutError on the
	 *  first failure (USD is already saved). */
	bool RefreshUassetsAfterChange(const FSceneDataSession& Session, const TArray<const UTheatreShots*>& Changed, const FString& Revision,
		FString& OutError);

	/** Delete this machine's /Game shot uasset of a shot that left a format-3 scene (rename / delete), as ApplySceneDraft
	 *  does at format 2. Skipped while the refresh is held (it may hold older-Theatre data USD lacks). Nothing to delete =
	 *  true. False + OutError when it exists and could not be deleted. */
	bool DeleteShotUasset(const FSceneDataSession& Session, const FString& ShotName, FString& OutError);

	/**
	 * Beta blocker 1 (UTheatreSceneDataLibrary::ReloadShotSceneData): re-read ShotName of the timeline's scene from its
	 * scene data after Python wrote the sidecar (animlib.register_camera_take), then refresh the downgrade uasset. Returns
	 * the message; a refusal starts with "refused: ", a failure with "error: ". Refused (nothing changed): no scene built
	 * from scene data is on the timeline (a format-2 scene: the format-2 path never calls this), the shot is not part of
	 * it, a scene draft is open, or a camera take is recording.
	 */
	FString ReloadShotByName(const FString& ShotName, bool& bOutReloaded);

	/** Before a duplicated / renamed shot's in-memory copy is re-read (ApplySceneDraftToSceneData): give each of Copy's
	 *  takes the scene-data id of the take at the same place in Source's lists (DuplicateObject drops the transient id) -
	 *  through TakeIdMap when given (a duplicate: copy_shot_record's new ids; an id the map lacks becomes invalid), kept
	 *  as it is when null (a rename) - and each section id found in SectionIdMap its new id. Lists of different lengths
	 *  are left alone (the re-read then matches by file). Touches nothing else. */
	void CarrySceneDataIds(const UTheatreShots& Source, UTheatreShots& Copy, const TMap<FGuid, FGuid>* TakeIdMap,
		const TMap<FGuid, FGuid>* SectionIdMap);

	/**
	 * "Import from older Theatre" (doc 112 3.4) / "Rebuild scene data" (3.1 row 2): export this machine's scene uasset
	 * (TheatreUassetExport.h), run stagelib.import_scene_data with it - fill-only into an existing sidecar, or the
	 * upgrade's build into a missing one (shots with no older data only after a second Yes / No confirmation, default
	 * No) - then release the uasset hold and have the next scene load rebuild from USD. Explicit, user-run. Game thread.
	 */
	bool ImportOlderTheatreData(const FString& MasterPath);
}
