// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Templates/SharedPointer.h"

struct FHitResult;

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
 * Transform gizmo modes, mirroring UE::Widget::EWidgetMode by VALUE.
 *
 * Mirrored rather than included because that enum lives in EditorFramework, and this header is shared
 * with the launcher via include-path-only (no link dependency) - pulling an editor module in here would
 * break that. The launcher static_asserts each value against the real enum
 * (FTheatreViewportService::GetGizmoMode), so a drift in engine ordering is a COMPILE error rather than
 * a silently-wrong gizmo.
 */
enum class ETheatreGizmoMode : int32
{
	None = -1,
	Translate = 0,
	TranslateRotateZ = 1,
	Mode2D = 2,
	Rotate = 3,
	Scale = 4,
};

/**
 * Space the transform gizmo's axes are drawn and dragged in, mirroring the two values of ECoordSystem
 * (UnrealWidgetFwd.h, EditorFramework) that Theatre offers. Mirrored for the same reason as
 * ETheatreGizmoMode, and static_asserted the same way in the launcher's TheatreViewportService.cpp.
 * Parent / Explicit space are deliberately not offered.
 */
enum class ETheatreGizmoCoordSpace : int32
{
	World = 0,
	Local = 1,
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

	/**
	 * DRAWER-TAB chip presentation. false -> a normal pill chip, packed from the start of its edge
	 * strip. true -> the chip renders as a drawer tab: CENTERED on its strip, flush against the
	 * window edge (so its far side reads as cut off by the window), with the corner radius applied
	 * only on the two corners facing INTO the interior. Purely presentation - the toggle wiring is
	 * identical either way.
	 */
	bool bDrawerChip = false;

	/**
	 * Text shown on a drawer tab in place of Label (e.g. "Click here or press 3 to expand the asset
	 * library"). Label is still the panel's short name and is used everywhere else. Ignored when
	 * bDrawerChip is false, and falls back to Label if left empty.
	 */
	FText CollapsedHint;

	/**
	 * true -> the chip is REMOVED from its strip while the panel is open, so the only affordances
	 * for closing are inside the panel itself (its "Hide" button) plus any keyboard shortcut. The
	 * chip returns the moment the panel closes. The panel stays REGISTERED throughout, so the
	 * cross-panel reserve math is unaffected by this purely visual gating.
	 *
	 * Set this only for a panel that actually ships an in-panel close affordance - otherwise the
	 * panel becomes impossible to collapse by mouse.
	 */
	bool bHideChipWhenOpen = false;

	/**
	 * false -> no chip is ever created for this panel, on any edge, in any open/closed state -- the
	 * panel is still registered and toggleable via SetDockPanelOpen/RegisterDockPanel's Id, just with
	 * no on-screen button of its own. Label/Icon/ChipEdge/ChipOrder/ChipWidth/ChipHeight/bDrawerChip/
	 * CollapsedHint/bHideChipWhenOpen are all ignored when this is false. Use when a panel is opened
	 * exclusively by some other affordance (e.g. an outliner row button) and a persistent toggle chip
	 * would be redundant chrome rather than a useful entry point.
	 */
	bool bRegisterChip = true;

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
	
	int VerticalDisplacement = 0;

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

	/**
	 * Keyboard key that toggles this panel open/closed, as an FKey NAME (e.g. "Three", "O").
	 * NAME_None for no shortcut.
	 *
	 * Passed as an FName rather than an FKey so this cross-boundary header stays free of an InputCore
	 * dependency; the launcher reconstructs FKey(ToggleKey) to compare. The chip dock handles it during
	 * BUBBLE key routing, so a focused text field (e.g. the Asset Library search box) still consumes
	 * the key first and typing is never hijacked.
	 *
	 * Two panels may share a key when they are mutually exclusive by mode (the Asset Library and the
	 * Timeline both use "Three"); only one is registered at a time, so there is nothing to disambiguate.
	 * If any panel's shortcut is advertised in its UI ("press 3", "Outliner (O)"), it must be set here
	 * or the label is a lie.
	 */
	FName ToggleKey;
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

