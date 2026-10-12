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
#include "USDTypesConversion.h"

#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "UObject/SoftObjectPath.h"

#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primFlags.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usd/relationship.h"
#include "pxr/usd/usdGeom/gprim.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/subset.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdGeom/xformOp.h"
#include "pxr/usd/usdShade/material.h"
#include "pxr/usd/usdShade/materialBindingAPI.h"
#include "pxr/usd/usdShade/tokens.h"
#include "USDIncludesEnd.h"

namespace TheatreGeomMeshTranslatorImpl
{
	/**
	 * Content identity of an entire COLLAPSED SUBTREE: one entry per descendant (root excluded), so the
	 * key sees what the collapse bakes - not merely which source meshes it uses.
	 *
	 * The previous key held only the strongest spec of each Gprim's geometry arrays. For a blockout draft
	 * those all resolve to the shared kit layer, so two drafts with the same mix of kit parts collided
	 * whatever their sizes and positions, and the second root drew the first root's mesh (the 2026-10-08
	 * canal-block "open drawers"). Each entry now carries, mirroring what
	 * UsdGeomMeshImpl::RecursivelyCollapseChildMeshes reads:
	 *
	 *   - traversal ordinal + path relative to the root + type name: which part sits where, and sibling
	 *     order (slot order follows it). Relative, so the key stays prim-path independent and the same
	 *     draft placed N times still shares one key.
	 *   - the local transform, computed purpose, own `invisible` and resolved material - by VALUE.
	 *   - every other authored attribute: non-array ones by VALUE (cube size, ...); arrays
	 *     (points, topology, primvars, PointInstancer data) by strongest-spec identity + layer epoch, the
	 *     cheap encoding that lets every placement of one asset share a key.
	 *   - authored relationships by target paths.
	 *
	 * Why values and not specs for the light inputs: a spec identity carries its WHOLE LAYER's epoch. The
	 * outliner's visibility toggle force-authors `visibility` on every descendant into the shot's `edits`
	 * layer; spec-keying it would shift every such subtree's key on any later edit to `edits`, silently
	 * returning shot switches to full re-parses. A value only changes when the subtree's content does.
	 *
	 * Walks with UsdTraverseInstanceProxies, as the engine's collapse does - instanced parts are baked,
	 * so they must be keyed.
	 *
	 * Returns false if an array attribute's strongest spec lives on an anonymous/unstable layer, or if the
	 * subtree holds no Gprim. Fail-safe: no key, no record, a real parse - never a stale hit.
	 */
	bool ResolveCollapsedSubtreeIdentity(
		const pxr::UsdPrim& RootPrim,
		const pxr::UsdTimeCode& TimeCode,
		const pxr::TfToken& MaterialPurpose,
		TArray<FString>& OutSources)
	{
		constexpr TCHAR FieldSep = TEXT('\x1e');	// AppendSpecIdentity already uses \x1f inside a field

		const pxr::SdfPath RootPath = RootPrim.GetPath();
		int32 NumGprims = 0;
		int32 Ordinal = 0;
		TArray<FString> SpecIdentity;

		for (const pxr::UsdPrim& Descendant : pxr::UsdPrimRange(RootPrim, pxr::UsdTraverseInstanceProxies()))
		{
			// The root's own transform and visibility are not baked (the engine passes bSkipTransform /
			// bSkipVisibility for it); its material binding still reaches descendants via ComputeBoundMaterial.
			if (Descendant == RootPrim)
			{
				continue;
			}

			const bool bIsGprim = Descendant.IsA<pxr::UsdGeomGprim>();
			NumGprims += bIsGprim ? 1 : 0;

			TStringBuilder<512> Entry;
			Entry << Ordinal++;
			Entry.AppendChar(FieldSep) << UsdToUnreal::ConvertPath(Descendant.GetPath().MakeRelativePath(RootPath));
			Entry.AppendChar(FieldSep) << UsdToUnreal::ConvertToken(Descendant.GetTypeName());

			if (pxr::UsdGeomXformable Xformable{Descendant})
			{
				pxr::GfMatrix4d LocalTransform(1.0);
				bool bResetsXformStack = false;
				Xformable.GetLocalTransformation(&LocalTransform, &bResetsXformStack, TimeCode);
				Entry.AppendChar(FieldSep).Appendf(TEXT("xf=%llx%s"),
					static_cast<unsigned long long>(pxr::VtValue(LocalTransform).GetHash()),
					bResetsXformStack ? TEXT("!") : TEXT(""));
			}

			if (pxr::UsdGeomImageable Imageable{Descendant})
			{
				Entry.AppendChar(FieldSep) << TEXT("purpose=") << UsdToUnreal::ConvertToken(Imageable.ComputePurpose());

				// Only the prim's OWN `invisible` drops it from the bake (RecursivelyCollapseChildMeshes), so
				// key exactly that: an `inherited` left behind by an outliner hide/unhide is not a change.
				pxr::TfToken Visibility;
				if (Imageable.GetVisibilityAttr().Get(&Visibility, TimeCode) && Visibility == pxr::UsdGeomTokens->invisible)
				{
					Entry.AppendChar(FieldSep) << TEXT("invisible");
				}
			}

			if (bIsGprim || Descendant.IsA<pxr::UsdGeomSubset>())
			{
				const pxr::UsdShadeMaterial Bound = pxr::UsdShadeMaterialBindingAPI(Descendant).ComputeBoundMaterial(MaterialPurpose);
				Entry.AppendChar(FieldSep) << TEXT("mat=") << (Bound ? UsdToUnreal::ConvertPath(Bound.GetPath()) : FString());
			}

			for (const pxr::UsdAttribute& Attr : Descendant.GetAuthoredAttributes())
			{
				// Already folded into the local transform / visibility fields above.
				if (Attr.GetName() == pxr::UsdGeomTokens->xformOpOrder || Attr.GetName() == pxr::UsdGeomTokens->visibility
					|| pxr::UsdGeomXformOp::IsXformOp(Attr))
				{
					continue;
				}

				const FString AttrName = UsdToUnreal::ConvertToken(Attr.GetName());
				if (Attr.GetTypeName().IsArray())
				{
					const pxr::SdfPropertySpecHandleVector Stack = Attr.GetPropertyStack(TimeCode);
					if (Stack.empty())
					{
						continue;
					}
					SpecIdentity.Reset();
					if (!AppendSpecIdentity(Stack.front()->GetLayer(), Stack.front()->GetPath(), SpecIdentity))
					{
						return false;
					}
					Entry.AppendChar(FieldSep) << AttrName << TEXT("@") << SpecIdentity[0];
				}
				else
				{
					pxr::VtValue Value;
					if (Attr.Get(&Value, TimeCode))
					{
						Entry.AppendChar(FieldSep).Appendf(TEXT("%s=%llx"), *AttrName, static_cast<unsigned long long>(Value.GetHash()));
					}
				}
			}

			for (const pxr::UsdRelationship& Rel : Descendant.GetAuthoredRelationships())
			{
				pxr::SdfPathVector Targets;
				Rel.GetTargets(&Targets);
				Entry.AppendChar(FieldSep) << UsdToUnreal::ConvertToken(Rel.GetName()) << TEXT(">");
				for (const pxr::SdfPath& Target : Targets)
				{
					Entry << UsdToUnreal::ConvertPath(Target) << TEXT(",");
				}
			}

			OutSources.Emplace(Entry.ToView());
		}

		// A collapse root with no Gprims produces no mesh; nothing to memoize.
		return NumGprims > 0;
	}
}	 // namespace TheatreGeomMeshTranslatorImpl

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
	double ResolveMs = 0.0;	// [THEATRE-DIAG]
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim UsdPrim{Prim};

		if (UsdUtils::GetAppliedDrawMode(UsdPrim) != EUsdDrawMode::Default)
		{
			return false;	// bounds/cards instead of geometry - engine takes a different path
		}

		// Same token the engine's collapse passes as Options.MaterialPurpose (USDGeomXformableTranslator.cpp:243).
		pxr::TfToken MaterialPurposeToken = pxr::UsdShadeTokens->allPurpose;
		if (!Context->MaterialPurpose.IsNone())
		{
			MaterialPurposeToken = UnrealToUsd::ConvertToken(*Context->MaterialPurpose.ToString()).Get();
		}

		const double ResolveStartSeconds = FPlatformTime::Seconds();	// [THEATRE-DIAG]
		const bool bResolved = ResolveCollapsedSubtreeIdentity(UsdPrim, pxr::UsdTimeCode(Context->Time), MaterialPurposeToken, Inputs.SourceGeomIdentity);
		ResolveMs = (FPlatformTime::Seconds() - ResolveStartSeconds) * 1000.0;	// [THEATRE-DIAG]
		if (!bResolved)
		{
			UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo DISENGAGED prim=%s reason=unresolvable-source (real parse) resolveMs=%.3f"), *PrimPath.GetString(), ResolveMs);	// [THEATRE-DIAG]
			return false;
		}

		Inputs.NonGeoDigest = BuildNonGeoDigest(UsdPrim, *Context);
	}

	OutMemoKey = FTheatreGeomMeshMemoStore::ComputeMemoKey(Inputs);
	bOutMemoKeyValid = true;

	FTheatreGeomMeshMemoEntry Entry;
	if (!FTheatreGeomMeshMemoStore::Get().TryGet(OutMemoKey, Entry))
	{
		UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo MISS prim=%s key=%llu storeNum=%d sources=%d resolveMs=%.3f"),	// [THEATRE-DIAG]
			*PrimPath.GetString(), static_cast<unsigned long long>(OutMemoKey),	// [THEATRE-DIAG]
			FTheatreGeomMeshMemoStore::Get().Num(), Inputs.SourceGeomIdentity.Num(), ResolveMs);	// [THEATRE-DIAG]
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

	UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] subtree memo HIT prim=%s recordedPrim=%s resolveMs=%.3f -> COLLAPSED (no re-parse)"), *NewPrimPath, *Entry.RecordedPrimPath, ResolveMs);	// [THEATRE-DIAG]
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
