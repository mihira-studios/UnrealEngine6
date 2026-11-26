// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Blocking/TheatreUpperBody.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 108 stream C: the upper-body track (TheatreUpperBody), its fingerprint part and the clip-list parser's new sections. Pure: no asset,
 *  no world. The in-editor checks (the rig through the ABP, a bake twice -> the same per-step bones) are the lead's (doc 108b).
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.UpperBody; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob.
	TArray<TSharedPtr<FJsonValue>> UbJsonArray(const TCHAR* Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	TheatreUpperBody::FItem UbItem(const TCHAR* Name, TheatreUpperBody::EKind Kind)
	{
		TheatreUpperBody::FItem It;
		It.Name = Name;
		It.Kind = Kind;
		return It;
	}

	/** A plausible standing pose (component space, cm): arms down at the sides, chest at 140, shoulders at 145. */
	TheatreUpperBody::FFrameInput UbFrame()
	{
		TheatreUpperBody::FFrameInput In;
		In.MeshToWorld = FTransform(FRotator(0.0, -90.0, 0.0), FVector(100.0, 200.0, 0.0));
		In.FeetWorld = FVector(100.0, 200.0, 0.0);
		In.ActorYawDeg = 0.0;
		In.bHasBones = true;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const double X = Side == 0 ? -18.0 : 18.0;
			In.Bones.UpperArm[Side] = FTransform(FVector(X, 0.0, 145.0));
			In.Bones.LowerArm[Side] = FTransform(FVector(X, 0.0, 117.0));
			In.Bones.Hand[Side] = FTransform(FVector(X, 0.0, 92.0));
		}
		In.Bones.Pelvis = FTransform(FVector(0.0, 0.0, 95.0));
		In.Bones.Neck = FTransform(FVector(0.0, 0.0, 150.0));
		In.Bones.Chest = FTransform(FVector(0.0, 0.0, 135.0));
		return In;
	}

	bool UbSamePose(const TheatreUpperBody::FPose& A, const TheatreUpperBody::FPose& B)
	{
		auto Same = [](const FTransform& X, const FTransform& Y)
		{
			return X.GetTranslation() == Y.GetTranslation() && X.GetRotation() == Y.GetRotation() && X.GetScale3D() == Y.GetScale3D();
		};
		return Same(A.HandGoal[0], B.HandGoal[0]) && Same(A.HandGoal[1], B.HandGoal[1]) && A.HandAlpha[0] == B.HandAlpha[0]
			&& A.HandAlpha[1] == B.HandAlpha[1] && A.Curls == B.Curls && A.AimYawDeg == B.AimYawDeg && A.AimPitchDeg == B.AimPitchDeg
			&& A.AimAlpha == B.AimAlpha && A.AimOffsetIndex == B.AimOffsetIndex && A.LayerWeight == B.LayerWeight;
	}
}

#define UPPER_BODY_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.UpperBody." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

UPPER_BODY_TEST(FUpperBodyParseItemsTest, "Items.Parse")
bool FUpperBodyParseItemsTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TArray<TUB::FItem> Items;
	FString Error;
	// get_route_take's item view (defaults filled in by Python).
	TestTrue(TEXT("parses"), TUB::ParseItemsJson(UbJsonArray(TEXT(R"json([
		{"name": "u001", "kind": "stance", "anchor_mark": null, "anchor": null, "offset_seconds": 0.0, "duration_seconds": null,
		 "stance": "hip", "aim_target": "point:100.0,0.0,150.0", "clip": null, "loop": false, "gesture": null, "hand": null,
		 "target": null, "fingers": null, "blend_in_seconds": 0.25, "blend_out_seconds": 0.25},
		{"name": "u002", "kind": "gesture", "anchor_mark": "m002", "anchor": "depart", "offset_seconds": -0.5, "duration_seconds": 1.5,
		 "stance": null, "aim_target": null, "clip": null, "loop": false, "gesture": "pose", "hand": "both", "target": "self:40.0,-20.0,160.0",
		 "fingers": [1, 1, 1, 1, 1, 0, 0, 0, 0, 0], "blend_in_seconds": 0.1, "blend_out_seconds": 0.25}])json")), Items, Error));
	if (TestEqual(TEXT("two items"), Items.Num(), 2))
	{
		TestTrue(TEXT("stance"), Items[0].Kind == TUB::EKind::Stance && Items[0].Stance == TEXT("hip") && Items[0].AnchorMark.IsEmpty());
		TestTrue(TEXT("depart anchor"), Items[1].bDepart && Items[1].AnchorMark == TEXT("m002"));
		TestEqual(TEXT("negative offset"), Items[1].OffsetSeconds, -0.5);
		TestTrue(TEXT("both hands"), Items[1].Hand == TUB::EHand::Both);
		TestEqual(TEXT("ten fingers"), Items[1].Fingers.Num(), 10);
		TestEqual(TEXT("blend in"), Items[1].BlendInSeconds, 0.1);
	}
	FVector P;
	TestTrue(TEXT("point: parses"), TUB::ParseXyz(TEXT("point:120.0,0.0,180.5"), TEXT("point:"), P) && P.Equals(FVector(120.0, 0.0, 180.5)));
	TestFalse(TEXT("two numbers refused"), TUB::ParseXyz(TEXT("point:1,2"), TEXT("point:"), P));
	TestFalse(TEXT("wrong prefix refused"), TUB::ParseXyz(TEXT("self:1,2,3"), TEXT("point:"), P));
	auto Refuses = [this](const TCHAR* Label, const TCHAR* Json, const TCHAR* MustContain)
	{
		TArray<TUB::FItem> Out;
		FString E;
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), TUB::ParseItemsJson(UbJsonArray(Json), Out, E));
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *E, MustContain), E.Contains(MustContain));
		TestEqual(FString::Printf(TEXT("%s: never partial"), Label), Out.Num(), 0);
	};
	Refuses(TEXT("unknown kind"), TEXT(R"([{"name": "u1", "kind": "dance"}])"), TEXT("unknown kind"));
	Refuses(TEXT("gesture without a hand"), TEXT(R"([{"name": "u1", "kind": "gesture", "gesture": "wave", "duration_seconds": 1}])"), TEXT("hand"));
	Refuses(TEXT("unknown gesture"), TEXT(R"([{"name": "u1", "kind": "gesture", "gesture": "salute", "hand": "left", "duration_seconds": 1}])"), TEXT("gesture"));
	Refuses(TEXT("action without a clip"), TEXT(R"([{"name": "u1", "kind": "action"}])"), TEXT("clip"));
	Refuses(TEXT("duplicate"), TEXT(R"([{"name": "u1", "kind": "stance", "stance": "hip"}, {"name": "u1", "kind": "stance", "stance": "ads"}])"), TEXT("twice"));
	return true;
}

