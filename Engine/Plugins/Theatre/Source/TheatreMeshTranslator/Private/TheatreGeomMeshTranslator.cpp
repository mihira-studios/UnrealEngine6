// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshTranslator.h"

#if USE_USD_SDK

#include "TheatreGeomMeshMemoStore.h"
#include "TheatreGeomSourceEpochTracker.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "USDAssetCache3.h"
#include "USDAssetUserData.h"
#include "USDConversionUtils.h"
#include "USDDrawModeComponent.h"
#include "USDGeomMeshConversion.h"
#include "USDMemory.h"
#include "USDObjectUtils.h"
#include "USDPrimConversion.h"
#include "USDTypesConversion.h"

#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "StaticMeshResources.h"
#include "UObject/SoftObjectPath.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usdGeom/subset.h"
#include "pxr/usd/usdShade/materialBindingAPI.h"
#include "USDIncludesEnd.h"

namespace TheatreGeomMeshTranslatorImpl
{
	// --- Source-identity resolution (pre-parse; no geometry read) --------------------------------

	// Appends one canonical "layerId\x1f assetLocalPath \x1f epoch" identity for a single source spec.
	// FAIL-SAFE: returns false if the layer is anonymous or has no stable identifier — the caller must
	// then MISS (never serve, and never record, a hit keyed on a transient/per-drop layer identity).
	bool AppendSpecIdentity(const pxr::SdfLayerHandle& Layer, const pxr::SdfPath& SpecPath, TArray<FString>& Out)
	{
		if (!Layer || Layer->IsAnonymous())
		{
			return false;
		}
		const FString LayerId = UsdToUnreal::ConvertString(Layer->GetIdentifier());
		if (LayerId.IsEmpty())
		{
			return false;
		}
		const FString AssetLocalPath = UsdToUnreal::ConvertString(SpecPath.GetString());
		const uint64 Epoch = FTheatreGeomSourceEpochTracker::Get().GetLayerEpoch(LayerId);
		Out.Add(FString::Printf(TEXT("%s\x1f%s\x1f%llu"), *LayerId, *AssetLocalPath, static_cast<unsigned long long>(Epoch)));
		return true;
	}

	// Adds the SOURCE-geometry identity of one contributing prim by resolving the strongest opinion of
	// each geometry-carrying attribute (points / faceVertexIndices / faceVertexCounts for meshes,
	// indices for GeomSubsets). The strongest opinion of a geometry attribute lives in the SOURCE asset
	// layer at the ASSET-LOCAL path — that is the crux: it is identical for two prims that reference the
	// same asset (so the key collides -> cross-prim hit), yet becomes prim-specific the moment a stronger
	// layer overrides the geometry (a genuine per-prim geometry change -> no hit, correctly). We
	// deliberately do NOT use the prim's def spec: its strongest opinion is the referencing `over`/`def`
	// at the COMPOSED prim path, which would smuggle the prim path back into the key.
	//
	// Returns false only when a resolved spec's layer is unstable (caller must MISS). bRequireGeom
	// demands the main mesh resolve at least one geometry attribute; aux/LOD prims that carry none are
	// simply skipped (they contribute no baked geometry).
	bool AddPrimGeomIdentity(const pxr::UsdPrim& Prim, const pxr::UsdTimeCode& TimeCode, bool bRequireGeom, TArray<FString>& Out)
	{
		if (!Prim)
		{
			return true;	// an invalid aux prim contributes no geometry — safe to skip
		}

		static const pxr::TfToken GeomAttrTokens[] = {
			pxr::TfToken("points"),
			pxr::TfToken("faceVertexIndices"),
			pxr::TfToken("faceVertexCounts"),
			pxr::TfToken("indices"),	// UsdGeomSubset face membership
		};

		int32 NumResolved = 0;
		for (const pxr::TfToken& AttrToken : GeomAttrTokens)
		{
			if (pxr::UsdAttribute Attr = Prim.GetAttribute(AttrToken))
			{
				const pxr::SdfPropertySpecHandleVector Stack = Attr.GetPropertyStack(TimeCode);
				if (!Stack.empty())
				{
					if (!AppendSpecIdentity(Stack.front()->GetLayer(), Stack.front()->GetPath(), Out))
					{
						return false;
					}
					++NumResolved;
				}
			}
		}

		if (bRequireGeom && NumResolved == 0)
		{
			return false;	// a mesh with no resolvable geometry opinion is unresolvable
		}
		return true;
	}

