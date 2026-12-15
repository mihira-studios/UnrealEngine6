// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Shot-simulation constants, the bake log category and its line sink - lifted VERBATIM out of
// TheatreGenAnimBaker.cpp (doc 76 section 7, B2 slice S1) so the coming UTheatreShotSimSession (S2+) and the
// GenAnim baker adapter share ONE definition of each. Pure move: every value below is the literal the baker
// had; nothing here may change without hand-bumping GCodeVersion, because ComputeSolverFingerprint
// (TheatreShotSimCommon.cpp) prints GCodeVersion, GSubsteps, GPreRollSeconds, GSettle*, GVia* and
// GGoalCrawlCmS into every take's bake:solverFingerprint - a changed literal flips every take to SOLVER_DRIFT.
//
// `inline constexpr`: one entity across every TU (and unity blob) that includes this - no per-TU statics.
//
// Logging: LogTheatreGenAnimBake is DEFINED once in TheatreShotSimCommon.cpp (it was file-static in the
// baker). Lifted code must log through it (or through Say as a TheatreGenAnimBakeCommon::FLogSink) so the
// lead's grep lines (=== GenAnim.Bake BEGIN / END, GOALTIMING, root determinism, READBACK ...) stay in one
// category. Module-private: not exported, not for the spikes (they include TheatreGenAnimBakeCommon.h only).
// =====================================================================================

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreGenAnimBake, Log, All);

namespace TheatreShotSim
{
	/** HAND-BUMP whenever solve or bake SEMANTICS change: it is the code half of the solver fingerprint (doc 53 section 8.3). */
	inline constexpr const TCHAR* GCodeVersion = TEXT("genanim-baker/2 2026-10-13"); // /2: the STOP approach ramp ends ON the mark (was 5 cm short - the stop creep), sampled one tick ahead

	inline constexpr int32 GSubsteps = 3;                  // k (D16(11)): 72 Hz at 24 fps
	inline constexpr double GPreRollSeconds = 0.5;         // doc 53 section 12.4 (UNVERIFIED that 0.5 s suffices - the ABP state at t=0 is logged)
	inline constexpr double GSettleSpeedCmS = 0.5;         // doc 53 section 12.6 / the spike's settle threshold
	inline constexpr double GSettleSeconds = 0.5;          // doc 53 section 12.6, re-expressed in seconds
	inline constexpr double GMarkToleranceCm = 5.0;        // D13: a STOP / GOAL comes to rest within 5.0cm
	inline constexpr double GViaArrivalCm = 5.0;           // TheatreNavGroup PumpAuthoredActions, verbatim
	inline constexpr double GViaStallSpeedCmS = 5.0;       //   "
	inline constexpr double GViaStallDistCm = 30.0;        //   "
	inline constexpr double GGoalCrawlCmS = 10.0;          //   "
	inline constexpr double GDeterminismGateCm = 0.001;    // doc 51 acceptance (D12/D14)
	inline constexpr double GStopHeightToleranceCm = 1.0;  // P0b (doc 75): a rest instant's feet Z vs the stage ground Z
	inline constexpr double GStopHeightProbeCm = 100.0;    // P0b: trace window above/below the rest feet (a miss beyond it warns)
	inline constexpr double GResyncWaitSeconds = 2.0;      // post-bake verify: wall time to wait for the stage actor to resync
	inline constexpr double GStallWallSeconds = 15.0;      // no world tick for this long = the editor world is not ticking
	inline constexpr int32 GSpawnGateMaxFrames = 30;       // frames to wait for the engine loop to pick the fixed step up

	// ---- B3 (doc 75 B3, 73-A1, Q11): the EXTENDED sim range. NOT printed into the legacy fingerprint (the legacy range
	// leaves the fingerprint byte-identical); a bake under the extended range appends a "range=" part that prints them.
	inline constexpr double GRangePreRollSeconds = 5.0;           // sim starts first - 5 s (an unrecorded hold; see doc 76b)
	inline constexpr double GRangePostRollSeconds = 5.0;          // sim ends at max(last + 5 s, settle)
	inline constexpr double GRangeHardCapAfterLastSeconds = 15.0; // hard cap = last + 15 s, with a take warning

