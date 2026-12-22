// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "TheatreTimeline/Public/Widgets/STakeRow.h"
#include "UsdWrappers/SdfLayer.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreSceneDataTypes.h"

#include "TheatreShots.generated.h"

class ACineCameraActor;

class ACameraActor;

class UTheatreGenAnimTake;

class UTheatreRouteTake;

DECLARE_MULTICAST_DELEGATE_OneParam(FPrimDelegate, FName /*Prim*/)
/**
 * The container for a Theatre Shot. This contains the information on the takes
 * and how they are mapped to the USD prims. USD prims generally spawn actors, which
 * we can't *directly* use within our timeline. To have actors which can be used in
 * the Theatre timeline, we have ATheatreActor. So ideally, everytime we load a shot,
 * we would have to look up all the USD prims we seek to modify in our shot, spawn a
 * ATheatreActor for each of them, and then wire in the saved take info into them.
 * Caveat: This won't hold the same for an animated asset, as we are just layering
 * the animation on top of the current USD and that would be the end of it.
 */
UCLASS(BlueprintType)
class THEATRE_API UTheatreShots : public UPrimaryDataAsset
{
	GENERATED_BODY()
	
public:
	/* Name of the shot */
	UPROPERTY(EditAnywhere, Category="Shot")
	FName ShotName;
	
	/* Master Usd Stage this shot is associated to. */
	UPROPERTY(EditAnywhere, Category="Shot")
	FString UsdStagePath;
		
	/* Store of actor takes */
	UPROPERTY(EditAnywhere, Instanced, Category="Shot")
	TArray<TObjectPtr<class UTheatreTakeBase>> ActorTakes;
	
	/* Store of camera takes */
	UPROPERTY(EditAnywhere, Instanced, Category="Shot")
	TArray<TObjectPtr<UTheatreTakeBase>> CameraTakes;

	/**
	 * The doc 53 Phase C GenAnimTake projection holder (doc 54 Option C / orchestrator decision OD7).
	 * GUID-keyed (each UTheatreGenAnimTake's own take_id) so a UObject's identity survives a refresh --
	 * a future Phase F card can hold a TWeakObjectPtr to one across a RefreshProjection call, the same
	 * pattern UTheatreWaypointEditorSubsystem::ActiveTake already uses.
	 *
	 * TRANSIENT AND NEVER SERIALIZED, DELIBERATELY (D2: USD is the source of truth; this is a
	 * projection, rebuilt wholesale from USD every time TheatreGenAnim::RefreshProjection runs). Cleared
	 * on PostLoad/PostDuplicate (a naive duplicate would otherwise SHARE the objects with the original)
	 * and on shot exit (TheatreGenAnim::OnShotUnloaded). GenAnimTake objects here are NEVER added to
	 * ActorTakes/CameraTakes above -- doing so would serialise bake state into this shot's .uasset via
	 * SaveShot, which D2/D16(14) forbid. Managed entirely by the TheatreGenAnim:: free functions in
	 * TheatreGenAnimTake.h/.cpp; UTheatreShots itself never mutates this map directly.
	 *
	 * NonTransactional as well as Transient: the undo transactor records Transient properties anyway, so
	 * undoing any unrelated shot->Modify() (AddActor, other take types) would roll this projection back to
	 * a stale snapshot - takes vanishing or deleted ones resurrecting. GenAnim undo lives in TheatreGenAnimEdit.
	 */
	UPROPERTY(Transient, NonTransactional)
	TMap<FGuid, TObjectPtr<UTheatreGenAnimTake>> GenAnimTakes;

	/** Broadcast once per TheatreGenAnim::RefreshProjection call, after GenAnimTakes has settled. For
	 *  the future Phase F card; no subscriber exists yet. */
	FSimpleMulticastDelegate OnGenAnimTakesChanged;

	/**
	 * doc 75 C1: the Route take projection holder, alongside GenAnimTakes and under exactly the same rules
	 * (Transient + NonTransactional, GUID-keyed by each take's takeId, cleared on PostLoad / PostDuplicate / shot
	 * exit, NEVER added to ActorTakes / CameraTakes). Managed only by the TheatreRoute:: free functions in
	 * TheatreRouteTake.h/.cpp (rebuilt from querylib.get_shot_direction).
	 */
	UPROPERTY(Transient, NonTransactional)
	TMap<FGuid, TObjectPtr<UTheatreRouteTake>> RouteTakes;