UPPER_BODY_TEST(FUpperBodyTimingTest, "Timing.ResolveSpans")
bool FUpperBodyTimingTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TArray<TUB::FItem> Items;
	TUB::FItem Carry = UbItem(TEXT("u001"), TUB::EKind::Stance);
	Carry.Stance = TEXT("carry");                          // shot start, no duration -> the next stance
	TUB::FItem Hip = UbItem(TEXT("u002"), TUB::EKind::Stance);
	Hip.Stance = TEXT("hip");
	Hip.AnchorMark = TEXT("m002");                         // arrive (2.0) + 0.5
	Hip.OffsetSeconds = 0.5;
	TUB::FItem Fire = UbItem(TEXT("u003"), TUB::EKind::Action);
	Fire.Clip = TEXT("fire");
	Fire.AnchorMark = TEXT("m002");
	Fire.bDepart = true;                                   // leave (4.0) - 0.25
	Fire.OffsetSeconds = -0.25;
	TUB::FItem Wave = UbItem(TEXT("u004"), TUB::EKind::Gesture);
	Wave.AnchorMark = TEXT("m009");                        // no such mark: unresolved
	Wave.DurationSeconds = 1.0;
	Items = { Carry, Hip, Fire, Wave };
	TMap<FString, TUB::FMarkTime> Marks;
	TUB::FMarkTime M2;
	M2.Arrive = 2.0;
	M2.Leave = 4.0;
	Marks.Add(TEXT("m002"), M2);
	TMap<FString, double> ActionSeconds;
	ActionSeconds.Add(TEXT("u003"), 0.6);
	const TArray<TUB::FSpan> Spans = TUB::ResolveSpans(Items, Marks, TOptional<double>(10.0), ActionSeconds);
	if (!TestEqual(TEXT("one span per item"), Spans.Num(), 4))
	{
		return false;
	}
	TestEqual(TEXT("carry starts at 0"), Spans[0].Start.Get(-1.0), 0.0);
	TestEqual(TEXT("carry ends at the next stance"), Spans[0].End.Get(-1.0), 2.5);
	TestEqual(TEXT("carry: next_stance"), Spans[0].EndRule, FString(TEXT("next_stance")));
	TestEqual(TEXT("hip = arrive + offset"), Spans[1].Start.Get(-1.0), 2.5);
	TestEqual(TEXT("hip runs to the take end"), Spans[1].End.Get(-1.0), 10.0);
	TestEqual(TEXT("hip: take_end"), Spans[1].EndRule, FString(TEXT("take_end")));
	TestEqual(TEXT("fire = depart + offset"), Spans[2].Start.Get(-1.0), 3.75);
	TestEqual(TEXT("fire lasts its clip"), Spans[2].End.Get(-1.0), 3.75 + 0.6);
	TestEqual(TEXT("fire: clip"), Spans[2].EndRule, FString(TEXT("clip")));
	TestFalse(TEXT("missing anchor: unresolved"), Spans[3].Start.IsSet());
	TestEqual(TEXT("missing anchor: rule"), Spans[3].EndRule, FString(TEXT("unresolved")));
	// A stance with no later stance and an unknown take end has no end (Python's take_end with None).
	const TArray<TUB::FSpan> NoEnd = TUB::ResolveSpans({ Hip }, Marks, TOptional<double>(), {});
	TestFalse(TEXT("no take end: open"), NoEnd[0].End.IsSet());
	return true;
}

UPPER_BODY_TEST(FUpperBodyValidityTest, "Validity.Timed")
bool FUpperBodyValidityTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	auto Span = [](const TCHAR* Name, int32 Item, double S, double E)
	{
		TUB::FSpan X;
		X.Name = Name;
		X.Item = Item;
		X.Start = S;
		X.End = E;
		return X;
	};
	auto Codes = [](const TArray<TUB::FProblem>& P)
	{
		TArray<FString> C;
		for (const TUB::FProblem& X : P)
		{
			C.Add(X.Code + TEXT("@") + X.Item);
		}
		C.Sort();
		return FString::Join(C, TEXT(","));
	};
	TUB::FItem A = UbItem(TEXT("u001"), TUB::EKind::Stance);
	TUB::FItem B = UbItem(TEXT("u002"), TUB::EKind::Stance);
	// Two stances that only touch do not overlap; that overlap do (the later name carries it).
	TestEqual(TEXT("touching stances"), Codes(TUB::TimedProblems({ A, B }, { Span(TEXT("u001"), 0, 0, 2), Span(TEXT("u002"), 1, 2, 4) }, {})), FString());
	TestEqual(TEXT("overlapping stances"), Codes(TUB::TimedProblems({ A, B }, { Span(TEXT("u001"), 0, 0, 3), Span(TEXT("u002"), 1, 2, 4) }, {})),
		FString(TEXT("UPPER_OVERLAP@u002")));
	// Gestures: only a shared hand overlaps.
	TUB::FItem L = UbItem(TEXT("u003"), TUB::EKind::Gesture);
	L.Hand = TUB::EHand::Left;
	TUB::FItem R = UbItem(TEXT("u004"), TUB::EKind::Gesture);
	R.Hand = TUB::EHand::Right;
	TUB::FItem Both = UbItem(TEXT("u005"), TUB::EKind::Gesture);
	Both.Hand = TUB::EHand::Both;
	TestEqual(TEXT("left + right"), Codes(TUB::TimedProblems({ L, R }, { Span(TEXT("u003"), 0, 0, 2), Span(TEXT("u004"), 1, 1, 3) }, {})), FString());
	TestEqual(TEXT("left + both"), Codes(TUB::TimedProblems({ L, Both }, { Span(TEXT("u003"), 0, 0, 2), Span(TEXT("u005"), 1, 1, 3) }, {})),
		FString(TEXT("UPPER_OVERLAP@u005")));
	// A gesture in a stance: hands busy. An action outside every stance: no stance. Over a traversal: amber.
	TUB::FItem Act = UbItem(TEXT("u006"), TUB::EKind::Action);
	const TArray<TUB::FProblem> P = TUB::TimedProblems({ A, L, Act },
		{ Span(TEXT("u001"), 0, 0, 2), Span(TEXT("u003"), 1, 1, 3), Span(TEXT("u006"), 2, 5, 6) }, { TUB::FWindow{ 5.5, 7.0 } });
	TestEqual(TEXT("busy / no stance / traversal"), Codes(P), FString(TEXT("UPPER_ACTION_NO_STANCE@u006,UPPER_HAND_BUSY@u003,UPPER_IN_TRAVERSAL@u006")));
	for (const TUB::FProblem& X : P)
	{
		TestEqual(FString::Printf(TEXT("%s severity"), *X.Code), X.bAmber, X.Code == TUB::GCodeInTraversal);
	}
	// An action that starts exactly at a stance's end is outside it ([start, end)).
	TestEqual(TEXT("action at the stance end"), Codes(TUB::TimedProblems({ A, Act }, { Span(TEXT("u001"), 0, 0, 2), Span(TEXT("u006"), 1, 2, 3) }, {})),
		FString(TEXT("UPPER_ACTION_NO_STANCE@u006")));
	return true;
}

