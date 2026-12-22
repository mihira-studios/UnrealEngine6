// Copyright Mihira Visual Labs Pvt Ltd.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreCameraConsole : ModuleRules
{
	public TheatreCameraConsole(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core", "UnrealUSDWrapper", "Theatre",
				// Public/Widgets/ timeline-bar headers (doc 66 §9A.4) expose Slate widget and
				// TSubclassOf types to consumers. Already private deps below; moved up, none added.
				"CoreUObject", "Slate", "SlateCore"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Json",
				"JsonUtilities",
				"Slate",
				"SlateCore",
				"InputCore",
				"Projects",           // IPluginManager (CameraSensorDB.json load path)
				"UnrealEd",
				"EditorSubsystem",
				"Theatre",
				"TheatreUsdOutlinerViewModels",
				"TheatreSlateStyle",  // every widget in this module includes FTheatreAppStyle.h and
				                      // at least one STheatreXxx header (Doc 16 §5.6 / Doc 19 §1.2 fix)
				"CinematicCamera",
				// Actor resolution by prim path -- same USD deps Theatre.Build.cs carries for the
				// identical IUsdStageModule::GetUsdStageActor / AUsdStageActor::GetGeneratedComponent
				// idiom already used in TheatreInputSubsystem.cpp.
				"USDUtilities",
				"USDClasses",
				"USDStage",
				"UnrealUSDWrapper",
				"UMG",                // lens controls mounted into the VCam phone HUD (UNativeWidgetHost)
			}
		);

		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
