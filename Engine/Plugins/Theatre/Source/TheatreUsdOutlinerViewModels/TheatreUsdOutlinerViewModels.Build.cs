using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreUsdOutlinerViewModels : ModuleRules
{
    public TheatreUsdOutlinerViewModels(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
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
                // Step-8 prune: DesktopPlatform, EditorFramework, InputCore, LevelEditor,
                // USDStageImporter, WorkspaceMenuStructure removed — zero source references;
                // fossils of the SUSDStage-fork Build.cs this module replaced.
                "CoreUObject",
                "Engine",
                "Slate",     // FSlateApplication pre-tick drain (TheatreUsdStageSync.cpp)
                "SlateCore",
                "Json",   // FPythonArg/TheatreJson (TheatreStatics.h) instantiate FJsonValue in this module (step-4 structural ops)
                "UnrealEd",
                "UnrealUSDWrapper",
                "USDClasses",
                "USDStage",
                "USDUtilities",
                "Theatre"
            }
        );
        
        //PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
        UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
    }
}