// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class ITheatreViewportService;

/**
 * Shell modes (doc 74/66 §9A.2). Layout is the normal Set Design / Shot Design shell; Camera is the Camera
 * Console's full-viewport overlay (polled, see FTheatreEditorModule::TickConsoleVisibilityCoordination); Blocking is
 * FTheatreBlockingMode (explicit Enter/Exit). Camera and Blocking are mutually exclusive: the coordinator tick exits
 * Blocking the moment the console opens, so the two panel snapshots never nest.
 */
enum class ETheatreShellMode : uint8
{
	Layout,
	Blocking,
	Camera,
};

/**
 * The dock-panel half of a shell mode's Enter/Exit snapshot: whether the Outliner and the bottom dock (Timeline in
 * Shot Design, Asset Library in Set Design) were open, closed on entry and put back to EXACTLY that on exit - never
 * unconditionally open, since the user may already have had either closed.
 *
 * Extracted verbatim from the Camera Console branch of TickConsoleVisibilityCoordination so Camera and Blocking
 * share one implementation. The Media Panel overlay is not part of the snapshot: it is a derived-visibility
 * attribute (collapsed while a mode is active) with no open/closed state of its own.
 */
struct FTheatreShellPanelSnapshot
{
	bool bValid = false;
	bool bOutlinerWasOpen = false;
	bool bBottomDockWasOpen = false;
	/** Which bottom dock this snapshot captured (Timeline vs Asset Library); see Restore. */
	FName CapturedBottomDockId;

	/** The bottom dock that applies for the current shell sub-mode. */
	static FName GetBottomDockId(bool bTimelinePanelRegistered);

	/** Snapshot Outliner + bottom dock open state, then close both. */
	void CaptureAndHide(ITheatreViewportService& ViewportService, bool bTimelinePanelRegistered);

	/**
	 * Put each panel back to its snapshotted state and invalidate the snapshot.
	 *
	 * bSkipBottomDockIfSwitched: Camera passes false (it restores whichever bottom dock applies NOW, exactly as the
	 * code it was extracted from did). Blocking passes true: if Set/Shot Design flipped while the mode was up, the
	 * snapshotted dock is no longer the registered one, and the flip's own SetTimelinePanelVisible /
	 * SetAssetLibraryChipVisible already decided that dock's open state.
	 */
	void Restore(ITheatreViewportService& ViewportService, bool bTimelinePanelRegistered, bool bSkipBottomDockIfSwitched);
};
