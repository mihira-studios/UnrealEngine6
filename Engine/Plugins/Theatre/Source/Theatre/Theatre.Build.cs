// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class Theatre : ModuleRules
{
	public Theatre(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core", "UnrealUSDWrapper", "Mover", "AIModule",
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Json",
				"JsonUtilities",
				"Engine",
				"Slate",
				"SlateCore",
				"PythonScriptPlugin",
				"Projects",
				"DeveloperSettings",
				"USDUtilities",
				"USDClasses",
				"USDStage",
				"USDSchemas",
				"UnrealUSDWrapper",
				"EditorSubsystem",
				"UnrealEd", 
				"TheatreSlateStyle",
				"AIModule",
				"Mover",
				"AssetTools",
				"InputCore",
				"LevelEditor",
				"NavigationSystem", 
				"USDExporter",
				"TakeRecorder",
				"CinematicCamera",
				"GameplayTags",
				"MotionWarping",
				"VCamCore",
				"TheatreMeshTranslator"   // FTheatreMeshDispatchBatchScope around the Python dispatch funnel
				// ... add private dependencies that you statically link with here ...
			}
			);
		
		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