	/** Broadcast once per TheatreRoute::RefreshProjection call that succeeded, after RouteTakes has settled. */
	FSimpleMulticastDelegate OnRouteTakesChanged;

	UPROPERTY(EditAnywhere, Category="Shot")
	FFrameNumber StartFrame = 0;
	
	/* Start frame for this shot */
	UPROPERTY(EditAnywhere, Category="Shot")
	FFrameNumber ShotStartFrame = 1001;
	
	/* Duration of this shot in seconds */
	UPROPERTY(EditAnywhere, Category="Shot")
	float ShotDuration = 5.f;
	
	/* List of Prims associated to this shot */
	UPROPERTY(VisibleAnywhere, Category = "Shot|Stage")
	TArray<FString> ShotPrims;
	
	/* Prim path of Active Camera for the shot */
	UPROPERTY(VisibleAnywhere, Category = "Shot|Stage")
	FString ActiveCamera;
	
	/**
	 * Slice C2 read half (doc 112 section 2.4): take files under this shot's takes/ folder that are neither registered,
	 * dismissed nor sublayered - "Found on disk", never added automatically. Filled only for a shot built from the
	 * sequence's scene-data sidecar (TheatreSceneDataLoad); in memory only, never saved.
	 */
	TArray<FTheatreFoundTakeFile> FoundOnDiskTakes;

	/**
	 * Slice C2 save half (doc 112 section 3.4): the scene-data sidecar revision ("theatre:sceneDataRevision") this shot
	 * uasset was last refreshed from by a format-3 save. Empty = never refreshed from USD, i.e. written by an older
	 * Theatre (an older build drops this unknown property when it re-saves the package): the next format-3 load compares
	 * it with USD and offers the explicit import. Set only by TheatreSceneData's uasset refresh.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Shot|SceneData")
	FString SourceSceneDataRevision;

	/**
	 * Slice C2 save half: the take ids (sidecar text form) this shot's scene data held when the editor last read or wrote
	 * it. The save sends them so theatre_py can tell a take deleted here (in the base, not sent) from one registered by
	 * someone else since (not in the base: kept). In memory only, never saved.
	 */
	TArray<FString> SceneDataBaseTakeIds;

	/**
	 * Slice C2 save half (doc 112 section 2.4, "Found on disk"): register FoundOnDiskTakes[Index] as a take of this shot
	 * (its type, prim and file; named after its version folder; one section spanning the shot), activate it, and save
	 * (the scene-data save). Only on a shot built from scene data that can be saved. Returns the new take, or null
	 * (logged) when it cannot be added.
	 */
	UTheatreTakeBase* AddFoundOnDiskTake(int32 Index);

	FPrimDelegate OnPrimAdded;
	FPrimDelegate OnPrimRemoved;
	FSimpleMulticastDelegate OnTakesMapUpdated;
	
public:
	/* Return all takes associated with the given prim */
	TArray<TObjectPtr<UTheatreTakeBase>> GetTakesForPrim(const FString& Prim) const;
	
	/* Return all takes associated with the given camera */
	TArray<TObjectPtr<UTheatreTakeBase>> GetTakesForCamera(const FString& CameraPrim) const;
	
	const TArray<TObjectPtr<UTheatreTakeBase>>* FindTakesForPrim(const FString& Prim) const;
	const TArray<TObjectPtr<UTheatreTakeBase>>* FindTakesForCamera(const FString& CameraPrim) const;

	/** doc 75 C1: the projected Route takes whose theatre:route:primPath is Prim, sorted by display name then take
	 *  path (stable). Never part of FindTakesForPrim / the takes maps (see RouteTakes). */
	TArray<UTheatreRouteTake*> GetRouteTakesForPrim(const FString& Prim) const;

	//~ UObject
	/** GenAnimTakes is Transient and should already come back empty from a normal disk load, but a
	 *  defensive clear here costs nothing and documents the OD7 invariant explicitly at the one place
	 *  that would matter if that ever stopped being true. */
	virtual void PostLoad() override;

