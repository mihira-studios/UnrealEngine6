// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TheatreRenderEditor : ModuleRules
{
	public TheatreRenderEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Shot Render, lead-editor side (plan 61 Phase 4; doc 57 §2): preflight, dirty-layer save, manifest assembly from the
		// live stage, v### claim, child launch / poll / cancel, notifications. Registers ITheatreRenderLauncher, which the
		// timeline's Render button finds through IModularFeatures (no link dependency from TheatreTimeline).
		//
		// This module MAY read Theatre state (it is the host side). The render child's code lives in TheatreRender, which
		// may not; the manifest is the only thing that crosses.
		PublicDependencyModuleNames.AddRange(new string[] { "Core" });

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"Slate",
				"SlateCore",
				"Json",             // render_status.json / render_result.json polling
				"Projects",         // IPluginManager: the lead editor's enabled plugins, passed to the child
				"Theatre",          // UTheatreTimeline / UTheatreScene / UTheatreShots / UTheatreStageSettings / ITheatreRenderLauncher
				"TheatreRender",    // manifest, clip windows, settings, USD checks, claim
				"USDStage",
				"USDClasses",
				"UnrealUSDWrapper",
			}
		);
	}
}
