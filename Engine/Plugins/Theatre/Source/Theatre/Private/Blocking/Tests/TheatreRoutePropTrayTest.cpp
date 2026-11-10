// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreMarkStyle.h"
#include "Blocking/TheatreRoutePropTray.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TPair<FString, FString> PropTrayPair(const TCHAR* A, const TCHAR* B)
	{
		return TPair<FString, FString>(FString(A), FString(B));
	}
}

/**
 *  PURE tests for the prop tab's take-level controls (doc 100 G5 Follow ground, doc 99 H6 Held by): the toggle's state and its
 *  per-mark writes, the click-placed mark that follows the ground, the ground ring / drop line of the viewport, and the hold words.
 *  No world, no Python, no widgets.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Edit.FollowGround; Automation RunTests Theatre.Route.Edit.HoldText; Quit"
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditFollowGroundTest, "Theatre.Route.Edit.FollowGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteEditFollowGroundTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePropTray;

	// ---- state: unauthored = free (the prop default); one free mark among ground ones = mixed ----
	TestEqual(TEXT("no marks -> off"), FollowGroundState(TArray<FString>()) == EFollowGround::Off, true);
	TestEqual(TEXT("unauthored -> off"), FollowGroundState({ TEXT(""), TEXT("") }) == EFollowGround::Off, true);
	TestEqual(TEXT("explicit free -> off"), FollowGroundState({ TEXT("free"), TEXT("") }) == EFollowGround::Off, true);
	TestEqual(TEXT("all ground -> on"), FollowGroundState({ TEXT("ground"), TEXT("ground") }) == EFollowGround::On, true);
	TestEqual(TEXT("one free -> mixed"), FollowGroundState({ TEXT("ground"), TEXT(""), TEXT("ground") }) == EFollowGround::Mixed, true);
	TestEqual(TEXT("labels"), FollowGroundLabel(EFollowGround::On) + TEXT("|") + FollowGroundLabel(EFollowGround::Off) + TEXT("|")
		+ FollowGroundLabel(EFollowGround::Mixed), FString(TEXT("Follow ground: on|Follow ground: off|Follow ground: mixed")));

	// ---- the toggle's writes: every mark not already right, in take order; off CLEARS (never writes 'free') ----
	const TArray<TPair<FString, FString>> Mixed = { PropTrayPair(TEXT("m001"), TEXT("ground")), PropTrayPair(TEXT("m002"), TEXT("")),
		PropTrayPair(TEXT("m004"), TEXT("free")), PropTrayPair(TEXT("m005"), TEXT("ground")) };
	const TArray<FHeightWrite> On = FollowGroundWrites(Mixed, true);
	if (TestEqual(TEXT("on writes the two non-ground marks"), On.Num(), 2))
	{
		TestEqual(TEXT("on: m002 first"), On[0].MarkName, FString(TEXT("m002")));
		TestEqual(TEXT("on: m004 second"), On[1].MarkName, FString(TEXT("m004")));
		TestTrue(TEXT("on: both set ground"), On[0].bGround && On[1].bGround);
	}
	const TArray<FHeightWrite> Off = FollowGroundWrites(Mixed, false);
	if (TestEqual(TEXT("off clears the two ground marks"), Off.Num(), 2))
	{
		TestEqual(TEXT("off: m001"), Off[0].MarkName, FString(TEXT("m001")));
		TestEqual(TEXT("off: m005"), Off[1].MarkName, FString(TEXT("m005")));
		TestTrue(TEXT("off: both clear"), !Off[0].bGround && !Off[1].bGround);
	}
	TestEqual(TEXT("already on: nothing to write (no undo step)"),
		FollowGroundWrites({ PropTrayPair(TEXT("m001"), TEXT("ground")), PropTrayPair(TEXT("m002"), TEXT("ground")) }, true).Num(), 0);
	TestEqual(TEXT("already off: nothing to write"), FollowGroundWrites({ PropTrayPair(TEXT("m001"), TEXT("")), PropTrayPair(TEXT("m002"), TEXT("free")) }, false).Num(), 0);

	// ---- a click-placed mark follows the ground only on a PROP take whose marks all do ----
	TestTrue(TEXT("prop, all ground -> the new mark follows"), NewMarkFollowsGround(TEXT("prop"), { TEXT("ground"), TEXT("ground") }));
	TestTrue(TEXT("prop, START only, ground -> follows"), NewMarkFollowsGround(TEXT("prop"), { TEXT("ground") }));
	TestFalse(TEXT("prop, mixed -> not"), NewMarkFollowsGround(TEXT("prop"), { TEXT("ground"), TEXT("") }));
	TestFalse(TEXT("prop, off -> not"), NewMarkFollowsGround(TEXT("prop"), { TEXT(""), TEXT("") }));
	TestFalse(TEXT("prop, no marks -> not"), NewMarkFollowsGround(TEXT("prop"), TArray<FString>()));
	TestFalse(TEXT("camera never"), NewMarkFollowsGround(TEXT("camera"), { TEXT("ground") }));
	TestFalse(TEXT("character never (its ground is not the prop's)"), NewMarkFollowsGround(TEXT("character"), { TEXT("ground") }));

	// ---- the viewport: the ring on the terrain, a dashed drop line from the stored point ----
	const FVector Stored(1200.0, -340.0, 950.0);
	TestEqual(TEXT("no ground Z -> the stored location"), TheatreMarkStyle::GroundRingLocation(Stored, TOptional<double>()), Stored);
	const FVector Ring = TheatreMarkStyle::GroundRingLocation(Stored, TOptional<double>(1296.15));
	TestEqual(TEXT("ground Z -> same XY, the terrain's Z"), Ring, FVector(1200.0, -340.0, 1296.15));

	TArray<TPair<FVector, FVector>> Lines;
	auto Emit = [&Lines](const FVector& A, const FVector& B, const FLinearColor&, float) { Lines.Emplace(A, B); };
	TheatreMarkStyle::EmitGroundDropLine(Stored, Ring, FLinearColor::White, Emit);
	TestTrue(TEXT("a 346 cm drop is drawn, dashed (several dashes)"), Lines.Num() >= 3);
	bool bVertical = true;
	for (const TPair<FVector, FVector>& L : Lines)
	{
		bVertical &= FMath::IsNearlyEqual(L.Key.X, 1200.0) && FMath::IsNearlyEqual(L.Value.Y, -340.0)
			&& L.Key.Z >= Stored.Z - 0.01 && L.Value.Z <= Ring.Z + 0.01;
	}
	TestTrue(TEXT("every dash on the vertical between the two points"), bVertical);
	Lines.Reset();
	TheatreMarkStyle::EmitGroundDropLine(Stored, Stored + FVector(0.0, 0.0, 1.5), FLinearColor::White, Emit);
	TestEqual(TEXT("under 2 cm apart: no drop line"), Lines.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditHoldTextTest, "Theatre.Route.Edit.HoldText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteEditHoldTextTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePropTray;

	TestEqual(TEXT("right hand"), JointWords(TEXT("hand_r")), FString(TEXT("right hand")));
	TestEqual(TEXT("left hand"), JointWords(TEXT("hand_l")), FString(TEXT("left hand")));
	TestEqual(TEXT("back"), JointWords(TEXT("spine_05")), FString(TEXT("back")));
	TestEqual(TEXT("another joint by its name"), JointWords(TEXT("weapon_r")), FString(TEXT("weapon_r")));

	TestEqual(TEXT("held by"), HeldByLabel(TEXT("hero_1"), TEXT("hand_r")), FString(TEXT("Held by hero_1 - right hand")));
	TestEqual(TEXT("unauthored joint reads the right hand"), HeldByLabel(TEXT("hero_1"), FString()), FString(TEXT("Held by hero_1 - right hand")));
	TestEqual(TEXT("not held"), HeldByLabel(FString(), TEXT("hand_r")), FString(TEXT("Not held")));

	TestEqual(TEXT("weapon: the hold's choice"), WeaponPillLabel(TEXT("pistol"), TEXT("rifle")), FString(TEXT("as: pistol")));
	TestEqual(TEXT("weapon: unset reads the prop's"), WeaponPillLabel(FString(), TEXT("rifle")), FString(TEXT("as: rifle (the prop's)")));
	TestEqual(TEXT("weapon: explicitly none"), WeaponPillLabel(TEXT("none"), TEXT("rifle")), FString(TEXT("as: not a weapon")));
	TestEqual(TEXT("weapon: unset on an untagged prop"), WeaponPillLabel(FString(), FString()), FString(TEXT("as: not a weapon")));

	TestEqual(TEXT("holds line"), HoldsLine({ PropTrayPair(TEXT("rifle_1"), TEXT("hand_r")), PropTrayPair(TEXT("radio_1"), TEXT("spine_05")) }),
		FString(TEXT("Holds: rifle_1 (right hand), radio_1 (back)")));
	TestEqual(TEXT("holds nothing -> empty (the line is hidden)"), HoldsLine(TArray<TPair<FString, FString>>()), FString());

	TestEqual(TEXT("identity grip"), GripLine(TOptional<FVector>(FVector::ZeroVector), FVector::ForwardVector, FVector::UpVector, true),
		FString(TEXT("grip: on the joint (none set)")));
	TestEqual(TEXT("holder not resolved"), GripLine(TOptional<FVector>(), FVector::ForwardVector, FVector::UpVector, false),
		FString(TEXT("grip: unknown until the holder is found")));
	TestEqual(TEXT("offset only"), GripLine(TOptional<FVector>(FVector(3.0, -2.0, 5.5)), FVector::ForwardVector, FVector::UpVector, false),
		FString(TEXT("grip 3.0, -2.0, 5.5 cm, turned yaw 0, pitch 0, roll 0")));
	TestEqual(TEXT("yawed 90"), GripLine(TOptional<FVector>(FVector(0.04, 0.0, -0.04)), FVector(0.0, 1.0, 0.0), FVector::UpVector, false),
		FString(TEXT("grip 0.0, 0.0, 0.0 cm, turned yaw 90, pitch 0, roll 0")));
	const double C = FMath::Cos(FMath::DegreesToRadians(30.0));
	const double Sn = FMath::Sin(FMath::DegreesToRadians(30.0));
	TestEqual(TEXT("pitched up 30"), GripLine(TOptional<FVector>(FVector(1.0, 2.0, 3.0)), FVector(C, 0.0, Sn), FVector(-Sn, 0.0, C), false),
		FString(TEXT("grip 1.0, 2.0, 3.0 cm, turned yaw 0, pitch 30, roll 0")));

	FCopySource A;
	A.TakePath = TEXT("/world/sc_05/takes/rifle_2_aa/rt_1");
	A.PropName = TEXT("rifle_2");
	A.HolderName = TEXT("hero_2");
	A.Joint = TEXT("hand_r");
	TestEqual(TEXT("copy label"), CopySourceLabel(A), FString(TEXT("rifle_2 (hero_2 - right hand)")));
	FCopySource Own = A;
	Own.TakePath = TEXT("/world/sc_05/takes/rifle_1_bb/rt_9");
	const TArray<FCopySource> Sources = CopySources({ A, Own, A }, Own.TakePath);
	TestEqual(TEXT("copy sources: not this take, no duplicates"), Sources.Num(), 1);
	TestEqual(TEXT("copy sources: the other one"), Sources.Num() == 1 ? Sources[0].TakePath : FString(), A.TakePath);
	return true;
}

/**
 *  PURE tests for the Follows pills (doc 101 convoy on a prop tab, doc 102 follow camera on a camera tab): the pill words, the numbers,
 *  and the reasons Add Marks / Held by / Follows are off.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Edit.FollowText; Quit"
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditFollowTextTest, "Theatre.Route.Edit.FollowText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteEditFollowTextTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePropTray;

	TestEqual(TEXT("whole number"), CompactNum(1200.0), FString(TEXT("1200")));
	TestEqual(TEXT("one decimal"), CompactNum(0.5), FString(TEXT("0.5")));
	TestEqual(TEXT("rounded to one decimal"), CompactNum(12.345), FString(TEXT("12.3")));
	TestEqual(TEXT("no -0"), CompactNum(-0.01), FString(TEXT("0")));
	TestEqual(TEXT("negative"), CompactNum(-800.0), FString(TEXT("-800")));

	// ---- prop convoy ----
	TestEqual(TEXT("spacing"), PropFollowLabel(TEXT("p3_lead_1"), TEXT("spacing"), TOptional<double>(1200.0), TOptional<double>(), 0.0),
		FString(TEXT("Follows p3_lead_1 - 1200 cm behind")));
	TestEqual(TEXT("delay"), PropFollowLabel(TEXT("p3_lead_1"), TEXT("delay"), TOptional<double>(), TOptional<double>(0.5), 0.0),
		FString(TEXT("Follows p3_lead_1 - 0.5 s behind")));
	TestEqual(TEXT("lateral right"), PropFollowLabel(TEXT("p3_lead_1"), TEXT("spacing"), TOptional<double>(1200.0), TOptional<double>(), 300.0),
		FString(TEXT("Follows p3_lead_1 - 1200 cm behind, 300 cm right")));
	TestEqual(TEXT("lateral left, alongside"), PropFollowLabel(TEXT("p3_lead_1"), TEXT("spacing"), TOptional<double>(0.0), TOptional<double>(), -300.0),
		FString(TEXT("Follows p3_lead_1 - 0 cm behind, 300 cm left")));
	TestEqual(TEXT("delay mode ignores a stale spacing"), PropFollowLabel(TEXT("a"), TEXT("delay"), TOptional<double>(99.0), TOptional<double>(2.0), 0.0),
		FString(TEXT("Follows a - 2 s behind")));
	TestEqual(TEXT("no gap known"), PropFollowLabel(TEXT("a"), TEXT("spacing"), TOptional<double>(), TOptional<double>(), 0.0), FString(TEXT("Follows a")));
	TestEqual(TEXT("not following"), PropFollowLabel(FString(), TEXT("spacing"), TOptional<double>(1200.0), TOptional<double>(), 0.0),
		FString(TEXT("Not following")));

	// ---- follow camera: X forward, Y right, Z up in the vehicle's frame ----
	TestEqual(TEXT("behind and up"), CameraFollowLabel(TEXT("p4_box"), FVector(-800.0, 0.0, 250.0)), FString(TEXT("Follows p4_box - 800 cm behind, 250 cm up")));
	TestEqual(TEXT("ahead, left, down"), CameraFollowLabel(TEXT("p4_box"), FVector(120.0, -40.5, -10.0)),
		FString(TEXT("Follows p4_box - 120 cm ahead, 40.5 cm left, 10 cm down")));
	TestEqual(TEXT("right only"), CameraFollowLabel(TEXT("p4_box"), FVector(0.01, 300.0, 0.0)), FString(TEXT("Follows p4_box - 300 cm right")));
	TestEqual(TEXT("on the vehicle"), CameraFollowLabel(TEXT("p4_box"), FVector::ZeroVector), FString(TEXT("Follows p4_box - on the vehicle")));
	TestEqual(TEXT("camera not following"), CameraFollowLabel(FString(), FVector(-800.0, 0.0, 250.0)), FString(TEXT("Not following")));

	// ---- what is off, and why ----
	TestEqual(TEXT("no follow: Add Marks stays on"), FollowBlocksMarksReason(TEXT("prop"), FString()), FString());
	TestTrue(TEXT("prop follower: Add Marks off, names the leader"), FollowBlocksMarksReason(TEXT("prop"), TEXT("p3_lead_1")).Contains(TEXT("follows p3_lead_1")));
	TestTrue(TEXT("follow camera: Add Marks off, says Clear"), FollowBlocksMarksReason(TEXT("camera"), TEXT("p4_box")).Contains(TEXT("Clear the follow")));
	TestTrue(TEXT("held prop cannot follow"), HeldCannotFollowReason(TEXT("hero_1")).StartsWith(TEXT("hero_1 holds this prop")));
	TestTrue(TEXT("follower cannot be held"), FollowerCannotBeHeldReason(TEXT("p3_lead_1")).Contains(TEXT("follows p3_lead_1")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
