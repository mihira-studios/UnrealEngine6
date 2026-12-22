// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreJumpArc - the closed-form ballistic arc of a planned jump (doc 90 §3.2). PURE: no world, no UObject.
//
// One arc = take-off feet A, a horizontal launch velocity, a vertical launch velocity, gravity and a flight time that is a WHOLE
// number of fixed steps. The body's feet at time t after take-off are
//     P(t) = A + Vh * t + Z * (Vz * t - 0.5 * g * t^2)
// evaluated ABSOLUTELY at every step (never a running sum), so two runs execute the same IEEE operations in the same order and put
// the root at bit-identical points; at t = FlightSeconds P lands on the planned point to floating-point residue (doubles - FVector
// is double in UE5). The planner that builds an arc lives in Private/Blocking/TheatreRouteJump.h; this header is public only because
// ATheatreCharacterProxy carries the arc's forecast for the trajectory predictor (see FTheatreJumpArcForecast).
//
// UE world space, cm, Z up, seconds.
// =====================================================================================

#include "CoreMinimal.h"

struct FTheatreJumpArc
{
	/** Feet at take-off (A). */
	FVector TakeOffFeet = FVector::ZeroVector;
	/** The planned landing feet (L). FeetAt(FlightSeconds) == L to floating-point residue. */
	FVector LandingFeet = FVector::ZeroVector;
	/** cm/s, Z = 0. */
	FVector HorizontalVelocity = FVector::ZeroVector;
	/** cm/s at take-off, + up. */
	double VerticalVelocity = 0.0;
	/** cm/s^2, positive (pulls down). */
	double GravityCmS2 = 980.0;
	/** T = N * dt (whole fixed steps). */
	double FlightSeconds = 0.0;

	/** Feet at T seconds after take-off, closed form. Valid for any t (the caller clamps to [0, FlightSeconds] if it must). */
	FVector FeetAt(double T) const
	{
		return TakeOffFeet + HorizontalVelocity * T + FVector(0.0, 0.0, VerticalVelocity * T - 0.5 * GravityCmS2 * T * T);
	}

	/** dP/dt at T seconds after take-off (the instantaneous velocity, not a step difference). */
	FVector VelocityAt(double T) const
	{
		return HorizontalVelocity + FVector(0.0, 0.0, VerticalVelocity - GravityCmS2 * T);
	}
};

/**
 * What the trajectory predictor forecasts while a jump owns the root (doc 90 §2.2 item 4): the arc's own future samples, then flat
 * ground past the landing along the jump's horizontal direction at ExitSpeedCmS, for at most PostLandTravelCm (then standing).
 * Written by the jump owner on the game thread, between world ticks; read by UTheatreTrajectoryPredictor (see
 * ATheatreCharacterProxy::GetJumpArcForecast for the threading contract).
 */
struct FTheatreJumpArcForecast
{
	FTheatreJumpArc Arc;
	/** Seconds since take-off at the CURRENT pose (= step index * dt after the owner placed step k). */
	double ElapsedSeconds = 0.0;
	/** Horizontal speed after the landing (the walk the character continues with). */
	double ExitSpeedCmS = 0.0;
	/** How far the forecast walks on past the landing before it stands. */
	double PostLandTravelCm = 0.0;

	/** Feet at T seconds after take-off: on the arc up to the landing, then on along the jump's horizontal direction. */
	FVector ForecastFeetAt(double T) const
	{
		if (T <= Arc.FlightSeconds)
		{
			return Arc.FeetAt(T);
		}
		const FVector Dir = Arc.HorizontalVelocity.GetSafeNormal2D();
		const double Travel = FMath::Min(FMath::Max(ExitSpeedCmS, 0.0) * (T - Arc.FlightSeconds), FMath::Max(PostLandTravelCm, 0.0));
		return Arc.LandingFeet + Dir * Travel;
	}

	/** Velocity at T seconds after take-off, consistent with ForecastFeetAt. */
	FVector ForecastVelocityAt(double T) const
	{
		if (T <= Arc.FlightSeconds)
		{
			return Arc.VelocityAt(T);
		}
		const double Travelled = FMath::Max(ExitSpeedCmS, 0.0) * (T - Arc.FlightSeconds);
		return Travelled < FMath::Max(PostLandTravelCm, 0.0) ? Arc.HorizontalVelocity.GetSafeNormal2D() * FMath::Max(ExitSpeedCmS, 0.0) : FVector::ZeroVector;
	}
};
