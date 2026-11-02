// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported from the spike's BuildSpikeGraph (render_spike/Plugins/TheatreRenderSpike), proven by S5/S7.

#include "Child/TheatreRenderGraph.h"

#include "Child/ObjectId/TheatreObjectIdNode.h"
#include "Child/TheatreRenderShotContext.h"
#include "TheatreRender.h"

#include "Graph/MovieGraphBlueprintLibrary.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphRenderLayerNode.h"
#include "Graph/Nodes/MovieGraphSamplingMethodNode.h"
#include "Graph/Nodes/MovieGraphWarmUpSettingNode.h"
#include "HAL/PlatformTime.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "MovieGraphImageSequenceOutputNode.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelineEXROutput.h"
#include "MovieRenderPipelineDataTypes.h"
#include "RHIGlobals.h"

namespace
{
	const TCHAR* WorldNormalMaterialPath = TEXT("/MovieRenderPipeline/Materials/MovieRenderQueue_WorldNormal.MovieRenderQueue_WorldNormal");
	/** Pre-seeded on the deferred node (MovieGraphDeferredPassNode.cpp ctor). Found by NAME, never by index. */
	const TCHAR* DepthPassName = TEXT("depth");
	const TCHAR* NormalPassName = TEXT("normal");
	const TCHAR* BeautyBranchName = TEXT("beauty");
	/** ADR 59: 4-digit shot-local frame numbers; wider numbers grow naturally. */
	constexpr int32 FramePadding = 4;
}

