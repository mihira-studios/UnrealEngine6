// Copyright 2026 Mihira Visual Labs

// See TheatreRouteMontage.h. Every function below was moved out of a spike harness with its arithmetic unchanged; the comment on
// each names the spike function it replaces. Do not "tidy" an expression here without re-running the spike regressions that pin it
// (the X1 report lists them): the spike CSVs are compared byte for byte.

#include "Blocking/TheatreRouteMontage.h"

#include "AnimNotifyState_MotionWarping.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequenceBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/MemStack.h"
#include "MotionWarpingComponent.h"
#include "RootMotionModifier.h"
#include "TheatreGround.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

// ---------------------------------------------------------------------------------------------------------------------
// The adapter (verbatim from UTheatreMontageSpikeWarpAdapter)
// ---------------------------------------------------------------------------------------------------------------------

void UTheatreRouteMontageWarpAdapter::SetProxy(ATheatreCharacterProxy* InProxy)
{
	Proxy = InProxy;
}

AActor* UTheatreRouteMontageWarpAdapter::GetActor() const
{
	return Proxy.Get();
}

USkeletalMeshComponent* UTheatreRouteMontageWarpAdapter::GetMesh() const
{
	const ATheatreCharacterProxy* P = Proxy.Get();
	return P ? P->GetSkeletalMesh() : nullptr;
}

FVector UTheatreRouteMontageWarpAdapter::GetVisualRootLocation() const
{
	if (const USkeletalMeshComponent* Mesh = GetMesh())
	{
		return Mesh->GetComponentLocation();
	}
	const AActor* A = GetActor();
	return A ? A->GetActorLocation() : FVector::ZeroVector;
}

FVector UTheatreRouteMontageWarpAdapter::GetBaseVisualTranslationOffset() const
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh ? Mesh->GetRelativeLocation() : FVector::ZeroVector;
}

FQuat UTheatreRouteMontageWarpAdapter::GetBaseVisualRotationOffset() const
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh ? Mesh->GetRelativeRotation().Quaternion() : FQuat::Identity;
}

FTransform UTheatreRouteMontageWarpAdapter::Warp(const FTransform& LocalRootMotion, float DeltaSeconds, const FMotionWarpingUpdateContext& Context) const
{
	return WarpLocalRootMotionDelegate.IsBound()
		? WarpLocalRootMotionDelegate.Execute(LocalRootMotion, DeltaSeconds, &Context)
		: LocalRootMotion;
}

namespace TheatreRouteMontage
{
	namespace
	{
		/** Spike FindInstance: the newest instance of M on Anim (incl. one blending out), or null. */
		FAnimMontageInstance* FindMontageInstance(UAnimInstance* Anim, const UAnimMontage* M)
		{
			if (!Anim || !M)
			{
				return nullptr;
			}
			for (int32 I = Anim->MontageInstances.Num() - 1; I >= 0; --I)
			{
				FAnimMontageInstance* Inst = Anim->MontageInstances[I];
				if (Inst && Inst->Montage.Get() == M)
				{
					return Inst;
				}
			}
			return nullptr;
		}

		double YawOf(const FQuat& Q) { return Q.Rotator().Yaw; }
		double AbsYawDelta(double A, double B) { return FMath::Abs(FMath::FindDeltaAngleDegrees(A, B)); }
	}

	FName FrontLedgeName() { static const FName N(TEXT("FrontLedge")); return N; }
	FName BackLedgeName() { static const FName N(TEXT("BackLedge")); return N; }
	FName BackFloorName() { static const FName N(TEXT("BackFloor")); return N; }
	FName DistanceFromLedgeCurveName() { static const FName N(TEXT("Distance_From_Ledge")); return N; }

	// -----------------------------------------------------------------------------------------------------------------
	// Clip reading
	// -----------------------------------------------------------------------------------------------------------------

	bool ReadWarpWindow(const FAnimNotifyEvent& Ev, const FAnimSegment* Seg, float MontagePlayLength, FWarpWindow& Out)
	{
		// Spike LoadMontage's AddNotify, the window half.
		const UAnimNotifyState_MotionWarping* MW = Cast<UAnimNotifyState_MotionWarping>(Ev.NotifyStateClass);
		if (!MW)
		{
			return false;
		}
		const URootMotionModifier* Mod = MW->RootMotionModifier;
		const URootMotionModifier_Warp* Warp = Cast<URootMotionModifier_Warp>(Mod);
		if (!Warp)
		{
			return false;
		}
		FWarpWindow W;
		// The window exactly as UMotionWarpingComponent::UpdateWithContext computes it (float, clamped).
		if (Seg && Seg->GetAnimReference())
		{
			const float RefLen = Seg->GetAnimReference()->GetPlayLength();
			W.Start = (FMath::Clamp(Ev.GetTriggerTime(), 0.f, RefLen) - Seg->AnimStartTime) + Seg->StartPos;
			W.End = (FMath::Clamp(Ev.GetEndTriggerTime(), 0.f, RefLen) - Seg->AnimStartTime) + Seg->StartPos;
		}
		else
		{
			W.Start = FMath::Clamp(Ev.GetTriggerTime(), 0.f, MontagePlayLength);
			W.End = FMath::Clamp(Ev.GetEndTriggerTime(), 0.f, MontagePlayLength);
		}
		W.ModClass = GetNameSafe(Mod ? Mod->GetClass() : nullptr);
		W.Target = Warp->WarpTargetName;
		W.Provider = static_cast<int32>(Warp->WarpPointAnimProvider);
		W.Bone = Warp->WarpPointAnimBoneName;
		W.StaticPoint = Warp->WarpPointAnimTransform;
		W.bWarpTranslation = Warp->bWarpTranslation;
		W.bIgnoreZ = Warp->bIgnoreZAxis;
		W.bWarpRotation = Warp->bWarpRotation;
		W.RotationType = static_cast<int32>(Warp->RotationType);
		W.bSubtractRemaining = Warp->bSubtractRemainingRootMotion;
		Out = W;
		return true;
	}

	void ReadMontageFacts(UAnimMontage* M, FMontageFacts& Out)
	{
		// Spike LoadMontage, minus the census (logs + FAssetNotify list), which stays in the spike.
		Out = FMontageFacts();
		if (!M)
		{
			return;
		}
		Out.Montage = TStrongObjectPtr<UAnimMontage>(M);
		Out.Name = M->GetName();
		Out.Length = M->GetPlayLength();
		Out.Rate = M->RateScale;
		Out.BlendIn = M->BlendIn.GetBlendTime();
		// FAnimMontageInstance::Advance's auto blend-out trigger: BlendOutTriggerTime if >= 0, else the blend-out time.
		Out.AutoBlendOutLead = M->bEnableAutoBlendOut ? (M->BlendOutTriggerTime >= 0.0f ? M->BlendOutTriggerTime : M->BlendOut.GetBlendTime()) : 0.0f;
		Out.bHasRootMotion = M->HasRootMotion();
		Out.OfflineFull = UMotionWarpingUtilities::ExtractRootMotionFromAnimation(M, 0.0f, Out.Length);

		auto AddNotify = [&Out, M](const FAnimNotifyEvent& Ev, const FString& Source, float MontageTime, const FAnimSegment* Seg)
		{
			FWarpWindow W;
			if (!ReadWarpWindow(Ev, Seg, M->GetPlayLength(), W))
			{
				return;
			}
			Out.Windows.Add(W);
			if (Out.WindowStart < 0.0f)
			{
				Out.WindowStart = MontageTime;
				Out.WindowEnd = MontageTime + (Ev.GetEndTriggerTime() - Ev.GetTriggerTime());
				Out.WarpTargetName = W.Target;
				Out.bWindowOnlyInSegments = (Source != Out.Name);
				Out.FirstModClass = W.ModClass;
				Out.FirstWindowEndExact = W.End;
			}
		};

		for (const FAnimNotifyEvent& Ev : M->Notifies)
		{
			AddNotify(Ev, Out.Name, Ev.GetTriggerTime(), nullptr);
		}
		for (const FSlotAnimationTrack& Slot : M->SlotAnimTracks)
		{
			for (const FAnimSegment& Seg : Slot.AnimTrack.AnimSegments)
			{
				const UAnimSequenceBase* Ref = Seg.GetAnimReference();
				if (Ref && Slot.SlotName == M->SlotAnimTracks[0].SlotName)
				{
					for (const FAnimNotifyEvent& Ev : Ref->Notifies)
					{
						// Same conversion UMotionWarpingComponent::UpdateWithContext uses (MotionWarpingComponent.cpp:487-489).
						AddNotify(Ev, Ref->GetName(), (Ev.GetTriggerTime() - Seg.AnimStartTime) + Seg.StartPos, &Seg);
					}
				}
			}
		}
		Out.Windows.Sort([](const FWarpWindow& A, const FWarpWindow& B) { return A.Start < B.Start; });
	}

