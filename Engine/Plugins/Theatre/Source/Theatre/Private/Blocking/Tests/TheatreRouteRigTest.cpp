// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteRigRetarget.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  B5 (2026-12-14): the converted-character retarget (TheatreRouteRig), pure - a toy Manny-named skeleton, no world:
 *    Theatre.Route.Rig.SameSkeleton       target == proxy: every driven bone lands exactly on the proxy's (FK is the identity).
 *    Theatre.Route.Rig.BasisChange        the same, with the generated mesh's Z-up-cm basis (T = 90 deg about X, x100; W_c = T^-1):
 *                                         positions exactly the proxy's, rotations T^-1 * the proxy's.
 *    Theatre.Route.Rig.LongerCharacter    a character 10 % longer everywhere, standing still: planted balls / hands reach the proxy's
 *                                         (two-bone IK), an x_* joint stays at its reference offset from its parent.
 *    Theatre.Route.Rig.LyingRefused       a reference pose on its back (a skeleton in another convention) is refused.
 *    Theatre.Route.Rig.FadeIsTimeBased    the IK weight ramps over GRampSeconds of frames either side of a planted run.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Rig; Quit"
 */

namespace
{
	using namespace TheatreRouteRig;

	struct FToyBone { const TCHAR* Name; const TCHAR* Parent; FVector T; };

	/** Manny-named toy: Z up, +Y forward, left = +X. Proxy and character share names; only the character has x_ring_l. */
	FSkeletonRef MakeToy(double Scale, bool bWithExtra)
	{
		static const FToyBone Bones[] = {
			{ TEXT("root"), nullptr, FVector::ZeroVector },
			{ TEXT("pelvis"), TEXT("root"), FVector(0, 0, 95) },
			{ TEXT("spine_01"), TEXT("pelvis"), FVector(0, 0, 10) },
			{ TEXT("spine_05"), TEXT("spine_01"), FVector(0, 0, 30) },
			{ TEXT("neck_01"), TEXT("spine_05"), FVector(0, 0, 15) },
			{ TEXT("head"), TEXT("neck_01"), FVector(0, 0, 10) },
			{ TEXT("clavicle_l"), TEXT("spine_05"), FVector(10, 0, 10) },
			{ TEXT("upperarm_l"), TEXT("clavicle_l"), FVector(10, 0, 0) },
			{ TEXT("upperarm_twist_01_l"), TEXT("upperarm_l"), FVector(10, 0, 0) },
			{ TEXT("lowerarm_l"), TEXT("upperarm_l"), FVector(28, 0, 0) },
			{ TEXT("hand_l"), TEXT("lowerarm_l"), FVector(26, 0, 0) },
			{ TEXT("clavicle_r"), TEXT("spine_05"), FVector(-10, 0, 10) },
			{ TEXT("upperarm_r"), TEXT("clavicle_r"), FVector(-10, 0, 0) },
			{ TEXT("lowerarm_r"), TEXT("upperarm_r"), FVector(-28, 0, 0) },
			{ TEXT("hand_r"), TEXT("lowerarm_r"), FVector(-26, 0, 0) },
			{ TEXT("thigh_l"), TEXT("pelvis"), FVector(10, 0, -5) },
			{ TEXT("calf_l"), TEXT("thigh_l"), FVector(0, 0, -42) },
			{ TEXT("foot_l"), TEXT("calf_l"), FVector(0, 0, -40) },
			{ TEXT("ball_l"), TEXT("foot_l"), FVector(0, 12, -6) },
			{ TEXT("thigh_r"), TEXT("pelvis"), FVector(-10, 0, -5) },
			{ TEXT("calf_r"), TEXT("thigh_r"), FVector(0, 0, -42) },
			{ TEXT("foot_r"), TEXT("calf_r"), FVector(0, 0, -40) },
			{ TEXT("ball_r"), TEXT("foot_r"), FVector(0, 12, -6) },
		};
		FSkeletonRef S;
		for (const FToyBone& B : Bones)
		{
			S.Names.Add(B.Name);
			S.Parents.Add(B.Parent ? S.Names.IndexOfByKey(FName(B.Parent)) : INDEX_NONE);
			S.RefLocal.Add(FTransform(FQuat::Identity, B.T * Scale));
		}
		if (bWithExtra)
		{
			S.Names.Add(TEXT("x_ring_l"));
			S.Parents.Add(S.Names.IndexOfByKey(FName(TEXT("hand_l"))));
			S.RefLocal.Add(FTransform(FRotator(10, 20, 30).Quaternion(), FVector(5, 2, 0) * Scale));
		}
		return S;
	}

