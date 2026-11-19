// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "StructUtils/InstancedStruct.h"
#include "UsdWrappers/SdfLayer.h"
#include "USDIncludesStart.h"
#include "pxr/usd/sdf/primSpec.h"
#include "USDIncludesEnd.h"
#include "TheatreAnimTake.generated.h"

USTRUCT()
struct FUsdSkelAnimDefinition
{
	GENERATED_BODY()
	
	pxr::SdfPath AnimPath;
	
	pxr::SdfPath AnimParentPath;
	
	pxr::SdfPath SkeletonPath;
};


/**
 * Take to handle animation data from external DCC applications like Maya.
 * This will also handle mocapped animations. We need the animation to be exported 
 * in the usd format, but not as a vertex cache; rather, we need the USDSkel/object
 * animation. As of the MVP, any animation take can only contain one section.
 */
UCLASS()
class THEATRE_API UTheatreAnimTake : public UTheatreTakeBase
{
	GENERATED_BODY()
	
protected:
	/* Array of sections in this take */
	UPROPERTY(EditAnywhere, Category="Takes|Animation")
	TArray<TInstancedStruct<FTheatreAnimationSection>> Sections;
		
	/* Store for the Loaded Animation Layer */
	UE::FSdfLayer AnimationLayer;

private:
	/** Absolute path to the take .usda file that AddAnimationToLayer most recently
	 *  created/imported for this take (set from its return value in
	 *  SetTakeActiveState(true), the sole caller of AddAnimationToLayer -- both
	 *  the "pick a file" (AddSection -> ActivateTakeForPrim) and "eye icon"
	 *  (ActivateTake -> ActivateTakeForPrim) paths funnel through it, so
	 *  AddAnimationToLayer fires exactly once per activation). Only meaningful when
	 *  ParentPrimPath is a camera: import_camera_take never evicts a prior camera
	 *  take when re-imported, so this is the path UnloadAnimationFromLayer needs
	 *  to evict the exact sublayer on deactivate/remove. For non-camera (skel)
	 *  targets this holds load_skel_anim_to_layer's stringified bool return,
	 *  which nothing reads. */
	UPROPERTY(VisibleAnywhere, Category="Takes")
	FString LastImportedTakeFilePath;

	/** Frames added to the animation file's times where this take attaches it: the payload's layer offset for a
	 *  skeletal file, a shift after placement for an imported camera. Set by a split's second part, whose files are
	 *  never renumbered for the split (a file outside the shot folder may be shared by other shots). Choosing another
	 *  file resets it. */
	UPROPERTY(VisibleAnywhere, Category="Takes")
	float TimeOffset = 0.f;

	/** Built by InitFromDiskReadOnly: shown from a DCC anim file on disk; its file, sections and name are never edited
	 *  and it is never removed or saved. It CAN be activated / deactivated (fix 2026-11-13): that swaps the payload in
	 *  the shot's lay layer only, never the take file. Transient: such a take lives only in a scene built from USD scene
	 *  data (transient package). */
	UPROPERTY(Transient)
	bool bDiskReadOnly = false;

	/** True (and logged) when this take is a read-only disk take: the caller must not change anything. */
	bool RefuseIfDiskReadOnly(const TCHAR* What) const;

public:
	// ~UTheatreTakeBase 
	virtual int32 GetNumSections() override;
	virtual int32 AddSection() override;
	virtual int32 GetTakeLength() override;
	
	virtual bool IsTakeEmpty() override;
	
	virtual void RemoveSection(int Index) override;
	virtual void BakeTake() override;
	virtual void SetCurrentSectionId(int32 NewSectionId) override;
	virtual void ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const override;
	
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	
	virtual void OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame) override;
	
	virtual void RemoveAnimationPayload() override;
	
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;

	virtual void SetTakeActiveState(bool bNewActive) override;

	virtual void SetTakeUsdPath(const FString& NewUsdPath) override;

	virtual void RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap) override;

	/** A second part plays its file CutOffset frames earlier through TimeOffset. */
	virtual void OnShotSplit(int32 CutOffset, bool bSecondPart, const FString& ShotFolder) override;
	// ~End UTheatreTakeBase
	
