// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteRigRetarget.h"

#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

namespace TheatreRouteRig
{
	namespace
	{
		/** The probe's AIM_NEXT: body chains aim by NAME (the aim may be a grandchild: hand -> middle_01 when the metacarpal is not
		 *  driven). Anything else (fingers) aims at its one driven child. A hand never aims at a lone thumb (that twists the palm). */
		const TMap<FName, TArray<FName>>& AimNext()
		{
			static const TMap<FName, TArray<FName>> Table = []()
			{
				TMap<FName, TArray<FName>> T;
				auto Put = [&T](const FString& Key, std::initializer_list<FString> Aims)
				{
					TArray<FName>& Row = T.Add(FName(*Key));
					for (const FString& A : Aims)
					{
						Row.Add(FName(*A));
					}
				};
				Put(TEXT("pelvis"), { TEXT("spine_01") });
				Put(TEXT("spine_01"), { TEXT("spine_02") });
				Put(TEXT("spine_02"), { TEXT("spine_03") });
				Put(TEXT("spine_03"), { TEXT("spine_04") });
				Put(TEXT("spine_04"), { TEXT("spine_05") });
				Put(TEXT("spine_05"), { TEXT("neck_01") });
				Put(TEXT("neck_01"), { TEXT("neck_02"), TEXT("head") });
				Put(TEXT("neck_02"), { TEXT("head") });
				for (const TCHAR* Side : { TEXT("l"), TEXT("r") })
				{
					auto N = [Side](const TCHAR* Base) { return FString::Printf(TEXT("%s_%s"), Base, Side); };
					Put(N(TEXT("clavicle")), { N(TEXT("upperarm")) });
					Put(N(TEXT("upperarm")), { N(TEXT("lowerarm")) });
					Put(N(TEXT("lowerarm")), { N(TEXT("hand")) });
					Put(N(TEXT("hand")), { N(TEXT("middle_metacarpal")), N(TEXT("middle_01")) });
					Put(N(TEXT("thigh")), { N(TEXT("calf")) });
					Put(N(TEXT("calf")), { N(TEXT("foot")) });
					Put(N(TEXT("foot")), { N(TEXT("ball")) });
				}
				return T;
			}();
			return Table;
		}

		bool ToComponent(const FSkeletonRef& S, TArray<FTransform>& OutCS)
		{
			const int32 N = S.Names.Num();
			if (S.Parents.Num() != N || S.RefLocal.Num() != N || N == 0 || S.Parents[0] != INDEX_NONE)
			{
				return false;
			}
			OutCS.SetNum(N);
			for (int32 I = 0; I < N; ++I)
			{
				const int32 P = S.Parents[I];
				if (P >= I || (I > 0 && P == INDEX_NONE))
				{
					return false; // parent-before-child, one root
				}
				OutCS[I] = P == INDEX_NONE ? S.RefLocal[I] : S.RefLocal[I] * OutCS[P];
			}
			return true;
		}

		bool IsDrivenName(const FName Name)
		{
			const FString S = Name.ToString();
			return !S.StartsWith(TEXT("ik_"), ESearchCase::CaseSensitive) && !S.StartsWith(TEXT("x_"), ESearchCase::CaseSensitive)
				&& !S.Contains(TEXT("twist"), ESearchCase::IgnoreCase);
		}

		/** Two-bone IK, the probe's: the mid joint keeps its side of the upper->goal line (the FK pole); returns false on a zero-length
		 *  bone. OutR1 rotates the upper bone, OutR2 then rotates the lower bone (both world, applied after the FK rotation). */
		bool SolveTwoBone(const FVector& A, const FVector& B, const FVector& C, const FVector& Goal, FQuat& OutR1, FQuat& OutR2)
		{
			const double L1 = (B - A).Size();
			const double L2 = (C - B).Size();
			const FVector VG = Goal - A;
			const double VGLen = VG.Size();
			if (L1 < 1e-6 || L2 < 1e-6 || VGLen < 1e-9)
			{
				return false;
			}
			const double D = FMath::Clamp(VGLen, FMath::Abs(L1 - L2) + 1e-3, (L1 + L2) * 0.9999);
			const FVector Nrm = VG / VGLen;
			FVector Pole = (B - A) - FVector::DotProduct(B - A, Nrm) * Nrm;
			const double PoleLen = Pole.Size();
			Pole = PoleLen > 1e-9 ? Pole / PoleLen : FVector::ZeroVector;
			const double CosA = FMath::Clamp((L1 * L1 + D * D - L2 * L2) / (2.0 * L1 * D), -1.0, 1.0);
			const FVector B2 = A + L1 * (CosA * Nrm + FMath::Sqrt(FMath::Max(0.0, 1.0 - CosA * CosA)) * Pole);
			const FVector C2 = A + D * Nrm;
			OutR1 = FQuat::FindBetweenVectors(B - A, B2 - A);
			OutR2 = FQuat::FindBetweenVectors(OutR1.RotateVector(C - B), C2 - B2);
			return true;
		}
	}

