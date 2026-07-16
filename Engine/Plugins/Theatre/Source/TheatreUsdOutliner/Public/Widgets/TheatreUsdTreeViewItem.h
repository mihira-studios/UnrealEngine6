// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

/**
 * 
 */
class THEATREUSDOUTLINER_API ITheatreUsdTreeViewItem : public TSharedFromThis<ITheatreUsdTreeViewItem>
{
public:
	virtual ~ITheatreUsdTreeViewItem() = default;
};
