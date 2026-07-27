// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshMemoStore.h"
#include "TheatreGeomSourceEpochTracker.h"

#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TheatreGeomMeshMemoStoreTestsImpl
{
	// A representative source-identity baseline. Each entry models one contributing source:
	// "<layerId>\x1f<assetLocalPath>\x1f<epoch>". The invalidation tests mutate exactly one component
	// of a copy and assert the key changes.
	FTheatreGeomMeshMemoKeyInputs MakeBaseline()
	{
		FTheatreGeomMeshMemoKeyInputs Inputs;
		Inputs.SourceGeomIdentity = {
			TEXT("T:/assets/crate/geo.usd\x1f/crate/root/mesh\x1f0"),
			TEXT("T:/assets/crate/geo.usd\x1f/crate/root/mesh/subset0\x1f0"),
		};
		Inputs.NonGeoDigest = TEXT("PREFIX=;TIME=0;PURPOSE=7;MERGE=1;NANITETHRESH=1000000;");
		return Inputs;
	}
}

// --- Store behavior -------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshMemoStoreRoundtripTest,
	"Theatre.MeshTranslator.MemoStore.Roundtrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoStoreRoundtripTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshMemoStoreTestsImpl;
	FTheatreGeomMeshMemoStore& Store = FTheatreGeomMeshMemoStore::Get();
	Store.Reset();

	const uint64 Key = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());

	FTheatreGeomMeshMemoEntry Entry;
	TestFalse(TEXT("Miss before record"), Store.TryGet(Key, Entry));

	FTheatreGeomMeshMemoEntry Record;
	Record.PrefixedAssetHash = TEXT("prefix_deadbeef");
	Record.RecordedObjectId = 7777;
	Record.RecordedPrimPath = TEXT("/world/shot01/chr/bantrc12/root/mesh");
	Record.PrimvarToUVIndex.Add(TEXT("st"), 0);
	Record.SlotToSourcePrimPaths.Add(0, {TEXT("/world/shot01/chr/bantrc12/root/mesh")});
	Record.SlotToSourcePrimPaths.Add(1, {TEXT("/world/shot01/chr/bantrc12/root/mesh/subset0")});
	Store.Record(Key, Record);

	// Redundant-notice collapse: one record satisfies many subsequent lookups (the ~5 fan-out notices
	// within a single drop all resolve against the single recorded entry).
	for (int32 Notice = 0; Notice < 5; ++Notice)
	{
		FTheatreGeomMeshMemoEntry HitEntry;
		TestTrue(TEXT("Hit after record"), Store.TryGet(Key, HitEntry));
		TestEqual(TEXT("Verbatim hash returned"), HitEntry.PrefixedAssetHash, TEXT("prefix_deadbeef"));
		TestEqual(TEXT("Recorded object id returned"), HitEntry.RecordedObjectId, (uint32)7777);
		TestEqual(TEXT("Recorded prim path returned"), HitEntry.RecordedPrimPath, TEXT("/world/shot01/chr/bantrc12/root/mesh"));
		TestEqual(TEXT("Primvar map returned"), HitEntry.PrimvarToUVIndex.FindRef(TEXT("st")), 0);
		TestEqual(TEXT("Slot 0 source returned"), HitEntry.SlotToSourcePrimPaths.FindChecked(0)[0], TEXT("/world/shot01/chr/bantrc12/root/mesh"));
	}

	Store.Reset();
	TestFalse(TEXT("Miss after reset"), Store.TryGet(Key, Entry));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshMemoStoreRejectsEmptyTest,
	"Theatre.MeshTranslator.MemoStore.RejectsEmptyHash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoStoreRejectsEmptyTest::RunTest(const FString&)
{
	FTheatreGeomMeshMemoStore& Store = FTheatreGeomMeshMemoStore::Get();
	Store.Reset();

	// An empty hash must never be recorded — it would masquerade as a valid hit and then fail to
	// resolve a cached asset.
	FTheatreGeomMeshMemoEntry Empty;
	Empty.RecordedObjectId = 999;	// non-empty object id, but no hash
	Store.Record(0x1234, Empty);

	FTheatreGeomMeshMemoEntry Entry;
	TestFalse(TEXT("Empty hash not recorded"), Store.TryGet(0x1234, Entry));
	return true;
}

