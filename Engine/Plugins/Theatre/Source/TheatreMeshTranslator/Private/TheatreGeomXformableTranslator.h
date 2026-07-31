// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#if USE_USD_SDK

#include "CoreMinimal.h"
#include "USDGroomTranslator.h"

/**
 * COLLAPSED-SUBTREE PROBE (diagnostic).
 *
 * Why this exists: FTheatreGeomMeshTranslator registers for the "Mesh" schema, and on a real bb3 shot it
 * only ever saw 59 prims - all of them skinned, from 6 assets (baahu1/bhalla1/kattap1 + 3 chains) - while
 * the trace showed 97 `UsdToUnreal::ConvertMeshData` calls. The gap is COLLAPSING: the engine merges a
 * static subtree into ONE asset at the Xform above it (USDGeomXformableTranslator.cpp:513 - "we only
 * really collapse static meshes together right now"), so no per-Mesh translator is ever created for those
 * children. The static geometry that costs the 47s never passes through a Mesh translator at all.
 *
 * This probe registers on the "UsdGeomXformable" stack to find out what DOES come through there, so the
 * memo can eventually be placed at the level the work actually happens.
 *
 * WHY IT DERIVES FROM FUsdGroomTranslator, not FUsdGeomXformableTranslator: the registry picks
 * `Stack.Top()` UNCONDITIONALLY, with no fallback iteration (USDSchemaTranslator.cpp:57). The engine
 * already registers FUsdGroomTranslator on this exact stack (USDSchemasModule.cpp:75, unconditionally
 * under GIsEditor - NOT gated on the groom plugin). Registering a plain Xformable subclass on top would
 * therefore SILENTLY SHADOW the groom translator and break hair. Deriving from it keeps the whole chain
 * intact: FUsdGroomTranslator handles grooms and delegates everything else down to Xformable.
 */
class FTheatreGeomXformableTranslator : public FUsdGroomTranslator
{
public:
	using Super = FUsdGroomTranslator;
	using FUsdGroomTranslator::FUsdGroomTranslator;

	virtual void CreateAssets() override;

private:
	/**
	 * Attempts the memo hit for a COLLAPSED SUBTREE. Returns true iff the eligibility gates hold, the
	 * subtree's source identity resolved, an entry exists, and every per-prim side effect was
	 * faithfully reproduced. Returns false for ineligible / unresolvable / miss (all of which fall
	 * through to the real parse), setting OutMemoKey/bOutMemoKeyValid so the caller records after it.
	 */
	bool TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid);
};

#endif	  // #if USE_USD_SDK
