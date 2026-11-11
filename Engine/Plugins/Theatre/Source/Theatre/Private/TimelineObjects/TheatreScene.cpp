// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreScene.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Editor.h"


void UTheatreScene::AddShot(const FName& ShotName, float Duration)
{
	if (DoesShotExist(ShotName))
	{
		UE_LOG(LogTemp, Warning, TEXT("Shot %s already exists"), *ShotName.ToString());
		return;
	}
	
	if (UsdStagePath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("No UsdStagePath specified"));
		return;
	}
	
	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (Timeline)
	{
		if (UTheatreShots* NewShot = Timeline->DraftAddShot(ShotName, Duration))
		{
			NewShot->UsdStagePath = UsdStagePath;
		}
	}
}

void UTheatreScene::AddShot(TObjectPtr<UTheatreShots> NewShot)
{
	if (DoesShotExist(NewShot->ShotName))
	{
		UE_LOG(LogTemp, Warning, TEXT("Shot %s already exists"), *NewShot->ShotName.ToString());
		return;
	}
	
	Shots.Add(NewShot);
}

TArray<FString> UTheatreScene::GetShotNames() const
{
	TArray<FString> Names;
	Names.Reserve(Shots.Num());
	for (const UTheatreShots* Shot : Shots)
	{
		if (Shot)
		{
			Names.Add(Shot->ShotName.ToString());
		}
	}
	return Names;
}

void UTheatreScene::ReplaceShots(const TArray<TObjectPtr<UTheatreShots>>& NewShots)
{
	Shots = NewShots;
}

bool UTheatreScene::DoesShotExist(const FName& ShotName)
{
	for (UTheatreShots* Shot : Shots)
	{
		if (ShotName == Shot->ShotName)
		{
			UE_LOG(LogTemp, Warning, TEXT("Shot already exists"));
			return true;
		}
	}
	
	return false;
}

void UTheatreScene::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	const FName PropChanged = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	
	if (PropChanged == GET_MEMBER_NAME_CHECKED(UTheatreScene, StartFrame))
	{
		OnStartFrameChanged.Broadcast(StartFrame);
	}
	else if (PropChanged == GET_MEMBER_NAME_CHECKED(UTheatreScene, EndFrame))
	{
		OnEndFrameChanged.Broadcast(EndFrame);
	}
}
