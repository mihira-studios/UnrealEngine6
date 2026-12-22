// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAssetLibrarySubsystem.h"
#include "TheatreBlockoutKit.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TheatreBlockoutKitShelfTestsImpl
{
	/**
	 * A subsystem instance that has NEVER been Initialize()'d.
	 *
	 * That is the point, not a shortcut: UEditorSubsystem::Initialize is what calls
	 * RebuildAssetLibrary, so skipping it gives exactly the state the shelf is required to survive -
	 * an EMPTY ProjectAssetList, empty AssetCategories, and zero Python/HTTP/T: traffic anywhere in
	 * the test. Nothing here can be flaky because of a catalog outage; it IS the catalog outage.
	 *
	 * Held by a TStrongObjectPtr so GC cannot take it mid-test.
	 */
	TStrongObjectPtr<UTheatreAssetLibrarySubsystem> MakeUninitializedSubsystem()
	{
		return TStrongObjectPtr<UTheatreAssetLibrarySubsystem>(NewObject<UTheatreAssetLibrarySubsystem>());
	}

	/** A minimal, entirely in-memory catalog snapshot - one type, one category, one asset. */
	TArray<FTheatreAssetType> MakeFakeCatalog()
	{
		FTheatreAsset Asset;
		Asset.Category = TEXT("set");
		Asset.Type = TEXT("environments");
		Asset.DisplayName = TEXT("env001");
		Asset.Name = TEXT("Warehouse");

		FTheatreAssetCategory Category;
		Category.Category = TEXT("set");
		Category.Assets.Add(Asset);

		FTheatreAssetType Type;
		Type.AssetTypeName = TEXT("environments");
		Type.Categories.Add(Category);

		return { Type };
	}

	/** True when the kit actually loaded. Content/BlockoutKit/kit.json is authored separately. */
	bool IsKitPresent()
	{
		return FTheatreBlockoutKit().GetRows().Num() > 0;
	}
}

