// Copyright 2026 Mihira Visual Labs

// See TheatreRouteJump.h. The arc is closed form; nothing here integrates.

#include "Blocking/TheatreRouteJump.h"

#include "Blocking/TheatreShotSimCommon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "TheatreGround.h"

namespace TheatreRouteJump
{
	namespace
	{
		/** A take-off that is further than this from where the body actually stands would pop at step 1: refused, never absorbed.
		 *  Two-way default: two walk steps at a run (~4 m/s / 72 Hz = 5.6 cm per step) - a hand-off rule residual is half a step. */
		constexpr double GMaxTakeOffMismatchCm = 10.0;
	}

	const TCHAR* FlightTimeRuleName(EFlightTimeRule Rule)
	{
		switch (Rule)
		{
		case EFlightTimeRule::Momentum:    return TEXT("momentum");
		case EFlightTimeRule::LaunchSpeed: return TEXT("launch");
		case EFlightTimeRule::Apex:        return TEXT("apex");
		}
		return TEXT("?");
	}

	const TCHAR* JumpFlightName(EJumpFlight Flight)
	{
		switch (Flight)
		{
		case EJumpFlight::StepOff:    return TEXT("stepoff");
		case EJumpFlight::RunUp:      return TEXT("runup");
		case EJumpFlight::Carry:      return TEXT("carry");
		case EJumpFlight::Flat:       return TEXT("flat");
		case EJumpFlight::RunUpShort: return TEXT("runupshort");
		}
		return TEXT("?");
	}

	bool PlanGapJump(const FVector& TakeOff, const FVector& Landing, double EntrySpeedCmS, EFlightTimeRule Rule, double LaunchSpeedCmS,
		double Dt, double GravityCmS2, FJumpPlan& Out, FString& OutError, bool bRoundStepsUp)
	{
		Out = FJumpPlan();
		if (!(Dt > 0.0) || !(GravityCmS2 > 0.0))
		{
			OutError = FString::Printf(TEXT("jump plan: dt %.6f s and gravity %.3f cm/s2 must both be > 0"), Dt, GravityCmS2);
			return false;
		}
		if (Rule == EFlightTimeRule::Apex)
		{
			OutError = TEXT("jump plan: the apex rule is planned by ApexFlightSteps + SolveArcInSteps (ResolveJumpLeg), not PlanGapJump");
			return false;
		}
		const FVector Delta = Landing - TakeOff;
		const double D = Delta.Size2D();
		const double Dz = Delta.Z;
		if (D < 1.0)
		{
			OutError = FString::Printf(TEXT("jump plan: take-off and landing are %.2f cm apart horizontally - not a jump"), D);
			return false;
		}

		double T0 = 0.0;
		if (Rule == EFlightTimeRule::Momentum)
		{
			// doc 90 §3.2 step 2: momentum continuity - the horizontal speed does not pop at take-off.
			if (!(EntrySpeedCmS >= 1.0))
			{
				OutError = FString::Printf(TEXT("jump plan (momentum): entry speed %.3f cm/s - a standing body has no momentum to carry it %.1f cm"), EntrySpeedCmS, D);
				return false;
			}
			T0 = D / EntrySpeedCmS;
		}
		else
		{
			// A fixed vertical launch speed: Dz = Vz0*T - g*T^2/2, the LATER root (the descending branch lands).
			const double Disc = LaunchSpeedCmS * LaunchSpeedCmS - 2.0 * GravityCmS2 * Dz;
			if (!(LaunchSpeedCmS > 0.0) || Disc < 0.0)
			{
				OutError = FString::Printf(TEXT("jump plan (launch %.1f cm/s): a landing %.1f cm above the take-off is above the apex %.1f cm"),
					LaunchSpeedCmS, Dz, LaunchSpeedCmS > 0.0 ? LaunchSpeedCmS * LaunchSpeedCmS / (2.0 * GravityCmS2) : 0.0);
				return false;
			}
			T0 = (LaunchSpeedCmS + FMath::Sqrt(Disc)) / GravityCmS2;
		}
		if (!(T0 > 0.0) || T0 > GMaxFlightSeconds)
		{
			OutError = FString::Printf(TEXT("jump plan: flight time %.3f s is outside (0, %.1f] - check the take-off / landing / speed"), T0, GMaxFlightSeconds);
			return false;
		}

		// Quantise to whole fixed steps, then solve the launch velocity so step N lands EXACTLY on L (doc 90 §3.2 step 3).
		// (bRoundStepsUp: N x dt >= T0, so |Vh| = D / (N dt) <= D / T0 - never above the entry speed. The 1e-9 keeps an exact multiple exact.)
		const int32 N = FMath::Max(1, bRoundStepsUp ? FMath::CeilToInt(T0 / Dt - 1e-9) : FMath::RoundToInt(T0 / Dt));
		const double T = static_cast<double>(N) * Dt;
		Out.Arc.TakeOffFeet = TakeOff;
		Out.Arc.LandingFeet = Landing;
		Out.Arc.HorizontalVelocity = FVector(Delta.X, Delta.Y, 0.0) / T;
		Out.Arc.VerticalVelocity = (Dz + 0.5 * GravityCmS2 * T * T) / T;
		Out.Arc.GravityCmS2 = GravityCmS2;
		Out.Arc.FlightSeconds = T;
		Out.Dt = Dt;
		Out.Steps = N;
		Out.Rule = Rule;
		Out.FlightSecondsRaw = T0;
		Out.DistanceCm = D;
		Out.DropCm = Dz;
		Out.EntrySpeedCmS = EntrySpeedCmS;
		Out.HorizontalSpeedCmS = Out.Arc.HorizontalVelocity.Size2D();
		const double Vz = Out.Arc.VerticalVelocity;
		const double TApex = Vz / GravityCmS2;
		if (TApex > 0.0 && TApex < T)
		{
			Out.ApexSeconds = TApex;
			Out.ApexOverTakeOffCm = Vz * Vz / (2.0 * GravityCmS2);
		}
		else
		{
			// Monotonic over [0, T]: the highest point is an end.
			Out.ApexSeconds = Dz > 0.0 ? T : 0.0;
			Out.ApexOverTakeOffCm = FMath::Max(0.0, Dz);
		}
		Out.TouchdownVzCmS = Vz - GravityCmS2 * T;
		return true;
	}

