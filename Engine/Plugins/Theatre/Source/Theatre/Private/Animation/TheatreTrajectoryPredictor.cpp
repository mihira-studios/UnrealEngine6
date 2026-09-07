// Copyright 2026 Mihira Visual Labs

#include "Animation/TheatreTrajectoryPredictor.h"

#include "Animation/TrajectoryTypes.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MoveLibrary/MovementUtils.h"
#include "Navigation/PathFollowingComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTrajectory, Log, All);

namespace TheatreTrajectoryPredictorPrivate
{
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
		if (!PathFollow || !PathFollow->HasValidPath())
		{
			return false;
		}

		const FNavPathSharedPtr Path = PathFollow->GetPath();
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

	// Root, NOT feet, and NOT the skeletal mesh.
	//
	// Root because that is the frame the predicted samples are built in (see BuildRemainingPolyline).
	// Not the mesh because ATheatreActor::MakeCharacter attaches SkelComp with a -90 degree yaw
	// (TheatreActor.cpp), so mesh rotation carries a rig-alignment offset that has nothing to do
	// with which way the character is travelling. Doc 40's closed-questions table records DR-4 as
	// VOID precisely because GVarPoseSearchTrajectoryFacingFromMesh is Cast<ACharacter>-gated and
	// unreachable on our route — facing is Theatre's to define, and this is where it is defined.
	OutPosition = NavDriver->GetLocation();
	OutFacing = NavDriver->GetFacingQuat();
	OutVelocity = NavDriver->GetVelocityForNavMovement();
}

void UTheatreTrajectoryPredictor::GetVelocity(FVector& OutVelocity)
{
	const UTheatreNavDriverComponent* NavDriver = Driver.Get();
	OutVelocity = NavDriver ? NavDriver->GetVelocityForNavMovement() : FVector::ZeroVector;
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
			Sample.Position = HoldPosition;
			Sample.Facing = HoldFacing;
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
		Sample.Position = Predicted[Index].Position;
		Sample.Facing = Predicted[Index].Facing;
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

	OutSamples.Reset(NumPredictionSamples);

	double ElapsedSeconds = 0.0;
	double NextSampleAt = SecondsPerPredictionSample;

	// Hard iteration cap. The horizon is bounded (NumPredictionSamples * interval, ~1.6s at the
	// ABP's defaults) so the loop terminates on time regardless, but Predict runs every frame on
	// the animation path and a runaway here would be a frame-rate cliff rather than a visible bug.
	const int32 MaxSubSteps = FMath::CeilToInt((NumPredictionSamples * SecondsPerPredictionSample) / SubStepSeconds) + 2;

	for (int32 Step = 0; Step < MaxSubSteps && OutSamples.Num() < NumPredictionSamples; ++Step)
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
		VelocityParams.MaxSpeed = MaxSpeed;
		VelocityParams.Acceleration = NavDriver->GetEffectiveAccelerationCmS2();
		VelocityParams.Deceleration = NavDriver->GetEffectiveDecelerationCmS2();
		VelocityParams.Friction = NavDriver->GroundFriction;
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

		// Facing follows travel (bOrientRotationToMovement, as the engine predictor assumes at
		// MoverPoseSearchTrajectoryPredictor.cpp:136). Held through near-zero speed so a
		// decelerating character does not snap to an arbitrary yaw as it stops.
		if (!SimVelocity.IsNearlyZero())
		{
			SimFacing = SimVelocity.GetSafeNormal().ToOrientationQuat();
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