	void ToCS(const TArray<FTransform>& Local, const TArray<int32>& Parents, TArray<FTransform>& Out)
	{
		Out.SetNum(Local.Num());
		for (int32 I = 0; I < Local.Num(); ++I)
		{
			Out[I] = Parents[I] == INDEX_NONE ? Local[I] : Local[I] * Out[Parents[I]];
		}
	}

	/** Proxy pose for frame F: the reference with deterministic rotations (bent knees / elbows when bStill, else varying per frame). */
	TArray<FTransform> ProxyCS(const FSkeletonRef& Src, int32 F, bool bStill)
	{
		TArray<FTransform> Local = Src.RefLocal;
		for (int32 I = 1; I < Local.Num(); ++I)
		{
			const FString N = Src.Names[I].ToString();
			const double Phase = bStill ? 0.0 : 0.37 * F + 0.11 * I;
			FRotator R(8.0 * FMath::Sin(Phase), 6.0 * FMath::Cos(1.3 * Phase), 5.0 * FMath::Sin(0.7 * Phase + 1.0));
			if (N.StartsWith(TEXT("thigh")))
			{
				R.Roll += 25.0;
			}
			if (N.StartsWith(TEXT("calf")) || N.StartsWith(TEXT("lowerarm")))
			{
				R.Roll -= 45.0;
				R.Yaw += N.StartsWith(TEXT("lowerarm")) ? 30.0 : 0.0;
			}
			Local[I].SetRotation(Local[I].GetRotation() * R.Quaternion());
		}
		TArray<FTransform> CS;
		ToCS(Local, Src.Parents, CS);
		return CS;
	}

	double AngleDeg(const FQuat& A, const FQuat& B)
	{
		return FMath::RadiansToDegrees(A.GetNormalized().AngularDistance(B.GetNormalized()));
	}

	struct FRun
	{
		FSetup Setup;
		TArray<TArray<FTransform>> ProxyCSFrames;
		TArray<FTransform> MeshToWorld;
		TArray<TArray<FTransform>> World;
		FStats Stats;
	};

	bool RunToy(FAutomationTestBase& Test, const FSkeletonRef& Target, const FSkeletonRef& Source, const FTransform& Wc, const FTransform& T,
		int32 NumFrames, bool bStill, FRun& Out)
	{
		FString Error;
		TArray<FString> Log;
		if (!BuildSetup(Target, Source, Wc, T, Out.Setup, Error, Log))
		{
			Test.AddError(FString::Printf(TEXT("BuildSetup refused: %s"), *Error));
			return false;
		}
		TArray<FSourcePose> Poses;
		Out.ProxyCSFrames.SetNum(NumFrames);
		Out.MeshToWorld.SetNum(NumFrames);
		for (int32 F = 0; F < NumFrames; ++F)
		{
			Out.ProxyCSFrames[F] = ProxyCS(Source, F, bStill);
			Out.MeshToWorld[F] = FTransform(FRotator(0, 30, 0), FVector(120, -40, 15) + (bStill ? FVector::ZeroVector : FVector(0, 7.0 * F, 0)));
		}
		for (int32 F = 0; F < NumFrames; ++F)
		{
			FSourcePose P;
			P.ComponentSpace = &Out.ProxyCSFrames[F];
			P.MeshToWorld = Out.MeshToWorld[F];
			Poses.Add(P);
		}
		if (!Retarget(Out.Setup, Poses, 24.0, Out.World, Out.Stats, Error))
		{
			Test.AddError(FString::Printf(TEXT("Retarget refused: %s"), *Error));
			return false;
		}
		return true;
	}

