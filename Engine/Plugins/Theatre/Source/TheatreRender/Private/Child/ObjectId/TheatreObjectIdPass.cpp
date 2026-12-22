// Copyright Epic Games, Inc. All Rights Reserved.
// FORK of Epic's MovieGraphObjectIdPass.cpp (see TheatreObjectIdPass.h). Kept line-for-line where possible so a re-diff
// against Epic's file stays readable; the differences are marked THEATRE.

#include "Child/ObjectId/TheatreObjectIdPass.h"

#include "Child/ObjectId/TheatreMaskOverlappedAccumulator.h"
#include "Child/ObjectId/TheatreObjectIdNode.h"
#include "TheatreRender.h"

#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDefaultRenderer.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "MoviePipelineQueue.h"

#if WITH_EDITOR
#include "Editor/EditorPerProjectUserSettings.h"
#endif

namespace TheatreRender::ObjectId
{
	/** Cryptomatte "typename" = the layer name without its numeric suffix. */
	static FString GetCryptomatteTypename(const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier, const bool bIsMultiCam)
	{
		FString CryptomatteTypename = FString::Format(TEXT("{0}_{1}"), {InRenderDataIdentifier.LayerName, InRenderDataIdentifier.RendererName});
		if (bIsMultiCam)
		{
			CryptomatteTypename = FString::Format(TEXT("{0}_{1}"), {InRenderDataIdentifier.CameraName, CryptomatteTypename});
		}
		return CryptomatteTypename;
	}

	/** The 7-hex key in "cryptomatte/<key>/..." metadata; unique per layer/camera. */
	static FString GetTypenameHash(const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier)
	{
		const uint32 NameHash = HashNameToId(TCHAR_TO_UTF8(*(InRenderDataIdentifier.LayerName + InRenderDataIdentifier.CameraName)));
		FString TypenameHashString = FString::Printf(TEXT("%08x"), NameHash);
		TypenameHashString.LeftInline(7);
		return TypenameHashString;
	}

	static void AccumulateSample_TaskThread(TUniquePtr<FImagePixelData>&& InPixelData, const TSharedRef<UE::MovieGraph::FMovieGraphSampleState> InSampleState, const TSharedRef<::MoviePipeline::IMoviePipelineAccumulationArgs> InAccumulatorArgs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TheatreAccumulateSampleObjectId_TaskThread);

		TUniquePtr<FImagePixelData> SamplePixelData = MoveTemp(InPixelData);

		// The sample state rides along as payload so downstream systems read it from the image.
		TSharedPtr<UE::MovieGraph::FMovieGraphSampleState> SampleStatePayload = InSampleState->Copy();
		SamplePixelData->SetPayload(StaticCastSharedPtr<IImagePixelDataPayload>(SampleStatePayload));

		const TSharedRef<FTheatreObjectIdAccumulationArgs> ObjectIdArgs = StaticCastSharedRef<FTheatreObjectIdAccumulationArgs>(InAccumulatorArgs);

		const TSharedPtr<UE::MovieGraph::IMovieGraphOutputMerger, ESPMode::ThreadSafe> OutputMergerPin = ObjectIdArgs->OutputMerger.Pin();
		if (!OutputMergerPin.IsValid())
		{
			return;
		}

		const bool bIsWellFormed = SamplePixelData->IsDataWellFormed();
		check(bIsWellFormed);

		const TSharedPtr<FTheatreMaskOverlappedAccumulator, ESPMode::ThreadSafe> AccumulatorPin = StaticCastWeakPtr<FTheatreMaskOverlappedAccumulator>(ObjectIdArgs->ImageAccumulator).Pin();

		if (!AccumulatorPin->bIsInitialized)
		{
			LLM_SCOPE_BYNAME(TEXT("MoviePipeline/ImageAccumulatorInitMemory"));
			AccumulatorPin->InitMemory(FIntPoint(SampleStatePayload->AccumulatorResolution));
			AccumulatorPin->ZeroPlanes();
		}

