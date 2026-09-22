// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavGroup.h"

#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavDetour.h"
#include "Blocking/TheatreNavDrive.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavObjDump.h"
#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"

#include "Actors/TheatreActor.h"
#include "Actors/TheatreNavMark.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "USDStageActor.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Components/BoxComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Ticker.h"
#include "DrawDebugHelpers.h"
#include "Navigation/PathFollowingComponent.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavGroup, Log, All);

namespace TheatreNavGroup
{
	namespace Private
	{
		/** Two waypoints closer than this count as THE SAME corner in the census.
		 *
		 *  50cm is deliberately generous. The claim under test is not "the paths touch" but "the paths
		 *  funnel through one place"; a tolerance tight enough to demand an exactly shared vertex would
		 *  report zero convergence for two paths passing 3cm apart, which is the defect, not its
		 *  absence. Lower it to demand a literal shared vertex, raise it to widen the funnel. */
		static TAutoConsoleVariable<float> CVarConvergenceCm(
			TEXT("Theatre.Nav.Group.ConvergenceCm"), 50.0f,
			TEXT("Distance under which two characters' waypoints count as the same corner."),
			ECVF_Default);

		/** Stations in the spread profile. Odd by default so one lands exactly at mid-path. */
		static TAutoConsoleVariable<int32> CVarStations(
			TEXT("Theatre.Nav.Group.Stations"), 21,
			TEXT("How many arc-length stations the spread profile is sampled at. Minimum 3."),
			ECVF_Default);

		struct FGroupAgent
		{
			FVector StartUE = FVector::ZeroVector;
			FVector GoalUE = FVector::ZeroVector;

			TheatreNavQuery::FTheatreNavPath Path;
			bool bSolved = false;
		};

		/** The roster. Process-lifetime by design: the add/solve split exists so the marks stay visible
		 *  and editable between runs, the same reason NavProbe and NavDrive are two commands. */
		static TArray<FGroupAgent> GRoster;

		static UWorld* GetEditorWorld()
		{
			if (!GEditor)
			{
				return nullptr;
			}
			return GEditor->GetEditorWorldContext().World();
		}

