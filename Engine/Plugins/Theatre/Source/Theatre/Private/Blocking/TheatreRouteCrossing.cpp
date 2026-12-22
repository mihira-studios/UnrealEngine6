// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteCrossing.h"

// Pure geometry (see the header). Everything is computed in the obstacle's own frame (BoxToWorld^-1), where the footprint is the
// axis-aligned rectangle [-Hx, Hx] x [-Hy, Hy], then brought back to world space.

namespace TheatreRouteCrossing
{
	namespace
	{
		bool Fail(FCrossingGeometry& G, const TCHAR* Code, const FString& Reason)
		{
			G.bValid = false;
			G.Code = Code;
			G.Reason = Reason;
			return false;
		}

		FString Name(const FCrossingInput& In)
		{
			return In.ObstacleName.IsEmpty() ? FString(TEXT("the obstacle")) : In.ObstacleName;
		}

		FVector Horizontal(const FVector& V)
		{
			return FVector(V.X, V.Y, 0.0);
		}

		FVector ToLocal(const FObstacleBox& Box, const FVector& World)
		{
			return Box.BoxToWorld.InverseTransformPositionNoScale(World);
		}

		bool InsideFootprint(const FObstacleBox& Box, const FVector& Local, double MarginCm)
		{
			return FMath::Abs(Local.X) <= Box.HalfExtentCm.X - MarginCm && FMath::Abs(Local.Y) <= Box.HalfExtentCm.Y - MarginCm;
		}

		/** Outward normal of the side face (Axis, Sign) in world space, horizontal, unit. */
		FVector FaceNormalWorld(const FObstacleBox& Box, int32 Axis, int32 Sign)
		{
			const FVector Local = Axis == 0 ? FVector(double(Sign), 0.0, 0.0) : FVector(0.0, double(Sign), 0.0);
			return Horizontal(Box.BoxToWorld.TransformVectorNoScale(Local)).GetSafeNormal();
		}

		double AngleDeg(const FVector& A, const FVector& B)
		{
			const double C = FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0);
			return FMath::RadiansToDegrees(FMath::Acos(C));
		}

		/** Signed horizontal distance of P along the crossing direction, measured from the crossing point. */
		double AlongCross(const FCrossingGeometry& G, const FVector& P)
		{
			return FVector::DotProduct(Horizontal(P - G.CrossPoint), G.CrossDirection);
		}

