// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteTraversal.h"

#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreRouteJump.h"
#include "Components/TheatreNavDriverComponent.h"

#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "TheatreGround.h"
#include "USDStageActor.h"

namespace TheatreRouteTraversal
{
	namespace RC = TheatreRouteCrossing;
	namespace SW = TheatreGenAnimSolveWorld;

	namespace
	{
		FString LastSegment(const FString& PrimPath)
		{
			int32 Slash = INDEX_NONE;
			return PrimPath.FindLastChar(TEXT('/'), Slash) ? PrimPath.Mid(Slash + 1) : PrimPath;
		}

		bool ReadVec(const TSharedPtr<FJsonValue>& V, FVector& Out)
		{
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			if (!V.IsValid() || V->IsNull() || !V->TryGetArray(A) || !A || A->Num() != 3)
			{
				return false;
			}
			double X = 0.0, Y = 0.0, Z = 0.0;
			if (!(*A)[0].IsValid() || !(*A)[1].IsValid() || !(*A)[2].IsValid()
				|| !(*A)[0]->TryGetNumber(X) || !(*A)[1]->TryGetNumber(Y) || !(*A)[2]->TryGetNumber(Z))
			{
				return false;
			}
			Out = FVector(X, Y, Z);
			return true;
		}

		FString ReadStr(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			FString S;
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(S);
			}
			return S;
		}

		TSharedRef<FJsonValue> JNum(double V) { return MakeShared<FJsonValueNumber>(V); }
		TSharedRef<FJsonValue> JNull() { return MakeShared<FJsonValueNull>(); }
		TSharedRef<FJsonValue> JVec(const FVector& V)
		{
			TArray<TSharedPtr<FJsonValue>> A;
			A.Add(JNum(V.X)); A.Add(JNum(V.Y)); A.Add(JNum(V.Z));
			return MakeShared<FJsonValueArray>(A);
		}
		TSharedRef<FJsonValue> JStrArray(const TArray<FString>& In)
		{
			TArray<TSharedPtr<FJsonValue>> A;
			for (const FString& S : In) { A.Add(MakeShared<FJsonValueString>(S)); }
			return MakeShared<FJsonValueArray>(A);
		}

		/** The gait the clip is FIRST chosen for: the leg's authored walk / run / sprint, else (auto, blank) walk - the solver's own
		 *  choice for an auto leg with blank travel. An auto leg with an authored time may solve faster: SolveRouteTake re-selects. */
		FString InitialGait(const FString& Authored)
		{
			const int32 Index = GaitIndexOf(Authored);
			return Index == INDEX_NONE ? FString(TEXT("walk")) : FString(GaitNameOf(Index));
		}

		void Ignore(FTakeTraversal& Item, const FString& Code, const FString& Reason)
		{
			Item.bUsed = false;
			Item.PieceIndex = INDEX_NONE;
			Item.IgnoredCode = Code;
			Item.IgnoredReason = Reason;
		}

		/** Doc 91: a "jump" item (defined after the world probes it needs). */
		void ResolveJumpItem(const AUsdStageActor* StageActor, const TArray<FMarkFacts>& Marks, FTakeTraversal& Item, const FString& Gait,
			double StepSeconds);

		/** 2026-11-11 (vault-then-drop): the fall's arc swept like a jump's (defined after the world probes it needs). False = blocked
		 *  (Item.Resolved is then INVALID JUMP_ARC_BLOCKED). */
		bool SweepVaultDropItem(const AUsdStageActor* StageActor, FTakeTraversal& Item);

		/** Resolve one item with Gait and decide whether it is used (everything but the stitch pre-flight). */
		void ResolveItem(const AUsdStageActor* StageActor, const TArray<FMarkFacts>& Marks, FTakeTraversal& Item, const FString& Gait,
			double StepSeconds = 0.0)
		{
			if (Item.Event.Kind == TEXT("jump"))
			{
				ResolveJumpItem(StageActor, Marks, Item, Gait, StepSeconds);
				return;
			}
			Item.bUsed = false;
			Item.bStraddlesMark = false;
			Item.IgnoredCode.Reset();
			Item.IgnoredReason.Reset();
			Item.Resolved = FResolvedTraversal();
			Item.Resolved.Gait = Gait;
			const int32 M = Item.Event.MarkIndex;
			RC::FCrossingInput In;
			FString WhyNot;
			const TOptional<FVector> Next = Marks.IsValidIndex(M + 1) ? TOptional<FVector>(Marks[M + 1].Location) : TOptional<FVector>();
			if (!MakeCrossingInput(StageActor, Marks[M - 1].Location, Marks[M].Location, Next, Item.Event.Kind, Item.Event.ObstaclePath, In, WhyNot))
			{
				Item.Resolved.Code = Codes::NotEvaluated;
				Item.Resolved.Reason = WhyNot;
				Ignore(Item, Codes::NotEvaluated, WhyNot);
				return;
			}
			In.StoredPinPoint = Item.Event.CrossPoint;
			In.StoredPinDirection = Item.Event.CrossDirection;
			In.ForcedClass = Item.Event.ForcedClass; // an automatic climb's decided class (unset for a stored event)
			Item.Resolved = ResolveTraversal(In, Item.Event.Variant, Gait, ContinuesFromTop(Next.IsSet(), Marks[M].NumBeats), StepSeconds);
			if (Item.Resolved.bValid && Item.Resolved.VaultDrop.bVaultDrop)
			{
				SweepVaultDropItem(StageActor, Item); // 2026-11-11: the fall's arc must be clear (JUMP_ARC_BLOCKED otherwise)
			}
			if (!Item.Resolved.bValid)
			{
				Ignore(Item, Item.Resolved.Code, Item.Resolved.Reason);
				return;
			}
			const RC::FCrossingGeometry& G = Item.Resolved.Geometry;
			Item.bStraddlesMark = !RC::EndsOnTop(G.Class);
			if (Item.bStraddlesMark && Marks[M].NumBeats > 0)
			{
				Ignore(Item, Codes::PassMarkHasBeats, FString::Printf(
					TEXT("a %s mark is passed through mid-clip, so it cannot hold beats (it has %d) - move the beats to the mark before or after it"),
					RC::TraversalClassName(G.Class), Marks[M].NumBeats));
				return;
			}
			SW::FTraversalLeg& Leg = Item.Leg;
			Leg = SW::FTraversalLeg();
			Leg.ToMarkIndex = M;
			Leg.bStraddlesMark = Item.bStraddlesMark;
			// Lead ruling 2026-10-13: decided once by the crossing (ResolveTopArrival); the stitch, the solver and the bake read this flag.
			Leg.bLandingIsArrival = !Item.bStraddlesMark && Item.Resolved.Crossing.Arrival.bLandingIsArrival;
			Leg.TakeOffUE = Item.Resolved.Crossing.TakeOff;
			Leg.LandingUE = Item.Resolved.Crossing.Landing;
			Leg.SecondsToLedge = Item.Resolved.Clip.SecondsToLedge;
			Leg.SecondsToHandBack = Item.Resolved.Clip.SecondsToHandBack;
			Leg.EntrySpeedCmS = Item.Resolved.EntrySpeedCmS;
			// Route-baker/9: the walk after the clip starts at the clip's exit speed - and the bake now seeds the driver with exactly
			// this (WalkOnFromHandBack), so the model is true (WalkAfterHandBackStartCmS, the one rule).
			Leg.ExitSpeedCmS = WalkAfterHandBackStartCmS(Item.Resolved.ExitSpeedCmS);
			Leg.ClipGaitIndex = GaitIndexOf(Item.Resolved.Entry.Gait);
			Leg.Label = FString::Printf(TEXT("%s over %s"), RC::TraversalClassName(G.Class), *LastSegment(Item.Event.ObstaclePath));
			if (Item.Resolved.VaultDrop.bVaultDrop)
			{
				// 2026-11-11 (vault-then-drop): the piece is the clip to its hand-back C plus the fall, in whole steps (the bake stops the clip
				// on step hand-off + ClipSteps and lands on step hand-off + ClipSteps + N); the landing is the fall's (Crossing.Landing).
				Leg.SecondsToHandBack = TheatreRouteJump::VaultDropPieceSeconds(Item.Resolved.VaultDrop);
				Leg.Label = FString::Printf(TEXT("%s over %s, drop %.0f cm"), RC::TraversalClassName(G.Class), *LastSegment(Item.Event.ObstaclePath),
					Item.Resolved.VaultDrop.DropCm);
			}
			Item.bUsed = true;
		}

		/** Lead ruling 2026-10-13 (additive JSON): a USED mantle / climb's arrival - {at_landing, landing_past_mark_cm, landing_off_mark_cm,
		 *  arrives_at (UE cm: the landing, or the authored mark), text}; null for a vault / hurdle or an unused item. */
		TSharedRef<FJsonValue> ArrivalToJson(const FTakeTraversal& Item)
		{
			const RC::FTopArrival& A = Item.Resolved.Crossing.Arrival;
			if (!Item.bUsed || Item.bStraddlesMark || !A.bEndsOnTop)
			{
				return JNull();
			}
			const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
			J->SetBoolField(TEXT("at_landing"), Item.Leg.bLandingIsArrival);
			J->SetNumberField(TEXT("landing_past_mark_cm"), A.LandingPastMarkCm);
			J->SetNumberField(TEXT("landing_off_mark_cm"), A.LandingOffMarkCm);
			J->SetField(TEXT("arrives_at"), JVec(Item.Leg.bLandingIsArrival ? Item.Leg.LandingUE
				: Item.Resolved.Crossing.Geometry.PinPoint)); // PinPoint = the obstacle mark's authored location (rules 1-3)
			J->SetStringField(TEXT("text"), Item.Leg.bLandingIsArrival ? RC::DescribeTopArrival(A)
				: FString::Printf(TEXT("lands %.0f cm short of the mark and walks forward to it on the top"), -A.LandingPastMarkCm));
			return MakeShared<FJsonValueObject>(J);
		}

