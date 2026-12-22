// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

#include "USDIncludesStart.h"
#include <pxr/usd/usd/prim.h>
#include "USDIncludesEnd.h"

#include "StructUtils/StructView.h"
#include "UObject/Object.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreSceneDataTypes.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "TheatreTakeBase.generated.h"


UENUM()
enum class ETheatreTakeType : uint8
{
	WaypointTake,
	AnimationTake,
	CameraControllerTake,
	CameraVCamTake,
	// APPENDED, never inserted -- this is a serialized enum (doc 53 S10.1). GenAnimTake objects are
	// never added to UTheatreShots::ActorTakes/CameraTakes (doc 51 D16(14)/doc 54 Option C), so this
	// value is written to a package only in the sense that a UTheatreGenAnimTake's own TakeType field
	// carries it in memory -- it is never itself the type of anything ActorTakes/CameraTakes holds.
	GenAnimTake,
	// APPENDED (doc 75 C1), same rule: never insert or renumber above this line. UTheatreRouteTake objects live only
	// in the Transient UTheatreShots::RouteTakes holder (never ActorTakes/CameraTakes), so this value, too, is never
	// written to a package; OnShotLoad drops any stray entry carrying it.
	RouteTake
};


/**
 * Base class for Theatre's Takes 
 */
UCLASS(Abstract, BlueprintType, EditInlineNew, DefaultToInstanced)
class THEATRE_API UTheatreTakeBase : public UObject
{
	GENERATED_BODY()
	
protected:
	/** 
	 * Defines the type of Take this is (Waypoint/Animation) 
	 * If this is a waypoint take, this will contain information like what waypoint actors
	 * are associated with this take, and what their properties are, while if this is an animation
	 * take, this will contain the path of the baked animation usd file we want to play in the scene.
	 */
	UPROPERTY(EditAnywhere, Category="Takes")
	ETheatreTakeType TakeType = ETheatreTakeType::AnimationTake;
	
	UPROPERTY(EditAnywhere, Category="Takes")
	FName Name;

	/**
	 * Bind the take to the PrimPath, instead of the Actor (as the actor is transient)
	 */
	UPROPERTY(EditAnywhere, Category="Takes")
	FString ParentPrimPath = "";
	
	/* Has this take been baked? */
	UPROPERTY(EditAnywhere, Category="Takes")
	bool bIsBaked = false;
	
	/* Is this a take for a camera? */
	UPROPERTY(EditAnywhere, Category="Takes")
	bool bIsCamera = false;
	
	/* The parent shot object of this take */
	UPROPERTY(EditAnywhere, Category="Takes")
	TObjectPtr<class UTheatreShots> ParentShot;
	
	/* The current section */
	UPROPERTY(Transient)
	int32 CurrentSectionId = INDEX_NONE;
	
	/* Is the current take active */
	UPROPERTY(EditAnywhere, Category="Takes")
	bool bIsTakeActive = false;
	
public:
	// PURE VIRTUAL FUNCTIONS TO BE DEFINED IN THE CHILD CLASSES
	
	/* Is this take empty? */
	virtual bool IsTakeEmpty() PURE_VIRTUAL(UTheatreTakeBase::IsTakeEmpty, return true;);
	
	/* Get the length of the current take. Return is in frames, can convert this to time as well? */
	virtual int32 GetTakeLength() PURE_VIRTUAL(UTheatreTakeBase::GetTakeLength, return INDEX_NONE;);
	
	/* Add a section to this take */
	virtual int32 AddSection() PURE_VIRTUAL(UTheatreTakeBase::AddSection, return INDEX_NONE;);
	
	/* Remove a section from this take */
	virtual void RemoveSection(int Index) PURE_VIRTUAL(UTheatreTakeBase::RemoveSection, ;);
	
	/* Get the number of sections in this take */
	virtual int32 GetNumSections() PURE_VIRTUAL(UTheatreTakeBase::GetNumSections, return INDEX_NONE;);
	
	/* Set the current section to the section indicated by the given index */
	virtual void SetCurrentSectionId(int32 NewSectionId) PURE_VIRTUAL(UTheatreTakeBase::SetCurrentSectionId, ;);
	
	/* Get the section at this particular index in the take */
	virtual FConstStructView GetSection(int32 Index) const PURE_VIRTUAL(UTheatreTakeBase::GetSection, checkNoEntry(); return nullptr;);
	
	/* Get the section as a mutable object */
	virtual FStructView GetSectionMutable(int32 Index) PURE_VIRTUAL(UTheatreTakeBase::GetSectionMutable, checkNoEntry(); return nullptr;);
	
	/* Bake the information in this particular take */
	virtual void BakeTake() PURE_VIRTUAL(UTheatreTakeBase::BakeTake, );
	
	/* Evaluate this take during playback*/
	virtual void Evaluate(FFrameNumber CurrentFrame) const PURE_VIRTUAL(UTheatreTakeBase::Evaluate, );
	
	/* Cycle through the sections of this take */
	virtual void ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const PURE_VIRTUAL(UTheatreTakeBase::ForEachSection, ;);
	
	/* What to do when we receive a Frame Updated event from the timeline subsystem */
	virtual void OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame) PURE_VIRTUAL(UTheatreTakeBase::OnTakeFrameUpdate, ;);
	
	/* Remove the animation payload from the current ParentPrimPath */
	virtual void RemoveAnimationPayload() PURE_VIRTUAL(UTheatreTakeBase::RemoveAnimationPayload, ;);

	/* Playback just started, and this is its prim's active take in the loaded shot */
	virtual void OnPlaybackStarted() {}

	/* The take was just created in its shot, parented and activated */
	virtual void OnAddedToShot() {}

	/* Whether the user adds sections by hand. False for a take that manages its own */
	virtual bool AllowsManualSections() const { return true; }

private:
	UPROPERTY(VisibleAnywhere, Category="Takes")
	FString TakeUsdPath;

	/** Absolute path to this take's .usda file on disk (in takes/{prim}/ directory). */
	UPROPERTY(EditAnywhere, Category="Takes")
	FString TakeFilePath;

	/**
	 * Slice C2 (doc 112 section 2.4): this take's id in the sequence's scene-data registry. Set only on a take built
	 * from the sidecar; invalid on every other take, and on a sublayered file the registry does not list yet.
	 * Transient in the read half: the save half decides whether it is persisted. Not "TakeId": UTheatreGenAnimTake and
	 * UTheatreRouteTake already declare their own FString TakeId.
	 */
	UPROPERTY(Transient, VisibleAnywhere, Category="Takes")
	FGuid SceneDataTakeId;

