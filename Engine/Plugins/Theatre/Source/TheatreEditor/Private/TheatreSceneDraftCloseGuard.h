// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreAppCloseGuard.h"

/**
 * Keeps unapplied scene edits from being lost on close: with a scene draft pending, asks to apply or discard it
 * first. Apply that fails part way keeps the app open with what is left in the draft.
 */
class FTheatreSceneDraftCloseGuard : public ITheatreAppCloseGuard
{
public:
	virtual bool CanCloseApp() override;
};
