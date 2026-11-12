// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteSit - choreoGRAPH Route `sitOn` (doc 84 steps 7-8, slices MB6 / MB7; lead approval 2026-11-11, slices S1-S3):
// "walk to the bench, sit, stay seated to the end of the take". ONE file for the three things the tray, the solve preview and the bake
// must agree on, so they cannot drift apart:
//
//   S1  THE SEAT PROBE (ADR 67 R67-1). A sit place's `translate` is the authored click point; its seat height is NOT stored but re-found
//       by a short vertical trace against the ANCHOR PRIM ONLY (its generated primitive components; nothing else in the world can answer),
//       within +-GSeatProbeWindowCm of the slot. The highest anchor surface in the window is the seat top. None = SIT_NO_SURFACE ("no seat
//       surface under <place>"). The result is passed to theatre_py as `probed` = {place_id: {slot: seat_z_cm | null}} (null = probed, no
//       surface: the take reads INVALID there), hashed into the take's inputHash (doc 66 s6.3), so a swept / moved bench stales a take.
//       Callers: the timeline projection (TheatreRouteTake.cpp RefreshProjection - probes what a take is MISSING and re-reads once, then
//       remembers it per shot), the bake (fresh, for its own seats) and the solve preview (fresh). Every other get_route_take caller adds
//       the remembered value (AddProbedKwarg) - nothing for a shot without sits, so their kwargs stay byte-identical.
//
//   S2  THE BENCH CLIP CHOICE. The catalogue is Content/Direction/beat_clips.json `beats.sitOn` (ParseSitCatalogue): one `into` clip per
//       approach DIRECTION (GASP's F / BL / BR / L_090 / R_090 - the foot is FIXED per direction, doc 84 section 5: the preview cannot
//       predict a gait phase), plus the seated idle loop and out_to_stand (S4/S5, unused here). GASP ships no bench chooser, so the choice
//       is ours and MEASURED, never read off the names: for every listed clip the approach point it needs (below) is computed; the clip
//       whose approach point lies nearest, by bearing around the seat, to where the character comes from (the previous mark) wins - ties go
//       to the earlier catalogue entry. A beat `variant` naming a direction (or the clip's asset name) pins it.
//
//       THE APPROACH POINT (doc 84 lead decision L1: DERIVED, never authored; standing entry, doc 84 section 16.3): the character walks to
//       a STOP where the into clip, started at its own turn (FRootTrackFacts::TurnPos), lands the pelvis on the seat with the actor facing
//       the seat's facing. All in the clip's POS-0 ROOT FRAME (TheatreBeatClips::EvalBonesInStartFrame - the traversal planner's recipe):
//           W              = the world transform of the clip's pos-0 root, yaw = seatYaw + meshYaw - yaw(root @ warp end), so the actor
//                            faces the seat facing at the warp-window end; translation so that the SEATED pelvis (@ settle pos) is ON the seat (XY).
//           approach feet  = W(root @ turn pos), at the floor; approach yaw = yaw(W) + yaw(root @ turn pos) - meshYaw.
//       The Route mark holding the sit (the GOAL, authored as a place-ref mark: location null) gets THAT location (doc 84 section 6.2:
//       "the Python mark view keeps location null for a place-ref mark; the C++ side fills it").
//
//   S3  THE PLAN of the seat montage: the clip's own numbers (turn pos, warp window, the settle pos the idle loop crossfades in at, the
//       clip's seated height), the warp target for the bake, and the per-take fingerprint value (";sit=").
//
// What this file does NOT do: play anything (the baker's SimSitStep), stand up (S4/S5), moving anchors (refused upstream, 73-A6 is later).
// Game thread for everything that touches the world or assets; the pure parts are marked PURE and unit-tested (Theatre.Route.Sit.*).
// UE world space, cm, Z up, yaw in degrees (+X = 0, + = right).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteMontage.h"
#include "Blocking/TheatreRouteTiming.h"

class AUsdStageActor;
class FJsonObject;
class FJsonValue;
class UWorld;

