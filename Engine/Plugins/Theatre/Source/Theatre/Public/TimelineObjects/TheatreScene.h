// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "TheatreScene.generated.h"


class UTheatreShots;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnStartFrameChanged, FFrameNumber/*, StartFrame*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnEndFrameChanged, FFrameNumber/*, EndFrame*/);

/**
 * The container for a Theatre Scene. This contains the information on the Shots contained
 * within this scene. 
 */
UCLASS(BlueprintType)
class THEATRE_API UTheatreScene : public UPrimaryDataAsset
{
	GENERATED_BODY()
	
protected:
	UPROPERTY(VisibleAnywhere, Category="Scene")
	FName Name;
	
	UPROPERTY(EditDefaultsOnly, Category="Shots")
	TArray<TObjectPtr<UTheatreShots>> Shots;
	
	UPROPERTY(EditAnywhere, Category="Scene")
	FString UsdStagePath;
	
	UPROPERTY(EditAnywhere, Category="Scene")
	FFrameNumber StartFrame = 0;
	
	UPROPERTY(EditAnywhere, Category="Scene")
	FFrameNumber EndFrame = 120;

	/** Slice C2 save half (doc 112 section 3.4): the scene-data sidecar revision this scene uasset was last refreshed
	 *  from by a format-3 save; empty = written by an older Theatre (compared with USD on the next format-3 load). */
	UPROPERTY(VisibleAnywhere, Category="Scene")
	FString SourceSceneDataRevision;

public:
	const FString& GetSourceSceneDataRevision() const { return SourceSceneDataRevision; }
	void SetSourceSceneDataRevision(const FString& Revision) { SourceSceneDataRevision = Revision; }

	void AddShot(const FName& ShotName, float Duration);
	
	void AddShot(TObjectPtr<UTheatreShots> NewShot);
	
	bool DoesShotExist(const FName& ShotName);
	
	const TArray<TObjectPtr<UTheatreShots>>& GetShots() const { return Shots; }
	
	/** Shot names in playback order (Shots order), skipping null entries. */
	TArray<FString> GetShotNames() const;

	/**
	 * Replace Shots in memory without Modify(): no undo record and the package is not marked dirty, so nothing saves it
	 * behind the scene draft that owns the change (UTheatreTimeline). Applying the draft saves it.
	 */
	void ReplaceShots(const TArray<TObjectPtr<UTheatreShots>>& NewShots);
	
	const FName& GetSceneName() const { return Name; }
	
	void SetSceneName(const FName& NewSceneName) { Name = NewSceneName; }
	
	void SetStartFrame(FFrameNumber NewStartFrame) { StartFrame = NewStartFrame; }
	
	void SetEndFrame(FFrameNumber NewEndFrame) { EndFrame = NewEndFrame; }
	
	FFrameNumber GetStartFrame() const { return StartFrame; }
	
	FFrameNumber GetEndFrame() const { return EndFrame; }
	
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	
public:
	FOnStartFrameChanged OnStartFrameChanged;
	FOnEndFrameChanged OnEndFrameChanged;
};
