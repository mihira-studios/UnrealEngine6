// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Actions/TheatreUsdAction.h"

/**
 * 
 */
class THEATREEDITOR_API FTheatreAddPrimToTimeline : public  FTheatreUsdAction
{
public:
	FTheatreAddPrimToTimeline() {}
	
	virtual bool Execute() override;
};