UPPER_BODY_TEST(FUpperBodyWeightsTest, "Weights")
bool FUpperBodyWeightsTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TestEqual(TEXT("before"), TUB::SpanWeight(0.9, 1.0, 3.0, 0.25, 0.25), 0.0);
	TestEqual(TEXT("start"), TUB::SpanWeight(1.0, 1.0, 3.0, 0.25, 0.25), 0.0);
	TestNearlyEqual(TEXT("half in"), TUB::SpanWeight(1.125, 1.0, 3.0, 0.25, 0.25), 0.5, 1e-12);
	TestEqual(TEXT("middle"), TUB::SpanWeight(2.0, 1.0, 3.0, 0.25, 0.25), 1.0);
	TestNearlyEqual(TEXT("half out"), TUB::SpanWeight(2.875, 1.0, 3.0, 0.25, 0.25), 0.5, 1e-12);
	TestEqual(TEXT("no blend in: full at the start"), TUB::SpanWeight(1.0, 1.0, 3.0, 0.0, 0.25), 1.0);
	TestTrue(TEXT("blends longer than the span stay within 0..1"), TUB::SpanWeight(1.05, 1.0, 1.1, 1.0, 1.0) <= 1.0);
	const TArray<TUB::FWindow> W = { TUB::FWindow{ 5.0, 6.0 } };
	TestEqual(TEXT("far before a traversal"), TUB::TraversalFactor(4.0, W), 1.0);
	TestNearlyEqual(TEXT("ramping down"), TUB::TraversalFactor(5.0 - 0.075, W), 0.5, 1e-9);
	TestEqual(TEXT("inside"), TUB::TraversalFactor(5.5, W), 0.0);
	TestNearlyEqual(TEXT("ramping back"), TUB::TraversalFactor(6.0 + 0.075, W), 0.5, 1e-9);
	TestEqual(TEXT("after"), TUB::TraversalFactor(6.2, W), 1.0);
	return true;
}

UPPER_BODY_TEST(FUpperBodyEnvelopeTest, "Envelope.Clamp")
bool FUpperBodyEnvelopeTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TUB::FArmReach R;
	R.ShoulderCs = FVector(18.0, 0.0, 145.0);
	R.MaxReachCm = 60.0;
	R.TorsoBottomCs = FVector(0.0, 0.0, 95.0);
	R.TorsoTopCs = FVector(0.0, 0.0, 150.0);
	double Moved = -1.0;
	const FVector Inside = FVector(30.0, 30.0, 140.0);
	TestTrue(TEXT("reachable: unchanged"), TUB::ClampToEnvelope(Inside, R, Moved).Equals(Inside) && Moved == 0.0);
	const FVector Far = TUB::ClampToEnvelope(FVector(18.0, 200.0, 145.0), R, Moved);
	TestNearlyEqual(TEXT("too far: on the reach sphere"), FVector::Dist(Far, R.ShoulderCs), 60.0, 1e-6);
	TestNearlyEqual(TEXT("too far: moved by the excess"), Moved, 140.0, 1e-6);
	const FVector Chest = TUB::ClampToEnvelope(FVector(5.0, 0.0, 120.0), R, Moved);
	TestTrue(TEXT("into the chest: pushed out of the torso"), FVector::Dist2D(Chest, FVector::ZeroVector) >= R.TorsoRadiusCm - 1e-6);
	TestTrue(TEXT("into the chest: reported"), Moved > TUB::GClampReportCm);
	return true;
}

