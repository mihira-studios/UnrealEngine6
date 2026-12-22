// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 19/02/2026


#include "Data/FoleyDataBank.h"

USoundBase* UFoleyDataBank::GetSoundFromFoleyEvent(const FGameplayTag& Event)
{
	if (USoundBase** Ptr = Assets.Find(Event))
	{
		return *Ptr;
	}
	
	return nullptr;
}
