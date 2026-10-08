// Copyright Mihira Visual Labs Pvt Ltd

#include "Animation/TheatreWaypointCurve.h"

void FTheatreWaypointCurve::Build(const TArray<FTheatreWaypoint>& InWaypoints)
{
	Waypoints = InWaypoints;
	Segments.Reset();
	Polyline.Reset();
	StartDirection = FVector::ZeroVector;
	Duration = 0.f;

	if (Waypoints.Num() == 0)
	{
		return;
	}

	// Time runs: wait at waypoint 0, travel 0->1, wait at 1, travel 1->2, ..., wait at the last.
	// A single waypoint therefore still has a duration - its own wait.
	float Cursor = FMath::Max(0.f, Waypoints[0].WaitTime);

	for (int32 i = 0; i + 1 < Waypoints.Num(); ++i)
	{
		FSegment Segment;
		Segment.StartTime = Cursor;
		Segment.TravelTime = FMath::Max(0.f, Waypoints[i].TravelTimeToNext);

		Segment.Samples.Reserve(SamplesPerSegment + 1);
		Segment.ArcLengths.Reserve(SamplesPerSegment + 1);

		FVector Previous = EvaluateSpan(i, 0.f);
		Segment.Samples.Add(Previous);
		Segment.ArcLengths.Add(0.f);

		float Accumulated = 0.f;
		for (int32 Step = 1; Step <= SamplesPerSegment; ++Step)
		{
			const FVector Point = EvaluateSpan(i, static_cast<float>(Step) / SamplesPerSegment);
			Accumulated += FVector::Dist(Previous, Point);
			Segment.Samples.Add(Point);
			Segment.ArcLengths.Add(Accumulated);
			Previous = Point;
		}

		Cursor += Segment.TravelTime + FMath::Max(0.f, Waypoints[i + 1].WaitTime);
		Segments.Add(MoveTemp(Segment));
	}

	Duration = Cursor;

	BuildTransport();

	// Preview polyline: each segment's samples, dropping the join point every segment after the
	// first shares with its predecessor.
	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const int32 First = (i == 0) ? 0 : 1;
		Polyline.Append(Segments[i].Samples.GetData() + First, Segments[i].Samples.Num() - First);
	}
}

bool FTheatreWaypointCurve::FindNearestToRay(const FVector& RayOrigin, const FVector& RayDirection, float MaxAngle,
	int32& OutLeg, float& OutLegAlpha, FVector& OutPoint) const
{
	const FVector Direction = RayDirection.GetSafeNormal();
	if (Direction.IsNearlyZero())
	{
		return false;
	}

	// The ray as a segment long enough to reach anything in a shot.
	constexpr double RayLength = 1.0e7;
	const FVector RayEnd = RayOrigin + Direction * RayLength;

	float BestAngle = MaxAngle;
	bool bFound = false;

	for (int32 Leg = 0; Leg < Segments.Num(); ++Leg)
	{
		const FSegment& Segment = Segments[Leg];
		const float Total = Segment.ArcLengths.Last();

		for (int32 k = 0; k + 1 < Segment.Samples.Num(); ++k)
		{
			const FVector& A = Segment.Samples[k];
			const FVector& B = Segment.Samples[k + 1];

			FVector OnPath, OnRay;
			FMath::SegmentDistToSegmentSafe(A, B, RayOrigin, RayEnd, OnPath, OnRay);

			const double Along = FVector::DotProduct(OnRay - RayOrigin, Direction);
			if (Along <= UE_KINDA_SMALL_NUMBER)
			{
				continue;
			}

			const float Angle = static_cast<float>(FVector::Dist(OnPath, OnRay) / Along);
			if (Angle < BestAngle)
			{
				BestAngle = Angle;
				bFound = true;
				OutLeg = Leg;
				OutPoint = OnPath;
				const float Arc = Segment.ArcLengths[k] + static_cast<float>(FVector::Dist(A, OnPath));
				OutLegAlpha = Total > UE_KINDA_SMALL_NUMBER ? FMath::Clamp(Arc / Total, 0.f, 1.f) : 0.f;
			}
		}
	}

	return bFound;
}