	// Fills OutSources with the identities of every baked-geometry source contributing to Prim: the
	// mesh itself, its GeomSubset children, InfoCache-reported auxiliary prims (collision, etc.), and —
	// when interpreting LODs — the parent and its child prims. Over-inclusion only causes extra misses
	// (safe). Returns false if ANY contributing source is unresolvable (transient/anonymous layer) —
	// the caller must MISS.
	bool ResolveSourceGeomIdentity(
		const pxr::UsdPrim& UsdPrim,
		const UE::FSdfPath& PrimPath,
		FUsdSchemaTranslationContext& Context,
		TArray<FString>& OutSources)
	{
		const pxr::UsdTimeCode TimeCode(Context.Time);

		// Main mesh: must resolve at least one geometry opinion.
		if (!AddPrimGeomIdentity(UsdPrim, TimeCode, /*bRequireGeom*/ true, OutSources))
		{
			return false;
		}

		// GeomSubset material-bind partitions (same set the material parse reads); their face-membership
		// (`indices`) is baked geometry structure.
		for (const pxr::UsdGeomSubset& Subset : pxr::UsdShadeMaterialBindingAPI(UsdPrim).GetMaterialBindSubsets())
		{
			if (!AddPrimGeomIdentity(Subset.GetPrim(), TimeCode, /*bRequireGeom*/ false, OutSources))
			{
				return false;
			}
		}

		// Engine-declared auxiliary prims (collision meshes and anything else that must be read to
		// translate this mesh).
		if (Context.UsdInfoCache)
		{
			for (const UE::FSdfPath& AuxPath : Context.UsdInfoCache->GetAuxiliaryPrims(PrimPath))
			{
				UE::FUsdPrim AuxUePrim = Context.Stage.GetPrimAtPath(AuxPath);
				pxr::UsdPrim AuxPrim{AuxUePrim};
				if (!AddPrimGeomIdentity(AuxPrim, TimeCode, /*bRequireGeom*/ false, OutSources))
				{
					return false;
				}
			}
		}

		// Interpreted-LOD siblings: an edit to any LOD mesh must invalidate the combined asset.
		if (Context.bAllowInterpretingLODs && UsdUtils::IsGeomMeshALOD(UsdPrim))
		{
			pxr::UsdPrim Parent = UsdPrim.GetParent();
			if (Parent)
			{
				for (const pxr::UsdPrim& Child : Parent.GetChildren())
				{
					if (!AddPrimGeomIdentity(Child, TimeCode, /*bRequireGeom*/ false, OutSources))
					{
						return false;
					}
				}
			}
		}

		return OutSources.Num() > 0;
	}

	// --- Non-geometry digest (everything that affects the produced mesh but the geometry itself) ----

