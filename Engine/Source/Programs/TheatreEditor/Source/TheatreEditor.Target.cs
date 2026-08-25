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
		// already compiled in; this list adds the plugins that are NOT EnabledByDefault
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