UPPER_BODY_TEST(FUpperBodyPurityTest, "Driver.Pure")
bool FUpperBodyPurityTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TUB::FTrack Track;
	auto Add = [&Track](TUB::FItem It, double S, double E)
	{
		TUB::FTrackItem TI;
		TI.Item = MoveTemp(It);
		TI.Start = S;
		TI.End = E;
		Track.Items.Add(MoveTemp(TI));
		return Track.Items.Num() - 1;
	};
	TUB::FItem Stance = UbItem(TEXT("u001"), TUB::EKind::Stance);
	Stance.Stance = TEXT("hip");
	const int32 S = Add(Stance, 0.0, 2.0);
	Track.Items[S].bAimWorld = true;
	Track.Items[S].AimWorld = FVector(1000.0, 1200.0, 140.0);
	TUB::FItem Wave = UbItem(TEXT("u002"), TUB::EKind::Gesture);
	Wave.Gesture = TEXT("wave");
	Wave.Hand = TUB::EHand::Right;
	Add(Wave, 3.0, 5.0);
	TUB::FItem Point = UbItem(TEXT("u003"), TUB::EKind::Gesture);
	Point.Gesture = TEXT("point");
	Point.Hand = TUB::EHand::Left;
	const int32 P = Add(Point, 3.0, 5.0);
	Track.Items[P].bTargetWorld = true;
	Track.Items[P].TargetWorld = FVector(5000.0, 200.0, 140.0);
	Track.Weapon.bHeld = true;
	Track.Weapon.Weapon = TEXT("pistol");
	Track.Weapon.SupportPointInHandCm = FVector(20.0, 5.0, 0.0);
	const TUB::FFrameInput In = UbFrame();
	TUB::FFrameInput WithHand = In;
	WithHand.bHasWeaponHand = true;
	WithHand.WeaponHandWorld = FTransform(FVector(130.0, 210.0, 120.0));

	// Same inputs -> bit-identical outputs, and no history: A, B, A gives A twice.
	const TUB::FPose A1 = TUB::Evaluate(Track, 1.0, WithHand);
	const TUB::FPose B = TUB::Evaluate(Track, 4.1, In);
	const TUB::FPose A2 = TUB::Evaluate(Track, 1.0, WithHand);
	TestTrue(TEXT("A == A after B (no state)"), UbSamePose(A1, A2));
	TestFalse(TEXT("B differs from A"), UbSamePose(A1, B));
	TestEqual(TEXT("ten curls always"), A1.Curls.Num(), TUB::GNumFingers);

	// The stance: the pistol aims through its ADS offset (index 4); the support (left) hand goes to the foregrip; the right is free.
	TestEqual(TEXT("pistol hip -> pistol ADS aim offset"), A1.AimOffsetIndex, static_cast<int32>(TUB::EAimOffset::PistolAds));
	TestEqual(TEXT("aim alpha full mid-stance"), A1.AimAlpha, 1.0f);
	TestTrue(TEXT("aims right of forward (target at +Y)"), A1.AimYawDeg > 0.0f);
	TestEqual(TEXT("support hand on"), A1.HandAlpha[0], 1.0f);
	TestEqual(TEXT("weapon hand free"), A1.HandAlpha[1], 0.0f);
	// Without the weapon hand's bone, the support hand is not placed (never a guess).
	TestEqual(TEXT("no weapon hand: support off"), TUB::Evaluate(Track, 1.0, In).HandAlpha[0], 0.0f);

	// 2026-11-11: a prop with its own support-hand orientation sets the goal's ROTATION (the weapon hand's world rotation x that
	// orientation, in the mesh's frame); without one the wrist stays straight on its forearm (unchanged above).
	{
		TUB::FTrack WithRot = Track;
		const FQuat OnHand = FQuat(FRotator(10.0, 80.0, -30.0));
		WithRot.Weapon.SupportRotInHand = OnHand;
		TUB::FFrameInput Turned = WithHand;
		Turned.WeaponHandWorld = FTransform(FRotator(0.0, 45.0, 20.0), FVector(130.0, 210.0, 120.0));
		const FQuat Want = Turned.MeshToWorld.InverseTransformRotation(Turned.WeaponHandWorld.GetRotation() * OnHand);
		const FQuat Got = TUB::Evaluate(WithRot, 1.0, Turned).HandGoal[0].GetRotation();
		TestTrue(TEXT("support rotation from the prop"), Got.Equals(Want, 1e-5) || Got.Equals(-Want, 1e-5));
		TestTrue(TEXT("same point either way"), TUB::Evaluate(WithRot, 1.0, Turned).HandGoal[0].GetTranslation().Equals(
			TUB::Evaluate(Track, 1.0, Turned).HandGoal[0].GetTranslation(), 1e-4));
		// The retarget correction: the sim goal moves by minus the visible-minus-sim offset (here inside the reach envelope).
		TUB::FFrameInput Corrected = Turned;
		Corrected.bHasSupportRetargetDelta = true;
		Corrected.SupportVisibleMinusSimWorld = FVector(0.0, 0.0, 2.0);
		const FVector Shift = TUB::Evaluate(WithRot, 1.0, Corrected).HandGoal[0].GetTranslation() - TUB::Evaluate(WithRot, 1.0, Turned).HandGoal[0].GetTranslation();
		TestTrue(TEXT("retarget correction shifts the goal by -delta (mesh frame)"),
			Shift.Equals(Corrected.MeshToWorld.InverseTransformVector(FVector(0.0, 0.0, -2.0)), 1e-3));
	}

	// ParseWeaponJson: foregrip_forward / foregrip_up (both) give the orientation; a row without them leaves it unset.
	{
		auto Row = [](bool bFrame)
		{
			const TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetStringField(TEXT("joint"), TEXT("hand_r"));
			R->SetStringField(TEXT("weapon"), TEXT("rifle"));
			R->SetStringField(TEXT("prop"), TEXT("/world/sc_99/prp/rifle_1"));
			auto Vec = [](double X, double Y, double Z)
			{
				return TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueNumber>(X), MakeShared<FJsonValueNumber>(Y), MakeShared<FJsonValueNumber>(Z) };
			};
			R->SetArrayField(TEXT("foregrip"), Vec(0.0, 20.0, 5.0));
			if (bFrame)
			{
				R->SetArrayField(TEXT("foregrip_forward"), Vec(0.0, 1.0, 0.0));
				R->SetArrayField(TEXT("foregrip_up"), Vec(0.0, 0.0, 1.0));
			}
			return TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(R) };
		};
		TUB::FWeapon W;
		FString Err;
		TestTrue(TEXT("row with an orientation parses"), TUB::ParseWeaponJson(Row(true), W, Err));
		TestTrue(TEXT("orientation set"), W.SupportRotInHand.IsSet());
		if (W.SupportRotInHand.IsSet())
		{
			// No grip = identity in the Python bone basis, which is a 90 deg turn about X in UE's bone frame: the prop's +Y lands on +Z.
			TestTrue(TEXT("hand +X = the given forward, through the basis turn"),
				W.SupportRotInHand->RotateVector(FVector::ForwardVector).Equals(TUB::PyBoneVectorToUe(FVector(0.0, 1.0, 0.0)), 1e-6));
		}
		// The support point goes through the same turn (the grip carries it): the foregrip (0, 20, 5) -> (0, -5, 20).
		TestTrue(TEXT("support point in UE's bone frame"), W.SupportPointInHandCm.IsSet() && W.SupportPointInHandCm->Equals(FVector(0.0, -5.0, 20.0), 1e-6));
		TestTrue(TEXT("basis turn: (x, y, z) -> (x, -z, y)"), TUB::PyBoneVectorToUe(FVector(1.0, 2.0, 3.0)).Equals(FVector(1.0, -3.0, 2.0)));
		TestTrue(TEXT("row without parses"), TUB::ParseWeaponJson(Row(false), W, Err));
		TestFalse(TEXT("orientation unset without"), W.SupportRotInHand.IsSet());
	}

	// The gestures: wave (right) and point (left) fully on mid-span, with their curls; the point's index finger stays open.
	TestEqual(TEXT("wave alpha"), B.HandAlpha[1], 1.0f);
	TestEqual(TEXT("point alpha"), B.HandAlpha[0], 1.0f);
	TestEqual(TEXT("point: index open"), B.Curls[1], 0.0f);
	TestEqual(TEXT("point: middle closed"), B.Curls[2], 1.0f);
	TestEqual(TEXT("no aim outside the stance"), B.AimAlpha, 0.0f);
	// The wave moves with time (a pure function of it).
	TestFalse(TEXT("wave moves"), TUB::Evaluate(Track, 4.0, In).HandGoal[1].GetTranslation().Equals(TUB::Evaluate(Track, 4.2, In).HandGoal[1].GetTranslation(), 0.01));
	// Nothing active: every weight 0, the layer on.
	const TUB::FPose Rest = TUB::Evaluate(Track, 2.5, In);
	TestTrue(TEXT("rest: alphas 0"), Rest.HandAlpha[0] == 0.0f && Rest.HandAlpha[1] == 0.0f && Rest.AimAlpha == 0.0f);
	TestTrue(TEXT("rest: curls 0"), !Rest.Curls.ContainsByPredicate([](float C) { return C != 0.0f; }));
	TestEqual(TEXT("rest: layer on"), Rest.LayerWeight, 1.0f);
	// A traversal switches the whole section off.
	Track.Traversals = { TUB::FWindow{ 0.5, 1.5 } };
	const TUB::FPose InClip = TUB::Evaluate(Track, 1.0, WithHand);
	TestTrue(TEXT("in a traversal: everything 0"), InClip.LayerWeight == 0.0f && InClip.AimAlpha == 0.0f && InClip.HandAlpha[0] == 0.0f);
	return true;
}

