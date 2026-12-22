// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdCommands.h"

#define LOCTEXT_NAMESPACE "TheatreUsdCommands"


void FTheatreUsdCommands::RegisterCommands()
{
	UI_COMMAND(OpenUsdStage, "Open USD Stage", "Load a test USD stage into the scene.", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE