// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteDetect - DETECT traversal opportunities from geometry (doc 89, lead rulings 2026-10-13 "DETECT AND SUGGEST" and
// "CLIMB IS AUTOMATIC"). PURE, next to TheatreRouteCrossing: plain facts in, a decision out; no world, no navmesh, no UObject. The
// world-facing probes that gather the facts live in TheatreRouteTraversal (one place, shared by the preview, the bake and - later -
// the tray card and the agent tools).
//
//   * CLIMB / MANTLE NEED (automatic, nothing stored): a mark that is NOT reachable on the walkable surface and stands on a surface
//     rising above the nearest walkable point within GNearWalkableSearchCm. rise < GStepUpCm: a step (plain walking, nothing);
//     GStepUpCm .. GMantleClimbSplitCm: mantle; above: climb; above GClimbGuideMaxCm: climb + a warning (a guideline, never INVALID).
//     The two class edges carry a FIXED hysteresis band (GHysteresisCm): within it, a previous decision for the same mark and obstacle
//     is kept, so a mark that moves by a centimetre near an edge does not flip its clip. Without a previous decision the plain edges
//     decide. Deterministic: the same facts and the same previous decision give the same answer, bit for bit.
//   * A LEG THAT STARTS ON A TOP (doc 91 step 1; lead 2026-10-14 "i should be able to designate a climb from wherever i want"): when
//     the mark before stands on a top (off START's walkable surface, and not a vault / hurdle pass-through mark), the mark is judged
//     from THAT top, not from START or the floor: joined to it on a navmesh that keeps every mark's patch -> walked; the ground along
//     the straight line never leaves its surface by a step -> walked straight on the top; else the rise is measured from the top's
//     surface (TheatreRouteCrossing::HeightReferenceZ) - a climb from the top when the line rises onto the mark's obstacle first;
//     across a dip, or down / level and not joined, nothing automatic (jumps are doc 91 steps 2-3). FClimbProbe::FromTop.
//   * VAULT / HURDLE OPPORTUNITY (suggest only; the take walks around until accepted): the straight line between two consecutive marks
//     is blocked by an obstacle whose height / depth is in or near the vault guideline (TheatreRouteCrossing::GVaultGuide* widened by
//     GVaultSuggestMarginCm); reported with the walk-around's extra length.
//
// FINGERPRINT: a decision prints to a stable string (ClimbFingerprint) - class, obstacle, rise to the whole cm - which the Route bake
// (slice X5) records, so a decision that flips later reads the take out of date.
// UE world space, cm, Z up.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteCrossing.h"

namespace TheatreRouteDetect
{
	// ---- the fixed numbers (stability, not look - coordinator default under the lead's ruling) -------------------------------------

	/** A rise below this is a step: plain walking. RULED (doc 89 "DETECT AND SUGGEST": "<45 cm = a step"). */
	inline constexpr double GStepUpCm = 45.0;
	/** Mantle up to (and including) this rise, climb above (lead D4 - the same split the crossing uses). */
	inline constexpr double GMantleClimbSplitCm = TheatreRouteCrossing::GMantleClimbSplitCm;
	/** Above this a climb still plays, with a warning (doc 89: ">275 warning"). */
	inline constexpr double GClimbGuideMaxCm = TheatreRouteCrossing::GClimbGuideMaxHeightCm;
	/** TWO-WAY DEFAULT: the hysteresis half-band around GStepUpCm and GMantleClimbSplitCm. Inside [edge - band, edge + band] a previous
	 *  decision is kept. 5 cm = one navmesh vertical cell (Theatre.Nav.CellHeightCm default): the walkable point's height is only known
	 *  to a cell, so a band one cell wide absorbs that rounding; far below any difference a director would see between the clips. */
	inline constexpr double GHysteresisCm = TheatreRouteCrossing::GClassHysteresisCm;
	/** TWO-WAY DEFAULT: "a short horizontal distance" - the nearest walkable point must lie within this of the mark, horizontally. A bit
	 *  more than half the deepest box a mantle mark could sit in the middle of (2 x 150 cm top would be 300 deep; 150 covers a mark at
	 *  most 150 cm in from the edge). Beyond it the mark is simply off the walkable surface (no climb is inferred). */
	inline constexpr double GNearWalkableSearchCm = 150.0;
	/** TWO-WAY DEFAULTS for the world-side probe's vertical window under the surface: from 2 navmesh cells below it (excludes the mark's
	 *  own surface) to well past a climb's top band. */
	inline constexpr double GProbeTopGapCm = 10.0;
	inline constexpr double GProbeDepthCm = 450.0;
	/** TWO-WAY DEFAULT: an obstacle within this of the vault guideline (height 70-110, depth <= 60) is still suggested. */
	inline constexpr double GVaultSuggestMarginCm = 20.0;

