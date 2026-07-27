// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if USE_USD_SDK

#include "TheatreGeomMeshTranslator.h"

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

        MeshTranslatorHandle = FUsdSchemaTranslatorRegistry::Get().Register<FTheatreGeomMeshTranslator>(TEXT("Mesh"));
    }

    virtual void ShutdownModule() override
    {
        // The registry is a global singleton in USDUtilities; it may outlive us, so we must
        // explicitly unregister to avoid dangling factory closures pointing at unloaded code.
        FUsdSchemaTranslatorRegistry::Get().Unregister(MeshTranslatorHandle);
    }

private:
    FRegisteredSchemaTranslatorHandle MeshTranslatorHandle;
};

IMPLEMENT_MODULE(FTheatreMeshTranslatorModule, TheatreMeshTranslator);

#else	  // #if USE_USD_SDK

IMPLEMENT_MODULE(FDefaultModuleImpl, TheatreMeshTranslator);

#endif	  // #if USE_USD_SDK
