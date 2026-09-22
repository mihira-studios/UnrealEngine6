// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreNavDriverComponent — Stage C1 of .crew/design/40.
//
// Theatre's own INavMovementInterface implementation. It replaces UNavMoverComponent as
// the thing UTheatrePathFollowingComponent talks to, and it is ground-up: NOT a
// UMoverComponent subclass, no Mover simulation anywhere in the chain.
//
// STATUS. Probe P1 came back DRIVEN on 2026-09-07 — SetPathFollowingAgent bound, 143
// RequestDirectMove calls, OnRequestFinished Success, 487cm travelled. Doc 40 §0's
// load-bearing assumption HOLDS and option C is retired. Ground resolution and the speed
// profile (A1) are in. Still missing: the trajectory predictor (C2) and the 15-field publish
// surface (C3).
//
// SPEED COMES FROM THE ENGINE'S OWN RAMP PLUS MOVER'S OWN INTEGRATOR (lead ruling A1).
// Two halves, and neither is new maths:
//   1. bUseAccelerationForPaths = true puts UPathFollowingComponent on its RequestPathMove
//      branch (PathFollowingComponent.cpp:1131-1149), which hands over a UNIT direction already
//      scaled by SpeedPct as it approaches the path end. The RequestDirectMove branch we used in
//      Phase 1 applies NO such scaling (:1151-1160) — it was the branch that throws the
//      deceleration ramp away.
//   2. That scaled direction becomes the intent handed to UMovementUtils::ComputeVelocity
//      (MovementUtils.cpp:35), the stateless static Mover's own UWalkingMode uses, which
//      integrates accel / friction / decel against a carried velocity.
// Net: PathFollowing decides the RAMP SHAPE against the remaining path, Mover's integrator
// decides the FEEL, and the driver owns neither. Nothing here needed the Mover simulation — the
// Mover never "predicted" speed, it integrated it from a settings asset every step.
//
// MOTION IS SPLIT: PLANAR FROM THE PATH, VERTICAL FROM THE GROUND.
// The path follower hands us a vector whose XY says where to go and whose Z says how far
// our FEET are from the target's height. Consuming that Z as motion is what produced the
// 2026-09-07 run's 63cm climb: the vector is computed feet-relative and then applied to the
// component ORIGIN, which sits AgentHeight/2 above the feet, so the vertical term never
// resolves and the actor ascends at speed * dirZ for the whole run. So: XY drives planar
// motion, Z is discarded with the magnitude, and height comes from an actual downward
// ground query. That query is not a workaround — GroundLocation and GroundNormal are two of
// C3's fifteen publish fields, so the driver has to resolve ground regardless.
//
// THE MAGNITUDE TRAP — read before touching the motion code.
// UPathFollowingComponent::FollowPathSegment computes MoveVelocity as
// (CurrentTarget - CurrentLocation) / DeltaTime, unclamped
// (PathFollowingComponent.cpp:1153), and hands it to RequestDirectMove. The ground clamp
// that used to tame it lived downstream in the Mover simulation A-prime deletes. A naive
// `Location += MoveVelocity * dt` therefore teleports waypoint-to-waypoint in one frame and
// LOOKS LIKE SUCCESS in the travelled-distance verdict — the 2026-09-07 run saw raw
// magnitudes of 32,724 cm/s on a 541cm path. Only the DIRECTION is usable, and only its
// horizontal part. Confirmed by measurement, not inferred.
//
// WHAT THE GROUND QUERY DOES NOT DO. It is a straight-down line trace, so it finds the
// surface beneath the feet and nothing else. There is no horizontal collision: the driver
// does not sweep, and a planar move into a wall will pass through it. The navmesh corridor
// is the collision authority in v1 — the agent is only ever asked to walk where Recast said
// it fits. If that ever stops being true, this is the place that needs a sweep, and the
// symptom will be an agent standing on top of geometry it walked into.
//
// bUpdateNavAgentWithOwnersCollision IS FORCED FALSE in the constructor. Left true (the
// engine default) UpdateNavAgent overwrites AgentRadius/AgentHeight from the owner's
// collision cylinder, silently discarding the CVar-supplied values that must match the
// navmesh the corridor was eroded for. That is the same silent regression that killed the
// APawn host option (doc 40 §1).
// =====================================================================================

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AI/Navigation/NavigationTypes.h"
#include "GameFramework/NavMovementInterface.h"
#include "UObject/WeakInterfacePtr.h"