namespace TheatreRouteSit
{
	// ---- numbers (each: why) --------------------------------------------------------------------------------------------------------

	/** R67-1's probe window, +- around the slot's authored Z (doc 84 section 16.9: "a named constant until sit.json exists; it is not hashed,
	 *  the probed height is"). MY number, two-way: an authored click sits ON the surface, so only a swept / re-geometried anchor moves it; 30 cm
	 *  covers a cube placeholder -> a real bench, and stays clear of a bench's lower rails (the trace goes top-down: the TOPMOST anchor surface
	 *  in the window wins). */
	inline constexpr double GSeatProbeWindowCm = 30.0;
	/** The probed seat Z is rounded to this before it is hashed / compared: two traces of the same geometry from the tray and the bake must
	 *  hash the same, and float noise below 0.01 cm is not a seat. MY number. */
	inline constexpr double GSeatProbeQuantumCm = 0.01;
	/** The clip's seated height vs the bench's (probed seat top - floor): beyond this the warp still lands the character, but it sits visibly
	 *  above / into the seat - a take warning (SIT_SEAT_HEIGHT_MISMATCH). The brief's number (~10 cm). */
	inline constexpr double GSeatHeightMismatchWarnCm = 10.0;
	/** Doc 66 section 7.5's bake gate (the brief: "within 1 cm, else warn"): the measured seat contact vs the probed seat top. */
	inline constexpr double GSeatContactTolCm = 1.0;
	/** The bake's seated checks against the plan: pelvis over the seat point (2D), actor yaw vs the seat's facing. MY numbers (warnings only). */
	inline constexpr double GSeatedPelvisTolCm = 5.0;
	inline constexpr double GSeatedYawTolDeg = 5.0;
	/** SIT_APPROACH_OFF_NAV: the solve's end point vs the derived approach point. The warp absorbs a small miss; more than this means the
	 *  approach point is off the walkable floor (inside the bench, behind a wall) and the walk ends somewhere the clip was not planned from. MY. */
	/*  2026-11-11 (first unattended sit bake, sh003): 10 cm refused EVERY sit. The navmesh is eroded by the agent radius (34 cm) around the
	 *  bench, and GASP's into clips start closer to the bench than that (the F clip: 58.5 cm from the pelvis point, ~29 cm from a 60 cm deep
	 *  bench's front), so the walk always ends ~20 cm short. The clip's SmartObject warp (0 .. 3.1 s) closes that. Now: agent radius + the
	 *  old 10 cm. A seat behind a wall / an unwalkable front is still metres off and still refused. */
	inline constexpr double GApproachOffNavCm = 44.0;
	/** "Settled" (the spike's rule, TheatreMontageSpike.cpp GSettleCm / GSettleDeg): the first pos >= the warp-window end from which the clip's
	 *  own remaining pelvis AND root motion stays within this. The idle loop crossfades in there. */
	inline constexpr double GSettleCm = 0.5;
	inline constexpr double GSettleDeg = 0.5;
	/** A turn onto the into clip's start facing below this is not played (the driver discards < 1 deg the same way). */
	inline constexpr double GPreTurnSkipDeg = 1.0;

	/** HAND-BUMPED code version of the Route sit (the seat montage, warped onto the seat; seated to the end). Printed as ";sit=<SitFingerprintValue>"
	 *  ONLY into the fingerprints of takes that baked a sit (TheatreGenAnim::WithRouteSitPart), appended LAST (after the vault-then-drop part);
	 *  "sit" is a CODE key. Every other take - and every GenAnim take - never carries it. */
	inline constexpr const TCHAR* GRouteSitCodeVersion = TEXT("route-sit/1 2026-11-11");
	/** The engine edit the warp depends on (doc 84 section 11.3, doc 77 P0): the THEATRE EDIT 2026-10-09 in
	 *  Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier_PrecomputedWarp.cpp (NumFrames rounded, not
	 *  truncated). A CONSTANT naming it - the code cannot detect the edit at run time; an engine without it changes sit poses silently, so the
	 *  marker makes "this sit was baked against that edit" part of what a record says. Bump it with the edit. */
	inline constexpr const TCHAR* GPrecomputedWarpEditMarker = TEXT("pw-round-2026-10-09");

