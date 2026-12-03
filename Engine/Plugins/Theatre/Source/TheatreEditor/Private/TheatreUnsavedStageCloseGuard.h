// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreAppCloseGuard.h"

class AUsdStageActor;

/**
 * Keeps unsaved stage edits from being lost on close (lead 2026-12-01, "yes, build it"). Theatre.exe's main window
 * never runs the stock editor's save-layers prompt (MainFrame's CanCloseEditor), so before this a quit inside the
 * autosave interval dropped every unsaved USD edit without a word.
 *
 * Dirty = UTheatreStatics::HasUnsavedStageChanges, the SAME test as the toolbar Save badge and autosave; Save =
 * UTheatreStatics::SaveStage, the same save. Skipped where SaveStage refuses (scene view, read-only stage). A save
 * that leaves the stage dirty keeps the app open.
 */
class FTheatreUnsavedStageCloseGuard : public ITheatreAppCloseGuard
{
public:
	/** The module's stage resolver and scene-view test, so the guard asks about the stage autosave would write. */
	FTheatreUnsavedStageCloseGuard(TFunction<AUsdStageActor*()> InResolveStageActor, TFunction<bool()> InIsSceneView);

	virtual bool CanCloseApp() override;

private:
	TFunction<AUsdStageActor*()> ResolveStageActor;
	TFunction<bool()> IsSceneView;
};