#include "TheatreNavDriverComponent.generated.h"

class USceneComponent;
class UTheatreTrajectoryPredictor;

/**
 * Ground-up INavMovementInterface implementation for ATheatreActor.
 *
 * Exactly one component on the actor may implement INavMovementInterface:
 * UTheatrePathFollowingComponent::UpdateMovementComponent resolves via
 * AActor::FindComponentByInterface, which returns the FIRST match in component order. A
 * second implementer (e.g. a leftover UNavMoverComponent, constructed earlier) wins the
 * lookup and the path follower binds to the wrong object — which presents as "the driver
 * was never reached", i.e. a false negative on the question this component exists to
 * answer. Do not add a second one.
 */
UCLASS(ClassGroup = (Navigation), meta = (BlueprintSpawnableComponent))
class THEATRE_API UTheatreNavDriverComponent : public UActorComponent, public INavMovementInterface
{
	GENERATED_BODY()

public:

	UTheatreNavDriverComponent();

	//~ UActorComponent
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~ End UActorComponent

	/** Movement capabilities. Written by the drive harness from the CVars the navmesh was built with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	FNavAgentProperties NavAgentProps;

	// ---- Speed profile (lead ruling A1, 2026-09-07). ------------------------------------------
	//
	// These four are the inputs to UMovementUtils::ComputeVelocity, which is the SAME stateless
	// static that Mover's own UWalkingMode drives (WalkingMode.cpp:95-117 copies them out of a
	// UCommonLegacyMovementSettings asset and hands them to
	// UGroundMovementUtils::ComputeControlledGroundMove). Reusing that function rather than writing
	// a profile means the accel/friction feel is identical to GAS's locomotion by construction, so
	// the ABP's gait choosers see the velocities they were authored against.
	//
	// TODO(payload): once External/TheatreProxyAnim lands, source all four from GAS's shipped
	// UCommonLegacyMovementSettings asset instead of these literals. The defaults below are Mover's
	// own (CommonLegacyMovementSettings.h:63/114/110/78) EXCEPT MaxSpeed, which is deliberately the
	// Phase-1 walk-ish 200 rather than Mover's 800 so results stay comparable to the verified run.
	// Do not "correct" MaxSpeed to 800 without re-running the mark test: 800 cm/s is 13.3cm/frame
	// at 60fps, which steps clean over a 5cm acceptance ball.

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement", meta = (ForceUnits = "cm/s"))
	float MaxSpeedCmS = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	float AccelerationCmS2 = 4000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	float DecelerationCmS2 = 4000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	float GroundFriction = 8.0f;

	// ---- Orientation. REQUIRED FOR C2, not a nicety. ------------------------------------------
	//
	// Nothing else in the chain turns the actor. The driver only ever called AddWorldOffset, so
	// before this the proxy translated along the path while its facing stayed at whatever the
	// spawn set. Motion matching reads trajectory FACING against trajectory VELOCITY to choose
	// between forward locomotion, strafes and turns — a character that moves north while facing
	// east is, to the matcher, strafing, and it would select a side-step cycle for an entire walk.
	// The trajectory predictor cannot be correct while facing is a constant.
	//
	// Turning is rate-limited through Mover's own UMovementUtils::ComputeAngularVelocity with
	// Mover's own default rate, for the same reason A1 reuses ComputeVelocity: the GAS turn
	// animations were authored against these numbers.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	bool bOrientRotationToMovement = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement", meta = (ForceUnits = "deg/s"))
	float TurningRateDegS = 500.0f;

	/**
	 * Whether the driver resolves its own height against world geometry each tick.
	 *
	 * Turning this OFF does not make the driver "simpler" — it makes it silently wrong on any
	 * surface that is not perfectly flat, because nothing else in the chain supplies Z. It exists
	 * as a switch so a run can distinguish "the ground query is misbehaving" from "the planar
	 * motion is misbehaving" in one build rather than two.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	bool bResolveGround = true;

	/** The component this driver moves. Defaults to the owner's root on BeginPlay. */
	void SetUpdatedComponent(USceneComponent* InUpdatedComponent);

