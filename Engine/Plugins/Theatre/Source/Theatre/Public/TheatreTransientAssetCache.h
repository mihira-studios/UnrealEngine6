// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;
class UUsdAssetCache3;

/**
 * THE ASSET CACHE OF THEATRE'S STAGE ACTORS: TRANSIENT, NEVER /Game.
 *
 * Left to the engine, a stage actor with no cache gets IUsdClassesModule::GetAssetCacheForProject(): a persistent
 * /Game/UsdAssetCache asset whose AssetDirectory is /Game/UsdAssets. Every mesh / material / skeleton the stage
 * translates then becomes its own standalone /Game package, marked dirty (USDAssetCache3.cpp, GetOrCreateCachedAsset).
 * In Theatre.exe /Game is the SHOW's Content (the launcher's B1 remount), and the engine's Save All is live there
 * (MainFrame's unhandled-key handler: Ctrl+Shift+S, Ctrl+Alt+Shift+S "Choose Files to Save" - measured 2026-11-30), so
 * one keystroke away sat hundreds of generated packages that would be written into the show's Content.
 *
 * A cache outered to the transient package puts every asset in /Engine/Transient with RF_Transient: never dirty, never
 * saved, gone with the session. Reuse inside the session is unchanged - lookups are by content hash either way (the
 * engine's own non-editor path, GetAssetCacheForProject with !GIsEditor, is exactly this) - and so is the mesh memo
 * (TheatreMeshTranslator), which resolves through the same cache.
 *
 * Applied where Theatre spawns its stage actors (FTheatreOpenUsdStage, the Generate preview). A stage actor made
 * outside Theatre (the stock USD Stage editor, a script) keeps the engine default.
 */
namespace TheatreTransientAssetCache
{
	/** A new cache outered to the transient package. Owned by whoever references it (the stage actor's AssetCache UPROPERTY). */
	THEATRE_API UUsdAssetCache3* Create();

	/** True when Cache lives in the transient package (its assets then do too). False for null. */
	THEATRE_API bool IsTransient(const UUsdAssetCache3* Cache);

	/**
	 * Gives StageActor a fresh transient cache unless it already has one. Call BEFORE SetRootLayer. Refuses (false, logged)
	 * when a stage is already loaded with a persistent cache: swapping then would leave the loaded components on the old
	 * cache's assets and re-translate everything into the new one on the next load.
	 */
	THEATRE_API bool Apply(AUsdStageActor& StageActor);
}
