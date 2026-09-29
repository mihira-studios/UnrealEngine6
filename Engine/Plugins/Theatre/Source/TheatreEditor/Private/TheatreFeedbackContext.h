// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "FeedbackContextEditor.h"

class SWidget;
class STheatreProgressDialog;

/**
 * THEATRE'S SLOW-TASK PROGRESS DIALOG.
 *
 * Replaces the stock editor slow-task popup with a Theatre-styled one. Installed by
 * FTheatreEditorModule by swapping the global GWarn, and only when running inside the Theatre shell.
 *
 * Why this shape
 * --------------
 * There is NO sanctioned extension point for the stock dialog. UnrealEd's SSlowTaskWidget is a private
 * class inside FeedbackContextEditor.cpp with its layout written inline and exactly one style token
 * (FAppStyle "Brushes.Header"), so a style-level reskin achieves nothing and there is no factory or
 * delegate to intercept. The available levers were:
 *
 *   - Edit FeedbackContextEditor.cpp. Rejected: an engine file, so every resync silently reverts it
 *     (exactly how the XInputDevice gamepad regression happened).
 *   - Swap GWarn. Chosen: nothing in the engine downcasts GWarn to FFeedbackContextEditor*, so the
 *     swap is safe, and the code lives entirely in this plugin.
 *
 * We SUBCLASS FFeedbackContextEditor rather than FFeedbackContext so all the behaviour we do not care
 * about - log routing, YesNof, IsPlayingInEditor, the build-progress window - is inherited unchanged.
 * Only the three slow-task methods are overridden, and each calls the FFeedbackContext GRANDPARENT
 * rather than its direct base, which is what suppresses the stock window without losing the base
 * bookkeeping.
 *
 * Why an IN-WINDOW overlay and not a separate window
 * --------------------------------------------------
 * This first shipped as its own top-level window, mirroring the stock dialog. That cannot have rounded
 * corners: a top-level window's surface is unavoidably rectangular unless the window is per-pixel
 * transparent, and that path is compiled out of this engine build - SlateRHIRenderer.cpp guards it with
 * `#if ALPHA_BLENDED_WINDOWS`, a macro referenced twice and DEFINED NOWHERE. So the card was rounded
 * and the window behind it was not.
 *
 * It is therefore mounted as a full-window blocking overlay on the chip dock
 * (ITheatreViewportService::SetDockBlockingOverlay), where Theatre's own rounded panel chrome applies
 * normally. Two consequences that had to be handled explicitly rather than inherited:
 *
 *  - MODALITY. The stock dialog blocks input by being a modal window. The overlay is the dock's topmost
 *    slot and hit-test visible, so it swallows clicks to the entire UI instead. Without that, a click
 *    could reach a chip or the mode switch while the game thread is blocked mid-load and re-enter work
 *    already in flight.
 *  - PUMPING. The dialog only stays live because this context ticks Slate itself from inside
 *    ProgressReported. The stock guard ("tick only if our window is the active modal") does not apply,
 *    so it becomes "do not tick if some OTHER modal is up" - see TickSlateForProgress in the .cpp.
 */
class FTheatreFeedbackContext : public FFeedbackContextEditor
{
public:
	virtual void StartSlowTask(const FText& Task, bool bShowCancelButton = false) override;
	virtual void FinalizeSlowTask() override;
	virtual void ProgressReported(const float TotalProgressInterp, FText DisplayMessage) override;

	/**
	 * Overridden because the base's cancel flag is PRIVATE and is reset inside the base's
	 * StartSlowTask, which we deliberately do not call. Without our own flag the dialog would latch
	 * cancelled forever after the first cancellation.
	 */
	virtual bool ReceivedUserCancel() override;

private:
	void HandleUserCancel();

	/** The scrim handed to the dock. Held so FinalizeSlowTask knows there is something to clear. */
	TSharedPtr<SWidget> ProgressOverlay;
	TSharedPtr<STheatreProgressDialog> ProgressDialog;

	/**
	 * BUG FIX: ITheatreViewportService::SetDockBlockingOverlay is a single slot - last write wins. The
	 * Camera Console viewfinder also mounts itself there, and activating/deactivating a take (or any
	 * other USD stage resync) routes through GWarn -> this context's StartSlowTask, which used to
	 * unconditionally clear the slot to null in FinalizeSlowTask. That silently evicted the console for
	 * good: it never re-mounted itself, so its whole UI appeared to "vanish" the moment a take was
	 * selected, even though the console still believed itself open. Snapshotting whatever was already
	 * mounted before overwriting it with the scrim, and restoring exactly that (not null) afterward,
	 * fixes the collision without changing SetDockBlockingOverlay's single-slot contract. */
	TSharedPtr<SWidget> PreviouslyMountedOverlay;

	bool bCancelled = false;

	// [THEATRE-LOAD-TIMING] temporary: measuring the USD.GeneratePhysicsAssets=false win. Revert once
	// confirmed (or keep as a standing perf signal - user's call).
	double SlowTaskStartTime = 0.0;
	FText SlowTaskTitle;
};
