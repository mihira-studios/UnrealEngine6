// Copyright Mihira Visual Labs Pvt Ltd.

// FTheatreUsdPrimSource — the only USD-coupled ITheatreVmPrimSource implementation
// (migration step 3). Owns the two ADR-08 cost mitigations that step 2's RebuildTree ran
// un-memoized:
//   - the ancestral-payload composition-query filter is HOISTED (one Filter object per
//     source) and its per-child result CACHED by path, so the reconcile path runs the
//     query once per child per drain (hoisted from TheatreUsdPrimViewModel.cpp:159-182);
//   - resolved visibility is MEMOIZED by path, replacing per-node ComputeVisibility
//     inheritance walks with one cached parent probe per node.
// Sources are created per drain (see CreateTheatreUsdPrimSource), so both caches are
// coherent snapshots of that drain's reads — no cross-drain invalidation to get wrong.

#include "TheatreVmPrimSource.h"

#include "TheatreVmReconciler.h"	// LogTheatreVm, TheatreVmPaths

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "USDMemory.h"
#include "USDSetUtils.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primCompositionQuery.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/camera.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "USDIncludesEnd.h"

namespace
{
	class FTheatreUsdPrimSource final : public ITheatreVmPrimSource
	{
	public:
		explicit FTheatreUsdPrimSource(const UE::FUsdStage& InStage)
			: Stage(InStage)
		{
			FScopedUsdAllocs UsdAllocs;
			PayloadFilter.arcTypeFilter = pxr::UsdPrimCompositionQuery::ArcTypeFilter::Payload;
			PayloadFilter.dependencyTypeFilter = pxr::UsdPrimCompositionQuery::DependencyTypeFilter::Ancestral;
		}

		virtual bool ReadPrim(FStringView Path, FPrimRead& Out) const override
		{
			FScopedUsdAllocs UsdAllocs;

			const pxr::UsdPrim Prim = GetPrimAtPath(Path);
			if (!Prim)
			{
				return false;
			}
			FillRead(Prim, Out);
			return true;
		}

		virtual void ReadChildren(FStringView Path, TArray<FPrimRead>& Out) const override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreUsdPrimSource::ReadChildren);

			Out.Reset();

			FScopedUsdAllocs UsdAllocs;

			const pxr::UsdPrim Prim = GetPrimAtPath(Path);
			if (!Prim)
			{
				return;
			}

			// Filtered children: instance proxies traversed, ancestral-payload-only prims
			// hidden — parity with the legacy VM's FillChildren (TheatreUsdPrimViewModel.cpp:159-182).
			pxr::UsdPrimSiblingRange PrimChildren =
				Prim.GetFilteredChildren(pxr::UsdTraverseInstanceProxies(pxr::UsdPrimAllPrimsPredicate));

