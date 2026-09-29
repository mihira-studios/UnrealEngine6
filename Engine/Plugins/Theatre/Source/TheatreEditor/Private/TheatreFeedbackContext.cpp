// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreFeedbackContext.h"

#include "Widgets/STheatreProgressDialog.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "ITheatreViewportService.h"
#include "Misc/SlowTask.h"
#include "RenderingThread.h"
#include "Widgets/Layout/SBorder.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreProgress, Log, All);

namespace
{
	/**
	 * Pump Slate so the progress card keeps painting while the game thread is blocked inside the slow
	 * task. Adapted from UnrealEd's private TickSlate (FeedbackContextEditor.cpp); the differences are
	 * deliberate, because we render an in-window OVERLAY rather than a modal window:
	 *
	 *  - The stock guard is "only tick if OUR window is the active modal". We have no modal, so the
	 *    equivalent is "do not tick if SOME OTHER modal is up" - ticking then would fight it. Without
	 *    any modal we are free to tick.
	 *  - EndFrame is still gated on Slate not already ticking, otherwise a slow task raised from an
	 *    OnPreTick handler double-begins the frame. The Tick itself is NOT gated, matching the stock
	 *    behaviour: a task that runs entirely inside a Slate tick would otherwise never repaint at all.
	 *  - The renderer Sync stops a burst of StatusUpdates queueing frames faster than they drain.
	 */
	void TickSlateForProgress()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		FSlateApplication& Slate = FSlateApplication::Get();
		if (Slate.GetActiveModalWindow().IsValid())
		{
			return; // a real modal owns the UI - leave it alone
		}

		const bool bWasTicking = Slate.IsTicking();

		Slate.Tick();

		if (!bWasTicking && GIsRHIInitialized)
		{
			ENQUEUE_RENDER_COMMAND(TheatreProgressEndFrame)(
				[](FRHICommandListImmediate& RHICmdList) { RHICmdList.EndFrame(); });
		}

		Slate.GetRenderer()->Sync();
	}
}

void FTheatreFeedbackContext::StartSlowTask(const FText& Task, bool bShowCancelButton)
{
	// GRANDPARENT, not FFeedbackContextEditor::StartSlowTask - that is what keeps the stock dialog from
	// being created while preserving the base scope-stack bookkeeping.
	FFeedbackContext::StartSlowTask(Task, bShowCancelButton);

	bCancelled = false;

	// [THEATRE-LOAD-TIMING] temporary: measuring the USD.GeneratePhysicsAssets=false win. Recorded before
	// the display-suppression guards below so it times the real task even if no dialog ever shows.
	SlowTaskStartTime = FPlatformTime::Seconds();
	SlowTaskTitle = Task;

	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService || !GEditor || !FSlateApplication::IsInitialized())
	{
		return;
	}

	FSlateApplication& Slate = FSlateApplication::Get();

	// Guards ported from the stock implementation, each for a real failure mode:
	//  - during a drag/drop, showing a blocking dialog re-enters the user's drag operation;
	//  - with a menu open, covering the UI leaves the menu orphaned above or below us;
	//  - CanDisplayWindows is false in headless/commandlet-ish states.
	if (Slate.IsDragDropping())
	{
		UE_LOG(LogTheatreProgress, Log, TEXT("[progress] suppressed: drag operation in progress"));
		return;
	}
	if (Slate.AnyMenusVisible())
	{
		UE_LOG(LogTheatreProgress, Log, TEXT("[progress] suppressed: a menu is open"));
		return;
	}
	if (!Slate.CanDisplayWindows())
	{
		return;
	}

	TSharedRef<STheatreProgressDialog> Dialog = SNew(STheatreProgressDialog)
		.Title(Task)
		.ShowCancelButton(bShowCancelButton)
		.OnCancelClicked(FSimpleDelegate::CreateRaw(this, &FTheatreFeedbackContext::HandleUserCancel));
	ProgressDialog = Dialog;

	// Full-window dimming scrim with the card centred. Default (hit-test visible) visibility is load
	// bearing: as the topmost slot it swallows every click, which is what replaces the modal window the
	// stock dialog needed. The card itself is rounded, and because this is an in-window overlay rather
	// than a top-level window the rounding actually shows - per-pixel window transparency is compiled
	// out of this engine build (#if ALPHA_BLENDED_WINDOWS in SlateRHIRenderer.cpp is never defined), so
	// a separate window could only ever have square corners.
	TSharedRef<SWidget> Scrim = SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Progress.Scrim"))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			Dialog
		];
	ProgressOverlay = Scrim;

	// BUG FIX (see PreviouslyMountedOverlay's comment): snapshot whoever already owns the slot -- most
	// often the Camera Console's SCameraConsoleViewfinder, since activating/deactivating a take routes
	// through here -- so FinalizeSlowTask can put it back instead of clearing to null and evicting it.
	PreviouslyMountedOverlay = ViewportService->GetDockBlockingOverlay();

	ViewportService->SetDockBlockingOverlay(Scrim);

	TickSlateForProgress();
}

