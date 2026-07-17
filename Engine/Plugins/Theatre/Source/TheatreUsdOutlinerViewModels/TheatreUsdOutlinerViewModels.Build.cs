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
                "CoreUObject",
                "Engine",
                "Slate",
                "SlateCore",
                "DesktopPlatform",
                "EditorFramework",
                "InputCore",
                "LevelEditor",
                "UnrealEd",
                "UnrealUSDWrapper",
                "USDClasses",
                "USDStage",
                "USDStageImporter",
                "USDUtilities",
                "WorkspaceMenuStructure",
                "TheatreUsdOutliner"
            }
        );
        
        //PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
        UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
    }
}