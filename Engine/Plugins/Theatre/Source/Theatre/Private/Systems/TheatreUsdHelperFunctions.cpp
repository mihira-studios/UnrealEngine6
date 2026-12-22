// Fill out your copyright notice in the Description page of Project Settings.


#include "Systems/TheatreUsdHelperFunctions.h"

void UTheatreUsdHelperFunctions::SetPayloadOnSpec(pxr::SdfPrimSpecHandle& InSpec, const std::string& InAssetPath, const std::string& InPrimPath)
{
	std::vector<pxr::SdfPayload> Items;
	Items.push_back(pxr::SdfPayload(InAssetPath, pxr::SdfPath(InPrimPath)));
    
	pxr::SdfPayloadListOp ListOp;
	ListOp.SetPrependedItems(Items);
    
	InSpec->SetInfo(pxr::SdfFieldKeys->Payload, pxr::VtValue::Take(ListOp));
}