	bool PlanDropJump(const FVector& TakeOff, const FVector& Direction, double EntrySpeedCmS, double LandingGroundZ, double Dt,
		double GravityCmS2, FJumpPlan& Out, FString& OutError)
	{
		Out = FJumpPlan();
		const double Dz = LandingGroundZ - TakeOff.Z;
		if (!(Dz < 0.0))
		{
			OutError = FString::Printf(TEXT("drop plan: the ground %.2f is not below the take-off %.2f - not a drop"), LandingGroundZ, TakeOff.Z);
			return false;
		}
		const FVector Dir = Direction.GetSafeNormal2D();
		if (Dir.IsNearlyZero())
		{
			OutError = TEXT("drop plan: no horizontal direction to step off along");
			return false;
		}
		if (!(EntrySpeedCmS >= 1.0) || !(GravityCmS2 > 0.0))
		{
			OutError = FString::Printf(TEXT("drop plan: entry speed %.3f cm/s and gravity %.3f must be > 0 (a step-off carries the walk's speed over the edge)"),
				EntrySpeedCmS, GravityCmS2);
			return false;
		}
		// Vertical launch 0: the fall time is the drop's, the landing is DERIVED where that flight carries the walk (doc 90 §3.2 step 2).
		const double T0 = FMath::Sqrt(-2.0 * Dz / GravityCmS2);
		FVector Landing = TakeOff + Dir * (EntrySpeedCmS * T0);
		Landing.Z = LandingGroundZ;
		// Then exactly the gap jump's quantise-and-solve (momentum: d / v_in == T0 up to rounding).
		return PlanGapJump(TakeOff, Landing, EntrySpeedCmS, EFlightTimeRule::Momentum, 0.0, Dt, GravityCmS2, Out, OutError);
	}

	FVector FeetAtStep(const FJumpPlan& Plan, int32 K)
	{
		return Plan.Arc.FeetAt(static_cast<double>(K) * Plan.Dt);
	}

	// ---- a jump on a Route leg (doc 91 steps 2-3) ------------------------------------------------------------------------------

	double RouteStepSeconds()
	{
		// The preview has no frame rate; the Route bake steps at 1 / (fps x GSubsteps). 24 fps is the house rate (TheatreShotSimCommon.h
		// "72 Hz at 24 fps"); a bake at another rate passes its own step (FRouteSolveRequest::StepSeconds).
		return 1.0 / (24.0 * static_cast<double>(TheatreShotSim::GSubsteps));
	}

	const TCHAR* JumpClassName(const FJumpLegResult& R)
	{
		return R.bDrop ? TEXT("drop") : TEXT("jump");
	}

	namespace
	{
		/** Recomputes the derived numbers of an arc whose launch velocity was (re)solved (PlanGapJump's tail, shared). */
		void JumpFinishPlan(FJumpPlan& Out)
		{
			const double T = Out.Arc.FlightSeconds;
			const double G = Out.Arc.GravityCmS2;
			const FVector Delta = Out.Arc.LandingFeet - Out.Arc.TakeOffFeet;
			Out.DistanceCm = Delta.Size2D();
			Out.DropCm = Delta.Z;
			Out.HorizontalSpeedCmS = Out.Arc.HorizontalVelocity.Size2D();
			const double Vz = Out.Arc.VerticalVelocity;
			const double TApex = Vz / G;
			if (TApex > 0.0 && TApex < T)
			{
				Out.ApexSeconds = TApex;
				Out.ApexOverTakeOffCm = Vz * Vz / (2.0 * G);
			}
			else
			{
				Out.ApexSeconds = Delta.Z > 0.0 ? T : 0.0;
				Out.ApexOverTakeOffCm = FMath::Max(0.0, Delta.Z);
			}
			Out.TouchdownVzCmS = Vz - G * T;
		}
	}

	int32 ApexFlightSteps(double DzCm, double ApexOverTakeOffCm, double Dt, double GravityCmS2, double& OutRawSeconds, FString& OutError)
	{
		OutRawSeconds = 0.0;
		if (!(Dt > 0.0) || !(GravityCmS2 > 0.0) || !(ApexOverTakeOffCm > 0.0) || !FMath::IsFinite(DzCm))
		{
			OutError = FString::Printf(TEXT("apex flight: dt %.6f s, gravity %.3f cm/s2 and apex %.2f cm must be > 0, dz %.2f cm finite"),
				Dt, GravityCmS2, ApexOverTakeOffCm, DzCm);
			return 0;
		}
		// A landing above the target apex is reached at the top of its own arc (h = dz): the descending root then has a zero square root.
		const double H = FMath::Max(ApexOverTakeOffCm, DzCm);
		const double Vz0 = FMath::Sqrt(2.0 * GravityCmS2 * H);
		// dz >= the apex: the descending root is exactly 0 - taken as 0, not as sqrt of the (Vz0^2 - 2 g dz) cancellation residue.
		const double T0 = DzCm >= ApexOverTakeOffCm ? Vz0 / GravityCmS2
			: (Vz0 + FMath::Sqrt(FMath::Max(0.0, Vz0 * Vz0 - 2.0 * GravityCmS2 * DzCm))) / GravityCmS2;
		if (!(T0 > 0.0) || T0 > GMaxFlightSeconds)
		{
			OutError = FString::Printf(TEXT("apex flight: flight time %.3f s is outside (0, %.1f] (dz %.1f cm)"), T0, GMaxFlightSeconds, DzCm);
			return 0;
		}
		OutRawSeconds = T0;
		return FMath::Max(1, FMath::RoundToInt(T0 / Dt));
	}

	FJumpPlan SolveArcInSteps(const FVector& TakeOff, const FVector& Landing, int32 Steps, double Dt, double GravityCmS2, EFlightTimeRule Rule,
		double EntrySpeedCmS, double FlightSecondsRaw)
	{
		// PlanGapJump's quantise-and-solve with N given: lands EXACTLY on Landing at step N.
		FJumpPlan Out;
		const int32 N = FMath::Max(1, Steps);
		const double T = static_cast<double>(N) * Dt;
		const FVector Delta = Landing - TakeOff;
		Out.Arc.TakeOffFeet = TakeOff;
		Out.Arc.LandingFeet = Landing;
		Out.Arc.HorizontalVelocity = FVector(Delta.X, Delta.Y, 0.0) / T;
		Out.Arc.VerticalVelocity = (Delta.Z + 0.5 * GravityCmS2 * T * T) / T;
		Out.Arc.GravityCmS2 = GravityCmS2;
		Out.Arc.FlightSeconds = T;
		Out.Dt = Dt;
		Out.Steps = N;
		Out.Rule = Rule;
		Out.FlightSecondsRaw = FlightSecondsRaw;
		Out.EntrySpeedCmS = EntrySpeedCmS;
		JumpFinishPlan(Out);
		return Out;
	}