	int32 FSetup::NumDriven() const
	{
		int32 N = 0;
		for (const bool B : bDriven)
		{
			N += B ? 1 : 0;
		}
		return N;
	}

	bool BuildSetup(const FSkeletonRef& Target, const FSkeletonRef& Source, const FTransform& TargetToWorld, const FTransform& BasisT,
		FSetup& Out, FString& OutError, TArray<FString>& OutLog)
	{
		Out = FSetup();
		TArray<FTransform> TgtCS, SrcCS;
		if (!ToComponent(Target, TgtCS) || !ToComponent(Source, SrcCS))
		{
			OutError = TEXT("a reference skeleton is empty, has more than one root, or is not parent-before-child");
			return false;
		}
		const int32 N = Target.Names.Num();
		Out.Names = Target.Names;
		Out.Parents = Target.Parents;
		Out.RefLocal = Target.RefLocal;
		Out.TargetToWorld = TargetToWorld;
		Out.BasisTInv = BasisT.Inverse();

		auto SourceOf = [&Source](const FName Name) { return Source.Names.IndexOfByKey(Name); };
		Out.SourceIndex.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Out.SourceIndex[I] = SourceOf(Target.Names[I]);
		}
		const int32 SRoot = Out.SourceIndex[0];
		Out.PelvisIndex = Target.Names.IndexOfByKey(FName(TEXT("pelvis")));
		if (SRoot == INDEX_NONE || Out.PelvisIndex == INDEX_NONE || Out.SourceIndex[Out.PelvisIndex] == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("the character's root '%s' and its pelvis must both be bones the proxy has"), *Target.Names[0].ToString());
			return false;
		}

		// 1. Reference poses in world. The proxy's is placed so its root lands on the character's REFERENCE root (the probe compared
		//    both reference poses at the origin): W = SrcCS(root)^-1 * T * TgtCS(root) * W_c, then re-expressed in target axes (T^-1 * .).
		Out.RefWorld.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Out.RefWorld[I] = TgtCS[I] * TargetToWorld;
		}
		const FTransform SourcePlace = SrcCS[SRoot].Inverse() * BasisT * TgtCS[0] * TargetToWorld;
		TArray<FTransform> SrcWorld;
		SrcWorld.SetNum(Source.Names.Num());
		for (int32 S = 0; S < Source.Names.Num(); ++S)
		{
			SrcWorld[S] = Out.BasisTInv * (SrcCS[S] * SourcePlace);
		}

		// Standing check: the reference (root from rest) must stand - a sanity guard against a skeleton in some other convention.
		const int32 Head = Target.Names.IndexOfByKey(FName(TEXT("head")));
		if (Head == INDEX_NONE)
		{
			OutError = TEXT("the character has no 'head' bone (needed to check its reference pose stands)");
			return false;
		}
		const FVector Up = Out.RefWorld[Head].GetLocation() - Out.RefWorld[0].GetLocation();
		if (Up.Z <= 0.7 * Up.Size())
		{
			OutError = FString::Printf(TEXT("the character's reference pose is not standing (root->head %s cm in world): its skeleton is not in the "
				"kit Manny's convention"), *Up.ToCompactString());
			return false;
		}

		// 2. Driven set, aims, aligned pose.
		Out.bDriven.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Out.bDriven[I] = Out.SourceIndex[I] != INDEX_NONE && IsDrivenName(Target.Names[I]);
		}
		TArray<TArray<int32>> Kids;
		Kids.SetNum(N);
		for (int32 I = 1; I < N; ++I)
		{
			const int32 P = Target.Parents[I];
			if (Out.bDriven[P] && Out.bDriven[I])
			{
				Kids[P].Add(I);
			}
		}
		Out.AimChild.Init(INDEX_NONE, N);
		for (int32 I = 0; I < N; ++I)
		{
			if (!Out.bDriven[I])
			{
				continue;
			}
			if (const TArray<FName>* Next = AimNext().Find(Target.Names[I]))
			{
				for (const FName K : *Next)
				{
					const int32 KI = Target.Names.IndexOfByKey(K);
					if (KI != INDEX_NONE && Out.bDriven[KI])
					{
						Out.AimChild[I] = KI;
						break;
					}
				}
			}
			else if (Kids[I].Num() == 1)
			{
				Out.AimChild[I] = Kids[I][0];
			}
		}
		Out.AlignedRot.SetNum(N);
		Out.SwingDeg.Init(0.0, N);
		Out.SourceRefRotInv.Init(FQuat::Identity, N);
		for (int32 I = 0; I < N; ++I)
		{
			const int32 P = Target.Parents[I];
			Out.AlignedRot[I] = P == INDEX_NONE ? Out.RefWorld[I].GetRotation() : Out.AlignedRot[P] * Target.RefLocal[I].GetRotation();
			Out.AlignedRot[I].Normalize();
			const int32 A = Out.AimChild[I];
			if (A != INDEX_NONE)
			{
				// The aim offset in I's own frame (from the character's reference), rotated into the aligned frame, so an aim two bones
				// down works (the bone between is rigid at its reference local).
				const FVector DT = Out.AlignedRot[I].RotateVector(Out.RefWorld[I].GetRotation().UnrotateVector(Out.RefWorld[A].GetLocation() - Out.RefWorld[I].GetLocation()));
				const FVector DS = SrcWorld[Out.SourceIndex[A]].GetLocation() - SrcWorld[Out.SourceIndex[I]].GetLocation();
				if (!DT.IsNearlyZero(1e-9) && !DS.IsNearlyZero(1e-9))
				{
					const FQuat Swing = FQuat::FindBetweenVectors(DT, DS);
					Out.SwingDeg[I] = FMath::RadiansToDegrees(Swing.GetAngle());
					Out.AlignedRot[I] = (Swing * Out.AlignedRot[I]).GetNormalized();
				}
			}
			if (Out.bDriven[I])
			{
				Out.SourceRefRotInv[I] = SrcWorld[Out.SourceIndex[I]].GetRotation().GetNormalized().Inverse();
			}
		}

		// Pelvis height: the characters' root->pelvis length ratio (the probe's height ratio; the same for an upright pelvis).
		const double SrcPelvis = (SrcWorld[Out.SourceIndex[Out.PelvisIndex]].GetLocation() - SrcWorld[SRoot].GetLocation()).Size();
		const double TgtPelvis = (Out.RefWorld[Out.PelvisIndex].GetLocation() - Out.RefWorld[0].GetLocation()).Size();
		if (SrcPelvis < 1.0 || TgtPelvis < 1.0)
		{
			OutError = FString::Printf(TEXT("root->pelvis is %.2f cm on the proxy and %.2f cm on the character: no height to scale"), SrcPelvis, TgtPelvis);
			return false;
		}
		Out.PelvisScale = TgtPelvis / SrcPelvis;

		// 3. Contact limbs (the probe's LIMBS). A limb missing a bone gets no IK, said once.
		struct FLimbNames { const TCHAR* U; const TCHAR* M; const TCHAR* E; const TCHAR* C; double Cms; };
		const FLimbNames LimbNames[] = {
			{ TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("ball_l"), GBallPlantedCmS },
			{ TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r"), TEXT("ball_r"), GBallPlantedCmS },
			{ TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("hand_l"), GHandPlantedCmS },
			{ TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("hand_r"), GHandPlantedCmS } };
		for (const FLimbNames& L : LimbNames)
		{
			FSetup::FLimb Limb;
			Limb.Upper = Target.Names.IndexOfByKey(FName(L.U));
			Limb.Mid = Target.Names.IndexOfByKey(FName(L.M));
			Limb.End = Target.Names.IndexOfByKey(FName(L.E));
			Limb.Contact = Target.Names.IndexOfByKey(FName(L.C));
			Limb.SourceContact = SourceOf(FName(L.C));
			Limb.PlantedCmS = L.Cms;
			Limb.ContactName = FName(L.C);
			if (Limb.Upper == INDEX_NONE || Limb.Mid == INDEX_NONE || Limb.End == INDEX_NONE || Limb.Contact == INDEX_NONE || Limb.SourceContact == INDEX_NONE)
			{
				OutLog.Add(FString::Printf(TEXT("  RIG RETARGET: limb %s..%s is missing a bone - no contact IK on it."), L.U, L.C));
				continue;
			}
			Out.Limbs.Add(Limb);
		}

		TArray<int32> Order;
		for (int32 I = 0; I < N; ++I)
		{
			if (Out.SwingDeg[I] > 0.0)
			{
				Order.Add(I);
			}
		}
		Order.Sort([&Out](int32 A, int32 B) { return Out.SwingDeg[A] > Out.SwingDeg[B]; });
		FString Swings;
		for (int32 K = 0; K < Order.Num() && K < 8; ++K)
		{
			Swings += FString::Printf(TEXT("%s%s %.1f"), K ? TEXT(", ") : TEXT(""), *Target.Names[Order[K]].ToString(), Out.SwingDeg[Order[K]]);
		}
		OutLog.Add(FString::Printf(TEXT("  RIG RETARGET setup: %d bones driven, %d rebuilt (parent x reference local), pelvis height x%.4f, %d contact limbs, "
			"fade %.2f s; largest aim swings (deg): %s"), Out.NumDriven(), N - Out.NumDriven(), Out.PelvisScale, Out.Limbs.Num(), GRampSeconds,
			Swings.IsEmpty() ? TEXT("none") : *Swings));
		return true;
	}

	namespace
	{
		/** One FK pass. Overrides (world rotations) replace a bone's rotation; positions follow the chain. */
		void Pose(const FSetup& S, const TArray<FQuat>& Drv, const FVector& RootPos, const FVector& PelvisPos, const TMap<int32, FQuat>& Over,
			TArray<FTransform>& OutWorld)
		{
			const int32 N = S.Names.Num();
			OutWorld.SetNum(N);
			for (int32 I = 0; I < N; ++I)
			{
				const int32 P = S.Parents[I];
				const FQuat* O = Over.Find(I);
				if (P == INDEX_NONE)
				{
					const FQuat Rot = O ? *O : (S.bDriven[I] ? Drv[I] : S.RefWorld[I].GetRotation());
					OutWorld[I] = FTransform(Rot, RootPos, S.RefWorld[I].GetScale3D());
					continue;
				}
				const FTransform Rebuilt = S.RefLocal[I] * OutWorld[P];
				const FQuat Rot = O ? *O : (S.bDriven[I] ? Drv[I] : Rebuilt.GetRotation());
				OutWorld[I] = FTransform(Rot, I == S.PelvisIndex ? PelvisPos : Rebuilt.GetLocation(), Rebuilt.GetScale3D());
			}
		}
	}

	bool Retarget(const FSetup& S, const TArray<FSourcePose>& Frames, double Fps, TArray<TArray<FTransform>>& OutWorld, FStats& OutStats, FString& OutError)
	{
		OutStats = FStats();
		const int32 NF = Frames.Num();
		const int32 N = S.Names.Num();
		if (NF == 0 || Fps <= 0.0 || N == 0)
		{
			OutError = FString::Printf(TEXT("nothing to retarget (%d frames at %.3f fps, %d bones)"), NF, Fps, N);
			return false;
		}
		int32 MaxSource = 0;
		for (const int32 Si : S.SourceIndex)
		{
			MaxSource = FMath::Max(MaxSource, Si);
		}
		for (const FSourcePose& F : Frames)
		{
			if (!F.ComponentSpace || F.ComponentSpace->Num() <= MaxSource)
			{
				OutError = TEXT("a proxy frame has fewer bones than the proxy reference skeleton");
				return false;
			}
		}
		auto SourceWorld = [&Frames](int32 Frame, int32 SourceBone) { return (*Frames[Frame].ComponentSpace)[SourceBone] * Frames[Frame].MeshToWorld; };

		// Contact weights per limb: planted = the proxy contact slower than the limb's threshold (frame 0 never: no velocity);
		// weight = 1 - frames-to-the-nearest-planted-frame / ramp, clamped (the probe's rule, ramp in seconds).
		const double RampFrames = FMath::Max(1.0, GRampSeconds * Fps);
		TArray<TArray<double>> Weight;
		TArray<TArray<FVector>> ContactPos;
		Weight.SetNum(S.Limbs.Num());
		ContactPos.SetNum(S.Limbs.Num());
		for (int32 L = 0; L < S.Limbs.Num(); ++L)
		{
			TArray<FVector>& Pos = ContactPos[L];
			Pos.SetNum(NF);
			for (int32 F = 0; F < NF; ++F)
			{
				Pos[F] = SourceWorld(F, S.Limbs[L].SourceContact).GetLocation();
			}
			TArray<double> Dist;
			Dist.Init(TNumericLimits<double>::Max(), NF);
			for (int32 F = 1; F < NF; ++F)
			{
				if ((Pos[F] - Pos[F - 1]).Size() * Fps < S.Limbs[L].PlantedCmS)
				{
					Dist[F] = 0.0;
				}
			}
			for (int32 F = 1; F < NF; ++F)
			{
				Dist[F] = FMath::Min(Dist[F], Dist[F - 1] + 1.0);
			}
			for (int32 F = NF - 2; F >= 0; --F)
			{
				Dist[F] = FMath::Min(Dist[F], Dist[F + 1] + 1.0);
			}
			Weight[L].SetNum(NF);
			for (int32 F = 0; F < NF; ++F)
			{
				Weight[L][F] = FMath::Clamp(1.0 - Dist[F] / RampFrames, 0.0, 1.0);
			}
		}

		OutWorld.SetNum(NF);
		TArray<FQuat> Drv;
		Drv.Init(FQuat::Identity, N);
		const int32 SRoot = S.SourceIndex[0];
		const int32 SPelvis = S.SourceIndex[S.PelvisIndex];
		TMap<int32, FQuat> Over;
		TArray<FTransform> Fk;
		for (int32 F = 0; F < NF; ++F)
		{
			for (int32 I = 0; I < N; ++I)
			{
				if (S.bDriven[I])
				{
					const FQuat Qs = (S.BasisTInv * SourceWorld(F, S.SourceIndex[I])).GetRotation();
					Drv[I] = (Qs * S.SourceRefRotInv[I] * S.AlignedRot[I]).GetNormalized();
				}
			}
			const FVector RootPos = SourceWorld(F, SRoot).GetLocation();
			const FVector H = SourceWorld(F, SPelvis).GetLocation() - RootPos;
			const FVector PelvisPos = RootPos + FVector(H.X, H.Y, H.Z * S.PelvisScale);

			Over.Reset();
			Pose(S, Drv, RootPos, PelvisPos, Over, Fk);
			for (int32 L = 0; L < S.Limbs.Num(); ++L)
			{
				const double W = Weight[L][F];
				if (W <= 0.0)
				{
					continue;
				}
				const FSetup::FLimb& Limb = S.Limbs[L];
				const FVector A = Fk[Limb.Upper].GetLocation(), B = Fk[Limb.Mid].GetLocation(), C = Fk[Limb.End].GetLocation();
				const FVector Goal = C + W * (ContactPos[L][F] - Fk[Limb.Contact].GetLocation()); // ball / hand onto the proxy's
				FQuat R1, R2;
				if (SolveTwoBone(A, B, C, Goal, R1, R2))
				{
					Over.Add(Limb.Upper, (R1 * Fk[Limb.Upper].GetRotation()).GetNormalized());
					Over.Add(Limb.Mid, (R2 * R1 * Fk[Limb.Mid].GetRotation()).GetNormalized());
					++OutStats.IkFrames[FMath::Min(L, 3)];
				}
			}
			if (Over.Num() > 0)
			{
				Pose(S, Drv, RootPos, PelvisPos, Over, OutWorld[F]);
			}
			else
			{
				OutWorld[F] = Fk;
			}
			for (int32 L = 0; L < S.Limbs.Num(); ++L)
			{
				if (Weight[L][F] >= 1.0)
				{
					OutStats.MaxContactErrCm = FMath::Max(OutStats.MaxContactErrCm, (OutWorld[F][S.Limbs[L].Contact].GetLocation() - ContactPos[L][F]).Size());
				}
			}
		}
		return true;
	}

	void WorldToLocals(const FSetup& S, const TArray<FTransform>& World, TArray<FTransform>& OutLocal)
	{
		const int32 N = World.Num();
		OutLocal.SetNum(N);
		const FTransform WcInv = S.TargetToWorld.Inverse();
		for (int32 I = 0; I < N; ++I)
		{
			const int32 P = S.Parents[I];
			OutLocal[I] = P == INDEX_NONE ? World[I] * WcInv : World[I].GetRelativeTransform(World[P]);
		}
	}

	bool RetargetCalibrated(const TheatreGenAnim::FCalibration& Cal, const TArray<TheatreGenAnim::FSourceFrame>& Frames, double Fps,
		TArray<TArray<FTransform>>& OutWorld, FString& OutError, TArray<FString>& OutLog)
	{
		const USkeletalMesh* SourceMesh = Cal.SourceMesh.Get();
		if (!SourceMesh)
		{
			OutError = TEXT("the calibrated proxy mesh is gone");
			return false;
		}
		FSkeletonRef Target;
		Target.Names = Cal.TargetBoneNames;
		Target.Parents = Cal.TargetParents;
		Target.RefLocal = Cal.TargetRefLocal;
		// The ROOT from REST, every other joint from the reference (bind). UE's reference pose root for a Z-up-cm skeleton under a
		// rotateX -90 SkelRoot lies on its back (the kit Manny's does too - Calibrate places from rest for that reason), while its
		// children's bind locals are the character's own pose. Rest root + converted children is also how every animation sample
		// plays (ConvertMatrix on each local). x_* joints: rest local == bind local (measured on Rudra / Sethji 2026-12-15).
		if (Cal.TargetRestLocal.Num() == Target.RefLocal.Num() && Target.RefLocal.Num() > 0)
		{
			OutLog.Add(FString::Printf(TEXT("  RIG RETARGET: reference root from REST (rest vs bind root %.2f deg); children from the bind pose."),
				FMath::RadiansToDegrees(Cal.TargetRestLocal[0].GetRotation().AngularDistance(Cal.TargetRefLocal[0].GetRotation()))));
			Target.RefLocal[0] = Cal.TargetRestLocal[0];
		}
		FSkeletonRef Source;
		const FReferenceSkeleton& Ref = SourceMesh->GetRefSkeleton();
		Source.RefLocal = Ref.GetRefBonePose();
		Source.Names.SetNum(Ref.GetNum());
		Source.Parents.SetNum(Ref.GetNum());
		for (int32 I = 0; I < Ref.GetNum(); ++I)
		{
			Source.Names[I] = Ref.GetBoneName(I);
			Source.Parents[I] = Ref.GetParentIndex(I);
		}
		FSetup Setup;
		if (!BuildSetup(Target, Source, Cal.TargetToWorld, Cal.BasisT, Setup, OutError, OutLog))
		{
			return false;
		}
		TArray<FSourcePose> Poses;
		Poses.SetNum(Frames.Num());
		for (int32 F = 0; F < Frames.Num(); ++F)
		{
			Poses[F].ComponentSpace = &Frames[F].ComponentSpace;
			Poses[F].MeshToWorld = Frames[F].MeshToWorld;
		}
		FStats Stats;
		if (!Retarget(Setup, Poses, Fps, OutWorld, Stats, OutError))
		{
			return false;
		}
		OutLog.Add(FString::Printf(TEXT("  RIG RETARGET: %d frames; contact IK frames ball_l %d, ball_r %d, hand_l %d, hand_r %d; worst contact miss on fully "
			"planted frames %.2f cm (an unreachable goal reads > 0)."), Frames.Num(), Stats.IkFrames[0], Stats.IkFrames[1], Stats.IkFrames[2],
			Stats.IkFrames[3], Stats.MaxContactErrCm));
		return true;
	}
}
