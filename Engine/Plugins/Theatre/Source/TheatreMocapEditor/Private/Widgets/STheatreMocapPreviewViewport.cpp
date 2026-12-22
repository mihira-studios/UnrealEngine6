// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapPreviewViewport.h"

#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfPath.h"

FTheatreMocapPreviewViewportClient::FTheatreMocapPreviewViewportClient(const TSharedRef<SEditorViewport>& InWidget)
	: FEditorViewportClient(/*ModeTools*/ nullptr, /*PreviewScene*/ nullptr, InWidget)   // no preview scene: Theatre's own world
{
	SetRealtime(true);
	SetGameView(true);   // no editor helpers, gizmos or selection outlines: the shot as it renders
	EngineShowFlags.SetGrid(false);
	EngineShowFlags.SetSelectionOutline(false);
	ViewFOV = 40.f;
	FramePoint(FVector::ZeroVector, 520.f);
}

void FTheatreMocapPreviewViewportClient::FramePoint(const FVector& Target, float Distance)
{
	const FVector Aim = Target + FVector(0.f, 0.f, 95.f);   // a standing Manny's middle
	FocusAim = Aim;
	const FVector Eye = Aim + FVector(-Distance * 0.82f, -Distance * 0.57f, 60.f);
	SetViewLocation(Eye);
	SetViewRotation((Aim - Eye).Rotation());
}

void FTheatreMocapPreviewViewportClient::Orbit(float Degrees)
{
	if (!CameraPrim.IsEmpty())
	{
		return;   // locked to a shot camera
	}
	const FVector Offset = GetViewLocation() - FocusAim;
	const FVector Turned = FRotator(0.f, Degrees, 0.f).RotateVector(Offset);
	SetViewLocation(FocusAim + Turned);
	SetViewRotation((FocusAim - (FocusAim + Turned)).Rotation());
	Invalidate();
}

void FTheatreMocapPreviewViewportClient::SetCameraPrim(const FString& InPrimPath, AUsdStageActor* InStage)
{
	CameraPrim = InPrimPath;
	Stage = InStage;
	if (CameraPrim.IsEmpty())
	{
		ViewFOV = 40.f;
	}
}

void FTheatreMocapPreviewViewportClient::Tick(float DeltaSeconds)
{
	// Locked to a shot camera: follow its transform and lens every frame (it may be animated).
	if (!CameraPrim.IsEmpty())
	{
		if (AUsdStageActor* StageActor = Stage.Get())
		{
			if (USceneComponent* Component = StageActor->GetGeneratedComponent(CameraPrim))
			{
				UCameraComponent* Camera = Cast<UCameraComponent>(Component);
				if (!Camera)
				{
					TArray<USceneComponent*> Children;
					Component->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Children);
					for (USceneComponent* Child : Children)
					{
						if ((Camera = Cast<UCameraComponent>(Child)) != nullptr)
						{
							break;
						}
					}
				}
				if (Camera)
				{
					SetViewLocation(Camera->GetComponentLocation());
					SetViewRotation(Camera->GetComponentRotation());
					ViewFOV = Camera->FieldOfView;
					if (const UCineCameraComponent* Cine = Cast<UCineCameraComponent>(Camera))
					{
						ViewFOV = Cine->GetHorizontalFieldOfView();
					}
				}
			}
		}
	}
	FEditorViewportClient::Tick(DeltaSeconds);
}

void STheatreMocapPreviewViewport::Construct(const FArguments& InArgs)
{
	SEditorViewport::Construct(SEditorViewport::FArguments());
}

TSharedRef<FEditorViewportClient> STheatreMocapPreviewViewport::MakeEditorViewportClient()
{
	Client = MakeShared<FTheatreMocapPreviewViewportClient>(SharedThis(this));
	return Client.ToSharedRef();
}