	/** A naive duplicate of this data asset would otherwise SHARE the projected GenAnimTake UObjects
	 *  with the original (Transient does not by itself stop UObject duplication from copying a
	 *  pointer/map verbatim) -- cleared here so a duplicated shot starts with an empty projection and
	 *  rebuilds it on its own next load/reconcile, per OD7. */
	virtual void PostDuplicate(bool bDuplicateForPIE) override;

	/** Pass every file path stored by this shot's takes through Remap (used when a shot is duplicated). */
	void RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap);

	/** This shot is the first part (bSecondPart false) or second part of a split CutOffset frames after its start,
	 *  with its files in ShotFolder: pass it on to every take (UTheatreTakeBase::OnShotSplit). */
	void ApplySplitToTakes(int32 CutOffset, bool bSecondPart, const FString& ShotFolder);

	/** The file every animation take of this shot attaches (UTheatreAnimTake), active or not. */
	TArray<FString> GetAnimationTakeFiles() const;
	//~ End UObject

	/* What happens when this shot is opened/loaded in the Theatre Timeline */
	virtual void OnShotLoad();

	/* What happens when the shot is unloaded */
	virtual void OnShotUnload();
	
	/* Add a prim path to the shot */
	virtual void AddPrimToShot(const FString& PrimPath);

	/** Batch-insert an initial set of prim paths. Fires OnPrimAdded per prim and rebuilds the takes map once at the end. */
	void PopulateInitialPrims(const TArray<FString>& PrimPaths);
	
	/* Fetch the given prim's location and rotation */
	virtual void GetPrimTransforms(const FString& PrimPath, FVector& OutLocation, FRotator& OutRotation);
	
	/* Create, register and activate a new (empty) take for PrimPath. Returns the new take. */
	UTheatreTakeBase* AddTakeForPrim(const FString& PrimPath, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera);
	void RemoveTake(UTheatreTakeBase* Take);

	/**
	 * Save this shot. THE one save (slice C2, doc 112 section 3.3): a shot built from the sequence's scene-data sidecar
	 * is written to USD first (TheatreSceneData::SaveShot: stagelib.save_shot_data), then its uasset is refreshed with
	 * the sidecar revision; every other shot saves its uasset package as before (refused on a read-only sequence, and
	 * on a format-3 sequence whose timeline was still loaded from the uasset).
	 */
	void SaveShot();
	
	void ActivateTakeForPrim(UTheatreTakeBase* Take, const FString& Prim);
	
	void SetActiveCameraActor(const FString& CameraPrim);

	/**
	 * Keep only cameras that exist (Theatre.RepairShotCameras): drops the ShotPrims entries under CamerasScope that are
	 * not in RealCameras, with their camera takes; adds the RealCameras the shot does not list; and points ActiveCamera
	 * at PreferredCamera (or the first real camera) when it names none of them. Saves the shot when anything changed.
	 * @return Whether the shot changed.
	 */
	bool RepairCameras(const FString& CamerasScope, const TArray<FString>& RealCameras, const FString& PreferredCamera);
	const FString& GetActiveCamera() const;
	ACameraActor* GetActiveCameraActor() const;

	/** Per explicit user request: on shot load, every camera with NO TAKE AT ALL for this shot
	 *  (FindTakesForCamera empty/null) gets Focus Method defaulted to Manual and Focus Distance to a
	 *  sane in-focus value (250m). Gated on Theatre's own take bookkeeping, not on USD's focusDistance
	 *  attribute being unauthored (an earlier version checked HasAuthoredValue() instead, and was
	 *  unreliable: deleting a Controller/VCam take only DEACTIVATES its USD sublayer -- RemoveTake ->
	 *  RemoveAnimationPayload -> UTheatreStatics::DeactivateTake -- it does not evict it, so a deleted
	 *  take's baked focusDistance data could remain composed/authored even with zero takes left,
	 *  leaving the camera stuck blurry with no way for HasAuthoredValue() to ever see "no data" again).
	 *  Focus Method itself has no USD-native persistence at all (Tracking/Manual is a
	 *  UCineCameraComponent-only concept, no matching USD Camera schema attribute), so it's defaulted
	 *  alongside Focus Distance under the same "no take" condition rather than checked independently.
	 *  Public and called explicitly from UTheatreTimeline::LoadShot, AFTER SyncMissingPrimsToShot/
	 *  EnsureBoundToStage -- NOT from inside OnShotLoad itself, which runs too early in the load
	 *  sequence (before this shot's camera actors are guaranteed to exist post-resync) and caused
	 *  instability when this lived there previously. */
	void FixUpDegenerateCameraFocusDistances();

	/** Every anim take (character, prop and camera: UTheatreAnimTake in ActorTakes and CameraTakes) saved with no length
	 *  (AnimationDuration 0: AddSection never set it before 2026-11-13) gets it from its file
	 *  (UTheatreAnimTake::FillMissingLengthFromFile), in memory, without marking this shot dirty. Called from
	 *  UTheatreTimeline::LoadShot once the stage is bound (the lay layer gives the shot's frame rate). Game thread. */
	void FillMissingAnimTakeLengths();
	
	/*UFUNCTION()
	void OnTimeChanged(FFrameNumber PrevFrame, FFrameNumber NewFrame);*/