	enum class EClimbClass : uint8
	{
		None,   // reachable, or nothing walkable near: no climb
		Step,   // rise < GStepUpCm: walk
		Mantle,
		Climb,
	};
	const TCHAR* LexToString(EClimbClass Class);
	bool ParseClimbClass(const FString& Text, EClimbClass& Out);

	// ---- climb / mantle --------------------------------------------------------------------------------------------------------

	/** TWO-WAY DEFAULT (doc 91 section 1.3): the ground profile along a leg that starts on a top is sampled every this many cm. */
	inline constexpr double GLegProfileStepCm = 5.0;

	/** The ground along a leg's straight line, read from the surface it starts on (ClassifyLegProfile). */
	enum class ELegProfile : uint8
	{
		Unknown,     // no samples
		SameSurface, // never leaves the start surface by a step (GStepUpCm) - in either direction
		RisesFirst,  // the first departure is UP by a step or more (onto the next obstacle, no dip before it)
		DipsFirst,   // the first departure is DOWN by a step or more, or a sample with no ground at all (a gap)
	};
	const TCHAR* LexToString(ELegProfile Profile);

	/** PURE. GroundAlong: the stage ground at points along the straight line, start first, mark last (unset = no ground there). */
	ELegProfile ClassifyLegProfile(double StartSurfaceZ, TConstArrayView<TOptional<double>> GroundAlong);

	/** The leg into a mark starts on a top (TheatreRouteTraversal::ProbeLegFromTop's facts). */
	struct FLegFromTop
	{
		/** The mark before (where the leg starts) and the stage surface under it. */
		FVector Start = FVector::ZeroVector;
		double StartSurfaceZ = 0.0;
		/** A navmesh path that keeps every mark's walkable patch joins the start to the mark, each end within a step of its surface. */
		bool bJoined = false;
		ELegProfile Profile = ELegProfile::Unknown;
		/** Review fix 4: the obstacle prim the start stands on (the mark before's FClimbProbe::ObstaclePath), and whether the every-mark
		 *  navmesh was built at all - a straight walk on a top needs BOTH ends on the SAME prim and a navmesh that could have joined them. */
		FString StartObstaclePath;
		bool bEveryMarkNavOk = false;
	};

	/** What the world-side probe found at a mark (TheatreRouteTraversal::ProbeMark). */
	struct FClimbProbe
	{
		FVector Mark = FVector::ZeroVector;
		/** The stage surface under the mark (unset = none). */
		TOptional<double> SurfaceZ;
		/** The mark is reachable on the route's walkable surface at its own height (a path from START ends within a step of it). */
		bool bReachable = false;
		/** The nearest walkable point LOWER than the surface (the probe searches from GProbeTopGapCm below it down to GProbeDepthCm
		 *  below it - so the mark's own top, kept as an island, is never its own answer), within GNearWalkableSearchCm horizontally
		 *  (unset = none). */
		TOptional<FVector> NearestWalkable;
		/** The obstacle the mark stands on (its prim and box), when one could be resolved. */
		FString ObstaclePath;
		TOptional<TheatreRouteCrossing::FObstacleBox> ObstacleBox;
		/** Set when the leg into this mark starts on a top (LegStartsOnTop): the rule then measures from that top and bReachable (from
		 *  START) is not used - the mark is judged from the leg's own start. Unset = the leg starts on START's walkable surface, where
		 *  "a path from START" and "a path from the mark before" are the same question (one connected surface). */
		TOptional<FLegFromTop> FromTop;
	};