FVector FTheatreWaypointCurve::ControlPoint(int32 Index) const
{
	// Only reached with at least 2 waypoints, so both reflections have a neighbour to mirror.
	const int32 Last = Waypoints.Num() - 1;

	if (Index < 0)
	{
		return 2.f * Waypoints[0].Location - Waypoints[1].Location;
	}
	if (Index > Last)
	{
		return 2.f * Waypoints[Last].Location - Waypoints[Last - 1].Location;
	}
	return Waypoints[Index].Location;
}

FVector FTheatreWaypointCurve::EvaluateSpan(int32 Index, float U) const
{
	const FTheatreWaypoint& From = Waypoints[Index];
	const FTheatreWaypoint& To = Waypoints[Index + 1];
	if (!From.bCustomDirection && !To.bCustomDirection)
	{
		return EvaluateCatmullRom(Index, U);
	}

	// The Catmull-Rom span is a cubic in U, so four samples give its end derivatives exactly. A
	// Hermite cubic with those derivatives IS that span; swapping only a custom end's direction,
	// length kept, bends the path at that waypoint alone and stays smooth through it.
	const FVector S0 = EvaluateCatmullRom(Index, 0.f);
	const FVector S1 = EvaluateCatmullRom(Index, 1.f / 3.f);
	const FVector S2 = EvaluateCatmullRom(Index, 2.f / 3.f);
	const FVector S3 = EvaluateCatmullRom(Index, 1.f);

	FVector M0 = 0.5f * (-11.f * S0 + 18.f * S1 - 9.f * S2 + 2.f * S3);
	FVector M1 = 0.5f * (-2.f * S0 + 9.f * S1 - 18.f * S2 + 11.f * S3);

	// Two waypoints on top of each other leave no automatic length to keep.
	const float Chord = FVector::Dist(S0, S3);
	if (From.bCustomDirection)
	{
		M0 = From.Direction.Vector() * FMath::Max(M0.Size(), Chord);
	}
	if (To.bCustomDirection)
	{
		M1 = To.Direction.Vector() * FMath::Max(M1.Size(), Chord);
	}

	const float T = FMath::Clamp(U, 0.f, 1.f);
	const float T2 = T * T;
	const float T3 = T2 * T;

	return (2.f * T3 - 3.f * T2 + 1.f) * S0
		+ (T3 - 2.f * T2 + T) * M0
		+ (-2.f * T3 + 3.f * T2) * S3
		+ (T3 - T2) * M1;
}

FVector FTheatreWaypointCurve::EvaluateCatmullRom(int32 Index, float U) const
{
	const FVector P0 = ControlPoint(Index - 1);
	const FVector P1 = ControlPoint(Index);
	const FVector P2 = ControlPoint(Index + 1);
	const FVector P3 = ControlPoint(Index + 2);

	// Centripetal knot spacing is |dP|^0.5. Each step is floored so two coincident waypoints
	// cannot collapse an interval and divide by zero below.
	auto NextKnot = [](float Previous, const FVector& A, const FVector& B)
	{
		return Previous + FMath::Max(FMath::Sqrt(FVector::Dist(A, B)), UE_KINDA_SMALL_NUMBER);
	};

	const float T0 = 0.f;
	const float T1 = NextKnot(T0, P0, P1);
	const float T2 = NextKnot(T1, P1, P2);
	const float T3 = NextKnot(T2, P2, P3);

	const float T = FMath::Lerp(T1, T2, FMath::Clamp(U, 0.f, 1.f));

	const FVector A1 = ((T1 - T) * P0 + (T - T0) * P1) / (T1 - T0);
	const FVector A2 = ((T2 - T) * P1 + (T - T1) * P2) / (T2 - T1);
	const FVector A3 = ((T3 - T) * P2 + (T - T2) * P3) / (T3 - T2);

	const FVector B1 = ((T2 - T) * A1 + (T - T0) * A2) / (T2 - T0);
	const FVector B2 = ((T3 - T) * A2 + (T - T1) * A3) / (T3 - T1);

	return ((T2 - T) * B1 + (T - T1) * B2) / (T2 - T1);
}

