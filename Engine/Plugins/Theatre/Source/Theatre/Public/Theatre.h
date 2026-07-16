// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

class FTheatreModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Enable console c++ calls for python commands to be executed from the console for testing */
	void HandleTheatreExecutePythonCmd(const TArray<FString>& Args);

	/** Import all python modules found at Theatre/Content/Python into the unreal python environment */
	void ImportTheatrePythonModules();
	
	TSharedPtr<class FAutoConsoleCommand> TheatreExecutePythonConsoleCmd;
};
