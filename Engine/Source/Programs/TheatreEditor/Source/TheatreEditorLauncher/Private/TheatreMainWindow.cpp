// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMainWindow.h"

#include "ITheatreAppCloseGuard.h"
#include "STheatreChipDock.h"
#include "STheatreViewport.h"
#include "TheatrePipController.h"
#include "TheatreVCamViewportSystem.h"
#include "TheatreViewportClient.h"
#include "TheatreViewportService.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/CoreMiscDefines.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "TheatreMainWindow"

FTheatreMainWindow& FTheatreMainWindow::Get()
{
	static FTheatreMainWindow Instance;
	return Instance;
}

void FTheatreMainWindow::Initialize()
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	// Make editor selection functional in this shell BEFORE anything selects. Binding the
	// element selection set onto GEditor's global actor/component selections is what makes
	// SelectActor/SelectComponent (used by both the viewport click path and the plugin's
	// outliner) actually register, and the proxy-push reconcile is what renders the selection
	// outline. Must precede LoadModule("TheatreEditor") so the plugin's outliner reconciliation
	// is live from the first pick.
	SelectionBridge.Initialize();

	CreateRootWindow();

	// Build the viewport, then wrap it in the reusable chip dock. The dock - not the bare
	// viewport - is the window content: it reserves a thin strip on each used edge for chips and
	// keeps the viewport + all panels inside the interior, so no panel can ever cover a chip
	// strip. The Outliner and Asset Library panels are supplied by the plugin through the bus.
	TSharedRef<STheatreViewport> ViewportRef = SNew(STheatreViewport);
	Viewport = ViewportRef;

	TSharedRef<STheatreChipDock> ChipDockRef = SNew(STheatreChipDock).Viewport(ViewportRef);
	ChipDock = ChipDockRef;
	RootWindow->SetContent(ChipDockRef);

	// Let the viewport defer panel-shortcut keys (3, O, ...) up to the dock instead of letting
	// SEditorViewport's command list claim them first. Set here rather than passed to SNew above
	// because the dock WRAPS the viewport, so it does not exist at the viewport's construction.
	ViewportRef->SetKeyClaimSource(ChipDockRef);

	// Stand up the viewport-handle bus and register it BEFORE loading the plugin, so the
	// plugin's StartupModule finds the service already available and can register its Outliner /
	// Asset Library dock panels + wire pilot/drag-drop against the launcher's viewport immediately.
	ViewportService = MakeShared<FTheatreViewportService>(ViewportRef, ChipDockRef);
	ViewportService->Register();

	// Give VCam a viewport it can actually target. Without this, VCam's built-in editor system looks for
	// a Level Editor SLevelViewport keyed "Viewport 1", finds none in this shell, and every output
	// provider fails with "Missing target viewport" - so the companion-app stream has nowhere to render.
	// Registered before the plugin loads, for the same reason as the service above: a VCam may be enabled
	// as soon as a stage opens.
	VCamViewportSystem = MakeShared<FTheatreVCamViewportSystem>(ViewportRef);
	VCamViewportSystem->Register();

	// Load the Theatre plugin's editor module so it mounts its panels + hooks. Loaded
	// dynamically by name - the launcher never statically links plugin modules (their DLLs
	// live in the plugin Binaries dir and would fail the OS loader at exe start; same reason
	// the USD module is loaded dynamically). LoadModule is idempotent if already up.
	if (FModuleManager::Get().LoadModule(TEXT("TheatreEditor")) == nullptr)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("Theatre shell: failed to load TheatreEditor plugin module; Theatre panels will be unavailable."));
	}

	// Camera PIP: previews the selected camera in an inset that closes when no camera is selected.
	// Created after the viewport exists so it can hang off the viewport + its client.
	//
	// RE-ENABLED 2026-09-28 (lead ruling, superseding the earlier "disable the preview camera appearing"):
	// PIPs are wanted everywhere EXCEPT while the Camera Console is open. The controller gates on the
	// stock ULevelEditorViewportSettings::bPreviewSelectedCameras flag, which the console already snapshots,
	// forces off on open and restores on close (FTheatreCameraConsoleModule::BeginConsolePilot /
	// RestoreConsolePilot) - so the plugin needs no new plumbing into this launcher.
	if (TSharedPtr<FTheatreViewportClient> MainClient = ViewportRef->GetTheatreViewportClient())
	{
		PipController = MakeUnique<FTheatrePipController>();
		PipController->Initialize(ViewportRef, MainClient.ToSharedRef(), ChipDockRef);
	}

	RootWindow->ShowWindow();
	constexpr bool bForceWindowToFront = true;
	RootWindow->BringToFront(bForceWindowToFront);
}

