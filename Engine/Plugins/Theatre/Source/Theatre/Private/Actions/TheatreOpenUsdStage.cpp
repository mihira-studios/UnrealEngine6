// Fill out your copyright notice in the Description page of Project Settings.


#include "Actions/TheatreOpenUsdStage.h"

#include "USDStageActor.h"
#include "Statics/TheatreStageRefreshLibrary.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "Internationalization/Regex.h"
#include "Modules/ModuleManager.h"
#include "UsdWrappers/SdfLayer.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TheatreTransientAssetCache.h"
#include "Usd/TheatreSceneFormat.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"


bool FTheatreOpenUsdStage::Execute()
{
	if (UsdStagePath.IsEmpty() || !FPaths::FileExists(UsdStagePath))
	{
		UE_LOG(LogTemp, Error, TEXT("USD file not found"));
		return false;
	}

	if (!GEditor)
	{
		UE_LOG(LogTemp, Error, TEXT("GEditor is not available"));
	}

	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
	if (!EditorWorld)
	{
		UE_LOG(LogTemp, Error, TEXT("Editor World is not available"));
		return false;
	}

	//AUsdStageActor* UsdStage = nullptr;
	for (TActorIterator<AUsdStageActor> It(EditorWorld); It; ++It)
	{
		UsdStageActor = *It;
		break;
	}

	if (!UsdStageActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transactional;
		UsdStageActor = EditorWorld->SpawnActor<AUsdStageActor>(AUsdStageActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!UsdStageActor)
		{
			return false;
		}
		//UsdStageActor->SetRenderContext("mtlx");
		UsdStageActor->SetMaterialPurpose("full");
		// Render or proxy geometry, per the top bar's "Show proxies" toggle.
		UsdStageActor->SetPurposesToLoad(UTheatreStageRefreshLibrary::GetPreferredPurposesToLoad());
	}

	// Before any stage is loaded: generated assets go to the transient package, never to /Game (the show's Content in
	// Theatre.exe, where Save All is a keystroke away). See TheatreTransientAssetCache.h.
	TheatreTransientAssetCache::Apply(*UsdStageActor);

	// A scene root saved while inside a shot keeps that shot's lay layer above master (enter_shot adds it in memory,
	// exit_shot takes it out), and the shot's edits then shadow every Set Design edit to master. Outside a shot the
	// scene root never sublayers a shot, so drop any before opening. In memory: the layer is held here so the stage
	// opens this same object.
	UE::FSdfLayer SceneRoot;
	if (UsdStagePath.EndsWith(TEXT("_scene.usda")))
	{
		SceneRoot = UE::FSdfLayer::FindOrOpen(*UsdStagePath);
		if (SceneRoot)
		{
			const FRegexPattern LaySublayer(TEXT("_lay_v\\d+\\.usda$"));	// not *_lay_vNNN_edits.usda
			TArray<FString> SubLayers = SceneRoot.GetSubLayerPaths();
			const int32 Removed = SubLayers.RemoveAll([&LaySublayer](const FString& Path)
			{
				FRegexMatcher Matcher(LaySublayer, Path);
				return Matcher.FindNext();
			});
			if (Removed > 0)
			{
				SceneRoot.SetSubLayerPaths(SubLayers);
				UE_LOG(LogTemp, Warning, TEXT("Theatre: dropped %d stale shot sublayer(s) from %s"), Removed, *UsdStagePath);
			}
		}
	}

	// Opening a DIFFERENT scene while inside a shot: leave the shot properly first (exit_shot), before SetRootLayer's
	// OnPreStageChanged - the USD stage editor's save-dirty-layers prompt is bound there ahead of Theatre and would
	// otherwise offer the root in its Shot-mode form. Re-opening the loaded root is a SetRootLayer no-op; skip it.
	const UE::FUsdStage& LoadedStage = UsdStageActor->GetUsdStage();
	if (LoadedStage && !FPaths::IsSamePath(LoadedStage.GetRootLayer().GetRealPath(), UsdStagePath))
	{
		if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
			Timeline->LeaveShotBeforeStageChange(TEXT("another scene is being opened"));
		}
	}

	UsdStageActor->Modify();
	UsdStageActor->SetRootLayer(UsdStagePath);

	// Entry guard (Set Design - the form a freshly opened scene starts in - or Shot Design if that mode is on): a
	// scene root that was SAVED in Shot-mode form sublayers a shot's lay, so that shot's takes would play over the
	// whole scene. Strip it IN MEMORY (never saved, [shot-guard] warning + toast from Python) and put the
	// arrangement the mode expects back: exit_shot_design -> [master]; enter_shot_design -> [scene_clips, master].
	// Same guard enter_shot_design / exit_shot_design already run on mode switches. Clean roots cost nothing here.
	const UE::FUsdStage OpenedStage = UsdStageActor->GetUsdStage();
	if (OpenedStage && UTheatreStatics::IsSceneRootInShotForm(OpenedStage.GetRootLayer()))
	{
		const FString OpenedRootPath = UsdStageActor->RootLayer.FilePath;
		if (UTheatreStatics::IsShotDesignMode())
		{
			UTheatreStatics::EnterShotDesign(OpenedRootPath);
		}
		else
		{
			UTheatreStatics::ExitShotDesign(OpenedRootPath);
		}
	}

	// A sequence written by an older Theatre (scene format < current, doc 105): offer the upgrade. Once per sequence
	// per session; the notice's Upgrade button runs it (lead 2026-11-04: ask, no dry run).
	TheatreSceneFormat::OfferUpgradeIfOlder(UsdStageActor);

	return true;
}
