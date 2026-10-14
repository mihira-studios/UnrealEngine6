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
	
public:
	void AddShot(const FName& ShotName, float Duration);
	
	void AddShot(TObjectPtr<UTheatreShots> NewShot);
	
	bool DoesShotExist(const FName& ShotName);
	
	const TArray<TObjectPtr<UTheatreShots>>& GetShots() const { return Shots; }
	
	/** Shot names in playback order (Shots order), skipping null entries. */
	TArray<FString> GetShotNames() const;

	/**
	 * Take Shot out of Shots and insert it at NewIndex, counted in the list without it (so the shot ends up at
	 * Shots[NewIndex]). In memory only; the caller saves. False if Shot isn't in Shots or NewIndex is out of range.
	 */
	bool MoveShot(UTheatreShots* Shot, int32 NewIndex);

	/** Remove Shot from Shots. In memory only; the caller saves. Returns the index it had, or INDEX_NONE. */
	int32 RemoveShot(UTheatreShots* Shot);

	/** Insert Shot into Shots at Index (clamped to the list). In memory only; the caller saves. */
	void InsertShot(UTheatreShots* Shot, int32 Index);
	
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