	/** Validity / refusal codes (plain sentences carry them; theatre_py's _route_sit carries the same strings). */
	inline constexpr const TCHAR* GCodeNoSurface = TEXT("SIT_NO_SURFACE");
	inline constexpr const TCHAR* GCodePlaceNotSit = TEXT("SIT_PLACE_NOT_SIT");
	inline constexpr const TCHAR* GCodeApproachOffNav = TEXT("SIT_APPROACH_OFF_NAV");
	inline constexpr const TCHAR* GCodeSeatHeightMismatch = TEXT("SIT_SEAT_HEIGHT_MISMATCH");

	/** The sentence BuildPlaySteps refuses a sitOn with anywhere but the last beat of the GOAL (S4/S5 are not built). */
	FString NotLastOnGoalSentence();

	// ---- S1: the probe ----------------------------------------------------------------------------------------------------------------

	/** PURE. The seat top from the anchor's hit heights: the HIGHEST hit inside [BottomZ, TopZ], rounded to GSeatProbeQuantumCm. Unset = none. */
	TOptional<double> PickSeatSurface(const TArray<double>& HitZs, double TopZ, double BottomZ);

	/** PURE. Round a probed Z to GSeatProbeQuantumCm (what is hashed). */
	double QuantiseSeatZ(double Z);

	/**
	 * World (game thread). R67-1: a vertical line trace from SlotLocation.Z + window down to SlotLocation.Z - window at the slot's XY, against
	 * the anchor prim's generated primitive components ONLY (UPrimitiveComponent::LineTraceComponent, complex). True + OutSeatZ (quantised);
	 * false + OutWhy - one sentence carrying SIT_NO_SURFACE when the anchor has nothing there, or why the anchor could not be read.
	 */
	bool ProbeSeat(const AUsdStageActor& StageActor, const FString& AnchorPath, const FVector& SlotLocation, const FString& PlaceLabel, double& OutSeatZ,
		FString& OutWhy);

	/** One probe as the callers log it. */
	struct FSeatProbe
	{
		FString PlaceId;
		FString PlaceName;
		int32 Slot = INDEX_NONE;
		FString AnchorPath;
		FVector SlotLocation = FVector::ZeroVector;
		bool bHit = false;
		double SeatZ = 0.0;
		FString Why;
	};

	/**
	 * get_shot_direction's `places` (place_view rows) -> the `probed` kwarg for the slots Wanted names ({place_id: {slot}}; empty = every slot of
	 * every sit place). A sit place that is ORPHANED / unresolved is skipped (theatre_py reports it). A probe that finds no surface is written
	 * as JSON null (SIT_NO_SURFACE in theatre_py). Never fails; OutProbes says what ran.
	 */
	TSharedRef<FJsonObject> ProbePlaces(const AUsdStageActor* StageActor, const TArray<TSharedPtr<FJsonValue>>& Places, const TMap<FString, TSet<int32>>& Wanted,
		TArray<FSeatProbe>& OutProbes);

	/** get_shot_direction's takes[].missing_probes (or one take's) -> {place_id: {slot}}. */
	void CollectMissingProbes(const TArray<TSharedPtr<FJsonValue>>& MissingProbes, TMap<FString, TSet<int32>>& InOutWanted);

