// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "Blocking/TheatreMarkStyle.h"
#include "TheatreGenAnimPathComponent.generated.h"

/** How one take's trajectory reads on screen (doc 55 PF12). MarksOnly = STALE/NEVER_BAKED/
 *  MISSING_CACHE, no path at all - "the path is drawn after the next navmesh solve" (D15, F-7).
 *  Plain C++ enum (not UENUM) - purely internal to this component's drawing, never a UPROPERTY,
 *  consistent with the plain structs below it in this file. */
enum class ETheatreGenAnimPathStyle : uint8
{
	/** FRESH / SOLVER_DRIFT of the carded take: solid violet trajectory. */
	Solid,
	/** Card closed: every ACTIVE take, grey, dashed. */
	Templated,
	/** Card open, "Show other takes" on: other characters' active takes, dim. */
	Ghost,
	/** STALE / NEVER_BAKED / MISSING_CACHE: no polyline, marks only. */
	MarksOnly
};

/** One mark's ground-disc marker (doc 55 S9: "ground discs per mark, kind colours; selected white"). */
struct FTheatreGenAnimPathMark
{
	FVector Location = FVector::ZeroVector;
	FLinearColor Colour = FLinearColor::White;
	bool bSelected = false;
};

/** One take's worth of drawing: its trajectory (may be empty) plus its marks. */
struct FTheatreGenAnimPathEntry
{
	TArray<FVector> Polyline;
	TArray<FTheatreGenAnimPathMark> Marks;
	ETheatreGenAnimPathStyle Style = ETheatreGenAnimPathStyle::MarksOnly;
	FLinearColor LineColour = TheatreMarkStyle::SolidColour;
};

/** One D10 proximity warning's closest-approach point, drawn as a red line (doc 55 S9). */
struct FTheatreGenAnimProximityLine
{
	FVector PointA = FVector::ZeroVector;
	FVector PointB = FVector::ZeroVector;
};

/**
 * Draws every GenAnim take currently on screen: baked trajectories (solid/templated/ghost per
 * PF12), mark ground-discs, and D10 proximity lines.
 *
 * Copy-adapted from Source/TheatreWaypointEditor/Private/TheatreWaypointPathComponent.h/.cpp
 * (PF1) - a real primitive with its own FPrimitiveSceneProxy at SDPG_Foreground rather than a
 * component visualizer, because the standalone Theatre shell never runs component visualizers; a
 * primitive renders through the ordinary scene renderer in both hosts. Points are supplied in
 * WORLD space; the component itself sits at the origin.
 *
 * Unlike the waypoint version this draws MULTIPLE takes' worth of geometry at once (one entry per
 * take) plus a separate list of proximity lines, so it holds an array of entries rather than one
 * polyline/knot pair.
 */
UCLASS()
class UTheatreGenAnimPathComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UTheatreGenAnimPathComponent();

	/** Replace every drawn take entry. */
	void SetEntries(const TArray<FTheatreGenAnimPathEntry>& InEntries);

	/** Replace the drawn D10 proximity lines (doc 55 PF11/S9). */
	void SetProximityLines(const TArray<FTheatreGenAnimProximityLine>& InLines);

	/** Clear everything currently drawn. */
	void ClearAll();

	const TArray<FTheatreGenAnimPathEntry>& GetEntries() const { return Entries; }
	const TArray<FTheatreGenAnimProximityLine>& GetProximityLines() const { return ProximityLines; }

	/** Half-extent / radius of the ground disc drawn at each mark, in UE cm. */
	float GetMarkDiscRadius() const { return MarkDiscRadius; }

	// ~UPrimitiveComponent
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	// ~End UPrimitiveComponent

private:
	/** Recompute Bounds from the current points and push the new geometry to the render thread. */
	void RebuildAndPush();

	TArray<FTheatreGenAnimPathEntry> Entries;
	TArray<FTheatreGenAnimProximityLine> ProximityLines;

	/** Union of every drawn point, used for CalcBounds. Invalid while nothing is drawn. */
	FBox PointBounds = FBox(ForceInit);

	float MarkDiscRadius = TheatreMarkStyle::MarkDiscRadiusCm;
};
