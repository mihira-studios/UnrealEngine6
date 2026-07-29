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

		// Plugin baseline. Two regimes are in tension here:
		//
		//   (1) Self-contained baked shell (Option B end-state): a minimal hermetic
		//       allowlist (bAllowEnginePluginsEnabledByDefault=false + a short EnablePlugins)
		//       gives the smallest, fastest, most upgrade-safe program.
		//
		//   (2) Opening a REAL external show project (Option A, what this target must do to
		//       open bb3.uproject): at RUNTIME the plugin manager mounts EVERY engine plugin
		//       marked EnabledByDefault (UbaController, MeshPainting, TraceUtilities, ...),
		//       not just the ones the .uproject lists. Any such plugin whose module was not
		//       COMPILED INTO this target has no DLL with our BuildId, so its stock-editor DLL
		//       is skipped (BuildId mismatch) and the plugin fails to load -> fatal PreInit.
		//       Verified at boot: "Plugin 'UbaController' failed to load ... module could not
		//       be found" -> EngineLoop PreInit failed (1).
		//
		// To open arbitrary real projects we must therefore build the same default engine-
		// plugin baseline a normal editor builds. This reverses the scaffold's minimal-
		// allowlist choice on purpose; it can be revisited (back to false + a curated set)
		// once Theatre migrates to the self-contained Option-B shell that opens no foreign
		// project. Reversible two-way door (a single Target.cs setting).
		bAllowEnginePluginsEnabledByDefault = true;
		bBuildAdditionalConsoleApp = false;

		// Explicit allowlist ON TOP of the default engine-plugin baseline enabled above.
		// With bAllowEnginePluginsEnabledByDefault=true, EnabledByDefault engine plugins are
		// already compiled in; this list adds the plugins bb3.uproject enables that are NOT
		// EnabledByDefault (USDMultiUser, USDImporterMDL, CameraCalibration(ML), Mover*, ...),
		// plus the studio Theatre plugin and PythonScriptPlugin. Listing default plugins here
		// too (USDCore, Theatre) is harmless and explicit.
		//   USDCore     -> UnrealUSDWrapper / USDUtilities / USDClasses (the SDK + wrappers)
		//   USDImporter -> USDStage / USDSchemas / USDStageImporter etc. (the stage + import stack)
		EnablePlugins.AddRange(new string[]
		{
			"USDCore",
			"USDImporter",

			// ACLPlugin provides the default animation compression codec. The engine's
			// default bone/curve compression settings (BaseEngine.ini
			// [/Script/Engine.AnimationSettings]) point at assets INSIDE ACLPlugin's
			// content mount:
			//   BoneCompressionSettings  = "/ACLPlugin/ACLAnimBoneCompressionSettings"
			//   CurveCompressionSettings = "/ACLPlugin/ACLAnimCurveCompressionSettings"
			// Without ACLPlugin the "/ACLPlugin/" mount does not exist, those settings
			// assets fail to load (null), and USD SkelAnimation -> UAnimSequence builds
			// log "Animation Compression request ... failed, ...Settings == nullptr".
			// ACLPlugin is NOT pulled transitively by USDCore/USDImporter, so it must be
			// listed explicitly (this is why LiveLinkHub's allowlist includes it too).
			"ACLPlugin",

			// --- Theatre plugin ------------------------------------------------------
			// The Theatre plugin (Engine/Plugins/Theatre) defines UTheatreShots
			// (UPrimaryDataAsset) and the take types (UTheatreAnimTake/CameraTake/...).
			// A show project's Content/sequences/*.uasset only deserialize if this
			// plugin's classes are registered, so it MUST be compiled in. It is
			// EnabledByDefault=true, but bAllowEnginePluginsEnabledByDefault=false above
			// means default-enabled engine plugins are NOT auto-included - hence explicit.
			// It transitively pulls USDCore/USDImporter/PythonScriptPlugin/Mover/
			// VirtualCameraCore (its own .uplugin "Plugins" list).
			"Theatre",

			// PythonScriptPlugin - user-requested (Theatre's scripting/agent bridge uses
			// it). Also pulled transitively by Theatre; listed explicitly per request.
			"PythonScriptPlugin",

			// --- Gamepad / controller input ------------------------------------------
			// XInputDevice supplies the IInputDeviceModule modular feature that
			// FWindowsApplication::PollGameDeviceState() polls to produce
			// EKeys::Gamepad_* key/analog events. Without it Slate never sees a
			// controller, so UTheatreInputSubsystem's FTheatreInputListener input
			// pre-processor (registered via FSlateApplication::RegisterInputPreProcessor)
			// is alive but starved and ALL gamepad input is silently dead.
			//
			// It MUST be listed here even though XInputDevice.uplugin is
			// EnabledByDefault=true. Reason (verified against
			// Runtime/Projects/Private/PluginManager.cpp):
			//   TheatreEditor.uproject sets "DisableEnginePluginsByDefault": true, so at
			//   runtime FPluginManager::FindTargetPlugins() computes
			//   bAllowEnginePluginsEnabledByDefault = false (PluginManager.cpp ~1728) and
			//   FPlugin::IsEnabledByDefault() (~421) then returns false for EVERY engine
			//   plugin. Only plugins named in the target receipt (i.e. this EnablePlugins
			//   list), named in the .uproject, or pulled in as a dependency of those, are
			//   enabled. bAllowEnginePluginsEnabledByDefault=true above affects the BUILD
			//   only (XInputDevice does get COMPILED - it is in the receipt's BuildPlugins
			//   and its DLL is a build product) - compiled-in does NOT mean enabled.
			//   Nothing else depends on XInputDevice, so absent this line it is never
			//   mounted. LiveLinkHub has the identical .uproject flag and lists
			//   XInputDevice in its own EnablePlugins for exactly this reason.
			//
			// NOTE: XInputDevice.uplugin's "SupportedPrograms" / Modules[].ProgramAllowList
			// are NOT the lever here and must not be edited to "fix" this. Those gates are
			// guarded by `TargetType == Program` (ModuleDescriptor.cs ~743,
			// ModuleDescriptor.cpp ~649, PluginManager.cpp ~2508) and this target is
			// Type = TargetType.Editor (so UE_EDITOR, not IS_PROGRAM) - they never fire.
			// Keeping the fix here also keeps it out of engine files, so an engine
			// resync cannot silently revert it.
			"XInputDevice",

			// --- Superset of bb3.uproject's Enabled=true plugins ----------------------
			// A show project (bb3.uproject) enables these; because this is a program
			// target with an explicit allowlist, every plugin the show needs at runtime
			// must be COMPILED INTO Theatre.exe here - otherwise the plugin manager can
			// mount the descriptor but the modules were never built and load fails / the
			// classes never register. Read verbatim from bb3.uproject (do not guess).
			"ModelingToolsEditorMode",
			"ChaosCachingUSD",
			"InterchangeOpenUSD",
			"USDMultiUser",
			"USDImporterMDL",
			"AnimationWarping",
			"CameraCalibration",
			// CameraCalibrationML pulls the NNE/ML inference stack (heavy transitive dep);
			// kept because bb3 enables it - flag for trimming if the show does not use it.
			"CameraCalibrationML",
			"ChaosVehiclesPlugin",
			"CustomDetailsView",
			"Mover",
			"MoverAnimNext",
			// MoverExamples is a content/example plugin bb3 enables; included so the
			// superset is complete (safe to drop if the show references none of it).
			"MoverExamples",
			"ChaosMover",
			"VirtualCamera",
			"VirtualCameraCore",

			// Companion-app VCam prerequisites (iPad/phone driving a cine camera):
			//   RemoteSession = the device connection + touch/transport; LiveLink = the
			//   ARKit tracking-data stream. Both are EnabledByDefault=false engine plugins,
			//   so this explicit program allowlist MUST list them or they never compile into
			//   Theatre.exe (descriptor-only enable fails to load at PreInit). Mirrored as
			//   hard requirements in Theatre.uplugin's Plugins[].
			//   NOTE: enabling != functional. VCam's device workflow still needs a live test
			//   in this editor-world shell (no PlayerController, EWorldType::Editor).
			//   RemoteSession is an Experimental plugin.
			"RemoteSession",
			"LiveLink",

			// Windows gamepad support. XInput is NOT built into FWindowsApplication any more -
			// FWindowsApplication::IsGamepadAttached() only iterates ExternalInputDevices, which
			// are created from IInputDeviceModule modular features on the first
			// PollGameDeviceState. The sole provider on Win64 is this plugin, and although it is
			// EnabledByDefault=true, its descriptor gates Programs via SupportedPrograms /
			// Modules[].ProgramAllowList - which listed ONLY LiveLinkHub. TheatreEditor is a
			// Program target, so the module was never built or registered here: zero external
			// input devices, gamepadAttached=0, and not one gamepad key or analog event ever
			// reached Slate (keyboard still worked - that is Win32 messages, not a plugin).
			// Requires the matching TheatreEditor entries added to
			// Engine/Plugins/Runtime/Windows/XInputDevice/XInputDevice.uplugin - an ENGINE file,
			// so re-apply both halves after any engine upgrade.
			"XInputDevice",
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
