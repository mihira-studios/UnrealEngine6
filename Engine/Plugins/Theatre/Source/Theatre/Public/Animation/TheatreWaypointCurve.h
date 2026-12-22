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

	/** Unit direction of travel at the very start of the path. Zero when the path has none. */
	FVector GetStartDirection() const;

	/**
	 * Rotation that carries the start direction onto the direction at TimeSeconds by parallel
	 * transport: at every step along the path it turns only by the minimal rotation between
	 * consecutive tangents, so nothing is ever added around the tangent itself. Composing it onto a
	 * rotation held at the start keeps that rotation fixed relative to the tangent along the whole
	 * path, with no world-up reference and so no flip on vertical stretches.
	 *
	 * False when the path has no direction to transport (see EvaluateDirection).
	 */
	bool EvaluateTangentTransport(float TimeSeconds, FQuat& OutTransport) const;

	/**
	 * Path time at which the prim LEAVES waypoint Index - its arrival time for the last one, which
	 * it never leaves.
	 *
	 * Departure rather than arrival so a preview at a waypoint faces the way the prim will face as
	 * it sets off, which is also the direction it arrived with: the spline is C1 at its knots.
	 */
	float GetWaypointTime(int32 Index) const;

	/** Arc length in UE cm of the travel from waypoint Index to Index+1. Zero for an invalid index. */
	float GetSegmentLength(int32 Index) const
	{
		return Segments.IsValidIndex(Index) ? Segments[Index].ArcLengths.Last() : 0.f;
	}

	/**
	 * The point on the path nearest a view ray, when the ray passes within MaxAngle radians of it as
	 * seen from RayOrigin - an angular tolerance, so picking feels the same at any distance.
	 *
	 * OutLeg is the waypoint the leg leaves from; OutLegAlpha is how far along that leg the point
	 * is, 0..1 by arc length. False when the ray misses, or with fewer than 2 waypoints.
	 */
	bool FindNearestToRay(const FVector& RayOrigin, const FVector& RayDirection, float MaxAngle,
		int32& OutLeg, float& OutLegAlpha, FVector& OutPoint) const;

	/** Densely sampled points along the whole path, for drawing. Empty below 2 waypoints. */
	const TArray<FVector>& GetPolyline() const { return Polyline; }

	/**
	 * Cut the path at TimeSeconds into the waypoint lists of two paths that together play it unchanged: the first
	 * ends at the cut at TimeSeconds, the second starts there at time 0.
	 *
	 * Cut while travelling a span: a new waypoint at the cut point ends the first list and starts the second, the
	 * span's travel time divided between the two parts. Cut on a waypoint or during its wait: that waypoint ends the
	 * first list and starts the second, its wait divided. Either way the waypoint at the cut is marked bBridgePoint.
	 * Cut after the path has finished: the first list is the whole path and the second is empty.
	 *
	 * Each span is a cubic, so the piece of it on either side of the cut is reproduced exactly by a Hermite cubic
	 * with the right end derivatives. Those, and the derivatives of any neighbouring span whose automatic shape
	 * depended on a waypoint the cut removes, are stored on the waypoints (StoredIn/OutTangent).
	 */
	void SplitAt(float TimeSeconds, TArray<FTheatreWaypoint>& OutFirst, TArray<FTheatreWaypoint>& OutSecond) const;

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
		/** Unit tangent at each sample, as DirectionInSegment reads it. A degenerate sample carries
		 *  the previous tangent forward. */
		TArray<FVector> Tangents;
		/** Accumulated parallel-transport rotation from the path's start tangent to each sample. */
		TArray<FQuat> Transport;
	};

	/** Fill every segment's Tangents and Transport. Runs once segments and arc lengths exist. */
	void BuildTransport();

	/** Locate the segment and arc-length alpha a path time falls in. False with no segments. */
	bool LocateTime(float TimeSeconds, int32& OutSegment, float& OutAlpha) const;

	/** Index of the last sample at or before Alpha (0..1) of a segment's arc length. */
	static int32 SampleIndexAtDistance(const FSegment& Segment, float Alpha);

	/** Waypoint position, with reflected phantoms outside the real index range. */
	FVector ControlPoint(int32 Index) const;

	/** Point on the span from waypoint Index to Index+1, for U in [0,1]. The automatic spline,
	 *  bent at either end whose waypoint sets a custom direction. */
	FVector EvaluateSpan(int32 Index, float U) const;

	/** The automatic centripetal Catmull-Rom span, ignoring custom directions. */
	FVector EvaluateCatmullRom(int32 Index, float U) const;

	/** The span from waypoint Index to Index+1 in Hermite form: its end points and the end derivatives it is
	 *  evaluated with - automatic, stored, and turned by a custom direction, in that order. */
	void GetSpanHermite(int32 Index, FVector& OutS0, FVector& OutM0, FVector& OutS3, FVector& OutM1) const;

	/** True when the span from waypoint Index uses anything but the automatic Catmull-Rom ends. */
	bool IsSpanShaped(int32 Index) const;

	/** Point at Alpha (0..1) of a segment's arc length, so speed stays constant along it. */
	static FVector SampleByDistance(const FSegment& Segment, float Alpha);

	/** Unit direction along a segment at Alpha (0..1) of its arc length. */
	static FVector DirectionInSegment(const FSegment& Segment, float Alpha);

	TArray<FTheatreWaypoint> Waypoints;
	TArray<FSegment> Segments;
	TArray<FVector> Polyline;
	/** First non-degenerate tangent along the path - the tangent Transport starts from. */
	FVector StartDirection = FVector::ZeroVector;
	float Duration = 0.f;
};
