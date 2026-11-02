// Copyright Epic Games, Inc. All Rights Reserved.
// FORK (Theatre, 2026-10-13, ADR 60 / doc 63) of Epic's UMovieGraphObjectIdNode
// (MoviePipelineMaskRenderPass/Public/Graph/MovieGraphObjectIdNode.h). That class is `final`, so it cannot be derived from.
// Same rendering settings; the ID Type option is gone because Theatre has exactly one naming: the slot prim path
// (TheatreObjectIdUtils.h). Re-diff against Epic's node on every engine upgrade.

#pragma once

#include "CoreMinimal.h"
#include "Graph/Nodes/MovieGraphImagePassBaseNode.h"

#include "TheatreObjectIdNode.generated.h"

/** Cryptomatte layers whose mattes are named by USD slot prim path (ADR 60). Built only by the render child's graph. */
UCLASS()
class UTheatreObjectIdNode : public UMovieGraphImagePassBaseNode
{
	GENERATED_BODY()

public:
	UTheatreObjectIdNode();

	// UMovieGraphImagePassBaseNode Interface
	virtual FEngineShowFlags GetShowFlags() const override;
	virtual EViewModeIndex GetViewModeIndex() const override { return VMI_Unlit; }
	virtual bool GetAllowsShowFlagsCustomization() const override { return false; }
	// Anything composited into an ID pass corrupts it.
	virtual bool GetAllowsCompositing() const override { return false; }
	// IDs are float bit patterns; lossy compression destroys them.
	virtual bool GetForceLosslessCompression() const override { return true; }
	// Cryptomatte colours must not go through OCIO.
	virtual bool GetAllowOCIO() const override { return false; }
	virtual int32 GetNumSpatialSamples() const override { return SpatialSampleCount; }
	virtual int32 GetNumSpatialSamplesDuringWarmUp(const FMovieGraphTraversalContext& InFrameTraversalContext, const FMovieGraphTimeStepData& InTimeData) const override { return 0; }
	// No anti-aliasing: spatial samples become camera jitter, and the accumulator builds coverage from them.
	virtual bool GetOverrideAntiAliasing() const override { return true; }
	virtual EAntiAliasingMethod GetAntiAliasingMethod() const override { return EAntiAliasingMethod::AAM_None; }
	// ~UMovieGraphImagePassBaseNode Interface

#if WITH_EDITOR
	virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
#endif

	/** Sub-pixel jitter renders per frame. More samples = smoother matte edges (coverage), at render cost. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (UIMin = 1, ClampMin = 1), Category = "Settings")
	int32 SpatialSampleCount = 1;

protected:
	// UMovieGraphImagePassBaseNode Interface
	virtual TUniquePtr<UE::MovieGraph::Rendering::FMovieGraphImagePassBase> CreateInstance() const override;
	// ~UMovieGraphImagePassBaseNode Interface
};
