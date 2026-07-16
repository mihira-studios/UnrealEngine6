// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 12/01/2026

#pragma once

#include "MoverComponent.h"
#include "TheatreMoverComponent.generated.h"

/*
 *Mover component for the ATheatreActor
 *Mostly handles initialising the Mover component during Editor time and sets up default movement modes
 */
UCLASS()
class UTheatreMoverComponent : public UMoverComponent
{

	GENERATED_BODY()
	
public:

	UTheatreMoverComponent();

	virtual void InitializeComponent() override;
	
};
