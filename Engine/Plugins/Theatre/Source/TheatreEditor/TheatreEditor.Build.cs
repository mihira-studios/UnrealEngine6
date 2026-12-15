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
				"AdvancedPreviewScene",	// Generate It viewport: the Static Mesh Editor's sky light / HDRI / floor
				"CoreUObject",
				"Engine",
				"Json",
				"JsonUtilities",
				"Slate",
				"SlateCore",
				// OpenColorPicker, for the details panel's light-colour row.
				"AppFramework",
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
				"TheatreCameraConsole",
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
				"DesktopPlatform",	// the agent chat's attach button: the file dialog for reference pictures
				"OutputLog",  // engine output-log widget (captures GLog) for the persistent Log chip
				// Needed by FTheatreFeedbackContext's Slate pump: it enqueues an EndFrame render command
				// so the frame fence advances between ticks while the game thread is blocked in a slow
				// task. Without that, the following renderer Sync() has nothing to wait on and the
				// progress dialog can stop repainting mid-load.
				"RHI",
				"RenderCore",
				// Set dressing ghosts (brief 138): kit-item meshes drawn as transient dynamic mesh components.
				"GeometryCore",
				"GeometryFramework"
			}
			);
		
		//PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
