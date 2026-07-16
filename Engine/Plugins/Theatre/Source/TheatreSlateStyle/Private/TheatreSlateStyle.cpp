#include "TheatreSlateStyle.h"

#include "FTheatreAppStyle.h"

#define LOCTEXT_NAMESPACE "FTheatreSlateStyleModule"

void FTheatreSlateStyleModule::StartupModule()
{
    FTheatreAppStyle::Initialize();
}

void FTheatreSlateStyleModule::ShutdownModule()
{
    FTheatreAppStyle::Shutdown();
}

#undef LOCTEXT_NAMESPACE
    
IMPLEMENT_MODULE(FTheatreSlateStyleModule, TheatreSlateStyle)