	// ---- Route bakes. Moved here from TheatreGenAnimBaker.cpp (2026-10-13, values unchanged except the hand-bump) so the Route take
	// projection (TheatreRouteTake.cpp) can compute the same Route fingerprint the baker records, and show a Route take whose bake
	// was produced by older code as out of date (TheatreGenAnim::ComputeRouteSolverFingerprint / CompareSolverFingerprints).

	/** Route bakes: the HAND-BUMPED code version of the Route adapter (printed into the Route part of the fingerprint). */
	inline constexpr const TCHAR* GRouteCodeVersion = TEXT("route-baker/12 2026-10-24"); // /12 (main agent's call 2026-10-24): a set travel time slower than the speed carried in over a PASS is honoured (FSolveParams::bTimedLegMayCruiseBelowCarryIn, Route only - departs the PASS at the slower speed, as a blank-travel gait change already does) instead of arriving early "could not be matched exactly"; /11 (lead 2026-10-23: "don't slow down unless the director tells it explicitly ... if the transition is on auto, then let it run along and get to the final mark faster"): an AUTO, blank-travel leg out of a PASS mark takes the resolved gait (and cruise) of the leg it arrives from, transitively (TheatreGenAnimSolver::AutoGaitCarriesThroughPass - Route solves only, FSolveParams::bAutoGaitCarriesThroughPass; the traversal planner plans clips / jumps for that gait, TheatreRouteTraversal::InitialLegGaits); and a run-off that ended at its leg's cruise RESUMES over a PASS mark inside its reach into a slower (explicit) leg, slowing at the run-off decel in the run-up gait to that leg's cruise - the solver's per-walk model - instead of a one-step brake (TheatreRouteJump::RunOffResumesOnLeg, the bake's dormant run-off); /10: the jump RUN-UP replaces /7's take-off boost (lead: "Build it on the run-up") - a gap jump whose approach is slower than the speed the ~40 cm apex flight needs ACCELERATES on the leg into the take-off to that speed at the sprint row's start accel, capped at sprint cruise (TheatreRouteJump flight RUNUP; the speed-up start = (v^2 - v_leg^2) / (2 a) before the take-off, clamped to the leg's start; the stitch puts it in as an exact point, the solver models the section, the bake drives it at the run-up top / sprint gait via the solver's DrivenLegSpeedCmS / DrivenLegGaitIndex, then - lead 2026-10-23 "Run it off" - after the touchdown the landing speed is RUN OFF at sprint's stop decel back to the leg's cruise in the sprint gait (solver piece RunOffDecelCmS2 + the bake's RUN-OFF block; a STOP / GOAL or take-off inside its reach is met on its ramp at the same decel), then the leg's own gait); when even sprint cannot reach it within the run-up: amber, and the momentum arc at the reachable speed onto the planned landing (flight RUNUPSHORT); the jump fingerprint says flight=runup|runupshort and gains runup=<cm> (a /7-/9 flight=boost jump reads out of date; carry / flat / drop strings unchanged); the planner's one re-plan compares the solved run-up's take-off speed; /9 (relayed lead rulings 2026-10-14; the 2026-10-14 review fixes - a carried speed capped at the stop ramp when the walk on goes straight into a STOP / GOAL, the kept-run-clip re-check after a re-solve, the ease-up capping only the buried depth - ride in /9, still unbuilt and unreleased, so no bump):the BAKE carries a traversal clip's exit speed into the walk after its hand-back (UTheatreNavDriverComponent::SeedPlanarVelocity, WalkOnFromHandBack) instead of restarting from rest - the solver's walk-out model (it always started at the clip's exit speed; /8's from-rest planner change is reversed) is now what the bake drives; a root handed back more than 2 cm under the ground is eased up over 0.1 s (EaseUpOntoGround) instead of a one-step pop; the standing-clip re-selection keeps a running clip whose take-off speed is reachable to within 15 % of its entry speed; /8: a clip with a BackLedge / BackFloor warp window (the hurdle) lands where the bake warps it (TheatreRouteCrossing::LandingAlongCm), not where the unwarped clip lands; (/8's from-rest walk-out, reversed by /9); /7: the gap-jump flight rule (lead 2026-10-14, "boost the guy in the direction of travel + jump apex"; "Boost now, run-up next"): flight time from a natural ~40 cm apex (TheatreRouteJump::GApexTargetCm), launch speed = max(approach, what the gap needs) added AT the take-off, a faster approach carries the landing past the planned point (fallback: the flat momentum arc when that is off the far top); the jump fingerprint gains vh= and flight= (a /6 gap jump reads out of date); drops unchanged; /6: doc 91 - the Route bake plays JUMPS / DROPS (automatic off a top with no walk-around, or stored): the arc re-solved at the hand-off from the feet with the planned N, flown by TheatreRouteJump::FJumpOwner (seam InAir, predictor arc, landing pulse), touchdown hand-back through the walk-on shared with the clips, jump record rows; also a climb measured from the take-off surface and legs judged from a top (steps 1-3); /5: a mantle / climb whose top mark is a PASS holds a movement intent toward the next mark through the clip (UTheatreNavDriverComponent::SetHeldInputDirection) - GASP's "With Movement Input" stopper ends it early, and the planner reads the stop that way; /4: a traversal clip's predicted hand-back counts only the GASP stopper windows whose BlendOutCondition fires in the bake (TheatreRouteMontage::ModelTraversalStop) - the standing mantle and the climb now hand back at their auto blend-out; /3: the navmesh is built once per bake (shared by the timing passes) over an area grown by the longest run-up (doc 85); /2: the arrival rule (FSimRun::MarkArriveStep) for mark arrive + first beat begin

