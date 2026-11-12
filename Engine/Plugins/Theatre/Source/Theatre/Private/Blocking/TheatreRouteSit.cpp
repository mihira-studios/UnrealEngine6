// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSit.h"

#include "Animation/AnimMontage.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreRouteJump.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreGround.h"
#include "USDStageActor.h"

namespace TheatreRouteSit
{
	namespace
	{
		double YawOf(const FQuat& Q) { return Q.Rotator().Yaw; }

		FString JStr(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			FString S;
			return O.IsValid() && O->TryGetStringField(Key, S) ? S : FString();
		}

		bool JVec3(const TSharedPtr<FJsonObject>& O, const TCHAR* Key, FVector& Out)
		{
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			if (!O.IsValid() || !O->TryGetArrayField(Key, A) || !A || A->Num() != 3)
			{
				return false;
			}
			double V[3];
			for (int32 I = 0; I < 3; ++I)
			{
				if (!(*A)[I].IsValid() || !(*A)[I]->TryGetNumber(V[I]))
				{
					return false;
				}
			}
			Out = FVector(V[0], V[1], V[2]);
			return true;
		}

		bool JInt(const TSharedPtr<FJsonObject>& O, const TCHAR* Key, int32& Out)
		{
			double D = 0.0;
			if (!O.IsValid() || !O->TryGetNumberField(Key, D) || D != FMath::RoundToDouble(D))
			{
				return false;
			}
			Out = static_cast<int32>(D);
			return true;
		}

		TArray<TSharedPtr<FJsonValue>> JArr(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			return O.IsValid() && O->TryGetArrayField(Key, A) && A ? *A : TArray<TSharedPtr<FJsonValue>>();
		}

		TSharedRef<FJsonValueArray> JVecValue(const FVector& V)
		{
			TArray<TSharedPtr<FJsonValue>> A;
			A.Add(MakeShared<FJsonValueNumber>(V.X));
			A.Add(MakeShared<FJsonValueNumber>(V.Y));
			A.Add(MakeShared<FJsonValueNumber>(V.Z));
			return MakeShared<FJsonValueArray>(A);
		}

		FString AssetNameOf(const FString& ObjectPath)
		{
			int32 Dot = INDEX_NONE, Slash = INDEX_NONE;
			ObjectPath.FindLastChar(TEXT('.'), Dot);
			ObjectPath.FindLastChar(TEXT('/'), Slash);
			return Dot > Slash ? ObjectPath.Mid(Dot + 1) : ObjectPath.Mid(Slash + 1);
		}

		FString ProbedKey(const FString& StagePath, const FString& Shot)
		{
			FString P = StagePath;
			FPaths::NormalizeFilename(P);
			return P.ToLower() + TEXT("|") + Shot;
		}

		TMap<FString, TSharedPtr<FJsonObject>>& ProbedMemory()
		{
			static TMap<FString, TSharedPtr<FJsonObject>> Memory;
			return Memory;
		}

		/** Every registered primitive under the anchor's generated root (the root included). */
		void AnchorPrimitives(USceneComponent* Root, TArray<UPrimitiveComponent*>& Out)
		{
			TArray<USceneComponent*> Parts;
			Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Parts);
			Parts.Add(Root);
			for (USceneComponent* Part : Parts)
			{
				UPrimitiveComponent* P = Cast<UPrimitiveComponent>(Part);
				if (P && P->IsRegistered())
				{
					Out.Add(P);
				}
			}
		}

		enum class EProbe : uint8 { Hit, NoSurface, Unreadable };

