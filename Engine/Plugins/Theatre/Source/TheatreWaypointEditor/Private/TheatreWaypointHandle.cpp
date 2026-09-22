// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreWaypointHandle.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	/** Handle radius in UE cm. The engine sphere is 50 cm radius at unit scale. */
	constexpr float HandleRadiusCm = 15.f;
	constexpr float EngineSphereRadiusCm = 50.f;
}

ATheatreWaypointHandle::ATheatreWaypointHandle()
{
	PrimaryActorTick.bCanEverTick = false;

	RootComponent = CreateDefaultSubobject<USceneComponent>("RootComponent");

	// A mesh rather than a visualizer or a bare collision shape: it has to both RENDER and produce a
	// hit proxy in the standalone shell, whose viewport client draws neither visualizers nor
	// component shapes.
	Marker = CreateDefaultSubobject<UStaticMeshComponent>("Marker");
	Marker->SetupAttachment(RootComponent);
	Marker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Marker->SetCollisionResponseToAllChannels(ECollisionResponse::ECR_Ignore);
	Marker->SetCastShadow(false);
	Marker->bHiddenInGame = true;
	Marker->SetRelativeScale3D(FVector(HandleRadiusCm / EngineSphereRadiusCm));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		Marker->SetStaticMesh(SphereMesh.Object);
	}
}

void ATheatreWaypointHandle::InitialiseHandle(UTheatreWaypointTake* InTake, int32 InSectionIndex, int32 InWaypointIndex)
{
	OwningTake = InTake;
	SectionIndex = InSectionIndex;
	WaypointIndex = InWaypointIndex;
}

void ATheatreWaypointHandle::CommitLocation(bool bFinished)
{
	UTheatreWaypointTake* Take = OwningTake.Get();
	if (!Take || SectionIndex == INDEX_NONE || WaypointIndex == INDEX_NONE)
	{
		return;
	}

	// Runs on every mouse-move of a drag, so this must stay off the save path; SetWaypointLocation
	// only rebuilds the curve. The shot is written once the drag settles.
	Take->SetWaypointLocation(SectionIndex, WaypointIndex, GetActorLocation());

	if (bFinished)
	{
		Take->SaveWaypoints();
	}
}

#if WITH_EDITOR
void ATheatreWaypointHandle::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	CommitLocation(bFinished);
}
#endif