	/** Doc 94 6.2: the HAND-BUMPED code version of the "Arrive with" re-time (TheatreRouteSyncPlanner / TheatreRouteSync). Printed as
	 *  ";sync=<this>" ONLY into the fingerprints of takes that baked a synced mark (TheatreGenAnim::WithRouteSyncPart), and "sync" is a
	 *  CODE key in CompareSolverFingerprints - so a bump reads only synced takes "BAKE CODE CHANGED"; unsynced Route takes and every
	 *  GenAnim take never carry the key and never flip. Bump it whenever the re-time's semantics change. */
	inline constexpr const TCHAR* GRouteSyncCodeVersion = TEXT("route-sync/1 2026-10-24");

	/** Doc 129 ("Loosen a group"): the HAND-BUMPED code version of the Loose values' semantics - the departure delay stood after a mark's
	 *  beats, the paced gait table, and the loose sync allowance inside the arrive-with re-time (reference solve, carried + clamped cap).
	 *  Printed as ";loose=<this>" ONLY into the fingerprints of takes that CARRY a Loose value (TheatreGenAnim::WithRouteLoosePart),
	 *  appended OUTERMOST (after the sit part); "loose" is a CODE key in CompareSolverFingerprints. Every other take - and every GenAnim
	 *  take - never carries it, so neither this addition nor a later bump flips them. Bump it whenever those semantics change. */
	inline constexpr const TCHAR* GRouteLooseCodeVersion = TEXT("route-loose/2 2026-11-23");