		// Accumulate the new sample.
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MoviePipeline_AccumulatePixelData);

			const FIntPoint RawSize = SamplePixelData->GetSize();
			const void* RawData;
			int64 TotalSize;
			SamplePixelData->GetRawData(RawData, TotalSize);

			const FColor* RawDataPtr = static_cast<const FColor*>(RawData);
			TArray64<float> IdData;
			IdData.SetNumUninitialized(RawSize.X * RawSize.Y);

			// Hit-proxy colour -> precalculated Cryptomatte hash.
			RemapHitProxyIdToCryptomatteHash(RawSize, RawDataPtr, ObjectIdArgs->CacheData, IdData);

			const FIntPoint TileSize = SampleStatePayload->BackbufferResolution;
			const FIntPoint OverlappedPad = SampleStatePayload->OverlappedPad;
			const FIntPoint OverlappedOffset = SampleStatePayload->OverlappedOffset;
			const FVector2D OverlappedSubpixelShift = SampleStatePayload->OverlappedSubpixelShift;
			::MoviePipeline::FTileWeight1D WeightFunctionX;
			::MoviePipeline::FTileWeight1D WeightFunctionY;
			WeightFunctionX.InitHelper(OverlappedPad.X, TileSize.X, OverlappedPad.X);
			WeightFunctionY.InitHelper(OverlappedPad.Y, TileSize.Y, OverlappedPad.Y);

			AccumulatorPin->AccumulatePixelData(IdData.GetData(), RawSize, OverlappedOffset, OverlappedSubpixelShift, WeightFunctionX, WeightFunctionY);
		}

		// On the last sample, fetch the layers out of the accumulator and hand them to the output merger.
		if (SampleStatePayload->bFetchFromAccumulator)
		{
			const int32 FullSizeX = AccumulatorPin->PlaneSize.X;
			const int32 FullSizeY = AccumulatorPin->PlaneSize.Y;

			TArray<TArray64<FLinearColor>> OutputLayers;
			for (int32 Index = 0; Index < ObjectIdArgs->NumOutputLayers; Index++)
			{
				OutputLayers.Add(TArray64<FLinearColor>());
			}
			AccumulatorPin->FetchFinalPixelDataLinearColor(OutputLayers);

			bool bIsMultiCam = false;
			{
				const UMovieGraphCameraSettingNode* CameraNode = SampleStatePayload->TraversalContext.Time.EvaluatedConfig->GetSettingForBranch<UMovieGraphCameraSettingNode>(UMovieGraphNode::GlobalsPinName);
				bIsMultiCam = (CameraNode && CameraNode->bRenderAllCameras) && (SampleStatePayload->TraversalContext.Shot->SidecarCameras.Num() > 1);
			}

			// The manifest is only known after rendering, so the metadata is added here rather than in GetFormatResolveArgs.
			const FMovieGraphRenderDataIdentifier& RenderDataIdentifier = SampleStatePayload->TraversalContext.RenderDataIdentifier;
			const FString CryptomatteTypename = GetCryptomatteTypename(RenderDataIdentifier, bIsMultiCam);
			const FString TypenameHash = GetTypenameHash(RenderDataIdentifier);
			UpdateCryptomatteMetadata(ObjectIdArgs->JsonManifestCachedOutput, TypenameHash, CryptomatteTypename, SampleStatePayload->AdditionalFileMetadata);

			for (int32 Index = 0; Index < ObjectIdArgs->NumOutputLayers; Index++)
			{
				TSharedRef<UE::MovieGraph::FMovieGraphSampleState, ESPMode::ThreadSafe> NewPayload = SampleStatePayload->Copy();
				FMovieGraphRenderDataIdentifier NewIdentifier = FMovieGraphRenderDataIdentifier(SampleStatePayload->TraversalContext.RenderDataIdentifier);
				NewIdentifier.SubResourceName = CryptomatteTypename + FString::Printf(TEXT("%02d"), Index);
				NewPayload->TraversalContext.RenderDataIdentifier = NewIdentifier;

				// The Cryptomatte spec needs the layer named exactly "<typename>NN".
				NewPayload->LayerNameOverride = NewIdentifier.SubResourceName;
				// Keep the ID layers after beauty in the file.
				NewPayload->CompositingSortOrder += 100;
				// OCIO would change the hash bit patterns.
				NewPayload->bAllowOCIO = false;
				NewPayload->bIsBeautyPass = false;

				TUniquePtr<TImagePixelData<FLinearColor>> FinalPixelData = MakeUnique<TImagePixelData<FLinearColor>>(FIntPoint(FullSizeX, FullSizeY), MoveTemp(OutputLayers[Index]), NewPayload);
				OutputMergerPin->OnCompleteRenderPassDataAvailable_AnyThread(MoveTemp(FinalPixelData));
			}

			AccumulatorPin->Reset();
		}
	}
}

