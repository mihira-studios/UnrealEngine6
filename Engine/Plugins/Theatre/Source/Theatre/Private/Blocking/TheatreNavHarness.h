// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreNavHarness — console driver for the nav-solve spike.
//
// Registered by FTheatreModule::StartupModule, following the same module-owned
// FAutoConsoleCommand pattern as Theatre.TheatreExecutePythonCmd and
// Theatre.MeasureRecompose (see TheatreRecomposeHarness.h).
//
// This is the spike's entry point, and the shape is chosen for one reason above all
// others: it fires WHEN YOU SAY SO. ADR 22 §1.1's earlier spike died because the
// USD-prim -> UE-actor spawn continuation outlives a single synchronous script call —
// 0 of 8 top-level actors had collision when queried, and a tick-callback poll saw zero
// ticks in 250s. A console command run against an already-open, already-settled stage
// has no such race. It also re-runs without a shell restart, which matters because the
// gather stage is the one expected to need many iterations against real geometry.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreNavHarness
{
	/**
	 * Theatre.NavProbe <X0> <Y0> <Z0> <X1> <Y1> <Z1> [ObjPath]
	 *
	 * Gathers collision geometry in a box spanning the two UE world-space points (plus the
	 * Theatre.Nav.*Margin* CVars), writes the bake report to the log, and dumps the gathered
	 * triangle soup to OBJ for inspection in Maya beside the exported scene.
	 *
	 * Agent dimensions come from the Theatre.Nav.Agent* CVars and are NOT defaulted to plausible
	 * numbers — see the note in the .cpp. The probe refuses to run until they are set.
	 *
	 * ObjPath defaults to <ProjectSaved>/TheatreNav/gather.obj.
	 *
	 * Sub-step 2 only: gather and dump. No Recast build, no path, no feasibility gate.
	 */
	void RunNavProbe(const TArray<FString>& Args);
}