	FString BuildNonGeoDigest(const pxr::UsdPrim& UsdPrim, FUsdSchemaTranslationContext& Context)
	{
		// The engine's own asset-hash prefix. Empty when bShareAssetsForIdenticalPrims is true (so
		// identical source collides across prims -> cross-prim hit); SHA1(primPath+stage) when false
		// (so the key stops colliding cross-prim exactly when the engine would NOT share the mesh).
		const FString HashPrefix = UsdUtils::GetAssetHashPrefix(UsdPrim, Context.bShareAssetsForIdenticalPrims);

		// Nanite: cheap inputs. Triangle/slot counts are functions of the (already-keyed) source
		// geometry, so threshold + the per-prim override token fully determine the decision.
		FString NaniteOverrideToken;
		if (pxr::UsdAttribute NaniteOverride = UsdPrim.GetAttribute(UnrealIdentifiers::UnrealNaniteOverride))
		{
			pxr::TfToken Value;
			if (NaniteOverride.Get(&Value))
			{
				NaniteOverrideToken = UsdToUnreal::ConvertToken(Value);
			}
		}

		// CVars the engine folds into its mesh hash.
		static IConsoleVariable* NormalThresholdCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.MeshNormalRepairThreshold"));
		static IConsoleVariable* SkipTangentCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.SkipMeshTangentComputation"));
		static IConsoleVariable* EnableCollisionCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.EnableCollision"));
		const float NormalRepairThreshold = NormalThresholdCvar ? NormalThresholdCvar->GetFloat() : 1.0f;
		const bool bSkipTangent = SkipTangentCvar && SkipTangentCvar->GetBool();
		const bool bCvarCollision = EnableCollisionCvar && EnableCollisionCvar->GetBool();

		// Collision-shape inputs (the engine won't share meshes needing different collision).
		bool bPrimEnablesCollision = false;
		if (pxr::UsdAttribute CollEnabled = UsdPrim.GetAttribute(pxr::TfToken("physics:collisionEnabled")))
		{
			CollEnabled.Get(&bPrimEnablesCollision);
		}
		const int32 CollisionApprox = static_cast<int32>(UsdUtils::GetCollisionApproximationType(UsdPrim));

		// The engine hashes its full-fallback choice too (USDGeomMeshTranslator.cpp, THEATRE): a memo hit must not hand back a
		// mesh built with the other fallback after the CVar changes.
		static IConsoleVariable* FullFallbackCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.Nanite.FullFallbackForCollision"));
		const int32 FullFallback = FullFallbackCvar ? FullFallbackCvar->GetInt() : 0;

		// FString::Printf keeps float formatting deterministic and avoids TStringBuilder<<float ambiguity.
		return FString::Printf(
			TEXT("PREFIX=%s;TIME=%f;PURPOSE=%d;RCTX=%s;MPURP=%s;MERGE=%d;SUBDIV=%d;NANITETHRESH=%d;NANITEOVR=%s;")
			TEXT("NORMREPAIR=%f;SKIPTAN=%d;COLLCVAR=%d;FALLBACKCOLL=%d;PRIMCOLL=%d;COLLAPPROX=%d;FULLFB=%d;"),
			*HashPrefix,
			Context.Time,
			static_cast<int32>(Context.PurposesToLoad),
			*Context.RenderContext.ToString(),
			*Context.MaterialPurpose.ToString(),
			Context.bMergeIdenticalMaterialSlots ? 1 : 0,
			Context.SubdivisionLevel,
			Context.NaniteTriangleThreshold,
			*NaniteOverrideToken,
			NormalRepairThreshold,
			bSkipTangent ? 1 : 0,
			bCvarCollision ? 1 : 0,
			static_cast<int32>(Context.FallbackCollisionType),
			bPrimEnablesCollision ? 1 : 0,
			CollisionApprox,
			FullFallback);
	}

	// --- Prim-path rebasing for the cross-prim material-slot replay --------------------------------

	// True iff Path is Base or a strict descendant of Base (case-sensitive; USD paths are).
	bool IsUnderOrEqual(const FString& Path, const FString& Base)
	{
		if (Path.Equals(Base, ESearchCase::CaseSensitive))
		{
			return true;
		}
		return Path.StartsWith(Base, ESearchCase::CaseSensitive) && Path.Len() > Base.Len() && Path[Base.Len()] == TEXT('/');
	}

