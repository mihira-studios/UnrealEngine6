// Copyright Mihira Visual Labs Pvt Ltd.

// Set dressing proposal, editor side (brief 138, lane A2). No Python is called by any test here: the view and the kit mesh
// are fake JSON shaped to the frozen contract ("dressing_proposal_view/1").
//   Theatre.Dressing.ViewParse      view JSON -> structs; unknown fields ignored; wrong format refused
//   Theatre.Dressing.KitMeshParse   get_kit_item_mesh JSON (flat / nested triangles, bounds, bad indices)
//   Theatre.Dressing.PartFit        mesh local bounds -> component transform reproduces the part box within 0.01 cm
//   Theatre.Dressing.RayPick        analytic hover pick: hits, misses, nearest wins, placed entries ignored
//   Theatre.Dressing.HoverState     console > row > viewport; a late row-leave does not clear a newer row
//   Theatre.Dressing.Registration   catalog line: Retry only on "failed"; "partial" lists refused items + the propose-again hint
//   Theatre.Dressing.ChatSurface    chat context.surface = "dressing" only in Set Design with the stage's proposal OPEN
//   Theatre.Dressing.GhostLook      stencil per group, hover = stencil 254 + the display-name label, restore on remove
//   Theatre.Dressing.KitMeshes      CALLS PYTHON (assetlib.get_kit_item_mesh) for every props kit item in kit.json and builds
//                                   the ghost mesh: the drawable / not-drawable list. Skipped when theatre_py lacks the handler.
//   Theatre.Dressing.AcceptRevert   a real USD stage actor: a failing Work inside RunAcceptTransaction leaves the layer
//                                   text identical, no undo / redo entry; a succeeding one is ONE undo step back to it
//
// Run: -ExecCmds="Automation RunTests Theatre.Dressing; Quit"

#include "SetDesign/TheatreDressingProposal.h"
#include "SetDesign/TheatreDressingView.h"
#include "ScopedTransaction.h"
#include "SetDesign/TheatreGhostLook.h"
#include "TheatreTransientAssetCache.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreStatics.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "USDIncludesEnd.h"
#endif

namespace TheatreDressingTests
{
	const TCHAR* FakeView = TEXT(R"JSON(
{
  "format": "dressing_proposal_view/1",
  "stage_path": "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda",
  "sequence": "sc_02",
  "proposal_id": "dp_0001",
  "revision": 3,
  "state": "OPEN",
  "source": "seed",
  "a_future_field": {"nested": [1, 2, 3]},
  "entries": [
    {
      "entry_id": "e1", "dressing_id": "d_bed", "item_key": "bed", "name": "Hotel bed", "code": "bed_hotel",
      "kind": "prop", "reason": "The scene says the room has a bed.\nSecond line.", "category": "background",
      "status": "proposed", "size_cm": {"w": 160, "d": 210, "h": 55}, "location_cm": [100, 200, 0], "yaw_deg": 90,
      "stand_in": {"kind": "dprim", "kit_item": "cube", "kit_item_type": "props", "unknown": true},
      "parts": [{"kit_item": "cube", "kit_item_type": "props", "center_cm": [100, 200, 27.5], "size_cm": [160, 210, 55],
                 "rotation_quat": [0, 0, 0.7071068, 0.7071068], "extra": "ignored"}],
      "box_cm": {"center": [100, 200, 27.5], "size": [160, 210, 55], "yaw_deg": 90},
      "unknown_entry_field": 42
    },
    {
      "entry_id": "e2", "dressing_id": "d_lamp", "name": "Lamp", "status": "placed",
      "size_cm": {"w": 30, "d": 30, "h": 150}, "location_cm": [0, 0, 0],
      "parts": [{"kit_item": "cylinder", "center_cm": [0, 0, 75], "size_cm": [30, 30, 150], "rotation_quat": [0, 0, 0, 1]}]
    },
    {"no_entry_id": "dropped"}
  ],
  "warnings": ["two items overlap", {"code": "W_SIZE", "message": "size guessed"}],
  "registration": {"state": "partial", "registration_key": "dp_0001:3", "message": "1 refused",
                   "items": [{"dressing_id": "d_bed", "status": "registered", "error_code": "", "message": ""},
                             {"dressing_id": "d_lamp", "status": "refused", "error_code": "E_DUP", "message": "dup"}]}
}
)JSON");