	/** THE RULE for "the leg out of this mark starts on a top": the mark is off START's walkable surface (not reachable), stands on a
	 *  stage surface, and is not a vault / hurdle pass-through mark (crossed mid-clip, its leg out starts at the landing on the far
	 *  ground). PURE. Never true for START (index 0) - the caller does not ask. */
	bool LegStartsOnTop(const FClimbProbe& MarkProbe, bool bMarkIsPassThrough);

	struct FClimbDetection
	{
		/** A mantle / climb is needed (Class Mantle or Climb) - the planner then plays it automatically. */
		bool bNeeded = false;
		EClimbClass Class = EClimbClass::None;
		/** Surface - HeightReferenceZ(the surface the leg takes off from): the nearest walkable point below, or (FClimbProbe::FromTop) the
		 *  top the leg starts on. Set whenever both were found. */
		TOptional<double> RiseCm;
		/** The rise was measured from the top the leg starts on (FClimbProbe::FromTop), not from the walkable ground below. */
		bool bFromTop = false;
		/** Doc 91 step 3: the mark is on the same top as the leg's start, NOT joined on the navmesh (a small top eroded away) but the
		 *  ground along the straight line never leaves it - the stitch walks this leg as a straight segment, no navmesh query. */
		bool bWalkStraightOnTop = false;
		FString ObstaclePath;
		/** The obstacle's side face toward the nearest walkable point: the box axis (0 X, 1 Y), the sign of its outward normal, and that
		 *  normal in world space (horizontal, unit). INDEX_NONE / zero without a box. */
		int32 FaceAxis = INDEX_NONE;
		int32 FaceSign = 0;
		FVector FaceNormal = FVector::ZeroVector;
		/** The previous decision kept inside the hysteresis band. */
		bool bHysteresisHeld = false;
		/** One plain sentence: what was decided and why. */
		FString Reason;
		TArray<FString> Warnings;
	};

	/** The climb rule (file header). Previous: this mark's previous decision (same obstacle) - unset = none, the plain edges decide. */
	FClimbDetection DetectClimb(const FClimbProbe& Probe, const TOptional<EClimbClass>& Previous = TOptional<EClimbClass>(),
		const FString& PreviousObstaclePath = FString());

	/** Class from a rise with the hysteresis rule (exposed for tests). */
	EClimbClass ClassifyRise(double RiseCm, const TOptional<EClimbClass>& Previous, bool* bOutHeld = nullptr);

	/** Stable text a bake records: "<class>|<obstacle>|rise=<whole cm>" ("none" for no climb). */
	FString ClimbFingerprint(const FClimbDetection& D);

	// ---- jump down / jump across (doc 91 section 1.2; lead 2026-10-14: both AUTOMATIC, across only where there is no walk-around) ----

	/** INVALID codes a jump decision can carry (stable strings; TheatreRouteJump::Codes adds the placement's). */
	namespace JumpCodes
	{
		/** Across a dip, the mark's surface is a step or more ABOVE the leg's start: jumping up is not offered. */
		inline constexpr const TCHAR* JumpUpNotOffered = TEXT("JUMP_UP_NOT_OFFERED");
		/** Level case: the ground never comes back to the mark's height along the line - nothing to land on. */
		inline constexpr const TCHAR* JumpNoLanding = TEXT("JUMP_NO_LANDING");
	}

	/** TWO-WAY DEFAULT (doc 91 section 1.3): an edge found between two profile samples is refined by halving to this. */
	inline constexpr double GJumpEdgeRefineCm = 0.1;

	enum class EJumpDecision : uint8
	{
		/** No jump on this leg (walked, a climb, or nothing leaves the start's surface). */
		None,
		/** A jump / drop is needed - automatic (TheatreRouteJump::ResolveJumpLeg decides drop vs gap and places it). */
		Jump,
		/** The leg leaves its surface but cannot be jumped: INVALID (Code + Reason). */
		NotOffered,
	};