	// Rebases a source-geometry prim path from the recording prim's subtree onto NewBase. Returns false
	// if InPath is not under OldBase (so the caller cannot faithfully reproduce the slot map -> MISS).
	bool RebaseSlotPath(const FString& OldBase, const FString& NewBase, const FString& InPath, FString& OutPath)
	{
		if (InPath.Equals(OldBase, ESearchCase::CaseSensitive))
		{
			OutPath = NewBase;
			return true;
		}
		if (InPath.StartsWith(OldBase, ESearchCase::CaseSensitive) && InPath.Len() > OldBase.Len() && InPath[OldBase.Len()] == TEXT('/'))
		{
			OutPath = NewBase + InPath.RightChop(OldBase.Len());
			return true;
		}
		return false;
	}
}	 // namespace TheatreGeomMeshTranslatorImpl

bool FTheatreGeomMeshTranslator::HasRenderableGeometry(const UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return false;
	}

	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	if (!RenderData || RenderData->LODResources.Num() == 0)
	{
		return false;
	}

	const FStaticMeshLODResources& LOD0 = RenderData->LODResources[0];
	return LOD0.GetNumVertices() > 0 && LOD0.GetNumTriangles() > 0;
}

bool FTheatreGeomMeshTranslator::TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid)
{
	using namespace TheatreGeomMeshTranslatorImpl;

	OutMemoKey = 0;
	bOutMemoKeyValid = false;

	// [THEATRE-DIAG] THROWAWAY — gate attribution. Every eligibility gate below returns false SILENTLY,
	// so a run showing "CreateAssets ENTER" with zero HIT and zero DISENGAGED is uninterpretable: a
	// failed gate also leaves bMemoKeyValid false, which means nothing is ever RECORDED either, so the
	// memo can never warm and no hit is ever possible. This macro names the gate that actually fires.
#define THEATRE_MEMO_GATE_FAIL(Reason)                                                                  \
	do                                                                                                  \
	{                                                                                                   \
		UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo GATE-FAIL prim=%s reason=%s"),                \
			*PrimPath.GetString(), TEXT(Reason));                                                       \
		return false;                                                                                   \
	} while (0)

	// --- Side-effect-free eligibility gates -------------------------------------------------
	// We must NOT run any guard with side effects here (notably ShouldSkipInstance, which marks a
	// prototype as translated on the InfoCache). Instanced prims are excluded outright below, so we
	// never need it — and Super::CreateAssets still runs the full guard set on the fall-through path.
	if (!IsMeshPrim())
	{
		THEATRE_MEMO_GATE_FAIL("not-a-mesh-prim");
	}

	// Regular, non-instance prim only. GetPrototypePrimPath returns PrimPath for a non-instance prim;
	// anything else means an instance/prototype -> fall through to the real path. This also guarantees
	// the translated prim IS the mesh prim, so every material-slot source path is under PrimPath (the
	// rebasing invariant).
	if (GetPrototypePrimPath() != PrimPath)
	{
		THEATRE_MEMO_GATE_FAIL("instance-or-prototype");
	}

	if (!Context->UsdAssetCache || !Context->PrimLinkCache)
	{
		THEATRE_MEMO_GATE_FAIL("no-asset-or-primlink-cache");
	}

	UE::FUsdPrim Prim = GetPrim();
	if (!Prim)
	{
		THEATRE_MEMO_GATE_FAIL("no-prim");
	}

	// LOD + metadata collection cannot be faithfully reproduced cheaply on a hit (the engine collects
	// per-LOD-mesh metadata during the parse we are skipping), so we do not serve such a mesh from the
	// memo — it falls through to the real parse. Non-LOD metadata IS reproduced below.
	bool bParsedLODs = false;

	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim UsdPrim{Prim};
		if (!UsdPrim || UsdUtils::GetAppliedDrawMode(UsdPrim) != EUsdDrawMode::Default || UsdUtils::IsCollisionMesh(UsdPrim))
		{
			THEATRE_MEMO_GATE_FAIL("drawmode-or-collision-mesh");
		}

		bParsedLODs = Context->bAllowInterpretingLODs && UsdUtils::IsGeomMeshALOD(UsdPrim);
		if (bParsedLODs && Context->MetadataOptions.bCollectMetadata)
		{
			THEATRE_MEMO_GATE_FAIL("lod-with-metadata-collection");
		}
	}

	if (ShouldSkipSkinnablePrim())
	{
		THEATRE_MEMO_GATE_FAIL("skinnable-prim-skel-path");
	}

	// --- Memo key: source-geometry identity + non-geo digest --------------------------------
	FTheatreGeomMeshMemoKeyInputs Inputs;
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim UsdPrim{Prim};

		if (!ResolveSourceGeomIdentity(UsdPrim, PrimPath, *Context, Inputs.SourceGeomIdentity))
		{
			// A contributing source layer has no stable identity across drops (transient/flattened/
			// anonymous). Fail safe: no key, no record, a real parse — never a stale hit.
			UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo DISENGAGED prim=%s reason=unresolvable-source-layer (real parse, no stale hit)"), *PrimPath.GetString());	// [THEATRE-DIAG]
			return false;
		}

		Inputs.NonGeoDigest = BuildNonGeoDigest(UsdPrim, *Context);
	}

	OutMemoKey = FTheatreGeomMeshMemoStore::ComputeMemoKey(Inputs);
	bOutMemoKeyValid = true;

	FTheatreGeomMeshMemoEntry Entry;
	if (!FTheatreGeomMeshMemoStore::Get().TryGet(OutMemoKey, Entry))
	{
		// MISS: key is valid, so the caller reparses and records after the build completes.
		// [THEATRE-DIAG] THROWAWAY — logs the KEY and the store size. This is the discriminator between
		// the two failure modes that look identical from the outside: if the same prim misses on both the
		// Enter and Exit passes with a DIFFERENT key each time, the key is unstable across a layer-stack
		// change (epoch churn from the scene layer itself) and invalidation is the bug. If the key is the
		// SAME and storeNum is still 0, nothing is being recorded and the record path is the bug.
		UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo MISS prim=%s key=%llu storeNum=%d"),	// [THEATRE-DIAG]
			*PrimPath.GetString(), static_cast<unsigned long long>(OutMemoKey),	// [THEATRE-DIAG]
			FTheatreGeomMeshMemoStore::Get().Num());	// [THEATRE-DIAG]
		return false;
	}

	// --- HIT: resolve the already-built mesh ------------------------------------------------
	UStaticMesh* CachedMesh = Cast<UStaticMesh>(Context->UsdAssetCache->GetCachedAsset(Entry.PrefixedAssetHash));

	// BLOCKER-2 defensive belt (object identity). A re-entrant, SlowTask-pumped GC/eviction could swap
	// or drop the cache entry for this hash; verify GetCachedAsset returned the EXACT object we
	// recorded. If it is null or a different object, fall through to a real parse (which re-records).
	if (!CachedMesh || CachedMesh->GetUniqueID() != Entry.RecordedObjectId)
	{
		return false;
	}

	// Rebase the recorded prim's material-slot sources onto THIS prim BEFORE mutating anything, so a
	// non-reproducible slot map aborts the hit cleanly (no partial side effects).
	const FString NewPrimPath = PrimPath.GetString();
	TMap<int32, TArray<FString>> RebasedSlots;
	RebasedSlots.Reserve(Entry.SlotToSourcePrimPaths.Num());
	for (const TPair<int32, TArray<FString>>& SlotPair : Entry.SlotToSourcePrimPaths)
	{
		TArray<FString> Rebased;
		Rebased.Reserve(SlotPair.Value.Num());
		for (const FString& SourcePath : SlotPair.Value)
		{
			FString RebasedPath;
			if (!RebaseSlotPath(Entry.RecordedPrimPath, NewPrimPath, SourcePath, RebasedPath))
			{
				// Cannot faithfully reproduce the material-slot map for this prim. Do NOT serve an
				// incomplete slot map (silently-wrong material-override resolution) — real parse.
				return false;
			}
			Rebased.Add(MoveTemp(RebasedPath));
		}
		RebasedSlots.Add(SlotPair.Key, MoveTemp(Rebased));
	}

	// Reproduce ALL per-prim side effects the engine's bIsNew==false branch performs for a NEW prim,
	// via shared/public API + cached data — WITHOUT constructing the build task chain.
	const UE::FSdfPath LinkTargetPath = GetPrototypePrimPath();
	Context->PrimLinkCache->LinkAssetToPrim(LinkTargetPath, CachedMesh);

	if (UUsdMeshAssetUserData* UserData = UsdUnreal::ObjectUtils::GetOrCreateAssetUserData<UUsdMeshAssetUserData>(CachedMesh))
	{
		UserData->PrimPaths.AddUnique(NewPrimPath);

		// Prim-independent; identical for every prim sharing this mesh.
		if (Entry.PrimvarToUVIndex.Num() > 0)
		{
			UserData->PrimvarToUVIndex = Entry.PrimvarToUVIndex;
		}

		// The material-slot-source recording (RecordSourcePrimsForMaterialSlots), rebased onto this
		// prim. This is the correctness-critical replay: without it the shared mesh's
		// MaterialSlotToPrimPaths would be missing this prim -> wrong material-override resolution.
		for (const TPair<int32, TArray<FString>>& SlotPair : RebasedSlots)
		{
			TArray<FString>& Dest = UserData->MaterialSlotToPrimPaths.FindOrAdd(SlotPair.Key).PrimPaths;
			for (const FString& SourcePath : SlotPair.Value)
			{
				Dest.AddUnique(SourcePath);
			}
		}

		// Metadata (non-LOD path only; LOD+metadata already fell through above).
		if (Context->MetadataOptions.bCollectMetadata)
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::UsdPrim UsdPrim{Prim};
			UsdToUnreal::ConvertMetadata(
				UsdPrim,
				UserData,
				Context->MetadataOptions.BlockedPrefixFilters,
				Context->MetadataOptions.bInvertFilters,
				Context->MetadataOptions.bCollectFromEntireSubtrees);
		}
	}

	// [THEATRE-DIAG] THROWAWAY — the positive-collapse / cross-prim signal. If this fires, a re-parse
	// was served from the memo (no Super::CreateAssets, no engine [THEATRE-SPIKE] mesh= parse for it).
	UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo HIT prim=%s recordedPrim=%s -> COLLAPSED (no re-parse)"), *NewPrimPath, *Entry.RecordedPrimPath);	// [THEATRE-DIAG]

	return true;
}

