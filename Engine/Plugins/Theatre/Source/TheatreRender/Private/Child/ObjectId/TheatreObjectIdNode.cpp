// Copyright Epic Games, Inc. All Rights Reserved.
// FORK of Epic's MovieGraphObjectIdNode.cpp (see TheatreObjectIdNode.h).

#include "Child/ObjectId/TheatreObjectIdNode.h"

#include "Child/ObjectId/TheatreObjectIdPass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TheatreObjectIdNode)

UTheatreObjectIdNode::UTheatreObjectIdNode()
{
	// Becomes the Cryptomatte typename "{LayerName}_ObjectID" and the EXR parts "{LayerName}_ObjectID00..02".
	RendererName = TEXT("ObjectID");
	// The pass generates its own sub-resource names; this value is not used.
	RendererSubName = TEXT("DYNAMIC");
}

FEngineShowFlags UTheatreObjectIdNode::GetShowFlags() const
{
	FEngineShowFlags Flags(ESFIM_Game);
	Flags.DisableAdvancedFeatures();
	Flags.SetPostProcessing(false);
	Flags.SetPostProcessMaterial(false);

	// The most important flag: hit-proxy IDs are what become object IDs.
	Flags.SetHitProxies(true);

	// Screen-percentage scaling would mix IDs when down-sampling.
	Flags.SetScreenPercentage(false);

	return Flags;
}

#if WITH_EDITOR
FText UTheatreObjectIdNode::GetNodeTitle(const bool bGetDescriptive) const
{
	return NSLOCTEXT("TheatreRender", "TheatreObjectIdNodeTitle", "Object IDs (Theatre prim path)");
}
#endif

TUniquePtr<UE::MovieGraph::Rendering::FMovieGraphImagePassBase> UTheatreObjectIdNode::CreateInstance() const
{
	return MakeUnique<FTheatreObjectIdPass>();
}
