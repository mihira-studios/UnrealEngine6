// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshMemoStore.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TheatreGeomMeshMemoStoreTestsImpl
{
    // A representative baseline. The batch-scoped key is (PrimPath, StageRootLayerIdentifier, BatchId);
    // the invalidation tests below mutate exactly ONE component of a copy and assert the key changes.
    FTheatreGeomMeshMemoKeyInputs MakeBaseline()
    {
        FTheatreGeomMeshMemoKeyInputs Inputs;
        Inputs.PrimPath = TEXT("/world/shot01/prp/crate/root/mesh");
        Inputs.StageRootLayerIdentifier = TEXT("C:/proj/shot01.usda");
        Inputs.BatchId = 42;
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
    constexpr uint64 BatchId = 42;
    constexpr uint32 ObjectId = 7777;

    FTheatreGeomMeshMemoEntry Entry;
    TestFalse(TEXT("Miss before record"), Store.TryGet(Key, Entry));

    Store.Record(Key, TEXT("prefix_deadbeef"), ObjectId, BatchId);

    // Redundant-notice collapse: one record satisfies many subsequent lookups (the ~5 fan-out notices
    // within a single drop all resolve against the single recorded entry).
    for (int32 Notice = 0; Notice < 5; ++Notice)
    {
        FTheatreGeomMeshMemoEntry HitEntry;
        TestTrue(TEXT("Hit after record"), Store.TryGet(Key, HitEntry));
        TestEqual(TEXT("Verbatim hash returned"), HitEntry.PrefixedAssetHash, TEXT("prefix_deadbeef"));
        TestEqual(TEXT("Recorded object id returned"), HitEntry.RecordedObjectId, ObjectId);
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
    // resolve a cached asset. A zero batch id must also never record (it could never be purged).
    Store.Record(0x1234, FString(), 999, /*BatchId*/ 1);
    Store.Record(0x5678, TEXT("prefix_valid"), 999, /*BatchId*/ 0);

    FTheatreGeomMeshMemoEntry Entry;
    TestFalse(TEXT("Empty hash not recorded"), Store.TryGet(0x1234, Entry));
    TestFalse(TEXT("Batch-0 record rejected"), Store.TryGet(0x5678, Entry));
    return true;
}

// --- PurgeBatch: the memo-lifetime bound ----------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshMemoStorePurgeBatchTest,
    "Theatre.MeshTranslator.MemoStore.PurgeBatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoStorePurgeBatchTest::RunTest(const FString&)
{
    FTheatreGeomMeshMemoStore& Store = FTheatreGeomMeshMemoStore::Get();
    Store.Reset();

    // Two entries under batch A, one under batch B.
    Store.Record(0xA1, TEXT("hashA1"), 1, /*BatchId*/ 100);
    Store.Record(0xA2, TEXT("hashA2"), 2, /*BatchId*/ 100);
    Store.Record(0xB1, TEXT("hashB1"), 3, /*BatchId*/ 200);
    TestEqual(TEXT("Three entries recorded"), Store.Num(), 3);

    // Purging batch A reclaims exactly its entries; batch B is untouched (the store does not grow
    // unbounded — each completed batch's dead weight is dropped).
    Store.PurgeBatch(100);
    FTheatreGeomMeshMemoEntry Entry;
    TestFalse(TEXT("A1 purged"), Store.TryGet(0xA1, Entry));
    TestFalse(TEXT("A2 purged"), Store.TryGet(0xA2, Entry));
    TestTrue(TEXT("B1 survives"), Store.TryGet(0xB1, Entry));
    TestEqual(TEXT("Only batch B remains"), Store.Num(), 1);

    Store.PurgeBatch(200);
    TestEqual(TEXT("Store empty after both batches purged"), Store.Num(), 0);

    Store.Reset();
    return true;
}

// --- Batch-scope RAII: monotonic ids, save/restore, purge-on-teardown -----------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshBatchScopeTest,
    "Theatre.MeshTranslator.MemoStore.BatchScope",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshBatchScopeTest::RunTest(const FString&)
{
    FTheatreGeomMeshMemoStore& Store = FTheatreGeomMeshMemoStore::Get();
    Store.Reset();

    TestEqual(TEXT("No active batch before any scope"), FTheatreGeomMeshMemoStore::GetCurrentBatchId(), (uint64)0);

    uint64 OuterId = 0;
    uint64 InnerId = 0;
    {
        FTheatreMeshDispatchBatchScope Outer;
        OuterId = Outer.GetBatchId();
        TestTrue(TEXT("Outer batch id is non-zero"), OuterId != 0);
        TestEqual(TEXT("Current batch is outer"), FTheatreGeomMeshMemoStore::GetCurrentBatchId(), OuterId);

        // Record something under the outer batch to prove teardown purges it.
        Store.Record(0xEE, TEXT("hashOuter"), 1, OuterId);
        TestEqual(TEXT("Outer entry recorded"), Store.Num(), 1);

        {
            // Re-entrancy (e.g. a SlowTask-pumped Slate tick dispatching mid-load): a nested scope
            // SAVEs the outer batch, opens a fresh monotonic id, and RESTOREs on teardown.
            FTheatreMeshDispatchBatchScope Inner;
            InnerId = Inner.GetBatchId();
            TestTrue(TEXT("Inner id is fresh and greater (monotonic, never reused)"), InnerId > OuterId);
            TestEqual(TEXT("Current batch is inner"), FTheatreGeomMeshMemoStore::GetCurrentBatchId(), InnerId);

            Store.Record(0xFF, TEXT("hashInner"), 2, InnerId);
            TestEqual(TEXT("Both entries present during nesting"), Store.Num(), 2);
        }

        // Inner teardown purged only the inner entry and RESTORED the outer batch.
        TestEqual(TEXT("Batch restored to outer after inner teardown"), FTheatreGeomMeshMemoStore::GetCurrentBatchId(), OuterId);
        FTheatreGeomMeshMemoEntry Entry;
        TestFalse(TEXT("Inner entry purged on inner teardown"), Store.TryGet(0xFF, Entry));
        TestTrue(TEXT("Outer entry still live"), Store.TryGet(0xEE, Entry));
    }

    // Outer teardown restores "no batch" and purges the outer entry.
    TestEqual(TEXT("No active batch after outer teardown"), FTheatreGeomMeshMemoStore::GetCurrentBatchId(), (uint64)0);
    TestEqual(TEXT("Store fully drained after all scopes closed"), Store.Num(), 0);

    Store.Reset();
    return true;
}

// --- ComputeMemoKey: determinism + invalidation ---------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshMemoKeyDeterminismTest,
    "Theatre.MeshTranslator.MemoKey.Deterministic",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshMemoKeyDeterminismTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshMemoStoreTestsImpl;
    // Identical inputs -> identical key (models the within-batch hit: the same prim/stage/batch
    // recomputes the same key and hits).
    const uint64 A = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());
    const uint64 B = FTheatreGeomMeshMemoStore::ComputeMemoKey(MakeBaseline());
    TestEqual(TEXT("Same inputs -> same key"), A, B);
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

    // Different prim path -> different identity (cross-prim distinctness).
    {
        FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
        M.PrimPath = TEXT("/world/shot01/prp/crate2/root/mesh");
        ExpectDifferent(TEXT("Prim path"), M);
    }

    // Different stage root -> different identity (cross-stage distinctness).
    {
        FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
        M.StageRootLayerIdentifier = TEXT("C:/proj/shot02.usda");
        ExpectDifferent(TEXT("Stage root identifier"), M);
    }

    // Different batch -> different key. This is the whole invalidation contract: a geometry change
    // lands in a new dispatch => a new BatchId => a miss => a real re-parse. No cross-batch stale hit.
    {
        FTheatreGeomMeshMemoKeyInputs M = MakeBaseline();
        M.BatchId = 43;
        ExpectDifferent(TEXT("Batch id"), M);
    }

    return true;
}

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
