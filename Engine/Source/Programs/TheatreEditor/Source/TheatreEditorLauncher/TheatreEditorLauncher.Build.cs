// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

using UnrealBuildTool;


// The launch module for the Theatre program. Named ...Launcher (not just "Theatre")
// so it never collides with any engine/plugin module named "Theatre".
//
// The dependency set below is deliberately the same shape as
// LiveLinkHubLauncher.Build.cs: it is the module list required to drive
// FEngineLoop (PreInit/Init/Tick) plus the editor + Slate + viewport modules
// this program uses to build its own window and editor-world viewport.
public class TheatreEditorLauncher : ModuleRules
{
	public TheatreEditorLauncher(ReadOnlyTargetRules Target) : base(Target)
	{
		// LaunchEngineLoop dependencies (mirrors the stock Launch module needs).
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AssetRegistry",
				// UE 5.9: FEngineLoop::AppInit calls BuildSettings::GetLatestBuildSettingsVersion (stock Launch and
				// LiveLinkHubLauncher gained the same dependency in 5.9).
				"BuildSettings",
				"CinematicCamera",
				"Core",
				"CoreUObject",
				"DesktopPlatform",
				"Engine",
				"InputCore",
				"InstallBundleManager",
				"MediaUtils",
				"Messaging",
				"MoviePlayer",
				"MoviePlayerProxy",
				"ProfileVisualizer",
				"Projects",
				"PreLoadScreen",
				"PIEPreviewDeviceProfileSelector",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"TraceLog",
			}
		);

		// LaunchEngineLoop IncludePath dependencies.
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"Launch",
				"AutomationWorker",
				"AutomationController",
				"AutomationTest",
				"DerivedDataCache",
				"HeadMountedDisplay",
				"MRMesh",
				"SlateRHIRenderer",
				"SlateNullRenderer",
			}
		);

		// Editor dependencies. UnrealEd provides the editor engine as well as
		// SEditorViewport / FEditorViewportClient / FAssetEditorModeManager, which
		// are what let us render the editor world (EWorldType::Editor) directly.
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"PropertyEditor",
				"DerivedDataCache",
				"ToolWidgets",
				"TypedElementRuntime",
				"UnrealEd",
				// UEditorSubsystem's class: LeaveTheatreShotBeforeExit (TheatreEditorRun.cpp) looks the Theatre timeline
				// subsystem up through GEditor->GetEditorSubsystemBase, which takes a TSubclassOf<UEditorSubsystem>.
				"EditorSubsystem",
				// UViewportClickBehavior + FButtonBinding: the viewport client registers its own click
				// behavior so ctrl+click can out-prioritize the ITF gizmo's ctrl-drag indirect
				// manipulation on the press.
				"EditorInteractiveToolsFramework",
				// UInputRouter / UInputBehaviorSet / ULocalInputBehaviorSource - how that behavior is
				// published to the mode manager's input router.
				"InteractiveToolsFramework",
			}
		);

		// VCam viewport seam: the launcher IMPLEMENTS UE::VCamCore::IVCamViewportSystem (declared in the
		// VirtualCameraCore plugin) and registers it via IModularFeatures (Core) so VCam can target THIS
		// shell's STheatreViewport. VCam's built-in editor system resolves viewports through
		// GEditor->GetLevelViewportClients() + a Level Editor config key and hard-casts to SLevelViewport,
		// none of which exist here - see FTheatreVCamViewportSystem.
		//
		// INCLUDE-PATH ONLY, exactly like the ITheatreViewportService bus below: it gives the launcher the
		// header, NOT a link against VCamCore's DLL (which lives in the plugin's own Binaries dir and would
		// add a plugin import to Theatre.exe that fails the OS loader at start). The interface is
		// pure-abstract and the registry accessor is inline, so there is no VCamCore symbol to link.
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"VCamCore",
			}
		);

		// Viewport-handle bus: the launcher IMPLEMENTS ITheatreViewportService (declared in the
		// Theatre plugin's Theatre module) and registers it via IModularFeatures (Core) so the
		// dynamically loaded plugin can call the launcher's viewport ops. This is an INCLUDE-PATH
		// ONLY dependency: it gives the launcher the header, NOT a link against the plugin DLL, so
		// no plugin import is added to Theatre.exe (which would fail the OS loader). The interface
		// is pure-abstract, so there is no plugin symbol to link against in the first place.
		PrivateIncludePathModuleNames.Add("Theatre");

			// IMainFrameModule (pure-abstract interface): TheatreShellKeyGuard fetches MainFrame's global action list through
			// FModuleManager::GetModulePtr<IMainFrameModule> to unmap the Save All chords. Include path only - the module is
			// loaded by the engine itself, and GetModulePtr needs no link-time symbol from it.
			PrivateIncludePathModuleNames.Add("MainFrame");

		// NOTE: we deliberately do NOT statically depend on the USD plugin modules
		// (USDStage etc.). Those DLLs live in the plugin's Binaries dir, not next to
		// Theatre.exe, so a link-time import makes the OS loader fail before our code
		// runs ("cannot open UnrealEditor-USDStage.dll"). Instead we load the USD plugin
		// module dynamically at runtime and drive AUsdStageActor purely via reflection
		// (its SetRootLayer / GetGeneratedComponent are BlueprintCallable UFUNCTIONs).
		// This keeps the launcher's static link surface engine-only and upgrade-safe.

		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AutomationController",
					"AutomationTest",
					"AutomationWorker",
				});
		}

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			PrivateDependencyModuleNames.Add("UnixCommonStartup");
		}

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			// Provides the Agility SDK link symbols referenced by the Windows
			// entry point (guarded by D3D12_CORE_ENABLED).
			PrivateDependencyModuleNames.Add("AgilitySDK");
		}

		// ShortName shortens the intermediate obj path (Windows MAX_PATH mitigation).
		// It must be UNIQUE across the build: the Theatre plugin (now compiled in via the
		// EnablePlugins allowlist) already owns a module whose short name is "Theatre", so
		// this launcher uses a distinct short name to avoid the UBT short-name collision.
		ShortName = "TheatreApp";
	}
}