		/** The preview's mark -> driven point rule (a non-PASS mark maps to exactly one sharp driven vertex; a PASS has no beats). */
		bool DefaultMapSolvedPath(const SW::FWorldSolveOutput& Solve, TheatreRouteTiming::FSolvedPath& OutPath, FString& OutError)
		{
			const TheatreGenAnimSolver::FSolveResult& S = Solve.Solved;
			const int32 NumMarks = Solve.MarkWaypointIndex.Num();
			if (S.Marks.Num() != NumMarks || S.DrivenSourceIndex.Num() != S.DrivenPoints.Num())
			{
				OutError = FString::Printf(TEXT("solver returned %d marks / %d mark waypoints / %d driven sources for %d driven points."),
					S.Marks.Num(), NumMarks, S.DrivenSourceIndex.Num(), S.DrivenPoints.Num());
				return false;
			}
			OutPath.Points = S.DrivenPoints;
			OutPath.MarkPointIndex.Init(INDEX_NONE, NumMarks);
			for (int32 I = 0; I < NumMarks; ++I)
			{
				if (S.Marks[I].Kind == TheatreGenAnimSolver::EMarkKind::Pass)
				{
					continue;
				}
				int32 Hit = INDEX_NONE;
				int32 Hits = 0;
				for (int32 D = 0; D < S.DrivenSourceIndex.Num(); ++D)
				{
					if (S.DrivenSourceIndex[D] == Solve.MarkWaypointIndex[I])
					{
						Hit = D;
						++Hits;
					}
				}
				OutPath.MarkPointIndex[I] = Hits == 1 ? Hit : INDEX_NONE;
			}
			return true;
		}
	}

	// ---- the shared readers ----------------------------------------------------------------------------------------------------

	double ReadAgentRadiusCm()
	{
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Nav.AgentRadiusCm")))
		{
			const float Value = Var->GetFloat();
			if (Value > 0.f)
			{
				return Value;
			}
		}
		return 34.0;
	}

	bool ReadObstacleBox(const AUsdStageActor& StageActor, const FString& ObstaclePath, RC::FObstacleBox& OutBox, FString& OutError)
	{
		USceneComponent* Root = StageActor.GetGeneratedComponent(ObstaclePath);
		if (!Root)
		{
			OutError = FString::Printf(TEXT("%s has nothing generated on the stage (is it loaded and visible?)"), *ObstaclePath);
			return false;
		}
		const FString Source = StageActor.GetSourcePrimPath(Root);
		if (!Source.IsEmpty() && Source != ObstaclePath)
		{
			OutError = FString::Printf(TEXT("%s is folded into %s on the stage, so its own bounds cannot be measured"), *ObstaclePath, *Source);
			return false;
		}
		const FTransform Frame(Root->GetComponentQuat(), Root->GetComponentLocation());
		TArray<USceneComponent*> Parts;
		Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Parts);
		Parts.Add(Root);
		FBox Local(ForceInit);
		for (const USceneComponent* Part : Parts)
		{
			const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Part);
			if (!Primitive || !Primitive->IsRegistered())
			{
				continue;
			}
			const FBox Box = Primitive->CalcBounds(Primitive->GetComponentTransform().GetRelativeTransform(Frame)).GetBox();
			if (Box.IsValid)
			{
				Local += Box;
			}
		}
		if (!Local.IsValid)
		{
			OutError = FString::Printf(TEXT("%s has no geometry with bounds on the stage"), *ObstaclePath);
			return false;
		}
		OutBox.BoxToWorld = FTransform(Frame.GetRotation(), Frame.TransformPositionNoScale(Local.GetCenter()));
		OutBox.HalfExtentCm = Local.GetExtent();
		return true;
	}

	RC::FGroundQuery MakeStageGroundQuery(UWorld* World, double FromZ, double ToZ)
	{
		const TWeakObjectPtr<UWorld> WeakWorld(World);
		return [WeakWorld, FromZ, ToZ](const FVector& Point) -> TOptional<double>
		{
			UWorld* W = WeakWorld.Get();
			if (!W)
			{
				return TOptional<double>();
			}
			FCollisionObjectQueryParams ObjectParams;
			ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
			ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
			FCollisionQueryParams QueryParams;
			QueryParams.bTraceComplex = true;
			FHitResult Hit;
			if (!TheatreGround::TraceStageGround(W, Hit, FVector(Point.X, Point.Y, FromZ), FVector(Point.X, Point.Y, ToZ), ObjectParams, QueryParams))
			{
				return TOptional<double>();
			}
			return Hit.ImpactPoint.Z;
		};
	}

	bool MakeCrossingInput(const AUsdStageActor* StageActor, const FVector& Prev, const FVector& Mark, const TOptional<FVector>& Next,
		const FString& Kind, const FString& ObstaclePath, RC::FCrossingInput& OutIn, FString& OutWhyNot)
	{
		if (!RC::ParseEventKind(Kind, OutIn.Kind))
		{
			OutWhyNot = FString::Printf(TEXT("'%s' is not a traversal kind (vault, hurdle or mantle)"), *Kind);
			return false;
		}
		if (!StageActor)
		{
			OutWhyNot = TEXT("no stage is open");
			return false;
		}
		if (!StageActor->GetWorld())
		{
			OutWhyNot = TEXT("the stage is not in a world");
			return false;
		}
		FString BoxError;
		if (!ReadObstacleBox(*StageActor, ObstaclePath, OutIn.Obstacle, BoxError))
		{
			OutWhyNot = BoxError;
			return false;
		}
		OutIn.Prev = Prev;
		OutIn.Mark = Mark;
		OutIn.Next = Next;
		// From well above the obstacle's top to well below its base (and below every mark involved): the ground in front of a face,
		// under a take-off and under a landing all lie in that span on any stage Theatre edits.
		const double TopZ = OutIn.Obstacle.BoxToWorld.GetLocation().Z + OutIn.Obstacle.HalfExtentCm.Z;
		double LowZ = OutIn.Obstacle.BoxToWorld.GetLocation().Z - OutIn.Obstacle.HalfExtentCm.Z;
		LowZ = FMath::Min3(LowZ, Prev.Z, Mark.Z);
		if (Next.IsSet())
		{
			LowZ = FMath::Min(LowZ, Next->Z);
		}
		OutIn.GroundZAt = MakeStageGroundQuery(StageActor->GetWorld(), TopZ + 200.0, LowZ - 1000.0);
		OutIn.AgentRadiusCm = ReadAgentRadiusCm();
		OutIn.ObstacleName = LastSegment(ObstaclePath);
		return true;
	}

	bool SuggestedPassMarkLocation(const RC::FObstacleBox& Box, const FVector& From, const FVector& To, FVector& OutAt)
	{
		// Moved verbatim from UTheatreRouteEditService::SubmitSuggestedTraversal (2026-10-14) so the preview's "accept" is the same number.
		// Chosen reading (not in the ruling's words): on the line, so the approach and the exit are collinear, centred on the obstacle.
		const FVector LocalFrom = Box.BoxToWorld.InverseTransformPositionNoScale(From);
		const FVector LocalTo = Box.BoxToWorld.InverseTransformPositionNoScale(To);
		double Enter = 0.0;
		double Leave = 1.0;
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const double Delta = LocalTo[Axis] - LocalFrom[Axis];
			const double Half = Box.HalfExtentCm[Axis];
			if (FMath::Abs(Delta) < UE_KINDA_SMALL_NUMBER)
			{
				if (FMath::Abs(LocalFrom[Axis]) > Half)
				{
					Leave = Enter; // parallel to this slab and outside it
				}
				continue;
			}
			double Near = (-Half - LocalFrom[Axis]) / Delta;
			double Far = (Half - LocalFrom[Axis]) / Delta;
			if (Near > Far)
			{
				Swap(Near, Far);
			}
			Enter = FMath::Max(Enter, Near);
			Leave = FMath::Min(Leave, Far);
		}
		if (Leave - Enter < UE_KINDA_SMALL_NUMBER)
		{
			return false;
		}
		OutAt = From + (To - From) * (0.5 * (Enter + Leave));
		OutAt.Z = Box.BoxToWorld.GetLocation().Z + Box.HalfExtentCm.Z;
		return true;
	}

	void SuggestedPassPin(const RC::FCrossingGeometry* Geometry, const FVector& Prev, const FVector& Mark, FVector& OutPoint, FVector& OutDirection)
	{
		// The fallback pin first (RteComputePin's): the mark itself and the straight approach; replaced by the crossing's when it named one.
		OutPoint = Mark;
		OutDirection = FVector(Mark.X - Prev.X, Mark.Y - Prev.Y, 0.0).GetSafeNormal();
		if (Geometry && !Geometry->PinDirection.IsNearlyZero())
		{
			OutPoint = Geometry->PinPoint;
			OutDirection = Geometry->PinDirection;
		}
	}

	ESuggestedPassRefusal ComputeSuggestedPassAccept(const AUsdStageActor* StageActor, const FVector& From, const FVector& To, const FString& Kind,
		const FString& ObstaclePath, FSuggestedPassAccept& Out, FString& OutWhy)
	{
		Out = FSuggestedPassAccept();
		OutWhy.Reset();
		RC::FObstacleBox Box;
		if (!StageActor)
		{
			OutWhy = TEXT("no stage is open to measure the obstacle on");
			return ESuggestedPassRefusal::ObstacleUnreadable;
		}
		if (!ReadObstacleBox(*StageActor, ObstaclePath, Box, OutWhy))
		{
			return ESuggestedPassRefusal::ObstacleUnreadable;
		}
		if (!SuggestedPassMarkLocation(Box, From, To, Out.MarkLocation))
		{
			return ESuggestedPassRefusal::NoCrossing;
		}
		if (FVector(Out.MarkLocation.X - From.X, Out.MarkLocation.Y - From.Y, 0.0).Size() < 1.0)
		{
			return ESuggestedPassRefusal::SamePlace; // RteComputePin's "in the same place" refusal
		}
		// The pin against the take as it will be after the insert: previous mark From, next mark To (RteComputePin on that view).
		RC::FCrossingInput In;
		FString WhyNot;
		if (!MakeCrossingInput(StageActor, From, Out.MarkLocation, TOptional<FVector>(To), Kind, ObstaclePath, In, WhyNot))
		{
			SuggestedPassPin(nullptr, From, Out.MarkLocation, Out.CrossPoint, Out.CrossDirection);
			Out.Reason = WhyNot;
			return ESuggestedPassRefusal::None;
		}
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		Out.bEvaluated = true;
		Out.bGeometryValid = G.bValid;
		Out.Code = G.Code;
		Out.Reason = G.Reason;
		SuggestedPassPin(&G, From, Out.MarkLocation, Out.CrossPoint, Out.CrossDirection);
		return ESuggestedPassRefusal::None;
	}

	TSharedRef<FJsonObject> SuggestedPassAcceptToJson(const FSuggestedPassAccept& Accept, const FString& ObstaclePath)
	{
		const TSharedRef<FJsonObject> Acc = MakeShared<FJsonObject>();
		Acc->SetStringField(TEXT("insert_before_mark"), Accept.InsertBeforeMark);
		Acc->SetField(TEXT("mark_location"), JVec(Accept.MarkLocation));
		const TSharedRef<FJsonObject> Ev = MakeShared<FJsonObject>();
		Ev->SetStringField(TEXT("kind"), TEXT("vault"));
		Ev->SetStringField(TEXT("obstacle_path"), ObstaclePath);
		Ev->SetField(TEXT("cross_point"), JVec(Accept.CrossPoint));
		Ev->SetField(TEXT("cross_direction"), JVec(FVector(Accept.CrossDirection.X, Accept.CrossDirection.Y, 0.0)));
		Ev->SetBoolField(TEXT("pinned"), true);
		Acc->SetObjectField(TEXT("event"), Ev);
		return Acc;
	}

	bool HeightKnown(const RC::FCrossingGeometry& G)
	{
		namespace C = RC::Codes;
		if (G.bValid)
		{
			return true;
		}
		for (const TCHAR* Code : { C::NotAnObstacle, C::MarkNotOnTop, C::NoNextMark, C::ExitNotFarSide, C::ExitTooOblique, C::BadPin, C::PinStale })
		{
			if (G.Code == Code)
			{
				return true;
			}
		}
		return false;
	}

	int32 GaitIndexOf(const FString& Gait)
	{
		if (Gait.Equals(TEXT("walk"), ESearchCase::IgnoreCase)) { return 0; }
		if (Gait.Equals(TEXT("run"), ESearchCase::IgnoreCase)) { return 1; }
		if (Gait.Equals(TEXT("sprint"), ESearchCase::IgnoreCase)) { return 2; }
		return INDEX_NONE;
	}

	const TCHAR* GaitNameOf(int32 GaitIndex)
	{
		static const TCHAR* Names[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		return Names[FMath::Clamp(GaitIndex, 0, 2)];
	}

	namespace
	{
		FResolvedTraversal ResolveTraversalOnce(const RC::FCrossingInput& In, const FString& Variant, const FString& Gait, bool bContinuesFromTop);
	}

	namespace
	{
		/** 2026-11-11 - VAULT-THEN-DROP (lead: "do the vault then drop now"; TheatreRouteJump::PlanVaultDrop). A VALID vault / hurdle whose
		 *  far floor is more than GVaultDropMinCm below its take-off: the clip hands the root to a fall at its hand-back (C), the fall's
		 *  landing becomes the traversal's landing and its horizontal speed the walk on's carry. Refused = the item is INVALID with the
		 *  fall's code (NO_ROOM_TO_LAND, VAULT_DROP_NO_SPEED, JUMP_FLIGHT_TOO_LONG) - never the old silent hand-back in mid-air. Every
		 *  other result (mantle / climb, a level or higher far side, an invalid crossing) returns untouched. */
		void ApplyVaultDrop(FResolvedTraversal& R, const RC::FCrossingInput& In, double StepSeconds)
		{
			if (!R.bValid || R.bJump || RC::EndsOnTop(R.Geometry.Class)
				|| !TheatreRouteJump::IsVaultThenDrop(R.Geometry.Class, R.Crossing.TakeOff.Z, R.Crossing.Landing.Z))
			{
				return;
			}
			TheatreRouteJump::FVaultDropInput V;
			V.Class = R.Geometry.Class;
			V.TakeOff = R.Crossing.TakeOff;
			V.FlatLanding = R.Crossing.Landing;
			V.Direction = R.Geometry.CrossDirection;
			V.HandBackHorizontalSpeedCmS = R.Clip.HandBackHorizontalSpeedCmS;
			V.HandBackVerticalSpeedCmS = R.Clip.HandBackVerticalSpeedCmS;
			V.ClipSecondsToHandBack = R.Clip.SecondsToHandBack;
			V.GroundAt = In.GroundZAt;
			V.ObstacleName = In.ObstacleName;
			V.ClipName = R.Entry.ObjectPath;
			V.Next = In.Next;
			V.Dt = StepSeconds > 0.0 ? StepSeconds : TheatreRouteJump::RouteStepSeconds();
			R.VaultDrop = TheatreRouteJump::PlanVaultDrop(V);
			R.Warnings.Append(R.VaultDrop.Warnings);
			if (!R.VaultDrop.bValid)
			{
				R.bValid = false;
				R.Code = R.VaultDrop.Code;
				R.Reason = R.VaultDrop.Reason;
				R.Crossing.bValid = false;
				R.Crossing.Code = R.VaultDrop.Code;
				R.Crossing.Reason = R.VaultDrop.Reason;
				return;
			}
			R.Crossing.Landing = R.VaultDrop.Landing;
			R.ExitSpeedCmS = R.VaultDrop.Plan.HorizontalSpeedCmS;
		}
	}

	FResolvedTraversal ResolveTraversal(const RC::FCrossingInput& In, const FString& Variant, const FString& Gait, bool bContinuesFromTop, double StepSeconds)
	{
		FResolvedTraversal First = ResolveTraversalOnce(In, Variant, Gait, bContinuesFromTop);

		// 2026-11-11 (the sh002 balcony: jump across, then vault the railing over the drop). The approach comes along a RAISED floor - the
		// mark before stands on the floor in front of the face - but the clip's take-off falls off that floor's edge onto the level below
		// (the run vault takes off ~4.9 m out; the balcony had ~4.3 m). The second pass below would then measure the obstacle from the
		// street (450 cm) and the leg would try to walk ONTO the railing. Instead: the class's standing clip (its take-off is near the
		// face); if even that falls off, refuse in plain words (NO_RUN_UP). Not for a take-off ABOVE the face floor, nor for an approach
		// that comes from the lower level (the mark before is not on the face's floor): those keep the second pass, unchanged.
		auto TakeOffOffTheEdge = [&In](const FResolvedTraversal& R) -> bool
		{
			return R.bGeometryValid && R.Crossing.TakeOffSurfaceZ.IsSet()
				&& R.Geometry.FaceGroundZ - *R.Crossing.TakeOffSurfaceZ > TheatreRouteJump::GVaultDropMinCm
				&& FMath::Abs(In.Prev.Z - R.Geometry.FaceGroundZ) <= TheatreRouteJump::GVaultDropMinCm;
		};
		if (!In.TakeOffSurfaceZ.IsSet() && TakeOffOffTheEdge(First))
		{
			const FString Obstacle = In.ObstacleName.IsEmpty() ? FString(TEXT("the obstacle")) : In.ObstacleName;
			const double RunTakeOffCm = First.Clip.TakeOffToLedgeCm;
			if (!Gait.Equals(GStandGait, ESearchCase::IgnoreCase))
			{
				FResolvedTraversal Stand = ResolveTraversalOnce(In, Variant, GStandGait, bContinuesFromTop);
				if (Stand.bValid && Stand.Entry.Gait.Equals(GStandGait, ESearchCase::IgnoreCase) && !TakeOffOffTheEdge(Stand))
				{
					Stand.Warnings.Insert(FString::Printf(TEXT("%s takes off %.0f cm before %s's face - off the edge of the floor in front of it (%.0f cm lower there) - so the standing clip plays: the character stops before the obstacle"),
						*First.Entry.ObjectPath, RunTakeOffCm, *Obstacle, Stand.Geometry.FaceGroundZ - *First.Crossing.TakeOffSurfaceZ), 0);
					ApplyVaultDrop(Stand, In, StepSeconds);
					return Stand;
				}
			}
			First.bValid = false;
			First.Crossing.bValid = false;
			First.Code = First.Crossing.Code = RC::Codes::NoRunUp;
			First.Reason = First.Crossing.Reason = FString::Printf(TEXT("there is not enough floor in front of %s: %s takes off %.0f cm before its face, off the edge (%.0f cm lower there), and no standing clip fits either - move the mark before it back from the edge, or give the floor more room"),
				*Obstacle, *First.Entry.ObjectPath, RunTakeOffCm, First.Geometry.FaceGroundZ - *First.Crossing.TakeOffSurfaceZ);
			return First;
		}

		double TakeOffSurfaceZ = 0.0;
		if (!RC::WantsTakeOffSurfacePass(In, First.Crossing, TakeOffSurfaceZ))
		{
			ApplyVaultDrop(First, In, StepSeconds); // 2026-11-11: a no-op unless the far floor is lower than the take-off (vault / hurdle)
			return First; // the take-off stands on the surface the height was measured from: every floor crossing, unchanged
		}
		// The height is "top minus the surface the take-off stands on" (lead 2026-10-14): measure again from there - the class, the clip
		// and so the take-off may all change. Once only.
		RC::FCrossingInput Second = In;
		Second.TakeOffSurfaceZ = TakeOffSurfaceZ;
		FResolvedTraversal Out = ResolveTraversalOnce(Second, Variant, Gait, bContinuesFromTop);
		const FString Obstacle = In.ObstacleName.IsEmpty() ? FString(TEXT("the obstacle")) : In.ObstacleName;
		Out.Warnings.Insert(FString::Printf(TEXT("the take-off stands %.0f cm %s the ground in front of %s's face: the height is measured from the take-off's surface (%.0f cm)"),
			FMath::Abs(TakeOffSurfaceZ - First.Geometry.FaceGroundZ), TakeOffSurfaceZ >= First.Geometry.FaceGroundZ ? TEXT("above") : TEXT("below"),
			*Obstacle, Out.bGeometryValid ? Out.Geometry.HeightCm : First.Geometry.TopZ - RC::HeightReferenceZ(TakeOffSurfaceZ)), 0);
		if (Out.Crossing.TakeOffSurfaceZ.IsSet() && FMath::Abs(*Out.Crossing.TakeOffSurfaceZ - TakeOffSurfaceZ) > RC::GSameSurfaceToleranceCm)
		{
			Out.Warnings.Add(FString::Printf(TEXT("the re-chosen clip %s takes off on a surface %.0f cm from the one the height was measured from - it plays as chosen (re-measured once only)"),
				*Out.Entry.ObjectPath, FMath::Abs(*Out.Crossing.TakeOffSurfaceZ - TakeOffSurfaceZ)));
		}
		ApplyVaultDrop(Out, Second, StepSeconds); // 2026-11-11: a no-op unless the far floor is lower than the take-off (vault / hurdle)
		return Out;
	}

	namespace
	{
	FResolvedTraversal ResolveTraversalOnce(const RC::FCrossingInput& In, const FString& Variant, const FString& Gait, bool bContinuesFromTop)
	{
		FResolvedTraversal Out;
		Out.Gait = Gait;
		Out.bEvaluated = true;
		Out.Geometry = RC::ResolveCrossingGeometry(In);
		// Size bands are guidelines (lead 2026-10-13): what the geometry found outside them is a warning, kept even when a rule fails.
		Out.Warnings = Out.Geometry.Warnings;
		if (!Out.Geometry.bValid)
		{
			Out.Code = Out.Geometry.Code;
			Out.Reason = Out.Geometry.Reason;
			return Out;
		}
		Out.bGeometryValid = true;

		// The clip: chosen exactly as the bake chooses it (TheatreBeatClips), then placed (rule 6).
		TheatreBeatClips::FTraversalClipList List;
		FString ClipError;
		if (!TheatreBeatClips::LoadTraversalClips(List, ClipError))
		{
			Out.Code = Codes::Clip;
			Out.Reason = ClipError;
			return Out;
		}
		TArray<FString> ClipWarnings;
		const bool bSelected = TheatreBeatClips::SelectTraversalClip(List, Out.Geometry.Class, Gait, Out.Geometry.HeightCm, Variant,
			Out.Entry, Out.ClipHow, ClipError, ClipWarnings);
		Out.Warnings.Append(ClipWarnings);
		if (!bSelected)
		{
			Out.Code = Codes::Clip;
			Out.Reason = ClipError;
			return Out;
		}
		TheatreBeatClips::FTraversalFacts Facts;
		if (!TheatreBeatClips::ReadTraversalFacts(Out.Entry.ObjectPath, Out.Geometry.Class, Facts, ClipError, bContinuesFromTop))
		{
			Out.Code = Codes::Clip;
			Out.Reason = ClipError;
			return Out;
		}
		Out.Clip = TheatreBeatClips::MakeTraversalGeometry(Facts, Out.Entry);
		Out.EntrySpeedCmS = Facts.EntrySpeedCmS;
		Out.ExitSpeedCmS = Facts.ExitSpeedCmS;
		Out.bMovementInput = Facts.bMovementInput;
		Out.Crossing = RC::PlaceTakeOffAndLanding(In, Out.Geometry, Out.Clip);
		Out.bValid = Out.Crossing.bValid;
		Out.Code = Out.Crossing.bValid ? FString() : Out.Crossing.Code;
		Out.Reason = Out.Crossing.bValid ? FString() : Out.Crossing.Reason;
		Out.Warnings = Out.Crossing.Warnings; // the geometry's warnings plus the placement's
		Out.Warnings.Append(ClipWarnings);
		if (!Facts.BackWindowNote.IsEmpty())
		{
			// 2026-10-14: a BackLedge / BackFloor window the planner cannot measure - the bake still warps it, so the landing may differ.
			Out.Warnings.Add(FString::Printf(TEXT("%s: %s - its landing is measured from the front ledge, but the bake warps that window too: expect the hand-back away from the planned landing"),
				*Out.Entry.ObjectPath, *Facts.BackWindowNote));
		}
		return Out;
	}
	} // namespace

	bool WantsStandingClip(const TheatreGenAnimSolver::FLegResult& Leg, int32 PieceIndex, const FString& Gait, const FString& Variant)
	{
		return PieceIndex != INDEX_NONE && Leg.TakeOffShortOfEntryPiece == PieceIndex && Variant.IsEmpty()
			&& Leg.ReachableTakeOffSpeedCmS < (1.0 - GRunClipEntryToleranceFrac) * Leg.TakeOffSpeedCmS // route-baker/9: within 15 % = keep
			&& !Gait.Equals(GStandGait, ESearchCase::IgnoreCase);
	}

	// ---- a whole take ----------------------------------------------------------------------------------------------------------

	const TCHAR* LexToString(ETraversalSource Source)
	{
		return Source == ETraversalSource::Auto ? TEXT("auto") : TEXT("stored");
	}

	FString ResolveObstaclePrimPath(const FString& AnyPrimPath)
	{
		// The tray's rule (TheatreEditor FTheatreBlockingMode::ResolveObstaclePrimPath), here so the Theatre module's preview / bake
		// resolve the same obstacle the tray picks.
		FString PrimOnly = AnyPrimPath;
		int32 DotIndex = INDEX_NONE;
		if (PrimOnly.FindChar(TEXT('.'), DotIndex))
		{
			PrimOnly.LeftInline(DotIndex);
		}
		TArray<FString> Segments;
		PrimOnly.ParseIntoArray(Segments, TEXT("/"), /*bCullEmpty*/ true);
		if (Segments.Num() < 4 || Segments[0] != TEXT("world"))
		{
			return FString();
		}
		const FString& Category = Segments[2];
		if (Category == TEXT("prp") || Category == TEXT("fol"))
		{
			return FString::Printf(TEXT("/%s/%s/%s/%s"), *Segments[0], *Segments[1], *Segments[2], *Segments[3]);
		}
		if (Category == TEXT("env"))
		{
			return TEXT("/") + FString::Join(Segments, TEXT("/"));
		}
		return FString();
	}

	namespace
	{
		/** The most specific stage prim a hit component was generated from, walking up its attach chain; empty if none. */
		FString HitPrimPath(const AUsdStageActor& StageActor, const UPrimitiveComponent* Hit)
		{
			for (const USceneComponent* C = Hit; C; C = C->GetAttachParent())
			{
				const FString Path = StageActor.GetSourcePrimPath(C);
				if (!Path.IsEmpty())
				{
					return Path;
				}
				if (C == StageActor.GetRootComponent())
				{
					break;
				}
			}
			return FString();
		}

		/** Probe-up from a mark: a mark authored a little above its surface still finds it. */
		constexpr double GProbeUpCm = 100.0;
		/** The nearest-walkable search slabs (see ProbeClimbAtMark). */
		constexpr double GProbeSlabCm = 40.0;
	}

	TheatreRouteDetect::FClimbProbe ProbeClimbAtMark(UWorld* World, const AUsdStageActor* StageActor, const SW::FWorldNavmesh& Nav,
		const FVector& StartUE, const FVector& MarkUE)
	{
		namespace RD = TheatreRouteDetect;
		RD::FClimbProbe Probe;
		Probe.Mark = MarkUE;
		if (!World || !Nav.bOk)
		{
			return Probe;
		}
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true;
		FHitResult Hit;
		if (!TheatreGround::TraceStageGround(World, Hit, MarkUE + FVector(0, 0, GProbeUpCm), MarkUE - FVector(0, 0, 1000.0), ObjectParams, QueryParams))
		{
			return Probe;
		}
		Probe.SurfaceZ = Hit.ImpactPoint.Z;
		const FVector Surface(MarkUE.X, MarkUE.Y, Hit.ImpactPoint.Z);

		// Reachable: a path from START that ends within a step of the surface (a top kept as an island, or the ground a mark snapped
		// down to, is not).
		TheatreNavQuery::FTheatreNavPath Path;
		FTheatreBakeReport Report = Nav.Report;
		if (TheatreNavQuery::FindPath(Nav.Handle, StartUE, Surface, Nav.SnapXY, Nav.SnapZ, Path, Report) && Path.WaypointsUE.Num() > 0)
		{
			const FVector& End = Path.WaypointsUE.Last();
			Probe.bReachable = FMath::Abs(End.Z - Surface.Z) <= RD::GStepUpCm && FVector::Dist2D(End, Surface) <= Nav.SnapXY + 1.0;
		}
		if (Probe.bReachable)
		{
			return Probe;
		}
		// Off the walkable surface: which obstacle is the mark standing on (only measured here - a reachable mark needs none).
		if (StageActor)
		{
			Probe.ObstaclePath = ResolveObstaclePrimPath(HitPrimPath(*StageActor, Hit.GetComponent()));
			RC::FObstacleBox Box;
			FString BoxError;
			if (!Probe.ObstaclePath.IsEmpty() && ReadObstacleBox(*StageActor, Probe.ObstaclePath, Box, BoxError))
			{
				Probe.ObstacleBox = Box;
			}
		}
		// The nearest walkable point below: slab by slab, the first slab with one wins.
		for (double Top = RD::GProbeTopGapCm; Top < RD::GProbeDepthCm; Top += GProbeSlabCm)
		{
			const double HalfZ = 0.5 * FMath::Min(GProbeSlabCm, RD::GProbeDepthCm - Top);
			FVector Found;
			if (TheatreNavQuery::SnapPointToNavMesh(Nav.Handle, Surface - FVector(0, 0, Top + HalfZ), RD::GNearWalkableSearchCm, HalfZ, Found)
				&& FVector::Dist2D(Found, Surface) <= RD::GNearWalkableSearchCm)
			{
				Probe.NearestWalkable = Found;
				break;
			}
		}
		return Probe;
	}

	TheatreRouteDetect::FLegFromTop ProbeLegFromTop(UWorld* World, const SW::FWorldNavmesh& EveryMarkNav, const FVector& StartUE, double StartSurfaceZ,
		const FVector& MarkUE, double MarkSurfaceZ)
	{
		namespace RD = TheatreRouteDetect;
		RD::FLegFromTop Top;
		Top.Start = StartUE;
		Top.StartSurfaceZ = StartSurfaceZ;
		Top.bEveryMarkNavOk = EveryMarkNav.bOk;
		const FVector StartSurface(StartUE.X, StartUE.Y, StartSurfaceZ);
		const FVector MarkSurface(MarkUE.X, MarkUE.Y, MarkSurfaceZ);

		// Joined: a path between the two surfaces, both ends checked (a point on a small top snaps down to the floor).
		if (EveryMarkNav.bOk)
		{
			TheatreNavQuery::FTheatreNavPath Path;
			FTheatreBakeReport Report = EveryMarkNav.Report;
			if (TheatreNavQuery::FindPath(EveryMarkNav.Handle, StartSurface, MarkSurface, EveryMarkNav.SnapXY, EveryMarkNav.SnapZ, Path, Report)
				&& Path.WaypointsUE.Num() > 0)
			{
				const FVector& First = Path.WaypointsUE[0];
				const FVector& Last = Path.WaypointsUE.Last();
				Top.bJoined = FMath::Abs(First.Z - StartSurfaceZ) <= RD::GStepUpCm && FVector::Dist2D(First, StartSurface) <= EveryMarkNav.SnapXY + 1.0
					&& FMath::Abs(Last.Z - MarkSurfaceZ) <= RD::GStepUpCm && FVector::Dist2D(Last, MarkSurface) <= EveryMarkNav.SnapXY + 1.0;
			}
		}

		// The ground along the straight line, start and mark included.
		const double Length = FVector::Dist2D(StartUE, MarkUE);
		const int32 Steps = FMath::Max(1, FMath::CeilToInt32(Length / RD::GLegProfileStepCm));
		const RC::FGroundQuery Ground = MakeStageGroundQuery(World, FMath::Max(StartSurfaceZ, MarkSurfaceZ) + GProbeUpCm,
			FMath::Min(StartSurfaceZ, MarkSurfaceZ) - 1000.0);
		TArray<TOptional<double>> Profile;
		Profile.Reserve(Steps + 1);
		for (int32 I = 0; I <= Steps; ++I)
		{
			Profile.Add(Ground(FMath::Lerp(StartSurface, MarkSurface, double(I) / double(Steps))));
		}
		Top.Profile = RD::ClassifyLegProfile(StartSurfaceZ, Profile);
		return Top;
	}

	namespace
	{
		/** The obstacle prim the stage surface under Point belongs to (ResolveObstaclePrimPath of the hit prim, else the hit prim
		 *  itself); empty when there is none. */
		FString SurfacePrimUnder(UWorld* World, const AUsdStageActor* StageActor, const FVector& Point)
		{
			if (!World || !StageActor)
			{
				return FString();
			}
			FCollisionObjectQueryParams ObjectParams;
			ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
			ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
			FCollisionQueryParams QueryParams;
			QueryParams.bTraceComplex = true;
			FHitResult Hit;
			if (!TheatreGround::TraceStageGround(World, Hit, Point + FVector(0, 0, GProbeUpCm), Point - FVector(0, 0, 1000.0), ObjectParams, QueryParams))
			{
				return FString();
			}
			const FString Prim = HitPrimPath(*StageActor, Hit.GetComponent());
			const FString Obstacle = ResolveObstaclePrimPath(Prim);
			return Obstacle.IsEmpty() ? Prim : Obstacle;
		}

		/** Doc 91 section 4 (JUMP_ARC_BLOCKED), review fix 2: a capsule (agent radius - GSweepRadiusShrinkCm, Theatre.Nav.AgentHeightCm
		 *  tall, its bottom GSweepLiftCm above the feet) swept along one arc step, complex, static + dynamic objects, ALL hits; the first
		 *  that TheatreRouteJump::FirstArcBlocker counts blocks: blocking, not overlapping at the step's start, stage ground (no pawn /
		 *  character proxy / nav mark / editor-only helper - TheatreGround::IsStageGround), and not on IgnoredPrims (the surfaces the jump
		 *  leaves and lands on: a slow step-off's capsule clips the corner of its own top). */
		TheatreRouteJump::FArcSweep MakeArcSweep(UWorld* World, const AUsdStageActor* StageActor, const TSet<FString>& IgnoredPrims)
		{
			const TWeakObjectPtr<UWorld> WeakWorld(World);
			const TWeakObjectPtr<const AUsdStageActor> WeakStage(StageActor);
			const double Radius = FMath::Max(1.0, ReadAgentRadiusCm() - TheatreRouteJump::GSweepRadiusShrinkCm);
			double HeightCm = 180.0;
			if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Nav.AgentHeightCm")))
			{
				HeightCm = Var->GetFloat() > 0.f ? Var->GetFloat() : HeightCm;
			}
			const double HalfHeight = FMath::Max(Radius, 0.5 * HeightCm);
			return [WeakWorld, WeakStage, Radius, HalfHeight, IgnoredPrims](const FVector& FeetFrom, const FVector& FeetTo) -> FString
			{
				UWorld* W = WeakWorld.Get();
				if (!W)
				{
					return FString();
				}
				const FVector Up(0.0, 0.0, HalfHeight + TheatreRouteJump::GSweepLiftCm);
				FCollisionObjectQueryParams ObjectParams;
				ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
				ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
				FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(TheatreJumpArcSweep), /*bTraceComplex*/ true);
				TArray<FHitResult> Hits;
				W->SweepMultiByObjectType(Hits, FeetFrom + Up, FeetTo + Up, FQuat::Identity, ObjectParams,
					FCollisionShape::MakeCapsule(float(Radius), float(HalfHeight)), QueryParams);
				const AUsdStageActor* Stage = WeakStage.Get();
				TArray<TheatreRouteJump::FArcHitFacts> Facts;
				for (const FHitResult& H : Hits) // the engine sorts them by distance
				{
					TheatreRouteJump::FArcHitFacts& F = Facts.AddDefaulted_GetRef();
					F.bBlocking = H.bBlockingHit;
					F.bStartPenetrating = H.bStartPenetrating;
					F.bStageGround = TheatreGround::IsStageGround(H);
					const FString Prim = Stage ? HitPrimPath(*Stage, H.GetComponent()) : FString();
					const FString Obstacle = ResolveObstaclePrimPath(Prim);
					F.PrimPath = Obstacle.IsEmpty() ? Prim : Obstacle;
					F.Name = !Prim.IsEmpty() ? Prim : (H.GetComponent() ? H.GetComponent()->GetName() : FString());
				}
				return TheatreRouteJump::FirstArcBlocker(Facts, IgnoredPrims);
			};
		}

		void ResolveJumpItem(const AUsdStageActor* StageActor, const TArray<FMarkFacts>& Marks, FTakeTraversal& Item, const FString& Gait,
			double StepSeconds)
		{
			namespace RJ = TheatreRouteJump;
			Item.bUsed = false;
			Item.bStraddlesMark = false;
			Item.IgnoredCode.Reset();
			Item.IgnoredReason.Reset();
			Item.Resolved = FResolvedTraversal();
			Item.Resolved.Gait = Gait;
			Item.Resolved.bJump = true;
			const int32 M = Item.Event.MarkIndex;
			UWorld* World = StageActor ? StageActor->GetWorld() : nullptr;
			if (!World || !Item.Event.Jump.IsSet())
			{
				const FString Why = !World ? FString(TEXT("no stage is open")) : FString(TEXT("internal: the jump has no facts for its leg"));
				Item.Resolved.Code = Codes::NotEvaluated;
				Item.Resolved.Reason = Why;
				Ignore(Item, Codes::NotEvaluated, Why);
				return;
			}
			Item.Resolved.bEvaluated = true;
			const TheatreRouteDetect::FJumpDetection& J = *Item.Event.Jump;
			const int32 GaitIndex = FMath::Max(0, GaitIndexOf(Gait));
			const double Speed = Item.JumpSpeedCmS.IsSet() ? *Item.JumpSpeedCmS : GaitCruiseCmS(GaitIndex);
			// Route-baker/10 - THE RUN-UP GAIT (lead: "Build it on the run-up", capped at sprint): the measured table's sprint row in the
			// current style (Neutral today - lead 2026-10-23: gait speeds stay Neutral until the director says Relaxed). The leg's own gait
			// (and the card's label) is not changed: only the run-up section is driven at this gait.
			const UTheatreNavDriverComponent::FGaitProfileRow RunUpRow = UTheatreNavDriverComponent::GetMeasuredGaitRow(RJ::GRunUpGaitIndex,
				UTheatreNavDriverComponent::GetGaitStyleIndex());

			RJ::FJumpLegInput In;
			In.Detection = J;
			In.EntrySpeedCmS = Speed;
			In.GaitIndex = GaitIndex;
			In.RunUpTopCmS = RunUpRow.NominalCruiseCmS;
			In.RunUpAccelCmS2 = RunUpRow.StartAccelCmS2;
			In.RunUpReachCapCmS = Item.JumpRunUpCapCmS;
			In.ApproachAccelCmS2 = UTheatreNavDriverComponent::GetMeasuredGaitRow(GaitIndex, UTheatreNavDriverComponent::GetGaitStyleIndex()).StartAccelCmS2;
			In.AgentRadiusCm = ReadAgentRadiusCm();
			In.GroundAt = MakeStageGroundQuery(World, FMath::Max(J.StartSurfaceZ, J.MarkSurfaceZ) + 200.0, FMath::Min(J.StartSurfaceZ, J.MarkSurfaceZ) - 1000.0);
			// The surfaces the jump leaves and lands on are never "in the way" (review fix 2).
			TSet<FString> JumpSurfaces;
			for (const FVector& P : { J.Start, J.Mark })
			{
				const FString Prim = SurfacePrimUnder(World, StageActor, P);
				if (!Prim.IsEmpty())
				{
					JumpSurfaces.Add(Prim);
				}
			}
			In.Sweep = MakeArcSweep(World, StageActor, JumpSurfaces);
			In.FromMarkName = Marks.IsValidIndex(M - 1) ? Marks[M - 1].Name : FString();
			In.bStartsAtRest = M - 1 == 0 || (Marks.IsValidIndex(M - 1) && Marks[M - 1].NumBeats > 0); // START / a STOP: standing there
			In.LandingMarkName = Marks.IsValidIndex(M) ? Marks[M].Name : FString();
			In.Dt = StepSeconds > 0.0 ? StepSeconds : RJ::RouteStepSeconds();
			RJ::FJumpLegResult R = RJ::ResolveJumpLeg(In);

			// A stored jump is the director's: its pin (the landing, take-off -> landing) must still be what the marks give.
			if (R.bValid && Item.Event.Source == ETraversalSource::Stored && Item.Event.CrossPoint.IsSet() && Item.Event.CrossDirection.IsSet())
			{
				const FVector PlannedDir = FVector(R.Landing.X - R.TakeOff.X, R.Landing.Y - R.TakeOff.Y, 0.0).GetSafeNormal();
				const FVector StoredDir = FVector(Item.Event.CrossDirection->X, Item.Event.CrossDirection->Y, 0.0).GetSafeNormal();
				const double PointOff = FVector::Dist(*Item.Event.CrossPoint, R.Landing);
				const double DirOff = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(PlannedDir, StoredDir), -1.0, 1.0)));
				if (PointOff > RC::GPinMatchesMarkCm || DirOff > RC::GPinMatchesDirectionDeg)
				{
					R.bValid = false;
					R.Code = Codes::PinStale;
					R.Reason = FString::Printf(TEXT("the stored jump lands at %s, but the marks now give %s (%.1f cm away, %.1f deg off) - re-place the jump"),
						*Item.Event.CrossPoint->ToCompactString(), *R.Landing.ToCompactString(), PointOff, DirOff);
				}
			}

			Item.Resolved.Jump = R;
			Item.Resolved.bGeometryValid = J.Decision == TheatreRouteDetect::EJumpDecision::Jump;
			Item.Resolved.bValid = R.bValid;
			Item.Resolved.Code = R.bValid ? FString() : R.Code;
			Item.Resolved.Reason = R.bValid ? FString() : R.Reason;
			Item.Resolved.Warnings = R.Warnings;
			// Route-baker/10: a run-up jump takes off at the run-up's planned speed (the solver's piece entry, the bake's take-off cap and its
			// 5 % hand-off check all read this); every other jump at the approach, as before. LEAD 2026-10-23 "Run it off": a run-up jump
			// also LANDS at that speed (the owner hands the root back with the hand-off velocity) and runs it off at the run-up gait's stop
			// decel to the leg's cruise (the RUN-OFF, solver + bake); every other jump exits at the approach, as before.
			const bool bRunUp = R.bValid && R.RunUpSpeedCmS > 0.0;
			Item.Resolved.EntrySpeedCmS = bRunUp ? R.RunUpSpeedCmS : Speed;
			Item.Resolved.ExitSpeedCmS = bRunUp ? R.RunUpSpeedCmS : Speed;
			Item.Resolved.Crossing.TakeOff = R.TakeOff;
			Item.Resolved.Crossing.Landing = R.Landing;
			if (!R.bValid)
			{
				Ignore(Item, R.Code, R.Reason);
				return;
			}
			SW::FTraversalLeg& Leg = Item.Leg;
			Leg = SW::FTraversalLeg();
			Leg.ToMarkIndex = M;
			Leg.bStraddlesMark = false;
			Leg.bJump = true;
			Leg.bLandingIsArrival = R.bLandingIsArrival;
			Leg.TakeOffUE = R.TakeOff;
			Leg.LandingUE = R.Landing;
			Leg.SecondsToLedge = 0.0;
			Leg.SecondsToHandBack = static_cast<double>(R.Plan.Steps) * R.Plan.Dt; // N x dt: the piece the solver times
			Leg.EntrySpeedCmS = Item.Resolved.EntrySpeedCmS;
			// The jump owner hands back without a velocity reset: the walk from the landing starts at the speed the take-off had.
			Leg.ExitSpeedCmS = WalkAfterHandBackStartCmS(Item.Resolved.ExitSpeedCmS);
			Leg.ClipGaitIndex = GaitIndex;
			if (bRunUp)
			{
				// Route-baker/10: the stitch puts the speed-up start RunUpLengthCm back along the approach; the solver drives that section at
				// the run-up's top / gait.
				Leg.RunUpSpeedCmS = R.RunUpSpeedCmS;
				Leg.RunUpAccelCmS2 = R.RunUpAccelCmS2;
				Leg.RunUpGaitIndex = R.RunUpGaitIndex;
				Leg.RunUpLengthCm = R.RunUpLengthCm;
				// Lead 2026-10-23 "Run it off": the same gait's measured stop decel (Neutral sprint 502.8 cm/s^2) slows the landing speed back
				// to the leg's cruise after the touchdown - (v^2 - v_leg^2) / (2 x 502.8): ~337 cm from 615 to 200.
				Leg.RunOffDecelCmS2 = RunUpRow.StopDecelCmS2;
				Leg.RunOffGaitIndex = R.RunUpGaitIndex;
			}
			Leg.Label = FString::Printf(TEXT("%s to %s"), RJ::JumpClassName(R), Marks.IsValidIndex(M) && !Marks[M].Name.IsEmpty() ? *Marks[M].Name : *FString::FromInt(M));
			Item.bUsed = true;
		}

		bool SweepVaultDropItem(const AUsdStageActor* StageActor, FTakeTraversal& Item)
		{
			UWorld* World = StageActor ? StageActor->GetWorld() : nullptr;
			TheatreRouteJump::FVaultDropResult& V = Item.Resolved.VaultDrop;
			if (!World || !V.bVaultDrop || !V.bValid)
			{
				return true; // no world (nothing to sweep against) or nothing planned
			}
			// Never "in the way": the obstacle the clip has just cleared and the floor the fall leaves over / lands on.
			TSet<FString> Ignored;
			if (!Item.Event.ObstaclePath.IsEmpty())
			{
				Ignored.Add(Item.Event.ObstaclePath);
			}
			for (const FVector& P : { V.HandOff, V.Landing })
			{
				const FString Prim = SurfacePrimUnder(World, StageActor, P);
				if (!Prim.IsEmpty())
				{
					Ignored.Add(Prim);
				}
			}
			if (TheatreRouteJump::SweepVaultDrop(V, MakeArcSweep(World, StageActor, Ignored)))
			{
				return true;
			}
			Item.Resolved.bValid = false;
			Item.Resolved.Code = V.Code;
			Item.Resolved.Reason = V.Reason;
			Item.Resolved.Crossing.bValid = false;
			Item.Resolved.Crossing.Code = V.Code;
			Item.Resolved.Crossing.Reason = V.Reason;
			return false;
		}

		/** 2026-11-11 (additive): a vault-then-drop's fall - {hand_off (C), far_floor_z, landing, drop_cm, carry_cm, clip_steps, steps,
		 *  step_seconds, flight_seconds, seed_horizontal_cm_s, seed_vertical_cm_s, launch_speed_cm_s, launch_vz_cm_s, touchdown_vz_cm_s,
		 *  valid, code, reason, text, fingerprint, arc}; null for every other traversal. */
		TSharedRef<FJsonValue> VaultDropToJson(const FTakeTraversal* Item)
		{
			if (!Item || Item->Resolved.bJump || !Item->Resolved.VaultDrop.bVaultDrop)
			{
				return JNull();
			}
			namespace RJ = TheatreRouteJump;
			const RJ::FVaultDropResult& V = Item->Resolved.VaultDrop;
			const bool bPlanned = V.Plan.Steps > 0;
			const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
			J->SetField(TEXT("hand_off"), JVec(V.HandOff));
			J->SetNumberField(TEXT("far_floor_z"), V.FarFloorZ);
			J->SetField(TEXT("landing"), bPlanned ? JVec(V.Landing) : JNull());
			J->SetField(TEXT("drop_cm"), bPlanned ? JNum(V.DropCm) : JNull());
			J->SetField(TEXT("carry_cm"), bPlanned ? JNum(V.CarryCm) : JNull());
			J->SetNumberField(TEXT("clip_steps"), V.ClipSteps);
			J->SetField(TEXT("steps"), bPlanned ? JNum(V.Plan.Steps) : JNull());
			J->SetField(TEXT("step_seconds"), bPlanned ? JNum(V.Plan.Dt) : JNull());
			J->SetField(TEXT("flight_seconds"), bPlanned ? JNum(V.Plan.Arc.FlightSeconds) : JNull());
			J->SetNumberField(TEXT("seed_horizontal_cm_s"), V.SeedHorizontalSpeedCmS);
			J->SetNumberField(TEXT("seed_vertical_cm_s"), V.SeedVerticalSpeedCmS);
			J->SetField(TEXT("launch_speed_cm_s"), bPlanned ? JNum(V.Plan.HorizontalSpeedCmS) : JNull());
			J->SetField(TEXT("launch_vz_cm_s"), bPlanned ? JNum(V.Plan.Arc.VerticalVelocity) : JNull());
			J->SetField(TEXT("touchdown_vz_cm_s"), bPlanned ? JNum(V.Plan.TouchdownVzCmS) : JNull());
			J->SetBoolField(TEXT("valid"), V.bValid);
			J->SetStringField(TEXT("code"), V.bValid ? FString() : V.Code);
			J->SetStringField(TEXT("reason"), V.bValid ? FString() : V.Reason);
			J->SetStringField(TEXT("text"), V.Description);
			J->SetStringField(TEXT("fingerprint"), RJ::VaultDropFingerprint(V));
			TArray<TSharedPtr<FJsonValue>> Arc;
			if (bPlanned)
			{
				for (const FVector& P : RJ::ArcSamples(V.Plan))
				{
					Arc.Add(JVec(P));
				}
			}
			J->SetArrayField(TEXT("arc"), Arc);
			return MakeShared<FJsonValueObject>(J);
		}

		/** JSON for a jump item's / mark's "jump" block (null for anything else). */
		TSharedRef<FJsonValue> JumpToJson(const FTakeTraversal* Item)
		{
			if (!Item || !Item->Resolved.bJump)
			{
				return JNull();
			}
			namespace RJ = TheatreRouteJump;
			const RJ::FJumpLegResult& R = Item->Resolved.Jump;
			const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
			const bool bPlanned = R.Plan.Steps > 0;
			J->SetStringField(TEXT("class"), RJ::JumpClassName(R));
			J->SetNumberField(TEXT("gap_cm"), R.GapCm);
			J->SetNumberField(TEXT("drop_cm"), R.DropCm);
			J->SetNumberField(TEXT("entry_speed_cm_s"), Item->Resolved.EntrySpeedCmS);
			// Route-baker/7 (additive): the gap flight rule's facts - launch |Vh|, the speed the gap needs at the target apex, the branch.
			J->SetField(TEXT("launch_speed_cm_s"), bPlanned ? JNum(R.LaunchSpeedCmS) : JNull());
			J->SetField(TEXT("needed_speed_cm_s"), bPlanned && !R.bDrop ? JNum(R.NeededSpeedCmS) : JNull());
			J->SetStringField(TEXT("flight"), bPlanned ? FString(RJ::JumpFlightName(R.Flight)) : FString());
			J->SetNumberField(TEXT("carried_past_cm"), R.CarriedPastCm);
			// Route-baker/10 (additive): the run-up - null for a jump without one (carry / flat / drop / unplanned).
			if (bPlanned && R.RunUpSpeedCmS > 0.0)
			{
				const TSharedRef<FJsonObject> RunUp = MakeShared<FJsonObject>();
				RunUp->SetNumberField(TEXT("approach_speed_cm_s"), R.ApproachSpeedCmS);
				RunUp->SetNumberField(TEXT("take_off_speed_cm_s"), R.RunUpSpeedCmS);
				RunUp->SetNumberField(TEXT("length_cm"), R.RunUpLengthCm);
				RunUp->SetField(TEXT("start"), JVec(R.RunUpStart));
				RunUp->SetBoolField(TEXT("from_leg_start"), R.bRunUpFromLegStart);
				RunUp->SetStringField(TEXT("gait"), GaitNameOf(R.RunUpGaitIndex));
				RunUp->SetNumberField(TEXT("accel_cm_s2"), R.RunUpAccelCmS2);
				RunUp->SetBoolField(TEXT("short"), R.Flight == RJ::EJumpFlight::RunUpShort);
				// Lead 2026-10-23 "Run it off": the landing speed slowed back to the approach at the run-up gait's stop decel (planned on a
				// straight walk on; a STOP / GOAL inside it is met on its stop ramp, see the solve's legs).
				RunUp->SetNumberField(TEXT("run_off_decel_cm_s2"), Item->Leg.RunOffDecelCmS2);
				RunUp->SetNumberField(TEXT("run_off_cm"), Item->Leg.RunOffDecelCmS2 > 0.0
					? FMath::Max(0.0, (R.RunUpSpeedCmS * R.RunUpSpeedCmS - R.ApproachSpeedCmS * R.ApproachSpeedCmS) / (2.0 * Item->Leg.RunOffDecelCmS2)) : 0.0);
				J->SetObjectField(TEXT("run_up"), RunUp);
			}
			else
			{
				J->SetField(TEXT("run_up"), JNull());
			}
			J->SetField(TEXT("flight_seconds"), bPlanned ? JNum(R.Plan.Arc.FlightSeconds) : JNull());
			J->SetField(TEXT("steps"), bPlanned ? JNum(R.Plan.Steps) : JNull());
			J->SetField(TEXT("step_seconds"), bPlanned ? JNum(R.Plan.Dt) : JNull());
			J->SetField(TEXT("apex_cm"), bPlanned ? JNum(R.ApexCm) : JNull());
			J->SetField(TEXT("touchdown_vz_cm_s"), bPlanned ? JNum(R.Plan.TouchdownVzCmS) : JNull());
			J->SetField(TEXT("take_off"), bPlanned ? JVec(R.TakeOff) : JNull());
			J->SetField(TEXT("landing"), bPlanned ? JVec(R.Landing) : JNull());
			J->SetBoolField(TEXT("landing_is_arrival"), R.bLandingIsArrival);
			J->SetNumberField(TEXT("landing_past_mark_cm"), R.LandingPastMarkCm);
			J->SetStringField(TEXT("fingerprint"), bPlanned ? RJ::JumpFingerprint(R) : FString());
			J->SetStringField(TEXT("decision_reason"), Item->Event.Jump.IsSet() ? Item->Event.Jump->Reason : FString());
			J->SetBoolField(TEXT("used"), Item->bUsed);
			J->SetStringField(TEXT("code"), Item->bUsed ? FString() : Item->IgnoredCode);
			J->SetStringField(TEXT("reason"), Item->bUsed ? FString() : Item->IgnoredReason);
			J->SetField(TEXT("warnings"), JStrArray(Item->Resolved.Warnings));
			TArray<TSharedPtr<FJsonValue>> Arc;
			if (bPlanned)
			{
				for (const FVector& P : RJ::ArcSamples(R.Plan))
				{
					Arc.Add(JVec(P));
				}
			}
			J->SetArrayField(TEXT("arc"), Arc);
			return MakeShared<FJsonValueObject>(J);
		}
	}

	TArray<TheatreRouteDetect::FLineObstacle> ProbeLineObstacles(UWorld* World, const AUsdStageActor* StageActor, const FVector& From, const FVector& To)
	{
		TArray<TheatreRouteDetect::FLineObstacle> Out;
		if (!World || !StageActor || FVector::Dist2D(From, To) < 1.0)
		{
			return Out;
		}
		const TOptional<double> FromGround = MakeStageGroundQuery(World, From.Z + GProbeUpCm, From.Z - 1000.0)(From);
		const double Z = (FromGround.IsSet() ? *FromGround : From.Z) + GVaultProbeHeightCm;
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true;
		TArray<FHitResult> Hits;
		const FVector A(From.X, From.Y, Z);
		const FVector B(To.X, To.Y, Z);
		World->LineTraceMultiByObjectType(Hits, A, B, ObjectParams, QueryParams);
		const FVector Dir = (B - A).GetSafeNormal();
		TSet<FString> Seen;
		for (const FHitResult& H : Hits) // the engine sorts them by distance
		{
			const FString Path = ResolveObstaclePrimPath(HitPrimPath(*StageActor, H.GetComponent()));
			if (Path.IsEmpty() || Seen.Contains(Path))
			{
				continue;
			}
			Seen.Add(Path);
			TheatreRouteDetect::FLineObstacle O;
			O.Path = Path;
			FString Error;
			if (!ReadObstacleBox(*StageActor, Path, O.Box, Error))
			{
				continue;
			}
			const FVector Before = H.ImpactPoint - Dir * ReadAgentRadiusCm();
			const double TopZ = O.Box.BoxToWorld.GetLocation().Z + O.Box.HalfExtentCm.Z;
			const TOptional<double> Ground = MakeStageGroundQuery(World, TopZ + 200.0, Z - 1000.0)(Before);
			O.GroundZ = Ground.IsSet() ? *Ground : Z - GVaultProbeHeightCm;
			Out.Add(MoveTemp(O));
		}
		return Out;
	}

	TArray<FTraversalRequest> GatherTraversalRequests(const TArray<FTraversalRequest>& Stored, const TArray<TheatreRouteDetect::FClimbDetection>& ClimbPerMark,
		const TArray<TheatreRouteDetect::FJumpDetection>& JumpPerMark)
	{
		TArray<FTraversalRequest> Out = Stored;
		for (int32 I = 1; I < FMath::Max(ClimbPerMark.Num(), JumpPerMark.Num()); ++I)
		{
			if (Stored.ContainsByPredicate([I](const FTraversalRequest& R) { return R.MarkIndex == I; }))
			{
				continue; // a stored event on this leg overrides anything automatic
			}
			// Doc 91: an automatic jump / drop (or a leg that cannot be jumped - INVALID, so the card says why) wins over an automatic climb.
			if (JumpPerMark.IsValidIndex(I) && JumpPerMark[I].Decision != TheatreRouteDetect::EJumpDecision::None)
			{
				FTraversalRequest& J = Out.AddDefaulted_GetRef();
				J.Source = ETraversalSource::Auto;
				J.MarkIndex = I;
				J.Name = TEXT("auto");
				J.Kind = TEXT("jump");
				J.Jump = JumpPerMark[I];
				continue;
			}
			if (!ClimbPerMark.IsValidIndex(I))
			{
				continue;
			}
			const TheatreRouteDetect::FClimbDetection& D = ClimbPerMark[I];
			if (!D.bNeeded)
			{
				continue; // nothing to climb
			}
			FTraversalRequest& R = Out.AddDefaulted_GetRef();
			R.Source = ETraversalSource::Auto;
			R.MarkIndex = I;
			R.Name = TEXT("auto");
			R.Kind = TEXT("mantle"); // lead D4: a tall mantle is a climb; the class below decides which
			R.ObstaclePath = D.ObstaclePath;
			R.ForcedClass = D.Class == TheatreRouteDetect::EClimbClass::Climb ? RC::ETraversalClass::Climb : RC::ETraversalClass::Mantle;
		}
		Out.StableSort([](const FTraversalRequest& L, const FTraversalRequest& R) { return L.MarkIndex < R.MarkIndex; });
		return Out;
	}

	bool ParseEvents(const TArray<TSharedPtr<FJsonValue>>& MarkValues, TArray<FTraversalRequest>& OutEvents, FString& OutError)
	{
		OutEvents.Reset();
		for (int32 I = 0; I < MarkValues.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = MarkValues[I].IsValid() ? MarkValues[I]->AsObject() : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
			if (!M.IsValid() || !M->TryGetArrayField(TEXT("events"), Events) || !Events)
			{
				continue;
			}
			for (int32 J = 0; J < Events->Num(); ++J)
			{
				const TSharedPtr<FJsonObject> E = (*Events)[J].IsValid() ? (*Events)[J]->AsObject() : nullptr;
				if (!E.IsValid())
				{
					OutError = FString::Printf(TEXT("mark %d event %d is not an object."), I, J);
					return false;
				}
				FTraversalRequest Spec;
				Spec.MarkIndex = I;
				Spec.Name = ReadStr(E, TEXT("name"));
				Spec.Kind = ReadStr(E, TEXT("kind"));
				Spec.ObstaclePath = ReadStr(E, TEXT("obstacle_path"));
				Spec.Variant = ReadStr(E, TEXT("variant"));
				bool bPinned = false;
				Spec.bPinned = E->TryGetBoolField(TEXT("pinned"), bPinned) && bPinned;
				FVector V;
				if (ReadVec(E->TryGetField(TEXT("cross_point")), V))
				{
					Spec.CrossPoint = V;
				}
				if (ReadVec(E->TryGetField(TEXT("cross_direction")), V))
				{
					Spec.CrossDirection = V;
				}
				OutEvents.Add(MoveTemp(Spec));
			}
		}
		return true;
	}

	void PlanTakeTraversals(const AUsdStageActor* StageActor, const TArray<FMarkFacts>& Marks, const TArray<FTraversalRequest>& Events,
		FTakeTraversalPlan& Out, double StepSeconds)
	{
		Out = FTakeTraversalPlan();
		Out.bTakeHasEvents = Events.Num() > 0;
		const TArray<FString> LegGaits = InitialLegGaits(Marks);
		TMap<int32, int32> PerMark;
		for (const FTraversalRequest& E : Events)
		{
			PerMark.FindOrAdd(E.MarkIndex) += 1;
		}
		for (const FTraversalRequest& E : Events)
		{
			FTakeTraversal& Item = Out.Items.AddDefaulted_GetRef();
			Item.Event = E;
			if (E.MarkIndex <= 0 || !Marks.IsValidIndex(E.MarkIndex))
			{
				Ignore(Item, Codes::NotEvaluated, TEXT("the START mark has no leg into it, so nothing is passed or climbed on the way to it"));
				continue;
			}
			if (PerMark.FindRef(E.MarkIndex) > 1)
			{
				Ignore(Item, Codes::SeveralEvents, FString::Printf(TEXT("the leg into this mark carries %d traversals - keep one"), PerMark.FindRef(E.MarkIndex)));
				continue;
			}
			if (E.Source == ETraversalSource::Stored && (!E.bPinned || !E.CrossPoint.IsSet() || !E.CrossDirection.IsSet()))
			{
				Ignore(Item, Codes::NotPinned, TEXT("not pinned (written by the earlier + Event menu): choose the Pass by / Arrive by option again to re-pick and pin it"));
				continue;
			}
			ResolveItem(StageActor, Marks, Item, LegGaits[E.MarkIndex], StepSeconds);
		}
	}

	TArray<FString> InitialLegGaits(const TArray<FMarkFacts>& Marks)
	{
		namespace GS = TheatreGenAnimSolver;
		TArray<FString> Gaits;
		Gaits.SetNum(Marks.Num());
		for (int32 I = 1; I < Marks.Num(); ++I)
		{
			// The mark the leg starts at, as the timing plan makes it (TheatreRouteTiming: an interior mark is a STOP iff it has beats).
			const GS::EMarkKind From = I - 1 == 0 ? GS::EMarkKind::Start : (Marks[I - 1].NumBeats > 0 ? GS::EMarkKind::Stop : GS::EMarkKind::Pass);
			Gaits[I] = I >= 2 && GS::AutoGaitCarriesThroughPass(true, From, Marks[I].AuthoredGait, Marks[I].TravelSeconds)
				? Gaits[I - 1] : InitialGait(Marks[I].AuthoredGait);
		}
		return Gaits;
	}

	double GaitCruiseCmS(int32 GaitIndex)
	{
		const int32 Style = UTheatreNavDriverComponent::GetGaitStyleIndex();
		return UTheatreNavDriverComponent::GetMeasuredGaitRow(FMath::Clamp(GaitIndex == INDEX_NONE ? 0 : GaitIndex, 0, 2), Style).NominalCruiseCmS;
	}

	TArray<SW::FTraversalLeg> UsedLegs(FTakeTraversalPlan& Plan)
	{
		TArray<SW::FTraversalLeg> Legs;
		for (FTakeTraversal& Item : Plan.Items)
		{
			Item.PieceIndex = INDEX_NONE;
			if (Item.bUsed)
			{
				Item.PieceIndex = Legs.Add(Item.Leg);
			}
		}
		return Legs;
	}

	TArray<FVector> ExtraAnchors(const FTakeTraversalPlan& Plan, const TArray<FMarkFacts>& Marks)
	{
		TArray<FVector> Out;
		if (!Plan.bTakeHasEvents)
		{
			return Out;
		}
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const bool bStraddled = Plan.Items.ContainsByPredicate([I](const FTakeTraversal& Item)
			{
				return Item.bUsed && Item.bStraddlesMark && Item.Event.MarkIndex == I;
			});
			if (!bStraddled)
			{
				Out.Add(Marks[I].Location);
			}
		}
		for (const FTakeTraversal& Item : Plan.Items)
		{
			if (Item.bUsed)
			{
				Out.Add(Item.Leg.TakeOffUE);
				Out.Add(Item.Leg.LandingUE);
			}
		}
		return Out;
	}

	bool UsesStopRampAcrossPass(double InStartTimeSec, const TArray<TheatreRouteTiming::FMarkInput>& InTimingMarks)
	{
		if (InStartTimeSec < 0.0)
		{
			return true;
		}
		for (int32 I = 1; I < InTimingMarks.Num(); ++I)
		{
			const TArray<TheatreRouteTiming::FBeatInput>& Beats = InTimingMarks[I].Beats;
			if (Beats.Num() > 0 && Beats[0].bOnArrival && Beats[0].Kind == TEXT("turn"))
			{
				return true;
			}
		}
		return false;
	}

	void SolveRouteTake(const FRouteSolveRequest& Req, FRouteSolveResult& Out)
	{
		Out = FRouteSolveResult();
		Out.bStopRampAcrossPass = UsesStopRampAcrossPass(Req.StartTimeSec, Req.TimingMarks);
		auto Fail = [&Out](const FString& Stage, const FString& Message)
		{
			Out.bOk = false;
			Out.FailedStage = Stage;
			Out.Message = Message;
		};
		const int32 NumMarks = Req.SolverMarks.Num();
		if (!Req.World || NumMarks < 2 || Req.NumBeats.Num() != NumMarks || Req.TimingMarks.Num() != NumMarks)
		{
			Fail(TEXT("input"), FString::Printf(TEXT("need a world and >= 2 marks with parallel beat counts / timing marks (world %d, %d marks, %d beat counts, %d timing marks)."),
				Req.World ? 1 : 0, NumMarks, Req.NumBeats.Num(), Req.TimingMarks.Num()));
			return;
		}

		TArray<FMarkFacts> Marks;
		TArray<FVector> Locations;
		for (int32 I = 0; I < NumMarks; ++I)
		{
			FMarkFacts& F = Marks.AddDefaulted_GetRef();
			F.Location = Req.SolverMarks[I].LocationUE;
			F.AuthoredGait = Req.SolverMarks[I].GaitName;
			F.TravelSeconds = Req.SolverMarks[I].TravelSeconds;
			F.NumBeats = Req.NumBeats[I];
			F.Name = Req.TimingMarks[I].Name;
			Locations.Add(F.Location);
		}
		Out.ClimbPerMark.SetNum(NumMarks);
		Out.VaultPerMark.SetNum(NumMarks);
		Out.VaultAcceptPerMark.SetNum(NumMarks);
		Out.JumpPerMark.SetNum(NumMarks);
		Out.StraightLegInto.Init(false, NumMarks);
		TArray<FTraversalRequest> Events = Req.Events; // the stored ones; a stored jump gets its leg's facts below

		auto Build = [&](const TArray<FVector>& Anchors)
		{
			SW::BuildWorldNavmesh(Req.World, Locations[0], Locations.Last(), Req.SearchBox, Out.Nav, Anchors);
			++Out.NumNavBuilds;
		};

		// 0. The build every take has always had (two anchors), and the detector on it: it only READS this navmesh.
		Build(TArray<FVector>());
		if (Out.Nav.bOk)
		{
			TArray<TheatreRouteDetect::FClimbProbe> Probes;
			Probes.SetNum(NumMarks);
			for (int32 I = 1; I < NumMarks; ++I)
			{
				Probes[I] = ProbeClimbAtMark(Req.World, Req.StageActor, Out.Nav, Locations[0], Locations[I]);
			}

			// 0b. Doc 91 step 1 - legs that start on a top: a mark off START's walkable surface whose mark before stands on a top is judged
			// from that mark, on a navmesh that keeps every mark's patch (a local one: Out.Nav and every later build are untouched).
			// A vault / hurdle mark is passed through mid-clip: its leg out starts at the landing, on the far ground, not on its top.
			auto IsPassThrough = [&Req](int32 MarkIndex)
			{
				return Req.Events.ContainsByPredicate([MarkIndex](const FTraversalRequest& E)
				{
					RC::EEventKind Kind = RC::EEventKind::Mantle;
					return E.MarkIndex == MarkIndex && RC::ParseEventKind(E.Kind, Kind) && Kind != RC::EEventKind::Mantle;
				});
			};
			// Doc 91 steps 2-3: EVERY leg that starts on a top is judged from it - a mark START can reach (the floor below) included, since
			// from the top it is a drop, not a walk (no climb-down).
			TArray<int32> FromTop;
			for (int32 I = 2; I < NumMarks; ++I)
			{
				if (Probes[I].SurfaceZ.IsSet() && TheatreRouteDetect::LegStartsOnTop(Probes[I - 1], IsPassThrough(I - 1)))
				{
					FromTop.Add(I);
				}
			}
			if (FromTop.Num() > 0)
			{
				SW::FWorldNavmesh EveryMarkNav;
				SW::BuildWorldNavmesh(Req.World, Locations[0], Locations.Last(), Req.SearchBox, EveryMarkNav, Locations);
				++Out.NumNavBuilds;
				if (!EveryMarkNav.bOk)
				{
					Out.Notes.Add(FString::Printf(TEXT("the navmesh keeping every mark's patch could not be built (%s: %s) - legs that start on a top are judged by the ground along them only"),
						*EveryMarkNav.FailedStage, *EveryMarkNav.Message));
				}
				for (const int32 I : FromTop)
				{
					Probes[I].FromTop = ProbeLegFromTop(Req.World, EveryMarkNav, Locations[I - 1], *Probes[I - 1].SurfaceZ, Locations[I], *Probes[I].SurfaceZ);
					Probes[I].FromTop->StartObstaclePath = Probes[I - 1].ObstaclePath;
				}
			}

			for (int32 I = 1; I < NumMarks; ++I)
			{
				const TheatreRouteDetect::FClimbProbe& Probe = Probes[I];
				const TPair<TheatreRouteDetect::EClimbClass, FString>* Previous = Req.PreviousClimb.Find(I);
				Out.ClimbPerMark[I] = TheatreRouteDetect::DetectClimb(Probe,
					Previous ? TOptional<TheatreRouteDetect::EClimbClass>(Previous->Key) : TOptional<TheatreRouteDetect::EClimbClass>(),
					Previous ? Previous->Value : FString());
				// Doc 91 steps 2-3: a leg from a top, NOT joined to its mark (no walk-around), whose ground drops away first: jump / drop
				// (automatic), or INVALID when it cannot be jumped (up across a gap, nothing to land on).
				if (Probe.FromTop.IsSet() && !Probe.FromTop->bJoined && Probe.FromTop->Profile == TheatreRouteDetect::ELegProfile::DipsFirst)
				{
					const double Sz = Probe.FromTop->StartSurfaceZ;
					const double Mz = *Probe.SurfaceZ;
					Out.JumpPerMark[I] = TheatreRouteDetect::DetectJump(Locations[I - 1], Sz, Locations[I], Mz,
						MakeStageGroundQuery(Req.World, FMath::Max(Sz, Mz) + 200.0, FMath::Min(Sz, Mz) - 1000.0));
				}
			}
		}

		// Doc 91: a STORED jump (the director's override) gets its leg's facts here, whatever the walk-around - the surfaces under the
		// two marks, then the same DetectJump.
		for (FTraversalRequest& E : Events)
		{
			if (E.Kind != TEXT("jump") || E.MarkIndex < 1 || E.MarkIndex >= NumMarks)
			{
				continue;
			}
			const FVector& S = Locations[E.MarkIndex - 1];
			const FVector& M = Locations[E.MarkIndex];
			const TOptional<double> Sz = MakeStageGroundQuery(Req.World, S.Z + 100.0, S.Z - 1000.0)(S);
			const TOptional<double> Mz = MakeStageGroundQuery(Req.World, M.Z + 100.0, M.Z - 1000.0)(M);
			if (Sz.IsSet() && Mz.IsSet())
			{
				E.Jump = TheatreRouteDetect::DetectJump(S, *Sz, M, *Mz,
					MakeStageGroundQuery(Req.World, FMath::Max(*Sz, *Mz) + 200.0, FMath::Min(*Sz, *Mz) - 1000.0));
				if (E.Jump->Decision == TheatreRouteDetect::EJumpDecision::None)
				{
					E.Jump->Code = TheatreRouteJump::Codes::NotAJump;
					E.Jump->Reason = FString::Printf(TEXT("the stored jump has nothing to jump: %s"), *E.Jump->Reason);
				}
			}
		}

		// 1. THE SEAM: stored events (overrides) + automatic climbs. No request = the pre-X4 take, on the build above.
		const TArray<FTraversalRequest> Requests = GatherTraversalRequests(Events, Out.ClimbPerMark, Out.JumpPerMark);
		const bool bTraversals = Requests.Num() > 0;
		// Doc 91 step 3: a walk on a small top with no navmesh left is one straight segment (never on a leg that carries a traversal).
		for (int32 I = 1; I < NumMarks; ++I)
		{
			Out.StraightLegInto[I] = Out.ClimbPerMark[I].bWalkStraightOnTop
				&& !Requests.ContainsByPredicate([I](const FTraversalRequest& R) { return R.MarkIndex == I; });
		}
		if (bTraversals)
		{
			PlanTakeTraversals(Req.StageActor, Marks, Requests, Out.Traversals, Req.StepSeconds);
			// 2. Rebuild keeping every mark's, take-off's and landing's patch.
			Build(ExtraAnchors(Out.Traversals, Marks));
		}

		// 3. The stitch pre-flight: an item whose take-off cannot be walked to / whose landing cannot be walked on from is INVALID and
		// dropped (its leg is then solved plain). Bounded by the number of items: each round drops one or stops.
		// Review fix 5: per mark, the leg into it carries a JUMP the planner ignored ("<CODE>: <reason>") - the stitch fails that leg with it.
		auto RefusedJumpLegs = [&]()
		{
			TArray<FString> Refused;
			Refused.SetNum(NumMarks);
			for (const FTakeTraversal& Item : Out.Traversals.Items)
			{
				if (!Item.bUsed && Item.Resolved.bJump && Refused.IsValidIndex(Item.Event.MarkIndex))
				{
					Refused[Item.Event.MarkIndex] = FString::Printf(TEXT("the %s from mark %d is INVALID (%s): %s"),
						Item.Resolved.Jump.Plan.Steps > 0 ? TheatreRouteJump::JumpClassName(Item.Resolved.Jump) : TEXT("jump"),
						Item.Event.MarkIndex - 1, *Item.IgnoredCode, *Item.IgnoredReason);
				}
				// 2026-10-14 (sh002 trailer_1): an AUTOMATIC mantle / climb the planner ignored - the mark is up on the obstacle, so the plain
				// walk it falls back to can only fail (DT_PARTIAL_RESULT). Say the traversal's own reason instead. A stored vault / hurdle is
				// not listed: walking around is a real fallback for the preview (the bake still refuses it, with its code).
				else if (!Item.bUsed && Item.Event.Source == ETraversalSource::Auto && Refused.IsValidIndex(Item.Event.MarkIndex))
				{
					Refused[Item.Event.MarkIndex] = FString::Printf(TEXT("the automatic %s at mark %d is INVALID (%s): %s"),
						Item.Resolved.bGeometryValid ? RC::TraversalClassName(Item.Resolved.Geometry.Class) : *Item.Event.Kind, Item.Event.MarkIndex,
						*Item.IgnoredCode, *Item.IgnoredReason);
				}
			}
			return Refused;
		};
		auto PreFlight = [&]()
		{
			for (int32 Round = 0; Round <= Out.Traversals.Items.Num(); ++Round)
			{
				const TArray<SW::FTraversalLeg> Legs = UsedLegs(Out.Traversals);
				if (Legs.Num() == 0)
				{
					return;
				}
				SW::FTraversalStitch Stitch;
				SW::StitchOnBuiltNavmesh(Out.Nav, Locations, Legs, Stitch, Out.StraightLegInto, RefusedJumpLegs());
				if (Stitch.bOk || Stitch.FailedTraversal == INDEX_NONE)
				{
					return; // ok, or a failure no single traversal owns: the solve reports it
				}
				FTakeTraversal* Item = Out.Traversals.Items.FindByPredicate([&Stitch](const FTakeTraversal& T) { return T.bUsed && T.PieceIndex == Stitch.FailedTraversal; });
				if (!Item)
				{
					return;
				}
				const FString Reason = Stitch.bFailedFromLanding
					? FString::Printf(TEXT("the character lands at %s but the navmesh has no path from there on: %s"), *Item->Leg.LandingUE.ToCompactString(), *Stitch.Message)
					: FString::Printf(TEXT("the take-off at %s cannot be walked to on the navmesh: %s"), *Item->Leg.TakeOffUE.ToCompactString(), *Stitch.Message);
				Ignore(*Item, Stitch.bFailedFromLanding ? Codes::NoPathFromLanding : Codes::NoPathToTakeOff, Reason);
				Out.Notes.Add(FString::Printf(TEXT("traversal %s at mark %d ignored: %s"), *Item->Event.Name, Item->Event.MarkIndex, *Reason));
			}
		};

		FString ShapeError;
		auto SolveAll = [&]() -> bool
		{
			const TArray<SW::FTraversalLeg> Legs = bTraversals ? UsedLegs(Out.Traversals) : TArray<SW::FTraversalLeg>();
			ShapeError.Reset();
			auto SolveOnce = [&](const TheatreRouteTiming::FTakePlan& PassPlan, TheatreRouteTiming::FSolvedPath& OutPath) -> bool
			{
				TArray<TheatreGenAnimSolver::FMarkInput> Fed = Req.SolverMarks;
				for (int32 I = 0; I < NumMarks; ++I)
				{
					Fed[I].HoldSeconds = PassPlan.Marks[I].SolverHoldSeconds;
					Fed[I].TurnDeltaDeg = PassPlan.Marks[I].NetTurnDeg;
				}
				Out.Solve = SW::FWorldSolveOutput();
				// Route-baker/11: a Route solve - the auto-gait carry over a PASS mark is on (GenAnim never reaches this file).
				// Doc 95 (arrive facing): a takedown attacker's approach point, empty on every other take (the call as before).
				SW::SolveOnBuiltNavmesh(Out.Nav, Fed, Req.StartYawDeg, Req.TurnRateDegS, Req.Leg1StartSpeedCmS, Out.Solve, Legs, Out.StraightLegInto,
					RefusedJumpLegs(), /*bRouteAutoGaitCarry=*/true, Req.Approaches, Req.PacePercent);
				if (!Out.Solve.bOk)
				{
					return false;
				}
				if (Out.Solve.MarkWaypointIndex.Num() != NumMarks || Out.Solve.Solved.Marks.Num() != NumMarks)
				{
					ShapeError = FString::Printf(TEXT("solver returned %d marks / %d mark waypoints for %d inputs."),
						Out.Solve.Solved.Marks.Num(), Out.Solve.MarkWaypointIndex.Num(), NumMarks);
					return false;
				}
				// Doc 103 review: the stop ramp reaches back across PASS marks, as the bake drives it (only takes using a doc 103 feature).
				if (Out.bStopRampAcrossPass)
				{
					TheatreGenAnimSolver::ApplyStopRampAcrossPass(Out.Solve.Solved, Out.Solve.Params.Gaits);
				}
				// Doc 103 (pre-shot start): START leaves at Req.StartTimeSec, so the whole schedule moves with it (a no-op at 0).
				TheatreGenAnimSolver::ShiftSolveTimes(Out.Solve.Solved, Req.StartTimeSec);
				if (!(Req.MapSolvedPath ? Req.MapSolvedPath(Out.Solve, OutPath, ShapeError) : DefaultMapSolvedPath(Out.Solve, OutPath, ShapeError)))
				{
					return false;
				}
				// Doc 103 (turn on arrival): each leg's solved time, for the timing plan's second pass (read only by an onArrival turn).
				OutPath.LegSeconds.Init(0.0, NumMarks);
				for (int32 I = 1; I < NumMarks && Out.Solve.Solved.Legs.IsValidIndex(I); ++I)
				{
					OutPath.LegSeconds[I] = Out.Solve.Solved.Legs[I].TravelSecondsSolved;
				}
				return true;
			};
			Out.TwoPass = TheatreRouteTiming::FTwoPassResult();
			if (!TheatreRouteTiming::PlanAndSolve(Req.TimingMarks, Req.TimingOptions, SolveOnce, Out.TwoPass))
			{
				if (!ShapeError.IsEmpty())
				{
					Fail(TEXT("solve"), ShapeError);
				}
				else
				{
					Fail(Out.Solve.FailedStage, Out.TwoPass.NumSolves > 1
						? FString::Printf(TEXT("second solve (after the arrival headings timed the turns): %s"), *Out.Solve.Message) : Out.Solve.Message);
				}
				return false;
			}
			// Each used item's solved leg gait (the leg into its obstacle mark).
			for (FTakeTraversal& Item : Out.Traversals.Items)
			{
				const int32 M = Item.Event.MarkIndex;
				Item.SolvedLegGaitIndex = Item.bUsed && Out.Solve.Solved.Legs.IsValidIndex(M) ? Out.Solve.Solved.Legs[M].GaitIndex : INDEX_NONE;
			}
			return true;
		};

		auto Finish = [&]()
		{
			// 5. Vault suggestions (nothing changes; the leg walks around until one is accepted) and the decision the bake records.
			if (Req.bSuggestVaults && Out.Solve.bOk)
			{
				for (int32 I = 1; I < NumMarks; ++I)
				{
					const bool bTraversed = Out.Traversals.Items.ContainsByPredicate([I](const FTakeTraversal& T)
					{
						return T.bUsed && (T.Event.MarkIndex == I || (T.bStraddlesMark && T.Event.MarkIndex == I - 1));
					});
					if (bTraversed)
					{
						continue;
					}
					const double Walked = Out.Solve.Solved.Legs.IsValidIndex(I) ? Out.Solve.Solved.Legs[I].RoundedLengthCm : -1.0;
					const TArray<TheatreRouteDetect::FLineObstacle> Line = ProbeLineObstacles(Req.World, Req.StageActor, Locations[I - 1], Locations[I]);
					Out.VaultPerMark[I] = TheatreRouteDetect::DetectVault(I, Locations[I - 1], Locations[I], Line, Walked);
					if (Out.VaultPerMark[I].bSuggested)
					{
						// The agent-facing Accept: exactly what the tray's Accept writes (ComputeSuggestedPassAccept, its one source).
						FSuggestedPassAccept Accept;
						FString AcceptWhy;
						if (ComputeSuggestedPassAccept(Req.StageActor, Locations[I - 1], Locations[I], TEXT("vault"), Out.VaultPerMark[I].ObstaclePath, Accept, AcceptWhy)
							== ESuggestedPassRefusal::None)
						{
							Accept.InsertBeforeMark = Marks[I].Name;
							Out.VaultAcceptPerMark[I] = MoveTemp(Accept);
						}
					}
				}
			}
			Out.MarkDecisions.Init(TEXT("none"), NumMarks);
			for (const FTakeTraversal& Item : Out.Traversals.Items)
			{
				const int32 M = Item.Event.MarkIndex;
				if (!Out.MarkDecisions.IsValidIndex(M))
				{
					continue;
				}
				if (Item.Resolved.bJump)
				{
					// Doc 91 section 2: "auto|jump|-|-|gap=150|drop=0|n=29|v=500|used" - a changed gait, speed, N or edge flips it.
					Out.MarkDecisions[M] = FString::Printf(TEXT("%s|%s|-|-|%s|%s"), LexToString(Item.Event.Source),
						Item.Resolved.Jump.Plan.Steps > 0 ? TheatreRouteJump::JumpClassName(Item.Resolved.Jump) : TEXT("jump"),
						Item.Resolved.Jump.Plan.Steps > 0 ? *TheatreRouteJump::JumpFingerprint(Item.Resolved.Jump).RightChop(5) : TEXT("-"),
						Item.bUsed ? TEXT("used") : *Item.IgnoredCode);
					continue;
				}
				const TheatreRouteDetect::FClimbDetection& D = Out.ClimbPerMark[M];
				// "|arrive=landing" (lead ruling 2026-10-13): only on a USED mantle / climb that arrives at its landing - a different drive
				// from the walk on the top, so it is part of the decision; every other decision string is exactly what it was.
				// "|vaultdrop=<drop, clip steps, N, seed>" (2026-11-11): only on a USED vault-then-drop - a flipped floor, clip or seed reads the
				// take out of date; every other decision string is exactly what it was.
				Out.MarkDecisions[M] = FString::Printf(TEXT("%s|%s|%s|%s|rise=%d|%s%s%s"), LexToString(Item.Event.Source),
					Item.Resolved.bGeometryValid ? RC::TraversalClassName(Item.Resolved.Geometry.Class) : *Item.Event.Kind,
					*Item.Event.ObstaclePath, *Item.Resolved.Entry.ObjectPath,
					// Review fix 14: the decision records what PLAYED - the class is the crossing's (after its take-off-surface override), and
					// when that override replaced the detector's class the rise is the crossing's height too (never a climb with a mantle's rise).
					(D.RiseCm.IsSet() && !(Item.Event.ForcedClass.IsSet() && Item.Resolved.bGeometryValid && *Item.Event.ForcedClass != Item.Resolved.Geometry.Class))
						? FMath::RoundToInt32(*D.RiseCm) : (Item.Resolved.bGeometryValid ? FMath::RoundToInt32(Item.Resolved.Geometry.HeightCm) : -1),
					Item.bUsed ? TEXT("used") : *Item.IgnoredCode, Item.bUsed && Item.Leg.bLandingIsArrival ? TEXT("|arrive=landing") : TEXT(""),
					Item.bUsed && Item.Resolved.VaultDrop.bVaultDrop && Item.Resolved.VaultDrop.bValid
						? *FString::Printf(TEXT("%s%s"), TheatreRouteJump::GVaultDropDecisionMark, *TheatreRouteJump::VaultDropFingerprint(Item.Resolved.VaultDrop)) : TEXT(""));
			}
			Out.DecisionFingerprint = FString::Join(Out.MarkDecisions, TEXT(";"));
			Out.bOk = Out.Solve.bOk;
		};

		if (bTraversals)
		{
			PreFlight();
		}
		if (!SolveAll())
		{
			Finish();
			Out.bOk = false;
			return;
		}
		if (!bTraversals)
		{
			Finish();
			return;
		}

		// 4. GAIT <-> CLIP, once: re-select every used item whose leg solved at another gait than its clip was chosen for.
		bool bResolve = false;
		for (FTakeTraversal& Item : Out.Traversals.Items)
		{
			if (!Item.bUsed || Item.Resolved.bJump || Item.SolvedLegGaitIndex == INDEX_NONE || GaitIndexOf(Item.Resolved.Gait) == Item.SolvedLegGaitIndex)
			{
				continue; // (a jump's speed follows the solve in step 4c, not by re-selecting a clip)
			}
			const FString Before = Item.Resolved.Gait;
			const FString SolvedGait = GaitNameOf(Item.SolvedLegGaitIndex);
			FTakeTraversal Trial = Item;
			ResolveItem(Req.StageActor, Marks, Trial, SolvedGait, Req.StepSeconds);
			if (Trial.bUsed && Trial.Resolved.Entry.ObjectPath == Item.Resolved.Entry.ObjectPath)
			{
				// The same clip serves the solved gait: nothing to re-solve; say which gait it now stands for.
				Item.Resolved.Gait = SolvedGait;
				Out.Notes.Add(FString::Printf(TEXT("traversal %s: the leg solved at %s (the clip was chosen for %s) - the same clip serves both"),
					*Item.Event.Name, *SolvedGait, *Before));
				continue;
			}
			Trial.bGaitReselected = true;
			Trial.GaitBefore = Before;
			Trial.SolvedLegGaitIndex = Item.SolvedLegGaitIndex;
			Out.Notes.Add(FString::Printf(TEXT("traversal %s: the leg solved at %s, not %s - clip re-selected for %s (%s) and the take re-solved"),
				*Item.Event.Name, *SolvedGait, *Before, *SolvedGait,
				Trial.bUsed ? *Trial.Resolved.Entry.ObjectPath : *FString::Printf(TEXT("now ignored: %s"), *Trial.IgnoredReason)));
			Item = MoveTemp(Trial);
			bResolve = true;
		}
		if (bResolve)
		{
			Out.bGaitReselected = true;
			const TArray<FVector> Anchors = ExtraAnchors(Out.Traversals, Marks);
			if (Anchors != Out.Nav.ExtraAnchorsUE)
			{
				Build(Anchors); // a take-off / landing moved with the new clip: its patch must be kept
			}
			PreFlight();
			if (!SolveAll())
			{
				Finish();
				Out.bOk = false;
				return;
			}
			for (FTakeTraversal& Item : Out.Traversals.Items)
			{
				if (Item.bUsed && !Item.Resolved.bJump && Item.SolvedLegGaitIndex != INDEX_NONE && GaitIndexOf(Item.Resolved.Gait) != Item.SolvedLegGaitIndex)
				{
					const FString Line = FString::Printf(TEXT("the leg still solves at %s after the clip was re-selected for %s - the clip plays as chosen (re-selected once only)"),
						GaitNameOf(Item.SolvedLegGaitIndex), *Item.Resolved.Gait);
					Item.Resolved.Warnings.Add(Line);
					Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *Line));
				}
			}
		}

		// 4b. APPROACH <-> CLIP, once (WantsStandingClip): a take-off the solved walk cannot reach at its clip's entry speed gets the
		// class's standing clip. The sc_02 sh002 mantle: the walk mantle's 266 cm run-in put its take-off 16 cm BEHIND the stop mark
		// before it - a 16 cm walk from rest to 197 cm/s (needs ~35 cm at walk's start accel), entered by turning round. The bake then
		// never reached the take-off along its walk-in and failed after the full simulation. A standing clip takes off near the face.
		// The landing side is deliberately NOT switched on its own: a standing clip there would add a stop before the obstacle that the
		// approach does not need, and the passing stored vault's 220 cm run-out is "too short to stop" by the same measure.
		//
		// REVIEW FIX (2026-10-14, "stale run clip kept note"): the 85 % tolerance used to be judged - and its "kept" note written - from the
		// FIRST solve only. When another item's swap re-solved the take, the take-off speeds moved and a kept item was never looked at
		// again. Now: (1) the swaps as before, from the first solve; (2) after that re-solve, ONE re-check of every item the rule has not
		// tried yet - an item now under 85 % is swapped the same way and the take re-solved once more; (3) the "kept" notes are written
		// from the FINAL solve only. Bounded: each item is tried at most once, and there are at most two re-solves here. A take whose
		// first solve swaps nothing is solved exactly as before (only the kept notes' position in Out.Notes moves).
		TSet<int32> StandingTried; // items the approach rule already tried (swapped, or no standing clip could replace them)
		auto WantsStanding = [&Out](const FTakeTraversal& Item) -> bool
		{
			const int32 M = Item.Event.MarkIndex;
			return Item.bUsed && !Item.Resolved.bJump && Out.Solve.Solved.Legs.IsValidIndex(M)
				&& WantsStandingClip(Out.Solve.Solved.Legs[M], Item.PieceIndex, Item.Resolved.Gait, Item.Event.Variant);
		};
		// Re-selects Item for its class's standing clip from the CURRENT solve (true), or says why it cannot and keeps it (false).
		// AfterResolve: "" on the first pass; the re-check's words otherwise.
		auto TrySwapToStanding = [&](FTakeTraversal& Item, const TCHAR* AfterResolve) -> bool
		{
			const TheatreGenAnimSolver::FLegResult& Leg = Out.Solve.Solved.Legs[Item.Event.MarkIndex];
			const FString Why = FString::Printf(TEXT("%sthe %.0fcm walk to the take-off is too short to reach %s's entry speed %.0f cm/s"),
				AfterResolve, Leg.ApproachLengthCm, *Item.Resolved.Entry.ObjectPath, Leg.TakeOffSpeedCmS);
			FTakeTraversal Trial = Item;
			ResolveItem(Req.StageActor, Marks, Trial, GStandGait, Req.StepSeconds);
			if (!Trial.bUsed || !Trial.Resolved.Entry.Gait.Equals(GStandGait, ESearchCase::IgnoreCase))
			{
				// No stand clip listed for the class (the selection fell back to "any" / failed), or the stand clip cannot be placed:
				// today's behaviour, said plainly.
				const FString Line = FString::Printf(TEXT("%s, and no standing clip can replace it (%s) - kept; it takes off slower than it was cut for"),
					*Why, Trial.bUsed ? *FString::Printf(TEXT("no '%s' %s clip is listed in beat_clips.json"), GStandGait, RC::TraversalClassName(Item.Resolved.Geometry.Class))
						: *Trial.IgnoredReason);
				Item.Resolved.Warnings.Add(Line);
				Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *Line));
				return false;
			}
			Trial.bGaitReselected = true;
			Trial.GaitBefore = Item.Resolved.Gait;
			Trial.SolvedLegGaitIndex = Item.SolvedLegGaitIndex;
			Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s - clip re-selected for %s (%s) and the take re-solved"),
				*Item.Event.Name, *Why, GStandGait, *Trial.Resolved.Entry.ObjectPath));
			Item = MoveTemp(Trial);
			return true;
		};
		// The re-solve after a swap (false = the solve failed: Finish ran, the caller returns).
		auto ReSolveAfterStandingSwap = [&]() -> bool
		{
			const TArray<FVector> Anchors = ExtraAnchors(Out.Traversals, Marks);
			if (Anchors != Out.Nav.ExtraAnchorsUE)
			{
				Build(Anchors); // the standing clip's take-off / landing are elsewhere: their patches must be kept
			}
			PreFlight();
			if (!SolveAll())
			{
				Finish();
				Out.bOk = false;
				return false;
			}
			return true;
		};

		bool bApproachResolve = false;
		for (int32 ItemIndex = 0; ItemIndex < Out.Traversals.Items.Num(); ++ItemIndex)
		{
			FTakeTraversal& Item = Out.Traversals.Items[ItemIndex];
			if (!WantsStanding(Item))
			{
				continue; // within the tolerance, or not short: its "kept" note (if any) is written from the final solve, below
			}
			StandingTried.Add(ItemIndex);
			bApproachResolve |= TrySwapToStanding(Item, TEXT(""));
		}
		if (bApproachResolve)
		{
			if (!ReSolveAfterStandingSwap())
			{
				return;
			}
			// (2) The one re-check: the re-solve moved the take-off speeds of the items it did not swap.
			bool bRecheckResolve = false;
			for (int32 ItemIndex = 0; ItemIndex < Out.Traversals.Items.Num(); ++ItemIndex)
			{
				FTakeTraversal& Item = Out.Traversals.Items[ItemIndex];
				if (StandingTried.Contains(ItemIndex) || !WantsStanding(Item))
				{
					continue;
				}
				StandingTried.Add(ItemIndex);
				bRecheckResolve |= TrySwapToStanding(Item, TEXT("after the take was re-solved for another traversal's standing clip, "));
			}
			if (bRecheckResolve && !ReSolveAfterStandingSwap())
			{
				return;
			}
			for (FTakeTraversal& Item : Out.Traversals.Items)
			{
				const int32 M = Item.Event.MarkIndex;
				if (Item.bUsed && Item.Resolved.Gait.Equals(GStandGait, ESearchCase::IgnoreCase) && Out.Solve.Solved.Legs.IsValidIndex(M)
					&& Out.Solve.Solved.Legs[M].TakeOffShortOfEntryPiece == Item.PieceIndex)
				{
					const FString Line = FString::Printf(TEXT("even the standing clip's take-off cannot be reached at its entry speed %.0f cm/s over the %.0fcm walk - it plays as chosen (re-selected once only)"),
						Out.Solve.Solved.Legs[M].TakeOffSpeedCmS, Out.Solve.Solved.Legs[M].ApproachLengthCm);
					Item.Resolved.Warnings.Add(Line);
					Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *Line));
				}
			}
		}
		// (3) Route-baker/9: flagged short but within the tolerance - kept, and said - judged from the FINAL solve (called after 4c too,
		// whose jump re-plan also re-solves). An item the re-check never got to that the last re-solve put under the tolerance is said
		// as such (each item is tried once; no further re-solve).
		auto AddKeptRunClipNotes = [&]()
		{
			for (int32 ItemIndex = 0; ItemIndex < Out.Traversals.Items.Num(); ++ItemIndex)
			{
				FTakeTraversal& Item = Out.Traversals.Items[ItemIndex];
				const int32 M = Item.Event.MarkIndex;
				if (!Item.bUsed || Item.Resolved.bJump || !Out.Solve.Solved.Legs.IsValidIndex(M) || Item.PieceIndex == INDEX_NONE
					|| Out.Solve.Solved.Legs[M].TakeOffShortOfEntryPiece != Item.PieceIndex || !Item.Event.Variant.IsEmpty()
					|| Item.Resolved.Gait.Equals(GStandGait, ESearchCase::IgnoreCase))
				{
					continue;
				}
				const TheatreGenAnimSolver::FLegResult& Short = Out.Solve.Solved.Legs[M];
				FString Line;
				if (!WantsStanding(Item))
				{
					Line = FString::Printf(TEXT("the walk reaches %.0f of %s's %.0f cm/s entry speed at the take-off (within %.0f %%) - the clip is kept; it takes off slightly slower than it was cut for"),
						Short.ReachableTakeOffSpeedCmS, *Item.Resolved.Entry.ObjectPath, Short.TakeOffSpeedCmS, 100.0 * GRunClipEntryToleranceFrac);
				}
				else if (!StandingTried.Contains(ItemIndex))
				{
					Line = FString::Printf(TEXT("after the take was re-solved for other traversals, the walk reaches only %.0f of %s's %.0f cm/s entry speed at the take-off (under the %.0f %% tolerance) - the clip is kept (re-checked once only); it takes off slower than it was cut for"),
						Short.ReachableTakeOffSpeedCmS, *Item.Resolved.Entry.ObjectPath, Short.TakeOffSpeedCmS, 100.0 * GRunClipEntryToleranceFrac);
				}
				else
				{
					continue; // tried and no standing clip could replace it: TrySwapToStanding already said so
				}
				Item.Resolved.Warnings.Add(Line);
				Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *Line));
			}
		};

		// 4c. Doc 91 section 2 - THE RUN-UP SPEED, once: a jump is first planned at its gait's cruise; the solve then knows the speed the
		// walk actually reaches at the take-off (a run-up too short to accelerate - from the solver's own model - or a leg solved at
		// another gait). More than 1 cm/s off: re-planned at that speed and the take re-solved; still off after that = amber.
		// ROUTE-BAKER/10 - A RUN-UP JUMP (the plan's RunUpSpeedCmS > 0) is compared differently: (a) the solved leg's cruise against the
		// approach the run-up was placed for (an authored travel time can solve the leg at another speed) -> re-placed for that cruise;
		// else (b) what the SOLVED run-up reached at the take-off against the planned take-off speed -> re-planned at what it reaches (the
		// arc then honestly flies at that speed). OutRunUpCap is set only for (b). The same once-only re-plan, the same amber after it.
		auto JumpSpeedAtTakeOff = [&Out](const FTakeTraversal& Item, double& OutSpeed, TOptional<double>& OutRunUpCap) -> bool
		{
			OutRunUpCap.Reset();
			const int32 M = Item.Event.MarkIndex;
			if (!Item.bUsed || !Item.Resolved.bJump || !Out.Solve.bOk || !Out.Solve.Solved.Legs.IsValidIndex(M))
			{
				return false;
			}
			const TheatreGenAnimSolver::FLegResult& Leg = Out.Solve.Solved.Legs[M];
			const TheatreRouteJump::FJumpLegResult& PlannedJump = Item.Resolved.Jump;
			if (PlannedJump.RunUpSpeedCmS > 0.0)
			{
				if (!Leg.bHasRunUp)
				{
					return false; // (the stitch dropped it - nothing to compare; the solve's own warnings say why)
				}
				if (FMath::Abs(Leg.CruiseCmS - PlannedJump.ApproachSpeedCmS) > 1.0)
				{
					OutSpeed = Leg.CruiseCmS;
					return true;
				}
				OutSpeed = PlannedJump.ApproachSpeedCmS;
				if (Leg.TakeOffSpeedCmS < Item.Resolved.EntrySpeedCmS - 1.0)
				{
					OutRunUpCap = Leg.TakeOffSpeedCmS;
					return true;
				}
				return false;
			}
			double Speed = FMath::Min(Leg.TakeOffSpeedCmS > 0.0 ? Leg.TakeOffSpeedCmS : Item.Resolved.EntrySpeedCmS, GaitCruiseCmS(Leg.GaitIndex));
			if (Leg.TakeOffShortOfEntryPiece == Item.PieceIndex)
			{
				const double Accel = UTheatreNavDriverComponent::GetMeasuredGaitRow(FMath::Clamp(Leg.GaitIndex, 0, 2),
					UTheatreNavDriverComponent::GetGaitStyleIndex()).StartAccelCmS2;
				Speed = FMath::Min(Speed, FMath::Sqrt(FMath::Max(0.0, Leg.StartSpeedCmS * Leg.StartSpeedCmS + 2.0 * FMath::Max(Accel, 0.0) * Leg.ApproachLengthCm)));
			}
			OutSpeed = Speed;
			return FMath::Abs(Speed - Item.Resolved.EntrySpeedCmS) > 1.0;
		};
		bool bJumpReplan = false;
		for (FTakeTraversal& Item : Out.Traversals.Items)
		{
			double Speed = 0.0;
			TOptional<double> RunUpCap;
			if (!JumpSpeedAtTakeOff(Item, Speed, RunUpCap))
			{
				continue;
			}
			if (Item.Resolved.Jump.RunUpSpeedCmS > 0.0)
			{
				Out.Notes.Add(RunUpCap.IsSet()
					? FString::Printf(TEXT("traversal %s: the run-up reaches %.0f cm/s at the take-off, not the planned %.0f - the %s is re-planned at that speed and the take re-solved"),
						*Item.Event.Name, *RunUpCap, Item.Resolved.EntrySpeedCmS, TheatreRouteJump::JumpClassName(Item.Resolved.Jump))
					: FString::Printf(TEXT("traversal %s: the leg solved at %.0f cm/s, not the %.0f the run-up was placed for - the run-up is re-placed and the take re-solved"),
						*Item.Event.Name, Speed, Item.Resolved.Jump.ApproachSpeedCmS));
				Item.JumpRunUpCapCmS = RunUpCap;
			}
			else
			{
				Out.Notes.Add(FString::Printf(TEXT("traversal %s: the walk reaches %.0f cm/s at the take-off, not %.0f - the %s is re-planned at that speed and the take re-solved"),
					*Item.Event.Name, Speed, Item.Resolved.EntrySpeedCmS, TheatreRouteJump::JumpClassName(Item.Resolved.Jump)));
			}
			Item.JumpSpeedCmS = Speed;
			ResolveItem(Req.StageActor, Marks, Item, Item.Resolved.Gait, Req.StepSeconds);
			bJumpReplan = true;
		}
		if (bJumpReplan)
		{
			const TArray<FVector> Anchors = ExtraAnchors(Out.Traversals, Marks);
			if (Anchors != Out.Nav.ExtraAnchorsUE)
			{
				Build(Anchors);
			}
			PreFlight();
			if (!SolveAll())
			{
				Finish();
				Out.bOk = false;
				return;
			}
			for (FTakeTraversal& Item : Out.Traversals.Items)
			{
				double Speed = 0.0;
				TOptional<double> RunUpCap;
				if (JumpSpeedAtTakeOff(Item, Speed, RunUpCap))
				{
					const FString Line = Item.Resolved.Jump.RunUpSpeedCmS > 0.0
						? FString::Printf(TEXT("after the re-plan the run-up still reaches %.0f cm/s at the take-off (planned %.0f; the leg walks at %.0f) - it jumps as planned (re-planned once only)"),
							Out.Solve.Solved.Legs[Item.Event.MarkIndex].TakeOffSpeedCmS, Item.Resolved.EntrySpeedCmS, Out.Solve.Solved.Legs[Item.Event.MarkIndex].CruiseCmS)
						: FString::Printf(TEXT("the walk still reaches %.0f cm/s at the take-off after the re-plan at %.0f - it jumps as planned (re-planned once only)"),
							Speed, Item.Resolved.EntrySpeedCmS);
					Item.Resolved.Warnings.Add(Line);
					Out.Notes.Add(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *Line));
				}
			}
		}
		AddKeptRunClipNotes(); // from the final solve (review fix 2026-10-14) - before Finish, as the inline notes were
		Finish();
	}

	TSharedRef<FJsonObject> ItemToJson(const FTakeTraversal& Item, const SW::FWorldSolveOutput* Solve)
	{
		const FResolvedTraversal& R = Item.Resolved;
		const RC::FCrossingGeometry& G = R.Geometry;
		const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("source"), LexToString(Item.Event.Source));
		J->SetStringField(TEXT("event"), Item.Event.Name);
		J->SetNumberField(TEXT("mark_index"), Item.Event.MarkIndex);
		J->SetStringField(TEXT("kind"), Item.Event.Kind);
		J->SetStringField(TEXT("obstacle_path"), Item.Event.ObstaclePath);
		J->SetStringField(TEXT("variant"), Item.Event.Variant);
		J->SetBoolField(TEXT("valid"), R.bValid && Item.IgnoredCode.IsEmpty());
		J->SetBoolField(TEXT("used"), Item.bUsed);
		J->SetStringField(TEXT("code"), Item.bUsed ? FString() : Item.IgnoredCode);
		J->SetStringField(TEXT("reason"), Item.bUsed ? FString() : Item.IgnoredReason);
		J->SetField(TEXT("warnings"), JStrArray(R.Warnings));
		const bool bHeight = R.bEvaluated && HeightKnown(G);
		J->SetField(TEXT("class"), R.bJump
			? (R.Jump.Plan.Steps > 0 ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(TheatreRouteJump::JumpClassName(R.Jump))) : JNull())
			: (R.bGeometryValid ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(RC::TraversalClassName(G.Class))) : JNull()));
		J->SetField(TEXT("height_cm"), bHeight && !R.bJump ? JNum(G.HeightCm) : JNull());
		J->SetField(TEXT("depth_cm"), R.bGeometryValid && !R.bJump ? JNum(G.DepthCm) : JNull());
		J->SetBoolField(TEXT("straddles_mark"), Item.bStraddlesMark);
		const bool bPin = !G.PinDirection.IsNearlyZero();
		J->SetField(TEXT("cross_point"), bPin ? JVec(G.CrossPoint) : JNull());
		J->SetField(TEXT("cross_direction"), bPin ? JVec(G.CrossDirection) : JNull());
		// The pin the marks give now (rules 1-3 passed): what the tray stores; a stale stored pin is INVALID PIN_STALE with these to re-pin.
		J->SetField(TEXT("pin_point"), bPin ? JVec(G.PinPoint) : JNull());
		J->SetField(TEXT("pin_direction"), bPin ? JVec(G.PinDirection) : JNull());
		J->SetField(TEXT("stored_pin_point"), Item.Event.CrossPoint.IsSet() ? JVec(*Item.Event.CrossPoint) : JNull());
		J->SetField(TEXT("stored_pin_direction"), Item.Event.CrossDirection.IsSet() ? JVec(*Item.Event.CrossDirection) : JNull());
		const bool bClip = !R.Entry.ObjectPath.IsEmpty();
		J->SetStringField(TEXT("clip"), R.Entry.ObjectPath);
		J->SetStringField(TEXT("clip_how"), R.ClipHow);
		J->SetStringField(TEXT("clip_gait"), R.Entry.Gait);
		J->SetStringField(TEXT("chosen_for_gait"), R.Gait);
		J->SetBoolField(TEXT("gait_reselected"), Item.bGaitReselected);
		J->SetStringField(TEXT("gait_before"), Item.GaitBefore);
		J->SetField(TEXT("solved_leg_gait"), Item.SolvedLegGaitIndex != INDEX_NONE
			? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(GaitNameOf(Item.SolvedLegGaitIndex))) : JNull());
		const bool bFacts = R.bValid;
		J->SetField(TEXT("seconds_to_ledge"), bFacts ? JNum(R.Clip.SecondsToLedge) : JNull());
		J->SetField(TEXT("seconds_to_hand_back"), bFacts ? JNum(R.Clip.SecondsToHandBack) : JNull());
		J->SetField(TEXT("take_off_to_ledge_cm"), bFacts ? JNum(R.Clip.TakeOffToLedgeCm) : JNull());
		J->SetField(TEXT("landing_from_ledge_cm"), bFacts ? JNum(R.Clip.LandingFromLedgeCm) : JNull());
		J->SetField(TEXT("entry_speed_cm_s"), bFacts ? JNum(R.EntrySpeedCmS) : JNull());
		J->SetField(TEXT("exit_speed_cm_s"), bFacts ? JNum(R.ExitSpeedCmS) : JNull());
		J->SetStringField(TEXT("speed_source"), bClip ? FString::Printf(
			TEXT("derived from the clip's root track: entry = the median root speed over its straight walk-in, exit = the median over the last %.2f s before the hand-back"),
			TheatreBeatClips::GExitSpeedWindowSeconds) : FString());
		J->SetField(TEXT("take_off"), bFacts ? JVec(R.Crossing.TakeOff) : JNull());
		J->SetField(TEXT("landing"), bFacts ? JVec(R.Crossing.Landing) : JNull());
		J->SetField(TEXT("arrival"), ArrivalToJson(Item));
		// Doc 91 (additive): a jump / drop's plan and arc (null for every other traversal).
		J->SetField(TEXT("jump"), JumpToJson(&Item));
		// 2026-11-11 (additive): a vault-then-drop's fall (null for every other traversal).
		J->SetField(TEXT("vault_drop"), VaultDropToJson(&Item));

		const TheatreGenAnimSolver::FTraversalPieceResult* Piece = nullptr;
		if (Item.bUsed && Solve && Solve->bOk && Solve->Solved.TraversalPieces.IsValidIndex(Item.PieceIndex))
		{
			Piece = &Solve->Solved.TraversalPieces[Item.PieceIndex];
		}
		J->SetField(TEXT("take_off_seconds"), Piece ? JNum(Piece->TakeOffTimeSec) : JNull());
		J->SetField(TEXT("crossing_seconds"), Piece ? JNum(Piece->CrossingTimeSec) : JNull());
		J->SetField(TEXT("landing_seconds"), Piece ? JNum(Piece->LandingTimeSec) : JNull());
		J->SetField(TEXT("take_off_driven_index"), Piece ? JNum(Piece->TakeOffDrivenIndex) : JNull());
		// Route-baker/10 (additive): when a jump's run-up begins (null without one).
		J->SetField(TEXT("run_up_start_seconds"), Piece && Item.Leg.RunUpSpeedCmS > 0.0 ? JNum(Piece->RunUpStartTimeSec) : JNull());
		J->SetField(TEXT("run_off_end_driven_index"), Piece && Piece->RunOffEndDrivenIndex != INDEX_NONE ? JNum(Piece->RunOffEndDrivenIndex) : JNull());
		J->SetField(TEXT("landing_driven_index"), Piece ? JNum(Piece->LandingDrivenIndex) : JNull());
		const bool bSnaps = Piece && Solve->TakeOffSnapCm.IsValidIndex(Item.PieceIndex) && Solve->LandingSnapCm.IsValidIndex(Item.PieceIndex);
		J->SetField(TEXT("take_off_snap_cm"), bSnaps ? JNum(Solve->TakeOffSnapCm[Item.PieceIndex]) : JNull());
		J->SetField(TEXT("landing_snap_cm"), bSnaps ? JNum(Solve->LandingSnapCm[Item.PieceIndex]) : JNull());
		return J;
	}

	FString DescribeItem(const FTakeTraversal& Item)
	{
		const FResolvedTraversal& R = Item.Resolved;
		if (R.bJump && Item.bUsed)
		{
			const TheatreRouteJump::FJumpLegResult& J = R.Jump;
			// Route-baker/10: "approach" is the leg's walk; a run-up says where it starts and what it reaches.
			return FString::Printf(TEXT("%s (mark %d): %s | take-off %s landing %s | gap %.0f cm drop %.0f cm | %d steps (%.3fs) apex %.0f cm | approach %.0f cm/s (%s)%s, launch %.0f cm/s (%s)%s"),
				*Item.Event.Name, Item.Event.MarkIndex, TheatreRouteJump::JumpClassName(J), *J.TakeOff.ToCompactString(), *J.Landing.ToCompactString(),
				J.GapCm, J.DropCm, J.Plan.Steps, J.Plan.Arc.FlightSeconds, J.ApexCm, J.RunUpSpeedCmS > 0.0 ? J.ApproachSpeedCmS : R.EntrySpeedCmS, *R.Gait,
				J.RunUpSpeedCmS > 0.0 ? *FString::Printf(TEXT(", run-up %.0f cm at %s from %s to %.0f cm/s%s"), J.RunUpLengthCm, GaitNameOf(J.RunUpGaitIndex),
					*J.RunUpStart.ToCompactString(), J.RunUpSpeedCmS, J.bRunUpFromLegStart ? TEXT(" (from the leg's start)") : TEXT("")) : TEXT(""),
				J.LaunchSpeedCmS, TheatreRouteJump::JumpFlightName(J.Flight),
				R.Warnings.Num() ? *FString::Printf(TEXT(" | warnings: %s"), *FString::Join(R.Warnings, TEXT("; "))) : TEXT(""));
		}
		if (!Item.bUsed)
		{
			return FString::Printf(TEXT("%s (%s over %s, mark %d): IGNORED %s - %s%s"), *Item.Event.Name, *Item.Event.Kind,
				*LastSegment(Item.Event.ObstaclePath), Item.Event.MarkIndex, *Item.IgnoredCode, *Item.IgnoredReason,
				R.Warnings.Num() ? *FString::Printf(TEXT(" | warnings: %s"), *FString::Join(R.Warnings, TEXT("; "))) : TEXT(""));
		}
		const TheatreRouteJump::FVaultDropResult& V = R.VaultDrop;
		return FString::Printf(TEXT("%s (mark %d): %s | clip %s for %s%s | entry %.0f / exit %.0f cm/s | to ledge %.3fs, hand-back %.3fs%s"),
			*Item.Event.Name, Item.Event.MarkIndex, *RC::Describe(R.Crossing), *R.Entry.ObjectPath, *R.Gait,
			Item.bGaitReselected ? *FString::Printf(TEXT(" (re-selected from %s)"), *Item.GaitBefore) : TEXT(""),
			R.EntrySpeedCmS, R.ExitSpeedCmS, R.Clip.SecondsToLedge, R.Clip.SecondsToHandBack,
			// 2026-11-11 (vault-then-drop): where the clip lets go, the seed, the fall (only on such an item).
			V.bVaultDrop && V.bValid ? *FString::Printf(TEXT(" | VAULT-DROP: clip lets go at %s after %d steps, seed vh %.1f vz %.1f cm/s -> fall %d steps (%.3fs), drop %.1f cm, carry %.1f cm, lands %s (launch vh %.1f vz %.1f, touchdown vz %.1f cm/s)"),
				*V.HandOff.ToCompactString(), V.ClipSteps, V.SeedHorizontalSpeedCmS, V.SeedVerticalSpeedCmS, V.Plan.Steps, V.Plan.Arc.FlightSeconds, V.DropCm, V.CarryCm,
				*V.Landing.ToCompactString(), V.Plan.HorizontalSpeedCmS, V.Plan.Arc.VerticalVelocity, V.Plan.TouchdownVzCmS) : TEXT(""));
	}

	TSharedRef<FJsonObject> MarkTraversalToJson(const FRouteSolveResult& Result, int32 MarkIndex)
	{
		const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		const FTakeTraversal* Item = Result.Traversals.Items.FindByPredicate([MarkIndex](const FTakeTraversal& T) { return T.Event.MarkIndex == MarkIndex; });
		const TheatreRouteDetect::FClimbDetection* D = Result.ClimbPerMark.IsValidIndex(MarkIndex) ? &Result.ClimbPerMark[MarkIndex] : nullptr;
		J->SetStringField(TEXT("source"), Item ? LexToString(Item->Event.Source) : TEXT("none"));
		J->SetField(TEXT("kind"), Item ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Item->Event.Kind)) : JNull());
		J->SetField(TEXT("class"), Item && Item->Resolved.bJump
			? (Item->Resolved.Jump.Plan.Steps > 0 ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(TheatreRouteJump::JumpClassName(Item->Resolved.Jump))) : JNull())
			: (Item && Item->Resolved.bGeometryValid
				? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(RC::TraversalClassName(Item->Resolved.Geometry.Class))) : JNull()));
		J->SetField(TEXT("obstacle_path"), Item ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Item->Event.ObstaclePath))
			: (D && !D->ObstaclePath.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(D->ObstaclePath)) : JNull()));
		J->SetField(TEXT("rise_cm"), D && D->RiseCm.IsSet() ? JNum(*D->RiseCm) : JNull());
		J->SetBoolField(TEXT("used"), Item && Item->bUsed);
		J->SetStringField(TEXT("code"), Item && !Item->bUsed ? Item->IgnoredCode : FString());
		J->SetStringField(TEXT("reason"), Item && !Item->bUsed ? Item->IgnoredReason : FString());
		// What the detector said about the mark itself (index 0 = START is never probed).
		const TSharedRef<FJsonObject> Det = MakeShared<FJsonObject>();
		Det->SetStringField(TEXT("class"), D ? TheatreRouteDetect::LexToString(D->Class) : TEXT("none"));
		Det->SetBoolField(TEXT("needed"), D && D->bNeeded);
		Det->SetBoolField(TEXT("hysteresis_held"), D && D->bHysteresisHeld);
		Det->SetStringField(TEXT("reason"), D ? D->Reason : FString());
		Det->SetField(TEXT("face_normal"), D && D->FaceAxis != INDEX_NONE ? JVec(D->FaceNormal) : JNull());
		Det->SetField(TEXT("warnings"), JStrArray(D ? D->Warnings : TArray<FString>()));
		Det->SetStringField(TEXT("fingerprint"), D ? TheatreRouteDetect::ClimbFingerprint(*D) : FString(TEXT("none")));
		J->SetObjectField(TEXT("detection"), Det);
		const TheatreRouteDetect::FVaultSuggestion* V = Result.VaultPerMark.IsValidIndex(MarkIndex) ? &Result.VaultPerMark[MarkIndex] : nullptr;
		if (V && V->bSuggested)
		{
			const TSharedRef<FJsonObject> Sug = MakeShared<FJsonObject>();
			Sug->SetStringField(TEXT("kind"), TEXT("vault"));
			Sug->SetStringField(TEXT("text"), V->Text);
			Sug->SetStringField(TEXT("obstacle_path"), V->ObstaclePath);
			Sug->SetNumberField(TEXT("height_cm"), V->HeightCm);
			Sug->SetNumberField(TEXT("depth_cm"), V->DepthCm);
			Sug->SetNumberField(TEXT("straight_cm"), V->StraightCm);
			Sug->SetField(TEXT("detour_cm"), V->DetourCm >= 0.0 ? JNum(V->DetourCm) : JNull());
			// The agent's Accept (choreoGRAPH contract): exactly what the tray's Accept writes - ComputeSuggestedPassAccept, one function.
			const TOptional<FSuggestedPassAccept>* Accept = Result.VaultAcceptPerMark.IsValidIndex(MarkIndex) ? &Result.VaultAcceptPerMark[MarkIndex] : nullptr;
			if (Accept && Accept->IsSet())
			{
				Sug->SetObjectField(TEXT("accept"), SuggestedPassAcceptToJson(Accept->GetValue(), V->ObstaclePath));
			}
			else
			{
				Sug->SetField(TEXT("accept"), JNull());
			}
			J->SetObjectField(TEXT("suggestion"), Sug);
		}
		else
		{
			J->SetField(TEXT("suggestion"), JNull());
		}
		J->SetStringField(TEXT("decision"), Result.MarkDecisions.IsValidIndex(MarkIndex) ? Result.MarkDecisions[MarkIndex] : FString(TEXT("none")));
		// Lead ruling 2026-10-13 (additive): where this mark is arrived at - the landing (with how far past the authored mark) or the mark.
		J->SetField(TEXT("arrival"), Item ? ArrivalToJson(*Item) : JNull());
		// Doc 91 (additive): the jump on the leg INTO this mark (its plan and arc), and the jump decision for that leg.
		J->SetField(TEXT("jump"), JumpToJson(Item));
		// 2026-11-11 (additive): the vault-then-drop's fall on the leg INTO this mark (null otherwise).
		J->SetField(TEXT("vault_drop"), VaultDropToJson(Item));
		J->SetStringField(TEXT("jump_decision"), Result.JumpPerMark.IsValidIndex(MarkIndex) ? Result.JumpPerMark[MarkIndex].Reason : FString());
		J->SetBoolField(TEXT("straight_on_top"), Result.StraightLegInto.IsValidIndex(MarkIndex) && Result.StraightLegInto[MarkIndex]);
		return J;
	}
}