	FTransform ExtractRootMotion(const FMontageFacts& M, float A, float B)
	{
		// Spike OfflineRm.
		const float L = M.Length;
		return UMotionWarpingUtilities::ExtractRootMotionFromAnimation(M.Montage.Get(), FMath::Clamp(A, 0.0f, L), FMath::Clamp(B, 0.0f, L));
	}

	bool CurveValueAt(const UAnimSequenceBase* Anim, FName Curve, float T, float& OutValue)
	{
		// Spike CurveValueAt (UAnimationWarpingLibrary::GetCurveValueFromAnimation mirrored, AnimationWarpingLibrary.cpp:23-58).
		OutValue = 0.0f;
		if (!Anim)
		{
			return false;
		}
		if (const UAnimMontage* Montage = Cast<UAnimMontage>(Anim))
		{
			if (Montage->SlotAnimTracks.Num() > 0)
			{
				if (const FAnimSegment* Seg = Montage->SlotAnimTracks[0].AnimTrack.GetSegmentAtTime(T))
				{
					const UAnimSequenceBase* Ref = Seg->GetAnimReference();
					if (Ref && Ref->HasCurveData(Curve))
					{
						const float AnimT = FMath::Clamp(Seg->ConvertTrackPosToAnimPos(T), Seg->AnimStartTime, Seg->AnimEndTime);
						OutValue = Ref->EvaluateCurveData(Curve, FAnimExtractContext(static_cast<double>(AnimT)));
						return true;
					}
				}
			}
		}
		if (Anim->HasCurveData(Curve))
		{
			OutValue = Anim->EvaluateCurveData(Curve, FAnimExtractContext(static_cast<double>(T)));
			return true;
		}
		return false;
	}

	void ComputeRootTrackFacts(const FMontageFacts& M, double Dt, const TOptional<double>& TurnPosOverride, FRootTrackFacts& C)
	{
		// Spike ComputeRootNumbers, minus its four log lines (the spike logs from C).
		C.WindowEnd = M.WindowEnd >= 0.0f ? M.WindowEnd : M.Length;
		TArray<double> Tm;
		TArray<FVector> P;
		TArray<double> Yaw;
		auto Sample = [&](double T)
		{
			const FTransform X = ExtractRootMotion(M, 0.0f, static_cast<float>(T));
			Tm.Add(T);
			P.Add(X.GetTranslation());
			Yaw.Add(YawOf(X.GetRotation()));
		};
		for (int32 K = 0; K * Dt < C.WindowEnd - 1e-6; ++K)
		{
			Sample(K * Dt);
		}
		Sample(C.WindowEnd);
		const int32 Last = P.Num() - 1;

		C.DispToWarpEnd = P[Last];
		C.DispToWarpEndCm = FVector(P[Last].X, P[Last].Y, 0.0).Size();
		C.YawToWarpEnd = Yaw[Last];

		TArray<double> Speed;
		Speed.SetNumZeroed(P.Num());
		C.ArcToWarpEndCm = 0.0;
		for (int32 K = 1; K <= Last; ++K)
		{
			const double D = FVector::Dist2D(P[K], P[K - 1]);
			C.ArcToWarpEndCm += D;
			Speed[K] = D / FMath::Max(Tm[K] - Tm[K - 1], 1e-9);
		}

		// Straight walk-in: the prefix over which the root facing stays within GStraightYawDeg of pos 0.
		int32 KS = Last;
		for (int32 K = 1; K <= Last; ++K)
		{
			if (AbsYawDelta(Yaw[K], Yaw[0]) > GStraightYawDeg)
			{
				KS = FMath::Max(1, K - 1);
				break;
			}
		}
		C.StraightEnd = Tm[KS];
		const FVector Chord(P[KS].X - P[0].X, P[KS].Y - P[0].Y, 0.0);
		C.StraightCm = Chord.Size();
		C.ApproachDirLocal = C.StraightCm > 1.0 ? Chord / C.StraightCm : FVector(C.DispToWarpEnd.X, C.DispToWarpEnd.Y, 0.0).GetSafeNormal();

		// Walk-in speed: MEDIAN root speed over the straight walk-in.
		TArray<double> Straight;
		for (int32 K = 1; K <= KS; ++K)
		{
			Straight.Add(Speed[K]);
		}
		Straight.Sort();
		C.WalkSpeedCmS = Straight.Num() ? Straight[Straight.Num() / 2] : 0.0;
		C.StraightSamples = Straight.Num();
		C.TurnThresholdCmS = GTurnSpeedFraction * C.WalkSpeedCmS;

		// Turn start: first sample after the clip is at walking speed whose interval runs below the threshold.
		int32 KC = INDEX_NONE, KT = INDEX_NONE;
		for (int32 K = 1; K <= Last && KC == INDEX_NONE; ++K)
		{
			KC = Speed[K] >= C.TurnThresholdCmS ? K : INDEX_NONE;
		}
		for (int32 K = KC == INDEX_NONE ? Last + 1 : KC + 1; K <= Last; ++K)
		{
			if (Speed[K] < C.TurnThresholdCmS)
			{
				KT = K;
				break;
			}
		}
		if (TurnPosOverride.IsSet())
		{
			C.TurnPos = FMath::Clamp(TurnPosOverride.GetValue(), 0.0, C.WindowEnd);
			C.bTurnFromClip = false;
		}
		else if (KT != INDEX_NONE)
		{
			C.TurnPos = Tm[KT - 1];
			C.bTurnFromClip = true;
		}
		else
		{
			C.TurnPos = C.StraightEnd;
			C.bTurnFromClip = false;
		}
		const FTransform Rem = ExtractRootMotion(M, static_cast<float>(C.TurnPos), static_cast<float>(C.WindowEnd));
		C.DispTurnToWarpEnd = Rem.GetTranslation();
		C.DispTurnToWarpEndCm = FVector(C.DispTurnToWarpEnd.X, C.DispTurnToWarpEnd.Y, 0.0).Size();
		C.YawTurnToWarpEnd = YawOf(Rem.GetRotation());

		C.SpeedProfile.Reset();
		const int32 Every = FMath::Max(1, FMath::RoundToInt(0.1 / Dt));
		for (int32 K = Every; K <= Last; K += Every)
		{
			C.SpeedProfile += FString::Printf(TEXT(" %.1f:%.0f/%.0f"), Tm[K], Speed[K], FMath::FindDeltaAngleDegrees(Yaw[0], Yaw[K]));
		}
	}

	namespace
	{
		enum class EStopperCondition : uint8 { Unconditional, WithMovementInput, IfFalling, Unknown };

