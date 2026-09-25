// Copyright Mihira Visual Labs Pvt Ltd

#include "Animation/TheatreWaypointCurve.h"

void FTheatreWaypointCurve::Build(const TArray<FTheatreWaypoint>& InWaypoints)
{
	Waypoints = InWaypoints;
	Segments.Reset();
	Polyline.Reset();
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

	// Preview polyline: each segment's samples, dropping the join point every segment after the
	// first shares with its predecessor.
	for (int32 i = 0; i < Segments.Num(); ++i)
	{
		const int32 First = (i == 0) ? 0 : 1;
		Polyline.Append(Segments[i].Samples.GetData() + First, Segments[i].Samples.Num() - First);
	}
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

	const float Span = Segment.ArcLengths[High] - Segment.ArcLengths[Low];
	const float Fraction = Span > UE_KINDA_SMALL_NUMBER ? (Target - Segment.ArcLengths[Low]) / Span : 0.f;
	return FMath::Lerp(Segment.Samples[Low], Segment.Samples[High], Fraction);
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