		/** The footprint's slab interval of the horizontal line A + t D (box frame). False if the line misses the footprint. */
		bool SlabInterval(const FVector& A, const FVector& D, const FVector& H, double& OutEnter, int32& OutEnterAxis, double& OutExit, int32& OutExitAxis)
		{
			OutEnter = -UE_DOUBLE_BIG_NUMBER;
			OutExit = UE_DOUBLE_BIG_NUMBER;
			OutEnterAxis = OutExitAxis = INDEX_NONE;
			for (int32 Axis = 0; Axis < 2; ++Axis)
			{
				if (FMath::Abs(D[Axis]) < 1e-9)
				{
					if (FMath::Abs(A[Axis]) >= H[Axis])
					{
						return false; // parallel to this slab and outside it
					}
					continue;
				}
				double T0 = (-H[Axis] - A[Axis]) / D[Axis];
				double T1 = (H[Axis] - A[Axis]) / D[Axis];
				if (T0 > T1)
				{
					Swap(T0, T1);
				}
				if (T0 > OutEnter)
				{
					OutEnter = T0;
					OutEnterAxis = Axis;
				}
				if (T1 < OutExit)
				{
					OutExit = T1;
					OutExitAxis = Axis;
				}
			}
			return OutEnter < OutExit;
		}
	}

	bool ParseEventKind(const FString& Text, EEventKind& OutKind)
	{
		if (Text == TEXT("vault")) { OutKind = EEventKind::Vault; return true; }
		if (Text == TEXT("hurdle")) { OutKind = EEventKind::Hurdle; return true; }
		if (Text == TEXT("mantle")) { OutKind = EEventKind::Mantle; return true; }
		return false;
	}

	const TCHAR* EventKindName(EEventKind Kind)
	{
		switch (Kind)
		{
		case EEventKind::Vault: return TEXT("vault");
		case EEventKind::Hurdle: return TEXT("hurdle");
		case EEventKind::Mantle: return TEXT("mantle");
		}
		return TEXT("?");
	}

	const TCHAR* TraversalClassName(ETraversalClass Class)
	{
		switch (Class)
		{
		case ETraversalClass::Vault: return TEXT("vault");
		case ETraversalClass::Hurdle: return TEXT("hurdle");
		case ETraversalClass::Mantle: return TEXT("mantle");
		case ETraversalClass::Climb: return TEXT("climb");
		}
		return TEXT("?");
	}

	bool ParseTraversalClass(const FString& Text, ETraversalClass& OutClass)
	{
		for (ETraversalClass C : { ETraversalClass::Vault, ETraversalClass::Hurdle, ETraversalClass::Mantle, ETraversalClass::Climb })
		{
			if (Text == TraversalClassName(C))
			{
				OutClass = C;
				return true;
			}
		}
		return false;
	}

	bool EndsOnTop(ETraversalClass Class)
	{
		return Class == ETraversalClass::Mantle || Class == ETraversalClass::Climb;
	}

	bool ClassifyTraversal(EEventKind Kind, double HeightCm, ETraversalClass& OutClass, FString& OutWhyNot)
	{
		OutWhyNot.Reset();
		if (!(HeightCm > 0.0))
		{
			OutWhyNot = FString::Printf(TEXT("the obstacle's top is %.1f cm above the ground - nothing to %s"), HeightCm, EventKindName(Kind));
			return false;
		}
		switch (Kind)
		{
		case EEventKind::Vault: OutClass = ETraversalClass::Vault; return true;
		case EEventKind::Hurdle: OutClass = ETraversalClass::Hurdle; return true;
		case EEventKind::Mantle: OutClass = HeightCm <= GMantleClimbSplitCm ? ETraversalClass::Mantle : ETraversalClass::Climb; return true;
		}
		return false;
	}

	FCrossingGeometry ResolveCrossingGeometry(const FCrossingInput& In)
	{
		FCrossingGeometry G;
		const FObstacleBox& Box = In.Obstacle;
		const FVector H = Box.HalfExtentCm;
		const FString Obstacle = Name(In);

		// ---- 1. the obstacle and the ground query
		if (!(H.X > 0.0) || !(H.Y > 0.0) || !(H.Z > 0.0) || !Box.BoxToWorld.IsValid())
		{
			Fail(G, Codes::BadObstacle, FString::Printf(TEXT("%s has no usable bounds (half extents %s)"), *Obstacle, *H.ToCompactString()));
			return G;
		}
		if (!Box.BoxToWorld.GetScale3D().Equals(FVector::OneVector, 1e-4))
		{
			Fail(G, Codes::BadObstacle, FString::Printf(TEXT("internal: %s's box transform carries scale %s; the scale belongs in the half extents"),
				*Obstacle, *Box.BoxToWorld.GetScale3D().ToCompactString()));
			return G;
		}
		const double TiltDeg = AngleDeg(Box.BoxToWorld.GetRotation().GetUpVector(), FVector::UpVector);
		if (TiltDeg > GMaxObstacleTiltDeg)
		{
			Fail(G, Codes::TiltedObstacle, FString::Printf(TEXT("%s leans %.1f deg from upright (more than %.0f deg); the traversal clips are authored for an upright box"),
				*Obstacle, TiltDeg, GMaxObstacleTiltDeg));
			return G;
		}
		if (!In.GroundZAt)
		{
			Fail(G, Codes::NoGround, TEXT("internal: no stage-ground query was given to the crossing"));
			return G;
		}
		G.TopZ = Box.BoxToWorld.GetLocation().Z + H.Z;

		// ---- 2. the obstacle mark over the obstacle, the previous mark off it
		const FVector P = ToLocal(Box, In.Prev);
		const FVector O = ToLocal(Box, In.Mark);
		if (Horizontal(In.Mark - In.Prev).Size() < 1.0)
		{
			Fail(G, Codes::DegenerateLeg, TEXT("the obstacle mark and the mark before it are in the same place - there is no approach"));
			return G;
		}
		if (!InsideFootprint(Box, O, 0.0))
		{
			Fail(G, Codes::MarkNotOverObstacle, FString::Printf(TEXT("the %s mark is not over %s - place it on the obstacle"), EventKindName(In.Kind), *Obstacle));
			return G;
		}
		if (InsideFootprint(Box, P, 0.0))
		{
			Fail(G, Codes::StartsInside, FString::Printf(TEXT("the mark before the %s mark is also on %s - the approach must come from off the obstacle"),
				EventKindName(In.Kind), *Obstacle));
			return G;
		}

		// ---- 3. the entered face (the approach P -> O), square-on direction, obliqueness, corner clearance
		const FVector Approach(O.X - P.X, O.Y - P.Y, 0.0);
		double TEnter = 0.0, TExit = 0.0;
		int32 EnterAxis = INDEX_NONE, ExitAxis = INDEX_NONE;
		if (!SlabInterval(P, Approach, H, TEnter, EnterAxis, TExit, ExitAxis) || EnterAxis == INDEX_NONE || TEnter < 0.0 || TEnter > 1.0)
		{
			Fail(G, Codes::MarkNotOverObstacle, FString::Printf(TEXT("internal: the approach to the %s mark does not enter %s's footprint"), EventKindName(In.Kind), *Obstacle));
			return G;
		}
		G.FaceAxis = EnterAxis;
		G.FaceSign = Approach[EnterAxis] > 0.0 ? -1 : 1; // moving +axis enters through the -axis face
		FVector Hit = P + Approach * TEnter;
		Hit[G.FaceAxis] = G.FaceSign * H[G.FaceAxis];
		const int32 Other = 1 - G.FaceAxis;
		G.CrossDirection = -FaceNormalWorld(Box, G.FaceAxis, G.FaceSign);
		G.DepthCm = 2.0 * H[G.FaceAxis];
		G.FaceHalfWidthCm = H[Other];
		G.AlongFaceCm = Hit[Other];
		const FVector HitWorld = Box.BoxToWorld.TransformPositionNoScale(FVector(Hit.X, Hit.Y, 0.0));
		G.CrossPoint = FVector(HitWorld.X, HitWorld.Y, G.TopZ);
		G.ApproachObliqueDeg = AngleDeg(Horizontal(In.Mark - In.Prev), G.CrossDirection);
		G.PinPoint = In.Mark;
		G.PinDirection = G.CrossDirection;
		if (G.ApproachObliqueDeg > GMaxObliqueDeg)
		{
			Fail(G, Codes::TooOblique, FString::Printf(TEXT("the approach meets %s's face %.1f deg off square-on (at most %.0f deg) - move the mark before it so the character comes at the obstacle straight"),
				*Obstacle, G.ApproachObliqueDeg, GMaxObliqueDeg));
			return G;
		}
		if (FMath::Abs(G.AlongFaceCm) > G.FaceHalfWidthCm - In.AgentRadiusCm)
		{
			Fail(G, Codes::NearCorner, FString::Printf(TEXT("the approach meets %s's %.1f cm-wide face %.1f cm from its end; the character (radius %.0f cm) would clip the corner - move the marks toward the middle"),
				*Obstacle, 2.0 * G.FaceHalfWidthCm, G.FaceHalfWidthCm - FMath::Abs(G.AlongFaceCm), In.AgentRadiusCm));
			return G;
		}

		// ---- 4. the height over the surface the take-off stands on (first estimate: the ground in front of the face), and the class
		const TOptional<double> FaceGround = In.GroundZAt(G.CrossPoint - G.CrossDirection * In.AgentRadiusCm);
		if (!FaceGround.IsSet() && !In.TakeOffSurfaceZ.IsSet())
		{
			Fail(G, Codes::NoGround, FString::Printf(TEXT("there is no stage ground in front of %s's face - nothing to take off from"), *Obstacle));
			return G;
		}
		G.FaceGroundZ = FaceGround.IsSet() ? *FaceGround : *In.TakeOffSurfaceZ;
		G.bHeightFromTakeOff = In.TakeOffSurfaceZ.IsSet();
		G.NearGroundZ = G.bHeightFromTakeOff ? *In.TakeOffSurfaceZ : G.FaceGroundZ;
		G.HeightCm = G.TopZ - HeightReferenceZ(G.NearGroundZ);
		FString ClassWhyNot;
		if (!ClassifyTraversal(In.Kind, G.HeightCm, G.Class, ClassWhyNot))
		{
			Fail(G, Codes::NotAnObstacle, FString::Printf(TEXT("%s: %s"), *Obstacle, *ClassWhyNot));
			return G;
		}
		if (In.ForcedClass.IsSet() && EndsOnTop(*In.ForcedClass) == EndsOnTop(G.Class) && *In.ForcedClass != G.Class)
		{
			// The automatic decision (TheatreRouteDetect) stands inside the hysteresis band - see FCrossingInput::ForcedClass. Beyond it the
			// height measured from the take-off's own surface decides (lead 2026-10-14), said in amber so a disagreement is never silent.
			if (FMath::Abs(G.HeightCm - GMantleClimbSplitCm) <= GClassHysteresisCm)
			{
				G.Class = *In.ForcedClass;
			}
			else
			{
				G.Warnings.Add(FString::Printf(TEXT("the automatic decision was a %s, but %s's top is %.0f cm above the surface the take-off stands on: it plays a %s"),
					TraversalClassName(*In.ForcedClass), *Obstacle, G.HeightCm, TraversalClassName(G.Class)));
			}
		}
		// GUIDELINES (lead 2026-10-13: "these sizes should be a guideline and not a rule"): warnings, never INVALID.
		if (!EndsOnTop(G.Class))
		{
			if (G.HeightCm > GVaultGuideMaxHeightCm)
			{
				G.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm tall - taller than a %s is made for (~%.0f cm): expect hands / feet to clip or the clip to look stretched"),
					*Obstacle, G.HeightCm, TraversalClassName(G.Class), GVaultGuideMaxHeightCm));
			}
			else if (G.HeightCm < GVaultGuideMinHeightCm)
			{
				G.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm tall - lower than a %s is made for (~%.0f cm): expect the hands to reach for a ledge that is not there"),
					*Obstacle, G.HeightCm, TraversalClassName(G.Class), GVaultGuideMinHeightCm));
			}
			if (G.DepthCm > GVaultGuideMaxDepthCm)
			{
				G.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm deep - deeper than a %s is made for (~%.0f cm): expect the feet to drag over the top or the landing to look stretched"),
					*Obstacle, G.DepthCm, TraversalClassName(G.Class), GVaultGuideMaxDepthCm));
			}
		}
		else if (G.HeightCm > GClimbGuideMaxHeightCm)
		{
			G.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm tall - taller than a climb is made for (~%.0f cm): it still plays the climb; expect the hands to reach for the ledge and the body to stretch"),
				*Obstacle, G.HeightCm, GClimbGuideMaxHeightCm));
		}

		// ---- 5. on the top (mantle / climb), or over and out the far side (vault / hurdle)
		if (EndsOnTop(G.Class))
		{
			// ON the top = over the footprint (checked) and nearer the top's height than the ground's - no tolerance constant.
			if (FMath::Abs(In.Mark.Z - G.TopZ) >= FMath::Abs(In.Mark.Z - G.NearGroundZ))
			{
				Fail(G, Codes::MarkNotOnTop, FString::Printf(TEXT("a %s ends standing on %s: the mark must be on its top (top Z %.1f, mark Z %.1f)"),
					TraversalClassName(G.Class), *Obstacle, G.TopZ, In.Mark.Z));
				return G;
			}
		}
		else
		{
			if (!In.Next.IsSet())
			{
				Fail(G, Codes::NoNextMark, FString::Printf(TEXT("a %s mark is passed through: add a mark past %s for the character to land toward"), TraversalClassName(G.Class), *Obstacle));
				return G;
			}
			const FVector N = ToLocal(Box, *In.Next);
			if (InsideFootprint(Box, N, 0.0))
			{
				Fail(G, Codes::ExitNotFarSide, FString::Printf(TEXT("the mark after the %s mark is also on %s - the character must come down past it"), TraversalClassName(G.Class), *Obstacle));
				return G;
			}
			const FVector Exit(N.X - O.X, N.Y - O.Y, 0.0);
			double XEnter = 0.0, XExit = 0.0;
			int32 XEnterAxis = INDEX_NONE, XExitAxis = INDEX_NONE;
			SlabInterval(O, Exit, H, XEnter, XEnterAxis, XExit, XExitAxis);
			const int32 ExitSign = (XExitAxis != INDEX_NONE && Exit[XExitAxis] > 0.0) ? 1 : -1; // moving +axis leaves through the +axis face
			if (XExitAxis != G.FaceAxis || ExitSign != -G.FaceSign)
			{
				Fail(G, Codes::ExitNotFarSide, FString::Printf(TEXT("the leg out of the %s mark leaves %s over a side or back the way it came, not over the far side - put the next mark beyond the obstacle"),
					TraversalClassName(G.Class), *Obstacle));
				return G;
			}
			G.ExitObliqueDeg = AngleDeg(Horizontal(*In.Next - In.Mark), G.CrossDirection);
			if (G.ExitObliqueDeg > GMaxObliqueDeg)
			{
				Fail(G, Codes::ExitTooOblique, FString::Printf(TEXT("the leg out of the %s mark leaves %.1f deg off straight over (at most %.0f deg) - line the next mark up behind the obstacle"),
					TraversalClassName(G.Class), G.ExitObliqueDeg, GMaxObliqueDeg));
				return G;
			}
		}

		// ---- the stored pin (option 1) must still be what the marks give
		if (In.StoredPinPoint.IsSet() != In.StoredPinDirection.IsSet())
		{
			Fail(G, Codes::BadPin, TEXT("the event's stored crossing has a point without a direction (or the reverse)"));
			return G;
		}
		if (In.StoredPinPoint.IsSet())
		{
			const double PointOff = FVector::Dist(*In.StoredPinPoint, G.PinPoint);
			const double DirOff = AngleDeg(Horizontal(*In.StoredPinDirection), G.PinDirection);
			if (PointOff > GPinMatchesMarkCm || DirOff > GPinMatchesDirectionDeg || FMath::Abs(In.StoredPinDirection->Z) > 1e-6)
			{
				Fail(G, Codes::PinStale, FString::Printf(TEXT("the event's stored crossing (%s, direction %s) no longer matches its mark (%.1f cm away, %.1f deg off) - the marks or %s moved; re-place the mark"),
					*In.StoredPinPoint->ToCompactString(), *In.StoredPinDirection->ToCompactString(), PointOff, DirOff, *Obstacle));
				return G;
			}
		}

		G.bValid = true;
		return G;
	}

	double LandingAlongCm(const FCrossingGeometry& Geometry, const FTraversalClipGeometry& Clip)
	{
		using EAnchor = FTraversalClipGeometry::ELandingAnchor;
		switch (Clip.LandingAnchor)
		{
		case EAnchor::BackLedge: return Geometry.DepthCm + Clip.LandingFromAnchorCm;
		case EAnchor::BackFloor: return Geometry.DepthCm + Clip.BackFloorBeyondCm + Clip.LandingFromAnchorCm;
		default:                 return Clip.LandingFromLedgeCm;
		}
	}

	FCrossingResult PlaceTakeOffAndLanding(const FCrossingInput& In, const FCrossingGeometry& Geometry, const FTraversalClipGeometry& Clip)
	{
		FCrossingResult R;
		R.Geometry = Geometry;
		R.Warnings = Geometry.Warnings;
		auto Refuse = [&R](const TCHAR* Code, const FString& Reason)
		{
			R.bValid = false;
			R.Code = Code;
			R.Reason = Reason;
			return R;
		};
		if (!Geometry.bValid)
		{
			R.Code = Geometry.Code;
			R.Reason = Geometry.Reason;
			return R;
		}
		const FCrossingGeometry& G = Geometry;
		const FString Obstacle = Name(In);
		const FString ClipName = Clip.ClipPath.IsEmpty() ? FString(TEXT("the clip")) : Clip.ClipPath;

		// The clip's own listed band and clearance: guidelines (warnings).
		if (G.HeightCm < Clip.MinHeightCm || G.HeightCm > Clip.MaxHeightCm)
		{
			R.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm tall; %s is listed for %.0f-%.0f cm - it plays, but expect clipping or stretching"),
				*Obstacle, G.HeightCm, *ClipName, Clip.MinHeightCm, Clip.MaxHeightCm));
		}
		if (!EndsOnTop(G.Class) && Clip.MaxClearDepthCm > 0.0 && G.DepthCm > Clip.MaxClearDepthCm)
		{
			R.Warnings.Add(FString::Printf(TEXT("%s is %.0f cm deep; %s is listed to clear %.0f cm - it plays, but expect the feet to drag over the top"),
				*Obstacle, G.DepthCm, *ClipName, Clip.MaxClearDepthCm));
		}

		// Both distances are the clip's own, measured from its hand contact on the ledge ('attach' at the FrontLedge window end) - the
		// landing from the LAST ledge / floor the bake warps the root onto (LandingAlongCm: the front ledge unless the clip has a
		// BackLedge / BackFloor window).
		const double LandingAlong = LandingAlongCm(G, Clip);
		const FVector TakeOffXY = G.CrossPoint - G.CrossDirection * Clip.TakeOffToLedgeCm;
		const FVector LandingXY = G.CrossPoint + G.CrossDirection * LandingAlong;
		const TOptional<double> TakeOffGround = In.GroundZAt(TakeOffXY);
		if (!TakeOffGround.IsSet())
		{
			return Refuse(Codes::NoGround, FString::Printf(TEXT("%s takes off %.1f cm before %s's face, where there is no stage ground"),
				*ClipName, Clip.TakeOffToLedgeCm, *Obstacle));
		}
		R.TakeOff = FVector(TakeOffXY.X, TakeOffXY.Y, *TakeOffGround);
		R.TakeOffSurfaceZ = *TakeOffGround;
		const TOptional<double> LandingGround = In.GroundZAt(LandingXY);
		if (!LandingGround.IsSet())
		{
			return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("%s lands %.1f cm past %s's face, where there is no stage ground"),
				*ClipName, LandingAlong, *Obstacle));
		}
		R.Landing = FVector(LandingXY.X, LandingXY.Y, *LandingGround);

		if (AlongCross(G, In.Prev) > AlongCross(G, R.TakeOff))
		{
			R.Warnings.Add(FString::Printf(TEXT("%s takes off %.0f cm before %s's face but the mark before it is only %.0f cm before it: the character will step back to take off - move that mark back for a run-in"),
				*ClipName, -AlongCross(G, R.TakeOff), *Obstacle, -AlongCross(G, In.Prev)));
		}
		if (EndsOnTop(G.Class))
		{
			if (!InsideFootprint(In.Obstacle, ToLocal(In.Obstacle, R.Landing), FMath::Min(In.AgentRadiusCm, GLandingFeetMarginCm))
				|| FMath::Abs(R.Landing.Z - G.TopZ) >= FMath::Abs(R.Landing.Z - G.NearGroundZ))
			{
				return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("%s lands %.1f cm onto %s's top, which leaves the feet less than %.0f cm inside it or has no top under it - the top is too small"),
					*ClipName, AlongCross(G, R.Landing), *Obstacle, FMath::Min(In.AgentRadiusCm, GLandingFeetMarginCm)));
			}
			// Lead ruling 2026-10-13 ("yes, treat landing as arrival"): a landing at or past the mark IS its arrival - no step back to it
			// (this replaced the old "the character will step back to the mark" warning). A landing short of it keeps the walk forward.
			R.Arrival = ResolveTopArrival(G, In.Mark, R.Landing);
			if (R.Arrival.bLandingIsArrival)
			{
				R.Warnings.Add(FString::Printf(TEXT("%s: the %s mark is %.0f cm in from the edge and %s lands %.0f cm in"),
					*DescribeTopArrival(R.Arrival), TraversalClassName(G.Class), AlongCross(G, In.Mark), *ClipName, AlongCross(G, R.Landing)));
			}
		}
		else
		{
			if (AlongCross(G, R.Landing) <= G.DepthCm)
			{
				return Refuse(Codes::NoRoomToLand, FString::Printf(TEXT("%s lands %.1f cm past the front face, inside %s's %.1f cm depth"),
					*ClipName, AlongCross(G, R.Landing), *Obstacle, G.DepthCm));
			}
			if (In.Next.IsSet() && AlongCross(G, *In.Next) < AlongCross(G, R.Landing))
			{
				R.Warnings.Add(FString::Printf(TEXT("the mark after the %s mark is %.0f cm past the front face but %s lands %.0f cm past it: the character will turn back to it - put that mark beyond the landing"),
					TraversalClassName(G.Class), AlongCross(G, *In.Next), *ClipName, AlongCross(G, R.Landing)));
			}
		}
		R.bValid = true;
		return R;
	}

	bool WantsTakeOffSurfacePass(const FCrossingInput& In, const FCrossingResult& FirstPass, double& OutSurfaceZ)
	{
		if (In.TakeOffSurfaceZ.IsSet() || !FirstPass.Geometry.bValid || !FirstPass.TakeOffSurfaceZ.IsSet()
			|| FMath::Abs(*FirstPass.TakeOffSurfaceZ - FirstPass.Geometry.NearGroundZ) <= GSameSurfaceToleranceCm)
		{
			return false;
		}
		OutSurfaceZ = *FirstPass.TakeOffSurfaceZ;
		return true;
	}

	FTopArrival ResolveTopArrival(const FCrossingGeometry& Geometry, const FVector& Mark, const FVector& Landing)
	{
		FTopArrival A;
		if (!EndsOnTop(Geometry.Class))
		{
			return A; // vault / hurdle: the obstacle mark is crossed mid-clip, never arrived at
		}
		A.bEndsOnTop = true;
		A.LandingPastMarkCm = AlongCross(Geometry, Landing) - AlongCross(Geometry, Mark);
		A.LandingOffMarkCm = FVector::Dist2D(Landing, Mark);
		A.bLandingIsArrival = A.LandingPastMarkCm >= -GLandingIsArrivalToleranceCm;
		return A;
	}

	FString DescribeTopArrival(const FTopArrival& A)
	{
		if (!A.bLandingIsArrival)
		{
			return FString();
		}
		// The lead's wording first. Inside the tolerance on the near side it is said as it is, never rounded into "past".
		FString Text = A.LandingPastMarkCm >= 0.0
			? FString::Printf(TEXT("arrives at the landing, %.0f cm past the mark"), A.LandingPastMarkCm)
			: FString::Printf(TEXT("arrives at the landing, %.1f cm short of the mark (within the %.0f cm tolerance)"), -A.LandingPastMarkCm, GLandingIsArrivalToleranceCm);
		// O off the crossing line: the effective arrival is further from the authored mark than the distance along the crossing.
		if (A.LandingOffMarkCm > FMath::Abs(A.LandingPastMarkCm) + 1.0)
		{
			Text += FString::Printf(TEXT(" (%.0f cm from it)"), A.LandingOffMarkCm);
		}
		return Text;
	}

	FString Describe(const FCrossingResult& R)
	{
		const FCrossingGeometry& G = R.Geometry;
		if (!R.bValid)
		{
			return FString::Printf(TEXT("INVALID %s: %s"), *R.Code, *R.Reason);
		}
		return FString::Printf(TEXT("%s: ledge %s dir %s | height %.1f cm depth %.1f cm, approach %.1f deg / exit %.1f deg off square | take-off %s landing %s | pin %s / %s%s"),
			TraversalClassName(G.Class), *G.CrossPoint.ToCompactString(), *G.CrossDirection.ToCompactString(), G.HeightCm, G.DepthCm,
			G.ApproachObliqueDeg, G.ExitObliqueDeg, *R.TakeOff.ToCompactString(), *R.Landing.ToCompactString(),
			*G.PinPoint.ToCompactString(), *G.PinDirection.ToCompactString(),
			R.Warnings.Num() > 0 ? *FString::Printf(TEXT(" | WARNINGS: %s"), *FString::Join(R.Warnings, TEXT("; "))) : TEXT(""));
	}
}
