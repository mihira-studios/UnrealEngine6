// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGeomXformableTranslator.h"

#if USE_USD_SDK

#include "TheatreGeomMemoShared.h"
#include "TheatreGeomMeshMemoStore.h"
#include "TheatreGeomMeshTranslator.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "USDAssetCache3.h"
#include "USDAssetUserData.h"
#include "USDConversionUtils.h"
#include "USDDrawModeComponent.h"   // EUsdDrawMode
#include "USDMemory.h"
#include "USDObjectUtils.h"

#include "Engine/StaticMesh.h"
#include "UObject/SoftObjectPath.h"

#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usdGeom/gprim.h"
#include "pxr/usd/usdGeom/subset.h"
#include "pxr/usd/usdShade/materialBindingAPI.h"
#include "USDIncludesEnd.h"

namespace
{
	/**
	 * Source-geometry identity of an entire COLLAPSED SUBTREE.
	 *
	 * The mesh-level resolver keys one mesh prim plus its aux; this keys every Gprim the collapse root
	 * merges, because the produced asset is a function of all of them - an edit to any single child must
	 * shift the key. Uses the SAME per-spec encoding (TheatreGeomMeshTranslatorImpl::AddPrimGeomIdentity)
	 * so the two hooks cannot drift apart on what "source identity" means.
	 *
	 * Returns false if ANY contributing source is unresolvable (anonymous/transient layer). Fail-safe:
	 * no key, no record, a real parse - never a stale hit.
	 */
	bool ResolveCollapsedSubtreeIdentity(
		const pxr::UsdPrim& RootPrim,
		const pxr::UsdTimeCode& TimeCode,
		TArray<FString>& OutSources)
	{
		using namespace TheatreGeomMeshTranslatorImpl;

		int32 NumGprims = 0;
		for (const pxr::UsdPrim& Descendant : pxr::UsdPrimRange(RootPrim))
		{
			if (!Descendant.IsA<pxr::UsdGeomGprim>())
			{
				continue;
			}
			++NumGprims;

			// bRequireGeom=false: a Gprim with no resolvable geometry opinion contributes no baked
			// geometry and is simply skipped, matching the mesh-level aux treatment.
			if (!AddPrimGeomIdentity(Descendant, TimeCode, /*bRequireGeom*/ false, OutSources))
			{
				return false;
			}

			// GeomSubset face membership is baked geometry structure, so it belongs in the key.
			for (const pxr::UsdGeomSubset& Subset : pxr::UsdShadeMaterialBindingAPI(Descendant).GetMaterialBindSubsets())
			{
				if (!AddPrimGeomIdentity(Subset.GetPrim(), TimeCode, /*bRequireGeom*/ false, OutSources))
				{
					return false;
				}
			}
		}

		// A collapse root with no Gprims produces no mesh; nothing to memoize.
		return NumGprims > 0 && OutSources.Num() > 0;
	}
}	 // namespace

