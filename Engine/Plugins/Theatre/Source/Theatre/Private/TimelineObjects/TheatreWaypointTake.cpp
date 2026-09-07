// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreWaypointTake.h"

#include <pxr/base/gf/rotation.h>

#include "USDIncludesStart.h"
#include <pxr/usd/usdGeom/xformable.h>
#include <pxr/usd/usdSkel/animation.h>
#include "USDIncludesEnd.h"

#include "FTheatreAppStyle.h"
#include "LevelEditor.h"
#include "NavigationSystem.h"
#include "TimelineObjects/TheatreShots.h"
#include "SEditorViewport.h"
#include "SLevelViewport.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Actors/TheatreActor.h"
#include "Actors/TheatreWaypoint.h"
#include "Components/BoxComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Editor/ObjectPositioning.h"
#include "GameFramework/NavMovementInterface.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Slate/SceneViewport.h"
#include "Systems/TheatreTimeline.h"
#include "Widgets/SViewportStatusMessage.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "SceneView.h"
#include "Modules/ModuleManager.h"
#include "Components/SkeletalMeshComponent.h"

/*
 *Helper object that simulates navigation between waypoints and records actor data.
 *This also handles recording animation data for actors with skeletal meshes.
 */
class FWaypointCaptureWorker
{
public:

	FWaypointCaptureWorker(UTheatreWaypointTake* InTake, FStructView InSection);
	~FWaypointCaptureWorker();
	
	bool IsForSection(const TInstancedStruct<FTheatreWaypointSection>& InSection) const;
	
protected:
	
	void OnMouseButtonDown(const FPointerEvent& PointerEvent);
	
protected:
	
	TSharedPtr<SLevelViewport> Editor;
	UTheatreWaypointTake* Take = nullptr;
	FStructView Section;
	ATheatreWaypoint *Waypoint1 = nullptr, *Waypoint2 = nullptr;
	bool WorkCompleted = false;
};

TSharedPtr<FWaypointCaptureWorker> WaypointCaptureWorker;

FWaypointCaptureWorker::FWaypointCaptureWorker(UTheatreWaypointTake* InTake, FStructView InSection)
{
	Take = InTake;
	Section = InSection;
	
	Section.Get<FTheatreWaypointSection>().StartFrame = Take->GetParentShot()->ShotStartFrame;
	
	//If this is not the first section, get start frame from previous section end frame + 1
	if (Take->GetNumSections() > 1)
	{
		const FTheatreWaypointSection* PrevSection = Take->GetSection(Take->GetNumSections() - 2).GetPtr<const FTheatreWaypointSection>();
		Waypoint1 = PrevSection->Waypoints.IsValidIndex(1) ? PrevSection->Waypoints[1].LoadSynchronous() : nullptr;
		Section.Get<FTheatreWaypointSection>().StartFrame = PrevSection->EndFrame + 1;
	}
	
	FLevelEditorModule& LevelEditorModule =	FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	Editor = LevelEditorModule.GetFirstActiveLevelViewport();

	FSlateApplication::Get().OnApplicationMousePreInputButtonDownListener().AddRaw(this, &FWaypointCaptureWorker::OnMouseButtonDown);
	
	SViewportStatusMessage::CreateStatusMessageWidget(this, FText::FromString("Placing Waypoints"));
}

FWaypointCaptureWorker::~FWaypointCaptureWorker()
{
	FSlateApplication::Get().OnApplicationMousePreInputButtonDownListener().RemoveAll(this);
	
	if (!WorkCompleted)
	{
		//We were interrupted before we could finish work. Cancel the created section
		Take->RemoveSection(Take->GetSectionIndex(Section));
	}
	
	Take->GetParentShot()->SaveShot();
	
	SViewportStatusMessage::RemoveStatusMessageWidget(this);
}

bool FWaypointCaptureWorker::IsForSection(const TInstancedStruct<FTheatreWaypointSection>& InSection) const
{
	return InSection.GetMemory() == Section.GetMemory();
}

