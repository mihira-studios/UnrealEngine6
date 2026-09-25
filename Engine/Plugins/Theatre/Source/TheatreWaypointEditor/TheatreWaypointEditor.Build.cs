// Copyright Mihira Visual Labs Pvt Ltd.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreWaypointEditor : ModuleRules
{
	public TheatreWaypointEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core", "UnrealUSDWrapper", "Theatre"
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
				"UnrealEd",
				"EditorSubsystem",
				"Theatre",
				"TheatreSlateStyle",  // the panel builds on STheatreOverlayCard / STheatreIconButton
				                      // and reads every colour and font from FTheatreAppStyle
				"RenderCore",         // the path preview is a primitive with its own scene proxy
				"LevelEditor",        // stock-editor fallback for click deprojection
				// TheatreTakeBase.h (reached through TheatreWaypointTake.h) includes pxr headers,
				// so this module needs the same USD set-up Theatre and TheatreCameraConsole carry.
				"USDUtilities",
				"USDClasses",
				"USDStage",
				"UnrealUSDWrapper",
			}
		);

		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
