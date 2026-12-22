// Copyright 2026 Mihira Visual Labs

#include "Animation/TheatreTrajectoryPredictor.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/TrajectoryTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MoveLibrary/MovementUtils.h"
#include "Navigation/PathFollowingComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTrajectory, Log, All);

namespace TheatreTrajectoryPredictorPrivate
{
	/**
	 * Root frame -> MESH frame, the frame motion matching actually reasons in.
	 *
	 * Everything this predictor integrates lives in ROOT space (the collider: centre origin, +X
	 * facing). Pose search does not: its database is authored in the mesh's frame, and the engine
	 * predictors say so on the way out — facing is the mesh component's WORLD rotation, relative
	 * rig yaw included (PoseSearchTrajectoryLibrary.cpp:113-120, MoverPoseSearchTrajectoryPredictor.cpp:142),
	 * and position is the mesh component's location (the same files, one line above each).
	 *
	 * Omitting the -90 rig yaw put every character 90 degrees off its travel direction, walking
	 * correctly along the path while facing sideways — motion matching rotating the body so the
	 * root bone lines up with a trajectory that was a quarter-turn wrong. Omitting the Z offset
	 * puts our prediction AgentHeight/2 above the pose history, which is recorded off the mesh.
	 *
	 * Applied ONCE, at the output, to every sample this class writes. Never inside the integration.
	 * No mesh (a bare nav-measurement proxy) means identity: there is no rig to align to.
	 */
	static void GetMeshFrameOffset(const UTheatreNavDriverComponent& InDriver, double& OutZ, FQuat& OutRigRotation)
	{
		OutZ = 0.0;
		OutRigRotation = FQuat::Identity;

		// P2 (doc 77): the SIM mesh, named explicitly. The dual-mesh proxy carries a second skeletal mesh (the visible
		// retargeted Manny) at IDENTITY relative to the sim mesh, so its relative rotation is 0, not -90: if the
		// first-found lookup ever returned it, every forecast would be a quarter-turn off with no error anywhere.
		// FindComponentByClass walks OwnedComponents (a TSet) - insertion order in practice, not a contract.
		// Non-proxy owners (ATheatreActor) keep the old first-found lookup; they carry a single mesh.
		const AActor* Owner = InDriver.GetOwner();
		const ATheatreCharacterProxy* Proxy = Cast<ATheatreCharacterProxy>(Owner);
		const USkeletalMeshComponent* Mesh = Proxy ? Proxy->GetSimMesh()
			: (Owner ? Owner->FindComponentByClass<USkeletalMeshComponent>() : nullptr);
		if (!Mesh)
		{
			return;
		}

		OutZ = Mesh->GetComponentLocation().Z - InDriver.GetLocation().Z;
		OutRigRotation = Mesh->GetRelativeRotation().Quaternion();
	}

