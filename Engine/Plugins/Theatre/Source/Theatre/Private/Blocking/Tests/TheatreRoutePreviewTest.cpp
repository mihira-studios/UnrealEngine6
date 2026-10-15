// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRoutePreviewLayer.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE parts of the bar's Play preview (doc 92 slice P2): where a preview's scratch cache is written, when a kept
 *  simulation may be played again instead of re-simulated, and which stage-actor notices count as "the character resynced".
 *  No world, no stage, no Python. Whether the stage actor actually plays a session-layer payload is the lead's build (the
 *  "Route.Preview PLAYBACK GO / NO-GO" log line), not something these can prove.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Preview, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Preview; Quit"
 */

namespace
{
	const TCHAR* RoutePreviewTestStage = TEXT("C:/projects/cor/sequences/sc_02/sc_02_scene.usda");
	const TCHAR* RoutePreviewTestShot = TEXT("sh002");
	const TCHAR* RoutePreviewTestTake = TEXT("/world/sc_02/takes/manny1/rt_1a2b3c4d");

	FString RoutePreviewSavedDir()
	{
		FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
		FPaths::NormalizeFilename(Saved);
		return Saved;
	}

	TheatreRoutePreview::FReuseKey MakeRoutePreviewKey()
	{
		TheatreRoutePreview::FReuseKey Key;
		Key.InputHash = TEXT("sha256:aaaa");
		Key.IslandHash = TEXT("sha256:bbbb");
		Key.Fingerprint = TEXT("code=1;route=2;engine=5.6");
		Key.StagePath = RoutePreviewTestStage;
		Key.ShotId = RoutePreviewTestShot;
		Key.ShotEndFrame = 1240;
		Key.bHasTargetToWorld = true;
		Key.TargetToWorld = FTransform(FRotator(0.0, 90.0, 0.0), FVector(120.0, -40.0, 0.0));
		Key.SessionPayload = TEXT("C:/proj/Saved/Theatre/RoutePreview/sc_02_scene_sh002/manny1_rt_1a2b3c4d_000.usdc");
		return Key;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRoutePreviewScratchPathTest, "Theatre.Route.Preview.ScratchPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRoutePreviewScratchPathTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePreview;
	const FString Root = GetScratchRoot();
	TestTrue(TEXT("the scratch root is under the project's Saved/"), FPaths::IsUnderDirectory(Root, RoutePreviewSavedDir()));
	TestTrue(TEXT("the scratch root ends in Theatre/RoutePreview"), Root.EndsWith(TEXT("Theatre/RoutePreview")));

	FString Path, Error;
	TestTrue(TEXT("a normal take gets a path"), MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 0, Path, Error));
	TestTrue(TEXT("the path is under Saved/"), FPaths::IsUnderDirectory(Path, RoutePreviewSavedDir()));
	TestTrue(TEXT("the path is under the scratch root"), FPaths::IsUnderDirectory(Path, Root));
	TestTrue(TEXT("a crate (.usdc), the artifact's own format"), Path.EndsWith(TEXT(".usdc")));
	TestTrue(TEXT("the file names the slot and the take"), FPaths::GetCleanFilename(Path).StartsWith(TEXT("manny1_rt_1a2b3c4d_")));
	TestTrue(TEXT("the folder names the stage file and the shot"), FPaths::GetPath(Path).EndsWith(TEXT("/sc_02_scene_sh002")));

