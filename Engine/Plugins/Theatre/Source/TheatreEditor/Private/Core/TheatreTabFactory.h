#pragma once
#include "CoreMinimal.h"


struct FTheatreTabFactory
{
	static void RegisterAll();
	static void UnregisterAll();

	static const FName TabId_AssetLibrary;
	static const FName TabId_Timeline;
	static const FName TabId_HelloWorld;
	static const FName TabId_AnotherExample;
	static const FName TabId_AgentChat;
};