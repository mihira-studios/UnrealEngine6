// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreEditor : ModuleRules
{
	public TheatreEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(
			new string[] {
				
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				
			}
			);
			
		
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
				"Json",
				"JsonUtilities",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"LevelEditor",
				"EditorSubsystem",
				"InputCore",
				"Theatre",
				"TheatreUsdOutliner",
				"USDUtilities",
				"USDClasses",
				"USDStage",
				"USDSchemas",
				"UnrealUSDWrapper",
				"TheatreUsdOutlinerViewModels",
				"TheatreAssetLibrary",
				"TheatreTimeline",
				"Projects", 
				"SceneOutliner",
				"DeveloperSettings",
				"LevelSequence",
				"NavigationSystem",
				"AIModule",
				"Mover", 
				"TheatreSlateStyle",
				"TheatreAgentBridge",
				"StatusBar",
				"MainFrame",
				"HTTP",
				"OutputLog"   // engine output-log widget (captures GLog) for the persistent Log chip
			}
			);
		
		//PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
