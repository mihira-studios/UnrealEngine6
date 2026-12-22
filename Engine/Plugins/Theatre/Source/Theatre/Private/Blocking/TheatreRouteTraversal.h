// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteTraversal - the ONE place a Route take's traversal marks (vault / hurdle / mantle / climb) are turned into what the
// planner stitches and the solver times (doc 89a slice X4). Three callers, one code path:
//   * the choreoGRAPH tray (UTheatreRouteEditService::CheckTraversal / the pin it writes) - ReadObstacleBox, MakeCrossingInput,
//     ResolveTraversal;
//   * the solve preview (TheatreRouteSolvePreview) - SolveRouteTake;
//   * the Route bake (slice X5, TheatreGenAnimBaker) - SolveRouteTake, then plays the clip over each USED item's piece.
//
// WHERE A TRAVERSAL COMES FROM - THE SEAM (lead rulings 2026-10-13, doc 89 "DETECT AND SUGGEST" + "CLIMB IS AUTOMATIC"). Everything
// downstream (crossing, clip, stitch, solve, preview, bake) consumes FTraversalRequest - "this leg has a traversal: kind, obstacle,
// optional pin / forced class" - and never asks where it came from. GatherTraversalRequests is the ONE function that makes them:
//   * SOURCE "stored": a leg event in the route file (the director's manual choice or an accepted suggestion) - an OVERRIDE, always;
//   * SOURCE "auto": TheatreRouteDetect's climb / mantle for a mark ON TOP of an obstacle - derived at preview and bake time, NOTHING
//     stored; the class it decided (with hysteresis) is forced on the crossing (FCrossingInput::ForcedClass);
//   * a stored event on a leg suppresses the auto one on that leg;
//   * vault / hurdle are NEVER automatic: TheatreRouteDetect::DetectVault only SUGGESTS them (the leg walks around until accepted);
//   * doc 91 steps 2-3 - SOURCE "auto" JUMP / DROP (lead 2026-10-14: jump-down and jump-across AUTOMATIC, across only where there is
//     no walk-around): a leg that starts on a top, is not joined to its mark, and whose ground drops away first
//     (TheatreRouteDetect::DetectJump) carries kind "jump"; it wins over an automatic climb at the same mark; a stored "jump" event is
//     the director's override (pinned: cross_point = the landing, cross_direction = take-off -> landing). Placement and validity are
//     TheatreRouteJump::ResolveJumpLeg's; the solver times it as a fixed piece of N x dt (FTraversalLeg::bJump).
// A future source (e.g. an accepted vault suggestion applied in memory) is one more producer of FTraversalRequest - nothing else moves.
//
// Per request: ResolveTraversal = the crossing's geometry (rules 1-5) -> the clip (TheatreBeatClips' selection, by the leg's gait) ->
// its facts -> take-off / landing (rule 6). A VALID item becomes a TheatreGenAnimSolveWorld::FTraversalLeg; an INVALID one is
// reported with its code + reason and the leg is solved WITHOUT it (the plain leg, exactly as before X4) - never refused, never
// silently dropped.
//
// SolveRouteTake (the preview's and the bake's solve):
//   0. build the navmesh exactly as before X4 (two anchors) and run the detector on it (every mark: reachable? up on something?);
//   0b. doc 91 step 1 - LEGS THAT START ON A TOP: when a mark is off START's walkable surface and the mark before it stands on a top
//      (TheatreRouteDetect::LegStartsOnTop - not a vault / hurdle pass-through mark), the mark is judged from the mark before, not
//      from START: ONE extra navmesh build keeping every mark's patch (a local navmesh - the take's own builds are untouched), then
//      ProbeLegFromTop (joined? same surface? rises first?) and the detector measures any climb from that top. A take with no such
//      leg makes exactly the calls it made before;
//   1. gather the requests (stored + auto) and plan each with the gait the leg is authored with (auto / blank = walk, or - route-baker/11 -
//      the gait an auto leg carries over a PASS mark: InitialLegGaits);
//   2. a take with ANY request REBUILDS its navmesh keeping the walkable patch of every mark (but a vault / hurdle's own obstacle
//      mark, which is never walked to) and every used take-off / landing (FRecastBuildParams::ExtraAnchorsUE);
//   3. a stitch pre-flight drops (INVALID NO_PATH_TO_TAKE_OFF / NO_PATH_FROM_LANDING) an item whose take-off cannot be walked to or
//      whose landing cannot be walked on from, then TheatreRouteTiming::PlanAndSolve runs on the survivors;
//   4. GAIT <-> CLIP: when the solve drives a used item's leg at a different gait than its clip was chosen for, the item is
//      re-selected ONCE with the solved gait and the take re-solved (rebuilding the navmesh if a take-off / landing moved); a gait that
//      still disagrees after that is a warning on the item, not a loop.
//   4b. APPROACH <-> CLIP (2026-10-13): a used item whose solved walk to the take-off is too short to reach its clip's entry speed
//      (WantsStandingClip) is re-selected ONCE for its class's "stand" clip and the take re-solved, so the preview times the clip the
//      bake plays. No stand clip listed for the class (or it cannot be placed): a note + warning, the clip as before. The landing
//      side is NOT switched on its own (see WantsStandingClip's caller): a too-short stop after the landing stays a solver warning.
//   5. after the solve, every leg without a traversal is probed for a vault opportunity (a suggestion; nothing changes).
// A take with NO request (no stored event, no mark up on an obstacle) keeps the one two-anchor build, the plain stitch and a
// piece-free solve - byte for byte the pre-X4 calls; the detector only READS that navmesh. (The GenAnim gate a0384c7a never reaches
// this file at all.)
//
// THE DECISION (for the bake to fingerprint, slice X5): FRouteSolveResult::DecisionFingerprint - per mark: source, class, obstacle,
// clip, rise to the whole cm. A flip of any of them changes the string.
//
// Game thread (stage reads, ground traces, asset loads). UE world, cm, Z up.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteDetect.h"
#include "Blocking/TheatreRouteJump.h"
#include "Blocking/TheatreRouteTiming.h"