UMovieGraphConfig* TheatreRender::Child::BuildShotGraph(const FIntPoint& Resolution, const FString& ExrDir, const FString& FileStem, FString& OutError)
{
	if (Resolution.X <= 0 || Resolution.Y <= 0)
	{
		OutError = FString::Printf(TEXT("BuildShotGraph: non-positive resolution %dx%d."), Resolution.X, Resolution.Y);
		return nullptr;
	}

	// The ctor already creates the Inputs/Outputs nodes and the Globals pins (MovieGraphConfig.cpp:565-583).
	UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	UMovieGraphNode* OutputsNode = Graph->GetOutputNode();
	if (!OutputsNode)
	{
		OutError = TEXT("BuildShotGraph: new graph has no Outputs node.");
		return nullptr;
	}

	TArray<FString> LinkErrors;
	// Settings nodes use the UNLABELED pin; branch pins on the Outputs node are labelled by member name.
	auto Link = [&](UMovieGraphNode* From, UMovieGraphNode* To, const FName& ToPin = FName())
	{
		// NEVER test AddLabeledEdge's return value: it returns bConnectionBrokeOtherEdges (MovieGraphConfig.cpp:742), so a
		// successful first connection reads FALSE. Verify the edge itself, as MRG's own test does (MovieGraphTests.cpp:131-133).
		Graph->AddLabeledEdge(From, FName(), To, ToPin);
		const UMovieGraphPin* FromPin = From ? From->GetOutputPin(FName()) : nullptr;
		const UMovieGraphPin* ToPinObj = To ? To->GetInputPin(ToPin) : nullptr;
		if (!FromPin || !ToPinObj || !FromPin->GetAllConnectedPins().Contains(ToPinObj))
		{
			LinkErrors.Add(FString::Printf(TEXT("%s -> %s (pin '%s')"), *GetNameSafe(From), *GetNameSafe(To), *ToPin.ToString()));
		}
	};

	// ---- Globals. Every property set needs its bOverride_ flag or it is silently ignored (research Q2). ----
	UMovieGraphGlobalOutputSettingNode* OutputSettings = Graph->ConstructRuntimeNode<UMovieGraphGlobalOutputSettingNode>();
	OutputSettings->bOverride_OutputResolution = true;
	OutputSettings->OutputResolution = UMovieGraphBlueprintLibrary::NamedResolutionFromSize(Resolution.X, Resolution.Y);
	OutputSettings->bOverride_OutputDirectory = true;
	OutputSettings->OutputDirectory.Path = ExrDir;
	// ADR 59: MRQ must not overwrite. The v### is fresh and the child refuses a pre-populated one, so a collision is a bug.
	OutputSettings->bOverride_bOverwriteExistingOutput = true;
	OutputSettings->bOverwriteExistingOutput = false;
	OutputSettings->bOverride_ZeroPadFrameNumbers = true;
	OutputSettings->ZeroPadFrameNumbers = FramePadding;
	OutputSettings->bOverride_FrameNumberOffset = true;
	OutputSettings->FrameNumberOffset = 0;

	UMovieGraphSamplingMethodNode* Sampling = Graph->ConstructRuntimeNode<UMovieGraphSamplingMethodNode>();
	Sampling->bOverride_TemporalSampleCount = true;
	Sampling->TemporalSampleCount = 1;   // RULED: no sub-frame times reach the stage

	UMovieGraphCameraSettingNode* CameraSettings = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	CameraSettings->bOverride_ShutterTiming = true;   // FrameCenter (Q11 RULED); explicit so a default change can't move it
	CameraSettings->ShutterTiming = EMoviePipelineShutterTiming::FrameCenter;

	UMovieGraphWarmUpSettingNode* WarmUp = Graph->ConstructRuntimeNode<UMovieGraphWarmUpSettingNode>();
	WarmUp->bOverride_bEmulateMotionBlur = true;   // node default FALSE; RULED ON (warm-up holds at the shot's first frame)
	WarmUp->bEmulateMotionBlur = true;
	WarmUp->bOverride_NumWarmUpFrames = true;
	WarmUp->NumWarmUpFrames = NumWarmUpFrames;

	UMovieGraphImageSequenceOutputNode_MultiLayerEXR* Exr = Graph->ConstructRuntimeNode<UMovieGraphImageSequenceOutputNode_MultiLayerEXR>();
	Exr->bOverride_Compression = true;
	Exr->Compression = EEXRCompressionFormat::ZIP;
	Exr->bOverride_LosslessCompression = true;   // passes flagged bUseLosslessCompression (depth, normal)
	Exr->LosslessCompression = EEXRCompressionFormat::ZIP;
	// Multi-part stays the engine default (lead, 2026-10-01: "leave the setting at what it was previously please").
	Exr->bOverride_FileNameFormat = true;
	Exr->FileNameFormat = FileStem + TEXT(".{frame_number}");

	Link(OutputSettings, Sampling);
	Link(Sampling, CameraSettings);
	Link(CameraSettings, WarmUp);
	Link(WarmUp, Exr);
	Link(Exr, OutputsNode, UMovieGraphNode::GlobalsPinName);

	// ---- Branch "beauty". The branch member must exist BEFORE the edge to its pin. ----
	UMovieGraphOutput* BeautyOutput = Graph->AddOutput();
	if (!BeautyOutput)
	{
		OutError = TEXT("BuildShotGraph: AddOutput returned null.");
		return nullptr;
	}
	BeautyOutput->SetMemberName(BeautyBranchName);

	UMovieGraphDeferredRenderPassNode* Deferred = Graph->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
	Deferred->bOverride_SpatialSampleCount = true;
	Deferred->SpatialSampleCount = 1;
	// Scene-linear beauty (lead, 2026-10-01: "4. make it scene linear"; ADR 58 preset.toneCurve = "disabled").
	Deferred->bOverride_bDisableToneCurve = true;
	Deferred->bDisableToneCurve = true;

	Deferred->bOverride_AdditionalPostProcessMaterials = true;
	FMoviePipelinePostProcessPass* DepthPass = Deferred->AdditionalPostProcessMaterials.FindByPredicate(
		[](const FMoviePipelinePostProcessPass& Pass) { return Pass.Name == DepthPassName; });
	if (!DepthPass)
	{
		OutError = FString::Printf(TEXT("BuildShotGraph: deferred node has no pre-seeded '%s' entry (engine changed?)."), DepthPassName);
		return nullptr;
	}
	DepthPass->bEnabled = true;
	DepthPass->bHighPrecisionOutput = true;   // 32-bit depth by contract (Q7)
	DepthPass->bUseLosslessCompression = true;

	FMoviePipelinePostProcessPass NormalPass;
	NormalPass.bEnabled = true;
	NormalPass.Name = NormalPassName;
	NormalPass.Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(WorldNormalMaterialPath));
	NormalPass.bHighPrecisionOutput = true;
	NormalPass.bUseLosslessCompression = true;
	Deferred->AdditionalPostProcessMaterials.Add(NormalPass);

	// Pre-compile every enabled pass material, BLOCKING. MRG's own shader flush only covers materials on primitives in the
	// world (MovieGraphDefaultRenderer.cpp:483-489), and a PPM pass material is on none. (Necessary, not sufficient: the
	// priming-frame flush in the data source closes the rest of the gap.)
	for (const FMoviePipelinePostProcessPass& Pass : Deferred->AdditionalPostProcessMaterials)
	{
		if (!Pass.bEnabled)
		{
			continue;
		}
		UMaterialInterface* Material = Pass.Material.LoadSynchronous();
		if (!Material)
		{
			OutError = FString::Printf(TEXT("BuildShotGraph: pass '%s' material '%s' did not load."), *Pass.Name, *Pass.Material.ToString());
			return nullptr;
		}
		FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
		if (!Resource)
		{
			OutError = FString::Printf(TEXT("BuildShotGraph: pass '%s' material '%s' has no resource for the shader platform."), *Pass.Name, *Material->GetPathName());
			return nullptr;
		}
		Resource->FinishCompilation();   // MaterialShared.h:2613
	}

	UMovieGraphRenderLayerNode* RenderLayer = Graph->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
	RenderLayer->bOverride_LayerName = true;
	RenderLayer->LayerName = BeautyBranchName;

	// Cryptomatte, mattes named by slot prim path (ADR 60; doc 63 S4). Same branch, so the IDs land in the same
	// multi-part EXR as beauty/depth/normal (ruled 2026-10-13: one EXR) as parts "beauty_ObjectID00..02".
	UTheatreObjectIdNode* ObjectIds = Graph->ConstructRuntimeNode<UTheatreObjectIdNode>();

	Link(Deferred, ObjectIds);
	Link(ObjectIds, RenderLayer);
	Link(RenderLayer, OutputsNode, FName(BeautyBranchName));

	if (!LinkErrors.IsEmpty())
	{
		OutError = FString::Printf(TEXT("BuildShotGraph: edge(s) NOT made: %s"), *FString::Join(LinkErrors, TEXT("; ")));
		return nullptr;
	}

	UE_LOG(LogTheatreRender, Display, TEXT("BuildShotGraph: %dx%d -> '%s/%s.%s.exr', temporal 1, spatial 1, warm-up %d (emulate MB), EXR ZIP multi-part, beauty+depth(32)+normal(32)+Cryptomatte(prim path)."),
		Resolution.X, Resolution.Y, *ExrDir, *FileStem, *FString::ChrN(FramePadding, TEXT('#')), NumWarmUpFrames);
	return Graph;
}
