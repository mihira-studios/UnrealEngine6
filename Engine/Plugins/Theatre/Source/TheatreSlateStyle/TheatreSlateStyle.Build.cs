using UnrealBuildTool;

public class TheatreSlateStyle : ModuleRules
{
    public TheatreSlateStyle(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "Slate",
                "SlateCore",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "Engine",
                "Projects",
                "InputCore",  // SNumericEntryBox<float>::OnKeyDown (EKeys::Escape) instantiated
                              // inside STheatreSlider.cpp's own compilation unit
            }
        );
    }
}