class AUsdStageActor;
class FJsonObject;
class FJsonValue;
class UWorld;

namespace TheatreRouteTraversal
{
	/** Codes the planner adds to TheatreRouteCrossing::Codes (stable strings, shown on the card / preview / bake record). */
	namespace Codes
	{
		/** The crossing could not be run at all (no stage, no bounds, START, unknown kind): Reason says why. */
		inline constexpr const TCHAR* NotEvaluated = TEXT("NOT_EVALUATED");
		/** The geometry passed but no traversal clip could be chosen / read (TheatreBeatClips). */
		inline constexpr const TCHAR* Clip = TEXT("CLIP");
		/** Written by the earlier "+ Event" menu without a pin; never judged (there is no pin to compare). */
		inline constexpr const TCHAR* NotPinned = TEXT("NOT_PINNED");
		/** More than one event on one leg: which one plays is not decidable. */
		inline constexpr const TCHAR* SeveralEvents = TEXT("SEVERAL_EVENTS");
		/** A vault / hurdle mark is passed through mid-clip, so it cannot hold beats (a STOP) - the solver needs it a PASS. */
		inline constexpr const TCHAR* PassMarkHasBeats = TEXT("PASS_MARK_HAS_BEATS");
		/** The navmesh has no path from the mark before to the take-off / from the landing on to the next mark. */
		inline constexpr const TCHAR* NoPathToTakeOff = TEXT("NO_PATH_TO_TAKE_OFF");
		inline constexpr const TCHAR* NoPathFromLanding = TEXT("NO_PATH_FROM_LANDING");
		/** A stored jump whose pin (the landing / the direction) no longer matches what the marks give (1 cm, 1 deg). */
		inline constexpr const TCHAR* PinStale = TEXT("PIN_STALE");
	}

	// ---- the shared readers (tray, preview, bake) ------------------------------------------------------------------------------

	/** Theatre.Nav.AgentRadiusCm (> 0), else 34 - the crossing's documented source (FCrossingInput::AgentRadiusCm). */
	double ReadAgentRadiusCm();

	/** THE obstacle box reader: the union of the bounds of every registered primitive under the prim's generated component, measured
	 *  in that component's own rotation (unit scale; the scale lands in the half extents). Refused when nothing is generated for the
	 *  prim, when the stage folded it into a parent (its bounds would include siblings), or when nothing has bounds. */
	bool ReadObstacleBox(const AUsdStageActor& StageActor, const FString& ObstaclePath, TheatreRouteCrossing::FObstacleBox& OutBox, FString& OutError);

	/** The stage ground under a point: TheatreGround::TraceStageGround straight down from FromZ to ToZ, complex traces, static + dynamic
	 *  objects (the baker's own parameters). */
	TheatreRouteCrossing::FGroundQuery MakeStageGroundQuery(UWorld* World, double FromZ, double ToZ);

	/** The crossing's input for a traversal of Kind over ObstaclePath at mark Mark (previous Prev, next Next). The ground query spans
	 *  from 200 cm over the obstacle's top to 1000 cm under the lowest of its base and the marks. No stored pin is set. False + why. */
	bool MakeCrossingInput(const AUsdStageActor* StageActor, const FVector& Prev, const FVector& Mark, const TOptional<FVector>& Next,
		const FString& Kind, const FString& ObstaclePath, TheatreRouteCrossing::FCrossingInput& OutIn, FString& OutWhyNot);

	/** Rule 4 ran (the height is known): the geometry passed, or failed at a rule after the height (NOT_AN_OBSTACLE onward). */
	bool HeightKnown(const TheatreRouteCrossing::FCrossingGeometry& G);