void FWaypointCaptureWorker::OnMouseButtonDown(const FPointerEvent& PointerEvent)
{
	if (PointerEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		FWidgetPath WidgetPath = FSlateApplication::Get().LocateWindowUnderMouse(
			PointerEvent.GetScreenSpacePosition(),
			FSlateApplication::Get().GetInteractiveTopLevelWindows()
		);
		
		if (WidgetPath.ContainsWidget(Editor.Get()))
		{
			//Clicked the viewport	
			FIntPoint ViewportOrigin, ViewportSize;
			Editor->GetLevelViewportClient().GetViewportDimensions(ViewportOrigin, ViewportSize);
			
			const FGeometry& MyGeometry = Editor->GetCachedGeometry();
			FIntPoint CachedOnDropLocalMousePos = FVector2f(MyGeometry.AbsoluteToLocal(PointerEvent.GetScreenSpacePosition()) * MyGeometry.Scale).IntPoint();
			CachedOnDropLocalMousePos -= ViewportOrigin;
			
			FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
				Editor->GetActiveViewport(),
				Editor->GetViewportClient()->GetScene(),
				Editor->GetViewportClient()->EngineShowFlags)
				.SetRealtimeUpdate(Editor->GetViewportClient()->IsRealtime()));
			FSceneView* View = Editor->GetViewportClient()->CalcSceneView(&ViewFamily);
			FViewportCursorLocation Cursor(View, Editor->GetViewportClient().Get(), CachedOnDropLocalMousePos.X, CachedOnDropLocalMousePos.Y);
			
			const UE::Positioning::FObjectPositioningTraceResult TraceResult = 
				UE::Positioning::TraceWorldForPositionWithDefault(Cursor, *View, nullptr);
			
			ATheatreWaypoint* Waypoint = Editor->GetSceneViewport()->GetClient()->GetWorld()->SpawnActor<ATheatreWaypoint>(ATheatreWaypoint::StaticClass(), TraceResult.Location, FRotator());
			GEditor->SelectNone(false, true);
			GEditor->SelectActor(Waypoint, true, false);
			
			if (Waypoint1)
			{
				//We already had waypoint 1. We now have waypoint 2.
				Waypoint2 = Waypoint;
				Section.GetPtr<FTheatreWaypointSection>()->Waypoints = {Waypoint1, Waypoint2};
				
				//Simulate
				{
					SViewportStatusMessage::SetMessageText(this, FText::FromString("Simulating..."));
					GAllowActorScriptExecutionInEditor = true;
					
					FActorSpawnParameters SpawnParams;
					SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					ATheatreActor* Simulator = Waypoint->GetWorld()->SpawnActor<ATheatreActor>(ATheatreActor::StaticClass(), Waypoint1->GetActorTransform(), SpawnParams);
				
					IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
					AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
					USceneComponent* SceneComp = UsdStageActor.GetGeneratedComponent(Take->GetParentPrimPath());
					
					if (USkeletalMeshComponent* SkelComp = SceneComp->GetOwner()->GetComponentByClass<USkeletalMeshComponent>())
					{
						//Spawn a skeletal mesh component in the simulator and make it play the anim blueprint
						Simulator->MakeCharacter(SkelComp->GetSkeletalMeshAsset());
					}
					
					//Set simulator extents using USD actor extents
					FVector Center, BoxExtent;
					SceneComp->GetOwner()->GetActorBounds(true, Center, BoxExtent);
					Simulator->GetCollider()->SetBoxExtent(BoxExtent);
					Simulator->GetCollider()->IgnoreActorWhenMoving(SceneComp->GetOwner(), true);
					Simulator->AddActorWorldOffset(FVector(0.0f, 0.0f, SceneComp->Bounds.BoxExtent.Z/2));
					
					//Setup navigation system
					UTheatrePathFollowingComponent* PathFollowComp = Simulator->GetComponentByClass<UTheatrePathFollowingComponent>();

					FVector GoalLocation = Waypoint2->GetActorLocation();
					FAIMoveRequest MoveRequest(GoalLocation);
					MoveRequest.SetAcceptanceRadius(5.f);
					FPathFindingQuery Query;
					UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Simulator->GetWorld());
					INavMovementInterface* NavMovementInterface = Simulator->FindComponentByInterface<INavMovementInterface>();
					// The UMoverComponent init that used to sit here is GONE with Stage C5 (doc 40,
					// 2026-09-07). ATheatreActor no longer owns a Mover: the drive chain is
					// PathFollowing -> UTheatreNavDriverComponent -> transform. The lookup would now
					// simply return null and skip, which is worse than absent — it reads as though the
					// Mover still matters here.
					// Stage C1 (doc 40): the INavMovementInterface implementer on ATheatreActor is
					// UTheatreNavDriverComponent now, not UNavMoverComponent. Resolved through the
					// interface rather than by concrete class, deliberately — a stale
					// Cast<UNavMoverComponent> here would simply return null, skip the branch, log
					// nothing, and leave the driver uninitialised on the SHIPPED rehearsal path while
					// the spike harness kept working. That is a silent production regression, and it
					// is exactly the class of failure this whole switch is trying not to repeat.
					if (UActorComponent* NavMovementComp = Cast<UActorComponent>(NavMovementInterface))
					{
						if (!NavMovementComp->HasBeenInitialized())
						{
							NavMovementComp->InitializeComponent();
						}
					}
					if (!Simulator->HasActorBegunPlay())
					{
						Simulator->DispatchBeginPlay();
					}
					const ANavigationData* NavData = (NavSys == nullptr) ? nullptr :
						NavSys->GetNavDataForProps(NavMovementInterface ? NavMovementInterface->GetNavAgentPropertiesRef() : FNavAgentProperties::DefaultProperties, Simulator->GetActorLocation());

					if (NavData)
					{
						FSharedConstNavQueryFilter NavFilter = UNavigationQueryFilter::GetQueryFilter(*NavData, Simulator, MoveRequest.GetNavigationFilter());
						FVector StartLocation = Waypoint1->GetActorLocation();
						Query = FPathFindingQuery(Simulator, *NavData, StartLocation, GoalLocation, NavFilter);
						Query.SetAllowPartialPaths(MoveRequest.IsUsingPartialPaths());
						Query.SetRequireNavigableEndLocation(MoveRequest.IsNavigableEndLocationRequired());
						if (MoveRequest.IsApplyingCostLimitFromHeuristic())
						{
							const float HeuristicScale = NavFilter->GetHeuristicScale();
							Query.CostLimit = FPathFindingQuery::ComputeCostLimitFromHeuristic(Query.StartLocation, Query.EndLocation, HeuristicScale, MoveRequest.GetCostLimitFactor(), MoveRequest.GetMinimumCostLimit()); 
						}
					}
					
					FNavPathSharedPtr OutPath;
					if (NavSys)
					{
						FPathFindingResult PathResult = NavSys->FindPathSync(Query);
						if (PathResult.Result != ENavigationQueryResult::Error)
						{
							if (PathResult.IsSuccessful() && PathResult.Path.IsValid())
							{
								PathResult.Path->EnableRecalculationOnInvalidation(true);
								OutPath = PathResult.Path;
							}
						}
					}
					
					//Bind to OnTheatreTimeChanged to record data per frame
					UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
					FDelegateHandle Handle = TSS->OnTheatreTimeChanged.AddLambda([Simulator, this](FFrameNumber Prev, FFrameNumber CurrentFrame)
					{
						if (IsValid(Simulator))
						{
							FTheatreWaypointSection& WaypointSection = Section.Get<FTheatreWaypointSection>();
							
							//Record Movement
							FTransformInfo Info;
							Info.Location = Simulator->GetActorLocation();
							Info.Rotation = Simulator->GetActorRotation();
							WaypointSection.Transforms.Add(CurrentFrame, Info);
							
							if (Simulator->GetSkeletalMesh())
							{
								//Record bone animations
								FBoneTransformMap BoneTransforms;
								TArray<FName> BoneNames;
								Simulator->GetSkeletalMesh()->GetBoneNames(BoneNames);
								for (FName BoneName : BoneNames)
								{
									BoneTransforms.BoneTransforms.Add(BoneName, Simulator->GetSkeletalMesh()->GetBoneTransform(BoneName));
								}
								WaypointSection.BoneTransforms.Add(CurrentFrame, BoneTransforms);
							}
						}
					});

					//Bind to OnRequestFinished to stop recording or cancel recording
					PathFollowComp->OnRequestFinished.AddLambda([this, Handle, Simulator](FAIRequestID RequestID, const FPathFollowingResult& Result)
					{
						UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
						TSS->OnTheatreTimeChanged.Remove(Handle);
						TSS->Stop();
						
						FTheatreWaypointSection& WaypointSection = Section.Get<FTheatreWaypointSection>();
						TArray<FFrameNumber> Keys;
						WaypointSection.Transforms.GetKeys(Keys);
						Keys.Sort();
						WaypointSection.EndFrame = Keys.Last();
						WaypointSection.SectionLength = static_cast<float>(WaypointSection.EndFrame.Value - WaypointSection.StartFrame.Value) / TSS->GetTargetFrameRate();
						
						WorkCompleted = true;
						WaypointCaptureWorker.Reset();
						
						Simulator->Destroy();
					});
					
					//Make the move request
					TSS->SetCurrentTime(Section.Get<FTheatreWaypointSection>().StartFrame);
					TSS->Play();
					PathFollowComp->RequestMove(MoveRequest, OutPath);
				}
			}
			else
			{
				//This is the first waypoint. Record it as waypoint 1
				Waypoint1 = Waypoint;
			}
		}
	}
}

