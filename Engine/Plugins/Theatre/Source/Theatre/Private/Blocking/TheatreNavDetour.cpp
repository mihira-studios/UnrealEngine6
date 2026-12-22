// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavDetour.h"

#include "Blocking/TheatreNavAreas.h"

#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshBuilder.h"
#include "Detour/DetourStatus.h"
#include "Recast/Recast.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavDetour, Log, All);

// nvp was hard-coded to 6 at the rcBuildPolyMesh call in TheatreNavRecast.cpp with a comment saying it
// matched Detour's ceiling. This is the assertion that makes that true rather than remembered.
// dtCreateNavMeshData rejects nvp > DT_VERTS_PER_POLYGON outright (DetourNavMeshBuilder.cpp:300).
static_assert(DT_VERTS_PER_POLYGON == 6,
	"rcBuildPolyMesh is called with nvp=6 to match DT_VERTS_PER_POLYGON; that constant has changed.");

namespace TheatreNavDetour
{
	namespace Private
	{
		/**
		 *  Fills rcPolyMesh::flags, which rcBuildPolyMesh leaves zeroed.
		 *
		 *  See WalkablePolyFlag in the header for why omitting this produces a navmesh that builds
		 *  cleanly and then finds no paths at all. Returns how many polygons came out traversable,
		 *  because zero is a hard failure worth naming here rather than discovering in sub-step 5 as
		 *  "findPath found nothing".
		 */
		static int32 AssignPolyFlags(rcPolyMesh& InOutMesh)
		{
			int32 WalkablePolys = 0;

			for (int32 PolyIndex = 0; PolyIndex < InOutMesh.npolys; ++PolyIndex)
			{
				// areas came through rcBuildPolyMesh from the compact heightfield, which got them from
				// D10's per-triangle assignment. So this is the nav area policy arriving at Detour,
				// two stages downstream, without any further decision.
				if (InOutMesh.areas[PolyIndex] == RC_WALKABLE_AREA)
				{
					InOutMesh.flags[PolyIndex] = WalkablePolyFlag;
					++WalkablePolys;
				}
				else
				{
					InOutMesh.flags[PolyIndex] = 0;
				}
			}

			return WalkablePolys;
		}