bool FTheatreGeomXformableTranslator::TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid)
{
	using namespace TheatreGeomMeshTranslatorImpl;

	OutMemoKey = 0;
	bOutMemoKeyValid = false;

	// --- Eligibility ------------------------------------------------------------------------
	// ONLY asset-collapse roots. A non-collapsing Xform produces no mesh asset of its own, and the
	// groom/geometry-cache translators above us handle their own prims - we must not intercept those.
	if (!CollapsesChildren(ECollapsingType::Assets))
	{
		return false;
	}

	if (!Context->UsdAssetCache || !Context->PrimLinkCache)
	{
		return false;
	}

	UE::FUsdPrim Prim = GetPrim();
	if (!Prim)
	{
		return false;
	}

	// The collapsed asset is linked to the prototype path; if that is not this prim we are an
	// instance/prototype and the rebasing invariant (all slot sources under PrimPath) does not hold.
	if (GetPrototypePrimPath() != PrimPath)
	{
		return false;
	}

	FTheatreGeomMeshMemoKeyInputs Inputs;
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim UsdPrim{Prim};

		if (UsdUtils::GetAppliedDrawMode(UsdPrim) != EUsdDrawMode::Default)
		{
			return false;	// bounds/cards instead of geometry - engine takes a different path
		}

		if (!ResolveCollapsedSubtreeIdentity(UsdPrim, pxr::UsdTimeCode(Context->Time), Inputs.SourceGeomIdentity))
		{
			UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo DISENGAGED prim=%s reason=unresolvable-source (real parse)"), *PrimPath.GetString());	// [THEATRE-DIAG]
			return false;
		}

		Inputs.NonGeoDigest = BuildNonGeoDigest(UsdPrim, *Context);
	}

	OutMemoKey = FTheatreGeomMeshMemoStore::ComputeMemoKey(Inputs);
	bOutMemoKeyValid = true;

	FTheatreGeomMeshMemoEntry Entry;
	if (!FTheatreGeomMeshMemoStore::Get().TryGet(OutMemoKey, Entry))
	{
		UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo MISS prim=%s key=%llu storeNum=%d sources=%d"),	// [THEATRE-DIAG]
			*PrimPath.GetString(), static_cast<unsigned long long>(OutMemoKey),	// [THEATRE-DIAG]
			FTheatreGeomMeshMemoStore::Get().Num(), Inputs.SourceGeomIdentity.Num());	// [THEATRE-DIAG]
		return false;
	}

	// --- HIT ---------------------------------------------------------------------------------
	UStaticMesh* CachedMesh = Cast<UStaticMesh>(Context->UsdAssetCache->GetCachedAsset(Entry.PrefixedAssetHash));

	// Object-identity belt: a re-entrant GC/eviction could have swapped or dropped the cache entry for
	// this hash. If it is not the exact object we recorded, fall through to a real parse.
	if (!CachedMesh || CachedMesh->GetUniqueID() != Entry.RecordedObjectId)
	{
		return false;
	}

	// Rebase the recorded root's material-slot sources onto THIS root BEFORE mutating anything, so a
	// non-reproducible slot map aborts the hit cleanly with no partial side effects.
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
				return false;	// incomplete slot map would mean wrong material-override resolution
			}
			Rebased.Add(MoveTemp(RebasedPath));
		}
		RebasedSlots.Add(SlotPair.Key, MoveTemp(Rebased));
	}

	// Reproduce the per-prim side effects the engine's bIsNew==false branch performs, without building.
	Context->PrimLinkCache->LinkAssetToPrim(PrimPath, CachedMesh);

	if (UUsdMeshAssetUserData* UserData = UsdUnreal::ObjectUtils::GetOrCreateAssetUserData<UUsdMeshAssetUserData>(CachedMesh))
	{
		UserData->PrimPaths.AddUnique(NewPrimPath);

		if (Entry.PrimvarToUVIndex.Num() > 0)
		{
			UserData->PrimvarToUVIndex = Entry.PrimvarToUVIndex;
		}

		for (const TPair<int32, TArray<FString>>& SlotPair : RebasedSlots)
		{
			TArray<FString>& Dest = UserData->MaterialSlotToPrimPaths.FindOrAdd(SlotPair.Key).PrimPaths;
			for (const FString& SourcePath : SlotPair.Value)
			{
				Dest.AddUnique(SourcePath);
			}
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo HIT prim=%s recordedPrim=%s -> COLLAPSED (no re-parse)"), *NewPrimPath, *Entry.RecordedPrimPath);	// [THEATRE-DIAG]
	return true;
}

void FTheatreGeomXformableTranslator::CreateAssets()
{
	// [THEATRE-DIAG] THROWAWAY — collapse-root attribution. The trace showed
	// UsdToUnreal::ConvertGeomMeshSubtree with count 26, matching exactly the 26 collapse roots this
	// logs on a bb3 sq01 recompose; each merges its child Gprims and drives the ConvertMeshData work
	// (97 calls, ~7m CPU) that the Mesh-schema hook never sees.
	const bool bCollapsesAssets = CollapsesChildren(ECollapsingType::Assets);
	if (bCollapsesAssets)
	{
		UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] Xformable::CreateAssets prim=%s collapsesAssets=1"), *PrimPath.GetString());	// [THEATRE-DIAG]
	}

	uint64 MemoKey = 0;
	bool bMemoKeyValid = false;

	if (TryCreateAssetsFromMemo(MemoKey, bMemoKeyValid))
	{
		// HIT: side effects reproduced, cached mesh reused, no build task chain constructed.
		return;
	}

	// MISS or ineligible: the real engine path. This ENQUEUES the build chain; the hash does not exist
	// until that chain completes, so record at the completion boundary below.
	const int32 NumTasksBefore = Context->TranslatorTasks.Num();
	Super::CreateAssets();
	const bool bEnqueuedBuildChain = Context->TranslatorTasks.Num() > NumTasksBefore;

	if (!bEnqueuedBuildChain || !bMemoKeyValid)
	{
		return;
	}

	FTheatreGeomMeshMemoStore::IncrementParseCounter();

	// Append a record continuation so it runs at the CompleteTasks boundary, strictly after the mesh is
	// built, linked and cached. A task returning false drops its continuation, so this fires only when
	// the build actually proceeded (a new hash was produced).
	TSharedPtr<FUsdSchemaTranslatorTaskChain> Chain = Context->TranslatorTasks.Last();
	if (!Chain.IsValid())
	{
		return;
	}

	TSharedRef<FUsdSchemaTranslationContext> ContextRef = Context;
	const UE::FSdfPath LinkTargetPath = PrimPath;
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

			// Never memoize a parse whose built mesh has no renderable geometry - an early/incomplete
			// parse must not later be served as a hit on an empty mesh.
			if (!FTheatreGeomMeshTranslator::HasRenderableGeometry(Mesh))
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

				// Cache ONLY this root's slot-source contribution, by FILTERING to paths under this root -
				// NOT by rejecting the entry when a foreign path is present.
				//
				// The mesh-level translator rejects on any foreign path, and that is precisely why the
				// highest-value assets never recorded: a SHARED mesh legitimately accumulates slot sources
				// from every prim using it. Measured on bb3 sq01 - the 11 bantrc trees all compute the
				// same (correct) key, but by the time this continuation runs at the CompleteTasks
				// boundary, the engine's bIsNew==false branch has already appended bantrc2..11's paths to
				// the shared mesh. The recording prim then sees 10 "foreign" paths and refused, so the 11
				// trees (55 Gprims) plus gclmpd1/gclmpe1/ficutc1/ficutc2 - the biggest subtrees in the
				// scene - could never be memoized. Filtering keeps the guarantee that matters (we only
				// ever cache and rebase OUR OWN contribution) without being defeated by sharing.
				//
				// The real invariant is retained below: every slot must contribute at least one path from
				// under this root. A slot with none could not be faithfully rebased onto another root, so
				// the entry is refused - that is the case the original guard was actually protecting.
				bool bEverySlotReproducible = true;
				for (const TPair<int32, FUsdPrimPathList>& SlotPair : UserData->MaterialSlotToPrimPaths)
				{
					TArray<FString> ThisPrimsPaths;
					for (const FString& SourcePath : SlotPair.Value.PrimPaths)
					{
						if (TheatreGeomMeshTranslatorImpl::IsUnderOrEqual(SourcePath, RecordedPrimPath))
						{
							ThisPrimsPaths.Add(SourcePath);
						}
					}

					if (ThisPrimsPaths.Num() == 0)
					{
						bEverySlotReproducible = false;
						break;
					}

					Entry.SlotToSourcePrimPaths.Add(SlotPair.Key, MoveTemp(ThisPrimsPaths));
				}

				if (bEverySlotReproducible)
				{
					FTheatreGeomMeshMemoStore::Get().Record(CapturedKey, Entry);
					UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo RECORD prim=%s key=%llu slots=%d"), *RecordedPrimPath, static_cast<unsigned long long>(CapturedKey), Entry.SlotToSourcePrimPaths.Num());	// [THEATRE-DIAG]
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo RECORD-REFUSED prim=%s key=%llu reason=slot-with-no-local-source"), *RecordedPrimPath, static_cast<unsigned long long>(CapturedKey));	// [THEATRE-DIAG]
				}
			}

			return true;
		});
}

#endif	  // #if USE_USD_SDK
