// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreFightMath.h"

namespace TheatreFight
{
	namespace
	{
		// Unique names: anonymous namespaces merge across a unity blob.
		double FightWrapDeg(double Deg)
		{
			double W = FMath::Fmod(Deg, 360.0);
			if (W <= -180.0)
			{
				W += 360.0;
			}
			else if (W > 180.0)
			{
				W -= 360.0;
			}
			return W;
		}

		bool FightIsUnitScale(const FTransform& T)
		{
			return T.GetScale3D().Equals(FVector::OneVector, 1e-4);
		}

		/** Rotates a planar-or-not vector by a yaw only (the feet frame's rotation). */
		FVector FightRotateByYaw(const FVector& V, double YawDeg)
		{
			// Exact sin / cos (FRotator::RotateVector goes through FMath::SinCos's polynomial, ~1e-7 off: 0.008 mm at 80 cm - harmless on
			// stage, but it made a pose and its inverse disagree past the tests' 1e-9). UE yaw: + turns +X toward +Y.
			const double R = FMath::DegreesToRadians(YawDeg);
			const double C = FMath::Cos(R);
			const double S = FMath::Sin(R);
			return FVector(C * V.X - S * V.Y, S * V.X + C * V.Y, V.Z);
		}
	}

	const TCHAR* LexToString(EPairOffsetModel Model)
	{
		switch (Model)
		{
		case EPairOffsetModel::Gasp:  return TEXT("gasp");
		case EPairOffsetModel::Track: return TEXT("track");
		}
		return TEXT("?");
	}

	bool ParsePairOffsetModel(const FString& In, EPairOffsetModel& Out)
	{
		if (In.Equals(TEXT("gasp"), ESearchCase::IgnoreCase))  { Out = EPairOffsetModel::Gasp;  return true; }
		if (In.Equals(TEXT("track"), ESearchCase::IgnoreCase)) { Out = EPairOffsetModel::Track; return true; }
		return false;
	}

	bool ComputePairOffset(const FPairRoleClip& Attacker, const FPairRoleClip& Victim, const FTransform& MeshToActor, EPairOffsetModel Model,
		FPairOffset& Out, FString& OutError)
	{
		Out = FPairOffset();
		const struct { const TCHAR* Name; const FTransform* T; } Checks[] = {
			{ TEXT("attacker Origin"), &Attacker.Origin }, { TEXT("attacker root at start"), &Attacker.RootAtStart }, { TEXT("attacker root lock"), &Attacker.RootLock },
			{ TEXT("victim Origin"), &Victim.Origin }, { TEXT("victim root at start"), &Victim.RootAtStart }, { TEXT("victim root lock"), &Victim.RootLock },
			{ TEXT("mesh-to-actor"), &MeshToActor } };
		for (const auto& C : Checks)
		{
			if (!FightIsUnitScale(*C.T))
			{
				OutError = FString::Printf(TEXT("%s has scale %s, not 1 - a scaled root changes what every cm means"), C.Name, *C.T->GetScale3D().ToCompactString());
				return false;
			}
		}

		// root(role) per the model (see EPairOffsetModel).
		const FTransform RootA = Model == EPairOffsetModel::Gasp ? Attacker.Origin : Attacker.RootAtStart * Attacker.Origin;
		const FTransform RootV = Model == EPairOffsetModel::Gasp ? Victim.Origin : Victim.RootAtStart * Victim.Origin;

		// Actor(role) in the common frame G = MeshToActor^-1 * RootLock^-1 * root(role)  (UE order: left applies first).
		const FTransform ActorA = MeshToActor.Inverse() * Attacker.RootLock.Inverse() * RootA;
		const FTransform ActorV = MeshToActor.Inverse() * Victim.RootLock.Inverse() * RootV;
		const FTransform Rel = ActorA * ActorV.Inverse(); // the attacker's actor expressed in the victim's actor frame

		const FQuat Q = Rel.GetRotation().GetNormalized();
		const double UpZ = FMath::Clamp(Q.GetUpVector().Z, -1.0, 1.0);
		Out.TiltDeg = FMath::RadiansToDegrees(FMath::Acos(UpZ));
		Out.YawDeg = FightWrapDeg(Q.Rotator().Yaw);
		Out.AttackerInVictimCm = Rel.GetTranslation();
		return true;
	}

	void OffsetDifference(const FPairOffset& A, const FPairOffset& B, double& OutCm, double& OutDeg)
	{
		OutCm = FVector::Dist2D(A.AttackerInVictimCm, B.AttackerInVictimCm);
		OutDeg = FMath::Abs(FightWrapDeg(A.YawDeg - B.YawDeg));
	}

