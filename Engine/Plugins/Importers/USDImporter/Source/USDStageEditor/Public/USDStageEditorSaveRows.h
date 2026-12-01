// Copyright Epic Games, Inc. All Rights Reserved.

// THEATRE: the save-prompt row predicate of SaveStageActorLayersForWorld (USDStageEditorModule.cpp), factored out
// header-only so it can be tested without the dialog. Theatre's anonymous session layer is runtime-only state (outliner
// visibility, mocap / Route previews, kinematic takes): it is never offered for saving and is left untouched (lead ruling
// 2026-11-30). An anonymous ROOT layer (memory-only stage) and every other layer keep the stock behaviour.

#pragma once

#include "UnrealUSDWrapper.h"
#include "UsdWrappers/SdfLayer.h"

namespace UE::UsdStageEditorModule::SaveRows
{
	/** True when the save prompt should offer UsedLayer. SessionLayer = that stage's UE::FUsdStage::GetSessionLayer(). */
	inline bool ShouldOfferLayerForSave(const UE::FSdfLayer& UsedLayer, const UE::FSdfLayer& SessionLayer)
	{
		// Stock rule: dirty, and not carrying the comment written while saving a memory-only stage (already saved).
		if (!UsedLayer.IsDirty() || UsedLayer.GetComment() == UnrealIdentifiers::LayerSavedComment)
		{
			return false;
		}
		return !(UsedLayer == SessionLayer && UsedLayer.IsAnonymous());
	}
}
