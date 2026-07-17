// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdPrimViewModel.h"

#include "UnrealUSDWrapper.h"
#include "USDConversionUtils.h"
#include "USDIntegrationUtils.h"
#include "USDMemory.h"
#include "USDTypesConversion.h"

#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/payloads.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usdGeom/xform.h"
#include "pxr/usd/usdSkel/root.h"
#include "pxr/usd/usd/primCompositionQuery.h"
#include "pxr/usd/usdSkel/skeleton.h"
#include "USDIncludesEnd.h"
#endif

#define LOCTEXT_NAMESPACE "TheatreUsdPrimViewModel"

FTheatreUsdPrimViewModel::FTheatreUsdPrimViewModel(FTheatreUsdPrimViewModel* InParentItem, const UE::FUsdStageWeak& InUsdStage, const UE::FUsdPrim& InPrim)
	: UsdStage(InUsdStage)
	, UsdPrim(InPrim)
	, ParentItem(InParentItem)
	, RowData(MakeShared<FTheatreUsdPrimModel>())
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreUsdPrimViewModel::FTheatreUsdPrimViewModel);
	RefreshData(false);

	if (ShouldGenerateChildren())
	{
		FillChildren();
	}
}

TArray<FTheatreUsdPrimViewModelRef>& FTheatreUsdPrimViewModel::UpdateChildren()
{
	if (!UsdPrim)
	{
		return Children;
	}

#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;

	bool bNeedsRefresh = false;

	pxr::UsdPrimSiblingRange PrimChildren = pxr::UsdPrim(UsdPrim).GetFilteredChildren(pxr::UsdTraverseInstanceProxies((pxr::UsdPrimAllPrimsPredicate)));

	const int32 NumUsdChildren = (TArray<FTheatreUsdPrimViewModelRef>::SizeType)std::distance(PrimChildren.begin(), PrimChildren.end());
	const int32 NumUnrealChildren = [&]()
	{
		int32 ValidPrims = 0;
		for (const FTheatreUsdPrimViewModelRef& Child : Children)
		{
			if (!Child->RowData->Name.IsEmpty())
			{
				++ValidPrims;
			}
		}

		return ValidPrims;
	}();

	if (NumUsdChildren != NumUnrealChildren)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Children.Empty();
		bNeedsRefresh = true;
	}
	else
	{
		int32 ChildIndex = 0;

		for (const pxr::UsdPrim& Child : PrimChildren)
		{
			if (!Children.IsValidIndex(ChildIndex)
				|| Children[ChildIndex]->UsdPrim.GetPrimPath().GetString() != UsdToUnreal::ConvertPath(Child.GetPrimPath()))
			{
				FScopedUnrealAllocs UnrealAllocs;
				Children.Reset();
				bNeedsRefresh = true;
				break;
			}

			++ChildIndex;
		}
	}

	if (bNeedsRefresh && ShouldGenerateChildren())
	{
		FillChildren();
	}
#endif

	return Children;
}


void FTheatreUsdPrimViewModel::SetIsExpanded(bool bNewIsExpanded)
{
	if (bNewIsExpanded == bIsExpanded)
	{
		return;
	}
	bIsExpanded = bNewIsExpanded;

	// We should always have our own immediate children up-to-date, as that is needed to get an expanded arrow.
	// If we're collapsed though, we don't have to have grandchildren
	if (bIsExpanded)
	{
		for (FTheatreUsdPrimViewModelRef Child : Children)
		{
			Child->FillChildren();
		}
	}
	else
	{
		for (FTheatreUsdPrimViewModelRef Child : Children)
		{
			Child->Children.Reset();
		}
	}
}


bool FTheatreUsdPrimViewModel::ShouldGenerateChildren() const
{
	// Generate children if our parent is expanded
	return (!ParentItem || ParentItem->bIsExpanded);
}