	/** B5 (2026-12-14): the HAND-BUMPED code version of the converted-character retarget (TheatreRouteRig: own FK from an aim-aligned
	 *  reference, pelvis height scaled, two-bone contact IK faded over 0.25 s, every other joint rebuilt from its parent). Printed as
	 *  ";rig=<this>" ONLY into the fingerprints of takes whose character is a CONVERTED DCC character (TheatreGenAnim::WithRouteRigPart),
	 *  appended OUTERMOST (after the loose part); "rig" is a CODE key in CompareSolverFingerprints. Kit-Manny takes - and every GenAnim
	 *  take - never carry it, so neither this addition nor a later bump flips them. Bump it whenever the retarget's output changes. */
	inline constexpr const TCHAR* GRouteRigCodeVersion = TEXT("route-rig/1 2026-12-14");

	/** Doc 95: the HAND-BUMPED code version of the directed-contact bake (paired beats). Printed as ";pair=<this>;pairs=<md5 of the
	 *  parsed beat_clips.json pairs section>" ONLY into the fingerprints of takes that baked a paired beat (TheatreGenAnim::
	 *  WithRoutePairsPart). "pair" is a CODE key, "pairs" a settings key (a catalogue edit reads "solver settings changed (pairs)").
	 *  Unpaired Route takes and every GenAnim take never carry either key, so neither a bump nor a catalogue edit ever flips them. */
	// route-pair/2 (doc 95 C5): the victim's clip now ends in the RAGDOLL at its trigger instead of blending back to idle (C4a's interim) -
	// every paired take recorded with /1 reads BAKE CODE CHANGED.
	// route-pair/3 (doc 95 "As built (no wait at contact)", after the lead's 2026-10-25 "definitely not acceptable" on the attacker standing
	// before its punch): the attacker never stands at its contact mark - its slack is stood BEFORE it leaves its previous stop (planned
	// departure delay + a run-time departure hold), its walked last leg is trimmed by the closed-loop arrival control onto the victim's play
	// step, and its clip starts on that step even mid-glide. The victim's bake is unchanged, but it carries the same key: every paired take
	// recorded with /2 (victim and attacker) reads BAKE CODE CHANGED.
	// route-pair/4 (doc 95 "As built (arrive facing + proposal victim)", after the lead's 2026-10-25 "blend to the correct pose faster than
	// stand about a bit and then punch" on the attacker's 0.85 s turn in place): the attacker walks into its contact mark through an implicit
	// approach point behind it on the derived facing (the path changes), so it arrives facing the victim; the on-time stand allows the
	// arrival control's 2-step margin. Every paired take recorded with /3 (victim and attacker) reads BAKE CODE CHANGED.
	inline constexpr const TCHAR* GRoutePairCodeVersion = TEXT("route-pair/4 2026-10-25");

	/** Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): the HAND-BUMPED code version of the victim's
	 *  get-up after the ragdoll (rest exit, chooser, root motion, the hold). Printed as ";getup=<this>" ONLY into the fingerprints of takes
	 *  that baked a victim set to get up (TheatreGenAnim::WithRouteGetUpPart), appended after the pairs part; "getup" is a CODE key in
	 *  CompareSolverFingerprints. So a stays-down takedown (victim or attacker), every other Route take and every GenAnim take never carry
	 *  it - neither this addition nor a later bump flips them. GRoutePairCodeVersion is NOT bumped for it: the stays-down bake is unchanged.
	 *  Bump this whenever the get-up's semantics change. */
	inline constexpr const TCHAR* GRouteGetUpCodeVersion = TEXT("route-getup/1 2026-10-26");

	/** Doc 103: the HAND-BUMPED code version of the pre-shot start (departure inside the stored pre-roll) and the turn on arrival (the
	 *  facing offset grown on the plan's clock). Printed as ";stride=<this>" ONLY into the fingerprints of takes that baked either
	 *  (TheatreGenAnim::WithRouteStridePart), appended LAST; "stride" is a CODE key. Every other take never carries it. */
	inline constexpr const TCHAR* GRouteStrideCodeVersion = TEXT("route-stride/2 2026-11-03"); // /2: the plan's stop ramp across PASS marks (ApplyStopRampAcrossPass) moves the turn-on-arrival window

