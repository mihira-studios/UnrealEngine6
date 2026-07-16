// Fill out your copyright notice in the Description page of Project Settings.


#include "Actions/TheatreTraverseStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usd/primRange.h"
#include "USDIncludesEnd.h"

#include "USDStageActor.h"
#include "Misc/StringBuilder.h"
#include "UsdWrappers/UsdPrim.h"


static int32 UsdPathDepth(const pxr::SdfPath& InPath)
{
	return (int32)InPath.GetPathElementCount();
}

bool FTheatreTraverseStage::Execute()
{

	if (!UsdStageActor)
		return false;

	UE::FUsdStage Stage = UsdStageActor->GetUsdStage();
	if (!Stage) return false;

	TFunction<void(const UE::FUsdPrim&, int32)> Recurse = [&](const UE::FUsdPrim& Prim, int32 Depth)
	{
		FString Indent(Depth * 2 , TEXT(" "));
		UE_LOG(LogTemp, Display, TEXT("%s%s (%s) [%s]"),
			*Indent,
			*Prim.GetName().ToString(),
			*Prim.GetTypeName().ToString(),
			*Prim.GetPrimPath().GetString());

		TArray<UE::FUsdPrim> Prims = Prim.GetChildren();
		for (const UE::FUsdPrim& Child : Prims)
		{
			Recurse(Child, Depth + 1);
		}
	};

	Recurse(Stage.GetPseudoRoot(), 0);
	return true;
}
