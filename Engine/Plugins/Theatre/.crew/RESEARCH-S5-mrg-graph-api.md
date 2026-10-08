# RESEARCH S5 - MRG graph API (UE 5.8 source)

## Q1. Building a UMovieGraphConfig in code
Root dir: `Engine/Plugins/MovieScene/MovieRenderPipeline/Source/` (abbrev MRP/). Proven pattern = MRG's own Python example
`MovieRenderPipeline/Content/Python/MovieGraphCreateConfigExample.py` `CreateBasicConfig_Internal` (lines ~35-95) - copy this.
Also `MovieRenderPipelineEditor/Private/Graph/MovieGraphConfigFactory.cpp:25,52` (`NewObject<UMovieGraphConfig>(Outer, Class, Name, Flags)`; the
"empty graph as last resort" path) and `Tests/MovieGraphTests.cpp` (uses CreateNewMovieGraphConfig, `AddLabeledEdge` at :127).

**Create transient config.** Plain `NewObject<UMovieGraphConfig>(GetTransientPackage())` is enough. Ctor `UMovieGraphConfig::UMovieGraphConfig()`
(MRP/MovieRenderPipelineCore/Private/Graph/MovieGraphConfig.cpp:565-583) does `CreateDefaultSubobject` for InputNode/OutputNode, then (if not loading)
`AddDefaultMembers()` (:641-681) which adds the `Globals` Input and Output members + 4 global variables (CameraName/FrameNumber/SequenceName/ShotName),
then `InputNode->UpdatePins(); OutputNode->UpdatePins()`. So a fresh object already has Inputs node, Outputs node, and Globals pins. No asset/package needed.

**Add nodes.** `UMovieGraphConfig::CreateNodeByClass(TSubclassOf<UMovieGraphNode>)` (header MRP/MovieRenderPipelineCore/Public/Graph/MovieGraphConfig.h:1010-1032,
inline; UFUNCTION) and typed template `ConstructRuntimeNode<T>()` (:1037). It does `NewObject<UMovieGraphNode>(this, Class, NAME_None, RF_Transactional)`,
`UpdateDynamicProperties(); UpdatePins(); Guid=NewGuid(); AddNode(this)`. No edges are created; unconnected nodes are ignored at evaluation.
`AddNode(UMovieGraphNode*)` (:722) is for already-constructed instances (re-outers them). Do NOT create Input/Output nodes (they exist).

**Connect.** `bool UMovieGraphConfig::AddLabeledEdge(UMovieGraphNode* From, const FName& FromPinLabel, UMovieGraphNode* To, const FName& ToPinLabel)`
(.h:666, .cpp:683). Settings nodes use the UNLABELED pin: pass `FName()` (NAME_None / "" in python). Branch pins on Outputs/Inputs nodes are labeled by
member name. Returns false and logs via KismetExecutionMessage if a pin label is missing (so a branch must be added BEFORE the edge).