void FTheatreMainWindow::Shutdown()
{
	// Tear down the PIP first, while the viewport it overlays still exists.
	if (PipController.IsValid())
	{
		PipController->Shutdown();
		PipController.Reset();
	}

	// Unhook VCam before the viewport goes away, so nothing queries a dead widget.
	if (VCamViewportSystem.IsValid())
	{
		VCamViewportSystem->Unregister();
		VCamViewportSystem.Reset();
	}

	if (ViewportService.IsValid())
	{
		ViewportService->Unregister();
		ViewportService.Reset();
	}
	ChipDock.Reset();
	Viewport.Reset();
	RootWindow.Reset();

	// Unbind the selection set + clear proxy state last, after the plugin module and viewport
	// are gone, so nothing tries to select against a half-torn-down set.
	SelectionBridge.Shutdown();
}

TSharedRef<SWindow> FTheatreMainWindow::CreateRootWindow()
{
	FDisplayMetrics DisplayMetrics;
	FSlateApplication::Get().GetDisplayMetrics(DisplayMetrics);
	const float DPIScaleFactor = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(
		DisplayMetrics.PrimaryDisplayWorkAreaRect.Left,
		DisplayMetrics.PrimaryDisplayWorkAreaRect.Top);

	const FVector2D ClientSize(1280.0f * DPIScaleFactor, 800.0f * DPIScaleFactor);

	TSharedRef<SWindow> RootWindowRef = SNew(SWindow)
		.Title(LOCTEXT("WindowTitle", "Theatre"))
		.SupportsMaximize(true)
		.SupportsMinimize(true)
		.SizingRule(ESizingRule::UserSized)
		.AutoCenter(EAutoCenter::PreferredWorkArea)
		.ClientSize(ClientSize);

	RootWindow = RootWindowRef;

	constexpr bool bShowRootWindowImmediately = false;
	FSlateApplication::Get().AddWindow(RootWindowRef, bShowRootWindowImmediately);

	// Keep the global tab manager pointed at our window so the plugin's modal dialogs
	// (e.g. the "new stage" dialog) still resolve a parent window.
	FGlobalTabmanager::Get()->SetRootWindow(RootWindowRef);

	RootWindow->SetOnWindowClosed(FOnWindowClosed::CreateRaw(this, &FTheatreMainWindow::OnWindowClosed));
	// Every close (title-bar X, Alt+F4) asks the plugin first; see OnCloseRequested.
	RootWindow->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateRaw(this, &FTheatreMainWindow::OnCloseRequested));

	return RootWindowRef;
}

TSharedPtr<FTheatreViewportClient> FTheatreMainWindow::GetViewportClient() const
{
	if (Viewport.IsValid())
	{
		return Viewport->GetTheatreViewportClient();
	}
	return nullptr;
}

void FTheatreMainWindow::OnCloseRequested(const TSharedRef<SWindow>& Window)
{
	// The plugin's guards may prompt (e.g. unapplied scene edits) and keep the app open.
	if (!CanCloseTheatreApp())
	{
		return;
	}
	Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride());
	FSlateApplication::Get().RequestDestroyWindow(Window);
}

void FTheatreMainWindow::OnWindowClosed(const TSharedRef<SWindow>& Window)
{
	// Ask the engine to exit; the Tick loop in RunTheatreEditor observes
	// IsEngineExitRequested() and unwinds cleanly.
	RequestEngineExit(TEXT("Theatre main window closed"));
}

#undef LOCTEXT_NAMESPACE
