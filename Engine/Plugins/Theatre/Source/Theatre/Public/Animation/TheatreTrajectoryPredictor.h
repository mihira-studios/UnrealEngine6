// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreTrajectoryPredictor — Stage C2 of .crew/design/40.
//
// Answers, for motion matching: WHERE WILL THIS CHARACTER BE over roughly the next 1.6
// seconds? The GAS ABP consumes it through `Pose Search Generate Trajectory (using
// Predictor)`, and doc 39 confirmed the predictor route is live —
// `bGenerateTrajectory` is FALSE on the pose-history collector, so the node does NOT
// self-generate and silently discard what we hand it.
//
// IT PREDICTS OFF THE PATH, NOT OFF A PHYSICS ROLLOUT. This is the one substantive way it
// differs from the engine's own `UMoverTrajectoryPredictor`
// (`MoverPoseSearchTrajectoryPredictor.cpp:24`), which calls
// `UMoverComponent::GetPredictedTrajectory` to roll the simulation forward. We have no
// simulation to roll — and we do not need one, because we already KNOW the future: the nav
// solve handed us the polyline. Doc 40 §2 step 6 specifies exactly this: "read straight off
// the path."
//
// That difference is not a shortcut, it is strictly better for our case. A constant-velocity
// extrapolation predicts the character walking straight through the wall at every corner of
// the path; reading the polyline predicts the turn. Trajectory CURVATURE is precisely what
// motion matching selects turn animations on, so a predictor that cannot see corners is
// worse than useless — it would confidently select "walk straight" into every turn.
//
// IT INTEGRATES WITH THE SAME MODEL THE DRIVER USES. A predictor whose speed model disagrees
// with the actual motion is a lie with extra steps. So the forward integration calls the
// same `UMovementUtils::ComputeVelocity` with the same accel/decel/friction the driver
// reads, and mirrors PathFollowing's own deceleration rule
// (`PathFollowingComponent.cpp:1136-1146`) including its straight-line-to-path-end
// approximation. Where the engine is approximate, we are approximate the SAME WAY, because
// matching reality beats being independently correct.
//
// Sub-stepped at `IntegrationFrameRate` (60Hz) and then sampled at the caller's requested
// interval, the same two-rate structure the engine's predictor uses for the same reason
// (`MoverSamplingFrameRate`, `MoverPoseSearchTrajectoryPredictor.h:54`): the requested
// interval is ~0.1s, which is far too coarse to integrate acceleration over.
//
// THE SAMPLE-RANGE CONTRACT IS NARROW AND EASY TO GET WRONG.
// `FTransformTrajectory::Samples` holds history (t<0), exactly one current sample (t==0),
// then predictions (t>0) — `TrajectoryTypes.h:41-46`. `Predict` must write ONLY the
// prediction indices `[NumHistorySamples+1 .. NumHistorySamples+NumPredictionSamples]`, and
// times accumulate from `Samples[NumHistorySamples].TimeInSeconds` rather than from zero,
// because the current sample is the LAST FRAME and is already offset. Both rules are copied
// from the engine implementation, not inferred.
// =====================================================================================

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "PoseSearch/PoseSearchTrajectoryPredictor.h"
#include "UObject/Object.h"

#include "TheatreTrajectoryPredictor.generated.h"

class UTheatreNavDriverComponent;

// Forward-declared rather than including Animation/TrajectoryTypes.h, matching the engine's own
// MoverPoseSearchTrajectoryPredictor.h. BOTH are needed: FTransformTrajectory for Predict's
// parameter and FTransformTrajectorySample for IntegrateAlongPath's output array. Declaring only
// the first is what broke the 2026-09-07 build.
struct FTransformTrajectory;
struct FTransformTrajectorySample;

/**
 * Path-driven trajectory predictor for the Theatre blocking proxy.
 *
 * Owned and created by UTheatreNavDriverComponent, which is also its only data source.
 * Handed to the ABP through a TScriptInterface<> pin, so the concrete type never needs to
 * appear in a Blueprint signature.
 */
UCLASS(BlueprintType, EditInlineNew)
class THEATRE_API UTheatreTrajectoryPredictor : public UObject, public IPoseSearchTrajectoryPredictorInterface
{
	GENERATED_BODY()

public:

	/** Binds the predictor to the driver it reads from. Called by the driver on BeginPlay. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Animation")
	void Setup(UTheatreNavDriverComponent* InDriver);

	//~ IPoseSearchTrajectoryPredictorInterface. All five are mandatory pure virtuals, and the
	//~ interface is NotBlueprintable (PoseSearchTrajectoryPredictor.h:11) — C++ only.
	virtual void Predict(FTransformTrajectory& InOutTrajectory, int32 NumPredictionSamples, float SecondsPerPredictionSample, int32 NumHistorySamples) override;
	virtual void GetGravity(FVector& OutGravityAccel) override;
	virtual void GetCurrentState(FVector& OutPosition, FQuat& OutFacing, FVector& OutVelocity) override;
	virtual void GetVelocity(FVector& OutVelocity) override;
	virtual void GetAngularVelocity(FVector& OutAngularVelocityDegrees) override;
	//~ End interface

	/**
	 * Internal integration rate, deliberately decoupled from the caller's sample interval.
	 *
	 * The caller asks for samples every ~0.1s. Integrating acceleration in 0.1s steps is wrong
	 * enough to matter over a 1.6s horizon, so we step at this rate and write samples at theirs.
	 * Same structure and same reason as the engine predictor's MoverSamplingFrameRate.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Animation")
	FFrameRate IntegrationFrameRate = FFrameRate(60, 1);

	/**
	 * Gravity reported to the trajectory generator. ZERO by default, and that is a decision.
	 *
	 * The proxy does not fall — the driver resolves height with a downward ground query and
	 * snaps, so there is no ballistic state to predict and `IsFalling()` is a hard false.
	 * Reporting real gravity would invite the trajectory generator to arc predictions downward
	 * through ground the character will actually be standing on.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Animation")
	bool bReportGravity = false;

private:

	/** Fills OutSamples with predicted world positions/facings. Returns false if it could not predict. */
	bool IntegrateAlongPath(int32 NumPredictionSamples, float SecondsPerPredictionSample, TArray<FTransformTrajectorySample>& OutSamples) const;

	UPROPERTY()
	TWeakObjectPtr<UTheatreNavDriverComponent> Driver;
};