	/**
	 * Add a widget to the ABSOLUTE topmost layer -- above even SetDockBlockingOverlay's slot.
	 * For transient, always-visible notifications (STheatreToast) that must never be hidden behind
	 * whatever currently owns the blocking-overlay slot (e.g. the Camera Console viewfinder, which
	 * covers the whole dock while open). Unlike SetDockBlockingOverlay this is NOT a single slot --
	 * multiple callers can each add their own widget, and none of them swallows input (the toast
	 * host itself is SelfHitTestInvisible), unlike the blocking overlay.
	 *
	 * BUG FIX: STheatreToast used to mount on the stock Level Editor viewport's own overlay, several
	 * Slate layers BELOW the chip dock's blocking-overlay slot. A toast fired while the Camera
	 * Console was open (e.g. its recording countdown) was therefore rendered, just invisibly, behind
	 * the console's full-viewport overlay -- it silently never appeared.
	 */
	virtual void AddTopmostOverlay(const TSharedRef<SWidget>& InWidget) = 0;

	/** Remove a previously added topmost overlay widget. */
	virtual void RemoveTopmostOverlay(const TSharedRef<SWidget>& InWidget) = 0;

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
	 * Open/close a registered dock panel without going through its chip. This is how a panel
	 * collapses ITSELF from a control inside its own content (e.g. the Asset Library / Timeline
	 * header "Hide" button), which is mandatory for any panel using
	 * FTheatreDockPanelDesc::bHideChipWhenOpen - its chip is gone while it is open, so the chip
	 * cannot be the way back. No-op for an unknown Id, or if no chip-dock is present.
	 */
	virtual void SetDockPanelOpen(FName Id, bool bOpen) = 0;

	/** Whether a registered dock panel is currently open. false for an unknown Id / no chip-dock. */
	virtual bool IsDockPanelOpen(FName Id) const = 0;

	/**
	 * How far an OPEN dock panel currently extends inward from its docking edge, in Slate units -
	 * i.e. the offset of its inner edge from that window edge, including any inset the launcher adds
	 * and any extra size a flush drawer gains. 0 if the panel is closed, unknown, self-sizing
	 * (PanelSize 0), or if no chip-dock is present.
	 *
	 * Exists so plugin-side chrome that must sit just beyond a panel (e.g. the Timeline's Media
	 * Panel, which floats above the Timeline drawer and has to stay put when that drawer collapses)
	 * can position itself WITHOUT mirroring the launcher's private layout constants. Query it per
	 * layout pass from a bound attribute rather than caching it - it changes as panels open/close.
	 */
	virtual float GetDockPanelEdgeExtent(FName Id) const = 0;

	/**
	 * The chip dock's STANDARD CHROME GAP in Slate units - the single spacing unit it separates
	 * floating panels from each other and from the window edges by.
	 *
	 * Exposed so plugin-side chrome can space itself IDENTICALLY to the dock instead of mirroring the
	 * launcher's private constant. Anything stacked between two dock panels (the Media Panel, which
	 * sits between the Timeline drawer and the Outliner column) must use this to stay equidistant:
	 * hard-coding 16 here would silently desynchronise the moment the dock is retuned. Returns 0 if
	 * no chip-dock is present.
	 */
	virtual float GetDockChromeGap() const = 0;

	/**
	 * How deeply dock chrome currently occupies Edge, whatever that chrome happens to be: the open
	 * panel docked there if any, otherwise the visible chip strip (e.g. a collapsed drawer tab). 0 if
	 * the edge is empty or no chip-dock is present.
	 *
	 * Prefer this over GetDockPanelEdgeExtent for chrome that must clear the edge WITHOUT caring which
	 * panel is registered - the bottom-left control row has to sit above the Asset Library in Set
	 * Design and the Timeline in Shot Design, and should not encode that mapping. Also reports a
	 * COLLAPSED drawer tab, so callers clear the tab instead of clipping its top edge.
	 */
	virtual float GetDockEdgeChromeExtent(ETheatreDockEdge Edge) const = 0;

