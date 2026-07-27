// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Templates/SharedPointer.h"

class SWidget;
class AActor;
struct FSlateBrush;

/**
 * The four window edges a chip strip / dock panel can attach to. Shared by the plugin (which
 * registers panels) and the launcher's chip-dock (which hosts them), so it lives in this
 * cross-boundary header.
 */
enum class ETheatreDockEdge : uint8
{
	Top,
	Bottom,
	Left,
	Right
};

/**
 * Describes a dockable panel the plugin wants the launcher's chip-dock to host, plus the toggle
 * chip that opens/closes it. The panel CONTENT (a Slate widget) is passed separately because it
 * must be built inside the plugin DLL (e.g. the asset library is created through the plugin's
 * per-DLL FSlateWidgetRegistry, which the launcher cannot call).
 */
struct FTheatreDockPanelDesc
{
	/** Stable id (chip + panel). Used to toggle / unregister. */
	FName Id;

	/** Chip label (shown on the edge strip). */
	FText Label;

	/** Optional chip icon (a style brush owned by the plugin; must outlive the session). */
	const FSlateBrush* Icon = nullptr;

	/** Which edge strip the toggle chip sits on. */
	ETheatreDockEdge ChipEdge = ETheatreDockEdge::Bottom;

	/** Left-to-right (or top-to-bottom) order of the chip within its strip. Lower = earlier. */
	int32 ChipOrder = 0;

	/** Chip button size in Slate units (passed to the chip factory). */
	float ChipWidth = 120.f;
	float ChipHeight = 34.f;

	/** Which interior edge the panel expands from. */
	ETheatreDockEdge PanelEdge = ETheatreDockEdge::Left;

	/**
	 * true  -> the panel takes an opaque slice off its edge, shrinking the viewport (e.g. the
	 *          full-width Asset Library strip; the viewport ends above it).
	 * false -> the panel floats over the interior, aligned to its edge, viewport unchanged
	 *          (e.g. the Outliner left column floating over the 3D view).
	 * Either way the panel is confined to the interior and can never cover a chip strip.
	 */
	bool bDisplaceViewport = false;

	/** Stretch across the perpendicular axis (e.g. a full-width bottom strip). */
	bool bFullSpan = false;

	/** Launcher wraps the content in an opaque, padded, rounded strip card matching the chrome. */
	bool bWrapInStrip = false;

	/** Slice thickness (width for Left/Right, height for Top/Bottom). 0 => content self-sizes. */
	float PanelSize = 0.f;

	/**
	 * Extra space this panel's content occupies beyond PanelSize on the perpendicular-facing
	 * side (e.g. a child that floats above a bottom panel's own top edge). Added to this panel's
	 * contribution in the chip dock's cross-panel reserve/occupancy math (EdgeReserve/
	 * EdgeOccupancy) so a perpendicular float (e.g. the left Outliner column) clears it too,
	 * without changing this panel's own rendered PanelSize.
	 */
	float ExtraOverflow = 0.f;

	/** Open on registration (matches the target chrome, which shows both panels open). */
	bool bInitiallyOpen = false;
};

/**
 * THE VIEWPORT-HANDLE BUS (launcher <-> plugin contract).
 *
 * Problem this solves
 * -------------------
 * The Theatre.exe launcher (module TheatreEditorLauncher, statically linked INTO the
 * exe) owns the concrete viewport widget (STheatreViewport) and its client
 * (FTheatreViewportClient). The studio Theatre plugin (a set of DLLs loaded at
 * runtime) needs viewport services from it - mount an overlay, pilot the camera,
 * resolve a drop location. Neither side may statically link the other:
 *   - The launcher must NOT link any plugin DLL: those DLLs live in the plugin's
 *     Binaries dir, not beside Theatre.exe, so an import entry makes the OS loader
 *     fail before main() runs.
 *   - A plugin DLL cannot link the launcher: it is an .exe, not an import library.
 *
 * A plain global "bus" singleton has no valid home (whichever binary defines it, the
 * other can't reach it without the forbidden link), and a header-only singleton hits
 * the function-local-static trap (each DLL gets its own empty copy - the bug that
 * previously broke FSlateWidgetRegistry cross-DLL).
 *
 * Mechanism
 * ---------
 * We broker through IModularFeatures, which lives in Core.dll (linked by BOTH sides
 * and a single process-wide instance). The launcher implements this pure-abstract
 * interface on a concrete object and RegisterModularFeature()s it after building the
 * viewport; the plugin looks it up by feature name and calls through the vtable. The
 * only compile-time coupling is this header: the plugin owns it (it lives in the
 * Theatre module, which every consuming plugin module already depends on), and the
 * launcher reaches it via include-path-only (PrivateIncludePathModuleNames += "Theatre"),
 * which adds NO link dependency and therefore NO DLL import. Virtual dispatch across the
 * module boundary is ABI-safe because both sides are built from the same source in the
 * same target.
 *
 * Lifetime: the implementation is owned by the launcher's main window and is valid for
 * the whole session. Plugin code must re-query GetTheatreViewportService() at each use
 * (never cache the pointer) so it degrades to a no-op if the launcher is absent (e.g.
 * the plugin loaded inside the stock editor) or during teardown.
 */
