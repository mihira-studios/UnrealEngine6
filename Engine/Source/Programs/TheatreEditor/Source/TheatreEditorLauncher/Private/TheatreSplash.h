// Copyright Mihira Studios. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Theatre's own boot splash - a branded window we create, paint and destroy ourselves.
 *
 * The engine's native splash is suppressed with -NOSPLASH (appended to the command line handed to
 * GEngineLoop.PreInit) and this replaces it wholesale. See .crew/design/31-ADR-launcher-owned-splash.md
 * for why: the native GDI splash cannot center text, cannot express sub-pixel letter spacing, and its
 * font face/size are only changeable by editing Engine/Source/Runtime/ApplicationCore - and
 * FPreLoadScreenManager, the engine's supported alternative, is hard-gated off for editor targets
 * (PreLoadScreenManager.cpp:718 starts with !GIsEditor).
 *
 * THREADING. The window is created on, and pumped by, a dedicated thread - the same topology the engine's
 * own splash uses, and for the same reason: it keeps repainting while the GAME thread is blocked inside a
 * multi-second USD / Nanite / DDC call. This is also why a Slate-based screen cannot do this job; Slate is
 * driven by the very thread the splash exists to cover.
 *
 * Consequence for callers: SetStatus() is pushed FROM the game thread, so it must be called BEFORE each
 * long operation, never after. A status set after the fact never renders.
 *
 * Show() and Hide() must both be called from the game thread, and Show() must run before
 * GEngineLoop.PreInit.
 */
class FTheatreSplash
{
public:
	static FTheatreSplash& Get();

	/** Spawns the splash thread and shows the window. No-op if already shown, or if the art fails to load. */
	void Show();

	/** Destroys the window and joins the splash thread. Safe to call when not shown. */
	void Hide();

	/** Replaces the status line. Safe to call before Show() (the value is retained) or when not shown (no-op). */
	void SetStatus(const FText& InStatus);

	/**
	 * Announces a boot stage: sets the status line AND raises the progress bar's floor.
	 *
	 * InProgressFloor is a 0..1 fraction and only ever moves forward - the bar never goes backwards. Between
	 * stages the bar eases toward a bounded distance past the current floor and then stops, so it always
	 * shows liveness without claiming progress nobody has measured. Prefer this over SetStatus for the fixed
	 * points in the boot sequence; the same "call it BEFORE the long operation" rule applies.
	 */
	void SetStage(const FText& InStatus, float InProgressFloor);

	/**
	 * Raises the progress floor without touching the status line.
	 *
	 * For continuous signals inside a stage - the module-load counter during PreInit/Init - where the text
	 * should stay put but the bar has real work to report. Monotonic like SetStage. Safe to call at high
	 * frequency; sub-threshold moves are dropped.
	 */
	void SetProgress(float InProgressFloor);

	/** True between a successful Show() and a Hide(). */
	bool IsShown() const;

private:
	FTheatreSplash() = default;
};