	/**
	 * Mount a widget above EVERYTHING the chip dock hosts - viewport, panels and edge strips - or pass
	 * a null widget to clear it. Being topmost and hit-test visible, it also swallows mouse input to the
	 * whole UI.
	 *
	 * This is how a blocking in-window dialog is shown without a modal window: it is what the Theatre
	 * slow-task progress card uses. The input blocking matters as much as the z-order - while the game
	 * thread is blocked mid-load, a click reaching a chip or the mode switch could re-enter work that is
	 * already running. No-op if no chip-dock is present.
	 */
	virtual void SetDockBlockingOverlay(const TSharedPtr<SWidget>& InWidget) = 0;

	/**
	 * Whatever is currently mounted via SetDockBlockingOverlay, or null if the slot is empty. This is a
	 * SINGLE slot - last write wins - so two independent features that both want it (the Camera Console
	 * viewfinder and the Theatre slow-task progress scrim, which fires on USD stage loads/resyncs, e.g.
	 * activating/deactivating a take) can collide: whichever mounts second silently evicts the other,
	 * and clearing back to null forgets whoever was there before. A caller that is about to take the
	 * slot over (like the progress scrim) should snapshot this first and restore it afterward instead
	 * of clearing to null, so it doesn't permanently evict something else that happened to be showing.
	 */
	virtual TSharedPtr<SWidget> GetDockBlockingOverlay() const = 0;

	/**
	 * Register a momentary ACTION chip on an edge strip that fires OnClicked when pressed (no
	 * open/active state, unlike a toggle-panel chip or a mode chip). Used for one-shot commands
	 * the plugin surfaces on the chip dock (e.g. Save USD). No-op if no chip-dock is present.
	 * There is no matching Unregister: the launcher's chip dock has no chip-removal API and
	 * action chips live for the session (as the launcher's own W/E/R chips do).
	 */
	virtual void RegisterActionChip(FName Id, const FText& Label, const FSlateBrush* Icon, ETheatreDockEdge ChipEdge,
		int32 ChipOrder, float ChipWidth, float ChipHeight, FSimpleDelegate OnClicked) = 0;

	// --- Gizmo (widget) mode -----------------------------------------------------
	//
	// The transform gizmo lives on the launcher's FEditorViewportClient (Get/SetWidgetMode), so plugin
	// UI cannot reach it directly. Exposed as a plain int32 matching UE::Widget::EWidgetMode so this
	// cross-boundary header stays free of an UnrealEd dependency - see ETheatreGizmoMode below for the
	// values the plugin should use.
	//
	// Setting a mode here is EXACTLY equivalent to pressing W/E/R: the launcher already registers those
	// keys and its own W/E/R chips against the same client calls, so a toolbar built on this stays in
	// sync with the keyboard automatically. Reading it back is how an icon-only toolbar shows which mode
	// is active.

	/** Current gizmo mode as an ETheatreGizmoMode value. Returns Translate if no viewport is present. */
	virtual int32 GetGizmoMode() const = 0;

	/** Set the gizmo mode. No-op if no viewport is present. */
	virtual void SetGizmoMode(int32 InMode) = 0;

	/**
	 * The gizmo space the user CHOSE, as an ETheatreGizmoCoordSpace value (World if no viewport is present).
	 * This is the choice, not the effective space: Scale always works along the object's own axes, as in
	 * Unreal's level editor, whatever is chosen here. Shared by every Theatre viewport, kept for the session.
	 */
	virtual int32 GetGizmoCoordSpace() const = 0;

	/** Set the gizmo space (World / Local); anything else is treated as World. Same as Ctrl+`. No-op if no viewport. */
	virtual void SetGizmoCoordSpace(int32 InSpace) = 0;

	/**
	 * The viewport camera's current location + rotation (UE world space). False if no viewport is
	 * present, in which case the outputs are left untouched.
	 *
	 * Exists so plugin UI can create something AT THE CURRENT VIEW - the viewport toolbar's "add camera"
	 * spawns a USD camera matching what the user is looking at. The view transform lives on the
	 * launcher's FEditorViewportClient, so there is no other route to it from the plugin.
	 */
	virtual bool GetViewTransform(FVector& OutLocation, FRotator& OutRotation) const = 0;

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

	// --- Game View (PATH B: forwards to FEditorViewportClient::SetGameView/IsInGameView) ---

	/** Same toggle as the stock editor's "G" key: true hides editor-only visualization (camera
	 *  frustums/icons, volume wireframes, other gizmos) so the viewport reads as what the game
	 *  camera would actually see. false restores normal editor visualization. */
	virtual void SetGameView(bool bEnable) = 0;