	/** THE VAULT SUGGESTION'S ACCEPT (doc 89 "detect and suggest"), computed ONCE for both callers - the tray's Accept
	 *  (UTheatreRouteEditService::SubmitSuggestedTraversal) and the preview's agent-facing "accept" object (MarkTraversalToJson) - so the
	 *  two can never disagree. Accepting inserts a PASS mark ON the obstacle before the leg's mark and stores a pinned vault on it. */
	struct FSuggestedPassAccept
	{
		/** The mark the leg runs INTO: the new mark goes right before it. */
		FString InsertBeforeMark;
		/** The new mark: the midpoint of where the straight leg crosses the obstacle's footprint, at the obstacle's top. */
		FVector MarkLocation = FVector::ZeroVector;
		/** The pin to store on it (the crossing's PinPoint / PinDirection, else the mark and the straight approach - never trusted
		 *  silently: a placeholder pin reads PIN_STALE until the marks are fixed). CrossDirection is horizontal. */
		FVector CrossPoint = FVector::ZeroVector;
		FVector CrossDirection = FVector::ZeroVector;
		/** The crossing check behind the pin (the tray's log line). */
		bool bEvaluated = false;
		bool bGeometryValid = false;
		FString Code;
		FString Reason;
	};
	enum class ESuggestedPassRefusal : uint8 { None, ObstacleUnreadable, NoCrossing, SamePlace };

	/** PURE: the new mark's location rule - the MIDPOINT of where the straight From -> To crosses the box's footprint (the segment
	 *  clipped to the box's X / Y slabs in its own frame), at the box's top. False when the line no longer crosses it. */
	bool SuggestedPassMarkLocation(const TheatreRouteCrossing::FObstacleBox& Box, const FVector& From, const FVector& To, FVector& OutAt);

	/** PURE: the pin rule (UTheatreRouteEditService::ComputeTraversalPin's): Geometry's PinPoint / PinDirection when rules 1-3 named
	 *  them; else (Geometry null or no direction) the mark itself and the straight approach Prev -> Mark. */
	void SuggestedPassPin(const TheatreRouteCrossing::FCrossingGeometry* Geometry, const FVector& Prev, const FVector& Mark, FVector& OutPoint,
		FVector& OutDirection);

	/** World (game thread): ReadObstacleBox + SuggestedPassMarkLocation + MakeCrossingInput(From, the new mark, To) + SuggestedPassPin.
	 *  Out.InsertBeforeMark is left to the caller. None = Out is filled; otherwise OutWhy says why (ObstacleUnreadable: the reader's
	 *  reason; NoCrossing / SamePlace: the caller words it). */
	ESuggestedPassRefusal ComputeSuggestedPassAccept(const AUsdStageActor* StageActor, const FVector& From, const FVector& To, const FString& Kind,
		const FString& ObstaclePath, FSuggestedPassAccept& Out, FString& OutWhy);

	/** PURE: the agent contract (main agent, 2026-10-14; the choreoGRAPH agent reads it): {"insert_before_mark": name, "mark_location":
	 *  [x,y,z], "event": {"kind": "vault", "obstacle_path": str, "cross_point": [x,y,z], "cross_direction": [x,y,0], "pinned": true}}
	 *  - UE cm, the same values the tray's Accept writes (cross_direction's Z written 0, as the tray writes it). */
	TSharedRef<FJsonObject> SuggestedPassAcceptToJson(const FSuggestedPassAccept& Accept, const FString& ObstaclePath);

	/** 0 walk / 1 run / 2 sprint for those names (case-insensitive), else INDEX_NONE ("stand", "any", "auto", ""). */
	int32 GaitIndexOf(const FString& Gait);
	/** "walk" | "run" | "sprint" for 0..2, else "walk". */
	const TCHAR* GaitNameOf(int32 GaitIndex);

