// Copyright 2026 Mihira Visual Labs

#include "Actors/TheatreNavMark.h"

#include "Components/ArrowComponent.h"
#include "Components/BillboardComponent.h"
#include "Components/SceneComponent.h"
#include "UObject/ConstructorHelpers.h"

ATheatreNavMark::ATheatreNavMark()
{
	// Nothing about a mark changes per frame. Ticking one is pure cost in an editor world that,
	// per the tick-gating work, is already fussy about which components tick at all.
	PrimaryActorTick.bCanEverTick = false;
	PrimaryActorTick.bStartWithTickEnabled = false;

	// A bare USceneComponent root, deliberately: no collision, no mesh, no bounds worth gathering.
	// The provenance gate in TheatreNavGeometry already excludes this actor from the bake, but a
	// mark that ALSO has nothing to rasterise cannot become an obstacle even if that gate is ever
	// relaxed. Two independent reasons, because the failure this prevents is silent.
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Placed by hand and read by eye, so it must survive a level reload with its transform intact.
	SetActorEnableCollision(false);

#if WITH_EDITORONLY_DATA
	Billboard = CreateDefaultSubobject<UBillboardComponent>(TEXT("Billboard"));
	if (Billboard)
	{
		Billboard->SetupAttachment(RootComponent);
		Billboard->bIsScreenSizeScaled = true;
		Billboard->SetHiddenInGame(true);
	}

	Arrow = CreateDefaultSubobject<UArrowComponent>(TEXT("Arrow"));
	if (Arrow)
	{
		Arrow->SetupAttachment(RootComponent);
		Arrow->ArrowSize = 1.5f;
		Arrow->ArrowColor = FColor(80, 200, 255);
		Arrow->SetHiddenInGame(true);
	}
#endif
}