	//~ INavMovementInterface — path following control
	virtual bool CanStartPathFollowing() const override { return true; }
	virtual bool CanStopPathFollowing() const override { return true; }
	virtual void RequestDirectMove(const FVector& MoveVelocity, bool bForceMaxSpeed) override;
	virtual void RequestPathMove(const FVector& MoveInput) override;
	virtual void StopMovementImmediately() override;
	virtual void ResetMoveState() override;

	//~ INavMovementInterface — properties
	virtual FNavMovementProperties* GetNavMovementProperties() override { return &NavMovementProperties; }
	virtual const FNavMovementProperties& GetNavMovementProperties() const override { return NavMovementProperties; }
	virtual FNavAgentProperties& GetNavAgentPropertiesRef() override { return NavAgentProps; }
	virtual const FNavAgentProperties& GetNavAgentPropertiesRef() const override { return NavAgentProps; }

	//~ INavMovementInterface — agent wiring
	virtual void SetPathFollowingAgent(IPathFollowingAgentInterface* InPathFollowingAgent) override;
	virtual IPathFollowingAgentInterface* GetPathFollowingAgent() override;
	virtual const IPathFollowingAgentInterface* GetPathFollowingAgent() const override;

	//~ INavMovementInterface — spatial queries
	virtual FVector GetLocation() const override;
	virtual FVector GetFeetLocation() const override;
	virtual FBasedPosition GetFeetLocationBased() const override;
	virtual FVector GetForwardVector() const override;
	virtual void GetSimpleCollisionCylinder(float& CollisionRadius, float& CollisionHalfHeight) const override;
	virtual FVector GetSimpleCollisionCylinderExtent() const override;

	//~ INavMovementInterface — object access
	virtual UObject* GetOwnerAsObject() const override { return GetOwner(); }
	virtual TObjectPtr<UObject> GetUpdatedObject() const override;
	virtual void UpdateNavAgent(const UObject& ObjectToUpdateFrom) override;

	//~ INavMovementInterface — movement state
	virtual FVector GetVelocityForNavMovement() const override { return CurrentVelocity; }
	virtual float GetMaxSpeedForNavMovement() const override;

	/**
	 * DERIVED, not chosen: v^2 / 2a, the distance needed to stop from cruise at DecelerationCmS2.
	 *
	 * The interface default returns MaxSpeed AS A DISTANCE (NavMovementInterface.cpp:37-41) unless
	 * bUseFixedBrakingDistanceForPaths is set — at Mover's 800 cm/s that is an 800cm braking
	 * distance, longer than the entire 541cm probe path, so the agent would decelerate from its
	 * first frame. Overridden rather than papered over with SetFixedBrakingDistance so the value
	 * tracks MaxSpeed automatically, including the CVar override.
	 */
	virtual float GetPathFollowingBrakingDistance(float MaxSpeed) const override;

	/** Acceleration actually in use: the CVar override if set, else AccelerationCmS2. */
	float GetEffectiveAccelerationCmS2() const;

	/** Deceleration actually in use: the CVar override if set, else DecelerationCmS2. */
	float GetEffectiveDecelerationCmS2() const;

