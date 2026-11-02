// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavRecast.h"

#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavCoords.h"
#include "Blocking/TheatreNavSpanMerge.h"

#include "Algo/Reverse.h"
#include "Misc/ScopeExit.h"

#include "Recast/Recast.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavRecast, Log, All);

// The two IDs are mirrored in TheatreNavAreas.h so that header (and its tests) compile against Core
// alone. This is the one translation unit that sees both, so it is the only place the mirror can be
// checked. If Recast ever renumbers, this fails at compile time rather than producing a navmesh where
// every triangle is silently non-walkable.
static_assert(TheatreNavAreas::WalkableAreaId == RC_WALKABLE_AREA,
	"TheatreNavAreas::WalkableAreaId has drifted from RC_WALKABLE_AREA.");
static_assert(TheatreNavAreas::NullAreaId == RC_NULL_AREA,
	"TheatreNavAreas::NullAreaId has drifted from RC_NULL_AREA.");

namespace TheatreNavRecast
{
	namespace Private
	{
		/**
		 *  Routes Recast's own log into UE_LOG and keeps the last error for the report.
		 *
		 *  Not optional polish. Every Recast stage returns a bare bool; when one fails, its message is
		 *  the ONLY explanation of why, and ADR 33 D7 requires a failure to name its cause. Without
		 *  this, a failed build reports "rcBuildRegions returned false" and nothing else.
		 */
		class FTheatreRecastContext final : public rcContext
		{
		public:
			FTheatreRecastContext() : rcContext(/*state=*/true) {}

			/** Last RC_LOG_ERROR seen, for FTheatreBakeReport::Message. */
			FString LastError;

		protected:
			virtual void doLog(const rcLogCategory InCategory, const char* InMsg, const int InLen) override
			{
				if (!InMsg || InLen <= 0)
				{
					return;
				}

				// Recast hands back a non-terminated buffer plus a length; constructing from the
				// pointer alone would read past the end.
				const FString Message = FString(InLen, ANSI_TO_TCHAR(InMsg));

				switch (InCategory)
				{
				case RC_LOG_ERROR:
					LastError = Message;
					UE_LOG(LogTheatreNavRecast, Error, TEXT("recast: %s"), *Message);
					break;
				case RC_LOG_WARNING:
					UE_LOG(LogTheatreNavRecast, Warning, TEXT("recast: %s"), *Message);
					break;
				default:
					UE_LOG(LogTheatreNavRecast, Verbose, TEXT("recast: %s"), *Message);
					break;
				}
			}
		};

		/** Vertical cm -> cells, rounded UP. Rounding down would quietly make a tolerance smaller than
		 *  asked for, which reads as "the merge did not work" rather than "the cell height is coarse". */
		static int32 VerticalCmToCells(double InCm, double InCellHeightCm)
		{
			checkf(InCellHeightCm > 0.0, TEXT("VerticalCmToCells: cell height must be positive."));
			return FMath::Max(0, FMath::CeilToInt(InCm / InCellHeightCm));
		}

		/** Fails the report with a named stage, always carrying a reason. */
		static bool FailStage(
			FTheatreBakeReport& OutReport,
			ETheatreNavFailureReason InReason,
			const FString& InStage,
			const FString& InRecastError)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = InReason;
			OutReport.Message = InRecastError.IsEmpty()
				? FString::Printf(TEXT("Recast stage '%s' failed or produced zero, and Recast logged no reason."), *InStage)
				: FString::Printf(TEXT("Recast stage '%s' failed: %s"), *InStage, *InRecastError);
			return false;
		}

		/**
		 *  D10 applied to the whole soup: one area ID per triangle, from the owning span's prim path.
		 *
		 *  Replaces rcMarkWalkableTriangles, which decides on SLOPE ALONE. Slope alone put 223
		 *  triangles of tree canopy into the walkable set on a real probe (ADR 33 A1 E1) — navmesh
		 *  floor in the branches. Slope still applies afterwards via rcClearUnwalkableTriangles, so a
		 *  vertical env wall is still not floor; category decides ELIGIBILITY, slope decides the rest.
		 *
		 *  The `theatre:navArea` override arrives on the span, read once per component by the gather —
		 *  which is the only stage with USD access, since ADR 30 D2 keeps pxr out of this one.
		 */
		static void AssignTriangleAreas(
			const FTheatreNavTriSoup& InSoup,
			TArray<unsigned char>& OutAreas,
			int32& OutWalkableCandidateTris,
			int32& OutBlockingTris,
			int32& OutUnattributedTris)
		{
			const int32 TriangleCount = InSoup.NumTriangles();

			// RC_NULL_AREA is the safe default for any triangle no span claims: it blocks rather than
			// becoming floor, so an indexing mistake here fails visibly as missing navmesh instead of
			// inventing walkable surface out of unowned geometry.
			OutAreas.Init(RC_NULL_AREA, TriangleCount);

			OutWalkableCandidateTris = 0;
			OutBlockingTris = 0;
			OutUnattributedTris = 0;

			for (const FTheatreNavSourceSpan& Span : InSoup.Sources)
			{
				ETheatreNavCategory Category = ETheatreNavCategory::Unknown;
				ETheatreNavAreaOverride Override = ETheatreNavAreaOverride::Absent;

				const uint8 AreaId = TheatreNavAreas::ResolveAreaId(
					Span.PrimPath, Span.NavAreaOverride, Category, Override);

				if (Override == ETheatreNavAreaOverride::Malformed)
				{
					// Required by TheatreNavAreas: a malformed value falls back to the category default
					// but must never be silent, or the strict parse achieves nothing.
					UE_LOG(LogTheatreNavRecast, Warning,
						TEXT("%s authors an unparseable %s; using the %s category default."),
						*Span.PrimPath, TheatreNavAreas::NavAreaAttributeName,
						TheatreNavAreas::LexToString(Category));
				}

				if (Category == ETheatreNavCategory::Unknown)
				{
					// Reported because Unknown is NOT walkable, and an unattributed landscape would
					// therefore come back as an empty navmesh. The count is what points a human at the
					// cause instead of at Recast.
					UE_LOG(LogTheatreNavRecast, Warning,
						TEXT("Component %s resolved no prim category; treated as blocking. %d triangles."),
						*Span.ComponentName.ToString(), Span.IndexCount / 3);
				}

				// FirstIndex/IndexCount are in INDICES, not triangles — the struct says so and getting
				// it wrong scales every span's range by three, which lands inside the array for small
				// soups and produces a plausible, wrong area assignment.
				const int32 FirstTri = Span.FirstIndex / 3;
				const int32 TriCount = Span.IndexCount / 3;

				for (int32 Offset = 0; Offset < TriCount; ++Offset)
				{
					const int32 TriIndex = FirstTri + Offset;
					if (!OutAreas.IsValidIndex(TriIndex))
					{
						continue;
					}
					OutAreas[TriIndex] = AreaId;
				}

				if (Category == ETheatreNavCategory::Unknown)
				{
					OutUnattributedTris += TriCount;
				}

				if (AreaId == RC_WALKABLE_AREA)
				{
					OutWalkableCandidateTris += TriCount;
				}
				else
				{
					OutBlockingTris += TriCount;
				}
			}
		}

