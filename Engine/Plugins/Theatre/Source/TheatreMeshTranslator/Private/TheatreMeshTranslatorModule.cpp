// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

#if USE_USD_SDK

#include "TheatreGeomCameraTranslator.h"
#include "TheatreGeomMeshTranslator.h"
#include "TheatreGeomSourceEpochTracker.h"
#include "TheatreGeomXformableTranslator.h"
#include "TheatreLuxLightTranslator.h"

#include "Objects/USDSchemaTranslator.h"

/**
 * Registers FTheatreGeomMeshTranslator as the "Mesh" schema translator.
 *
 * Precedence: the translator registry is LIFO (the last translator registered for a schema wins).
 * We force the engine's USDSchemas module to load first (so its built-in "Mesh" translator is
 * already registered) and then register ours on top — so Theatre's override is the one selected,
 * editor-wide, while remaining a strict superset that falls through to the engine path on any miss.
 */
class FTheatreMeshTranslatorModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        // Ensure the engine's built-in translators are registered before us, so our LIFO
        // registration takes precedence.
        FModuleManager::Get().LoadModule(TEXT("USDSchemas"));

        // Nanite stage meshes keep every triangle in their fallback, so their collision (built from the fallback) is the surface
        // the viewport draws. Without it a character on the cor sc_05 desert (131k-triangle Nanite tiles) stood on the engine's
        // reduced fallback and floated over dips / sank into rises. The CVar is a THEATRE edit in USDGeomMeshTranslator.cpp,
        // registered by USDSchemas (loaded just above). Set before any stage loads; SetByCode: a console command still overrides it.
        if (IConsoleVariable* FullFallback = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.Nanite.FullFallbackForCollision")))
        {
            FullFallback->Set(1, ECVF_SetByCode);
        }
        else
        {
            UE_LOG(LogTemp, Warning, TEXT("TheatreMeshTranslator: USD.Nanite.FullFallbackForCollision not found - Nanite stage meshes keep the engine's reduced collision (characters may float over / sink into terrain)."));
        }

        // Register the per-source-layer change-epoch listener BEFORE the translator is selectable, so
        // no drop is ever served a hit while the invalidation signal is unregistered (fail-safe: the
        // tracker must observe every layer change from the very first drop onward).
        FTheatreGeomSourceEpochTracker::Get().Startup();

        MeshTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreGeomMeshTranslator>(TEXT("Mesh"));

        // COLLAPSED-SUBTREE PROBE. The Mesh-schema registration above only ever sees NON-collapsed mesh
        // prims - measured on bb3 sq01: 59 prims, all skinned, while the trace showed 97 ConvertMeshData
        // calls. Static geometry is collapsed into the Xform above it and never gets a Mesh translator,
        // so the bulk of the cost is invisible from that hook. This registration finds out what comes
        // through the Xformable stack instead. See FTheatreGeomXformableTranslator for why it MUST derive
        // from FUsdGroomTranslator rather than shadow it.
        XformableTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreGeomXformableTranslator>(TEXT("UsdGeomXformable"));

        // Camera prims: the engine camera translator plus the aperture from USD 'fStop' (see FTheatreGeomCameraTranslator).
        // Same LIFO precedence as above; the engine's FUsdGeomCameraTranslator is the only other entry on this stack.
        CameraTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreGeomCameraTranslator>(TEXT("UsdGeomCamera"));

        // Light prims: the engine light translator plus USD visibility switching the light off in the editor too (see
        // FTheatreLuxLightTranslator). The engine registers FUsdLuxLightTranslator on exactly these two stacks.
        BoundableLightTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreLuxLightTranslator>(TEXT("UsdLuxBoundableLightBase"));
        NonboundableLightTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreLuxLightTranslator>(TEXT("UsdLuxNonboundableLightBase"));
    }

    virtual void ShutdownModule() override
    {
        // The registry is a global singleton in USDUtilities; it may outlive us, so we must
        // explicitly unregister to avoid dangling factory closures pointing at unloaded code.
        FUsdSchemaTranslatorRegistry::Get().Unregister(NonboundableLightTranslatorHandle);
        FUsdSchemaTranslatorRegistry::Get().Unregister(BoundableLightTranslatorHandle);
        FUsdSchemaTranslatorRegistry::Get().Unregister(CameraTranslatorHandle);
        FUsdSchemaTranslatorRegistry::Get().Unregister(XformableTranslatorHandle);
        FUsdSchemaTranslatorRegistry::Get().Unregister(MeshTranslatorHandle);

        FTheatreGeomSourceEpochTracker::Get().Shutdown();
    }

private:
    FRegisteredSchemaTranslatorHandle MeshTranslatorHandle;
    FRegisteredSchemaTranslatorHandle XformableTranslatorHandle;
    FRegisteredSchemaTranslatorHandle CameraTranslatorHandle;
    FRegisteredSchemaTranslatorHandle BoundableLightTranslatorHandle;
    FRegisteredSchemaTranslatorHandle NonboundableLightTranslatorHandle;
};

IMPLEMENT_MODULE(FTheatreMeshTranslatorModule, TheatreMeshTranslator);

#else	  // #if USE_USD_SDK

IMPLEMENT_MODULE(FDefaultModuleImpl, TheatreMeshTranslator);

#endif	  // #if USE_USD_SDK
