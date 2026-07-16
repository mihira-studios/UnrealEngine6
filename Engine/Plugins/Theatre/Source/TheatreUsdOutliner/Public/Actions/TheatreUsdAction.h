// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

/**
 * 
 */
class THEATREUSDOUTLINER_API FTheatreUsdAction
{
public:
	virtual ~FTheatreUsdAction() = default;

	// Return true on success
	virtual bool Execute() = 0;
};
