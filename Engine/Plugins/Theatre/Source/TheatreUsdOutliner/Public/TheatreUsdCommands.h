// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

/**
 * 
 */
class FTheatreUsdCommands : public TCommands<FTheatreUsdCommands>
{
public:
	FTheatreUsdCommands()
		: TCommands<FTheatreUsdCommands>(
			TEXT("TheatreUsdCommands"),
			NSLOCTEXT("TheatreUsdCommands", "TheatreUsdCommands", "TheatreUsdCommands"),
			NAME_None,
			FAppStyle::GetAppStyleSetName())
	{}

	virtual void RegisterCommands() override;

	TSharedPtr<FUICommandInfo> OpenUsdStage;
};