		static double ReadFloatCVar(const TCHAR* InName, double InFallback)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(InName))
			{
				return static_cast<double>(Var->GetFloat());
			}
			return InFallback;
		}

		static int32 ReadIntCVar(const TCHAR* InName, int32 InFallback)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(InName))
			{
				return Var->GetInt();
			}
			return InFallback;
		}

		/** Mirrors TheatreNavHarness's resolver. Duplicated rather than exported because the typed CVar
		 *  objects it reads are file-local to the harness, and widening their visibility to share twelve
		 *  lines would make every one of them part of a module contract for no gain. */
		static TOptional<FTheatreNavAgentParams> ResolveAgentParams()
		{
			const FTheatreNavAgentParams Params(
				ReadFloatCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 0.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxSlopeDeg"), -1.0),
				/*bMeasured=*/false);

			if (!Params.IsValid())
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("Theatre.NavGroupSolve: agent dimensions are not set. %s\n")
					TEXT("  Set Theatre.Nav.AgentRadiusCm / AgentHeightCm / AgentMaxClimbCm / ")
					TEXT("AgentMaxSlopeDeg first. Every character in a group is solved with the SAME ")
					TEXT("agent — a group solved at one radius and driven at another measures nothing."),
					*Params.DescribeInvalid());
				return TOptional<FTheatreNavAgentParams>();
			}

			return Params;
		}

		static bool ParseVector(const TArray<FString>& InArgs, int32 InFirstIndex, FVector& OutVector)
		{
			if (!InArgs.IsValidIndex(InFirstIndex + 2))
			{
				return false;
			}

			OutVector.X = FCString::Atod(*InArgs[InFirstIndex]);
			OutVector.Y = FCString::Atod(*InArgs[InFirstIndex + 1]);
			OutVector.Z = FCString::Atod(*InArgs[InFirstIndex + 2]);
			return true;
		}

		/** Cumulative arc length at each waypoint. Element 0 is always 0. */
		static void BuildArcTable(const TArray<FVector>& InPoints, TArray<double>& OutArc)
		{
			OutArc.Reset(InPoints.Num());
			double Running = 0.0;
			for (int32 Index = 0; Index < InPoints.Num(); ++Index)
			{
				if (Index > 0)
				{
					Running += FVector::Dist(InPoints[Index - 1], InPoints[Index]);
				}
				OutArc.Add(Running);
			}
		}

		/** Position at InDistanceCm along a polyline. Clamps at both ends rather than extrapolating — a
		 *  station past the end of a shorter path is a real case here, and the honest answer is
		 *  "standing on the goal mark", not a point beyond it. */
		static FVector SampleAtArc(
			const TArray<FVector>& InPoints, const TArray<double>& InArc, double InDistanceCm)
		{
			if (InPoints.Num() == 0)
			{
				return FVector::ZeroVector;
			}
			if (InDistanceCm <= 0.0 || InPoints.Num() == 1)
			{
				return InPoints[0];
			}
			if (InDistanceCm >= InArc.Last())
			{
				return InPoints.Last();
			}

			for (int32 Index = 1; Index < InPoints.Num(); ++Index)
			{
				if (InArc[Index] >= InDistanceCm)
				{
					const double SegmentLength = InArc[Index] - InArc[Index - 1];
					const double Alpha = (SegmentLength > UE_KINDA_SMALL_NUMBER)
						? (InDistanceCm - InArc[Index - 1]) / SegmentLength
						: 0.0;
					return FMath::Lerp(InPoints[Index - 1], InPoints[Index], Alpha);
				}
			}

			return InPoints.Last();
		}

		/** Largest pairwise distance in a sample set. Taken at one station this IS the group's lateral
		 *  spread, and its collapse is the defect being measured. */
		static double MaxPairwiseDistance(const TArray<FVector>& InPoints, int32& OutA, int32& OutB)
		{
			double Worst = 0.0;
			OutA = INDEX_NONE;
			OutB = INDEX_NONE;

			for (int32 I = 0; I < InPoints.Num(); ++I)
			{
				for (int32 J = I + 1; J < InPoints.Num(); ++J)
				{
					const double D = FVector::Dist(InPoints[I], InPoints[J]);
					if (D > Worst)
					{
						Worst = D;
						OutA = I;
						OutB = J;
					}
				}
			}

			return Worst;
		}

		/** The pairwise shared-waypoint census — whether independently-solved routes funnel through one
		 *  vertex, answered in the paths themselves rather than in a rendering of them. */
		static void ReportSharedWaypoints(const TArray<FGroupAgent>& InAgents, double InToleranceCm)
		{
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("--- shared-waypoint census (tolerance %.1fcm) ---"), InToleranceCm);

			int32 TotalShared = 0;
			double Tightest = TNumericLimits<double>::Max();
			FVector TightestAt = FVector::ZeroVector;

			for (int32 I = 0; I < InAgents.Num(); ++I)
			{
				if (!InAgents[I].bSolved)
				{
					continue;
				}

				for (int32 J = I + 1; J < InAgents.Num(); ++J)
				{
					if (!InAgents[J].bSolved)
					{
						continue;
					}

					int32 PairShared = 0;
					for (const FVector& Waypoint : InAgents[I].Path.WaypointsUE)
					{
						double Nearest = TNumericLimits<double>::Max();
						FVector NearestPoint = FVector::ZeroVector;

						for (const FVector& Other : InAgents[J].Path.WaypointsUE)
						{
							const double D = FVector::Dist(Waypoint, Other);
							if (D < Nearest)
							{
								Nearest = D;
								NearestPoint = Other;
							}
						}

						if (Nearest <= InToleranceCm)
						{
							++PairShared;
							++TotalShared;
							UE_LOG(LogTheatreNavGroup, Log,
								TEXT("    [%d]~[%d] %.1fcm apart at %s"),
								I, J, Nearest, *Waypoint.ToCompactString());
						}

						if (Nearest < Tightest)
						{
							Tightest = Nearest;
							TightestAt = (Waypoint + NearestPoint) * 0.5;
						}
					}

					UE_LOG(LogTheatreNavGroup, Log,
						TEXT("  characters %d and %d: %d shared waypoint(s)"), I, J, PairShared);
				}
			}

			if (TotalShared > 0)
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  CONVERGENCE: %d shared waypoint(s); tightest %.1fcm near %s.\n")
					TEXT("  This is the single-file defect in the SOLVE — before any driving, animation ")
					TEXT("or motion matching. It is what ADR 35 D2 and the formation offset exist to ")
					TEXT("fix, and neither is built in this binary."),
					TotalShared, Tightest, *TightestAt.ToCompactString());
			}
			else
			{
				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  No shared waypoints within tolerance. Either the corner is not taut for ")
					TEXT("these marks, or the tolerance is too tight — read the spread profile below ")
					TEXT("before concluding the paths stay apart."));
			}
		}

		/** The spread profile, in BOTH parameterisations, because they answer different questions.
		 *
		 *  NORMALISED arc length models "everyone arrives together": each character sits at the same
		 *  FRACTION of their own route. It isolates the geometric formation from timing.
		 *
		 *  ABSOLUTE arc length models "everyone walks at the same speed": each sits at the same DISTANCE
		 *  travelled. The gap between the two profiles IS the formation shear that unequal path lengths
		 *  produce, and it is precisely why ADR 35 D7's speed profile needs a per-character term.
		 *  Measuring it here costs nothing and settles it without building D7. */
		static void ReportSpreadProfile(const TArray<FGroupAgent>& InAgents, int32 InStations)
		{
			TArray<const FGroupAgent*> Solved;
			for (const FGroupAgent& Agent : InAgents)
			{
				if (Agent.bSolved)
				{
					Solved.Add(&Agent);
				}
			}

			if (Solved.Num() < 2)
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  spread profile skipped: fewer than two characters solved."));
				return;
			}

			TArray<TArray<double>> Arcs;
			Arcs.SetNum(Solved.Num());
			double ShortestLength = TNumericLimits<double>::Max();

			for (int32 Index = 0; Index < Solved.Num(); ++Index)
			{
				BuildArcTable(Solved[Index]->Path.WaypointsUE, Arcs[Index]);
				ShortestLength = FMath::Min(ShortestLength, Arcs[Index].Last());
			}

			const int32 Stations = FMath::Max(3, InStations);

			for (int32 Mode = 0; Mode < 2; ++Mode)
			{
				const bool bNormalised = (Mode == 0);

				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("--- spread profile, %s arc length ---"),
					bNormalised ? TEXT("NORMALISED (arrive together)") : TEXT("ABSOLUTE (equal speed)"));

				double MinSpread = TNumericLimits<double>::Max();
				double MinSpreadAt = 0.0;
				FVector MinSpreadWhere = FVector::ZeroVector;
				double StartSpread = 0.0;
				double EndSpread = 0.0;

				double MinCross = TNumericLimits<double>::Max();
				double MinCrossAt = 0.0;
				FVector MinCrossWhere = FVector::ZeroVector;
				double StartCross = 0.0;
				double EndCross = 0.0;

				for (int32 Station = 0; Station < Stations; ++Station)
				{
					const double T = static_cast<double>(Station) / static_cast<double>(Stations - 1);

					TArray<FVector> Samples;
					Samples.Reserve(Solved.Num());

					for (int32 Index = 0; Index < Solved.Num(); ++Index)
					{
						const double Distance = bNormalised ? T * Arcs[Index].Last() : T * ShortestLength;
						Samples.Add(SampleAtArc(Solved[Index]->Path.WaypointsUE, Arcs[Index], Distance));
					}

					int32 WorstA = INDEX_NONE;
					int32 WorstB = INDEX_NONE;
					const double Spread = MaxPairwiseDistance(Samples, WorstA, WorstB);

					// CROSS-TRACK IS THE NUMBER THAT MATTERS, and total spread alone is actively
					// misleading here. Measured 2026-09-21 on bb3 sq02: at the corner all three paths
					// were IDENTICAL — twelve shared waypoints, every one 0.0cm apart — yet the
					// spread read 77.3cm, because the characters were strung out ALONG the one shared
					// line at different arc lengths. Perfect single file, reported as 77cm of
					// "formation".
					//
					// Worse for the job this instrument exists to do: three characters walking in file
					// 324cm apart and three walking abreast 324cm apart produce the SAME total spread.
					// So total spread cannot distinguish the defect from the fix, and could not have
					// been used to show the formation work had worked.
					//
					// Decomposed against the path tangent: CROSS-track is the formation width, ALONG
					// -track is the file length. The fix succeeds when cross-track stays near its
					// starting value through the corner. Total spread is kept only for continuity with
					// the runs already recorded.
					const double TangentProbeCm = 10.0;
					const double BaseDistance = bNormalised ? T * Arcs[0].Last() : T * ShortestLength;
					const FVector TangentA = SampleAtArc(Solved[0]->Path.WaypointsUE, Arcs[0],
						FMath::Max(0.0, BaseDistance - TangentProbeCm));
					const FVector TangentB = SampleAtArc(Solved[0]->Path.WaypointsUE, Arcs[0],
						BaseDistance + TangentProbeCm);

					FVector Tangent = TangentB - TangentA;
					Tangent.Z = 0.0;
					if (!Tangent.Normalize())
					{
						// Degenerate only at a station where the reference path does not advance.
						// Falling back to +X would silently rotate the decomposition, so report zero
						// rather than a confidently wrong split.
						Tangent = FVector::ZeroVector;
					}

					double CrossSpread = 0.0;
					double AlongSpread = 0.0;
					if (!Tangent.IsNearlyZero())
					{
						const FVector Normal(-Tangent.Y, Tangent.X, 0.0);
						for (int32 I = 0; I < Samples.Num(); ++I)
						{
							for (int32 J = I + 1; J < Samples.Num(); ++J)
							{
								FVector Offset = Samples[J] - Samples[I];
								Offset.Z = 0.0;
								CrossSpread = FMath::Max(CrossSpread, FMath::Abs(Offset | Normal));
								AlongSpread = FMath::Max(AlongSpread, FMath::Abs(Offset | Tangent));
							}
						}
					}

					if (Station == 0)
					{
						StartSpread = Spread;
						StartCross = CrossSpread;
					}
					if (Station == Stations - 1)
					{
						EndSpread = Spread;
						EndCross = CrossSpread;
					}
					if (Spread < MinSpread)
					{
						MinSpread = Spread;
						MinSpreadAt = T;
						MinSpreadWhere = Samples[0];
					}
					if (CrossSpread < MinCross)
					{
						MinCross = CrossSpread;
						MinCrossAt = T;
						MinCrossWhere = Samples[0];
					}

					UE_LOG(LogTheatreNavGroup, Log,
						TEXT("    t=%.2f  cross=%7.1fcm  along=%7.1fcm  spread=%7.1fcm  (widest pair %d-%d)  character 0 at %s"),
						T, CrossSpread, AlongSpread, Spread, WorstA, WorstB, *Samples[0].ToCompactString());
				}

				// The CROSS-track collapse ratio is the headline, and the acceptance criterion for the
				// formation work: a group that starts 324cm wide and rounds a corner at 0cm of
				// cross-track has not "drifted", it has filed. Total spread is printed beside it only
				// so runs recorded before this decomposition existed remain comparable.
				const double CrossRatio = (StartCross > UE_KINDA_SMALL_NUMBER) ? (MinCross / StartCross) : 0.0;
				const double Ratio = (StartSpread > UE_KINDA_SMALL_NUMBER) ? (MinSpread / StartSpread) : 0.0;

				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  CROSS-TRACK: start=%.1fcm  narrowest=%.1fcm at t=%.2f (%s)  end=%.1fcm  ")
					TEXT("narrowest is %.0f%% of start  <-- THE FORMATION NUMBER"),
					StartCross, MinCross, MinCrossAt, *MinCrossWhere.ToCompactString(),
					EndCross, CrossRatio * 100.0);

				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  total spread: start=%.1fcm  narrowest=%.1fcm at t=%.2f (%s)  end=%.1fcm  ")
					TEXT("narrowest is %.0f%% of start  (kept for continuity; cannot tell abreast from file)"),
					StartSpread, MinSpread, MinSpreadAt, *MinSpreadWhere.ToCompactString(),
					EndSpread, Ratio * 100.0);
			}
		}
	}


	void RunNavGroupAdd(const TArray<FString>& Args)
	{
		using namespace Private;

		FGroupAgent Agent;
		if (!ParseVector(Args, 0, Agent.StartUE) || !ParseVector(Args, 3, Agent.GoalUE))
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavGroupAdd <sx> <sy> <sz> <gx> <gy> <gz>\n")
				TEXT("  Both points are UE world space, cm. Call once per character, in the order you ")
				TEXT("want them indexed in the report."));
			return;
		}

		GRoster.Add(Agent);

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavGroupAdd: character %d  start=%s  goal=%s  (%.0fcm apart)"),
			GRoster.Num() - 1, *Agent.StartUE.ToCompactString(), *Agent.GoalUE.ToCompactString(),
			FVector::Dist(Agent.StartUE, Agent.GoalUE));
	}


	void RunNavGroupClear(const TArray<FString>& Args)
	{
		const int32 Was = Private::GRoster.Num();
		Private::GRoster.Reset();

		UE_LOG(LogTheatreNavGroup, Log, TEXT("Theatre.NavGroupClear: dropped %d character(s)."), Was);
	}


	void RunNavGroupList(const TArray<FString>& Args)
	{
		using namespace Private;

		if (GRoster.Num() == 0)
		{
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("Theatre.NavGroupList: roster is empty. Add characters with Theatre.NavGroupAdd."));
			return;
		}

		UE_LOG(LogTheatreNavGroup, Log, TEXT("Theatre.NavGroupList: %d character(s)"), GRoster.Num());

		for (int32 Index = 0; Index < GRoster.Num(); ++Index)
		{
			UE_LOG(LogTheatreNavGroup, Log, TEXT("  [%d] start=%s  goal=%s  %s"),
				Index,
				*GRoster[Index].StartUE.ToCompactString(),
				*GRoster[Index].GoalUE.ToCompactString(),
				GRoster[Index].bSolved
					? *FString::Printf(TEXT("solved: %d waypoints, %.0fcm"),
						GRoster[Index].Path.WaypointsUE.Num(), GRoster[Index].Path.GetPathLengthCm())
					: TEXT("unsolved"));
		}

		// The authored spread, logged before any solve, because it is the denominator of every collapse
		// ratio the solve prints and it is worth confirming it matches what was placed on the stage.
		if (GRoster.Num() >= 2)
		{
			TArray<FVector> Starts;
			TArray<FVector> Goals;
			for (const FGroupAgent& Agent : GRoster)
			{
				Starts.Add(Agent.StartUE);
				Goals.Add(Agent.GoalUE);
			}

			int32 A = INDEX_NONE;
			int32 B = INDEX_NONE;
			const double StartSpread = MaxPairwiseDistance(Starts, A, B);
			const double GoalSpread = MaxPairwiseDistance(Goals, A, B);

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  authored spread: %.1fcm across the start marks, %.1fcm across the goal marks"),
				StartSpread, GoalSpread);
		}
	}


	namespace Private
	{
		// ---------------------------------------------------------------------------------------
		// Mark authoring from the console.
		//
		// Theatre.exe is a stripped editor shell with no Place Actors panel and no asset browser, so
		// "drag one into the viewport" is not available. These commands are the whole authoring
		// surface for marks, which makes two things non-negotiable:
		//
		//   - ADD IS CREATE-OR-UPDATE. Re-running it with new coordinates must move the existing mark,
		//     never leave a second one behind. A duplicate is invisible in a shell with no outliner,
		//     and Theatre.NavGroupFromWorld would then refuse the whole roster with a message about a
		//     mark the user cannot see.
		//   - LIST PRINTS ITS OWN INPUT BACK. The actors are transient and die with the process. A
		//     placement arrived at by feel and then lost is a measurement that cannot be repeated,
		//     so the list emits copy-pasteable NavMarkAdd lines: paste them into a text file and the
		//     placement is reproducible without saving a level.
		// ---------------------------------------------------------------------------------------

		static bool ParseRole(const FString& InText, ETheatreNavMarkRole& OutRole)
		{
			if (InText.Equals(TEXT("start"), ESearchCase::IgnoreCase)
				|| InText.Equals(TEXT("s"), ESearchCase::IgnoreCase))
			{
				OutRole = ETheatreNavMarkRole::Start;
				return true;
			}
			if (InText.Equals(TEXT("goal"), ESearchCase::IgnoreCase)
				|| InText.Equals(TEXT("g"), ESearchCase::IgnoreCase)
				|| InText.Equals(TEXT("end"), ESearchCase::IgnoreCase))
			{
				OutRole = ETheatreNavMarkRole::Goal;
				return true;
			}
			return false;
		}

		static const TCHAR* RoleToString(ETheatreNavMarkRole InRole)
		{
			return InRole == ETheatreNavMarkRole::Start ? TEXT("start") : TEXT("goal");
		}

		static ATheatreNavMark* FindMark(UWorld* InWorld, int32 InIndex, ETheatreNavMarkRole InRole)
		{
			for (TActorIterator<ATheatreNavMark> It(InWorld); It; ++It)
			{
				ATheatreNavMark* Mark = *It;
				if (Mark && Mark->CharacterIndex == InIndex && Mark->MarkRole == InRole)
				{
					return Mark;
				}
			}
			return nullptr;
		}

		/** Creates the mark if absent, moves it if present. Returns null only on a spawn failure. */
		static ATheatreNavMark* PlaceMark(
			UWorld* InWorld, int32 InIndex, ETheatreNavMarkRole InRole, const FVector& InLocation,
			bool& bOutCreated)
		{
			bOutCreated = false;

			if (ATheatreNavMark* Existing = FindMark(InWorld, InIndex, InRole))
			{
				Existing->SetActorLocation(InLocation);
				return Existing;
			}

			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

			ATheatreNavMark* Mark = InWorld->SpawnActor<ATheatreNavMark>(
				ATheatreNavMark::StaticClass(), InLocation, FRotator::ZeroRotator, SpawnParams);

			if (!Mark)
			{
				return nullptr;
			}

			Mark->CharacterIndex = InIndex;
			Mark->MarkRole = InRole;

#if WITH_EDITOR
			Mark->SetActorLabel(FString::Printf(TEXT("NavMark_%d_%s"), InIndex, RoleToString(InRole)));
#endif

			bOutCreated = true;
			return Mark;
		}
	}


	void RunNavMarkAdd(const TArray<FString>& Args)
	{
		using namespace Private;

		ETheatreNavMarkRole Role = ETheatreNavMarkRole::Start;
		FVector Location = FVector::ZeroVector;

		if (!Args.IsValidIndex(1) || !ParseRole(Args[1], Role) || !ParseVector(Args, 2, Location))
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavMarkAdd <characterIndex> <start|goal> <x> <y> <z>\n")
				TEXT("  UE world cm. Re-running with new coordinates MOVES the existing mark rather ")
				TEXT("than adding a second one."));
			return;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkAdd: no editor world."));
			return;
		}

		const int32 Index = FCString::Atoi(*Args[0]);
		if (Index < 0)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkAdd: characterIndex must be >= 0."));
			return;
		}

		bool bCreated = false;
		ATheatreNavMark* Mark = PlaceMark(World, Index, Role, Location, bCreated);
		if (!Mark)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkAdd: failed to spawn the mark actor."));
			return;
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavMarkAdd: %s character %d %s at %s"),
			bCreated ? TEXT("created") : TEXT("MOVED existing"),
			Index, RoleToString(Role), *Location.ToCompactString());
	}


	void RunNavMarkFromPrim(const TArray<FString>& Args)
	{
		using namespace Private;

		ETheatreNavMarkRole Role = ETheatreNavMarkRole::Start;

		if (!Args.IsValidIndex(2) || !ParseRole(Args[1], Role))
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavMarkFromPrim <characterIndex> <start|goal> <primPath> [dx] [dy] [dz]\n")
				TEXT("  Places the mark at the prim's generated component location, plus an optional ")
				TEXT("offset in UE cm. This is how you put a start mark exactly where a character ")
				TEXT("already stands without reading coordinates out of the USD by hand."));
			return;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkFromPrim: no editor world."));
			return;
		}

		AUsdStageActor* StageActor = nullptr;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			StageActor = *It;
			break;
		}

		if (!StageActor)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavMarkFromPrim: no AUsdStageActor in the world — nothing to resolve a ")
				TEXT("prim path against."));
			return;
		}

		const FString PrimPath = Args[2];

		// GetGeneratedComponent, not GetGeneratedAssets: the latter returns shared assets, this
		// returns the scene component actually placed for that prim, which is the thing with a world
		// transform. Same API UTheatreShots uses to resolve a camera prim.
		USceneComponent* Component = StageActor->GetGeneratedComponent(PrimPath);
		if (!Component)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavMarkFromPrim: no generated component for '%s'. Check the path, and ")
				TEXT("check the prim's payload is loaded — an unloaded payload generates nothing."),
				*PrimPath);
			return;
		}

		FVector Offset = FVector::ZeroVector;
		ParseVector(Args, 3, Offset); // Optional; leaves zero when absent or short.

		const FVector Location = Component->GetComponentLocation() + Offset;
		const int32 Index = FCString::Atoi(*Args[0]);

		bool bCreated = false;
		ATheatreNavMark* Mark = PlaceMark(World, Index, Role, Location, bCreated);
		if (!Mark)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkFromPrim: failed to spawn the mark actor."));
			return;
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavMarkFromPrim: %s character %d %s at %s (prim '%s' + offset %s)"),
			bCreated ? TEXT("created") : TEXT("MOVED existing"),
			Index, RoleToString(Role), *Location.ToCompactString(), *PrimPath, *Offset.ToCompactString());
	}


	void RunNavMarkNudge(const TArray<FString>& Args)
	{
		using namespace Private;

		ETheatreNavMarkRole Role = ETheatreNavMarkRole::Start;
		FVector Delta = FVector::ZeroVector;

		if (!Args.IsValidIndex(1) || !ParseRole(Args[1], Role) || !ParseVector(Args, 2, Delta))
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavMarkNudge <characterIndex> <start|goal> <dx> <dy> <dz>\n")
				TEXT("  Relative move in UE cm, for adjusting a mark by feel without retyping its ")
				TEXT("absolute position."));
			return;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkNudge: no editor world."));
			return;
		}

		const int32 Index = FCString::Atoi(*Args[0]);
		ATheatreNavMark* Mark = FindMark(World, Index, Role);
		if (!Mark)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavMarkNudge: no %s mark for character %d."), RoleToString(Role), Index);
			return;
		}

		const FVector Was = Mark->GetActorLocation();
		Mark->SetActorLocation(Was + Delta);

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavMarkNudge: character %d %s  %s -> %s"),
			Index, RoleToString(Role), *Was.ToCompactString(), *Mark->GetActorLocation().ToCompactString());
	}


	void RunNavMarkList(const TArray<FString>& Args)
	{
		using namespace Private;

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkList: no editor world."));
			return;
		}

		TArray<ATheatreNavMark*> Marks;
		for (TActorIterator<ATheatreNavMark> It(World); It; ++It)
		{
			if (*It)
			{
				Marks.Add(*It);
			}
		}

		if (Marks.Num() == 0)
		{
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("Theatre.NavMarkList: no marks in the world. Create them with Theatre.NavMarkAdd ")
				TEXT("or Theatre.NavMarkFromPrim."));
			return;
		}

		Marks.Sort([](const ATheatreNavMark& A, const ATheatreNavMark& B)
		{
			if (A.CharacterIndex != B.CharacterIndex)
			{
				return A.CharacterIndex < B.CharacterIndex;
			}
			return A.MarkRole < B.MarkRole;
		});

		// Echoed as commands, not as a table. These actors are transient and die with the process; a
		// placement arrived at by nudging and then lost cannot be reproduced by eye, and a formation
		// measurement whose marks moved between runs is comparing two different questions.
		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavMarkList: %d mark(s). Copy the lines below to replay this placement:"),
			Marks.Num());

		for (const ATheatreNavMark* Mark : Marks)
		{
			const FVector Location = Mark->GetActorLocation();
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  Theatre.NavMarkAdd %d %s %.2f %.2f %.2f%s"),
				Mark->CharacterIndex, RoleToString(Mark->MarkRole),
				Location.X, Location.Y, Location.Z,
				Mark->bEnabled ? TEXT("") : TEXT("      (DISABLED - ignored by NavGroupFromWorld)"));
		}
	}


	void RunNavMarkClear(const TArray<FString>& Args)
	{
		using namespace Private;

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavMarkClear: no editor world."));
			return;
		}

		TArray<ATheatreNavMark*> Marks;
		for (TActorIterator<ATheatreNavMark> It(World); It; ++It)
		{
			if (*It)
			{
				Marks.Add(*It);
			}
		}

		for (ATheatreNavMark* Mark : Marks)
		{
			World->DestroyActor(Mark);
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavMarkClear: destroyed %d mark(s). The roster is NOT cleared — ")
			TEXT("Theatre.NavGroupClear does that."),
			Marks.Num());
	}


	namespace Private
	{
		// =======================================================================================
		// Group drive — N characters on the road AT THE SAME TIME.
		//
		// WHY THIS IS SEPARATE FROM Theatre.NavDrive RATHER THAN A REFACTOR OF IT.
		// NavDrive holds one FActiveDrive singleton, one ticker and one OnRequestFinished handle,
		// and it is the ratified answer to ADR 32 D4's "does RequestMove drive a bare polyline".
		// Widening it to N would touch every reference in a file whose result is already banked,
		// in a tree no agent is allowed to compile. The setup sequence below is therefore copied
		// from it DELIBERATELY AND VERBATIM — spawn lift, NavAgentProps, collider extent,
		// DispatchBeginPlay, bare FNavigationPath with an explicit null base, FAIMoveRequest with
		// pathfinding and goal projection off.
		//
		// THE COST, STATED: two copies of that sequence can drift. If a group drive and a single
		// NavDrive of the same character ever disagree, this duplication is the first suspect and
		// consolidating them is the fix. Accepted here only because a broken build costs the lead
		// a cycle and this file cannot be compile-checked before they run it.
		//
		// The instrument differs too, which is the other half of the justification: NavDrive logs
		// one actor's status transitions, this logs the GROUP's cross-track width over time. That
		// is a different measurement, not the same one repeated.
		// =======================================================================================

		struct FGroupDriveAgent
		{
			TWeakObjectPtr<ATheatreActor> Actor;
			TWeakObjectPtr<UTheatrePathFollowingComponent> PathFollow;
			FNavPathSharedPtr Path;
			FDelegateHandle FinishedHandle;

			/** The planned route. Kept separately from Trace because the cross/along split is measured
			 *  against where the character was SUPPOSED to go: at t=0 the trace is a single point and
			 *  has no tangent at all, and deriving direction from two samples of travel would report
			 *  zero cross-track for a group that has not started moving — indistinguishable from a
			 *  group in perfect single file. */
			TArray<FVector> Planned;

			TArray<FVector> Trace;
			FVector GoalUE = FVector::ZeroVector;
			int32 Index = 0;
			bool bFinished = false;
		};

		static TArray<FGroupDriveAgent> GDriveAgents;
		static FTSTicker::FDelegateHandle GGroupTicker;
		static double GGroupStartSeconds = 0.0;
		static double GGroupLastLogSeconds = 0.0;
		static bool GGroupActive = false;

		/** Direction of the polyline segment nearest InPosition, flattened to XY.
		 *
		 *  Used instead of a finite difference on the actor's own motion because a character that has
		 *  stopped — reached, stuck, or not yet started — has no velocity, and a zero tangent would
		 *  silently collapse the cross/along split to zero exactly when something has gone wrong and
		 *  the split is most worth reading. */
		static FVector TangentNearest(const TArray<FVector>& InPoints, const FVector& InPosition)
		{
			double Best = TNumericLimits<double>::Max();
			FVector BestDir = FVector::ZeroVector;

			for (int32 Index = 1; Index < InPoints.Num(); ++Index)
			{
				const FVector A = InPoints[Index - 1];
				const FVector B = InPoints[Index];
				FVector Segment = B - A;
				Segment.Z = 0.0;

				const double LengthSq = Segment.SizeSquared();
				if (LengthSq <= UE_KINDA_SMALL_NUMBER)
				{
					continue;
				}

				FVector ToPos = InPosition - A;
				ToPos.Z = 0.0;
				const double Alpha = FMath::Clamp((ToPos | Segment) / LengthSq, 0.0, 1.0);
				const FVector Closest = A + Segment * Alpha;

				const double D = FVector::DistSquared2D(InPosition, Closest);
				if (D < Best)
				{
					Best = D;
					BestDir = Segment.GetSafeNormal();
				}
			}

			return BestDir;
		}

		static void FinishGroupDrive(const TCHAR* InWhy);

		/** Logs one formation sample: where each character is, and the group's cross/along split. */
		static void LogFormationSample(double InElapsedSeconds)
		{
			TArray<FVector> Positions;
			for (const FGroupDriveAgent& Agent : GDriveAgents)
			{
				if (const ATheatreActor* Actor = Agent.Actor.Get())
				{
					Positions.Add(Actor->GetActorLocation());
				}
			}

			if (Positions.Num() < 2 || GDriveAgents.Num() == 0)
			{
				return;
			}

			FVector Centroid = FVector::ZeroVector;
			for (const FVector& P : Positions)
			{
				Centroid += P;
			}
			Centroid /= static_cast<double>(Positions.Num());

			const FVector Tangent = TangentNearest(GDriveAgents[0].Planned, Centroid);

			int32 WorstA = INDEX_NONE;
			int32 WorstB = INDEX_NONE;
			const double Spread = MaxPairwiseDistance(Positions, WorstA, WorstB);

			double Cross = 0.0;
			double Along = 0.0;
			if (!Tangent.IsNearlyZero())
			{
				const FVector Normal(-Tangent.Y, Tangent.X, 0.0);
				for (int32 I = 0; I < Positions.Num(); ++I)
				{
					for (int32 J = I + 1; J < Positions.Num(); ++J)
					{
						FVector Offset = Positions[J] - Positions[I];
						Offset.Z = 0.0;
						Cross = FMath::Max(Cross, FMath::Abs(Offset | Normal));
						Along = FMath::Max(Along, FMath::Abs(Offset | Tangent));
					}
				}
			}

			FString Where;
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				Where += FString::Printf(TEXT("  [%d]%s"), Index, *Positions[Index].ToCompactString());
			}

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  t=%5.2fs  cross=%7.1fcm  along=%7.1fcm  spread=%7.1fcm (pair %d-%d)%s"),
				InElapsedSeconds, Cross, Along, Spread, WorstA, WorstB, *Where);
		}

		static void FinishGroupDrive(const TCHAR* InWhy)
		{
			if (!GGroupActive)
			{
				return;
			}

			GGroupActive = false;

			if (GGroupTicker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(GGroupTicker);
				GGroupTicker.Reset();
			}

			for (FGroupDriveAgent& Agent : GDriveAgents)
			{
				if (UTheatrePathFollowingComponent* PF = Agent.PathFollow.Get())
				{
					if (Agent.FinishedHandle.IsValid())
					{
						PF->OnRequestFinished.Remove(Agent.FinishedHandle);
						Agent.FinishedHandle.Reset();
					}
				}
			}

			const double Elapsed = FPlatformTime::Seconds() - GGroupStartSeconds;
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("=== NavGroupDrive END (%s) after %.2fs ==="), InWhy, Elapsed);

			// Re-read rather than captured: this runs from a ticker or an abort, not from the command
			// that set up the drive, so the command's locals are long gone.
			const double AgentHeightCm = ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0);

			// Per-character mark accuracy, 2D, against A5's 5.0cm acceptance. Reported per character
			// rather than as a group mean: a mean hides one character stopping short, which is exactly
			// the failure a formation change could introduce.
			for (const FGroupDriveAgent& Agent : GDriveAgents)
			{
				const ATheatreActor* Actor = Agent.Actor.Get();
				if (!Actor)
				{
					UE_LOG(LogTheatreNavGroup, Warning,
						TEXT("  [%d] actor was destroyed before the drive ended."), Agent.Index);
					continue;
				}

				// BOTH components, because 2D alone passed a character standing on another's head.
				// On the 2026-09-21 run character 2 reported 5.0cm against a 5.0cm acceptance while
				// sitting at Z=269.5 — 180cm above its mark. A mark check that cannot see that is not
				// a mark check.
				const FVector Where = Actor->GetActorLocation();
				const double MarkErrorCm = FVector::Dist2D(Where, Agent.GoalUE);

				// The actor's origin is its collider CENTRE, AgentHeight/2 above the feet, so the
				// vertical comparison has to undo that lift or every pass reads as a half-height miss.
				const double FeetZ = Where.Z - AgentHeightCm * 0.5;
				const double VerticalErrorCm = FeetZ - Agent.GoalUE.Z;

				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  [%d] MARK (feet, 2D): %.1fcm vs 5.0cm acceptance   vertical: %+.1fcm%s   traced %d samples"),
					Agent.Index, MarkErrorCm, VerticalErrorCm,
					FMath::Abs(VerticalErrorCm) > 20.0 ? TEXT("  <-- OFF THE GROUND") : TEXT(""),
					Agent.Trace.Num());
			}

			// Traces to OBJ, one ribbon per character, same stem convention as the solve. ADR 33 D7:
			// the file is the instrument, not the viewport.
			const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
			const FString Stem = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectSavedDir() / TEXT("TheatreNav") / FString::Printf(TEXT("groupdrive-%s"), *Stamp));

			for (const FGroupDriveAgent& Agent : GDriveAgents)
			{
				if (Agent.Trace.Num() < 2)
				{
					continue;
				}

				const FString TracePath = Stem + FString::Printf(TEXT("-trace%d.obj"), Agent.Index);
				if (TheatreNavObjDump::WritePathRibbon(
						Agent.Trace, /*InWidthCm=*/8.0 + 3.0 * Agent.Index,
						/*InZOffsetCm=*/12.0 + 2.0 * Agent.Index, TracePath))
				{
					UE_LOG(LogTheatreNavGroup, Log,
						TEXT("  Wrote trace OBJ [%d]: %s"), Agent.Index, *TracePath);
				}
			}
		}
	}


	void AbortGroupDrive()
	{
		using namespace Private;

		if (!GGroupActive)
		{
			UE_LOG(LogTheatreNavGroup, Log, TEXT("Theatre.NavGroupDrive.Abort: no drive in flight."));
			return;
		}

		for (FGroupDriveAgent& Agent : GDriveAgents)
		{
			if (UTheatrePathFollowingComponent* PF = Agent.PathFollow.Get())
			{
				PF->AbortMove(*PF, FPathFollowingResultFlags::UserAbort);
			}
		}

		FinishGroupDrive(TEXT("aborted"));
	}


	void RunNavGroupDrive(const TArray<FString>& Args)
	{
		using namespace Private;

		if (GGroupActive)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupDrive: a drive is already in flight. Run ")
				TEXT("Theatre.NavGroupDrive.Abort first — a second drive is refused, not queued, ")
				TEXT("because two sets of actors on one road measures neither."));
			return;
		}

		int32 SolvedCount = 0;
		for (const FGroupAgent& Member : GRoster)
		{
			if (Member.bSolved)
			{
				++SolvedCount;
			}
		}

		if (SolvedCount < 2)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupDrive: need at least 2 solved characters; the roster has %d. ")
				TEXT("Run Theatre.NavGroupSolve first."),
				SolvedCount);
			return;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavGroupDrive: no editor world."));
			return;
		}

		const float AcceptanceRadiusCm = Args.IsValidIndex(0) ? FCString::Atof(*Args[0]) : 5.0f;

		const float AgentRadiusCm = static_cast<float>(ReadFloatCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 0.0));
		const float AgentHeightCm = static_cast<float>(ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0));
		const float AgentMaxClimbCm = static_cast<float>(ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0));

		if (AgentRadiusCm <= 0.0f || AgentHeightCm <= 0.0f)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupDrive: Theatre.Nav.AgentRadiusCm / AgentHeightCm are not set. ")
				TEXT("They must be the SAME values the navmesh was built with."));
			return;
		}

		// Destroy any actors a previous drive left standing. Create-or-replace, matching
		// Theatre.NavMarkAdd: in a shell with no outliner, a second set of proxies from a re-run is
		// invisible until it shows up as a nonsense formation number.
		for (FGroupDriveAgent& Old : GDriveAgents)
		{
			if (ATheatreActor* Actor = Old.Actor.Get())
			{
				World->DestroyActor(Actor);
			}
		}
		GDriveAgents.Reset();

		// PACE THE GROUP TO ITS LONGEST PATH — ADR 35 D7's speed-profile term.
		//
		// Everyone walking at the same speed on paths of DIFFERENT LENGTH strings the group into a
		// queue, and the formation work made this strictly worse: spreading the characters laterally
		// is exactly what makes the outer one's arc longer. Measured on bb3 sq02 — along-track shear
		// peaked at 456cm before the formation work and 806cm after it, with two characters standing
		// on their marks for ~5 seconds while the third walked in. On camera the shear reads louder
		// than the width it bought, so without this the feature is a net loss.
		//
		// The geometry was designed against the NORMALISED profile — each character at the same
		// FRACTION of its own route — so the drive has to realise that: scale each speed by its path
		// length and they arrive together. This is the simplest correct form of D7's speed profile;
		// the motion-matching predictor will need the same quantity expressed as a time-parameterised
		// trajectory.
		double LongestPathCm = 0.0;
		for (const FGroupAgent& Member : GRoster)
		{
			if (Member.bSolved)
			{
				LongestPathCm = FMath::Max(LongestPathCm, Member.Path.GetPathLengthCm());
			}
		}

		const bool bPaceToSlowest = ReadIntCVar(TEXT("Theatre.Nav.Group.PaceToSlowest"), 1) != 0;

		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("=== NavGroupDrive BEGIN characters=%d acceptance=%.1fcm pacing=%s longest=%.0fcm ==="),
			SolvedCount, AcceptanceRadiusCm,
			bPaceToSlowest ? TEXT("arrive-together") : TEXT("equal-speed"), LongestPathCm);

		for (int32 Index = 0; Index < GRoster.Num(); ++Index)
		{
			const FGroupAgent& Member = GRoster[Index];
			if (!Member.bSolved)
			{
				continue;
			}

			const FVector StartUE = Member.Path.WaypointsUE[0];

			// SPAWN HEIGHT. StartUE is a path waypoint, which sits on the navmesh at FEET height, and
			// ATheatreActor's root is its collider. Spawning at StartUE would bury the feet
			// AgentHeight/2 below the walkable surface and the driver would spend the run climbing out.
			// Same lift, same reason, as TheatreNavDrive.
			const FVector SpawnLocation = StartUE + FVector(0.0, 0.0, AgentHeightCm * 0.5);

			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

			ATheatreActor* Actor = World->SpawnActor<ATheatreActor>(
				ATheatreActor::StaticClass(), SpawnLocation, FRotator::ZeroRotator, SpawnParams);

			if (!Actor)
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  [%d] failed to spawn ATheatreActor — skipped."), Index);
				continue;
			}