	FContactPose AttackerPoseFromVictim(const FContactPose& Victim, const FPairOffset& Offset)
	{
		FContactPose A;
		A.FeetCm = Victim.FeetCm + FightRotateByYaw(Offset.AttackerInVictimCm, Victim.YawDeg);
		A.YawDeg = FightWrapDeg(Victim.YawDeg + Offset.YawDeg);
		return A;
	}

	FContactPose VictimPoseFromAttacker(const FContactPose& Attacker, const FPairOffset& Offset)
	{
		FContactPose V;
		V.YawDeg = FightWrapDeg(Attacker.YawDeg - Offset.YawDeg);
		V.FeetCm = Attacker.FeetCm - FightRotateByYaw(Offset.AttackerInVictimCm, V.YawDeg);
		return V;
	}

	void PoseDifference(const FContactPose& A, const FContactPose& B, double& OutCm, double& OutDeg)
	{
		OutCm = FVector::Dist2D(A.FeetCm, B.FeetCm);
		OutDeg = FMath::Abs(FightWrapDeg(A.YawDeg - B.YawDeg));
	}

	FContactPose ComposeRootMotion(const FContactPose& Start, const FTransform& RootMotionCs, const FTransform& MeshToActor)
	{
		const FQuat MeshRot = MeshToActor.GetRotation();
		// Actor frame: the component-space delta rotated by the mesh's relative rotation; world: rotated again by the start yaw.
		const FVector DeltaActor = MeshRot.RotateVector(RootMotionCs.GetTranslation());
		const FQuat DeltaRotActor = MeshRot * RootMotionCs.GetRotation() * MeshRot.Inverse();
		FContactPose Out;
		Out.FeetCm = Start.FeetCm + FightRotateByYaw(DeltaActor, Start.YawDeg);
		Out.YawDeg = FightWrapDeg(Start.YawDeg + DeltaRotActor.Rotator().Yaw);
		return Out;
	}