UTheatreWaypointTake::UTheatreWaypointTake()
{
	TakeType = ETheatreTakeType::WaypointTake;
}

int32 UTheatreWaypointTake::GetNumSections()
{
	return Sections.Num();
}

int32 UTheatreWaypointTake::AddSection()
{
	if (!GetParentShot())
		return -1;
	
	GetParentShot()->Modify();
	int Index = Sections.Add(TInstancedStruct<FTheatreWaypointSection>::Make());
	TInstancedStruct<FTheatreWaypointSection>& Section = Sections[Index];
	Section.GetMutablePtr()->StartFrame = 0;
	Section.GetMutablePtr()->SectionLength = 100;
	Section.GetMutablePtr()->Name = TEXT("Waypoint");
	
	SetCurrentSectionId(Index);
	GetParentShot()->SaveShot();
	
	
	//Create a capture worker to simulate and record data for section
	WaypointCaptureWorker = MakeShared<FWaypointCaptureWorker>(this, FStructView(Section.GetScriptStruct(), Section.GetMutableMemory()));
	
	return Index;
}

int32 UTheatreWaypointTake::GetTakeLength()
{
	return Super::GetTakeLength();
}

bool UTheatreWaypointTake::IsTakeEmpty()
{
	return Super::IsTakeEmpty();
}

