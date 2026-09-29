// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavHarness.h"

#include "Blocking/TheatreNavDetour.h"
#include "Blocking/TheatreNavDrive.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavObjDump.h"
#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"

#include "Editor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNav, Log, All);

namespace TheatreNavHarness
{
	namespace Private
	{
		// -----------------------------------------------------------------------------------------
		// Agent dimensions.
		//
		// EVERY SENTINEL BELOW IS DELIBERATELY INVALID, and this is the whole point (ADR 33 D3).
		// ADR 32 D6 caught ADR 30 D5 asserting these are "read from the rehearsal proxy's capsule"
		// when there is no capsule, and caught the shipped literals being invented — AgentHeight = 50
		// against BaseEngine.ini's 144, wrong by ~3x. Those feed Recast's walkableHeight directly, so
		// a plausible default here silently produces walkable geometry for the wrong-sized character
		// and nothing anywhere reports a problem.
		//
		// A CVar the operator sets is a CONFIGURED value, not an invented one, and bMeasured=false
		// records that honestly in the report. A CVar whose *default* is plausible would be the exact
		// literals-as-fallback D3 prohibits. Hence: unset means refuse.
		//
		// Radius/Height use 0 because 0 is meaningless for them. Climb/Slope use -1 because 0 is a
		// LEGITIMATE value for both (a character that cannot step up; flat ground only), so 0 cannot
		// double as "unset".
		// -----------------------------------------------------------------------------------------
		static TAutoConsoleVariable<float> CVarAgentRadiusCm(
			TEXT("Theatre.Nav.AgentRadiusCm"), 0.0f,
			TEXT("Nav agent radius in cm. MUST be set; 0 means unset and Theatre.NavProbe will refuse."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarAgentHeightCm(
			TEXT("Theatre.Nav.AgentHeightCm"), 0.0f,
			TEXT("Nav agent height in cm. MUST be set; 0 means unset and Theatre.NavProbe will refuse."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarAgentMaxClimbCm(
			TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0f,
			TEXT("Nav agent max step-up in cm. MUST be set; -1 means unset (0 is a legitimate value)."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarAgentMaxSlopeDeg(
			TEXT("Theatre.Nav.AgentMaxSlopeDeg"), -1.0f,
			TEXT("Nav agent max walkable slope in degrees, [0,90). MUST be set; -1 means unset."),
			ECVF_Default);

		// Two-way tunables (ADR 33 open item 5). Real defaults are fine here — these are not the
		// parameter whose wrongness is invisible.
		static TAutoConsoleVariable<float> CVarXYMarginCm(
			TEXT("Theatre.Nav.XYMarginCm"), 500.0f,
			TEXT("Horizontal margin added around the two endpoints when building the search box."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarZBelowCm(
			TEXT("Theatre.Nav.ZBelowCm"), 500.0f,
			TEXT("How far below the lower endpoint the search box extends."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarZAboveCm(
			TEXT("Theatre.Nav.ZAboveCm"), 500.0f,
			TEXT("How far above the upper endpoint the search box extends."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarObbFallbackMaxExtentCm(
			TEXT("Theatre.Nav.ObbFallbackMaxExtentCm"), 500.0f,
			TEXT("Uncollided components with max world extent at or below this get a conservative "
				 "12-triangle box obstacle. Above it they are skipped and reported (ADR 30 D4)."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarCellSizeCm(
			TEXT("Theatre.Nav.CellSizeCm"), 10.0f,
			TEXT("Recast cs. Cell count scales with 1/cs^2, so this is the dominant cost knob and the "
				 "first thing to coarsen if the poly mesh approaches Detour's 65535-vertex ceiling."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarCellHeightCm(
			TEXT("Theatre.Nav.CellHeightCm"), 5.0f,
			TEXT("Recast ch. Also the quantisation of every vertical tolerance: walkableClimb and the "
				 "surface fuse tolerance both become ceil(cm/ch), so a coarse value silently rounds "
				 "them up. Set this before tuning either."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarSurfaceFuseToleranceCm(
			TEXT("Theatre.Nav.SurfaceFuseToleranceCm"), -1.0f,
			TEXT("ADR 33 A1 D11. Vertical separation at or below which two walkable surfaces are the "
				 "SAME surface seen twice. Negative means use Theatre.Nav.AgentMaxClimbCm, which is "
				 "both the default and the principled ceiling: within one step height Recast would "
				 "have connected them anyway, so fusing removes a seam without changing reachability. "
				 "Beyond it, fusing DOES change reachability."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarCoincidentSurfaceMerge(
			TEXT("Theatre.Nav.CoincidentSurfaceMerge"), 1,
			TEXT("ADR 33 A1 D11 on/off. Exposed so its effect can be measured rather than argued "
				 "about — turn it off and compare the discarded-span count against the holes."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarMarkAnchoredPruning(
			TEXT("Theatre.Nav.MarkAnchoredPruning"), 1,
			TEXT("ADR 33 A2 (B). Discard every walkable span not reachable from a mark. Removes layers "
				 "nobody asked for — a base terrain under a hero surface, a crate top, scaffolding with "
				 "no mark on it — while their geometry keeps blocking. Turn it off to see the stacked "
				 "layers it removes."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarMedianFilter(
			TEXT("Theatre.Nav.MedianFilterWalkableArea"), 1,
			TEXT("ADR 33 A2 (C). rcMedianFilterWalkableArea, which exists in UE's Recast and was never "
				 "called. Smooths single-cell area speckle, i.e. the small bumps and ridges. Treats a "
				 "symptom: the cause is env collision at 11-103m triangle edges meeting prop collision "
				 "at 4-9cm, fixable only upstream in the assets."),
			ECVF_Default);

		// DEFAULT OFF while spike 1 is being explored, at the lead's call 2026-08-26. Marks are currently
		// pre-existing prims picked by hand across whole sets, so FR3's shot-length bound refuses probes
		// that are legitimate INVESTIGATION even though they are not legitimate SHOTS.
		//
		// It is off, not deleted, and it announces itself on every run. FR3 is a ratified forcing ruling
		// and D1's bounded-AABB scoping is what it bought — the production path must set this back to
		// 5000 (5s at ~10m/s, the same bound the worst-case box test asserts). An unbounded hop is
		// affordable for a dev probe at ~160ms; it is not a shape the design committed to.
		static TAutoConsoleVariable<float> CVarMaxHopDistanceCm(
			TEXT("Theatre.Nav.MaxHopDistanceCm"), -1.0f,
			TEXT("FR3's feasibility ceiling on mark separation, in cm. Non-positive (current default) "
				 "means NO CEILING — set while marks are hand-picked prims and probes span whole sets. "
				 "Production should set 5000: 5s at ~10m/s, the physical bound ADR 33's worst-case box "
				 "test asserts. Not a tuning knob — raising it above that reopens D1's bounded-AABB "
				 "scoping decision, which is the thing FR3 bought."),
			ECVF_Default);

		// Both DERIVED by default (negative = derive), not chosen. Horizontal is exactly
		// rcErodeWalkableArea's inset, ceil(radius/cs) cells, because that is how far the navmesh edge
		// sits inside the true walkable boundary — a mark placed against a wall is that far off BY
		// CONSTRUCTION. Vertical is one agent step: within a step of a surface is standing on it.
		//
		// The previous fixed 100/300 were invented, and the 300 let a mark 274cm above the ground latch
		// onto a scrap of cliff and report success. That is mark relocation by the back door (A6).
		static TAutoConsoleVariable<float> CVarSnapExtentXYCm(
			TEXT("Theatre.Nav.SnapExtentXYCm"), -1.0f,
			TEXT("Horizontal snap tolerance in cm. Negative (default) derives it as ceil(AgentRadiusCm / "
				 "CellSizeCm) * CellSizeCm — exactly the erosion inset, so correctly-placed marks against "
				 "a wall are accepted and nothing further is. Raising it starts pulling marks off the "
				 "surface they were authored on, which brief A6 forbids."),
			ECVF_Default);

		static TAutoConsoleVariable<float> CVarSnapExtentZCm(
			TEXT("Theatre.Nav.SnapExtentZCm"), -1.0f,
			TEXT("Vertical snap tolerance in cm. Negative (default) derives it as AgentMaxClimbCm — one "
				 "step. A mark further than a step from any surface is in mid-air, and should be reported "
				 "as such rather than snapped to whatever happens to be in range."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarIncludeCharacters(
			TEXT("Theatre.Nav.IncludeCharacters"), 0,
			TEXT("Rasterise /chr/ prims as obstacles. 0 (default) excludes them: a walker must never "
				 "be an obstacle to itself. Set to 1 only to model a STATIONARY character the group "
				 "walks around - with it on, every walker's own start mark reports infeasible."),
			ECVF_Default);

		static TAutoConsoleVariable<int32> CVarDumpObj(
			TEXT("Theatre.Nav.DumpObj"), 1,
			TEXT("Write the gathered triangle soup to OBJ. On by default: no navmesh debug-render path "
				 "is confirmed to work in Theatre.exe, so the file IS the instrument (ADR 33 D7)."),
			ECVF_Default);


		static UWorld* GetEditorWorld()
		{
			if (!GEditor)
			{
				return nullptr;
			}
			return GEditor->GetEditorWorldContext().World();
		}

		/** Builds agent params from the CVars. Returns unset on refusal, with the reason logged. */
		static TOptional<FTheatreNavAgentParams> ResolveAgentParams()
		{
			const double RadiusCm = CVarAgentRadiusCm.GetValueOnGameThread();
			const double HeightCm = CVarAgentHeightCm.GetValueOnGameThread();
			const double MaxClimbCm = CVarAgentMaxClimbCm.GetValueOnGameThread();
			const double MaxSlopeDeg = CVarAgentMaxSlopeDeg.GetValueOnGameThread();

			// bMeasured is hard-coded false, and stays false until something actually measures the
			// proxy. A CVar is a human's configured guess; calling it "measured" would launder it.
			const FTheatreNavAgentParams Params(RadiusCm, HeightCm, MaxClimbCm, MaxSlopeDeg, /*bMeasured=*/false);

			if (!Params.IsValid())
			{
				UE_LOG(LogTheatreNav, Error,
					TEXT("Theatre.NavProbe: agent dimensions are not set. %s\n")
					TEXT("  Set them first, e.g.:\n")
					TEXT("    Theatre.Nav.AgentRadiusCm 34\n")
					TEXT("    Theatre.Nav.AgentHeightCm 144\n")
					TEXT("    Theatre.Nav.AgentMaxClimbCm 35\n")
					TEXT("    Theatre.Nav.AgentMaxSlopeDeg 44\n")
					TEXT("  Those example numbers are BaseEngine.ini's biped defaults, NOT measurements of "
						 "the UEFN_Mannequin proxy. Nothing has measured it yet (ADR 33 open item 4), so "
						 "whatever you set is recorded as bMeasured=false."),
					*Params.DescribeInvalid());
				return TOptional<FTheatreNavAgentParams>();
			}

			return Params;
		}

		static bool ParseVector(const TArray<FString>& InArgs, int32 InFirstIndex, FVector& OutVector)
		{
			if (!InArgs.IsValidIndex(InFirstIndex + 2))
			{
				return false;
			}

			OutVector.X = FCString::Atod(*InArgs[InFirstIndex]);
			OutVector.Y = FCString::Atod(*InArgs[InFirstIndex + 1]);
			OutVector.Z = FCString::Atod(*InArgs[InFirstIndex + 2]);
			return true;
		}
	}


	void RunNavProbe(const TArray<FString>& Args)
	{
		using namespace Private;

		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;

		if (!ParseVector(Args, 0, Start) || !ParseVector(Args, 3, End))
		{
			UE_LOG(LogTheatreNav, Error,
				TEXT("Usage: Theatre.NavProbe <X0> <Y0> <Z0> <X1> <Y1> <Z1> [ObjPath]\n")
				TEXT("  Both points are UE world space, cm. Tip: querylib.get_bounds_centroid on two "
					 "prims gives real on-set coordinates without inventing any."));
			return;
		}

		const TOptional<FTheatreNavAgentParams> Agent = ResolveAgentParams();
		if (!Agent.IsSet())
		{
			return; // ResolveAgentParams already explained why.
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			UE_LOG(LogTheatreNav, Error, TEXT("Theatre.NavProbe: no editor world."));
			return;
		}

		const double XYMargin = CVarXYMarginCm.GetValueOnGameThread();

		// ADR 33 D1's margin floor is XY_MARGIN > agentRadius + 2*cs. cs is not chosen until the
		// Recast build stage, so only the agentRadius half is checkable here; the full assert lands
		// with the build. Named rather than silently partial: a box that erodes to nothing reports a
		// false "unreachable" instead of an error, which is the worst available outcome.
		if (XYMargin <= Agent->RadiusCm)
		{
			UE_LOG(LogTheatreNav, Error,
				TEXT("Theatre.NavProbe: Theatre.Nav.XYMarginCm (%.1f) must exceed the agent radius "
					 "(%.1f), and once cell size is chosen it must exceed radius + 2*cs. A box that "
					 "erodes to nothing reports a false 'unreachable'."),
				XYMargin, Agent->RadiusCm);
			return;
		}

		// FR3's gate, FIRST — before the box, the gather, and 160ms of Recast. An out-of-envelope hop
		// is a feasibility answer, and reaching it via a full solve is waste, not diligence.
		FTheatreBakeReport Report;
		if (!TheatreNavGeometry::CheckHopFeasible(
				Start, End, CVarMaxHopDistanceCm.GetValueOnGameThread(), Report))
		{
			UE_LOG(LogTheatreNav, Log, TEXT("%s"), *Report.ToDetailedString());
			UE_LOG(LogTheatreNav, Warning, TEXT("=== NavProbe INFEASIBLE: %s ==="), *Report.Message);
			return;
		}

		const FBox SearchBox = TheatreNavGeometry::MakeSearchBox(
			Start, End, XYMargin,
			CVarZBelowCm.GetValueOnGameThread(),
			CVarZAboveCm.GetValueOnGameThread());

		TheatreNavGeometry::FGatherParams GatherParams(SearchBox, Agent.GetValue());
		GatherParams.ObbFallbackMaxExtentCm = CVarObbFallbackMaxExtentCm.GetValueOnGameThread();

		// Wired identically in Theatre.NavGroupSolve. Two commands that bake the same scene must not
		// disagree about what is in it — a convergence result that only reproduces under one of them
		// is a debugging trap, not a finding.
		GatherParams.bIncludeCharacters = CVarIncludeCharacters.GetValueOnGameThread() != 0;

		UE_LOG(LogTheatreNav, Log,
			TEXT("=== NavProbe BEGIN start=%s end=%s dist=%.1fcm box=%s ==="),
			*Start.ToString(), *End.ToString(),
			FVector::Dist(Start, End), *SearchBox.ToString());

		FTheatreNavTriSoup Soup;

		const bool bGathered = TheatreNavGeometry::GatherNavGeometry(World, GatherParams, Soup, Report);

		// Sub-step 3. Runs before the report is logged so the Recast stage counts are IN the report
		// rather than in a second one — a split report is how "which stage produced zero" gets lost.
		TheatreNavRecast::FRecastBuild Build;
		FTheatreNavMeshHandle NavHandle;
		TheatreNavQuery::FTheatreNavPath Path;
		bool bBuilt = false;
		bool bNavMeshReady = false;
		bool bPathFound = false;

		if (bGathered)
		{
			TheatreNavRecast::FRecastBuildParams BuildParams(SearchBox, Agent.GetValue());
			BuildParams.CellSizeCm = CVarCellSizeCm.GetValueOnGameThread();
			BuildParams.CellHeightCm = CVarCellHeightCm.GetValueOnGameThread();

			// Derived HERE, above the build, because the anchor radius must be the SAME NUMBER as the
			// query's horizontal snap tolerance. When they differ the two stages disagree about which
			// surface a mark is on: the build anchors to whatever is within its radius, prunes everything
			// else, and the query then snaps onto a surface that no longer exists. Measured 2026-08-26 —
			// anchor 40cm found a sliver, the real surface was 121cm away, and pruning to the sliver
			// deleted 475,774 of 475,902 spans.
			const double CVarSnapXY = CVarSnapExtentXYCm.GetValueOnGameThread();
			const double CVarSnapZ = CVarSnapExtentZCm.GetValueOnGameThread();

			const double SnapXY = CVarSnapXY >= 0.0
				? CVarSnapXY
				: TheatreNavQuery::DeriveSnapExtentXYCm(Agent->RadiusCm, BuildParams.CellSizeCm);
			const double SnapZ = CVarSnapZ >= 0.0
				? CVarSnapZ
				: TheatreNavQuery::DeriveSnapExtentZCm(Agent->MaxClimbCm);

			UE_LOG(LogTheatreNav, Log,
				TEXT("snap tolerance: %.1fcm XY / %.1fcm Z (%s) — also the anchor radius"),
				SnapXY, SnapZ,
				(CVarSnapXY < 0.0 && CVarSnapZ < 0.0) ? TEXT("derived") : TEXT("CVar override"));

			BuildParams.AnchorSearchRadiusCm = SnapXY;
			BuildParams.SurfaceFuseToleranceCm = CVarSurfaceFuseToleranceCm.GetValueOnGameThread();
			BuildParams.bCoincidentSurfaceMerge = CVarCoincidentSurfaceMerge.GetValueOnGameThread() != 0;
			BuildParams.bMarkAnchoredPruning = CVarMarkAnchoredPruning.GetValueOnGameThread() != 0;
			BuildParams.bMedianFilterWalkableArea = CVarMedianFilter.GetValueOnGameThread() != 0;
			BuildParams.StartMarkUE = Start;
			BuildParams.GoalMarkUE = End;

			bBuilt = TheatreNavRecast::BuildRecastNavData(Soup, BuildParams, Build, Report);

			// Sub-step 4. Chained here rather than in a separate command because the Recast
			// intermediates it consumes live in `Build`, whose lifetime is this scope.
			if (bBuilt)
			{
				bNavMeshReady = TheatreNavDetour::BuildDetourNavMesh(
					Build, Agent.GetValue(),
					BuildParams.CellSizeCm, BuildParams.CellHeightCm,
					TheatreNavDetour::DefaultMaxSearchNodes,
					NavHandle, Report);
			}

			// Sub-step 5.
			if (bNavMeshReady)
			{
				bPathFound = TheatreNavQuery::FindPath(
					NavHandle, Start, End, SnapXY, SnapZ, Path, Report);
			}
		}

		// Logged unconditionally, pass or fail. The report IS the deliverable of this stage — a failure
		// with no report is the silent-failure mode the whole design forbids.
		UE_LOG(LogTheatreNav, Log, TEXT("\n%s"), *Report.ToDetailedString());

		if (!bGathered)
		{
			UE_LOG(LogTheatreNav, Error, TEXT("=== NavProbe FAILED (gather): %s ==="), *Report.Message);
			return;
		}

		// NOT an early return. A failed Recast stage still wants the soup dumped — the soup is the
		// input that failed, and inspecting it is the whole point of having the dump.
		if (!bBuilt)
		{
			UE_LOG(LogTheatreNav, Error, TEXT("=== NavProbe FAILED (recast): %s ==="), *Report.Message);
		}
		else if (!bNavMeshReady)
		{
			UE_LOG(LogTheatreNav, Error, TEXT("=== NavProbe FAILED (detour): %s ==="), *Report.Message);
		}
		else if (!bPathFound)
		{
			// NOT logged as an engine error. Under ADR 33 D9 an infeasible mark pair is a legitimate
			// two-state ANSWER — the report names which mark and why — not a malfunction. Logging it as
			// Error would train the reader to treat a correct feasibility verdict as a bug.
			UE_LOG(LogTheatreNav, Warning, TEXT("=== NavProbe INFEASIBLE: %s ==="), *Report.Message);
		}
		else
		{
			UE_LOG(LogTheatreNav, Log, TEXT("  path              : %d waypoints, %.0fcm travelled for "
				"%.0fcm of separation, snap %.1f/%.1fcm, %d polys"),
				Path.WaypointsUE.Num(), Path.GetPathLengthCm(), FVector::Dist(Start, End),
				Path.SnapDistanceCm[0], Path.SnapDistanceCm[1], Path.CorridorPolyCount);

			for (int32 WaypointIndex = 0; WaypointIndex < Path.WaypointsUE.Num(); ++WaypointIndex)
			{
				UE_LOG(LogTheatreNav, Log, TEXT("    [%d] %s"),
					WaypointIndex, *Path.WaypointsUE[WaypointIndex].ToString());
			}

			// Hand the solved path to the Part 0a drive spike (ADR 32 D4). Stashing rather than having
			// Theatre.NavDrive re-solve is deliberate: a drive that solved its own path could diverge
			// from this one on any CVar, and a movement failure would then be ambiguous between "the
			// path is different" and "the driving is broken" — which is the one thing the spike exists
			// to answer unambiguously. Costs nothing when NavDrive is never run.
			TheatreNavDrive::StashSolvedPath(Path, Start, End);
		}

		if (CVarDumpObj.GetValueOnGameThread() != 0)
		{
			FString ObjPath = Args.IsValidIndex(6) ? Args[6] : FString();
			if (ObjPath.IsEmpty())
			{
				// Timestamped, NOT a fixed gather.obj. The fixed path silently overwrote the previous
				// probe's dump, and on 2026-08-26 that invalidated two analyses in one session —
				// run-N geometry was compared against run-M's box with nothing in either file saying
				// they were different runs. Comparing consecutive probes is the ENTIRE point of the
				// dump, so the default must not destroy the thing being compared against.
				const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
				ObjPath = FPaths::ConvertRelativePathToFull(
					FPaths::ProjectSavedDir() / TEXT("TheatreNav")
						/ FString::Printf(TEXT("gather-%s.obj"), *Stamp));
			}

			TheatreNavObjDump::WriteSoup(Soup, ObjPath);

			// Second OBJ: the navmesh itself, alongside the soup that produced it. Both are in UE
			// winding and UE world space, so they load into the same scene and line up — which is the
			// only way to see WHERE the navmesh is rather than how many polygons it has. A count of 47
			// cannot tell you it landed on a boulder instead of the ground.
			const FString ObjStem = FPaths::GetBaseFilename(ObjPath, /*bRemovePath=*/false);

			if (bBuilt)
			{
				TArray<FVector> NavVerts;
				TArray<int32> NavIndices;
				if (TheatreNavRecast::ExtractDetailMeshUE(Build, NavVerts, NavIndices))
				{
					const FString NavObjPath = ObjStem + TEXT("-navmesh.obj");
					TheatreNavObjDump::WriteTriangles(NavVerts, NavIndices, NavObjPath, TEXT("navmesh"));
					UE_LOG(LogTheatreNav, Log, TEXT("Wrote navmesh OBJ: %s"), *NavObjPath);
				}
			}

			// Third artefact: the path itself. Same stem, same space, same winding as the other two, so
			// all three load into one Maya scene and line up. The question this answers and the report
			// cannot is whether the path goes AROUND anything — a two-waypoint ribbon straight across a
			// hole looks identical to a two-waypoint ribbon across open ground in every count we print.
			if (bPathFound)
			{
				const FString PathObjPath = ObjStem + TEXT("-path.obj");
				if (TheatreNavObjDump::WritePathRibbon(
						Path.WaypointsUE, /*InWidthCm=*/10.0, /*InZOffsetCm=*/5.0, PathObjPath))
				{
					UE_LOG(LogTheatreNav, Log, TEXT("Wrote path OBJ: %s"), *PathObjPath);
				}
			}
		}

		UE_LOG(LogTheatreNav, Log,
			TEXT("=== NavProbe END status=%s tris=%d gaps=%d navmesh=%s path=%s total=%.4fs ==="),
			LexToString(Report.Status), Report.TrianglesGathered, Report.Gaps.Num(),
			bNavMeshReady ? TEXT("READY") : TEXT("none"),
			bPathFound ? *FString::Printf(TEXT("%d waypoints"), Path.WaypointsUE.Num())
					   : TEXT("infeasible"),
			Report.TotalSeconds());
	}
}
