// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteDetect.h"

// Pure (see the header). Nothing here reads a CVar, a clock or a world.

namespace TheatreRouteDetect
{
	namespace RC = TheatreRouteCrossing;

	namespace
	{
		FString DetectLastSegment(const FString& PrimPath)
		{
			int32 Slash = INDEX_NONE;
			return PrimPath.FindLastChar(TEXT('/'), Slash) ? PrimPath.Mid(Slash + 1) : PrimPath;
		}

		bool DetectInsideFootprint(const RC::FObstacleBox& Box, const FVector& World)
		{
			const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(World);
			return FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y;
		}
	}

	const TCHAR* LexToString(EClimbClass Class)
	{
		switch (Class)
		{
		case EClimbClass::None: return TEXT("none");
		case EClimbClass::Step: return TEXT("step");
		case EClimbClass::Mantle: return TEXT("mantle");
		case EClimbClass::Climb: return TEXT("climb");
		}
		return TEXT("none");
	}

	bool ParseClimbClass(const FString& Text, EClimbClass& Out)
	{
		for (EClimbClass C : { EClimbClass::None, EClimbClass::Step, EClimbClass::Mantle, EClimbClass::Climb })
		{
			if (Text.Equals(LexToString(C), ESearchCase::IgnoreCase))
			{
				Out = C;
				return true;
			}
		}
		return false;
	}

	EClimbClass ClassifyRise(double RiseCm, const TOptional<EClimbClass>& Previous, bool* bOutHeld)
	{
		// The plain edges: < 45 a step, 45 .. 150 (inclusive) a mantle, above 150 a climb.
		const EClimbClass Plain = RiseCm < GStepUpCm ? EClimbClass::Step
			: (RiseCm <= GMantleClimbSplitCm ? EClimbClass::Mantle : EClimbClass::Climb);
		EClimbClass Out = Plain;
		if (Previous.IsSet())
		{
			// Inside a band, a previous decision on EITHER side of that edge is kept (and only those two classes).
			const EClimbClass P = *Previous;
			if (FMath::Abs(RiseCm - GStepUpCm) <= GHysteresisCm && (P == EClimbClass::Step || P == EClimbClass::Mantle))
			{
				Out = P;
			}
			else if (FMath::Abs(RiseCm - GMantleClimbSplitCm) <= GHysteresisCm && (P == EClimbClass::Mantle || P == EClimbClass::Climb))
			{
				Out = P;
			}
		}
		if (bOutHeld)
		{
			*bOutHeld = Out != Plain;
		}
		return Out;
	}

	const TCHAR* LexToString(ELegProfile Profile)
	{
		switch (Profile)
		{
		case ELegProfile::Unknown: return TEXT("unknown");
		case ELegProfile::SameSurface: return TEXT("same_surface");
		case ELegProfile::RisesFirst: return TEXT("rises_first");
		case ELegProfile::DipsFirst: return TEXT("dips_first");
		}
		return TEXT("unknown");
	}

	ELegProfile ClassifyLegProfile(double StartSurfaceZ, TConstArrayView<TOptional<double>> GroundAlong)
	{
		if (GroundAlong.Num() == 0)
		{
			return ELegProfile::Unknown;
		}
		for (const TOptional<double>& Ground : GroundAlong)
		{
			if (!Ground.IsSet() || *Ground <= StartSurfaceZ - GStepUpCm)
			{
				return ELegProfile::DipsFirst; // nothing under the line, or down off the top first: a gap before anything else
			}
			if (*Ground >= StartSurfaceZ + GStepUpCm)
			{
				return ELegProfile::RisesFirst;
			}
		}
		return ELegProfile::SameSurface;
	}

	bool LegStartsOnTop(const FClimbProbe& MarkProbe, bool bMarkIsPassThrough)
	{
		return !MarkProbe.bReachable && MarkProbe.SurfaceZ.IsSet() && !bMarkIsPassThrough;
	}