UPPER_BODY_TEST(FUpperBodyAimOffsetTest, "AimOffset.Index")
bool FUpperBodyAimOffsetTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TestTrue(TEXT("rifle hip"), TUB::AimOffsetFor(TEXT("rifle"), TEXT("hip")) == TUB::EAimOffset::RifleHip);
	TestTrue(TEXT("rifle ads"), TUB::AimOffsetFor(TEXT("rifle"), TEXT("ads")) == TUB::EAimOffset::RifleAds);
	TestTrue(TEXT("shotgun uses the rifle's"), TUB::AimOffsetFor(TEXT("shotgun"), TEXT("hip")) == TUB::EAimOffset::RifleHip
		&& TUB::AimOffsetFor(TEXT("shotgun"), TEXT("ads")) == TUB::EAimOffset::RifleAds);
	TestTrue(TEXT("pistol hip -> pistol ADS"), TUB::AimOffsetFor(TEXT("pistol"), TEXT("hip")) == TUB::EAimOffset::PistolAds);
	TestTrue(TEXT("carry does not aim"), TUB::AimOffsetFor(TEXT("rifle"), TEXT("carry")) == TUB::EAimOffset::None);
	TestEqual(TEXT("indices are the ABP's"), static_cast<int32>(TUB::EAimOffset::PistolAds), 4);
	return true;
}

UPPER_BODY_TEST(FUpperBodyCuesTest, "Cues")
bool FUpperBodyCuesTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	TUB::FTrack Track;
	auto Add = [&Track](const TCHAR* Name, TUB::EKind Kind, double S, double E)
	{
		TUB::FTrackItem TI;
		TI.Item = UbItem(Name, Kind);
		TI.Start = S;
		TI.End = E;
		return Track.Items.Add(TI);
	};
	const int32 Stance = Add(TEXT("u001"), TUB::EKind::Stance, 0.0, 10.0);
	const int32 Reload = Add(TEXT("u002"), TUB::EKind::Action, 3.0, 5.0);
	const int32 Fire = Add(TEXT("u003"), TUB::EKind::Action, 6.0, 7.0);
	TMap<int32, TUB::FClipInfo> Clips;
	Clips.Add(Stance, TUB::FClipInfo{ TEXT("/L/Idle.Idle"), 2.0, false });
	Clips.Add(Reload, TUB::FClipInfo{ TEXT("/L/Reload.Reload"), 2.0, false });
	Clips.Add(Fire, TUB::FClipInfo{ TEXT("/L/Fire.Fire"), 0.25, true });
	const TArray<TUB::FCue> Cues = TUB::BuildCues(Track, Clips);
	// The non-additive reload splits the stance pose in two (cross-faded); the additive fire plays on top of it.
	if (!TestEqual(TEXT("stance x2 + reload + fire"), Cues.Num(), 4))
	{
		return false;
	}
	TestTrue(TEXT("first: the stance from 0"), Cues[0].Item == Stance && Cues[0].StartSeconds == 0.0 && Cues[0].LengthSeconds > 3.0);
	TestTrue(TEXT("then the reload, stopping the stance"), Cues[1].Item == Reload && Cues[1].bStopGroup && Cues[1].StartSeconds == 3.0);
	TestTrue(TEXT("the stance resumes at the reload's blend-out"), Cues[2].Item == Stance && FMath::IsNearlyEqual(Cues[2].StartSeconds, 5.0 - 0.25)
		&& FMath::IsNearlyEqual(Cues[2].StartSeconds + Cues[2].LengthSeconds, 10.0));
	TestTrue(TEXT("the fire is additive and stops nothing"), Cues[3].Item == Fire && !Cues[3].bStopGroup && Cues[3].bAdditive);
	TestNearlyEqual(TEXT("the fire repeats 4x over its 1 s"), Cues[3].LengthSeconds / Cues[3].ClipSeconds, 4.0, 1e-12);
	return true;
}

