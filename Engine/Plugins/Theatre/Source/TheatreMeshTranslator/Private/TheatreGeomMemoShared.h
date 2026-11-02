// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#if USE_USD_SDK

#include "CoreMinimal.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/timeCode.h"
#include "USDIncludesEnd.h"

class UStaticMesh;
struct FUsdSchemaTranslationContext;

/**
 * Shared memo primitives, defined in TheatreGeomMeshTranslator.cpp and reused by
 * TheatreGeomXformableTranslator.cpp.
 *
 * They are declared here rather than duplicated because the memo KEY CONTRACT must be byte-identical
 * across both hooks: the two translators intercept different levels of the same translation (one mesh
 * prim vs one collapsed subtree), and a divergence in how either builds a source identity or a
 * non-geometry digest would produce keys that silently disagree - the exact class of bug that yields a
 * wrong-mesh hit. One definition, two callers.
 */
namespace TheatreGeomMeshTranslatorImpl
{
	/** Appends "layerId\x1f assetLocalPath \x1f epoch" for one source spec. False => unstable layer, caller MUST miss. */
	bool AppendSpecIdentity(const pxr::SdfLayerHandle& Layer, const pxr::SdfPath& SpecPath, TArray<FString>& Out);

	/**
	 * Adds one prim's source-geometry identity by resolving the strongest opinion of each
	 * geometry-carrying attribute. False => a contributing layer is unstable, caller MUST miss.
	 * bRequireGeom demands at least one geometry attribute resolve.
	 */
	bool AddPrimGeomIdentity(const pxr::UsdPrim& Prim, const pxr::UsdTimeCode& TimeCode, bool bRequireGeom, TArray<FString>& Out);

	/**
	 * Content identity of a collapsed subtree, one entry per descendant (defined in
	 * TheatreGeomXformableTranslator.cpp; declared here so the key tests can drive it directly).
	 * False => no Gprim, or an array attribute resolves to an unstable layer; caller MUST miss.
	 */
	bool ResolveCollapsedSubtreeIdentity(const pxr::UsdPrim& RootPrim, const pxr::UsdTimeCode& TimeCode, const pxr::TfToken& MaterialPurpose, TArray<FString>& OutSources);

	/** The full non-geometry digest (conversion options + nanite inputs + cvars + collision + hash prefix). */
	FString BuildNonGeoDigest(const pxr::UsdPrim& UsdPrim, FUsdSchemaTranslationContext& Context);

	/** Rewrites InPath's OldBase prefix to NewBase. False if InPath is not OldBase or a descendant. */
	bool RebaseSlotPath(const FString& OldBase, const FString& NewBase, const FString& InPath, FString& OutPath);

	/** True if Path == Base or is a descendant of it. */
	bool IsUnderOrEqual(const FString& Path, const FString& Base);

	// NOTE: HasRenderableGeometry is NOT declared here - it already exists as a public static on
	// FTheatreGeomMeshTranslator. Use that; do not add a second definition.
}	 // namespace TheatreGeomMeshTranslatorImpl

#endif	  // #if USE_USD_SDK