	namespace
	{
		/** The obstacle's side face toward a point (where a character coming from there meets the obstacle). */
		void DetectFaceToward(FClimbDetection& D, const FClimbProbe& Probe, const FVector& Point)
		{
			if (!Probe.ObstacleBox.IsSet())
			{
				return;
			}
			const RC::FObstacleBox& Box = *Probe.ObstacleBox;
			const FVector Toward(Point.X - Probe.Mark.X, Point.Y - Probe.Mark.Y, 0.0);
			const FVector Local = Box.BoxToWorld.GetRotation().UnrotateVector(Toward);
			const double Hx = FMath::Max(Box.HalfExtentCm.X, UE_KINDA_SMALL_NUMBER);
			const double Hy = FMath::Max(Box.HalfExtentCm.Y, UE_KINDA_SMALL_NUMBER);
			D.FaceAxis = FMath::Abs(Local.X) / Hx >= FMath::Abs(Local.Y) / Hy ? 0 : 1;
			D.FaceSign = Local[D.FaceAxis] < 0.0 ? -1 : 1;
			const FVector LocalNormal = D.FaceAxis == 0 ? FVector(double(D.FaceSign), 0.0, 0.0) : FVector(0.0, double(D.FaceSign), 0.0);
			const FVector N = Box.BoxToWorld.TransformVectorNoScale(LocalNormal);
			D.FaceNormal = FVector(N.X, N.Y, 0.0).GetSafeNormal();
		}
	}

