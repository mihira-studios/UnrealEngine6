#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FTheatreUsdStageVm;

class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdOutlinerViewModelsModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;

    static FTheatreUsdOutlinerViewModelsModule& Get();

    /**
     * The one VM store for the one Theatre stage actor (ADR-06 §A). Lazily created;
     * tracks the current-world stage actor internally. Never null after module load.
     * Game-thread only.
     */
    TSharedRef<FTheatreUsdStageVm> GetStageVm();

private:
    TSharedPtr<FTheatreUsdStageVm> StageVm;
};