	/** Doc 108 (stream C): the HAND-BUMPED code version of the upper-body driver and the perform beat (item timing, weights, gesture
	 *  presets, reach envelope, rifle foregrip, montage cues, traversal suppression, the looped perform). Printed as ";upper=<this>;
	 *  upperclips=<md5 of the resolved clip list>" ONLY into the fingerprints of takes with upper-body items or a perform beat
	 *  (TheatreGenAnim::WithRouteUpperPart), appended LAST (after the stride part); "upper" is a CODE key, "upperclips" a settings key.
	 *  Every other take - and every GenAnim take - never carries either, so neither this addition nor a later bump flips them. A take that
	 *  HAS items / a perform beat but whose record LACKS the key (an older build ignored them) reads BAKE CODE CHANGED by the code-key rule. */
	inline constexpr const TCHAR* GRouteUpperCodeVersion = TEXT("route-upper/6 2026-11-20"); // /2: additive slot; /3: support-hand orientation from the prop; /4: grip into UE's bone frame; /5: support goal corrected for the sim->visible retarget; /6: a stance from the shot start / to the take end is held through the recording's edges (HoldOpenStanceEdges)

	/** Fall v1 (stays down, 2026-11-11): the HAND-BUMPED code version of the Route fall - the ragdoll started on the fall beat's start
	 *  (no clip, the motion it had handed to the bodies) and recorded to the end of the take. Printed as ";fall=<this>" ONLY into the
	 *  fingerprints of takes that baked a fall (TheatreGenAnim::WithRouteFallPart), appended LAST (after the upper part); "fall" is a CODE
	 *  key. Every other take - and every GenAnim take - never carries it, so neither this addition nor a later bump flips them. Bump it
	 *  whenever the fall's semantics change (a clip before the ragdoll, a get-up, a trigger rule). */
	inline constexpr const TCHAR* GRouteFallCodeVersion = TEXT("route-fall/1 2026-11-11");

	/** 2026-11-11 (lead: "do the vault then drop now"): the HAND-BUMPED code version of the VAULT-THEN-DROP - a vault / hurdle over a lower
	 *  far side whose clip hands the root, at C, to the jump's fall (TheatreRouteJump::PlanVaultDrop, UTheatreGenAnimBaker::VaultDropToFall).
	 *  Printed as ";vaultdrop=<this>" ONLY into the fingerprints of takes that baked at least one (TheatreGenAnim::WithRouteVaultDropPart),
	 *  appended LAST (after the fall part); "vaultdrop" is a CODE key. Every other take - and every GenAnim take - never carries it, so
	 *  neither this addition nor a later bump flips them. Bump it whenever the vault-then-drop's semantics change (the trigger, C, the seed,
	 *  the hand-off step, the hurdle's floor). */
	inline constexpr const TCHAR* GRouteVaultDropCodeVersion = TEXT("route-vaultdrop/1 2026-11-11");

	/**
	 * Route bakes: the ABP warm-up held BEFORE the stored 5 s pre-roll. The cache stores [shot start - 5 s, ...] (lead ruling,
	 * "store keys pre 1001 ... symmetric"), but the proxy's first sample after its spawn is the ABP's settle from the spawn pose -
	 * the reason the legacy bake holds 0.5 s before t = 0 (GPreRollSeconds). So the simulation starts 5 s + this before the shot
	 * and only the last 5 s of the hold are stored. Two-way: unrecorded, printed into the Route fingerprint.
	 */
	inline constexpr double GRouteAbpSettleSeconds = GPreRollSeconds;