UPPER_BODY_TEST(FUpperBodyCatalogueTest, "Catalogue.PerWeapon")
bool FUpperBodyCatalogueTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	const TCHAR* Json = TEXT(R"json({"schemaVersion": 1, "beats": {}, "upper": {
		"_note": "x",
		"rifle": {"fire": {"clips": ["/L/MM_Rifle_Fire.MM_Rifle_Fire"], "additive": true}, "equip": {"clips": ["/L/MM_Rifle_Equip.MM_Rifle_Equip"]},
		          "stance": {"hip": {"clips": ["/L/MM_Rifle_Idle_Hipfire.MM_Rifle_Idle_Hipfire"]}, "_x": 1}},
		"shotgun": {"fire": {"clips": ["/L/MM_Shotgun_Fire.MM_Shotgun_Fire"]}}}})json");
	TUB::FCatalogue Cat;
	FString Error;
	if (!TestTrue(TEXT("parses"), TUB::ParseUpperCatalogue(Json, TEXT("t.json"), Cat, Error)))
	{
		AddError(Error);
		return false;
	}
	FString Path, How, Why;
	bool bNotFor = false;
	TestTrue(TEXT("rifle equip"), TUB::SelectUpperClip(Cat, TEXT("rifle"), TEXT("equip"), Path, How, Why, bNotFor) && Path.Contains(TEXT("Rifle_Equip")));
	TestFalse(TEXT("shotgun equip: not for this weapon"), TUB::SelectUpperClip(Cat, TEXT("shotgun"), TEXT("equip"), Path, How, Why, bNotFor));
	TestTrue(TEXT("... with the code"), bNotFor && Why.Contains(TUB::GCodeActionNotForWeapon));
	TestTrue(TEXT("an object path plays for any weapon"), TUB::SelectUpperClip(Cat, TEXT("shotgun"), TEXT("/Any/Clip.Clip"), Path, How, Why, bNotFor));
	TestTrue(TEXT("rifle hip pose"), TUB::StancePoseClip(Cat, TEXT("rifle"), TEXT("hip")).Contains(TEXT("Idle_Hipfire")));
	TestTrue(TEXT("shotgun lists no hip pose"), TUB::StancePoseClip(Cat, TEXT("shotgun"), TEXT("hip")).IsEmpty());
	TestTrue(TEXT("additive flag read"), TUB::CatalogueAdditive(Cat, TEXT("rifle"), TEXT("fire")).Get(false));
	TUB::FCatalogue None;
	TestTrue(TEXT("no upper section: empty"), TUB::ParseUpperCatalogue(TEXT(R"({"schemaVersion": 1, "beats": {}})"), TEXT("t.json"), None, Error) && None.Weapons.Num() == 0);
	auto Refuses = [this](const TCHAR* Label, const TCHAR* J, const TCHAR* MustContain)
	{
		TUB::FCatalogue C;
		FString E;
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), TUB::ParseUpperCatalogue(J, TEXT("t.json"), C, E));
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *E, MustContain), E.Contains(MustContain));
		TestEqual(FString::Printf(TEXT("%s: never partial"), Label), C.Weapons.Num(), 0);
	};
	Refuses(TEXT("unknown weapon"), TEXT(R"({"upper": {"bow": {}}})"), TEXT("unknown weapon"));
	Refuses(TEXT("unknown pose"), TEXT(R"({"upper": {"rifle": {"stance": {"prone": {"clips": ["/A.A"]}}}}})"), TEXT("unknown pose"));
	Refuses(TEXT("empty clips"), TEXT(R"({"upper": {"rifle": {"fire": {"clips": []}}}})"), TEXT("non-empty"));
	Refuses(TEXT("not a path"), TEXT(R"({"upper": {"rifle": {"fire": {"clips": ["Fire"]}}}})"), TEXT("starting with '/'"));
	Refuses(TEXT("additive not a bool"), TEXT(R"({"upper": {"rifle": {"fire": {"clips": ["/A.A"], "additive": 1}}}})"), TEXT("additive"));
	return true;
}

UPPER_BODY_TEST(FUpperBodyClipListTest, "ClipList.NewSectionsAndHash")
bool FUpperBodyClipListTest::RunTest(const FString&)
{
	// The beat clip list must accept `upper`, `beats.perform` (with stream A's extra lists) and '_' notes BEFORE the content is merged, and
	// the beat_clips.json= text (BeatClipListHash) must not change for the look-around takes when they are added.
	const TCHAR* Old = TEXT(R"json({"schemaVersion": 1, "notes": "n",
		"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A", "/Mount/Idle/Break_B.Break_B"]}}})json");
	const TCHAR* New = TEXT(R"json({"schemaVersion": 1, "notes": "n", "_proposal": {"status": "x"},
		"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A", "/Mount/Idle/Break_B.Break_B"]},
		          "perform": {"clips": ["/L/Fidget.Fidget", "/L/HitReact.HitReact"], "additiveClips": ["/L/HitReact.HitReact"], "laterRootMotion": ["/L/Death.Death"]}},
		"upper": {"rifle": {"fire": {"clips": ["/L/Fire.Fire"], "additive": true}}}})json");
	TheatreBeatClips::FClipList OldList, NewList;
	FString Error;
	TestTrue(TEXT("old parses"), TheatreBeatClips::ParseClipList(Old, TEXT("t.json"), OldList, Error));
	if (!TestTrue(TEXT("new parses"), TheatreBeatClips::ParseClipList(New, TEXT("t.json"), NewList, Error)))
	{
		AddError(Error);
		return false;
	}
	// The pre-change canonical text, spelled out: one line per kind, '|'-joined, newline-terminated.
	const FString Expected = TEXT("lookAround:/Mount/Idle/Break_A.Break_A|/Mount/Idle/Break_B.Break_B\n");
	TestEqual(TEXT("old text = the pre-change rule"), TheatreBeatClips::CanonicalBeatClipListText(OldList), Expected);
	TestEqual(TEXT("perform / upper / notes do not change it"), TheatreBeatClips::CanonicalBeatClipListText(NewList), Expected);
	TestEqual(TEXT("md5 unchanged"), FMD5::HashAnsiString(*TheatreBeatClips::CanonicalBeatClipListText(NewList)), FMD5::HashAnsiString(*Expected));
	const TArray<FString>* Perform = NewList.ClipsByKind.Find(TEXT("perform"));
	TestTrue(TEXT("perform clips listed (the first is the default)"), Perform && Perform->Num() == 2 && (*Perform)[0] == TEXT("/L/Fidget.Fidget"));
	TestTrue(TEXT("perform is an in-place overlay kind"), TheatreBeatClips::IsOverlayKind(TEXT("perform")));
	TheatreBeatClips::FClipList Bad;
	TestFalse(TEXT("an extra key on lookAround is still refused"), TheatreBeatClips::ParseClipList(TEXT(R"({"schemaVersion": 1,
		"beats": {"lookAround": {"clips": ["/A.A"], "additiveClips": []}}})"), TEXT("t.json"), Bad, Error));
	TestFalse(TEXT("upper must be an object"), TheatreBeatClips::ParseClipList(TEXT(R"({"schemaVersion": 1, "beats": {}, "upper": []})"), TEXT("t.json"), Bad, Error));
	return true;
}