void FTheatreObjectIdPass::Setup(TWeakObjectPtr<UMovieGraphDefaultRenderer> InRenderer, TWeakObjectPtr<UMovieGraphImagePassBaseNode> InRenderPassNode, const FMovieGraphRenderPassLayerData& InLayer)
{
	FMovieGraphDeferredPass::Setup(InRenderer, InRenderPassNode, InLayer);

	// Three RGBA layers = six Cryptomatte ranks (id, coverage pairs).
	for (int32 Index = 0; Index < 3; Index++)
	{
		FMovieGraphRenderDataIdentifier NewIdentifier;
		NewIdentifier.RootBranchName = LayerData.BranchName;
		NewIdentifier.LayerName = LayerData.LayerName;
		NewIdentifier.RendererName = InLayer.RenderPassNode->GetRendererName();
		NewIdentifier.CameraName = LayerData.CameraName;
		NewIdentifier.SubResourceName = TheatreRender::ObjectId::GetCryptomatteTypename(NewIdentifier, InLayer.NumCameras > 1) + FString::Printf(TEXT("%02d"), Index);
		RenderDataIdentifiers.Add(NewIdentifier);
	}

	// The deferred base needs one identifier; they differ only in the sub-resource name.
	RenderDataIdentifier = RenderDataIdentifiers[0];

	TheatreRender::ObjectId::FAccelerationData& AccelData = AccelerationDataByBranch.Add(LayerData.BranchName);
	AccelData.JsonManifest = MakeShared<FJsonObject>();
	AccelData.Cache = MakeShared<TMap<int32, TheatreRender::ObjectId::FHitProxyCacheValue>>();
	AccelData.Cache->Reserve(1000);

	const uint32 DefaultHash = TheatreRender::ObjectId::HashNameToId("default");
	AccelData.JsonManifest->SetStringField(TEXT("default"), FString::Printf(TEXT("%08x"), DefaultHash));
}

void FTheatreObjectIdPass::Teardown()
{
	// THEATRE: one line per shot listing the mattes, so a render log shows whether prim-path naming worked
	// (a manifest of only "default" means no component resolved to a prim).
	if (const TheatreRender::ObjectId::FAccelerationData* AccelData = AccelerationDataByBranch.Find(RenderDataIdentifier.RootBranchName))
	{
		if (AccelData->JsonManifest.IsValid())
		{
			TArray<FString> Names;
			for (const auto& Pair : AccelData->JsonManifest->Values)
			{
				Names.Add(FString(Pair.Key));
			}
			Names.Sort();
			UE_LOG(LogTheatreRender, Display, TEXT("Object IDs: %d matte(s): %s"), Names.Num(), *FString::Join(Names, TEXT(", ")));
		}
	}

	FMovieGraphDeferredPass::Teardown();
	AccelerationDataByBranch.Remove(RenderDataIdentifier.RootBranchName);
}

void FTheatreObjectIdPass::GatherOutputPasses(UMovieGraphEvaluatedConfig* InConfig, TArray<FMovieGraphRenderDataIdentifier>& OutExpectedPasses) const
{
	OutExpectedPasses.Append(RenderDataIdentifiers);
}

void FTheatreObjectIdPass::Render(const FMovieGraphTraversalContext& InFrameTraversalContext, const FMovieGraphTimeStepData& InTimeData)
{
	// Translucent objects only get hit proxies when the editor allows selecting them. Epic's node exposes this as an
	// option (off by default); Theatre keeps it off, so translucent geometry (water, glass) stays out of the mattes.
#if WITH_EDITOR
	UEditorPerProjectUserSettings* EditorSettings = GetMutableDefault<UEditorPerProjectUserSettings>();
	const bool bPrevAllowSelectTranslucent = EditorSettings->bAllowSelectTranslucent;
	EditorSettings->bAllowSelectTranslucent = false;
#endif

	FMovieGraphDeferredPass::Render(InFrameTraversalContext, InTimeData);

#if WITH_EDITOR
	EditorSettings->bAllowSelectTranslucent = bPrevAllowSelectTranslucent;
#endif
}

