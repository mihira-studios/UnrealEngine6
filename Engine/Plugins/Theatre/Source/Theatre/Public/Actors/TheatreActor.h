// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AI/Navigation/NavAgentInterface.h"
#include "TheatreActor.generated.h"

class UBoxComponent;
class UTheatreNavDriverComponent;
class UPathFollowingComponent;
class USkeletalMeshComponent;
class USkeletalMesh;

/*
 *Potential input states for the actor representing intent for how the character should move
 */
USTRUCT(BlueprintType)
struct FPlayerInputState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	bool bWantsToSprint = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	bool bWantsToWalk = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	bool bWantsToStrafe = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	bool bWantsToAim = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	bool bWantsToCrouch = false;
};


/*
 *Theatre Actor serves as a simulation dummy to gather data for the actor spawned by the USD stage Actor.
 *This is primarily used in shot design mode to simulate movement and animations and then record data into shot sections
 *
 *INavAgentInterface - Allows this actor to be treated as a Nav Agent by the navigation system.
 *
 *MOVER IS GONE (Stage C5, doc 40, 2026-09-07). The drive chain is now
 *    PathFollowing -> UTheatreNavDriverComponent -> transform
 *with no Mover simulation, no UNavMoverComponent, and no IMoverInputProducerInterface. Probe P1 came
 *back DRIVEN (143 RequestDirectMove calls, request finished Success), which retired the option-C
 *fallback that was the only reason to keep the Mover subobject alive through Phase 1. The foley call
 *sites went with it, deliberately and not ported — the architect confirmed on 2026-09-04 that nothing
 *consumes the foley path on this actor.
 */
UCLASS(Blueprintable, BlueprintType)
class THEATRE_API ATheatreActor : public AActor, public INavAgentInterface
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	ATheatreActor();

protected:

	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

#if WITH_EDITOR
	/** Allow this actor to tick in the viewport */
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
#endif

	//INavAgentInterface
	virtual const FNavAgentProperties& GetNavAgentPropertiesRef() const override;
	virtual FVector GetNavAgentLocation() const override;
	virtual void GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset, FVector& GoalOffset, float& GoalRadius, float& GoalHalfHeight) const override;

	virtual void OnConstruction(const FTransform& Transform) override
	{
		EndPlay(EEndPlayReason::Type::EndPlayInEditor);
	}

public:
	// Called every frame
	virtual void Tick(float DeltaTime) override;

	void SetLinkedPrim(FString InPrimPath) { LinkedPrim = InPrimPath; }

	FString GetLinkedPrim() const { return LinkedPrim; }

	void SetIsCamera(bool InIsCamera) { bIsCamera = InIsCamera; }

	bool IsCamera() const { return bIsCamera; }

	UBoxComponent* GetCollider() const { return Collider; }
	USkeletalMeshComponent* GetSkeletalMesh() const { return SkelComp; }
	UTheatreNavDriverComponent* GetNavDriver() const { return NavDriver; }

	//Call function to make this Actor suitable for simulating a character in the stage. This adds character skeletal mesh and adds support for playing animations
	void MakeCharacter(USkeletalMesh* Mesh);

public:

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Movement")
	FPlayerInputState PlayerInputState;

protected:

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	USkeletalMeshComponent* SkelComp = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	UBoxComponent* Collider;

	// THE actor's INavMovementInterface implementer, and the only one it may have.
	// UTheatrePathFollowingComponent resolves the interface via FindComponentByInterface,
	// first-match-wins by component order, so a second implementer silently steals the binding and
	// the symptom is "the driver was never reached". Replaced UNavMoverComponent in Stage C1.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UTheatreNavDriverComponent> NavDriver;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UPathFollowingComponent> PathFollowingComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	bool bIsCamera = false;

private:
	/* Prim Path to the USD Prim this actor "represents" */
	FString LinkedPrim;
};