/**
 * THE ACCEPTANCE CRITERION FOR W9: the blockout shelf is structurally independent of catalog and
 * network state. With no catalog at all, GetAssetCategories() still offers the "dprims" key and
 * GetAssetsForCategory("dprims") still yields the kit rows.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShelfRowsIndependentOfCatalogTest,
	"Theatre.AssetLibrary.BlockoutKit.ShelfRowsIndependentOfCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShelfRowsIndependentOfCatalogTest::RunTest(const FString&)
{
	using namespace TheatreBlockoutKitShelfTestsImpl;

	if (!IsKitPresent())
	{
		// Content/BlockoutKit/kit.json is authored outside this module and may not be in the
		// checkout yet. Report rather than fail: an absent kit is a content gap, not a code defect,
		// and the loader's contract for it (empty kit, no crash) is asserted below.
		AddInfo(TEXT("Content/BlockoutKit/kit.json is absent -- asserting only the empty-kit contract."));

		TStrongObjectPtr<UTheatreAssetLibrarySubsystem> EmptySS = MakeUninitializedSubsystem();
		TestTrue(TEXT("An absent kit yields no dprims key rather than crashing"),
			!EmptySS->GetAssetCategories().Contains(FTheatreBlockoutKit::CategoryName()));
		TestEqual(TEXT("An absent kit yields no rows"),
			EmptySS->GetAssetsForCategory(FTheatreBlockoutKit::CategoryName()).Num(), 0);
		return true;
	}

	TStrongObjectPtr<UTheatreAssetLibrarySubsystem> SS = MakeUninitializedSubsystem();

	// --- Empty catalog: the state after a never-run rebuild.
	const TMap<FString, TArray<FString>> Categories = SS->GetAssetCategories();
	TestTrue(TEXT("dprims is offered with an empty catalog"),
		Categories.Contains(FTheatreBlockoutKit::CategoryName()));

	const TArray<FString>* KitTypes = Categories.Find(FTheatreBlockoutKit::CategoryName());
	TestTrue(TEXT("dprims maps to at least one kit type"), KitTypes && KitTypes->Num() > 0);

	const TArray<FTheatreAsset> KitRows = SS->GetAssetsForCategory(FTheatreBlockoutKit::CategoryName());
	TestTrue(TEXT("Kit rows are served with an empty catalog"), KitRows.Num() > 0);

	// Every row must carry the shelf's category string EXACTLY. MakeTileViewWidget early-returns an
	// empty table row on a mismatch, so this failing would show up in-editor as blank tiles rather
	// than as any kind of error.
	for (const FTheatreAsset& Row : KitRows)
	{
		TestEqual(TEXT("Kit row Category matches the shelf category"),
			Row.Category, FString(FTheatreBlockoutKit::CategoryName()));
		TestFalse(TEXT("Kit row carries an identifier in DisplayName"), Row.DisplayName.IsEmpty());
		TestFalse(TEXT("Kit row carries a label in Name"), Row.Name.IsEmpty());
	}

	return true;
}

/**
 * The catalog-failure variant.
 *
 * There is no injection seam for the HTTP/Python catalog fetch (UTheatreStatics::GetAssetDetails
 * calls straight into the Python plugin), so this does not mock a response. It does not need to:
 * RebuildAssetLibrary returns ABOVE every line that populates ProjectAssetList/AssetCategories on a
 * non-200 or unparseable payload, which leaves the subsystem in the SAME state a never-initialized
 * one is in. This test pins that equivalence explicitly, and additionally proves the merge is
 * additive - a healthy catalog and the kit coexist, neither clobbering the other.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShelfRowsSurviveCatalogFailureTest,
	"Theatre.AssetLibrary.BlockoutKit.ShelfRowsSurviveCatalogFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShelfRowsSurviveCatalogFailureTest::RunTest(const FString&)
{
	using namespace TheatreBlockoutKitShelfTestsImpl;

	if (!IsKitPresent())
	{
		AddInfo(TEXT("Content/BlockoutKit/kit.json is absent -- skipping the merge assertions."));
		return true;
	}

	// --- Failed fetch: catalog explicitly installed as empty (what the early-return leaves behind).
	TStrongObjectPtr<UTheatreAssetLibrarySubsystem> FailedSS = MakeUninitializedSubsystem();
	FailedSS->SetCatalogForTesting(TArray<FTheatreAssetType>());

	TestTrue(TEXT("dprims survives a failed catalog fetch"),
		FailedSS->GetAssetCategories().Contains(FTheatreBlockoutKit::CategoryName()));
	TestTrue(TEXT("Kit rows survive a failed catalog fetch"),
		FailedSS->GetAssetsForCategory(FTheatreBlockoutKit::CategoryName()).Num() > 0);
	TestEqual(TEXT("A failed fetch offers exactly the kit's categories and nothing else"),
		FailedSS->GetAssetCategories().Num(), 1);

	// --- Healthy catalog: the merge is additive in both directions.
	TStrongObjectPtr<UTheatreAssetLibrarySubsystem> HealthySS = MakeUninitializedSubsystem();
	HealthySS->SetCatalogForTesting(MakeFakeCatalog());

	const TMap<FString, TArray<FString>> Merged = HealthySS->GetAssetCategories();
	TestTrue(TEXT("The catalog's own category survives the merge"), Merged.Contains(TEXT("set")));
	TestTrue(TEXT("dprims is present alongside it"), Merged.Contains(FTheatreBlockoutKit::CategoryName()));

	const TArray<FTheatreAsset> CatalogRows = HealthySS->GetAssetsForCategory(TEXT("set"));
	TestEqual(TEXT("The catalog category still serves only its own rows"), CatalogRows.Num(), 1);
	TestEqual(TEXT("...and they are untouched"), CatalogRows[0].DisplayName, FString(TEXT("env001")));

	const TArray<FTheatreAsset> KitRows = HealthySS->GetAssetsForCategory(FTheatreBlockoutKit::CategoryName());
	TestTrue(TEXT("Kit rows are unaffected by a healthy catalog"), KitRows.Num() > 0);
	TestFalse(TEXT("No catalog row leaks into the kit category"),
		KitRows.ContainsByPredicate([](const FTheatreAsset& Row) { return Row.DisplayName == TEXT("env001"); }));

	return true;
}

/**
 * Kit identity lookups, which the drop path depends on to decide whether to send blockout kwargs at
 * all. A false negative here places a blockout primitive as an ordinary catalog asset - silently,
 * with the wrong name and no tag.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreBlockoutKitIdentityTest,
	"Theatre.AssetLibrary.BlockoutKit.Identity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreBlockoutKitIdentityTest::RunTest(const FString&)
{
	using namespace TheatreBlockoutKitShelfTestsImpl;

	FTheatreBlockoutKit Kit;
	const TArray<FTheatreAsset>& Rows = Kit.GetRows();

	if (Rows.Num() == 0)
	{
		AddInfo(TEXT("Content/BlockoutKit/kit.json is absent -- asserting only the negative cases."));
	}
	else
	{
		const FTheatreAsset& Row = Rows[0];
		TestTrue(TEXT("A real kit row is recognised"),
			Kit.Contains(Row.Type, FTheatreBlockoutKit::CategoryName(), Row.DisplayName));
		TestFalse(TEXT("The right item under the WRONG category is rejected"),
			Kit.Contains(Row.Type, TEXT("set"), Row.DisplayName));
		TestFalse(TEXT("The right item under the WRONG type is rejected"),
			Kit.Contains(TEXT("not_a_kit_type"), FTheatreBlockoutKit::CategoryName(), Row.DisplayName));
		TestFalse(TEXT("Source dir is not empty for a real item"),
			Kit.GetItemSourceDir(Row.DisplayName).IsEmpty());
	}

	TestFalse(TEXT("An unknown item is not a kit item"),
		Kit.Contains(TEXT("props"), FTheatreBlockoutKit::CategoryName(), TEXT("__not_a_kit_item__")));
	TestTrue(TEXT("An unknown item has no source dir"),
		Kit.GetItemSourceDir(TEXT("__not_a_kit_item__")).IsEmpty());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
