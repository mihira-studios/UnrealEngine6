// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteCrossing - how a Route character crosses an obstacle at an OBSTACLE MARK (vault / hurdle / mantle / climb).
// Doc 89a section 3.2, adapted to the lead's authoring change (doc 89 "Lead rulings (2026-10-13)", AUTHORING CHANGE):
//   * vault / hurdle = a PASS-THROUGH mark placed on the obstacle ("Pass by: vault / hurdle"); timing like any mark;
//   * mantle / climb = a mark ON TOP of the obstacle ("Arrive by: mantle / climb"); it may then carry ordinary beats.
//
// PURE: plain vectors in, plain results out. No world, no UObject, no asset. The obstacle box and the ground query are the CALLER's
// (X4 reads the box off the stage actor's generated components and injects a TheatreGround::TraceStageGround query); the clip
// numbers come from TheatreBeatClips' traversal facts (MakeTraversalGeometry). The preview and the bake call the same functions.
//
// STORAGE (lead: option 1, no route-schema change) - what X4 / the tray write and read:
//   * the traversal is a leg event (theatre:route:event:*) on the leg INTO the obstacle mark O (add_route_event mark_name = O);
//     kind = vault | hurdle | mantle (climb is a tall mantle, lead D4); obstacle_path = the obstacle prim;
//   * it is ALWAYS pinned: cross_point = O's own location (UE world, as authored), cross_direction = FCrossingGeometry::CrossDirection
//     (horizontal, INTO the obstacle, square-on to the face the approach enters). FCrossingGeometry::PinPoint / PinDirection are
//     exactly the two values to write; whoever moves O, P or N rewrites them in the same edit.
//   * a stored pin that no longer matches what the marks give (GPinMatchesMarkCm / GPinMatchesDirectionDeg) is INVALID PIN_STALE -
//     loud, never silently re-derived.
//
// SIZE BANDS ARE GUIDELINES (lead ruling 2026-10-13: "these sizes should be a guideline and not a rule"). An obstacle outside a
// clip's guideline height / depth still plays, with a WARNING (plain sentence, FCrossingGeometry::Warnings / FCrossingResult::
// Warnings - for the card in amber). INVALID is kept only for what the bake literally cannot do (the list in Codes below).
//
// THE RULES (in this order; the first INVALID is reported, with a code and one plain sentence; warnings accumulate):
//   1. the obstacle is a usable upright box; there is a stage-ground query;
//   2. O is over the obstacle's footprint; P (the previous mark) is outside it;
//   3. the approach P -> O enters the footprint through a SIDE face; CrossDirection = minus that face's outward normal (square-on,
//      GASP's FrontLedge rule - TheatreMontageSpike.cpp:1422-1429); the approach may be at most GMaxObliqueDeg off it; the entry
//      point (the front ledge, at the top) must be at least one agent radius from the face's ends;
//   4. height = top - the surface the TAKE-OFF stands on (lead 2026-10-14: "i should be able to designate a climb from wherever i
//      want"; height from the ground is "disingenuous"), through HeightReferenceZ (the ONE place that reference is chosen). The
//      first estimate is the stage ground one agent radius in front of the face; when the placed take-off (rule 6) stands on another
//      surface, the caller re-runs with FCrossingInput::TakeOffSurfaceZ (WantsTakeOffSurfacePass). Height > 0; a mantle above
//      GMantleClimbSplitCm plays a climb (lead D4 - clip SELECTION, not a limit); outside the guideline bands = a warning;
//   5. mantle / climb: O must be ON the top (inside the footprint and nearer the top's height than the ground's - no tolerance);
//      vault / hurdle: there must be a next mark N, outside the footprint, and the exit O -> N must leave through the FAR face
//      (the one opposite the entered face), at most GMaxObliqueDeg off CrossDirection;
//   6. (with the clip) take-off before the face and landing after it, each on stage ground; vault / hurdle: the landing past the far
//      face; mantle / climb: the landing on the top with room for the character. (P behind the take-off, N / O short of the landing,
//      the clip's own listed band / clearance: warnings.)
//
// THE OBSTACLE MARK'S TIME (for the solver / timing slice): a vault / hurdle straddles O - the leg INTO O ends at the take-off,
// the clip plays, the leg OUT of O starts at the hand-back. O's arrive = leave = take-off time + FTraversalClipGeometry::
// SecondsToLedge (the clip's hand on the ledge, its FrontLedge warp-window end = "over the obstacle"). A mantle / climb ends ON O:
// O's arrive = the arrival rule's step after the landing walk (landing -> O, on the top); its beats follow as at any mark.
//
// LANDING AS ARRIVAL (lead ruling 2026-10-13, "yes, treat landing as arrival"): when a mantle / climb clip lands AT OR PAST O along
// the crossing direction (ResolveTopArrival, GLandingIsArrivalToleranceCm), the landing IS O's arrival - time = the hand-back,
// position = where the clip leaves the character - and there is no walk on the top (it would be a short walk BACKWARDS out of a
// ~190 cm/s clip: a snap). Only a landing SHORT of O keeps the forward walk landing -> O. Vault / hurdle are not affected. The stitch
// (preview + bake), the solver's timing and the bake's hand-back all read this one decision (FTraversalLeg::bLandingIsArrival).
//
// UE world space, cm, Z up. Angles in degrees.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRouteCrossing
{
	/** Leg-event kinds the route file stores (theatre:route:event:kind). `climb` is NOT a kind (lead D4): a tall mantle is a climb. */
	enum class EEventKind : uint8
	{
		Vault,
		Hurdle,
		Mantle,
	};

	/** What actually plays: the event kind resolved by the obstacle's height. */
	enum class ETraversalClass : uint8
	{
		Vault,
		Hurdle,
		Mantle,
		Climb,
	};

	/** "vault" / "hurdle" / "mantle" -> kind; false for anything else (climb included - it is not authorable). */
	bool ParseEventKind(const FString& Text, EEventKind& OutKind);
	const TCHAR* EventKindName(EEventKind Kind);
	/** "vault" | "hurdle" | "mantle" | "climb" (the clip list's class names). */
	const TCHAR* TraversalClassName(ETraversalClass Class);
	bool ParseTraversalClass(const FString& Text, ETraversalClass& OutClass);
	/** Vault / hurdle pass over and land on the far ground; mantle / climb end on the top. */
	bool EndsOnTop(ETraversalClass Class);

	// ---- named constants ---------------------------------------------------------------------------------------------------------

	/** RULED (lead D4, 2026-10-13): "mantle chooses mantle vs climb from the obstacle height (GASP's 150 cm split)". Up to and including
	 *  this height a mantle; above it a climb. GASP's chooser rows: Mantle_1_0 (0, 150], Climb_Start_2_5 (150, 275] (decoded 2026-10-10,
	 *  TheatreMontageSpike.cpp:345-347). */
	inline constexpr double GMantleClimbSplitCm = 150.0;
	/** GUIDELINE (the decoded chooser's climb band top, same read): taller than this still plays the climb, with a warning. */
	inline constexpr double GClimbGuideMaxHeightCm = 275.0;
	/** GUIDELINES (lead, 2026-10-13: vault / hurdle "height ~70-110 cm, depth up to ~60 cm"): outside them = a warning, never INVALID. */
	inline constexpr double GVaultGuideMinHeightCm = 70.0;
	inline constexpr double GVaultGuideMaxHeightCm = 110.0;
	inline constexpr double GVaultGuideMaxDepthCm = 60.0;
	/** Two-way default, INVALID beyond it: the approach (and a vault's exit) may be at most this far off square-on to the obstacle's face.
	 *  Kept a rule, not a guideline: past 45 deg the "entered face" flips between two faces of a corner as a mark moves by a centimetre,
	 *  so the crossing would jump sides - there is no single face for the clip to warp to. */
	inline constexpr double GMaxObliqueDeg = 45.0;
	/** Two-way default: an obstacle whose up axis leans more than this from world Z is not a box the clips were authored for. */
	inline constexpr double GMaxObstacleTiltDeg = 5.0;
	/** Two-way default: a stored pin is current when its point is within this of the obstacle mark (the tray writes both together). */
	inline constexpr double GPinMatchesMarkCm = 1.0;
	/** Two-way default: ... and its direction within this of the direction the marks give. */
	inline constexpr double GPinMatchesDirectionDeg = 1.0;
	/** TWO-WAY DEFAULT (lead ruling 2026-10-13 asked for "a small tolerance as a named constant"): a mantle / climb landing up to this
	 *  far SHORT of the obstacle mark, along the crossing, still counts as arriving at the landing. 1 cm = the stitch's own coincidence
	 *  distance (a landing within 1 cm of the mark already replaced it before this rule), so nothing in between flips behaviour. */
	inline constexpr double GLandingIsArrivalToleranceCm = 1.0;
	/** TWO-WAY DEFAULT: the hysteresis half-band around GMantleClimbSplitCm inside which an automatic decision (FCrossingInput::
	 *  ForcedClass) is kept even when the height measured here falls on the other side. 5 cm = one navmesh vertical cell
	 *  (Theatre.Nav.CellHeightCm default) - the detector's rise is only known to a cell. TheatreRouteDetect::GHysteresisCm IS this. */
	inline constexpr double GClassHysteresisCm = 5.0;
	/** TWO-WAY DEFAULT: the take-off stands on the SAME surface the height was measured from when the two differ by at most this (one
	 *  navmesh vertical cell: an uneven floor, not another surface). More = WantsTakeOffSurfacePass re-measures from the take-off. */
	inline constexpr double GSameSurfaceToleranceCm = 5.0;
	/** A mantle / climb landing must put the FEET this far inside the top (2026-10-14: GASP's run mantle lands 24.8 cm onto the top -
	 *  the clip is authored that way and the bake plays it; the old agent-radius margin refused it as NO_ROOM_TO_LAND). The crossing
	 *  point already keeps the agent radius from the face's ends (NEAR_CORNER). */
	inline constexpr double GLandingFeetMarginCm = 10.0;

	/** THE ONE PLACE the height reference is chosen (lead 2026-10-14): every traversal height - the crossing's rule 4, the detector's
	 *  rise, hence class, clip selection and guideline warnings - is "top minus HeightReferenceZ(surface the take-off stands on)".
	 *  Today the feet: the surface itself. (The lead floated the character's centroid; the coordinator recommended the feet because
	 *  every threshold and clip band is feet-relative. Overriding is this one line - and every band above would move with it.) */
	inline double HeightReferenceZ(double TakeOffSurfaceZ)
	{
		return TakeOffSurfaceZ;
	}

	// ---- inputs ----------------------------------------------------------------------------------------------------------------

	/** An oriented box: the obstacle's collision bounds. BoxToWorld = rotation + translation of the box CENTRE (unit scale);
	 *  HalfExtentCm = half sizes along the box's own X / Y / Z, already scaled. */
	struct FObstacleBox
	{
		FTransform BoxToWorld = FTransform::Identity;
		FVector HalfExtentCm = FVector::ZeroVector;
	};

	/** The clip numbers the placement needs (TheatreBeatClips::MakeTraversalGeometry). Distances are measured on the clip itself, along
	 *  its own walk-in: the root and the 'attach' bone (GASP's ledge contact) on the clip's own skeleton, in the clip's pos-0 root frame
	 *  (pose with root motion extracted, carried by the clip's root motion - the vault spike's "authored" recipe). No mesh, so no -90 deg
	 *  mesh-yaw convention. */
	struct FTraversalClipGeometry
	{
		/** Root at the clip's start -> 'attach' at the FrontLedge window end: how far before the ledge the clip starts (the take-off). */
		double TakeOffToLedgeCm = 0.0;
		/** 'attach' at the FrontLedge window end -> root where the clip hands back: how far past the ledge it lands AS AUTHORED (the
		 *  clip unwarped). The landing placement reads it only when LandingAnchor is FrontLedge - see LandingAlongCm. */
		double LandingFromLedgeCm = 0.0;
		/** 2026-10-14 (the sc_02 sh002 hurdle, 37.7 cm past its planned landing): what the clip's root is pinned to LAST before it hands
		 *  back. The bake warps every window the clip names (TheatreRouteMontage::BuildWarpTargets): a clip with a BackLedge / BackFloor
		 *  window has its root moved onto the REAL back ledge / back floor at that window's end, so its landing follows the obstacle's
		 *  depth, not the depth the clip was authored over. FrontLedge = no such window (the walk vault reads two FrontLedge windows only,
		 *  RUN-STATE S1-V; on 2026-10-14 the vault / mantle / climb clips set 2 warp targets each in the bake, the hurdle 4). */
		enum class ELandingAnchor : uint8 { FrontLedge, BackLedge, BackFloor };
		ELandingAnchor LandingAnchor = ELandingAnchor::FrontLedge;
		/** BackLedge / BackFloor anchor: the clip's warp point at that window's end -> the root where it hands back, along the walk-in. */
		double LandingFromAnchorCm = 0.0;
		/** BackFloor anchor: how far past the back ledge the BackFloor target sits (TheatreRouteMontage::ReadBackFloorRule - the bake's
		 *  own number). */
		double BackFloorBeyondCm = 0.0;
		/** 'attach' height over the start root at the window end: the ledge height the clip was authored for (informational). */
		double AuthoredLedgeHeightCm = 0.0;
		/** Play time from the take-off to the hand on the ledge (the FrontLedge window end): the obstacle mark's time for a vault. */
		double SecondsToLedge = 0.0;
		/** Play time from the take-off to the hand-back. */
		double SecondsToHandBack = 0.0;
		/** 2026-11-11 (vault-then-drop): the clip root's velocity at the hand-back, play-time cm/s - along the walk-in (horizontal) and up.
		 *  Read only by a vault / hurdle over a lower far side (TheatreRouteJump::PlanVaultDrop's seed); nothing else uses them. */
		double HandBackHorizontalSpeedCmS = 0.0;
		double HandBackVerticalSpeedCmS = 0.0;
		/** Vault / hurdle: the deepest obstacle (along the crossing) the clip is listed to clear; <= 0 = not listed. A GUIDELINE (warning). */
		double MaxClearDepthCm = 0.0;
		/** The clip's listed height band, inclusive (from the clip list) - a GUIDELINE (warning). */
		double MinHeightCm = 0.0;
		double MaxHeightCm = 0.0;
		FString ClipPath;
	};

	/** The stage ground Z under a world point (only X / Y are meaningful), or unset when there is none. Injected by the caller. */
	using FGroundQuery = TFunction<TOptional<double>(const FVector& Point)>;

	struct FCrossingInput
	{
		/** The previous mark P, the obstacle mark O, and (vault / hurdle: required) the next mark N - authored UE world locations. */
		FVector Prev = FVector::ZeroVector;
		FVector Mark = FVector::ZeroVector;
		TOptional<FVector> Next;
		EEventKind Kind = EEventKind::Vault;
		FObstacleBox Obstacle;
		/** Asked in front of the face (the height), under the take-off and under the landing. Required. */
		FGroundQuery GroundZAt;
		/** Theatre.Nav.AgentRadiusCm (default 34): clearance from the face's ends, the height probe's distance, room on a mantle top. */
		double AgentRadiusCm = 34.0;
		/** The event's stored pin (both or neither). Checked against what the marks give. */
		TOptional<FVector> StoredPinPoint;
		TOptional<FVector> StoredPinDirection;
		FString ObstacleName;
		/** Doc 89 "CLIMB IS AUTOMATIC" (slice X4): the class an AUTOMATIC mantle / climb was already decided as (TheatreRouteDetect,
		 *  with its hysteresis). Rule 4 then plays this class instead of re-splitting the height at GMantleClimbSplitCm, so the detector
		 *  and the crossing can never disagree near the split. Honoured only when it ends where the kind ends (on top for a mantle), and
		 *  (2026-10-14, height from the take-off) only while the height measured here is the same class or within GClassHysteresisCm of
		 *  the split - beyond that the take-off's height wins, with a warning; unset (every stored event) = rule 4 as always. */
		TOptional<ETraversalClass> ForcedClass;
		/** The surface the take-off stands on, when the caller knows it (the second pass, WantsTakeOffSurfacePass). Unset = the first
		 *  estimate: the stage ground one agent radius in front of the face. */
		TOptional<double> TakeOffSurfaceZ;
	};

	// ---- outputs ---------------------------------------------------------------------------------------------------------------

	/** INVALID codes (stable strings; the preview, the card and the bake record show them). Only what the bake cannot do. */
	namespace Codes
	{
		inline constexpr const TCHAR* DegenerateLeg = TEXT("DEGENERATE_LEG");
		inline constexpr const TCHAR* BadObstacle = TEXT("BAD_OBSTACLE");
		inline constexpr const TCHAR* TiltedObstacle = TEXT("TILTED_OBSTACLE");
		inline constexpr const TCHAR* NoGround = TEXT("NO_GROUND");
		inline constexpr const TCHAR* MarkNotOverObstacle = TEXT("MARK_NOT_OVER_OBSTACLE");
		inline constexpr const TCHAR* StartsInside = TEXT("STARTS_INSIDE");
		inline constexpr const TCHAR* TooOblique = TEXT("TOO_OBLIQUE");
		inline constexpr const TCHAR* NearCorner = TEXT("NEAR_CORNER");
		/** The obstacle's top is not above the ground in front of it - there is nothing to cross. */
		inline constexpr const TCHAR* NotAnObstacle = TEXT("NOT_AN_OBSTACLE");
		inline constexpr const TCHAR* MarkNotOnTop = TEXT("MARK_NOT_ON_TOP");
		inline constexpr const TCHAR* NoNextMark = TEXT("NO_NEXT_MARK");
		inline constexpr const TCHAR* ExitNotFarSide = TEXT("EXIT_NOT_FAR_SIDE");
		inline constexpr const TCHAR* ExitTooOblique = TEXT("EXIT_TOO_OBLIQUE");
		inline constexpr const TCHAR* BadPin = TEXT("BAD_PIN");
		inline constexpr const TCHAR* PinStale = TEXT("PIN_STALE");
		/** The landing has no stage ground, lands inside a vault obstacle's depth, or (mantle / climb) is too near the top's edge for
		 *  the character - the walk on from it cannot be planned. */
		inline constexpr const TCHAR* NoRoomToLand = TEXT("NO_ROOM_TO_LAND");
		/** 2026-11-11: the approach comes along a raised floor (a balcony) but the clip's take-off falls off that floor's edge - even the
		 *  standing clip's (TheatreRouteTraversal::ResolveTraversal). */
		inline constexpr const TCHAR* NoRunUp = TEXT("NO_RUN_UP");
	}

	/** Rules 1-5: everything that does not need a clip. */
	struct FCrossingGeometry
	{
		bool bValid = false;
		FString Code;
		FString Reason;

		/** The front ledge: where the approach meets the entered face, at the obstacle's top. */
		FVector CrossPoint = FVector::ZeroVector;
		/** Horizontal unit vector, INTO the obstacle, square-on to the entered face. */
		FVector CrossDirection = FVector::ZeroVector;
		/** The entered face: the box axis (0 = X, 1 = Y) and the sign of its outward normal. */
		int32 FaceAxis = INDEX_NONE;
		int32 FaceSign = 0;
		double TopZ = 0.0;
		/** The surface the character takes off from (the floor of the traversal: rule 5's "nearer the top than the ground", the mantle
		 *  landing check, the bake's warp FloorZ): FCrossingInput::TakeOffSurfaceZ when set, else FaceGroundZ. The height is
		 *  TopZ - HeightReferenceZ(NearGroundZ). */
		double NearGroundZ = 0.0;
		double HeightCm = 0.0;
		/** The stage ground one agent radius in front of the entered face, as measured (the first estimate of NearGroundZ). */
		double FaceGroundZ = 0.0;
		/** NearGroundZ came from FCrossingInput::TakeOffSurfaceZ (the second pass), not from FaceGroundZ. */
		bool bHeightFromTakeOff = false;
		/** Obstacle size along CrossDirection; half the face's width; the entry point's offset from the face's centre. */
		double DepthCm = 0.0;
		double FaceHalfWidthCm = 0.0;
		double AlongFaceCm = 0.0;
		/** Angles between the approach / the exit (vault, hurdle) and CrossDirection. */
		double ApproachObliqueDeg = 0.0;
		double ExitObliqueDeg = 0.0;
		ETraversalClass Class = ETraversalClass::Vault;
		/** Guideline breaches and other things worth knowing - plain sentences, shown in amber; never a reason to refuse. */
		TArray<FString> Warnings;
		/** The pin to STORE on the event (option 1): the obstacle mark's location and CrossDirection. Set whenever rules 1-3 pass. */
		FVector PinPoint = FVector::ZeroVector;
		FVector PinDirection = FVector::ZeroVector;
	};

	/** Where a mantle / climb's obstacle mark O is ARRIVED at (lead ruling 2026-10-13, "yes, treat landing as arrival"). */
	struct FTopArrival
	{
		/** The class ends on the top (mantle / climb); false for vault / hurdle, and then nothing below applies. */
		bool bEndsOnTop = false;
		/** The landing is at or past O along the crossing (within GLandingIsArrivalToleranceCm short): O's arrival IS the landing - no
		 *  walk on the top. False (ends on top): the landing is short of O and the character walks forward on the top to O. */
		bool bLandingIsArrival = false;
		/** Signed: the landing's distance along the crossing direction minus O's (> 0 = the landing is past the mark). */
		double LandingPastMarkCm = 0.0;
		/** Horizontal distance landing <-> O (includes any sideways offset of O from the crossing line): how far the effective arrival
		 *  sits from the authored mark when bLandingIsArrival. */
		double LandingOffMarkCm = 0.0;
	};

	/** Rule 6 on top of the geometry. */
	struct FCrossingResult
	{
		bool bValid = false;
		FString Code;
		FString Reason;
		FCrossingGeometry Geometry;
		/** Where the clip takes over (on the leg into O) and hands back (vault / hurdle: on the leg out of O; mantle / climb: on the top). */
		FVector TakeOff = FVector::ZeroVector;
		FVector Landing = FVector::ZeroVector;
		/** The stage ground under the take-off - set as soon as it was found (also on a later refusal, e.g. NO_ROOM_TO_LAND). */
		TOptional<double> TakeOffSurfaceZ;
		/** The geometry's warnings plus the clip's (listed band / clearance, P behind the take-off, a mark short of the landing) and, for a
		 *  mantle / climb that arrives at its landing, DescribeTopArrival's sentence (information for the card, not a defect). */
		TArray<FString> Warnings;
		/** Mantle / climb (valid results only): ResolveTopArrival(Geometry, the obstacle mark, Landing). Default for vault / hurdle. */
		FTopArrival Arrival;
	};

	// ---- the functions ---------------------------------------------------------------------------------------------------------

	/** The class a kind plays at this height: vault / hurdle themselves; a mantle above GMantleClimbSplitCm a climb. False only for a
	 *  height <= 0 (nothing to cross). Guideline breaches are not judged here (ResolveCrossingGeometry warns). */
	bool ClassifyTraversal(EEventKind Kind, double HeightCm, ETraversalClass& OutClass, FString& OutWhyNot);

	/** Rules 1-5. */
	FCrossingGeometry ResolveCrossingGeometry(const FCrossingInput& In);

	/** Pure: how far past the FRONT ledge (along the crossing) the clip's root hands back, as the bake will warp it. FrontLedge anchor =
	 *  Clip.LandingFromLedgeCm (unchanged); BackLedge = the obstacle's depth + Clip.LandingFromAnchorCm; BackFloor = the depth + the
	 *  BackFloor distance + Clip.LandingFromAnchorCm. Mirrors BuildWarpTargets (BackLedge = FrontLedge + CrossDirection x depth). */
	double LandingAlongCm(const FCrossingGeometry& Geometry, const FTraversalClipGeometry& Clip);

	/** Rule 6 (+ warnings for the clip's listed band and clearance). Geometry must be valid (else returned as is). */
	FCrossingResult PlaceTakeOffAndLanding(const FCrossingInput& In, const FCrossingGeometry& Geometry, const FTraversalClipGeometry& Clip);

	/** THE TAKE-OFF SURFACE RULE (rule 4, lead 2026-10-14): a FIRST pass (In.TakeOffSurfaceZ unset) whose geometry was valid and whose
	 *  take-off was placed on a surface more than GSameSurfaceToleranceCm from the one its height was measured from must be run again
	 *  with In.TakeOffSurfaceZ = OutSurfaceZ (the class, the clip and the take-off may all change). Once only - the caller's rule. A
	 *  take-off on the ground in front of the face (every leg off a flat floor) never asks: those crossings are exactly as before. */
	bool WantsTakeOffSurfacePass(const FCrossingInput& In, const FCrossingResult& FirstPass, double& OutSurfaceZ);

	/** THE ONE RULE (lead ruling 2026-10-13, "yes, treat landing as arrival"): for a class that ends on the top, the landing is O's
	 *  arrival when its distance along Geometry.CrossDirection is at least O's minus GLandingIsArrivalToleranceCm. PURE. Every caller
	 *  (crossing -> planner -> stitch / solver / bake) reads the result PlaceTakeOffAndLanding stored, never re-derives it. */
	FTopArrival ResolveTopArrival(const FCrossingGeometry& Geometry, const FVector& Mark, const FVector& Landing);

	/** The card / preview sentence for an arrival at the landing: "arrives at the landing, N cm past the mark ..." (empty when the
	 *  landing is not the arrival). */
	FString DescribeTopArrival(const FTopArrival& Arrival);

	/** One line for logs. */
	FString Describe(const FCrossingResult& Result);
}
