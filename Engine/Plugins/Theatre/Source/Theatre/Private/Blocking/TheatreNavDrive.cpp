// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavDrive.h"

#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavTypes.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Engine/SkeletalMesh.h"
#include "TheatreStageSettings.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Components/BoxComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavDrive, Log, All);

namespace TheatreNavDrive
{
	namespace Private
	{
		// -----------------------------------------------------------------------------------------
		// The stash. One slot, overwritten by each successful probe.
		//
		// Deliberately NOT a re-solve inside NavDrive. If NavDrive solved its own path it could
		// diverge from the probe on any of a dozen CVars, and a movement failure would then be
		// ambiguous between "the path is different" and "the driving is broken" — which is exactly
		// the question this spike exists to answer unambiguously.
		// -----------------------------------------------------------------------------------------
		struct FStashedPath
		{
			TArray<FVector> WaypointsUE;
			FVector StartMark = FVector::ZeroVector;
			FVector GoalMark = FVector::ZeroVector;
			FDateTime SolvedAtUtc = FDateTime::MinValue();
			bool bSet = false;
		};

		static FStashedPath GStash;

		/** State for the in-flight drive. At most one at a time — a second is refused, not queued. */
		struct FActiveDrive
		{
			TWeakObjectPtr<ATheatreCharacterProxy> Actor;
			TWeakObjectPtr<UTheatrePathFollowingComponent> PathFollow;
			FNavPathSharedPtr Path;
			FDelegateHandle FinishedHandle;
			FTSTicker::FDelegateHandle TickerHandle;

			TArray<FVector> Trace;
			FVector GoalUE = FVector::ZeroVector;
			float AcceptanceRadiusCm = 0.0f;
			double StartTimeSeconds = 0.0;
			double LastLogSeconds = 0.0;
			int32 LastStatus = -1;
			bool bActive = false;
		};

		static FActiveDrive GDrive;

