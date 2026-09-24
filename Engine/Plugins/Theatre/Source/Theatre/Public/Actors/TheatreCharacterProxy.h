// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// ATheatreCharacterProxy — the nav-driven simulation dummy, as an APawn.
//
// WHY THIS EXISTS AS A SEPARATE CLASS, AND WHY IT IS A PAWN.
//
// SandboxCharacter_Mover_ABP — the locomotion ABP Theatre consumes — calls TryGetPawnOwner()
// (AnimInstance.h:465), which returns APawn*. It then asks that pawn for
// S_CharacterPropertiesForAnimation through BPI_SandboxCharacter_Pawn. The result of that call
// sets HasMover, and HasMover GATES BOTH BlueprintUpdateAnimation AND
// BlueprintThreadSafeUpdateAnimation.
//
// So on an AActor the ABP does not degrade — it does nothing at all, silently, with a valid mesh
// in its reference pose and no error anywhere. ATheatreActor is `public AActor`, which is why the
// locomotion route was blocked on something that looked like a Blueprint-wrapper problem and was
// actually a base-class problem.
//
// THE ALTERNATIVE WAS TO RE-PARENT ATheatreActor ONTO APawn, which is one line and leaves every
// existing consumer compiling (an APawn is an AActor). The lead ruled for a separate class on
// 2026-09-22 to keep ATheatreActor untouched. The cost of that ruling, recorded here so it is not
// rediscovered: TheatreWaypointTake.cpp:165 calls MakeCharacter on an ATheatreActor, so the
// waypoint-take path keeps spawning a proxy the locomotion ABP cannot drive. Anything that wants
// animation must come through THIS class.
//
// A BLUEPRINT CHILD IS REQUIRED, NOT OPTIONAL. C++ cannot implement a Blueprint interface, and
// BPI_SandboxCharacter_Pawn is one. The BP child implements it, assembles
// S_CharacterPropertiesForAnimation from the getters below, and exposes the predictor. Point
// UTheatreStageSettings::SimulationProxyClass at that BP or the drive spawns this bare C++ class
// and the ABP stays gated off.
//
// THE COMPONENT GRAPH IS DELIBERATELY IDENTICAL TO ATheatreActor's, including the single
// INavMovementInterface implementer rule: UTheatrePathFollowingComponent resolves it via
// FindComponentByInterface, first-match-wins by construction order, so a second implementer
// silently steals the binding and presents as "PathFollowing never reached the driver".
// =====================================================================================

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"

#include "TheatreCharacterProxy.generated.h"

class UBoxComponent;
class UPathFollowingComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTheatreNavDriverComponent;

UCLASS(Blueprintable, BlueprintType, ClassGroup = (Theatre), meta = (DisplayName = "Theatre Character Proxy"))
class THEATRE_API ATheatreCharacterProxy : public APawn
{
	GENERATED_BODY()

public:
	ATheatreCharacterProxy();

	/** Adds the skeletal mesh and anim instance. Same contract as ATheatreActor::MakeCharacter. */
	UFUNCTION(BlueprintCallable, Category = "Theatre")
	void MakeCharacter(USkeletalMesh* Mesh);

	// BlueprintThreadSafe ON BOTH, because the consumer is a thread-safe function.
	//
	// The Blueprint child implements Get_PropertiesForAnimation, which the locomotion ABP may call
	// from BlueprintThreadSafeUpdateAnimation. A Blueprint function marked Thread Safe admits only
	// thread-safe-callable nodes, so an accessor without this meta is a compile error inside it - and
	// the workaround someone would reach for (caching the component in a variable set at BeginPlay)
	// reintroduces an initialisation order that only holds while GAllowActorScriptExecutionInEditor
	// is true. Both of these read a default subobject that exists from construction, so there is
	// nothing to race on.
	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	UTheatreNavDriverComponent* GetNavDriver() const { return NavDriver; }

	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	USkeletalMeshComponent* GetSkeletalMesh() const { return SkelComp; }

	UBoxComponent* GetCollider() const { return Collider; }

	/** Sizes the collider AND re-seats the mesh on its base. Use this, not Collider->SetBoxExtent:
	 *  the collider's origin is its CENTRE, the mesh's is its FEET, so the mesh must sit at
	 *  -HalfHeight. Sizing the box alone leaves the mesh floating by exactly the half-height. */
	void SetAgentExtent(float RadiusCm, float HalfHeightCm);

	void SetLinkedPrim(FString InPrimPath) { LinkedPrim = InPrimPath; }
	FString GetLinkedPrim() const { return LinkedPrim; }

protected:
	virtual void BeginPlay() override;

#if WITH_EDITOR
	/** Tick in a non-PIE editor world. This covers the actor's COMPONENTS too, so bTickInEditor is
	 *  not additionally required — confirmed 2026-09-03 against ExecuteTickHelper. */
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
#endif

	//~ INavAgentInterface. APawn already implements these; all three are overridden because APawn's
	//  versions are derived from BaseEyeHeight and a movement component this proxy does not have.
	virtual const FNavAgentProperties& GetNavAgentPropertiesRef() const override;
	virtual FVector GetNavAgentLocation() const override;
	virtual void GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset,
		FVector& GoalOffset, float& GoalRadius, float& GoalHalfHeight) const override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USkeletalMeshComponent> SkelComp = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UBoxComponent> Collider;

	/** THE proxy's INavMovementInterface implementer, and the only one it may have. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UTheatreNavDriverComponent> NavDriver;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UPathFollowingComponent> PathFollowingComponent;

private:
	/** Puts the mesh origin (its feet) on the collider's base — the same point GetNavAgentLocation
	 *  and UTheatreNavDriverComponent::GetFeetLocation report. */
	void SeatMeshOnFeet();

	/** Prim path of the USD prim this proxy stands in for. */
	FString LinkedPrim;
};