UPPER_BODY_TEST(FUpperBodyFingerprintTest, "Fingerprint")
bool FUpperBodyFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=genanim-baker/2;route=route-baker/12");
	TestEqual(TEXT("no items / no perform: the exact string"), TheatreGenAnim::WithRouteUpperPart(Base, false, TEXT("abc")), Base);
	const FString Upper = TheatreGenAnim::WithRouteUpperPart(Base, true, TEXT("abc"));
	TestTrue(TEXT("appended last"), Upper.StartsWith(Base + TEXT(";upper=")) && Upper.EndsWith(TEXT(";upperclips=abc")));
	TestTrue(TEXT("names the code version"), Upper.Contains(TheatreShotSim::GRouteUpperCodeVersion));
	TestTrue(TEXT("detected"), TheatreGenAnim::RouteFingerprintHasUpper(Upper));
	TestFalse(TEXT("not on the base"), TheatreGenAnim::RouteFingerprintHasUpper(Base));
	TestFalse(TEXT("same build: no drift"), TheatreGenAnim::CompareSolverFingerprints(Upper, Upper).bDrift);
	// A take with items whose record lacks `upper` (an older build ignored them): BAKE CODE CHANGED.
	const TheatreGenAnim::FSolverDrift Ignored = TheatreGenAnim::CompareSolverFingerprints(Base, Upper);
	TestTrue(TEXT("record without upper: BAKE CODE CHANGED"), Ignored.bDrift && Ignored.bBakeCodeChanged && Ignored.Reason.Contains(TEXT("upper")));
	// A clip-list edit: a settings change naming upperclips, not code.
	const TheatreGenAnim::FSolverDrift Clips = TheatreGenAnim::CompareSolverFingerprints(Upper, TheatreGenAnim::WithRouteUpperPart(Base, true, TEXT("def")));
	TestTrue(TEXT("clips edit: drift"), Clips.bDrift);
	TestFalse(TEXT("clips edit: not bake code"), Clips.bBakeCodeChanged);
	TestTrue(TEXT("clips edit: names upperclips"), Clips.Reason.Contains(TEXT("upperclips")));
	// The clip references: a stance / action / perform take has them, a gesture-only take too (the driver plays it), none = none.
	TheatreUpperBody::FClipRefs Refs;
	FString Error;
	const TArray<TSharedPtr<FJsonValue>> Marks = UbJsonArray(TEXT(R"([{"name": "m002", "beats": [{"name": "b001", "kind": "perform", "variant": null},
		{"name": "b002", "kind": "idle"}]}])"));
	TestTrue(TEXT("collect"), TheatreUpperBody::CollectClipRefs(nullptr, Marks, nullptr, Refs, Error));
	TestTrue(TEXT("a perform beat counts"), Refs.HasAny() && Refs.Performs.Num() == 1 && Refs.Performs[0].Mark == TEXT("m002"));
	TestTrue(TEXT("no perform, no items: none"), TheatreUpperBody::CollectClipRefs(nullptr, UbJsonArray(TEXT(R"([{"name": "m001", "beats": []}])")), nullptr, Refs, Error)
		&& !Refs.HasAny());
	// The canonical clip list names the weapon's clip; unreadable lists say so (never a guessed path).
	TheatreUpperBody::FCatalogue Cat;
	TheatreUpperBody::ParseUpperCatalogue(TEXT(R"({"upper": {"rifle": {"fire": {"clips": ["/L/Fire.Fire"]}, "stance": {"hip": {"clips": ["/L/Hip.Hip"]}}}}})"),
		TEXT("t.json"), Cat, Error);
	TheatreUpperBody::FClipRefs Weapon;
	const TArray<TSharedPtr<FJsonValue>> UpperItems = UbJsonArray(TEXT(R"([{"name": "u001", "kind": "stance", "stance": "hip"},
		{"name": "u002", "kind": "action", "clip": "fire"}])"));
	const TArray<TSharedPtr<FJsonValue>> WeaponRows = UbJsonArray(TEXT(R"([{"prop": "/w/r", "joint": "hand_r", "weapon": "rifle"}])"));
	const TArray<TSharedPtr<FJsonValue>> NoMarks;
	TestTrue(TEXT("collect items + weapon"), TheatreUpperBody::CollectClipRefs(&UpperItems, NoMarks, &WeaponRows, Weapon, Error));
	const FString Text = TheatreUpperBody::CanonicalUpperClips(Weapon, &Cat, nullptr);
	TestEqual(TEXT("canonical"), Text, FString(TEXT("u001=rifle/stance/hip:/L/Hip.Hip\nu002=rifle/action:/L/Fire.Fire")));
	TestTrue(TEXT("unreadable"), TheatreUpperBody::CanonicalUpperClips(Weapon, nullptr, nullptr).Contains(TEXT("unreadable")));
	return true;
}

//------------------------------------------------------------------------------------------------
// Doc 108 s3.1: a `perform` beat times and plays like a look-around; a looped one repeats its clip over the authored duration (its montage
// IS the beat), and one with no duration is not played (refused, never stood still for).
//------------------------------------------------------------------------------------------------
UPPER_BODY_TEST(FUpperBodyPerformTimingTest, "Perform.Timing")
bool FUpperBodyPerformTimingTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	FOptions O;
	O.TurnRateDegS = 120.0;
	O.ResolveAnimClip = [](const FBeatInput& In, FBeatClip& OutClip, FString& OutWhyNot)
	{
		OutClip.ObjectPath = TEXT("/L/Fidget.Fidget");
		OutClip.Seconds = 2.0;
		OutClip.Source = TEXT("test");
		return In.Kind == TEXT("perform");
	};
	auto Plan = [&O](const FBeatInput& B)
	{
		TArray<FMarkInput> Marks;
		for (const TCHAR* Name : { TEXT("m001"), TEXT("m002"), TEXT("m003") })
		{
			FMarkInput M;
			M.Name = Name;
			Marks.Add(M);
		}
		Marks[1].ArrivalYawDeg = 0.0;
		Marks[1].Beats.Add(B);
		return PlanTake(Marks, O).Marks[1];
	};
	FBeatInput Once;
	Once.Name = TEXT("b001");
	Once.Kind = TEXT("perform");
	TArray<FPlayStep> Steps;
	FString Refusal;
	const FMarkPlan OnceP = Plan(Once);
	TestTrue(TEXT("once: playable"), BuildPlaySteps(OnceP, O.TurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("once: one montage step"), Steps.Num(), 1))
	{
		TestTrue(TEXT("once: montage"), Steps[0].Kind == EPlayStep::Montage);
		TestEqual(TEXT("once: the clip's length"), Steps[0].ClipSeconds, 2.0);
		TestEqual(TEXT("once: no repeat"), Steps[0].LoopCount, 1.0);
	}
	FBeatInput Looped = Once;
	Looped.bLoop = true;
	Looped.DurationSeconds = 5.0;
	TestTrue(TEXT("looped: playable"), BuildPlaySteps(Plan(Looped), O.TurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("looped: one montage step"), Steps.Num(), 1))
	{
		TestEqual(TEXT("looped: budget = the duration"), Steps[0].BudgetSeconds, 5.0);
		TestEqual(TEXT("looped: the montage IS the beat"), Steps[0].ClipSeconds, 5.0);
		TestNearlyEqual(TEXT("looped: 2.5 repeats"), Steps[0].LoopCount, 2.5, 1e-12);
	}
	FBeatInput Open = Once;
	Open.bLoop = true;
	Open.bElastic = true;
	TestFalse(TEXT("looped with no duration: refused"), BuildPlaySteps(Plan(Open), O.TurnRateDegS, Steps, Refusal));
	TestTrue(TEXT("... saying why"), Refusal.Contains(TEXT("loop")));
	return true;
}