void FTheatreGeomMeshTranslator::CreateAssets()
{
	// [THEATRE-DIAG] THROWAWAY — additive diagnostic. Kept SEPARATE from the engine [THEATRE-SPIKE]
	// logs (do NOT revert either). This log firing at all PROVES the Theatre translator won the LIFO
	// registry .Top() and is intercepting this prim's parse.
	UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] Theatre::CreateAssets ENTER prim=%s gameThread=%d"),	// [THEATRE-DIAG]
		*PrimPath.GetString(), (int)IsInGameThread());	// [THEATRE-DIAG]

	uint64 MemoKey = 0;
	bool bMemoKeyValid = false;

	if (TryCreateAssetsFromMemo(MemoKey, bMemoKeyValid))
	{
		// HIT: side effects reproduced, cached mesh reused, no build task chain constructed.
		return;
	}

	// MISS or ineligible: the real, correct engine path. This ENQUEUES the build task chain; the hash
	// does not exist until that chain completes, so we record at the completion boundary below.
	const int32 NumTasksBefore = Context->TranslatorTasks.Num();
	Super::CreateAssets();
	const bool bEnqueuedBuildChain = Context->TranslatorTasks.Num() > NumTasksBefore;

	if (bEnqueuedBuildChain)
	{
		// A real geometry parse was scheduled. Count it (deterministic test seam).
		FTheatreGeomMeshMemoStore::IncrementParseCounter();

		if (bMemoKeyValid)
		{
			// Append a record continuation onto the engine's own chain so it runs at the CompleteTasks
			// boundary, strictly after the mesh is built, linked and cached. A task returning false
			// drops its continuation, so this fires only when the build proceeds (bIsNew==true) — i.e.
			// exactly when a new hash is produced and the freshly built mesh's UUsdMeshAssetUserData
			// carries ONLY this prim's slot sources (clean to cache). When the asset cache already held
			// the mesh (bIsNew==false) the chain stops early and we simply do not memoize yet: safe.
			TSharedPtr<FUsdSchemaTranslatorTaskChain> Chain = Context->TranslatorTasks.Last();
			if (Chain.IsValid())
			{
				TSharedRef<FUsdSchemaTranslationContext> ContextRef = Context;
				const UE::FSdfPath LinkTargetPath = GetPrototypePrimPath();
				const FString RecordedPrimPath = PrimPath.GetString();
				const uint64 CapturedKey = MemoKey;

				Chain->Then(
					ESchemaTranslationLaunchPolicy::Sync,
					[ContextRef, LinkTargetPath, RecordedPrimPath, CapturedKey]() -> bool
					{
						if (!ContextRef->PrimLinkCache || !ContextRef->UsdAssetCache)
						{
							return true;
						}

						UStaticMesh* Mesh = ContextRef->PrimLinkCache->GetSingleAssetForPrim<UStaticMesh>(LinkTargetPath);
						// ZERO-GEOMETRY RECORD GUARD: never memoize a parse whose built mesh has no
						// renderable geometry. An early/incomplete parse must not be served later as a
						// hit on an empty mesh — skip it; the real parse runs on the next notice.
						if (!HasRenderableGeometry(Mesh))
						{
							return true;
						}

						const FString Hash = ContextRef->UsdAssetCache->GetHashForAsset(FSoftObjectPath(Mesh));
						if (Hash.IsEmpty())
						{
							return true;
						}

						FTheatreGeomMeshMemoEntry Entry;
						Entry.PrefixedAssetHash = Hash;
						Entry.RecordedObjectId = Mesh->GetUniqueID();
						Entry.RecordedPrimPath = RecordedPrimPath;

						if (UUsdMeshAssetUserData* UserData = UsdUnreal::ObjectUtils::GetOrCreateAssetUserData<UUsdMeshAssetUserData>(Mesh))
						{
							Entry.PrimvarToUVIndex = UserData->PrimvarToUVIndex;

							// Cache ONLY this prim's slot-source contribution (all paths must be under
							// the recording prim, which holds for the freshly built mesh). If any slot
							// source is outside this prim's subtree, the entry could not be faithfully
							// rebased for another prim — refuse to record it (safe: no speed-up).
							bool bAllUnderRecordingPrim = true;
							for (const TPair<int32, FUsdPrimPathList>& SlotPair : UserData->MaterialSlotToPrimPaths)
							{
								TArray<FString> ThisPrimsPaths;
								for (const FString& SourcePath : SlotPair.Value.PrimPaths)
								{
									if (TheatreGeomMeshTranslatorImpl::IsUnderOrEqual(SourcePath, RecordedPrimPath))
									{
										ThisPrimsPaths.Add(SourcePath);
									}
									else
									{
										bAllUnderRecordingPrim = false;
										break;
									}
								}
								if (!bAllUnderRecordingPrim)
								{
									break;
								}
								if (ThisPrimsPaths.Num() > 0)
								{
									Entry.SlotToSourcePrimPaths.Add(SlotPair.Key, MoveTemp(ThisPrimsPaths));
								}
							}

							if (bAllUnderRecordingPrim)
							{
								FTheatreGeomMeshMemoStore::Get().Record(CapturedKey, Entry);
							}
						}

						return true;
					});
			}
		}
	}
}

#endif	  // #if USE_USD_SDK