		/** GASP's stopper notify's BlendOutCondition (a Blueprint byte/enum variable on the notify INSTANCE - the montage stores the
		 *  per-window value; the class default applies when the montage does not override it), matched on the enum's DISPLAY name
		 *  (E_TraversalBlendOutCondition: "Force Blend Out" / "With Movement Input" / "If Falling"), case / space / underscore blind.
		 *  No such property on the class = Unconditional. OutName = the display name read (for the logs). */
		EStopperCondition ReadStopperCondition(const UObject& Notify, FString& OutName)
		{
			auto Norm = [](FString S) { S.ReplaceInline(TEXT(" "), TEXT("")); S.ReplaceInline(TEXT("_"), TEXT("")); return S.ToLower(); };
			const FProperty* Prop = nullptr;
			for (TFieldIterator<FProperty> It(Notify.GetClass()); It; ++It)
			{
				if (Norm(It->GetName()) == TEXT("blendoutcondition"))
				{
					Prop = *It;
					break;
				}
			}
			if (!Prop)
			{
				OutName = TEXT("<no BlendOutCondition: unconditional>");
				return EStopperCondition::Unconditional;
			}
			const void* V = Prop->ContainerPtrToValuePtr<void>(&Notify);
			const UEnum* Enum = nullptr;
			int64 Value = 0;
			if (const FByteProperty* B = CastField<FByteProperty>(Prop))
			{
				Enum = B->Enum;
				Value = B->GetPropertyValue(V);
			}
			else if (const FEnumProperty* E = CastField<FEnumProperty>(Prop))
			{
				Enum = E->GetEnum();
				Value = E->GetUnderlyingProperty()->GetSignedIntPropertyValue(V);
			}
			if (!Enum)
			{
				OutName = FString::Printf(TEXT("<BlendOutCondition is a %s, not an enum>"), *Prop->GetClass()->GetName());
				return EStopperCondition::Unknown;
			}
			OutName = Enum->GetDisplayNameTextByValue(Value).ToString();
			const FString Key = Norm(OutName);
			if (Key == TEXT("forceblendout"))     { return EStopperCondition::Unconditional; }
			if (Key == TEXT("withmovementinput")) { return EStopperCondition::WithMovementInput; }
			if (Key == TEXT("iffalling"))         { return EStopperCondition::IfFalling; }
			return EStopperCondition::Unknown;
		}
	}