// 2026-11-20: a stance from the shot start / to the take end is held at the recording's edges - full weight on the shot's first and
// last frames, no blend there - while a stance with its own timing keeps its blends.
UPPER_BODY_TEST(FUpperBodyHoldOpenEdgesTest, "Timing.HoldOpenStanceEdges")
bool FUpperBodyHoldOpenEdgesTest::RunTest(const FString&)
{
	namespace TUB = TheatreUpperBody;
	const double RecordStart = -5.5;
	const double RecordEnd = 25.0;
	const double ShotEnd = 10.0;
	auto Track = [](const TUB::FItem& It, const TUB::FSpan& Span)
	{
		TUB::FTrackItem TI;
		TI.Item = It;
		TI.Start = *Span.Start;
		TI.End = *Span.End;
		return TI;
	};
	auto Weight = [](const TUB::FTrackItem& TI, double T)
	{
		return TUB::SpanWeight(T, TI.Start, TI.End, TI.Item.BlendInSeconds, TI.Item.BlendOutSeconds);
	};

	// The bug: hip from the shot start, nothing after it.
	TUB::FItem Hip = UbItem(TEXT("u001"), TUB::EKind::Stance);
	Hip.Stance = TEXT("hip");
	TArray<TUB::FSpan> Spans = TUB::ResolveSpans({ Hip }, {}, TOptional<double>(ShotEnd), {});
	if (!TestEqual(TEXT("one span"), Spans.Num(), 1) || !TestTrue(TEXT("resolved"), Spans[0].Start.IsSet() && Spans[0].End.IsSet()))
	{
		return false;
	}
	TestEqual(TEXT("span itself unchanged: start"), *Spans[0].Start, 0.0);
	TestEqual(TEXT("span itself unchanged: end"), *Spans[0].End, ShotEnd);
	TUB::FTrackItem Held = Track(Hip, Spans[0]);
	TestTrue(TEXT("before the fix: the first frame is blending"), Weight(Held, 1.0 / 24.0) < 1.0);
	TUB::HoldOpenStanceEdges(Held, Spans[0], RecordStart, RecordEnd);
	TestEqual(TEXT("held from the recording's start"), Held.Start, RecordStart);
	TestEqual(TEXT("held to the recording's end"), Held.End, RecordEnd);
	TestEqual(TEXT("no blend-in"), Held.Item.BlendInSeconds, 0.0);
	TestEqual(TEXT("no blend-out"), Held.Item.BlendOutSeconds, 0.0);
	for (const double T : { RecordStart + 0.01, -0.01, 0.0, 1.0 / 24.0, ShotEnd - 1.0 / 24.0, ShotEnd, ShotEnd + 4.0 })
	{
		TestEqual(*FString::Printf(TEXT("full weight at %.3f s"), T), Weight(Held, T), 1.0);
	}

	// A stance that starts later and one that hands over to a later stance keep their blends.
	TUB::FItem Late = UbItem(TEXT("u002"), TUB::EKind::Stance);
	Late.Stance = TEXT("hip");
	Late.OffsetSeconds = 2.0;
	TUB::FItem First = UbItem(TEXT("u003"), TUB::EKind::Stance);
	First.Stance = TEXT("hip");
	TUB::FItem Ads = UbItem(TEXT("u004"), TUB::EKind::Stance);
	Ads.Stance = TEXT("ads");
	Ads.OffsetSeconds = 4.0;
	Ads.DurationSeconds = 3.0;
	Spans = TUB::ResolveSpans({ Late, First, Ads }, {}, TOptional<double>(ShotEnd), {});
	if (!TestEqual(TEXT("three spans"), Spans.Num(), 3))
	{
		return false;
	}
	TUB::FTrackItem LateTi = Track(Late, Spans[0]);
	TUB::HoldOpenStanceEdges(LateTi, Spans[0], RecordStart, RecordEnd);
	TestEqual(TEXT("late: start kept"), LateTi.Start, 2.0);
	TestEqual(TEXT("late: blend-in kept"), LateTi.Item.BlendInSeconds, TUB::GDefaultBlendSeconds);
	TUB::FTrackItem FirstTi = Track(First, Spans[1]);
	TUB::HoldOpenStanceEdges(FirstTi, Spans[1], RecordStart, RecordEnd);
	TestEqual(TEXT("handing over: held from the recording's start"), FirstTi.Start, RecordStart);
	TestEqual(TEXT("handing over: ends at the next stance"), FirstTi.End, 2.0);
	TestEqual(TEXT("handing over: blend-out kept"), FirstTi.Item.BlendOutSeconds, TUB::GDefaultBlendSeconds);
	TUB::FTrackItem AdsTi = Track(Ads, Spans[2]);
	TUB::HoldOpenStanceEdges(AdsTi, Spans[2], RecordStart, RecordEnd);
	TestEqual(TEXT("duration: end kept"), AdsTi.End, 7.0);
	TestEqual(TEXT("duration: blend-out kept"), AdsTi.Item.BlendOutSeconds, TUB::GDefaultBlendSeconds);

	// An action from the shot start is not a stance: untouched.
	TUB::FItem Fire = UbItem(TEXT("u005"), TUB::EKind::Action);
	Fire.Clip = TEXT("fire");
	TUB::FSpan FireSpan;
	FireSpan.Start = 0.0;
	FireSpan.End = 1.0;
	FireSpan.EndRule = TEXT("clip");
	TUB::FTrackItem FireTi = Track(Fire, FireSpan);
	TUB::HoldOpenStanceEdges(FireTi, FireSpan, RecordStart, RecordEnd);
	TestEqual(TEXT("action: start kept"), FireTi.Start, 0.0);
	TestEqual(TEXT("action: blend-in kept"), FireTi.Item.BlendInSeconds, TUB::GDefaultBlendSeconds);
	return true;
}

#undef UPPER_BODY_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
