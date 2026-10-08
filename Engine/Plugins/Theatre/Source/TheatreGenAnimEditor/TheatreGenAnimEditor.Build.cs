// Copyright Mihira Visual Labs Pvt Ltd.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreGenAnimEditor : ModuleRules
{
	public TheatreGenAnimEditor(ReadOnlyTargetRules Target) : base(Target)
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
				"TheatreSlateStyle",  // the card builds on STheatreOverlayCard / STheatreIconButton / STheatreDropDown
				                      // and reads every colour and font from FTheatreAppStyle
				"TheatreTimeline",    // STheatreMediaPanel::PanelHeight (PF15 docking), FTheatreGenAnimSection
				"RenderCore",         // the path/ghost preview is a primitive with its own scene proxy
				"LevelEditor",        // stock-editor fallback for click deprojection
				"Json",               // trajectory cache decodes get_gen_anim_root_trajectory's JSON payload
				// TheatreTakeBase.h (reached through TheatreGenAnimTake.h) includes pxr headers,
				// so this module needs the same USD set-up Theatre and TheatreWaypointEditor carry.
				"USDUtilities",
				"USDClasses",
				"USDStage",
				"UnrealUSDWrapper",
			}
		);

		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
	}
}
