// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteTiming.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreRouteInStride.h"
#include "Blocking/TheatreRouteSit.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace TheatreRouteTiming
{
	const TCHAR* LexToString(EBeatTiming Timing)
	{
		switch (Timing)
		{
		case EBeatTiming::Timed:             return TEXT("timed");
		case EBeatTiming::UnknownUntilBaked: return TEXT("duration_unknown_until_baked");
		case EBeatTiming::OpenEnded:         return TEXT("open_ended");
		case EBeatTiming::NotTimed:          return TEXT("not_timed");
		}
		return TEXT("not_timed");
	}

	bool FMarkPlan::AllBeatsTimed() const
	{
		for (const FBeatPlan& B : Beats)
		{
			if (B.Timing == EBeatTiming::UnknownUntilBaked || B.Timing == EBeatTiming::NotTimed)
			{
				return false;
			}
		}
		return true;
	}

	TArray<FString> FTakePlan::DescribeUntimedBeats() const
	{
		TArray<FString> Out;
		for (const FMarkPlan& M : Marks)
		{
			for (const FBeatPlan& B : M.Beats)
			{
				if (B.Timing == EBeatTiming::UnknownUntilBaked || B.Timing == EBeatTiming::NotTimed)
				{
					Out.Add(FString::Printf(TEXT("mark %s beat %s (%s): %s - %s"), *M.Name, *B.Name, *B.Kind, LexToString(B.Timing), *B.Reason));
				}
			}
		}
		return Out;
	}

	namespace
	{
		/** The facing state while one mark's beats are applied in order. */
		struct FFacing
		{
			TOptional<double> ArrivalYawDeg;
			double DeltaDeg = 0.0;      // cumulative relative turn since arrival
			bool bDeltaKnown = true;    // false after a turn whose angle could not be resolved
		};

		bool IsAnimationDriven(const FString& Kind)
		{
			// Doc 108 s3.1 (stream C): `perform` - a clip played in place at the mark, timed and played exactly like lookAround (+ loop).
			return Kind == TEXT("lookAround") || Kind == TEXT("perform") || Kind == TEXT("sitOn") || Kind == TEXT("standUp");
		}

		FString DescribePin(const FBeatInput& B)
		{
			if (B.Provider.IsEmpty() && B.Variant.IsEmpty())
			{
				return FString();
			}
			return FString::Printf(TEXT(" (provider '%s', variant '%s')"), *B.Provider, *B.Variant);
		}

		/** Plans ONE beat. Mutates the mark's flags / the running facing; the caller owns the schedule cursor. */
		FBeatPlan PlanBeat(const FBeatInput& B, const FOptions& Opt, bool bTakeHasChip, FMarkPlan& M, FFacing& Facing, double SlackSeconds = 0.0)
		{
			FBeatPlan R;
			R.Name = B.Name;
			R.Kind = B.Kind;

			const bool bHasDuration = B.DurationSeconds.IsSet() && *B.DurationSeconds > 0.0;
			const double Authored = bHasDuration ? *B.DurationSeconds : 0.0;

			auto Timed = [&R](const TCHAR* Status, double Seconds, const FString& Reason)
			{
				R.Status = Status;
				R.Timing = EBeatTiming::Timed;
				R.DurationSeconds = Seconds;
				R.SolverSeconds = Seconds;
				R.Reason = Reason;
			};
			// Unknown length: the solver gets the authored lower bound (or 0) and EVERYTHING says so.
			auto Unknown = [&R, &M](double SolverLowerBound, bool bTimeLost, const FString& Reason)
			{
				R.Status = SolverLowerBound > 0.0 ? TEXT("partial") : TEXT("ignored");
				R.Timing = EBeatTiming::UnknownUntilBaked;
				R.SolverSeconds = SolverLowerBound;
				R.Reason = FString::Printf(TEXT("duration unknown until baked: %s"), *Reason);
				M.bLosesTime |= bTimeLost;
			};
			auto NotTimed = [&R, &M](const FString& Reason, bool bTimeLost)
			{
				R.Status = TEXT("ignored");
				R.Timing = EBeatTiming::NotTimed;
				R.Reason = Reason;
				M.bLosesTime |= bTimeLost;
			};

			if (B.Kind == TEXT("idle"))
			{
				if (B.bUntilShotEnd)
				{
					R.Status = TEXT("ignored");
					R.Timing = EBeatTiming::OpenEnded;
					R.Reason = TEXT("runs through the end of the sim range (untilShotEnd, C69-1): no time to add, and nothing follows the GOAL");
					M.bHeldUntilShotEnd = true;
				}
				else if (B.bElastic && SlackSeconds > 0.0)
				{
					// Doc 94 S4: an early follower's wait for a synced arrival (only ever > 0 from the arrive-with re-time).
					const FString Why = FString::Printf(TEXT("elastic: %s%.3f s of slack waiting for a synced arrival (Arrive with)%s"),
						bHasDuration ? *FString::Printf(TEXT("the authored %.3f s + "), Authored) : TEXT(""), SlackSeconds,
						bTakeHasChip ? TEXT("; the slack a moment adds is not modelled") : TEXT(""));
					Timed(bTakeHasChip ? TEXT("partial") : TEXT("modeled"), Authored + SlackSeconds, Why);
				}
				else if (bHasDuration)
				{
					if (!B.bElastic)
					{
						Timed(TEXT("modeled"), Authored, FString());
					}
					else if (bTakeHasChip)
					{
						Timed(TEXT("partial"), Authored, TEXT("elastic: the authored duration is used; the slack a moment / synced arrival adds is not modelled"));
					}
					else
					{
						Timed(TEXT("modeled"), Authored, TEXT("elastic: the authored duration is used; a take without moments has no slack to add"));
					}
				}
				else if (B.bElastic)
				{
					if (bTakeHasChip)
					{
						Unknown(0.0, true, TEXT("elastic idle with no authored duration, in a take with a moment chip: its length is slack that only the moments / synced arrivals produce"));
					}
					else
					{
						Timed(TEXT("modeled"), 0.0, TEXT("elastic idle with no authored duration, in a take without moments: there is no slack to absorb, so it is exactly 0 s"));
					}
				}
				else
				{
					Unknown(0.0, true, TEXT("idle without a duration (the validator requires one unless elastic or untilShotEnd)"));
				}
			}
			else if (B.Kind == TEXT("turn"))
			{
				double DeltaDeg = 0.0;
				bool bAngleKnown = false;
				FString WhyUnknown;
				if (B.TurnDegrees.IsSet())
				{
					DeltaDeg = *B.TurnDegrees;
					bAngleKnown = true;
				}
				else if (B.bAbsoluteTurn)
				{
					if (!B.FaceYawDeg.IsSet())
					{
						WhyUnknown = TEXT("absolute turn toward a target: the angle needs the target's direction, which only a world knows");
					}
					else if (!Facing.ArrivalYawDeg.IsSet() || !Facing.bDeltaKnown)
					{
						WhyUnknown = TEXT("absolute turn (faceDirection): the angle needs the facing the character arrives with, known only after the solve");
					}
					else
					{
						// The shortest signed turn from the facing the previous beats left behind to the target yaw.
						DeltaDeg = FMath::UnwindDegrees(*B.FaceYawDeg - (*Facing.ArrivalYawDeg + Facing.DeltaDeg));
						bAngleKnown = true;
					}
				}
				else
				{
					WhyUnknown = TEXT("turn beat carries no angle");
				}

				if (bAngleKnown)
				{
					if (Opt.TurnRateDegS > 0.0)
					{
						// ADR 69 / D16(5): the time at a turn beat = max(authored duration, turn time), per beat.
						Timed(TEXT("modeled"), FMath::Max(Authored, FMath::Abs(DeltaDeg) / Opt.TurnRateDegS), FString());
					}
					else if (FMath::IsNearlyZero(DeltaDeg))
					{
						Timed(TEXT("modeled"), Authored, FString());
					}
					else
					{
						Unknown(Authored, true, TEXT("no standing-turn rate is available, so the turn's own time cannot be computed (the authored duration, if any, is a lower bound)"));
					}
					R.TurnDeg = DeltaDeg;
					Facing.DeltaDeg += DeltaDeg;
					M.NetTurnDeg += DeltaDeg;
				}
				else
				{
					Unknown(Authored, true, FString::Printf(TEXT("%s%s"), *WhyUnknown,
						bHasDuration ? *FString::Printf(TEXT("; the authored %.3f s is a lower bound"), Authored) : TEXT("")));
					Facing.bDeltaKnown = false;
					M.bNetTurnKnown = false;
				}
			}
			else if (B.Kind == TEXT("sitOn") && !B.SitClipPath.IsEmpty())
			{
				// 2026-11-11 (choreoGRAPH sitOn, S3): the caller resolved the bench clip (TheatreRouteSit::ResolveSitTake - the preview's and the
				// bake's ONE resolver). The beat = a standing turn onto the clip's start facing + the clip to the idle crossfade; seated after it
				// to the end of the take (only the GOAL's last beat is ever resolved, so the mark is held like an untilShotEnd idle).
				R.bSit = true;
				R.ClipPath = B.SitClipPath;
				R.ClipSeconds = B.SitClipSeconds;
				R.SitClipStartPos = B.SitClipStartPos;
				R.SitStartYawDeg = B.SitStartYawDeg;
				M.bHeldUntilShotEnd = true;
				if (!B.SitStartYawDeg.IsSet() || !Facing.ArrivalYawDeg.IsSet() || !Facing.bDeltaKnown)
				{
					Unknown(B.SitClipSeconds, false, FString::Printf(TEXT("the turn onto the bench clip's start facing needs the facing the character arrives with (known after the solve); the clip itself plays %.3f s"),
						B.SitClipSeconds));
				}
				else
				{
					double TurnDeg = FMath::UnwindDegrees(*B.SitStartYawDeg - (*Facing.ArrivalYawDeg + Facing.DeltaDeg));
					TurnDeg = FMath::Abs(TurnDeg) < 1.0 ? 0.0 : TurnDeg; // the driver discards < 1 deg the same way
					if (!FMath::IsNearlyZero(TurnDeg) && !(Opt.TurnRateDegS > 0.0))
					{
						Unknown(B.SitClipSeconds, false, TEXT("no standing-turn rate is available, so the turn onto the bench clip's start facing cannot be timed"));
					}
					else
					{
						R.SitTurnDeg = TurnDeg;
						R.SitTurnSeconds = FMath::IsNearlyZero(TurnDeg) ? 0.0 : FMath::Abs(TurnDeg) / Opt.TurnRateDegS;
						Timed(TEXT("modeled"), R.SitTurnSeconds + B.SitClipSeconds, FString::Printf(TEXT("turns %+.1f deg onto the bench clip's start (%.3f s), then the clip %s %.3f s to seated; seated to the end of the take"),
							TurnDeg, R.SitTurnSeconds, *B.SitClipPath, B.SitClipSeconds));
						M.NetTurnDeg += TurnDeg;
					}
				}
				// The facing after the beat: the seat's (the clip lands the actor facing it).
				if (B.SitSeatYawDeg.IsSet() && Facing.ArrivalYawDeg.IsSet())
				{
					Facing.DeltaDeg = FMath::UnwindDegrees(*B.SitSeatYawDeg - *Facing.ArrivalYawDeg);
					Facing.bDeltaKnown = true;
				}
			}
			else if (IsAnimationDriven(B.Kind))
			{
				// The clip, through the ONE resolver the preview and the bake share (doc 84). Asked once per beat.
				FBeatClip Clip;
				FString ClipWhyNot;
				const bool bClip = Opt.ResolveAnimClip && Opt.ResolveAnimClip(B, Clip, ClipWhyNot) && Clip.Seconds > 0.0 && !Clip.ObjectPath.IsEmpty();
				if (bClip)
				{
					R.ClipPath = Clip.ObjectPath;
					R.ClipSeconds = Clip.Seconds;
				}
				else
				{
					R.ClipWhyNot = !ClipWhyNot.IsEmpty() ? ClipWhyNot
						: (Opt.ResolveAnimClip ? FString::Printf(TEXT("no animation clip could be identified%s"), *DescribePin(B)) : FString(TEXT("no clip resolver was given to the plan")));
				}

				if (B.Kind == TEXT("perform") && bClip && B.bLoop)
				{
					// Doc 108 s3.1 (stream C): a looped perform repeats its clip over the AUTHORED duration (the last repeat is cut), so the beat
					// is exactly that duration. With none (elastic / untilShotEnd), the length is slack or open-ended - not baked yet: said, never
					// guessed (theatre_py _route_bakeable's perform `loop` note mirrors this).
					R.bLoop = true;
					if (bHasDuration)
					{
						Timed(TEXT("modeled"), Authored, FString::Printf(TEXT("clip %s, looped %.3f times to fill the authored %.3f s"),
							*Clip.Source, Authored / Clip.Seconds, Authored));
					}
					else
					{
						NotTimed(TEXT("not timed: a looped perform repeats its clip over durationSeconds, and this one has none (elastic / untilShotEnd looping is not baked yet)"), true);
					}
				}
				else if ((B.Kind == TEXT("lookAround") || B.Kind == TEXT("perform")) && bClip)
				{
					// Doc 84 section 4 (two-way default): the beat lasts max(authored, clip). The clip plays first; authored slack is stood AFTER it
					// (a turn stands its slack before - that is GenAnim parity, which an overlay has no reason to copy). A clip longer than the
					// authored time is never cut short: the beat grows, and says so.
					const double Seconds = FMath::Max(Authored, Clip.Seconds);
					FString Why = FString::Printf(TEXT("clip %s"), *Clip.Source);
					if (bHasDuration && Authored > Clip.Seconds)
					{
						Why += FString::Printf(TEXT("; the authored %.3f s adds %.3f s of standing after the clip"), Authored, Authored - Clip.Seconds);
					}
					else if (bHasDuration && Authored < Clip.Seconds)
					{
						Why += FString::Printf(TEXT("; the clip is longer than the authored %.3f s, so the beat lasts the clip (it is never cut short)"), Authored);
					}
					Timed(TEXT("modeled"), Seconds, Why);
				}
				else if (bHasDuration)
				{
					// ADR 69: an authored duration is the beat's length; whether the clip fits it is a bake matter.
					Timed(TEXT("partial"), Authored, FString::Printf(TEXT("the authored duration is used; whether the provider's clip fits it is checked at bake%s"),
						bClip ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *R.ClipWhyNot)));
					M.bLosesTime = true;
				}
				else if (bClip)
				{
					Timed(TEXT("modeled"), Clip.Seconds, FString::Printf(TEXT("duration from the animation asset: %s"), *Clip.Source));
				}
				else
				{
					Unknown(0.0, true, FString::Printf(TEXT("no authored duration and no animation asset could be identified%s (%s); its length is the provider's natural clip length"),
						*DescribePin(B), *R.ClipWhyNot));
				}
			}
			else if (B.Kind == TEXT("paired"))
			{
				// Doc 95: the takedown. The facing it starts with is the victim's pose yaw at its clip start (derived_attacker's input).
				if (Facing.bDeltaKnown && Facing.ArrivalYawDeg.IsSet())
				{
					R.PairFacingAtStartDeg = FMath::UnwindDegrees(*Facing.ArrivalYawDeg + Facing.DeltaDeg);
				}
				R.PairRole = B.PairRole;
				const bool bVictim = B.PairRole == TEXT("victim");
				const bool bAttacker = B.PairRole == TEXT("attacker");
				FPairBeatClip Clip;
				FString ClipWhyNot;
				const bool bClip = (bVictim || bAttacker) && Opt.ResolvePairClip && Opt.ResolvePairClip(B, Clip, ClipWhyNot) && Clip.Seconds > 0.0 && !Clip.ObjectPath.IsEmpty();
				if (bClip)
				{
					R.ClipPath = Clip.ObjectPath;
					R.ClipSeconds = Clip.Seconds;
					R.PairClipId = Clip.ClipId;
					R.PairLabel = Clip.Label;
					R.PairStrike = Clip.Strike;
					R.PairContactSeconds = Clip.ContactSeconds;
					R.PairHits = Clip.Hits;
					R.PairRagdollSeconds = Clip.RagdollSeconds;
					R.PairWarnings = Clip.Warnings;
				}
				else
				{
					R.ClipWhyNot = !ClipWhyNot.IsEmpty() ? ClipWhyNot
						: (Opt.ResolvePairClip ? FString(TEXT("no takedown clip could be identified")) : FString(TEXT("no pair resolver was given to the plan")));
				}
				R.PairTargetYawDeg = B.PairTargetYawDeg;

				if (!bVictim && !bAttacker)
				{
					NotTimed(FString::Printf(TEXT("not timed: a paired beat needs pairRole victim or attacker, got '%s'"), *B.PairRole), true);
				}
				else if (!bClip)
				{
					Unknown(0.0, true, FString::Printf(TEXT("no takedown clip (%s)"), *R.ClipWhyNot));
				}
				else if (bVictim)
				{
					Timed(TEXT("modeled"), Clip.Seconds, FString::Printf(TEXT("takedown %s; the victim's clip starts on the beat's start"), *Clip.Source));
				}
				else if (!B.PairTargetYawDeg.IsSet())
				{
					Unknown(Clip.Seconds, true, FString::Printf(TEXT("the attacker's turn onto the victim needs the victim's pose at its clip start (its take's preview, or its recording at bake); the clip's %.3f s is a lower bound, and the wait for the victim's clip start comes on top"),
						Clip.Seconds));
				}
				else if (!R.PairFacingAtStartDeg.IsSet())
				{
					Unknown(Clip.Seconds, true, TEXT("the attacker's turn onto the victim needs the facing it arrives with, known only after the solve"));
					Facing.bDeltaKnown = false;
					M.bNetTurnKnown = false;
				}
				else
				{
					const double Delta = FMath::UnwindDegrees(*B.PairTargetYawDeg - *R.PairFacingAtStartDeg);
					const double TurnDeg = FMath::Abs(Delta) < TheatreFight::GTurnSkipDeg ? 0.0 : Delta;
					if (!FMath::IsNearlyZero(TurnDeg) && !(Opt.TurnRateDegS > 0.0))
					{
						Unknown(Clip.Seconds, true, TEXT("no standing-turn rate is available, so the attacker's turn onto the victim cannot be timed"));
					}
					else
					{
						R.PairTurnDeg = TurnDeg;
						R.PairTurnSeconds = FMath::IsNearlyZero(TurnDeg) ? 0.0 : FMath::Abs(TurnDeg) / Opt.TurnRateDegS;
						Timed(TEXT("modeled"), R.PairTurnSeconds + Clip.Seconds, FString::Printf(TEXT("turns %+.1f deg (%.3f s) onto the victim%s, then takedown %s; the wait for the victim's clip start comes on top"),
							TurnDeg, R.PairTurnSeconds, FMath::IsNearlyZero(TurnDeg) && !FMath::IsNearlyZero(Delta) ? *FString::Printf(TEXT(" (%.2f deg left to the start correction)"), Delta) : TEXT(""),
							*Clip.Source));
					}
					// The facing after the beat (the clip's own root rotation is not tracked here: nothing plays after a takedown, Q3).
					R.TurnDeg = TurnDeg;
					Facing.DeltaDeg += TurnDeg;
					M.NetTurnDeg += TurnDeg;
				}
			}
			else if (B.Kind == TEXT("fall"))
			{
				// Fall v1 (stays down, 2026-11-11): the ragdoll starts on the beat's start (no clip) and is held to the end of the take, so the
				// beat has no length of its own - open-ended, exactly like an untilShotEnd idle (nothing to add to the solver, the GOAL is held).
				// A fall with a pinned clip (provider / variant, doc 89's "reaction clip then ragdoll") is NOT played by v1: refused here rather
				// than baked as a bare ragdoll the director did not ask for (MY call - two-way: drop this branch once the clip plays).
				if (!B.Provider.IsEmpty() || !B.Variant.IsEmpty())
				{
					NotTimed(FString::Printf(TEXT("not timed: a fall with a clip chosen for it%s is not baked yet - the bake plays the fall as a ragdoll only (no clip); clear provider / variant to bake it"),
						*DescribePin(B)), false);
				}
				else
				{
					R.Status = TEXT("ignored");
					R.Timing = EBeatTiming::OpenEnded;
					// 2026-11-11 "already down": the same open-ended beat - only WHEN the ragdoll starts differs (before the shot, a bake fact), so
					// the plan (offset, hold, facing) is the plain fall's; the reason says it.
					R.bAlreadyDown = B.bAlreadyDown;
					R.Reason = B.bAlreadyDown
						? FString::Printf(TEXT("already down: lying on the ground at the shot's first frame (the ragdoll starts %.1f s before the shot, inside the stored pre-roll) - stays down to the end of the take"), GAlreadyDownLeadSeconds)
						: FString(TEXT("falls (ragdoll) - stays down to the end of the take: no length of its own, nothing to add, and nothing may follow it"));
					M.bHeldUntilShotEnd = true;
				}
			}
			else if (B.Kind == TEXT("lookAt"))
			{
				NotTimed(TEXT("not timed: lookAt is disabled until spike S4 (the planner will not bake it)"), false);
			}
			else if (B.Kind == TEXT("moment"))
			{
				NotTimed(TEXT("not timed: a moment chip belongs to an island (a multi-character sim, later); this plan is per-character"), false);
				M.bHasChip = true;
			}
			else
			{
				NotTimed(FString::Printf(TEXT("not timed: unknown beat kind '%s'"), *B.Kind), true);
			}

			// The facing AFTER this beat (non-turn beats leave it where the previous beat did).
			if (Facing.bDeltaKnown)
			{
				R.FacingDeltaAfterDeg = Facing.DeltaDeg;
				if (Facing.ArrivalYawDeg.IsSet())
				{
					R.FacingYawAfterDeg = FMath::UnwindDegrees(*Facing.ArrivalYawDeg + Facing.DeltaDeg);
				}
			}
			return R;
		}
	}

	bool BeatAbsorbsSlack(const FBeatInput& Beat)
	{
		return Beat.Kind == TEXT("idle") && Beat.bElastic && !Beat.bUntilShotEnd;
	}

	bool MarkAbsorbsSlack(const FMarkInput& Mark)
	{
		return Mark.Beats.ContainsByPredicate([](const FBeatInput& B) { return BeatAbsorbsSlack(B); });
	}

	namespace
	{
		/** Doc 103 (turn on arrival): the lead share of a first-beat `turn` is turned while arriving, so the beat keeps only the rest and the
		 *  solver is fed only the rest of its angle. Every case it cannot apply keeps the beat a standing turn and says why. */
		void ApplyArrivalTurn(const FMarkInput& In, int32 BeatIndex, bool bFirstMark, const FOptions& Opt, FBeatPlan& BP, FMarkPlan& M)
		{
			BP.bOnArrival = true;
			auto Note = [&BP](const FString& Why)
			{
				BP.Reason = BP.Reason.IsEmpty() ? Why : FString::Printf(TEXT("%s; %s"), *BP.Reason, *Why);
			};
			if (bFirstMark || BeatIndex != 0 || BP.Kind != TEXT("turn"))
			{
				Note(FString::Printf(TEXT("on arrival is ignored here (%s: only a turn that is the first beat of a mark after START)"),
					TheatreRouteInStride::GCodeArrivalTurnPlace));
				return;
			}
			if (BP.Timing != EBeatTiming::Timed || !BP.DurationSeconds.IsSet() || !(Opt.TurnRateDegS > 0.0))
			{
				Note(TEXT("turns on arrival once its angle is known (after the solve); planned as a standing turn until then"));
				return;
			}
			if (FMath::IsNearlyZero(BP.TurnDeg))
			{
				return; // nothing to turn
			}
			if (!In.ArrivalLegSeconds.IsSet())
			{
				Note(TEXT("turns on arrival: how much overlaps the walk in needs the leg's time, known after the solve"));
				return;
			}
			const double TurnSec = FMath::Abs(BP.TurnDeg) / Opt.TurnRateDegS;
			const double Lead = TheatreRouteInStride::ArrivalTurnLeadSeconds(TurnSec, *In.ArrivalLegSeconds);
			if (!(Lead > 0.0))
			{
				return;
			}
			const double LeadDeg = Lead >= TurnSec ? BP.TurnDeg : BP.TurnDeg * Lead / TurnSec;
			const double Rest = FMath::Max(0.0, *BP.DurationSeconds - Lead);
			BP.DurationSeconds = Rest;
			BP.SolverSeconds = Rest;
			BP.ArrivalLeadSeconds = Lead;
			BP.ArrivalLeadTurnDeg = LeadDeg;
			M.NetTurnDeg -= LeadDeg; // PlanBeat added the whole turn; the solver gets only what is turned standing
			Note(FString::Printf(TEXT("turns %+.1f deg of %+.1f while arriving (the last %.3f s of the walk in), %.3f s standing after"),
				LeadDeg, BP.TurnDeg, Lead, Rest));
		}
	}

	FTakePlan PlanTake(const TArray<FMarkInput>& Marks, const FOptions& Options)
	{
		FTakePlan Plan;
		for (const FMarkInput& M : Marks)
		{
			for (const FBeatInput& B : M.Beats)
			{
				Plan.bTakeHasMomentChip |= B.Kind == TEXT("moment");
			}
		}

		const int32 NumMarks = Marks.Num();
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const FMarkInput& In = Marks[I];
			const bool bFirst = I == 0;
			const bool bLast = I == NumMarks - 1;

			FMarkPlan M;
			M.Name = In.Name;
			M.bOnlyMark = NumMarks == 1; // 2026-11-11: a lone START is also the take's last mark (a fall may end it; BuildPlaySteps)
			if (bFirst)
			{
				M.RouteKind = TEXT("START");
			}
			else if (bLast)
			{
				M.RouteKind = In.bWalkOn ? TEXT("GOAL_PASS") : TEXT("GOAL");
			}
			else
			{
				M.RouteKind = In.Beats.Num() > 0 ? TEXT("STOP") : TEXT("PASS");
			}

			FFacing Facing;
			Facing.ArrivalYawDeg = In.ArrivalYawDeg;

			// Doc 95 "As built (beats after a get-up)": on the LAST mark, the beats after a victim's takedown set to get up play once the
			// get-up ends (a bake fact). INDEX_NONE on every other mark / take: nothing below differs from before.
			const int32 AfterGetUpFrom = bLast ? FindAfterGetUpFrom(In) : INDEX_NONE;
			M.AfterGetUpFrom = AfterGetUpFrom;
			const int32 NumPlanned = AfterGetUpFrom == INDEX_NONE ? In.Beats.Num() : AfterGetUpFrom;

			// The schedule cursor: seconds after arrival at which the NEXT beat starts; unknown once a beat of unknown length passed.
			double Cursor = 0.0;
			bool bCursorKnown = true;
			// Doc 94 S4: the arrive-with slack, split over the slack-absorbing beats (ADR 69: in proportion to their authored durations;
			// none authored = evenly). Zero for every caller but the re-time: nothing below then differs from before.
			double SlackAuthoredSum = 0.0;
			int32 SlackBeats = 0;
			if (In.ElasticSlackSeconds > 0.0)
			{
				for (int32 K = 0; K < NumPlanned; ++K)
				{
					const FBeatInput& B = In.Beats[K];
					if (BeatAbsorbsSlack(B))
					{
						++SlackBeats;
						SlackAuthoredSum += B.DurationSeconds.IsSet() && *B.DurationSeconds > 0.0 ? *B.DurationSeconds : 0.0;
					}
				}
			}
			for (int32 K = 0; K < In.Beats.Num(); ++K)
			{
				const FBeatInput& B = In.Beats[K];
				if (K >= NumPlanned)
				{
					// After the get-up: where and which way the victim stands up are bake facts, so the facing is unknown and every offset
					// is unset; the beat is planned on a SCRATCH mark so it feeds the solver nothing (hold, net turn, time lost) - adding
					// one never moves the takedown before it (the attacker aims at that recording). untilShotEnd still holds the GOAL.
					if (K == NumPlanned)
					{
						Facing.bDeltaKnown = false;
						bCursorKnown = false;
					}
					FMarkPlan Scratch;
					FBeatPlan BP = PlanBeat(B, Options, Plan.bTakeHasMomentChip, Scratch, Facing, 0.0);
					BP.bAfterGetUp = true;
					BP.SolverSeconds = 0.0;
					M.bHeldUntilShotEnd |= Scratch.bHeldUntilShotEnd;
					const bool bFacesTarget = B.Kind == TEXT("turn") && !B.TurnDegrees.IsSet() && !B.Target.IsEmpty();
					const TCHAR* What = bFacesTarget ? TEXT("; faces the tied attacker's end spot - the angle is known only at bake (where the victim stands up)")
						: (B.Kind == TEXT("turn") ? TEXT("; turns from the facing it stood up with") : TEXT(""));
					BP.Reason = FString::Printf(TEXT("after the get-up (it starts when the get-up ends, known only at bake)%s%s"), What,
						BP.Reason.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; %s"), *BP.Reason));
					M.Beats.Add(MoveTemp(BP));
					continue;
				}
				double Slack = 0.0;
				if (SlackBeats > 0 && BeatAbsorbsSlack(B))
				{
					const double Own = B.DurationSeconds.IsSet() && *B.DurationSeconds > 0.0 ? *B.DurationSeconds : 0.0;
					Slack = SlackAuthoredSum > 0.0 ? In.ElasticSlackSeconds * Own / SlackAuthoredSum : In.ElasticSlackSeconds / SlackBeats;
				}
				FBeatPlan BP = PlanBeat(B, Options, Plan.bTakeHasMomentChip, M, Facing, Slack);
				if (B.bOnArrival)
				{
					ApplyArrivalTurn(In, K, bFirst, Options, BP, M);
				}
				if (bCursorKnown)
				{
					BP.OffsetSeconds = Cursor;
				}
				if (BP.DurationSeconds.IsSet() && bCursorKnown)
				{
					Cursor += *BP.DurationSeconds;
				}
				else
				{
					bCursorKnown = false;
				}
				M.HoldSeconds += BP.SolverSeconds;
				M.Beats.Add(MoveTemp(BP));
			}
			// Doc 95 "As built (no wait at contact)": an early attacker's slack stood after the beats, before it leaves (0 for every other
			// caller: nothing below differs).
			if (In.DepartureHoldSeconds > 0.0)
			{
				M.DepartureHoldSeconds = In.DepartureHoldSeconds;
				M.HoldSeconds += In.DepartureHoldSeconds;
			}

			// Interior STOP whose beats added no time and no net turn: keep it a STOP (see GStopEpsilonSeconds).
			M.SolverHoldSeconds = M.HoldSeconds;
			if (!bLast && !bFirst && In.Beats.Num() > 0 && M.HoldSeconds <= 0.0 && FMath::IsNearlyZero(M.NetTurnDeg))
			{
				M.SolverHoldSeconds = GStopEpsilonSeconds;
				M.bHoldEpsilon = true;
			}

			if (Facing.bDeltaKnown && In.ArrivalYawDeg.IsSet())
			{
				M.DepartureYawDeg = FMath::UnwindDegrees(*In.ArrivalYawDeg + Facing.DeltaDeg);
			}
			Plan.Marks.Add(MoveTemp(M));
		}
		return Plan;
	}

	// ---- the second pass (doc 82 section 4) ---------------------------------------------------------------------------------------

	TOptional<double> ArrivalYawAt(const TArray<FVector>& Points, int32 Index)
	{
		if (Index <= 0 || !Points.IsValidIndex(Index))
		{
			return TOptional<double>();
		}
		const FVector& Target = Points[Index];
		for (int32 Back = Index - 1; Back >= 0; --Back)
		{
			if (FVector::Dist2D(Target, Points[Back]) >= GUsableSegmentCm)
			{
				const FVector Delta = Target - Points[Back];
				// UE basis, Z-up: yaw 0 looks +X, + yaw turns right (toward +Y) - the same convention as ParseMarksJson's face_direction.
				return FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X));
			}
		}
		return TOptional<double>();
	}

	namespace
	{
		/** Two plans feed the solver different numbers - the only reason to solve again. Bitwise compare on purpose: an unchanged
		 *  value comes out of the same arithmetic on the same inputs. */
		bool SolverInputsDiffer(const FTakePlan& A, const FTakePlan& B)
		{
			if (A.Marks.Num() != B.Marks.Num())
			{
				return true;
			}
			for (int32 I = 0; I < A.Marks.Num(); ++I)
			{
				if (A.Marks[I].SolverHoldSeconds != B.Marks[I].SolverHoldSeconds || A.Marks[I].NetTurnDeg != B.Marks[I].NetTurnDeg)
				{
					return true;
				}
			}
			return false;
		}

		/** Per mark, the arrival yaw one solved path gives. START (index 0) and marks without a driven point stay unset. */
		TArray<TOptional<double>> HeadingsFrom(const FSolvedPath& Path, int32 NumMarks)
		{
			TArray<TOptional<double>> Out;
			Out.SetNum(NumMarks);
			for (int32 I = 1; I < NumMarks; ++I)
			{
				if (Path.MarkPointIndex.IsValidIndex(I) && Path.MarkPointIndex[I] != INDEX_NONE)
				{
					Out[I] = ArrivalYawAt(Path.Points, Path.MarkPointIndex[I]);
				}
			}
			return Out;
		}

		FString DescribeYaw(const TOptional<double>& Yaw)
		{
			return Yaw.IsSet() ? FString::Printf(TEXT("%.6f"), *Yaw) : FString(TEXT("unknown"));
		}
	}

	bool PlanAndSolve(TArray<FMarkInput> Marks, const FOptions& Options, FSolveFunction Solve, FTwoPassResult& Out)
	{
		Out = FTwoPassResult();
		const int32 NumMarks = Marks.Num();

		// Pass 1: no headings yet - a faceDirection turn is "unknown until baked" and the solver gets its lower bound.
		const FTakePlan First = PlanTake(Marks, Options);
		Out.Plan = First;
		Out.NumSolves = 1;
		FSolvedPath FirstPath;
		if (!Solve(First, FirstPath))
		{
			return false;
		}

		// Every mark after START arrives along the path's last usable segment into it; START keeps the caller's (the placed yaw).
		const TArray<TOptional<double>> Headings = HeadingsFrom(FirstPath, NumMarks);
		Out.ArrivalYawDeg.SetNum(NumMarks);
		for (int32 I = 0; I < NumMarks; ++I)
		{
			if (I > 0)
			{
				Marks[I].ArrivalYawDeg = Headings[I];
				// Doc 103: the leg's solved time, for a turn on arrival (read by nothing else; the polyline's leg times do not depend on
				// hold magnitudes, doc 82 R11, so pass 1's number stands for the second solve too).
				if (FirstPath.LegSeconds.IsValidIndex(I))
				{
					Marks[I].ArrivalLegSeconds = FirstPath.LegSeconds[I];
				}
			}
			Out.ArrivalYawDeg[I] = Marks[I].ArrivalYawDeg;
		}
		Out.Plan = PlanTake(Marks, Options);

		// The headings only add facings (relative turns) unless they resolved an angle the solver did not have: solve again only then.
		// (The polyline depends on each mark's STOP/PASS class, not on hold magnitudes - doc 82 R11 - so pass 2 keeps pass 1's path.)
		if (!SolverInputsDiffer(First, Out.Plan))
		{
			return true;
		}
		Out.NumSolves = 2;
		FSolvedPath SecondPath;
		if (!Solve(Out.Plan, SecondPath))
		{
			return false;
		}
		const TArray<TOptional<double>> Again = HeadingsFrom(SecondPath, NumMarks);
		for (int32 I = 1; I < NumMarks; ++I)
		{
			const bool bSameSet = Headings[I].IsSet() == Again[I].IsSet();
			const bool bMoved = !bSameSet || (Headings[I].IsSet() && FMath::Abs(FMath::FindDeltaAngleDegrees(*Headings[I], *Again[I])) > 1e-6);
			if (bMoved)
			{
				Out.bHeadingsStable = false;
				Out.Notes.Add(FString::Printf(TEXT("mark %s: the arrival heading moved between the two solves (%s -> %s deg); its turn times use the first solve's heading"),
					*Out.Plan.Marks[I].Name, *DescribeYaw(Headings[I]), *DescribeYaw(Again[I])));
			}
		}
		return true;
	}

	// ---- beat playback (doc 82 section 2) -----------------------------------------------------------------------------------------

	double HoldBeforeTurnSeconds(double BudgetSeconds, double TurnSeconds)
	{
		const double Remainder = BudgetSeconds - TurnSeconds;
		return Remainder < GHoldSnapSeconds ? 0.0 : Remainder;
	}

	bool BuildPlaySteps(const FMarkPlan& Mark, double TurnRateDegS, TArray<FPlayStep>& OutSteps, FString& OutRefusal)
	{
		OutSteps.Reset();
		OutRefusal.Reset();
		const bool bGoal = Mark.RouteKind.StartsWith(TEXT("GOAL"));
		const int32 NumBeats = Mark.Beats.Num();

		auto Refuse = [&Mark, &OutSteps, &OutRefusal](int32 BeatIndex, const FString& Why)
		{
			const FBeatPlan& B = Mark.Beats[BeatIndex];
			OutRefusal = FString::Printf(TEXT("mark %s beat %s (%s): %s"), *Mark.Name, *B.Name, *B.Kind, *Why);
			OutSteps.Reset();
			return false;
		};

		for (int32 I = 0; I < NumBeats; ++I)
		{
			const FBeatPlan& B = Mark.Beats[I];

			// Doc 95 "As built (beats after a get-up)": the beats after the victim's get-up are not played from this queue - the bake builds
			// them from the stood-up yaw once the get-up has ended (BuildAfterGetUpSteps). Only their kind is judged here.
			if (Mark.AfterGetUpFrom != INDEX_NONE && I >= Mark.AfterGetUpFrom)
			{
				if (!IsAfterGetUpKind(B.Kind))
				{
					return Refuse(I, TEXT("after a get-up only turn / idle / look around can follow the takedown on its mark (PAIR_NOT_LAST)"));
				}
				continue;
			}

			// Doc 84: a look-around plays its clip as an in-place overlay while the character stands on the mark. Checked BEFORE the
			// generic timing rule: without a clip an authored duration still makes it "timed", and holding still for it would be a fake.
			// Doc 108 s3.1 (stream C): a `perform` is the same overlay (one resolver, the same in-place rule); looped, its montage repeats the
			// clip to the beat's duration (FPlayStep::LoopCount), so the montage that plays lasts the whole beat.
			if (B.Kind == TEXT("lookAround") || B.Kind == TEXT("perform"))
			{
				if (B.ClipPath.IsEmpty() || !B.ClipSeconds.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("no animation clip was resolved for this look-around (%s), so there is no montage to play. Refused rather than standing still for its length or skipping it"),
						B.ClipWhyNot.IsEmpty() ? TEXT("no reason given") : *B.ClipWhyNot));
				}
				if (B.bLoop)
				{
					if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet() || *B.DurationSeconds <= 0.0 || *B.ClipSeconds <= 0.0)
					{
						return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
					}
				}
				else if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet() || *B.DurationSeconds + 1e-9 < *B.ClipSeconds)
				{
					return Refuse(I, FString::Printf(TEXT("internal: the %s's plan (%s, %.3f s) does not cover its clip (%.3f s)"),
						*B.Kind, LexToString(B.Timing), B.DurationSeconds.Get(-1.0), *B.ClipSeconds));
				}
				FPlayStep S;
				S.Kind = EPlayStep::Montage;
				S.BeatIndex = I;
				S.BeatName = B.Name;
				S.BeatKind = B.Kind;
				S.BudgetSeconds = *B.DurationSeconds;
				S.ClipPath = B.ClipPath;
				// A looped perform's montage IS the beat (the clip repeated to its duration); every other overlay plays the clip once.
				S.ClipSeconds = B.bLoop ? *B.DurationSeconds : *B.ClipSeconds;
				S.LoopCount = B.bLoop ? *B.DurationSeconds / *B.ClipSeconds : 1.0;
				OutSteps.Add(MoveTemp(S));
				continue;
			}
			// Doc 95: a paired beat. Victim: [PairedMontage]. Attacker: [Turn onto the victim (when >= GTurnSkipDeg), PinnedHold, PairedMontage].
			// Checked before the generic timing rule for the same reason as the look-around: without a clip there is nothing to play.
			if (B.Kind == TEXT("paired"))
			{
				const bool bAttacker = B.PairRole == TEXT("attacker");
				if (B.PairRole != TEXT("victim") && !bAttacker)
				{
					return Refuse(I, FString::Printf(TEXT("a paired beat needs pairRole victim or attacker, got '%s'"), *B.PairRole));
				}
				if (B.ClipPath.IsEmpty() || !B.ClipSeconds.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("no takedown clip was resolved (%s), so there is nothing to play. Refused rather than standing still for its length or skipping it"),
						B.ClipWhyNot.IsEmpty() ? TEXT("no reason given") : *B.ClipWhyNot));
				}
				if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
				}
				auto MakeStep = [&B, I](EPlayStep Kind)
				{
					FPlayStep S;
					S.Kind = Kind;
					S.BeatIndex = I;
					S.BeatName = B.Name;
					S.BeatKind = B.Kind;
					S.PairRole = B.PairRole;
					S.PairClipId = B.PairClipId;
					return S;
				};
				if (bAttacker)
				{
					if (!FMath::IsNearlyZero(B.PairTurnDeg))
					{
						if (!B.FacingYawAfterDeg.IsSet())
						{
							return Refuse(I, TEXT("the facing the attacker's turn starts from is unknown, so the turn onto the victim cannot be aimed"));
						}
						const double Deg = B.PairTurnDeg;
						const int32 Chunks = FMath::Max(1, FMath::CeilToInt32(FMath::Abs(Deg) / GMaxTurnStepDeg));
						const double ChunkDeg = Deg / Chunks;
						const double StartYawDeg = *B.FacingYawAfterDeg - Deg;
						for (int32 C = 0; C < Chunks; ++C)
						{
							FPlayStep S = MakeStep(EPlayStep::Turn);
							S.TurnDeg = ChunkDeg;
							S.TargetYawDeg = C == Chunks - 1 ? *B.FacingYawAfterDeg : FMath::UnwindDegrees(StartYawDeg + ChunkDeg * (C + 1));
							S.PlannedTurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(ChunkDeg) / TurnRateDegS : 0.0;
							S.BudgetSeconds = S.PlannedTurnSeconds; // no slack: the wait is the PinnedHold's
							OutSteps.Add(MoveTemp(S));
						}
					}
					OutSteps.Add(MakeStep(EPlayStep::PinnedHold));
				}
				FPlayStep Clip = MakeStep(EPlayStep::PairedMontage);
				Clip.ClipPath = B.ClipPath;
				Clip.ClipSeconds = *B.ClipSeconds;
				Clip.BudgetSeconds = *B.ClipSeconds;
				OutSteps.Add(MoveTemp(Clip));
				continue;
			}
			// Fall v1 (stays down): ONE Fall step - the bake starts the ragdoll on it (no clip). Only as the GOAL's last beat (theatre_py
			// _route_posture FALL_LAST; a take that breaks it is INVALID there and refused here too). Checked BEFORE the generic open-ended rule,
			// which allows only an idle.
			if (B.Kind == TEXT("fall"))
			{
				// 2026-11-11: a lone START is its take's last mark too (one-mark standing takes, IsStandingTakeBeats).
				if (!(bGoal || Mark.bOnlyMark) || I != NumBeats - 1)
				{
					return Refuse(I, TEXT("a fall must be the last beat of the last mark - the character stays down, nothing can play after it (FALL_LAST)"));
				}
				// "Already down" (2026-11-11): the ragdoll starts before the shot, so nothing may come before the fall on its mark and the
				// mark must be the take's lone START (theatre_py _route_take.already_down_problem, the same code).
				if (B.bAlreadyDown && (!Mark.bOnlyMark || NumBeats != 1))
				{
					return Refuse(I, FString::Printf(TEXT("already down only works when the fall is the first and only thing on the START mark of a one-mark take (%s)"),
						GCodeFallAlreadyDownNotStart));
				}
				if (B.Timing != EBeatTiming::OpenEnded)
				{
					return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
				}
				FPlayStep S;
				S.Kind = EPlayStep::Fall;
				S.BeatIndex = I;
				S.BeatName = B.Name;
				S.BeatKind = B.Kind;
				S.BudgetSeconds = 0.0;
				S.bAlreadyDown = B.bAlreadyDown;
				OutSteps.Add(MoveTemp(S));
				continue;
			}
			// 2026-11-11 (choreoGRAPH sitOn, S3): sit, seated to the end - ONLY as the GOAL's last beat ([Turn onto the clip's start facing,
			// SeatMontage]). Anywhere else it needs stand-up (S4/S5, not built) and is refused in plain words. Checked BEFORE the timing for the
			// same reason as the look-around: without a resolved clip there is nothing to play.
			if (B.Kind == TEXT("sitOn"))
			{
				if (!bGoal || I != NumBeats - 1)
				{
					return Refuse(I, TheatreRouteSit::NotLastOnGoalSentence()); // the ONE sentence (theatre_py _route_sit mirrors it verbatim)
				}
				if (!B.bSit || B.ClipPath.IsEmpty() || !B.ClipSeconds.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("the seat and its bench clip were not resolved (%s), so there is nothing to play. Refused rather than standing still for its length or skipping it"),
						B.Reason.IsEmpty() ? TEXT("no reason given") : *B.Reason));
				}
				if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet() || !B.SitStartYawDeg.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
				}
				if (!FMath::IsNearlyZero(B.SitTurnDeg))
				{
					const double Deg = B.SitTurnDeg;
					const int32 Chunks = FMath::Max(1, FMath::CeilToInt32(FMath::Abs(Deg) / GMaxTurnStepDeg));
					const double ChunkDeg = Deg / Chunks;
					const double StartYawDeg = *B.SitStartYawDeg - Deg;
					for (int32 C = 0; C < Chunks; ++C)
					{
						FPlayStep S;
						S.Kind = EPlayStep::Turn;
						S.BeatIndex = I;
						S.BeatName = B.Name;
						S.BeatKind = B.Kind;
						S.TurnDeg = ChunkDeg;
						S.TargetYawDeg = C == Chunks - 1 ? FMath::UnwindDegrees(*B.SitStartYawDeg) : FMath::UnwindDegrees(StartYawDeg + ChunkDeg * (C + 1));
						S.PlannedTurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(ChunkDeg) / TurnRateDegS : 0.0;
						S.BudgetSeconds = S.PlannedTurnSeconds; // no slack: the clip follows at once
						OutSteps.Add(MoveTemp(S));
					}
				}
				FPlayStep Seat;
				Seat.Kind = EPlayStep::SeatMontage;
				Seat.BeatIndex = I;
				Seat.BeatName = B.Name;
				Seat.BeatKind = B.Kind;
				Seat.ClipPath = B.ClipPath;
				Seat.ClipSeconds = *B.ClipSeconds;
				Seat.ClipStartPos = B.SitClipStartPos;
				Seat.BudgetSeconds = *B.ClipSeconds;
				OutSteps.Add(MoveTemp(Seat));
				continue;
			}
			// standUp: its clip carries the character off a seat and the route on from where it stood (doc 84 step 9, S4/S5) - not built.
			// Checked BEFORE the timing for the same reason as above.
			if (IsAnimationDriven(B.Kind))
			{
				return Refuse(I, TEXT("standing up plays a clip that carries the character off the seat and the route on from where it stood, and that is not built yet (doc 84 step 9). Refused rather than standing still for its length or skipping it"));
			}
			if (B.Timing == EBeatTiming::OpenEnded)
			{
				if (B.Kind != TEXT("idle") || !bGoal || I != NumBeats - 1)
				{
					return Refuse(I, TEXT("untilShotEnd is playable only as the GOAL mark's final idle beat"));
				}
				continue; // the character stands through the rest of the sim range (C69-1): nothing to drive
			}
			if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet())
			{
				return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
			}
			const double Budget = *B.DurationSeconds;

			if (B.Kind == TEXT("idle"))
			{
				if (Budget > 0.0) // an elastic idle in a moment-free take is exactly 0 s: nothing to play
				{
					FPlayStep S;
					S.Kind = EPlayStep::Hold;
					S.BeatIndex = I;
					S.BeatName = B.Name;
					S.BeatKind = B.Kind;
					S.BudgetSeconds = Budget;
					OutSteps.Add(MoveTemp(S));
				}
				continue;
			}

			if (B.Kind == TEXT("turn"))
			{
				if (!B.FacingYawAfterDeg.IsSet())
				{
					return Refuse(I, TEXT("the facing this turn starts from is unknown (the mark's arrival heading was not given to the plan), so the turn cannot be aimed"));
				}
				// Doc 103 (turn on arrival): the lead share was turned while arriving - only the rest plays here, from where it left the
				// body, onto the same facing (ArrivalLeadTurnDeg is 0 on every other beat, so Deg is the beat's turn as before).
				const double Deg = B.TurnDeg - B.ArrivalLeadTurnDeg;
				const double TurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(Deg) / TurnRateDegS : 0.0;
				// ADR 69: the beat lasts max(duration, turn time); D16(5): the slack is stood BEFORE the turn.
				const double Slack = FMath::Max(0.0, Budget - TurnSeconds);
				// Split so every chunk turns the authored way under the driver's shortest-way rule (doc 82 section 2.2).
				const int32 Chunks = FMath::Max(1, FMath::CeilToInt32(FMath::Abs(Deg) / GMaxTurnStepDeg));
				const double ChunkDeg = Deg / Chunks;
				const double StartYawDeg = *B.FacingYawAfterDeg - Deg;
				for (int32 C = 0; C < Chunks; ++C)
				{
					FPlayStep S;
					S.Kind = EPlayStep::Turn;
					S.BeatIndex = I;
					S.BeatName = B.Name;
					S.BeatKind = B.Kind;
					S.TurnDeg = ChunkDeg;
					// The last chunk lands on the plan's own facing (no re-accumulated rounding).
					S.TargetYawDeg = C == Chunks - 1 ? *B.FacingYawAfterDeg : FMath::UnwindDegrees(StartYawDeg + ChunkDeg * (C + 1));
					S.PlannedTurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(ChunkDeg) / TurnRateDegS : 0.0;
					S.BudgetSeconds = S.PlannedTurnSeconds + (C == 0 ? Slack : 0.0);
					OutSteps.Add(MoveTemp(S));
				}
				continue;
			}

			return Refuse(I, FString::Printf(TEXT("beat kind '%s' has no playback in the character simulation"), *B.Kind));
		}
		// Doc 95 "As built (no wait at contact)": the attacker's departure delay - stood after every beat, the last thing before it leaves.
		if (Mark.DepartureHoldSeconds >= GHoldSnapSeconds)
		{
			FPlayStep S;
			S.Kind = EPlayStep::Hold;
			S.BeatIndex = INDEX_NONE;
			S.BeatName = GDepartureHoldKind;
			S.BeatKind = GDepartureHoldKind;
			S.BudgetSeconds = Mark.DepartureHoldSeconds;
			OutSteps.Add(MoveTemp(S));
		}
		return true;
	}

	// ---- doc 95 "As built (beats after a get-up)" ------------------------------------------------------------------------------------

	bool IsAfterGetUpKind(const FString& Kind)
	{
		return Kind == TEXT("turn") || Kind == TEXT("idle") || Kind == TEXT("lookAround");
	}

	int32 FindAfterGetUpFrom(const FMarkInput& Mark)
	{
		for (int32 I = Mark.Beats.Num() - 2; I >= 0; --I)
		{
			const FBeatInput& B = Mark.Beats[I];
			if (B.Kind == TEXT("paired"))
			{
				// The LAST paired beat decides (a takedown after it would itself be the problem, PAIR_NOT_LAST).
				return B.PairRole == TEXT("victim") && TheatreFightPairs::IsGetsUp(B.PairAfter) ? I + 1 : INDEX_NONE;
			}
		}
		return INDEX_NONE;
	}

	bool IsStandingPairBeatKinds(const TArray<FString>& Kinds)
	{
		const int32 LastPaired = Kinds.FindLast(TEXT("paired"));
		if (LastPaired == INDEX_NONE)
		{
			return false;
		}
		for (int32 I = LastPaired + 1; I < Kinds.Num(); ++I)
		{
			if (!IsAfterGetUpKind(Kinds[I]))
			{
				return false;
			}
		}
		return true;
	}

	// ---- 2026-11-11: one-mark standing takes, "already down" ---------------------------------------------------------------------------

	bool IsStandingBeatKind(const FString& Kind)
	{
		return Kind == TEXT("idle") || Kind == TEXT("turn") || Kind == TEXT("lookAround") || Kind == TEXT("perform") || Kind == TEXT("fall");
	}

	bool IsStandingTakeBeats(const TArray<FStandingBeat>& Beats)
	{
		TArray<FString> Kinds;
		for (const FStandingBeat& B : Beats)
		{
			Kinds.Add(B.Kind);
		}
		// (c) the standing takedown victim - its own rule, unchanged (a turn after its get-up may face the tied attacker: a target there is fine).
		if (IsStandingPairBeatKinds(Kinds))
		{
			return true;
		}
		// (a) no beats: the character stands on START for the shot; (b) every beat in place. A turn toward a target needs a world to aim
		// (not bakeable anywhere, _route_bakeable), so it keeps the refusal here too.
		for (const FStandingBeat& B : Beats)
		{
			if (!IsStandingBeatKind(B.Kind) || (B.Kind == TEXT("turn") && B.bHasTarget))
			{
				return false;
			}
		}
		return true;
	}

	bool IsStandingTakeJson(const TArray<TSharedPtr<FJsonValue>>& Marks)
	{
		if (Marks.Num() != 1 || !Marks[0].IsValid() || Marks[0]->Type != EJson::Object)
		{
			return false;
		}
		TArray<FStandingBeat> Beats;
		const TArray<TSharedPtr<FJsonValue>>* BeatValues = nullptr;
		if (Marks[0]->AsObject()->TryGetArrayField(TEXT("beats"), BeatValues) && BeatValues)
		{
			for (const TSharedPtr<FJsonValue>& V : *BeatValues)
			{
				FStandingBeat B;
				if (V.IsValid() && V->Type == EJson::Object)
				{
					const TSharedPtr<FJsonObject> O = V->AsObject();
					O->TryGetStringField(TEXT("kind"), B.Kind);
					FString Target;
					B.bHasTarget = O->TryGetStringField(TEXT("target"), Target) && !Target.IsEmpty();
				}
				Beats.Add(MoveTemp(B)); // a non-object beat has no kind: not a standing kind, so the take keeps the refusal
			}
		}
		return IsStandingTakeBeats(Beats);
	}

	int32 AlreadyDownStartStep(double StepSeconds, int32 StoredPreRollSteps, bool& bOutClamped)
	{
		bOutClamped = false;
		if (!(StepSeconds > 0.0) || StoredPreRollSteps <= 0)
		{
			return 0;
		}
		const int32 Wanted = -FMath::RoundToInt32(GAlreadyDownLeadSeconds / StepSeconds);
		if (Wanted < -StoredPreRollSteps)
		{
			bOutClamped = true;
			return -StoredPreRollSteps;
		}
		return Wanted;
	}

	bool BuildAfterGetUpSteps(const FMarkInput& Mark, int32 From, double StoodYawDeg, const FOptions& Options, TArray<FPlayStep>& OutSteps,
		FString& OutRefusal)
	{
		OutSteps.Reset();
		OutRefusal.Reset();
		if (From < 0 || From > Mark.Beats.Num())
		{
			OutRefusal = FString::Printf(TEXT("mark %s: internal - the beats after the get-up start at %d of %d."), *Mark.Name, From, Mark.Beats.Num());
			return false;
		}
		// The tail as its own mark, ARRIVED at the stood-up yaw: one planner, one playback (BuildPlaySteps), so a turn after a get-up is
		// timed and split exactly like any other turn. A one-mark plan reads START; it is played as the GOAL it is (untilShotEnd's rule).
		FMarkInput Tail;
		Tail.Name = Mark.Name;
		Tail.ArrivalYawDeg = StoodYawDeg;
		for (int32 I = From; I < Mark.Beats.Num(); ++I)
		{
			if (!IsAfterGetUpKind(Mark.Beats[I].Kind))
			{
				OutRefusal = FString::Printf(TEXT("mark %s beat %s (%s): after a get-up only turn / idle / look around can follow the takedown on its mark (PAIR_NOT_LAST)"),
					*Mark.Name, *Mark.Beats[I].Name, *Mark.Beats[I].Kind);
				return false;
			}
			Tail.Beats.Add(Mark.Beats[I]);
		}
		FTakePlan TailPlan = PlanTake({ Tail }, Options);
		FMarkPlan& TailMark = TailPlan.Marks[0];
		TailMark.RouteKind = TEXT("GOAL");
		if (!BuildPlaySteps(TailMark, Options.TurnRateDegS, OutSteps, OutRefusal))
		{
			return false;
		}
		for (FPlayStep& S : OutSteps)
		{
			if (S.BeatIndex != INDEX_NONE)
			{
				S.BeatIndex += From;
			}
		}
		return true;
	}

	// ---- JSON edge ---------------------------------------------------------------------------------------------------------------

	namespace
	{
		bool HasValue(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			return V.IsValid() && !V->IsNull();
		}

		bool ReadNumber(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, double& Out)
		{
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			return V.IsValid() && !V->IsNull() && V->TryGetNumber(Out);
		}

		FString ReadString(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			FString S;
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(S);
			}
			return S;
		}

		bool ReadBool(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			bool b = false;
			O->TryGetBoolField(Field, b);
			return b;
		}

		TSharedRef<FJsonValue> OptionalNumber(const TOptional<double>& V)
		{
			if (V.IsSet())
			{
				return MakeShared<FJsonValueNumber>(*V);
			}
			return MakeShared<FJsonValueNull>();
		}
	}

	bool ParseMarksJson(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkInput>& OutMarks, FString& OutError)
	{
		OutMarks.Reset();
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			if (!M.IsValid())
			{
				OutError = FString::Printf(TEXT("mark %d is not an object."), I);
				return false;
			}
			FMarkInput Mark;
			Mark.Name = ReadString(M, TEXT("name"));
			if (Mark.Name.IsEmpty())
			{
				Mark.Name = FString::Printf(TEXT("p%d"), I);
			}
			Mark.bWalkOn = ReadString(M, TEXT("end_behavior")).Equals(TEXT("walkOn"), ESearchCase::IgnoreCase);

			const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
			if (M->TryGetArrayField(TEXT("beats"), Beats) && Beats)
			{
				for (const TSharedPtr<FJsonValue>& Value : *Beats)
				{
					const TSharedPtr<FJsonObject> B = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!B.IsValid())
					{
						continue; // a non-object beat entry is skipped, as the preview always did
					}
					FBeatInput Beat;
					Beat.Name = ReadString(B, TEXT("name"));
					Beat.Kind = ReadString(B, TEXT("kind"));
					double D = 0.0;
					if (ReadNumber(B, TEXT("duration_seconds"), D))
					{
						Beat.DurationSeconds = D;
					}
					Beat.bElastic = ReadBool(B, TEXT("elastic"));
					Beat.bUntilShotEnd = ReadBool(B, TEXT("until_shot_end"));
					Beat.bOnArrival = ReadBool(B, TEXT("on_arrival")); // doc 103: absent on every beat without it
					// Doc 108 s3.1: a perform's loop (stream D: every beat view carries `loop`, true only when authored). Read on perform only,
					// so no other kind's plan can change because of it.
					Beat.bLoop = Beat.Kind == TEXT("perform") && ReadBool(B, TEXT("loop"));
					// 2026-11-11: a fall's already_down (every beat view carries it, true only when authored). Read on a fall only.
					Beat.bAlreadyDown = Beat.Kind == TEXT("fall") && ReadBool(B, TEXT("already_down"));
					if (ReadNumber(B, TEXT("turn_degrees"), D))
					{
						Beat.TurnDegrees = D;
					}
					const bool bHasDirection = HasValue(B, TEXT("face_direction"));
					Beat.bAbsoluteTurn = !Beat.TurnDegrees.IsSet() && (bHasDirection || HasValue(B, TEXT("target")));
					const TArray<TSharedPtr<FJsonValue>>* Dir = nullptr;
					if (bHasDirection && B->TryGetArrayField(TEXT("face_direction"), Dir) && Dir && Dir->Num() == 3)
					{
						const double X = (*Dir)[0]->AsNumber();
						const double Y = (*Dir)[1]->AsNumber();
						if (FMath::Square(X) + FMath::Square(Y) > UE_DOUBLE_SMALL_NUMBER)
						{
							// UE basis, Z-up: yaw 0 looks +X, + yaw turns right (toward +Y). The horizontal part only.
							Beat.FaceYawDeg = FMath::RadiansToDegrees(FMath::Atan2(Y, X));
						}
					}
					Beat.Provider = ReadString(B, TEXT("provider"));
					Beat.Variant = ReadString(B, TEXT("variant"));
					Beat.Target = ReadString(B, TEXT("target"));
					// Doc 95: the preview payload's `pair` (theatre_py _route_solve_preview._payload_pair): role, the VICTIM's intent on both
					// roles (kind / direction / entry / variant) and, on an attacker, the victim's derived attacker pose (its yaw is the turn).
					const TSharedPtr<FJsonValue> PairValue = B->TryGetField(TEXT("pair"));
					if (PairValue.IsValid() && PairValue->Type == EJson::Object)
					{
						const TSharedPtr<FJsonObject> P = PairValue->AsObject();
						Beat.PairRole = ReadString(P, TEXT("role"));
						// Doc 95 C4a: get_route_take's beat `pair` (what the Route BAKE parses) nests the intent under "takedown" (the
						// victim's own; on an attacker, its victim's); the preview payload carries it flat. One rule, the theatre_py
						// _payload_pair_intent rule: "takedown" when it is an object, else the pair object itself.
						const TSharedPtr<FJsonValue> TakedownValue = P->TryGetField(TEXT("takedown"));
						const TSharedPtr<FJsonObject> Intent = TakedownValue.IsValid() && TakedownValue->Type == EJson::Object ? TakedownValue->AsObject() : P;
						Beat.PairKind = ReadString(Intent, TEXT("kind"));
						Beat.PairDirection = ReadString(Intent, TEXT("direction"));
						Beat.PairEntry = ReadString(Intent, TEXT("entry"));
						Beat.PairVariant = ReadString(Intent, TEXT("variant"));
						Beat.PairAfter = ReadString(Intent, TEXT("after")); // doc 95 get-up: resolved "takedown.after" or the raw row's stored value
						// Doc 95 "As built (beats after a get-up)": the attackers tied to a victim (get_route_take's pair.followed_by).
						const TArray<TSharedPtr<FJsonValue>>* Followers = nullptr;
						if (Beat.PairRole == TEXT("victim") && P->TryGetArrayField(TEXT("followed_by"), Followers) && Followers)
						{
							for (const TSharedPtr<FJsonValue>& F : *Followers)
							{
								const TSharedPtr<FJsonObject> FO = F.IsValid() && F->Type == EJson::Object ? F->AsObject() : nullptr;
								const FString Prim = FO.IsValid() ? ReadString(FO, TEXT("prim_path")) : FString();
								if (!Prim.IsEmpty())
								{
									Beat.PairFollowerPrims.AddUnique(Prim);
								}
							}
						}
						const TSharedPtr<FJsonValue> Derived = P->TryGetField(TEXT("leader_derived_attacker"));
						double Yaw = 0.0;
						if (Beat.PairRole == TEXT("attacker") && Derived.IsValid() && Derived->Type == EJson::Object && ReadNumber(Derived->AsObject(), TEXT("yaw_deg"), Yaw))
						{
							Beat.PairTargetYawDeg = Yaw;
						}
					}
					Mark.Beats.Add(MoveTemp(Beat));
				}
			}
			OutMarks.Add(MoveTemp(Mark));
		}
		return true;
	}

	bool FLooseValues::HasDelay() const
	{
		return DelaySeconds.ContainsByPredicate([](double D) { return D > 0.0; });
	}

	void ParseLooseJson(const TSharedPtr<FJsonObject>& Take, const TArray<TSharedPtr<FJsonValue>>& Marks, FLooseValues& Out)
	{
		Out = FLooseValues();
		// Range edges with a hair of tolerance: theatre_py rounds delays to 0.01 s and pace to 0.1 %, so a stored edge value is exact.
		constexpr double EdgeTol = 1e-9;

		const TSharedPtr<FJsonValue> LooseValue = Take.IsValid() ? Take->TryGetField(TEXT("loose")) : nullptr;
		if (LooseValue.IsValid() && LooseValue->Type == EJson::Object)
		{
			Out.bCarried = true;
			double Pace = 0.0;
			if (ReadNumber(LooseValue->AsObject(), TEXT("pace_percent"), Pace))
			{
				if (FMath::IsFinite(Pace) && Pace != 0.0 && FMath::Abs(Pace) <= GLoosePaceMaxPercent + EdgeTol)
				{
					Out.PacePercent = Pace;
				}
				else
				{
					Out.Invalid.Add(FString::Printf(TEXT("%s: the take's pace %g %% is outside -%.0f..%.0f %% (and never 0) - set it again or clear it"),
						GCodeLooseValueRange, Pace, GLoosePaceMaxPercent, GLoosePaceMaxPercent));
				}
			}
		}

		const int32 Last = Marks.Num() - 1;
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			double Delay = 0.0;
			if (!M.IsValid() || !ReadNumber(M, TEXT("depart_delay_seconds"), Delay))
			{
				continue;
			}
			Out.bCarried = true;
			FString Name = ReadString(M, TEXT("name"));
			if (Name.IsEmpty())
			{
				Name = FString::Printf(TEXT("p%d"), I); // ParseMarksJson's fallback name
			}
			// The mark's kind BEFORE the delay (ADR 69, derived, never stored): the view's own, else the same derivation here.
			FString Kind = ReadString(M, TEXT("kind"));
			if (Kind.IsEmpty())
			{
				const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
				const bool bHasBeats = M->TryGetArrayField(TEXT("beats"), Beats) && Beats && Beats->Num() > 0;
				Kind = I == 0 ? TEXT("START") : I == Last ? TEXT("GOAL") : (bHasBeats ? TEXT("STOP") : TEXT("PASS"));
			}
			if (Kind != TEXT("START") && Kind != TEXT("STOP"))
			{
				Out.Warnings.Add(FString::Printf(TEXT("%s: %s is a %s now, so its departure delay (%.2f s) is ignored - a delay acts on START and on a stop"),
					GCodeLooseDelayIgnored, *Name, *Kind, Delay));
				continue;
			}
			if (Kind == TEXT("START") && Marks.Num() == 1)
			{
				// A lone START (the take's only mark, a standing take) has no departure: the fall / paired / takedown code relies on its beat
				// being LAST in the queue, which a trailing departure hold would break. Ignored (never applied, so never in the cap either).
				Out.Warnings.Add(FString::Printf(TEXT("%s: %s is the take's only mark (a standing take), so its departure delay (%.2f s) is ignored - nothing leaves"),
					GCodeLooseDelayIgnored, *Name, Delay));
				continue;
			}
			if (!FMath::IsFinite(Delay) || !(Delay > 0.0) || Delay > GLooseDelayMaxSeconds + EdgeTol)
			{
				Out.Invalid.Add(FString::Printf(TEXT("%s: %s's departure delay %g s is outside 0..%.0f s - set it again or clear it"),
					GCodeLooseValueRange, *Name, Delay, GLooseDelayMaxSeconds));
				continue;
			}
			double StartSeconds = 0.0;
			if (Kind == TEXT("START") && ReadNumber(M, TEXT("start_seconds"), StartSeconds) && StartSeconds < 0.0)
			{
				Out.Invalid.Add(FString::Printf(TEXT("%s: START %s leaves %.2f s before the shot and also has a departure delay - clear one of them"),
					GCodeLooseDelayWithPreshot, *Name, -StartSeconds));
				continue;
			}
			if (Out.DelaySeconds.Num() == 0)
			{
				Out.DelaySeconds.Init(0.0, Marks.Num());
			}
			Out.DelaySeconds[I] = Delay;
		}
	}

	bool TakeCarriesLoose(const TSharedPtr<FJsonObject>& Take)
	{
		if (!Take.IsValid())
		{
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
		static const TArray<TSharedPtr<FJsonValue>> NoMarks;
		FLooseValues Loose;
		ParseLooseJson(Take, Take->TryGetArrayField(TEXT("marks"), Marks) && Marks ? *Marks : NoMarks, Loose);
		return Loose.bCarried;
	}

	void ApplyLooseDelays(const FLooseValues& Loose, TArray<FMarkInput>& InOutMarks)
	{
		for (int32 I = 0; I < Loose.DelaySeconds.Num() && I < InOutMarks.Num(); ++I)
		{
			if (Loose.DelaySeconds[I] > 0.0)
			{
				InOutMarks[I].DepartureHoldSeconds += Loose.DelaySeconds[I];
				InOutMarks[I].LooseDepartureSeconds = Loose.DelaySeconds[I];
			}
		}
	}

	TSharedRef<FJsonObject> BeatPlanToJson(const FBeatPlan& Beat)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("name"), Beat.Name);
		O->SetStringField(TEXT("kind"), Beat.Kind);
		O->SetStringField(TEXT("status"), Beat.Status);
		O->SetStringField(TEXT("timing"), LexToString(Beat.Timing));
		O->SetField(TEXT("offset_seconds"), OptionalNumber(Beat.OffsetSeconds));
		O->SetField(TEXT("duration_seconds"), OptionalNumber(Beat.DurationSeconds));
		O->SetNumberField(TEXT("seconds"), Beat.SolverSeconds);
		O->SetField(TEXT("facing_delta_after_deg"), OptionalNumber(Beat.FacingDeltaAfterDeg));
		O->SetField(TEXT("facing_yaw_after_deg"), OptionalNumber(Beat.FacingYawAfterDeg));
		O->SetField(TEXT("clip"), Beat.ClipPath.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Beat.ClipPath)));
		O->SetField(TEXT("clip_seconds"), OptionalNumber(Beat.ClipSeconds));
		O->SetStringField(TEXT("reason"), Beat.Reason);
		if (Beat.bAfterGetUp)
		{
			O->SetBoolField(TEXT("after_get_up"), true); // additive, only on such a beat (every other beat's JSON is unchanged)
		}
		if (Beat.bLoop)
		{
			O->SetBoolField(TEXT("loop"), true); // doc 108 s3.1: additive, only on a looped perform
		}
		if (Beat.bAlreadyDown)
		{
			O->SetBoolField(TEXT("already_down"), true); // 2026-11-11: additive, only on a fall set to already down
		}
		if (Beat.bOnArrival)
		{
			// Doc 103 (additive, only on a turn-on-arrival beat): how much of the turn happens while arriving.
			O->SetBoolField(TEXT("on_arrival"), true);
			O->SetNumberField(TEXT("arrival_lead_seconds"), Beat.ArrivalLeadSeconds);
			O->SetNumberField(TEXT("arrival_lead_turn_deg"), Beat.ArrivalLeadTurnDeg);
		}
		return O;
	}
}
