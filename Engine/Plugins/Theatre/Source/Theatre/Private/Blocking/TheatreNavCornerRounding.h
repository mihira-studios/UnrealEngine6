// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Blocking/TheatreNavAction.h"

/**
 * CORNER ROUNDING for pass-through path vertices (doc 51 D13).
 *
 * Why it exists. Stock FollowPathSegment steers AT the next vertex and TurningBoost snaps the velocity onto
 * the next segment in one tick, so every path corner had ZERO radius at every speed. Measured 2026-09-25 on
 * a clean 90-degree L: a one-leg pivot at 450 cm/s, a stop-then-start with the corner cap braking to 250, and
 * the same pivot at a 150 cm/s walk. A speed cap cannot fix that - lateral acceleration v^2/r is unbounded for
 * r = 0 at any speed - it only chooses which clip motion matching uses to hide the snap.
 *
 * What it does. Replaces each PASS-THROUGH interior vertex (action IsNoOp) with a sampled circular fillet
 * tangent to both legs. STOP vertices (a hold or an authored turn) stay sharp: the character reaches zero
 * velocity on the mark and turns standing, so there is nothing to round - and D13 says a stop mark is hit
 * exactly. The rounded points go into the FNavigationPath itself, so PathFollowing's steering, the driver's
 * corner cap and the trajectory predictor all read the SAME curve; rounding only the steering would leave
 * the predictor forecasting the snap.
 *
 * Radius. r = max(MinRadius, v^2 / LatAccel) for the cruise speed v - a person corners at roughly constant
 * lateral acceleration - then clamped by (a) half of each adjacent leg, so neighbouring fillets never
 * overlap, and (b) the largest radius whose arc was proven walkable at solve time (FindMaxWalkableRadius).
 * A rounded 90-degree corner passes 0.41 r from the vertex - by D13 that is allowed for a pass-through mark.
 *
 * KNOWN LIMIT (prototype). A string-pulled path wraps obstacle corners with the obstacle on the INSIDE of
 * the turn, so a fillet cuts toward it and the walkability search shrinks it to almost nothing. Those corners
 * stay tight (the driver's curvature cap slows them instead); swinging WIDE around an obstacle needs the legs
 * offset outward, which is solver work for the architect, not this pass.
 */
namespace TheatreNavCornerRounding
{
	struct FSettings
	{
		bool bEnabled = true;
		/** cm/s^2. Shared with the driver's curvature cap (Theatre.Nav.Corner.LatAccelCmS2). */
		float LatAccelCmS2 = 600.0f;
		float MinRadiusCm = 50.0f;
		/** Arc sample spacing. Small enough that each sampled vertex turns well under the angle cap's threshold. */
		float SampleSpacingCm = 20.0f;
		float MaxSampleStepDeg = 10.0f;
		/** Turns gentler than this are left alone. */
		float MinTurnDeg = 5.0f;
	};

	/** Reads Theatre.Nav.Corner.Round / LatAccelCmS2 / MinRadiusCm. Game thread. */
	FSettings ReadSettings();

	/** The fillet at interior vertex I: tangent points and sampled arc (T1 .. T2 inclusive). False if the
	 *  turn is too gentle or the radius degenerates. RadiusCm is used as given - clamp it before calling. */
	bool BuildFillet(TConstArrayView<FVector> Points, int32 I, float RadiusCm, const FSettings& Settings,
		TArray<FVector>& OutArc);

	/** Largest radius at which vertex I's fillet could be built at all: half of the shorter adjacent leg
	 *  divided by tan(turn/2). 0 when the turn is below MinTurnDeg. */
	float GeometricMaxRadiusCm(TConstArrayView<FVector> Points, int32 I, const FSettings& Settings);

	/**
	 * SOLVE TIME. Largest radius (<= GeometricMaxRadiusCm) whose sampled arc passes IsWalkable on every
	 * segment, searched downward by 0.7x steps; 0 if nothing down to MinRadius/4 fits. One entry per point
	 * of Points (0 at the endpoints). Needs the navmesh, which is why it runs at solve time and its answer
	 * is carried to the drive.
	 */
	TArray<float> FindMaxWalkableRadii(TConstArrayView<FVector> Points, const FSettings& Settings,
		TFunctionRef<bool(const FVector&, const FVector&)> IsWalkable);

	/**
	 * DRIVE TIME. Rounds every pass-through interior vertex in place. InOutActions (optional) is kept EXACTLY
	 * parallel - each inserted arc sample gets a default (no-op) action, the F6 pairing rule. MaxRadiiCm is
	 * FindMaxWalkableRadii's answer for these same points; empty = no navmesh limit (the caller vouches for
	 * the space). One log line per corner in OutLog.
	 *
	 * CruisePerVertexCmS (optional, one per input point): the speed each corner is taken at - the speed of the
	 * leg INTO that vertex (D5). Empty = CruiseCmS everywhere. OutSourceIndex (optional): for every output point,
	 * the input vertex it came from (arc samples map to their corner), so a caller can switch per-leg speed
	 * after the arc rather than at the vertex that no longer exists.
	 */
	void RoundCorners(TArray<FVector>& InOutPoints, TArray<FTheatreNavAction>* InOutActions,
		TConstArrayView<float> MaxRadiiCm, float CruiseCmS, const FSettings& Settings, TArray<FString>& OutLog,
		TConstArrayView<float> CruisePerVertexCmS = TConstArrayView<float>(), TArray<int32>* OutSourceIndex = nullptr);
}
