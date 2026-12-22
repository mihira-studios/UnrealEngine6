// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class UTheatreScene;

/**
 * Slice C1 (doc 112 sections 5.1 and S3, doc 115 row C1): the uasset half of the scene-format 2 -> 3 upgrade.
 *
 * Python cannot read uassets, so TheatreSceneFormat::RunUpgrade writes what this machine's scene uasset holds to a
 * `theatre_uasset_export/1` JSON file and passes its path to stagelib.upgrade_scene_format (uasset_export_path), which
 * merges it into the sequence's `{seq}_theatre.usda` sidecar and copies the file into the upgrade's backup folder.
 *
 * THE CONTRACT is theatre_py's: stagelib/_scene_data_upgrade.py's module docstring (shape, strict keys, path rule) and
 * the golden file tests/fixtures/uasset_export_sq78_v1.json. The text is canonical - Python's
 * json.dumps(obj, indent=2, ensure_ascii=False) + "\n", keys in the documented order - so the automation test
 * Theatre.SceneData.UassetExport compares it with the golden file byte for byte.
 *
 *  - shots: the scene uasset's Shots list in its order (never every shot uasset in the folder, doc 117).
 *  - takes: ActorTakes then CameraTakes, each in array order; camera / vcam / anim / waypoint only (GenAnim and Route
 *    takes are projections of USD and are skipped). Anim takes are listed for the report, never registered (doc 115
 *    section 12). No waypoint payload (doc 115 section 17); waypoint takes carry `authored_files`.
 *  - files: relative to the sequence directory ("./sh010/takes/..."), forward slashes; a file outside the sequence is
 *    exported absolute and theatre_py refuses that take (D10).
 *
 * The reader is strict: ONE malformed value refuses the whole file, i.e. the whole upgrade. So what Python would refuse
 * for the entire file - a take or ShotPrims entry that is not an absolute prim path, an empty or repeated shot name,
 * a section ending before it starts, two takes with one UObject name, a non-finite duration - is fixed or left out
 * here, each with a note (AGENT DECISIONS, slice C1; two-way: the contract itself is unchanged):
 *  - a take / ShotPrims entry whose prim path is not an absolute prim path: left out; a bad ActiveCamera: null;
 *  - a shot with no name or a name already exported: left out (the first one wins);
 *  - a section ending before it starts: left out; a section with no id (saved before SectionId existed) or one whose id
 *    repeats in its take (theatre_py keys sections by the id's first 8 hex digits): a deterministic id from
 *    sequence | shot | take UObject | section index, so a re-run exports the same id;
 *  - the same take object listed twice: exported once; two take objects with one name: the second exports its full
 *    object path as uobject_name (only file-less takes' ids are keyed on it);
 *  - a negative or non-finite ShotDuration: 0 (the field is report-only).
 */
namespace TheatreSceneData
{
	/** The JSON `schema` value this build writes. */
	extern const TCHAR* const UassetExportSchema;

	/**
	 * The canonical `theatre_uasset_export/1` text for Scene (null = a scene with no shots). SeqName is the sequence
	 * directory's name (theatre_py refuses any other); SequenceDir the sequence directory, absolute. OutNotes (optional)
	 * gets one line per value fixed or left out (see above); OutNumShots (optional) the number of shots written.
	 */
	FString BuildUassetExportJson(const UTheatreScene* Scene, const FString& SeqName, const FString& SequenceDir, TArray<FString>* OutNotes = nullptr,
		int32* OutNumShots = nullptr);

	/** A stored take path as the export writes it: "" for empty, "./<relative>" inside SequenceDir (case-insensitive
	 *  match, the stored case kept), else the absolute path with forward slashes. Pure. */
	FString ExportFilePath(const FString& SequenceDir, const FString& StoredPath);

	/** Python's repr(float) for a finite double ("2.0", "0.96875", "1e-05", "1e+16"): the shortest round-trip digits.
	 *  Pure. */
	FString FormatPythonFloat(double Value);

	/** What theatre_py's scene_data._prim_path accepts: "/..." that Sdf parses as a prim path (the export's rule; the
	 *  scene-data save uses it too, slice C2). Pure. */
	bool IsStorablePrimPath(const FString& Path);

	/** A JSON string literal as Python's json.dumps(ensure_ascii=False) writes it. Pure. */
	FString QuotePythonJsonString(const FString& Value);

	/** The sequence directory holding Path (any layer or folder inside it, or the directory itself): the nearest
	 *  ancestor D with D/master/{D's name}_master.usda on disk - theatre_py utils/scene_format.find_sequence_dir's rule.
	 *  Empty when there is none. Reads the file system. */
	FString FindSequenceDir(const FString& Path);

	enum class EUassetExportResult : uint8
	{
		/** OutFile written. */
		Written,
		/** This machine has no scene uasset for the sequence (/Game/sequences/{seq}/{seq}_master): nothing written. */
		NoUasset,
		/** The uasset exists but could not be read, or the file could not be written (OutError). */
		Failed,
	};

	/**
	 * Load /Game/sequences/{seq}/{seq}_master (the in-memory object when it is already loaded; never saved, never
	 * marked dirty) and write its export to OutFile (UTF-8, no BOM). Notes are logged. OutNumShots: shots exported.
	 * Game thread.
	 */
	EUassetExportResult ExportUassets(const FString& SequenceDir, const FString& OutFile, FString& OutError, int32* OutNumShots = nullptr);
}
