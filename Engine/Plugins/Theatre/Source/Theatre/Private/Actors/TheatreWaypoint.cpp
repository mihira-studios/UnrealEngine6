// Fill out your copyright notice in the Description page of Project Settings.


#include "Actors/TheatreWaypoint.h"


// Sets default values
ATheatreWaypoint::ATheatreWaypoint()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	
	RootComponent = CreateDefaultSubobject<USceneComponent>("RootComponent");
}

// Called when the game starts or when spawned
void ATheatreWaypoint::BeginPlay()
{
	Super::BeginPlay();
	
}

// Called every frame
void ATheatreWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

