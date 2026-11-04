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

#include <atomic>

#include "Blocking/TheatreNavAction.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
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
/** Phases of an authored standing action. A pure hold never enters Turn; a pure turn never enters Hold. */
UENUM()
enum class ETheatreStandingPhase : uint8
{
	None,
	Hold,
	Turn
};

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

	/**
	 * How fast the velocity's DIRECTION follows the path, independent of Acceleration. Mover's own
	 * walking mode ships 8 (GroundMovementUtils.h:57); FComputeVelocityParams defaults it to ZERO
	 * (MovementUtils.h:73), and this driver used to pass that zero through.
	 *
	 * At zero the integrator's turn step is dead (TimeScale = dt * 0) and the ONLY turning authority
	 * is sideways acceleration, so the turning radius is v^2 / Acceleration. Measured 2026-09-24 at
	 * Theatre.Nav.DriverAccelCmS2 400: a 650 cm/s character overshot every corner (r = 10.5m) and then
	 * ORBITED its goal for 11 laps at 1.4-3.0m until the 60s timeout - under the approach ramp
	 * v = sqrt(2*400*d) the turning radius is 2d, always larger than the distance it is trying to
	 * close. The shipped 4000 cm/s2 hid it (r = 0.2d). The trajectory predictor passes the same value.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	float TurningBoost = 8.0f;

	/**
	 * Take start acceleration from the MEASURED gait profile instead of AccelerationCmS2. On by default
	 * since 2026-09-24. Theatre.Nav.DriverAccelCmS2 > 0 still overrides both. Off restores the old
	 * flat AccelerationCmS2 (4000: a 50ms start, which no start animation can match).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement")
	bool bUseMeasuredGaitProfile = true;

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
	 * Yaw rate for an AUTHORED STANDING TURN, which is a different number from TurningRateDegS and
	 * must stay one.
	 *
	 * TurningRateDegS is Mover's 500 deg/s - a 180 degree turn in 0.36s. That is correct for yaw
	 * chasing a velocity vector, where the turn is a correction nobody is meant to read. It is
	 * completely wrong for a turn the director ASKED for and the camera is pointed at: the actor
	 * would finish rotating a second before the animation did, and the mesh would spend the
	 * remainder shuffling its feet on a body that had already stopped turning.
	 *
	 * C++ IS THE AUTHORITY ON DURATION AND THE ABP MATCHES IT, not the other way round. The driver
	 * publishes GetStandingTurnDurationSeconds() and the animation graph scales its play rate to fit.
	 * Deriving the rate from the AnimSequence instead would put the asset on the critical path of a
	 * component that must work with no mesh attached at all, and would give two owners to one number.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav Movement", meta = (ForceUnits = "deg/s", ClampMin = "1.0"))
	float StandingTurnRateDegS = 120.0f;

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
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	float GetEffectiveAccelerationCmS2() const;

	/** Deceleration actually in use: the CVar override if set, else DecelerationCmS2. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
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
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	FVector GetGroundLocation() const { return CurrentGroundLocation; }

	/** Surface normal under the feet. Defaults to world up when there is no ground. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	FVector GetGroundNormal() const { return CurrentGroundNormal; }

	/** False when the last ground query found nothing beneath the agent. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	bool HasGround() const { return bHasGround; }

	/**
	 * Acceleration the driver is ASKING FOR this frame, cm/s^2, as a world vector.
	 *
	 * Direction of travel scaled by the effective acceleration - not a measured value. The animation
	 * layer wants intent here, not outcome: the measured figure is already available as the frame
	 * difference of GetPlanarVelocity, and feeding that back in would describe what the character has
	 * already done rather than what it is about to do.
	 *
	 * Zero while a request is stale or an authored hold is running, which is correct: a character
	 * standing on its mark is not accelerating anywhere.
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	FVector GetInputAcceleration() const;

	/**
	 * Hold a movement intent while something else owns the root (lead ruling 2026-10-14: a mantle / climb whose route goes on from
	 * the top). While set, GetInputAcceleration reports Direction (horizontal, normalised here) * the effective acceleration,
	 * whatever the request state - GASP's stopper notify ("With Movement Input") reads that through Get_PropertiesForAnimation's
	 * Input Acceleration pin and ends the clip at its window start, as a held stick does in GASP. A zero direction clears it.
	 * Game thread only; written between world ticks, like PendingMoveDirection.
	 */
	void SetHeldInputDirection(const FVector& Direction);
	void ClearHeldInputDirection() { HeldInputDirection = FVector::ZeroVector; }
	bool HasHeldInput() const { return !HeldInputDirection.IsZero(); }

	/**
	 * Doc 103 (TURN ON ARRIVAL, Route bake only): face the travel heading PLUS this yaw offset (degrees, + = right) instead of the travel
	 * heading itself - the body starts turning toward its arrival beat's facing while it is still walking in (a strafe). The caller (the
	 * Route bake) grows it each step on the plan's clock (TheatreRouteInStride::ArrivalTurnOffsetDeg) and clears it at the arrival, where
	 * the standing turn takes the rest from the live yaw. Exactly 0 (the default) = UpdateOrientation and the trajectory predictor are
	 * untouched. Game thread only, between world ticks; read by the predictor on the animation worker (an independent scalar).
	 */
	void SetFacingOffsetFromTravelDeg(float InOffsetDeg) { FacingOffsetFromTravelDeg = InOffsetDeg; }
	void ClearFacingOffsetFromTravel() { FacingOffsetFromTravelDeg = 0.0f; }
	float GetFacingOffsetFromTravelDeg() const { return FacingOffsetFromTravelDeg; }

	/** Doc 103: true while a turn on arrival is turning the body off its travel heading. The hook for an ABP that wants GASP's Strafe
	 *  rotation mode during it (E_RotationMode is Blueprint-fed; not switched from C++). */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	bool IsArrivalTurning() const { return FacingOffsetFromTravelDeg != 0.0f; }

	/**
	 * Route bake, route-baker/9 (relayed lead ruling 2026-10-14, "carry the speed"): start the next move AT this horizontal velocity
	 * instead of from rest - the walk after a traversal clip's hand-back carries the clip's exit speed, exactly as the solver models
	 * it. Sets the carried profile state (CurrentPlanarVelocity, the integrator's InitialVelocity next tick), the reported velocity
	 * and the cached ground speed. Z ignored. Game thread only; call between world ticks, after the move is requested.
	 */
	void SeedPlanarVelocity(const FVector& Velocity);

	/**
	 * Route bake, route-baker/9 (relayed lead ruling 2026-10-14, "ease it up now"): for the next Ticks ground resolves, an UPWARD
	 * ground correction is limited to DepthCm / Ticks per tick (downward is already rate-limited), so a root a clip handed back under
	 * the stage ground is eased up onto it instead of popping in one step. Deterministic: counted in driver ticks, not wall time.
	 * Ticks <= 0 or DepthCm <= 0 clears it.
	 */
	void EaseUpOntoGround(double DepthCm, int32 Ticks);
	int32 GetGroundRiseTicksLeft() const { return GroundRiseTicksLeft; }

	/**
	 * The rotation the driver wants to be FACING, world space. Yaw only; pitch and roll are always
	 * zero, for the same reason UpdateOrientation pins them - a box collider rotated in pitch or roll
	 * grows its axis-aligned Z extent, which would move the feet without the actor moving.
	 *
	 * Distinct from velocity, and the distinction is the whole point: during an authored standing turn
	 * the velocity is zero while the intent swings through up to 180 degrees, and during a walked
	 * corner the intent leads the facing by whatever the turn-rate limiter has not caught up on. An
	 * animation layer given only velocity cannot tell a standing turn from standing still.
	 *
	 * A ROTATOR, NOT A DIRECTION VECTOR, because S_CharacterPropertiesForAnimation's OrientationIntent
	 * pin is a rotator. Both write sites below already hold a rotator, so publishing a vector meant
	 * destroying it here and asking Blueprint to rebuild it - a conversion with nothing to gain and a
	 * wrong-node-choice to lose. If a direction is ever wanted, FRotator::Vector() is one call.
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	FRotator GetOrientationIntent() const { return CurrentOrientationIntent; }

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
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	FVector GetPlanarVelocity() const { return CurrentPlanarVelocity; }

	/** The actor's current facing. Root component, never the skeletal mesh — see the predictor. */
	FQuat GetFacingQuat() const;

	/** Angular velocity in degrees/sec as (Roll, Pitch, Yaw), per FRotator::Euler(). */
	FVector GetAngularVelocityDegrees() const { return CurrentAngularVelocityDegrees; }

	// ---- Authored standing actions (hold / turn in place). ------------------------------------

	/**
	 * Begin an authored hold-and-or-turn. Planar motion is suppressed until it completes.
	 *
	 * @param InAction           The authored instruction, straight off the mark.
	 * @param InTravelDirection  The direction the character arrived travelling, used to resolve a
	 *                           RelativeDelta turn. Ignored for the other facing modes.
	 *
	 * THE PATH FOLLOWER NEEDS NO TELLING. UPathFollowingComponent advances on the agent's POSITION
	 * relative to the current segment, so an agent that does not move does not advance, and the hold
	 * costs no cooperation from it. Its BLOCK DETECTION is the exception and is handled - see the
	 * .cpp. An agent that stands still for three seconds is precisely what that feature exists to
	 * abort, and it would abort the move mid-path with a Blocked result that reads as a nav failure.
	 */
	void BeginStandingAction(const FTheatreNavAction& InAction, const FVector& InTravelDirection);

	/** True while a hold or an authored turn is in progress. Motion is suppressed throughout. */
	bool IsPerformingStandingAction() const { return StandingPhase != ETheatreStandingPhase::None; }

	/**
	 * Cap the cruise speed for the approach to an authored mark. Negative clears it.
	 *
	 * A CAP, NOT A COMMAND, and that distinction is what makes it safe. PathFollowing still owns the
	 * direction and its own throttle; this only lowers the ceiling ComputeVelocity integrates
	 * towards, so nothing here can move the agent somewhere the follower did not send it.
	 *
	 * WHY THE CALLER SHAPES THE RAMP AND NOT THIS COMPONENT. PathFollowing brakes for the END of a
	 * path, not for a waypoint in the middle of one, so a via mark arrives at full cruise with
	 * throttle pinned at 1. Only the caller knows which waypoints are authored - this component has
	 * never been told what a mark is, and giving it that knowledge would put the whole authored-action
	 * concept inside a component whose job is to integrate a speed.
	 */
	void SetApproachSpeedLimitCmS(float InLimitCmS) { ApproachSpeedLimitCmS = InLimitCmS; }
	void ClearApproachSpeedLimit() { ApproachSpeedLimitCmS = -1.0f; }

	/**
	 * Where the character will next come to REST, and the ramp it will take to get there.
	 *
	 * The caller (the group drive) already shapes the approach through SetApproachSpeedLimitCmS. This
	 * publishes the same intent as DATA so the trajectory predictor can reproduce the ramp instead of
	 * predicting full cruise into a mark and a stop from nowhere. Without it motion matching sees
	 * "walking, walking, walking, stopped" and plays the stop after the capsule has already halted —
	 * a slide into the mark. Both sides compute the speed with ComputeApproachSpeedCap, so the ramp
	 * shape has one owner.
	 *
	 * Set only when there IS a stop ahead (an authored mark with an action, or the goal). Cleared by
	 * BeginStandingAction; the caller sets the next one when the action ends.
	 */
	void SetApproachStop(const FVector& InStopPoint, float InDecelCmS2, float InArrivalCm, float InFloorCmS)
	{
		ApproachStopPoint = InStopPoint;
		ApproachStopDecelCmS2 = InDecelCmS2;
		ApproachStopArrivalCm = InArrivalCm;
		ApproachStopFloorCmS = InFloorCmS;
		bHasApproachStop = true;
	}
	void ClearApproachStop() { bHasApproachStop = false; }

	bool HasApproachStop() const { return bHasApproachStop; }

	/** True while gliding the last few cm onto the rest point after the follower stopped steering. */
	bool IsSettlingOntoMark() const { return IsWithinSettleRange(); }
	const FVector& GetApproachStopPoint() const { return ApproachStopPoint; }

	/** The approach ceiling at InDistCm (2D) from the current stop: v = sqrt(2 a (s - arrival)), floored. */
	float GetApproachStopSpeedCap(double InDistCm) const
	{
		return ComputeApproachSpeedCap(InDistCm, ApproachStopDecelCmS2, ApproachStopArrivalCm, ApproachStopFloorCmS);
	}

	/** v = sqrt(2 a max(0, s - arrival)), never below InFloorCmS. The one definition of the ramp. */
	static float ComputeApproachSpeedCap(double InDistCm, float InDecelCmS2, float InArrivalCm, float InFloorCmS);

	/** What ComputeCornerSpeedCap found: the binding corner, if any. */
	struct FCornerCap
	{
		/** cm/s. FLT_MAX when no corner ahead binds. */
		float CapCmS = TNumericLimits<float>::Max();
		FVector Corner = FVector::ZeroVector;
		float AngleDeg = 0.0f;
		float DistCm = 0.0f;
		/** The speed the curve allows AT the corner, before the braking allowance. */
		float CornerSpeedCmS = 0.0f;
		/** Radius of the circle through the corner and its two neighbours (cm), when the CURVATURE term was the
		 *  binding one; 0 when the angle policy bound. */
		float RadiusCm = 0.0f;
	};

	/**
	 * THE CORNER SPEED LIMIT - one definition, used by ApplyPlanarMotion AND the trajectory predictor.
	 *
	 * PolylineAhead[0] is the current position; the rest is the path still to walk. For every corner
	 * within reach, the speed allowed NOW is sqrt(vc^2 + 2*Decel*s): vc is what the corner curve allows
	 * for that turn angle (Theatre.Nav.Corner.*), s the distance along the path to it, Decel the gait's
	 * measured stop deceleration. The minimum over corners is the cap. Leaving a corner needs no code:
	 * once it is behind, it is not in the polyline and the gait's start acceleration takes over.
	 *
	 * Why it exists: TurningBoost (the orbit fix) makes the velocity direction follow the path
	 * instantly, so without this a 650 cm/s sprinter turned 55-61 degrees in one 4cm step at full speed
	 * (measured 2026-09-24) - body facing lagged the velocity and motion matching had no clip for it.
	 *
	 * TWO TERMS, the lower wins. The ANGLE policy judges each vertex's turn alone - right for a lone sharp
	 * corner between long legs, blind to a turn split across close vertices (the 2026-09-25 hairpin: four 45deg
	 * vertices 30cm apart, each allowed 500 cm/s, a 180deg turn taken at 450). The CURVATURE term takes the
	 * circle through each vertex and its neighbours, vc = sqrt(LatAccel * R): it sees that hairpin as R ~ 115cm,
	 * and a rounded corner's arc samples (each under the angle threshold) as their true radius.
	 * Any-thread: the predictor runs on the animation worker.
	 */
	static FCornerCap ComputeCornerSpeedCap(TConstArrayView<FVector> PolylineAhead, float InDecelCmS2);

	/** Absolute world yaw the current authored turn is rotating toward. Meaningful only while turning. */
	float GetStandingTargetYawDeg() const { return StandingTargetYawDeg; }

	// ---- Reads for the animation graph. --------------------------------------------------------
	//
	// PUBLISHED AS PLAIN VALUES, WRITTEN ON THE GAME THREAD, READ ON THE ANIMATION WORKER. Marked
	// BlueprintThreadSafe so they are legal inside a thread-safe update - which is mandatory here,
	// not optional: an ABP that reads these from the game thread only would serialise the anim
	// update behind the driver tick for every character in the group.
	//
	// The honesty about what that guarantees: each of these is an independent scalar or bool, so the
	// worst a concurrent read can see is one value from this frame next to one from the last. There
	// is no pointer, no container and no invariant spanning two of them, so there is nothing to tear
	// into an invalid state. Do NOT extend this set with anything that has to agree with anything
	// else in it without giving the pair a snapshot and a seqlock.

	/** Horizontal speed in cm/s. The walk blendspace's only real input. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	float GetGroundSpeedCmS() const { return GroundSpeedCmS; }

	/** Signed yaw rate in deg/s. Positive is a right turn. Drives lean and turn-in-walk blending. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	float GetYawRateDegS() const { return static_cast<float>(CurrentAngularVelocityDegrees.Z); }

	/**
	 * Gait as E_Gait's index: 0 Walk, 1 Run, 2 Sprint. Convert with Byte-to-E_Gait in the Blueprint;
	 * C++ cannot name a Blueprint enum.
	 *
	 * FROM THE CRUISE SPEED, NEVER THE LIVE ONE. Live speed passes through every band on every start
	 * and every approach ramp, so a runner would drop to Walk for its own stop and play a walk-stop
	 * out of a run - the ABP picks its stop out of the gait's database. The cruise speed is what the
	 * character is TRYING to do, and is constant for the whole move. Bands are
	 * Theatre.Nav.Gait.RunFromCmS / SprintFromCmS.
	 *
	 * A single scalar derived from two others that only change between moves, so it stays inside
	 * this block's no-invariant rule.
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	uint8 GetGaitIndex() const;

	/**
	 * -1 (default) = unforced: GetGaitIndex classifies from the commanded cruise as before. 0 Walk /
	 * 1 Run / 2 Sprint = FORCE that gait regardless of cruise.
	 *
	 * WHY THIS EXISTS (doc 51 D20(1) / P4.D20). GetGaitIndex classifies PURELY from
	 * GetMaxSpeedForNavMovement(), and GetGaitStartAccelCmS2/GetGaitStopDecelCmS2 index the measured
	 * profile table by whatever GetGaitIndex returns. TheatreGenAnimSolver can legitimately decide a leg
	 * must run a gait OUTSIDE that gait's own classification band (D20(1): no self-consistent gait
	 * exists, "hit the time, warn" -- or D16(2): an explicit gait was authored outside its own band) --
	 * without this override, a cruise driven at, say, Walk-labelled-but-Run-band speed would
	 * RECLASSIFY as Run here and be driven with RUN's ramps, a different, unpredicted timing than the
	 * solver solved for. The baker sets this per leg to pin the ramps to what the solver assumed.
	 *
	 * GAME-THREAD WRITER, ANY-THREAD READER. GetGaitIndex is called from the locomotion ABP's
	 * thread-safe update (see GetGaitIndex's own comment), so this is std::atomic rather than a
	 * UPROPERTY -- the same reasoning as every other any-thread field in this header's "Reads for the
	 * animation graph" block, and, like those, an independent scalar with no invariant spanning any
	 * other field.
	 */
	void SetForcedGaitIndex(int32 InGaitIndex);
	int32 GetForcedGaitIndex() const;

	/** The measured start acceleration of this character's gait (cm/s^2). Any-thread. See the gait
	 *  profile table in the .cpp for where the numbers come from. */
	float GetGaitStartAccelCmS2() const;

	/** The measured stop deceleration of this character's gait (cm/s^2) - what the approach ramp into a
	 *  stop mark uses unless Theatre.Nav.Group.MarkApproachDecelCmS2 overrides it. Any-thread. */
	float GetGaitStopDecelCmS2() const;

	// ---- STATIC access to the measured gait table, for code with no driver INSTANCE. -----------
	//
	// TheatreGenAnimSolver (Phase D, doc 53) solves a take's timing schedule offline, against marks
	// and a gait profile alone - there is no actor, no proxy, nothing to call GetGaitStartAccelCmS2 ON.
	// The alternative was a second copy of TheatreGaitProfile::GRows in the solver, which is exactly the
	// class of defect this codebase has already paid for once (the F6/M3 postmortems): a measured table
	// re-cut in one file and silently not the other. These statics read the SAME file-scope table the
	// instance methods above already use, so there is exactly one copy, however many callers there are.

	/** One row of the measured table: TheatreGaitProfile::GRows[StyleIndex][GaitIndex]. */
	struct FGaitProfileRow
	{
		/** The speed the gait's LOOP was authored at (cm/s). Not a min or a max - the nominal cruise. */
		double NominalCruiseCmS = 0.0;
		double StartAccelCmS2 = 0.0;
		double StopDecelCmS2 = 0.0;
	};

	/** GaitIndex: 0 Walk, 1 Run, 2 Sprint (as GetGaitIndex returns). StyleIndex: 0 Neutral, 1 Relaxed
	 *  (Theatre.Nav.Gait.Style). Both clamped, so an out-of-range caller gets Walk/Neutral rather than
	 *  reading off the end of the table. */
	static FGaitProfileRow GetMeasuredGaitRow(int32 InGaitIndex, int32 InStyleIndex);

	/** Theatre.Nav.Gait.RunFromCmS / SprintFromCmS resolved exactly as GetGaitIndex resolves them
	 *  (CVar override if positive, else the midpoint of the adjacent measured loop speeds). */
	static void GetGaitBandEdgesCmS(int32 InStyleIndex, double& OutRunFromCmS, double& OutSprintFromCmS);

	/** Doc 104 trial: "walk 800.0, run 1200.0" for each Theatre.GaitTrial.StopDecel*CmS2 that is set (> 0), else empty. Every stop
	 *  deceleration reader (GetGaitStopDecelCmS2, GetMeasuredGaitRow) honours them; a bake that writes refuses while this is non-empty. */
	static FString GetStopDecelTrialSummary();

	/** Theatre.Nav.Gait.Style, clamped to a valid row index. Any-thread. */
	static int32 GetGaitStyleIndex();

	/** True while an authored turn is actually rotating the actor. False during a pure hold. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	bool IsStandingTurn() const { return StandingPhase == ETheatreStandingPhase::Turn; }

	/** True while standing still on an authored hold, with no turn in progress. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	bool IsHolding() const { return StandingPhase == ETheatreStandingPhase::Hold; }

	/** SIGNED total rotation of the current authored turn, in degrees. Positive is a right turn.
	 *
	 *  The ABP picks its bucket from the magnitude (45 / 90 / 135 / 180) and its direction from the
	 *  sign, then scales play rate by GetStandingTurnDurationSeconds() so the animation and the actor
	 *  finish together. The residual between the bucket and the true angle is what the play-rate
	 *  scale absorbs - that is the whole reason this is published as a float and not a bucket. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	float GetStandingTurnAngleDeg() const { return StandingTurnTotalDeg; }

	/** How long the current authored turn will take, in seconds. The ABP's play-rate divisor. */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation", meta = (BlueprintThreadSafe))
	float GetStandingTurnDurationSeconds() const { return StandingTurnDurationSec; }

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
	/** SetHeldInputDirection: unit, horizontal; zero = no held input (GetInputAcceleration as before). */
	FVector HeldInputDirection = FVector::ZeroVector;
	/** Doc 103: SetFacingOffsetFromTravelDeg. 0 = face the travel heading (every run but a turn on arrival). */
	float FacingOffsetFromTravelDeg = 0.0f;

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

	/** Cached horizontal speed, so the animation read is a load and not a square root per call. */
	float GroundSpeedCmS = 0.0f;

	/** EaseUpOntoGround: the per-tick upward correction limit (cm) and how many ground resolves it still applies to. */
	double GroundRiseLimitCmPerTick = 0.0;
	int32 GroundRiseTicksLeft = 0;
	/** EaseUpOntoGround (review fix 2026-10-14): the buried depth still to ease (cm). Upward correction beyond it is applied at once. */
	double GroundRiseEasedLeftCm = 0.0;

	/** Facing the driver is steering toward. Written by UpdateOrientation and by the standing turn,
	 *  which are the only two things in this component with an opinion about facing.
	 *
	 *  SEEDED FROM THE ACTOR IN BeginPlay rather than left at ZeroRotator. A zero rotator is not
	 *  "no opinion" - it is a real facing, +X - so an unseeded value is a lie told to the animation
	 *  layer for every frame before the first move request arrives. */
	FRotator CurrentOrientationIntent = FRotator::ZeroRotator;

	/** Cruise ceiling for an authored-mark approach. Negative means no cap. */
	float ApproachSpeedLimitCmS = -1.0f;

	/** The corner the corner cap last logged, so each corner is reported once, not every frame. */
	FVector LastLoggedCorner = FVector(TNumericLimits<double>::Max());

	/** The next rest point and its ramp. See SetApproachStop. */
	FVector ApproachStopPoint = FVector::ZeroVector;
	float ApproachStopDecelCmS2 = 0.0f;
	float ApproachStopArrivalCm = 0.0f;
	float ApproachStopFloorCmS = 0.0f;
	bool bHasApproachStop = false;

	/** Advance the authored hold/turn. Returns true if it consumed the frame's motion. */
	bool TickStandingAction(float DeltaTime);

	/**
	 * Finish the approach ramp onto the rest point after the follower has stopped steering.
	 * Returns true if it moved the character this frame. Acts only within a few cm of the point.
	 */
	bool TickSettleToStop(float DeltaTime);

	/** Moving, with a rest point set, and close enough to it for TickSettleToStop to act. */
	bool IsWithinSettleRange() const;

	/** Set by TickSettleToStop; suppresses UpdateOrientation for the frame. */
	bool bSettledThisFrame = false;

	/** Restore the path follower's block detection after a hold. Idempotent. */
	void RestoreBlockDetection();

	FTheatreNavAction StandingAction;
	ETheatreStandingPhase StandingPhase = ETheatreStandingPhase::None;

	/** Remaining seconds of the current phase. Hold only; the turn is driven by angle. */
	float StandingHoldRemainingSec = 0.0f;

	/** Absolute world yaw the authored turn is rotating toward. */
	float StandingTargetYawDeg = 0.0f;

	/** SIGNED total of the current turn, and how long it is budgeted. Published to the ABP. */
	float StandingTurnTotalDeg = 0.0f;
	float StandingTurnDurationSec = 0.0f;

	/** True when the hold still owes a turn, i.e. bTurnBeforeHold was false. */
	bool bStandingTurnPending = false;

	/** True once this component switched block detection off, so it is only restored if we took it. */
	bool bSuppressedBlockDetection = false;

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

	/** -1 = unforced. See SetForcedGaitIndex/GetForcedGaitIndex. */
	std::atomic<int32> ForcedGaitIndex{-1};

	int32 GroundHitCount = 0;
	int32 GroundMissCount = 0;

	/** Spike S0-D (Theatre.Nav.GroundProbeDiag): the last component the ground probe hit, so the diagnostic logs on
	 *  change instead of every frame. Diagnostic state only; nothing reads it for movement. */
	TWeakObjectPtr<class UPrimitiveComponent> LastDiagGroundComponent;

	int32 DirectMoveCallCount = 0;
	int32 PathMoveCallCount = 0;
	bool bHasEverBeenDriven = false;
};