	/**
	 * B3: Theatre.GenAnim.Bake.LegacyRange (default 1). 1 = the pre-B3 range (0.5 s pre-roll, end on the GOAL settle,
	 * ABORT at 2 x predicted + 10 s) - the B gate's regression mode. 0 = the extended range (FShotSimRange::Extended).
	 * Defined in TheatreShotSimCommon.cpp; read once per bake by the baker, and by ComputeSolverFingerprint.
	 */
	bool UseLegacyRange();

	/** Log one line to LogTheatreGenAnimBake at Error / Warning / Log. Usable as a TheatreGenAnimBakeCommon::FLogSink. */
	void Say(ELogVerbosity::Type Verbosity, const FString& Line);
}

// =====================================================================================
// B3: the sim range (doc 76 section 6.1 "Range as parameters from day one"; design: doc 76b). Moved here from
// TheatreShotSimSession.h (the B2 S2 placeholders) so the pure arithmetic is testable without UHT or a world.
//
// t = 0 is RECORD STEP 0 = the shot's first frame (ShotStartFrame). LastSeconds is the shot's last frame in that time
// base. Every resolved step count is rounded UP to a stage frame (a multiple of GSubsteps), so the cache keeps
// LastStep == GSubsteps x (frames - 1).
// =====================================================================================

/** Adding an enumerator is a two-way door. */
enum class EShotSimSettleRule : uint8
{
	/** Baker: after the GOAL action, ground speed < GSettleSpeedCmS for GSettleSeconds; end on the next stage frame. */
	LegacyCharacterGoalSettle,
	/** 73-A1 + Q11: end = max(last + PostRollSeconds, settle). A walkOn member is EXCLUDED from the settle test: it ends at
	 *  last + PostRollSeconds. The settle predicate itself is the client's (N = 1: the legacy character predicate). */
	PostRollOrSettle,
};

enum class EShotSimHardCapRule : uint8
{
	/** ABORT (samples discarded) at 2 x predicted + 10 s; the client derives the seconds. */
	LegacyAbortAtTwicePredictedPlus10,
	/** 73-A1: at last + HardCapAfterLastSeconds the sim ENDS keeping its samples, and the take gets a warning. The baker
	 *  still ABORTS if the goal was never reached by then (a truncated take would skip a director's mark). */
	EndWithWarningAtLastPlus15,
};

/** FShotSimRange resolved against a fixed step. INDEX_NONE = that rule is not active. */
struct FShotSimRangeSteps
{
	/** World ticks held in place before record step 0 (>= 1). */
	int32 PreRollSteps = 1;
	/** Earliest record step the sim may end at (PostRollOrSettle): frame-aligned. */
	int32 MinEndStep = INDEX_NONE;
	/** Record step at which the extended hard cap fires (EndWithWarningAtLastPlus15): frame-aligned. */
	int32 HardCapStep = INDEX_NONE;
};

struct FShotSimRange
{
	/** Unrecorded world ticks held in place before step 0. Defaults to the existing constant, not a new literal. */
	double PreRollSeconds = TheatreShotSim::GPreRollSeconds;
	/** PostRollOrSettle only. */
	double PostRollSeconds = TheatreShotSim::GRangePostRollSeconds;
	/** EndWithWarningAtLastPlus15 only. */
	double HardCapAfterLastSeconds = TheatreShotSim::GRangeHardCapAfterLastSeconds;
	/** The shot's last frame, seconds after record step 0. Read by the two extended rules only. */
	double LastSeconds = 0.0;
	EShotSimSettleRule SettleRule = EShotSimSettleRule::LegacyCharacterGoalSettle;
	EShotSimHardCapRule HardCapRule = EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10;

	/** Default-constructed == this: today's behaviour, PreRollSeconds = GPreRollSeconds. */
	static FShotSimRange Legacy() { return FShotSimRange(); }

	/** [first - 5 s, max(last + 5 s, settle)], hard cap last + 15 s. */
	static FShotSimRange Extended(double InLastSeconds)
	{
		FShotSimRange Range;
		Range.PreRollSeconds = TheatreShotSim::GRangePreRollSeconds;
		Range.LastSeconds = InLastSeconds;
		Range.SettleRule = EShotSimSettleRule::PostRollOrSettle;
		Range.HardCapRule = EShotSimHardCapRule::EndWithWarningAtLastPlus15;
		return Range;
	}