	/** The per-shot memory of the last probe (the projection's): what AddProbedKwarg adds. Game thread. */
	void RememberProbed(const FString& StagePath, const FString& Shot, const TSharedPtr<FJsonObject>& Probed);
	TSharedPtr<FJsonObject> RememberedProbed(const FString& StagePath, const FString& Shot);
	/** Adds `probed` (the remembered value) to a get_route_take / list_route_takes / get_shot_direction kwargs object. Nothing for a shot with
	 *  no remembered sit probe - the kwargs stay byte-identical. */
	void AddProbedKwarg(FJsonObject& Kwargs, const FString& StagePath, const FString& Shot);
	/** PURE. Two `probed` objects say the same ({place: {slot: number|null}}, numbers to GSeatProbeQuantumCm / 2). */
	bool SameProbed(const TSharedPtr<FJsonObject>& A, const TSharedPtr<FJsonObject>& B);

	// ---- S2: the catalogue -------------------------------------------------------------------------------------------------------------

	/** One `into` clip: the approach direction it is for (GASP's name: F | BL | BR | L_090 | R_090), the fixed lead foot, the montage path. */
	struct FSitEntry
	{
		FString Direction;
		FString Foot;
		FString IntoPath;
	};

	struct FSitCatalogue
	{
		TArray<FSitEntry> Into;           // file order (ties in the choice go to the earlier one)
		FString IdlePath;                 // the seated idle loop (looped to the end of the take)
		FString OutPath;                  // out_to_stand (S4/S5; validated, unused here)
		/** md5 of the canonical text (directions in file order "dir|foot|path", then idle, then out) - hashed into ";sit=" (clips=). Empty when
		 *  the file has no beats.sitOn. */
		FString Md5;
		bool IsEmpty() const { return Into.Num() == 0; }
	};

	/**
	 * PURE. Reads ONLY beats.sitOn of a beat_clips.json text (absent = an empty catalogue, not an error):
	 *     "sitOn": {"into": [{"direction": "F", "foot": "R", "clip": "/..."}, ...], "idle": "/...", "out": "/..."}
	 * False + OutError for anything malformed (an unknown key, a duplicate direction, a path not starting with '/', no idle). Never partial.
	 */
	bool ParseSitCatalogue(const FString& Json, const FString& PathForMessages, FSitCatalogue& Out, FString& OutError);
	/** Reads + parses TheatreBeatClips::ClipListPath(). */
	bool LoadSitCatalogue(FSitCatalogue& Out, FString& OutError);

	// ---- S2: the geometry (PURE) -------------------------------------------------------------------------------------------------------

	/** What one into clip contributes to the geometry - all in its POS-0 ROOT FRAME (mesh axes), read once per clip (ReadSitClipNumbers). */
	struct FSitClipNumbers
	{
		FString IntoPath;
		/** Montage time. TurnPos = the standing entry's start (FRootTrackFacts::TurnPos); WindowEnd = the warp window's end; SettlePos = where
		 *  the idle loop crossfades in. */
		double TurnPos = 0.0;
		double WindowStart = 0.0;
		double WindowEnd = 0.0;
		double SettlePos = 0.0;
		bool bSettleFromClip = false;
		double Rate = 1.0;
		/** (SettlePos - TurnPos) / |Rate|: the PLAY seconds from the clip's start to the crossfade - the sitOn's clip time in the plan. */
		double PlaySeconds = 0.0;
		FTransform RootAtTurn = FTransform::Identity;
		FTransform RootAtEnd = FTransform::Identity;
		FVector PelvisSeated = FVector::ZeroVector;
		/** The seated pose's seat top above the floor: min(thigh_l, thigh_r) - root at the settle pos (the spike's ComputeSeatHeight rule - an
		 *  UPPER bound by the thigh's tissue radius). */
		double ClipSeatHeightCm = 0.0;
		/** The warp window's target / warp-point bone (GASP bench: 'SmartObject' / 'attach'). */
		FName WarpTarget = NAME_None;
		FName WarpBone = NAME_None;
		FString Describe() const;
	};

	/** The seat as the geometry needs it. */
	struct FSeat
	{
		FVector Location = FVector::ZeroVector;  // the slot's XY, Z = the probed seat top
		double YawDeg = 0.0;                     // the slot's facing (the way a seated character looks)
		double FloorZ = 0.0;                     // the floor the character stands on in front of it
	};