	/** One traversal resolved against the stage and the clip list. */
	struct FResolvedTraversal
	{
		/** Rules 1-5 ran (a crossing input could be formed). */
		bool bEvaluated = false;
		bool bGeometryValid = false;
		/** Rules 1-6 passed with a playable clip. */
		bool bValid = false;
		FString Code;
		FString Reason;
		/** Guideline breaches + the clip selection's warnings (amber, never a refusal). */
		TArray<FString> Warnings;
		TheatreRouteCrossing::FCrossingGeometry Geometry;
		/** Rule 6 (valid only when bValid). */
		TheatreRouteCrossing::FCrossingResult Crossing;
		/** The gait the clip was chosen for, the list entry, how, and the clip's numbers. */
		FString Gait;
		TheatreBeatClips::FTraversalClipEntry Entry;
		FString ClipHow;
		TheatreRouteCrossing::FTraversalClipGeometry Clip;
		double EntrySpeedCmS = 0.0;
		double ExitSpeedCmS = 0.0;
		/** A mantle / climb whose route goes on from the top: the bake holds a movement intent from the hand-off toward the next mark
		 *  (lead ruling 2026-10-14), so GASP's "With Movement Input" stopper ends the clip early and the stop / landing / exit speed
		 *  above were read that way. False for vault / hurdle and for a top that is the last mark or carries beats. */
		bool bMovementInput = false;
		/** Doc 91: a jump / drop (kind "jump"): Jump holds its placement, arc and validity; Geometry / Clip / Entry are unused, Crossing.
		 *  TakeOff / Landing mirror Jump's (for readers that only know those two). */
		bool bJump = false;
		TheatreRouteJump::FJumpLegResult Jump;
		/** 2026-11-11 - VAULT-THEN-DROP (TheatreRouteJump::PlanVaultDrop): a valid vault / hurdle whose far floor is more than
		 *  GVaultDropMinCm below its take-off. bVaultDrop false on every other traversal (and then nothing below changed). When it is
		 *  set and valid, Crossing.Landing / ExitSpeedCmS are the FALL's (its landing, its horizontal speed - the walk on carries it) and
		 *  VaultDrop.HandOff is where the clip lets go; when it is set and refused, bValid is false with its code. */
		TheatreRouteJump::FVaultDropResult VaultDrop;
	};

	/** Rules 1-5 -> the clip (by Gait, Variant overriding) -> its facts -> rule 6. In.StoredPin* is the caller's to set.
	 *  bContinuesFromTop: the obstacle mark has a next mark and no beats (ContinuesFromTop) - honoured for mantle / climb only.
	 *  THE TAKE-OFF SURFACE (lead 2026-10-14): when the placed take-off stands on another surface than the height was first measured
	 *  from (TheatreRouteCrossing::WantsTakeOffSurfacePass), everything is resolved ONCE more measured from the take-off's surface; a
	 *  take-off that still lands on another surface after that is a warning. Tray, preview and bake all come through here. */
	FResolvedTraversal ResolveTraversal(const TheatreRouteCrossing::FCrossingInput& In, const FString& Variant, const FString& Gait,
		bool bContinuesFromTop = false, double StepSeconds = 0.0);
	// StepSeconds (2026-11-11, vault-then-drop): the step a vault-then-drop's fall is quantised to; 0 = TheatreRouteJump::RouteStepSeconds()
	// (24 fps - the tray and the preview). The bake passes its own (FRouteSolveRequest::StepSeconds). Nothing else reads it. The arc is
	// NOT swept here (no world): PlanTakeTraversals sweeps it (TheatreRouteJump::SweepVaultDrop).

	/** The ONE rule for "the route goes on from this top" (lead ruling 2026-10-14): a next mark exists and the obstacle mark carries
	 *  no beats (a beat holds the character on the top, with no intent to move). Tray, preview and bake all ask this. */
	inline bool ContinuesFromTop(bool bHasNextMark, int32 NumBeatsOnMark) { return bHasNextMark && NumBeatsOnMark == 0; }

	/** Route-baker/9 (relayed lead ruling 2026-10-14): how far under its entry speed a running clip may be taken off at and still be kept
	 *  (WantsStandingClip). 0.15 = keep at >= 85 %. */
	inline constexpr double GRunClipEntryToleranceFrac = 0.15;

	/** beat_clips.json's gait name for a clip cut from a standstill (entry speed ~0). */
	inline constexpr const TCHAR* GStandGait = TEXT("stand");

	/** THE ONE RULE (route-baker/9, 2026-10-14, the coordinator's relayed lead ruling "carry the speed") for the speed the walk after a
	 *  traversal's hand-back starts at: the traversal's own exit speed (FResolvedTraversal::ExitSpeedCmS - a clip's measured out speed,
	 *  a jump's take-off speed). The PLANNER feeds it to the solver (SW::FTraversalLeg::ExitSpeedCmS -> the piece's walk-out start); the
	 *  BAKE seeds the driver with it at a clip's hand-back (UTheatreGenAnimBaker::WalkOnFromHandBack) - so the solver's walk-out model
	 *  is what the bake drives. (route-baker/8 briefly made the planner start it from rest instead; reversed.) A jump's owner already
	 *  hands back with no velocity reset, so the bake seeds only clips. Both sides cap it at the leg's cruise, as the solver does. */
	inline double WalkAfterHandBackStartCmS(double ResolvedExitSpeedCmS) { return FMath::Max(0.0, ResolvedExitSpeedCmS); }