FVector FTheatreWaypointCurve::SampleByDistance(const FSegment& Segment, float Alpha)
{
	const float Total = Segment.ArcLengths.Last();
	if (Total <= UE_KINDA_SMALL_NUMBER)
	{
		return Segment.Samples.Last();
	}

	const float Target = FMath::Clamp(Alpha, 0.f, 1.f) * Total;

	const int32 Low = SampleIndexAtDistance(Segment, Alpha);
	const int32 High = FMath::Min(Low + 1, Segment.ArcLengths.Num() - 1);

	const float Span = Segment.ArcLengths[High] - Segment.ArcLengths[Low];
	const float Fraction = Span > UE_KINDA_SMALL_NUMBER ? (Target - Segment.ArcLengths[Low]) / Span : 0.f;
	return FMath::Lerp(Segment.Samples[Low], Segment.Samples[High], Fraction);
}

int32 FTheatreWaypointCurve::SampleIndexAtDistance(const FSegment& Segment, float Alpha)
{
	const float Total = Segment.ArcLengths.Last();
	if (Total <= UE_KINDA_SMALL_NUMBER)
	{
		return Segment.ArcLengths.Num() - 1;
	}

	const float Target = FMath::Clamp(Alpha, 0.f, 1.f) * Total;

	int32 Low = 0;
	int32 High = Segment.ArcLengths.Num() - 1;
	while (Low + 1 < High)
	{
		const int32 Mid = (Low + High) / 2;
		if (Segment.ArcLengths[Mid] <= Target)
		{
			Low = Mid;
		}
		else
		{
			High = Mid;
		}
	}
	return Low;
}

void FTheatreWaypointCurve::BuildTransport()
{
	FVector Previous = FVector::ZeroVector;
	FQuat Accumulated = FQuat::Identity;

	for (FSegment& Segment : Segments)
	{
		const float Total = Segment.ArcLengths.Last();
		Segment.Tangents.Reset(Segment.Samples.Num());
		Segment.Transport.Reset(Segment.Samples.Num());

		for (int32 k = 0; k < Segment.Samples.Num(); ++k)
		{
			// The same alpha EvaluateTangentTransport resolves a time to, so a sample and a time
			// landing exactly on it read the same tangent.
			const float Alpha = Total > UE_KINDA_SMALL_NUMBER ? Segment.ArcLengths[k] / Total : 1.f;
			const FVector Tangent = DirectionInSegment(Segment, Alpha);

			if (!Tangent.IsNearlyZero())
			{
				if (Previous.IsNearlyZero())
				{
					StartDirection = Tangent;
				}
				else
				{
					Accumulated = FQuat::FindBetweenNormals(Previous, Tangent) * Accumulated;
					Accumulated.Normalize();
				}
				Previous = Tangent;
			}

			Segment.Tangents.Add(Previous);
			Segment.Transport.Add(Accumulated);
		}
	}
}

bool FTheatreWaypointCurve::LocateTime(float TimeSeconds, int32& OutSegment, float& OutAlpha) const
{
	if (Segments.Num() == 0)
	{
		return false;
	}

	// Same time-to-segment rule as EvaluateDirection: a wait holds at the start of the segment it
	// leaves on, and past the end the path holds at its last point.
	const float Time = FMath::Clamp(TimeSeconds, 0.f, Duration);

	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const FSegment& Segment = Segments[i];
		if (Time < Segment.StartTime)
		{
			OutSegment = i;
			OutAlpha = 0.f;
			return true;
		}
		if (Time <= Segment.StartTime + Segment.TravelTime)
		{
			OutSegment = i;
			OutAlpha = Segment.TravelTime > UE_KINDA_SMALL_NUMBER
				? (Time - Segment.StartTime) / Segment.TravelTime
				: 1.f;
			return true;
		}
	}

	OutSegment = Segments.Num() - 1;
	OutAlpha = 1.f;
	return true;
}

FVector FTheatreWaypointCurve::GetStartDirection() const
{
	return StartDirection;
}