		/**
		 *  ADR 33 A2 (B), phase 1 of 2 — pick the span each mark is standing on.
		 *
		 *  RUNS BEFORE the ledge and low-height filters. That is a correction to an earlier ordering call
		 *  of mine which was wrong. Anchoring after the filters looked right — prune from the final set,
		 *  so an occluded floor can never become an anchor — but it fails on exactly the case that
		 *  matters: a mark placed AT a tree stands on ground the tree itself occludes, so by the time the
		 *  filters have run the mark's real surface is already non-walkable and the anchor latches onto
		 *  some unrelated scrap nearby. Measured 2026-08-26: both marks anchored to slivers and the prune
		 *  then deleted 475,774 of 475,902 walkable spans, leaving 128 and no contours.
		 *
		 *  So the phases split: anchor while the mark's own surface still exists, prune once the filters
		 *  have had their say. An anchor whose span is filtered away between the phases is not an error —
		 *  it IS the diagnosis, and phase 2 counts it.
		 *
		 *  @return the anchor span, or nullptr when nothing walkable is within the radius.
		 */
		static rcSpan* FindMarkAnchor(
			rcHeightfield& InHeightfield,
			const FVector& InMarkUE,
			int32 InAnchorRadiusCells)
		{
			rcReal MarkRecast[3];
			TheatreNav::UnrealToRecastFlat(InMarkUE, MarkRecast);

			// Grid indices come from components 0 and 2. Component 1 is the VERTICAL axis (Recast is
			// Y-up), so using it as a grid coordinate silently indexes a wrong column.
			const int32 CentreX = FMath::FloorToInt(
				(MarkRecast[0] - InHeightfield.bmin[0]) / InHeightfield.cs);
			const int32 CentreZ = FMath::FloorToInt(
				(MarkRecast[2] - InHeightfield.bmin[2]) / InHeightfield.cs);

			const double MarkHeightCells = (MarkRecast[1] - InHeightfield.bmin[1]) / InHeightfield.ch;

			rcSpan* Best = nullptr;
			double BestDelta = TNumericLimits<double>::Max();

			for (int32 OffsetZ = -InAnchorRadiusCells; OffsetZ <= InAnchorRadiusCells; ++OffsetZ)
			{
				for (int32 OffsetX = -InAnchorRadiusCells; OffsetX <= InAnchorRadiusCells; ++OffsetX)
				{
					const int32 X = CentreX + OffsetX;
					const int32 Z = CentreZ + OffsetZ;
					if (X < 0 || X >= InHeightfield.width || Z < 0 || Z >= InHeightfield.height)
					{
						continue;
					}

					for (rcSpan* Span = InHeightfield.spans[X + Z * InHeightfield.width];
						 Span; Span = Span->next)
					{
						if (Span->data.area == RC_NULL_AREA)
						{
							continue;
						}

						// Nearest by smax, the walkable SURFACE. Comparing against smin would measure the
						// mark against the underside of the solid it is standing on.
						const double Delta =
							FMath::Abs(static_cast<double>(Span->data.smax) - MarkHeightCells);
						if (Delta < BestDelta)
						{
							BestDelta = Delta;
							Best = Span;
						}
					}
				}
			}

			return Best;
		}