	/**
	 * The remaining polyline the agent still has to walk, in ROOT space.
	 *
	 * Root space, not path space, and this matters. Path points sit on the navmesh at FEET
	 * height; the trajectory's current sample comes from GetCurrentState, which reports the
	 * component ORIGIN. Mixing the two puts a vertical step of AgentHeight/2 between the current
	 * sample and the first prediction, which reads to motion matching as a character about to
	 * drop through the floor. Everything here is lifted by the same measured root-to-feet offset.
	 *
	 * This is the third time this exact confusion has cost something on this work (the 63cm
	 * climb, then the centre-vs-feet mark metric). Keep the frames explicit.
	 */
	static bool BuildRemainingPolyline(const UTheatreNavDriverComponent& InDriver, TArray<FVector>& OutPoints)
	{
		const AActor* Owner = InDriver.GetOwner();
		if (!Owner)
		{
			return false;
		}

		const UPathFollowingComponent* PathFollow = Owner->FindComponentByClass<UPathFollowingComponent>();
		if (!PathFollow)
		{
			return false;
		}

		// COPY THE SHARED POINTER FIRST, THEN TEST THE COPY. HasValidPath() followed by GetPath() is a
		// check-then-use across two reads of a member the game thread resets when a move ends or
		// restarts; this runs on an animation worker, and the old order could dereference a null
		// Path. The mesh-after-driver prerequisite (ATheatreCharacterProxy::PostInitializeComponents)
		// sequences PathFollowing's own tick, so this is the belt to that brace - a caller that
		// resets the path from elsewhere must not be able to crash the anim thread.
		const FNavPathSharedPtr Path = PathFollow->GetPath();
		if (!Path.IsValid() || !Path->IsValid())
		{
			return false;
		}

		const TArray<FNavPathPoint>& PathPoints = Path->GetPathPoints();
		if (PathPoints.Num() < 2)
		{
			return false;
		}

		const FVector RootLocation = InDriver.GetLocation();
		const FVector FeetLocation = InDriver.GetFeetLocation();
		if (!FNavigationSystem::IsValidLocation(RootLocation) || !FNavigationSystem::IsValidLocation(FeetLocation))
		{
			return false;
		}
		const double RootLiftZ = RootLocation.Z - FeetLocation.Z;

		// Start from where the agent actually is, then take every path vertex still ahead of it.
		// GetNextPathIndex() is the vertex it is currently walking TOWARD, so that is the first one
		// still in front (PathFollowingComponent.h:360).
		OutPoints.Reset();
		OutPoints.Add(RootLocation);

		const int32 FirstAheadIndex = static_cast<int32>(PathFollow->GetNextPathIndex());
		for (int32 Index = FirstAheadIndex; Index < PathPoints.Num(); ++Index)
		{
			FVector Point = PathPoints[Index].Location;
			Point.Z += RootLiftZ;
			OutPoints.Add(Point);
		}

		return OutPoints.Num() >= 2;
	}

	/**
	 * doc 90 §2.2 item 4: the arc a jump owner published on the proxy, if one owns the root right now. False on any other owner
	 * (ATheatreActor) and whenever no jump is active - then every caller below behaves exactly as before.
	 */
	static bool GetActiveJumpForecast(const UTheatreNavDriverComponent& InDriver, FTheatreJumpArcForecast& OutForecast)
	{
		const ATheatreCharacterProxy* Proxy = Cast<ATheatreCharacterProxy>(InDriver.GetOwner());
		return Proxy && Proxy->GetJumpArcForecast(OutForecast);
	}
}

void UTheatreTrajectoryPredictor::Setup(UTheatreNavDriverComponent* InDriver)
{
	Driver = InDriver;
}

void UTheatreTrajectoryPredictor::GetGravity(FVector& OutGravityAccel)
{
	// See bReportGravity's note: the proxy snaps to ground and never falls, so a non-zero
	// gravity here would arc predictions into terrain the character will be standing on.
	if (!bReportGravity)
	{
		OutGravityAccel = FVector::ZeroVector;
		return;
	}

	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	const AActor* Owner = NavDriver ? NavDriver->GetOwner() : nullptr;
	const UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	OutGravityAccel = World ? FVector(0.0, 0.0, World->GetGravityZ()) : FVector::ZeroVector;
}