// --- ComputeMemoKey: determinism, order-independence, invalidation --------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshMemoKeyDeterminismTest,
	"Theatre.MeshTranslator.MemoKey.Deterministic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoKeyDeterminismTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshMemoStoreTestsImpl;

	// Identical inputs -> identical key (models the within-drop / cross-prim hit).
	const uint64 A = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());
	const uint64 B = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());
	TestEqual(TEXT("Same inputs -> same key"), A, B);

	// Aux-prim ordering must NOT affect the key (GetAuxiliaryPrims returns an unordered set).
	FTheatreGeomMeshMemoKeyInputs Reordered = MakeBaseline();
	Algo::Reverse(Reordered.SourceGeomIdentity);
	const uint64 C = FTheatreGeomMeshMemoStore::ComputeMemoKey(Reordered);
	TestEqual(TEXT("Source ordering does not change the key"), C, A);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshMemoKeyInvalidationTest,
	"Theatre.MeshTranslator.MemoKey.Invalidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoKeyInvalidationTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshMemoStoreTestsImpl;
	const uint64 Baseline = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());

	auto ExpectDifferent = [&](const TCHAR* What, const FTheatreGeomMeshMemoKeyInputs& Mutated)
	{
		const uint64 Key = FTheatreGeomMeshMemoStore::ComputeMemoKey(Mutated);
		TestTrue(FString::Printf(TEXT("%s invalidates the key"), What), Key != Baseline);
	};

	// Different SOURCE LAYER -> different geometry identity (different asset).
	{
		FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
		M.SourceGeomIdentity[0] = TEXT("T:/assets/barrel/geo.usd\x1f/crate/root/mesh\x1f0");
		ExpectDifferent(TEXT("Source layer"), M);
	}

	// Different inner ASSET-LOCAL PATH -> different geometry within the same layer.
	{
		FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
		M.SourceGeomIdentity[0] = TEXT("T:/assets/crate/geo.usd\x1f/crate/root/other\x1f0");
		ExpectDifferent(TEXT("Inner asset-local path"), M);
	}

	// EPOCH BUMP embedded in a source identity -> different key. This is the invalidation contract: an
	// edit/reload of a contributing layer bumps its epoch => miss => real re-parse.
	{
		FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
		M.SourceGeomIdentity[0] = TEXT("T:/assets/crate/geo.usd\x1f/crate/root/mesh\x1f1");
		ExpectDifferent(TEXT("Source-layer epoch"), M);
	}

	// AUX source added/removed (subset/collision/LOD change) -> different key.
	{
		FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
		M.SourceGeomIdentity.Add(TEXT("T:/assets/crate/geo.usd\x1f/crate/root/mesh/subset1\x1f0"));
		ExpectDifferent(TEXT("Aux source set"), M);
	}

	// NON-GEO DIGEST change (a wrong-mesh-VARIANT input: options / nanite / share prefix) -> different key.
	{
		FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
		M.NonGeoDigest = TEXT("PREFIX=abc123;TIME=0;PURPOSE=7;MERGE=1;NANITETHRESH=1000000;");
		ExpectDifferent(TEXT("Non-geo digest"), M);
	}

	return true;
}

// --- Epoch tracker --------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshEpochTrackerTest,
	"Theatre.MeshTranslator.EpochTracker.BumpAndRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshEpochTrackerTest::RunTest(const FString&)
{
	FTheatreGeomSourceEpochTracker& Tracker = FTheatreGeomSourceEpochTracker::Get();
	Tracker.Reset();

	const FString LayerA = TEXT("T:/assets/crate/geo.usd");
	const FString LayerB = TEXT("T:/assets/barrel/geo.usd");

	// Fail-safe baseline: a never-observed layer reads 0, so a record and a later hit that both see 0
	// genuinely agree "unchanged since session start".
	TestEqual(TEXT("Unobserved layer epoch is 0"), Tracker.GetLayerEpoch(LayerA), (uint64)0);

	Tracker.BumpLayer(LayerA);
	TestEqual(TEXT("Bump advances the layer epoch"), Tracker.GetLayerEpoch(LayerA), (uint64)1);
	TestEqual(TEXT("Other layers are independent"), Tracker.GetLayerEpoch(LayerB), (uint64)0);

	Tracker.BumpLayer(LayerA);
	TestEqual(TEXT("Bumps are monotonic"), Tracker.GetLayerEpoch(LayerA), (uint64)2);

	// An empty identifier is never tracked (fail-safe: it can't participate in a stable key).
	Tracker.BumpLayer(FString());
	TestEqual(TEXT("Empty layer id not tracked"), Tracker.GetLayerEpoch(FString()), (uint64)0);

	Tracker.Reset();
	TestEqual(TEXT("Reset clears epochs"), Tracker.GetLayerEpoch(LayerA), (uint64)0);
	return true;
}

// --- Parse-counter seam ---------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshMemoParseCounterTest,
	"Theatre.MeshTranslator.MemoStore.ParseCounterSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoParseCounterTest::RunTest(const FString&)
{
	FTheatreGeomMeshMemoStore::ResetParseCounter();
	TestEqual(TEXT("Counter starts at 0"), FTheatreGeomMeshMemoStore::GetParseCounter(), 0);
	FTheatreGeomMeshMemoStore::IncrementParseCounter();
	FTheatreGeomMeshMemoStore::IncrementParseCounter();
	TestEqual(TEXT("Counter reflects increments"), FTheatreGeomMeshMemoStore::GetParseCounter(), 2);
	FTheatreGeomMeshMemoStore::ResetParseCounter();
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
