#include "TheatreUsdOutliner.h"

#define LOCTEXT_NAMESPACE "FTheatreUsdOutlinerModule"

void FTheatreUsdOutlinerModule::StartupModule()
{
    // Ensure that all the relevant USD modules get loaded
	FModuleManager::Get().LoadModuleChecked<IModuleInterface>("USDClasses");
	FModuleManager::Get().LoadModuleChecked<IModuleInterface>("USDSchemas");
	FModuleManager::Get().LoadModuleChecked<IModuleInterface>("USDStage");
	FModuleManager::Get().LoadModuleChecked<IModuleInterface>("USDUtilities");
}

void FTheatreUsdOutlinerModule::ShutdownModule()
{
    
}

#undef LOCTEXT_NAMESPACE
    
IMPLEMENT_MODULE(FTheatreUsdOutlinerModule, TheatreUsdOutliner)