	// Phase 1 has no movement-mode state machine. These are honest constants, not stubs to
	// be "filled in later": the proxy walks on the navmesh and does nothing else in v1.
	// Traversal (ADR 27 / brief 37 D3) is v1.5 and will introduce real state. IsFalling in
	// particular stays false BY DESIGN — the ground query snaps rather than falls, so there is
	// no airborne state to report and claiming one would lie to the animation layer.
	virtual bool IsCrouching() const override { return false; }
	virtual bool IsFalling() const override { return false; }
	virtual bool IsMovingOnGround() const override { return true; }
	virtual bool IsSwimming() const override { return false; }
	virtual bool IsFlying() const override { return false; }

	// ---- Ground state. Pre-paid Stage C3 publish fields (S_CharacterPropertiesForAnimation). ----

	/** World-space point the feet are resting on. Only meaningful while HasGround() is true. */
	FVector GetGroundLocation() const { return CurrentGroundLocation; }

	/** Surface normal under the feet. Defaults to world up when there is no ground. */
	FVector GetGroundNormal() const { return CurrentGroundNormal; }

	/** False when the last ground query found nothing beneath the agent. */
	bool HasGround() const { return bHasGround; }

	/** Ground query tallies. A high miss count means the world has no collision to stand on. */
	/** Actors and components the ground trace must not treat as ground.
	 *
	 *  A CHARACTER IS NOT GROUND, and the ground query had no way of knowing that. Measured on bb3
	 *  sq02 2026-09-21: three proxies spawned on their own characters' marks, the settle pass traced
	 *  down from feet + 2*AgentHeight, hit the top of each Manny's head at Z=180.05 — the mesh is
	 *  180.54cm tall standing on a road at Z=-0.50 — and reported a +180.6cm "correction". All three
	 *  began the run standing on the characters they were supposed to be standing IN.
	 *
	 *  The same hole let one proxy climb another: at the convergence corner characters 1 and 2 closed
	 *  to 26cm, inside the 34cm collider half-extent, and character 2's trace found character 1's
	 *  collider top at Z=179.5 and stepped onto it. It then walked the remaining 12m at head height,
	 *  because from 179.5 the downward probe (AgentHeight = 180cm) no longer reaches a road at -0.5
	 *  and the driver correctly holds Z when it misses.
	 *
	 *  AddIgnoredActor(GetOwner()) covered only the agent itself. This is the same rule the nav bake
	 *  already applies via FGatherParams::bIncludeCharacters, carried to the PHYSICS probe, which is
	 *  a separate code path that never got it. Populated by the caller, because the caller is what
	 *  knows which components are characters — the driver has no USD access and should not grow any. */
	TArray<TWeakObjectPtr<AActor>> GroundIgnoredActors;

	/** Components excluded from the ground trace. USD prims become components on the shared
	 *  AUsdStageActor, so a character cannot be excluded by actor — ignoring the stage actor would
	 *  ignore the road as well. */
	TArray<TWeakObjectPtr<class UPrimitiveComponent>> GroundIgnoredComponents;

	int32 GetGroundHitCount() const { return GroundHitCount; }
	int32 GetGroundMissCount() const { return GroundMissCount; }

	// ---- Reads for UTheatreTrajectoryPredictor (Stage C2). ------------------------------------

	/**
	 * Horizontal velocity only, i.e. the speed profile's state.
	 *
	 * Distinct from GetVelocityForNavMovement(), which reports total MEASURED displacement and so
	 * includes vertical ground correction. The predictor must seed its integration with the planar
	 * value or a ground snap becomes predicted forward motion.
	 */
	FVector GetPlanarVelocity() const { return CurrentPlanarVelocity; }

	/** The actor's current facing. Root component, never the skeletal mesh — see the predictor. */
	FQuat GetFacingQuat() const;

	/** Angular velocity in degrees/sec as (Roll, Pitch, Yaw), per FRotator::Euler(). */
	FVector GetAngularVelocityDegrees() const { return CurrentAngularVelocityDegrees; }