public:
	/**
	 * Fills an empty take from a known USD file, with no file dialog (Solve Mocap's Apply, TTR-670): one section over
	 * the shot from ShotStartFrame, named SectionName, AnimationDuration = NumFrames. Does not activate: the caller
	 * then calls UTheatreShots::ActivateTakeForPrim, the same single entry point the eye icon uses. False (nothing
	 * changed) if the take already has a section, has no parent shot, or UsdFilePath is empty.
	 */
	bool InitFromFile(const FString& UsdFilePath, FName SectionName, int32 NumFrames);

	/**
	 * Lead ruling 2026-11-13 (doc 115 section 15.4): fill a fresh take from a DCC anim file found on disk that this
	 * machine's uasset does not hold, READ-ONLY. As AddSection's take (one section over the shot, named after the file,
	 * TakeUsdPath = the file) with AnimationDuration = File.Frames (frames, read from the file; 0 when unknown) and the
	 * active state USD composes (lay payloads it). Sets state directly: no USD call, no save, nothing on disk changes.
	 * From then on every edit of the take (file, sections, name) and its removal are refused (IsReadOnlyTake);
	 * activating / deactivating it is allowed (fix 2026-11-13: it only swaps lay's payload, so a prim whose active take
	 * is a read-only DCC take can be switched to another take and back).
	 */
	void InitFromDiskReadOnly(const FTheatreSceneDataAnimFile& File, UTheatreShots* InParentShot, bool bInIsCamera);

	virtual bool IsReadOnlyTake() const override { return bDiskReadOnly; }

	/**
	 * The length of an animation file in the shot's frames, both ends included: querylib.get_anim_file_length, the ONE
	 * rule get_scene_data uses for the DCC anim takes InitFromDiskReadOnly shows (the file's start/endTimeCode, else
	 * its first / last time sample, scaled by shot fps / file time codes per second). ShotLayerPath: any file of the
	 * shot (its lay layer) - the shot root's rate; empty = the file's own rate. Unset when the file has no time range,
	 * cannot be opened, or Python fails (logged). Game thread (Python).
	 */
	static TOptional<int32> ReadAnimFileFrames(const FString& UsdFilePath, const FString& ShotLayerPath);

	/**
	 * A take saved before 2026-11-13 by AddSection (the file dialog) has AnimationDuration 0, so GetTakeLength() is 0.
	 * When the shot loads (UTheatreTimeline::LoadShot -> UTheatreShots::FillMissingAnimTakeLengths) this fills it from
	 * the file with ReadAnimFileFrames. In memory: no Modify(), no MarkPackageDirty - the value is derived from the
	 * file, so loading a shot never asks to save it (it is persisted the next time the shot is saved for any other
	 * reason). No-op for a read-only disk take (already read), a length already set, or no file. True if filled.
	 */
	bool FillMissingLengthFromFile();

	/* Change the section name */
	void ModifyName(FName NewName);
	
	/* Modify Start Frame */
	void ModifyStartFrame(FFrameNumber NewStartFrame);
	
	/* Activate the current take's animation layer for this particular prim */
	void ActivateAnimationLayer();
	
	/* Deactivate the current take's animation layer for this particular prim */
	void DeactivateAnimationLayer();

	/**
	 * A take file was renamed on disk: if LastImportedTakeFilePath (the sublayer a camera-typed take evicts
	 * on deactivate) is OldPath - normalized, case-insensitive - point it at NewPath. Calls Modify(); does
	 * not save. Returns true if it changed. (TakeFilePath itself is the base class's, set by the caller.)
	 */
	bool RetargetLastImportedTakeFilePath(const FString& OldPath, const FString& NewPath);

	/** LastImportedTakeFilePath as stored: a take file path for a camera target, a stringified bool for a skeletal
	 *  one (see the property). Read by the scene-format 2 -> 3 uasset exporter (slice C1). */
	const FString& GetLastImportedTakeFilePath() const { return LastImportedTakeFilePath; }
};
