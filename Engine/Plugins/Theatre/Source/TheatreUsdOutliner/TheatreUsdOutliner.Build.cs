using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreUsdOutliner : ModuleRules
{
    public TheatreUsdOutliner(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "TheatreUsdOutlinerViewModels"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "Engine",
                "Slate",
                "SlateCore",
                "USDStage",
                "USDStageImporter",
                "USDSchemas",
                "UnrealUSDWrapper",
                "USDClasses",
                "USDUtilities",
                "UnrealEd"
            }
        );
        
        //PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
        UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
    }
}