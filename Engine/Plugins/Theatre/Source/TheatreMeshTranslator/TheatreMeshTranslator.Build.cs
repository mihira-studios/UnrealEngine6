// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreMeshTranslator : ModuleRules
{
    public TheatreMeshTranslator(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        // The Private/ translator runs its eligibility gates through the raw pxr:: C++ API
        // (UsdUtils::GetAppliedDrawMode / UsdUtils::IsCollisionMesh on a pxr::UsdPrim), which relies
        // on dynamic_cast/typeid. Same rationale (and confinement) as TheatreUsdOutlinerViewModels:
        // pxr includes live only in Private/; the Public/ header (the memo store) compiles against
        // Core alone, so no consumer inherits the RTTI requirement.
        bUseRTTI = true;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "CinematicCamera", // UCineCameraComponent / ACineCameraActor (FTheatreGeomCameraTranslator)
                "Engine",
                "UnrealUSDWrapper",
                "USDClasses",     // UsdUnreal::ObjectUtils::GetOrCreateAssetUserData, UUsdMeshAssetUserData, UUsdAssetCache3
                "USDSchemas",     // FUsdGeomMeshTranslator base + IUsdSchemasModule
                "USDStage",
                "USDUtilities",   // FUsdSchemaTranslatorRegistry, FUsdPrimLinkCache, UsdUtils mesh guards
            }
        );

        UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
    }
}
