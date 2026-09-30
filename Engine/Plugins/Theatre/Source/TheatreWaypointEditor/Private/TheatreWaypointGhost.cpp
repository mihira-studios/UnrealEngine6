// Copyright Mihira Visual Labs Pvt Ltd

#include "TheatreWaypointGhost.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	/** Authored ghost material, if the project has one. Absent by default - see ResolveGhostMaterial. */
	const TCHAR* GhostMaterialPath = TEXT("/Theatre/Materials/M_WaypointGhost.M_WaypointGhost");

	const FLinearColor GhostColour(0.16f, 0.65f, 0.80f, 0.35f);

	const float GhostCoreBrightness = 0.5f;
	const float GhostRimStrength = 5.0f;
}

ATheatreWaypointGhost::ATheatreWaypointGhost()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>("RootComponent");
}

UMaterialInterface* ATheatreWaypointGhost::ResolveGhostMaterial()
{
	// A proper hologram needs a translucent, unlit material, which has to be an authored asset -
	// there is no engine material with that blend mode fit for arbitrary meshes. Load Theatre's if
	// the project has one and fall back to the engine's flat emissive otherwise, so the ghost works
	// today as a solid silhouette and becomes translucent the moment the asset exists, with no code
	// change. LoadObject is used rather than a ConstructorHelpers finder precisely because the asset
	// is allowed to be missing; a finder would warn on every spawn.
	if (UMaterialInterface* Authored = LoadObject<UMaterialInterface>(nullptr, GhostMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		return Authored;
	}

	return GEngine ? GEngine->EmissiveMeshMaterial : nullptr;
}

bool ATheatreWaypointGhost::BuildFrom(const AActor* SourceActor)
{
	if (!SourceActor)
	{
		return false;
	}

	UMaterialInterface* GhostMaterial = ResolveGhostMaterial();

	TArray<UMeshComponent*> SourceMeshes;
	SourceActor->GetComponents<UMeshComponent>(SourceMeshes);

	const FTransform SourceRoot = SourceActor->GetActorTransform();

	for (const UMeshComponent* Source : SourceMeshes)
	{
		UMeshComponent* Copy = nullptr;

		// Only the two mesh kinds a USD prim actually generates. Anything else (text, sprites,
		// niagara) has no silhouette worth ghosting and is skipped rather than half-copied.
		if (const UStaticMeshComponent* SourceStatic = Cast<UStaticMeshComponent>(Source))
		{
			UStaticMeshComponent* CopyStatic = NewObject<UStaticMeshComponent>(this);
			CopyStatic->SetStaticMesh(SourceStatic->GetStaticMesh());
			Copy = CopyStatic;
		}
		else if (const USkeletalMeshComponent* SourceSkel = Cast<USkeletalMeshComponent>(Source))
		{
			USkeletalMeshComponent* CopySkel = NewObject<USkeletalMeshComponent>(this);
			CopySkel->SetSkeletalMesh(SourceSkel->GetSkeletalMeshAsset());

			// Reference pose, deliberately. Following the live pose would mean ticking an anim
			// instance for a preview, and the ghost answers "where does it land", not "what is it
			// doing when it gets there".
			CopySkel->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			Copy = CopySkel;
		}

		if (!Copy)
		{
			continue;
		}

		Copy->SetupAttachment(RootComponent);
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetCastShadow(false);
		Copy->bHiddenInGame = true;
		Copy->bSelectable = false;

		// Keep each mesh where it sits relative to its own actor, so a multi-part prim ghosts with
		// its parts in the right places rather than all stacked on the root.
		Copy->SetRelativeTransform(Source->GetComponentTransform().GetRelativeTransform(SourceRoot));

		if (GhostMaterial)
		{
			UMaterialInstanceDynamic* Tinted = UMaterialInstanceDynamic::Create(GhostMaterial, Copy);
			if (Tinted)
			{
				// No-ops when the material has no such parameter, which is the fallback's case.
				Tinted->SetVectorParameterValue(TEXT("Color"), GhostColour);
				Tinted->SetVectorParameterValue(TEXT("BaseColor"), GhostColour);
				Tinted->SetScalarParameterValue(TEXT("Opacity"), GhostColour.A);
				Tinted->SetScalarParameterValue(TEXT("CoreBrightness"), GhostCoreBrightness);
				Tinted->SetScalarParameterValue(TEXT("RimStrength"), GhostRimStrength);

				for (int32 Slot = 0; Slot < Copy->GetNumMaterials(); ++Slot)
				{
					Copy->SetMaterial(Slot, Tinted);
				}
			}
		}

		Copy->RegisterComponent();
		GhostComponents.Add(Copy);
	}

	return GhostComponents.Num() > 0;
}

void ATheatreWaypointGhost::SetGhostPose(const FRotator& Rotation, const FVector& Scale)
{
	USceneComponent* Root = GetRootComponent();
	if (!Root)
	{
		return;
	}

	// Location stays RELATIVE so the ghost rides its handle during a drag with no ticking; rotation
	// and scale are ABSOLUTE so they hold the pose set here regardless of what the handle does.
	Root->SetAbsolute(/*bLocation*/ false, /*bRotation*/ true, /*bScale*/ true);
	Root->SetRelativeLocation(FVector::ZeroVector);
	Root->SetWorldRotation(Rotation);
	Root->SetWorldScale3D(Scale);
}