	/** False + OutError for a range no client could mean. */
	bool Validate(FString& OutError) const
	{
		if (!FMath::IsFinite(PreRollSeconds) || !(PreRollSeconds > 0.0))
		{
			OutError = FString::Printf(TEXT("pre-roll %.3fs must be finite and > 0."), PreRollSeconds);
			return false;
		}
		const bool bExtended = SettleRule != EShotSimSettleRule::LegacyCharacterGoalSettle || HardCapRule != EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10;
		if (bExtended && (!FMath::IsFinite(LastSeconds) || LastSeconds < 0.0 || !FMath::IsFinite(PostRollSeconds) || PostRollSeconds < 0.0
			|| !FMath::IsFinite(HardCapAfterLastSeconds) || HardCapAfterLastSeconds < PostRollSeconds))
		{
			OutError = FString::Printf(TEXT("extended range needs last %.3fs >= 0 and 0 <= post-roll %.3fs <= hard cap after last %.3fs."),
				LastSeconds, PostRollSeconds, HardCapAfterLastSeconds);
			return false;
		}
		return true;
	}

	/** Dt > 0. The legacy rules leave MinEndStep / HardCapStep INDEX_NONE; PreRollSteps is the exact pre-B3 expression. */
	FShotSimRangeSteps ResolveSteps(double Dt) const
	{
		auto RoundUpToFrame = [](int32 Step) { return ((Step + TheatreShotSim::GSubsteps - 1) / TheatreShotSim::GSubsteps) * TheatreShotSim::GSubsteps; };
		FShotSimRangeSteps Steps;
		Steps.PreRollSteps = FMath::Max(1, FMath::RoundToInt32(PreRollSeconds / Dt)); // int32 math (CR2 top-up nit); same value as pre-B3
		if (SettleRule == EShotSimSettleRule::PostRollOrSettle)
		{
			Steps.MinEndStep = RoundUpToFrame(FMath::CeilToInt32((LastSeconds + PostRollSeconds) / Dt - 1e-9));
		}
		if (HardCapRule == EShotSimHardCapRule::EndWithWarningAtLastPlus15)
		{
			Steps.HardCapStep = RoundUpToFrame(FMath::CeilToInt32((LastSeconds + HardCapAfterLastSeconds) / Dt - 1e-9));
		}
		return Steps;
	}

	/**
	 * The record step the sim ends at, or INDEX_NONE while undecided. SettleEndStep = the member's own settle-derived end
	 * (the legacy predicate's frame-rounded step; INDEX_NONE until it has settled). Legacy: exactly SettleEndStep.
	 * PostRollOrSettle: max(SettleEndStep, MinEndStep); a walkOn member never settles (Q11): MinEndStep from the start.
	 */
	int32 ResolveEndStep(const FShotSimRangeSteps& Steps, int32 SettleEndStep, bool bWalkOn) const
	{
		if (SettleRule != EShotSimSettleRule::PostRollOrSettle)
		{
			return SettleEndStep;
		}
		if (bWalkOn)
		{
			return Steps.MinEndStep;
		}
		return SettleEndStep == INDEX_NONE ? INDEX_NONE : FMath::Max(SettleEndStep, Steps.MinEndStep);
	}

	/** EndWithWarningAtLastPlus15 only: Step has reached the cap. The caller asks only while the end is undecided. */
	bool HardCapReached(const FShotSimRangeSteps& Steps, int32 Step) const
	{
		return HardCapRule == EShotSimHardCapRule::EndWithWarningAtLastPlus15 && Steps.HardCapStep != INDEX_NONE && Step >= Steps.HardCapStep;
	}
};