**Inputs/Outputs.** `GetInputNode()` / `GetOutputNode()` (.h:734,738) are the "Inputs"/"Outputs" nodes. Branches = named members:
`UMovieGraphOutput* AddOutput(const FText& BaseName = {})` (.cpp:1140) and `AddInput(...)` (:1124); then `Out->SetMemberName("main_branch")`.
Both call `UpdatePins()` so the pin appears immediately. `SetMemberName` REJECTS "Globals" (:126) - that member is auto-created.
Only Outputs-node input pins matter for rendering: `CreateFlattenedGraph` (.cpp:2275-2345) walks every `OutputNode` input pin with `Properties.bIsBranch`.
Inputs-node pins are only needed when the graph is used as a SUBGRAPH; a top-level graph does not need them (the python example adds them "if you want to
use as sub-graph", lines ~78-84).

**Globals vs render-layer branch.** Globals branch (`UMovieGraphNode::GlobalsPinName`) holds global settings (output settings, file output node, warmup, etc.).
Per `CreateFlattenedGraph` (.cpp:2327-2352): after evaluating each non-Globals branch, the Globals branch is evaluated AGAIN onto that branch's config AFTER the
branch's own nodes, i.e. Globals are fall-back defaults for each branch; branch nodes win. A render layer branch = a named Output member with a chain
`[renderer nodes] -> RenderLayerNode -> Outputs.<branch>`. 

**Minimal graph that renders one layer** (Python example order, verified against flatten/renderer code):
1. `Out = Graph->GetOutputNode()`.
2. Globals chain: `GlobalOutputSettingNode -> ImageSequenceOutput (EXR/PNG node) -> Out["Globals"]`.
3. `Branch = Graph->AddOutput(); Branch->SetMemberName("main_branch")`.
4. `DeferredRenderPassNode -> RenderLayerNode -> Out["main_branch"]`.
Hard requirements found in code: (a) a `UMovieGraphRenderLayerNode` must be on the branch, else the branch is skipped in
`UMovieGraphDefaultRenderer` (MovieGraphDefaultRenderer.cpp:98-108, comment "A RenderLayerNode is required for now"), plus
`CreateFlattenedGraph` end logs Error "one or more render layer node(s) must be present" (MovieGraphConfig.cpp:2531); (b) at least one `UMovieGraphRenderPassNode`
subclass on the branch or warning "no Renderers defined" (:111) and nothing renders; (c) an output format node (file output) or nothing is written (see Q2). Output
dir etc. fall back to CDO defaults if the GlobalOutputSettingNode has no overrides.
Nodes ordering within a chain: upstream node of the edge is the "From" (left), downstream towards Outputs.

```cpp
UMovieGraphConfig* G = NewObject<UMovieGraphConfig>(GetTransientPackage());
UMovieGraphNode* Out = G->GetOutputNode();
auto* GlobalOut = G->ConstructRuntimeNode<UMovieGraphGlobalOutputSettingNode>();
auto* Exr = G->ConstructRuntimeNode<UMovieGraphImageSequenceOutputNode_EXR>();
G->AddLabeledEdge(GlobalOut, FName(), Exr, FName());
G->AddLabeledEdge(Exr, FName(), Out, UMovieGraphNode::GlobalsPinName);
UMovieGraphOutput* B = G->AddOutput(); B->SetMemberName(TEXT("main_branch"));
auto* Def = G->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
auto* Layer = G->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
G->AddLabeledEdge(Def, FName(), Layer, FName());
G->AddLabeledEdge(Layer, FName(), Out, FName(TEXT("main_branch")));
```
(Header paths for the class names are verified in Q2.) Caveat: `AddLabeledEdge`'s pin-label type is `FName`; `GlobalsPinName` is an FName static
(MovieGraphNode.h:139).

## Q2. Node classes and settings
MRP = `Engine/Plugins/MovieScene/MovieRenderPipeline/Source`. Core = MRP/MovieRenderPipelineCore, RP = MRP/MovieRenderPipelineRenderPasses.

**Do override flags need setting? YES, for every property you set.** Evidence: `UMovieGraphConfig::InitializeFlattenedNode` (Core/Private/Graph/MovieGraphConfig.cpp:1832-1851) resets
every `bOverride_<Prop>` on the flattened node to false; `CopyOverriddenProperties` (:1853+, loop :1876-1897) only copies a property from a graph node into the flattened result if its
`bOverride_<Prop>` is true (found by naming pattern `bOverride_<PropertyName>`, `FindOverridePropertyForRealProperty` :1370-1378). Non-overridden = falls back to the CDO default. MRG's own python example says the same
(`MovieGraphCreateConfigExample.py`: "you need to set the override_ flag to True"). Flags are `uint8 :1` bitfields, assignable in C++: `Node->bOverride_X = true;`.
Bool props keep their `b` (`bOverride_bEmulateMotionBlur`, `bOverride_bAllowOCIO`). Output dir lookup also checks the flag (MovieGraphConfig.cpp:44).

| Purpose | Class | Header | Notes |
|---|---|---|---|
| Render layer | `UMovieGraphRenderLayerNode` | Core/Public/Graph/Nodes/MovieGraphRenderLayerNode.h | `bOverride_LayerName=true; LayerName=TEXT("beauty")`. LayerName feeds `{layer_name}` (DefaultRenderer.cpp:129, MovieGraphConfig.cpp:2460). Python example uses `override_layer_name`/`layer_name`. |
| Deferred renderer | `UMovieGraphDeferredRenderPassNode` | RP/Public/Graph/Nodes/MovieGraphDeferredPassNode.h | SPATIAL: `bOverride_SpatialSampleCount=true; SpatialSampleCount=N` (default 1). AA: `bOverride_AntiAliasingMethod`/`AntiAliasingMethod` (default TSR). Also `bOverride_bDisableToneCurve`, `bOverride_bAllowOCIO`, `bOverride_ViewModeIndex`, `bOverride_bIncludeBeautyRenderInOutput`. |
| TEMPORAL sample count | `UMovieGraphSamplingMethodNode` (NOT on the deferred node) | Core/Public/Graph/Nodes/MovieGraphSamplingMethodNode.h:33-44 | `bOverride_TemporalSampleCount=true; TemporalSampleCount=N` (default 1; Globals-only; ctor Core/Private/Graph/Nodes/MovieGraphSamplingMethodNode.cpp:12-21). `SamplingMethodClass` defaults to `UMovieGraphLinearTimeStep`. Put on Globals chain. |
| Output resolution / dir / fps | `UMovieGraphGlobalOutputSettingNode` | Core/Public/Graph/Nodes/MovieGraphGlobalOutputSettingNode.h:146-260 | `bOverride_OutputResolution=true; OutputResolution = UMovieGraphLibrary::NamedResolutionFromSize(W,H)` (Core/Public/Graph/MovieGraphBlueprintLibrary.h:285; struct `FMovieGraphNamedResolution{ProfileName, Resolution(FIntPoint), Description}` MovieGraphNamedResolution.h:12-37, so setting `.Resolution=FIntPoint` directly also works). `bOverride_OutputDirectory=true; OutputDirectory.Path=TEXT("D:/x/{sequence_name}")` (FDirectoryPath; ctor default `{project_dir}/Saved/MovieRenders/`, GlobalOutputSettingNode.cpp:26). Also `OutputFrameRate`, `ZeroPadFrameNumbers`, `bOverwriteExistingOutput`, `CustomPlaybackRangeStart/End`, each with its flag. |
| Camera: shutter + overscan | `UMovieGraphCameraSettingNode` | Core/Public/Graph/Nodes/MovieGraphCameraNode.h:13 | `ShutterTiming` (enum `EMoviePipelineShutterTiming`; ctor default `FrameCenter`), `OverscanPercentage` (range 0-100, NOT 0-1; default 0). Flags `bOverride_ShutterTiming`, `bOverride_OverscanPercentage`. FrameCenter is already the CDO default; set it explicitly only for intent. Globals-only. |
| Warm-up / MB emulation | `UMovieGraphWarmUpSettingNode` | Core/Public/Graph/Nodes/MovieGraphWarmUpSettingNode.h | `bOverride_NumWarmUpFrames/NumWarmUpFrames` (default 0); `bOverride_bEmulateMotionBlur/bEmulateMotionBlur` (default false; per header doc: evaluates frame 0, waits NumWarmUpFrames rendering each, evaluates frame 1, then frame 0 again); `LayerWarmUpFrames`. Globals-only (Private/Graph/Nodes/MovieGraphWarmUpSettingNode.cpp:16, ctor :11-13). |
| EXR single-layer | `UMovieGraphImageSequenceOutputNode_EXR` | RP/Public/MovieGraphImageSequenceOutputNode.h (EXR class after the abstract base) | One file per render-id. `bOverride_Compression/Compression` (`EEXRCompressionFormat`, ctor PIZ), `bOverride_CompressionLevel/CompressionLevel` (DWA only), `bOverride_LosslessCompression/LosslessCompression` (valid None,RLE,ZIPS,ZIP,PIZ; used for lossless-flagged passes such as depth). |
| EXR multi-layer | `UMovieGraphImageSequenceOutputNode_MultiLayerEXR` (derives from the above) | same header | Same props. `GetBranchRestriction()==Globals` -> connect on Globals chain. Ctor sets `FileNameFormat="{sequence_name}.{frame_number}"`. Both EXR nodes: `ShouldCropOverscanImpl()=false`, so overscan stays in the data window and the display window = target resolution. |
| EXR bit depth | NO node property | - | Not a setting. Per-layer pixel type decides (Q3). `bQuantizeTo8Bit=false` in EXR ctor; 8-bit data would be upconverted to HALF (RP/Private/MoviePipelineEXROutput.cpp:~268-283). |
| File name format | `FileNameFormat` on `UMovieGraphFileOutputNode` (base of all output nodes) | Core/Public/Graph/Nodes/MovieGraphFileOutputNode.h:83-87 | `bOverride_FileNameFormat=true; FileNameFormat=TEXT("{sequence_name}.{layer_name}.{frame_number}")` (base default). Directory is NOT here; it is `OutputDirectory` on the Global Output Settings node. PPM (depth/normal) passes use `PPMFileNameFormat` on the deferred node (ctor default `{sequence_name}.{layer_name}.{renderer_sub_name}.{frame_number}`, flag `bOverride_PPMFileNameFormat`) when written to separate files. |

Branch restrictions: GlobalOutputSetting, Camera, Warmup, SamplingMethod, MultiLayerEXR are Globals-only -> they go on the `Globals` chain. Deferred + RenderLayer go on the branch.

```cpp
auto* Out  = G->ConstructRuntimeNode<UMovieGraphGlobalOutputSettingNode>();
Out->bOverride_OutputResolution = true; Out->OutputResolution = UMovieGraphLibrary::NamedResolutionFromSize(1920,1080);
Out->bOverride_OutputDirectory  = true; Out->OutputDirectory.Path = OutDir;
auto* Samp = G->ConstructRuntimeNode<UMovieGraphSamplingMethodNode>();
Samp->bOverride_TemporalSampleCount = true; Samp->TemporalSampleCount = 8;
auto* Cam  = G->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
Cam->bOverride_ShutterTiming = true; Cam->ShutterTiming = EMoviePipelineShutterTiming::FrameCenter;
Cam->bOverride_OverscanPercentage = true; Cam->OverscanPercentage = 10.f;
auto* Warm = G->ConstructRuntimeNode<UMovieGraphWarmUpSettingNode>();
Warm->bOverride_NumWarmUpFrames = true; Warm->NumWarmUpFrames = 4;
Warm->bOverride_bEmulateMotionBlur = true; Warm->bEmulateMotionBlur = true;
auto* Exr  = G->ConstructRuntimeNode<UMovieGraphImageSequenceOutputNode_MultiLayerEXR>();
Exr->bOverride_Compression = true; Exr->Compression = EEXRCompressionFormat::ZIP;
// Globals chain (unlabeled pins): Out -> Samp -> Cam -> Warm -> Exr -> Outputs["Globals"]
auto* Def  = G->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
Def->bOverride_SpatialSampleCount = true; Def->SpatialSampleCount = 4;
auto* Layer = G->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
Layer->bOverride_LayerName = true; Layer->LayerName = TEXT("beauty");
```
Module deps: `MovieRenderPipelineCore`, `MovieRenderPipelineRenderPasses` (Deferred + EXR nodes live in RenderPasses, not Core). I did NOT open MovieGraphRenderLayerNode.h; spelling of `LayerName`/`bOverride_LayerName` is from the python example plus .cpp usage - confirm with one grep.

## Q3. Extra passes (world normal, scene depth); EXR layouts
**Mechanism: post-process material passes on the deferred node** (`UMovieGraphDeferredRenderPassNode::AdditionalPostProcessMaterials`, `TArray<FMoviePipelinePostProcessPass>`, flag `bOverride_AdditionalPostProcessMaterials`).
`FMoviePipelinePostProcessPass` (RP/Public/MoviePipelineDeferredPasses.h:19-53): `bEnabled`, `Name` (-> `{renderer_sub_name}` and EXR layer name), `Material` (TSoftObjectPtr<UMaterialInterface>),
`bHighPrecisionOutput` (32-bit), `bUseLosslessCompression`.

**Engine materials (plugin content):** `/MovieRenderPipeline/Materials/MovieRenderQueue_WorldDepth.MovieRenderQueue_WorldDepth` and `/MovieRenderPipeline/Materials/MovieRenderQueue_WorldNormal.MovieRenderQueue_WorldNormal`
(files `MovieRenderPipeline/Content/Materials/MovieRenderQueue_WorldDepth.uasset`, `..._WorldNormal.uasset`; `_MotionVectors` too). `UMovieGraphImagePassBaseNode::DefaultDepthAsset`/`DefaultMotionVectorsAsset`:
RP/Private/Graph/Nodes/MovieGraphImagePassBaseNode.cpp:28-29 (header :126-127). No DefaultNormalAsset constant exists: add WorldNormal by path.
The deferred node ctor (RP/Private/Graph/Nodes/MovieGraphDeferredPassNode.cpp:~176-201) already pre-seeds depth (Name "depth", bEnabled=false, bHighPrecisionOutput=TRUE, bUseLosslessCompression=true) and motion (Name "motion", false, false, true). So for depth flip the existing entry's `bEnabled` and set `bOverride_AdditionalPostProcessMaterials=true`; normal is an appended entry.

```cpp
Def->bOverride_AdditionalPostProcessMaterials = true;
// [0]=depth (32-bit, lossless), [1]=motion already seeded by ctor
Def->AdditionalPostProcessMaterials[0].bEnabled = true;
FMoviePipelinePostProcessPass N;
N.bEnabled = true; N.Name = TEXT("normal");
N.Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/MovieRenderPipeline/Materials/MovieRenderQueue_WorldNormal.MovieRenderQueue_WorldNormal")));
N.bHighPrecisionOutput = true;   // 32-bit normals; false => half
N.bUseLosslessCompression = true;
Def->AdditionalPostProcessMaterials.Add(N);
```
Don't index [0] blindly in production: find by `Name == "depth"` (the CDO seeding order is a ctor detail).
Caveats: (1) Material must be Post Process domain, blendable location After Tonemapping (header comment :37-39); PPM passes get `bAllowsCompositing=false, bAllowOCIO=false`, alpha forced to 1 unless the material writes alpha (RP/Private/Graph/Renderers/MovieGraphDeferredPass.cpp:655-700). (2) Header note says PPM passes need multisample effects off for pixel alignment; I did not verify how PPM passes behave under temporal accumulation with MB. Probe empirically. (3) `ViewModeIndex` cannot do it (VMI_VisualizeBuffer is in `InvalidEnumValues`). Object-ID/cryptomatte nodes not searched.

**One multi-layer EXR with half-float beauty + 32-bit float depth: YES, writer supports it.** Pixel type is PER LAYER.
- `FEXRImageWriteTask` layer loop, RP/Private/MoviePipelineEXROutput.cpp:205-290: per layer `RawBitDepth=Layer->GetBitDepth()`, `case 16: CompressRaw<Imf::HALF>`, `case 32: CompressRaw<Imf::FLOAT>` (:282-289). Mixed in one file.
- Beauty accumulator keeps the sample type (Float16 -> FFloat16Color; Float32 -> FLinearColor), RP/Private/Graph/Renderers/MovieGraphImagePassBase.cpp:895-915. A PPM with `bHighPrecisionOutput` sets `BufferPipe->bIsExpecting32BitPixelData=true` (MovieGraphDeferredPass.cpp:672-676) -> Float32 -> written FLOAT.
- `UMovieGraphImageSequenceOutputNode_MultiLayerEXR::OnReceiveImageDataImpl` (RP/Private/MovieGraphImageSequenceOutputNode.cpp, ~:880-1050) adds each render-id as a layer via `UpdateTaskPerLayer` (:495-545), preserving each `FImagePixelData` type.
- Compression: `Compression` applies to all layers except those flagged lossless (depth via `bUseLosslessCompression`), which use `LosslessCompression`.
Unverified: what pixel type the beauty actually arrives as (header says scene color precision follows r.SceneColorFormat). Confirm by inspecting EXR channel types (`exrheader` / `oiiotool --info -v`).
Fallback: single-layer EXR node = one file per render-id (beauty/depth/normal separate, each keeps its own bit depth).

## Q4. Running the pipeline with a code-built (transient) graph
**Answer: yes, a transient non-asset UMovieGraphConfig works. No asset, package, or specific outer is required.** Proof is MRG's own code, which does exactly this:
- `UMovieGraphPipeline::DuplicateJobAndConfiguration` (MRP/MovieRenderPipelineCore/Private/Graph/MovieGraphPipeline.cpp:195-250): for a Basic-config job it calls `UMoviePipelineBasicConfig::GenerateGraph(BasicConfig, CurrentJobDuplicate)` (MoviePipelineBasicConfig.cpp:250-455) which builds a graph with the JOB DUPLICATE as outer (a transient object), assigns it with `CurrentJobDuplicate->SetGraphPreset(GeneratedGraph, false)`, and then renders it. Also `MovieRenderPipelineEditor/Private/MoviePipelineEditorBlueprintLibrary.cpp:476` and `MoviePipelineNewProcessExecutor.cpp:114` call `GenerateGraph(..., GetTransientPackage())`.
- `GenerateGraph` is itself the best C++ example of building/configuring a graph in code (duplicate template, then `Graph->InsertAfter(InputNode, NodeClass, PinName)` (MovieGraphConfig.h:~713) + set `bOverride_*` + values): lines 313-440. Template path from `TemplateGraphPath` (BasicConfigTemplateGraph.uasset in plugin Content). Worth reading in full for a "modify the shipped default instead of building from empty" approach. NB: it loads the template as an asset; a from-scratch `NewObject` avoids that.

**Is the job duplicated? Yes, and so is the graph.** `DuplicateJobAndConfiguration()` (:195-206): `StaticDuplicateObjectEx(Job, this)`, ApplyFlags=RF_Transient, name `<Job>_Duplicate`. Then `MoviePipeline::DuplicateConfigRecursive(CurrentJobDuplicate->GetGraphPreset(), DuplicatedGraphs)` (MoviePipelineUtils.cpp:339-399) duplicates the graph (and subgraphs) into `GetTransientPackage()`, flags RF_Transient, name `<Graph>_Duplicate`, then `CurrentJobDuplicate->SetGraphPreset(DuplicatePrimaryConfig, false)` (:252-261). All pipeline code reads the duplicates (comment :197-201). Consequences:
 - Mutating the original `Job`/graph AFTER `Initialize` has no effect on the render. Build + configure everything BEFORE Initialize.
 - The original graph is only needed alive until `Initialize` returns (the dup copies it). Keep it rooted/UPROPERTY until then (the spike already does `Collector.AddReferencedObject(GraphPreset)`).
 - Pointers you hold to nodes of the original don't alias the render's nodes.

**Soft-pointer note.** `UMoviePipelineExecutorJob::GraphPreset` is a `TSoftObjectPtr<UMovieGraphConfig>`; `GetGraphPreset()` = `GraphPreset.LoadSynchronous()` (MoviePipelineQueue.h:183-186). `SetGraphPreset(const UMovieGraphConfig*, bool bUpdateVariableAssignments=true)` (MoviePipelineQueue.cpp:297-330) assigns via `const_cast`, flips `ConfigMode=Graph`, and (default) calls `RefreshAllVariableAssignments()`. A transient object yields soft path `/Engine/Transient.MovieGraphConfig_N`, which resolves while the object is alive in memory (no disk load involved). Inference from engine pattern (GenerateGraph does the same), not independently tested here: in UE `TSoftObjectPtr::LoadSynchronous` returns the in-memory object if it exists. If it ever returned null, `Initialize` would hit `ensureAlwaysMsgf(InJob->GetGraphPreset() || IsUsingBasicConfiguration())` (MovieGraphPipeline.cpp:74), so a failure is loud, not silent.
 - Pass `bUpdateVariableAssignments=false`? Not needed for a graph with only the auto Globals variables; `RefreshAllVariableAssignments` just builds assignment containers keyed by graph soft ptr (MoviePipelineQueue.cpp:285 `RefreshVariableAssignments(GraphPreset.LoadSynchronous(), ...)`). Default is fine.
 - Do NOT save/serialize that job or graph (soft path to /Engine/Transient would dangle) - the spike's job is already RF_Transient.

```cpp
UMovieGraphConfig* Graph = BuildGraph();                        // NewObject<...>(GetTransientPackage()) + nodes, see Q1/Q2
UMoviePipelineExecutorJob* Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage(), NAME_None, RF_Transient);
Job->SetGraphPreset(Graph);                                     // keep Graph in a UPROPERTY / AddReferencedObject until Initialize returns
UMovieGraphPipeline* P = NewObject<UMovieGraphPipeline>(PIEWorld, UMovieGraphPipeline::StaticClass(), NAME_None, RF_Transient);
FMovieGraphInitConfig Init; Init.DataSourceClass = UTheatreRenderSpikeDataSource::StaticClass();
P->Initialize(Job, Init);                                       // duplicates Job + Graph here
```
Other `Initialize` preconditions seen (MovieGraphPipeline.cpp:61-95): `FApp::CanEverRender()` (no -nullrhi), job non-null, pipeline state Uninitialized (single use), `GetWorld()` valid via outer.

## Q5. Output-frame time inside the data source (`SyncDataSourceTime`)
**Answer: yes. There is an accessor, and the discard flag is already correct at the moment `SyncDataSourceTime` is called.**
MRP = `Engine/Plugins/MovieScene/MovieRenderPipeline/Source/MovieRenderPipelineCore`.

Chain (all public, game thread, same call stack as the sync):
```cpp
void UTheatreRenderSpikeDataSource::SyncDataSourceTime(const FFrameTime& InTime)
{
    UMovieGraphPipeline* P = GetOwningGraph();                       // MRP/Public/Graph/MovieGraphDataTypes.h:320 (UMovieGraphDataSourceBase)
    const FMovieGraphTimeStepData TS = P->GetTimeStepInstance()->GetCalculatedTimeData();
    //   GetTimeStepInstance(): MRP/Public/Graph/MovieGraphPipeline.h:107 (returns GraphTimeStepInstance, Private/Graph/MovieGraphPipeline.cpp:1185)
    //   GetCalculatedTimeData(): UMovieGraphTimeStepBase virtual, DataTypes.h:144 (UFUNCTION BlueprintCallable); the core impl
    //   UMovieGraphCoreTimeStep returns a COPY of CurrentTimeStepData (Public/Graph/MovieGraphCoreTimeStep.h:35).
    const bool bOutputSample = !TS.bDiscardOutput;                   // MovieGraphTimeStepData.h:118
    // other useful fields: TS.OutputFrameNumber, TS.RootFrameNumber, TS.ShotFrameNumber, TS.TemporalSampleIndex/Count,
    //   TS.bIsFirstTemporalSampleForFrame / bIsLastTemporalSampleForFrame, TS.bRequiresAccumulator
}
```
Why it is valid at sync time: `UMovieGraphCoreTimeStep::TickProducingFrames` (MRP/Private/Graph/MovieGraphCoreTimeStep.cpp:51-...) sets `CurrentTimeStepData.bDiscardOutput` in its state logic - `=true` for WarmingUp (:290) and for the MotionBlur-emulation state (:319); `=false` for Rendering (:362) and cooldown (:425) - and only THEN, near the end of the same function, assigns `OutputFrameNumber` (:494) and calls `GetOwningGraph()->GetDataSourceInstance()->SyncDataSourceTime(FinalEvalTime)` (:555), followed by `JumpDataSource` if `bShouldJump` (:556-559). So at :555 the struct already reflects the sample about to be evaluated.
Caveat 1: `bDiscardOutput` is TRUE for BOTH engine warm-up frames (:290) and the MB-emulation sample (:319). Both are non-output; for the hard-fail "output frame must be whole" check that is exactly what you want (non-output samples, including warm-up frames that "walk" in from before the shot, are exempt). If you need to tell them apart: `P->GetActiveShotList()[P->GetCurrentShotIndex()]->ShotInfo.State` is `EMovieRenderShotState::WarmingUp` vs `MotionBlur` vs `Rendering` (MovieRenderPipelineDataTypes.h; `GetActiveShotList()` MovieGraphPipeline.h:85, `GetCurrentShotIndex()` :88; core step reads the same as `ActiveShotList[CurrentShotIndex]`, CoreTimeStep.cpp:55).
Caveat 2: `ShotInfo.CurrentTimeInRoot` (`FMoviePipelineCameraCutInfo::CurrentTimeInRoot`, MRP/Public/MovieRenderPipelineDataTypes.h:583, root tick-resolution FFrameTime, "tracks sub-frames too") IS reachable via `P->GetActiveShotList()[P->GetCurrentShotIndex()]->ShotInfo.CurrentTimeInRoot` (UMoviePipelineExecutorShot::ShotInfo, MoviePipelineQueue.h:324) but it is the shot's frame cursor, NOT the eval time of the sample: `InTime` (FinalEvalTime) = CurrentTimeInRoot + MB centering offset + shutter offset (CoreTimeStep ~:462/:555), and during MB emulation the temporal range is rewritten to (UpperBound-1 tick). So do not compare `InTime` with `CurrentTimeInRoot` to detect discards; use `bDiscardOutput`.
Caveat 3: with temporal sub-samples >1, OUTPUT samples are legitimately sub-frame (each temporal sample is a different time inside the shutter). "Every output sample is whole" holds only for TemporalSampleCount=1 with FrameCenter + whole-frame shutter math; with TS>1 the sub-frame samples ARE output and must not hard-fail. Gate the whole-frame check on `TS.TemporalSampleCount == 1` (or on `bIsFirst && bIsLast`), else you will fail every motion-blurred render. Check `TemporalSampleCount` field name in MovieGraphTimeStepData.h (it is read at CoreTimeStep.cpp:~497-499 as `CurrentTimeStepData.TemporalSampleCount`).

## Q6. Stage-load completion after `AUsdStageActor::SetRootLayer`
UE = `Engine/Plugins/Importers/USDImporter/Source/USDStage` (USDStage module).
**Answer: `SetRootLayer` is SYNCHRONOUS for translation. When it returns, translation has finished. `OnStageLoaded` is the event for it.**
- `AUsdStageActor::SetRootLayer(const FString&)` (Private/UsdStageActor.cpp:2434-2471) -> `UnloadUsdStage(); CloseUsdStage(); RootLayer.FilePath=...; LoadUsdStage(bOpenIfNeeded=true)` (:2467) inline. (It only takes a path string; there is no layer-object overload in the header, Public/UsdStageActor.h:198.)
- `AUsdStageActor::LoadUsdStage` (:3177-3320) runs `LoadAssets(...)`, `UpdatePrim(root, true, ...)`, then `TranslationContext->CompleteTasks()` (:3265) - which loops until `TranslatorTasks` is empty, i.e. blocks (Runtime/USDCore/Source/USDUtilities/Private/Objects/USDSchemaTranslator.cpp:174-215) - then `OnStageLoaded.Broadcast()` (:3306), all on the calling thread (game thread).
- Delegate: `AUsdStageActor::FOnStageActorEvent OnStageLoaded;` (Public/UsdStageActor.h:184; `DECLARE_EVENT(AUsdStageActor, FOnStageActorEvent)` :180). Sibling events: `OnPreStageChanged`, `OnStageChanged` (fires in SetRootLayer-adjacent paths, :1301, :2424, :3024), `OnStageUnloaded`, static `OnActorLoaded(AUsdStageActor*)` (:178, fires on actor creation, NOT load completion).
- Therefore reliable pattern = just call `SetRootLayer(Path)` and continue on the next line; bind `OnStageLoaded` only if you need a belt-and-braces signal or if a different code path (e.g. `SetStageState`, property edits, reload) triggers loads.

```cpp
bool bLoaded = false;
FDelegateHandle H = Stage->OnStageLoaded.AddLambda([&]{ bLoaded = true; });   // FOnStageActorEvent is a DECLARE_EVENT: AddLambda ok
Stage->SetRootLayer(Path);          // synchronous; bLoaded is true on return IF the load actually ran
Stage->OnStageLoaded.Remove(H);
check(bLoaded && Stage->GetUsdStage());
```
Pitfalls (these produce NO event, silently):
 1. `SetRootLayer` early-returns if the path already points at the stage's current root layer (:2445-2453). No unload, no load, no `OnStageLoaded`. If you re-render the same file after editing it, you must reload some other way.
 2. `LoadUsdStage` early-returns before `OnStageLoaded` if the asset cache cannot be set up (:3183-3191), the stage fails to open (:3208-3214), or `StageState != OpenedAndLoaded` (:3217-3220). So after SetRootLayer verify `Stage->GetUsdStage()` is valid and `RootLayer.FilePath` non-empty rather than trusting the absence of an error.
 3. "Translation finished" does not cover GPU/async engine work: texture streaming and material shader compilation continue afterwards; the stage's `Time` is reset to the layer's StartTimeCode on load (:3270-3276, only when `IsActorInitialized()`), so set time AFTER load. I did not verify whether a shader-compile flush (`GShaderCompilingManager->FinishAllCompilation()`) is needed before a render; that is a UE-wide concern, not a USD one.
 4. Later layer edits flow through `OnPrimChanged(const FString&, bool)` / USD notice resync, not `OnStageLoaded` (:3306 only in LoadUsdStage).
 5. The CLAUDE.md note about sublayer insert on a loaded stage relying on resync: not covered here; `OnStageLoaded` will NOT fire for it.

## Q7. PIE on an UNSAVED (untitled) level
ED = `Engine/Source/Editor`. **Answer: in-process `RequestPlaySession` has no saved-package requirement; it duplicates the in-memory editor world. BUT correct the premise first: `ULevelEditorSubsystem::NewLevelFromTemplate` ALWAYS saves, so it cannot give you an unsaved level.**

**Premise correction.** `ULevelEditorSubsystem::NewLevelFromTemplate(AssetPath, TemplateAssetPath)` (ED/LevelEditor/Private/LevelEditorSubsystem.cpp:468-536) loads the template as an untitled package, then ends with `UEditorLoadingAndSavingUtils::SaveMap(World, DestinationLongPackagePath)` (:528-533) and returns false if the save fails. It also fails if a package already exists at AssetPath (:498-503) and requires a valid destination path. The spike "saved it" because that function does. For a no-save level use instead:
- `UEditorLoadingAndSavingUtils::NewMapFromTemplate(const FString& PathToTemplateLevel, bool bSaveExistingMap)` (ED/UnrealEd/Public/FileHelpers.h:48; impl ED/UnrealEd/Private/FileHelpers.cpp:5885-5900) = `FEditorFileUtils::LoadMap(Template, /*LoadAsTemplate=*/true)`: "load into an untitled outermost package, preventing the map saving over the original file" (FileHelpers.h:274-280). Returns `GEditor->GetEditorWorldContext().World()`. Pass `bSaveExistingMap=false`, otherwise it runs `SaveDirtyPackages` first (:5889) and may prompt.
- Or `UEditorLoadingAndSavingUtils::NewBlankMap(false)` (FileHelpers.h:45) for an empty untitled world.
Modal prompts: `LoadMap` with a dirty current editor world may show a save prompt; `NewLevelFromTemplate` sets `GIsRunningUnattendedScript` via TGuardValue (LevelEditorSubsystem.cpp:470) for this reason. Not traced further.

**PIE path, no save gate.**
- `UEditorEngine::RequestPlaySession(const FRequestPlaySessionParams&)` (ED/UnrealEd/Private/PlayLevel.cpp:985-1011) just stores the request for next tick. `StartQueuedPlaySessionRequestImpl` (:1112+) decides `bIsSeparateProcess` (:~1160-1175) and ONLY then calls `SaveMapsForPlaySession()` (:1178). That function is the one that checks `FEditorFileUtils::GetFilename(GWorld).Len()==0` ("unsaved newly created world"), prompts `SaveCurrentLevel()`, and reloads (:1021-1052). It is NOT called for the in-process path.
- In-process: `StartPlayInEditorSession(...)` (:2575; dispatch `EPlaySessionDestinationType::InProcess` at :1195-1197) -> `UGameInstance::InitializeForPlayInEditor` (Runtime/Engine/Private/GameInstance.cpp:~337-339, "Standard PIE path: just duplicate the EditorWorld") -> `UEditorEngine::CreatePIEWorldByDuplication` (PlayLevel.cpp:2313-2430): `PlayWorldMapName = UWorld::ConvertToPIEPackageName(InWorld->GetOutermost()->GetName(), PIEInstance)`, `CreatePackage(...)` with `PKG_PlayInEditor | PKG_NewlyCreated`; the comment at :2337 says "so we don't try to resolve its linker as it is unsaved duplicated world package". `SetLoadedPath(InPackage->GetLoadedPath())` just copies an empty path for an untitled world. Nothing in this path reads the map from disk or tests `DoesPackageExist`.
- So untitled `/Temp/Untitled_N` -> PIE package `UEDPIE_0_Untitled_N` works by construction (same as pressing Play on a fresh New Level).

**What WOULD force a save (avoid in production):** `bIsSeparateProcess` = `NumClients > 1`, or `NetMode == PIE_Client` (dedicated server in a separate process), or destinations `NewProcess` / `Launcher` (PlayLevel.cpp:~1160-1182, :1198+). Keep `SessionDestination = InProcess`, `WorldType = PlayInEditor`, single client, standalone net mode. The request copies `ULevelEditorPlaySettings` from the CDO when you pass none (:993-1000), so a user's Level Editor Play settings (number of players, net mode) leak in: pass your own `EditorPlaySettings` object with NumClients=1 / Standalone.
**Unverified:** (a) I did not execute this on an untitled map; code review only. (b) World Partition untitled worlds not examined (use a non-WP template). (c) Modal prompt behavior of `LoadMap` with a dirty world not traced. (d) the USD stage actor's own PIE transition (`bIsTransitioningIntoPIE`, UsdStageActor.cpp:3065-3074, :4080) re-loads the stage in the PIE world; the spike already handles that on a saved level and nothing there depends on the level being saved.

```cpp
UWorld* W = UEditorLoadingAndSavingUtils::NewMapFromTemplate(TEXT("/Game/Maps/Template"), /*bSaveExistingMap*/ false); // untitled, nothing written
// ... spawn AUsdStageActor, SetRootLayer(...) in the editor world (Q6) ...
FRequestPlaySessionParams P;
P.WorldType = EPlaySessionWorldType::PlayInEditor;
P.SessionDestination = EPlaySessionDestinationType::InProcess;
GEditor->RequestPlaySession(P);   // starts next editor tick; no save
```

## Summary for the implementer
Verified decisions (details and file:line above):
1. Build the graph with `NewObject<UMovieGraphConfig>(GetTransientPackage())`. The ctor already creates the Inputs/Outputs nodes and the `Globals` pins (Q1). No asset/package/outer needed (Q4).
2. Globals chain (settings nodes use unlabeled pins `FName()`); create nodes with `G->ConstructRuntimeNode<T>()`, wire with `G->AddLabeledEdge(From, FName(), To, FName())`:
   `UMovieGraphGlobalOutputSettingNode -> UMovieGraphSamplingMethodNode -> UMovieGraphCameraSettingNode -> UMovieGraphWarmUpSettingNode -> UMovieGraphImageSequenceOutputNode_MultiLayerEXR -> Outputs["Globals"]` (last edge: `AddLabeledEdge(Exr, FName(), G->GetOutputNode(), UMovieGraphNode::GlobalsPinName)`).
   Set `bOverride_<Prop> = true` for EVERY property you set (Q2); unflagged properties are silently ignored (CDO default used).
   - OutputResolution via `UMovieGraphLibrary::NamedResolutionFromSize(W,H)`; OutputDirectory.Path (tokens allowed); frame rate / zero-pad if needed.
   - TemporalSampleCount on the Sampling node; ShutterTiming=FrameCenter (already default), OverscanPercentage 0-100 on the Camera node.
   - WarmUp: NumWarmUpFrames, bEmulateMotionBlur (the discarded sample Q5 detects).
   - EXR node: Compression + LosslessCompression; bit depth is not a setting.
3. Render-layer branch: `UMovieGraphOutput* B = G->AddOutput(); B->SetMemberName(TEXT("main_branch"));` (must exist before the edge), then
   `UMovieGraphDeferredRenderPassNode -> UMovieGraphRenderLayerNode -> Outputs["main_branch"]`. A RenderLayer node on the branch is REQUIRED or nothing renders (DefaultRenderer.cpp:98-108). Deferred: SpatialSampleCount (+flag).
4. Passes: `Def->bOverride_AdditionalPostProcessMaterials = true`; enable the pre-seeded "depth" entry (32-bit, lossless) and append a WorldNormal entry
   (`/MovieRenderPipeline/Materials/MovieRenderQueue_WorldNormal.MovieRenderQueue_WorldNormal`, bHighPrecisionOutput as desired). In the multi-layer EXR, beauty stays half and depth is float32 (writer is per-layer, Q3). Verify channel types on a real output file.
5. Run: `Job = NewObject<UMoviePipelineExecutorJob>(Transient, NAME_None, RF_Transient); Job->SetGraphPreset(Graph);` then `Pipeline->Initialize(Job, InitConfig)`. The pipeline DUPLICATES job + graph at Initialize (Q4): finish all graph edits before Initialize, keep the original graph rooted until it returns.
6. Data source `SyncDataSourceTime`: `GetOwningGraph()->GetTimeStepInstance()->GetCalculatedTimeData().bDiscardOutput` is true for warm-up and MB-emulation samples and is already set at sync time (Q5). Do not hard-fail on non-whole `InTime` when `bDiscardOutput`, or when TemporalSampleCount > 1 (sub-frame output samples are legitimate).
7. Stage load: `SetRootLayer(Path)` is synchronous (blocks in `CompleteTasks`); `OnStageLoaded` fires inside it. It silently does nothing if the same layer is already the root (Q6) - verify `GetUsdStage()` afterwards.
8. Level: do NOT use `ULevelEditorSubsystem::NewLevelFromTemplate` (it saves). Use `UEditorLoadingAndSavingUtils::NewMapFromTemplate(Template, false)`; in-process `RequestPlaySession`, single client, standalone net mode needs no saved level (Q7).

Open items I could not close (ranked by risk): (1) real beauty pixel type, and whether PPM depth/normal get blurred by temporal accumulation + motion blur (empirical); (2) untitled-level PIE not executed (code-read only); (3) WP template levels; (4) shader-compile flush before first frame; (5) Cryptomatte/Object-ID passes (not searched).