		/**
		 *  ADR 33 A2 (B), phase 2 of 2 — keep only the walkable components the anchors sit in.
		 *
		 *  Labels every currently-walkable span into connected components, then keeps the components
		 *  containing the anchors and nulls the rest. Pruned spans stay solid and keep occluding; they
		 *  only stop being floor.
		 *
		 *  Components are labelled FIRST and selected second, rather than flood-filling outward from the
		 *  anchors. The two are equivalent when an anchor is on a real surface, and very much not when it
		 *  is on a sliver: flood-fill-from-anchor happily returns a 64-span island and prunes the world,
		 *  whereas labelling first makes the size of what is about to be kept visible BEFORE keeping it.
		 *  That is what OutKeptSpans exists for, and it is the number that would have caught this
		 *  immediately.
		 *
		 *  Connectivity is the standard heightfield test — two walkable spans in 4-adjacent columns are
		 *  connected when their tops are within walkableClimb. Deliberately the same predicate Recast
		 *  uses to build the compact heightfield, so a span kept here is one the next stage also treats
		 *  as connected. Anything looser keeps spans that then fail to link, which presents as a
		 *  mysteriously fragmented navmesh.
		 *
		 *  @return spans pruned. OutAnchorsOccluded counts anchors whose own span was filtered away
		 *          between the phases — a mark standing on ground its own object occludes.
		 *
		 *  Doc 89a slice X4: InAnchorPositionsUE is parallel to InAnchors. Only the first
		 *  InNumLargestPreferred anchors (START / GOAL - the two this pass has always had) may swap their
		 *  nearest component for a larger one within radius; every further anchor (a Route take's extra
		 *  marks, traversal take-offs / landings, an obstacle top - FRecastBuildParams::ExtraAnchorsUE)
		 *  keeps the component its OWN nearest-by-height span is in. Extra anchors only ever ADD kept
		 *  components; with none, the call is the two-anchor one exactly.
		 */
		static int32 PruneToAnchoredComponents(
			rcHeightfield& InOutHeightfield,
			TArrayView<rcSpan* const> InAnchors,
			TArrayView<const FVector> InAnchorPositionsUE,
			int32 InNumLargestPreferred,
			int32 InWalkableClimbCells,
			int32 InAnchorRadiusCells,
			int32& OutAnchorsOccluded,
			int32& OutKeptSpans,
			int32& OutTotalWalkable)
		{
			OutAnchorsOccluded = 0;
			OutKeptSpans = 0;
			OutTotalWalkable = 0;

			const int32 Width = InOutHeightfield.width;
			const int32 Height = InOutHeightfield.height;
			const int32 ColumnCount = Width * Height;
			if (ColumnCount <= 0)
			{
				return 0;
			}

			// Flattened once. Walking the span linked lists inside the labelling would make this
			// quadratic in span count, and a large box already carries 500k+ spans.
			TArray<TArray<rcSpan*>> Columns;
			Columns.SetNum(ColumnCount);
			TMap<rcSpan*, TPair<int32, int32>> SpanLocation;

			for (int32 ColumnIndex = 0; ColumnIndex < ColumnCount; ++ColumnIndex)
			{
				for (rcSpan* Span = InOutHeightfield.spans[ColumnIndex]; Span; Span = Span->next)
				{
					const int32 SpanIndex = Columns[ColumnIndex].Add(Span);
					if (Span->data.area != RC_NULL_AREA)
					{
						++OutTotalWalkable;
						SpanLocation.Add(Span, TPair<int32, int32>(ColumnIndex, SpanIndex));
					}
				}
			}

			if (OutTotalWalkable == 0)
			{
				return 0;
			}

			// --- Label components over the walkable set.
			TMap<TPair<int32, int32>, int32> ComponentOf;
			TArray<int32> ComponentSize;

			const int32 NeighbourOffsets[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			TArray<TPair<int32, int32>> Frontier;

			for (int32 ColumnIndex = 0; ColumnIndex < ColumnCount; ++ColumnIndex)
			{
				for (int32 SpanIndex = 0; SpanIndex < Columns[ColumnIndex].Num(); ++SpanIndex)
				{
					if (Columns[ColumnIndex][SpanIndex]->data.area == RC_NULL_AREA)
					{
						continue;
					}

					const TPair<int32, int32> Seed(ColumnIndex, SpanIndex);
					if (ComponentOf.Contains(Seed))
					{
						continue;
					}

					const int32 Label = ComponentSize.Add(0);
					Frontier.Reset();
					Frontier.Add(Seed);
					ComponentOf.Add(Seed, Label);

					while (Frontier.Num() > 0)
					{
						const TPair<int32, int32> Current = Frontier.Pop(EAllowShrinking::No);
						++ComponentSize[Label];

						const rcSpan* CurrentSpan = Columns[Current.Key][Current.Value];
						const int32 X = Current.Key % Width;
						const int32 Z = Current.Key / Width;

						for (const int32(&Offset)[2] : NeighbourOffsets)
						{
							const int32 NX = X + Offset[0];
							const int32 NZ = Z + Offset[1];
							if (NX < 0 || NX >= Width || NZ < 0 || NZ >= Height)
							{
								continue;
							}

							const int32 NeighbourColumn = NX + NZ * Width;
							for (int32 NeighbourIndex = 0;
								 NeighbourIndex < Columns[NeighbourColumn].Num(); ++NeighbourIndex)
							{
								const rcSpan* Neighbour = Columns[NeighbourColumn][NeighbourIndex];
								if (Neighbour->data.area == RC_NULL_AREA)
								{
									continue;
								}

								// smax is UNSIGNED. Subtract in a signed type — a downhill step would
								// otherwise wrap to a huge positive and the climb test would pass for
								// anything.
								const int64 Drop = static_cast<int64>(Neighbour->data.smax)
									- static_cast<int64>(CurrentSpan->data.smax);
								if (FMath::Abs(Drop) > static_cast<int64>(InWalkableClimbCells))
								{
									continue;
								}

								const TPair<int32, int32> Key(NeighbourColumn, NeighbourIndex);
								if (!ComponentOf.Contains(Key))
								{
									ComponentOf.Add(Key, Label);
									Frontier.Add(Key);
								}
							}
						}
					}
				}
			}

			// --- Select the anchors' components.
			//
			// The phase-1 anchor is nearest-by-HEIGHT, which is the right rule for a mark sitting on a
			// surface and a meaningless one for a mark floating metres above it — and a mark authored at
			// an asset origin does exactly that. So the component the nearest span belongs to is treated
			// as a CANDIDATE, and where a substantially larger component also has a span within the same
			// radius, that one wins.
			//
			// This is not the horizontal search brief A6 forbids. A6 is about moving the MARK to a better
			// location; this picks which SURFACE, among those the mark is already within tolerance of, it
			// is standing on. Same distinction as layer disambiguation. The mark's coordinates never
			// change, and the query stage still enforces the snap tolerance independently.
			//
			// Only surfaces at the anchor's OWN height compete (tops within walkableClimb of the anchor
			// span's top). Measured 2026-10-23: a START on a causeway top swapped to the riverbed 250 cm
			// below it - same columns, bigger component - and the top was pruned out from under the mark.
			// The tree-hole fragment this rule exists for sits level with the ground around it.
			auto LargestComponentNearMark = [&](const FVector& InMarkUE, int64 InAnchorTop) -> int32
			{
				rcReal MarkRecast[3];
				TheatreNav::UnrealToRecastFlat(InMarkUE, MarkRecast);

				const int32 CentreX = FMath::FloorToInt(
					(MarkRecast[0] - InOutHeightfield.bmin[0]) / InOutHeightfield.cs);
				const int32 CentreZ = FMath::FloorToInt(
					(MarkRecast[2] - InOutHeightfield.bmin[2]) / InOutHeightfield.cs);

				int32 BestLabel = INDEX_NONE;
				int32 BestSize = 0;

				for (int32 OffsetZ = -InAnchorRadiusCells; OffsetZ <= InAnchorRadiusCells; ++OffsetZ)
				{
					for (int32 OffsetX = -InAnchorRadiusCells; OffsetX <= InAnchorRadiusCells; ++OffsetX)
					{
						const int32 X = CentreX + OffsetX;
						const int32 Z = CentreZ + OffsetZ;
						if (X < 0 || X >= Width || Z < 0 || Z >= Height)
						{
							continue;
						}

						const int32 ColumnIndex = X + Z * Width;
						for (int32 SpanIndex = 0; SpanIndex < Columns[ColumnIndex].Num(); ++SpanIndex)
						{
							if (Columns[ColumnIndex][SpanIndex]->data.area == RC_NULL_AREA)
							{
								continue;
							}
							// smax is UNSIGNED - compare in a signed type.
							if (FMath::Abs(static_cast<int64>(Columns[ColumnIndex][SpanIndex]->data.smax) - InAnchorTop)
								> InWalkableClimbCells)
							{
								continue;
							}
							if (const int32* Label =
									ComponentOf.Find(TPair<int32, int32>(ColumnIndex, SpanIndex)))
							{
								if (ComponentSize[*Label] > BestSize)
								{
									BestSize = ComponentSize[*Label];
									BestLabel = *Label;
								}
							}
						}
					}
				}

				return BestLabel;
			};

			TSet<int32> KeptComponents;
			for (int32 AnchorIndex = 0; AnchorIndex < InAnchors.Num(); ++AnchorIndex)
			{
				rcSpan* const Anchor = InAnchors[AnchorIndex];
				if (Anchor == nullptr)
				{
					continue;
				}

				// The anchor WAS walkable in phase 1. If it is not now, the filters removed it — the mark
				// stands on ground occluded by the very object it was placed against. Counted, not worked
				// around: substituting a different surface here would be the horizontal search brief A6
				// forbids, dressed up as a technicality.
				const TPair<int32, int32>* Location = SpanLocation.Find(Anchor);
				if (Location == nullptr)
				{
					++OutAnchorsOccluded;
					continue;
				}

				const int32* NearestLabel = ComponentOf.Find(*Location);
				if (NearestLabel == nullptr)
				{
					continue;
				}

				// Doc 89a X4: an extra anchor (a mark on an obstacle top, a take-off, a landing) keeps its OWN component. The
				// largest-nearby rule below would trade an obstacle's top for the floor beside it - the very patch it exists to keep.
				if (AnchorIndex >= InNumLargestPreferred || !InAnchorPositionsUE.IsValidIndex(AnchorIndex))
				{
					KeptComponents.Add(*NearestLabel);
					continue;
				}

				// Prefer the largest component the mark is within radius of, over the one the
				// nearest-by-height span happens to belong to. Measured 2026-08-26: the nearest span was
				// a fragment inside the hole the tree's own collision carves, its component held 64
				// spans, and keeping only that pruned 475,774 of 475,902.
				const int32 LargestLabel = LargestComponentNearMark(InAnchorPositionsUE[AnchorIndex],
					static_cast<int64>(Anchor->data.smax));
				const int32 ChosenLabel =
					(LargestLabel != INDEX_NONE && ComponentSize[LargestLabel] > ComponentSize[*NearestLabel])
						? LargestLabel
						: *NearestLabel;

				if (ChosenLabel != *NearestLabel)
				{
					UE_LOG(LogTheatreNavRecast, Log,
						TEXT("anchor %d: nearest span sits on a %d-span component, preferring the "
							 "%d-span one also within radius"),
						AnchorIndex, ComponentSize[*NearestLabel], ComponentSize[ChosenLabel]);
				}

				KeptComponents.Add(ChosenLabel);
			}

			// Nothing to keep means every anchor was occluded or absent. Pruning everything would turn
			// that into an empty navmesh, which the Detour stage would then report as its own problem.
			// Leave the field untouched so the QUERY stage reports off-navmesh and names the real cause
			// with the distance to the nearest surface attached.
			if (KeptComponents.Num() == 0)
			{
				return 0;
			}

			for (const int32 Label : KeptComponents)
			{
				OutKeptSpans += ComponentSize[Label];
			}

			// The component-size distribution, because "kept 128 of 475902" does not say WHICH of two
			// very different things went wrong, and guessing between them has already cost two rounds.
			//
			//   largest component is huge, anchors are on small ones  -> the ANCHORING is picking
			//     slivers. Nearest-by-height is meaningless for a mark floating metres above the
			//     surface, which is exactly what a mark authored at an asset origin does.
			//   every component is small                              -> the walkable FIELD is genuinely
			//     shattered, and no anchoring rule can assemble a path out of it.
			{
				TArray<int32> Sorted = ComponentSize;
				Sorted.Sort([](int32 A, int32 B) { return A > B; });

				FString TopSizes;
				for (int32 Index = 0; Index < FMath::Min(5, Sorted.Num()); ++Index)
				{
					TopSizes += FString::Printf(TEXT("%s%d"), Index ? TEXT(", ") : TEXT(""), Sorted[Index]);
				}

				FString AnchorRanks;
				for (const int32 Label : KeptComponents)
				{
					const int32 Size = ComponentSize[Label];
					const int32 Rank = Sorted.IndexOfByKey(Size);
					AnchorRanks += FString::Printf(TEXT("%s%d spans (rank %d)"),
						AnchorRanks.IsEmpty() ? TEXT("") : TEXT(", "), Size, Rank + 1);
				}

				UE_LOG(LogTheatreNavRecast, Log,
					TEXT("walkable components: %d total, largest [%s]; anchors sit on %s"),
					ComponentSize.Num(), *TopSizes, *AnchorRanks);
			}

			int32 Pruned = 0;
			for (int32 ColumnIndex = 0; ColumnIndex < ColumnCount; ++ColumnIndex)
			{
				for (int32 SpanIndex = 0; SpanIndex < Columns[ColumnIndex].Num(); ++SpanIndex)
				{
					rcSpan* Span = Columns[ColumnIndex][SpanIndex];
					if (Span->data.area == RC_NULL_AREA)
					{
						continue;
					}

					const int32* Label = ComponentOf.Find(TPair<int32, int32>(ColumnIndex, SpanIndex));
					if (Label == nullptr || !KeptComponents.Contains(*Label))
					{
						// Cleared to null, NOT unlinked: the span is still solid geometry and must keep
						// occluding. It only stops being floor.
						Span->data.area = RC_NULL_AREA;
						++Pruned;
					}
				}
			}

			return Pruned;
		}

		/**
		 *  D11 applied to the heightfield.
		 *
		 *  Runs BEFORE rcFilterLedgeSpans, and that ordering is the whole point. The gaps this exists
		 *  to remove ARE ledge marks: where two intersecting env surfaces diverge, the lower one
		 *  becomes a ledge and its walkable flag is cleared, leaving a hole. Merging first deletes the
		 *  redundant lower surface, so there is no drop for the ledge filter to find. Merging after
		 *  would arrive to find the holes already punched.
		 *
		 *  Discards by clearing the area to RC_NULL_AREA rather than unlinking the span. The span still
		 *  occludes — which is correct, it is still solid geometry — it just stops being floor. This
		 *  also keeps the pass non-destructive to Recast's span pool.
		 */
		static int32 MergeCoincidentSurfaces(
			rcHeightfield& InOutHeightfield,
			int32 InFuseToleranceCells)
		{
			int32 TotalDiscarded = 0;

			TArray<FTheatreNavSpanRange> ColumnTopDown;
			TArray<rcSpan*> ColumnSpans;
			TArray<int32> Discards;

			const int32 ColumnCount = InOutHeightfield.width * InOutHeightfield.height;

			for (int32 ColumnIndex = 0; ColumnIndex < ColumnCount; ++ColumnIndex)
			{
				ColumnTopDown.Reset();
				ColumnSpans.Reset();

				// Recast stores columns BOTTOM-UP. SelectDiscards asserts top-down input rather than
				// sorting, so the reversal happens here, deliberately and visibly.
				for (rcSpan* Span = InOutHeightfield.spans[ColumnIndex]; Span; Span = Span->next)
				{
					ColumnSpans.Add(Span);
				}
				if (ColumnSpans.Num() < 2)
				{
					continue;
				}

				Algo::Reverse(ColumnSpans);

				ColumnTopDown.Reserve(ColumnSpans.Num());
				for (const rcSpan* Span : ColumnSpans)
				{
					// Nested under `data` — UE's rcSpan, not upstream's.
					FTheatreNavSpanRange Range;
					Range.MinCell = Span->data.smin;
					Range.MaxCell = Span->data.smax;
					Range.AreaId = static_cast<uint8>(Span->data.area);
					ColumnTopDown.Add(Range);
				}

				TheatreNavSpanMerge::SelectDiscards(
					ColumnTopDown, InFuseToleranceCells, RC_NULL_AREA, Discards);

				for (const int32 DiscardIndex : Discards)
				{
					ColumnSpans[DiscardIndex]->data.area = RC_NULL_AREA;
				}
				TotalDiscarded += Discards.Num();
			}

			return TotalDiscarded;
		}
	}