		EProbe ProbeSeatImpl(const AUsdStageActor& StageActor, const FString& AnchorPath, const FVector& SlotLocation, const FString& PlaceLabel, double& OutSeatZ,
			FString& OutWhy)
		{
			USceneComponent* Root = AnchorPath.IsEmpty() ? nullptr : StageActor.GetGeneratedComponent(AnchorPath);
			if (!Root)
			{
				OutWhy = FString::Printf(TEXT("the seat of %s cannot be probed: its anchor %s has nothing generated on the stage (is it loaded and visible?)"), *PlaceLabel, *AnchorPath);
				return EProbe::Unreadable;
			}
			const FString Source = StageActor.GetSourcePrimPath(Root);
			if (!Source.IsEmpty() && Source != AnchorPath)
			{
				OutWhy = FString::Printf(TEXT("the seat of %s cannot be probed: its anchor %s is folded into %s on the stage, so its own surface cannot be traced"), *PlaceLabel, *AnchorPath, *Source);
				return EProbe::Unreadable;
			}
			TArray<UPrimitiveComponent*> Parts;
			AnchorPrimitives(Root, Parts);
			int32 WithCollision = 0;
			TArray<double> HitZs;
			const double TopZ = SlotLocation.Z + GSeatProbeWindowCm;
			const double BottomZ = SlotLocation.Z - GSeatProbeWindowCm;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(TheatreSeatProbe), /*bTraceComplex*/ true);
			for (UPrimitiveComponent* P : Parts)
			{
				if (!P->IsQueryCollisionEnabled())
				{
					continue;
				}
				++WithCollision;
				FHitResult Hit;
				if (P->LineTraceComponent(Hit, FVector(SlotLocation.X, SlotLocation.Y, TopZ), FVector(SlotLocation.X, SlotLocation.Y, BottomZ), Params))
				{
					HitZs.Add(Hit.ImpactPoint.Z);
				}
			}
			if (WithCollision == 0)
			{
				OutWhy = FString::Printf(TEXT("the seat of %s cannot be probed: its anchor %s has no geometry with collision on the stage (%d part(s))"), *PlaceLabel, *AnchorPath, Parts.Num());
				return EProbe::Unreadable;
			}
			const TOptional<double> Seat = PickSeatSurface(HitZs, TopZ, BottomZ);
			if (!Seat.IsSet())
			{
				OutWhy = FString::Printf(TEXT("no seat surface under %s (%s): its anchor %s has no surface within %.0f cm above or below the seat point (%.1f, %.1f, %.1f) - move the place onto the seat, or fix the anchor"),
					*PlaceLabel, GCodeNoSurface, *AnchorPath, GSeatProbeWindowCm, SlotLocation.X, SlotLocation.Y, SlotLocation.Z);
				return EProbe::NoSurface;
			}
			OutSeatZ = *Seat;
			return EProbe::Hit;
		}

		/** The settle search (the spike's ComputePoseNumbers SETTLE block, on the asset-only pose recipe). */
		void FindSettle(const TheatreRouteMontage::FMontageFacts& M, double WindowEnd, double SearchEnd, double Dt, double& OutPos, bool& bOutFromClip)
		{
			static const FName Pelvis(TEXT("pelvis"));
			TArray<double> Tm, Yaw;
			TArray<FVector> Pel, Root;
			for (int32 K = 0; WindowEnd + K * Dt <= SearchEnd + 1e-9; ++K)
			{
				const double T = WindowEnd + K * Dt;
				const FTransform X = TheatreRouteMontage::ExtractRootMotion(M, 0.0f, static_cast<float>(T));
				FVector RootPos;
				TArray<FVector> Bones;
				if (!TheatreBeatClips::EvalBonesInStartFrame(M, static_cast<float>(T), { Pelvis }, RootPos, Bones))
				{
					break;
				}
				Tm.Add(T);
				Root.Add(X.GetTranslation());
				Yaw.Add(YawOf(X.GetRotation()));
				Pel.Add(Bones[0]);
			}
			int32 Found = INDEX_NONE;
			// A < Num - 1 (code review 2026-11-11): the LAST sample has nothing after it to hold against, so it would always "settle" and
			// "NEVER SETTLED - capped" could never be said. A settle needs at least one later sample within the tolerance.
			for (int32 A = 0; A < Tm.Num() - 1 && Found == INDEX_NONE; ++A)
			{
				bool bOk = true;
				for (int32 B = A + 1; B < Tm.Num() && bOk; ++B)
				{
					bOk = FVector::Dist(Pel[B], Pel[A]) <= GSettleCm && FVector::Dist(Root[B], Root[A]) <= GSettleCm
						&& FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw[B], Yaw[A])) <= GSettleDeg;
				}
				Found = bOk ? A : INDEX_NONE;
			}
			bOutFromClip = Found != INDEX_NONE;
			OutPos = bOutFromClip ? Tm[Found] : FMath::Max(WindowEnd, SearchEnd);
		}
	}

	FString NotLastOnGoalSentence()
	{
		return TEXT("sitting down mid-route needs stand-up, which is not built yet: a sit bakes only as the LAST beat of the last mark (the character walks to the seat, sits and stays seated to the end of the take)");
	}

	// ---- S1 --------------------------------------------------------------------------------------------------------------------------

	double QuantiseSeatZ(double Z)
	{
		return FMath::RoundToDouble(Z / GSeatProbeQuantumCm) * GSeatProbeQuantumCm;
	}

	TOptional<double> PickSeatSurface(const TArray<double>& HitZs, double TopZ, double BottomZ)
	{
		TOptional<double> Best;
		for (const double Z : HitZs)
		{
			if (FMath::IsFinite(Z) && Z <= TopZ + 1e-6 && Z >= BottomZ - 1e-6 && (!Best.IsSet() || Z > *Best))
			{
				Best = Z;
			}
		}
		if (Best.IsSet())
		{
			Best = QuantiseSeatZ(*Best);
		}
		return Best;
	}

	bool ProbeSeat(const AUsdStageActor& StageActor, const FString& AnchorPath, const FVector& SlotLocation, const FString& PlaceLabel, double& OutSeatZ,
		FString& OutWhy)
	{
		return ProbeSeatImpl(StageActor, AnchorPath, SlotLocation, PlaceLabel, OutSeatZ, OutWhy) == EProbe::Hit;
	}

	void CollectMissingProbes(const TArray<TSharedPtr<FJsonValue>>& MissingProbes, TMap<FString, TSet<int32>>& InOutWanted)
	{
		for (const TSharedPtr<FJsonValue>& V : MissingProbes)
		{
			const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
			int32 Slot = INDEX_NONE;
			const FString Pid = JStr(O, TEXT("place_id"));
			if (!Pid.IsEmpty() && JInt(O, TEXT("slot"), Slot) && Slot >= 0)
			{
				InOutWanted.FindOrAdd(Pid).Add(Slot);
			}
		}
	}

	TSharedRef<FJsonObject> ProbePlaces(const AUsdStageActor* StageActor, const TArray<TSharedPtr<FJsonValue>>& Places, const TMap<FString, TSet<int32>>& Wanted,
		TArray<FSeatProbe>& OutProbes)
	{
		const TSharedRef<FJsonObject> Probed = MakeShared<FJsonObject>();
		if (!StageActor)
		{
			return Probed;
		}
		for (const TSharedPtr<FJsonValue>& PV : Places)
		{
			const TSharedPtr<FJsonObject> P = PV.IsValid() ? PV->AsObject() : nullptr;
			const FString Pid = JStr(P, TEXT("place_id"));
			if (JStr(P, TEXT("kind")) != TEXT("sit") || JStr(P, TEXT("state")) != TEXT("OK") || Pid.IsEmpty())
			{
				continue; // not a seat, or ORPHANED (theatre_py reports that one itself)
			}
			const TSet<int32>* Slots = Wanted.Find(Pid);
			if (Wanted.Num() > 0 && !Slots)
			{
				continue;
			}
			TSharedPtr<FJsonObject> Row;
			for (const TSharedPtr<FJsonValue>& SV : JArr(P, TEXT("slots")))
			{
				const TSharedPtr<FJsonObject> S = SV.IsValid() ? SV->AsObject() : nullptr;
				FSeatProbe Probe;
				FVector Loc;
				if (!JInt(S, TEXT("slot"), Probe.Slot) || (Slots && !Slots->Contains(Probe.Slot)) || !JVec3(S, TEXT("location"), Loc))
				{
					continue;
				}
				Probe.PlaceId = Pid;
				Probe.PlaceName = JStr(P, TEXT("name"));
				Probe.AnchorPath = JStr(P, TEXT("anchor_path"));
				Probe.SlotLocation = Loc;
				const FString Label = FString::Printf(TEXT("place %s slot %d"), *Probe.PlaceName, Probe.Slot);
				const EProbe Result = ProbeSeatImpl(*StageActor, Probe.AnchorPath, Loc, Label, Probe.SeatZ, Probe.Why);
				Probe.bHit = Result == EProbe::Hit;
				if (Result != EProbe::Unreadable)
				{
					if (!Row.IsValid())
					{
						Row = MakeShared<FJsonObject>();
						Probed->SetObjectField(Pid, Row);
					}
					const FString Key = FString::FromInt(Probe.Slot);
					if (Probe.bHit)
					{
						Row->SetNumberField(Key, Probe.SeatZ);
					}
					else
					{
						Row->SetField(Key, MakeShared<FJsonValueNull>()); // probed, no surface: SIT_NO_SURFACE in theatre_py
					}
				}
				OutProbes.Add(MoveTemp(Probe));
			}
		}
		return Probed;
	}

	void RememberProbed(const FString& StagePath, const FString& Shot, const TSharedPtr<FJsonObject>& Probed)
	{
		check(IsInGameThread());
		if (Probed.IsValid() && Probed->Values.Num() > 0)
		{
			ProbedMemory().Add(ProbedKey(StagePath, Shot), Probed);
		}
		else
		{
			ProbedMemory().Remove(ProbedKey(StagePath, Shot));
		}
	}

	TSharedPtr<FJsonObject> RememberedProbed(const FString& StagePath, const FString& Shot)
	{
		check(IsInGameThread());
		const TSharedPtr<FJsonObject>* Found = ProbedMemory().Find(ProbedKey(StagePath, Shot));
		return Found ? *Found : TSharedPtr<FJsonObject>();
	}

	void AddProbedKwarg(FJsonObject& Kwargs, const FString& StagePath, const FString& Shot)
	{
		const TSharedPtr<FJsonObject> Probed = RememberedProbed(StagePath, Shot);
		if (Probed.IsValid() && Probed->Values.Num() > 0)
		{
			Kwargs.SetObjectField(TEXT("probed"), Probed);
		}
	}

	bool SameProbed(const TSharedPtr<FJsonObject>& A, const TSharedPtr<FJsonObject>& B)
	{
		const int32 NA = A.IsValid() ? A->Values.Num() : 0;
		const int32 NB = B.IsValid() ? B->Values.Num() : 0;
		if (NA != NB)
		{
			return false;
		}
		if (NA == 0)
		{
			return true;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Place : A->Values)
		{
			const TSharedPtr<FJsonObject>* RowB = nullptr;
			const TSharedPtr<FJsonObject> RowA = Place.Value.IsValid() ? Place.Value->AsObject() : nullptr;
			if (!RowA.IsValid() || !B->TryGetObjectField(Place.Key, RowB) || !RowB || (*RowB)->Values.Num() != RowA->Values.Num())
			{
				return false;
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : RowA->Values)
			{
				const TSharedPtr<FJsonValue> VB = (*RowB)->TryGetField(Slot.Key);
				if (!VB.IsValid() || !Slot.Value.IsValid())
				{
					return false;
				}
				const bool bNullA = Slot.Value->IsNull();
				if (bNullA != VB->IsNull())
				{
					return false;
				}
				double ZA = 0.0, ZB = 0.0;
				if (!bNullA && (!Slot.Value->TryGetNumber(ZA) || !VB->TryGetNumber(ZB) || FMath::Abs(ZA - ZB) > 0.5 * GSeatProbeQuantumCm))
				{
					return false;
				}
			}
		}
		return true;
	}

	// ---- S2: catalogue -----------------------------------------------------------------------------------------------------------------

	bool ParseSitCatalogue(const FString& Json, const FString& PathForMessages, FSitCatalogue& Out, FString& OutError)
	{
		Out = FSitCatalogue();
		auto Fail = [&OutError, &PathForMessages](const FString& Why)
		{
			OutError = FString::Printf(TEXT("bench catalogue (beats.sitOn) in %s: %s"), *PathForMessages, *Why);
			return false;
		};
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Root) || !Root.IsValid())
		{
			return Fail(TEXT("not a JSON object"));
		}
		const TSharedPtr<FJsonObject>* Beats = nullptr;
		const TSharedPtr<FJsonObject>* Sit = nullptr;
		if (!Root->TryGetObjectField(TEXT("beats"), Beats) || !Beats || !(*Beats)->TryGetObjectField(TEXT("sitOn"), Sit) || !Sit || !Sit->IsValid())
		{
			return true; // no bench catalogue: an empty one (the resolver refuses a sit then, naming the file)
		}
		auto IsPath = [](const FString& P) { return P.StartsWith(TEXT("/")) && P == P.TrimStartAndEnd(); };
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Sit)->Values)
		{
			if (Field.Key != TEXT("into") && Field.Key != TEXT("idle") && Field.Key != TEXT("out") && !Field.Key.StartsWith(TEXT("_")))
			{
				return Fail(FString::Printf(TEXT("unknown key '%s' (into, idle, out; '_' keys are notes)"), *Field.Key));
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Into = nullptr;
		if (!(*Sit)->TryGetArrayField(TEXT("into"), Into) || !Into || Into->Num() == 0)
		{
			return Fail(TEXT("'into' must be a non-empty list of {direction, foot, clip}"));
		}
		FString Canonical;
		for (const TSharedPtr<FJsonValue>& V : *Into)
		{
			const TSharedPtr<FJsonObject> E = V.IsValid() ? V->AsObject() : nullptr;
			if (!E.IsValid())
			{
				return Fail(TEXT("every 'into' entry must be an object {direction, foot, clip}"));
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : E->Values)
			{
				if (Field.Key != TEXT("direction") && Field.Key != TEXT("foot") && Field.Key != TEXT("clip") && !Field.Key.StartsWith(TEXT("_")))
				{
					return Fail(FString::Printf(TEXT("an 'into' entry has unknown key '%s' (direction, foot, clip)"), *Field.Key));
				}
			}
			FSitEntry Entry;
			Entry.Direction = JStr(E, TEXT("direction"));
			Entry.Foot = JStr(E, TEXT("foot"));
			Entry.IntoPath = JStr(E, TEXT("clip"));
			if (Entry.Direction.IsEmpty() || Entry.Direction != Entry.Direction.TrimStartAndEnd())
			{
				return Fail(TEXT("an 'into' entry has no direction"));
			}
			if (Entry.Foot != TEXT("L") && Entry.Foot != TEXT("R"))
			{
				return Fail(FString::Printf(TEXT("into %s: foot must be \"L\" or \"R\" (the lead foot is fixed per direction, doc 84 section 5), got '%s'"), *Entry.Direction, *Entry.Foot));
			}
			if (!IsPath(Entry.IntoPath))
			{
				return Fail(FString::Printf(TEXT("into %s: clip must be an object path starting with '/', got '%s'"), *Entry.Direction, *Entry.IntoPath));
			}
			for (const FSitEntry& Seen : Out.Into)
			{
				if (Seen.Direction.Equals(Entry.Direction, ESearchCase::IgnoreCase))
				{
					return Fail(FString::Printf(TEXT("direction %s is listed twice"), *Entry.Direction));
				}
			}
			Canonical += FString::Printf(TEXT("%s|%s|%s\n"), *Entry.Direction, *Entry.Foot, *Entry.IntoPath);
			Out.Into.Add(MoveTemp(Entry));
		}
		Out.IdlePath = JStr(*Sit, TEXT("idle"));
		if (!IsPath(Out.IdlePath))
		{
			return Fail(FString::Printf(TEXT("'idle' (the seated idle loop) must be an object path starting with '/', got '%s'"), *Out.IdlePath));
		}
		Out.OutPath = JStr(*Sit, TEXT("out"));
		if ((*Sit)->HasField(TEXT("out")) && !IsPath(Out.OutPath))
		{
			return Fail(FString::Printf(TEXT("'out' must be an object path starting with '/', got '%s'"), *Out.OutPath));
		}
		Canonical += FString::Printf(TEXT("idle:%s\nout:%s\n"), *Out.IdlePath, *Out.OutPath);
		Out.Md5 = FMD5::HashAnsiString(*Canonical);
		return true;
	}

	bool LoadSitCatalogue(FSitCatalogue& Out, FString& OutError)
	{
		const FString Path = TheatreBeatClips::ClipListPath();
		FString Json;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
		{
			OutError = FString::Printf(TEXT("the bench catalogue cannot be read (%s)"), Path.IsEmpty() ? TEXT("the Theatre plugin was not found") : *Path);
			return false;
		}
		return ParseSitCatalogue(Json, Path, Out, OutError);
	}

	// ---- S2: geometry ------------------------------------------------------------------------------------------------------------------

	FString FSitClipNumbers::Describe() const
	{
		return FString::Printf(TEXT("%s: from its turn %.4fs (warp '%s' bone '%s' [%.4f, %.4f], settle %.4fs %s), plays %.3fs at rate %.3f | root @turn (%.2f, %.2f) yaw %.2f, @warp end (%.2f, %.2f) yaw %.2f, pelvis seated (%.2f, %.2f, %.2f) | the clip's seat height %.1f cm"),
			*AssetNameOf(IntoPath), TurnPos, *WarpTarget.ToString(), *WarpBone.ToString(), WindowStart, WindowEnd, SettlePos,
			bSettleFromClip ? TEXT("from the clip") : TEXT("NEVER SETTLED - capped"), PlaySeconds, Rate,
			RootAtTurn.GetTranslation().X, RootAtTurn.GetTranslation().Y, YawOf(RootAtTurn.GetRotation()),
			RootAtEnd.GetTranslation().X, RootAtEnd.GetTranslation().Y, YawOf(RootAtEnd.GetRotation()),
			PelvisSeated.X, PelvisSeated.Y, PelvisSeated.Z, ClipSeatHeightCm);
	}

	FSitGeometry DeriveGeometry(const FSitClipNumbers& Clip, const FSeat& Seat, double MeshYawDeg)
	{
		// See the header: the clip's pos-0 root frame W is placed so that, at the warp-window end, the ACTOR faces the seat (mesh yaw = actor
		// yaw + MeshYawDeg) and the SEATED pelvis (at the settle pos) is over the seat point. Yaw-only placement: the clip's root keeps the floor (Z = FloorZ).
		FSitGeometry G;
		const double FrameYaw = FRotator::NormalizeAxis(Seat.YawDeg + MeshYawDeg - YawOf(Clip.RootAtEnd.GetRotation()));
		const FQuat Q = FRotator(0.0, FrameYaw, 0.0).Quaternion();
		const FVector Pelvis2D = Q.RotateVector(FVector(Clip.PelvisSeated.X, Clip.PelvisSeated.Y, 0.0));
		const FVector Origin(Seat.Location.X - Pelvis2D.X, Seat.Location.Y - Pelvis2D.Y, Seat.FloorZ);
		G.ClipFrame = FTransform(Q, Origin);
		const FVector Turn2D = Q.RotateVector(FVector(Clip.RootAtTurn.GetTranslation().X, Clip.RootAtTurn.GetTranslation().Y, 0.0));
		const FVector End2D = Q.RotateVector(FVector(Clip.RootAtEnd.GetTranslation().X, Clip.RootAtEnd.GetTranslation().Y, 0.0));
		G.ApproachFeet = FVector(Origin.X + Turn2D.X, Origin.Y + Turn2D.Y, Seat.FloorZ);
		G.ApproachYawDeg = FRotator::NormalizeAxis(FrameYaw + YawOf(Clip.RootAtTurn.GetRotation()) - MeshYawDeg);
		G.RootAtWindowEnd = FTransform(FRotator(0.0, FRotator::NormalizeAxis(Seat.YawDeg), 0.0), FVector(Origin.X + End2D.X, Origin.Y + End2D.Y, Seat.FloorZ));
		G.BearingDeg = BearingInSeatFrame(Seat.Location, Seat.YawDeg, G.ApproachFeet);
		return G;
	}

	double BearingInSeatFrame(const FVector& Seat, double SeatYawDeg, const FVector& From)
	{
		const FVector D(From.X - Seat.X, From.Y - Seat.Y, 0.0);
		if (D.SizeSquared() < 1e-8)
		{
			return 0.0;
		}
		const double Abs = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
		double B = FRotator::NormalizeAxis(Abs - SeatYawDeg); // (-180, 180]
		return B <= -180.0 ? B + 360.0 : B;
	}

	int32 ChooseEntry(const TArray<double>& ClipBearingsDeg, double FromBearingDeg)
	{
		int32 Best = INDEX_NONE;
		double BestDelta = TNumericLimits<double>::Max();
		for (int32 I = 0; I < ClipBearingsDeg.Num(); ++I)
		{
			const double Delta = FMath::Abs(FMath::FindDeltaAngleDegrees(FromBearingDeg, ClipBearingsDeg[I]));
			if (Delta < BestDelta - 1e-9) // strictly better: a tie keeps the earlier entry
			{
				BestDelta = Delta;
				Best = I;
			}
		}
		return Best;
	}

	int32 FindPinnedEntry(const FSitCatalogue& Catalogue, const FString& Variant)
	{
		const FString V = Variant.TrimStartAndEnd();
		if (V.IsEmpty())
		{
			return INDEX_NONE;
		}
		for (int32 I = 0; I < Catalogue.Into.Num(); ++I)
		{
			const FSitEntry& E = Catalogue.Into[I];
			if (E.Direction.Equals(V, ESearchCase::IgnoreCase) || AssetNameOf(E.IntoPath).Equals(V, ESearchCase::IgnoreCase) || E.IntoPath.Equals(V, ESearchCase::IgnoreCase))
			{
				return I;
			}
		}
		return -2;
	}

	FString CheckApproachOnNav(const FString& MarkName, const FVector& ApproachFeet, const FVector& SolvedGoal)
	{
		const double Off = FVector::Dist2D(ApproachFeet, SolvedGoal);
		if (Off <= GApproachOffNavCm)
		{
			return FString();
		}
		return FString::Printf(TEXT("mark %s: the point the bench clip must start from (%.1f, %.1f) is %.1f cm off the walkable floor the walk can reach (it ends at %.1f, %.1f) - the seat is too close to a wall / inside the bench, or the floor in front of it is not walkable (%s). Turn the place, or move it"),
			*MarkName, ApproachFeet.X, ApproachFeet.Y, Off, SolvedGoal.X, SolvedGoal.Y, GCodeApproachOffNav);
	}

	FString CheckSeatHeight(const FString& PlaceLabel, double ClipSeatHeightCm, double SeatTopZ, double FloorZ)
	{
		const double Bench = SeatTopZ - FloorZ;
		const double Delta = ClipSeatHeightCm - Bench;
		if (FMath::Abs(Delta) <= GSeatHeightMismatchWarnCm)
		{
			return FString();
		}
		return FString::Printf(TEXT("%s: the seat is %.1f cm high, the bench clip sits at %.1f cm - the character will sit %.1f cm %s the seat (%s)"),
			*PlaceLabel, Bench, ClipSeatHeightCm, FMath::Abs(Delta), Delta > 0.0 ? TEXT("above") : TEXT("into"), GCodeSeatHeightMismatch);
	}

	FString SitFingerprintValue(const FString& CatalogueMd5)
	{
		return FString::Printf(TEXT("%s|pw=%s|clips=%s"), GRouteSitCodeVersion, GPrecomputedWarpEditMarker, CatalogueMd5.IsEmpty() ? TEXT("none") : *CatalogueMd5);
	}

	FString CurrentSitFingerprintValue()
	{
		FSitCatalogue Catalogue;
		FString Error;
		return SitFingerprintValue(LoadSitCatalogue(Catalogue, Error) ? Catalogue.Md5 : FString(TEXT("unreadable")));
	}

	// ---- the take shape ----------------------------------------------------------------------------------------------------------------

	TArray<FIntPoint> FindSitBeats(const TArray<TSharedPtr<FJsonValue>>& Marks)
	{
		TArray<FIntPoint> Out;
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			const TArray<TSharedPtr<FJsonValue>> Beats = JArr(M, TEXT("beats"));
			for (int32 B = 0; B < Beats.Num(); ++B)
			{
				const TSharedPtr<FJsonObject> BO = Beats[B].IsValid() ? Beats[B]->AsObject() : nullptr;
				if (JStr(BO, TEXT("kind")) == TEXT("sitOn"))
				{
					Out.Add(FIntPoint(I, B));
				}
			}
		}
		return Out;
	}

	bool IsSitAtGoalEnd(const TArray<TSharedPtr<FJsonValue>>& Marks)
	{
		const TArray<FIntPoint> Sits = FindSitBeats(Marks);
		if (Sits.Num() != 1 || Marks.Num() < 2 || Sits[0].X != Marks.Num() - 1)
		{
			return false;
		}
		const TSharedPtr<FJsonObject> Goal = Marks.Last().IsValid() ? Marks.Last()->AsObject() : nullptr;
		return Sits[0].Y == JArr(Goal, TEXT("beats")).Num() - 1;
	}

	// ---- the asset ---------------------------------------------------------------------------------------------------------------------

	namespace
	{
		// NOT cached (code review 2026-11-11): the facts hold a TStrongObjectPtr<UAnimMontage>, and a function-static map of them is torn down
		// after the UObject system at exit (a shutdown hazard), and would keep a reimported clip's old numbers. Loading an already-loaded
		// montage is a lookup; ReadSitClipNumbers caches the costly part (the settle search), which holds no UObject.
		bool ReadFactsUncached(const FString& Path, TheatreRouteMontage::FMontageFacts& Out, FString& OutError)
		{
			check(IsInGameThread());
			TStrongObjectPtr<UAnimMontage> Montage;
			TheatreBeatClips::FClipFacts ClipFacts;
			if (!TheatreBeatClips::LoadPlayable(Path, Montage, ClipFacts, OutError))
			{
				return false;
			}
			if (ClipFacts.bDynamicMontage)
			{
				OutError = FString::Printf(TEXT("%s is a sequence, not a montage - the bench clips are montages carrying their own warp window"), *Path);
				return false;
			}
			Out = TheatreRouteMontage::FMontageFacts();
			TheatreRouteMontage::ReadMontageFacts(Montage.Get(), Out);
			return true;
		}
	}

	bool ReadIdleFacts(const FString& IdlePath, TheatreRouteMontage::FMontageFacts& Out, FString& OutError)
	{
		return ReadFactsUncached(IdlePath, Out, OutError);
	}

	bool ReadIntoFacts(const FString& IntoPath, TheatreRouteMontage::FMontageFacts& Out, FString& OutError)
	{
		return ReadFactsUncached(IntoPath, Out, OutError);
	}

	bool ReadSitClipNumbers(const FString& IntoPath, double IdleBlendIn, FSitClipNumbers& Out, FString& OutError)
	{
		check(IsInGameThread());
		static TMap<FString, FSitClipNumbers> Cache;
		const FString Key = FString::Printf(TEXT("%s|%.6f"), *IntoPath, IdleBlendIn);
		if (const FSitClipNumbers* Hit = Cache.Find(Key))
		{
			Out = *Hit;
			return true;
		}
		TheatreRouteMontage::FMontageFacts M;
		if (!ReadIntoFacts(IntoPath, M, OutError))
		{
			return false;
		}
		const TheatreRouteMontage::FWarpWindow* W = M.Windows.FindByPredicate([&M](const TheatreRouteMontage::FWarpWindow& X) { return X.Target == M.WarpTargetName; });
		if (M.WarpTargetName.IsNone() || !W)
		{
			OutError = FString::Printf(TEXT("%s carries no motion-warping window, so it cannot be landed on a seat"), *IntoPath);
			return false;
		}
		if (!(M.Rate > 0.0f))
		{
			OutError = FString::Printf(TEXT("%s plays at rate %.3f - a bench clip must play forwards"), *IntoPath, M.Rate);
			return false;
		}
		const double Dt = TheatreRouteJump::RouteStepSeconds();
		TheatreRouteMontage::FRootTrackFacts Track;
		TheatreRouteMontage::ComputeRootTrackFacts(M, Dt, TOptional<double>(), Track);

		FSitClipNumbers C;
		C.IntoPath = IntoPath;
		C.TurnPos = Track.TurnPos;
		C.WindowStart = W->Start;
		C.WindowEnd = Track.WindowEnd;
		C.Rate = M.Rate;
		C.WarpTarget = W->Target;
		C.WarpBone = W->Bone;
		C.RootAtTurn = TheatreRouteMontage::ExtractRootMotion(M, 0.0f, static_cast<float>(C.TurnPos));
		C.RootAtEnd = TheatreRouteMontage::ExtractRootMotion(M, 0.0f, static_cast<float>(C.WindowEnd));
		static const FName Pelvis(TEXT("pelvis"));
		static const FName ThighL(TEXT("thigh_l"));
		static const FName ThighR(TEXT("thigh_r"));
		FVector RootPos;
		TArray<FVector> Bones;
		const double SearchEnd = M.Length - M.AutoBlendOutLead - IdleBlendIn - Dt;
		FindSettle(M, C.WindowEnd, SearchEnd, Dt, C.SettlePos, C.bSettleFromClip);
		if (C.SettlePos <= C.TurnPos)
		{
			OutError = FString::Printf(TEXT("%s: the settle pos %.4f is not after the turn %.4f - the clip cannot be timed"), *IntoPath, C.SettlePos, C.TurnPos);
			return false;
		}
		// 2026-11-11 (first unattended sit bake, sh003): the pelvis is measured SEATED (at the settle pos), not at the warp-window end. The
		// warp only places the root at the window end; the clip then carries on with its own root motion (the F clip: 22 cm further back
		// while it sits down), so a plan from the warp-end pelvis seated the character ~30 cm behind the seat point. The frame W is still
		// fixed by the window end (the post-window motion is the clip's own, unwarped), so W(pelvis @ settle) is where it really sits.
		if (!TheatreBeatClips::EvalBonesInStartFrame(M, static_cast<float>(C.SettlePos), { Pelvis }, RootPos, Bones))
		{
			OutError = FString::Printf(TEXT("%s: its skeleton has no 'pelvis' bone, so where the character sits cannot be measured"), *IntoPath);
			return false;
		}
		C.PelvisSeated = Bones[0];
		if (!TheatreBeatClips::EvalBonesInStartFrame(M, static_cast<float>(C.SettlePos), { ThighL, ThighR }, RootPos, Bones))
		{
			OutError = FString::Printf(TEXT("%s: its skeleton has no thigh_l / thigh_r, so the clip's seat height cannot be measured"), *IntoPath);
			return false;
		}
		C.ClipSeatHeightCm = FMath::Min(Bones[0].Z, Bones[1].Z) - RootPos.Z;
		C.PlaySeconds = (C.SettlePos - C.TurnPos) / FMath::Abs(C.Rate);
		Cache.Add(Key, C);
		Out = C;
		return true;
	}

	// ---- THE resolver ------------------------------------------------------------------------------------------------------------------

	bool ResolveSitTake(const AUsdStageActor* StageActor, const TArray<TSharedPtr<FJsonValue>>& Marks, double MeshYawDeg, FSitPlan& Out, FString& OutRefusal)
	{
		Out = FSitPlan();
		if (!IsSitAtGoalEnd(Marks))
		{
			return true; // no sit, or not the v1 shape: BuildPlaySteps refuses the latter with NotLastOnGoalSentence()
		}
		const int32 GoalIndex = Marks.Num() - 1;
		const TSharedPtr<FJsonObject> Goal = Marks[GoalIndex]->AsObject();
		const TArray<TSharedPtr<FJsonValue>> Beats = JArr(Goal, TEXT("beats"));
		const TSharedPtr<FJsonObject> Beat = Beats.Last().IsValid() ? Beats.Last()->AsObject() : nullptr;
		Out.MarkIndex = GoalIndex;
		Out.BeatIndex = Beats.Num() - 1;
		Out.MarkName = JStr(Goal, TEXT("name"));
		Out.BeatName = JStr(Beat, TEXT("name"));
		const FString Where = FString::Printf(TEXT("mark %s beat %s (sitOn)"), *Out.MarkName, *Out.BeatName);
		auto Refuse = [&OutRefusal, &Where, &Out](const FString& Why)
		{
			OutRefusal = FString::Printf(TEXT("%s: %s"), *Where, *Why);
			Out.MarkIndex = INDEX_NONE;
			return false;
		};

		// ---- the seat, as theatre_py resolved it (get_route_take / the preview payload)
		const TSharedPtr<FJsonObject>* SeatObj = nullptr;
		if (!Beat.IsValid() || !Beat->TryGetObjectField(TEXT("seat"), SeatObj) || !SeatObj || !SeatObj->IsValid())
		{
			return Refuse(FString::Printf(TEXT("its seat (place %s slot %s) was not resolved by theatre_py (an older theatre_py without the beat 'seat' block?)"),
				*JStr(Beat, TEXT("place_ref")), Beat.IsValid() && Beat->HasField(TEXT("place_slot")) ? *FString::FromInt(static_cast<int32>(Beat->GetNumberField(TEXT("place_slot")))) : TEXT("?")));
		}
		const TSharedPtr<FJsonObject>& Seat = *SeatObj;
		Out.PlaceId = JStr(Seat, TEXT("place_id"));
		JInt(Seat, TEXT("slot"), Out.Slot);
		Out.AnchorPath = JStr(Seat, TEXT("anchor_path"));
		Out.PlaceLabel = FString::Printf(TEXT("place %s slot %d"), *JStr(Seat, TEXT("name")), Out.Slot);
		if (JStr(Seat, TEXT("kind")) != TEXT("sit"))
		{
			return Refuse(FString::Printf(TEXT("%s is a '%s' place, not a seat - a sitOn needs a sit place (%s)"), *Out.PlaceLabel, *JStr(Seat, TEXT("kind")), GCodePlaceNotSit));
		}
		if (JStr(Seat, TEXT("state")) != TEXT("OK"))
		{
			return Refuse(FString::Printf(TEXT("%s is %s (%s)"), *Out.PlaceLabel, *JStr(Seat, TEXT("state")), *JStr(Seat, TEXT("reason"))));
		}
		FVector SlotLocation, SlotFacing;
		if (!JVec3(Seat, TEXT("location"), SlotLocation) || !JVec3(Seat, TEXT("facing"), SlotFacing) || SlotFacing.Size2D() < 1e-6)
		{
			return Refuse(FString::Printf(TEXT("%s has no world location / horizontal facing"), *Out.PlaceLabel));
		}
		if (!StageActor)
		{
			return Refuse(TEXT("no stage is open, so the seat cannot be probed"));
		}

		// ---- S1: the probe (R67-1)
		double SeatZ = 0.0;
		FString ProbeWhy;
		if (ProbeSeatImpl(*StageActor, Out.AnchorPath, SlotLocation, Out.PlaceLabel, SeatZ, ProbeWhy) != EProbe::Hit)
		{
			return Refuse(ProbeWhy);
		}
		Out.Seat.Location = FVector(SlotLocation.X, SlotLocation.Y, SeatZ);
		Out.Seat.YawDeg = FMath::RadiansToDegrees(FMath::Atan2(SlotFacing.Y, SlotFacing.X));
		Out.Log.Add(FString::Printf(TEXT("SIT SEAT %s: anchor %s, slot point (%.2f, %.2f, %.2f) -> probed seat top Z %.2f (window +-%.0f cm), facing yaw %.2f"),
			*Out.PlaceLabel, *Out.AnchorPath, SlotLocation.X, SlotLocation.Y, SlotLocation.Z, SeatZ, GSeatProbeWindowCm, Out.Seat.YawDeg));

		// ---- where the character comes from: the previous mark (authored; the choice must not depend on a solve)
		const TSharedPtr<FJsonObject> Prev = Marks[GoalIndex - 1].IsValid() ? Marks[GoalIndex - 1]->AsObject() : nullptr;
		FVector PrevLocation;
		if (!JVec3(Prev, TEXT("location"), PrevLocation))
		{
			return Refuse(FString::Printf(TEXT("the mark before it (%s) has no location, so the side the character comes from is unknown"), *JStr(Prev, TEXT("name"))));
		}

		// ---- S2: the catalogue, every clip's approach bearing, the choice
		FString CatalogueError;
		if (!LoadSitCatalogue(Out.Catalogue, CatalogueError))
		{
			return Refuse(CatalogueError);
		}
		if (Out.Catalogue.IsEmpty())
		{
			return Refuse(FString::Printf(TEXT("%s lists no bench clips (beats.sitOn)"), *TheatreBeatClips::ClipListPath()));
		}
		TheatreRouteMontage::FMontageFacts Idle;
		FString ClipError;
		if (!ReadIdleFacts(Out.Catalogue.IdlePath, Idle, ClipError))
		{
			return Refuse(FString::Printf(TEXT("the seated idle loop: %s"), *ClipError));
		}
		Out.Seat.FloorZ = PrevLocation.Z; // provisional: XY and bearings do not depend on it
		TArray<FSitClipNumbers> Numbers;
		for (const FSitEntry& E : Out.Catalogue.Into)
		{
			FSitClipNumbers C;
			if (!ReadSitClipNumbers(E.IntoPath, Idle.BlendIn, C, ClipError))
			{
				return Refuse(FString::Printf(TEXT("bench clip %s: %s"), *E.Direction, *ClipError));
			}
			Out.EntryBearingsDeg.Add(DeriveGeometry(C, Out.Seat, MeshYawDeg).BearingDeg);
			Numbers.Add(MoveTemp(C));
		}
		Out.FromBearingDeg = BearingInSeatFrame(Out.Seat.Location, Out.Seat.YawDeg, PrevLocation);
		const int32 Pinned = FindPinnedEntry(Out.Catalogue, JStr(Beat, TEXT("variant")));
		if (Pinned == -2)
		{
			TArray<FString> Names;
			for (const FSitEntry& E : Out.Catalogue.Into)
			{
				Names.Add(E.Direction);
			}
			return Refuse(FString::Printf(TEXT("variant '%s' names no bench clip (the directions are %s, or a clip's asset name) - a pinned clip is never replaced by the default"),
				*JStr(Beat, TEXT("variant")), *FString::Join(Names, TEXT(", "))));
		}
		Out.Entry = Pinned != INDEX_NONE ? Pinned : ChooseEntry(Out.EntryBearingsDeg, Out.FromBearingDeg);
		{
			TArray<FString> Bins;
			for (int32 I = 0; I < Out.Catalogue.Into.Num(); ++I)
			{
				Bins.Add(FString::Printf(TEXT("%s %+.1f"), *Out.Catalogue.Into[I].Direction, Out.EntryBearingsDeg[I]));
			}
			Out.EntryHow = Pinned != INDEX_NONE
				? FString::Printf(TEXT("pinned by the beat's variant '%s'"), *JStr(Beat, TEXT("variant")))
				: FString::Printf(TEXT("the nearest approach bearing to the side %s comes from (%+.1f deg; clips: %s)"), *JStr(Prev, TEXT("name")), Out.FromBearingDeg, *FString::Join(Bins, TEXT(", ")));
		}
		Out.Clip = Numbers[Out.Entry];

		// ---- the floor under the approach point (the anchor ignored), then the geometry
		Out.Geometry = DeriveGeometry(Out.Clip, Out.Seat, MeshYawDeg);
		if (UWorld* World = StageActor->GetWorld())
		{
			FCollisionObjectQueryParams ObjectParams;
			ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
			ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
			FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(TheatreSitFloor), /*bTraceComplex*/ true);
			if (USceneComponent* AnchorRoot = StageActor->GetGeneratedComponent(Out.AnchorPath))
			{
				TArray<UPrimitiveComponent*> Parts;
				AnchorPrimitives(AnchorRoot, Parts);
				for (UPrimitiveComponent* P : Parts)
				{
					QueryParams.AddIgnoredComponent(P);
				}
			}
			const double Top = FMath::Max(PrevLocation.Z, SeatZ) + 50.0;
			const double Bottom = FMath::Min(PrevLocation.Z, SeatZ) - 300.0;
			FHitResult Hit;
			const FVector A = Out.Geometry.ApproachFeet;
			if (TheatreGround::TraceStageGround(World, Hit, FVector(A.X, A.Y, Top), FVector(A.X, A.Y, Bottom), ObjectParams, QueryParams))
			{
				Out.Seat.FloorZ = Hit.ImpactPoint.Z;
				Out.bFloorFromGround = true;
			}
		}
		if (!Out.bFloorFromGround)
		{
			Out.Warnings.AddUnique(FString::Printf(TEXT("%s: no stage ground under the point the bench clip starts from - the floor is taken at %s's height (%.1f)"),
				*Where, *JStr(Prev, TEXT("name")), PrevLocation.Z));
		}
		Out.Geometry = DeriveGeometry(Out.Clip, Out.Seat, MeshYawDeg);
		if (Out.Seat.Location.Z <= Out.Seat.FloorZ)
		{
			return Refuse(FString::Printf(TEXT("the probed seat top of %s (Z %.1f) is not above the floor in front of it (Z %.1f) - that is not a seat"), *Out.PlaceLabel, Out.Seat.Location.Z, Out.Seat.FloorZ));
		}
		const FString Height = CheckSeatHeight(Out.PlaceLabel, Out.Clip.ClipSeatHeightCm, Out.Seat.Location.Z, Out.Seat.FloorZ);
		if (!Height.IsEmpty())
		{
			Out.Warnings.AddUnique(FString::Printf(TEXT("%s: %s"), *Where, *Height));
		}

		// ---- the mark: its location IS the approach point (doc 84 L1)
		FVector Authored;
		if (JVec3(Goal, TEXT("location"), Authored))
		{
			Out.AuthoredMarkLocation = Authored;
			Out.Warnings.AddUnique(FString::Printf(TEXT("mark %s: its own position is not used - a sit walks to the point the bench clip starts from (derived from the seat and the clip), %.1f cm from it"),
				*Out.MarkName, FVector::Dist2D(Authored, Out.Geometry.ApproachFeet)));
		}
		Goal->SetField(TEXT("location"), JVecValue(Out.Geometry.ApproachFeet));

		const FSitEntry& Chosen = Out.Chosen();
		Out.Log.Add(FString::Printf(TEXT("SIT CLIP %s: %s (%s foot) - %s"), *Where, *Chosen.Direction, *Chosen.Foot, *Out.EntryHow));
		Out.Log.Add(FString::Printf(TEXT("SIT CLIP NUMBERS %s"), *Out.Clip.Describe()));
		Out.Log.Add(FString::Printf(TEXT("SIT APPROACH %s: stop at (%.2f, %.2f, %.2f) facing yaw %.2f, %.1f cm from the seat point; floor Z %.2f (%s); seat %.1f cm above it; root target at the warp end (%.2f, %.2f) yaw %.2f"),
			*Where, Out.Geometry.ApproachFeet.X, Out.Geometry.ApproachFeet.Y, Out.Geometry.ApproachFeet.Z, Out.Geometry.ApproachYawDeg,
			FVector::Dist2D(Out.Geometry.ApproachFeet, Out.Seat.Location), Out.Seat.FloorZ, Out.bFloorFromGround ? TEXT("stage ground") : TEXT("the previous mark's height"),
			Out.Seat.Location.Z - Out.Seat.FloorZ, Out.Geometry.RootAtWindowEnd.GetLocation().X, Out.Geometry.RootAtWindowEnd.GetLocation().Y,
			YawOf(Out.Geometry.RootAtWindowEnd.GetRotation())));
		return true;
	}

	TSharedRef<FJsonObject> PlanProbedJson(const FSitPlan& Plan)
	{
		const TSharedRef<FJsonObject> Probed = MakeShared<FJsonObject>();
		if (Plan.IsSet())
		{
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(FString::FromInt(Plan.Slot), Plan.Seat.Location.Z);
			Probed->SetObjectField(Plan.PlaceId, Row);
		}
		return Probed;
	}

	TSharedRef<FJsonObject> MergeProbed(const TSharedPtr<FJsonObject>& Base, const TSharedRef<FJsonObject>& Add)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		auto CopyIn = [&Out](const FJsonObject& From)
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Place : From.Values)
			{
				const TSharedPtr<FJsonObject> Row = Place.Value.IsValid() ? Place.Value->AsObject() : nullptr;
				if (!Row.IsValid())
				{
					continue;
				}
				const TSharedPtr<FJsonObject>* Existing = nullptr;
				TSharedPtr<FJsonObject> Target;
				if (Out->TryGetObjectField(Place.Key, Existing) && Existing)
				{
					Target = *Existing;
				}
				else
				{
					Target = MakeShared<FJsonObject>();
					Out->SetObjectField(Place.Key, Target);
				}
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : Row->Values)
				{
					Target->SetField(Slot.Key, Slot.Value);
				}
			}
		};
		if (Base.IsValid())
		{
			CopyIn(*Base);
		}
		CopyIn(*Add);
		return Out;
	}

	void ApplyToTimingMarks(const FSitPlan& Plan, TArray<TheatreRouteTiming::FMarkInput>& Marks)
	{
		if (!Plan.IsSet() || !Marks.IsValidIndex(Plan.MarkIndex) || !Marks[Plan.MarkIndex].Beats.IsValidIndex(Plan.BeatIndex))
		{
			return;
		}
		TheatreRouteTiming::FBeatInput& B = Marks[Plan.MarkIndex].Beats[Plan.BeatIndex];
		B.SitClipPath = Plan.Clip.IntoPath;
		B.SitClipSeconds = Plan.Clip.PlaySeconds;
		B.SitClipStartPos = Plan.Clip.TurnPos;
		B.SitStartYawDeg = Plan.Geometry.ApproachYawDeg;
		B.SitSeatYawDeg = Plan.Seat.YawDeg;
	}
}
