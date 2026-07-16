// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 19/02/2026


#include "Statics/TheatreAudioStatics.h"

#include "TheatreStageSettings.h"
#include "USDClassesModule.h"
#include "Data/FoleyDataBank.h"
#include "Kismet/GameplayStatics.h"

UE_DEFINE_GAMEPLAY_TAG(TAG_FOLEY_Jump, "Foley.Event.Jump")
UE_DEFINE_GAMEPLAY_TAG(TAG_FOLEY_Land, "Foley.Event.Land")

void UTheatreAudioStatics::PlayFoleyEvent(const FGameplayTag& Event, const FFoleyEventParams& Params)
{
	if (UFoleyDataBank* Bank = UTheatreStageSettings::Get().DefaultFoleyDataBank.LoadSynchronous())
	{
		if (USoundBase* Sound = Bank->GetSoundFromFoleyEvent(Event))
		{
			if (Params.EventOwner)
			{
				UGameplayStatics::SpawnSoundAttached(Sound, Params.EventOwner->GetRootComponent(), NAME_None, FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false, Params.Volume, Params.Pitch);
			}
			/*else
			{
				UGameplayStatics::SpawnSound2D(IUsdClassesModule::GetCurrentWorld(), Sound, Params.Volume, Params.Pitch);
			}*/
		}
	}
}
