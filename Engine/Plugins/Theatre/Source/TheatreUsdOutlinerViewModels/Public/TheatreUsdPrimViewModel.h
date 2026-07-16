// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/TheatreUsdTreeViewItem.h"

#include "UsdWrappers/ForwardDeclarations.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "Templates/SharedPointer.h"


using FTheatreUsdPrimViewModelRef = TSharedRef<class FTheatreUsdPrimViewModel>;
using FTheatreUsdPrimViewModelPtr = TSharedPtr<class FTheatreUsdPrimViewModel>;

class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdPrimModel : public TSharedFromThis<FTheatreUsdPrimModel>
{
public:
	FText GetName() const
	{
		return Name;
	}

	FText GetType() const
	{
		return Type;
	}

	bool HasPayload() const
	{
		return bHasPayload;
	}

	bool IsLoaded() const
	{
		return bIsLoaded;
	}

	bool IsVisible() const
	{
		return bIsVisible;
	}

	FText Name;
	FText Type;
	bool bHasPayload = false;
	bool bIsLoaded = false;
	bool bIsVisible = true;
};

/**
 * 
 */
class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdPrimViewModel : public ITheatreUsdTreeViewItem
{
public:
	FTheatreUsdPrimViewModel(FTheatreUsdPrimViewModel* InParentItem, const UE::FUsdStageWeak& InUsdStage, const UE::FUsdPrim& InPrim = {});

	TArray<FTheatreUsdPrimViewModelRef>& UpdateChildren();

	void SetIsExpanded(bool bNewIsExpanded);
	bool ShouldGenerateChildren() const;
	void FillChildren();

	void RefreshData(bool bRefreshChildren);

	bool HasVisibilityAttribute() const;
	void ToggleVisibility();

	bool HasSpecOnLocalLayer() const;
	bool HasReferencesOnLocalLayer() const;
	bool HasPayloadsOnLocalLayer() const;

	void DefinePrim(const TCHAR* PrimName);

private:
	bool bIsExpanded = true;

public:
	UE::FUsdStageWeak UsdStage;
	UE::FUsdPrim UsdPrim;

	FTheatreUsdPrimViewModel* ParentItem;
	TArray<FTheatreUsdPrimViewModelRef> Children;

	TSharedRef<FTheatreUsdPrimModel> RowData; // Data Model
};