protected:
	/**
	 * A reference to the USD stage actor for this shot. Has to be transient; 
	 * since we always open a usd stage and not a ulevel, we can never be sure if 
	 * the same UsdStageActor will always exist between two sessions of opening the 
	 * same shot usd stage.
	 */
	UPROPERTY(Transient, VisibleAnywhere, Category = "Shot|Stage")
	TObjectPtr<class AUsdStageActor> UsdStageActor;
	
	/**
	 * Array of all actors linked to this shot. Transient, will have to be rebuilt
	 * when we reload a shot
	 */
	UPROPERTY(Transient, VisibleAnywhere, Category = "Shot|Stage")
	TArray<TObjectPtr<class ATheatreActor>> ShotActors;
	
	/* End frame is already set based on the length of the shot, and the start frame */
	UPROPERTY(VisibleAnywhere, Category = "Shot")
	FFrameNumber EndFrame;
	
	/* The USD ShotLayer which stores the data/overrides for this specific shot */
	UE::FSdfLayer ShotLayer;
	
private:
	/* Build the cache-maps of the actors and cameras with the takes they are associated with */
	void BuildTakesMap();
		
	/* Called on shot load. Will ideally load or create the requisite USD layers. */
	void LoadOrCreateShotLayer();
	
	/* Set this shot's layer as the edit layer */
	void SetAsEditLayer();
	
	void CloseLayer();
	
	void SaveLayer();
	
public:
	/* Set the UsdStageActor */
	void SetUsdStageActor();
	
	/* Get the UsdStageActor */
	TObjectPtr<AUsdStageActor> GetUsdStageActor() const { return UsdStageActor; }
	
	/* Get the active take for the given prim */
	TObjectPtr<UTheatreTakeBase> GetActiveTakeForPrim(const FString& PrimPath) const;
	
	/* Is this take active? */
	bool IsTakeActive(const FString& PrimPath, const FName& TakeName) const;
	
	/**
	 * Frames this shot plays: ShotStartFrame .. ShotStartFrame + ShotDuration x frame rate, both ends included - the
	 * range its USD shot root, its clip and the scene playlist use. Every length, end frame and scene layout reads this.
	 */
	int32 GetFrameCount() const;

	/** Store a length of Count frames played and update the end frame. Does not save. */
	void SetFrameCount(int32 Count);

	/* Set the end frame for the shot: the last frame it plays (see GetFrameCount) */
	void SetEndFrame();
	
	/* Get the End Frame of the shot. */
	FFrameNumber GetEndFrame() const { return EndFrame; }
	
	/* Add a TheatreActor to this shot */
	void AddTheatreActor(ATheatreActor* Actor);
	
	UFUNCTION(BlueprintCallable, Category="TheatreShots|Data")
	ACineCameraActor* GetActiveCameraActor(const FString& PrimPath);
	
	/* Fetch all the Actors related to this shot */
	TArray<TObjectPtr<ATheatreActor>> GetShotActors() const { return ShotActors; }
	
	FString GetShotLayoutLayerPath() const;
	
private:
	
	/* Fast lookup maps for UI */
	TMap<FString, TArray<TObjectPtr<UTheatreTakeBase>>> ActorTakesMap;
	TMap<FString, TArray<TObjectPtr<UTheatreTakeBase>>> CameraTakesMap;
	
};