	/** Every driven bone: position == the proxy's, rotation == (T^-1 * proxy world).rot. */
	void ExpectOnProxy(FAutomationTestBase& Test, const FRun& Run, const FSkeletonRef& Source, const FTransform& TInv)
	{
		double MaxCm = 0.0, MaxDeg = 0.0;
		for (int32 F = 0; F < Run.World.Num(); ++F)
		{
			for (int32 I = 0; I < Run.Setup.Names.Num(); ++I)
			{
				if (!Run.Setup.bDriven[I])
				{
					continue;
				}
				const FTransform Sw = Run.ProxyCSFrames[F][Run.Setup.SourceIndex[I]] * Run.MeshToWorld[F];
				MaxCm = FMath::Max(MaxCm, (Run.World[F][I].GetLocation() - Sw.GetLocation()).Size());
				MaxDeg = FMath::Max(MaxDeg, AngleDeg(Run.World[F][I].GetRotation(), (TInv * Sw).GetRotation()));
			}
		}
		Test.TestTrue(FString::Printf(TEXT("driven positions on the proxy's (max %.6f cm)"), MaxCm), MaxCm < 1e-3);
		Test.TestTrue(FString::Printf(TEXT("driven rotations the proxy's (max %.6f deg)"), MaxDeg), MaxDeg < 1e-3);
	}
}

#define THEATRE_RIG_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

THEATRE_RIG_TEST(FTheatreRouteRigSameSkeletonTest, "Theatre.Route.Rig.SameSkeleton")
bool FTheatreRouteRigSameSkeletonTest::RunTest(const FString&)
{
	const FSkeletonRef Source = MakeToy(1.0, false);
	const FSkeletonRef Target = MakeToy(1.0, true);
	FRun Run;
	if (!RunToy(*this, Target, Source, FTransform::Identity, FTransform::Identity, 12, false, Run))
	{
		return false;
	}
	TestEqual(TEXT("pelvis scale 1"), Run.Setup.PelvisScale, 1.0, 1e-9);
	TestFalse(TEXT("x_ring_l is rebuilt, not driven"), Run.Setup.bDriven[Target.Names.IndexOfByKey(FName(TEXT("x_ring_l")))]);
	TestFalse(TEXT("a twist is rebuilt, not driven"), Run.Setup.bDriven[Target.Names.IndexOfByKey(FName(TEXT("upperarm_twist_01_l")))]);
	ExpectOnProxy(*this, Run, Source, FTransform::Identity);
	return true;
}

THEATRE_RIG_TEST(FTheatreRouteRigBasisChangeTest, "Theatre.Route.Rig.BasisChange")
bool FTheatreRouteRigBasisChangeTest::RunTest(const FString&)
{
	// The generated mesh's convention (TheatreGenAnimCacheWriter: Phi(X) = T^-1 * X * T, W_c's scale = T^-1's): its reference locals
	// are the proxy's conjugated by T, placed by W_c = T^-1 so the start placement is identity.
	const FTransform T(FQuat(FVector::XAxisVector, UE_DOUBLE_HALF_PI), FVector::ZeroVector, FVector(100.0));
	const FTransform TInv = T.Inverse();
	const FSkeletonRef Source = MakeToy(1.0, false);
	FSkeletonRef Target = MakeToy(1.0, true);
	for (FTransform& L : Target.RefLocal)
	{
		L = TInv * L * T;
	}
	FRun Run;
	if (!RunToy(*this, Target, Source, TInv, T, 12, false, Run))
	{
		return false;
	}
	ExpectOnProxy(*this, Run, Source, TInv);

	// WorldToLocals rebuilds the target locals: the reference pose round-trips exactly.
	TArray<FTransform> RefCS, Local;
	ToCS(Target.RefLocal, Target.Parents, RefCS);
	TArray<FTransform> RefWorld;
	for (const FTransform& C : RefCS)
	{
		RefWorld.Add(C * TInv);
	}
	WorldToLocals(Run.Setup, RefWorld, Local);
	double MaxErr = 0.0;
	for (int32 I = 0; I < Local.Num(); ++I)
	{
		MaxErr = FMath::Max(MaxErr, (Local[I].GetLocation() - Target.RefLocal[I].GetLocation()).Size());
		MaxErr = FMath::Max(MaxErr, AngleDeg(Local[I].GetRotation(), Target.RefLocal[I].GetRotation()));
	}
	TestTrue(FString::Printf(TEXT("WorldToLocals round-trips the reference (max %.6f)"), MaxErr), MaxErr < 1e-3);
	return true;
}