			for (const pxr::UsdPrim& Child : PrimChildren)
			{
				if (IsAncestralPayloadOnly(Child))
				{
					continue;
				}

				FPrimRead Read;
				FillRead(Child, Read);
				{
					FScopedUnrealAllocs UnrealAllocs;
					Out.Add(MoveTemp(Read));
				}
			}
		}

	private:
		pxr::UsdPrim GetPrimAtPath(FStringView Path) const
		{
			pxr::UsdStageRefPtr PxrStage(Stage);
			if (!PxrStage)
			{
				return pxr::UsdPrim();
			}
			FString PathString;
			{
				// UE-side allocation under the caller's active FScopedUsdAllocs — same
				// discipline as FillRead/the cache writes in this file.
				FScopedUnrealAllocs UnrealAllocs;
				PathString = FString(Path);
			}
			return PxrStage->GetPrimAtPath(UnrealToUsd::ConvertPath(*PathString).Get());
		}

		void FillRead(const pxr::UsdPrim& Prim, FPrimRead& Out) const
		{
			Out.bIsCamera = Prim.IsA<pxr::UsdGeomCamera>();
			// UsdGeomXformable is an ABSTRACT base schema, so the concrete TypeName token can
			// never answer it (Mesh/Xform/SkelRoot/DistantLight all derive from it; Scope does
			// not). IsA<> walks the schema ancestry — the whole reason this bool exists.
			Out.bIsXformable = Prim.IsA<pxr::UsdGeomXformable>();
			Out.bHasAuthoredPayloads = Prim.HasAuthoredPayloads();
			Out.bPayloadLoaded = Prim.IsLoaded();
			Out.bHasVisibilityAttr = static_cast<bool>(pxr::UsdGeomImageable(Prim));
			// Parity with the legacy VM/step 2: non-imageables report visible (no eye icon —
			// bHasVisibilityAttr is false); the memo still tracks the inherited chain so
			// imageables below them resolve correctly.
			Out.bComputedVisible = Out.bHasVisibilityAttr ? ComputeVisibleMemo(Prim) : true;

			// Colour tag (ADR 65): only slot prims /world/{scope}/{kind}/{slot} carry one, so
			// the attribute lookup is skipped everywhere else. Composed value — master authors it.
			std::string TagColor;
			if (Prim.GetPrimPath().GetPathElementCount() == 4)
			{
				const pxr::UsdAttribute TagAttr = Prim.GetAttribute(pxr::TfToken("theatre:tagColor"));
				if (TagAttr && TagAttr.HasAuthoredValue())
				{
					TagAttr.Get(&TagColor);
				}
			}

			FScopedUnrealAllocs UnrealAllocs;
			Out.TagColor = UsdToUnreal::ConvertString(TagColor);
			Out.Path = UsdToUnreal::ConvertPath(Prim.GetPrimPath());
			Out.Name = FName(*UsdToUnreal::ConvertToken(Prim.GetName()));
			Out.TypeName = FName(*UsdToUnreal::ConvertToken(Prim.GetTypeName()));
		}

		/**
		 * Memoized resolved visibility: parent's cached value AND this prim's own authored
		 * visibility. Non-imageable ancestors pass the inherited value through (matches the
		 * pruning semantics of UsdGeomImageable::ComputeVisibility for the hierarchies
		 * Theatre authors; per-node inheritance walks were the ADR-08 flagged cost).
		 */
		bool ComputeVisibleMemo(const pxr::UsdPrim& Prim) const
		{
			FString Key;
			{
				FScopedUnrealAllocs UnrealAllocs;
				Key = UsdToUnreal::ConvertPath(Prim.GetPrimPath());
				if (const bool* Cached = VisibilityCache.Find(Key))
				{
					return *Cached;
				}
			}

			bool bVisible = true;
			const pxr::UsdPrim Parent = Prim.GetParent();
			if (Parent && !Parent.IsPseudoRoot())
			{
				bVisible = ComputeVisibleMemo(Parent);
			}
			if (bVisible)
			{
				if (const pxr::UsdGeomImageable Imageable{Prim})
				{
					pxr::TfToken Visibility;
					if (Imageable.GetVisibilityAttr().Get(&Visibility) && Visibility == pxr::UsdGeomTokens->invisible)
					{
						bVisible = false;
					}
				}
			}

			{
				FScopedUnrealAllocs UnrealAllocs;
				VisibilityCache.Add(MoveTemp(Key), bVisible);
			}
			return bVisible;
		}

		/** Hoisted-and-cached ancestral-payload filter (ADR-08): one query per child per source lifetime. */
		bool IsAncestralPayloadOnly(const pxr::UsdPrim& Prim) const
		{
			FString Key;
			{
				FScopedUnrealAllocs UnrealAllocs;
				Key = UsdToUnreal::ConvertPath(Prim.GetPrimPath());
				if (const bool* Cached = AncestralPayloadCache.Find(Key))
				{
					return *Cached;
				}
			}

			pxr::UsdPrimCompositionQuery PayloadQuery(Prim, PayloadFilter);
			const bool bAncestralPayloadOnly = !PayloadQuery.GetCompositionArcs().empty();

			{
				FScopedUnrealAllocs UnrealAllocs;
				AncestralPayloadCache.Add(MoveTemp(Key), bAncestralPayloadOnly);
			}
			return bAncestralPayloadOnly;
		}

		UE::FUsdStage Stage;	// strong for the source's (one-drain) lifetime
		pxr::UsdPrimCompositionQuery::Filter PayloadFilter;
		mutable UsdUtils::TCaseSensitiveStringMap<bool> VisibilityCache;
		mutable UsdUtils::TCaseSensitiveStringMap<bool> AncestralPayloadCache;
	};
}	 // namespace

#endif	  // USE_USD_SDK

TUniquePtr<ITheatreVmPrimSource> CreateTheatreUsdPrimSource(const UE::FUsdStage& Stage)
{
#if USE_USD_SDK
	if (Stage)
	{
		return MakeUnique<FTheatreUsdPrimSource>(Stage);
	}
#endif	  // USE_USD_SDK
	return nullptr;
}
