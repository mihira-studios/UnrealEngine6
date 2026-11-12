// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteJump.h"
#include "Blocking/TheatreShotSimCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  2026-11-11 VAULT-THEN-DROP (lead: "do the vault then drop now; this is unacceptable"): a vault / hurdle over a far side LOWER than
 *  its take-off hands the root, at the clip's hand-back C, to the jump's fall (TheatreRouteJump::PlanVaultDrop). PURE - no world, no clip.
 *    Theatre.Route.Jump.VaultDrop.Trigger              the 45 cm boundary both sides; mantle / climb and a higher far side never trigger
 *    Theatre.Route.Jump.VaultDrop.CrossingTrigger      the crossing's own take-off / flat landing feed the trigger (level vault: not)
 *    Theatre.Route.Jump.VaultDrop.SeededArc            C, the seed (vh AND vz) -> the arc, N, the landing, the piece time
 *    Theatre.Route.Jump.VaultDrop.Refusals             NO_ROOM_TO_LAND (no ground / another level), VAULT_DROP_NO_SPEED, JUMP_ARC_BLOCKED
 *    Theatre.Route.Jump.VaultDrop.NotAVaultDropIsUntouched   a level / higher far side: the default result, bit for bit
 *    Theatre.Route.Jump.VaultDrop.Fingerprint          ";vaultdrop=" only with a vault-then-drop, LAST (after ";fall="), a CODE key
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Jump.VaultDrop; Quit"
 */

