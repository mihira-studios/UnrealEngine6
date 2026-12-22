// Copyright Epic Games, Inc. All Rights Reserved.
// FORK (Theatre, 2026-10-13, ADR 60 / doc 63) of Epic's FMovieGraphObjectIdPass
// (MoviePipelineMaskRenderPass/Private/Graph/MovieGraphObjectIdPass.h). Differences: the matte naming
// (TheatreObjectIdUtils.h), the forked accumulator type, and no ID Type option. Re-diff on every engine upgrade.

#pragma once

#include "Child/ObjectId/TheatreObjectIdUtils.h"
#include "Graph/Renderers/MovieGraphDeferredPass.h"
#include "Graph/Renderers/MovieGraphImagePassBase.h"

/** Must derive from FMovieGraphRenderDataAccumulationArgs: the shared base class static-casts to it after the render. */
struct FTheatreObjectIdAccumulationArgs : UE::MovieGraph::Rendering::FMovieGraphRenderDataAccumulationArgs
{
	/** The number of layers the accumulator generates. */
	int32 NumOutputLayers = 0;

	/** HitProxy index -> what that proxy is, captured on the game thread for the accumulation task. */
	TSharedPtr<TMap<int32, TheatreRender::ObjectId::FHitProxyCacheValue>> CacheData;

	/** Serialized Cryptomatte manifest, copied by value so the worker never reads game-thread state. */
	FString JsonManifestCachedOutput;

	/** The node that is using this accumulator. */
	TWeakObjectPtr<UMovieGraphRenderPassNode> RenderPassNode;
};

/** Renders hit proxies and turns them into Cryptomatte layers named by slot prim path. */
struct FTheatreObjectIdPass : UE::MovieGraph::Rendering::FMovieGraphDeferredPass
{
	// FMovieGraphImagePassBase Interface
	virtual void Setup(TWeakObjectPtr<UMovieGraphDefaultRenderer> InRenderer, TWeakObjectPtr<UMovieGraphImagePassBaseNode> InRenderPassNode, const FMovieGraphRenderPassLayerData& InLayer) override;
	virtual void Teardown() override;
	virtual void GatherOutputPasses(UMovieGraphEvaluatedConfig* InConfig, TArray<FMovieGraphRenderDataIdentifier>& OutExpectedPasses) const override;
	virtual UMovieGraphImagePassBaseNode* GetParentNode(UMovieGraphEvaluatedConfig* InConfig) const override;
	virtual TSharedRef<MoviePipeline::IMoviePipelineAccumulationArgs> GetOrCreateAccumulator(TObjectPtr<UMovieGraphDefaultRenderer> InGraphRenderer, const UE::MovieGraph::FMovieGraphSampleState& InSampleState) const override;
	virtual FAccumulatorSampleFunc GetAccumulateSampleFunction() const override;
	// ~FMovieGraphImagePassBase Interface

	// FMovieGraphDeferredPass Interface
	virtual void Render(const FMovieGraphTraversalContext& InFrameTraversalContext, const FMovieGraphTimeStepData& InTimeData) override;
	// ~FMovieGraphDeferredPass Interface

protected:
	virtual UE::MovieGraph::DefaultRenderer::FRenderTargetInitParams GetRenderTargetInitParams(const FMovieGraphTimeStepData& InTimeData, const FIntPoint& InResolution) override;

	/** The identifiers for all Object ID layers that will be generated. */
	TArray<FMovieGraphRenderDataIdentifier> RenderDataIdentifiers;

	/** Acceleration data that must stay consistent for a whole render (per branch). */
	inline static TMap<FName, TheatreRender::ObjectId::FAccelerationData> AccelerationDataByBranch;
};
