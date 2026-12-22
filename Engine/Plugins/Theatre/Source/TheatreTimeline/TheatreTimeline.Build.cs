using UnrealBuildTool;

public class TheatreTimeline : ModuleRules
{
    public TheatreTimeline(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core", "Theatre",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "Engine",
                "Slate",
                "SlateCore",                
                "InputCore",
                "ToolWidgets",
                "EditorSubsystem",
                "UnrealEd",
				"DesktopPlatform",
				"ApplicationCore",
				"TheatreSlateStyle",
				"TheatreUsdOutliner",
				"TheatreUsdOutlinerViewModels",
				"USDStage",
				"USDClasses",
				"UnrealUSDWrapper",
				"TheatreCameraConsole",
            }
        );
    }
}