class ITheatreViewportService : public IModularFeature
{
public:
	/** Stable feature name used for register/lookup. Process-global FName value. */
	static FName GetFeatureName()
	{
		static const FName Name(TEXT("TheatreViewportService"));
		return Name;
	}

	virtual ~ITheatreViewportService() = default;

	// --- Overlay mounting (viewport-only shell + floating panels) ---------------

	/** Add a Slate widget to the viewport's overlay (on top of the 3D view). The
	 *  caller owns alignment/padding by wrapping its widget; make empty regions
	 *  SelfHitTestInvisible so viewport navigation still receives the mouse. */
	virtual void AddViewportOverlay(const TSharedRef<SWidget>& InWidget, int32 ZOrder = INDEX_NONE) = 0;

	/** Remove a previously added overlay widget. */
	virtual void RemoveViewportOverlay(const TSharedRef<SWidget>& InWidget) = 0;

	// --- Chip-dock panels (edge-docked chips + collision-proof panels) -----------
	//
	// The launcher hosts a reusable chip-dock around the viewport: a thin reserved strip on each
	// used edge holds "chips", and toggle chips open/close panels that expand only into the
	// interior (never over a strip). The launcher owns the framework and registers its own chips
	// (e.g. the W/E/R gizmo-mode radio group); the plugin registers panels whose content it must
	// build in its own DLL, via the calls below. If no chip-dock is present (e.g. loaded outside
	// Theatre.exe) these are no-ops.

	/** Register a toggle chip bound to a dockable panel. Idempotent per Id. */
	virtual void RegisterDockPanel(const FTheatreDockPanelDesc& Desc, const TSharedRef<SWidget>& PanelContent) = 0;

	/** Remove a previously registered dock panel + its chip. */
	virtual void UnregisterDockPanel(FName Id) = 0;

	/**
	 * Register a momentary ACTION chip on an edge strip that fires OnClicked when pressed (no
	 * open/active state, unlike a toggle-panel chip or a mode chip). Used for one-shot commands
	 * the plugin surfaces on the chip dock (e.g. Save USD). No-op if no chip-dock is present.
	 * There is no matching Unregister: the launcher's chip dock has no chip-removal API and
	 * action chips live for the session (as the launcher's own W/E/R chips do).
	 */
	virtual void RegisterActionChip(FName Id, const FText& Label, const FSlateBrush* Icon, ETheatreDockEdge ChipEdge,
		int32 ChipOrder, float ChipWidth, float ChipHeight, FSimpleDelegate OnClicked) = 0;

	// --- Camera pilot (PATH B: reimplemented on FTheatreViewportClient) ----------

	/** Lock the viewport view to follow InActor's camera each tick (drives view
	 *  location/rotation/FOV from the actor's UCameraComponent). Also snaps to it now. */
	virtual void SetPilotActor(AActor* InActor) = 0;

	/** Stop following; the view stays where it is. */
	virtual void ClearPilotActor() = 0;

	/** The actor currently being piloted, or nullptr. */
	virtual AActor* GetPilotActor() const = 0;

	/** Frame the viewport on InActor's world bounds (does not enter pilot). */
	virtual void FrameActor(AActor* InActor) = 0;

	// --- Drag-and-drop placement -------------------------------------------------

	/** Deproject a screen-space (absolute) cursor position into a world location on
	 *  the scene under the cursor (surface hit, else a default plane distance), using
	 *  the viewport's scene view. Returns false if the position is not over the
	 *  viewport or the scene view can't be built. */
	virtual bool GetDropWorldLocation(const FVector2D& ScreenSpacePosition, FVector& OutWorldLocation) const = 0;
};

/**
 * Fetch the launcher-provided viewport service, or nullptr if none is registered.
 * Inline + stateless (only reads IModularFeatures in Core), so it is safe to call from
 * any module without a link dependency and without a cross-DLL static hazard.
 */
inline ITheatreViewportService* GetTheatreViewportService()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	const FName FeatureName = ITheatreViewportService::GetFeatureName();
	if (ModularFeatures.IsModularFeatureAvailable(FeatureName))
	{
		return &ModularFeatures.GetModularFeature<ITheatreViewportService>(FeatureName);
	}
	return nullptr;
}