	/** The jump facts of one leg: the straight line Start -> Mark (horizontal), and its two edges. UE world cm. */
	struct FJumpDetection
	{
		EJumpDecision Decision = EJumpDecision::None;
		/** NotOffered: one of JumpCodes. */
		FString Code;
		/** One plain sentence: what was decided and why. */
		FString Reason;
		FVector Start = FVector::ZeroVector;
		double StartSurfaceZ = 0.0;
		FVector Mark = FVector::ZeroVector;
		double MarkSurfaceZ = 0.0;
		/** Horizontal unit Start -> Mark, and the leg's horizontal length. */
		FVector Direction = FVector::ZeroVector;
		double LegLengthCm = 0.0;
		/** Distances along the line from Start: the last point still on the start's surface (the take-off edge), and the first point
		 *  back within a step of the mark's surface after it (the landing edge; equal-ish to the take-off edge for a step-off onto lower
		 *  ground). Set when Decision != None (the landing edge only when one was found). */
		double TakeOffEdgeCm = 0.0;
		double LandingEdgeCm = 0.0;
		/** The two edges at their surfaces. */
		FVector TakeOffEdge = FVector::ZeroVector;
		FVector LandingEdge = FVector::ZeroVector;
		/** LandingEdgeCm - TakeOffEdgeCm, and StartSurfaceZ - MarkSurfaceZ (> 0 = down). */
		double GapCm = 0.0;
		double DropCm = 0.0;
	};

	/** THE JUMP RULE (doc 91 section 1.2, rule 3) on a leg that is NOT joined to its mark on the walkable surface (the caller's
	 *  precondition - a leg with a walk-around is never automatic). PURE; GroundAt is the injected stage ground (the world probe's
	 *  MakeStageGroundQuery, a test's function). The profile is sampled every GLegProfileStepCm, each edge refined to GJumpEdgeRefineCm:
	 *    * never leaves the start's surface by a step       -> None (walked straight on the top);
	 *    * leaves it UPWARD first                            -> None (a climb from the top - TheatreRouteDetect::DetectClimb's);
	 *    * leaves it downward, the mark a step or more ABOVE -> NotOffered JUMP_UP_NOT_OFFERED;
	 *    * otherwise the landing edge = the first point after the take-off edge back within a step of the mark's surface; none ->
	 *      NotOffered JUMP_NO_LANDING; else Jump. */
	FJumpDetection DetectJump(const FVector& Start, double StartSurfaceZ, const FVector& Mark, double MarkSurfaceZ,
		const TheatreRouteCrossing::FGroundQuery& GroundAt);

	// ---- vault / hurdle --------------------------------------------------------------------------------------------------------

	/** An obstacle the world-side probe found on a leg's straight line. GroundZ = the stage ground in front of it (toward From). */
	struct FLineObstacle
	{
		FString Path;
		TheatreRouteCrossing::FObstacleBox Box;
		double GroundZ = 0.0;
	};

	struct FVaultSuggestion
	{
		bool bSuggested = false;
		/** The leg INTO this mark. */
		int32 ToMarkIndex = INDEX_NONE;
		FString ObstaclePath;
		double HeightCm = 0.0;
		/** The footprint's length along the straight line. */
		double DepthCm = 0.0;
		/** Straight From -> To, the walked (solved) leg, and the difference: what walking around costs. */
		double StraightCm = 0.0;
		double WalkedCm = 0.0;
		double DetourCm = 0.0;
		/** "vault available (<obstacle> in the way, 100 cm tall, 30 cm deep; walking around adds 240 cm)". */
		FString Text;
		/** The obstacles on the line that were NOT suggested, each with why (too tall, too deep, ...). */
		TArray<FString> Rejected;
	};

	/** The vault rule (file header): the FIRST obstacle along From -> To (horizontal) whose footprint the straight line crosses with
	 *  both ends outside it, and whose height / depth is within the widened guideline. WalkedCm: the solved leg's length (< 0 = unknown;
	 *  the detour is then not reported). */
	FVaultSuggestion DetectVault(int32 ToMarkIndex, const FVector& From, const FVector& To, TConstArrayView<FLineObstacle> Obstacles, double WalkedCm);
}