void FTheatreFeedbackContext::FinalizeSlowTask()
{
	// [THEATRE-LOAD-TIMING] temporary: measuring the USD.GeneratePhysicsAssets=false win.
	UE_LOG(LogTheatreProgress, Log, TEXT("[THEATRE-LOAD-TIMING] \"%s\" took %.2fs"),
		*SlowTaskTitle.ToString(), FPlatformTime::Seconds() - SlowTaskStartTime);

	// Restore via the bus, re-queried rather than cached (see ITheatreViewportService): during teardown
	// the launcher may already be gone, in which case the dock owns nothing to clear/restore.
	if (ProgressOverlay.IsValid())
	{
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			// Restore whatever this task's scrim displaced (e.g. the console viewfinder), rather than
			// unconditionally nulling the slot -- see PreviouslyMountedOverlay's comment. Only restore
			// if the slot still holds OUR scrim: a nested/second slow task (or something else entirely)
			// may have since taken the slot over itself, and stomping that would be its own eviction bug.
			if (ViewportService->GetDockBlockingOverlay() == ProgressOverlay)
			{
				ViewportService->SetDockBlockingOverlay(PreviouslyMountedOverlay);
			}
		}
	}
	ProgressOverlay.Reset();
	PreviouslyMountedOverlay.Reset();
	ProgressDialog.Reset();

	FFeedbackContext::FinalizeSlowTask();
}

void FTheatreFeedbackContext::ProgressReported(const float TotalProgressInterp, FText DisplayMessage)
{
	if (!ProgressDialog.IsValid() || !FSlateApplication::IsInitialized())
	{
		return;
	}

	// CanDisplayWindows is comparatively slow, so - as the stock path does - only consult it once we
	// know there is actually something to draw.
	if (!FSlateApplication::Get().CanDisplayWindows())
	{
		return;
	}

	// DisplayMessage is the ROOT scope's message only - FFeedbackContext calls us with
	// ScopeStack.GetProgressFraction(0) and ScopeStack[0]->GetCurrentMessage(). The informative
	// sub-task text ("Cleaning up old assets") lives deeper in the stack, which is why the stock widget
	// reads the stack directly rather than using these arguments. Walk it here for the deepest
	// non-empty message below the root, and treat "none" as a real state (the subtitle hides).
	FText SubMessage;
	for (int32 Index = ScopeStack.Num() - 1; Index >= 1; --Index)
	{
		if (const FSlowTask* Scope = ScopeStack[Index])
		{
			const FText ScopeMessage = Scope->GetCurrentMessage();
			if (!ScopeMessage.IsEmpty())
			{
				SubMessage = ScopeMessage;
				break;
			}
		}
	}

	ProgressDialog->SetProgress(TotalProgressInterp, DisplayMessage, SubMessage);

	TickSlateForProgress();
}

bool FTheatreFeedbackContext::ReceivedUserCancel()
{
	return bCancelled;
}

void FTheatreFeedbackContext::HandleUserCancel()
{
	bCancelled = true;
	UE_LOG(LogTheatreProgress, Display, TEXT("[progress] user cancelled the running slow task"));
}
