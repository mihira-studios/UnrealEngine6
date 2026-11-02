// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGround.h"

#include "Actors/TheatreActor.h"
#include "Actors/TheatreCharacterProxy.h"
#include "Actors/TheatreNavMark.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "USDStageActor.h"

bool TheatreGround::IsStageGround(const FHitResult& Hit)
{
	const AActor* HitActor = Hit.GetActor();
	if (!HitActor)
	{
		return false;
	}

	// (b) characters and stand-ins. APawn covers the BP_TheatreCharacter proxy family (ATheatreCharacterProxy : APawn);
	// the explicit checks keep the intent readable and survive a base-class change.
	if (HitActor->IsA<ATheatreActor>() || HitActor->IsA<ATheatreCharacterProxy>() || HitActor->IsA<APawn>())
	{
		return false;
	}

	// (c) editor helpers.
	if (HitActor->IsEditorOnly() || HitActor->IsA<ATheatreNavMark>())
	{
		return false;
	}

	// (a) attachment chain reaches the USD stage actor. Depth-capped against a malformed cycle.
	const AActor* Cursor = HitActor;
	for (int32 Depth = 0; Cursor && Depth < 64; ++Depth)
	{
		if (Cursor->IsA<AUsdStageActor>())
		{
			return true;
		}
		Cursor = Cursor->GetAttachParentActor();
	}
	return false;
}

bool TheatreGround::TraceStageGround(UWorld* World, FHitResult& OutHit, const FVector& Start, const FVector& End,
	const FCollisionObjectQueryParams& ObjectParams, const FCollisionQueryParams& QueryParams)
{
	if (!World)
	{
		return false;
	}

	TArray<FHitResult> Hits;
	World->LineTraceMultiByObjectType(Hits, Start, End, ObjectParams, QueryParams);
	for (const FHitResult& Candidate : Hits)
	{
		if (Candidate.bBlockingHit && IsStageGround(Candidate))
		{
			OutHit = Candidate;
			return true;
		}
	}
	return false;
}