	TOptional<double> YawToward(const FVector& From, const FVector& To)
	{
		const FVector D = To - From;
		if (FMath::Square(D.X) + FMath::Square(D.Y) < 1.0)
		{
			return TOptional<double>();
		}
		return FightWrapDeg(FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)));
	}

	const TCHAR* LexToString(EPairDirection Direction)
	{
		switch (Direction)
		{
		case EPairDirection::Front: return TEXT("front");
		case EPairDirection::Right: return TEXT("right");
		case EPairDirection::Back:  return TEXT("back");
		case EPairDirection::Left:  return TEXT("left");
		}
		return TEXT("?");
	}

	bool ParsePairDirection(const FString& In, EPairDirection& Out)
	{
		const FString S = In.TrimStartAndEnd();
		if (S.Equals(TEXT("front"), ESearchCase::IgnoreCase) || S.Equals(TEXT("F"), ESearchCase::IgnoreCase)) { Out = EPairDirection::Front; return true; }
		if (S.Equals(TEXT("back"), ESearchCase::IgnoreCase)  || S.Equals(TEXT("B"), ESearchCase::IgnoreCase)) { Out = EPairDirection::Back;  return true; }
		if (S.Equals(TEXT("left"), ESearchCase::IgnoreCase)  || S.Equals(TEXT("L"), ESearchCase::IgnoreCase)) { Out = EPairDirection::Left;  return true; }
		if (S.Equals(TEXT("right"), ESearchCase::IgnoreCase) || S.Equals(TEXT("R"), ESearchCase::IgnoreCase)) { Out = EPairDirection::Right; return true; }
		return false;
	}

	EPairDirection ClassifyDirection(const FPairOffset& Offset, double* OutAngleDeg)
	{
		const FVector& P = Offset.AttackerInVictimCm;
		const double Angle = (FMath::IsNearlyZero(P.X) && FMath::IsNearlyZero(P.Y)) ? 0.0 : FMath::RadiansToDegrees(FMath::Atan2(P.Y, P.X));
		if (OutAngleDeg)
		{
			*OutAngleDeg = Angle;
		}
		const double A = FMath::Abs(Angle);
		if (A <= 45.0)
		{
			return EPairDirection::Front;
		}
		if (A >= 135.0)
		{
			return EPairDirection::Back;
		}
		return Angle > 0.0 ? EPairDirection::Right : EPairDirection::Left; // UE: +Y = right
	}

	int32 SecondsToStep(double Seconds, double Dt)
	{
		if (!(Dt > 0.0) || !FMath::IsFinite(Seconds))
		{
			return INDEX_NONE;
		}
		return FMath::RoundToInt(Seconds / Dt);
	}

	double StepToSeconds(int32 Step, double Dt)
	{
		return Step * Dt; // the bake's own expression (RouteTimingRow: ArriveStep * Dt)
	}

	FPinnedStart PinFollowerStart(int32 LeaderPlayStep, int32 FollowerReadyStep, double Dt)
	{
		FPinnedStart P;
		P.PlayStep = LeaderPlayStep;
		const int32 Gap = LeaderPlayStep - FollowerReadyStep;
		if (Gap < 0)
		{
			P.bLate = true;
			P.LateSteps = -Gap;
			P.LateSeconds = P.LateSteps * Dt;
		}
		else
		{
			P.HoldSteps = Gap;
			P.HoldSeconds = Gap * Dt;
		}
		return P;
	}

	TheatreGenAnimSolver::FGaitRow SlowdownFloorRow(const TheatreGenAnimSolver::FGaitTable& Gaits, int32 ExplicitGaitIndex)
	{
		if (ExplicitGaitIndex <= 0 || ExplicitGaitIndex > 2)
		{
			return Gaits.Rows[0]; // auto or walk: "never below a walk" (lead)
		}
		TheatreGenAnimSolver::FGaitRow Row = Gaits.Rows[ExplicitGaitIndex];
		Row.NominalCruiseCmS = ExplicitGaitIndex == 1 ? Gaits.RunFromCmS : Gaits.SprintFromCmS; // MINE: the explicit gait's band edge
		return Row;
	}

	FDepartureStop FindDepartureStop(const TArray<FDepartureMarkInfo>& Marks, int32 ContactMark, bool bMovingStart)
	{
		FDepartureStop Out;
		if (ContactMark <= 0 || ContactMark > Marks.Num())
		{
			Out.WhyNone = TEXT("the attacker has no route before its takedown");
			return Out;
		}
		for (int32 J = ContactMark - 1; J >= 0; --J)
		{
			const FDepartureMarkInfo& M = Marks[J];
			if (J == 0)
			{
				if (bMovingStart)
				{
					Out.WhyNone = TEXT("the attacker's take starts moving, so there is no START to wait at");
					return Out;
				}
				Out.MarkIndex = 0;
			}
			else if (M.bCanHold)
			{
				Out.MarkIndex = J;
			}
			else if (M.bSynced)
			{
				Out.WhyNone = FString::Printf(TEXT("the pass-through mark %s arrives with another character, and leaving earlier marks later would break that"), *M.Name);
				return Out;
			}
			else
			{
				continue; // a pass-through mark cannot wait: look further back
			}
			Out.Name = M.Name;
			Out.bElastic = M.bElastic;
			return Out;
		}
		Out.WhyNone = TEXT("no mark before the takedown can wait");
		return Out;
	}

	double ArrivalTrimCapacitySec(double LegLengthCm, double LegStartSpeedCmS, double TravelSec, const TheatreGenAnimSolver::FGaitRow& WalkRow)
	{
		const double TrimCruise = GArrivalTrimFloorFrac * WalkRow.NominalCruiseCmS;
		if (!(LegLengthCm > 0.0) || !(TrimCruise > 0.0))
		{
			return 0.0;
		}
		double Peak = 0.0;
		const double V0 = FMath::Clamp(LegStartSpeedCmS, 0.0, TrimCruise);
		const double Slowest = TheatreGenAnimSolver::SolveTrapezoidTimeSec(LegLengthCm, V0, 0.0, TrimCruise, WalkRow.StartAccelCmS2, WalkRow.StopDecelCmS2, Peak);
		return FMath::Max(0.0, Slowest - TravelSec);
	}

	FApproachPlan PlanApproach(const FApproachInput& In)
	{
		static constexpr double LateEpsSec = 1e-6;
		FApproachPlan P;
		P.TravelSec = In.NaturalTravelSec;
		P.SlowestTravelSec = In.NaturalTravelSec;

		const double Slack = In.LeaderClipStartSec - (In.ArriveSec + In.TurnSec);
		if (Slack < -LateEpsSec)
		{
			P.bLate = true;
			P.LateSec = -Slack;
			return P;
		}
		const double S = FMath::Max(0.0, Slack);

		const double Floor = In.FloorRow.NominalCruiseCmS;
		if (S <= 0.0)
		{
			// Exactly on time: nothing to slow, nothing to wait.
		}
		else if (!In.NoReplanReason.IsEmpty())
		{
			P.NoSlowReason = In.NoReplanReason;
		}
		else if (In.bLegTimeAuthored)
		{
			P.NoSlowReason = TEXT("the leg's time is set by the director");
		}
		else if (!(In.LegLengthCm > 0.0))
		{
			P.NoSlowReason = TEXT("the attacker does not walk to the contact spot");
		}
		else if (!(Floor > 0.0) || In.NaturalCruiseCmS <= Floor + 1e-6)
		{
			P.NoSlowReason = TEXT("the leg is already at the slowest allowed pace");
		}
		else
		{
			double Peak = 0.0;
			const double V0 = FMath::Clamp(In.LegStartSpeedCmS, 0.0, Floor);
			const double Slowest = TheatreGenAnimSolver::SolveTrapezoidTimeSec(In.LegLengthCm, V0, 0.0, Floor,
				In.FloorRow.StartAccelCmS2, In.FloorRow.StopDecelCmS2, Peak);
			if (Slowest > In.NaturalTravelSec)
			{
				P.SlowestTravelSec = Slowest;
				P.TravelSec = FMath::Min(In.NaturalTravelSec + S, Slowest);
				P.bSlowed = P.TravelSec > In.NaturalTravelSec;
			}
			else
			{
				P.NoSlowReason = TEXT("the leg is too short to be slower at the slowest allowed pace");
			}
		}
		// What the slow-down left. MINE (the trim): only a WALKED leg, authored or not - the trim corrects the simulation toward the
		// planned arrival, it never moves the arrival the plan promises.
		const double Rest = FMath::Max(0.0, In.NaturalTravelSec + S - P.TravelSec);
		const bool bWalks = In.ExplicitGaitIndex <= 0 && (P.bSlowed || In.LegGaitIndex == 0);
		P.TrimCapacitySec = bWalks ? ArrivalTrimCapacitySec(In.LegLengthCm, In.LegStartSpeedCmS, P.TravelSec, In.FloorRow) : 0.0;
		const bool bCanDepartLater = In.Departure.MarkIndex != INDEX_NONE && In.NoReplanReason.IsEmpty();
		if (bCanDepartLater)
		{
			P.TrimSec = FMath::Min(Rest, FMath::Min(GArrivalPlanMarginSeconds, P.TrimCapacitySec));
			P.DepartureDelaySec = Rest - P.TrimSec;
			if (P.DepartureDelaySec > LateEpsSec)
			{
				P.DepartureMarkIndex = In.Departure.MarkIndex;
				P.DepartureMarkName = In.Departure.Name;
				P.bDepartureElastic = In.Departure.bElastic;
			}
			else
			{
				P.DepartureDelaySec = 0.0;
			}
		}
		else
		{
			// The last resort: the trim takes what it can, the rest is stood at the contact mark.
			P.TrimSec = FMath::Min(Rest, P.TrimCapacitySec);
			P.WaitSec = Rest - P.TrimSec;
			if (P.WaitSec > LateEpsSec)
			{
				P.NoDepartureReason = !In.NoReplanReason.IsEmpty() ? In.NoReplanReason
					: !In.Departure.WhyNone.IsEmpty() ? In.Departure.WhyNone : FString(TEXT("no mark before the takedown can wait"));
			}
			else
			{
				P.WaitSec = 0.0;
			}
		}
		P.bContactWait = P.WaitSec > GArrivalOnTimeSeconds;
		return P;
	}

	FArrivalTrim PlanArrivalTrim(const FArrivalTrimInput& In)
	{
		FArrivalTrim Out;
		const double LegCruise = FMath::Max(0.0, In.LegCruiseCmS);
		Out.CruiseCmS = LegCruise;
		const double A = In.StopDecelCmS2;
		const double D = FMath::Max(0.0, In.RemainingCm);
		const double T = In.SecondsLeft;
		if (!(A > 0.0) || !(T > 0.0))
		{
			Out.bCannotMakeIt = D > 0.0;
			return Out;
		}
		if (D <= 0.0)
		{
			return Out; // on the mark: nothing to trim
		}
		const double Disc = T * T - 2.0 * D / A;
		if (Disc < 0.0)
		{
			Out.bCannotMakeIt = true; // even the best cruise (sqrt(2 a d)) needs longer than T
			return Out;
		}
		Out.RequiredCmS = A * (T - FMath::Sqrt(Disc));
		const double Floor = FMath::Min(FMath::Max(0.0, In.FloorCmS), LegCruise);
		Out.bAtFloor = Out.RequiredCmS < Floor;
		double Cruise = FMath::Clamp(Out.RequiredCmS, Floor, LegCruise);
		// No braking jerk: never command more than one step of the stop decel below the current speed (the leg cruise still caps it).
		if (In.Dt > 0.0 && Cruise < In.CurrentSpeedCmS)
		{
			Cruise = FMath::Max(Cruise, FMath::Min(LegCruise, In.CurrentSpeedCmS - A * In.Dt));
		}
		Out.CruiseCmS = Cruise;
		return Out;
	}

	int32 DepartureHoldSteps(int32 LeaveStep, double PlannedReadyAfterLeaveSec, int32 TargetReadyStep, double TrimCapacitySec, double Dt)
	{
		if (!(Dt > 0.0) || LeaveStep == INDEX_NONE || TargetReadyStep == INDEX_NONE || !FMath::IsFinite(PlannedReadyAfterLeaveSec))
		{
			return 0;
		}
		const int32 PredictedReady = LeaveStep + FMath::RoundToInt(FMath::Max(0.0, PlannedReadyAfterLeaveSec) / Dt);
		const int32 EarlySteps = TargetReadyStep - PredictedReady;
		const int32 CapacitySteps = FMath::FloorToInt(FMath::Max(0.0, TrimCapacitySec) / Dt + 1e-9);
		return FMath::Max(0, EarlySteps - CapacitySteps);
	}

	int32 ArrivalOnTimeSteps(double Dt)
	{
		if (!(Dt > 0.0))
		{
			return 0;
		}
		return FMath::FloorToInt(GArrivalOnTimeSeconds / Dt + 1e-9) + GArrivalTargetMarginSteps;
	}

	bool IsArrivalStandOnTime(int32 StoodSteps, double Dt)
	{
		return StoodSteps <= ArrivalOnTimeSteps(Dt);
	}

	double ApproachDistanceCm(double LegStraightCm)
	{
		return FMath::Clamp(0.5 * FMath::Max(0.0, LegStraightCm), GApproachMinCm, GApproachMaxCm);
	}

	FVector ApproachPointFor(const FVector& ContactCm, double YawDeg, double DistanceCm)
	{
		const double Rad = FMath::DegreesToRadians(YawDeg);
		return FVector(ContactCm.X - DistanceCm * FMath::Cos(Rad), ContactCm.Y - DistanceCm * FMath::Sin(Rad), ContactCm.Z);
	}

	double PlanarCornerDeg(const FVector& From, const FVector& Via, const FVector& To)
	{
		const FVector2D In(Via.X - From.X, Via.Y - From.Y);
		const FVector2D Out(To.X - Via.X, To.Y - Via.Y);
		const double LenIn = In.Size();
		const double LenOut = Out.Size();
		if (LenIn < 1e-3 || LenOut < 1e-3)
		{
			return 0.0;
		}
		const double Cos = FMath::Clamp((In.X * Out.X + In.Y * Out.Y) / (LenIn * LenOut), -1.0, 1.0);
		return FMath::RadiansToDegrees(FMath::Acos(Cos));
	}

	FStartCorrection PlanStartCorrection(const FContactPose& Actual, const FContactPose& Target, double ContactRealSeconds)
	{
		FStartCorrection C;
		C.DeltaCm = Target.FeetCm - Actual.FeetCm;
		C.DeltaYawDeg = FightWrapDeg(Target.YawDeg - Actual.YawDeg);
		C.DistanceCm = FVector::Dist2D(Target.FeetCm, Actual.FeetCm);
		if (C.DistanceCm > GStartCorrectionMaxCm || FMath::Abs(C.DeltaYawDeg) > GStartCorrectionMaxDeg)
		{
			C.bRefused = true;
			C.Why = FString::Printf(TEXT("the attacker stands %.1f cm / %.1f deg from its takedown spot when its clip starts; at most %.0f cm / %.0f deg can be corrected"),
				C.DistanceCm, FMath::Abs(C.DeltaYawDeg), GStartCorrectionMaxCm, GStartCorrectionMaxDeg);
		}
		else if (!(ContactRealSeconds > C.Seconds))
		{
			C.bRefused = true;
			C.Why = FString::Printf(TEXT("the first hit comes %.3f s into the clip, before the %.2f s start correction would finish"), ContactRealSeconds, C.Seconds);
		}
		return C;
	}

	double StartCorrectionFraction(const FStartCorrection& C, double TSinceStart)
	{
		if (!(C.Seconds > 0.0) || TSinceStart >= C.Seconds)
		{
			return 1.0;
		}
		return TSinceStart <= 0.0 ? 0.0 : TSinceStart / C.Seconds;
	}
}