	/** Route-baker/9 review fix (2026-10-14, "carried speed into a STOP") - THE ONE RULE's stop half: when the first driven point after a
	 *  hand-back is a non-PASS mark (a STOP / GOAL: the walk onto a landing that is a STOP 1+ cm away, or a mantle / climb landing short
	 *  of its STOP / GOAL top), the carried speed is capped at the stop ramp, sqrt(2 a_stop d) - a_stop = the walk's gait stop decel (the
	 *  bake's stop ramp, APPROACH SHAPING), d = the distance from the hand-back feet to that mark - so the walk can still stop ON the mark
	 *  instead of the settle glide braking 190 - 500 cm/s in about one tick. The solver models the same exit walk on the same curve
	 *  (TheatreGenAnimSolver::StopRampSpeedCapCmS in PieceLegWalkTimeSec), so preview and bake agree. CarriedCmS = the already-capped
	 *  WalkAfterHandBackStartCmS value. */
	inline double WalkAfterHandBackIntoStopCmS(double CarriedCmS, double StopDecelCmS2, double DistToStopCm)
	{
		return FMath::Min(FMath::Max(0.0, CarriedCmS), TheatreGenAnimSolver::StopRampSpeedCapCmS(DistToStopCm, StopDecelCmS2));
	}

	/** PURE - THE APPROACH <-> CLIP RULE (lead 2026-10-13, the sc_02 sh002 mantle that never handed off): a used item's clip is
	 *  re-selected for its class's "stand" clip when the SOLVED walk to its take-off is too short to accelerate to the clip's entry
	 *  speed from where that walk starts - rest after a STOP / START, or a PASS's carry-in (the solver's own model and numbers:
	 *  FLegResult::TakeOffShortOfEntryPiece == PieceIndex on the leg into the item's mark). Never for an item already on "stand", nor
	 *  for an event that names its clip (Variant: the director's choice wins). SolveRouteTake is its one caller (preview and bake).
	 *  ROUTE-BAKER/9 TOLERANCE (relayed lead ruling 2026-10-14, "tolerate ~15%"): the running clip is KEPT when the speed the walk can
	 *  reach at the take-off (FLegResult::ReachableTakeOffSpeedCmS) is at least (1 - GRunClipEntryToleranceFrac) of the clip's entry
	 *  speed as the leg takes it (FLegResult::TakeOffSpeedCmS = the entry capped at the leg's cruise); below that it swaps, as before.
	 *  Evidence: the sc_02 sh002 run-gait bake played the run mantle at 448 of its 500 cm/s (10.4 % under) and landed 2.01 cm from plan. */
	bool WantsStandingClip(const TheatreGenAnimSolver::FLegResult& Leg, int32 PieceIndex, const FString& Gait, const FString& Variant);

	// ---- a whole take ---------------------------------------------------------------------------------------------------------

	enum class ETraversalSource : uint8
	{
		/** A leg event in the route file (manual or an accepted suggestion): an override. */
		Stored,
		/** TheatreRouteDetect's automatic climb / mantle for a mark on top of an obstacle: nothing stored. */
		Auto,
	};
	/** "stored" | "auto". */
	const TCHAR* LexToString(ETraversalSource Source);

	/** THE SEAM: one traversal on the leg into MarkIndex, whatever produced it (see the file header). UE world cm. */
	struct FTraversalRequest
	{
		ETraversalSource Source = ETraversalSource::Stored;
		int32 MarkIndex = INDEX_NONE;
		/** Stored: the event's name; auto: "auto". */
		FString Name;
		/** vault | hurdle | mantle (an automatic one is always "mantle"; its class says mantle or climb). */
		FString Kind;
		FString ObstaclePath;
		FString Variant;
		/** Stored only: the pin the crossing checks the marks against (an auto request has none and needs none). */
		bool bPinned = false;
		TOptional<FVector> CrossPoint;
		TOptional<FVector> CrossDirection;
		/** Auto only: the class the detector decided (forced on the crossing, so the two never disagree near the split). */
		TOptional<TheatreRouteCrossing::ETraversalClass> ForcedClass;
		/** Kind "jump" (auto or stored): the leg's jump facts (TheatreRouteDetect::DetectJump), set by SolveRouteTake. */
		TOptional<TheatreRouteDetect::FJumpDetection> Jump;
	};

	/** marks[].events[] of the route view -> STORED requests (mark order, then event order). False only for a malformed event object. */
	bool ParseEvents(const TArray<TSharedPtr<FJsonValue>>& MarkValues, TArray<FTraversalRequest>& OutEvents, FString& OutError);

	/** What the planner needs per mark. */
	struct FMarkFacts
	{
		FVector Location = FVector::ZeroVector;
		/** The mark's name (card sentences); may be empty. */
		FString Name;
		/** The leg INTO this mark's authored gait ("", "auto", "walk", "run", "sprint"). */
		FString AuthoredGait;
		/** Route-baker/11: the leg INTO this mark's authored travel seconds (< 0 = blank) - TheatreGenAnimSolver::AutoGaitCarriesThroughPass
		 *  reads it. */
		double TravelSeconds = -1.0;
		int32 NumBeats = 0;
	};