#define ROUTE_VAULT_DROP_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Jump.VaultDrop." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob.
	constexpr double GVaultDropTestDt = 1.0 / 72.0;

	/** Take-off floor Z 0 for X < 500 (the obstacle is X 485-515, its top at 100 inside it), the far floor at FarZ from X 515 on, no
	 *  ground at all for X >= HoleFromX. */
	TheatreRouteCrossing::FGroundQuery VaultDropTestGround(double FarZ, double HoleFromX = 1e9)
	{
		return [FarZ, HoleFromX](const FVector& P) -> TOptional<double>
		{
			if (P.X >= HoleFromX)
			{
				return TOptional<double>();
			}
			if (P.X >= 485.0 && P.X <= 515.0 && FMath::Abs(P.Y) <= 60.0)
			{
				return 100.0;
			}
			return P.X > 515.0 ? FarZ : 0.0;
		};
	}

	/** The walk vault's numbers on paper: take-off 120 cm before the face, lands 150 cm past the front ledge (C at X 635), the clip hands
	 *  back after 1.1 s moving 200 cm/s forward and 50 cm/s DOWN. The far floor 150 cm below the take-off. */
	TheatreRouteJump::FVaultDropInput VaultDropTestInput(double FarZ = -150.0)
	{
		TheatreRouteJump::FVaultDropInput In;
		In.Class = TheatreRouteCrossing::ETraversalClass::Vault;
		In.TakeOff = FVector(365.0, 0.0, 0.0);
		In.FlatLanding = FVector(635.0, 0.0, FarZ);
		In.Direction = FVector(1.0, 0.0, 0.0);
		In.HandBackHorizontalSpeedCmS = 200.0;
		In.HandBackVerticalSpeedCmS = -50.0;
		In.ClipSecondsToHandBack = 1.1;
		In.GroundAt = VaultDropTestGround(FarZ);
		In.ObstacleName = TEXT("/world/sc_02/prp/wall_1");
		In.ClipName = TEXT("/Test/Vault.Vault");
		In.Dt = GVaultDropTestDt;
		In.GravityCmS2 = TheatreRouteJump::GGravityCmS2;
		return In;
	}
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropTriggerTest, "Trigger")
bool FRouteVaultDropTriggerTest::RunTest(const FString&)
{
	namespace RC = TheatreRouteCrossing;
	namespace RJ = TheatreRouteJump;
	TestEqual(TEXT("the trigger is the detector's step"), RJ::GVaultDropMinCm, 45.0);
	// The boundary: exactly 45 cm below is a step (as today); a hair more is a vault-then-drop.
	TestFalse(TEXT("45 cm below: not"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 0.0, -45.0));
	TestTrue(TEXT("45.01 cm below: yes"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 0.0, -45.01));
	TestFalse(TEXT("44.99 cm below: not"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 0.0, -44.99));
	TestTrue(TEXT("from a raised take-off too (relative)"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 200.0, 154.0));
	TestFalse(TEXT("... and 45 cm from it is still a step"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 200.0, 155.0));
	TestTrue(TEXT("a hurdle triggers"), RJ::IsVaultThenDrop(RC::ETraversalClass::Hurdle, 0.0, -150.0));
	TestFalse(TEXT("a mantle never (it ends on the top)"), RJ::IsVaultThenDrop(RC::ETraversalClass::Mantle, 0.0, -150.0));
	TestFalse(TEXT("a climb never"), RJ::IsVaultThenDrop(RC::ETraversalClass::Climb, 0.0, -150.0));
	TestFalse(TEXT("a level far side: not"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 0.0, 0.0));
	TestFalse(TEXT("a HIGHER far side: not"), RJ::IsVaultThenDrop(RC::ETraversalClass::Vault, 0.0, 80.0));
	return true;
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropCrossingTriggerTest, "CrossingTrigger")
bool FRouteVaultDropCrossingTriggerTest::RunTest(const FString&)
{
	// The crossing (unchanged) places the take-off and the FLAT landing; the trigger reads their Z. The spike's vault box (30 deep, 100
	// tall, near face X 485), the clip landing 150 cm past the front ledge (X 635).
	namespace RC = TheatreRouteCrossing;
	namespace RJ = TheatreRouteJump;
	RC::FCrossingInput In;
	In.Prev = FVector(0, 0, 0);
	In.Mark = FVector(500, 0, 100);
	In.Next = FVector(1000, 0, 0);
	In.Kind = RC::EEventKind::Vault;
	In.Obstacle.BoxToWorld = FTransform(FVector(500, 0, 50));
	In.Obstacle.HalfExtentCm = FVector(15, 60, 50);
	In.AgentRadiusCm = 34.0;
	RC::FTraversalClipGeometry Clip;
	Clip.TakeOffToLedgeCm = 120.0;
	Clip.LandingFromLedgeCm = 150.0;
	Clip.MinHeightCm = 50.0;
	Clip.MaxHeightCm = 120.0;
	Clip.MaxClearDepthCm = 60.0;
	for (const double FarZ : { 0.0, -45.0, -45.5, -150.0 })
	{
		In.GroundZAt = VaultDropTestGround(FarZ);
		const RC::FCrossingResult R = RC::PlaceTakeOffAndLanding(In, RC::ResolveCrossingGeometry(In), Clip);
		TestTrue(*FString::Printf(TEXT("far floor %.1f: the crossing itself is valid, as before"), FarZ), R.bValid);
		TestEqual(*FString::Printf(TEXT("far floor %.1f: the flat landing is on it"), FarZ), R.Landing.Z, FarZ);
		TestEqual(*FString::Printf(TEXT("far floor %.1f: the take-off on the near floor"), FarZ), R.TakeOff.Z, 0.0);
		TestTrue(*FString::Printf(TEXT("far floor %.1f: the trigger"), FarZ), RJ::IsVaultThenDrop(R.Geometry.Class, R.TakeOff.Z, R.Landing.Z) == (FarZ < -45.0));
	}
	return true;
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropSeededArcTest, "SeededArc")
bool FRouteVaultDropSeededArcTest::RunTest(const FString&)
{
	namespace RJ = TheatreRouteJump;
	const RJ::FVaultDropInput In = VaultDropTestInput();
	const RJ::FVaultDropResult R = RJ::PlanVaultDrop(In);
	TestTrue(TEXT("a vault-then-drop"), R.bVaultDrop);
	TestTrue(TEXT("valid"), R.bValid);
	// C = the flat landing's XY at the take-off's height (the frame the clip's root is back at its starting height).
	TestTrue(TEXT("C"), R.HandOff.Equals(FVector(635.0, 0.0, 0.0), 1e-12));
	TestEqual(TEXT("the far floor"), R.FarFloorZ, -150.0);
	// The descending root with the seed's vz (NOT 0): T0 = (vz + sqrt(vz^2 + 2 g h)) / g.
	const double G = RJ::GGravityCmS2;
	const double T0 = (-50.0 + FMath::Sqrt(50.0 * 50.0 + 2.0 * G * 150.0)) / G;
	const int32 N = FMath::Max(1, FMath::RoundToInt32(T0 / GVaultDropTestDt));
	TestEqual(TEXT("N = round(T0 / dt)"), R.Plan.Steps, N);
	TestTrue(TEXT("a downward seed lands sooner than a step-off (vz 0)"), T0 < FMath::Sqrt(2.0 * 150.0 / G));
	TestTrue(TEXT("the landing: C + dir x vh x T0, on the far floor"), R.Landing.Equals(FVector(635.0 + 200.0 * T0, 0.0, -150.0), 1e-9));
	TestTrue(TEXT("step 0 is C"), RJ::FeetAtStep(R.Plan, 0).Equals(R.HandOff, 1e-12));
	TestTrue(TEXT("step N is the landing (residue only)"), FVector::Dist(RJ::FeetAtStep(R.Plan, R.Plan.Steps), R.Landing) < 1e-9);
	// The solved launch is the seed up to the step quantisation (|N dt - T0| <= dt / 2).
	const double T = N * GVaultDropTestDt;
	TestTrue(TEXT("solved vh = the seed's distance over N dt"), FMath::IsNearlyEqual(R.Plan.HorizontalSpeedCmS, 200.0 * T0 / T, 1e-9));
	TestTrue(TEXT("solved vh within half a step of the seed"), FMath::Abs(R.Plan.HorizontalSpeedCmS - 200.0) <= 200.0 * (0.5 * GVaultDropTestDt) / T + 1e-9);
	TestTrue(TEXT("solved vz = (dz + g T^2 / 2) / T"), FMath::IsNearlyEqual(R.Plan.Arc.VerticalVelocity, (-150.0 + 0.5 * G * T * T) / T, 1e-9));
	TestTrue(TEXT("solved vz is the seed's sign and size (within 15 cm/s at this step)"), FMath::Abs(R.Plan.Arc.VerticalVelocity - (-50.0)) < 15.0);
	TestEqual(TEXT("the seed is kept as measured"), R.SeedVerticalSpeedCmS, -50.0);
	TestEqual(TEXT("the clip part in whole steps: round(1.1 x 72)"), R.ClipSteps, 79);
	TestTrue(TEXT("the piece = clip steps + fall steps"), FMath::IsNearlyEqual(RJ::VaultDropPieceSeconds(R), (79 + N) * GVaultDropTestDt, 1e-12));
	TestTrue(TEXT("the drop"), FMath::IsNearlyEqual(R.DropCm, 150.0, 1e-9));
	TestTrue(TEXT("the carry"), FMath::IsNearlyEqual(R.CarryCm, 200.0 * T0, 1e-9));
	TestTrue(TEXT("the card says it in plain words"), R.Description.Contains(TEXT("vaults over /world/sc_02/prp/wall_1, drops 150 cm")));
	TestTrue(TEXT("... first among its warnings"), R.Warnings.Num() >= 1 && R.Warnings[0] == R.Description);
	TestFalse(TEXT("150 cm is not a heavy landing"), R.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("heavy landing")); }));
	TestEqual(TEXT("fingerprint"), RJ::VaultDropFingerprint(R), FString::Printf(TEXT("drop:150,clip:79,n:%d,vh:200,vz:-50"), N));
	// Deterministic: the same inputs place every step at bit-identical points.
	const RJ::FVaultDropResult Again = RJ::PlanVaultDrop(In);
	bool bSame = Again.Plan.Steps == R.Plan.Steps;
	for (int32 K = 0; K <= R.Plan.Steps && bSame; ++K)
	{
		const FVector A = RJ::FeetAtStep(R.Plan, K), B = RJ::FeetAtStep(Again.Plan, K);
		bSame = A.X == B.X && A.Y == B.Y && A.Z == B.Z;
	}
	TestTrue(TEXT("bit-identical re-plan"), bSame);

	// A deep drop: the heavy-landing line (the jump's GHeavyDropCm) applies.
	const RJ::FVaultDropResult Deep = RJ::PlanVaultDrop(VaultDropTestInput(-300.0));
	TestTrue(TEXT("deep: valid"), Deep.bValid);
	TestTrue(TEXT("deep: a heavy landing"), Deep.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("a 300 cm drop - a heavy landing")); }));

	// The next mark short of the fall's landing: amber.
	RJ::FVaultDropInput Short = VaultDropTestInput();
	Short.Next = FVector(700.0, 0.0, -150.0);
	const RJ::FVaultDropResult ShortR = RJ::PlanVaultDrop(Short);
	TestTrue(TEXT("next mark short: still valid"), ShortR.bValid);
	TestTrue(TEXT("next mark short: said"), ShortR.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("short of where the fall lands")); }));
	return true;
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropRefusalsTest, "Refusals")
bool FRouteVaultDropRefusalsTest::RunTest(const FString&)
{
	namespace RC = TheatreRouteCrossing;
	namespace RJ = TheatreRouteJump;
	// No ground where the fall carries the character.
	RJ::FVaultDropInput Hole = VaultDropTestInput();
	Hole.GroundAt = VaultDropTestGround(-150.0, /*HoleFromX=*/700.0);
	const RJ::FVaultDropResult HoleR = RJ::PlanVaultDrop(Hole);
	TestTrue(TEXT("no ground: still a vault-then-drop"), HoleR.bVaultDrop);
	TestFalse(TEXT("no ground: refused"), HoleR.bValid);
	TestEqual(TEXT("no ground: the crossing's code"), HoleR.Code, FString(RC::Codes::NoRoomToLand));
	TestTrue(TEXT("no ground: says why"), HoleR.Reason.Contains(TEXT("no stage ground")));

	// Ground there, but on another level than the floor it falls toward (>= 45 cm off).
	RJ::FVaultDropInput Ledge = VaultDropTestInput();
	Ledge.GroundAt = [](const FVector& P) -> TOptional<double> { return P.X >= 700.0 ? TOptional<double>(-100.0) : TOptional<double>(P.X > 515.0 ? -150.0 : 0.0); };
	const RJ::FVaultDropResult LedgeR = RJ::PlanVaultDrop(Ledge);
	TestFalse(TEXT("another level: refused"), LedgeR.bValid);
	TestEqual(TEXT("another level: NO_ROOM_TO_LAND"), LedgeR.Code, FString(RC::Codes::NoRoomToLand));

	// No speed along the crossing: nothing carries the character off the far side.
	RJ::FVaultDropInput Still = VaultDropTestInput();
	Still.HandBackHorizontalSpeedCmS = 0.5;
	const RJ::FVaultDropResult StillR = RJ::PlanVaultDrop(Still);
	TestFalse(TEXT("no speed: refused"), StillR.bValid);
	TestEqual(TEXT("no speed: its own code"), StillR.Code, FString(RJ::Codes::VaultDropNoSpeed));

	// The arc swept: blocked = JUMP_ARC_BLOCKED (the jump's code), clear / unset = passes.
	RJ::FVaultDropResult Blocked = RJ::PlanVaultDrop(VaultDropTestInput());
	TestTrue(TEXT("planned"), Blocked.bValid);
	TestTrue(TEXT("an unset sweep passes"), RJ::SweepVaultDrop(Blocked, RJ::FArcSweep()) && Blocked.bValid);
	TestTrue(TEXT("a clear sweep passes"), RJ::SweepVaultDrop(Blocked, [](const FVector&, const FVector&) { return FString(); }) && Blocked.bValid);
	TestFalse(TEXT("a hit refuses"), RJ::SweepVaultDrop(Blocked, [](const FVector&, const FVector& To) { return To.X > 700.0 ? FString(TEXT("/world/sc_02/prp/crate_2")) : FString(); }));
	TestFalse(TEXT("blocked: invalid"), Blocked.bValid);
	TestEqual(TEXT("blocked: the jump's code"), Blocked.Code, FString(RJ::Codes::JumpArcBlocked));
	TestTrue(TEXT("blocked: names what"), Blocked.Reason.Contains(TEXT("crate_2")));
	return true;
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropUntouchedTest, "NotAVaultDropIsUntouched")
bool FRouteVaultDropUntouchedTest::RunTest(const FString&)
{
	// A level / higher / 45 cm-lower far side, a mantle: PlanVaultDrop returns the DEFAULT result - the planner's ApplyVaultDrop then
	// leaves the resolved traversal exactly as it was (no landing, exit speed, piece time or decision change).
	namespace RC = TheatreRouteCrossing;
	namespace RJ = TheatreRouteJump;
	for (const double FarZ : { 0.0, 30.0, -45.0 })
	{
		const RJ::FVaultDropResult R = RJ::PlanVaultDrop(VaultDropTestInput(FarZ));
		TestFalse(*FString::Printf(TEXT("far floor %.0f: not a vault-then-drop"), FarZ), R.bVaultDrop);
		TestFalse(*FString::Printf(TEXT("far floor %.0f: nothing planned"), FarZ), R.bValid || R.Plan.Steps != 0 || R.ClipSteps != 0 || !R.Warnings.IsEmpty()
			|| !R.Code.IsEmpty() || !R.Landing.IsZero() || !R.HandOff.IsZero());
		TestTrue(*FString::Printf(TEXT("far floor %.0f: no fingerprint"), FarZ), RJ::VaultDropFingerprint(R).IsEmpty());
	}
	RJ::FVaultDropInput Mantle = VaultDropTestInput();
	Mantle.Class = RC::ETraversalClass::Mantle;
	TestFalse(TEXT("a mantle: never"), RJ::PlanVaultDrop(Mantle).bVaultDrop);
	return true;
}