	/** Whether the viewport is currently in Game View. */
	virtual bool IsInGameView() const = 0;

	/** Whether camera bodies (the editor-only camera mesh, EngineShowFlags.Cameras) are drawn, in every Theatre
	 *  viewport (main, PIP). Set Design shows them, Shot Design never does (UTheatreStatics::SetShotDesignModeFlag).
	 *  Applied per frame, so Game View on/off cannot bring them back. Default: visible. */
	virtual void SetCameraBodiesVisible(bool bVisible) = 0;

	/** The viewport helpers - light icons, camera bodies and camera frustums - on/off in every Theatre viewport (the
	 *  toolbar's Helpers toggle). Selection outlines and gizmos stay. Applied per frame like camera bodies; camera
	 *  bodies show only when both this and SetCameraBodiesVisible allow. Default: visible. */
	virtual void SetHelpersVisible(bool bVisible) = 0;
	virtual bool AreHelpersVisible() const = 0;

	/**
	 * Frame the viewport on the CURRENT EDITOR SELECTION - the same behaviour the F key gives, reusing
	 * the viewport's own focus implementation (which unions each selected actor's whole attachment
	 * subtree, because USD prims carry geometry on descendant components).
	 *
	 * Exists because the Outliner card is a chip-dock panel, i.e. a SIBLING of the viewport rather than
	 * a child of it, so a key pressed there never reaches the viewport's command list and F is dead.
	 * The Outliner binds F on its own command list and calls this. No-op if no viewport is present.
	 */
	virtual void FocusViewportOnSelection() = 0;

	/**
	 * Register a GLOBAL keyboard shortcut, handled by the chip dock (the root window content) so it
	 * fires regardless of which panel currently holds Slate focus. Idempotent per Id; re-registering an
	 * Id replaces it.
	 *
	 * WHY THIS EXISTS: binding a command on one panel's FUICommandList only works while THAT panel has
	 * focus. Ctrl+D bound on the Outliner tree fired for an Outliner selection and did nothing after a
	 * viewport click, because the key never reached the tree. The chip dock wraps the viewport AND hosts
	 * every panel, so an unhandled key from either bubbles up to it - one registration covers both.
	 *
	 * KeyName is an FKey name (e.g. "D"), so this header needs no InputCore dependency - the same
	 * approach FTheatreDockPanelDesc::ToggleKey uses. Handled during BUBBLE routing, so a focused text
	 * field consumes the key first and typing is never hijacked. No-op if no chip-dock is present.
	 */
	virtual void RegisterGlobalShortcut(FName Id, FName KeyName, bool bCtrl, bool bShift, bool bAlt,
		FSimpleDelegate OnPressed) = 0;

	// --- Drag-and-drop placement -------------------------------------------------

	/** Deproject a screen-space (absolute) cursor position into a world location on
	 *  the scene under the cursor (surface hit, else a default plane distance), using
	 *  the viewport's scene view. Returns false if the position is not over the
	 *  viewport or the scene view can't be built. */
	virtual bool GetDropWorldLocation(const FVector2D& ScreenSpacePosition, FVector& OutWorldLocation) const = 0;

	// --- Dock panel size -----------------------------------------------------------

	/** Change a registered panel's PanelSize (its height for a top/bottom bar) and re-lay the dock; panels pinned
	 *  against it follow. No-op for an unknown Id or with no chip-dock. */
	virtual void SetDockPanelSize(FName Id, float PanelSize) = 0;

	/** STRICT surface pick (doc 75 §7a OQ5, ruled option A). Same screen-to-viewport deprojection as
	 *  GetDropWorldLocation, but there is NO default-plane fallback: returns false when the cursor is not over the
	 *  viewport OR the ray hits nothing, so callers can never place something in mid-air. On true, OutHit holds the
	 *  hit actor, component, impact point and normal. Used by sit-socket placement (ADR 67 / R67-1), which needs the
	 *  real surface and its normal. Default returns false so a service without a scene can't fake a hit. */
	virtual bool PickSurface(const FVector2D& ScreenSpacePosition, FHitResult& OutHit) const { return false; }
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
