// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimMarkHandle.h"

#include "Editor.h"
#include "TheatreGenAnimEditorSubsystem.h"

#include "Blocking/TheatreGenAnimEdit.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TheatreGenAnimLog.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	/** Handle radius in UE cm (matches TheatreWaypointHandle - doc 55 S9). The engine sphere is
	 *  50 cm radius at unit scale. */
	constexpr float HandleRadiusCm = 15.f;
	constexpr float EngineSphereRadiusCm = 50.f;
}

ATheatreGenAnimMarkHandle::ATheatreGenAnimMarkHandle()
{
	PrimaryActorTick.bCanEverTick = false;
	bIsEditorOnlyActor = true;

	RootComponent = CreateDefaultSubobject<USceneComponent>("RootComponent");

	// A mesh rather than a visualizer or a bare collision shape: it has to both RENDER and produce a
	// hit proxy in the standalone shell, whose viewport client draws neither visualizers nor
	// component shapes (mirrors TheatreWaypointHandle.cpp).
	Marker = CreateDefaultSubobject<UStaticMeshComponent>("Marker");
	Marker->SetupAttachment(RootComponent);
	// NoCollision: object-type traces (the nav driver's ground probe) ignore channel responses, so
	// QueryOnly + ECR_Ignore still got hit. Selection uses hit proxies, not collision.
	Marker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Marker->SetCastShadow(false);
	Marker->bHiddenInGame = true;
	Marker->SetRelativeScale3D(FVector(HandleRadiusCm / EngineSphereRadiusCm));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded())
	{
		Marker->SetStaticMesh(SphereMesh.Object);
	}
}

void ATheatreGenAnimMarkHandle::InitialiseHandle(UTheatreGenAnimTake* InTake, const FString& InMarkName)
{
	OwningTake = InTake;
	MarkName = InMarkName;
	LastCommittedLocation = GetActorLocation();
}

void ATheatreGenAnimMarkHandle::SyncToMarkLocation(const FVector& MarkLocation)
{
	SetActorLocation(MarkLocation);
	LastCommittedLocation = MarkLocation;
}

void ATheatreGenAnimMarkHandle::CommitLocation()
{
	UTheatreGenAnimTake* Take = OwningTake.Get();
	UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
	if (!Take || !Shot || MarkName.IsEmpty())
	{
		return;
	}

	// Same drag end reported twice (see LastCommittedLocation): nothing new to commit.
	if (LastCommittedLocation.Equals(GetActorLocation(), 0.01))
	{
		UE_LOG(LogTheatreGenAnimEditor, Verbose, TEXT("[%s] Mark %s commit skipped: already committed from here"),
			*Take->GetTakePath(), *MarkName);
		return;
	}

	// F2 integration: skip a commit that would not move the mark. The stock editor can report one
	// drag end twice (PostEditMove(true) AND an OnObjectPropertyChanged broadcast for the actor or
	// its root component), and a click-select without a drag also lands here; each would otherwise be
	// a real set_gen_anim_mark dispatch (Python rewrites the same value, no undo step - but the lead's
	// "exactly one set_gen_anim_mark per release" check would fail). 0.01 cm is far below anything a
	// gizmo drag produces and above the UE<->USD float round-trip noise.
	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		if (Mark.Name == MarkName)
		{
			if (Mark.Location.Equals(GetActorLocation(), 0.01))
			{
				UE_LOG(LogTheatreGenAnimEditor, Verbose, TEXT("[%s] Mark %s commit skipped: handle has not moved"),
					*Take->GetTakePath(), *MarkName);
				return;
			}
			break;
		}
	}

	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] Mark %s dragged to %s"),
		*Take->GetTakePath(), *MarkName, *GetActorLocation().ToCompactString());

	FTheatreGenAnimMarkEdit Edit;
	Edit.LocationUE = GetActorLocation();
	LastCommittedLocation = GetActorLocation();

	// Fire-and-forget: the edit service (TheatreGenAnimEdit.h) owns the undo snapshot, the deferral
	// when a gizmo transaction is still open (F-2/U2), and the RefreshProjection that repositions
	// this handle back onto the projected mark once the write lands.
	UTheatreGenAnimEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimEditorSubsystem>() : nullptr;
	TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, Editor ? Editor->MakeEditDone() : FOnTheatreGenAnimEditDone());
}

#if WITH_EDITOR
void ATheatreGenAnimMarkHandle::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	if (bFinished)
	{
		CommitLocation();
	}
}

bool ATheatreGenAnimMarkHandle::CanDeleteSelectedActor(FText& OutReason) const
{
	OutReason = NSLOCTEXT("TheatreGenAnimEditor", "MarkHandleNoDelete", "Delete GenAnim marks from the take card, not the viewport.");
	return false;
}
#endif