	/** Route-baker/11: the gait every leg's traversal is FIRST planned with (index 0 = START, ""): the leg's authored walk / run / sprint;
	 *  an auto leg that TheatreGenAnimSolver::AutoGaitCarriesThroughPass says carries (out of a PASS - an interior mark with no beats,
	 *  TheatreRouteTiming's rule - with blank travel) takes the previous leg's entry here, transitively; any other auto leg walk (the
	 *  solver's own choice for blank travel; an auto leg with an authored time may solve faster - SolveRouteTake re-selects). */
	TArray<FString> InitialLegGaits(const TArray<FMarkFacts>& Marks);

	struct FTakeTraversal
	{
		FTraversalRequest Event;
		FResolvedTraversal Resolved;
		/** Vault / hurdle with a valid geometry: the obstacle mark is crossed mid-clip (straddled). */
		bool bStraddlesMark = false;
		/** Fed to the solver (valid, and not dropped by the stitch pre-flight). */
		bool bUsed = false;
		/** Not used: the code + plain reason ("the traversal is ignored: ..."). Equal to Resolved's for a crossing / clip refusal. */
		FString IgnoredCode;
		FString IgnoredReason;
		/** The solve drove the leg at another gait than the clip was first chosen for, and the item was re-selected (GaitBefore -> Gait). */
		bool bGaitReselected = false;
		FString GaitBefore;
		/** The solved gait of the leg into the obstacle mark (INDEX_NONE before any solve). */
		int32 SolvedLegGaitIndex = INDEX_NONE;
		/** Index into the solver's pieces (FSolveParams / FSolveResult ::TraversalPieces) when used; else INDEX_NONE. */
		int32 PieceIndex = INDEX_NONE;
		/** The leg the stitch got (when used). */
		TheatreGenAnimSolveWorld::FTraversalLeg Leg;
		/** A jump re-planned at the speed the solved walk actually reaches at its take-off (doc 91 section 2, once): that speed. Unset =
		 *  the cruise of the item's gait. Route-baker/10, a jump with a RUN-UP: the solved leg's cruise (the speed the walk has where the
		 *  run-up starts). */
		TOptional<double> JumpSpeedCmS;
		/** Route-baker/10, the same one re-plan: the speed the SOLVED run-up reached at the take-off when it fell short of the plan - the
		 *  jump is re-planned at that (TheatreRouteJump::FJumpLegInput::RunUpReachCapCmS). Unset = no cap. */
		TOptional<double> JumpRunUpCapCmS;
	};

	struct FTakeTraversalPlan
	{
		TArray<FTakeTraversal> Items;
		/** The take carries at least one event (valid or not) - what turns the extra prune anchors on. */
		bool bTakeHasEvents = false;
	};

	/** Resolves every request with the gait the leg into its mark is first planned with (InitialLegGaits). Never fails: every problem
	 *  is an item's IgnoredCode / IgnoredReason. A STORED request must be pinned (an auto one carries no pin). */
	void PlanTakeTraversals(const AUsdStageActor* StageActor, const TArray<FMarkFacts>& Marks, const TArray<FTraversalRequest>& Events,
		FTakeTraversalPlan& Out, double StepSeconds = 0.0);

	/** The measured cruise (cm/s) of a gait (0 walk / 1 run / 2 sprint; INDEX_NONE = walk) in the current gait style - a jump's
	 *  first-plan run-up speed. */
	double GaitCruiseCmS(int32 GaitIndex);

	/** The used items' legs, in item order; sets each used item's PieceIndex (and clears the others'). */
	TArray<TheatreGenAnimSolveWorld::FTraversalLeg> UsedLegs(FTakeTraversalPlan& Plan);
	/** The extra prune anchors: empty when the take has no event; else every mark except a USED vault / hurdle's own obstacle mark
	 *  (crossed mid-clip, never walked to), then each used item's take-off and landing. */
	TArray<FVector> ExtraAnchors(const FTakeTraversalPlan& Plan, const TArray<FMarkFacts>& Marks);

	// ---- the detector's world-side probes (the facts TheatreRouteDetect decides on) --------------------------------------------

	/** The tray's obstacle rule, shared: /world/{scope}/prp|fol/{slot}/... -> the slot prim; /world/{scope}/env/... -> the piece itself;
	 *  anything else -> "" (not an obstacle). Pure string work. */
	FString ResolveObstaclePrimPath(const FString& AnyPrimPath);

	/** The climb probe at one mark, on a built navmesh (see TheatreRouteDetect::FClimbProbe): the stage surface under the mark (and the
	 *  obstacle it belongs to); reachable = a path from START ends within a step of that surface; the nearest walkable point in
	 *  40 cm-thick slabs from GProbeTopGapCm to GProbeDepthCm below the surface, the first slab with one wins (Detour's nearest-poly
	 *  query measures from its box's centre, so one deep box would prefer a far floor to a near one). */
	TheatreRouteDetect::FClimbProbe ProbeClimbAtMark(UWorld* World, const AUsdStageActor* StageActor, const TheatreGenAnimSolveWorld::FWorldNavmesh& Nav,
		const FVector& StartUE, const FVector& MarkUE);