void UTheatreTrajectoryPredictor::GetCurrentState(FVector& OutPosition, FQuat& OutFacing, FVector& OutVelocity)
{
	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	if (!NavDriver)
	{
		// Defaulted rather than left uninitialised, and logged rather than silent: an unbound
		// predictor produces a trajectory pinned to the world origin, which motion matching will
		// happily consume and turn into a character sprinting away from (0,0,0).
		UE_LOG(LogTheatreTrajectory, Warning,
			TEXT("[Trajectory] GetCurrentState with no driver bound. Did the ABP call Setup? "
				 "Returning defaults; the trajectory will be anchored at the world origin."));
		OutPosition = FVector::ZeroVector;
		OutVelocity = FVector::ZeroVector;
		OutFacing = FQuat::Identity;
		return;
	}

	// MESH frame, not root — see GetMeshFrameOffset.
	//
	// This used to deliberately report the root's facing, on the reasoning that the mesh's -90 yaw
	// "has nothing to do with which way the character is travelling". True, and irrelevant: the
	// consumer is pose search, which compares facings in the mesh's frame. Doc 40's DR-4 VOID
	// (GVarPoseSearchTrajectoryFacingFromMesh is Cast<ACharacter>-gated) was right that facing is
	// Theatre's to define; it was wrong about which frame to define it in. Measured 2026-09-23:
	// every character walked its path facing 90 degrees sideways.
	double MeshZ = 0.0;
	FQuat RigRotation = FQuat::Identity;
	TheatreTrajectoryPredictorPrivate::GetMeshFrameOffset(*NavDriver, MeshZ, RigRotation);

	OutPosition = NavDriver->GetLocation() + FVector(0.0, 0.0, MeshZ);
	OutFacing = NavDriver->GetFacingQuat() * RigRotation;
	OutVelocity = NavDriver->GetVelocityForNavMovement();

	// doc 90: while a jump owns the root the driver's tick is off, so its measured velocity is the last WALK step's - stale, and flat.
	// Report the arc's own instantaneous velocity (dP/dt at the current pose) instead. No jump: the line above, unchanged.
	FTheatreJumpArcForecast Jump;
	if (TheatreTrajectoryPredictorPrivate::GetActiveJumpForecast(*NavDriver, Jump))
	{
		OutVelocity = Jump.ForecastVelocityAt(Jump.ElapsedSeconds);
	}
}

void UTheatreTrajectoryPredictor::GetVelocity(FVector& OutVelocity)
{
	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	OutVelocity = NavDriver ? NavDriver->GetVelocityForNavMovement() : FVector::ZeroVector;

	// doc 90: the arc's velocity while a jump owns the root (see GetCurrentState). No jump: unchanged.
	FTheatreJumpArcForecast Jump;
	if (NavDriver && TheatreTrajectoryPredictorPrivate::GetActiveJumpForecast(*NavDriver, Jump))
	{
		OutVelocity = Jump.ForecastVelocityAt(Jump.ElapsedSeconds);
	}
}

void UTheatreTrajectoryPredictor::GetAngularVelocity(FVector& OutAngularVelocityDegrees)
{
	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	OutAngularVelocityDegrees = NavDriver ? NavDriver->GetAngularVelocityDegrees() : FVector::ZeroVector;
}

