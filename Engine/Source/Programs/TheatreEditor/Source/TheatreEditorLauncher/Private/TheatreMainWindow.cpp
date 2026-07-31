// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMainWindow.h"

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
#include "UnrealWidgetFwd.h"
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

	// Launcher-owned chips: the W/E/R gizmo-mode radio group, wired to the viewport client.
	RegisterBuiltInChips();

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
	if (TSharedPtr<FTheatreViewportClient> MainClient = ViewportRef->GetTheatreViewportClient())
	{
		PipController = MakeUnique<FTheatrePipController>();
		PipController->Initialize(ViewportRef, MainClient.ToSharedRef(), ChipDockRef);
	}

	RootWindow->ShowWindow();
	constexpr bool bForceWindowToFront = true;
	RootWindow->BringToFront(bForceWindowToFront);
}

void FTheatreMainWindow::RegisterBuiltInChips()
{
	if (!ChipDock.IsValid() || !Viewport.IsValid())
	{
		return;
	}

	// Weak ref to the viewport client so the chip lambdas never keep it alive. The gizmo mode
	// lives on FEditorViewportClient (GetWidgetMode/SetWidgetMode) - clicking a chip sets the mode
	// exactly as the W/E/R keys do (SEditorViewport binds those keys to the same SetWidgetMode),
	// and each chip's active state is POLLED from GetWidgetMode(), so the group stays highlighted
	// in sync when the mode is changed by a keypress rather than a click.
	TWeakPtr<FTheatreViewportClient> WeakClient = Viewport->GetTheatreViewportClient();

	auto MakeModeActive = [WeakClient](UE::Widget::EWidgetMode Mode)
	{
		return TAttribute<bool>::CreateLambda([WeakClient, Mode]()
		{
			TSharedPtr<FTheatreViewportClient> Client = WeakClient.Pin();
			return Client.IsValid() && Client->GetWidgetMode() == Mode;
		});
	};
	auto MakeSetMode = [WeakClient](UE::Widget::EWidgetMode Mode)
	{
		return FSimpleDelegate::CreateLambda([WeakClient, Mode]()
		{
			if (TSharedPtr<FTheatreViewportClient> Client = WeakClient.Pin())
			{
				Client->SetWidgetMode(Mode);
			}
		});
	};

	// W/E/R on the LEFT edge (vertical strip), below the Outliner chip (which the plugin registers
	// on the left edge at order 10). Compact equal-width chips form the mutually-exclusive group.
	constexpr float ModeW = 44.f;
	constexpr float ModeH = 34.f;
	ChipDock->AddModeChip(FName("GizmoTranslate"), ETheatreDockEdge::Left, /*Order*/ 20,
		NSLOCTEXT("Theatre", "GizmoW", "W"), nullptr,
		MakeModeActive(UE::Widget::WM_Translate), MakeSetMode(UE::Widget::WM_Translate), ModeW, ModeH);
	ChipDock->AddModeChip(FName("GizmoRotate"), ETheatreDockEdge::Left, /*Order*/ 21,
		NSLOCTEXT("Theatre", "GizmoE", "E"), nullptr,
		MakeModeActive(UE::Widget::WM_Rotate), MakeSetMode(UE::Widget::WM_Rotate), ModeW, ModeH);
	ChipDock->AddModeChip(FName("GizmoScale"), ETheatreDockEdge::Left, /*Order*/ 22,
		NSLOCTEXT("Theatre", "GizmoR", "R"), nullptr,
		MakeModeActive(UE::Widget::WM_Scale), MakeSetMode(UE::Widget::WM_Scale), ModeW, ModeH);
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

void FTheatreMainWindow::OnWindowClosed(const TSharedRef<SWindow>& Window)
{
	// Ask the engine to exit; the Tick loop in RunTheatreEditor observes
	// IsEngineExitRequested() and unwinds cleanly.
	RequestEngineExit(TEXT("Theatre main window closed"));
}

#undef LOCTEXT_NAMESPACE