void FTheatreUsdPrimViewModel::FillChildren()
{
/*#if USE_USD_SDK
	if (!UsdPrim) { return; }

	FScopedUsdAllocs UsdAllocs;
	pxr::UsdPrimSiblingRange PrimChildren = pxr::UsdPrim(UsdPrim).GetFilteredChildren(
		pxr::UsdTraverseInstanceProxies(pxr::UsdPrimAllPrimsPredicate));

	FScopedUnrealAllocs UnrealAllocs;
	for (pxr::UsdPrim Child : PrimChildren)
	{
		Children.Add(MakeShared<FTheatreUsdPrimViewModel>(this, UsdStage, UE::FUsdPrim(Child)));
	}
#endif*/
#if USE_USD_SDK
	if (!UsdPrim)
	{
		return;
	}

	FScopedUsdAllocs UsdAllocs;
	pxr::UsdPrimSiblingRange PrimChildren = pxr::UsdPrim(UsdPrim).GetFilteredChildren(pxr::UsdTraverseInstanceProxies(pxr::UsdPrimAllPrimsPredicate));
	
	pxr::UsdPrimCompositionQuery::Filter PayloadFilter;
	PayloadFilter.arcTypeFilter = pxr::UsdPrimCompositionQuery::ArcTypeFilter::Payload;
	PayloadFilter.dependencyTypeFilter = pxr::UsdPrimCompositionQuery::DependencyTypeFilter::Ancestral;
	
	FScopedUnrealAllocs UnrealAllocs;
	for (pxr::UsdPrim Child : PrimChildren)
	{
		pxr::UsdPrimCompositionQuery PayloadQuery(Child, PayloadFilter);
		const bool bAncestralPayloadOnly = !PayloadQuery.GetCompositionArcs().empty();
		if (!bAncestralPayloadOnly)
		{
			Children.Add(MakeShared<FTheatreUsdPrimViewModel>(this, UsdStage, UE::FUsdPrim(Child)));
		}
	}
#endif
}


void FTheatreUsdPrimViewModel::RefreshData(bool bRefreshData)
{
#if USE_USD_SDK
	// Before we fully abort due to an invalid prim, first check the case that we just need to get a "refreshed prim"
	// for the same path. This is important for example when setting/clearing the instanceable metadata: If this prim used
	// to be an instance proxy and now our parent is not an instance anymore, the prim will become "invalid", but that's
	// just because the instance doesn't exist anymore: The analogous non-instance-proxy prim still may exist on the stage
	if (!UsdPrim && UsdStage)
	{
		UsdPrim = UsdStage.GetPrimAtPath(UsdPrim.GetPrimPath());
	}

	if (!UsdPrim)
	{
		return;
	}

	const bool bIsPseudoRoot = UsdPrim.GetStage().GetPseudoRoot() == UsdPrim;

	RowData->Name = FText::FromName(bIsPseudoRoot ? TEXT("Stage") : UsdPrim.GetName());
	
	RowData->Type = bIsPseudoRoot ? FText::GetEmpty() : FText::FromName(UsdPrim.GetTypeName());
	RowData->bHasPayload = UsdPrim.HasAuthoredPayloads();
	RowData->bIsLoaded = UsdPrim.IsLoaded();

	bool bOldVisibility = RowData->bIsVisible;
	if (pxr::UsdGeomImageable UsdGeomImageable = pxr::UsdGeomImageable(UsdPrim))
	{
		RowData->bIsVisible = (UsdGeomImageable.ComputeVisibility() != pxr::UsdGeomTokens->invisible);
	}

	// If our visibility was enabled, it may be that the visibilities of all of our parents were enabled to accomplish
	// the target change, so we need to refresh them too. This happens when we manually change visibility on
	// a USceneComponent and write that to the USD Stage, for example
	if (bOldVisibility == false && RowData->bIsVisible)
	{
		FTheatreUsdPrimViewModel* Item = ParentItem;
		while (Item)
		{
			Item->RefreshData(false);
			Item = Item->ParentItem;
		}
	}

	if (bRefreshData)
	{
		// Refresh children
		for (FTheatreUsdPrimViewModelRef& Child : UpdateChildren())
		{
			Child->RefreshData(bRefreshData);
		}
	}
#endif
}


bool FTheatreUsdPrimViewModel::HasVisibilityAttribute() const
{
#if USE_USD_SDK
	if (pxr::UsdGeomImageable UsdImageable = pxr::UsdGeomImageable(UsdPrim))
	{
		return true;
	}
#endif
	return false;
}


