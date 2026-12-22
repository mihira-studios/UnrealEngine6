#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FTheatreUsdStageVm;
class FTheatreTagRegistry;

class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdOutlinerViewModelsModule : public IModuleInterface
{
public:
    FTheatreUsdOutlinerViewModelsModule();
    virtual ~FTheatreUsdOutlinerViewModelsModule() override;   // out of line: TUniquePtr<FTheatreTagRegistry> is incomplete here

    virtual void StartupModule() override;
    virtual void ShutdownModule() override;

    static FTheatreUsdOutlinerViewModelsModule& Get();

    /**
     * The one VM store for the one Theatre stage actor (ADR-06 §A). Lazily created;
     * tracks the current-world stage actor internally. Never null after module load.
     * Game-thread only.
     */
    TSharedRef<FTheatreUsdStageVm> GetStageVm();

    /** Colour tags of the same stage (ADR 65), derived from the store. Lazily created; game-thread only. */
    FTheatreTagRegistry& GetTagRegistry();

private:
    TSharedPtr<FTheatreUsdStageVm> StageVm;
    TUniquePtr<FTheatreTagRegistry> TagRegistry;
};
