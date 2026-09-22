// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "TheatreTimeline/Public/Widgets/STakeRow.h"
#include "UsdWrappers/SdfLayer.h"
#include "Systems/TheatreTimeline.h"

#include "TheatreShots.generated.h"

class ACineCameraActor;

class ACameraActor;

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
	
	void AddTakeForPrim(const FString& PrimPath, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera);
	void RemoveTake(UTheatreTakeBase* Take);
	
	void SaveShot();
	
	void ActivateTakeForPrim(UTheatreTakeBase* Take, const FString& Prim);
	
	void SetActiveCameraActor(const FString& CameraPrim);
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
	
	/* Set the end frame for the shot, based on the start frame, duration and the frame rate (currently 24 fps) */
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