		// The same CVars the solve uses. Read here so the driven agent matches the agent the navmesh
		// was BUILT for. ADR 32 D6: ATheatreCharacterProxy's constructor hard-codes AgentRadius/Height/Step to
		// 50/50/20, and AgentHeight=50 is wrong by ~3x for a biped. Leaving those in place would drive
		// a differently-sized agent than the one the corridor was eroded for, and the resulting
		// wall-clipping or refusal would be blamed on D4.
		static float ReadFloatCVar(const TCHAR* Name, float Fallback)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				return Var->GetFloat();
			}
			return Fallback;
		}

		static UWorld* GetEditorWorld()
		{
			if (!GEditor)
			{
				return nullptr;
			}
			return GEditor->GetEditorWorldContext().World();
		}

		static const TCHAR* StatusToString(EPathFollowingStatus::Type Status)
		{
			switch (Status)
			{
			case EPathFollowingStatus::Idle:     return TEXT("Idle");
			case EPathFollowingStatus::Waiting:  return TEXT("Waiting");
			case EPathFollowingStatus::Paused:   return TEXT("Paused");
			case EPathFollowingStatus::Moving:   return TEXT("Moving");
			default:                             return TEXT("<unknown>");
			}
		}

		static const TCHAR* ResultToString(EPathFollowingResult::Type Result)
		{
			switch (Result)
			{
			case EPathFollowingResult::Success:          return TEXT("Success");
			case EPathFollowingResult::Blocked:          return TEXT("Blocked");
			case EPathFollowingResult::OffPath:          return TEXT("OffPath");
			case EPathFollowingResult::Aborted:          return TEXT("Aborted");
			case EPathFollowingResult::Invalid:          return TEXT("Invalid");
			default:                                     return TEXT("<unknown>");
			}
		}

		/**
		 * Dumps the traversed positions as an OBJ polyline, same stem convention as the
		 * gather/navmesh/path triple so all four load into one Maya scene in the same space.
		 */
		static void WriteTraceObj(const TArray<FVector>& Trace, const TArray<FVector>& Planned)
		{
			if (Trace.Num() < 2)
			{
				UE_LOG(LogTheatreNavDrive, Warning,
					TEXT("trace has %d point(s) — nothing to dump. The actor did not move."), Trace.Num());
				return;
			}

			FString Obj;
			Obj += TEXT("# Theatre NavDrive trace (ADR 32 D4 spike)\n");
			Obj += FString::Printf(TEXT("# o traced  : %d samples, actual actor positions\n"), Trace.Num());
			Obj += FString::Printf(TEXT("# o planned : %d waypoints, the polyline handed to RequestMove\n"), Planned.Num());

			Obj += TEXT("o traced\n");
			for (const FVector& P : Trace)
			{
				Obj += FString::Printf(TEXT("v %f %f %f\n"), P.X, P.Y, P.Z);
			}
			Obj += TEXT("l");
			for (int32 i = 1; i <= Trace.Num(); ++i)
			{
				Obj += FString::Printf(TEXT(" %d"), i);
			}
			Obj += TEXT("\n");

			const int32 Offset = Trace.Num();
			Obj += TEXT("o planned\n");
			for (const FVector& P : Planned)
			{
				Obj += FString::Printf(TEXT("v %f %f %f\n"), P.X, P.Y, P.Z);
			}
			Obj += TEXT("l");
			for (int32 i = 1; i <= Planned.Num(); ++i)
			{
				Obj += FString::Printf(TEXT(" %d"), Offset + i);
			}
			Obj += TEXT("\n");

			// Timestamped, never a fixed name — the same lesson as the gather dump, where a fixed
			// path silently overwrote the previous run and invalidated two analyses in one session.
			const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
			const FString ObjPath = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectSavedDir() / TEXT("TheatreNav")
					/ FString::Printf(TEXT("drive-%s-trace.obj"), *Stamp));

			if (FFileHelper::SaveStringToFile(Obj, *ObjPath))
			{
				UE_LOG(LogTheatreNavDrive, Log, TEXT("  trace OBJ         : %s"), *ObjPath);
			}
			else
			{
				UE_LOG(LogTheatreNavDrive, Error, TEXT("  trace OBJ FAILED to write: %s"), *ObjPath);
			}
		}

		static void FinishDrive(const TCHAR* Why)
		{
			if (!GDrive.bActive)
			{
				return;
			}

			const double Elapsed = FPlatformTime::Seconds() - GDrive.StartTimeSeconds;

			double TravelledCm = 0.0;
			for (int32 i = 1; i < GDrive.Trace.Num(); ++i)
			{
				TravelledCm += FVector::Dist(GDrive.Trace[i - 1], GDrive.Trace[i]);
			}

			const FVector Final = GDrive.Trace.Num() > 0 ? GDrive.Trace.Last() : FVector::ZeroVector;
			const double RemainingCm = FVector::Dist(Final, GDrive.GoalUE);

			// Stage C1: the driver's own call counts, read straight off the component. Travelled
			// distance alone cannot separate "PathFollowing never called us" from "it called us and
			// the motion was refused" — and those two have completely different next steps (option C
			// vs. a bug in ApplyPlanarMotion). These two counters are doc 40 section 0's actual answer.
			int32 DirectCalls = -1;
			int32 PathCalls = -1;
			int32 GroundHits = -1;
			int32 GroundMisses = -1;
			if (const ATheatreCharacterProxy* DrivenActor = GDrive.Actor.Get())
			{
				if (const UTheatreNavDriverComponent* NavDriver = DrivenActor->GetComponentByClass<UTheatreNavDriverComponent>())
				{
					DirectCalls = NavDriver->GetDirectMoveCallCount();
					PathCalls = NavDriver->GetPathMoveCallCount();
					GroundHits = NavDriver->GetGroundHitCount();
					GroundMisses = NavDriver->GetGroundMissCount();
				}
			}

			UE_LOG(LogTheatreNavDrive, Log,
				TEXT("=== NavDrive END (%s) ===\n")
				TEXT("  elapsed           : %.2fs\n")
				TEXT("  samples           : %d\n")
				TEXT("  travelled         : %.1fcm\n")
				TEXT("  final position    : %s\n")
				TEXT("  goal              : %s\n")
				TEXT("  remaining to goal : %.1fcm\n")
				TEXT("  RequestDirectMove : %d calls\n")
				TEXT("  RequestPathMove   : %d calls\n")
				TEXT("  ground query      : %d hit / %d missed"),
				Why, Elapsed, GDrive.Trace.Num(), TravelledCm,
				*Final.ToString(), *GDrive.GoalUE.ToString(), RemainingCm,
				DirectCalls, PathCalls, GroundHits, GroundMisses);

			// MARK ACCURACY, MEASURED THE WAY THE ENGINE MEASURES IT.
			//
			// "remaining to goal" above is centre-to-goal in 3D and is USELESS for judging whether the
			// actor hit its mark. Two reasons, both bit us: the trace samples
			// Actor->GetActorLocation(), which is the collider CENTRE sitting AgentHeight/2 above the
			// feet, and the distance is 3D so that offset dominates it. The 2026-09-07 run reported
			// 65.5cm "remaining" while the feet were within a few cm of the mark — the number was
			// almost entirely the 72cm half-height.
			//
			// UPathFollowingComponent::HasReachedInternal (PathFollowingComponent.cpp:1325-1329) tests
			// ToGoal.SizeSquared2D() against RadiusThreshold + GoalRadius + AgentRadius*Multiplier —
			// FEET, 2D, ADDITIVE. That is the only figure that says whether the mark was hit, so it is
			// the one reported and the one the verdict is derived from. Third time an aggregate metric
			// has hidden the truth in this harness; measure what the mechanism measures.
			double FeetToGoal2D = -1.0;
			double FeetToGoal3D = -1.0;
			if (const ATheatreCharacterProxy* DrivenActor = GDrive.Actor.Get())
			{
				if (const UTheatreNavDriverComponent* NavDriver = DrivenActor->GetComponentByClass<UTheatreNavDriverComponent>())
				{
					const FVector Feet = NavDriver->GetFeetLocation();
					if (FNavigationSystem::IsValidLocation(Feet))
					{
						FeetToGoal2D = FVector::Dist2D(Feet, GDrive.GoalUE);
						FeetToGoal3D = FVector::Dist(Feet, GDrive.GoalUE);
					}
				}
			}

			if (FeetToGoal2D >= 0.0)
			{
				const bool bOnMark = FeetToGoal2D <= GDrive.AcceptanceRadiusCm;
				UE_LOG(LogTheatreNavDrive, Log,
					TEXT("  MARK (feet, 2D)   : %.1fcm from goal vs %.1fcm acceptance  -> %s\n")
					TEXT("  mark (feet, 3D)   : %.1fcm  (3D includes the goal point's own height error "
						 "and is NOT what the reach test uses)"),
					FeetToGoal2D, GDrive.AcceptanceRadiusCm,
					bOnMark ? TEXT("ON MARK") : TEXT("*** MISSED ***"),
					FeetToGoal3D);

				if (!bOnMark)
				{
					UE_LOG(LogTheatreNavDrive, Warning,
						TEXT("=== MARK MISSED by %.1fcm (acceptance %.1fcm). Ruling A5 is NOT satisfied. ===\n")
						TEXT("  Check, in order:\n")
						TEXT("    1. Did UTheatrePathFollowingComponent::RequestMove run? It forces\n")
						TEXT("       bReachTestIncludes{Agent,Goal}Radius false. If those are still true the\n")
						TEXT("       reach radius is 5 + AgentRadius*1.1 ~= 58cm, which is the pre-A5 number.\n")
						TEXT("    2. Overshoot: look for a throttle < 1.00 line near the end. If none appears,\n")
						TEXT("       the approach ramp never engaged and the agent walked through the ball at\n")
						TEXT("       full speed; termination then falls to the SegmentDot < 0 overshoot test,\n")
						TEXT("       which stops PAST the mark.\n")
						TEXT("    3. Undershoot: the ramp decelerated to zero outside the ball. Compare\n")
						TEXT("       brakeDist against the acceptance radius."),
						FeetToGoal2D - GDrive.AcceptanceRadiusCm, GDrive.AcceptanceRadiusCm);
				}
			}

			// Vertical drift is called out separately because it is invisible in the travelled and
			// remaining figures above — both are 3D distances, and a run that climbs steadily still
			// reports a plausible-looking travel. That is exactly how the 2026-09-07 63cm climb
			// survived a "DRIVEN" verdict.
			if (GDrive.Trace.Num() > 1)
			{
				const double StartZ = GDrive.Trace[0].Z;
				const double EndZ = GDrive.Trace.Last().Z;
				// Read off the PATH, not the marks: the marks are what the user typed, the path is
				// what the agent was actually asked to walk, and the two differ by the snap.
				const double PathZDelta = GStash.WaypointsUE.Num() > 1
					? (GStash.WaypointsUE.Last().Z - GStash.WaypointsUE[0].Z)
					: 0.0;
				const double UnexplainedZ = (EndZ - StartZ) - PathZDelta;
				if (FMath::Abs(UnexplainedZ) > 10.0)
				{
					UE_LOG(LogTheatreNavDrive, Warning,
						TEXT("  VERTICAL DRIFT    : %+.1fcm unaccounted for (actor moved %+.1fcm in Z, the path "
							 "only calls for %+.1fcm). Check the ground query hit count above and the "
							 "[NavDriver] Ground acquired line's first correction."),
						UnexplainedZ, EndZ - StartZ, PathZDelta);
				}
			}

			// THE VERDICT, stated in one line so it cannot be missed in a wall of log.
			// "Did not move" is the specific failure D4 predicts for an invalid path parked in
			// Waiting, and for the un-swapped UNavWalkingMode zeroing the delta.
			if (TravelledCm < 1.0)
			{
				// REWRITTEN for Stage C1. The old table partitioned the Mover chain
				// (PathFollowing -> NavMover -> OnProduceInput -> Mover sim -> transform), which is no
				// longer the path. Leaving it in place would point the next diagnosis at links that are
				// not in the chain — worse than having no table at all. The chain is now
				// PathFollowing -> UTheatreNavDriverComponent -> transform: three links, each logging.
				UE_LOG(LogTheatreNavDrive, Error,
					TEXT("=== P1 VERDICT: NOT DRIVEN. The actor never moved (%.2fcm total). ===\n")
					TEXT("  Do NOT read this as a refutation yet. Partition it first, in this order:\n")
					TEXT("   -1. An [NavDriver] 'ANOTHER component wins the INavMovementInterface lookup'\n")
					TEXT("       line appeared anywhere above\n")
					TEXT("         -> COMPONENT-ORDER ARTEFACT, not a result. PathFollowing bound to the\n")
					TEXT("            wrong object. Discard the run; it says nothing about the mechanism.\n")
					TEXT("    0. No [NavDriver] SetPathFollowingAgent line at all\n")
					TEXT("         -> PathFollowing never resolved the interface. Either\n")
					TEXT("            UpdateMovementComponent returned false (it returns\n")
					TEXT("            NavMovementInterface.IsValid(), so FindComponentByInterface found\n")
					TEXT("            nothing on the owner) or it was never called. THIS IS THE GENUINE P1\n")
					TEXT("            FAILURE and the trigger for option C (fork the liaison). Option A is\n")
					TEXT("            retired by measurement — do NOT fall back to it.\n")
					TEXT("    1. SetPathFollowingAgent present, but no '*** P1 ANSWERED ***' line\n")
					TEXT("         -> bound but never driven. PathFollowing accepted the request then parked\n")
					TEXT("            or aborted before FollowPathSegment. Read the status transitions and\n")
					TEXT("            the OnRequestFinished result above; suspect the path, not the driver.\n")
					TEXT("    2. '*** P1 ANSWERED ***' present, RequestDirectMove count > 0, pos frozen\n")
					TEXT("         -> THE DRIVER IS REACHED AND THE MECHANISM IS SOUND. The bug is in\n")
					TEXT("            ApplyPlanarMotion. Check in order: GetUpdatedObject() null (UpdatePathSegment\n")
					TEXT("            bails outright, PathFollowingComponent.cpp:1395 — look for the\n")
					TEXT("            'No updated component' error), Theatre.Nav.DriverSpeedCmS set to 0,\n")
					TEXT("            or the component not ticking.\n")
					TEXT("    2b. Ground: if 'ground query' above shows 0 hit / N missed, the environment has\n")
					TEXT("        no queryable collision under the agent and the driver is holding its Z. That\n")
					TEXT("        does not stop planar motion, so it is NOT the cause of a zero-travel run —\n")
					TEXT("        but it does mean every height in this run is fictional.\n")
					TEXT("    3. P4 CHECK, independent of all the above: confirm\n")
					TEXT("       ATheatreCharacterProxy::GetNavAgentLocation() returns a real location. A constant\n")
					TEXT("       InvalidLocation makes every block sample identical, IsBlocked() goes true,\n")
					TEXT("       and the abort is OBSERVATIONALLY IDENTICAL to correct block detection."),
					TravelledCm);
			}
			else if (RemainingCm > 200.0)
			{
				UE_LOG(LogTheatreNavDrive, Warning,
					TEXT("=== P1 VERDICT: PARTIAL. Moved %.1fcm but stopped %.1fcm short of the goal. "
						 "The driver IS reached, so this is a tuning/termination question, not a mechanism one. ==="),
					TravelledCm, RemainingCm);
			}
			else
			{
				UE_LOG(LogTheatreNavDrive, Log,
					TEXT("=== P1 VERDICT: DRIVEN. Reached within %.1fcm of the goal after %.1fcm of travel. "
						 "Doc 40 section 0's assumption HOLDS. Stage C's driver is the right shape; proceed to Phase 2. ==="),
					RemainingCm, TravelledCm);
			}

			WriteTraceObj(GDrive.Trace, GStash.WaypointsUE);

			if (GDrive.TickerHandle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(GDrive.TickerHandle);
				GDrive.TickerHandle.Reset();
			}

			if (UTheatrePathFollowingComponent* PF = GDrive.PathFollow.Get())
			{
				if (GDrive.FinishedHandle.IsValid())
				{
					PF->OnRequestFinished.Remove(GDrive.FinishedHandle);
				}
			}

			// The actor is left in the world ON PURPOSE. Where it stopped is the evidence; deleting it
			// would destroy the thing being inspected. Delete it by hand between runs.
			GDrive.bActive = false;
			GDrive.Path.Reset();
		}
	}

	void StashSolvedPath(const TheatreNavQuery::FTheatreNavPath& InPath, const FVector& InStartMark, const FVector& InGoalMark)
	{
		using namespace Private;

		GStash.WaypointsUE = InPath.WaypointsUE;
		GStash.StartMark = InStartMark;
		GStash.GoalMark = InGoalMark;
		GStash.SolvedAtUtc = FDateTime::UtcNow();
		GStash.bSet = InPath.IsValid();

		if (GStash.bSet)
		{
			UE_LOG(LogTheatreNavDrive, Log,
				TEXT("  stashed for drive : %d waypoints. Run Theatre.NavDrive to follow it."),
				GStash.WaypointsUE.Num());
		}
	}

	void AbortActiveDrive()
	{
		using namespace Private;

		if (GDrive.bActive)
		{
			if (UTheatrePathFollowingComponent* PF = GDrive.PathFollow.Get())
			{
				PF->AbortMove(*PF, FPathFollowingResultFlags::UserAbort);
			}
			FinishDrive(TEXT("aborted by request"));
		}
	}

	void RunNavDrive(const TArray<FString>& Args)
	{
		using namespace Private;

		// ---- Preconditions -------------------------------------------------------------------

		if (!GStash.bSet || GStash.WaypointsUE.Num() < 2)
		{
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: no solved path is stashed.\n")
				TEXT("  Run Theatre.NavProbe <X0> <Y0> <Z0> <X1> <Y1> <Z1> first — NavDrive deliberately\n")
				TEXT("  does not solve its own path, so that a movement failure cannot be confused with\n")
				TEXT("  a different path."));
			return;
		}

		// ADR 32 D4, requirement 3. IsValid() needs PathPoints.Num() > 1 (NavigationData.h:94-96), and
		// RequestMove with an invalid path does NOT fail — it parks in Waiting until
		// OnWaitingPathTimeout, i.e. a silent hang that reads as "the character just stands there".
		// A single-point polyline is a real, reachable case, so it is rejected up front and loudly.
		if (GStash.WaypointsUE.Num() < 2)
		{
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: stashed path has %d point(s). A polyline of fewer than 2 points "
					 "is never valid and would silently park RequestMove in Waiting."),
				GStash.WaypointsUE.Num());
			return;
		}

		if (GDrive.bActive)
		{
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: a drive is already in flight. Let it finish, or run "
					 "Theatre.NavDrive.Abort. Refusing rather than queueing — two actors driving the "
					 "same path at once produces a trace nobody can read."));
			return;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavDrive, Error, TEXT("Theatre.NavDrive: no editor world."));
			return;
		}

		const float AcceptanceRadiusCm = Args.IsValidIndex(0)
			? FCString::Atof(*Args[0])
			: 5.0f; // TheatreWaypointTake.cpp:180's shipped value.

		// ---- Spawn the driven actor ----------------------------------------------------------

		const FVector StartUE = GStash.WaypointsUE[0];
		const FVector GoalUE = GStash.WaypointsUE.Last();

		UE_LOG(LogTheatreNavDrive, Log,
			TEXT("=== NavDrive BEGIN ===\n")
			TEXT("  waypoints         : %d (solved %s UTC)\n")
			TEXT("  start             : %s\n")
			TEXT("  goal              : %s\n")
			TEXT("  acceptance radius : %.1fcm"),
			GStash.WaypointsUE.Num(), *GStash.SolvedAtUtc.ToString(),
			*StartUE.ToString(), *GoalUE.ToString(), AcceptanceRadiusCm);

		// Matches TheatreWaypointTake.cpp:152 — the shipped rehearsal path sets this before spawning,
		// and this spike deliberately follows the sequence already known to get at least this far.
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;

		// ---- Agent parameters: take them from the SOLVE's CVars ------------------------------
		//
		// ADR 32 D6. ATheatreCharacterProxy's constructor hard-codes AgentRadius=50 / AgentHeight=50 /
		// AgentStepHeight=20, and AgentHeight=50 is wrong by ~3x for a biped. Driving a differently
		// sized agent than the one the corridor was eroded for would produce wall-clipping or a
		// refusal that then gets blamed on the mechanism. Overridden here for the spike; the real
		// fix is D6's "delete the literals and guard on a measured flag".
		//
		// MOVED ABOVE THE SPAWN on 2026-09-07, and not for tidiness: the spawn Z depends on the
		// agent height (see below), and validating before the spawn also means the failure path has
		// no actor to destroy.

		const float AgentRadiusCm = ReadFloatCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 0.0f);
		const float AgentHeightCm = ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0f);
		const float AgentMaxClimbCm = ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0f);

		if (AgentRadiusCm <= 0.0f || AgentHeightCm <= 0.0f)
		{
			GAllowActorScriptExecutionInEditor = bPrevAllowScript;
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: Theatre.Nav.AgentRadiusCm / AgentHeightCm are not set. They must "
					 "be the SAME values the navmesh was built with, or the driven agent does not match "
					 "the corridor it is following."));
			return;
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		SpawnParams.Name = MakeUniqueObjectName(World->PersistentLevel, ATheatreCharacterProxy::StaticClass(), TEXT("NavDriveProbe"));

		// SPAWN HEIGHT, and this was a real bug until 2026-09-07.
		//
		// StartUE is a PATH waypoint, which sits on the navmesh at FEET height. ATheatreCharacterProxy's root
		// is its collider, so spawning at StartUE put the collider's CENTRE at feet height and buried
		// the actual feet AgentHeight/2 below the walkable surface. The driver then spent the whole
		// run climbing out: the 2026-09-07 probe rose 63cm over 487cm of travel on a path whose
		// endpoints differ by 1.4cm, and the +0.13 Z in every logged direction vector was that error,
		// not terrain. Lift the spawn by half the agent height so the FEET land on the waypoint.
		const FVector SpawnLocation = StartUE + FVector(0.0, 0.0, AgentHeightCm * 0.5);

		// Same resolution as the group drive - see the note there. Kept identical on purpose: a
		// single-agent probe that spawns a different class from the group drive is a debugging
		// tool that cannot reproduce what it is meant to debug.
		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}

		ATheatreCharacterProxy* Actor = World->SpawnActor<ATheatreCharacterProxy>(
			ProxyClass, SpawnLocation, FRotator::ZeroRotator, SpawnParams);

		if (!Actor)
		{
			GAllowActorScriptExecutionInEditor = bPrevAllowScript;
			UE_LOG(LogTheatreNavDrive, Error, TEXT("Theatre.NavDrive: failed to spawn ATheatreCharacterProxy."));
			return;
		}

