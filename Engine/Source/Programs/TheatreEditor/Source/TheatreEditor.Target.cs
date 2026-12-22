// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;


// Theatre standalone editor-type program.
//
// Modelled on Engine/Source/Programs/LiveLinkHub/Source/LiveLinkHub.Target.cs.
// The entire point of this target is to be ADDITIVE: it lives wholly under
// Engine/Source/Programs/TheatreEditor and modifies zero existing engine files.
// It reuses the stock UUnrealEdEngine (GEditor) but replaces the launch module,
// so the stock Level Editor is never summoned.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class TheatreEditorTarget : TargetRules
{
	public TheatreEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		bExplicitTargetForType = true;
		bGenerateProgramProject = true;

		SolutionDirectory = "Programs/Theatre";

		// Our own WinMain / GEngineLoop live here instead of the stock Launch module.
		LaunchModuleName = "TheatreEditorLauncher";

		// Keep build-affecting knobs identical to the stock editor so we compile
		// against the same engine ABI/headers and never force an engine rebuild.
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		
		bAllowEnginePluginsEnabledByDefault = true;
		bBuildAdditionalConsoleApp = false;

		// Explicit allowlist ON TOP of the default engine-plugin baseline enabled above.
		// With bAllowEnginePluginsEnabledByDefault=true, EnabledByDefault engine plugins are
		// already compiled in — compiled, NOT mounted: the .uproject's
		// DisableEnginePluginsByDefault keeps them unmounted unless listed. This list adds the plugins that are NOT EnabledByDefault
		// (USDMultiUser, USDImporterMDL, CameraCalibration(ML), Mover*, ...),
		// plus the studio Theatre plugin and PythonScriptPlugin. Listing default plugins here
		// too (USDCore, Theatre) is harmless and explicit.
		//   USDCore     -> UnrealUSDWrapper / USDUtilities / USDClasses (the SDK + wrappers)
		//   USDImporter -> USDStage / USDSchemas / USDStageImporter etc. (the stage + import stack)
		EnablePlugins.AddRange(new string[]
		{
			"USDCore",
			"USDImporter",
			"ACLPlugin",
			"Theatre",
			"PythonScriptPlugin",
			"XInputDevice",
			"ModelingToolsEditorMode",
			"ChaosCachingUSD",
			"InterchangeOpenUSD",
			"USDMultiUser",
			"USDImporterMDL",
			"AnimationWarping",
			"CameraCalibration",
			"CameraCalibrationML",
			"ChaosVehiclesPlugin",
			"CustomDetailsView",
			"Mover",
			"MoverAnimNext",
			"MoverExamples",
			"ChaosMover",
			"VirtualCamera",
			"VirtualCameraCore",
			"RemoteSession",
			"LiveLink",
			"XInputDevice",
			"PoseSearch",
			"MotionWarping",
			"Chooser",
			"NetworkPrediction",
			"MovieSceneAnimMixer",
			"DrawDebugLibrary",
			"SmartObjects",
			"LiveLinkControlRig",
		});

		// --------------------------------------------------------------------
		// TheatreLocomotion's dependency set, declared HERE rather than left to
		// the payload's own descriptor.
		//
		// The GAS-derived locomotion content is deployed by Theatre_Tools\
		// apply_locomotion.ps1 from \\nas01\devs\deployments\TheatreLocomotion,
		// and its TheatreLocomotion.uplugin declares these as dependencies. UBT
		// would resolve them transitively from that descriptor, so this block is
		// deliberately redundant — for two reasons:
		//
		//   1. WITHOUT IT, A FILE ON A NETWORK SHARE DECIDES WHAT THE ENGINE
		//      COMPILES. The payload is content, owned and re-cut by whoever
		//      drops a new version; the engine's module set is not theirs to
		//      change. Listed here, the module set is reviewable in git and
		//      changes only by commit.
		//   2. It survives an engine-plugin gating change. If
		//      bAllowEnginePluginsEnabledByDefault above is ever flipped to
		//      false, TheatreLocomotion (EnabledByDefault:true) stops being
		//      enabled and the content silently never mounts — no build error,
		//      the ABP just goes inert. Explicit entries do not have that failure
		//      mode. Same lesson as the ProgramAllowList episode: compiled and
		//      loaded is not the same as mounted.
		//
		// The fifteen dependencies all exist in this fork and ALL are
		// EnabledByDefault:false, so none of them would arrive on their own.
		// MotionWarping is the sixteenth and is already listed above, so it is
		// not repeated here.
		//
		// TheatreLocomotion ITSELF is listed too, and that has a deliberate
		// consequence: UBT hard-errors ("Unable to find plugin") when the payload
		// is not on disk, so this target no longer builds without a deployed
		// payload. That is the intended trade — Setup.bat deploys it before any
		// build, \\nas01\devs is reachable for every dev and build agent, and a
		// loud UBT error beats the alternative failure, which is an editor that
		// launches fine and mounts no locomotion content at all. If a workflow
		// ever needs to build the engine without the payload, drop this one entry
		// (not the fifteen) and it reverts to mounting-when-present.
		//
		// ⚠ These are Experimental/UAF plugins that have never compiled in this
		// fork. The first build after this change is the one that finds out.
		EnablePlugins.AddRange(new string[]
		{
			"TheatreLocomotion",            // the payload's own content plugin
			"AnimDatabase",
			"MotionTrajectory",
			"GameplayStateTree",
			"StateTreeToolset",
			"UAFStateTree",
			"AnimationLocomotionLibrary",
			"AnimationLayering",
			"EvaluationNotifies",
			"Locomotor",
			"TrajectoryTools",
			"UAFChooser",
			"UAFPoseSearch",
			"UAFWarping",
			"GameplayTagsToolset",
			"CurveExpression",
		});

		// --------------------------------------------------------------------
		// TheatreLocomotion's CONTENT dependencies — plugins its assets import
		// /Script/ packages from, which the .uplugin above does not declare.
		//
		// Most of these are EnabledByDefault:true, and that does NOT make them
		// arrive: TheatreEditor.uproject sets DisableEnginePluginsByDefault, so an
		// EnabledByDefault engine plugin is compiled (bAllowEnginePluginsEnabledByDefault)
		// but never MOUNTED unless something names it. The failure is not a missing
		// asset, it is an assert at PostLoad: without /Script/AnimationData every
		// UAnimSequence loses its data-model subobject and trips
		// AnimSequenceBase.cpp:130 ("no data model found past upgrade object version").
		//
		// This set was derived, not guessed (2026-09-23): every /Script/<Module>
		// string across all 3054 payload .uasset/.umap files, mapped to its owning
		// plugin, minus the plugins the log shows mounted. Re-derive it when a new
		// payload is cut — a crash names only the FIRST asset it hits.
		EnablePlugins.AddRange(new string[]
		{
			"AnimationData",        // AnimSequence data model — the AnimSequenceBase.cpp:130 assert
			"PropertyAccessNode",   // ABP property-access nodes
			"Metasound",
			"IKRig",
			"ControlRigSpline",
			"FullBodyIK",           // PBIK
			"PhysicsControl",
			"RigLogic",
			"ChaosCloth",
			"EngineCameras",
			"GameplayInteractions",
		});

		// --------------------------------------------------------------------
		// Shot Render (plan 61 P1.1). The render child is the stock UnrealEditor
		// and gets these through Theatre.uplugin's plugin dependencies. Theatre.exe
		// needs them listed HERE as well, because its project disables engine plugins
		// by default: compiled is not mounted (see the block comment above). The
		// TheatreRender module (UncookedOnly) loads in this shell too, for the render
		// settings and the manifest writer, and links MovieRenderPipelineCore.
		//   MovieRenderPipeline         -> MovieRenderPipelineCore / RenderPasses (graph, EXR writer)
		//   MoviePipelineMaskRenderPass -> Object-ID / Cryptomatte pass (S4, deferred; doc 63)
		EnablePlugins.AddRange(new string[]
		{
			"MovieRenderPipeline",
			"MoviePipelineMaskRenderPass",
		});

		// Lumen / RTGI and the rest of the deferred renderer are part of the core
		// engine (not a plugin), so no additional renderer plugin is required for v1.

		// Produce Theatre.exe (decorated with platform/config for non-Development).
		string BaseExeName = "Theatre";
		OutputFile = "Binaries/" + Platform.ToString() + "/" + BaseExeName;
		if (Configuration != UndecoratedConfiguration)
		{
			OutputFile += "-" + Platform.ToString() + "-" + Configuration.ToString();
		}
		if (Platform == UnrealTargetPlatform.Win64)
		{
			OutputFile += ".exe";
		}

		// Copy the target receipt next to our .uproject so launching with project
		// context does not trigger the "Would you like to build the editor?" prompt.
		// (Same trick LiveLinkHub uses; the .target file is what UnrealEd looks for.)
		//
		// NOTE: UBT names the .target receipt after the TARGET name (this.Name ==
		// "TheatreEditor"), NOT after OutputFile/BaseExeName ("Theatre"). LiveLinkHub
		// never trips on this because its target name and exe name are identical; ours
		// differ, so we must use Name here or the copy source will not exist.
		DirectoryReference ReceiptSrcDir = Unreal.EngineDirectory;
		DirectoryReference ReceiptDestDir = DirectoryReference.Combine(
			Unreal.EngineDirectory, "Source", "Programs", "TheatreEditor");

		FileReference ReceiptSrcPath = TargetReceipt.GetDefaultPath(ReceiptSrcDir, Name, Platform, Configuration, Architectures);
		FileReference ReceiptDestPath = TargetReceipt.GetDefaultPath(ReceiptDestDir, Name, Platform, Configuration, Architectures);
		DirectoryReference.CreateDirectory(ReceiptDestPath.Directory);

		PostBuildSteps.Add($"echo Copying \"{ReceiptSrcPath}\" to \"{ReceiptDestPath}\"");

		if (Platform == UnrealTargetPlatform.Win64)
		{
			PostBuildSteps.Add($"copy /Y \"{ReceiptSrcPath}\" \"{ReceiptDestPath}\"");
		}
		else
		{
			PostBuildSteps.Add($"cp -a \"{ReceiptSrcPath}\" \"{ReceiptDestPath}\"");
		}
	}
}
