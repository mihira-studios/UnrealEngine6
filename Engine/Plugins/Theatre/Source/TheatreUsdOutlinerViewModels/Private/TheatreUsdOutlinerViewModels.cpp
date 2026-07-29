#include "TheatreUsdOutlinerViewModels.h"

#include "TheatreUsdStageSync.h"
#include "TheatreUsdStageVm.h"

#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FTheatreUsdOutlinerViewModelsModule"

void FTheatreUsdOutlinerViewModelsModule::StartupModule()
{
    // Create the store singleton eagerly so the sync layer observes stage-actor lifecycle
    // (AUsdStageActor::OnActorLoaded) and registers its pre-tick drain from module load
    // (migration step 2, ADR-06 §A). GetStageVm() stays lazy-safe for callers regardless.
    GetStageVm();
}

void FTheatreUsdOutlinerViewModelsModule::ShutdownModule()
{
    // Tear the sync down ON THE GAME THREAD before dropping our reference (ADR-06 §A):
    // Reset() here is not guaranteed to run the destructor — a TBB notice-callback's
    // TSharedPtr pin can be the LAST reference, in which case destruction happens on the
    // TBB worker and must not do game-thread-only work. Teardown unhooks OnActorLoaded,
    // the Slate pre-tick drain, the stage-actor delegates, and the USD listener now, while
    // we are provably on the game thread.
    if (StageVm.IsValid())
    {
        FTheatreUsdStageSync::Teardown(StageVm.ToSharedRef());
    }
    StageVm.Reset();
}

FTheatreUsdOutlinerViewModelsModule& FTheatreUsdOutlinerViewModelsModule::Get()
{
    return FModuleManager::LoadModuleChecked<FTheatreUsdOutlinerViewModelsModule>("TheatreUsdOutlinerViewModels");
}

TSharedRef<FTheatreUsdStageVm> FTheatreUsdOutlinerViewModelsModule::GetStageVm()
{
    check(IsInGameThread());

    if (!StageVm.IsValid())
    {
        StageVm = MakeShared<FTheatreUsdStageVm>();
        FTheatreUsdStageSync::Install(StageVm.ToSharedRef());
    }
    return StageVm.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FTheatreUsdOutlinerViewModelsModule, TheatreUsdOutlinerViewModels)