	FClimbDetection DetectClimb(const FClimbProbe& Probe, const TOptional<EClimbClass>& Previous, const FString& PreviousObstaclePath)
	{
		FClimbDetection D;
		D.ObstaclePath = Probe.ObstaclePath;
		const FString Obstacle = Probe.ObstaclePath.IsEmpty() ? FString(TEXT("an obstacle")) : DetectLastSegment(Probe.ObstaclePath);
		if (!Probe.SurfaceZ.IsSet())
		{
			D.Reason = TEXT("no stage surface under the mark - nothing to climb onto");
			return D;
		}
		double Rise = 0.0;
		if (Probe.FromTop.IsSet())
		{
			// Doc 91 step 1: the leg starts on a top - judge the mark from THAT top (lead 2026-10-14: climb "from wherever i want").
			const FLegFromTop& Top = *Probe.FromTop;
			D.bFromTop = true;
			if (Top.bJoined)
			{
				D.Reason = TEXT("the mark is joined to the top the leg starts on (a walkable path from the mark before) - walked");
				return D;
			}
			if (Top.Profile == ELegProfile::SameSurface)
			{
				// Not joined (no navmesh left on the top): the stitch walks it straight - but only on ONE prim's top, and only when the
				// every-mark navmesh was built (review fix 4: two abutting tops, or a failed build, must never be walked through a wall).
				D.bWalkStraightOnTop = Top.bEveryMarkNavOk && !Top.StartObstaclePath.IsEmpty() && Top.StartObstaclePath == Probe.ObstaclePath;
				D.Reason = FString::Printf(TEXT("the mark is on the same top as the mark before (the ground along the leg never leaves it by %.0f cm) - walked straight on the top"),
					GStepUpCm);
				return D;
			}
			Rise = *Probe.SurfaceZ - RC::HeightReferenceZ(Top.StartSurfaceZ);
			D.RiseCm = Rise;
			if (Top.Profile != ELegProfile::RisesFirst)
			{
				// Down, level across a gap, or up across a gap: not a climb - the jump decision (DetectJump) owns this leg (doc 91).
				D.Reason = Top.Profile == ELegProfile::DipsFirst
					? FString::Printf(TEXT("the mark is %.0f cm %s the top the leg starts on and the ground drops away between them - not a climb: the jump decision owns this leg"),
						FMath::Abs(Rise), Rise >= 0.0 ? TEXT("above") : TEXT("below"))
					: FString(TEXT("the ground along the leg from the top it starts on could not be read - nothing automatic"));
				return D;
			}
			// The face toward the mark before (where the character coming along the top meets the obstacle).
			DetectFaceToward(D, Probe, Top.Start);
		}
		else
		{
			if (Probe.bReachable)
			{
				D.Reason = TEXT("the mark is reachable on the walkable surface - walked");
				return D;
			}
			if (!Probe.NearestWalkable.IsSet())
			{
				D.Reason = FString::Printf(TEXT("the mark is off the walkable surface and nothing walkable lies below it within %.0f cm - no climb inferred"),
					GNearWalkableSearchCm);
				return D;
			}
			// The leg starts on START's walkable surface: the walkable point below the mark is the surface it takes off from.
			Rise = *Probe.SurfaceZ - RC::HeightReferenceZ(Probe.NearestWalkable->Z);
			D.RiseCm = Rise;
			// The face toward the nearest walkable point (where a character standing on the ground would meet the obstacle).
			DetectFaceToward(D, Probe, *Probe.NearestWalkable);
		}

		// Hysteresis only against a previous decision for the SAME obstacle (a different obstacle is a new decision).
		const TOptional<EClimbClass> Prev = (Previous.IsSet() && PreviousObstaclePath == Probe.ObstaclePath) ? Previous : TOptional<EClimbClass>();
		D.Class = ClassifyRise(Rise, Prev, &D.bHysteresisHeld);
		const FString Held = D.bHysteresisHeld ? FString::Printf(TEXT(" (kept from the previous decision: within %.0f cm of an edge)"), GHysteresisCm) : FString();
		if (D.Class == EClimbClass::Step)
		{
			D.Reason = FString::Printf(TEXT("the mark is %.0f cm up%s - a step, walked%s"), Rise,
				D.bFromTop ? TEXT(" from the top the leg starts on") : TEXT(""), *Held);
			return D;
		}
		D.bNeeded = true;
		D.Reason = D.bFromTop
			? FString::Printf(TEXT("the mark is up on %s, %.0f cm above the top the leg starts on: %s from that top (automatic)%s"),
				*Obstacle, Rise, LexToString(D.Class), *Held)
			: FString::Printf(TEXT("the mark is up on %s, %.0f cm above the walkable ground beside it: %s (automatic)%s"),
				*Obstacle, Rise, LexToString(D.Class), *Held);
		if (D.Class == EClimbClass::Climb && Rise > GClimbGuideMaxCm)
		{
			D.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm up - taller than a climb is made for (~%.0f cm): it still plays the climb; expect the hands to reach for the ledge and the body to stretch"),
				*Obstacle, Rise, GClimbGuideMaxCm));
		}
		if (Probe.ObstaclePath.IsEmpty() || !Probe.ObstacleBox.IsSet())
		{
			D.Warnings.Add(TEXT("no obstacle prim with measurable bounds could be found under the mark - the climb cannot be placed"));
		}
		return D;
	}

	FJumpDetection DetectJump(const FVector& Start, double StartSurfaceZ, const FVector& Mark, double MarkSurfaceZ,
		const RC::FGroundQuery& GroundAt)
	{
		FJumpDetection J;
		J.Start = FVector(Start.X, Start.Y, StartSurfaceZ);
		J.StartSurfaceZ = StartSurfaceZ;
		J.Mark = FVector(Mark.X, Mark.Y, MarkSurfaceZ);
		J.MarkSurfaceZ = MarkSurfaceZ;
		J.DropCm = StartSurfaceZ - MarkSurfaceZ;
		const FVector Line(Mark.X - Start.X, Mark.Y - Start.Y, 0.0);
		J.LegLengthCm = Line.Size();
		if (J.LegLengthCm < 1.0 || !GroundAt)
		{
			J.Reason = TEXT("the mark is where the leg starts - nothing to jump");
			return J;
		}
		J.Direction = Line / J.LegLengthCm;
		auto At = [&J](double S) { return J.Start + J.Direction * S; };
		auto Ground = [&](double S) { return GroundAt(At(S)); };
		// "Left the start's surface" and "back on the mark's surface" - the two predicates the edges are refined on.
		auto Departed = [&](double S)
		{
			const TOptional<double> G = Ground(S);
			return !G.IsSet() || FMath::Abs(*G - StartSurfaceZ) >= GStepUpCm;
		};
		auto OnMarkSurface = [&](double S)
		{
			const TOptional<double> G = Ground(S);
			return G.IsSet() && FMath::Abs(*G - MarkSurfaceZ) < GStepUpCm;
		};
		// Halving between Lo (predicate false) and Hi (true): the last false point and the first true one, GJumpEdgeRefineCm apart.
		auto Refine = [](double Lo, double Hi, const TFunctionRef<bool(double)>& Pred, double& OutLo, double& OutHi)
		{
			while (Hi - Lo > GJumpEdgeRefineCm)
			{
				const double Mid = 0.5 * (Lo + Hi);
				(Pred(Mid) ? Hi : Lo) = Mid;
			}
			OutLo = Lo;
			OutHi = Hi;
		};

		const int32 Steps = FMath::Max(1, FMath::CeilToInt32(J.LegLengthCm / GLegProfileStepCm));
		const double Step = J.LegLengthCm / double(Steps);
		int32 First = INDEX_NONE;
		for (int32 I = 0; I <= Steps; ++I)
		{
			if (Departed(I * Step))
			{
				First = I;
				break;
			}
		}
		if (First == INDEX_NONE)
		{
			J.Reason = TEXT("the ground along the leg never leaves the surface it starts on - walked");
			return J;
		}
		if (First == 0)
		{
			J.Reason = TEXT("the stage ground under the leg's start is not where it stands - nothing decided");
			return J;
		}
		const TOptional<double> FirstGround = Ground(First * Step);
		if (FirstGround.IsSet() && *FirstGround >= StartSurfaceZ + GStepUpCm)
		{
			J.Reason = TEXT("the ground rises onto something before it drops away - a climb from the top, not a jump");
			return J;
		}
		double EdgeLo = 0.0, EdgeHi = 0.0;
		Refine((First - 1) * Step, First * Step, Departed, EdgeLo, EdgeHi);
		J.TakeOffEdgeCm = EdgeLo;
		J.TakeOffEdge = FVector(At(EdgeLo).X, At(EdgeLo).Y, StartSurfaceZ);

		if (MarkSurfaceZ >= StartSurfaceZ + GStepUpCm)
		{
			J.Decision = EJumpDecision::NotOffered;
			J.Code = JumpCodes::JumpUpNotOffered;
			J.Reason = FString::Printf(TEXT("the mark is %.0f cm higher than where the leg starts, across a gap - jumping up is not offered: move the mark"),
				MarkSurfaceZ - StartSurfaceZ);
			return J;
		}
		// The landing edge: the first point at or after the take-off edge's far side back within a step of the mark's surface.
		int32 Back = INDEX_NONE;
		for (int32 I = First; I <= Steps; ++I)
		{
			if (OnMarkSurface(I * Step))
			{
				Back = I;
				break;
			}
		}
		if (Back == INDEX_NONE)
		{
			J.Decision = EJumpDecision::NotOffered;
			J.Code = JumpCodes::JumpNoLanding;
			J.Reason = TEXT("there is no ground at the mark's height between the take-off edge and the mark to land on");
			return J;
		}
		if (Back == First)
		{
			// The sample past the take-off edge is already the mark's surface (a step off onto lower ground): refine on the mark's side.
			double Lo = 0.0, Hi = 0.0;
			Refine(EdgeLo, First * Step, OnMarkSurface, Lo, Hi);
			J.LandingEdgeCm = Hi;
		}
		else
		{
			double Lo = 0.0, Hi = 0.0;
			Refine((Back - 1) * Step, Back * Step, OnMarkSurface, Lo, Hi);
			J.LandingEdgeCm = Hi;
		}
		J.LandingEdge = FVector(At(J.LandingEdgeCm).X, At(J.LandingEdgeCm).Y, MarkSurfaceZ);
		J.GapCm = J.LandingEdgeCm - J.TakeOffEdgeCm;
		J.Decision = EJumpDecision::Jump;
		J.Reason = J.DropCm >= GStepUpCm
			? FString::Printf(TEXT("the leg drops %.0f cm off the surface it starts on (no walkable way down) - a jump down (automatic)"), J.DropCm)
			: FString::Printf(TEXT("a %.0f cm gap between the surface the leg starts on and the mark's (no walk-around) - a jump across (automatic)"), J.GapCm);
		return J;
	}

	FString ClimbFingerprint(const FClimbDetection& D)
	{
		if (!D.bNeeded)
		{
			return TEXT("none");
		}
		return FString::Printf(TEXT("%s|%s|rise=%d"), LexToString(D.Class), *D.ObstaclePath,
			D.RiseCm.IsSet() ? FMath::RoundToInt32(*D.RiseCm) : -1);
	}

	FVaultSuggestion DetectVault(int32 ToMarkIndex, const FVector& From, const FVector& To, TConstArrayView<FLineObstacle> Obstacles, double WalkedCm)
	{
		FVaultSuggestion S;
		S.ToMarkIndex = ToMarkIndex;
		const FVector Line(To.X - From.X, To.Y - From.Y, 0.0);
		S.StraightCm = Line.Size();
		S.WalkedCm = WalkedCm;
		if (S.StraightCm < 1.0)
		{
			return S;
		}

		struct FHit
		{
			int32 Index;
			double Enter;
			double DepthCm;
		};
		TArray<FHit> Hits;
		for (int32 I = 0; I < Obstacles.Num(); ++I)
		{
			const RC::FObstacleBox& Box = Obstacles[I].Box;
			if (DetectInsideFootprint(Box, From) || DetectInsideFootprint(Box, To))
			{
				continue; // a mark on the obstacle: a climb / a pass-through mark, not a vault in the way
			}
			const FVector A = Box.BoxToWorld.InverseTransformPositionNoScale(From);
			const FVector B = Box.BoxToWorld.InverseTransformPositionNoScale(To);
			const FVector D(B.X - A.X, B.Y - A.Y, 0.0);
			double Enter = 0.0, Exit = 1.0;
			bool bMiss = false;
			for (int32 Axis = 0; Axis < 2 && !bMiss; ++Axis)
			{
				const double H = Box.HalfExtentCm[Axis];
				if (FMath::Abs(D[Axis]) < 1e-9)
				{
					bMiss = FMath::Abs(A[Axis]) >= H;
					continue;
				}
				double T0 = (-H - A[Axis]) / D[Axis];
				double T1 = (H - A[Axis]) / D[Axis];
				if (T0 > T1)
				{
					Swap(T0, T1);
				}
				Enter = FMath::Max(Enter, T0);
				Exit = FMath::Min(Exit, T1);
				bMiss = Enter >= Exit;
			}
			if (!bMiss)
			{
				Hits.Add({ I, Enter, (Exit - Enter) * S.StraightCm });
			}
		}
		Hits.Sort([](const FHit& L, const FHit& R) { return L.Enter < R.Enter || (L.Enter == R.Enter && L.Index < R.Index); });

		const double MinH = RC::GVaultGuideMinHeightCm - GVaultSuggestMarginCm;
		const double MaxH = RC::GVaultGuideMaxHeightCm + GVaultSuggestMarginCm;
		const double MaxD = RC::GVaultGuideMaxDepthCm + GVaultSuggestMarginCm;
		for (int32 K = 0; K < Hits.Num(); ++K)
		{
			const FLineObstacle& O = Obstacles[Hits[K].Index];
			const double Height = O.Box.BoxToWorld.GetLocation().Z + O.Box.HalfExtentCm.Z - O.GroundZ;
			const double Depth = Hits[K].DepthCm;
			const FString Name = DetectLastSegment(O.Path);
			FString Why;
			if (Height < MinH)
			{
				Why = FString::Printf(TEXT("%s is %.0f cm tall - low enough to step or walk round, not a vault (%.0f-%.0f cm)"), *Name, Height, MinH, MaxH);
			}
			else if (Height > MaxH)
			{
				Why = FString::Printf(TEXT("%s is %.0f cm tall - too tall to vault (%.0f-%.0f cm)"), *Name, Height, MinH, MaxH);
			}
			else if (Depth > MaxD)
			{
				Why = FString::Printf(TEXT("%s is %.0f cm deep along the leg - too deep to vault (up to %.0f cm)"), *Name, Depth, MaxD);
			}
			if (!Why.IsEmpty() || S.bSuggested)
			{
				S.Rejected.Add(Why.IsEmpty() ? FString::Printf(TEXT("%s: further along the leg than the suggested obstacle"), *Name) : Why);
				if (K == 0)
				{
					// The FIRST obstacle in the way decides: vaulting a later one would not get past this one.
					for (int32 R = 1; R < Hits.Num(); ++R)
					{
						S.Rejected.Add(FString::Printf(TEXT("%s: behind %s on the leg"), *DetectLastSegment(Obstacles[Hits[R].Index].Path), *Name));
					}
					return S;
				}
				continue;
			}
			S.bSuggested = true;
			S.ObstaclePath = O.Path;
			S.HeightCm = Height;
			S.DepthCm = Depth;
			S.DetourCm = WalkedCm >= 0.0 ? FMath::Max(0.0, WalkedCm - S.StraightCm) : -1.0;
			S.Text = WalkedCm >= 0.0
				? FString::Printf(TEXT("vault available (%s in the way, %.0f cm tall, %.0f cm deep; walking around adds %.0f cm)"), *Name, Height, Depth, S.DetourCm)
				: FString::Printf(TEXT("vault available (%s in the way, %.0f cm tall, %.0f cm deep)"), *Name, Height, Depth);
		}
		return S;
	}
}
