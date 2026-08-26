// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavHarness.h"

#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavObjDump.h"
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

		const FBox SearchBox = TheatreNavGeometry::MakeSearchBox(
			Start, End, XYMargin,
			CVarZBelowCm.GetValueOnGameThread(),
			CVarZAboveCm.GetValueOnGameThread());

		TheatreNavGeometry::FGatherParams GatherParams(SearchBox, Agent.GetValue());
		GatherParams.ObbFallbackMaxExtentCm = CVarObbFallbackMaxExtentCm.GetValueOnGameThread();

		UE_LOG(LogTheatreNav, Log,
			TEXT("=== NavProbe BEGIN start=%s end=%s dist=%.1fcm box=%s ==="),
			*Start.ToString(), *End.ToString(),
			FVector::Dist(Start, End), *SearchBox.ToString());

		FTheatreNavTriSoup Soup;
		FTheatreBakeReport Report;

		const bool bGathered = TheatreNavGeometry::GatherNavGeometry(World, GatherParams, Soup, Report);

		// Sub-step 3. Runs before the report is logged so the Recast stage counts are IN the report
		// rather than in a second one — a split report is how "which stage produced zero" gets lost.
		TheatreNavRecast::FRecastBuild Build;
		bool bBuilt = false;

		if (bGathered)
		{
			TheatreNavRecast::FRecastBuildParams BuildParams(SearchBox, Agent.GetValue());
			BuildParams.CellSizeCm = CVarCellSizeCm.GetValueOnGameThread();
			BuildParams.CellHeightCm = CVarCellHeightCm.GetValueOnGameThread();
			BuildParams.SurfaceFuseToleranceCm = CVarSurfaceFuseToleranceCm.GetValueOnGameThread();
			BuildParams.bCoincidentSurfaceMerge = CVarCoincidentSurfaceMerge.GetValueOnGameThread() != 0;

			bBuilt = TheatreNavRecast::BuildRecastNavData(Soup, BuildParams, Build, Report);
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
			if (bBuilt)
			{
				TArray<FVector> NavVerts;
				TArray<int32> NavIndices;
				if (TheatreNavRecast::ExtractDetailMeshUE(Build, NavVerts, NavIndices))
				{
					const FString NavObjPath = FPaths::GetBaseFilename(ObjPath, /*bRemovePath=*/false)
						+ TEXT("-navmesh.obj");
					TheatreNavObjDump::WriteTriangles(NavVerts, NavIndices, NavObjPath, TEXT("navmesh"));
					UE_LOG(LogTheatreNav, Log, TEXT("Wrote navmesh OBJ: %s"), *NavObjPath);
				}
			}
		}

		UE_LOG(LogTheatreNav, Log,
			TEXT("=== NavProbe END status=%s tris=%d gaps=%d gather=%.4fs ==="),
			LexToString(Report.Status), Report.TrianglesGathered, Report.Gaps.Num(),
			Report.GatherSeconds);
	}
}
