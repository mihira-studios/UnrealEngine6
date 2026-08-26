// Copyright 2026 Mihira Visual Labs


#include "Misc/AutomationTest.h"

#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavSpanMerge.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Guards ADR 33 Amendment A1's two ratified decisions — D10 (nav area policy) and D11
 *  (coincident-surface merge).
 *
 *  Both are pure, and both are the kind of decision whose failure mode is a confident, plausible,
 *  wrong navmesh rather than a crash. The Recast traversal that calls them needs a build context and
 *  is verified by Theatre.NavProbe against a real set; these guard the rules themselves.
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavAreaCategoryTest,
	"Theatre.Blocking.NavAreas.CategoryParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavAreaCategoryTest::RunTest(const FString& Parameters)
{
	using namespace TheatreNavAreas;

	// Real paths taken from the 2026-08-26 bb3 sq01 probe, not invented ones.
	TestTrue(TEXT("env is parsed from a nested env path"),
		CategoryFromPrimPath(TEXT("/world/sq01/env/cliff1/clifwh")) == ETheatreNavCategory::Env);
	TestTrue(TEXT("prp is parsed"),
		CategoryFromPrimPath(TEXT("/world/sq01/prp/grocka1")) == ETheatreNavCategory::Prp);
	TestTrue(TEXT("fol is parsed"),
		CategoryFromPrimPath(TEXT("/world/sq01/fol/ficutb1")) == ETheatreNavCategory::Fol);
	TestTrue(TEXT("chr is parsed"),
		CategoryFromPrimPath(TEXT("/world/sq01/chr/heroa1")) == ETheatreNavCategory::Chr);

	// The reason the parse is positional rather than a substring search. A substring match for "env"
	// classifies this prop as environment, which is a silently-wrong walkability verdict — and under
	// D10 both are walkable anyway, so it would not even show up as a behaviour change until someone
	// authored an override.
	TestTrue(TEXT("a prop merely NAMED env is still a prop"),
		CategoryFromPrimPath(TEXT("/world/sq01/prp/env_console1")) == ETheatreNavCategory::Prp);

	// Matched the shape, unknown vocabulary. Distinct from Unknown so "the stage convention grew" is
	// visible as its own finding.
	TestTrue(TEXT("a convention category outside the table reads as Other"),
		CategoryFromPrimPath(TEXT("/world/sq01/cameras/cam_sq01")) == ETheatreNavCategory::Other);

	// The 16.4km component in every bb3 probe resolves no prim path at all. This is the live case.
	TestTrue(TEXT("an empty path is Unknown"),
		CategoryFromPrimPath(FString()) == ETheatreNavCategory::Unknown);
	TestTrue(TEXT("a path too short to name a category is Unknown"),
		CategoryFromPrimPath(TEXT("/world/sq01")) == ETheatreNavCategory::Unknown);
	TestTrue(TEXT("a path not rooted at world is Unknown"),
		CategoryFromPrimPath(TEXT("/other/sq01/env/cliff1")) == ETheatreNavCategory::Unknown);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavAreaPolicyTest,
	"Theatre.Blocking.NavAreas.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavAreaPolicyTest::RunTest(const FString& Parameters)
{
	using namespace TheatreNavAreas;

	// The area IDs are mirrored from Recast rather than included. If Recast's values ever move, this
	// is where it surfaces — 63 because it is the max of rcSpanData's 6-bit area field, not 1.
	TestEqual(TEXT("walkable area id matches RC_WALKABLE_AREA"), (int32)WalkableAreaId, 63);
	TestEqual(TEXT("null area id matches RC_NULL_AREA"), (int32)NullAreaId, 0);

	// D10's table, including the lead's override of the original proposal: prp IS walkable.
	TestTrue(TEXT("env is walkable"),  IsCategoryWalkable(ETheatreNavCategory::Env));
	TestTrue(TEXT("prp is walkable"),  IsCategoryWalkable(ETheatreNavCategory::Prp));
	TestFalse(TEXT("fol blocks"),      IsCategoryWalkable(ETheatreNavCategory::Fol));
	TestFalse(TEXT("chr blocks"),      IsCategoryWalkable(ETheatreNavCategory::Chr));
	TestFalse(TEXT("Other blocks"),    IsCategoryWalkable(ETheatreNavCategory::Other));

	// The deliberate choice between two bad failures: an unattributed landscape treated as blocking
	// yields an empty navmesh and an obvious failure; treated as walkable it yields floor in the air
	// and looks like it worked.
	TestFalse(TEXT("Unknown blocks, so attribution failure is loud"),
		IsCategoryWalkable(ETheatreNavCategory::Unknown));

	ETheatreNavCategory Category = ETheatreNavCategory::Unknown;
	ETheatreNavAreaOverride Override = ETheatreNavAreaOverride::Absent;

	TestEqual(TEXT("a foliage prim resolves to the null area"),
		(int32)ResolveAreaId(TEXT("/world/sq01/fol/ficutb1"), FString(), Category, Override),
		(int32)NullAreaId);
	TestEqual(TEXT("a prop resolves to the walkable area"),
		(int32)ResolveAreaId(TEXT("/world/sq01/prp/grocka1"), FString(), Category, Override),
		(int32)WalkableAreaId);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavAreaOverrideTest,
	"Theatre.Blocking.NavAreas.Override",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavAreaOverrideTest::RunTest(const FString& Parameters)
{
	using namespace TheatreNavAreas;

	TestTrue(TEXT("an absent attribute is Absent"),
		ParseNavAreaOverride(FString()) == ETheatreNavAreaOverride::Absent);
	TestTrue(TEXT("whitespace is still Absent"),
		ParseNavAreaOverride(TEXT("   ")) == ETheatreNavAreaOverride::Absent);
	TestTrue(TEXT("walkable parses, case-insensitively"),
		ParseNavAreaOverride(TEXT("Walkable")) == ETheatreNavAreaOverride::Walkable);
	TestTrue(TEXT("null parses"),
		ParseNavAreaOverride(TEXT("null")) == ETheatreNavAreaOverride::Blocking);

	// The strict-parse decision. ADR 33 A1 leaves the full value set open, so a future value must be
	// REJECTED by an older build rather than silently ignored — an ignored value is a wrong navmesh, a
	// rejected one is a bug report.
	TestTrue(TEXT("an unrecognised value is Malformed, never a silent fallback"),
		ParseNavAreaOverride(TEXT("walkable-ish")) == ETheatreNavAreaOverride::Malformed);
	TestTrue(TEXT("a future numeric area id is rejected rather than ignored"),
		ParseNavAreaOverride(TEXT("12")) == ETheatreNavAreaOverride::Malformed);

	ETheatreNavCategory Category = ETheatreNavCategory::Unknown;
	ETheatreNavAreaOverride Override = ETheatreNavAreaOverride::Absent;

	// The override is the whole point of D10: the prefix rule WILL be wrong for a walkable prop or an
	// unwalkable one, and this is the escape hatch.
	TestEqual(TEXT("an override makes a foliage prim walkable"),
		(int32)ResolveAreaId(TEXT("/world/sq01/fol/hedgewalk1"), TEXT("walkable"), Category, Override),
		(int32)WalkableAreaId);
	TestTrue(TEXT("...and reports that it was overridden"),
		Override == ETheatreNavAreaOverride::Walkable);

	TestEqual(TEXT("an override makes a prop blocking"),
		(int32)ResolveAreaId(TEXT("/world/sq01/prp/statue1"), TEXT("null"), Category, Override),
		(int32)NullAreaId);
	TestTrue(TEXT("...and the category is still reported for diagnostics"),
		Category == ETheatreNavCategory::Prp);

	// A malformed value falls back to the category default so one typo cannot strand a whole shot —
	// but it must come back out as Malformed, or the strict parse above achieves nothing.
	TestEqual(TEXT("a malformed value falls back to the category default"),
		(int32)ResolveAreaId(TEXT("/world/sq01/env/cliff1"), TEXT("wlakable"), Category, Override),
		(int32)WalkableAreaId);
	TestTrue(TEXT("...and the malformed value is still surfaced to the caller"),
		Override == ETheatreNavAreaOverride::Malformed);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavSpanMergeTest,
	"Theatre.Blocking.NavSpanMerge.CoincidentSurfaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavSpanMergeTest::RunTest(const FString& Parameters)
{
	const uint8 Walk = TheatreNavAreas::WalkableAreaId;
	const uint8 Null = TheatreNavAreas::NullAreaId;

	auto Span = [](uint32 InTop, uint8 InArea)
	{
		FTheatreNavSpanRange S;
		S.MaxCell = InTop;
		S.MinCell = InTop > 0 ? InTop - 1 : 0;
		S.AreaId = InArea;
		return S;
	};

	TArray<int32> Discards;

	// Two intersecting cliff walls diverging by 3 cells, tolerance 7: same surface, fuse.
	{
		const FTheatreNavSpanRange Column[] = { Span(100, Walk), Span(97, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TestEqual(TEXT("near-coincident surfaces fuse to one"), Discards.Num(), 1);
		TestEqual(TEXT("the lower of the pair is the one dropped"), Discards[0], 1);
	}

	// A 3m crate under prp/: far beyond tolerance, so the ground beneath it SURVIVES. This is the
	// case that kills the naive "keep the topmost walkable span" form.
	{
		const FTheatreNavSpanRange Column[] = { Span(300, Walk), Span(100, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TestEqual(TEXT("a genuinely separated layer is kept, not eaten"), Discards.Num(), 0);
	}

	// Three treads, each within tolerance of the one above but NOT of the top. Measuring against the
	// previous span would collapse the whole flight onto its top step; measuring against the last KEPT
	// span preserves it. Only visible with three or more spans.
	{
		const FTheatreNavSpanRange Column[] = { Span(100, Walk), Span(94, Walk), Span(88, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TestEqual(TEXT("a staircase does not collapse into its top step"), Discards.Num(), 1);
		TestEqual(TEXT("only the middle tread fuses upward"), Discards[0], 1);
	}

	// Foliage neither competes nor anchors. Without the skip, the canopy at 300 would become the
	// reference and the ground at 100 would read as a separate layer measured against a leaf.
	{
		const FTheatreNavSpanRange Column[] = { Span(300, Null), Span(100, Walk), Span(97, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TestEqual(TEXT("a blocking span is never discarded and never anchors"), Discards.Num(), 1);
		TestEqual(TEXT("the two ground surfaces still fuse to each other"), Discards[0], 2);
	}

	// Exactly co-planar duplicates — the clifwh/clifwh1 case from the 2026-08-26 probe, which were
	// identical to three decimals. Zero separation fuses even at zero tolerance.
	{
		const FTheatreNavSpanRange Column[] = { Span(100, Walk), Span(100, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 0, Null, Discards);
		TestEqual(TEXT("exact duplicates fuse even at zero tolerance"), Discards.Num(), 1);
	}

	// Zero tolerance must not fuse anything merely close, or "fuse only what is coincident" is a lie.
	{
		const FTheatreNavSpanRange Column[] = { Span(100, Walk), Span(99, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 0, Null, Discards);
		TestEqual(TEXT("zero tolerance keeps a one-cell separation"), Discards.Num(), 0);
	}

	// Degenerate inputs: nothing to merge, and no crash.
	{
		const FTheatreNavSpanRange Single[] = { Span(100, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Single, 7, Null, Discards);
		TestEqual(TEXT("a single span discards nothing"), Discards.Num(), 0);

		TheatreNavSpanMerge::SelectDiscards(TArrayView<const FTheatreNavSpanRange>(), 7, Null, Discards);
		TestEqual(TEXT("an empty column discards nothing"), Discards.Num(), 0);
	}

	// The output array is reset per call, not appended to. A caller iterating thousands of columns
	// with one reusable array would otherwise accumulate every column's discards into the next.
	{
		const FTheatreNavSpanRange Column[] = { Span(100, Walk), Span(97, Walk) };
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TheatreNavSpanMerge::SelectDiscards(Column, 7, Null, Discards);
		TestEqual(TEXT("results do not accumulate across calls"), Discards.Num(), 1);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