THEATRE_RIG_TEST(FTheatreRouteRigLongerCharacterTest, "Theatre.Route.Rig.LongerCharacter")
bool FTheatreRouteRigLongerCharacterTest::RunTest(const FString&)
{
	const FSkeletonRef Source = MakeToy(1.0, false);
	const FSkeletonRef Target = MakeToy(1.1, true);
	FRun Run;
	if (!RunToy(*this, Target, Source, FTransform::Identity, FTransform::Identity, 10, /*bStill=*/true, Run))
	{
		return false;
	}
	TestEqual(TEXT("pelvis scale 1.1"), Run.Setup.PelvisScale, 1.1, 1e-6);
	TestEqual(TEXT("four contact limbs"), Run.Setup.Limbs.Num(), 4);
	// Standing still: every frame after the first is planted (frame 0 has no velocity), so the contacts are on the proxy's.
	double MaxMiss = 0.0;
	for (int32 F = 1; F < Run.World.Num(); ++F)
	{
		for (const FSetup::FLimb& L : Run.Setup.Limbs)
		{
			const FTransform Sw = Run.ProxyCSFrames[F][L.SourceContact] * Run.MeshToWorld[F];
			MaxMiss = FMath::Max(MaxMiss, (Run.World[F][L.Contact].GetLocation() - Sw.GetLocation()).Size());
		}
	}
	TestTrue(FString::Printf(TEXT("planted contacts on the proxy's (max miss %.4f cm)"), MaxMiss), MaxMiss < 0.05);
	TestTrue(FString::Printf(TEXT("stats agree (%.4f cm)"), Run.Stats.MaxContactErrCm), Run.Stats.MaxContactErrCm < 0.05);
	// An x_* joint follows its parent at its reference local, IK or not.
	const int32 X = Target.Names.IndexOfByKey(FName(TEXT("x_ring_l")));
	const int32 P = Target.Parents[X];
	double MaxX = 0.0;
	for (const TArray<FTransform>& W : Run.World)
	{
		const FTransform Want = Target.RefLocal[X] * W[P];
		MaxX = FMath::Max(MaxX, (W[X].GetLocation() - Want.GetLocation()).Size() + AngleDeg(W[X].GetRotation(), Want.GetRotation()));
	}
	TestTrue(FString::Printf(TEXT("x_ring_l rides its hand (max %.6f)"), MaxX), MaxX < 1e-4);
	return true;
}

THEATRE_RIG_TEST(FTheatreRouteRigLyingRefusedTest, "Theatre.Route.Rig.LyingRefused")
bool FTheatreRouteRigLyingRefusedTest::RunTest(const FString&)
{
	const FSkeletonRef Source = MakeToy(1.0, false);
	FSkeletonRef Target = MakeToy(1.0, true);
	Target.RefLocal[0].SetRotation(FQuat(FVector::XAxisVector, -UE_DOUBLE_HALF_PI)); // lying on its back
	FSetup Setup;
	FString Error;
	TArray<FString> Log;
	TestFalse(TEXT("refused"), BuildSetup(Target, Source, FTransform::Identity, FTransform::Identity, Setup, Error, Log));
	TestTrue(FString::Printf(TEXT("says why: %s"), *Error), Error.Contains(TEXT("not standing")));
	return true;
}

THEATRE_RIG_TEST(FTheatreRouteRigFadeTest, "Theatre.Route.Rig.FadeIsTimeBased")
bool FTheatreRouteRigFadeTest::RunTest(const FString&)
{
	// A still proxy at 24 fps: planted from frame 1, so the first frame's weight is 1 - 1 / (0.25 * 24) and it still gets IK.
	const FSkeletonRef Source = MakeToy(1.0, false);
	const FSkeletonRef Target = MakeToy(1.1, true);
	FRun Run;
	if (!RunToy(*this, Target, Source, FTransform::Identity, FTransform::Identity, 8, true, Run))
	{
		return false;
	}
	for (int32 L = 0; L < 4; ++L)
	{
		TestEqual(FString::Printf(TEXT("limb %d: every frame has IK (frame 0 faded in)"), L), Run.Stats.IkFrames[L], 8);
	}
	const FSetup::FLimb& Ball = Run.Setup.Limbs[0];
	const FTransform Sw0 = Run.ProxyCSFrames[0][Ball.SourceContact] * Run.MeshToWorld[0];
	const double Miss0 = (Run.World[0][Ball.Contact].GetLocation() - Sw0.GetLocation()).Size();
	TestTrue(FString::Printf(TEXT("frame 0 only part way (miss %.4f cm > 0)"), Miss0), Miss0 > 1e-3);
	return true;
}

#undef THEATRE_RIG_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