	/** Doc 91 step 1 - the facts for a leg that starts on a top (TheatreRouteDetect::FLegFromTop), on a navmesh built keeping EVERY
	 *  mark's walkable patch: joined = a path from the start's surface to the mark's whose first point is within a step (GStepUpCm) of
	 *  the start's surface and last point within a step of the mark's (the navmesh snaps a point on a small top down to the floor - the
	 *  same guard as the no-climb-down refusal), each within the snap radius horizontally; the profile = the stage ground every
	 *  GLegProfileStepCm along the straight line, start and mark included (traced from GProbeUpCm over the higher surface). */
	TheatreRouteDetect::FLegFromTop ProbeLegFromTop(UWorld* World, const TheatreGenAnimSolveWorld::FWorldNavmesh& EveryMarkNav,
		const FVector& StartUE, double StartSurfaceZ, const FVector& MarkUE, double MarkSurfaceZ);

	/** The obstacles a leg's straight line runs into: one complex object trace From -> To at GVaultProbeHeightCm over the ground under
	 *  From, each hit resolved to its obstacle prim (ResolveObstaclePrimPath), measured (ReadObstacleBox) and grounded (the stage
	 *  ground one agent radius before the hit). Duplicates (several faces of one prim) are reported once. */
	TArray<TheatreRouteDetect::FLineObstacle> ProbeLineObstacles(UWorld* World, const AUsdStageActor* StageActor, const FVector& From, const FVector& To);

	/** TWO-WAY DEFAULT: the vault probe's height over the ground - below the widened guideline's lowest obstacle (50 cm), so every
	 *  obstacle a vault could be suggested for is hit. */
	inline constexpr double GVaultProbeHeightCm = 40.0;

	/** THE SEAM's producer: the stored events, plus an automatic mantle / climb for every mark (but START) the detector says is up on an
	 *  obstacle - unless a stored event is on that leg (the override). */
	TArray<FTraversalRequest> GatherTraversalRequests(const TArray<FTraversalRequest>& Stored, const TArray<TheatreRouteDetect::FClimbDetection>& ClimbPerMark,
		const TArray<TheatreRouteDetect::FJumpDetection>& JumpPerMark = TArray<TheatreRouteDetect::FJumpDetection>());
	// Doc 91: a mark whose JumpPerMark decision is Jump or NotOffered gets an automatic "jump" request (NotOffered resolves INVALID with
	// its code, so the card says why) INSTEAD of any automatic climb there; a stored event on the leg still overrides both.

	struct FRouteSolveRequest
	{
		UWorld* World = nullptr;
		const AUsdStageActor* StageActor = nullptr;
		/** Locations, travel, gait (hold / turn are fed per pass from the timing plan). Index 0 = START. */
		TArray<TheatreGenAnimSolver::FMarkInput> SolverMarks;
		/** Parallel to SolverMarks: beats per mark (a straddled obstacle mark must have none). */
		TArray<int32> NumBeats;
		TArray<FTraversalRequest> Events;
		TArray<TheatreRouteTiming::FMarkInput> TimingMarks;
		TheatreRouteTiming::FOptions TimingOptions;
		double StartYawDeg = 0.0;
		double TurnRateDegS = 0.0;
		double Leg1StartSpeedCmS = 0.0;
		/** Doc 103 (pre-shot start): the shot second START is LEFT at, <= 0 (TheatreRouteInStride::SnapStartSeconds). Every solve of this
		 *  request is shifted by it (TheatreGenAnimSolver::ShiftSolveTimes), so its times stay shot-relative. 0 = every take before doc 103. */
		double StartTimeSec = 0.0;
		FBox SearchBox = FBox(ForceInit);
		/** Optional: a solve's marks -> their driven points (the bake's IndexDrivenMarks); false + an error stops the solve. Unset = the
		 *  preview's rule (a non-PASS mark that maps to exactly one driven point; a PASS gets none). */
		TFunction<bool(const TheatreGenAnimSolveWorld::FWorldSolveOutput& Solve, TheatreRouteTiming::FSolvedPath& OutPath, FString& OutError)> MapSolvedPath;
		/** The detector's hysteresis memory: a mark's previous climb decision (class + obstacle), e.g. from the last bake record (X5).
		 *  Empty (the preview today) = the plain edges decide. */
		TMap<int32, TPair<TheatreRouteDetect::EClimbClass, FString>> PreviousClimb;
		/** Probe legs for vault suggestions after the solve (the preview: yes; a bake may skip it - it changes nothing). */
		bool bSuggestVaults = true;
		/** The bake's fixed step (1 / (fps x GSubsteps)); 0 = TheatreRouteJump::RouteStepSeconds() (24 fps). A jump's flight is a whole
		 *  number of these steps, so the bake (step 5b) must pass ITS step. */
		double StepSeconds = 0.0;
		/** Doc 95 "As built (arrive facing + proposal victim)": implicit approach points (TheatreGenAnimSolveWorld::FLegApproach) every solve
		 *  of this request paths through - today only a takedown attacker's contact mark (TheatreFightPairs::MakeContactApproach). Empty on
		 *  every other take: the solves this function has always made. What each did: FRouteSolveResult::Solve.Approaches. */
		TArray<TheatreGenAnimSolveWorld::FLegApproach> Approaches;
		/** Doc 129 ("Loosen a group"): the take's pace (TheatreRouteTiming::FLooseValues::PacePercent). Every solve of this request then runs
		 *  on the paced gait table (TheatreGenAnimSolveWorld::SolveOnBuiltNavmesh). Unset = the measured table untouched, byte for byte. */
		TOptional<double> PacePercent;
	};

