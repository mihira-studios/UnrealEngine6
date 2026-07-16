// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/primSpec.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/relationshipSpec.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/base/tf/token.h"
#include "USDIncludesEnd.h"

#include "TheatreUsdHelperFunctions.generated.h"

/**
 * 
 */
UCLASS()
class THEATRE_API UTheatreUsdHelperFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:
	static void SetPayloadOnSpec(pxr::SdfPrimSpecHandle& InSpec, const std::string& InAssetPath, const std::string& InPrimPath);
};