void FTheatreUsdPrimViewModel::ToggleVisibility()
{
#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;
	bool bVisibility = RowData->bIsVisible;
	
	if (pxr::UsdGeomImageable UsdImageable = pxr::UsdGeomImageable(UsdPrim))
	{
		// Make visible/invisible internally seems to trigger multiple notices, so group them up to prevent unnecessary updates
		pxr::SdfChangeBlock SdfChangeBlock;
		if (bVisibility)
		{
			UsdImageable.MakeInvisible();
			RowData->bIsVisible = false;
		}
		else
		{
			UsdImageable.MakeVisible();
			RowData->bIsVisible = true;
		}

		for (pxr::UsdPrim Prim: pxr::UsdPrimRange(UsdPrim))
		{
			if (pxr::UsdGeomImageable PrimImageable = pxr::UsdGeomImageable(Prim))
			{
				if (bVisibility)
				{
					PrimImageable.MakeInvisible();
				}
				else
				{
					PrimImageable.MakeVisible();
				}
			}
		}
		RefreshData(false);
	}
#endif	
}


bool FTheatreUsdPrimViewModel::HasSpecOnLocalLayer() const
{
#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;

	pxr::UsdPrim PxrUsdPrim{UsdPrim};
	if (PxrUsdPrim)
	{
		if (pxr::UsdStageRefPtr PrimUsdStage = PxrUsdPrim.GetStage())
		{
			for (const pxr::SdfPrimSpecHandle& Spec : PxrUsdPrim.GetPrimStack())
			{
				if (Spec && PrimUsdStage->HasLocalLayer(Spec->GetLayer()))
				{
					return true;
				}
			}
		}
	}
#endif
	return false;
}


bool FTheatreUsdPrimViewModel::HasReferencesOnLocalLayer() const
{
#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;

	pxr::UsdPrim PxrUsdPrim{UsdPrim};
	if (PxrUsdPrim)
	{
		if (pxr::UsdStageRefPtr PrimUsdStage = PxrUsdPrim.GetStage())
		{
			for (const pxr::SdfPrimSpecHandle& Spec : PxrUsdPrim.GetPrimStack())
			{
				if (Spec && Spec->HasReferences())
				{
					pxr::SdfLayerHandle SpecLayer = Spec->GetLayer();
					if (PrimUsdStage->GetEditTarget().GetLayer() == SpecLayer && PrimUsdStage->HasLocalLayer(SpecLayer))
					{
						return true;
					}
				}
			}
		}
	}
#endif
	return false;
}


bool FTheatreUsdPrimViewModel::HasPayloadsOnLocalLayer() const
{
#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;

	pxr::UsdPrim PxrUsdPrim{UsdPrim};
	if (PxrUsdPrim)
	{
		if (pxr::UsdStageRefPtr PrimUsdStage = PxrUsdPrim.GetStage())
		{
			for (const pxr::SdfPrimSpecHandle& Spec : PxrUsdPrim.GetPrimStack())
			{
				if (Spec && Spec->HasPayloads())
				{
					pxr::SdfLayerHandle SpecLayer = Spec->GetLayer();
					if (PrimUsdStage->GetEditTarget().GetLayer() == SpecLayer && PrimUsdStage->HasLocalLayer(SpecLayer))
					{
						return true;
					}
				}
			}
		}
	}
#endif
	return false;
}


void FTheatreUsdPrimViewModel::DefinePrim(const TCHAR* PrimName)
{
#if USE_USD_SDK
	FScopedUsdAllocs UsdAllocs;

	UE::FSdfPath ParentPrimPath;

	if (ParentItem)
	{
		ParentPrimPath = ParentItem->UsdPrim.GetPrimPath();
	}
	else
	{
		ParentPrimPath = UE::FSdfPath::AbsoluteRootPath();
	}

	UE::FSdfPath NewPrimPath = ParentPrimPath.AppendChild(PrimName);
	UsdPrim = pxr::UsdGeomXform::Define(UsdStage, NewPrimPath).GetPrim();
#endif
}


#undef LOCTEXT_NAMESPACE

