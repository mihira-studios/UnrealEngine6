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
				"ImageWrapper",   // TheatreSky: the dome's baked gradient EXR (and HDRI images)
				"ImageCore",      // TheatreSky: FImage for loading HDRI images
				"TakeRecorder",
				"CinematicCamera",
				"GameplayTags",
				"MotionWarping",
				"Navmesh",
				"PhysicsCore",
				// SP2 ragdoll spike (TheatreRagdollSpike.cpp): the solver's AdvanceAndDispatch_External and the
				// Chaos::ForceDisableAsyncPhysics / UseAsyncInterpolation CVars (pulled in by the PhysScene headers) are
				// exported from the Chaos module, not PhysicsCore.
				"Chaos",
				// Stage C2. The IPoseSearchTrajectoryPredictorInterface header lives in the
				// PoseSearch plugin's runtime module; the FTransformTrajectory types it operates on
				// moved to Engine in 5.7 (Animation/TrajectoryTypes.h). BOTH are needed — doc 40 C2
				// said "Engine, not PoseSearch", which is right about the types and wrong about the
				// interface. Already in TheatreEditor.Target.cs's EnablePlugins list, so the plugin
				// is available to this target.
				"PoseSearch",
				// Ragdoll get-up (2026-10-12): CHT_GetUpMontages is evaluated from C++ (doc 78 Q4 exit order). PoseSearch puts the
				// Chooser headers on the include path but UBT links direct dependencies only, so the evaluation needs Chooser.dll
				// linked. Already in TheatreEditor.Target.cs's EnablePlugins list.
				"Chooser",
				// Nav gather's render-geometry substitution reads UStaticMesh::GetMeshDescription, the
				// editor-side SOURCE geometry. Needed because LODResources on a Nanite asset holds only
				// the generated coarse fallback, and complex collision is built from that same fallback —
				// so both routes hand back identical triangles and the substitution gains nothing.
				"MeshDescription",
				"StaticMeshDescription",
				"VCamCore",
				// UVCamPixelStreamingSession (the Pixel Streaming VCam output provider) lives here, not in
				// VCamCore. Used by UTheatreVCamTake to force the stream on when the VCam actor spawns.
				"DecoupledOutputProvider",
				// UEnhancedInputComponent: TheatreVCamTake binds the phone HUD's record input actions.
				"EnhancedInput",
				// UUserWidget / UWidgetTree: TheatreVCamTake inspects the live VCam HUD (diagnostics).
				"UMG",
				// FLiveLinkSubjectName / FLiveLinkCameraBlueprintData: VCam control mode (joysticks vs phone motion).
				"LiveLinkInterface",
				// ISocketSubsystem::GetLocalHostAddr -- the LAN IP shown in the "VCam ready" toast.
				"Sockets"
				// ... add private dependencies that you statically link with here ...
			}
			);

		// IPixelStreamingEditorModule is used only through its inline Get()/virtuals (viewer port for the
		// "VCam ready" toast), so the header is all that's needed -- no link dependency. Its public header
		// includes PixelStreamingServers.h, hence the second entry.
		PrivateIncludePathModuleNames.AddRange(new string[] { "PixelStreamingEditor", "PixelStreamingServers", "PixelStreaming", "PixelStreamingInput" });
		// Tests/TheatreSessionLayerDirtyTests.cpp: the engine save prompt's header-only row predicate (USDStageEditorSaveRows.h).
		PrivateIncludePathModuleNames.Add("USDStageEditor");
		
		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