	/**
	 * The trajectory predictor for this agent, created on first request.
	 *
	 * Returned as the concrete type deliberately: the ABP's consuming pin is a
	 * TScriptInterface<IPoseSearchTrajectoryPredictorInterface>, which binds from a UObject* with
	 * no cast node, so exposing the interface type here would pull the PoseSearch module into
	 * every consumer of this header for no gain.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Animation")
	UTheatreTrajectoryPredictor* GetTrajectoryPredictor();

	/** True once the path follower has called either Request* on us. THE P1 ANSWER. */
	bool HasEverBeenDriven() const { return bHasEverBeenDriven; }

	/** Counts of Request* calls received, for the drive harness's end-of-run verdict. */
	int32 GetDirectMoveCallCount() const { return DirectMoveCallCount; }
	int32 GetPathMoveCallCount() const { return PathMoveCallCount; }

protected:

	/** Runtime movement state. Reset from NavAgentProps by ResetMoveState. */
	UPROPERTY()
	FMovementProperties MovementState;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	FNavMovementProperties NavMovementProperties;

	UPROPERTY()
	TWeakObjectPtr<USceneComponent> UpdatedComponent;

	/** Set by UPathFollowingComponent::UpdateMovementComponent via SetPathFollowingAgent. */
	TWeakInterfacePtr<IPathFollowingAgentInterface> PathFollowingAgent;

private:

	/** Horizontal motion along PendingMoveDirection's XY. TODO(A1) lives here. */
	void ApplyPlanarMotion(float DeltaTime);

	/** Downward ground query, then vertical correction. Supplies ALL of the driver's Z. */
	void ResolveGround(float DeltaTime);

	/** Rate-limited yaw toward the direction of travel. Supplies ALL of the driver's rotation. */
	void UpdateOrientation(float DeltaTime);

	/** Unit vector only — the requested magnitude is discarded on arrival. See the header note. */
	FVector PendingMoveDirection = FVector::ZeroVector;

	/** [0,1] throttle from RequestPathMove's input length. 1 for RequestDirectMove. */
	float PendingThrottle = 0.0f;

	/** GFrameCounter of the last Request* call. Motion decays to zero when it goes stale. */
	uint64 LastRequestFrame = 0;

	/** Total measured displacement velocity, reported to the nav system. Includes ground correction. */
	FVector CurrentVelocity = FVector::ZeroVector;

	/**
	 * Horizontal velocity carried between frames. THIS is the profile's state: it is fed back to
	 * UMovementUtils::ComputeVelocity as InitialVelocity, which is what turns a per-frame direction
	 * into an accelerate / cruise / decelerate ramp instead of an instant speed change.
	 */
	FVector CurrentPlanarVelocity = FVector::ZeroVector;

	/** (Roll, Pitch, Yaw) deg/s, published for the predictor. Yaw-only in practice. */
	FVector CurrentAngularVelocityDegrees = FVector::ZeroVector;

	UPROPERTY()
	TObjectPtr<UTheatreTrajectoryPredictor> TrajectoryPredictor;

	FVector CurrentGroundLocation = FVector::ZeroVector;
	FVector CurrentGroundNormal = FVector::UpVector;
	bool bHasGround = false;

	/**
	 * The first ground query after BeginPlay probes a much taller window than the steady-state
	 * one, so a caller that placed the actor badly is rescued in one frame instead of drifting
	 * toward the surface for the whole run. Earned by measurement: the 2026-09-07 harness spawned
	 * the actor with its ORIGIN at feet height, burying the feet AgentHeight/2 below the navmesh,
	 * and a step-height-sized probe window starts BELOW the surface in that state and misses it
	 * entirely. Both the harness spawn and this were fixed; belt and braces, because the next
	 * caller to get it wrong will not be the harness.
	 */
	bool bNeedsInitialGroundSettle = true;

	int32 GroundHitCount = 0;
	int32 GroundMissCount = 0;

	int32 DirectMoveCallCount = 0;
	int32 PathMoveCallCount = 0;
	bool bHasEverBeenDriven = false;
};