	FTraversalStop ModelTraversalStop(const FMontageFacts& M, const FVector& ApproachDirLocal, double HandOffCm, bool bMovementInput)
	{
		// Spike SpawnRun's CLIMB TOP block (EARLY STOP, 2026-10-12): GASP's stopper stops the clip at its window START (the descent
		// guard lets it through once the root is grounded on the top); else the montage's own auto blend-out.
		// 2026-10-14: only a window whose BlendOutCondition FIRES in the bake stops the clip (see FTraversalStop) - the standing mantle's
		// "With Movement Input" window was taken as a stop and the preview handed back 0.34 s (7.75 frames) before the bake did.
		FTraversalStop S;
		S.StopPos = M.Length - M.AutoBlendOutLead;
		if (const UAnimMontage* Montage = M.Montage.Get())
		{
			for (const FAnimNotifyEvent& Ev : Montage->Notifies)
			{
				if (!Ev.NotifyStateClass || Ev.NotifyStateClass->GetClass()->GetName() != GDescentStopperClass)
				{
					continue;
				}
				const float Pos = Ev.GetTriggerTime();
				S.AnyStopperPos = S.AnyStopperPos < 0.0f ? Pos : FMath::Min(S.AnyStopperPos, Pos);
				bool bFires = false;
				FString Condition, Why;
				switch (ReadStopperCondition(*Ev.NotifyStateClass, Condition))
				{
				case EStopperCondition::Unconditional:
					bFires = true;
					break;
				case EStopperCondition::WithMovementInput:
					if (bMovementInput)
					{
						bFires = true; // the baker holds the intent from the hand-off (lead ruling 2026-10-14)
						break;
					}
					if (Pos < M.BlendIn)
					{
						S.Refusal = FString::Printf(TEXT("%s's stopper window at %.4f s is \"%s\" and opens inside the %.3f s blend-in, while the driver's input may still be fresh - whether it stops the clip is not modelled"),
							*M.Name, Pos, *Condition, M.BlendIn);
					}
					Why = TEXT("the driver is stopped once the clip blends in: no movement input");
					break;
				case EStopperCondition::IfFalling:
					// No listed clip carries one (census 2026-10-14) and the Blueprint's MovementMode test against our Traversing seam
					// was never measured: refused, not guessed.
					S.Refusal = FString::Printf(TEXT("%s's stopper window at %.4f s is \"%s\" - how GASP's MovementMode test reads the Traversing seam was never measured, so whether it stops the clip is not modelled"),
						*M.Name, Pos, *Condition);
					Why = TEXT("not modelled");
					break;
				default:
					S.Refusal = FString::Printf(TEXT("%s's stopper window at %.4f s has the unknown condition \"%s\" - whether it stops the clip is not modelled"),
						*M.Name, Pos, *Condition);
					Why = TEXT("unknown");
					break;
				}
				S.Stoppers += FString::Printf(TEXT("%s%.4f %s (%s)"), S.Stoppers.IsEmpty() ? TEXT("") : TEXT(", "), Pos, *Condition,
					bFires ? TEXT("fires") : *FString::Printf(TEXT("does not fire: %s"), *Why));
				if (bFires && Pos < S.StopPos)
				{
					S.StopPos = Pos;
					S.bByStopper = true;
				}
			}
		}
		S.FullAfterCm = FMath::Max(0.0, M.OfflineFull.GetTranslation() | ApproachDirLocal) - HandOffCm;
		S.StopAfterCm = FMath::Max(0.0, ExtractRootMotion(M, 0.0f, S.StopPos).GetTranslation() | ApproachDirLocal) - HandOffCm;
		return S;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Warp targets
	// -----------------------------------------------------------------------------------------------------------------

	void ReadBackFloorRule(const FMontageFacts& M, const FVector& ApproachDirLocal, FBackFloorInfo& Out)
	{
		// Lifted verbatim from BuildWarpTargets (2026-10-14) so the planner (TheatreBeatClips::ReadTraversalFacts, the landing of a clip
		// with a BackLedge / BackFloor window) and the bake read the SAME BackFloor distance. Nothing here depends on the ledges.
		const UAnimMontage* Montage = M.Montage.Get();
		const FName BackLedge = BackLedgeName();
		const FName BackFloor = BackFloorName();
		const FWarpWindow* BLWin = M.Windows.FindByPredicate([&BackLedge](const FWarpWindow& W) { return W.Target == BackLedge; });
		const FWarpWindow* BFWin = M.Windows.FindByPredicate([&BackFloor](const FWarpWindow& W) { return W.Target == BackFloor; });

		Out = FBackFloorInfo();
		Out.bHasBackLedgeWindow = BLWin != nullptr;
		Out.BackLedgeEnd = BLWin ? BLWin->End : -1.0f;
		// BackFloor (only computed when the montage has a BackFloor window).
		if (BFWin)
		{
			Out.bHasWindow = true;
			Out.BackFloorEnd = BFWin->End;
			float DBL = 0.0f, DBF = 0.0f;
			const bool bBL = BLWin && CurveValueAt(Montage, DistanceFromLedgeCurveName(), BLWin->End, DBL);
			const bool bBF = CurveValueAt(Montage, DistanceFromLedgeCurveName(), BFWin->End, DBF);
			Out.DistAtBackLedge = DBL;
			Out.DistAtBackFloor = DBF;
			if (bBF && (bBL || !BLWin))
			{
				Out.bGasp = true;
				Out.BeyondCm = FMath::Abs(static_cast<double>(DBL) - static_cast<double>(DBF));
			}
			else
			{
				// FALLBACK (not GASP): the clip's own root travel from the back-ledge window end (or the front-ledge one) to the
				// BackFloor window end, along the clip's walk-in direction.
				const float From = BLWin ? BLWin->End : (M.WindowEnd >= 0.0f ? M.WindowEnd : 0.0f);
				Out.bGasp = false;
				Out.FallbackFrom = From;
				Out.BeyondCm = FMath::Max(0.0, ExtractRootMotion(M, From, BFWin->End).GetTranslation() | ApproachDirLocal);
			}
		}
	}

	bool BuildWarpTargets(const FMontageFacts& M, const FTraversalLedges& L, const FVector& ApproachDirLocal, TArray<FWarpTarget>& OutTargets,
		FBackFloorInfo& OutBackFloor, TArray<int32>& OutSkippedWindows, FString& OutError)
	{
		// Spike ComputeVaultGeometry from its ledge points on: GASP's convention (see the spike's comment for the name-table evidence).
		// FrontLedgeNormal faces the actor = -CrossDirection; every rotation = MakeRotFromX(NegateVector(FrontLedgeNormal)).
		const FVector BackNormal = L.CrossDirection;  // faces away
		const FQuat Rot = FRotationMatrix::MakeFromX(L.CrossDirection).ToQuat();
		const FName FrontLedge = FrontLedgeName();
		const FName BackLedge = BackLedgeName();
		const FName BackFloor = BackFloorName();

		// The BackFloor distance (GASP's Distance_From_Ledge rule, else the clip-travel fallback): ReadBackFloorRule, shared with the planner.
		ReadBackFloorRule(M, ApproachDirLocal, OutBackFloor);
		OutBackFloor.Rotation = Rot;
		FVector BackFloorAt = FVector(L.BackLedge.X, L.BackLedge.Y, L.FloorZ);
		if (OutBackFloor.bHasWindow)
		{
			BackFloorAt = FVector(L.BackLedge.X, L.BackLedge.Y, 0.0) + BackNormal * OutBackFloor.BeyondCm;
			BackFloorAt.Z = L.FloorZ;
		}
		OutBackFloor.BackFloor = BackFloorAt;

		OutTargets.Reset();
		OutSkippedWindows.Reset();
		for (int32 I = 0; I < M.Windows.Num(); ++I)
		{
			const FWarpWindow& W = M.Windows[I];
			FWarpTarget T;
			T.Name = W.Target;
			T.Window = I;
			if (W.Target == FrontLedge)     { T.Target = FTransform(Rot, L.FrontLedge); }
			else if (W.Target == BackLedge) { T.Target = FTransform(Rot, L.BackLedge); }
			else if (W.Target == BackFloor) { T.Target = FTransform(Rot, BackFloorAt); }
			else
			{
				OutSkippedWindows.Add(I); // a target this convention does not build: no target set, the modifier disables itself
				continue;
			}
			OutTargets.Add(T);
		}
		if (!OutTargets.ContainsByPredicate([&FrontLedge](const FWarpTarget& T) { return T.Name == FrontLedge; }))
		{
			OutError = FString::Printf(TEXT("%s has no FrontLedge MotionWarping window (%d window(s)) - nothing to hand off against."), *M.Name, M.Windows.Num());
			return false;
		}
		return true;
	}

	FTransform ComputeEngineWarpPointOffset(const UMotionWarpingBaseAdapter& Adapter, const FMontageFacts& M, const FWarpWindow& W)
	{
		// Spike ComputeVaultRootTargets' switch. The utility extracts a FCompactPose on FMemStack (MotionWarpingComponent.cpp:41),
		// which asserts without a mark outside anim evaluation (MemStack.h:138): mark per call.
		FMemMark Mark(FMemStack::Get());
		switch (W.Provider)
		{
		case 2: return UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime(Adapter, M.Montage.Get(), W.End, W.Bone);
		case 1: return UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime(Adapter, M.Montage.Get(), W.End, W.StaticPoint);
		default: return FTransform::Identity;
		}
	}

	bool IsInRequiredBones(const UAnimInstance* Anim, FName Bone)
	{
		return Anim && Anim->GetRequiredBones().GetPoseBoneIndexForBoneName(Bone) != INDEX_NONE;
	}

	bool ComputeRootTargets(const UMotionWarpingBaseAdapter& Adapter, const USkeletalMeshComponent& SimMesh, const FMontageFacts& M,
		TArray<FWarpTarget>& InOutTargets, FString& OutError)
	{
		const UAnimInstance* Anim = SimMesh.GetAnimInstance();
		for (FWarpTarget& T : InOutTargets)
		{
			if (!M.Windows.IsValidIndex(T.Window))
			{
				OutError = FString::Printf(TEXT("warp target '%s' names window %d, which %s does not have"), *T.Name.ToString(), T.Window, *M.Name);
				return false;
			}
			const FWarpWindow& W = M.Windows[T.Window];
			T.EngineOffset = ComputeEngineWarpPointOffset(Adapter, M, W);
			T.bEngineHasBone = W.Provider == 2 && IsInRequiredBones(Anim, W.Bone);
			if (W.Provider == 2 && !T.bEngineHasBone)
			{
				OutError = FString::Printf(TEXT("window '%s' warps bone '%s', which is absent from %s's anim instance required bones - the engine would warp the ROOT onto the target"),
					*T.Name.ToString(), *W.Bone.ToString(), *GetPathNameSafe(SimMesh.GetSkeletalMeshAsset()));
				return false;
			}
			T.Offset = T.EngineOffset;
			T.SentTarget = T.Target;
			T.RootTarget = T.Offset * T.Target;
		}
		return true;
	}

	void AddWarpTarget(UMotionWarpingComponent& MW, FName Name, const FTransform& Target)
	{
		MW.AddOrUpdateWarpTargetFromTransform(Name, Target);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Hand-off
	// -----------------------------------------------------------------------------------------------------------------

	bool ReachedHandOff(double RemainingCm, double HandOffCm, float GroundSpeedCmS, double Dt)
	{
		const double HalfStepCm = 0.5 * FMath::Max(static_cast<double>(GroundSpeedCmS), 1.0) * Dt;
		return RemainingCm - HandOffCm <= HalfStepCm;
	}

	FVector TakeOffPoint(const FVector& FrontLedgeRootTarget, const FVector& CrossDirection, double HandOffCm, double GroundZ)
	{
		FVector P = FrontLedgeRootTarget - CrossDirection * HandOffCm;
		P.Z = GroundZ;
		return P;
	}

	void ReleaseDriver(UTheatreNavDriverComponent& Driver)
	{
		// The driver lets go: its tick is the only thing that writes the transform outside the consumer.
		Driver.ClearApproachStop();
		Driver.ClearApproachSpeedLimit();
		Driver.SetComponentTickEnabled(false);
	}

	void HandRootToDriver(UTheatreNavDriverComponent& Driver, bool bStopMovement)
	{
		Driver.ClearHeldInputDirection(); // a held intent belongs to the clip that just let go (SetHeldInputDirection)
		if (bStopMovement)
		{
			Driver.StopMovementImmediately();
		}
		Driver.SetComponentTickEnabled(true);
	}

	void FreezeDriver(UTheatreNavDriverComponent& Driver)
	{
		Driver.ClearHeldInputDirection();
		Driver.StopMovementImmediately();
		Driver.SetComponentTickEnabled(false);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Ground + pawn seam
	// -----------------------------------------------------------------------------------------------------------------

	bool TraceGroundUnder(AActor& Proxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored,
		FHitResult& OutHit)
	{
		// Spike TraceGroundUnder (montage) == TraceSeamGround (ragdoll): the driver's default probe window, its CVar overrides not read.
		UWorld* World = Proxy.GetWorld();
		if (!World)
		{
			return false;
		}
		const double UpCm = FMath::Max(Driver.NavAgentProps.AgentStepHeight, 10.0f);
		const double DownCm = FMath::Max(Driver.NavAgentProps.AgentHeight, 50.0f);
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true; // as the driver's probe (USD environment meshes may lack simple collision)
		QueryParams.AddIgnoredActor(&Proxy);
		for (const TWeakObjectPtr<UPrimitiveComponent>& W : Ignored)
		{
			if (UPrimitiveComponent* C = W.Get())
			{
				QueryParams.AddIgnoredComponent(C);
			}
		}
		return TheatreGround::TraceStageGround(World, OutHit, Feet + FVector(0.0, 0.0, UpCm), Feet - FVector(0.0, 0.0, DownCm), ObjectParams, QueryParams);
	}

	bool WriteRootOwnerSeam(ATheatreCharacterProxy& Proxy, ETheatrePawnModeOverride Mode, bool bIsPlayingRootMotion, const FVector& Velocity,
		const FVector& FallbackGround, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored, FTheatrePawnAnimOverride& OutWritten, FHitResult& OutHit)
	{
		FTheatrePawnAnimOverride O;
		O.Mode = Mode;
		O.bIsPlayingRootMotion = bIsPlayingRootMotion;
		O.Velocity = Velocity;
		UTheatreNavDriverComponent* Driver = Proxy.GetNavDriver();
		const bool bHit = Driver && TraceGroundUnder(Proxy, *Driver, Driver->GetFeetLocation(), Ignored, OutHit);
		O.GroundLocation = bHit ? FVector(OutHit.ImpactPoint) : FallbackGround;
		Proxy.SetAnimStateOverride(O);
		OutWritten = O;
		return bHit;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Root motion
	// -----------------------------------------------------------------------------------------------------------------

	void MoveActorByRootMotion(AActor& Actor, const FVector& WorldT, const FQuat& DeltaRot)
	{
		// CMC's application: component-local -> world delta (SkeletalMeshComponent.cpp:4461-4492), onto the actor.
		const FQuat NewRot = (DeltaRot * Actor.GetActorQuat()).GetNormalized();
		Actor.SetActorLocationAndRotation(Actor.GetActorLocation() + WorldT, NewRot, false, nullptr, ETeleportType::None);
	}

	FTransform ApplyLiveRootMotion(AActor& Actor, USkeletalMeshComponent& Mesh, const FTransform& LocalRootMotion)
	{
		const FTransform W = Mesh.ConvertLocalRootMotionToWorld(LocalRootMotion);
		MoveActorByRootMotion(Actor, W.GetTranslation(), W.GetRotation());
		return W;
	}

	int32 ReadRootMotionMode(const UAnimInstance* Anim)
	{
		static const FByteProperty* Prop = CastField<FByteProperty>(UAnimInstance::StaticClass()->FindPropertyByName(TEXT("RootMotionMode")));
		return (Prop && Anim) ? static_cast<int32>(Prop->GetPropertyValue_InContainer(Anim)) : -1;
	}

	bool EnsureMontageRootMotionExtracted(UAnimInstance& Anim, int32& OutPrevious)
	{
		// Montage root motion is extracted under RootMotionFromMontagesOnly and RootMotionFromEverything (AnimInstance.cpp:2293-2305).
		OutPrevious = ReadRootMotionMode(&Anim);
		if (OutPrevious != ERootMotionMode::RootMotionFromMontagesOnly && OutPrevious != ERootMotionMode::RootMotionFromEverything)
		{
			Anim.SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
			return true;
		}
		return false;
	}

	FMontageBlendSettings OwnBlendIn(const UAnimMontage& M)
	{
		FMontageBlendSettings S;
		S.Blend = FAlphaBlendArgs(M.BlendIn);
		S.BlendMode = M.BlendModeIn;
		S.BlendProfile = M.BlendProfileIn;
		return S;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// FRootMotionConsumer
	// -----------------------------------------------------------------------------------------------------------------

	FRootMotionConsumer* FRootMotionConsumer::GStopperOwner = nullptr;

	namespace
	{
		/** The stopper's original native pointer, kept outside any consumer so the guard can always forward. */
		FNativeFuncPtr GStopperOrig = nullptr;
	}

	FRootMotionConsumer::~FRootMotionConsumer()
	{
		// No UObject access here (this may run at static destruction). An installed guard with no owner forwards every call.
		if (GStopperOwner == this)
		{
			GStopperOwner = nullptr;
		}
	}

	void FRootMotionConsumer::Configure(EConsumeMode InMode, bool bInWarp, double InDt)
	{
		Mode = InMode;
		bWarp = bInWarp;
		Dt = InDt;
	}

	void FRootMotionConsumer::BeginRun(ATheatreCharacterProxy* InProxy, UTheatreRouteMontageWarpAdapter* InAdapter, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& InGroundIgnored)
	{
		UninstallStopperHook(); // never drop a wrapped stopper
		DescentState = FDescentState();
		Proxy = InProxy;
		Adapter = InAdapter;
		Ignored = InGroundIgnored;
		bOwnsRoot = false;
		UpcomingStep = 0;
		LiveSrc = nullptr;
		KinSrc = nullptr;
		bKinWarp = true;
		KinFirstStep = 0;
		KinStartPos = 0.0f;
		Played.Reset();
		bForceAirborne = false;
	}

	void FRootMotionConsumer::EndRun()
	{
		UninstallStopperHook();
		bOwnsRoot = false;
		bForceAirborne = false;
		Proxy.Reset();
		Adapter.Reset();
	}

	FRootMotionConsumer::FDrained FRootMotionConsumer::Drain(USkeletalMeshComponent& Skel, UAnimInstance* Anim)
	{
		// Spike CONSUME: every tick, every mode. Nothing else drains UAnimInstance::ExtractedRootMotion on this pawn; left alone it
		// would accumulate for the whole run. The instance is read BEFORE the consume (nothing changes it here).
		FDrained D;
		D.LiveSrc = LiveSrc;
		const FAnimMontageInstance* LiveInst = FindMontageInstance(Anim, LiveSrc);
		const FRootMotionMovementParams Ex = Skel.ConsumeRootMotion();
		D.LiveInst = LiveInst;
		D.bHasRootMotion = Ex.bHasRootMotion;
		D.Extracted = Ex.bHasRootMotion ? Ex.GetRootMotionTransform() : FTransform::Identity;
		D.LivePrev = LiveInst ? LiveInst->GetPreviousPosition() : -1.0f;
		D.LiveCur = LiveInst ? LiveInst->GetPosition() : -1.0f;
		return D;
	}

	bool FRootMotionConsumer::PlayMontage(UAnimInstance& Anim, const FMontageFacts& M, int32 Step, float StartPos, const TOptional<double>& BlendInOverride,
		FMontageBlendSettings& OutSettings, FStopperHookReport& OutHook, bool bWarpThisClip)
	{
		// Spike PlayMontage: Montage_PlayWithBlendSettings with the INCOMING asset's own blend (any outgoing montage of the group is
		// stopped with these same settings - the crossfade), the kinematic clock, the stopper guard.
		OutHook = FStopperHookReport();
		FMontageBlendSettings S = OwnBlendIn(*M.Montage.Get());
		if (BlendInOverride.IsSet())
		{
			S.Blend.BlendTime = static_cast<float>(BlendInOverride.GetValue());
		}
		OutSettings = S;
		if (Anim.Montage_PlayWithBlendSettings(M.Montage.Get(), S, 1.0f, EMontagePlayReturnType::MontageLength, StartPos, /*bStopAllMontages=*/true) <= 0.0f)
		{
			return false;
		}
		Played.AddUnique(&M);
		if (M.bHasRootMotion)
		{
			KinSrc = &M;
			bKinWarp = bWarpThisClip;
			KinFirstStep = Step + 1;
			KinStartPos = StartPos;
			InstallStopperHook(M, OutHook); // only if this montage carries GASP's stopper
		}
		return true;
	}

	void FRootMotionConsumer::ApplyStep(ATheatreCharacterProxy& Actor, USkeletalMeshComponent& Skel, UTheatreNavDriverComponent& Driver, UAnimInstance& Anim,
		const FDrained& In, int32 Step, FStepOut& Out)
	{
		// Spike APPLY (MONTAGE phases only).
		Out = FStepOut();
		FTransform Local = FTransform::Identity;
		FMotionWarpingUpdateContext Ctx;
		Ctx.DeltaSeconds = static_cast<float>(Dt);
		bool bHaveSource = false;
		FDescentState& D = DescentState;
		bool bNoWarp = false;
		bool bBallisticStep = false;
		FVector BallisticT = FVector::ZeroVector;
		double AppliedSeconds = Dt;

		if (D.bHold && D.Src)
		{
			// P4 HOLD (path b): the consumer drives the root after the engine stopped the montage airborne.
			const FMontageFacts& K = *D.Src;
			if (!D.bBallistic && D.HoldPos < K.Length)
			{
				// The clip's own track past the stop point, on Mover's clock. No warp: every window ended before the stop.
				const float P0 = D.HoldPos;
				const float P1 = FMath::Min(P0 + static_cast<float>(Dt * K.Rate), K.Length);
				Local = ExtractRootMotion(K, P0, P1);
				D.HoldPos = P1;
				++D.ClipHoldSteps;
				AppliedSeconds = K.Rate > 0.0f ? (P1 - P0) / K.Rate : Dt;
				Out.AppliedSrc = K.Montage.Get();
				Out.AppliedPrev = P0;
				Out.AppliedCur = P1;
				bHaveSource = true;
				bNoWarp = true;
				Out.DescentEvents = TEXT(" DESCENT:clip");
			}
			else
			{
				if (!D.bBallistic)
				{
					D.bBallistic = true;
					D.VzCmS = D.LastAppliedVel.Z;
					D.VhCmS = FVector(D.LastAppliedVel.X, D.LastAppliedVel.Y, 0.0);
					Out.bBallisticStarted = true;
					Out.BallisticStartVzCmS = D.VzCmS;
					Out.BallisticStartVhCmS = D.VhCmS;
					Out.BallisticClipLength = K.Length;
					Out.BallisticStartOverCm = D.OverCm;
				}
				BallisticT = D.VhCmS * Dt + FVector(0.0, 0.0, D.VzCmS * Dt - 0.5 * GDescentGravityCmS2 * Dt * Dt);
				D.VzCmS -= GDescentGravityCmS2 * Dt;
				++D.BallisticSteps;
				bBallisticStep = true;
				Out.DescentEvents = TEXT(" DESCENT:ballistic");
			}
		}
		else if (Mode == EConsumeMode::Live && In.LiveSrc)
		{
			// CMC's context (MotionWarpingCharacterAdapter.cpp:195-205).
			Local = In.Extracted;
			Ctx.Animation = In.LiveSrc;
			Ctx.PreviousPosition = In.LivePrev;
			Ctx.CurrentPosition = In.LiveCur;
			Ctx.Weight = In.LiveInst ? In.LiveInst->GetWeight() : 1.0f;
			Ctx.PlayRate = In.LiveInst ? In.LiveSrc->RateScale * In.LiveInst->GetPlayRate() : In.LiveSrc->RateScale;
			Out.AppliedSrc = In.LiveSrc;
			Out.AppliedPrev = In.LivePrev;
			Out.AppliedCur = In.LiveCur;
			bHaveSource = true;
		}
		else if (Mode == EConsumeMode::Kinematic && KinSrc)
		{
			// Mover's clock and context (AnimRootMotionLayeredMove.cpp:81-97): start + elapsed x rate, Weight 1.
			const FMontageFacts& K = *KinSrc;
			const float Prev = KinStartPos + static_cast<float>((Step - KinFirstStep) * Dt * K.Rate);
			const float Cur = Prev + static_cast<float>(Dt * K.Rate);
			Local = ExtractRootMotion(K, Prev, Cur);
			Ctx.Animation = K.Montage.Get();
			Ctx.PreviousPosition = FMath::Min(Prev, K.Length);
			Ctx.CurrentPosition = FMath::Min(Cur, K.Length);
			Ctx.Weight = 1.0f;
			Ctx.PlayRate = K.Rate;
			Out.AppliedSrc = K.Montage.Get();
			Out.AppliedPrev = Ctx.PreviousPosition;
			Out.AppliedCur = Ctx.CurrentPosition;
			bHaveSource = true;
			bNoWarp = !bKinWarp; // doc 95 C4a: a paired clip plays unwarped (always true for a traversal clip)
		}
		// Discard: Local stays identity - the extraction is dropped.

		Out.PreWarpLocal = Local;
		if (bHaveSource && bWarp && !bNoWarp)
		{
			if (UTheatreRouteMontageWarpAdapter* A = Adapter.Get())
			{
				Local = A->Warp(Local, static_cast<float>(Dt), Ctx);
			}
		}
		Out.AppliedLocal = Local;
		Out.bHaveSource = bHaveSource;

		if (bHaveSource || bBallisticStep)
		{
			// (Ballistic: a world delta directly, no rotation.)
			const FTransform W = bHaveSource ? Skel.ConvertLocalRootMotionToWorld(Local) : FTransform(BallisticT);
			FVector WorldT = W.GetTranslation();
			D.LastAppliedVel = WorldT / FMath::Max(AppliedSeconds, 1e-6);
			if (D.bActive)
			{
				// P4 contact clamp: a descent step never ends below the stage ground.
				const double Lift = ClampDescentStep(Actor, Driver, WorldT);
				if (Lift > 0.0)
				{
					++D.ClampSteps;
					D.MaxClampCm = FMath::Max(D.MaxClampCm, Lift);
					Out.DescentEvents += FString::Printf(TEXT(" DESCENT:contact(+%.3fcm)"), Lift);
				}
				else if (Out.DescentEvents.IsEmpty())
				{
					Out.DescentEvents = TEXT(" DESCENT:suppressed");
				}
			}
			Out.WorldDeltaT = WorldT;
			Out.WorldDeltaYaw = YawOf(W.GetRotation());
			MoveActorByRootMotion(Actor, WorldT, W.GetRotation());
		}
		// P4: the ground under the root after this step (read by the stopper guard next tick and by the hand-back rule).
		UpdateDescentGround(Actor, Driver, Step);

		// The kinematic source ends where the live one does: when its instance stops (Stop clears both the active map and
		// RootMotionMontageInstance, AnimInstance.cpp:3701-3726). This step was still extracted live.
		if (KinSrc && !Anim.Montage_IsActive(KinSrc->Montage.Get()))
		{
			KinSrc = nullptr;
		}
	}

	void FRootMotionConsumer::UpdateDescentGround(ATheatreCharacterProxy& Actor, UTheatreNavDriverComponent& Driver, int32 Step)
	{
		// Spike UpdateDescentGround.
		FDescentState& D = DescentState;
		FHitResult Hit;
		D.bGroundHit = TraceGroundUnder(Actor, Driver, Driver.GetFeetLocation(), Ignored, Hit);
		D.GroundZ = D.bGroundHit ? Hit.ImpactPoint.Z : 0.0;
		D.OverCm = D.bGroundHit ? Driver.GetFeetLocation().Z - D.GroundZ : 0.0;
		const bool bWas = D.bAirborne;
		// A miss is "unknown", not "airborne": nothing is held without a ground to land on.
		D.bAirborne = D.bGroundHit && D.OverCm > GDescentGroundCm;
		if (D.bActive && bWas && !D.bAirborne && D.GroundedStep == INDEX_NONE)
		{
			D.GroundedStep = Step;
		}
	}

	double FRootMotionConsumer::ClampDescentStep(ATheatreCharacterProxy& Actor, UTheatreNavDriverComponent& Driver, FVector& WorldT)
	{
		// Spike ClampDescentStep: probe from the higher of the two, so the trace starts above the ground even when the step would
		// end under it.
		const FVector OldFeet = Driver.GetFeetLocation();
		const FVector NewFeet = OldFeet + WorldT;
		FHitResult Hit;
		if (TraceGroundUnder(Actor, Driver, FVector(NewFeet.X, NewFeet.Y, FMath::Max(OldFeet.Z, NewFeet.Z)), Ignored, Hit) && NewFeet.Z < Hit.ImpactPoint.Z)
		{
			const double Lift = Hit.ImpactPoint.Z - NewFeet.Z;
			WorldT.Z += Lift;
			return Lift;
		}
		return 0.0;
	}

	EHandBack FRootMotionConsumer::EvaluateHandBack(UAnimInstance& Anim, const FMontageFacts& M, const UAnimMontage* AppliedSrc, float AppliedCur,
		const FVector& MeshLocation, int32 Step, float& OutSelfStopBlendSeconds)
	{
		// Spike DescentHandBack, its branches as codes (the owner logs and records).
		FDescentState& D = DescentState;
		OutSelfStopBlendSeconds = 0.0f;
		if (Anim.Montage_IsActive(M.Montage.Get()))
		{
			// Path (a) grounded: the guard has let the stopper through for a full tick. If it still did not stop the montage, stop
			// it with the asset's own blend-out - the normal hand-off.
			if (D.bActive && D.bSuppressed && !D.bAirborne && D.GroundedStep != INDEX_NONE && Step > D.GroundedStep)
			{
				FMontageBlendSettings S;
				S.Blend = FAlphaBlendArgs(M.Montage->BlendOut);
				S.BlendMode = M.Montage->BlendModeOut;
				S.BlendProfile = M.Montage->BlendProfileOut;
				Anim.Montage_StopWithBlendSettings(S, M.Montage.Get());
				D.bSelfStopped = true;
				OutSelfStopBlendSeconds = S.Blend.BlendTime;
				return EHandBack::SelfStopped;
			}
			return EHandBack::Keep;
		}
		if (D.bHold)
		{
			return D.bAirborne ? EHandBack::StillDescending : EHandBack::HoldGrounded;
		}
		if (D.bAirborne)
		{
			// Path (b): stopped by the engine (not by us) while airborne. The pose is already blending out; drive the root.
			const FAnimMontageInstance* Inst = FindMontageInstance(&Anim, M.Montage.Get());
			const float StopPos = (AppliedSrc == M.Montage.Get() && AppliedCur >= 0.0f) ? AppliedCur : (Inst ? Inst->GetPosition() : M.Length);
			if (!D.bActive)
			{
				D.bActive = true;
				D.Src = &M;
				D.StartStep = Step;
				D.StartPos = StopPos;
				D.StartZ = MeshLocation.Z;
				D.StartOverCm = D.OverCm;
			}
			D.Src = &M;
			D.bHold = true;
			D.HoldStartStep = Step;
			D.HoldStopPos = StopPos;
			D.HoldPos = FMath::Clamp(StopPos, 0.0f, M.Length);
			D.HoldStartPos = D.HoldPos;
			return EHandBack::HoldStarted;
		}
		return D.bActive ? EHandBack::StopperFired : EHandBack::NoDescent;
	}

	void FRootMotionConsumer::FinishDescent()
	{
		DescentState.bActive = false;
		DescentState.bHold = false;
		DescentState.bBallistic = false;
	}

	void FRootMotionConsumer::ClearDescentAfterFallHandOff()
	{
		FinishDescent();
		DescentState.bSuppressed = false;
		DescentState.GroundedStep = INDEX_NONE;
		DescentState.Src = nullptr;
		bForceAirborne = false;
	}

	void FRootMotionConsumer::NoteRootMotionInstance(UAnimInstance& Anim)
	{
		const FAnimMontageInstance* RmInst = Anim.GetRootMotionMontageInstance();
		LiveSrc = RmInst ? RmInst->Montage.Get() : nullptr;
	}

	const FMontageFacts* FRootMotionConsumer::FactsFor(const UObject* Asset) const
	{
		for (const FMontageFacts* M : Played)
		{
			if (Asset && M->Montage.Get() == Asset)
			{
				return M;
			}
		}
		return nullptr;
	}

	void FRootMotionConsumer::StopperThunk(UObject* Context, FFrame& Stack, RESULT_DECL)
	{
		// Spike DescentHookThunk. Skips the BP body (its Montage_StopWithBlendSettings) only when ALL hold: the owner owns the root and
		// is not already holding; game thread; the call is for the owner's sim mesh; the notify's asset is the montage that owns the
		// root; the previous step left the root airborne. Anything else runs the original untouched.
		FRootMotionConsumer* Owner = GStopperOwner;
		const FNativeFuncPtr Orig = GStopperOrig;
		if (!ensureMsgf(Orig != nullptr, TEXT("TheatreRouteMontage stopper guard: original native pointer lost - stopper notify tick skipped")))
		{
			return;
		}
		bool bSuppress = false;
		if (Owner)
		{
			FDescentState& D = Owner->DescentState;
			if (D.bHooked && !D.bHold && Owner->bOwnsRoot && D.MeshParam && D.AnimParam && Stack.Locals)
			{
				if (!IsInGameThread())
				{
					++D.HookNonGameThread;
				}
				else
				{
					ATheatreCharacterProxy* Actor = Owner->Proxy.Get();
					USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
					UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
					const FAnimMontageInstance* RmInst = Anim ? Anim->GetRootMotionMontageInstance() : nullptr;
					const UObject* Mesh = D.MeshParam->GetObjectPropertyValue_InContainer(Stack.Locals);
					const UObject* Asset = D.AnimParam->GetObjectPropertyValue_InContainer(Stack.Locals);
					// (2026-11-11: or the owner forces it - a vault-then-drop's clip plays to its planned hand-off to the fall.)
					if (Skel && Mesh == Skel && RmInst && RmInst->Montage.Get() == Asset && (D.bAirborne || Owner->bForceAirborne))
					{
						bSuppress = true;
						++D.Suppressions;
						if (!D.bActive)
						{
							D.bActive = true;
							D.bSuppressed = true;
							D.Src = Owner->FactsFor(Asset);
							D.StartStep = Owner->UpcomingStep; // the step whose post-tick follows
							D.StartPos = RmInst->GetPosition();
							D.StartZ = Skel->GetComponentLocation().Z;
							D.StartOverCm = D.OverCm;
							if (Owner->OnSuppressedStop)
							{
								Owner->OnSuppressedStop(*Owner, Asset, Context);
							}
						}
					}
				}
			}
		}
		if (!bSuppress)
		{
			(*Orig)(Context, Stack, RESULT_PARAM);
			return;
		}
		if (Owner->DescentState.RetParam && RESULT_PARAM)
		{
			Owner->DescentState.RetParam->SetPropertyValue(RESULT_PARAM, false); // what the UHT parms default to; NotifyTick ignores it
		}
	}

	void FRootMotionConsumer::UninstallStopperHook()
	{
		FDescentState& D = DescentState;
		if (!D.bHooked)
		{
			return;
		}
		D.bHooked = false;
		if (UFunction* Fn = D.HookFn.Get())
		{
			if (Fn->GetNativeFunc() == &FRootMotionConsumer::StopperThunk)
			{
				Fn->SetNativeFunc(D.HookOrig);
			}
		}
		if (GStopperOwner == this)
		{
			GStopperOwner = nullptr;
		}
	}

	void FRootMotionConsumer::InstallStopperHook(const FMontageFacts& M, FStopperHookReport& OutReport)
	{
		// Spike InstallDescentHook: at each root-motion PLAY, wrap GASP's stopper if this montage carries it (once per run).
		FDescentState& D = DescentState;
		const UAnimMontage* Montage = M.Montage.Get();
		if (D.bHooked || !Montage)
		{
			return;
		}
		UClass* Stopper = nullptr;
		for (const FAnimNotifyEvent& Ev : Montage->Notifies)
		{
			if (Ev.NotifyStateClass && Ev.NotifyStateClass->GetClass()->GetName() == GDescentStopperClass)
			{
				Stopper = Ev.NotifyStateClass->GetClass();
				break;
			}
		}
		if (!Stopper)
		{
			return;
		}
		UFunction* Fn = Stopper->FindFunctionByName(TEXT("Received_NotifyTick"));
		FString Why;
		if (!Fn || Fn->GetOuter() != Stopper)
		{
			Why = TEXT("it does not override Received_NotifyTick in Blueprint");
		}
		else if (Fn->HasAnyFunctionFlags(FUNC_Native) || Fn->GetNativeFunc() == nullptr)
		{
			Why = TEXT("its Received_NotifyTick is native / has no native pointer");
		}
#if UE_BLUEPRINT_EVENTGRAPH_FASTCALLS
		else if (Fn->EventGraphFunction != nullptr)
		{
			Why = TEXT("its Received_NotifyTick is an ubergraph fast call - the parms are not in the invoked frame");
		}
#endif
		else if (Fn->GetNativeFunc() == &FRootMotionConsumer::StopperThunk)
		{
			Why = TEXT("it is ALREADY wrapped (a previous run did not unwrap it - restart the editor)");
		}
		else if (GStopperOwner != nullptr && GStopperOwner != this)
		{
			Why = TEXT("another root-motion consumer holds the stopper guard (one owner at a time - the hook is class-wide)");
		}
		D.MeshParam = Fn ? CastField<FObjectPropertyBase>(Fn->FindPropertyByName(TEXT("MeshComp"))) : nullptr;
		D.AnimParam = Fn ? CastField<FObjectPropertyBase>(Fn->FindPropertyByName(TEXT("Animation"))) : nullptr;
		D.RetParam = Fn ? CastField<FBoolProperty>(Fn->GetReturnProperty()) : nullptr;
		if (Why.IsEmpty() && (!D.MeshParam || !D.AnimParam))
		{
			Why = TEXT("its Received_NotifyTick has no MeshComp / Animation object parameter");
		}
		OutReport.Stopper = Stopper;
		OutReport.Fn = Fn;
		if (!Why.IsEmpty())
		{
			OutReport.Result = FStopperHookReport::EResult::Refused;
			OutReport.Why = Why;
			return;
		}
		D.HookFn = Fn;
		D.HookOrig = Fn->GetNativeFunc();
		GStopperOrig = D.HookOrig;
		Fn->SetNativeFunc(&FRootMotionConsumer::StopperThunk);
		D.bHooked = true;
		GStopperOwner = this;
		OutReport.Result = FStopperHookReport::EResult::Installed;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Ragdoll fall + get-up
	// -----------------------------------------------------------------------------------------------------------------

	bool ClassChainNamed(const UClass* C, const TCHAR* Name)
	{
		for (; C; C = C->GetSuperClass())
		{
			if (C->GetName() == Name)
			{
				return true;
			}
		}
		return false;
	}

	bool ReadRagdollTrigger(UAnimMontage& M, FTheatreRagdollTrigger& Out, FRagdollTriggerRead& OutRead, FString& OutError)
	{
		// Spike ReadTriggerNotify, minus its TRIGGER log (the caller logs from OutRead).
		OutRead = FRagdollTriggerRead();
		TArray<const FAnimNotifyEvent*> Found;
		for (const FAnimNotifyEvent& Ev : M.Notifies)
		{
			if (Ev.Notify && ClassChainNamed(Ev.Notify->GetClass(), GRagdollTriggerNotifyClass))
			{
				Found.Add(&Ev);
			}
		}
		int32 OnSegments = 0;
		for (const FSlotAnimationTrack& Slot : M.SlotAnimTracks)
		{
			for (const FAnimSegment& Seg : Slot.AnimTrack.AnimSegments)
			{
				if (const UAnimSequenceBase* Seq = Seg.GetAnimReference())
				{
					for (const FAnimNotifyEvent& Ev : Seq->Notifies)
					{
						OnSegments += (Ev.Notify && ClassChainNamed(Ev.Notify->GetClass(), GRagdollTriggerNotifyClass)) ? 1 : 0;
					}
				}
			}
		}
		if (Found.Num() != 1 || OnSegments > 0)
		{
			OutError = FString::Printf(TEXT("%s carries %d %s notify(ies) on the montage track and %d on its segments' sequences - exactly one, on the montage, is supported (doc 78 §2.5: more than one = refuse loudly)"),
				*M.GetName(), Found.Num(), GRagdollTriggerNotifyClass, OnSegments);
			return false;
		}
		const FAnimNotifyEvent& Ev = *Found[0];
		UObject* N = Ev.Notify;
		Out = FTheatreRagdollTrigger();
		Out.SourceNotifyClass = N->GetClass()->GetFName();
		Out.MontageName = M.GetName();
		Out.NotifyTimeSec = Ev.GetTriggerTime();
		// Blueprint variables can carry spaces in their FName ("Stop Active Montages"), so match ignoring spaces, underscores and case.
		auto FindLoose = [N](const TCHAR* Wanted) -> const FProperty*
		{
			auto Norm = [](FString S) { S.ReplaceInline(TEXT(" "), TEXT("")); S.ReplaceInline(TEXT("_"), TEXT("")); return S.ToLower(); };
			const FString Key = Norm(Wanted);
			for (TFieldIterator<FProperty> It(N->GetClass()); It; ++It)
			{
				if (Norm(It->GetName()) == Key)
				{
					return *It;
				}
			}
			return nullptr;
		};
		if (const FBoolProperty* P = CastField<FBoolProperty>(FindLoose(TEXT("StopActiveMontages"))))
		{
			Out.bStopActiveMontages = P->GetPropertyValue_InContainer(N);
		}
		else
		{
			OutRead.Missing.Add(TEXT("StopActiveMontages (using false, GASP's default)"));
		}
		const FStructProperty* BP = CastField<FStructProperty>(FindLoose(TEXT("MontageBlendOut")));
		if (BP && BP->Struct == FMontageBlendSettings::StaticStruct())
		{
			Out.MontageBlendOut = *BP->ContainerPtrToValuePtr<FMontageBlendSettings>(N);
		}
		else
		{
			OutRead.Missing.Add(TEXT("MontageBlendOut (using FMontageBlendSettings defaults)"));
		}
		if (const FProperty* IP = FindLoose(TEXT("Ragdoll_InjuryState")))
		{
			const void* V = IP->ContainerPtrToValuePtr<void>(N);
			if (const FByteProperty* B = CastField<FByteProperty>(IP))
			{
				Out.InjuryState = B->Enum ? B->Enum->GetNameStringByValue(B->GetPropertyValue(V)) : FString::FromInt(B->GetPropertyValue(V));
			}
			else if (const FEnumProperty* E = CastField<FEnumProperty>(IP))
			{
				Out.InjuryState = E->GetEnum()->GetNameStringByValue(E->GetUnderlyingProperty()->GetSignedIntPropertyValue(V));
			}
		}
		else
		{
			OutRead.Missing.Add(TEXT("Ragdoll_InjuryState"));
		}
		OutRead.NotifyObjectName = N->GetName();
		OutRead.TrackIndex = Ev.TrackIndex;
		OutRead.TriggerTimeOffset = Ev.TriggerTimeOffset;
		return true;
	}

	float PlayReactionMontage(UAnimInstance& Anim, UAnimMontage& M, FMontageBlendSettings& OutSettings)
	{
		// Spike TickMontageUntilTrigger's play. No auto blend-out for the ragdoll clip (2026-10-12, lead: a 4-5 frame jerk at the
		// hand-off): the shove starts blending out at 1.0833 s, BEFORE its notify at 1.1026 s. Per instance - the asset is untouched.
		// A deliberate deviation from GASP.
		OutSettings = OwnBlendIn(M);
		const float Result = Anim.Montage_PlayWithBlendSettings(&M, OutSettings, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, /*bStopAllMontages=*/true);
		if (Result <= 0.0f)
		{
			return Result;
		}
		if (FAnimMontageInstance* PlayedInst = Anim.GetActiveInstanceForMontage(&M))
		{
			PlayedInst->bEnableAutoBlendOut = false;
		}
		return Result;
	}

	bool StartRagdollAtTrigger(ATheatreCharacterProxy& Proxy, const FTheatreRagdollTrigger& Trigger, const UAnimMontage* Montage)
	{
		FTheatreRagdollTrigger Trig = Trigger;
		const USkeletalMeshComponent* Sim = Proxy.GetSimMesh();
		const UAnimInstance* Anim = Sim ? Sim->GetAnimInstance() : nullptr;
		const FAnimMontageInstance* Inst = Anim ? Anim->GetInstanceForMontage(Montage) : nullptr;	// incl. blending out
		Trig.MontagePositionSec = Inst ? Inst->GetPosition() : -1.0f;
		return Proxy.StartRagdoll(&Trig);
	}

	bool ShouldExitRagdollToGetUp(const FTheatreRagdollStats& Stats)
	{
		return Stats.RestStep != INDEX_NONE || Stats.bSettleCapReached;
	}
}
