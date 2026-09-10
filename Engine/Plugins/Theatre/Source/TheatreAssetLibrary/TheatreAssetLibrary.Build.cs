// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreAssetLibrary : ModuleRules
{
	public TheatreAssetLibrary(ReadOnlyTargetRules Target) : base(Target)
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
				"Core",
				// ... add other public dependencies that you statically link with here ...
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
				"EditorStyle",
				"UnrealEd",
				"EditorSubsystem",
				"LevelEditor",
				"ToolMenus",
				"DeveloperSettings",
				"USDStage",
				"UnrealUSDWrapper",
				"USDClasses",
				"USDExporter",
				"USDUtilities",
				"AnalyticsBlueprintLibrary",
				"PythonScriptPlugin",
				"MeshDescription",
				"StaticMeshDescription",
				"Json",
				"JsonUtilities",
				"Theatre",
				"Projects",            // IPluginManager (BlockoutKit content-dir resolution)
				"HTTP",
				"TheatreSlateStyle",
				"StatusBar",
			}
			);
		
		
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);

		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