UMovieGraphImagePassBaseNode* FTheatreObjectIdPass::GetParentNode(UMovieGraphEvaluatedConfig* InConfig) const
{
	constexpr bool bIncludeCDOs = true;
	UTheatreObjectIdNode* ParentNode = InConfig->GetSettingForBranch<UTheatreObjectIdNode>(GetBranchName(), bIncludeCDOs);
	if (!ensureMsgf(ParentNode, TEXT("TheatreObjectIdPass should not exist without its node in the graph.")))
	{
		return nullptr;
	}
	return ParentNode;
}

TSharedRef<MoviePipeline::IMoviePipelineAccumulationArgs> FTheatreObjectIdPass::GetOrCreateAccumulator(TObjectPtr<UMovieGraphDefaultRenderer> InGraphRenderer, const UE::MovieGraph::FMovieGraphSampleState& InSampleState) const
{
	TheatreRender::ObjectId::FAccelerationData* AccelerationData = AccelerationDataByBranch.Find(InSampleState.TraversalContext.RenderDataIdentifier.RootBranchName);
	check(AccelerationData);

	// Refresh the hit-proxy cache AFTER the render: hit-proxy IDs are stale before it, and the next layer has not started
	// yet, so the global hit-proxy array still matches what was just rendered (Epic's reasoning, unchanged).
	TheatreRender::ObjectId::UpdateManifestAccelerationData(*AccelerationData);

	const FMoviePipelineAccumulatorPoolPtr SampleAccumulatorPool = InGraphRenderer->GetOrCreateAccumulatorPool<FTheatreMaskOverlappedAccumulator>();
	const UE::MovieGraph::DefaultRenderer::FSurfaceAccumulatorPool::FInstancePtr AccumulatorInstance = SampleAccumulatorPool->GetAccumulatorInstance_GameThread<FTheatreMaskOverlappedAccumulator>(InSampleState.TraversalContext.Time.OutputFrameNumber, InSampleState.TraversalContext.RenderDataIdentifier);

	TSharedRef<FTheatreObjectIdAccumulationArgs> AccumulationArgs = MakeShared<FTheatreObjectIdAccumulationArgs>();
	AccumulationArgs->OutputMerger = InGraphRenderer->GetOwningGraph()->GetOutputMerger();
	AccumulationArgs->ImageAccumulator = StaticCastSharedPtr<FTheatreMaskOverlappedAccumulator>(AccumulatorInstance->Accumulator);
	AccumulationArgs->AccumulatorInstance = AccumulatorInstance;
	AccumulationArgs->NumOutputLayers = RenderDataIdentifiers.Num();
	AccumulationArgs->CacheData = MakeShared<TMap<int32, TheatreRender::ObjectId::FHitProxyCacheValue>>(*AccelerationData->Cache);
	AccumulationArgs->JsonManifestCachedOutput = AccelerationData->JsonManifestCachedOutput;
	AccumulationArgs->RenderPassNode = LayerData.RenderPassNode;

	return AccumulationArgs;
}

UE::MovieGraph::Rendering::FMovieGraphImagePassBase::FAccumulatorSampleFunc FTheatreObjectIdPass::GetAccumulateSampleFunction() const
{
	return TheatreRender::ObjectId::AccumulateSample_TaskThread;
}

UE::MovieGraph::DefaultRenderer::FRenderTargetInitParams FTheatreObjectIdPass::GetRenderTargetInitParams(const FMovieGraphTimeStepData& InTimeData, const FIntPoint& InResolution)
{
	UE::MovieGraph::DefaultRenderer::FRenderTargetInitParams InitParams;

	// No gamma, or the hit-proxy colour IDs do not round-trip.
	InitParams.Size = InResolution;
	InitParams.TargetGamma = 0.f;
	InitParams.bForceLinearGamma = true;
	InitParams.PixelFormat = PF_B8G8R8A8;

	return InitParams;
}