#if WITH_EDITOR
			Actor->SetActorLabel(FString::Printf(TEXT("NavGroupProxy_%d"), Index));
#endif

			UTheatreNavDriverComponent* NavDriver = Actor->GetComponentByClass<UTheatreNavDriverComponent>();
			if (!NavDriver)
			{
				World->DestroyActor(Actor);
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  [%d] ATheatreActor has no UTheatreNavDriverComponent — nothing implements ")
					TEXT("INavMovementInterface, so PathFollowing has nothing to bind to. Skipped."),
					Index);
				continue;
			}

			// ADR 32 D6: the constructor hard-codes 50/50/20, and AgentHeight=50 is wrong by ~3x for a
			// biped. Driving a differently sized agent than the corridor was eroded for produces
			// wall-clipping that gets blamed on the path.
			NavDriver->NavAgentProps.AgentRadius = AgentRadiusCm;
			NavDriver->NavAgentProps.AgentHeight = AgentHeightCm;
			NavDriver->NavAgentProps.AgentStepHeight = (AgentMaxClimbCm >= 0.0f) ? AgentMaxClimbCm : 35.0f;

			if (bPaceToSlowest && LongestPathCm > UE_KINDA_SMALL_NUMBER)
			{
				// Floor the ratio: a character with a very short path should still walk, not creep.
				// A group whose paths differ by more than 4x is not a formation anyway, and clamping
				// here keeps a degenerate case from producing a character that never visibly moves.
				const double Ratio = FMath::Clamp(
					Member.Path.GetPathLengthCm() / LongestPathCm, 0.25, 1.0);

				const float BaseSpeed = NavDriver->MaxSpeedCmS;
				NavDriver->MaxSpeedCmS = static_cast<float>(BaseSpeed * Ratio);

				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  [%d] paced: %.0fcm of %.0fcm -> %.0f cm/s (was %.0f)"),
					Index, Member.Path.GetPathLengthCm(), LongestPathCm,
					NavDriver->MaxSpeedCmS, BaseSpeed);
			}

			if (UBoxComponent* Collider = Actor->GetCollider())
			{
				Collider->SetBoxExtent(FVector(AgentRadiusCm, AgentRadiusCm, AgentHeightCm * 0.5f));
			}

			if (!Actor->HasActorBegunPlay())
			{
				Actor->DispatchBeginPlay();
			}

			UTheatrePathFollowingComponent* PathFollow =
				Actor->GetComponentByClass<UTheatrePathFollowingComponent>();

			if (!PathFollow)
			{
				World->DestroyActor(Actor);
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  [%d] ATheatreActor has no UTheatrePathFollowingComponent — skipped."), Index);
				continue;
			}

			if (!PathFollow->HasBeenInitialized())
			{
				PathFollow->InitializeComponent();
			}

			// Base = nullptr passed EXPLICITLY, bare FNavigationPath, no CustomNavLinkId — ADR 32 D4
			// requirements 1, 2 and 4. See TheatreNavDrive for the full derivation of each.
			FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(
				Member.Path.WaypointsUE, /*InBase=*/nullptr);

			if (!Path.IsValid() || !Path->IsValid() || Path->GetPathPoints().Num() < 2)
			{
				World->DestroyActor(Actor);
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  [%d] constructed FNavigationPath is not valid — NOT calling RequestMove, ")
					TEXT("because an invalid path parks in Waiting rather than failing, which looks ")
					TEXT("identical to 'the driving does not work'."),
					Index);
				continue;
			}

			// Requirement 5: goal LOCATION, never a DestinationActor.
			FAIMoveRequest MoveRequest(Member.GoalUE);
			MoveRequest.SetAcceptanceRadius(AcceptanceRadiusCm);
			MoveRequest.SetUsePathfinding(false);
			MoveRequest.SetProjectGoalLocation(false);

			FGroupDriveAgent Driven;
			Driven.Actor = Actor;
			Driven.PathFollow = PathFollow;
			Driven.Path = Path;
			Driven.GoalUE = Member.GoalUE;
			Driven.Index = Index;
			Driven.Planned = Member.Path.WaypointsUE;
			Driven.Trace.Add(Actor->GetActorLocation());

			const int32 Slot = GDriveAgents.Add(MoveTemp(Driven));

			GDriveAgents[Slot].FinishedHandle = PathFollow->OnRequestFinished.AddLambda(
				[Slot](FAIRequestID /*RequestID*/, const FPathFollowingResult& Result)
				{
					if (GDriveAgents.IsValidIndex(Slot))
					{
						GDriveAgents[Slot].bFinished = true;
						UE_LOG(LogTheatreNavGroup, Log,
							TEXT("  [%d] OnRequestFinished (flags 0x%08X)"),
							GDriveAgents[Slot].Index, static_cast<uint32>(Result.Flags));
					}
				});

			const FAIRequestID RequestID = PathFollow->RequestMove(MoveRequest, Path);
			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  [%d] RequestMove id=%u, %d waypoints, %.0fcm"),
				Index, RequestID.GetID(), Member.Path.WaypointsUE.Num(), Member.Path.GetPathLengthCm());

			if (!RequestID.IsValid())
			{
				GDriveAgents[Slot].bFinished = true;
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  [%d] RequestMove returned an invalid request id — the component rejected ")
					TEXT("the polyline outright."),
					Index);
			}
		}

		// GROUND-TRACE EXCLUSIONS, in a second pass because the list is "every OTHER proxy" and the
		// siblings do not all exist until the spawn loop has finished. Safe to do after RequestMove:
		// the first ground query runs on the first tick, which is after this command returns.
		//
		// Two populations, one rule — a character is not ground:
		//   - the USD characters, which put every proxy on a Manny's head at spawn (+180.6cm);
		//   - the sibling proxies, which let one agent climb another at the convergence corner and
		//     then walk 12m at head height because the downward probe could no longer reach the road.
		{
			TArray<TWeakObjectPtr<UPrimitiveComponent>> CharacterComponents;

			AUsdStageActor* StageActor = nullptr;
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				StageActor = *It;
				break;
			}

			if (StageActor)
			{
				// EVERY ACTOR, not just the stage actor's own components — measured 2026-09-21, when
				// scanning only AUsdStageActor found ZERO character components and all three proxies
				// still began the run standing on a Manny's head. USD spawns separate actors for some
				// prim types; what makes a component a character is that GetSourcePrimPath resolves it
				// to a /chr/ prim, NOT which actor happens to own it. This mirrors
				// TheatreNavGeometry::GatherNavGeometry's own loop exactly, and for the same reason.
				//
				// TActorIterator, deliberately: the GetAllLevelActors family filters RF_Transient and
				// silently misses every USD-spawned actor.
				for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
				{
					AActor* Owner = *ActorIt;
					if (!Owner)
					{
						continue;
					}

					TInlineComponentArray<UPrimitiveComponent*> Components;
					Owner->GetComponents(Components);

					for (UPrimitiveComponent* Component : Components)
					{
						if (!Component)
						{
							continue;
						}

						const FString PrimPath = StageActor->GetSourcePrimPath(Component);
						if (TheatreNavAreas::CategoryFromPrimPath(PrimPath) == ETheatreNavCategory::Chr)
						{
							CharacterComponents.Add(Component);
						}
					}
				}
			}
			else
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  no AUsdStageActor — character components cannot be excluded from the ground "
						 "trace. Expect proxies to stand on their own characters' heads."));
			}

			for (FGroupDriveAgent& Agent : GDriveAgents)
			{
				ATheatreActor* Actor = Agent.Actor.Get();
				UTheatreNavDriverComponent* Driver =
					Actor ? Actor->GetComponentByClass<UTheatreNavDriverComponent>() : nullptr;

				if (!Driver)
				{
					continue;
				}

				Driver->GroundIgnoredComponents = CharacterComponents;

				Driver->GroundIgnoredActors.Reset();
				for (const FGroupDriveAgent& Other : GDriveAgents)
				{
					if (Other.Actor.Get() && Other.Actor.Get() != Actor)
					{
						Driver->GroundIgnoredActors.Add(Other.Actor.Get());
					}
				}
			}

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  ground trace ignores %d character component(s) and each agent's %d sibling(s)."),
				CharacterComponents.Num(), FMath::Max(0, GDriveAgents.Num() - 1));
		}

		GAllowActorScriptExecutionInEditor = bPrevAllowScript;

		if (GDriveAgents.Num() < 2)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupDrive: only %d character(s) were driven — aborting. A formation ")
				TEXT("needs at least two."),
				GDriveAgents.Num());
			GGroupActive = true;   // so FinishGroupDrive tears down what did spawn
			FinishGroupDrive(TEXT("too few drivers"));
			return;
		}

		GGroupStartSeconds = FPlatformTime::Seconds();
		GGroupLastLogSeconds = GGroupStartSeconds;
		GGroupActive = true;

		// A core ticker, not the Theatre timeline: the question is whether the actors move in
		// wall-clock editor time, on a stage with no scrubbing.
		const double TimeoutSeconds = 60.0;
		const double LogIntervalSeconds = 0.5;

		GGroupTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([TimeoutSeconds, LogIntervalSeconds](float) -> bool
			{
				if (!GGroupActive)
				{
					return false; // unregister
				}

				const double Now = FPlatformTime::Seconds();
				const double Elapsed = Now - GGroupStartSeconds;

				// Trace EVERY tick, log on the interval. The trace is the geometry that goes to OBJ,
				// and sampling it at the log rate would turn a 27m walk into a dozen points and hide
				// exactly the cornering detail this exists to show.
				bool bAllFinished = true;
				for (FGroupDriveAgent& Agent : GDriveAgents)
				{
					if (const ATheatreActor* Actor = Agent.Actor.Get())
					{
						Agent.Trace.Add(Actor->GetActorLocation());
					}
					if (!Agent.bFinished)
					{
						bAllFinished = false;
					}
				}

				if (Now - GGroupLastLogSeconds >= LogIntervalSeconds)
				{
					GGroupLastLogSeconds = Now;
					LogFormationSample(Elapsed);
				}

				if (bAllFinished)
				{
					FinishGroupDrive(TEXT("all characters finished"));
					return false;
				}

				if (Elapsed >= TimeoutSeconds)
				{
					UE_LOG(LogTheatreNavGroup, Warning,
						TEXT("Theatre.NavGroupDrive: timed out after %.0fs with characters still moving. ")
						TEXT("Read the cross-track column above — a group that stopped advancing is a ")
						TEXT("different failure from one that never started."),
						TimeoutSeconds);
					FinishGroupDrive(TEXT("timeout"));
					return false;
				}

				return true;
			}));

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("  driving %d character(s); sampling every %.1fs, timeout %.0fs. ")
			TEXT("Theatre.NavGroupDrive.Abort stops it."),
			GDriveAgents.Num(), LogIntervalSeconds, TimeoutSeconds);
	}


	namespace Private
	{
		// =======================================================================================
		// FORMATION OFFSETS — the fix for the convergence this harness measured.
		//
		// WHAT THIS IS, AND WHAT IT IS NOT. This is NOT ADR 35 D2. D2 pushes a SINGLE taut path off
		// the wall it is hugging, and its hard requirement is that the push DIRECTION be searched,
		// because the analytic normal is degenerate at a waypoint sitting on the boundary. That is
		// still unbuilt. What is built here places N paths around ONE reference route at authored
		// lateral offsets, where the direction is not derived from anything degenerate — it is the
		// formation's own normal. The two are complementary: this keeps a GROUP abreast, D2 keeps
		// ANY path off the rock. A lone character still hugs at 0cm after this lands.
		//
		// WHY A REFERENCE PATH RATHER THAN RECONCILING THE N INDEPENDENT ONES. The measured defect is
		// that the three solves return the SAME polyline through the corner — twelve shared waypoints
		// at 0.0cm. Pushing identical paths apart afterwards needs a canonical ordering and a shared
		// frame, which means reconstructing a reference route anyway, from worse inputs. Solving the
		// group centroid once and hanging the characters off it gets the frame for free, and the
		// offsets rotate with the path automatically — which matters here, because this route turns
		// 90 degrees and a world-fixed offset would read correct on the first leg and wrong on the
		// second.
		//
		// THE ORDER OF OPERATIONS IS THE DESIGN:
		//   formation offset (soft target)  ->  clearance clamp (hard floor)  ->  lateral shortfall
		//   converted to LONGITUDINAL stagger  ->  inter-agent separation  ->  D5 segment validation.
		// Single file is not the bug. Single file AT FULL CORRIDOR WIDTH, arrived at abruptly, is the
		// bug. When the corridor genuinely narrows the group SHOULD file, and the stagger conversion
		// is what makes that happen smoothly instead of by collision.
		// =======================================================================================

		static TAutoConsoleVariable<int32> CVarFormation(
			TEXT("Theatre.Nav.Group.Formation"), 0,
			TEXT("Replace each character's independent solve with a formation offset around one "
				 "reference path. 0 (default) leaves the baseline untouched so a run can be A/B'd in "
				 "one session."),
			ECVF_Default);

		/** ADR 35 D3. Clearance BEYOND the erosion inset, so it reads as "how far from the rock". */
		static TAutoConsoleVariable<float> CVarComfortMarginCm(
			TEXT("Theatre.Nav.ComfortMarginCm"), 60.0f,
			TEXT("Target clearance beyond the navmesh boundary for an offset character, in cm. The "
				 "boundary is already inset by the agent erosion, so this is clearance from the "
				 "obstacle SURFACE. Separate CVar from the snap tolerance by ADR 33 A1's rule."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarMinSeparationCm(
			TEXT("Theatre.Nav.Group.MinSeparationCm"), 80.0f,
			TEXT("Closest two characters may come at one station, in cm. Below this the pair is "
				 "staggered ALONG the path rather than squeezed."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarPaceToSlowest(
			TEXT("Theatre.Nav.Group.PaceToSlowest"), 1,
			TEXT("Scale each character's speed by its path length so the group ARRIVES TOGETHER. "
				 "ADR 35 D7's speed-profile term, in the form a proxy drive needs it. 0 reproduces the "
				 "shared-speed behaviour for comparison."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarDrawPaths(
			TEXT("Theatre.Nav.Group.DrawPaths"), 1,
			TEXT("Draw solved paths in the viewport as persistent debug lines. ADR 30 open item 4 "
				 "records PersistentLineBatcher as UNCONFIRMED in Theatre.exe - if nothing appears, "
				 "that item is answered NO and the OBJ dumps remain the instrument."),
			ECVF_Default);

		/** Direction of travel at an arc position, flattened. Zero when the polyline is degenerate. */
		static FVector TangentAtArc(
			const TArray<FVector>& InPoints, const TArray<double>& InArc, double InDistanceCm)
		{
			for (int32 Index = 1; Index < InPoints.Num(); ++Index)
			{
				if (InArc[Index] >= InDistanceCm || Index == InPoints.Num() - 1)
				{
					FVector Segment = InPoints[Index] - InPoints[Index - 1];
					Segment.Z = 0.0;
					return Segment.GetSafeNormal();
				}
			}
			return FVector::ZeroVector;
		}

		/** Arc position on the polyline closest to InPosition, flattened to XY.
		 *
		 *  Needed to repair a segment by going VIA the reference route: a via-point is only useful if
		 *  it lies between where the segment starts and where it ends. Picking one as a fraction of the
		 *  WHOLE route — which the first version of the repair did — inserts a point far ahead on a
		 *  later leg, and both halves of the split then fail immediately. That is why 4 segments came
		 *  back unrepairable on bb3 sq02 while the repair looked reasonable in isolation. */
		static double NearestArcOnPolyline(
			const TArray<FVector>& InPoints, const TArray<double>& InArc, const FVector& InPosition)
		{
			double Best = TNumericLimits<double>::Max();
			double BestArc = 0.0;

			for (int32 Index = 1; Index < InPoints.Num(); ++Index)
			{
				const FVector A = InPoints[Index - 1];
				FVector Segment = InPoints[Index] - A;
				Segment.Z = 0.0;

				const double LengthSq = Segment.SizeSquared();
				if (LengthSq <= UE_KINDA_SMALL_NUMBER)
				{
					continue;
				}

				FVector ToPos = InPosition - A;
				ToPos.Z = 0.0;
				const double Alpha = FMath::Clamp((ToPos | Segment) / LengthSq, 0.0, 1.0);
				const FVector Closest = A + Segment * Alpha;
				const double D = FVector::DistSquared2D(InPosition, Closest);

				if (D < Best)
				{
					Best = D;
					BestArc = InArc[Index - 1] + FMath::Sqrt(LengthSq) * Alpha;
				}
			}

			return BestArc;
		}

		/** Largest fraction of InOffsetCm along InNormal that keeps the point on-mesh with the margin.
		 *
		 *  A bisection, not a formula. The reachable offset at a station depends on the corridor's
		 *  real shape there, which no closed form available to us describes — and guessing it wrong
		 *  produces a point that is plausibly placed and off the navmesh, which is the silent failure
		 *  class this whole initiative exists to exclude. Eight steps resolves a 300cm offset to
		 *  ~1cm, well under the 10cm cell. */
		static double SolveReachableOffset(
			const FTheatreNavMeshHandle& InHandle,
			const FVector& InBaseUE,
			const FVector& InNormal,
			double InOffsetCm,
			double InMarginCm,
			double InSnapXYCm,
			double InSnapZCm)
		{
			double RequiredClearance = InMarginCm;

			auto Acceptable = [&](double InTry) -> bool
			{
				const FVector Candidate = InBaseUE + InNormal * InTry;

				FVector Snapped;
				if (!TheatreNavQuery::SnapPointToNavMesh(
						InHandle, Candidate, InSnapXYCm, InSnapZCm, Snapped))
				{
					return false;
				}

				// The snap must not have MOVED the point materially. findNearestPoly happily returns
				// the nearest polygon to a point that is off the mesh entirely; accepting that would
				// silently collapse a rejected offset back onto the reference line while reporting
				// success.
				if (FVector::Dist2D(Snapped, Candidate) > InSnapXYCm)
				{
					return false;
				}

				// THE OFFSET MUST BE REACHABLE FROM THE REFERENCE IN A STRAIGHT LINE, and this is the
				// check whose absence caused the worst defect of the session.
				//
				// A point-wise test cannot tell you that you are on the WRONG SIDE OF A WALL. Measured
				// on bb3 sq02: the inner character's slot on the return leg sits ~156cm off the
				// reference, which near the corner puts it at y~784 — south of a median whose south
				// face is at y=792. That point is on the navmesh, with excellent clearance, because it
				// is the other carriageway. Every point-wise test passed. The character's goal is on
				// the north side, so the path then drove straight through the median, and it drew
				// exactly like that.
				//
				// Walkable destination does NOT imply reachable offset. Raycast from the reference
				// point to the candidate: if the straight line leaves the navmesh, the offset has
				// stepped over an obstacle onto ground that merely happens to be walkable, and the
				// bisection must treat it as out of reach.
				if (!TheatreNavQuery::IsSegmentWalkable(
						InHandle, InBaseUE, Snapped, InSnapXYCm, InSnapZCm))
				{
					return false;
				}

				double Clearance = 0.0;
				if (!TheatreNavQuery::GetBoundaryClearanceCm(
						InHandle, Snapped, InSnapXYCm, InSnapZCm, InMarginCm * 4.0 + 100.0, Clearance))
				{
					return false;
				}

				return Clearance >= RequiredClearance;
			};

			if (FMath::IsNearlyZero(InOffsetCm) || InNormal.IsNearlyZero())
			{
				return 0.0;
			}

			// THE MARGIN IS RELATIVE TO THE REFERENCE, NOT ABSOLUTE — and getting this wrong killed
			// the first run. Measured 2026-09-21 on bb3 sq02: the clamp zeroed EVERY offset at the
			// corner and the formation reproduced the baseline exactly, twelve shared waypoints and
			// all.
			//
			// The cause is ADR 35 E1. A taut line around a convex corner lies ON the navmesh boundary
			// by construction, so the reference path has ~0cm clearance there — measured at 2cm. Asking
			// an offset OF that line to achieve 60cm makes the acceptable set EMPTY, in both directions,
			// for every character. The bisection then converges on Lo = 0, which it assumes is good
			// without testing, and all three land on the reference line.
			//
			// A formation offset's job is to keep characters APART. Buying clearance from the rock is
			// ADR 35 D2's job and D2 is not built. So the offset must never be required to be better
			// than the line it is offset from: the floor is min(comfort margin, what the reference
			// already has). Where the corridor is generous this is the comfort margin and nothing
			// changes; where the reference is hard against a wall the offset is merely required to
			// stay on the mesh, which is the only thing that was ever load-bearing.
			double BaseClearance = 0.0;
			const bool bBaseOnMesh = TheatreNavQuery::GetBoundaryClearanceCm(
				InHandle, InBaseUE, InSnapXYCm, InSnapZCm, InMarginCm * 4.0 + 100.0, BaseClearance);

			if (!bBaseOnMesh)
			{
				// The reference point itself is off-mesh. Nothing can be offset from it honestly.
				return 0.0;
			}

			RequiredClearance = FMath::Min(InMarginCm, BaseClearance);

			if (Acceptable(InOffsetCm))
			{
				return InOffsetCm;
			}

			// Bisect between 0 (always acceptable — it is the reference line, which the solve already
			// returned) and the requested offset.
			double Lo = 0.0;
			double Hi = InOffsetCm;
			for (int32 Step = 0; Step < 8; ++Step)
			{
				const double Mid = 0.5 * (Lo + Hi);
				if (Acceptable(Mid))
				{
					Lo = Mid;
				}
				else
				{
					Hi = Mid;
				}
			}
			return Lo;
		}

		// =======================================================================================
		// ADR 35 D4 + D2 — waypoint hygiene, then the comfort-margin push.
		//
		// WHY THIS EXISTS AND WHY IT COMES FIRST. Everything the formation layer does is a projection
		// onto a reference route, and `findStraightPath` returns a TAUT line: around a convex corner
		// it lies ON the navmesh boundary, 0cm clearance, by construction (ADR 35 E1). Hanging a
		// three-wide formation off a line with no room on one side produced five successive defects
		// on bb3 sq02 — zeroed offsets, offsets landing on the far carriageway, stagger fighting the
		// corner, repairs dragging points to wrong arcs — every one of them a symptom of the input,
		// not of the projection.
		//
		// So: fix the line first. With a reference running 60cm clear of the median instead of 0, the
		// inner character's slot is reachable, and most of the clamping and staggering machinery
		// simply stops being exercised.
		// =======================================================================================

		static TAutoConsoleVariable<float> CVarMinWaypointSeparationCm(
			TEXT("Theatre.Nav.MinWaypointSeparationCm"), 50.0f,
			TEXT("ADR 35 D4. Waypoints closer than this are near-duplicates and are dropped, if the "
				 "drop re-validates."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarMinWaypointTurnDeg(
			TEXT("Theatre.Nav.MinWaypointTurnDeg"), 5.0f,
			TEXT("ADR 35 D4. Waypoints turning less than this are near-collinear and are dropped, if "
				 "the drop re-validates. Distance and angle are SEPARATE tests - real output contains "
				 "both kinds of junk and either test alone misses the other."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarMaxTurnAfterDropDeg(
			TEXT("Theatre.Nav.MaxTurnAfterDropDeg"), 70.0f,
			TEXT("A hygiene drop is REFUSED if it would leave either neighbour turning more sharply "
				 "than this. Removing a vertex from a curve concentrates its rotation into the "
				 "adjacent ones, so an angle test with no ceiling grinds a smooth arc into a hairpin."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarPushDirections(
			TEXT("Theatre.Nav.ComfortPushDirections"), 24,
			TEXT("ADR 35 D2. How many directions the push search tries. The direction is SEARCHED, "
				 "never derived - see the note in PushForComfort."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarMaxPushCm(
			TEXT("Theatre.Nav.ComfortMaxPushCm"), 250.0f,
			TEXT("ADR 35 D2. Furthest a waypoint may be displaced to buy clearance."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarPushStepCm(
			TEXT("Theatre.Nav.ComfortPushStepCm"), 10.0f,
			TEXT("ADR 35 D2. Radius increment of the push search. Radius is the OUTER loop so the "
				 "first acceptable candidate is automatically the smallest displacement."),
			ECVF_Default);

		/** ADR 35 D4 — two tests, not one, and every drop re-validated.
		 *
		 *  E5 measured both kinds of junk in real findStraightPath output: a 42cm near-duplicate PAIR
		 *  and a 1.5 degree near-collinear turn, on the same two paths. An angle test alone misses the
		 *  first, a distance test alone misses the second.
		 *
		 *  A DROP THAT FAILS VALIDATION IS KEPT. Removing a waypoint moves the line by up to the
		 *  separation dropped, and E5 measured exactly that taking a path off-mesh at its corner. Junk
		 *  geometry is better than an off-mesh path.
		 */
		static int32 MergeJunkWaypoints(
			const FTheatreNavMeshHandle& InHandle,
			TArray<FVector>& InOutPoints,
			double InMinSeparationCm,
			double InMinTurnDeg,
			double InSnapXYCm,
			double InSnapZCm,
			int32& OutKeptBecauseUnsafe)
		{
			OutKeptBecauseUnsafe = 0;
			int32 Dropped = 0;

			// Backwards, so an index stays valid after a removal. Endpoints are MARKS and are never
			// candidates — hence the 1 .. Num()-2 range.
			for (int32 Index = InOutPoints.Num() - 2; Index >= 1; --Index)
			{
				const FVector& Prev = InOutPoints[Index - 1];
				const FVector& Here = InOutPoints[Index];
				const FVector& Next = InOutPoints[Index + 1];

				const bool bNearDuplicate =
					FVector::Dist2D(Here, Prev) < InMinSeparationCm ||
					FVector::Dist2D(Here, Next) < InMinSeparationCm;

				FVector In = Here - Prev;
				FVector Out = Next - Here;
				In.Z = 0.0;
				Out.Z = 0.0;

				bool bNearCollinear = false;
				if (In.Normalize() && Out.Normalize())
				{
					const double TurnDeg = FMath::RadiansToDegrees(
						FMath::Acos(FMath::Clamp(In | Out, -1.0, 1.0)));
					bNearCollinear = TurnDeg < InMinTurnDeg;
				}

				if (!bNearDuplicate && !bNearCollinear)
				{
					continue;
				}

				// WOULD THE DROP CREATE A HAIRPIN? Measured on bb3 sq02: adding the angle test dropped
				// 18 waypoints and pushed the sharpest turn from 85 to 103 degrees — two genuine
				// reversals — because every vertex removed from a curve hands its share of the rotation
				// to its neighbours. Validating only that the drop stays on-mesh is not enough.
				//
				// Refused for the same reason an off-mesh drop is refused: junk geometry beats a path
				// the follower will steer backwards into (it advances one segment per update, ADR 35 V3).
				const double MaxTurnDeg = CVarMaxTurnAfterDropDeg.GetValueOnGameThread();
				bool bWouldHairpin = false;

				for (int32 Side = 0; Side < 2 && !bWouldHairpin; ++Side)
				{
					// After removing Index, the turn at Index-1 is (Index-2 -> Index-1 -> Index+1),
					// and the turn at Index+1 is (Index-1 -> Index+1 -> Index+2).
					const int32 A = (Side == 0) ? Index - 2 : Index - 1;
					const int32 B = (Side == 0) ? Index - 1 : Index + 1;
					const int32 C = (Side == 0) ? Index + 1 : Index + 2;

					if (!InOutPoints.IsValidIndex(A) || !InOutPoints.IsValidIndex(C))
					{
						continue;
					}

					FVector V1 = InOutPoints[B] - InOutPoints[A];
					FVector V2 = InOutPoints[C] - InOutPoints[B];
					V1.Z = 0.0;
					V2.Z = 0.0;

					if (!V1.Normalize() || !V2.Normalize())
					{
						continue;
					}

					const double TurnAfterDeg = FMath::RadiansToDegrees(
						FMath::Acos(FMath::Clamp(V1 | V2, -1.0, 1.0)));

					bWouldHairpin = TurnAfterDeg > MaxTurnDeg;
				}

				if (!bWouldHairpin
					&& TheatreNavQuery::IsSegmentWalkable(InHandle, Prev, Next, InSnapXYCm, InSnapZCm))
				{
					InOutPoints.RemoveAt(Index);
					++Dropped;
				}
				else
				{
					++OutKeptBecauseUnsafe;
				}
			}

			return Dropped;
		}

		/** ADR 35 D2 — push interior waypoints to the comfort margin, SEARCHING the direction.
		 *
		 *  THE DIRECTION IS SEARCHED, NOT DERIVED, and this is the single most important line in the
		 *  function. Every waypoint sits exactly ON a boundary edge (E1), so the analytic
		 *  "away from the nearest boundary" normal is DEGENERATE AND UNSIGNED there — half the pushes
		 *  go straight off the mesh. A prototype built on that normal produced clearance that got
		 *  WORSE as the margin rose (median 34.7cm unpushed to 26.5cm at a 200cm target) and inflated
		 *  length by up to 207%. Both symptoms were the bug, not the problem. If a future reader sees
		 *  clearance falling as margin rises, this is why.
		 *
		 *  SMALLEST DISPLACEMENT, NOT LARGEST CLEARANCE. Displacement is what added length is made of,
		 *  and E3's cost curve depends on it. Radius is therefore the OUTER loop: the first acceptable
		 *  candidate found is by construction the smallest one.
		 *
		 *  EVERY CANDIDATE IS D5-VALIDATED BEFORE ACCEPTANCE — both adjacent segments, not just the
		 *  point. A waypoint that is itself on the mesh can still have dragged its segments through a
		 *  wall, and two valid endpoints do not imply a valid segment. That is the failure class this
		 *  whole initiative exists to exclude.
		 *
		 *  NO PRE-DENSIFICATION (E6: densifying costs 2-3x the length for the same clearance below a
		 *  ~150cm target). Push the merged waypoints.
		 */
		static int32 PushForComfort(
			const FTheatreNavMeshHandle& InHandle,
			TArray<FVector>& InOutPoints,
			double InMarginCm,
			double InMaxPushCm,
			double InStepCm,
			int32 InDirections,
			double InSnapXYCm,
			double InSnapZCm,
			double& OutMinClearanceBefore,
			double& OutMinClearanceAfter,
			double& OutMaxPushUsedCm,
			int32& OutUnreachable)
		{
			OutMinClearanceBefore = TNumericLimits<double>::Max();
			OutMinClearanceAfter = TNumericLimits<double>::Max();
			OutMaxPushUsedCm = 0.0;
			OutUnreachable = 0;

			const int32 Directions = FMath::Max(4, InDirections);
			const double StepCm = FMath::Max(1.0, InStepCm);
			int32 Pushed = 0;

			for (int32 Index = 1; Index + 1 < InOutPoints.Num(); ++Index)
			{
				const FVector Prev = InOutPoints[Index - 1];
				const FVector Here = InOutPoints[Index];
				const FVector Next = InOutPoints[Index + 1];

				double Clearance = 0.0;
				const bool bMeasured = TheatreNavQuery::GetBoundaryClearanceCm(
					InHandle, Here, InSnapXYCm, InSnapZCm, InMarginCm * 4.0 + 200.0, Clearance);

				if (bMeasured)
				{
					OutMinClearanceBefore = FMath::Min(OutMinClearanceBefore, Clearance);
				}

				if (bMeasured && Clearance >= InMarginCm)
				{
					OutMinClearanceAfter = FMath::Min(OutMinClearanceAfter, Clearance);
					continue;
				}

				bool bFound = false;

				// Radius OUTER, direction INNER — this ordering IS the smallest-displacement rule.
				for (double Radius = StepCm; Radius <= InMaxPushCm && !bFound; Radius += StepCm)
				{
					for (int32 D = 0; D < Directions && !bFound; ++D)
					{
						const double Angle = (2.0 * PI * static_cast<double>(D))
							/ static_cast<double>(Directions);
						const FVector Dir(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
						const FVector Candidate = Here + Dir * Radius;

						FVector Snapped;
						if (!TheatreNavQuery::SnapPointToNavMesh(
								InHandle, Candidate, InSnapXYCm, InSnapZCm, Snapped))
						{
							continue;
						}

						// The snap must not have MOVED the candidate materially, or findNearestPoly
						// has quietly handed back the nearest polygon to a point that is off-mesh.
						if (FVector::Dist2D(Snapped, Candidate) > InSnapXYCm)
						{
							continue;
						}

						double NewClearance = 0.0;
						if (!TheatreNavQuery::GetBoundaryClearanceCm(
								InHandle, Snapped, InSnapXYCm, InSnapZCm,
								InMarginCm * 4.0 + 200.0, NewClearance))
						{
							continue;
						}

						if (NewClearance < InMarginCm)
						{
							continue;
						}

						// D5, on BOTH adjacent segments, before the edit is accepted.
						if (!TheatreNavQuery::IsSegmentWalkable(
								InHandle, Prev, Snapped, InSnapXYCm, InSnapZCm)
							|| !TheatreNavQuery::IsSegmentWalkable(
								InHandle, Snapped, Next, InSnapXYCm, InSnapZCm))
						{
							continue;
						}

						InOutPoints[Index] = Snapped;
						OutMinClearanceAfter = FMath::Min(OutMinClearanceAfter, NewClearance);
						OutMaxPushUsedCm = FMath::Max(OutMaxPushUsedCm, Radius);
						++Pushed;
						bFound = true;
					}
				}

				if (!bFound)
				{
					// Reported, never silently accepted. A corridor genuinely too narrow for the margin
					// is a legitimate answer — a path that quietly declined to be comfortable must not
					// read as a comfortable path (ADR 35 D5).
					++OutUnreachable;
					if (bMeasured)
					{
						OutMinClearanceAfter = FMath::Min(OutMinClearanceAfter, Clearance);
					}
				}
			}

			return Pushed;
		}

		/**
		 *  Replaces every solved path with a formation offset around one reference route.
		 *  Returns false and leaves the roster untouched if the reference cannot be solved.
		 */
		static bool BuildFormationPaths(
			const FTheatreNavMeshHandle& InHandle,
			TArray<FGroupAgent>& InOutAgents,
			double InSnapXYCm,
			double InSnapZCm,
			double InComfortMarginCm,
			double InMinSeparationCm)
		{
			TArray<int32> Solved;
			for (int32 Index = 0; Index < InOutAgents.Num(); ++Index)
			{
				if (InOutAgents[Index].bSolved)
				{
					Solved.Add(Index);
				}
			}

			if (Solved.Num() < 2)
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("formation: fewer than two solved characters — nothing to hold in formation."));
				return false;
			}

			// ---- the reference route: the group CENTROID, so no character is privileged ----------
			FVector CentroidStart = FVector::ZeroVector;
			FVector CentroidGoal = FVector::ZeroVector;
			for (const int32 Index : Solved)
			{
				CentroidStart += InOutAgents[Index].StartUE;
				CentroidGoal += InOutAgents[Index].GoalUE;
			}
			CentroidStart /= static_cast<double>(Solved.Num());
			CentroidGoal /= static_cast<double>(Solved.Num());

			TheatreNavQuery::FTheatreNavPath Reference;
			FTheatreBakeReport RefReport;
			if (!TheatreNavQuery::FindPath(
					InHandle, CentroidStart, CentroidGoal, InSnapXYCm, InSnapZCm, Reference, RefReport))
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("formation: the CENTROID route is infeasible (%s).\n")
					TEXT("  The individual characters solved, so this is not an unreachable goal — the ")
					TEXT("centroid of their marks has landed somewhere they did not walk, typically off ")
					TEXT("the navmesh between two separated start points. Baseline paths kept."),
					*RefReport.Message);
				return false;
			}

			// ---- FIX THE REFERENCE BEFORE PROJECTING ANYTHING ONTO IT ------------------------------
			//
			// D4 then D2, in that order, per ADR 35 D4: run the merge BEFORE the push, so the push
			// operates on real corners rather than on near-duplicates whose individual positions are
			// meaningless.
			{
				const double MinSepCm = ReadFloatCVar(TEXT("Theatre.Nav.MinWaypointSeparationCm"), 50.0);
				const double MinTurnDeg = ReadFloatCVar(TEXT("Theatre.Nav.MinWaypointTurnDeg"), 5.0);

				int32 KeptUnsafe = 0;
				const int32 DroppedJunk = MergeJunkWaypoints(
					InHandle, Reference.WaypointsUE, MinSepCm, MinTurnDeg,
					InSnapXYCm, InSnapZCm, KeptUnsafe);

				double ClearBefore = 0.0;
				double ClearAfter = 0.0;
				double MaxPush = 0.0;
				int32 Unreachable = 0;

				const int32 PushedCount = PushForComfort(
					InHandle, Reference.WaypointsUE,
					InComfortMarginCm,
					ReadFloatCVar(TEXT("Theatre.Nav.ComfortMaxPushCm"), 250.0),
					ReadFloatCVar(TEXT("Theatre.Nav.ComfortPushStepCm"), 10.0),
					ReadIntCVar(TEXT("Theatre.Nav.ComfortPushDirections"), 24),
					InSnapXYCm, InSnapZCm,
					ClearBefore, ClearAfter, MaxPush, Unreachable);

				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("--- REFERENCE ROUTE CONDITIONED (ADR 35 D4 + D2) ---\n")
					TEXT("  hygiene: %d junk waypoint(s) dropped, %d kept because the drop went off-mesh\n")
					TEXT("  comfort push: %d waypoint(s) moved, largest displacement %.0fcm, %d could "
						 "not reach the margin\n")
					TEXT("  boundary clearance on the reference: %.1fcm -> %.1fcm (target %.0fcm)"),
					DroppedJunk, KeptUnsafe,
					PushedCount, MaxPush, Unreachable,
					(ClearBefore == TNumericLimits<double>::Max()) ? -1.0 : ClearBefore,
					(ClearAfter == TNumericLimits<double>::Max()) ? -1.0 : ClearAfter,
					InComfortMarginCm);

				if (Unreachable > 0)
				{
					UE_LOG(LogTheatreNavGroup, Warning,
						TEXT("  %d reference waypoint(s) could NOT reach the comfort margin. The "
							 "corridor is genuinely narrower than the margin there, which is a "
							 "legitimate answer — but the formation hung off those stations will be "
							 "clamped, so expect staggering rather than abreast."),
						Unreachable);
				}
			}

			TArray<double> RefArc;
			BuildArcTable(Reference.WaypointsUE, RefArc);
			const double TotalCm = RefArc.Last();

			if (TotalCm <= UE_KINDA_SMALL_NUMBER)
			{
				UE_LOG(LogTheatreNavGroup, Error, TEXT("formation: reference route has zero length."));
				return false;
			}

			// ---- stations ------------------------------------------------------------------------
			//
			// The reference waypoints, plus a pair either side of every interior corner. The outer
			// character's route around a corner is a WIDER arc than the reference's; emitting only the
			// corner vertex would cut that arc straight across, and on a taut corner the inside of
			// that cut is the obstacle. Two extra stations turn the cut into a bevel.
			//
			// Deliberately sparse beyond that. ADR 35 V3: UTheatrePathFollowingComponent advances ONE
			// segment per update, so sampling below per-tick travel makes the follower lag its own
			// steering target. A dense formation path would buy smoothness and pay for it in steering.
			//
			// DO NOT SPLIT A CORNER THAT IS ALREADY BEVELLED. Recast's contour pass approximates the
			// eroded corner of a box as a short chamfer — measured on bb3 sq02, the divider's end came
			// back as TWO vertices 30cm apart, not one. Splitting each of those produced ~12 stations
			// inside a metre, which drew as a visible ball of coincident waypoints at exactly the
			// corner and is the density ADR 35 V3 warns about: the follower advances one segment per
			// update, so below per-tick travel its steering target sits BEHIND the character. The
			// split earns its place on a long approach into a sharp turn and nowhere else.
			const double MinSplitSegmentCm = 80.0;

			TArray<double> Stations;
			Stations.Add(0.0);
			for (int32 Index = 1; Index < Reference.WaypointsUE.Num() - 1; ++Index)
			{
				const double Here = RefArc[Index];
				const double Before = Here - RefArc[Index - 1];
				const double After = RefArc[Index + 1] - Here;

				Stations.Add(Here);

				if (Before >= MinSplitSegmentCm)
				{
					Stations.Add(FMath::Max(0.0, Here - FMath::Min(40.0, Before * 0.5)));
				}
				if (After >= MinSplitSegmentCm)
				{
					Stations.Add(FMath::Min(TotalCm, Here + FMath::Min(40.0, After * 0.5)));
				}
			}
			Stations.Add(TotalCm);
			Stations.Sort();

			// Belt and braces: collapse any stations that still land within a cell of each other. Two
			// stations 3cm apart cannot express anything the follower can act on, and they cost a
			// waypoint each.
			for (int32 Index = Stations.Num() - 1; Index >= 1; --Index)
			{
				if (Stations[Index] - Stations[Index - 1] < 15.0 && Index != Stations.Num() - 1)
				{
					Stations.RemoveAt(Index);
				}
			}

			// ---- each character's slot, measured in the reference frame at both ends ---------------
			const FVector T0 = TangentAtArc(Reference.WaypointsUE, RefArc, 0.0);
			const FVector T1 = TangentAtArc(Reference.WaypointsUE, RefArc, TotalCm);
			const FVector N0(-T0.Y, T0.X, 0.0);
			const FVector N1(-T1.Y, T1.X, 0.0);

			struct FSlot
			{
				double StartCross = 0.0;
				double StartAlong = 0.0;
				double GoalCross = 0.0;
				double GoalAlong = 0.0;
			};

			TArray<FSlot> Slots;
			Slots.SetNum(Solved.Num());

			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				FVector FromStart = InOutAgents[Solved[I]].StartUE - Reference.WaypointsUE[0];
				FromStart.Z = 0.0;
				Slots[I].StartCross = FromStart | N0;
				Slots[I].StartAlong = FromStart | T0;

				FVector FromGoal = InOutAgents[Solved[I]].GoalUE - Reference.WaypointsUE.Last();
				FromGoal.Z = 0.0;
				Slots[I].GoalCross = FromGoal | N1;
				Slots[I].GoalAlong = FromGoal | T1;
			}

			// ---- INVERTING FORMATION: detect it, name it, and do not pretend otherwise -------------
			//
			// If a character's slot changes SIGN between the start frame and the goal frame, it is being
			// asked to finish on the opposite side of the group from where it started. The lerp then
			// takes its offset through ZERO somewhere in the middle, and when several characters invert
			// they all reach zero at roughly the same station — which puts the whole group back on the
			// reference line at exactly the place the formation was supposed to help.
			//
			// Measured 2026-09-21 on bb3 sq02, and it cost a run to find: the route is a U-turn around
			// the divider, so path-local "left" on the way out is path-local "right" on the way back.
			// Goal marks placed in the same WORLD order as the starts therefore reverse their PATH
			// order, and all three slots crossed zero at u ~ 0.48. Cross-track collapsed to 9.6cm and it
			// read exactly like a solver bug.
			//
			// This is a MARK-PLACEMENT condition, not something the solver may quietly fix. Swapping the
			// characters' goals would put a character on a mark the director did not give them. So:
			// report it, loudly, and carry on doing what was asked. Per this family's standing rule a
			// count is only diagnostic next to its complement, so the un-inverted characters are named
			// too.
			{
				int32 Inverted = 0;
				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					if (Slots[I].StartCross * Slots[I].GoalCross < 0.0)
					{
						++Inverted;
						UE_LOG(LogTheatreNavGroup, Warning,
							TEXT("  character %d INVERTS: slot %+.0fcm at the start, %+.0fcm at the goal "
								 "— it crosses the group at u=%.2f."),
							Solved[I], Slots[I].StartCross, Slots[I].GoalCross,
							Slots[I].StartCross / (Slots[I].StartCross - Slots[I].GoalCross));
					}
				}

				if (Inverted > 0)
				{
					UE_LOG(LogTheatreNavGroup, Warning,
						TEXT("  FORMATION INVERTS: %d of %d characters finish on the opposite side of the "
							 "group from where they started, so the group MUST cross itself and the "
							 "cross-track measurement WILL collapse near the crossing. That is the marks "
							 "asking for it, not the solver failing.\n")
						TEXT("  Most often this means a route that doubles back: path-local left on the "
							 "way out is path-local right on the way home, so goal marks placed in the "
							 "same WORLD order as the start marks reverse their PATH order. Reverse the "
							 "goal assignment to hold formation through the turn."),
						Inverted, Solved.Num());
				}
			}

			// ---- build each character's path -------------------------------------------------------
			TArray<TArray<FVector>> Built;
			Built.SetNum(Solved.Num());

			// THE ARC EACH EMITTED WAYPOINT CAME FROM, carried alongside it.
			//
			// Derived from the station index until now, which was only correct while one station
			// produced exactly one waypoint. Adding via-point insertion broke that silently: an
			// Insert() shifts every later waypoint out of alignment with Stations[], and the D5 repair
			// then pulled points toward arbitrary arcs on the route. On bb3 sq02 it dragged the inner
			// character to (5364, 795) between waypoints at y=910 and y=863 — a 180 degree reversal
			// caused entirely by an index that no longer meant what it used to.
			//
			// An index into one array is not an index into another. Carry the value.
			TArray<TArray<double>> BuiltArc;
			BuiltArc.SetNum(Solved.Num());

			int32 TotalClamped = 0;
			int32 TotalStaggered = 0;
			int32 TotalReverted = 0;
			double NarrowestCross = TNumericLimits<double>::Max();

			// TWO PHASES, AND THE SPLIT IS THE FIX.
			//
			// The first version solved each station independently and emitted its point immediately.
			// That is wrong for the ALONG-track term, and it showed on 2026-09-21 as the inner
			// character's path zig-zagging back and forth across itself around the divider.
			//
			// Why: the lateral shortfall is converted to a longitudinal drop-back, and the shortfall is
			// a property of the corridor AT ONE STATION. So the inner character got Along = 0 at one
			// station, -155cm at the next, 0 again at the one after — and the emitted points moved
			// BACKWARDS and then forwards along the route. A stagger is a lag a character CARRIES; it
			// is not a per-station displacement.
			//
			// That is not merely ugly. ADR 35 V3: UTheatrePathFollowingComponent advances exactly one
			// segment per update, so a segment that points backwards makes the follower reverse into a
			// waypoint it has already passed. A path that doubles back is a steering failure waiting to
			// happen, not a cosmetic one.
			//
			// So: solve every station first, then fix the along-track series as a SERIES — smooth it,
			// then hard-guard that effective arc never decreases — and only then emit geometry.
			struct FStationFrame
			{
				FVector Base = FVector::ZeroVector;
				FVector Tangent = FVector::ZeroVector;
				FVector Normal = FVector::ZeroVector;
				double Arc = 0.0;

				/** The reachable lateral band at this station. Kept so the cross series can be
				 *  smoothed and then RE-CLAMPED — smoothing a value back over the corridor limit
				 *  would put a character off the navmesh, which is the one thing none of this is
				 *  allowed to do. */
				double BandLo = 0.0;
				double BandHi = 0.0;

				bool bValid = false;
			};

			TArray<FStationFrame> Frames;
			Frames.SetNum(Stations.Num());

			TArray<TArray<double>> CrossAt;
			TArray<TArray<double>> AlongAt;
			CrossAt.SetNum(Solved.Num());
			AlongAt.SetNum(Solved.Num());
			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				CrossAt[I].SetNumZeroed(Stations.Num());
				AlongAt[I].SetNumZeroed(Stations.Num());
			}

			// ---- phase 1: solve each station's offsets ----------------------------------------------
			for (int32 StationIndex = 0; StationIndex < Stations.Num(); ++StationIndex)
			{
				const double Arc = Stations[StationIndex];
				const double U = Arc / TotalCm;

				const FVector Base = SampleAtArc(Reference.WaypointsUE, RefArc, Arc);
				const FVector Tangent = TangentAtArc(Reference.WaypointsUE, RefArc, Arc);
				if (Tangent.IsNearlyZero())
				{
					continue;
				}
				const FVector Normal(-Tangent.Y, Tangent.X, 0.0);

				Frames[StationIndex].Base = Base;
				Frames[StationIndex].Tangent = Tangent;
				Frames[StationIndex].Normal = Normal;
				Frames[StationIndex].Arc = Arc;
				Frames[StationIndex].bValid = true;

				// ALLOCATE THE LATERAL BAND — do not clamp each character independently.
				//
				// The first version shrank every character toward ITS OWN desired offset. Under
				// pressure they therefore all converged on ZERO, which is the one place they are
				// guaranteed to collide, and nothing in that scheme preserved the GAPS between them.
				// Measured on bb3 sq02: the middle character's slot is -16cm at the start and +7cm at
				// the goal — with three characters the centroid route passes essentially through the
				// middle one, so it rides the reference the whole way. The inner character then clamped
				// to ~0 at the corner and landed on top of it. Two characters, one line.
				//
				// So measure the room that actually exists — the furthest reachable offset each way —
				// and distribute the characters across it IN ORDER, keeping their relative spacing as
				// far as it fits. Order is preserved, nobody is placed on top of anybody, and when the
				// band genuinely cannot hold the formation the spacing shrinks uniformly instead of
				// collapsing one character onto another.
				const double SearchRangeCm = 400.0;
				const double BandHi = SolveReachableOffset(
					InHandle, Base, Normal, SearchRangeCm, InComfortMarginCm, InSnapXYCm, InSnapZCm);
				const double BandLo = SolveReachableOffset(
					InHandle, Base, Normal, -SearchRangeCm, InComfortMarginCm, InSnapXYCm, InSnapZCm);

				TArray<double> Desired;
				Desired.SetNum(Solved.Num());
				double DesiredMin = TNumericLimits<double>::Max();
				double DesiredMax = -TNumericLimits<double>::Max();

				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					Desired[I] = FMath::Lerp(Slots[I].StartCross, Slots[I].GoalCross, U);
					DesiredMin = FMath::Min(DesiredMin, Desired[I]);
					DesiredMax = FMath::Max(DesiredMax, Desired[I]);
				}

				Frames[StationIndex].BandLo = BandLo;
				Frames[StationIndex].BandHi = BandHi;

				const double DesiredSpan = DesiredMax - DesiredMin;
				const double BandSpan = FMath::Max(0.0, BandHi - BandLo);

				// Never widen the formation beyond what was authored — a corridor being generous is not
				// a reason to march people further apart than the director placed them.
				const double Scale = (DesiredSpan > UE_KINDA_SMALL_NUMBER)
					? FMath::Min(1.0, BandSpan / DesiredSpan)
					: 1.0;

				const double DesiredMid = 0.5 * (DesiredMin + DesiredMax);
				const double BandMid = 0.5 * (BandLo + BandHi);

				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					const double Placed = FMath::Clamp(
						BandMid + (Desired[I] - DesiredMid) * Scale, BandLo, BandHi);

					CrossAt[I][StationIndex] = Placed;

					const double DesiredAlong = FMath::Lerp(Slots[I].StartAlong, Slots[I].GoalAlong, U);

					// LATERAL ROOM LOST BECOMES LONGITUDINAL STAGGER. If you cannot walk beside me, you
					// drop behind me — which is what people do, and what makes a narrowing read as
					// filing rather than as clipping. Measured from how far this character was pulled
					// in toward the group centre, not from its absolute offset: under band allocation
					// the whole formation compresses together, so the shortfall is a property of the
					// SPACING, not of any one slot.
					const double Shortfall = FMath::Abs(Desired[I] - DesiredMid) * (1.0 - Scale);
					AlongAt[I][StationIndex] = DesiredAlong - Shortfall;

					if (Shortfall > 1.0)
					{
						++TotalClamped;
						if (Shortfall > 20.0)
						{
							++TotalStaggered;
						}
					}
				}

				// INTER-AGENT SEPARATION, at this station. After clamping, two characters can share a
				// slot — which is what the baseline did at the corner and what the proxies walked
				// through each other over. Push the closer pair apart ALONG the path, never across:
				// across is what the clamp just said there is no room for.
				for (int32 Pass = 0; Pass < 3; ++Pass)
				{
					bool bAdjusted = false;
					for (int32 I = 0; I < Solved.Num(); ++I)
					{
						for (int32 J = I + 1; J < Solved.Num(); ++J)
						{
							const double DCross = CrossAt[J][StationIndex] - CrossAt[I][StationIndex];
							const double DAlong = AlongAt[J][StationIndex] - AlongAt[I][StationIndex];
							const double Distance = FMath::Sqrt(DCross * DCross + DAlong * DAlong);

							if (Distance >= InMinSeparationCm)
							{
								continue;
							}

							const double Need = InMinSeparationCm - Distance;

							// Whoever is already further back goes further back. Ties break on index, so
							// the result is deterministic and a re-shoot reproduces it.
							if (AlongAt[J][StationIndex] <= AlongAt[I][StationIndex])
							{
								AlongAt[J][StationIndex] -= Need;
							}
							else
							{
								AlongAt[I][StationIndex] -= Need;
							}
							bAdjusted = true;
						}
					}
					if (!bAdjusted)
					{
						break;
					}
				}
			}

			// ---- phase 2a: ERODE THE BAND ACROSS STATIONS -------------------------------------------
			//
			// The outer character sits AT the band limit, so clamping its smoothed offset back into
			// [BandLo, BandHi] simply returned the raw limit again — smoothing was a no-op for exactly
			// the character that needed it, and a full fix for the two that did not. Measured on bb3
			// sq02: blue and green came out as clean arcs while red stayed visibly ragged on the
			// outside of the turn, run after run.
			//
			// SolveReachableOffset bisects to the offset where clearance equals the margin, so the band
			// edge jitters a few centimetres between stations as the corridor width varies. Smooth the
			// BAND and the clamp stops destroying the smoothing.
			//
			// Eroded, not averaged: each station takes the most CONSERVATIVE value in its window
			// (min for the upper edge, max for the lower). An average could widen the band past what
			// the corridor actually allows at that station and put a character off the navmesh —
			// erosion cannot, because the result is always a value the band genuinely permitted
			// somewhere adjacent, and never wider than the one measured here.
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				TArray<double> ErodedHi;
				TArray<double> ErodedLo;
				ErodedHi.SetNum(Stations.Num());
				ErodedLo.SetNum(Stations.Num());

				for (int32 K = 0; K < Stations.Num(); ++K)
				{
					ErodedHi[K] = Frames[K].BandHi;
					ErodedLo[K] = Frames[K].BandLo;

					if (!Frames[K].bValid)
					{
						continue;
					}

					for (int32 Neighbour = K - 1; Neighbour <= K + 1; ++Neighbour)
					{
						if (Frames.IsValidIndex(Neighbour) && Frames[Neighbour].bValid)
						{
							ErodedHi[K] = FMath::Min(ErodedHi[K], Frames[Neighbour].BandHi);
							ErodedLo[K] = FMath::Max(ErodedLo[K], Frames[Neighbour].BandLo);
						}
					}
				}

				for (int32 K = 0; K < Stations.Num(); ++K)
				{
					// A window that erodes past itself would invert the band; keep it degenerate-safe.
					Frames[K].BandHi = FMath::Max(ErodedHi[K], ErodedLo[K]);
					Frames[K].BandLo = FMath::Min(ErodedHi[K], ErodedLo[K]);
				}
			}

			// Re-place every character inside the eroded band, preserving order and spacing, before the
			// per-character smoothing runs. Without this the placements still reference the old edges.
			for (int32 K = 0; K < Stations.Num(); ++K)
			{
				if (!Frames[K].bValid)
				{
					continue;
				}

				double PlacedMin = TNumericLimits<double>::Max();
				double PlacedMax = -TNumericLimits<double>::Max();
				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					PlacedMin = FMath::Min(PlacedMin, CrossAt[I][K]);
					PlacedMax = FMath::Max(PlacedMax, CrossAt[I][K]);
				}

				const double PlacedSpan = PlacedMax - PlacedMin;
				const double BandSpan = FMath::Max(0.0, Frames[K].BandHi - Frames[K].BandLo);
				const double Squeeze = (PlacedSpan > UE_KINDA_SMALL_NUMBER)
					? FMath::Min(1.0, BandSpan / PlacedSpan)
					: 1.0;

				const double PlacedMid = 0.5 * (PlacedMin + PlacedMax);
				const double BandMid = 0.5 * (Frames[K].BandLo + Frames[K].BandHi);

				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					CrossAt[I][K] = FMath::Clamp(
						BandMid + (CrossAt[I][K] - PlacedMid) * Squeeze,
						Frames[K].BandLo, Frames[K].BandHi);
				}
			}

			// ---- phase 2b: fix BOTH series, per character --------------------------------------------
			int32 MonotonicFixes = 0;
			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				// SMOOTH THE CROSS SERIES TOO. The along-track series was smoothed from the start and
				// this one was not, which was a plain asymmetry — a lateral offset is every bit as much
				// a series as a longitudinal one.
				//
				// It only became visible once band allocation started pushing a character hard against
				// the corridor limit. SolveReachableOffset bisects to the exact offset where clearance
				// equals the margin, so the band edge jitters a few centimetres between stations as the
				// corridor width varies. The OUTER character sits on that edge and inherits every
				// wobble: measured on bb3 sq02 as a visibly ragged arc on the outside of the turn while
				// the inner two ran clean.
				//
				// Smoothed THEN re-clamped to the band. Smoothing alone could push a value back past
				// the corridor limit and put the character off the navmesh.
				// Two passes. One 3-tap pass barely dents a staircase whose steps are one station
				// apart, which is exactly the shape the band edge produces.
				for (int32 Pass = 0; Pass < 2; ++Pass)
				{
					TArray<double> SmoothedCross = CrossAt[I];
					for (int32 K = 1; K < Stations.Num() - 1; ++K)
					{
						if (Frames[K].bValid && Frames[K - 1].bValid && Frames[K + 1].bValid)
						{
							SmoothedCross[K] =
								(CrossAt[I][K - 1] + 2.0 * CrossAt[I][K] + CrossAt[I][K + 1]) * 0.25;
						}
					}

					for (int32 K = 0; K < Stations.Num(); ++K)
					{
						if (Frames[K].bValid)
						{
							CrossAt[I][K] = FMath::Clamp(
								SmoothedCross[K], Frames[K].BandLo, Frames[K].BandHi);
						}
					}
				}

				// Smooth first. A three-tap average turns a one-station spike in the drop-back into a
				// ramp over its neighbours, which is what a person entering a pinch actually does —
				// they ease back over a couple of paces, not in one.
				for (int32 Pass = 0; Pass < 2; ++Pass)
				{
					TArray<double> Smoothed = AlongAt[I];
					for (int32 K = 1; K < Stations.Num() - 1; ++K)
					{
						if (Frames[K].bValid && Frames[K - 1].bValid && Frames[K + 1].bValid)
						{
							Smoothed[K] =
								(AlongAt[I][K - 1] + 2.0 * AlongAt[I][K] + AlongAt[I][K + 1]) * 0.25;
						}
					}
					AlongAt[I] = Smoothed;
				}

				// Then the hard guard, which smoothing alone does not give: EFFECTIVE ARC MUST NEVER
				// DECREASE. Effective arc is the station's own arc plus that character's along-track
				// offset, and it is where the character actually ends up down the route. If it goes
				// backwards, the emitted polyline doubles back, and a follower that advances one
				// segment per update will reverse into a waypoint it has already passed.
				//
				// Clamped rather than rescaled: rescaling would silently shrink a stagger that the
				// corridor genuinely demanded, trading a visible defect for an invisible one.
				double HighWater = -TNumericLimits<double>::Max();
				for (int32 K = 0; K < Stations.Num(); ++K)
				{
					if (!Frames[K].bValid)
					{
						continue;
					}

					const double Effective = Frames[K].Arc + AlongAt[I][K];
					if (Effective < HighWater)
					{
						AlongAt[I][K] = HighWater - Frames[K].Arc;
						++MonotonicFixes;
					}
					else
					{
						HighWater = Effective;
					}
				}
			}

			// ---- phase 3: emit -----------------------------------------------------------------------
			for (int32 StationIndex = 0; StationIndex < Stations.Num(); ++StationIndex)
			{
				if (!Frames[StationIndex].bValid)
				{
					continue;
				}

				const FVector Base = Frames[StationIndex].Base;
				const FVector Tangent = Frames[StationIndex].Tangent;
				const FVector Normal = Frames[StationIndex].Normal;

				double StationCross = 0.0;
				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					for (int32 J = I + 1; J < Solved.Num(); ++J)
					{
						StationCross = FMath::Max(
							StationCross,
							FMath::Abs(CrossAt[J][StationIndex] - CrossAt[I][StationIndex]));
					}
				}
				NarrowestCross = FMath::Min(NarrowestCross, StationCross);

				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					// A LAGGING CHARACTER IS FURTHER BACK ALONG THE ROUTE. It is NOT displaced along
					// the local tangent, and those are the same thing only while the tangent is
					// CONSTANT.
					//
					// Measured 2026-09-21, and it survived a fix that appeared to work: at the corner
					// the tangent rotates ~90 degrees between stations only 30cm apart in arc, so a
					// 150cm stagger applied at one station and at the next lands those two points
					// ~200cm apart in a direction that has nothing to do with path progress. The inner
					// character's path scattered into a tangle. The monotonic guard below passed
					// throughout, because EFFECTIVE ARC was monotonic the whole time — it is a
					// necessary condition and not a sufficient one, and trusting it cost a run.
					//
					// So resolve the lag by RE-SAMPLING the reference at the shifted arc, and take the
					// frame from THERE. The point is then genuinely a place on the route, and its
					// lateral offset is perpendicular to the route as it runs at that place.
					const double EffectiveArc = FMath::Clamp(
						Frames[StationIndex].Arc + AlongAt[I][StationIndex], 0.0, TotalCm);

					const FVector LagBase = SampleAtArc(Reference.WaypointsUE, RefArc, EffectiveArc);
					const FVector LagTangent = TangentAtArc(Reference.WaypointsUE, RefArc, EffectiveArc);
					const FVector LagNormal = LagTangent.IsNearlyZero()
						? Normal
						: FVector(-LagTangent.Y, LagTangent.X, 0.0);

					FVector Point = LagBase + LagNormal * CrossAt[I][StationIndex];

					FVector Snapped;
					if (TheatreNavQuery::SnapPointToNavMesh(
							InHandle, Point, InSnapXYCm, InSnapZCm, Snapped)
						&& FVector::Dist2D(Snapped, Point) <= InSnapXYCm)
					{
						Point = Snapped;
					}
					else
					{
						// Never emit an unvalidated edit (ADR 35 D5). Falling back to the reference
						// point AT THE LAGGED ARC, not at the station's own arc — reverting to the
						// station would undo the lag and put the character back in the pack it was
						// just staggered out of.
						Point = LagBase;
						++TotalReverted;
					}

					Built[I].Add(Point);
					BuiltArc[I].Add(EffectiveArc);
				}
			}

			if (MonotonicFixes > 0)
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  along-track went BACKWARDS at %d station-character(s) and was clamped. "
						 "That is the stagger fighting itself — worth watching if it grows, because "
						 "every one of those was a segment the follower would have reversed into."),
					MonotonicFixes);
			}

			// ---- endpoints are MARKS and never move -------------------------------------------------
			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				if (Built[I].Num() < 2)
				{
					UE_LOG(LogTheatreNavGroup, Error,
						TEXT("formation: character %d produced %d station(s) — baseline kept for all."),
						Solved[I], Built[I].Num());
					return false;
				}
				Built[I][0] = InOutAgents[Solved[I]].StartUE;
				Built[I].Last() = InOutAgents[Solved[I]].GoalUE;
			}

			// ---- D5: every segment re-validated, failures reduced then reverted ---------------------
			int32 SegmentReverts = 0;
			int32 SegmentRepairs = 0;
			int32 SegmentUnrepaired = 0;
			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				for (int32 Index = 1; Index < Built[I].Num(); ++Index)
				{
					if (TheatreNavQuery::IsSegmentWalkable(
							InHandle, Built[I][Index - 1], Built[I][Index], InSnapXYCm, InSnapZCm))
					{
						continue;
					}

					// D5's stated fallback is "reduce the edit, then fall back to unmodified geometry".
					// Two repairs, in that order.
					//
					// FIRST: pull the later point back toward the reference route. Only possible when
					// that point is not an endpoint — endpoints are MARKS and never move.
					if (Index < Built[I].Num() - 1)
					{
						const double Arc = BuiltArc[I].IsValidIndex(Index) ? BuiltArc[I][Index] : 0.0;
						const FVector Base = SampleAtArc(Reference.WaypointsUE, RefArc, Arc);
						Built[I][Index] = FMath::Lerp(Built[I][Index], Base, 0.5);

						if (!TheatreNavQuery::IsSegmentWalkable(
								InHandle, Built[I][Index - 1], Built[I][Index], InSnapXYCm, InSnapZCm))
						{
							Built[I][Index] = Base;
						}
					}

					// SECOND, and this is the case the first pass could not touch: the LAST segment,
					// which ends on the goal mark. The old code counted that failure and moved on,
					// leaving a segment it had just proven invalid in the path it then returned. On bb3
					// sq02 that is the run home from the corner to a goal 108cm north of the divider —
					// the one place a straight line to an immovable mark clips the obstacle. It drew as
					// the inner character slicing straight through the median.
					//
					// A mark cannot move, so the only honest repair is to stop going straight at it:
					// INSERT a point on the reference route and go via there. Bisect the remaining arc
					// until both halves validate, then give up loudly rather than silently.
					if (!TheatreNavQuery::IsSegmentWalkable(
							InHandle, Built[I][Index - 1], Built[I][Index], InSnapXYCm, InSnapZCm))
					{
						bool bRepaired = false;

						// The via-point must lie BETWEEN this segment's own endpoints on the reference
						// route. Anchoring it to a fraction of the whole route — the first attempt at
						// this — put it on a completely different leg for any segment that was not the
						// last one, and every repair failed.
						const double ArcFrom = NearestArcOnPolyline(
							Reference.WaypointsUE, RefArc, Built[I][Index - 1]);
						const double ArcTo = NearestArcOnPolyline(
							Reference.WaypointsUE, RefArc, Built[I][Index]);

						// Sweep the span rather than only bisecting it: the obstacle the straight line
						// clips is not necessarily nearest the middle, and a single midpoint sample
						// would declare an easily-repairable segment unrepairable.
						static const double Fractions[] = { 0.5, 0.35, 0.65, 0.2, 0.8, 0.1, 0.9 };

						for (int32 Attempt = 0;
							 Attempt < UE_ARRAY_COUNT(Fractions) && !bRepaired;
							 ++Attempt)
						{
							const double ViaArc = FMath::Lerp(ArcFrom, ArcTo, Fractions[Attempt]);
							const FVector Via = SampleAtArc(Reference.WaypointsUE, RefArc, ViaArc);

							if (TheatreNavQuery::IsSegmentWalkable(
									InHandle, Built[I][Index - 1], Via, InSnapXYCm, InSnapZCm)
								&& TheatreNavQuery::IsSegmentWalkable(
									InHandle, Via, Built[I][Index], InSnapXYCm, InSnapZCm))
							{
								Built[I].Insert(Via, Index);
								BuiltArc[I].Insert(ViaArc, Index);
								++Index; // the inserted point shifted the one we were testing
								bRepaired = true;
								++SegmentRepairs;
							}
						}

						if (!bRepaired)
						{
							++SegmentUnrepaired;
						}
					}

					++SegmentReverts;
				}
			}

			// ---- hygiene on the EMITTED paths: the full D4, both tests ------------------------------
			//
			// This used to be a hand-rolled near-duplicate check on distance ALONE, while the real
			// two-test D4 sat in MergeJunkWaypoints and was applied only to the reference route. So a
			// waypoint that turned two degrees survived on every character's path, and a chain of those
			// is precisely the "unnecessary twists and turns" a human sees — ADR 35 D4 says distance
			// and angle are separate tests because real output contains both kinds of junk, and I ran
			// one of them.
			//
			// Reusing the function rather than growing a second copy of it: two implementations of the
			// same rule is how the skeletal-mesh and prim-path character checks drifted apart earlier
			// in this same file.
			//
			// NOTE: BuiltArc is deliberately NOT maintained past this point. It exists for the D5
			// repair, which has already run; nothing downstream reads it.
			int32 Dropped = 0;
			int32 DropsKept = 0;
			{
				const double MinSepCm = ReadFloatCVar(TEXT("Theatre.Nav.MinWaypointSeparationCm"), 50.0);
				const double MinTurnDeg = ReadFloatCVar(TEXT("Theatre.Nav.MinWaypointTurnDeg"), 5.0);

				for (int32 I = 0; I < Solved.Num(); ++I)
				{
					int32 KeptHere = 0;
					Dropped += MergeJunkWaypoints(
						InHandle, Built[I], MinSepCm, MinTurnDeg, InSnapXYCm, InSnapZCm, KeptHere);
					DropsKept += KeptHere;
				}
			}

			// ---- DOES THE PATH DOUBLE BACK? Measured on the EMITTED GEOMETRY ------------------------
			//
			// Added because the previous guard did not catch what a human could see at a glance. That
			// one checked effective ARC was monotonic, which it was, while the emitted points scattered
			// anyway — arc monotonicity is necessary, not sufficient. Twice this session a fix was
			// called good against a metric blind to the failure mode.
			//
			// This measures the thing itself: the angle between consecutive segments of the polyline
			// that is actually handed to the follower. Anything past 90 degrees is a reversal, and with
			// a follower that advances one segment per update (ADR 35 V3) a reversal means driving back
			// into a waypoint already passed.
			int32 Reversals = 0;
			double SharpestTurnDeg = 0.0;
			int32 SharpestChar = INDEX_NONE;
			FVector SharpestAt = FVector::ZeroVector;

			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				for (int32 K = 1; K + 1 < Built[I].Num(); ++K)
				{
					FVector In = Built[I][K] - Built[I][K - 1];
					FVector Out = Built[I][K + 1] - Built[I][K];
					In.Z = 0.0;
					Out.Z = 0.0;

					if (!In.Normalize() || !Out.Normalize())
					{
						continue;
					}

					const double TurnDeg = FMath::RadiansToDegrees(
						FMath::Acos(FMath::Clamp(In | Out, -1.0, 1.0)));

					if (TurnDeg > SharpestTurnDeg)
					{
						SharpestTurnDeg = TurnDeg;
						SharpestChar = Solved[I];
						SharpestAt = Built[I][K];
					}

					if ((In | Out) < 0.0)
					{
						++Reversals;
					}
				}
			}

			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				InOutAgents[Solved[I]].Path.WaypointsUE = Built[I];
			}

			// The per-character waypoint listing in RunNavGroupSolve prints BEFORE this pass runs, so
			// it shows the baseline and not what is driven. That cost a diagnosis: the geometry under
			// suspicion could not be read out of the log at all. Dump the real thing here.
			UE_LOG(LogTheatreNavGroup, Log, TEXT("  --- waypoints AFTER formation (these are driven) ---"));
			for (int32 I = 0; I < Solved.Num(); ++I)
			{
				for (int32 K = 0; K < Built[I].Num(); ++K)
				{
					UE_LOG(LogTheatreNavGroup, Log, TEXT("      fm[%d][%d] %s"),
						Solved[I], K, *Built[I][K].ToString());
				}
			}

			if (SegmentUnrepaired > 0)
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  %d segment(s) FAILED VALIDATION AND COULD NOT BE REPAIRED. The path returned "
						 "contains geometry already proven to leave the navmesh — a character will walk "
						 "through whatever is there. Do not treat this run as a clean result."),
					SegmentUnrepaired);
			}
			else if (SegmentRepairs > 0)
			{
				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  %d segment(s) repaired by inserting a via-point on the reference route."),
					SegmentRepairs);
			}

			if (Reversals > 0)
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  PATH DOUBLES BACK: %d segment pair(s) turn more than 90 degrees. Sharpest "
						 "%.0f deg on character %d at %s. The follower advances ONE segment per update, "
						 "so it will steer backwards into a waypoint it has already passed. This is not "
						 "cosmetic."),
					Reversals, SharpestTurnDeg, SharpestChar, *SharpestAt.ToCompactString());
			}
			else
			{
				UE_LOG(LogTheatreNavGroup, Log,
					TEXT("  path shape: no reversals; sharpest turn %.0f deg on character %d at %s."),
					SharpestTurnDeg, SharpestChar, *SharpestAt.ToCompactString());
			}

			UE_LOG(LogTheatreNavGroup, Warning,
				TEXT("--- FORMATION APPLIED ---\n")
				TEXT("  reference route: %d waypoints, %.0fcm, from the centroid of the marks\n")
				TEXT("  stations: %d   comfort margin: %.0fcm   min separation: %.0fcm\n")
				TEXT("  lateral clamped at %d station-characters (%d of those staggered behind)\n")
				TEXT("  reverted to reference: %d point(s), %d segment(s)\n")
				TEXT("  hygiene: %d near-duplicate(s) dropped, %d kept because the drop went off-mesh\n")
				TEXT("  narrowest cross-track the formation ALLOWED: %.1fcm"),
				Reference.WaypointsUE.Num(), TotalCm, Stations.Num(),
				InComfortMarginCm, InMinSeparationCm,
				TotalClamped, TotalStaggered, TotalReverted, SegmentReverts,
				Dropped, DropsKept, NarrowestCross);

			return true;
		}


		/** Persistent debug lines, one colour per character. */
		static void DrawSolvedPaths(UWorld* InWorld, const TArray<FGroupAgent>& InAgents)
		{
#if ENABLE_DRAW_DEBUG
			if (!InWorld)
			{
				return;
			}

			FlushPersistentDebugLines(InWorld);

			static const FColor Palette[] = {
				FColor(255, 80, 80), FColor(80, 255, 120), FColor(90, 160, 255),
				FColor(255, 210, 70), FColor(220, 110, 255), FColor(90, 240, 240)
			};

			int32 Slot = 0;
			for (const FGroupAgent& Agent : InAgents)
			{
				if (!Agent.bSolved || Agent.Path.WaypointsUE.Num() < 2)
				{
					continue;
				}

				const FColor Colour = Palette[Slot % UE_ARRAY_COUNT(Palette)];

				// Lifted per character so three coincident paths — which is exactly what the baseline
				// produces — stay separable by eye instead of z-fighting into one line.
				const double Lift = 20.0 + 12.0 * Slot;

				for (int32 Index = 1; Index < Agent.Path.WaypointsUE.Num(); ++Index)
				{
					const FVector A = Agent.Path.WaypointsUE[Index - 1] + FVector(0, 0, Lift);
					const FVector B = Agent.Path.WaypointsUE[Index] + FVector(0, 0, Lift);
					DrawDebugLine(InWorld, A, B, Colour, /*bPersistent=*/true, /*LifeTime=*/-1.0f,
						/*DepthPriority=*/0, /*Thickness=*/6.0f);
				}

				for (const FVector& Waypoint : Agent.Path.WaypointsUE)
				{
					DrawDebugSphere(InWorld, Waypoint + FVector(0, 0, Lift), 18.0f, 8, Colour,
						/*bPersistent=*/true, /*LifeTime=*/-1.0f, /*DepthPriority=*/0, /*Thickness=*/3.0f);
				}

				++Slot;
			}

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  drew %d path(s) as persistent debug lines. If NOTHING is visible in the "
					 "viewport, that answers ADR 30 open item 4: PersistentLineBatcher does not render "
					 "in Theatre.exe, and the OBJ dumps stay the only instrument. "
					 "Theatre.NavGroupClearDraw removes them."),
				Slot);
