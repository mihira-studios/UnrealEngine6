// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreWaypointHandle.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TheatreWaypointLog.h"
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
	// NoCollision: object-type traces ignore channel responses (see TheatreGenAnimMarkHandle). Selection
	// uses hit proxies, not collision.
	Marker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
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

void ATheatreWaypointHandle::ShowDirection(const FRotator& Rotation)
{
	ShownRotation = Rotation;
	SetActorRotation(Rotation);
}

void ATheatreWaypointHandle::CommitTransform(bool bFinished)
{
	UTheatreWaypointTake* Take = OwningTake.Get();
	if (!Take || SectionIndex == INDEX_NONE || WaypointIndex == INDEX_NONE)
	{
		return;
	}

	// The take refuses the edit while inactive; put the handle back so it keeps showing the waypoint.
	if (!Take->IsEditable())
	{
		const TArray<FTheatreWaypoint>* Waypoints = Take->GetWaypoints(SectionIndex);
		if (Waypoints && Waypoints->IsValidIndex(WaypointIndex)
			&& !GetActorLocation().Equals((*Waypoints)[WaypointIndex].Location))
		{
			SetActorLocation((*Waypoints)[WaypointIndex].Location);
		}
		if (!GetActorRotation().Equals(ShownRotation))
		{
			SetActorRotation(ShownRotation);
		}
		return;
	}

	// Read both before committing either: a location commit rebuilds the path, and the subsystem
	// then turns every handle to the new direction, which would hide a turn made in the same drag.
	const FVector Location = GetActorLocation();
	const FRotator Rotation = GetActorRotation();
	const bool bTurned = !Rotation.Equals(ShownRotation, 0.1f);

	Take->SetWaypointLocation(SectionIndex, WaypointIndex, Location);

	if (bTurned)
	{
		ShownRotation = Rotation;
		Take->SetWaypointDirection(SectionIndex, WaypointIndex, Rotation);
	}

	if (bFinished)
	{
		UE_LOG(LogTheatreWaypoint, Verbose, TEXT("[%s] Waypoint %d dragged to %s"),
			*Take->GetParentPrimPath(), WaypointIndex, *GetActorLocation().ToCompactString());

		// Dirty only. Writing the package here put a save dialog and a stall on every single
		// waypoint nudge; the subsystem flushes once when editing ends.
		Take->MarkWaypointsDirty();
	}
}

#if WITH_EDITOR
void ATheatreWaypointHandle::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	CommitTransform(bFinished);
}
#endif
