// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TheatreMocapEditor : ModuleRules
{
	public TheatreMocapEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Solve Mocap (TTR-670), Theatre side: the flow's dialogs, the job that drives mocap-to-metahuman.exe (which
		// itself drives Theatre's own UnrealEditor.exe headless on the MocapSolver project), progress from the tool's
		// run.log and the solver's verbose log, and the take write (theatre_py animlib.write_mocap_take). Registers
		// ITheatreMocapLauncher, which the timeline's Solve Mocap button finds through IModularFeatures.
		PublicDependencyModuleNames.AddRange(new string[] { "Core" });

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"Slate",
				"SlateCore",
				"InputCore",
				"Json",              // job.json, the take writer's result
				"DeveloperSettings", // UTheatreMocapSettings
				"DesktopPlatform",   // the video file dialog
				"Theatre",           // UTheatreShots, UTheatreStatics (Python dispatch), ITheatreMocapLauncher
				"TheatreSlateStyle",
				"USDStage",          // TheatreStatics.h includes USDStageActor.h
				"USDClasses",
				"UnrealUSDWrapper",
				"TheatreUsdOutlinerViewModels", // STimelineOutliner.h includes TheatreUsdStageVm.h
				"TheatreTimeline",   // STimelineOutliner::ActivateCameraForShot (Review's camera picker)
				"Media",
				"CinematicCamera",   // Review's Theatre view follows a shot camera's lens
				"MediaAssets",       // the Video step's preview and Review's footage (UMediaPlayer / UMediaTexture)
			}
		);

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("dxgi.lib");   // the GPU check (dedicated video memory per adapter)
		}
	}
}