		static bool Fail(
			FTheatreBakeReport& OutReport,
			ETheatreNavFailureReason InReason,
			const FString& InMessage)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = InReason;
			OutReport.Message = InMessage;
			return false;
		}
	}


	bool BuildDetourNavMesh(
		const TheatreNavRecast::FRecastBuild& InBuild,
		const FTheatreNavAgentParams& InAgent,
		double InCellSizeCm,
		double InCellHeightCm,
		int32 InMaxSearchNodes,
		FTheatreNavMeshHandle& OutHandle,
		FTheatreBakeReport& OutReport)
	{
		using namespace Private;

		const double StartSeconds = FPlatformTime::Seconds();
		OutHandle.Reset();

		rcPolyMesh* PolyMesh = InBuild.GetPolyMesh();
		rcPolyMeshDetail* DetailMesh = InBuild.GetDetailMesh();

		if (!PolyMesh || PolyMesh->npolys <= 0 || PolyMesh->nverts <= 0)
		{
			return Fail(OutReport, ETheatreNavFailureReason::DetourCreateFailed,
				TEXT("Detour: the Recast build produced no poly mesh."));
		}

		const int32 WalkablePolys = AssignPolyFlags(*PolyMesh);
		if (WalkablePolys == 0)
		{
			// Caught HERE rather than in sub-step 5. A navmesh of entirely unflagged polygons builds
			// and loads without complaint; the only symptom is findPath silently finding nothing, at
			// which point the cause is four stages upstream.
			return Fail(OutReport, ETheatreNavFailureReason::DetourCreateFailed, FString::Printf(
				TEXT("Detour: none of the %d polygons carry RC_WALKABLE_AREA, so every one would fail ")
				TEXT("dtQueryFilter and no path could ever be found. The nav area policy (D10) rejected ")
				TEXT("everything in this box."),
				PolyMesh->npolys));
		}

		// Zero-initialised, and that matters: dtNavMeshCreateParams is a bare POD with no constructor,
		// so the pointer fields this build does not use (offMeshCons, dynamicAreas, and the
		// cluster-link pair when WITH_NAVMESH_CLUSTER_LINKS is on) would otherwise be garbage that
		// dtCreateNavMeshData dereferences. Detour null-checks them (DetourNavMeshBuilder.cpp:853), so
		// zero is the correct "not supplied" value — but only if it is actually zero.
		dtNavMeshCreateParams Params{};

		Params.verts = PolyMesh->verts;
		Params.vertCount = PolyMesh->nverts;
		Params.polys = PolyMesh->polys;
		Params.polyAreas = PolyMesh->areas;
		Params.polyFlags = PolyMesh->flags;
		Params.polyCount = PolyMesh->npolys;
		Params.nvp = PolyMesh->nvp;

		// Optional. A navmesh without it is planar-per-polygon: paths still solve, but height queries
		// snap to the polygon plane instead of the terrain, which for a character standing on a slope
		// is a visible foot-height error.
		if (DetailMesh && DetailMesh->ntris > 0)
		{
			Params.detailMeshes = DetailMesh->meshes;
			Params.detailVerts = DetailMesh->verts;
			Params.detailVertsCount = DetailMesh->nverts;
			Params.detailTris = DetailMesh->tris;
			Params.detailTriCount = DetailMesh->ntris;
		}

		// WORLD UNITS (cm), not cells. rcConfig wants walkableHeight/Climb/Radius in CELLS for the same
		// three quantities, so this is a genuine trap: passing cells here compiles, builds, and yields
		// a navmesh whose agent is a fifth of its real size. Epic does the same thing with raw agent
		// values at RecastNavMeshGenerator.cpp:4422-4424.
		Params.walkableHeight = InAgent.HeightCm;
		Params.walkableRadius = InAgent.RadiusCm;
		Params.walkableClimb = InAgent.MaxClimbCm;

		Params.cs = InCellSizeCm;
		Params.ch = InCellHeightCm;

		// One self-contained tile at the origin of a single-tile mesh (ADR 33 D1). No neighbours, so no
		// tile coordinates to coordinate with.
		Params.tileX = 0;
		Params.tileY = 0;
		Params.tileLayer = 0;
		Params.userId = 0;
		Params.tileResolutionLevel = 0;

		rcVcopy(Params.bmin, PolyMesh->bmin);
		rcVcopy(Params.bmax, PolyMesh->bmax);

		// Wanted, not optional: findNearestPoly walks the BV tree, and without one it degrades to a
		// linear scan over every polygon. Sub-step 5 calls it twice per solve to snap the marks.
		Params.buildBvTree = true;

		unsigned char* NavData = nullptr;
		int NavDataBytes = 0;

		if (!dtCreateNavMeshData(&Params, &NavData, &NavDataBytes) || !NavData || NavDataBytes <= 0)
		{
			// dtCreateNavMeshData returns a bare bool with no status and no message. The vertex ceiling
			// is the overwhelmingly likely cause and it is already asserted upstream in the Recast
			// stage, so say what is actually known instead of inventing a reason.
			return Fail(OutReport, ETheatreNavFailureReason::DetourCreateFailed, FString::Printf(
				TEXT("dtCreateNavMeshData failed for %d polys / %d verts / %d detail tris (nvp %d). ")
				TEXT("It reports no reason of its own. Poly-mesh vertex count is the usual cause and is ")
				TEXT("checked upstream, so suspect the params next: bounds, cs/ch, or detail-mesh sizes."),
				PolyMesh->npolys, PolyMesh->nverts,
				DetailMesh ? DetailMesh->ntris : 0, PolyMesh->nvp));
		}

		OutReport.NavMeshDataBytes = NavDataBytes;
		OutReport.WalkablePolyCount = WalkablePolys;

		// HANDS OWNERSHIP OVER, UNCONDITIONALLY. CreateSingleTile frees NavData itself on every failure
		// path and gives it to DT_TILE_FREE_DATA on success. There must be no free of NavData below this
		// line and no second call with the same pointer — that split is the classic Detour
		// leak/double-free site the handle's contract exists to close.
		uint32 DetourStatus = 0;
		OutHandle = FTheatreNavMeshHandle::CreateSingleTile(
			NavData, NavDataBytes, InAgent, InCellSizeCm, InMaxSearchNodes, DetourStatus);

		OutReport.DetourStatus = DetourStatus;
		OutReport.DetourSeconds = FPlatformTime::Seconds() - StartSeconds;

		if (!OutHandle.IsValid())
		{
			return Fail(OutReport, ETheatreNavFailureReason::DetourCreateFailed, FString::Printf(
				TEXT("dtNavMesh/dtNavMeshQuery init failed, status 0x%08x, %d bytes, %d search nodes."),
				DetourStatus, NavDataBytes, InMaxSearchNodes));
		}

		UE_LOG(LogTheatreNavDetour, Log,
			TEXT("detour: %d bytes, %d/%d polys walkable, bvtree on, %d search nodes"),
			NavDataBytes, WalkablePolys, PolyMesh->npolys, InMaxSearchNodes);

		// Never upgrade a status — the gather may already have recorded gaps, and a clean Detour stage
		// does not make missing geometry present (ADR 30 D4).
		if (OutReport.Status != ETheatreNavSolveStatus::SolvedWithGaps)
		{
			OutReport.Status = ETheatreNavSolveStatus::Solved;
		}

		return true;
	}
}