	/** The 8 corners of a local box pushed through a transform, as one world AABB, plus the max corner error to the part box. */
	double MaxCornerError(const FBox& Local, const FTransform& Xf, const FTheatreDressingPart& Part)
	{
		double Max = 0.0;
		const FVector Half = Part.SizeCm * 0.5;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector L((Corner & 1) ? Local.Max.X : Local.Min.X, (Corner & 2) ? Local.Max.Y : Local.Min.Y, (Corner & 4) ? Local.Max.Z : Local.Min.Z);
			const FVector Want = Part.CenterCm + Part.Rotation.RotateVector(FVector((Corner & 1) ? Half.X : -Half.X, (Corner & 2) ? Half.Y : -Half.Y, (Corner & 4) ? Half.Z : -Half.Z));
			Max = FMath::Max(Max, FVector::Dist(Xf.TransformPosition(L), Want));
		}
		return Max;
	}

	FTheatreDressingEntry BoxEntry(const FString& Id, const FVector& Center, const FVector& Size, const FString& Status = TEXT("proposed"))
	{
		FTheatreDressingEntry E;
		E.EntryId = Id;
		E.Status = Status;
		FTheatreDressingPart P;
		P.KitItem = TEXT("cube");
		P.CenterCm = Center;
		P.SizeCm = Size;
		E.Parts.Add(P);
		return E;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingViewParseTest, "Theatre.Dressing.ViewParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingViewParseTest::RunTest(const FString&)
{
	FTheatreDressingView V;
	FString Error;
	if (!TestTrue(TEXT("the fake view parses"), TheatreDressing::ParseView(TheatreDressingTests::FakeView, V, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("valid"), V.bValid);
	TestTrue(TEXT("open"), V.IsOpen());
	TestEqual(TEXT("proposal id"), V.ProposalId, FString(TEXT("dp_0001")));
	TestEqual(TEXT("revision"), V.Revision, 3);
	TestEqual(TEXT("sequence"), V.Sequence, FString(TEXT("sc_02")));
	TestEqual(TEXT("an entry with no entry_id is dropped"), V.Entries.Num(), 2);
	const FTheatreDressingEntry* Bed = V.FindEntry(TEXT("e1"));
	if (TestNotNull(TEXT("e1"), Bed))
	{
		TestEqual(TEXT("display name"), Bed->Name, FString(TEXT("Hotel bed")));
		TestTrue(TEXT("proposed"), Bed->IsProposed());
		TestEqual(TEXT("size w d h"), Bed->SizeCm, FVector(160, 210, 55));
		TestEqual(TEXT("location"), Bed->LocationCm, FVector(100, 200, 0));
		TestEqual(TEXT("yaw"), Bed->YawDeg, 90.0);
		TestEqual(TEXT("stand-in kit item"), Bed->StandInKitItem, FString(TEXT("cube")));
		TestEqual(TEXT("one part"), Bed->Parts.Num(), 1);
		if (Bed->Parts.Num() == 1)
		{
			TestEqual(TEXT("part center"), Bed->Parts[0].CenterCm, FVector(100, 200, 27.5));
			TestTrue(TEXT("part rotation = 90 deg about Z"), Bed->Parts[0].Rotation.Equals(FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI), 1e-5));
		}
		TestTrue(TEXT("box"), Bed->bHasBox);
	}
	const FTheatreDressingEntry* Lamp = V.FindEntry(TEXT("e2"));
	if (TestNotNull(TEXT("e2"), Lamp))
	{
		TestFalse(TEXT("placed is not proposed"), Lamp->IsProposed());
		TestEqual(TEXT("a part with no kit_item_type defaults to props"), Lamp->Parts[0].KitItemType, FString(TEXT("props")));
		TestFalse(TEXT("no box_cm -> no box"), Lamp->bHasBox);
	}
	TestEqual(TEXT("warnings: string and structured"), V.Warnings.Num(), 2);
	if (V.Warnings.Num() == 2)
	{
		TestEqual(TEXT("structured warning shows its message"), V.Warnings[1], FString(TEXT("size guessed")));
	}
	TestTrue(TEXT("registration present"), V.Registration.bPresent);
	TestTrue(TEXT("partial parsed"), V.Registration.IsPartial());
	TestEqual(TEXT("registration key"), V.Registration.RegistrationKey, FString(TEXT("dp_0001:3")));
	TestEqual(TEXT("registration items"), V.Registration.Items.Num(), 2);

	FTheatreDressingView Empty;
	TestTrue(TEXT("a NONE view with nothing else parses"), TheatreDressing::ParseView(TEXT("{\"format\":\"dressing_proposal_view/1\",\"state\":\"NONE\",\"registration\":null}"), Empty, Error));
	TestFalse(TEXT("NONE is not open"), Empty.IsOpen());
	TestFalse(TEXT("null registration -> absent"), Empty.Registration.bPresent);

	FTheatreDressingView Wrong;
	TestFalse(TEXT("another format is refused"), TheatreDressing::ParseView(TEXT("{\"format\":\"blocking_proposal/1\"}"), Wrong, Error));
	TestFalse(TEXT("not JSON is refused"), TheatreDressing::ParseView(TEXT("Traceback: boom"), Wrong, Error));

	FTheatreDressingPoll Poll;
	TestTrue(TEXT("poll parses"), TheatreDressing::ParsePoll(TEXT("{\"state\":\"done\",\"proposal_id\":\"dp_0001\",\"seconds\":1.5,\"registration\":{\"state\":\"registered\",\"registration_key\":\"dp_0001:3\",\"items\":[]}}"), Poll, Error));
	TestEqual(TEXT("poll state"), Poll.State, FString(TEXT("done")));
	TestEqual(TEXT("poll registration"), Poll.Registration.State, FString(TEXT("registered")));

	TestEqual(TEXT("reason trimmed to one line"), TheatreDressing::TrimReason(TEXT("a\nb c d e f g"), 8), FString(TEXT("a b c...")));
	TestEqual(TEXT("last error line"), TheatreDressing::LastErrorLine(TEXT("Traceback (most recent call last):\n  File x\nDressingError: STALE revision\n")),
		FString(TEXT("DressingError: STALE revision")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingKitMeshParseTest, "Theatre.Dressing.KitMeshParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingKitMeshParseTest::RunTest(const FString&)
{
	FTheatreKitMeshData M;
	FString Error;
	TestTrue(TEXT("flat triangles"), TheatreDressing::ParseKitMesh(
		TEXT("{\"kit_item\":\"wedge\",\"vertices_cm\":[[0,0,0],[100,0,0],[0,100,0],[0,0,50]],\"triangles\":[0,1,2,0,2,3],\"bounds_cm\":{\"min\":[0,0,0],\"max\":[100,100,50]},\"x\":1}"), M, Error));
	TestEqual(TEXT("4 vertices"), M.Vertices.Num(), 4);
	TestEqual(TEXT("6 indices"), M.Triangles.Num(), 6);
	TestEqual(TEXT("authored bounds win"), M.LocalBounds.Max, FVector(100, 100, 50));

	TestTrue(TEXT("nested triangles, no bounds -> vertex box"), TheatreDressing::ParseKitMesh(
		TEXT("{\"vertices_cm\":[[-1,-2,-3],[4,5,6],[0,1,0]],\"triangles\":[[0,1,2]]}"), M, Error));
	TestEqual(TEXT("vertex box min"), M.LocalBounds.Min, FVector(-1, -2, -3));

	TestFalse(TEXT("index out of range"), TheatreDressing::ParseKitMesh(TEXT("{\"vertices_cm\":[[0,0,0],[1,0,0],[0,1,0]],\"triangles\":[0,1,3]}"), M, Error));
	TestFalse(TEXT("not a multiple of 3"), TheatreDressing::ParseKitMesh(TEXT("{\"vertices_cm\":[[0,0,0],[1,0,0],[0,1,0]],\"triangles\":[0,1,2,0]}"), M, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingPartFitTest, "Theatre.Dressing.PartFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingPartFitTest::RunTest(const FString&)
{
	using namespace TheatreDressingTests;
	struct FCase { const TCHAR* Name; FBox Local; FVector Center; FVector Size; FQuat Rotation; };
	const FQuat Odd = (FQuat(FVector::UpVector, FMath::DegreesToRadians(37.0)) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(12.5))
		* FQuat(FVector::RightVector, FMath::DegreesToRadians(-71.0))).GetNormalized();
	const FCase Cases[] = {
		{TEXT("centred kit cube, no rotation"), FBox(FVector(-50), FVector(50)), FVector(100, 200, 27.5), FVector(160, 210, 55), FQuat::Identity},
		{TEXT("centred kit cube, yaw 90"), FBox(FVector(-50), FVector(50)), FVector(-3000.25, 812.5, 40), FVector(160, 210, 55), FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI)},
		{TEXT("off-centre pivot (base at z=0), arbitrary rotation"), FBox(FVector(-50, -50, 0), FVector(50, 50, 100)), FVector(12345.6, -6543.2, 789.0), FVector(33.3, 250.0, 7.5), Odd},
		{TEXT("asymmetric bounds, far from origin"), FBox(FVector(3, -20, 5), FVector(103, 80, 45)), FVector(-50000, 120000, -350), FVector(1, 999, 12), Odd.Inverse()},
	};
	for (const FCase& C : Cases)
	{
		FTheatreDressingPart Part;
		Part.CenterCm = C.Center;
		Part.SizeCm = C.Size;
		Part.Rotation = C.Rotation;
		const FTransform Xf = TheatreDressing::FitPartTransform(C.Local, Part);
		const double Err = MaxCornerError(C.Local, Xf, Part);
		AddInfo(FString::Printf(TEXT("%s: max corner error %.6f cm"), C.Name, Err));
		TestTrue(FString::Printf(TEXT("%s: every corner within 0.01 cm of the part box"), C.Name), Err <= 0.01);
	}

	// A flat axis (the kit plane): scale 1 there, the other two still fit; the flat axis lands on the box centre plane.
	FTheatreDressingPart Plane;
	Plane.CenterCm = FVector(10, 20, 30);
	Plane.SizeCm = FVector(400, 300, 0);
	Plane.Rotation = FQuat(FVector::UpVector, FMath::DegreesToRadians(30.0));
	const FBox Flat(FVector(-50, -50, 0), FVector(50, 50, 0));
	const FTransform PlaneXf = TheatreDressing::FitPartTransform(Flat, Plane);
	TestEqual(TEXT("flat axis keeps scale 1"), PlaneXf.GetScale3D().Z, 1.0);
	TestTrue(TEXT("plane corners within 0.01 cm"), MaxCornerError(Flat, PlaneXf, Plane) <= 0.01);

	// World bounds of a part = its rotated box.
	const FBox WB = TheatreDressing::PartWorldBounds(Plane);
	TestTrue(TEXT("part world bounds contain the centre"), WB.IsInsideOrOn(Plane.CenterCm));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingRayPickTest, "Theatre.Dressing.RayPick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingRayPickTest::RunTest(const FString&)
{
	using namespace TheatreDressingTests;
	TArray<FTheatreDressingEntry> Entries;
	Entries.Add(BoxEntry(TEXT("near"), FVector(500, 0, 50), FVector(100, 100, 100)));
	Entries.Add(BoxEntry(TEXT("far"), FVector(1000, 0, 50), FVector(100, 100, 100)));
	Entries.Add(BoxEntry(TEXT("placed"), FVector(200, 0, 50), FVector(100, 100, 100), TEXT("placed")));
	const FVector Eye(0, 0, 50);
	TestEqual(TEXT("nearest proposed entry wins; placed ignored"), TheatreDressing::PickEntry(Eye, FVector::ForwardVector, Entries), FString(TEXT("near")));
	TestEqual(TEXT("a miss is empty"), TheatreDressing::PickEntry(Eye, FVector::RightVector, Entries), FString());
	TestEqual(TEXT("behind the eye is a miss"), TheatreDressing::PickEntry(FVector(2000, 0, 50), FVector::ForwardVector, Entries), FString());

	// Rotated box: a ray down through the unrotated box's corner region (x' = y' = 45) misses the 45-degree one.
	FTheatreDressingPart Rot;
	Rot.CenterCm = FVector(500, 0, 0);
	Rot.SizeCm = FVector(100, 100, 100);
	Rot.Rotation = FQuat(FVector::UpVector, UE_DOUBLE_PI / 4.0);
	double D = 0;
	Rot.Rotation = FQuat::Identity;
	TestTrue(TEXT("unrotated box: the same ray hits"), TheatreDressing::RayHitsPart(FVector(545, 45, 500), -FVector::UpVector, Rot, D));
	Rot.Rotation = FQuat(FVector::UpVector, UE_DOUBLE_PI / 4.0);
	TestFalse(TEXT("rotated box: corner ray misses"), TheatreDressing::RayHitsPart(FVector(545, 45, 500), -FVector::UpVector, Rot, D));
	TestTrue(TEXT("rotated box: centre ray hits"), TheatreDressing::RayHitsPart(FVector(0, 0, 0), FVector::ForwardVector, Rot, D));
	TestTrue(TEXT("rotated box: entry distance = centre - half diagonal"), FMath::IsNearlyEqual(D, 500.0 - 50.0 * UE_DOUBLE_SQRT_2, 0.01));

	// A flat part (plane) can still be hovered from above.
	FTheatreDressingPart Flat;
	Flat.CenterCm = FVector(0, 0, 0);
	Flat.SizeCm = FVector(200, 200, 0);
	TestTrue(TEXT("flat part hit from above"), TheatreDressing::RayHitsPart(FVector(10, 10, 500), -FVector::UpVector, Flat, D));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingHoverStateTest, "Theatre.Dressing.HoverState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingHoverStateTest::RunTest(const FString&)
{
	FTheatreDressingHover H;
	TestEqual(TEXT("nothing hovered"), H.Effective(), FString());
	H.SetViewport(TEXT("a"));
	TestEqual(TEXT("viewport alone"), H.Effective(), FString(TEXT("a")));
	H.SetRow(TEXT("b"));
	TestEqual(TEXT("row beats viewport"), H.Effective(), FString(TEXT("b")));
	H.SetConsole(TEXT("c"));
	TestEqual(TEXT("console beats row"), H.Effective(), FString(TEXT("c")));
	H.SetConsole(TEXT("NONE"));
	TestEqual(TEXT("console none releases its hold"), H.Effective(), FString(TEXT("b")));
	H.SetRow(TEXT("d"));
	H.ClearRow(TEXT("b")); // the leave of the previous row arrives after the next row's enter
	TestEqual(TEXT("a late leave of another row keeps the newer row"), H.Effective(), FString(TEXT("d")));
	H.ClearRow(TEXT("d"));
	TestEqual(TEXT("row cleared -> viewport again"), H.Effective(), FString(TEXT("a")));
	H.SetConsole(TEXT("gone"));
	H.Prune(TSet<FString>{TEXT("a")});
	TestEqual(TEXT("a console hover of a vanished entry is pruned"), H.Effective(), FString(TEXT("a")));
	H.Prune(TSet<FString>{});
	TestEqual(TEXT("everything pruned"), H.Effective(), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingRegistrationTest, "Theatre.Dressing.Registration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingRegistrationTest::RunTest(const FString&)
{
	FTheatreDressingView V;
	FString Error;
	if (!TestTrue(TEXT("the fake view parses"), TheatreDressing::ParseView(TheatreDressingTests::FakeView, V, Error)))
	{
		AddError(Error);
		return false;
	}
	// partial: no Retry (same key = same fingerprint = the registrar's earlier answer); refused items named + the hint.
	TestFalse(TEXT("partial offers no retry"), V.Registration.OffersRetry());
	const FString Partial = TheatreDressing::FormatRegistrationText(V.Registration, V.Entries);
	TestTrue(TEXT("partial line starts with the state"), Partial.StartsWith(TEXT("Catalog: partial - 1 refused")));
	TestTrue(TEXT("refused item by display name + message"), Partial.Contains(TEXT("refused: Lamp - dup")));
	TestFalse(TEXT("a registered item is not listed as refused"), Partial.Contains(TEXT("Hotel bed")));
	TestTrue(TEXT("the propose-again hint"), Partial.EndsWith(TheatreDressing::PartialRegistrationHint));

	FTheatreDressingRegistration Unknown = V.Registration;
	Unknown.Items[1].DressingId = TEXT("d_gone");
	Unknown.Items[1].Message.Reset();
	TestTrue(TEXT("no entry -> dressing_id; no message -> error code"),
		TheatreDressing::FormatRegistrationText(Unknown, V.Entries).Contains(TEXT("refused: d_gone - E_DUP")));

	FTheatreDressingRegistration Failed;
	Failed.bPresent = true;
	Failed.State = TEXT("failed");
	Failed.Message = TEXT("connection refused");
	TestTrue(TEXT("failed offers retry"), Failed.OffersRetry());
	TestEqual(TEXT("failed line"), TheatreDressing::FormatRegistrationText(Failed, V.Entries), FString(TEXT("Catalog: failed - connection refused")));

	// failed because the registrar refused every item (a per-item answer): a retry would replay it -> no Retry, items listed.
	FTheatreDressingRegistration AllRefused = V.Registration;
	AllRefused.State = TEXT("failed");
	AllRefused.Message = TEXT("Nothing was registered: the registrar refused every item.");
	AllRefused.Items[0].Status = TEXT("refused");
	AllRefused.Items[0].Message = TEXT("bad code");
	TestFalse(TEXT("failed with per-item refusals offers no retry"), AllRefused.OffersRetry());
	const FString AllRefusedLine = TheatreDressing::FormatRegistrationText(AllRefused, V.Entries);
	TestTrue(TEXT("all-refused lists the bed"), AllRefusedLine.Contains(TEXT("refused: Hotel bed - bad code")));
	TestTrue(TEXT("all-refused carries the hint"), AllRefusedLine.EndsWith(TheatreDressing::PartialRegistrationHint));

	// partial with no refused item (registered, catalog rows pending): no item lines, no propose-again hint, no Retry.
	FTheatreDressingRegistration Pending = V.Registration;
	Pending.Message = TEXT("Registered in the registry, but the catalog rows are not written yet.");
	Pending.Items[1].Status = TEXT("registered");
	TestFalse(TEXT("pending projection offers no retry"), Pending.OffersRetry());
	TestEqual(TEXT("pending projection line"), TheatreDressing::FormatRegistrationText(Pending, V.Entries),
		FString(TEXT("Catalog: partial - Registered in the registry, but the catalog rows are not written yet.")));

	for (const TCHAR* State : {TEXT("none"), TEXT("running"), TEXT("registered")})
	{
		FTheatreDressingRegistration R;
		R.bPresent = true;
		R.State = State;
		TestFalse(FString::Printf(TEXT("%s offers no retry"), State), R.OffersRetry());
		TestEqual(FString::Printf(TEXT("%s line"), State), TheatreDressing::FormatRegistrationText(R, V.Entries), FString::Printf(TEXT("Catalog: %s"), State));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingChatSurfaceTest, "Theatre.Dressing.ChatSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingChatSurfaceTest::RunTest(const FString&)
{
	TestEqual(TEXT("Set Design + open proposal -> dressing"), TheatreDressing::ChatSurfaceFor(true, true), FString(TEXT("dressing")));
	TestEqual(TEXT("Shot Design + open proposal -> none"), TheatreDressing::ChatSurfaceFor(false, true), FString());
	TestEqual(TEXT("Set Design, no open proposal -> none"), TheatreDressing::ChatSurfaceFor(true, false), FString());
	TestEqual(TEXT("neither -> none"), TheatreDressing::ChatSurfaceFor(false, false), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingGhostLookTest, "Theatre.Dressing.GhostLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingGhostLookTest::RunTest(const FString&)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	IConsoleVariable* LookVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Ghost.Look"));
	if (!TestNotNull(TEXT("editor world"), World) || !TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("Theatre.Ghost.Look"), LookVar))
	{
		return false;
	}
	TestEqual(TEXT("dressing ghosts default to look B (2)"), LookVar->GetInt(), 2);

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.bHideFromSceneOutliner = true;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!TestNotNull(TEXT("actor"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		TheatreGhostLook::RemoveGroup(TEXT("test_a"));
		TheatreGhostLook::RemoveGroup(TEXT("test_b"));
		World->DestroyActor(Actor);
	};
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transient);
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	auto MakeMesh = [&](const FVector& At)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Cube);
		C->SetupAttachment(Root);
		C->RegisterComponent();
		C->SetWorldLocation(At);
		return C;
	};
	UStaticMeshComponent* A = MakeMesh(FVector(0, 0, 0));
	UStaticMeshComponent* B = MakeMesh(FVector(500, 0, 0));
	A->SetCustomDepthStencilValue(7); // the original value must come back on remove

	TheatreGhostLook::SetGroup(TEXT("test_a"), TEXT("Hotel bed"), {A});
	TheatreGhostLook::SetGroup(TEXT("test_b"), TEXT("Lamp"), {B});
	TestEqual(TEXT("look B applied"), TheatreGhostLook::GetAppliedLook(), 2);
	TestTrue(TEXT("custom depth on"), A->bRenderCustomDepth != 0);
	const int32 StencilA = TheatreGhostLook::GetGroupStencil(TEXT("test_a"));
	const int32 StencilB = TheatreGhostLook::GetGroupStencil(TEXT("test_b"));
	TestTrue(TEXT("group stencils in the ghost band 128..253 (clear of Matte View's 1..N and 255) and distinct"), StencilA >= 128 && StencilA <= 253 && StencilB >= 128 && StencilB <= 253 && StencilA != StencilB);
	TestEqual(TEXT("no label before hover"), TheatreGhostLook::GetVisibleLabel(), FString());

	TheatreGhostLook::SetHovered(TEXT("test_a"));
	TestEqual(TEXT("hovered group gets stencil 254"), TheatreGhostLook::GetGroupStencil(TEXT("test_a")), 254);
	TestEqual(TEXT("the other group keeps its stencil"), TheatreGhostLook::GetGroupStencil(TEXT("test_b")), StencilB);
	TestEqual(TEXT("label = the display name"), TheatreGhostLook::GetVisibleLabel(), FString(TEXT("Hotel bed")));

	TheatreGhostLook::SetHovered(TEXT("test_b"));
	TestEqual(TEXT("hover moves: A back to its stencil"), TheatreGhostLook::GetGroupStencil(TEXT("test_a")), StencilA);
	TestEqual(TEXT("only ONE label, now the lamp's"), TheatreGhostLook::GetVisibleLabel(), FString(TEXT("Lamp")));

	TheatreGhostLook::SetHovered(TEXT("not_a_group"));
	TestEqual(TEXT("hovering an unknown key hovers nothing"), TheatreGhostLook::GetHovered(), FString());
	TestEqual(TEXT("no label"), TheatreGhostLook::GetVisibleLabel(), FString());

	TheatreGhostLook::RemoveGroup(TEXT("test_a"));
	TestEqual(TEXT("removed group: original stencil restored"), A->CustomDepthStencilValue, 7);
	TestFalse(TEXT("removed group: custom depth back off"), A->bRenderCustomDepth != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingKitMeshesTest, "Theatre.Dressing.KitMeshes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingKitMeshesTest::RunTest(const FString&)
{
	const FString PyApi = FPlatformMisc::GetEnvironmentVariable(TEXT("THEATRE_PY_API"));
	const FString Handler = FPaths::Combine(PyApi, TEXT("theatre_py"), TEXT("python"), TEXT("assetlib"), TEXT("get_kit_item_mesh.py"));
	if (PyApi.IsEmpty() || !FPaths::FileExists(Handler))
	{
		AddWarning(FString::Printf(TEXT("skipped: no %s (THEATRE_PY_API='%s')"), *Handler, *PyApi));
		return true;
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!TestTrue(TEXT("Theatre plugin"), Plugin.IsValid()))
	{
		return false;
	}
	const FString KitRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetContentDir(), TEXT("BlockoutKit")));
	FString KitText;
	TSharedPtr<FJsonObject> Kit;
	if (!TestTrue(TEXT("kit.json readable"), FFileHelper::LoadFileToString(KitText, *FPaths::Combine(KitRoot, TEXT("kit.json"))))
		|| !TestTrue(TEXT("kit.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(KitText), Kit) && Kit.IsValid()))
	{
		return false;
	}
	TArray<FString> Drawable, NotDrawable;
	for (const TSharedPtr<FJsonValue>& Row : Kit->GetArrayField(TEXT("items")))
	{
		const TSharedPtr<FJsonObject> R = Row->AsObject();
		if (!R.IsValid() || R->GetStringField(TEXT("type")) != TEXT("props"))
		{
			continue;
		}
		const FString Name = R->GetStringField(TEXT("name"));
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("kit_item"), Name);
		Kwargs->SetStringField(TEXT("kit_item_type"), TEXT("props"));
		Kwargs->SetStringField(TEXT("kit_root"), KitRoot);
		FString Json, Error;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("assetlib.get_kit_item_mesh"), Kwargs, Json, Error))
		{
			NotDrawable.Add(FString::Printf(TEXT("%s (python: %s)"), *Name, *TheatreDressing::LastErrorLine(Error)));
			continue;
		}
		FTheatreKitMeshData Data;
		if (!TheatreDressing::ParseKitMesh(Json, Data, Error))
		{
			NotDrawable.Add(FString::Printf(TEXT("%s (parse: %s)"), *Name, *Error));
			continue;
		}
		UE::Geometry::FDynamicMesh3 Mesh;
		FString Note;
		if (!TheatreDressing::BuildKitDynamicMesh(Data, Mesh, Note) || !Data.LocalBounds.IsValid)
		{
			NotDrawable.Add(FString::Printf(TEXT("%s (mesh: %s)"), *Name, *Note));
			continue;
		}
		const FBox VertexBox(Data.Vertices);
		const double BoundsGap = FMath::Max((VertexBox.Min - Data.LocalBounds.Min).GetAbsMax(), (VertexBox.Max - Data.LocalBounds.Max).GetAbsMax());
		AddInfo(FString::Printf(TEXT("%s: %d tris (%d sent), bounds %s, vertex box vs bounds %.4f cm%s%s"), *Name, Mesh.TriangleCount(),
			Data.Triangles.Num() / 3, *Data.LocalBounds.ToString(), BoundsGap, Note.IsEmpty() ? TEXT("") : TEXT(", note: "), *Note));
		TestFalse(FString::Printf(TEXT("%s: winding is outward as the contract says"), *Name), Note.Contains(TEXT("inward")));
		Drawable.Add(Name);
	}
	AddInfo(FString::Printf(TEXT("DRAWABLE (%d): %s"), Drawable.Num(), *FString::Join(Drawable, TEXT(", "))));
	AddInfo(FString::Printf(TEXT("NOT DRAWABLE (%d): %s"), NotDrawable.Num(), NotDrawable.IsEmpty() ? TEXT("none") : *FString::Join(NotDrawable, TEXT("; "))));
	TestTrue(TEXT("every props kit item is drawable from its real mesh"), NotDrawable.IsEmpty());
	return true;
}

#if USE_USD_SDK
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreDressingAcceptRevertTest, "Theatre.Dressing.AcceptRevert",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreDressingAcceptRevertTest::RunTest(const FString&)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UTransactor* Trans = GEditor ? GEditor->Trans.Get() : nullptr;
	if (!TestNotNull(TEXT("editor world"), World) || !TestNotNull(TEXT("transaction buffer"), Trans))
	{
		return false;
	}
	// Finish any startup async load first: UndoTransaction ends in UEdGraphPin::SanitizePinsPostUndoRedo, which ensures no
	// graph pin is mid-resolution - a package still loading in the background (run after the AgentChat + AssetLibrary
	// tests, ~3 s into the session) tripped that engine ensure and failed this test. Not a dressing defect.
	FlushAsyncLoading();
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TheatreDressing"), TEXT("accept_revert.usda")));
	TestTrue(TEXT("write the test layer"), FFileHelper::SaveStringToFile(
		FString(TEXT("#usda 1.0\n(\n    defaultPrim = \"world\"\n)\n\ndef Xform \"world\"\n{\n}\n")), *File));

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AUsdStageActor* Actor = World->SpawnActor<AUsdStageActor>(Params);
	if (!TestNotNull(TEXT("stage actor"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Actor->SetRootLayer(FString());
		World->DestroyActor(Actor);
	};
	// Before SetRootLayer, as Theatre's own stage actors do: left to the engine default, this test created a dirty
	// /Game/UsdAssetCache asset in the running project's Content (seen in Theatre.exe, 2026-12-01).
	TheatreTransientAssetCache::Apply(*Actor);
	Actor->SetRootLayer(File);
	UE::FUsdStage Stage = Actor->GetUsdStage();
	if (!TestTrue(TEXT("stage opened"), (bool)Stage))
	{
		return false;
	}
	auto LayerText = [&Stage]()
	{
		std::string Text;
		pxr::SdfLayerRefPtr(Stage.GetRootLayer())->ExportToString(&Text);
		return FString(UTF8_TO_TCHAR(Text.c_str()));
	};
	auto Place = [&Stage](const TCHAR* Path)
	{
		return (bool)Stage.DefinePrim(UE::FSdfPath(Path), TEXT("Xform"));
	};

	const FString Before = LayerText();
	const int32 Queue0 = Trans->GetQueueLength();

	// 1. A batch that writes two placements and then fails: master text identical, nothing in the buffer, no redo.
	const FTheatreDressingTransactionOutcome Fail = TheatreDressing::RunAcceptTransaction(FText::FromString(TEXT("Accept set dressing (test)")), Actor,
		[&](FString& OutError)
		{
			Place(TEXT("/world/dress_a_1"));
			Place(TEXT("/world/dress_b_1"));
			OutError = TEXT("forced failure after two placements");
			return false;
		});
	TestTrue(TEXT("fail: a transaction was opened"), Fail.bOpened);
	TestFalse(TEXT("fail: work reported failure"), Fail.bWorkOk);
	TestTrue(TEXT("fail: reverted"), Fail.bReverted);
	TestFalse(TEXT("fail: placement a gone"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_a_1"))));
	TestFalse(TEXT("fail: placement b gone"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_b_1"))));
	TestEqual(TEXT("fail: layer text identical to before"), LayerText(), Before);
	TestEqual(TEXT("fail: undo buffer length unchanged"), Trans->GetQueueLength(), Queue0);
	TestEqual(TEXT("fail: no redo entry"), Trans->GetUndoCount(), 0);
	AddInfo(FString::Printf(TEXT("fail outcome: %s"), *Fail.Error));

	// 2. A batch that succeeds: ONE new transaction; one undo removes every placement and restores the text.
	const FTheatreDressingTransactionOutcome Ok = TheatreDressing::RunAcceptTransaction(FText::FromString(TEXT("Accept set dressing (test)")), Actor,
		[&](FString&)
		{
			return Place(TEXT("/world/dress_a_1")) && Place(TEXT("/world/dress_b_1")) && Place(TEXT("/world/dress_c_1"));
		});
	TestTrue(TEXT("ok: work ok"), Ok.bWorkOk);
	TestEqual(TEXT("ok: ONE transaction added"), Trans->GetQueueLength(), Queue0 + 1);
	TestTrue(TEXT("ok: placements present"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_c_1"))));
	TestTrue(TEXT("ok: one undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("ok: undone placement a"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_a_1"))));
	TestFalse(TEXT("ok: undone placement c"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_c_1"))));
	TestEqual(TEXT("ok: one undo restores the layer text"), LayerText(), Before);
	TestTrue(TEXT("ok: redo puts them back"), GEditor->RedoTransaction());
	TestTrue(TEXT("ok: redone placement c"), (bool)Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/dress_c_1"))));
	GEditor->UndoTransaction(/*bCanRedo*/ false); // leave the buffer as found

	// 3. Refused while another transaction is open: Work never runs.
	bool bRan = false;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("outer (test)")));
		const FTheatreDressingTransactionOutcome Nested = TheatreDressing::RunAcceptTransaction(FText::FromString(TEXT("nested")), Actor,
			[&](FString&) { bRan = true; return true; });
		TestFalse(TEXT("nested: not opened"), Nested.bOpened);
		Outer.Cancel();
	}
	TestFalse(TEXT("nested: work did not run"), bRan);
	return true;
}
#endif	  // USE_USD_SDK

#endif	  // WITH_DEV_AUTOMATION_TESTS