	FJumpLegResult ResolveJumpLeg(const FJumpLegInput& In)
	{
		namespace RD = TheatreRouteDetect;
		FJumpLegResult R;
		const RD::FJumpDetection& J = In.Detection;
		R.GapCm = J.GapCm;
		R.DropCm = J.DropCm;
		auto Refuse = [&R](const TCHAR* Code, const FString& Reason)
		{
			R.bValid = false;
			R.Code = Code;
			R.Reason = Reason;
			return R;
		};
		if (J.Decision != RD::EJumpDecision::Jump)
		{
			return Refuse(J.Code.IsEmpty() ? Codes::NotAJump : *J.Code, J.Reason);
		}
		if (!In.GroundAt || !(In.Dt > 0.0) || !(In.GravityCmS2 > 0.0))
		{
			return Refuse(TEXT("NOT_EVALUATED"), TEXT("internal: the jump was given no stage ground, step or gravity"));
		}
		const FString From = In.FromMarkName.IsEmpty() ? FString(TEXT("the mark before")) : In.FromMarkName;
		const FString Into = In.LandingMarkName.IsEmpty() ? FString(TEXT("the landing mark")) : In.LandingMarkName;
		const FVector Dir = J.Direction;

		// Take-off: GTakeOffInsetCm before the edge, never behind the leg's start (then the start IS the take-off).
		const double TakeOffS = FMath::Max(0.0, J.TakeOffEdgeCm - GTakeOffInsetCm);
		R.TakeOff = J.Start + Dir * TakeOffS;
		R.TakeOff.Z = J.StartSurfaceZ;
		if (!(In.EntrySpeedCmS >= 1.0) || (In.bStartsAtRest && TakeOffS <= 0.0))
		{
			return Refuse(Codes::JumpNoRunUp, FString::Printf(TEXT("%s stops %.0f cm from the edge, so the jump has no run-up: move %s back from the edge, or make it a pass"),
				*From, J.TakeOffEdgeCm, *From));
		}

		// The planned landing: one agent radius + GLandingExtraInsetCm past the landing edge, on the mark's surface. The MOMENTUM plan onto
		// it ("Gap") is today's drop-vs-gap classifier (unchanged, main agent 2026-10-14: drops stay step-offs) and the FLAT fallback.
		const FVector LandingXY = J.Start + Dir * (J.LandingEdgeCm + In.AgentRadiusCm + GLandingExtraInsetCm);
		const TOptional<double> LandingGround = In.GroundAt(LandingXY);
		const bool bLandingOnMarkSurface = LandingGround.IsSet() && FMath::Abs(*LandingGround - J.MarkSurfaceZ) < RD::GStepUpCm;
		FJumpPlan Gap;
		FString GapError;
		const bool bGapPlanned = bLandingOnMarkSurface && PlanGapJump(R.TakeOff, FVector(LandingXY.X, LandingXY.Y, *LandingGround), In.EntrySpeedCmS,
			EFlightTimeRule::Momentum, 0.0, In.Dt, In.GravityCmS2, Gap, GapError);
		const bool bDown = J.DropCm >= RD::GStepUpCm;

		FJumpPlan Plan;
		if (bDown && (!bGapPlanned || Gap.Arc.VerticalVelocity < 0.0))
		{
			// A gap plan that needs a DOWNWARD launch (or none): the step-off already clears it - a drop (doc 91 rule 3). The landing is
			// derived (vertical launch 0) and then re-solved onto the actual ground there, like every arc (lands exactly).
			FJumpPlan Drop;
			FString DropError;
			if (!PlanDropJump(R.TakeOff, Dir, In.EntrySpeedCmS, J.MarkSurfaceZ, In.Dt, In.GravityCmS2, Drop, DropError))
			{
				return Refuse(Codes::JumpFlightTooLong, DropError);
			}
			const FVector Derived = Drop.Arc.LandingFeet;
			const TOptional<double> DropGround = In.GroundAt(Derived);
			if (!DropGround.IsSet() || FMath::Abs(*DropGround - J.MarkSurfaceZ) >= RD::GStepUpCm)
			{
				return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("the drop carries the character %.0f cm out from the edge, where the ground is not at %s's height: slow the leg into %s or move the mark"),
					FVector::Dist2D(Derived, J.TakeOffEdge), *Into, *Into));
			}
			if (!PlanGapJump(R.TakeOff, FVector(Derived.X, Derived.Y, *DropGround), In.EntrySpeedCmS, EFlightTimeRule::Momentum, 0.0, In.Dt,
				In.GravityCmS2, Plan, DropError))
			{
				return Refuse(Codes::JumpFlightTooLong, DropError);
			}
			R.bDrop = true;
			R.Flight = EJumpFlight::StepOff;
			R.PlannedLanding = Plan.Arc.LandingFeet;
		}
		else
		{
			if (!bLandingOnMarkSurface)
			{
				return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("there is no ground at %s's height %.0f cm past the edge to land on (the landing needs the character's radius on the far side)"),
					*Into, In.AgentRadiusCm + GLandingExtraInsetCm));
			}
			// THE GAP FLIGHT RULE (route-baker/7, see the header block): T from the natural apex, Vh = max(approach, D / T).
			const FVector Planned(LandingXY.X, LandingXY.Y, *LandingGround);
			R.PlannedLanding = Planned;
			double ApexRawSeconds = 0.0;
			FString ApexError;
			const int32 N = ApexFlightSteps(Planned.Z - R.TakeOff.Z, GApexTargetCm, In.Dt, In.GravityCmS2, ApexRawSeconds, ApexError);
			if (N < 1)
			{
				return Refuse(Codes::JumpFlightTooLong, ApexError);
			}
			const double T = static_cast<double>(N) * In.Dt;
			const FVector Span(Planned.X - R.TakeOff.X, Planned.Y - R.TakeOff.Y, 0.0);
			const double D = Span.Size();
			if (D < 1.0)
			{
				return Refuse(Codes::JumpFlightTooLong, FString::Printf(TEXT("jump plan: take-off and landing are %.2f cm apart horizontally - not a jump"), D));
			}
			R.NeededSpeedCmS = D / T;
			if (In.EntrySpeedCmS <= R.NeededSpeedCmS)
			{
				// RUN-UP (route-baker/10, lead: "Build it on the run-up"; see the header block). Replaces /7's BOOST outright - no fallback to
				// it: the lead ruled what happens when the run-up is too short (SHORT below), and a boost is exactly the take-off speed jump
				// the run-up exists to remove.
				if (!(In.RunUpTopCmS > 0.0) || !(In.RunUpAccelCmS2 > 0.0))
				{
					return Refuse(TEXT("NOT_EVALUATED"), FString::Printf(TEXT("internal: the jump needs %.0f cm/s but was given no run-up gait (top %.1f cm/s, accel %.1f cm/s2)"),
						R.NeededSpeedCmS, In.RunUpTopCmS, In.RunUpAccelCmS2));
				}
				const double Vin = In.EntrySpeedCmS;
				const double A = In.RunUpAccelCmS2;
				double Top = FMath::Min(R.NeededSpeedCmS, In.RunUpTopCmS);
				if (In.RunUpReachCapCmS.IsSet())
				{
					Top = FMath::Min(Top, FMath::Max(1.0, *In.RunUpReachCapCmS));
				}
				// Never a run-DOWN: the re-plan's cap (a solve that reached less than the approach) or a sprint slower than the approach
				// would put the drive's top under the speed the walk already has - the launch is never slower than the approach.
				Top = FMath::Max(Top, Vin);
				// From the approach speed to Top at the run-up gait's start accel, ending at the take-off. It may not start before the walk has
				// the approach speed: from a standstill (START / a STOP) the walk first needs Vin^2 / (2 a_leg) at its own gait's start accel -
				// the solver's model and the bake's drive of that first stretch.
				const double ALeg = In.ApproachAccelCmS2;
				const double WalkUpCm = In.bStartsAtRest && ALeg > 0.0 ? Vin * Vin / (2.0 * ALeg) : 0.0;
				double Length = Top > Vin ? (Top * Top - Vin * Vin) / (2.0 * A) : 0.0;
				double Reach = Top;
				const bool bNoRoom = TakeOffS - Length < WalkUpCm;
				if (bNoRoom)
				{
					// Not enough room: the best start. A walk that still has its walk-up to do starts the speed-up where that walk-up
					// ends when its own gait accelerates harder than the run-up gait (Neutral walk 548.5 > sprint 456.6), else at the leg's
					// start (Relaxed: walk 398.7 < sprint 548.3) - v_T^2 = 2 a_leg x + 2 a (L - x) is linear in x. A moving start (a PASS)
					// starts it at the leg's start: v_T^2 = Vin^2 + 2 a L.
					double ReachSq = 0.0;
					if (In.bStartsAtRest)
					{
						const double X = ALeg > A ? FMath::Clamp(WalkUpCm, 0.0, TakeOffS) : 0.0;
						Length = TakeOffS - X;
						ReachSq = 2.0 * ALeg * X + 2.0 * A * Length;
					}
					else
					{
						Length = TakeOffS;
						ReachSq = Vin * Vin + 2.0 * A * TakeOffS;
					}
					R.bRunUpFromLegStart = Length >= TakeOffS;
					Reach = FMath::Min(Top, FMath::Sqrt(FMath::Max(0.0, ReachSq)));
				}
				R.ApproachSpeedCmS = Vin;
				R.RunUpSpeedCmS = Reach; // the drive's top on the run-up section: the take-off speed the arc below is planned with
				R.RunUpLengthCm = Length;
				R.RunUpStart = J.Start + Dir * (TakeOffS - Length);
				R.RunUpStart.Z = J.StartSurfaceZ;
				R.RunUpGaitIndex = GRunUpGaitIndex;
				R.RunUpAccelCmS2 = A;
				if (Reach >= R.NeededSpeedCmS - GRunUpSpeedToleranceCmS)
				{
					// RUNUP: the walk arrives at the launch speed - Vh = the needed speed, exactly on the planned landing. Plan.EntrySpeedCmS keeps
					// the APPROACH (the fingerprint's v=, as for every gap jump).
					Plan = SolveArcInSteps(R.TakeOff, Planned, N, In.Dt, In.GravityCmS2, EFlightTimeRule::Apex, Vin, ApexRawSeconds);
					R.Flight = EJumpFlight::RunUp;
				}
				else
				{
					// SHORT (lead: "amber warning only if even sprint can't reach it within the run-up (then use the best reachable speed and
					// recompute the arc honestly)"). Honest = the arc Reach actually flies onto the director's landing: the momentum rule at
					// Reach (T = D / Reach, no speed change at the take-off), taller than the target apex. NOT the apex flight at Reach - that
					// would land (Vneeded - Reach) x T short of the planned landing, in the gap.
					FJumpPlan Short;
					FString ShortError;
					if (!(Reach >= 1.0))
					{
						return Refuse(Codes::JumpNoRunUp, FString::Printf(TEXT("%s stops %.0f cm from the edge, so the jump has no run-up: move %s back from the edge, or make it a pass"),
							*From, J.TakeOffEdgeCm, *From));
					}
					// Steps rounded UP: the whole-step arc flies at Vh = D / (N dt) <= Reach. Rounded to the nearest it could fly up to half a
					// step's worth (~4 %) faster than the run-up reaches - a speed jump at the take-off, the thing the run-up exists to remove.
					if (!PlanGapJump(R.TakeOff, Planned, Reach, EFlightTimeRule::Momentum, 0.0, In.Dt, In.GravityCmS2, Short, ShortError, /*bRoundStepsUp*/ true))
					{
						return Refuse(Codes::JumpFlightTooLong, ShortError);
					}
					Plan = Short;
					Plan.EntrySpeedCmS = Vin; // the fingerprint's v= is the approach for every gap jump
					R.Flight = EJumpFlight::RunUpShort;
					// The drive's top on the run-up = the arc's own horizontal speed, so the walk arrives at the take-off at exactly the speed the
					// arc flies (Resolved.EntrySpeedCmS / ExitSpeedCmS, the solver's piece entry, the run-off's seed all read this).
					R.RunUpSpeedCmS = Plan.HorizontalSpeedCmS;
					// Why it is short: the gap needs more than a sprint / the run-up as SOLVED fell short (the re-plan's cap) / not enough room.
					const bool bCapped = In.RunUpReachCapCmS.IsSet() && *In.RunUpReachCapCmS < FMath::Min(R.NeededSpeedCmS, In.RunUpTopCmS) - GRunUpSpeedToleranceCmS;
					const FString Why = R.NeededSpeedCmS > In.RunUpTopCmS + GRunUpSpeedToleranceCmS
						? FString::Printf(TEXT("needs %.0f cm/s at a ~%.0f cm arc - faster than a sprint (%.0f cm/s)"), R.NeededSpeedCmS, GApexTargetCm, In.RunUpTopCmS)
						: bCapped
						? FString::Printf(TEXT("needs %.0f cm/s at a ~%.0f cm arc, and the run-up as solved on the path reaches only %.0f cm/s"),
							R.NeededSpeedCmS, GApexTargetCm, Reach)
						: FString::Printf(TEXT("needs %.0f cm/s at a ~%.0f cm arc, and even a sprint over the %.0f cm run-up from %s reaches only %.0f cm/s"),
							R.NeededSpeedCmS, GApexTargetCm, Length, *From, Reach);
					R.Warnings.Add(FString::Printf(TEXT("the %.0f cm gap %s: the jump flies at %.0f cm/s on a %.0f cm high arc instead - %s"),
						R.GapCm, *Why, Plan.HorizontalSpeedCmS, Plan.ApexOverTakeOffCm,
						bNoRoom ? *FString::Printf(TEXT("move %s further back from the edge for a longer run-up"), *From)
							: TEXT("a shorter gap or a lower landing keeps the arc down")));
				}
			}
			else
			{
				// CARRY: never slow the character - Vh = the approach, the same apex flight, landing (approach - needed) x T past the planned
				// landing ("don't worry if the jump apex carries it a little over the target area"), re-solved onto the ground there.
				const FVector CarriedXY = R.TakeOff + (Span / D) * (In.EntrySpeedCmS * T);
				const TOptional<double> CarriedGround = In.GroundAt(CarriedXY);
				if (CarriedGround.IsSet() && FMath::Abs(*CarriedGround - J.MarkSurfaceZ) < RD::GStepUpCm)
				{
					Plan = SolveArcInSteps(R.TakeOff, FVector(CarriedXY.X, CarriedXY.Y, *CarriedGround), N, In.Dt, In.GravityCmS2, EFlightTimeRule::Apex,
						In.EntrySpeedCmS, ApexRawSeconds);
					R.Flight = EJumpFlight::Carry;
					R.CarriedPastCm = (In.EntrySpeedCmS - R.NeededSpeedCmS) * T;
				}
				else if (bGapPlanned)
				{
					// FLAT (main-agent fallback): the carried landing is off the far top - the momentum arc onto the planned landing instead.
					Plan = Gap;
					R.Flight = EJumpFlight::Flat;
				}
				else
				{
					return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("the jump at %.0f cm/s carries the character %.0f cm past the edge, where the ground is not at %s's height, and the flatter arc cannot be planned (%s): slow the leg into %s or move the mark"),
						In.EntrySpeedCmS, FVector::Dist2D(CarriedXY, J.TakeOffEdge), *Into, *GapError, *Into));
				}
			}
		}
		R.Plan = Plan;
		R.LaunchSpeedCmS = Plan.HorizontalSpeedCmS;
		R.Landing = Plan.Arc.LandingFeet;
		R.ApexCm = Plan.ApexOverTakeOffCm;
		R.LandingPastMarkCm = FVector::DotProduct(FVector(R.Landing.X - J.Mark.X, R.Landing.Y - J.Mark.Y, 0.0), Dir);
		R.bLandingIsArrival = R.LandingPastMarkCm >= -TheatreRouteCrossing::GLandingIsArrivalToleranceCm;

		if (In.Sweep)
		{
			for (int32 K = 0; K < Plan.Steps; ++K)
			{
				const FString Hit = In.Sweep(FeetAtStep(Plan, K), FeetAtStep(Plan, K + 1));
				if (!Hit.IsEmpty())
				{
					return Refuse(Codes::JumpArcBlocked, FString::Printf(TEXT("the jump hits %s at %.2f s into the flight"), *Hit, (K + 1) * Plan.Dt));
				}
			}
		}

		// Amber. Route-baker/7 retired "this gap needs a run" and "higher than any jump the animation set was made for": a gap now flies
		// at the ~40 cm target apex (or flatter), never the momentum rule's tall hop. The heavy-drop line stays.
		if (R.DropCm > GHeavyDropCm)
		{
			R.Warnings.Add(FString::Printf(TEXT("a %.0f cm drop - a heavy landing"), R.DropCm));
		}
		R.bValid = true;
		return R;
	}

	bool ReplanFromTakeOff(const FJumpPlan& Planned, const FVector& ActualTakeOffFeet, FJumpPlan& Out, FString& OutError)
	{
		if (Planned.Steps < 1 || !(Planned.Dt > 0.0) || !(Planned.Arc.GravityCmS2 > 0.0))
		{
			OutError = FString::Printf(TEXT("jump replan: the planned arc has %d steps, dt %.6f s, gravity %.3f - nothing to re-solve"),
				Planned.Steps, Planned.Dt, Planned.Arc.GravityCmS2);
			return false;
		}
		Out = Planned;
		const double T = static_cast<double>(Planned.Steps) * Planned.Dt;
		const double G = Planned.Arc.GravityCmS2;
		const FVector Delta = Planned.Arc.LandingFeet - ActualTakeOffFeet;
		Out.Arc.TakeOffFeet = ActualTakeOffFeet;
		Out.Arc.HorizontalVelocity = FVector(Delta.X, Delta.Y, 0.0) / T;
		Out.Arc.VerticalVelocity = (Delta.Z + 0.5 * G * T * T) / T;
		Out.Arc.FlightSeconds = T;
		JumpFinishPlan(Out);
		return true;
	}

	TArray<FVector> ArcSamples(const FJumpPlan& Plan, double EverySeconds)
	{
		TArray<FVector> Out;
		const double T = Plan.Arc.FlightSeconds;
		if (!(EverySeconds > 0.0) || !(T > 0.0))
		{
			return Out;
		}
		for (int32 I = 0; I * EverySeconds < T - 1e-9; ++I)
		{
			Out.Add(Plan.Arc.FeetAt(I * EverySeconds));
		}
		Out.Add(Plan.Arc.LandingFeet);
		return Out;
	}

	FString FirstArcBlocker(TConstArrayView<FArcHitFacts> Hits, const TSet<FString>& IgnoredPrims)
	{
		for (const FArcHitFacts& H : Hits)
		{
			if (!H.bBlocking || H.bStartPenetrating || !H.bStageGround || (!H.PrimPath.IsEmpty() && IgnoredPrims.Contains(H.PrimPath)))
			{
				continue;
			}
			return H.Name.IsEmpty() ? (H.PrimPath.IsEmpty() ? FString(TEXT("stage geometry")) : H.PrimPath) : H.Name;
		}
		return FString();
	}

	TSharedRef<FJsonObject> MakeJumpRecordRow(const FJumpRecordFacts& F)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		auto Vec = [](const FVector& V)
		{
			TArray<TSharedPtr<FJsonValue>> A3;
			A3.Add(MakeShared<FJsonValueNumber>(V.X));
			A3.Add(MakeShared<FJsonValueNumber>(V.Y));
			A3.Add(MakeShared<FJsonValueNumber>(V.Z));
			return A3;
		};
		// Only a finite number in the validator's range is written; anything else is omitted (never a null).
		auto Num = [&Row](const TCHAR* Key, double V, TOptional<double> Min, bool bInclusive)
		{
			if (!FMath::IsFinite(V) || (Min.IsSet() && (bInclusive ? V < *Min : V <= *Min)))
			{
				return;
			}
			Row->SetNumberField(Key, V);
		};
		Row->SetStringField(TEXT("mark"), F.Mark);
		Row->SetStringField(TEXT("source"), F.Source);
		Row->SetStringField(TEXT("kind"), TEXT("jump"));
		Row->SetStringField(TEXT("class"), F.Class);
		Row->SetStringField(TEXT("decision"), F.Decision);
		Row->SetNumberField(TEXT("hand_off_seconds"), F.HandOffSeconds);
		if (F.HandBackSeconds.IsSet())
		{
			Row->SetNumberField(TEXT("hand_back_seconds"), *F.HandBackSeconds);
		}
		FVector Dir = FVector(F.Landing.X - F.TakeOff.X, F.Landing.Y - F.TakeOff.Y, 0.0).GetSafeNormal();
		if (Dir.IsNearlyZero())
		{
			Dir = FVector(1.0, 0.0, 0.0); // unreachable for a planned jump (>= 1 cm apart); the validator refuses a zero direction
		}
		Row->SetArrayField(TEXT("cross_point"), Vec(F.Landing));
		Row->SetArrayField(TEXT("cross_direction"), Vec(Dir));
		Row->SetArrayField(TEXT("take_off"), Vec(F.TakeOff));
		Row->SetArrayField(TEXT("landing"), Vec(F.Landing));
		Num(TEXT("gap_cm"), F.GapCm, 0.0, true);
		Num(TEXT("drop_cm"), F.DropCm, 0.0, true);
		if (F.FlightSteps >= 1)
		{
			Row->SetNumberField(TEXT("flight_steps"), F.FlightSteps);
		}
		Num(TEXT("flight_seconds"), F.FlightSeconds, 0.0, false);
		Num(TEXT("apex_cm"), F.ApexCm, TOptional<double>(), true);
		Num(TEXT("take_off_speed_cm_s"), F.TakeOffSpeedCmS, 0.0, false);
		if (F.HandOffSpeedCmS.IsSet())
		{
			Num(TEXT("hand_off_speed_cm_s"), *F.HandOffSpeedCmS, 0.0, true);
		}
		if (F.TouchdownVzCmS.IsSet())
		{
			Num(TEXT("touchdown_vz_cm_s"), *F.TouchdownVzCmS, TOptional<double>(), true);
		}
		if (F.LandingErrorCm.IsSet())
		{
			Num(TEXT("landing_error_cm"), *F.LandingErrorCm, 0.0, true);
		}
		if (F.ContactSteps.IsSet() && *F.ContactSteps >= 0)
		{
			Row->SetNumberField(TEXT("contact_steps"), *F.ContactSteps);
		}
		return Row;
	}

	FString JumpFingerprint(const FJumpLegResult& R)
	{
		const FString Base = FString::Printf(TEXT("%s|gap=%d|drop=%d|n=%d|v=%d"), JumpClassName(R), FMath::RoundToInt32(R.GapCm), FMath::RoundToInt32(R.DropCm),
			R.Plan.Steps, FMath::RoundToInt32(R.Plan.EntrySpeedCmS));
		if (R.bDrop)
		{
			return Base; // a drop is planned exactly as under route-baker/6
		}
		// Route-baker/7: the launch speed and the flight branch - a gap jump baked under /6 (no such keys) reads out of date.
		const FString Gap = FString::Printf(TEXT("%s|vh=%d|flight=%s"), *Base, FMath::RoundToInt32(R.Plan.HorizontalSpeedCmS), JumpFlightName(R.Flight));
		if (R.Flight == EJumpFlight::RunUp || R.Flight == EJumpFlight::RunUpShort)
		{
			// Route-baker/10: where the speed-up starts (a moved mark or a changed gait table moves it). CARRY / FLAT strings are unchanged.
			return FString::Printf(TEXT("%s|runup=%d"), *Gap, FMath::RoundToInt32(R.RunUpLengthCm));
		}
		return Gap;
	}

	// ---- vault-then-drop (see the header block) --------------------------------------------------------------------------------

	bool IsVaultThenDrop(TheatreRouteCrossing::ETraversalClass Class, double TakeOffSurfaceZ, double FarFloorZ)
	{
		return !TheatreRouteCrossing::EndsOnTop(Class) && TakeOffSurfaceZ - FarFloorZ > GVaultDropMinCm;
	}

	FVaultDropResult PlanVaultDrop(const FVaultDropInput& In)
	{
		FVaultDropResult R;
		if (!IsVaultThenDrop(In.Class, In.TakeOff.Z, In.FlatLanding.Z))
		{
			return R; // not a vault-then-drop: nothing here applies (bVaultDrop false)
		}
		R.bVaultDrop = true;
		R.FarFloorZ = In.FlatLanding.Z;
		R.SeedHorizontalSpeedCmS = In.HandBackHorizontalSpeedCmS;
		R.SeedVerticalSpeedCmS = In.HandBackVerticalSpeedCmS;
		// C: the clip's flat landing XY at the take-off's height - the frame the crossing measured as the landing (its root back at its
		// starting height). The bake re-solves from the REAL feet there (ReplanFromTakeOff), so a clip warped a few cm off this is absorbed.
		R.HandOff = FVector(In.FlatLanding.X, In.FlatLanding.Y, In.TakeOff.Z);
		const FString Obstacle = In.ObstacleName.IsEmpty() ? FString(TEXT("the obstacle")) : In.ObstacleName;
		const FString ClipName = In.ClipName.IsEmpty() ? FString(TEXT("the clip")) : In.ClipName;
		auto Refuse = [&R](const TCHAR* Code, const FString& Reason)
		{
			R.bValid = false;
			R.Code = Code;
			R.Reason = Reason;
			return R;
		};
		if (!In.GroundAt || !(In.Dt > 0.0) || !(In.GravityCmS2 > 0.0) || !(In.ClipSecondsToHandBack > 0.0))
		{
			return Refuse(TEXT("NOT_EVALUATED"), FString::Printf(TEXT("internal: the vault-then-drop was given no stage ground, step, gravity or clip time (dt %.6f, g %.3f, clip %.4f s)"),
				In.Dt, In.GravityCmS2, In.ClipSecondsToHandBack));
		}
		const FVector Dir = In.Direction.GetSafeNormal2D();
		if (Dir.IsNearlyZero())
		{
			return Refuse(TEXT("NOT_EVALUATED"), TEXT("internal: the vault-then-drop has no crossing direction"));
		}
		const double Vh = In.HandBackHorizontalSpeedCmS;
		const double Vz0 = In.HandBackVerticalSpeedCmS;
		if (!FMath::IsFinite(Vh) || !FMath::IsFinite(Vz0) || Vh < GVaultDropMinHandBackSpeedCmS)
		{
			return Refuse(Codes::VaultDropNoSpeed, FString::Printf(TEXT("%s hands back at %.1f cm/s along the crossing, past %s, %.0f cm above the floor beyond it - nothing carries the character off the far side to fall: use a running vault or put the far floor level with the take-off"),
				*ClipName, Vh, *Obstacle, In.TakeOff.Z - In.FlatLanding.Z));
		}
		R.ClipSteps = FMath::Max(1, FMath::RoundToInt32(In.ClipSecondsToHandBack / In.Dt));

		// The descending root of  Zfloor = Zc + Vz0 t - g t^2 / 2  (Zfloor < Zc: the discriminant is > Vz0^2, so the root is > 0).
		const double FallCm = R.HandOff.Z - R.FarFloorZ;
		const double T0 = (Vz0 + FMath::Sqrt(FMath::Max(0.0, Vz0 * Vz0 + 2.0 * In.GravityCmS2 * FallCm))) / In.GravityCmS2;
		if (!(T0 > 0.0) || T0 > GMaxFlightSeconds)
		{
			return Refuse(Codes::JumpFlightTooLong, FString::Printf(TEXT("the fall after %s over %s would last %.3f s (outside (0, %.1f]) - check the floor beyond it"),
				*ClipName, *Obstacle, T0, GMaxFlightSeconds));
		}
		const FVector DerivedXY = R.HandOff + Dir * (Vh * T0);
		const TOptional<double> Ground = In.GroundAt(DerivedXY);
		if (!Ground.IsSet() || FMath::Abs(*Ground - R.FarFloorZ) >= GVaultDropMinCm)
		{
			return Refuse(TheatreRouteCrossing::Codes::NoRoomToLand, FString::Printf(TEXT("after %s over %s the character falls %.0f cm and carries %.0f cm out from where the clip lets go, where %s - move the mark beyond %s or the floor"),
				*ClipName, *Obstacle, FallCm, Vh * T0,
				Ground.IsSet() ? *FString::Printf(TEXT("the ground is %.0f cm off the floor it falls toward"), *Ground - R.FarFloorZ) : TEXT("there is no stage ground"),
				*Obstacle));
		}
		R.Landing = FVector(DerivedXY.X, DerivedXY.Y, *Ground);
		const int32 N = FMath::Max(1, FMath::RoundToInt32(T0 / In.Dt));
		R.Plan = SolveArcInSteps(R.HandOff, R.Landing, N, In.Dt, In.GravityCmS2, EFlightTimeRule::Momentum, Vh, T0);
		R.DropCm = R.HandOff.Z - R.Landing.Z;
		R.CarryCm = FVector::Dist2D(R.HandOff, R.Landing);

		const double LandingAlongCm = FVector::DotProduct(FVector(R.Landing.X - In.TakeOff.X, R.Landing.Y - In.TakeOff.Y, 0.0), Dir);
		R.Description = FString::Printf(TEXT("vaults over %s, drops %.0f cm to land %.0f cm beyond where the clip lets go (a %.2f s fall)"),
			*Obstacle, R.DropCm, R.CarryCm, R.Plan.Arc.FlightSeconds);
		R.Warnings.Add(R.Description);
		if (R.DropCm > GHeavyDropCm)
		{
			R.Warnings.Add(FString::Printf(TEXT("a %.0f cm drop - a heavy landing"), R.DropCm));
		}
		if (In.Next.IsSet())
		{
			const double NextAlongCm = FVector::DotProduct(FVector(In.Next->X - In.TakeOff.X, In.Next->Y - In.TakeOff.Y, 0.0), Dir);
			if (NextAlongCm < LandingAlongCm)
			{
				R.Warnings.Add(FString::Printf(TEXT("the mark after %s is %.0f cm short of where the fall lands: the character will turn back to it - put that mark beyond the landing"),
					*Obstacle, LandingAlongCm - NextAlongCm));
			}
		}
		R.bValid = true;
		return R;
	}

	bool SweepVaultDrop(FVaultDropResult& R, const FArcSweep& Sweep)
	{
		if (!R.bVaultDrop || !R.bValid || !Sweep)
		{
			return true;
		}
		for (int32 K = 0; K < R.Plan.Steps; ++K)
		{
			const FString Hit = Sweep(FeetAtStep(R.Plan, K), FeetAtStep(R.Plan, K + 1));
			if (!Hit.IsEmpty())
			{
				R.bValid = false;
				R.Code = Codes::JumpArcBlocked;
				R.Reason = FString::Printf(TEXT("the fall after the vault hits %s at %.2f s into the flight"), *Hit, (K + 1) * R.Plan.Dt);
				return false;
			}
		}
		return true;
	}

	FString VaultDropFingerprint(const FVaultDropResult& R)
	{
		if (!R.bVaultDrop || !R.bValid)
		{
			return FString();
		}
		return FString::Printf(TEXT("drop:%d,clip:%d,n:%d,vh:%d,vz:%d"), FMath::RoundToInt32(R.DropCm), R.ClipSteps, R.Plan.Steps,
			FMath::RoundToInt32(R.SeedHorizontalSpeedCmS), FMath::RoundToInt32(R.SeedVerticalSpeedCmS));
	}

	double VaultDropPieceSeconds(const FVaultDropResult& R)
	{
		return static_cast<double>(R.ClipSteps + R.Plan.Steps) * R.Plan.Dt;
	}

	FRunOffStepResult RunOffStep(const FRunOffStepInput& In)
	{
		FRunOffStepResult Out;
		// The solver's ramp branches: above the cruise with a ramp under the curve - braked down that ramp in the run-up gait to the end.
		Out.bOnRamp = In.bOnRamp || (In.CapCmS > In.LegCmS && In.RampCmS + GRunOffRampBindsCmS < In.CapCmS);
		// Otherwise its run-off-to-the-cruise branch (and, at or under the cruise, no run-off at all): over once the curve meets the cruise.
		Out.bEnd = !Out.bOnRamp && In.CapCmS <= In.LegCmS;
		return Out;
	}

	bool RunOffResumesOnLeg(int32 SectionLeg, int32 NowLeg, bool bWithinReach, double GroundCmS, double LegCmS)
	{
		// The solver's Walk: a walk from the carry runs off only while V0 > C + KINDA_SMALL_NUMBER - the same test here.
		return bWithinReach && NowLeg != SectionLeg && GroundCmS > LegCmS + KINDA_SMALL_NUMBER;
	}

	FVector SeamVelocityAtStep(const FJumpPlan& Plan, int32 K)
	{
		if (K <= 0)
		{
			return Plan.Arc.VelocityAt(0.0);
		}
		return (FeetAtStep(Plan, K) - FeetAtStep(Plan, K - 1)) / Plan.Dt;
	}

	bool TraceJumpGround(AActor& Proxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, double FromZ, double LowestPlannedZ,
		const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored, FHitResult& OutHit)
	{
		UWorld* World = Proxy.GetWorld();
		if (!World)
		{
			return false;
		}
		// The window is the jump's own (doc 90 §3.1 trap): never shallower than the driver's, and reaching GTraceBelowLowestCm under the
		// lower end of the jump so a gap floor / a drop's ground is found. Same predicate and query as TheatreRouteMontage::TraceGroundUnder.
		const double UpCm = FMath::Max(Driver.NavAgentProps.AgentStepHeight, 10.0f);
		const double DriverBottom = Feet.Z - FMath::Max(Driver.NavAgentProps.AgentHeight, 50.0f);
		const double Bottom = FMath::Min(DriverBottom, LowestPlannedZ - GTraceBelowLowestCm);
		const double Top = FMath::Max(FromZ, Feet.Z) + UpCm;
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true;
		QueryParams.AddIgnoredActor(&Proxy);
		for (const TWeakObjectPtr<UPrimitiveComponent>& W : Ignored)
		{
			if (UPrimitiveComponent* C = W.Get())
			{
				QueryParams.AddIgnoredComponent(C);
			}
		}
		return TheatreGround::TraceStageGround(World, OutHit, FVector(Feet.X, Feet.Y, Top), FVector(Feet.X, Feet.Y, Bottom), ObjectParams, QueryParams);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// The owner
	// -----------------------------------------------------------------------------------------------------------------

	bool FJumpOwner::Begin(ATheatreCharacterProxy& InProxy, const FJumpPlan& InPlan, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& InIgnored,
		const FOwnerConfig& InConfig, FString& OutError)
	{
		UTheatreNavDriverComponent* Driver = InProxy.GetNavDriver();
		if (!Driver)
		{
			OutError = TEXT("jump owner: the proxy has no nav driver");
			return false;
		}
		if (InPlan.Steps < 1 || !(InPlan.Dt > 0.0))
		{
			OutError = FString::Printf(TEXT("jump owner: the plan has %d steps of %.6f s - plan it first"), InPlan.Steps, InPlan.Dt);
			return false;
		}
		if (InConfig.SeamMode == ETheatrePawnModeOverride::None)
		{
			OutError = TEXT("jump owner: the seam mode must say what owns the root (InAir or Traversing), not None");
			return false;
		}
		const double Mismatch = FVector::Dist(Driver->GetFeetLocation(), InPlan.Arc.TakeOffFeet);
		if (Mismatch > GMaxTakeOffMismatchCm)
		{
			OutError = FString::Printf(TEXT("jump owner: the plan's take-off %s is %.2f cm from where the feet are %s (> %.0f) - the first step would pop"),
				*InPlan.Arc.TakeOffFeet.ToString(), Mismatch, *Driver->GetFeetLocation().ToString(), GMaxTakeOffMismatchCm);
			return false;
		}

		Abort(); // a previous jump's state, if any (idempotent)
		Proxy = &InProxy;
		Ignored = InIgnored;
		Plan = InPlan;
		Config = InConfig;
		// The collider centre over the feet, captured once: every step places the ACTOR at P_k + this, so nothing accumulates.
		FeetToActor = InProxy.GetActorLocation() - Driver->GetFeetLocation();
		LowestPlannedZ = FMath::Min(Plan.Arc.TakeOffFeet.Z, Plan.Arc.LandingFeet.Z);
		K = 0;
		bAirborne = true;
		bLanded = false;
		bPulseOn = false;
		ContactSteps = 0;
		MaxContactCm = 0.0;
		GroundMisses = 0;
		LastHit.Reset();

		TheatreRouteMontage::ReleaseDriver(*Driver);
		// A new jump: no landing pulse in flight (the latched land velocity is kept, as GASP's pawn keeps it).
		InProxy.SetAnimLanding(false, InProxy.GetAnimLandVelocity());
		// Step 0's seam: what the ABP reads in the first airborne world tick. The LAUNCH velocity (dP/dt at 0), not the driver's planar
		// one: the ABP's "moving quickly upward -> just jumped, short blend" test reads its Z on that very fetch.
		FStepOut Ignore;
		WriteSeam(InProxy, *Driver, FeetAtStep(Plan, 0), SeamVelocityAtStep(Plan, 0), Ignore);
		if (Config.bPublishForecast)
		{
			FTheatreJumpArcForecast F;
			F.Arc = Plan.Arc;
			F.ElapsedSeconds = 0.0;
			F.ExitSpeedCmS = Config.ExitSpeedCmS;
			F.PostLandTravelCm = Config.PostLandTravelCm;
			InProxy.SetJumpArcForecast(F);
		}
		return true;
	}

	void FJumpOwner::WriteSeam(ATheatreCharacterProxy& InProxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, const FVector& Velocity, FStepOut& Out)
	{
		FHitResult Hit;
		const bool bHit = TraceJumpGround(InProxy, Driver, Feet, Feet.Z, LowestPlannedZ, Ignored, Hit);
		FTheatrePawnAnimOverride O;
		O.Mode = Config.SeamMode;
		O.Velocity = Velocity;
		// No stage ground within the jump's window (a drop deeper than GTraceBelowLowestCm): the planned landing, never an invented point.
		O.GroundLocation = bHit ? FVector(Hit.ImpactPoint) : Plan.Arc.LandingFeet;
		O.bIsPlayingRootMotion = false;
		InProxy.SetAnimStateOverride(O);
		Out.bGroundHit = bHit;
		Out.Ground = O.GroundLocation;
		if (bHit)
		{
			LastHit = Hit;
		}
		else
		{
			++GroundMisses;
			LastHit.Reset();
		}
	}

	bool FJumpOwner::Step(FStepOut& Out)
	{
		Out = FStepOut();
		ATheatreCharacterProxy* P = Proxy.Get();
		UTheatreNavDriverComponent* Driver = P ? P->GetNavDriver() : nullptr;
		if (!P || !Driver || !bAirborne)
		{
			return false;
		}
		const int32 Next = K + 1;
		const FVector Prev = FeetAtStep(Plan, K);
		const FVector Feet = FeetAtStep(Plan, Next);

		// CONTACT GUARD (report-only): the ground under the new feet, traced from the higher end of the step.
		FHitResult CHit;
		if (TraceJumpGround(*P, *Driver, Feet, FMath::Max(Prev.Z, Feet.Z), LowestPlannedZ, Ignored, CHit))
		{
			const double Under = CHit.ImpactPoint.Z - Feet.Z;
			if (Under > 0.0)
			{
				Out.ContactCm = Under;
			}
			if (Under > GContactToleranceCm)
			{
				++ContactSteps;
				MaxContactCm = FMath::Max(MaxContactCm, Under);
			}
		}

		// ABSOLUTE placement (doc 90 §3.2 step 4): the actor at P_k + the captured offset. No sweep, nothing accumulated.
		P->SetActorLocation(Feet + FeetToActor, /*bSweep=*/false, nullptr, ETeleportType::None);
		K = Next;
		Out.K = K;
		Out.Feet = Feet;
		Out.SeamVelocity = SeamVelocityAtStep(Plan, K);

		if (K < Plan.Steps)
		{
			WriteSeam(*P, *Driver, Feet, Out.SeamVelocity, Out);
			if (Config.bPublishForecast)
			{
				FTheatreJumpArcForecast F;
				F.Arc = Plan.Arc;
				F.ElapsedSeconds = static_cast<double>(K) * Plan.Dt;
				F.ExitSpeedCmS = Config.ExitSpeedCmS;
				F.PostLandTravelCm = Config.PostLandTravelCm;
				P->SetJumpArcForecast(F);
			}
			return true;
		}

		// TOUCHDOWN (step N): the seam back to the pawn's own (OnGround), the landing pulse, the driver takes the root back WITHOUT a
		// velocity reset - its stored planar velocity is the walk's, so it walks on from the landing.
		bAirborne = false;
		bLanded = true;
		Out.bTouchdown = true;
		FHitResult GHit;
		Out.bGroundHit = TraceJumpGround(*P, *Driver, Feet, Feet.Z, LowestPlannedZ, Ignored, GHit);
		Out.Ground = Out.bGroundHit ? FVector(GHit.ImpactPoint) : Plan.Arc.LandingFeet;
		if (Out.bGroundHit)
		{
			LastHit = GHit;
		}
		if (P->GetAnimStateOverride().Mode == Config.SeamMode)
		{
			P->ClearAnimStateOverride();
		}
		if (Config.bPublishForecast)
		{
			P->ClearJumpArcForecast();
		}
		if (Config.bLandingPulse)
		{
			P->SetAnimLanding(true, Out.SeamVelocity);
			bPulseOn = true;
		}
		TheatreRouteMontage::HandRootToDriver(*Driver, /*bStopMovement=*/false);
		return true;
	}

	void FJumpOwner::EndLandingPulse()
	{
		ATheatreCharacterProxy* P = Proxy.Get();
		if (bPulseOn && P)
		{
			P->SetAnimLanding(false, P->GetAnimLandVelocity());
		}
		bPulseOn = false;
	}

	void FJumpOwner::Abort()
	{
		ATheatreCharacterProxy* P = Proxy.Get();
		if (P)
		{
			if (bAirborne)
			{
				if (P->GetAnimStateOverride().Mode == Config.SeamMode)
				{
					P->ClearAnimStateOverride();
				}
				P->ClearJumpArcForecast();
				P->ClearAnimLanding();
				if (UTheatreNavDriverComponent* Driver = P->GetNavDriver())
				{
					TheatreRouteMontage::HandRootToDriver(*Driver, /*bStopMovement=*/true);
				}
			}
			else if (bPulseOn)
			{
				P->SetAnimLanding(false, P->GetAnimLandVelocity());
			}
		}
		bAirborne = false;
		bPulseOn = false;
		Proxy.Reset();
	}

	const FHitResult* FJumpOwner::GetLastGroundHit() const
	{
		return LastHit.IsSet() ? &LastHit.GetValue() : nullptr;
	}
}