ROUTE_VAULT_DROP_TEST(FRouteVaultDropFingerprintTest, "Fingerprint")
bool FRouteVaultDropFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=x;route=y;traversal:m002=stored|vault|/w|/c|rise=100|used");
	const FString Want = Base + TEXT(";vaultdrop=") + TheatreShotSim::GRouteVaultDropCodeVersion;
	TestEqual(TEXT("the version"), FString(TheatreShotSim::GRouteVaultDropCodeVersion), FString(TEXT("route-vaultdrop/1 2026-11-11")));
	TestEqual(TEXT("without a vault-then-drop: byte-identical"), TheatreGenAnim::WithRouteVaultDropPart(Base, false), Base);
	const FString Drop = TheatreGenAnim::WithRouteVaultDropPart(Base, true);
	TestEqual(TEXT("with one: appended LAST"), Drop, Want);
	TestTrue(TEXT("has-vaultdrop reads it"), TheatreGenAnim::RouteFingerprintHasVaultDrop(Drop) && !TheatreGenAnim::RouteFingerprintHasVaultDrop(Base));
	// The decision segment "|vaultdrop=" is NOT the fingerprint part (";vaultdrop=").
	const FString DecisionOnly = Base + TEXT("|vaultdrop=drop:150,clip:79,n:23,vh:200,vz:-50");
	TestFalse(TEXT("a decision's segment is not the part"), TheatreGenAnim::RouteFingerprintHasVaultDrop(DecisionOnly));

	// The fall part's order is kept: the fall, then the vault-then-drop.
	const FString Fall = TheatreGenAnim::WithRouteFallPart(Base, true);
	const FString Both = TheatreGenAnim::WithRouteVaultDropPart(Fall, true);
	TestTrue(TEXT("fall + vaultdrop: vaultdrop LAST, after the fall"), Both.StartsWith(Fall) && Both.EndsWith(FString(TEXT(";vaultdrop=")) + TheatreShotSim::GRouteVaultDropCodeVersion));
	TestEqual(TEXT("fall only: byte-identical"), TheatreGenAnim::WithRouteVaultDropPart(Fall, false), Fall);
	TestFalse(TEXT("a vault-then-drop is not a fall"), TheatreGenAnim::RouteFingerprintHasFall(Drop));
	TestFalse(TEXT("a fall is not a vault-then-drop"), TheatreGenAnim::RouteFingerprintHasVaultDrop(Fall));

	// "vaultdrop" is a CODE key: a bump / a record without it reads BAKE CODE CHANGED; a take without it never drifts on it.
	const TheatreGenAnim::FSolverDrift Bump = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";vaultdrop=route-vaultdrop/0"), Drop);
	TestTrue(TEXT("vaultdrop is a CODE key"), Bump.bDrift && Bump.bBakeCodeChanged);
	const TheatreGenAnim::FSolverDrift Added = TheatreGenAnim::CompareSolverFingerprints(Base, Drop);
	TestTrue(TEXT("a record without the part reads BAKE CODE CHANGED"), Added.bDrift && Added.bBakeCodeChanged);
	TestFalse(TEXT("same: no drift"), TheatreGenAnim::CompareSolverFingerprints(Drop, Drop).bDrift);
	TestFalse(TEXT("none either side: no drift"), TheatreGenAnim::CompareSolverFingerprints(Base, TheatreGenAnim::WithRouteVaultDropPart(Base, false)).bDrift);
	// The projection appends the part only when the record carries it.
	TestEqual(TEXT("projection without"), TheatreGenAnim::WithRouteVaultDropPart(Base, TheatreGenAnim::RouteFingerprintHasVaultDrop(Base)), Base);
	TestEqual(TEXT("projection with"), TheatreGenAnim::WithRouteVaultDropPart(Base, TheatreGenAnim::RouteFingerprintHasVaultDrop(Drop)), Drop);
	return true;
}

#undef ROUTE_VAULT_DROP_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