void UTheatreTrajectoryPredictor::Predict(FTransformTrajectory& InOutTrajectory,
	int32 NumPredictionSamples, float SecondsPerPredictionSample, int32 NumHistorySamples)
{
	// THE SAMPLE-RANGE CONTRACT. Copied from UMoverTrajectoryPredictor::Predict
	// (MoverPoseSearchTrajectoryPredictor.cpp:40-43), including the decision to WARN AND DO
	// NOTHING rather than resize. The caller owns this array; writing outside the prediction
	// window would stamp on history samples the pose-history collector is still using, and
	// resizing it would desynchronise the caller's own indexing.
	const int32 ExpectedNum = NumHistorySamples + 1 + NumPredictionSamples;
	if (InOutTrajectory.Samples.Num() != ExpectedNum)
	{
		UE_LOG(LogTheatreTrajectory, Warning,
			TEXT("[Trajectory] Sample array is %d entries, expected %d (%d history + 1 current + %d "
				 "predicted). Leaving the trajectory untouched."),
			InOutTrajectory.Samples.Num(), ExpectedNum, NumHistorySamples, NumPredictionSamples);
		return;
	}

	if (NumPredictionSamples <= 0 || SecondsPerPredictionSample <= 0.0f)
	{
		return;
	}

	// Root -> mesh frame, applied to every sample written below. See GetMeshFrameOffset.
	double MeshZ = 0.0;
	FQuat RigRotation = FQuat::Identity;
	if (Driver.IsValid())
	{
		TheatreTrajectoryPredictorPrivate::GetMeshFrameOffset(*Driver, MeshZ, RigRotation);
	}
	const FVector MeshLift(0.0, 0.0, MeshZ);

	// A JUMP OWNS THE ROOT: FORECAST THE ARC (doc 90 §2.2 item 4).
	//
	// Without this branch the forecast below reads the nav polyline - "walking flat along the old path" - for the whole flight, and
	// motion matching's start / fall-loop choice is made against a trajectory the body is not on (the jump databases' schema carries a
	// trajectory channel). The arc is closed form (TheatreJumpArc.h), so the future samples are exact, not integrated: P(elapsed + i*dt)
	// up to the landing, then flat ground along the jump's direction at the exit speed (the walk-on), then standing. Facing is the
	// body's own (a jump does not turn the root). Feet -> root -> mesh frame exactly like every other branch. Checked FIRST: a jump
	// is never a standing action, and the owner clears the forecast at touchdown, so with no jump active this is one failed lookup.
	{
		FTheatreJumpArcForecast Jump;
		if (Driver.IsValid() && TheatreTrajectoryPredictorPrivate::GetActiveJumpForecast(*Driver, Jump))
		{
			const FVector RootLift(0.0, 0.0, Driver->GetLocation().Z - Driver->GetFeetLocation().Z);
			const FQuat Facing = Driver->GetFacingQuat();
			const float BaseTime = InOutTrajectory.Samples[NumHistorySamples].TimeInSeconds;
			for (int32 Index = 0; Index < NumPredictionSamples; ++Index)
			{
				const float Ahead = SecondsPerPredictionSample * static_cast<float>(Index + 1);
				FTransformTrajectorySample& Sample = InOutTrajectory.Samples[NumHistorySamples + 1 + Index];
				Sample.Position = Jump.ForecastFeetAt(Jump.ElapsedSeconds + static_cast<double>(Ahead)) + RootLift + MeshLift;
				Sample.Facing = Facing * RigRotation;
				Sample.TimeInSeconds = BaseTime + Ahead;
			}
			return;
		}
	}

	// AN AUTHORED HOLD OR TURN: STAND HERE, AND TURN IF TURNING.
	//
	// The path is still valid through a hold (the character resumes it), so without this branch
	// IntegrateAlongPath forecast a walk the character was not going to take, and motion matching
	// played a walk cycle on the spot for the whole hold. Measured 2026-09-23 on agent [0]'s 2s start
	// hold. What happens after the hold is not forecast - the hold's remaining time is usually longer
	// than the horizon, and a stationary forecast reads correctly as "standing" either way.
	//
	// A turn is forecast as the driver will perform it: constant rate toward the authored yaw.
	// Handing motion matching the actual rotation is what lets it pick a turn-in-place.
	if (Driver.IsValid() && Driver->IsPerformingStandingAction())
	{
		const FVector HoldPosition = Driver->GetLocation();
		const FQuat StartFacing = Driver->GetFacingQuat();
		const bool bTurning = Driver->IsStandingTurn();
		const float StartYawDeg = static_cast<float>(StartFacing.Rotator().Yaw);
		const float RemainingDeg = bTurning
			? FMath::FindDeltaAngleDegrees(StartYawDeg, Driver->GetStandingTargetYawDeg())
			: 0.0f;
		const float RateDegS = FMath::Max(1.0f, Driver->StandingTurnRateDegS);
		const float BaseTime = InOutTrajectory.Samples[NumHistorySamples].TimeInSeconds;

		for (int32 Index = 0; Index < NumPredictionSamples; ++Index)
		{
			const float Ahead = SecondsPerPredictionSample * static_cast<float>(Index + 1);
			const float TurnedDeg = FMath::Sign(RemainingDeg) * FMath::Min(FMath::Abs(RemainingDeg), RateDegS * Ahead);
			const FQuat Facing = FRotator(0.0f, StartYawDeg + TurnedDeg, 0.0f).Quaternion();

			FTransformTrajectorySample& Sample = InOutTrajectory.Samples[NumHistorySamples + 1 + Index];
			Sample.Position = HoldPosition + MeshLift;
			Sample.Facing = Facing * RigRotation;
			Sample.TimeInSeconds = BaseTime + Ahead;
		}
		return;
	}

	TArray<FTransformTrajectorySample> Predicted;
	if (!IntegrateAlongPath(NumPredictionSamples, SecondsPerPredictionSample, Predicted))
	{
		// NO PATH, SO NO PREDICTION — and we hold the character still rather than guessing.
		//
		// Extrapolating the current velocity would be the tempting fallback and it is wrong: with
		// no path there is no reason to believe the character keeps going, and a confident straight
		// prediction makes motion matching select a stride the character is not about to take. A
		// stationary prediction correctly reads as "about to be standing here".
		const FVector HoldPosition = Driver.IsValid() ? Driver->GetLocation() : FVector::ZeroVector;
		const FQuat HoldFacing = Driver.IsValid() ? Driver->GetFacingQuat() : FQuat::Identity;
		const float BaseTime = InOutTrajectory.Samples[NumHistorySamples].TimeInSeconds;

		for (int32 Index = 0; Index < NumPredictionSamples; ++Index)
		{
			FTransformTrajectorySample& Sample = InOutTrajectory.Samples[NumHistorySamples + 1 + Index];
			Sample.Position = HoldPosition + MeshLift;
			Sample.Facing = HoldFacing * RigRotation;
			Sample.TimeInSeconds = BaseTime + SecondsPerPredictionSample * static_cast<float>(Index + 1);
		}
		return;
	}

	// Times accumulate from the CURRENT sample's time, not from zero. The engine's comment on the
	// equivalent line is the reason: "t == 0 is the last frame, so we need to account for the
	// starting mover state being offset" (MoverPoseSearchTrajectoryPredictor.cpp:51).
	const float BaseTime = InOutTrajectory.Samples[NumHistorySamples].TimeInSeconds;

	for (int32 Index = 0; Index < NumPredictionSamples; ++Index)
	{
		FTransformTrajectorySample& Sample = InOutTrajectory.Samples[NumHistorySamples + 1 + Index];
		Sample.Position = Predicted[Index].Position + MeshLift;
		Sample.Facing = Predicted[Index].Facing * RigRotation;
		Sample.TimeInSeconds = BaseTime + SecondsPerPredictionSample * static_cast<float>(Index + 1);
	}
}