bool FTheatreWaypointCurve::EvaluateTangentTransport(float TimeSeconds, FQuat& OutTransport) const
{
	int32 SegmentIndex = 0;
	float Alpha = 0.f;
	if (StartDirection.IsNearlyZero() || !LocateTime(TimeSeconds, SegmentIndex, Alpha))
	{
		return false;
	}

	const FSegment& Segment = Segments[SegmentIndex];
	const int32 Sample = SampleIndexAtDistance(Segment, Alpha);

	// Transport is tabulated per sample; between samples, finish the step with the minimal rotation
	// from that sample's tangent to the exact one here. At the next sample this lands on its tabulated
	// value, so the rotation is continuous rather than stepping once per sample.
	OutTransport = Segment.Transport[Sample];

	const FVector Direction = DirectionInSegment(Segment, Alpha);
	if (!Direction.IsNearlyZero() && !Segment.Tangents[Sample].IsNearlyZero())
	{
		OutTransport = FQuat::FindBetweenNormals(Segment.Tangents[Sample], Direction) * OutTransport;
		OutTransport.Normalize();
	}
	return true;
}

FVector FTheatreWaypointCurve::DirectionInSegment(const FSegment& Segment, float Alpha)
{
	// Central difference on the arc-length parameterisation. Differencing the raw sample array
	// instead would step the direction once per sample; this stays continuous because
	// SampleByDistance interpolates between them.
	constexpr float Delta = 0.5f / SamplesPerSegment;

	const FVector Ahead = SampleByDistance(Segment, FMath::Clamp(Alpha + Delta, 0.f, 1.f));
	const FVector Behind = SampleByDistance(Segment, FMath::Clamp(Alpha - Delta, 0.f, 1.f));

	return (Ahead - Behind).GetSafeNormal();
}

float FTheatreWaypointCurve::GetWaypointTime(int32 Index) const
{
	// Segment i is the travel that leaves waypoint i, so its start time is the moment the prim
	// departs. Past the last segment there is no departure and the path is simply over.
	return Segments.IsValidIndex(Index) ? Segments[Index].StartTime : Duration;
}

FVector FTheatreWaypointCurve::EvaluateDirection(float TimeSeconds) const
{
	if (Segments.Num() == 0)
	{
		return FVector::ZeroVector;
	}

	const float Time = FMath::Clamp(TimeSeconds, 0.f, Duration);

	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const FSegment& Segment = Segments[i];

		// Held at the waypoint this segment leaves from: face the direction it is about to travel.
		// The spline is C1 at its knots, so that is also the direction it arrived with and the prim
		// does not turn on the spot during a wait.
		if (Time < Segment.StartTime)
		{
			return DirectionInSegment(Segment, 0.f);
		}
		if (Time <= Segment.StartTime + Segment.TravelTime)
		{
			const float Alpha = Segment.TravelTime > UE_KINDA_SMALL_NUMBER
				? (Time - Segment.StartTime) / Segment.TravelTime
				: 1.f;
			return DirectionInSegment(Segment, Alpha);
		}
	}

	return DirectionInSegment(Segments.Last(), 1.f);
}

FVector FTheatreWaypointCurve::Evaluate(float TimeSeconds) const
{
	if (Waypoints.Num() == 0)
	{
		return FVector::ZeroVector;
	}
	if (Segments.Num() == 0)
	{
		return Waypoints[0].Location;
	}

	const float Time = FMath::Clamp(TimeSeconds, 0.f, Duration);

	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const FSegment& Segment = Segments[i];

		// Before this segment starts we are still held at the waypoint it leaves from.
		if (Time < Segment.StartTime)
		{
			return Waypoints[i].Location;
		}
		if (Time <= Segment.StartTime + Segment.TravelTime)
		{
			const float Alpha = Segment.TravelTime > UE_KINDA_SMALL_NUMBER
				? (Time - Segment.StartTime) / Segment.TravelTime
				: 1.f;
			return SampleByDistance(Segment, Alpha);
		}
	}

	return Waypoints.Last().Location;
}