	struct FSitGeometry
	{
		/** The clip's pos-0 root in the world (see the header). */
		FTransform ClipFrame = FTransform::Identity;
		/** Where the character stops (feet, at the floor) and the actor yaw it must face when the clip starts. */
		FVector ApproachFeet = FVector::ZeroVector;
		double ApproachYawDeg = 0.0;
		/** The ROOT (feet, actor-aligned: rotation = the seat's facing) at the warp-window end - the warp's root target. */
		FTransform RootAtWindowEnd = FTransform::Identity;
		/** Where the approach point lies around the seat: degrees from the seat's facing (0 = in front, + = to its right). */
		double BearingDeg = 0.0;
	};

	/** PURE. The geometry of one clip at one seat. MeshYawDeg = the sim mesh's relative yaw on the proxy (-90 on the UEFN proxy). */
	FSitGeometry DeriveGeometry(const FSitClipNumbers& Clip, const FSeat& Seat, double MeshYawDeg);

	/** PURE. Degrees in (-180, 180] of From around Seat, measured from the seat's facing (0 = straight in front, + = to its right). */
	double BearingInSeatFrame(const FVector& Seat, double SeatYawDeg, const FVector& From);

	/** PURE. The index of the bearing nearest FromBearingDeg (shortest angle); ties -> the LOWER index. INDEX_NONE when empty. */
	int32 ChooseEntry(const TArray<double>& ClipBearingsDeg, double FromBearingDeg);

	/** PURE. A beat `variant` pin: the entry whose Direction equals it (case-insensitive) or whose clip asset name equals it. INDEX_NONE = no pin
	 *  (empty variant); -2 = a variant that names nothing (the caller refuses - a pin is never silently replaced). */
	int32 FindPinnedEntry(const FSitCatalogue& Catalogue, const FString& Variant);

	/** PURE. SIT_APPROACH_OFF_NAV: empty when the solve ended within GApproachOffNavCm (2D) of the approach point, else the sentence. */
	FString CheckApproachOnNav(const FString& MarkName, const FVector& ApproachFeet, const FVector& SolvedGoal);

	/** PURE. SIT_SEAT_HEIGHT_MISMATCH: empty within GSeatHeightMismatchWarnCm, else the warning sentence. */
	FString CheckSeatHeight(const FString& PlaceLabel, double ClipSeatHeightCm, double SeatTopZ, double FloorZ);

	/** PURE. The value of the ";sit=" fingerprint part: "<GRouteSitCodeVersion>|pw=<GPrecomputedWarpEditMarker>|clips=<catalogue md5>". */
	FString SitFingerprintValue(const FString& CatalogueMd5);
	/** SitFingerprintValue of the bench catalogue AS IT IS NOW (reads beat_clips.json): the projection's and the preview reuse's recompute.
	 *  An unreadable catalogue gives "...|clips=unreadable" (never matches a record: out of date, said, never silently fresh). */
	FString CurrentSitFingerprintValue();

	// ---- the take shape (PURE, JSON) ---------------------------------------------------------------------------------------------------

	/** Where the take's sitOn beats are: (mark, beat) pairs in take order. */
	TArray<FIntPoint> FindSitBeats(const TArray<TSharedPtr<FJsonValue>>& Marks);
	/** PURE. THE v1 shape (S3): exactly one sitOn, the LAST beat of the LAST mark, and the take has >= 2 marks. */
	bool IsSitAtGoalEnd(const TArray<TSharedPtr<FJsonValue>>& Marks);

	// ---- the asset (game thread) -------------------------------------------------------------------------------------------------------