#if WITH_EDITOR
		Actor->SetActorLabel(TEXT("NavDriveProbe"));
#endif

		// Stage C1: these land on UTheatreNavDriverComponent now. UNavMoverComponent is gone from
		// ATheatreCharacterProxy — see the constructor note on why its removal is a precondition of P1 and
		// not tidying. Written unguarded-but-checked: if the driver is missing, the agent silently
		// keeps the wrong hard-coded 50/50/20 and the run is uninterpretable, so refuse instead.
		UTheatreNavDriverComponent* NavDriver = Actor->GetComponentByClass<UTheatreNavDriverComponent>();
		if (!NavDriver)
		{
			GAllowActorScriptExecutionInEditor = bPrevAllowScript;
			World->DestroyActor(Actor);
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: ATheatreCharacterProxy has no UTheatreNavDriverComponent. It is created "
					 "in the constructor; if it is missing, nothing on this actor implements "
					 "INavMovementInterface and PathFollowing cannot bind to anything. Aborting rather "
					 "than producing a P1 'never reached' result that means nothing."));
			return;
		}

		NavDriver->NavAgentProps.AgentRadius = AgentRadiusCm;
		NavDriver->NavAgentProps.AgentHeight = AgentHeightCm;
		NavDriver->NavAgentProps.AgentStepHeight = (AgentMaxClimbCm >= 0.0f) ? AgentMaxClimbCm : 35.0f;

		Actor->SetAgentExtent(AgentRadiusCm, AgentHeightCm * 0.5f);

		// Same as the group drive, and required for the same reason: MakeCharacter re-initialises the
		// anim instance on the finished pawn (see ATheatreCharacterProxy::MakeCharacter). Before
		// DispatchBeginPlay and inside the script-execution window, as there. Null keeps the
		// Blueprint's mesh.
		Actor->MakeCharacter(UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous());

		// ---- Initialise the driver, then BeginPlay ---------------------------------------------
		//
		// The Mover init block that used to sit here is GONE with Stage C5 (2026-09-07). P1 came back
		// DRIVEN, which retired option C, which was the only reason the Mover subobject survived
		// Phase 1. It also cost ~140 "Simulation start location disagrees with actual component
		// location" warnings per run — one per frame of legitimate driver motion — which would have
		// buried the Phase-2 logs this harness exists to produce.

		if (!NavDriver->HasBeenInitialized())
		{
			NavDriver->InitializeComponent();
		}

		if (!Actor->HasActorBegunPlay())
		{
			Actor->DispatchBeginPlay();
		}

		GAllowActorScriptExecutionInEditor = bPrevAllowScript;

		// ---- Post-init component census -------------------------------------------------------
		//
		// Unconditional. Written during the 0a spike to answer the question every downstream probe
		// assumed away — do the components even exist on this actor, are they registered, and did
		// they begin play? Kept after Stage C5 because it still answers exactly that, and the census
		// is now the fastest way to confirm the actor carries a UTheatreNavDriverComponent with
		// tickInEditor=1 and no second INavMovementInterface implementer.
		{
			TInlineComponentArray<UActorComponent*> AllComps(Actor);
			UE_LOG(LogTheatreNavDrive, Log,
				TEXT("  component census  : %d components reachable from the actor"), AllComps.Num());

			for (const UActorComponent* Comp : AllComps)
			{
				if (!Comp)
				{
					continue;
				}
				UE_LOG(LogTheatreNavDrive, Log,
					TEXT("      %-34s outer=%-28s registered=%d tickEnabled=%d tickInEditor=%d begunPlay=%d"),
					*Comp->GetClass()->GetName(),
					*GetNameSafe(Comp->GetOuter()),
					Comp->IsRegistered() ? 1 : 0,
					Comp->IsComponentTickEnabled() ? 1 : 0,
					Comp->bTickInEditor ? 1 : 0,
					Comp->HasBegunPlay() ? 1 : 0);
			}

			// The Mover-liaison special-case that used to sit here is DELETED with Stage C5. There is
			// no Mover on this actor any more, so "the liaison is absent" is now the expected state
			// and reporting it would be pure noise pointing at a chain that does not exist.
		}

		UTheatrePathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>();
		if (!PathFollow)
		{
			World->DestroyActor(Actor);
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: ATheatreCharacterProxy has no UTheatrePathFollowingComponent. That "
					 "component is created in the constructor (TheatreActor.cpp:18-37) — if it is "
					 "missing, the actor's component set has changed and D4's premise is void."));
			return;
		}

		if (!PathFollow->HasBeenInitialized())
		{
			PathFollow->InitializeComponent();
		}

		// ---- Build the polyline path ----------------------------------------------------------
		//
		// ADR 32 D4, requirements 1, 2 and 4, all satisfied here and each for a stated reason:
		//
		//  1. Base = nullptr, passed EXPLICITLY. BasedPosition.cpp:51-56 silently nulls the base and
		//     zeroes the position for any near-zero point, and :58 silently drops the base when the
		//     base actor's root is EComponentMobility::Static. Either yields a partially based path
		//     with no error raised. Passing the USD stage actor would additionally make the waypoints
		//     move when the stage actor moves.
		//
		//  2. Bare FNavigationPath, never FNavMeshPath (an empty PathCorridor flips IsOnPath() to
		//     always-false) and never FMetaNavMeshPath (requires a live ANavigationData by
		//     construction). For a bare path IsOnPath() degrades to unconditional true, which is
		//     benign here.
		//
		//  4. CustomNavLinkId is never set. It is the sole reachability condition for the unguarded
		//     NavSys derefs at PathFollowingComponent.cpp:930-943 and :959-964. FNavPathPoint's
		//     default ctor leaves it Invalid, so that code stays dead as long as nobody touches it.
		//     Nobody does, here or anywhere.

		FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(
			GStash.WaypointsUE, /*InBase=*/nullptr);

		// Requirement 3 again, this time against the constructed object rather than the input array.
		// The polyline ctor self-MarkReady()s and InternalResetNavigationPath() leaves bUpToDate true,
		// so this should hold — but "should" is exactly what this spike exists to stop assuming.
		if (!Path.IsValid() || !Path->IsValid() || Path->GetPathPoints().Num() < 2)
		{
			World->DestroyActor(Actor);
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: constructed FNavigationPath is not valid (%d path points). "
					 "NOT calling RequestMove — an invalid path parks it in Waiting rather than "
					 "failing, which looks identical to 'the driving does not work'."),
				Path.IsValid() ? Path->GetPathPoints().Num() : 0);
			return;
		}

		UE_LOG(LogTheatreNavDrive, Log,
			TEXT("  path built        : %d points, IsValid=%s, Base=nullptr, type=bare FNavigationPath"),
			Path->GetPathPoints().Num(), Path->IsValid() ? TEXT("true") : TEXT("false"));

		// ---- Issue the move ---------------------------------------------------------------------
		//
		// Requirement 5: FAIMoveRequest(GoalLocation), never a DestinationActor. The goal-actor deref
		// is UpdatePathSegment dereferencing MyNavData at PathFollowingComponent.cpp:1053-1058.

		FAIMoveRequest MoveRequest(GoalUE);
		MoveRequest.SetAcceptanceRadius(AcceptanceRadiusCm);
		MoveRequest.SetUsePathfinding(false);   // the path is supplied; do not go looking for a NavSys
		MoveRequest.SetProjectGoalLocation(false);

		GDrive = FActiveDrive();
		GDrive.Actor = Actor;
		GDrive.PathFollow = PathFollow;
		GDrive.Path = Path;
		GDrive.GoalUE = GoalUE;
		GDrive.AcceptanceRadiusCm = AcceptanceRadiusCm;
		GDrive.StartTimeSeconds = FPlatformTime::Seconds();
		GDrive.LastLogSeconds = GDrive.StartTimeSeconds;
		GDrive.Trace.Add(Actor->GetActorLocation());
		GDrive.bActive = true;

		GDrive.FinishedHandle = PathFollow->OnRequestFinished.AddLambda(
			[](FAIRequestID RequestID, const FPathFollowingResult& Result)
			{
				UE_LOG(LogTheatreNavDrive, Log,
					TEXT("  OnRequestFinished : %s (flags 0x%08X)"),
					ResultToString(Result.Code), static_cast<uint32>(Result.Flags));
				FinishDrive(TEXT("OnRequestFinished"));
			});

		const FAIRequestID RequestID = PathFollow->RequestMove(MoveRequest, Path);

		UE_LOG(LogTheatreNavDrive, Log,
			TEXT("  RequestMove       : id=%u, status=%s"),
			RequestID.GetID(), StatusToString(PathFollow->GetStatus()));

		if (!RequestID.IsValid())
		{
			UE_LOG(LogTheatreNavDrive, Error,
				TEXT("Theatre.NavDrive: RequestMove returned an invalid request id. This is a clean "
					 "D4 refutation — the component rejected the polyline outright."));
			FinishDrive(TEXT("RequestMove rejected"));
			return;
		}

		// ---- Instrument -------------------------------------------------------------------------
		//
		// A core ticker, not OnTheatreTimeChanged: this spike must run against a stage with no
		// timeline scrubbing, and the question is whether the actor moves in wall-clock editor time.
		// Viewport observation is deliberately not the instrument — ADR 33 D7 established that no
		// debug-render path is confirmed working in Theatre.exe, so the log and the OBJ are.

		const double TimeoutSeconds = 30.0;

		GDrive.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([TimeoutSeconds](float /*DeltaTime*/) -> bool
			{
				if (!GDrive.bActive)
				{
					return false; // unregister
				}

				ATheatreCharacterProxy* Driven = GDrive.Actor.Get();
				UTheatrePathFollowingComponent* PF = GDrive.PathFollow.Get();

				if (!Driven || !PF)
				{
					UE_LOG(LogTheatreNavDrive, Error,
						TEXT("Theatre.NavDrive: the driven actor or its path-following component went "
							 "away mid-drive."));
					FinishDrive(TEXT("actor destroyed"));
					return false;
				}

				const FVector Now = Driven->GetActorLocation();
				GDrive.Trace.Add(Now);

				const int32 Status = static_cast<int32>(PF->GetStatus());
				if (Status != GDrive.LastStatus)
				{
					UE_LOG(LogTheatreNavDrive, Log,
						TEXT("  status -> %-8s at %s (%.1fcm from goal)"),
						StatusToString(PF->GetStatus()), *Now.ToString(),
						FVector::Dist(Now, GDrive.GoalUE));
					GDrive.LastStatus = Status;
				}

				const double NowSeconds = FPlatformTime::Seconds();
				if (NowSeconds - GDrive.LastLogSeconds >= 1.0)
				{
					UE_LOG(LogTheatreNavDrive, Log,
						TEXT("  t+%4.1fs  pos=%s  %.1fcm to goal  status=%s"),
						NowSeconds - GDrive.StartTimeSeconds, *Now.ToString(),
						FVector::Dist(Now, GDrive.GoalUE), StatusToString(PF->GetStatus()));
					GDrive.LastLogSeconds = NowSeconds;
				}

				if (NowSeconds - GDrive.StartTimeSeconds > TimeoutSeconds)
				{
					UE_LOG(LogTheatreNavDrive, Warning,
						TEXT("Theatre.NavDrive: %.0fs timeout. Status is %s — if that reads 'Waiting', "
							 "this is D4's predicted silent-hang mode, not a slow character."),
						TimeoutSeconds, StatusToString(PF->GetStatus()));
					PF->AbortMove(*PF, FPathFollowingResultFlags::UserAbort);
					FinishDrive(TEXT("timeout"));
					return false;
				}

				return true; // keep ticking
			}),
			0.0f);
	}
}
