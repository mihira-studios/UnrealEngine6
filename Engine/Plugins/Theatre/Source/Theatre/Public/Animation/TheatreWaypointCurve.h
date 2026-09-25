// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "TimelineObjects/TheatreSection.h"

/**
 * Time-parameterised path through a waypoint list.
 *
 * Geometry is a centripetal Catmull-Rom spline (alpha 0.5) evaluated with the Barry-Goldman
 * recurrence. It passes through every waypoint exactly and cannot cusp or self-intersect on
 * unevenly spaced input, which is what hand placement produces. Phantom control points at both
 * ends are reflected rather than duplicated: a duplicate collapses a knot interval to zero and
 * divides by zero.
 *
 * Every segment carries an arc-length table so travel runs at constant speed and reaches the next
 * waypoint exactly on its authored time. Advancing the raw spline parameter instead would make
 * speed vary with curvature and reduce the authored times to approximations.
 */
class THEATRE_API FTheatreWaypointCurve
{
public:
	/** Samples per segment, shared by the arc-length table and the preview polyline. */
	static constexpr int32 SamplesPerSegment = 32;

	/** Rebuild from scratch. Safe for any waypoint count, including 0 and 1. */
	void Build(const TArray<FTheatreWaypoint>& InWaypoints);

	/** False when there is nothing to evaluate. */
	bool IsValid() const { return Waypoints.Num() > 0; }

	/** Total authored duration in seconds: every wait plus every travel. */
	float GetDuration() const { return Duration; }

	/** Position at TimeSeconds from the start of the path, clamped to both ends. */
	FVector Evaluate(float TimeSeconds) const;

	/**
	 * Unit direction of travel at TimeSeconds, clamped to both ends.
	 *
	 * Zero when the path is too short or too degenerate to have one - a single waypoint, or two
	 * placed on top of each other. Callers keep whatever orientation they already had.
	 */
	FVector EvaluateDirection(float TimeSeconds) const;

	/**
	 * Path time at which the prim LEAVES waypoint Index - its arrival time for the last one, which
	 * it never leaves.
	 *
	 * Departure rather than arrival so a preview at a waypoint faces the way the prim will face as
	 * it sets off, which is also the direction it arrived with: the spline is C1 at its knots.
	 */
	float GetWaypointTime(int32 Index) const;

	/** Densely sampled points along the whole path, for drawing. Empty below 2 waypoints. */
	const TArray<FVector>& GetPolyline() const { return Polyline; }

private:
	/** One travelled span between two consecutive waypoints. */
	struct FSegment
	{
		/** Path time at which travel along this segment begins, in seconds. */
		float StartTime = 0.f;
		float TravelTime = 0.f;
		/** Sample positions, SamplesPerSegment + 1 of them. */
		TArray<FVector> Samples;
		/** Cumulative chord length at each sample; element 0 is always 0. */
		TArray<float> ArcLengths;
	};

	/** Waypoint position, with reflected phantoms outside the real index range. */
	FVector ControlPoint(int32 Index) const;

	/** Point on the spline span from waypoint Index to Index+1, for U in [0,1]. */
	FVector EvaluateSpan(int32 Index, float U) const;

	/** Point at Alpha (0..1) of a segment's arc length, so speed stays constant along it. */
	static FVector SampleByDistance(const FSegment& Segment, float Alpha);

	/** Unit direction along a segment at Alpha (0..1) of its arc length. */
	static FVector DirectionInSegment(const FSegment& Segment, float Alpha);

	TArray<FTheatreWaypoint> Waypoints;
	TArray<FSegment> Segments;
	TArray<FVector> Polyline;
	float Duration = 0.f;
};