public:
	/* Does this take have baked data */
	virtual bool HasBakedData() const { return bIsBaked; }
	
	/* Set the Has Baked Data */
	virtual void SetBaked(bool bNewBakedState) { bIsBaked = bNewBakedState; }
	
	/* Get the current section's id */
	virtual int32 GetCurrentSectionId() { return CurrentSectionId; }
	
	/* Is this a take for a camera? */
	bool GetIsCamera() const { return bIsCamera; }
	
	/* Set the camera take state */
	void SetIsCamera(bool bNewCamera) { bIsCamera = bNewCamera; }
	
	/* Get the parent prim for the take, which corresponds to the USD Prim we seek to override here */
	FString GetParentPrimPath() const { return ParentPrimPath; }
	
	ETheatreTakeType GetTakeType() const { return TakeType; }
	
	void SetParentPrimPath(FString NewParentPrimPath) { ParentPrimPath = NewParentPrimPath; }
	
	void SetTakeType(ETheatreTakeType NewTakeType) { TakeType = NewTakeType; }
	
	void SetParentShot(UTheatreShots* NewParentShot) { ParentShot = NewParentShot; }
	
	TObjectPtr<UTheatreShots> GetParentShot() const { return ParentShot; }
	
	virtual void SetTakeActiveState(bool bNewActive) { bIsTakeActive = bNewActive; }

	/**
	 * The take has been removed from its shot.
	 *
	 * Clears the active flag, because a take that is out of the shot's lists can never be
	 * deactivated by anything afterwards - it would stay flagged live, and whatever keys off
	 * IsTakeActive would keep treating it as such. The deactivation repeats the USD call the
	 * removal already made (each type's RemoveAnimationPayload and its SetTakeActiveState(false)
	 * dispatch the same thing with the same arguments), so this adds no new operation.
	 *
	 * Override to add per-type teardown; call Super.
	 */
	virtual void OnRemovedFromShot() { SetTakeActiveState(false); }

	/**
	 * True for a take Blocking mode owns (the Route take, doc 66 Q16, RULED 2026-10-07): other modes show it
	 * switch-only - no Delete, no edit. Not a UPROPERTY (nothing serialized). Default false: every existing take
	 * type behaves exactly as before.
	 */
	virtual bool IsBlockingOwned() const { return false; }

	/**
	 * True for a take shown from files Theatre must only READ (a DCC anim take found on disk with no uasset entry, doc
	 * 115 section 15.4): UTheatreShots never activates, deactivates or removes it, and the take refuses every edit.
	 * Not a UPROPERTY. Default false: every existing take behaves exactly as before.
	 */
	virtual bool IsReadOnlyTake() const { return false; }

	bool IsTakeActive() const { return bIsTakeActive; }
  
    virtual const FSlateBrush* GetIcon() const PURE_VIRTUAL(UTheatreTakeBase::GetIcon, return nullptr;);
    virtual FSlateColor GetIconColor() const PURE_VIRTUAL(UTheatreTakeBase::GetIconColor, return FSlateColor(););



	void SetTakeName(const FName& NewTakeName) { Name = NewTakeName; }
	
	FName GetTakeName() const { return Name; }
	
	virtual void WriteToUsd(pxr::UsdPrim& Prim) const {}
	
	virtual void SetTakeUsdPath(const FString& NewUsdPath) { TakeUsdPath = NewUsdPath; }

	FString GetTakeUsdPath() const { return TakeUsdPath; }

	/** Path to the take's own .usda wrapper file (in takes/{prim}/ alongside the layout layer). */
	FString GetTakeFilePath() const { return TakeFilePath; }
	void SetTakeFilePath(const FString& NewTakeFilePath) { TakeFilePath = NewTakeFilePath; }

	FGuid GetSceneDataTakeId() const { return SceneDataTakeId; }

	/** Slice C2 save half: the id theatre_py assigned when the scene-data save registered this take. In memory only. */
	void SetSceneDataTakeId(const FGuid& Id) { SceneDataTakeId = Id; }

	/**
	 * ApplySceneDataRecord without the sections: id, name, prim, parent shot, camera list, file, baked and active state.
	 * Slice C2 save half: a waypoint take carried from this machine's uasset keeps its own sections (its waypoint path
	 * lives only there, doc 115 section 17) and takes everything else from the registry. Saves nothing.
	 */
	void ApplySceneDataIdentity(const FTheatreSceneDataTake& Record, UTheatreShots* InParentShot, bool bInIsCamera);

	/**
	 * Fill a freshly created take from a scene-data record (slice C2 read half): name, prim, parent shot, camera list,
	 * file, baked and ACTIVE state, then the type's sections (RestoreSceneDataSections). Sets the stored state directly
	 * - never SetTakeActiveState, which would dispatch a USD activation for what USD already composes. Saves nothing.
	 */
	void ApplySceneDataRecord(const FTheatreSceneDataTake& Record, UTheatreShots* InParentShot, bool bInIsCamera, float FrameRate);

	/** Pass every file path this take stores through Remap and keep the result (used when a shot is duplicated). */
	virtual void RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap)
	{
		TakeUsdPath = Remap(TakeUsdPath);
		TakeFilePath = Remap(TakeFilePath);
	}

	/** Move every frame this take stores by Delta (used when a split shot's second half is created): each section's
	 *  start and end, and the frame keys of a transform section's cached Transforms. */
	virtual void ShiftFrames(int32 Delta);

protected:
	/** Rebuild this type's sections from Record (ApplySceneDataRecord). Default: none. FrameRate gives SectionLength,
	 *  as CommitSection computes it. */
	virtual void RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate) {}

	/** Id, name, frames and SectionLength of one restored section. */
	static void FillSceneDataSection(FTheatreSectionBase& Out, const FTheatreSceneDataSection& In, float FrameRate);

public:
	/** This take's shot was split CutOffset frames after its start. In the first part (bSecondPart false) nothing
	 *  changes by default; in the second part every stored frame moves CutOffset earlier (ShiftFrames). ShotFolder is
	 *  this part's shot folder: files inside it were renumbered, files outside it were left as they are. */
	virtual void OnShotSplit(int32 CutOffset, bool bSecondPart, const FString& ShotFolder)
	{
		if (bSecondPart)
		{
			ShiftFrames(-CutOffset);
		}
	}

};