bool UTheatreTrajectoryPredictor::IntegrateAlongPath(int32 NumPredictionSamples, float SecondsPerPredictionSample,
	TArray<FTransformTrajectorySample>& OutSamples) const
{
	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	if (!NavDriver)
	{
		return false;
	}

	TArray<FVector> Polyline;
	if (!TheatreTrajectoryPredictorPrivate::BuildRemainingPolyline(*NavDriver, Polyline))
	{
		return false;
	}

	const double SubStepSeconds = IntegrationFrameRate.AsInterval();
	if (SubStepSeconds <= 0.0)
	{
		return false;
	}

	const float MaxSpeed = NavDriver->GetMaxSpeedForNavMovement();
	const float BrakingDistance = NavDriver->GetPathFollowingBrakingDistance(MaxSpeed);
	const FVector PathEnd = Polyline.Last();

	FVector SimPosition = Polyline[0];
	FVector SimVelocity = NavDriver->GetPlanarVelocity();
	FQuat SimFacing = NavDriver->GetFacingQuat();
	int32 TargetIndex = 1;

	// The next point the character comes to rest at, if the drive has published one. The forecast
	// stops THERE, not at the path end: a via mark with a hold is a stop in the middle of the path.
	const bool bHasStop = NavDriver->HasApproachStop();
	const FVector StopPoint = bHasStop ? NavDriver->GetApproachStopPoint() : FVector::ZeroVector;
	// One sub-step of travel at walking pace. The ramp brings speed to ~0 at the point, so without a
	// tolerance the forecast creeps toward it for the whole horizon instead of arriving.
	const double StopReachedCm = 2.0;
	bool bReachedStop = false;

	OutSamples.Reset(NumPredictionSamples);

	double ElapsedSeconds = 0.0;
	double NextSampleAt = SecondsPerPredictionSample;

	// Hard iteration cap. The horizon is bounded (NumPredictionSamples * interval, ~1.6s at the
	// ABP's defaults) so the loop terminates on time regardless, but Predict runs every frame on
	// the animation path and a runaway here would be a frame-rate cliff rather than a visible bug.
	const int32 MaxSubSteps = FMath::CeilToInt((NumPredictionSamples * SecondsPerPredictionSample) / SubStepSeconds) + 2;

	for (int32 Step = 0; Step < MaxSubSteps && OutSamples.Num() < NumPredictionSamples && !bReachedStop; ++Step)
	{
		// Advance the target vertex once we are effectively on top of it. Tolerance is one
		// sub-step of travel, so a fast agent cannot orbit a vertex it has functionally reached.
		const double ArriveTolerance = FMath::Max(1.0, SimVelocity.Size() * SubStepSeconds);
		while (TargetIndex < Polyline.Num() - 1
			&& FVector::Dist2D(SimPosition, Polyline[TargetIndex]) <= ArriveTolerance)
		{
			++TargetIndex;
		}

		const FVector ToTarget = Polyline[TargetIndex] - SimPosition;
		const FVector PlanarDirection = FVector(ToTarget.X, ToTarget.Y, 0.0).GetSafeNormal();

		// MIRRORS PathFollowingComponent.cpp:1136-1146 EXACTLY, approximation included: the engine
		// takes the STRAIGHT-LINE distance to the path end, not the distance along the remaining
		// polyline. On a curved path that under-reads the remaining distance and starts the
		// deceleration early. Reproducing the same bias is the point — the prediction has to match
		// what the agent will actually do, and the agent will do this.
		const double DistToEnd = FVector::Dist(SimPosition, PathEnd);
		const float Throttle = BrakingDistance > UE_SMALL_NUMBER
			? static_cast<float>(FMath::Clamp(DistToEnd / BrakingDistance, 0.0, 1.0))
			: 1.0f;

		// Same integrator, same numbers as the live motion. See the header: a predictor with its
		// own speed model is a lie with extra steps.
		FComputeVelocityParams VelocityParams;
		VelocityParams.DeltaSeconds = static_cast<float>(SubStepSeconds);
		VelocityParams.InitialVelocity = SimVelocity;
		VelocityParams.MoveDirectionIntent = PlanarDirection * Throttle;
		VelocityParams.MoveInput = VelocityParams.MoveDirectionIntent;
		VelocityParams.MoveInputType = EMoveInputType::DirectionalIntent;
		// THE APPROACH RAMP, forecast exactly as the group drive will apply it (same function, same
		// numbers). Without it the forecast is full cruise into a mark followed by a stop from
		// nowhere, and motion matching plays the stop after the capsule has already halted.
		float StepMaxSpeed = MaxSpeed;
		if (bHasStop)
		{
			const double StopDistCm = FVector::Dist2D(SimPosition, StopPoint);
			StepMaxSpeed = FMath::Min(StepMaxSpeed, NavDriver->GetApproachStopSpeedCap(StopDistCm));
		}

		// THE CORNER SPEED LIMIT, forecast with the same function ApplyPlanarMotion applies, on the
		// forecast's own position and the vertices it has not yet reached. Without it motion matching
		// is told the sprinter takes the corner flat out, then watches it brake.
		{
			TArray<FVector, TInlineAllocator<16>> Ahead;
			Ahead.Add(SimPosition);
			for (int32 i = TargetIndex; i < Polyline.Num(); ++i)
			{
				Ahead.Add(Polyline[i]);
			}
			StepMaxSpeed = FMath::Min(StepMaxSpeed,
				UTheatreNavDriverComponent::ComputeCornerSpeedCap(Ahead, NavDriver->GetGaitStopDecelCmS2()).CapCmS);
		}

		VelocityParams.MaxSpeed = StepMaxSpeed;
		VelocityParams.Acceleration = NavDriver->GetEffectiveAccelerationCmS2();
		VelocityParams.Deceleration = NavDriver->GetEffectiveDecelerationCmS2();
		VelocityParams.Friction = NavDriver->GroundFriction;
		VelocityParams.TurningBoost = NavDriver->TurningBoost; // must match ApplyPlanarMotion exactly
		VelocityParams.bUseAccelerationForVelocityMove = true;

		SimVelocity = UMovementUtils::ComputeVelocity(VelocityParams);
		SimVelocity.Z = 0.0;

		FVector Delta = SimVelocity * SubStepSeconds;

		// Never predict past the end of the path. Without this the integration sails through the
		// final vertex and predicts the character continuing in a straight line off the corridor,
		// which is exactly the "walks through the wall" failure this predictor exists to avoid —
		// just relocated to the end of the path instead of a corner.
		const FVector ToEndPlanar = FVector(PathEnd.X - SimPosition.X, PathEnd.Y - SimPosition.Y, 0.0);
		if (TargetIndex >= Polyline.Num() - 1 && Delta.Size2D() > ToEndPlanar.Size())
		{
			Delta = ToEndPlanar;
			SimVelocity = FVector::ZeroVector;
		}

		SimPosition += Delta;

		// Z tracks the polyline rather than the integrator: height is the ground's business, and
		// the polyline is already lifted into root space.
		//
		// INTERPOLATED along the current segment, not snapped to the target vertex. Snapping puts
		// the whole segment's height change into the FIRST predicted sample — a visible vertical
		// step between the current sample and t+0.1s, which motion matching reads as a hop. Note
		// the segment's start Z for TargetIndex==1 is the agent's REAL current height (the ground
		// query's, off collision) rather than the navmesh's, so the prediction blends out of where
		// the character actually is instead of jumping to where the navmesh thinks it should be.
		const FVector SegmentStart = Polyline[TargetIndex - 1];
		const FVector SegmentEnd = Polyline[TargetIndex];
		const double SegmentLength2D = FVector::Dist2D(SegmentStart, SegmentEnd);
		const double AlongSegment2D = FVector::Dist2D(SegmentStart, SimPosition);
		const double SegmentAlpha = SegmentLength2D > UE_SMALL_NUMBER
			? FMath::Clamp(AlongSegment2D / SegmentLength2D, 0.0, 1.0)
			: 1.0;
		SimPosition.Z = FMath::Lerp(SegmentStart.Z, SegmentEnd.Z, SegmentAlpha);

		// Arrived at the rest point: stand there for the rest of the horizon (the pad below).
		if (bHasStop && FVector::Dist2D(SimPosition, StopPoint) <= StopReachedCm)
		{
			SimVelocity = FVector::ZeroVector;
			bReachedStop = true;
		}

		// Facing follows travel (bOrientRotationToMovement, as the engine predictor assumes at
		// MoverPoseSearchTrajectoryPredictor.cpp:136). Held through near-zero speed so a
		// decelerating character does not snap to an arbitrary yaw as it stops.
		if (!SimVelocity.IsNearlyZero())
		{
			SimFacing = SimVelocity.GetSafeNormal().ToOrientationQuat();
			// Doc 103 (turn on arrival): the driver faces travel + its offset; predicted held at the current offset over the horizon
			// (the bake grows it ~120 deg/s - the samples lag that, never lead it). Exactly 0 on every other run: untouched.
			const float FacingOffsetDeg = NavDriver->GetFacingOffsetFromTravelDeg();
			if (FacingOffsetDeg != 0.0f)
			{
				SimFacing = FQuat(FVector::UpVector, FMath::DegreesToRadians(static_cast<double>(FacingOffsetDeg))) * SimFacing;
			}
		}

		ElapsedSeconds += SubStepSeconds;

		while (OutSamples.Num() < NumPredictionSamples && ElapsedSeconds + UE_KINDA_SMALL_NUMBER >= NextSampleAt)
		{
			FTransformTrajectorySample& Sample = OutSamples.AddDefaulted_GetRef();
			Sample.Position = SimPosition;
			Sample.Facing = SimFacing;
			Sample.TimeInSeconds = static_cast<float>(NextSampleAt);
			NextSampleAt += SecondsPerPredictionSample;
		}
	}

	// Pad with the final state if the horizon outran the loop. The agent has arrived and is
	// standing still, so repeating the last sample is the physically honest answer.
	while (OutSamples.Num() < NumPredictionSamples)
	{
		FTransformTrajectorySample& Sample = OutSamples.AddDefaulted_GetRef();
		Sample.Position = SimPosition;
		Sample.Facing = SimFacing;
		Sample.TimeInSeconds = static_cast<float>(NextSampleAt);
		NextSampleAt += SecondsPerPredictionSample;
	}

	return true;
}
