// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * One contiguous below-threshold run between two characters' active takes (doc 55 PF11).
 *
 * Lives in Public/ (not Private/TheatreGenAnimProximity.h, where W-UI first put it) because
 * UTheatreGenAnimEditorSubsystem's public header holds a TArray of it BY VALUE and returns it by
 * const-ref: TArray's destructor/DestructItems need the complete type in every translation unit that
 * includes the subsystem header (F2 integration fix for the lead's first-build C2027/C2672 errors).
 */
struct FTheatreGenAnimProximityWarning
{
	FString SlotA;
	FString SlotB;
	/** The run's MINIMUM horizontal (2D) centre distance, in UE cm. */
	float ClosestDistanceCm = 0.f;
	int32 Frame = 0;
	double TimeSeconds = 0.0;
	FVector LocationA = FVector::ZeroVector;
	FVector LocationB = FVector::ZeroVector;
	/** Fully formatted per PF11, e.g.
	 *  "hero1_1 and hero2_1: centres 52.3 cm apart at 2.40 s (frame 1058) - capsules overlap by 15.7 cm (warn below 68 cm)" */
	FString Message;
};