void UTheatreWaypointTake::RemoveSection(int Index)
{
	Sections.RemoveAt(Index);
}

void UTheatreWaypointTake::BakeTake()
{
	Super::BakeTake();
}

void UTheatreWaypointTake::SetCurrentSectionId(int32 NewSectionId)
{
	CurrentSectionId = NewSectionId;
}

void UTheatreWaypointTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	for (const TInstancedStruct<FTheatreWaypointSection>& S : Sections)
	{
		Fn(S.Get());
	}
}

int UTheatreWaypointTake::GetSectionIndex(FStructView Section) const
{
	for (int i=0; i < Sections.Num(); i++)
	{
		if (Sections[i].GetMemory() == Section.GetMemory())
		{
			return i;
		}
	}
	
	return INDEX_NONE;
}

FConstStructView UTheatreWaypointTake::GetSection(int32 Index) const
{
	if (Sections.IsValidIndex(Index))
	{
		return FConstStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

FStructView UTheatreWaypointTake::GetSectionMutable(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		return FStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMutableMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

void UTheatreWaypointTake::Evaluate(FFrameNumber CurrentFrame) const
{
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	USceneComponent* SceneComp = UsdStageActor.GetGeneratedComponent(GetParentPrimPath());
	if (AActor* Actor = SceneComp ? SceneComp->GetOwner() : nullptr)
	{
		for (const TInstancedStruct<FTheatreWaypointSection>& SectionInst : Sections)
		{
			//If we are recording this section, don't evaluate this
			if (WaypointCaptureWorker.IsValid() && WaypointCaptureWorker->IsForSection(SectionInst))
			{
				continue;
			}
		
			const FTheatreWaypointSection& Section = SectionInst.Get();
			if (!Section.Transforms.IsEmpty() && Section.StartFrame <= CurrentFrame && Section.EndFrame >= CurrentFrame)
			{
				//get a start and end frame in the recorded data such that the current frame lies between these two frames. Then Interp between these data
				FFrameNumber InterpStart = Section.Transforms.begin()->Key, InterpEnd = Section.Transforms.begin()->Key;
				for (const TPair<FFrameNumber, FTransformInfo>& Transform : Section.Transforms)
				{
					if (Transform.Key >= CurrentFrame)
					{
						InterpEnd = Transform.Key;
						break;
					}
		
					InterpStart = Transform.Key;
				}
	
				float InterpFactor = static_cast<float>((InterpEnd - InterpStart).Value) / (CurrentFrame - InterpStart).Value;

				Actor->SetActorLocation(Section.Transforms[InterpStart].Location + ((Section.Transforms[InterpEnd].Location - Section.Transforms[InterpStart].Location) * InterpFactor));
				Actor->SetActorRotation(Section.Transforms[InterpStart].Rotation + ((Section.Transforms[InterpEnd].Rotation - Section.Transforms[InterpStart].Rotation) * InterpFactor));
				
				//Bone transforms
				if (USkeletalMeshComponent* SkelMesh = Actor->FindComponentByClass<USkeletalMeshComponent>())
				{
					TArray<FName> BoneNames;
					SkelMesh->GetBoneNames(BoneNames);
					TArray<FTransform> BoneTransforms;
					Section.BoneTransforms[InterpStart].BoneTransforms.GenerateValueArray(BoneTransforms);
				}
			}
		}
	}
}

const FSlateBrush* UTheatreWaypointTake::GetIcon() const
{
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.WaypointTake");
}

FSlateColor UTheatreWaypointTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"));
}

void UTheatreWaypointTake::WriteToUsd(pxr::UsdPrim& Prim) const
{
	//We only handle xform prims so try casting to a xform prim
	pxr::UsdGeomXformable XFormPrim(Prim);
	if (XFormPrim)
	{
		XFormPrim.ClearXformOpOrder();
	
		//Create translate and rotate ops
		pxr::UsdGeomXformOp TranslateOp = XFormPrim.AddTranslateOp();
		pxr::UsdGeomXformOp RotationOp = XFormPrim.AddRotateXYZOp();
	
		for (const TInstancedStruct<FTheatreWaypointSection>& SectionInst : Sections)
		{
			//Write transforms
			for (const TPair<FFrameNumber, FTransformInfo>& Keyframe : SectionInst.Get().Transforms)
			{
				//TODO:: Verify axes
				TranslateOp.Set(pxr::GfVec3d(Keyframe.Value.Location.X, Keyframe.Value.Location.Y, Keyframe.Value.Location.Z), Keyframe.Key.Value);
				RotationOp.Set(pxr::GfVec3f(Keyframe.Value.Rotation.Pitch, Keyframe.Value.Rotation.Roll, Keyframe.Value.Rotation.Yaw), Keyframe.Key.Value);
			}
			
			//Record animations
			bool bJointsSet = false;
			for (const TPair<FFrameNumber, FBoneTransformMap>& Transform : SectionInst.Get().BoneTransforms)
			{
				pxr::UsdSkelAnimation anim =
						pxr::UsdSkelAnimation::Define(
							Prim.GetStage(),
							pxr::SdfPath(Prim.GetPath().AppendChild(pxr::TfToken("Animation")))
						);
				
				int frame = Transform.Key.Value;
				
				if (!bJointsSet)
				{
					TArray<FName> BoneNames;
					Transform.Value.BoneTransforms.GetKeys(BoneNames);
							
					pxr::VtArray<pxr::TfToken> Joints;
					for (FName BoneName : BoneNames)
					{
						Joints.push_back( pxr::TfToken(TCHAR_TO_UTF8(*BoneName.ToString())));
					}
					
					anim.CreateJointsAttr().Set(Joints);
					
					bJointsSet = true;
				}
				
				pxr::VtArray<pxr::GfVec3f> translations;
				pxr::VtArray<pxr::GfQuatf> rotations;
				pxr::VtArray<pxr::GfVec3h> scales;

				for (const TPair<FName, FTransform>& FrameTransform : Transform.Value.BoneTransforms)
				{
					translations.push_back(pxr::GfVec3f(FrameTransform.Value.GetLocation().X, FrameTransform.Value.GetLocation().Y, FrameTransform.Value.GetLocation().Z));
					rotations.push_back(pxr::GfQuatf(FrameTransform.Value.GetRotation().X, FrameTransform.Value.GetRotation().Y, FrameTransform.Value.GetRotation().Z, FrameTransform.Value.GetRotation().W));
					scales.push_back(pxr::GfVec3h(FrameTransform.Value.GetScale3D().X, FrameTransform.Value.GetScale3D().Y, FrameTransform.Value.GetScale3D().Z));
				}

				anim.GetTranslationsAttr().Set(translations, frame);
				anim.GetRotationsAttr().Set(rotations, frame);
				anim.GetScalesAttr().Set(scales, frame);
			}
		}
	}
}