	/** Loads IntoPath and reads its numbers at the bake's step (TheatreRouteJump::RouteStepSeconds - the preview's and the bake's one Dt).
	 *  IdleBlendIn = the idle loop's own blend-in (the settle search ends that long before the into's auto blend-out). Cached per path for the
	 *  editor session (a re-cut asset needs an editor restart - the doc 84 section 5 gap, stated). */
	bool ReadSitClipNumbers(const FString& IntoPath, double IdleBlendIn, FSitClipNumbers& Out, FString& OutError);
	/** The idle loop's montage facts (blend-in for the settle search; the montage the bake plays). Cached the same way. */
	bool ReadIdleFacts(const FString& IdlePath, TheatreRouteMontage::FMontageFacts& Out, FString& OutError);
	/** The montage facts of an into clip (what the bake's consumer plays). Cached the same way (stable address for the consumer). */
	bool ReadIntoFacts(const FString& IntoPath, TheatreRouteMontage::FMontageFacts& Out, FString& OutError);

	// ---- THE resolver (preview + bake) -------------------------------------------------------------------------------------------------

	struct FSitPlan
	{
		int32 MarkIndex = INDEX_NONE;
		int32 BeatIndex = INDEX_NONE;
		FString MarkName;
		FString BeatName;
		FString PlaceId;
		FString PlaceLabel;            // "<place name> slot <n>" for sentences
		int32 Slot = INDEX_NONE;
		FString AnchorPath;
		FSeat Seat;
		bool bFloorFromGround = false; // false = the floor is the previous mark's height (no stage ground under the approach point)
		FSitCatalogue Catalogue;
		int32 Entry = INDEX_NONE;
		FString EntryHow;              // "nearest bearing ..." / "pinned by variant ..."
		TArray<double> EntryBearingsDeg;
		double FromBearingDeg = 0.0;
		FSitClipNumbers Clip;
		FSitGeometry Geometry;
		/** The mark's own authored location before the sit filled it (unset = a place-ref mark, the authoring the skill teaches). */
		TOptional<FVector> AuthoredMarkLocation;
		TArray<FString> Warnings;
		TArray<FString> Log;
		bool IsSet() const { return MarkIndex != INDEX_NONE; }
		const FSitEntry& Chosen() const { return Catalogue.Into[Entry]; }
	};

	/**
	 * THE sit resolver (game thread), one call for the preview and the bake. On a take with no sitOn: true, Out unset, Marks untouched. On a
	 * sitOn that is not the v1 shape (IsSitAtGoalEnd): true, Out unset - BuildPlaySteps refuses it with NotLastOnGoalSentence(). Otherwise:
	 * the beat's `seat` block (get_route_take / the preview payload: {place_id, slot, kind, anchor_path, state, location, facing, name}) ->
	 * SIT_PLACE_NOT_SIT / unresolved seat refusals -> ProbeSeat (SIT_NO_SURFACE) -> the catalogue -> every clip's approach bearing -> the
	 * choice -> the floor (stage ground under the approach point, the anchor ignored; else the previous mark's Z) -> the geometry, and the
	 * GOAL mark's JSON `location` is SET to the approach point (a mark with its own location is overridden, with a warning naming the
	 * distance - doc 84 L1: the approach is derived). False + OutRefusal: one sentence naming the mark and beat.
	 */
	bool ResolveSitTake(const AUsdStageActor* StageActor, const TArray<TSharedPtr<FJsonValue>>& Marks, double MeshYawDeg, FSitPlan& Out, FString& OutRefusal);

	/** The `probed` kwarg for this plan's one seat ({place_id: {slot: z}}). */
	TSharedRef<FJsonObject> PlanProbedJson(const FSitPlan& Plan);

	/** Base (may be null) with Add's places / slots written over it - a copy; neither input is changed. */
	TSharedRef<FJsonObject> MergeProbed(const TSharedPtr<FJsonObject>& Base, const TSharedRef<FJsonObject>& Add);

	/** The plan -> the sitOn's FBeatInput (SitClipPath / SitClipSeconds / SitClipStartPos / SitStartYawDeg / SitSeatYawDeg), so the ONE
	 *  timing function (TheatreRouteTiming::PlanTake) times it. Nothing when the plan is unset. */
	void ApplyToTimingMarks(const FSitPlan& Plan, TArray<TheatreRouteTiming::FMarkInput>& Marks);
}