	FRecastBuild::~FRecastBuild()
	{
		Reset();
	}

	FRecastBuild::FRecastBuild(FRecastBuild&& InOther) noexcept
		: PolyMesh(InOther.PolyMesh)
		, DetailMesh(InOther.DetailMesh)
	{
		InOther.PolyMesh = nullptr;
		InOther.DetailMesh = nullptr;
	}

	FRecastBuild& FRecastBuild::operator=(FRecastBuild&& InOther) noexcept
	{
		if (this != &InOther)
		{
			Reset();
			PolyMesh = InOther.PolyMesh;
			DetailMesh = InOther.DetailMesh;
			InOther.PolyMesh = nullptr;
			InOther.DetailMesh = nullptr;
		}
		return *this;
	}

	void FRecastBuild::Reset()
	{
		// Detail mesh first: it is derived from the poly mesh, mirroring the query-before-mesh order in
		// FTheatreNavMeshHandle.
		if (DetailMesh)
		{
			rcFreePolyMeshDetail(DetailMesh);
			DetailMesh = nullptr;
		}
		if (PolyMesh)
		{
			rcFreePolyMesh(PolyMesh);
			PolyMesh = nullptr;
		}
	}

	void FRecastBuild::AdoptMeshes(rcPolyMesh* InPolyMesh, rcPolyMeshDetail* InDetailMesh)
	{
		Reset();
		PolyMesh = InPolyMesh;
		DetailMesh = InDetailMesh;
	}