#endif
		}
	}


	void RunNavDeferred(const TArray<FString>& Args)
	{
		using namespace Private;

		if (Args.Num() < 2)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavDeferred <DelaySeconds> <command and args...>\n")
				TEXT("  Runs one console command after a wall-clock delay.\n")
				TEXT("  EXISTS BECAUSE -ExecCmds FIRES AT ENGINE INIT. Every command in this family "
					 "needs the USD stage to have finished spawning actors first — the same ordering "
					 "constraint that made the nav harness console-driven rather than script-driven in "
					 "the first place (ADR 22 s1.1). Without this, an unattended run reads an empty "
					 "world and reports a clean, wrong answer."));
			return;
		}

		const double DelaySeconds = FMath::Max(0.0, FCString::Atod(*Args[0]));

		FString Command;
		for (int32 Index = 1; Index < Args.Num(); ++Index)
		{
			if (Index > 1)
			{
				Command += TEXT(" ");
			}
			Command += Args[Index];
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavDeferred: will run in %.1fs: %s"), DelaySeconds, *Command);

		const double FireAt = FPlatformTime::Seconds() + DelaySeconds;

		FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([FireAt, Command](float) -> bool
			{
				if (FPlatformTime::Seconds() < FireAt)
				{
					return true; // keep waiting
				}

				UWorld* World = GetEditorWorld();
				if (!World)
				{
					UE_LOG(LogTheatreNavGroup, Error,
						TEXT("Theatre.NavDeferred: no editor world when '%s' came due — dropped."),
						*Command);
					return false;
				}

				UE_LOG(LogTheatreNavGroup, Log, TEXT("Theatre.NavDeferred: running '%s'"), *Command);
				GEngine->Exec(World, *Command);
				return false; // unregister
			}));
	}


	void RunNavGroupClearDraw(const TArray<FString>& Args)
	{
#if ENABLE_DRAW_DEBUG
		if (UWorld* World = Private::GetEditorWorld())
		{
			FlushPersistentDebugLines(World);
			UE_LOG(LogTheatreNavGroup, Log, TEXT("Theatre.NavGroupClearDraw: flushed."));
		}
#endif
	}


	void RunNavGroupFromWorld(const TArray<FString>& Args)
	{
		using namespace Private;

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavGroupFromWorld: no editor world."));
			return;
		}

		// TActorIterator, NOT any of the GetAllLevelActors / GetAllActorsOfClass helpers. Those filter
		// RF_Transient, and actors in a Theatre editor world are routinely transient — a scan that
		// silently returns nothing is the exact failure this project has already paid for once.
		struct FPair
		{
			const ATheatreNavMark* Start = nullptr;
			const ATheatreNavMark* Goal = nullptr;
			int32 StartCount = 0;
			int32 GoalCount = 0;
		};

		TMap<int32, FPair> Pairs;
		int32 Seen = 0;
		int32 Disabled = 0;

		for (TActorIterator<ATheatreNavMark> It(World); It; ++It)
		{
			const ATheatreNavMark* Mark = *It;
			if (!Mark)
			{
				continue;
			}

			++Seen;
			if (!Mark->bEnabled)
			{
				++Disabled;
				continue;
			}

			FPair& Pair = Pairs.FindOrAdd(Mark->CharacterIndex);
			if (Mark->MarkRole == ETheatreNavMarkRole::Start)
			{
				++Pair.StartCount;
				Pair.Start = Mark;
			}
			else
			{
				++Pair.GoalCount;
				Pair.Goal = Mark;
			}
		}

		if (Pairs.Num() == 0)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupFromWorld: found %d mark actor(s) (%d disabled) and no usable ")
				TEXT("pairs. Place ATheatreNavMark actors in the viewport, set CharacterIndex and Role ")
				TEXT("on each, and re-run."),
				Seen, Disabled);
			return;
		}

		// VALIDATE EVERYTHING BEFORE TOUCHING THE ROSTER. A partially-built group is the worst
		// outcome available here: the solve would run, report a formation, and that formation would
		// silently describe a different set of characters than the one placed in the world.
		TArray<int32> Indices;
		Pairs.GetKeys(Indices);
		Indices.Sort();

		bool bValid = true;
		for (const int32 Index : Indices)
		{
			const FPair& Pair = Pairs[Index];

			if (Pair.StartCount != 1 || Pair.GoalCount != 1)
			{
				UE_LOG(LogTheatreNavGroup, Error,
					TEXT("  character %d: %d Start mark(s) and %d Goal mark(s). Exactly one of each is ")
					TEXT("required."),
					Index, Pair.StartCount, Pair.GoalCount);
				bValid = false;
			}
		}

		if (!bValid)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupFromWorld: roster NOT changed. Fix the marks above and re-run."));
			return;
		}

		GRoster.Reset();
		for (const int32 Index : Indices)
		{
			const FPair& Pair = Pairs[Index];

			FGroupAgent Agent;
			Agent.StartUE = Pair.Start->GetActorLocation();
			Agent.GoalUE = Pair.Goal->GetActorLocation();
			GRoster.Add(Agent);

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  character %d (mark index %d): start=%s  goal=%s  (%.0fcm apart)"),
				GRoster.Num() - 1, Index,
				*Agent.StartUE.ToCompactString(), *Agent.GoalUE.ToCompactString(),
				FVector::Dist(Agent.StartUE, Agent.GoalUE));
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavGroupFromWorld: %d character(s) from %d mark actor(s) (%d disabled).\n")
			TEXT("  Marks are read at their ACTOR LOCATION, as placed. The solve refuses a mark more ")
			TEXT("than the snap tolerance from walkable ground and reports the distance rather than ")
			TEXT("moving it — so drop them ON the floor, not floating above it."),
			GRoster.Num(), Seen, Disabled);
	}


	void RunNavGroupStash(const TArray<FString>& Args)
	{
		using namespace Private;

		if (!Args.IsValidIndex(0))
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Usage: Theatre.NavGroupStash <index>\n")
				TEXT("  Hands one already-solved character's path to Theatre.NavDrive, so each can be ")
				TEXT("driven in turn. Run Theatre.NavGroupSolve first."));
			return;
		}

		const int32 Index = FCString::Atoi(*Args[0]);
		if (!GRoster.IsValidIndex(Index) || !GRoster[Index].bSolved)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupStash: character %d is not solved (roster has %d)."),
				Index, GRoster.Num());
			return;
		}

		TheatreNavDrive::StashSolvedPath(GRoster[Index].Path, GRoster[Index].StartUE, GRoster[Index].GoalUE);

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("Theatre.NavGroupStash: character %d staged for Theatre.NavDrive (%d waypoints, %.0fcm). ")
			TEXT("NOTE: drives run ONE AT A TIME. Sequential drives show each route being traversed; ")
			TEXT("they do NOT show the group bunching, because nothing is on the road at the same time. ")
			TEXT("Read the spread profile for that."),
			Index, GRoster[Index].Path.WaypointsUE.Num(), GRoster[Index].Path.GetPathLengthCm());
	}


	void RunNavGroupSolve(const TArray<FString>& Args)
	{
		using namespace Private;

		if (GRoster.Num() < 2)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupSolve: need at least 2 characters; the roster has %d. A ")
				TEXT("one-character group has no formation to measure — use Theatre.NavProbe."),
				GRoster.Num());
			return;
		}

		const TOptional<FTheatreNavAgentParams> Agent = ResolveAgentParams();
		if (!Agent.IsSet())
		{
			return; // ResolveAgentParams already explained why.
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNavGroup, Error, TEXT("Theatre.NavGroupSolve: no editor world."));
			return;
		}

		const double XYMargin = ReadFloatCVar(TEXT("Theatre.Nav.XYMarginCm"), 500.0);
		if (XYMargin <= Agent->RadiusCm)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("Theatre.NavGroupSolve: Theatre.Nav.XYMarginCm (%.1f) must exceed the agent ")
				TEXT("radius (%.1f). A box that erodes to nothing reports a false 'unreachable'."),
				XYMargin, Agent->RadiusCm);
			return;
		}

		// FR3's feasibility gate, FIRST and for EVERY character — before the box, the gather, and
		// Recast. Theatre.NavProbe gates its single pair this way and a group solve that skipped it
		// would silently accept mark pairs the single-agent path refuses, which is the worst kind of
		// divergence between two commands that are supposed to measure the same thing.
		//
		// Refuses the whole run rather than dropping the offending character: a formation measured
		// over a subset of the group is not the measurement that was asked for, and quietly returning
		// one is how a two-character answer gets read as a three-character one.
		{
			const double MaxHopCm = ReadFloatCVar(TEXT("Theatre.Nav.MaxHopDistanceCm"), -1.0);
			for (int32 Index = 0; Index < GRoster.Num(); ++Index)
			{
				FTheatreBakeReport HopReport;
				if (!TheatreNavGeometry::CheckHopFeasible(
						GRoster[Index].StartUE, GRoster[Index].GoalUE, MaxHopCm, HopReport))
				{
					UE_LOG(LogTheatreNavGroup, Warning,
						TEXT("=== NavGroupSolve INFEASIBLE: character %d: %s ==="),
						Index, *HopReport.Message);
					return;
				}
			}
		}

		// THE UNION BOX — the whole reason this command exists rather than N NavProbe runs.
		//
		// MakeSearchBox takes exactly two points, so it cannot express "the box containing every mark
		// in the group". Built by hand here with the SAME margin arithmetic, so ONE bake serves every
		// character and no difference between their paths can be blamed on a different navmesh.
		//
		// NOTE THE COROLLARY, because it will bite someone: the union box is larger than any single
		// pair's box, so a group solve gathers MORE geometry than the same marks probed individually.
		// If a group solve finds a route that a NavProbe of the same pair did not, the probe's box was
		// too small. That is a real and common failure, not a discrepancy between the two commands.
		FBox SearchBox(ForceInit);
		for (const FGroupAgent& Member : GRoster)
		{
			SearchBox += Member.StartUE;
			SearchBox += Member.GoalUE;
		}
		SearchBox.Min.X -= XYMargin;
		SearchBox.Min.Y -= XYMargin;
		SearchBox.Max.X += XYMargin;
		SearchBox.Max.Y += XYMargin;
		SearchBox.Min.Z -= ReadFloatCVar(TEXT("Theatre.Nav.ZBelowCm"), 500.0);
		SearchBox.Max.Z += ReadFloatCVar(TEXT("Theatre.Nav.ZAboveCm"), 500.0);

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("=== NavGroupSolve BEGIN characters=%d box=%s ==="),
			GRoster.Num(), *SearchBox.ToString());

		FTheatreBakeReport Report;

		TheatreNavGeometry::FGatherParams GatherParams(SearchBox, Agent.GetValue());
		GatherParams.ObbFallbackMaxExtentCm =
			ReadFloatCVar(TEXT("Theatre.Nav.ObbFallbackMaxExtentCm"), 500.0);

		// Default 0 = characters are excluded from the bake. Flip to 1 only to answer the different
		// question of a STATIONARY character acting as an obstacle; a group solved with 1 will report
		// every walker's own start mark as infeasible, because each is standing inside itself.
		GatherParams.bIncludeCharacters = ReadIntCVar(TEXT("Theatre.Nav.IncludeCharacters"), 0) != 0;

		FTheatreNavTriSoup Soup;
		const bool bGathered = TheatreNavGeometry::GatherNavGeometry(World, GatherParams, Soup, Report);

		TheatreNavRecast::FRecastBuild Build;
		FTheatreNavMeshHandle NavHandle;
		bool bBuilt = false;
		bool bNavMeshReady = false;
		double SnapXY = 0.0;
		double SnapZ = 0.0;

		if (bGathered)
		{
			TheatreNavRecast::FRecastBuildParams BuildParams(SearchBox, Agent.GetValue());
			BuildParams.CellSizeCm = ReadFloatCVar(TEXT("Theatre.Nav.CellSizeCm"), 10.0);
			BuildParams.CellHeightCm = ReadFloatCVar(TEXT("Theatre.Nav.CellHeightCm"), 5.0);

			const double CVarSnapXY = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentXYCm"), -1.0);
			const double CVarSnapZ = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentZCm"), -1.0);

			SnapXY = CVarSnapXY >= 0.0
				? CVarSnapXY
				: TheatreNavQuery::DeriveSnapExtentXYCm(Agent->RadiusCm, BuildParams.CellSizeCm);
			SnapZ = CVarSnapZ >= 0.0
				? CVarSnapZ
				: TheatreNavQuery::DeriveSnapExtentZCm(Agent->MaxClimbCm);

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("snap tolerance: %.1fcm XY / %.1fcm Z (%s) — also the anchor radius"),
				SnapXY, SnapZ,
				(CVarSnapXY < 0.0 && CVarSnapZ < 0.0) ? TEXT("derived") : TEXT("CVar override"));

			BuildParams.AnchorSearchRadiusCm = SnapXY;
			BuildParams.SurfaceFuseToleranceCm =
				ReadFloatCVar(TEXT("Theatre.Nav.SurfaceFuseToleranceCm"), -1.0);
			BuildParams.bCoincidentSurfaceMerge =
				ReadIntCVar(TEXT("Theatre.Nav.CoincidentSurfaceMerge"), 1) != 0;
			BuildParams.bMarkAnchoredPruning =
				ReadIntCVar(TEXT("Theatre.Nav.MarkAnchoredPruning"), 1) != 0;
			BuildParams.bMedianFilterWalkableArea =
				ReadIntCVar(TEXT("Theatre.Nav.MedianFilterWalkableArea"), 1) != 0;

			// MARK-ANCHORED PRUNING TAKES ONE PAIR, AND A GROUP HAS 2N MARKS.
			//
			// Anchoring to character 0's pair is correct ONLY while every character walks the same
			// connected walkable region: pruning keeps what is connected to the anchors, so any mark on
			// that same surface survives. That holds for a group walking one road. It fails the moment a
			// character starts on a disconnected island, whose marks would be pruned away and whose
			// solve would then report a false "unreachable".
			//
			// Deliberately not papered over: the per-character snap distances are logged below, and a
			// pruned mark shows up there as a large snap or an outright failure. If that happens, set
			// Theatre.Nav.MarkAnchoredPruning 0 and re-run before believing anything about the geometry.
			BuildParams.StartMarkUE = GRoster[0].StartUE;
			BuildParams.GoalMarkUE = GRoster[0].GoalUE;

			bBuilt = TheatreNavRecast::BuildRecastNavData(Soup, BuildParams, Build, Report);

			if (bBuilt)
			{
				bNavMeshReady = TheatreNavDetour::BuildDetourNavMesh(
					Build, Agent.GetValue(),
					BuildParams.CellSizeCm, BuildParams.CellHeightCm,
					TheatreNavDetour::DefaultMaxSearchNodes,
					NavHandle, Report);
			}
		}

		UE_LOG(LogTheatreNavGroup, Log, TEXT("\n%s"), *Report.ToDetailedString());

		if (!bGathered)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("=== NavGroupSolve FAILED (gather): %s ==="), *Report.Message);
			return;
		}
		if (!bBuilt)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("=== NavGroupSolve FAILED (recast): %s ==="), *Report.Message);
			return;
		}
		if (!bNavMeshReady)
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("=== NavGroupSolve FAILED (detour): %s ==="), *Report.Message);
			return;
		}

		// N queries, ONE navmesh. Each gets its own copy of the report so one character's snap distances
		// and failure reason cannot be overwritten by the next character's query.
		int32 SolvedCount = 0;

		for (int32 Index = 0; Index < GRoster.Num(); ++Index)
		{
			FGroupAgent& Member = GRoster[Index];
			Member.Path = TheatreNavQuery::FTheatreNavPath();

			FTheatreBakeReport QueryReport = Report;
			Member.bSolved = TheatreNavQuery::FindPath(
				NavHandle, Member.StartUE, Member.GoalUE, SnapXY, SnapZ, Member.Path, QueryReport);

			if (!Member.bSolved)
			{
				UE_LOG(LogTheatreNavGroup, Warning,
					TEXT("  [%d] INFEASIBLE: %s"), Index, *QueryReport.Message);
				continue;
			}

			++SolvedCount;

			UE_LOG(LogTheatreNavGroup, Log,
				TEXT("  [%d] %d waypoints, %.0fcm travelled for %.0fcm of separation, snap %.1f/%.1fcm, %d polys"),
				Index, Member.Path.WaypointsUE.Num(), Member.Path.GetPathLengthCm(),
				FVector::Dist(Member.StartUE, Member.GoalUE),
				Member.Path.SnapDistanceCm[0], Member.Path.SnapDistanceCm[1],
				Member.Path.CorridorPolyCount);

			for (int32 WaypointIndex = 0; WaypointIndex < Member.Path.WaypointsUE.Num(); ++WaypointIndex)
			{
				UE_LOG(LogTheatreNavGroup, Log, TEXT("      [%d][%d] %s"),
					Index, WaypointIndex, *Member.Path.WaypointsUE[WaypointIndex].ToString());
			}
		}

		// FORMATION, before the reports, so the census and the spread profile describe the paths that
		// will actually be driven rather than the baseline they replaced. Off by default: the whole
		// point of a measurement harness is that turning the fix on is a visible, reversible act.
		if (SolvedCount >= 2 && ReadIntCVar(TEXT("Theatre.Nav.Group.Formation"), 0) != 0)
		{
			BuildFormationPaths(
				NavHandle, GRoster, SnapXY, SnapZ,
				ReadFloatCVar(TEXT("Theatre.Nav.ComfortMarginCm"), 60.0),
				ReadFloatCVar(TEXT("Theatre.Nav.Group.MinSeparationCm"), 80.0));
		}

		if (SolvedCount >= 2)
		{
			ReportSharedWaypoints(GRoster, ReadFloatCVar(TEXT("Theatre.Nav.Group.ConvergenceCm"), 50.0));
			ReportSpreadProfile(GRoster, ReadIntCVar(TEXT("Theatre.Nav.Group.Stations"), 21));
		}
		else
		{
			UE_LOG(LogTheatreNavGroup, Error,
				TEXT("  Only %d of %d characters solved — no formation measurement is possible. Read ")
				TEXT("the snap distances above before changing anything else."),
				SolvedCount, GRoster.Num());
		}

		// Character 0's path goes to the existing single-agent drive spike so Theatre.NavDrive still has
		// something to consume straight after a group solve. Driving all N concurrently is deliberately
		// NOT done here: the drive spike owns one actor and one tick instrument, and quietly turning it
		// into an N-actor rig inside a measurement command is how a measurement starts changing its
		// subject.
		if (GRoster[0].bSolved)
		{
			TheatreNavDrive::StashSolvedPath(GRoster[0].Path, GRoster[0].StartUE, GRoster[0].GoalUE);
			UE_LOG(LogTheatreNavGroup, Log, TEXT("  Stashed character 0's path for Theatre.NavDrive."));
		}

		if (ReadIntCVar(TEXT("Theatre.Nav.Group.DrawPaths"), 1) != 0)
		{
			DrawSolvedPaths(World, GRoster);
		}

		if (ReadIntCVar(TEXT("Theatre.Nav.DumpObj"), 1) != 0)
		{
			FString ObjPath = Args.IsValidIndex(0) ? Args[0] : FString();
			if (ObjPath.IsEmpty())
			{
				const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
				ObjPath = FPaths::ConvertRelativePathToFull(
					FPaths::ProjectSavedDir() / TEXT("TheatreNav")
						/ FString::Printf(TEXT("group-%s.obj"), *Stamp));
			}

			TheatreNavObjDump::WriteSoup(Soup, ObjPath);

			const FString ObjStem = FPaths::GetBaseFilename(ObjPath, /*bRemovePath=*/false);

			TArray<FVector> NavVerts;
			TArray<int32> NavIndices;
			if (TheatreNavRecast::ExtractDetailMeshUE(Build, NavVerts, NavIndices))
			{
				const FString NavObjPath = ObjStem + TEXT("-navmesh.obj");
				TheatreNavObjDump::WriteTriangles(NavVerts, NavIndices, NavObjPath, TEXT("navmesh"));
				UE_LOG(LogTheatreNavGroup, Log, TEXT("Wrote navmesh OBJ: %s"), *NavObjPath);
			}

			// One ribbon per character, sharing the stem, so all of them plus the soup and the navmesh
			// load into a single Maya scene and line up. Widths and lifts are staggered per character so
			// overlapping ribbons stay tellable apart exactly where they coincide — which is the place
			// that matters.
			for (int32 Index = 0; Index < GRoster.Num(); ++Index)
			{
				if (!GRoster[Index].bSolved)
				{
					continue;
				}

				const FString PathObjPath = ObjStem + FString::Printf(TEXT("-path%d.obj"), Index);
				if (TheatreNavObjDump::WritePathRibbon(
						GRoster[Index].Path.WaypointsUE,
						/*InWidthCm=*/10.0 + 4.0 * Index,
						/*InZOffsetCm=*/5.0 + 2.0 * Index,
						PathObjPath))
				{
					UE_LOG(LogTheatreNavGroup, Log, TEXT("Wrote path OBJ [%d]: %s"), Index, *PathObjPath);
				}
			}
		}

		UE_LOG(LogTheatreNavGroup, Log,
			TEXT("=== NavGroupSolve END solved=%d/%d tris=%d total=%.4fs ==="),
			SolvedCount, GRoster.Num(), Report.TrianglesGathered, Report.TotalSeconds());
	}
}
