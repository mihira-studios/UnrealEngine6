// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class TheatreRender : ModuleRules
{
	public TheatreRender(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Shot Render (docs 56-61). UncookedOnly (Q5). This module is EVERYTHING THE RENDER CHILD RUNS: the manifest, the
		// clip-window resolver, the data source, the code-built graph, the EXR convention rewrite and the child driver
		// (a stock UnrealEditor launched with -TheatreRenderManifest=). It also hosts UTheatreRenderSettings, which only the
		// lead's editor reads.
		//
		// Doc 57 §2 boundary, as revised 2026-10-01 (main agent's decision, recorded in the shot-render checkpoint):
		//  - NO dependency on Theatre, TheatreEditor, TheatreTimeline or PythonScriptPlugin. The child's only input is the
		//    manifest, so no Theatre state can leak in as a side channel. This is the rule that matters, and it stays.
		//  - UnrealEd IS a dependency. Doc 57 forbade it when the child was a -game process (UnrealEd cannot load there).
		//    Under the ruled editor route ("it will *have* to be the editor route.") the child IS an editor and renders
		//    through PIE, which needs GEditor, FRequestPlaySessionParams and NewMapFromTemplate.
		//
		// RTTI: the clip-window resolver uses the raw pxr:: API. pxr includes stay in Private/; Public/ headers are
		// pxr-free, so no consumer inherits the RTTI requirement (the TheatreMeshTranslator pattern).
		bUseRTTI = true;

		// The EXR convention rewrite calls OpenEXR, which throws (same as MovieRenderPipelineRenderPasses.Build.cs).
		bEnableExceptions = true;
		bDisableAutoRTFMInstrumentation = true; // AutoRTFM cannot be used with exceptions

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings", // UTheatreRenderSettings (public header)
				"UnrealUSDWrapper",  // UE::FUsdStage forward declarations (TheatreRenderUsdChecks.h)
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"Json",                            // strict manifest reader/writer, status/result/provenance files
				"Projects",                        // IPluginManager (plugin version for provenance)
				"UnrealEd",                        // GEditor, PIE, NewMapFromTemplate (editor-route child; see above)
				"Slate",                           // hidden-window mode, notifications off
				"SlateCore",
				"RHI",                             // GMaxRHIShaderPlatform, GPU/driver for provenance
				"RenderCore",                      // FlushRenderingCommands (priming frames)
				"DerivedDataCache",                // flush DDC writes before the forced exit
				"CinematicCamera",                 // render camera check

				// Movie Render Graph
				"MovieRenderPipelineCore",
				"MovieRenderPipelineRenderPasses", // deferred pass node, multi-layer EXR output node
				"MovieScene",                      // UMovieSceneSequencePlayer (S3c non-evaluation assert only)
				"LevelSequence",                   // ALevelSequenceActor (S3c non-evaluation assert only)

				// EXR convention rewrite
				"Imath",
				"UEOpenExr",
				"ImageWrapper",                    // PNG export (preset.imageFormat "png")

				// USD (USDStageActor.h's transitive set; same as Theatre.Build.cs and the spike)
				"USDStage",
				"USDSchemas",
				"USDClasses",
				"USDUtilities",
				"MeshDescription",
				"StaticMeshDescription",
			}
		);

		UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL"); // SHA-256 for render_provenance.json
	}
}