	bool BuildRecastNavData(
		const FTheatreNavTriSoup& InSoup,
		const FRecastBuildParams& InParams,
		FRecastBuild& OutBuild,
		FTheatreBakeReport& OutReport)
	{
		using namespace Private;

		const double StartSeconds = FPlatformTime::Seconds();
		OutBuild.Reset();

		if (!InParams.Agent.IsValid())
		{
			return FailStage(OutReport, ETheatreNavFailureReason::InvalidAgentParams,
				TEXT("params"), InParams.Agent.DescribeInvalid());
		}
		if (InSoup.IsEmpty())
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("input"), TEXT("the gathered soup is empty; nothing to rasterise."));
		}
		if (InParams.CellSizeCm <= 0.0 || InParams.CellHeightCm <= 0.0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::GridSizeUnexpected,
				TEXT("params"), FString::Printf(
					TEXT("cell size/height must be positive (cs %.3f, ch %.3f)."),
					InParams.CellSizeCm, InParams.CellHeightCm));
		}

		FTheatreRecastContext Ctx;

		// --- Box. From the REQUESTED box, never the soup's bounds. See FRecastBuildParams.
		const FBox RecastBox = TheatreNav::UnrealToRecastBox(InParams.RequestedBoxUE);

		rcReal BMin[3] = { RecastBox.Min.X, RecastBox.Min.Y, RecastBox.Min.Z };
		rcReal BMax[3] = { RecastBox.Max.X, RecastBox.Max.Y, RecastBox.Max.Z };

		const rcReal CellSize = InParams.CellSizeCm;
		const rcReal CellHeight = InParams.CellHeightCm;

		int32 GridWidth = 0;
		int32 GridHeight = 0;
		rcCalcGridSize(BMin, BMax, CellSize, &GridWidth, &GridHeight);

		OutReport.CellSizeCm = InParams.CellSizeCm;
		OutReport.CellHeightCm = InParams.CellHeightCm;
		OutReport.GridWidth = GridWidth;
		OutReport.GridHeight = GridHeight;

		if (GridWidth <= 0 || GridHeight <= 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::GridSizeUnexpected,
				TEXT("rcCalcGridSize"), FString::Printf(
					TEXT("grid is %dx%d for box %s — the box derivation is wrong, not the scene."),
					GridWidth, GridHeight, *InParams.RequestedBoxUE.ToString()));
		}

		// --- Vertices: UE cm/Z-up/left-handed -> Recast. Flat 3-double stride, which is what every
		//     Recast entry point consumes, and rcReal IS double here so no narrowing happens.
		TArray<rcReal> Verts;
		Verts.SetNumUninitialized(InSoup.Verts.Num() * 3);
		for (int32 VertIndex = 0; VertIndex < InSoup.Verts.Num(); ++VertIndex)
		{
			TheatreNav::UnrealToRecastFlat(InSoup.Verts[VertIndex], &Verts[VertIndex * 3]);
		}

		// --- Indices, with the BASIS winding flip applied here.
		//
		// T3 flip source 1 of 3, and the one the gather deliberately does NOT do: the OBJ dump header
		// says "UE winding (basis flip NOT applied)" because the soup is held in UE winding. The
		// UE->Recast basis has determinant -1, so every triangle reverses under conversion. Sources 2
		// and 3 (mirrored transform, bFlipNormals) were already resolved per-component at gather time.
		// Applying this twice, or not at all, inverts every normal and yields a navmesh on the
		// undersides of surfaces — which still generates polygons and still looks like it worked.
		TArray<int32> Indices = InSoup.Indices;
		for (int32 Base = 0; Base + 2 < Indices.Num(); Base += 3)
		{
			TheatreNav::FlipTriangleWinding(Indices[Base], Indices[Base + 1], Indices[Base + 2]);
		}

		// --- D10: areas per triangle, by category.
		TArray<unsigned char> Areas;
		int32 WalkableCandidateTris = 0;
		int32 BlockingTris = 0;
		int32 UnattributedTris = 0;
		AssignTriangleAreas(InSoup, Areas, WalkableCandidateTris, BlockingTris, UnattributedTris);

		// Into the REPORT, not just the log. A count that exists only in a log line is not a
		// diagnostic — ToDetailedString is what a human reads and what the clarification channel
		// carries, and it would otherwise print zeros for a build that worked.
		OutReport.WalkableCandidateTriangles = WalkableCandidateTris;
		OutReport.BlockingTriangles = BlockingTris;
		OutReport.UnattributedTriangles = UnattributedTris;

		UE_LOG(LogTheatreNavRecast, Log,
			TEXT("areas: %d walkable-candidate tris, %d blocking, %d unattributed (of %d)"),
			WalkableCandidateTris, BlockingTris, UnattributedTris, InSoup.NumTriangles());

		if (WalkableCandidateTris == 0)
		{
			// Distinct from an empty gather, and worth failing early on: under D10 this means the box
			// contains geometry but none of it is env/ or prp/, so no amount of Recast tuning will
			// produce a path. Reported as the category question it is.
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("area assignment"), FString::Printf(
					TEXT("no triangle is walkable-eligible under D10: %d blocking, %d unattributed. ")
					TEXT("The box contains geometry but none of it is env/ or prp/."),
					BlockingTris, UnattributedTris));
		}

		// --- Slope still applies, ON TOP of category. Category decides eligibility; this clears the
		//     ones too steep to stand on. rcClearUnwalkableTriangles only ever moves a triangle TO
		//     RC_NULL_AREA, so it cannot resurrect a category-blocked one.
		rcClearUnwalkableTriangles(
			&Ctx, InParams.Agent.MaxSlopeDegrees,
			Verts.GetData(), InSoup.Verts.Num(),
			Indices.GetData(), InSoup.NumTriangles(),
			Areas.GetData());

		int32 WalkableAfterSlope = 0;
		for (const unsigned char Area : Areas)
		{
			WalkableAfterSlope += (Area == RC_WALKABLE_AREA) ? 1 : 0;
		}
		OutReport.WalkableTrianglesMarked = WalkableAfterSlope;

		if (WalkableAfterSlope == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcClearUnwalkableTriangles"), FString::Printf(
					TEXT("%d category-eligible triangles were all steeper than %.1f degrees."),
					WalkableCandidateTris, InParams.Agent.MaxSlopeDegrees));
		}

		// --- Heightfield.
		rcHeightfield* Heightfield = rcAllocHeightfield();
		if (!Heightfield)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocHeightfield"), Ctx.LastError);
		}

		// Freed on every exit path below. A ScopeExit rather than a bare call at the end because there
		// are nine early returns after this point and the compact heightfield has the same problem.
		ON_SCOPE_EXIT{ rcFreeHeightField(Heightfield); };

		if (!rcCreateHeightfield(&Ctx, *Heightfield, GridWidth, GridHeight, BMin, BMax, CellSize, CellHeight))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcCreateHeightfield"), Ctx.LastError);
		}

		const int32 WalkableClimbCells = VerticalCmToCells(InParams.Agent.MaxClimbCm, InParams.CellHeightCm);
		const int32 WalkableHeightCells = VerticalCmToCells(InParams.Agent.HeightCm, InParams.CellHeightCm);
		const int32 WalkableRadiusCells = FMath::CeilToInt(InParams.Agent.RadiusCm / InParams.CellSizeCm);

		// flagMergeThr is walkableClimb here only because that is Recast's own convention for
		// rasterisation; D11's surface fusion is a SEPARATE tolerance applied below, deliberately not
		// folded into this argument.
		rcRasterizeTriangles(
			&Ctx, Verts.GetData(), InSoup.Verts.Num(),
			Indices.GetData(), Areas.GetData(), InSoup.NumTriangles(),
			*Heightfield, WalkableClimbCells);

		OutReport.HeightfieldSpanCount = rcGetHeightFieldSpanCount(&Ctx, *Heightfield);
		if (OutReport.HeightfieldSpanCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcRasterizeTriangles"), FString::Printf(
					TEXT("%d triangles rasterised to zero spans. Geometry is outside the heightfield ")
					TEXT("bounds, which means the UE->Recast box conversion is wrong, not the scene."),
					InSoup.NumTriangles()));
		}

		// --- Filters, in the order the outcome depends on.
		rcFilterLowHangingWalkableObstacles(&Ctx, WalkableClimbCells, *Heightfield);

		// ADR 33 A2 (B) phase 1 — anchor the marks HERE, while the surface each one is standing on still
		// exists. The low-height filter below will delete the ground under any object whose collision
		// rises within agent height of it, and a mark placed AT an object is standing on exactly that
		// ground. Anchoring afterwards latches onto unrelated scraps; measured, that pruned 475,774 of
		// 475,902 spans.
		rcSpan* MarkAnchors[2] = { nullptr, nullptr };
		// Parallel to InParams.ExtraAnchorsUE (doc 89a X4); empty unless a traversal take asked for extra anchors.
		TArray<rcSpan*> ExtraAnchorSpans;

		if (InParams.bMarkAnchoredPruning)
		{
			const double AnchorRadiusCm = InParams.AnchorSearchRadiusCm >= 0.0
				? InParams.AnchorSearchRadiusCm
				: FMath::CeilToDouble(InParams.Agent.RadiusCm / InParams.CellSizeCm) * InParams.CellSizeCm;

			const int32 AnchorRadiusCells =
				FMath::Max(1, FMath::CeilToInt(AnchorRadiusCm / InParams.CellSizeCm));

			MarkAnchors[0] = FindMarkAnchor(*Heightfield, InParams.StartMarkUE, AnchorRadiusCells);
			MarkAnchors[1] = FindMarkAnchor(*Heightfield, InParams.GoalMarkUE, AnchorRadiusCells);

			OutReport.MarkAnchorsFound =
				(MarkAnchors[0] != nullptr ? 1 : 0) + (MarkAnchors[1] != nullptr ? 1 : 0);

			UE_LOG(LogTheatreNavRecast, Log,
				TEXT("mark anchors: %d/2 found within %.0fcm (%d cells), pre-filter"),
				OutReport.MarkAnchorsFound, AnchorRadiusCm, AnchorRadiusCells);

			// Doc 89a X4: a Route take with a traversal also anchors every other mark, each take-off / landing and an obstacle
			// top. Same phase (pre-filter), same radius. Empty for every other build - nothing below runs.
			if (InParams.ExtraAnchorsUE.Num() > 0)
			{
				int32 ExtraFound = 0;
				for (const FVector& Extra : InParams.ExtraAnchorsUE)
				{
					rcSpan* const Anchor = FindMarkAnchor(*Heightfield, Extra, AnchorRadiusCells);
					ExtraAnchorSpans.Add(Anchor);
					ExtraFound += Anchor != nullptr ? 1 : 0;
				}
				UE_LOG(LogTheatreNavRecast, Log,
					TEXT("extra anchors (traversal take): %d/%d found within %.0fcm, pre-filter"),
					ExtraFound, InParams.ExtraAnchorsUE.Num(), AnchorRadiusCm);
			}
		}

		// D11 BEFORE the ledge filter. See MergeCoincidentSurfaces: the seams are ledge marks, so the
		// redundant surface has to be gone before the ledge filter looks for a drop.
		if (InParams.bCoincidentSurfaceMerge)
		{
			const double FuseToleranceCm = InParams.GetEffectiveFuseToleranceCm();
			const int32 FuseToleranceCells = VerticalCmToCells(FuseToleranceCm, InParams.CellHeightCm);

			OutReport.WalkableSpansDiscardedByMerge =
				MergeCoincidentSurfaces(*Heightfield, FuseToleranceCells);

			UE_LOG(LogTheatreNavRecast, Log,
				TEXT("coincident-surface merge: tolerance %.1fcm (%d cells), %d walkable spans discarded"),
				FuseToleranceCm, FuseToleranceCells, OutReport.WalkableSpansDiscardedByMerge);
		}

		// UE's rcFilterLedgeSpans is NOT the upstream 4-arg form — it takes three extra parameters
		// (Recast.h:1153). Upstream docs and RecastDemo will both mislead here.
		//
		// RC_SLOPE_FILTER_RECAST is the mode that filters on walkableClimb, i.e. stock Recast
		// behaviour. Chosen deliberately, not defaulted into: every piece of D11's reasoning is built
		// on the seams being walkableClimb-derived ledge marks, so switching to
		// RC_SLOPE_FILTER_USE_HEIGHT_FROM_WALKABLE_SLOPE would change what the merge is compensating
		// for. RC_SLOPE_FILTER_NONE would remove the holes outright but also remove genuine cliff-edge
		// protection, and the lead's requirement is explicitly that a real gap STAYS a hole.
		//
		// maxStepFromWalkableSlope is unused in RECAST mode but must still be a sane value rather than
		// garbage. Epic's own formula, RecastNavMeshGenerator.cpp:5261.
		const rcReal MaxStepFromWalkableSlope =
			CellSize * FMath::Tan(FMath::DegreesToRadians(InParams.Agent.MaxSlopeDegrees));

		rcFilterLedgeSpans(
			&Ctx, WalkableHeightCells, WalkableClimbCells,
			RC_SLOPE_FILTER_RECAST, MaxStepFromWalkableSlope, CellHeight,
			*Heightfield);

		rcFilterWalkableLowHeightSpans(&Ctx, WalkableHeightCells, *Heightfield);

		// ADR 33 A2 (B) phase 2. Phase 1 ran above, before the ledge and low-height filters — see
		// FindMarkAnchor for why the two are deliberately on opposite sides of them.
		if (InParams.bMarkAnchoredPruning && MarkAnchors[0] == nullptr && MarkAnchors[1] == nullptr)
		{
			UE_LOG(LogTheatreNavRecast, Warning,
				TEXT("mark-anchored prune: neither mark found a surface to anchor to; pruning skipped so "
					 "the query stage can name the real cause."));
		}
		else if (InParams.bMarkAnchoredPruning)
		{
			OutReport.bMarkAnchoredPruningRan = true;

			int32 AnchorsOccluded = 0;
			int32 KeptSpans = 0;
			int32 TotalWalkableSpans = 0;

			// The SAME radius phase 1 used and the same number the query stage will snap with. Recomputed
			// rather than captured because a divergence between the two is the bug this whole pass just
			// spent two rounds on.
			const double PruneAnchorRadiusCm = InParams.AnchorSearchRadiusCm >= 0.0
				? InParams.AnchorSearchRadiusCm
				: FMath::CeilToDouble(InParams.Agent.RadiusCm / InParams.CellSizeCm) * InParams.CellSizeCm;
			const int32 PruneAnchorRadiusCells =
				FMath::Max(1, FMath::CeilToInt(PruneAnchorRadiusCm / InParams.CellSizeCm));

			// START / GOAL first (they may prefer the largest nearby component, as always), then the extras (doc 89a X4). With no
			// extras the two arrays are exactly the two anchors and the two marks this call has always had.
			TArray<rcSpan*> AllAnchors = { MarkAnchors[0], MarkAnchors[1] };
			TArray<FVector> AllAnchorPositions = { InParams.StartMarkUE, InParams.GoalMarkUE };
			AllAnchors.Append(ExtraAnchorSpans);
			if (ExtraAnchorSpans.Num() > 0)
			{
				AllAnchorPositions.Append(InParams.ExtraAnchorsUE);
			}
			OutReport.WalkableSpansPrunedByAnchor = PruneToAnchoredComponents(
				*Heightfield, MakeArrayView(AllAnchors), MakeArrayView(AllAnchorPositions), /*InNumLargestPreferred=*/2,
				WalkableClimbCells, PruneAnchorRadiusCells,
				AnchorsOccluded, KeptSpans, TotalWalkableSpans);

			OutReport.MarkAnchorsOccluded = AnchorsOccluded;
			OutReport.WalkableSpansKeptByAnchor = KeptSpans;

			UE_LOG(LogTheatreNavRecast, Log,
				TEXT("mark-anchored prune: %d/2 anchors, %d occluded between phases, kept %d of %d "
					 "walkable spans (%.1f%%), pruned %d"),
				OutReport.MarkAnchorsFound, AnchorsOccluded, KeptSpans, TotalWalkableSpans,
				TotalWalkableSpans > 0 ? 100.0 * KeptSpans / TotalWalkableSpans : 0.0,
				OutReport.WalkableSpansPrunedByAnchor);

			// A prune that keeps a sliver of the walkable set is the failure this pass has already caused
			// once: 128 spans kept of 475,902, then zero contours. It is caught here rather than left to
			// surface three stages later as "rcBuildContours produced nothing", which says nothing about
			// why. Not fatal — the numbers are the finding, and the operator can disable the pass.
			if (TotalWalkableSpans > 1000 && KeptSpans * 100 < TotalWalkableSpans)
			{
				UE_LOG(LogTheatreNavRecast, Warning,
					TEXT("mark-anchored prune kept under 1%% of the walkable set (%d of %d). The anchors "
						 "are almost certainly on isolated fragments rather than the real surface. Disable "
						 "with Theatre.Nav.MarkAnchoredPruning 0 to compare."),
					KeptSpans, TotalWalkableSpans);
			}
		}

		// Timings are split per stage, not lumped. FTheatreBakeReport says why: which stage dominates
		// decides whether a deferred soup cache or an async split ever gets built, and guessing that is
		// how the previous design ended up where it did. One total under "rasterize" would be a guess
		// wearing a measurement's clothes.
		const double RasterizeEndSeconds = FPlatformTime::Seconds();
		OutReport.RasterizeSeconds = RasterizeEndSeconds - StartSeconds;

		// --- Compact heightfield.
		rcCompactHeightfield* Compact = rcAllocCompactHeightfield();
		if (!Compact)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocCompactHeightfield"), Ctx.LastError);
		}
		ON_SCOPE_EXIT{ rcFreeCompactHeightfield(Compact); };

		if (!rcBuildCompactHeightfield(&Ctx, WalkableHeightCells, WalkableClimbCells, *Heightfield, *Compact))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildCompactHeightfield"), Ctx.LastError);
		}

		OutReport.CompactSpanCount = Compact->spanCount;
		if (OutReport.CompactSpanCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildCompactHeightfield"), FString::Printf(
					TEXT("%d heightfield spans compacted to zero — every walkable span was filtered ")
					TEXT("out. Agent height %.1fcm (%d cells) or climb %.1fcm (%d cells) may exceed ")
					TEXT("what this geometry offers."),
					OutReport.HeightfieldSpanCount,
					InParams.Agent.HeightCm, WalkableHeightCells,
					InParams.Agent.MaxClimbCm, WalkableClimbCells));
		}

		if (WalkableRadiusCells > 0 && !rcErodeWalkableArea(&Ctx, WalkableRadiusCells, *Compact))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcErodeWalkableArea"), Ctx.LastError);
		}

		// ADR 33 A2 (C). Between erosion and regions: it smooths single-cell area speckle, and doing it
		// before region building means the regions form over the smoothed field rather than around the
		// speckle. Measured 2026-08-26: 41% of navmesh triangles had aspect > 50 (p90 480, max 7151),
		// which is where the small bumps and ridges come from.
		//
		// Honest scope: this treats a SYMPTOM. The cause is env collision proxies at 11-103m triangle
		// edges meeting prop collision at 4-9cm, and the durable fix for that is upstream in the assets.
		// Do not expect this to make a 103m terrain facet follow the terrain.
		if (InParams.bMedianFilterWalkableArea && !rcMedianFilterWalkableArea(&Ctx, *Compact))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcMedianFilterWalkableArea"), Ctx.LastError);
		}

		// MONOTONE, not watershed — and NOT a quality preference. Watershed is unreachable.
		//
		// UE's Recast DECLARES rcBuildRegions with `const int borderSize` (Recast.h:1328) but DEFINES
		// it with `const rcBorderSize borderSize` (RecastRegion.cpp:1472). Epic changed all three
		// region functions' definitions to the struct and updated only Monotone's and Chunky's
		// declarations. A call written against the header therefore compiles and then fails to link
		// against a symbol that was never emitted — and passing rcBorderSize instead does not compile,
		// because the header says int. There is no way to reach watershed through the public header.
		// Verified in this checkout; do not "fix" this back.
		//
		// The distance field is consequently NOT built: it exists to feed watershed, and monotone has
		// no use for it. Reinstate it only alongside a working watershed call.
		//
		// borderSize is {0, 0} because ADR 33 D1 makes this one self-contained tile with no neighbours
		// to border against.
		//
		// What monotone costs is region SHAPE — longer, thinner regions than watershed, which can mean
		// more polygons and worse-shaped ones. rcBuildRegionsChunky is the middle ground if that shows
		// up. It is now measurable rather than arguable: the navmesh OBJ dump shows the actual
		// polygons, so judge it there instead of guessing here.
		const rcBorderSize RegionBorderSize{ /*low=*/0, /*high=*/0 };

		if (!rcBuildRegionsMonotone(&Ctx, *Compact, RegionBorderSize,
			InParams.MinRegionAreaCells, InParams.MergeRegionAreaCells))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildRegionsMonotone"), Ctx.LastError);
		}

		OutReport.RegionCount = Compact->maxRegions;
		if (OutReport.RegionCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildRegionsMonotone"), FString::Printf(
					TEXT("%d compact spans produced zero regions; minRegionArea %d cells may be ")
					TEXT("larger than any walkable patch in the box."),
					OutReport.CompactSpanCount, InParams.MinRegionAreaCells));
		}

		const double RegionEndSeconds = FPlatformTime::Seconds();
		OutReport.RegionSeconds = RegionEndSeconds - RasterizeEndSeconds;

		// --- Contours.
		rcContourSet* Contours = rcAllocContourSet();
		if (!Contours)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocContourSet"), Ctx.LastError);
		}
		ON_SCOPE_EXIT{ rcFreeContourSet(Contours); };

		if (!rcBuildContours(&Ctx, *Compact, InParams.MaxSimplificationError,
			InParams.MaxEdgeLenCells, *Contours))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildContours"), Ctx.LastError);
		}

		OutReport.ContourCount = Contours->nconts;
		if (OutReport.ContourCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildContours"), TEXT("regions produced zero contours."));
		}

		// --- Poly mesh. Owned by OutBuild from here on, so these two are NOT scope-freed.
		rcPolyMesh* PolyMesh = rcAllocPolyMesh();
		if (!PolyMesh)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocPolyMesh"), Ctx.LastError);
		}

		// DT_VERTS_PER_POLYGON is Detour's hard ceiling on nvp. Hard-coded 6 rather than including
		// DetourNavMesh.h purely for the constant; sub-step 4 asserts the match where it does include it.
		if (!rcBuildPolyMesh(&Ctx, *Contours, /*nvp=*/6, *PolyMesh))
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), Ctx.LastError);
		}

		OutReport.PolyMeshPolyCount = PolyMesh->npolys;
		OutReport.PolyMeshVertCount = PolyMesh->nverts;

		if (OutReport.PolyMeshPolyCount == 0)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), FString::Printf(
					TEXT("%d contours produced zero polygons."), OutReport.ContourCount));
		}

		// ADR 33 D6 — the vertex budget is an assertion, not a ladder. dtCreateNavMeshData rejects a
		// tile at or above 65535 verts, and it does so by returning false with no explanation, which
		// would surface in sub-step 4 as an unattributable Detour failure. Caught here, where the
		// number and its cause are both in hand.
		constexpr int32 DetourVertexCeiling = 65535;
		if (OutReport.PolyMeshVertCount >= DetourVertexCeiling)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), FString::Printf(
					TEXT("poly mesh has %d verts, at or over Detour's %d ceiling for one tile. ")
					TEXT("Shrink the box or coarsen cs (%.1fcm); do not raise this."),
					OutReport.PolyMeshVertCount, DetourVertexCeiling, InParams.CellSizeCm));
		}

		// --- Detail mesh.
		rcPolyMeshDetail* DetailMesh = rcAllocPolyMeshDetail();
		if (!DetailMesh)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocPolyMeshDetail"), Ctx.LastError);
		}

		if (!rcBuildPolyMeshDetail(&Ctx, *PolyMesh, *Compact,
			InParams.DetailSampleDistCells * InParams.CellSizeCm,
			InParams.DetailSampleMaxErrorCells * InParams.CellHeightCm,
			*DetailMesh))
		{
			rcFreePolyMeshDetail(DetailMesh);
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMeshDetail"), Ctx.LastError);
		}

		OutReport.DetailMeshTriCount = DetailMesh->ntris;

		OutBuild.AdoptMeshes(PolyMesh, DetailMesh);

		OutReport.PolyMeshSeconds = FPlatformTime::Seconds() - RegionEndSeconds;

		// Never upgrade a status. The gather may already have set SolvedWithGaps, and a clean Recast
		// stage does not make missing geometry present (ADR 30 D4).
		if (OutReport.Status != ETheatreNavSolveStatus::SolvedWithGaps)
		{
			OutReport.Status = ETheatreNavSolveStatus::Solved;
		}

		return true;
	}


	bool ExtractDetailMeshUE(
		const FRecastBuild& InBuild,
		TArray<FVector>& OutVerts,
		TArray<int32>& OutIndices)
	{
		OutVerts.Reset();
		OutIndices.Reset();

		const rcPolyMeshDetail* Detail = InBuild.GetDetailMesh();
		if (!Detail || Detail->nverts <= 0 || Detail->ntris <= 0)
		{
			return false;
		}

		OutVerts.Reserve(Detail->nverts);
		for (int32 VertIndex = 0; VertIndex < Detail->nverts; ++VertIndex)
		{
			OutVerts.Add(TheatreNav::RecastFlatToUnreal(&Detail->verts[VertIndex * 3]));
		}

		OutIndices.Reserve(Detail->ntris * 3);

		// meshes is 4 uints per sub-mesh: [baseVert, vertCount, baseTri, triCount]. tris is 4 bytes per
		// triangle: [v0, v1, v2, edgeFlags], and those three indices are RELATIVE TO baseVert, not
		// absolute. Reading them as absolute indexes the wrong vertices while staying in bounds for
		// small meshes — a dump that looks like scrambled geometry rather than an error.
		for (int32 MeshIndex = 0; MeshIndex < Detail->nmeshes; ++MeshIndex)
		{
			const unsigned int BaseVert = Detail->meshes[MeshIndex * 4 + 0];
			const unsigned int BaseTri  = Detail->meshes[MeshIndex * 4 + 2];
			const unsigned int TriCount = Detail->meshes[MeshIndex * 4 + 3];

			for (unsigned int TriOffset = 0; TriOffset < TriCount; ++TriOffset)
			{
				const unsigned char* Tri = &Detail->tris[(BaseTri + TriOffset) * 4];

				int32 I0 = static_cast<int32>(BaseVert + Tri[0]);
				int32 I1 = static_cast<int32>(BaseVert + Tri[1]);
				int32 I2 = static_cast<int32>(BaseVert + Tri[2]);

				if (!OutVerts.IsValidIndex(I0) || !OutVerts.IsValidIndex(I1) || !OutVerts.IsValidIndex(I2))
				{
					continue;
				}

				// Recast -> UE is the same determinant -1 basis change as the inbound conversion, so
				// the winding reverses again. Flipped here so this dump and the soup dump are both in
				// UE winding and can be loaded into the same scene without one reading inside-out.
				TheatreNav::FlipTriangleWinding(I0, I1, I2);

				OutIndices.Add(I0);
				OutIndices.Add(I1);
				OutIndices.Add(I2);
			}
		}

		return OutIndices.Num() >= 3;
	}
}