	// Stable per take: the same inputs give the same path; a new serial is a new file in the same folder.
	FString Again, Next, OtherTake, OtherShot;
	MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 0, Again, Error);
	MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 1, Next, Error);
	MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, TEXT("/world/sc_02/takes/manny2/rt_99999999"), 0, OtherTake, Error);
	MakeScratchPath(Root, FString(), RoutePreviewTestStage, TEXT("sh003"), RoutePreviewTestTake, 0, OtherShot, Error);
	TestEqual(TEXT("same take, same serial -> same path"), Again, Path);
	TestNotEqual(TEXT("next serial -> another file"), Next, Path);
	TestEqual(TEXT("next serial -> the same folder"), FPaths::GetPath(Next), FPaths::GetPath(Path));
	TestNotEqual(TEXT("another take -> another file"), OtherTake, Path);
	TestEqual(TEXT("another take of the same shot -> the same folder"), FPaths::GetPath(OtherTake), FPaths::GetPath(Path));
	TestNotEqual(TEXT("another shot -> another folder"), FPaths::GetPath(OtherShot), FPaths::GetPath(Path));

	// Never under the project's USD tree (UTheatreStageSettings::RootPath): a root that CONTAINS Saved/ is refused, not written into.
	FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeFilename(ProjectDir);
	FString Refused;
	TestFalse(TEXT("a RootPath containing Saved/ refuses"), MakeScratchPath(Root, ProjectDir, RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 0, Refused, Error));
	TestTrue(TEXT("the refusal names RootPath"), Error.Contains(TEXT("RootPath")));
	TestTrue(TEXT("a refused call returns no path"), Refused.IsEmpty());
	FString Unrelated;
	TestTrue(TEXT("an unrelated RootPath is fine"), MakeScratchPath(Root, TEXT("Z:/some/other/project_tree"), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 0, Unrelated, Error));
	TestFalse(TEXT("... and the path is not under it"), FPaths::IsUnderDirectory(Unrelated, TEXT("Z:/some/other/project_tree")));

	// Hostile / odd names stay inside the root.
	FString Hostile;
	TestTrue(TEXT("a take path with .. still gets a path"), MakeScratchPath(Root, FString(), RoutePreviewTestStage, TEXT("../../x"), TEXT("/world/../../../etc/rt_x"), 0, Hostile, Error));
	TestTrue(TEXT("... under the scratch root"), FPaths::IsUnderDirectory(Hostile, Root));

	// Refusals.
	FString Out;
	TestFalse(TEXT("a relative root refuses"), MakeScratchPath(TEXT("Saved/Theatre"), FString(), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, 0, Out, Error));
	TestFalse(TEXT("an empty take refuses"), MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, FString(), 0, Out, Error));
	TestFalse(TEXT("an empty shot refuses"), MakeScratchPath(Root, FString(), RoutePreviewTestStage, FString(), RoutePreviewTestTake, 0, Out, Error));
	TestFalse(TEXT("a negative serial refuses"), MakeScratchPath(Root, FString(), RoutePreviewTestStage, RoutePreviewTestShot, RoutePreviewTestTake, -1, Out, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRoutePreviewKeptReuseKeyTest, "Theatre.Route.Preview.KeptReuseKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRoutePreviewKeptReuseKeyTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePreview;
	const FReuseKey Kept = MakeRoutePreviewKey();
	FString Why;
	TestTrue(TEXT("nothing changed -> reuse"), EvaluateReuse(Kept, MakeRoutePreviewKey(), Why));
	TestTrue(TEXT("... with no reason"), Why.IsEmpty());

	{
		FReuseKey Now = MakeRoutePreviewKey();
		Now.TargetToWorld.AddToTranslation(FVector(1e-5, 0.0, 0.0));
		TestTrue(TEXT("W_c within the bake's 1e-3 tolerance -> reuse"), EvaluateReuse(Kept, Now, Why));
	}

	// Each check flips reuse off ON ITS OWN (doc 92 section 3), each with its own sentence.
	struct FCase
	{
		const TCHAR* Name;
		TFunction<void(FReuseKey&, FReuseKey&)> Change;
		const TCHAR* ReasonHas;
	};
	const TArray<FCase> Cases = {
		{ TEXT("(1) dropped"), [](FReuseKey& K, FReuseKey&) { K.bDiscarded = true; }, TEXT("dropped") },
		{ TEXT("(2) input hash changed"), [](FReuseKey&, FReuseKey& N) { N.InputHash = TEXT("sha256:cccc"); }, TEXT("input hash") },
		{ TEXT("(2) input hash unreadable"), [](FReuseKey&, FReuseKey& N) { N.InputHash.Reset(); }, TEXT("input hash") },
		{ TEXT("(2) island hash changed"), [](FReuseKey&, FReuseKey& N) { N.IslandHash = TEXT("sha256:dddd"); }, TEXT("island") },
		{ TEXT("(3) fingerprint changed"), [](FReuseKey&, FReuseKey& N) { N.Fingerprint += TEXT(";beat_clips.json=x"); }, TEXT("fingerprint") },
		{ TEXT("(4) another shot"), [](FReuseKey&, FReuseKey& N) { N.ShotId = TEXT("sh003"); }, TEXT("another shot") },
		{ TEXT("(4) another stage"), [](FReuseKey&, FReuseKey& N) { N.StagePath = TEXT("C:/projects/cor/sequences/sc_03/sc_03_scene.usda"); }, TEXT("another shot") },
		{ TEXT("(4) no shot loaded"), [](FReuseKey&, FReuseKey& N) { N.ShotId.Reset(); N.StagePath.Reset(); }, TEXT("another shot") },
		{ TEXT("(4) shot end changed"), [](FReuseKey&, FReuseKey& N) { N.ShotEndFrame += 24; }, TEXT("last frame") },
		{ TEXT("(5) mesh moved"), [](FReuseKey&, FReuseKey& N) { N.TargetToWorld.AddToTranslation(FVector(0.0, 1.0, 0.0)); }, TEXT("W_c") },
		{ TEXT("(5) mesh turned"), [](FReuseKey&, FReuseKey& N) { N.TargetToWorld.SetRotation(FQuat(FRotator(0.0, 91.0, 0.0))); }, TEXT("W_c") },
		{ TEXT("(5) mesh gone"), [](FReuseKey&, FReuseKey& N) { N.bHasTargetToWorld = false; }, TEXT("W_c") },
		{ TEXT("session payload replaced"), [](FReuseKey&, FReuseKey& N) { N.SessionPayload = TEXT("C:/elsewhere/other.usdc"); }, TEXT("no longer points") },
		{ TEXT("session payload removed"), [](FReuseKey&, FReuseKey& N) { N.SessionPayload.Reset(); }, TEXT("no longer points") },
	};
	for (const FCase& Case : Cases)
	{
		FReuseKey K = MakeRoutePreviewKey();
		FReuseKey N = MakeRoutePreviewKey();
		Case.Change(K, N);
		FString Reason;
		TestFalse(FString::Printf(TEXT("%s -> no reuse"), Case.Name), EvaluateReuse(K, N, Reason));
		TestTrue(FString::Printf(TEXT("%s -> the reason says so ('%s')"), Case.Name, *Reason), Reason.Contains(Case.ReasonHas));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRoutePreviewResyncFilterTest, "Theatre.Route.Preview.ResyncCoversLeaf",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRoutePreviewResyncFilterTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePreview;
	const FString Leaf = TEXT("/world/sc_02/chr/manny1/root/Animation");
	TestTrue(TEXT("the leaf itself"), PrimChangeCoversLeaf(Leaf, Leaf));
	TestTrue(TEXT("a property of the leaf"), PrimChangeCoversLeaf(Leaf + TEXT(".rotations"), Leaf));
	TestTrue(TEXT("the slot (a resync collapsed upward)"), PrimChangeCoversLeaf(TEXT("/world/sc_02/chr/manny1"), Leaf));
	TestTrue(TEXT("the pseudo-root"), PrimChangeCoversLeaf(TEXT("/"), Leaf));
	TestTrue(TEXT("a prim below the leaf"), PrimChangeCoversLeaf(Leaf + TEXT("/child"), Leaf));
	TestFalse(TEXT("a sibling slot whose name starts the same"), PrimChangeCoversLeaf(TEXT("/world/sc_02/chr/manny10"), Leaf));
	TestFalse(TEXT("another character"), PrimChangeCoversLeaf(TEXT("/world/sc_02/chr/manny2/root/Animation"), Leaf));
	TestFalse(TEXT("the takes scope"), PrimChangeCoversLeaf(TEXT("/world/sc_02/takes"), Leaf));
	TestFalse(TEXT("empty"), PrimChangeCoversLeaf(FString(), Leaf));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRoutePreviewDiscardFilterTest, "Theatre.Route.Preview.DiscardFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRoutePreviewDiscardFilterTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRoutePreview;
	const TArray<FString> Leaves = { TEXT("/world/sc_02/chr/manny1/root/Animation"), TEXT("/world/sc_02/chr/manny2/root/Animation") };
	// The previews' own edits (authoring / removing the session payload) and resyncs collapsed onto their ancestors: ignored.
	TestFalse(TEXT("own leaf"), ShouldDiscardOnPrimChange(Leaves[0], Leaves));
	TestFalse(TEXT("own leaf's property"), ShouldDiscardOnPrimChange(Leaves[1] + TEXT(".rotations"), Leaves));
	TestFalse(TEXT("own slot (resync collapsed upward)"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/chr/manny1"), Leaves));
	TestFalse(TEXT("the scope root"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02"), Leaves));
	// Review fix 10: a resync reported ABOVE the scope covers its obstacles too - drop.
	TestTrue(TEXT("a resync at /world drops"), ShouldDiscardOnPrimChange(TEXT("/world"), Leaves));
	TestTrue(TEXT("a resync at / drops"), ShouldDiscardOnPrimChange(TEXT("/"), Leaves));
	// What a Record writes, and what other edits touch: not obstacles.
	TestFalse(TEXT("takes (record_route_bake; an edit is caught by its input hash)"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/takes/manny1/rt_1a2b3c4d"), Leaves));
	TestFalse(TEXT("another character (its activation)"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/chr/manny3/root/Animation"), Leaves));
	TestFalse(TEXT("a camera"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/cameras/cam_a"), Leaves));
	TestFalse(TEXT("a light"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/lightrig/key"), Leaves));
	TestFalse(TEXT("another scope's prop"), ShouldDiscardOnPrimChange(TEXT("/world/sc_03/prp/box"), Leaves));
	TestFalse(TEXT("empty"), ShouldDiscardOnPrimChange(FString(), Leaves));
	// Obstacles: the navmesh the kept simulations ran on may be gone.
	TestTrue(TEXT("a prop"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prp/box"), Leaves));
	TestTrue(TEXT("a prop's transform"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prp/box.xformOp:translate"), Leaves));
	TestTrue(TEXT("a piece of a prop"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prp/box/geo/mesh"), Leaves));
	TestTrue(TEXT("foliage"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/fol/tree_01"), Leaves));
	TestTrue(TEXT("an environment piece"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/env/street/wall_03"), Leaves));
	TestTrue(TEXT("the prp scope itself (a prop added / removed)"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prp"), Leaves));
	TestFalse(TEXT("a prim whose name only starts like prp"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prps/x"), Leaves));
	TestFalse(TEXT("nothing kept -> nothing to drop"), ShouldDiscardOnPrimChange(TEXT("/world/sc_02/prp/box"), TArray<FString>()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