	struct FRouteSolveResult
	{
		bool bOk = false;
		FString FailedStage;
		FString Message;
		/** The navmesh the final solve ran on (kept for the caller's later passes, e.g. the bake's determinism re-run). */
		TheatreGenAnimSolveWorld::FWorldNavmesh Nav;
		TheatreGenAnimSolveWorld::FWorldSolveOutput Solve;
		TheatreRouteTiming::FTwoPassResult TwoPass;
		FTakeTraversalPlan Traversals;
		int32 NumNavBuilds = 0;
		/** At least one item was re-selected for its solved gait (the take was then re-solved). */
		bool bGaitReselected = false;
		/** Plain sentences: re-selections, dropped items, a gait that still disagrees. */
		TArray<FString> Notes;
		/** Per mark (index 0 = START, never probed): the detector's climb decision, and the vault suggestion for the leg INTO the mark. */
		TArray<TheatreRouteDetect::FClimbDetection> ClimbPerMark;
		TArray<TheatreRouteDetect::FVaultSuggestion> VaultPerMark;
		/** Per mark, beside VaultPerMark: the suggestion's Accept (ComputeSuggestedPassAccept - what the tray's Accept writes); unset when
		 *  nothing is suggested or the Accept cannot be computed. Read by MarkTraversalToJson's "suggestion.accept". */
		TArray<TOptional<FSuggestedPassAccept>> VaultAcceptPerMark;
		/** Doc 91, per mark: the jump decision for the leg INTO the mark (None for every leg that does not start on a top). */
		TArray<TheatreRouteDetect::FJumpDetection> JumpPerMark;
		/** Doc 91 step 3, per mark: the leg into it is a straight walk on a small top (TheatreGenAnimSolveWorld StraightLegInto). */
		TArray<bool> StraightLegInto;
		/** Per mark: "none" or "<source>|<class>|<obstacle>|<clip>|rise=<cm>|<used or the ignored code>", plus "|arrive=landing" on a
		 *  used mantle / climb whose landing is the mark's arrival (lead ruling 2026-10-13); joined with ";" in DecisionFingerprint - the
		 *  value the bake records (X5) so a flipped decision reads the take out of date. */
		TArray<FString> MarkDecisions;
		FString DecisionFingerprint;
		/** Doc 103 review: every solve of this take was re-timed by TheatreGenAnimSolver::ApplyStopRampAcrossPass (the take has a pre-shot
		 *  start or an onArrival turn - UsesStopRampAcrossPass). The bake's re-run reads it to solve the same way. */
		bool bStopRampAcrossPass = false;
	};

	/** Doc 103 review: the scope of TheatreGenAnimSolver::ApplyStopRampAcrossPass - a take with a pre-shot start (InStartTimeSec < 0) or
	 *  a first beat of a mark after START that is an onArrival turn. False for every other take (their solves are unchanged). */
	bool UsesStopRampAcrossPass(double InStartTimeSec, const TArray<TheatreRouteTiming::FMarkInput>& InTimingMarks);

	/** The solve (see the file header). Out.bOk false = FailedStage / Message (and Out.Traversals still says what each item was). */
	void SolveRouteTake(const FRouteSolveRequest& Req, FRouteSolveResult& Out);

	/** One item for the preview / a log (UE cm, seconds from the take start; null where unknown). Solved = the final solve (may be null). */
	TSharedRef<FJsonObject> ItemToJson(const FTakeTraversal& Item, const TheatreGenAnimSolveWorld::FWorldSolveOutput* Solve);

	/** One line for a log. */
	FString DescribeItem(const FTakeTraversal& Item);

	/** The preview / take view's per-mark block: {source: auto|stored|none, kind, class, obstacle_path, rise_cm, used, code, reason,
	 *  detection, suggestion (text or null), decision, arrival (a used mantle / climb: {at_landing, landing_past_mark_cm,
	 *  landing_off_mark_cm, arrives_at, text}, else null)}. ItemToJson carries the same "arrival". */
	TSharedRef<FJsonObject> MarkTraversalToJson(const FRouteSolveResult& Result, int32 MarkIndex);
}
