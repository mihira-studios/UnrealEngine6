// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// Single definitions for TheatreShotSimCommon.h (doc 76 section 7, B2 slice S1): the LogTheatreGenAnimBake
// category, Say, and TheatreGenAnim::ComputeSolverFingerprint (declared, unchanged, in the public
// TheatreGenAnimBaker.h). The fingerprint body is moved from TheatreGenAnimBaker.cpp BYTE FOR BYTE - same
// Parts.Add order, same format strings, same inert-CVar rule - plus one block-scope using-directive so its
// unqualified constant names resolve to the same constants as before. Its output must stay byte-identical:
// TheatreGenAnimTake.cpp compares it as a plain string against every take's bake:solverFingerprint.
// =====================================================================================

#include "Blocking/TheatreShotSimCommon.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EngineVersion.h"
#include "TheatreStageSettings.h"

DEFINE_LOG_CATEGORY(LogTheatreGenAnimBake);

// B3. Excluded BY NAME from ComputeSolverFingerprint's CVar enumeration below: with it in, the new CVar's mere existence
// would add a line to every take's fingerprint and flip every pre-B3 take to SOLVER_DRIFT. The extended range is
// fingerprinted instead by an appended "range=" part that exists ONLY when the CVar is 0.
static TAutoConsoleVariable<int32> CVarGenAnimBakeLegacyRange(
	TEXT("Theatre.GenAnim.Bake.LegacyRange"), 1,
	TEXT("1 (default) = the pre-B3 sim range: 0.5 s pre-roll, end on the GOAL settle, ABORT at 2 x predicted + 10 s. ")
	TEXT("0 = the extended range (doc 75 B3 / doc 76b): 5 s unrecorded pre-roll, end at max(shot last frame + 5 s, settle), ")
	TEXT("hard cap at last + 15 s (the sim ends and the take gets a warning - but a character that has not reached its GOAL by then ABORTS the bake, until slice B3b). ")
	TEXT("Extended needs a 24 fps stage (UTheatreShots::EndFrame is computed at 24 fps). The take's fingerprint differs under 0, so flipping the default ")
	TEXT("shows every take baked under the other value as SOLVER_DRIFT."),
	ECVF_Default);

namespace TheatreShotSim
{
	bool UseLegacyRange()
	{
		return CVarGenAnimBakeLegacyRange->GetInt() != 0; // any thread, like the fingerprint's other CVar reads (CR2 top-up #6)
	}

	void Say(ELogVerbosity::Type Verbosity, const FString& Line)
	{
		switch (Verbosity)
		{
		case ELogVerbosity::Error:   UE_LOG(LogTheatreGenAnimBake, Error, TEXT("%s"), *Line); break;
		case ELogVerbosity::Warning: UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("%s"), *Line); break;
		default:                     UE_LOG(LogTheatreGenAnimBake, Log, TEXT("%s"), *Line); break;
		}
	}
}

// =====================================================================================================================
// Solver fingerprint (doc 53 section 8.1 / 8.3)
// =====================================================================================================================

namespace TheatreGenAnim
{
	FString ComputeSolverFingerprint()
	{
		using namespace TheatreShotSim; // GCodeVersion, GSubsteps, GPreRollSeconds, GSettle*, GVia*, GGoalCrawlCmS
		TArray<FString> Parts;
		Parts.Add(TEXT("genanim-fp/1"));
		Parts.Add(FString::Printf(TEXT("code=%s"), GCodeVersion));
		Parts.Add(FString::Printf(TEXT("engine=%s"), *FEngineVersion::Current().ToString()));

		// THE GAIT PROFILE THE DRIVER ACTUALLY USES (unreal-engineer decision). The brief names "SHA-256 of
		// Saved/TheatreGaitProfile.json", but no loader reads that file: the driver compiles the measured table in
		// (TheatreGaitProfile::GRows, TheatreNavDriverComponent.cpp:39-48) and the JSON is only where the numbers
		// were measured. Hashing the JSON would flag drift when nothing the bake reads changed, and miss a re-cut
		// table that was compiled in. So the fingerprint carries the table values themselves, through the same
		// statics the solver reads. (Also: FPlatformMisc::GetSHA256Signature is unimplemented on Windows - it
		// checkf()s - so there is no engine SHA-256 to reach for without a new module dependency.)
		for (int32 Style = 0; Style < 2; ++Style)
		{
			for (int32 Gait = 0; Gait < 3; ++Gait)
			{
				const UTheatreNavDriverComponent::FGaitProfileRow Row = UTheatreNavDriverComponent::GetMeasuredGaitRow(Gait, Style);
				Parts.Add(FString::Printf(TEXT("gait.%d.%d=%.9g/%.9g/%.9g"), Style, Gait, Row.NominalCruiseCmS, Row.StartAccelCmS2, Row.StopDecelCmS2));
			}
			double RunFrom = 0.0, SprintFrom = 0.0;
			UTheatreNavDriverComponent::GetGaitBandEdgesCmS(Style, RunFrom, SprintFrom);
			Parts.Add(FString::Printf(TEXT("bands.%d=%.9g/%.9g"), Style, RunFrom, SprintFrom));
		}

		// Every Theatre.Nav.* / Theatre.GenAnim.* VARIABLE, sorted by name. Enumerated rather than hand-listed so a CVar
		// added later cannot silently leave old bakes looking fresh; the cost is a spurious soft badge if someone
		// changes one the bake does not read. Excluded: trace/draw/debug/dump/log switches, the group drive's own
		// formation settings (the baker never runs arrive-together pacing, D11(b)) - except the approach decel it
		// does read - and this file's own diagnostic switch.
		TArray<FString> CVarLines;
		auto Visit = [&CVarLines](const TCHAR* Name, IConsoleObject* Object)
		{
			IConsoleVariable* Var = Object ? Object->AsVariable() : nullptr;
			if (!Var)
			{
				return;
			}
			const FString N(Name);
			FString Leaf = N;
			int32 Dot;
			if (N.FindLastChar(TEXT('.'), Dot))
			{
				Leaf = N.Mid(Dot + 1);
			}
			// "Diag": read-only diagnostics such as Theatre.Nav.GroundProbeDiag (spike S0-D) must not stale every bake.
			for (const TCHAR* Inert : { TEXT("Trace"), TEXT("Draw"), TEXT("Debug"), TEXT("Dump"), TEXT("Log"), TEXT("Diag") })
			{
				if (Leaf.Contains(Inert))
				{
					return;
				}
			}
			if (N.StartsWith(TEXT("Theatre.Nav.Group."), ESearchCase::IgnoreCase)
				&& !N.Equals(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), ESearchCase::IgnoreCase))
			{
				return;
			}
			if (N.Equals(TEXT("Theatre.GenAnim.Bake.VerifyRootDeterminism"), ESearchCase::IgnoreCase)
				|| N.Equals(TEXT("Theatre.GenAnim.Bake.LegacyRange"), ESearchCase::IgnoreCase)) // B3: see CVarGenAnimBakeLegacyRange
			{
				return;
			}
			CVarLines.Add(FString::Printf(TEXT("%s=%s"), *N, *Var->GetString()));
		};
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(Visit), TEXT("Theatre.Nav."));
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(Visit), TEXT("Theatre.GenAnim."));
		CVarLines.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		Parts.Append(CVarLines);

		Parts.Add(FString::Printf(TEXT("substeps=%d"), GSubsteps));
		Parts.Add(FString::Printf(TEXT("preroll=%.9g"), GPreRollSeconds));
		Parts.Add(FString::Printf(TEXT("settle=%.9g/%.9g"), GSettleSpeedCmS, GSettleSeconds));
		Parts.Add(FString::Printf(TEXT("approach=%.9g/%.9g/%.9g/%.9g"), GViaArrivalCm, GViaStallSpeedCmS, GViaStallDistCm, GGoalCrawlCmS));
		Parts.Add(TEXT("turn=inside-hold")); // D16(5) hold mapping

		// The proxy that performs the take: class, mesh, ABP, and the driver tunables that shape its motion.
		const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
		UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSkeletalMesh() : nullptr;
		const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
		Parts.Add(FString::Printf(TEXT("proxy=%s"), *ProxyClass->GetPathName()));
		const FString MeshPath = !Settings.SimulationSkeletalMesh.IsNull() ? Settings.SimulationSkeletalMesh.ToSoftObjectPath().ToString()
			: (CdoMesh ? GetPathNameSafe(CdoMesh->GetSkeletalMeshAsset()) : FString(TEXT("None")));
		Parts.Add(FString::Printf(TEXT("mesh=%s"), *MeshPath));
		const UClass* Abp = Settings.SimulationAnimBlueprintClass.Get() ? Settings.SimulationAnimBlueprintClass.Get()
			: (CdoMesh ? CdoMesh->AnimClass.Get() : nullptr);
		Parts.Add(FString::Printf(TEXT("abp=%s"), *GetPathNameSafe(Abp)));

		// P3 (doc 77) RIG IDENTITY. `mesh=` / `abp=` above stay exactly what they always were: the SIM mesh (CDO SkelComp
		// or the settings override) and its locomotion ABP. A DUAL class (a 'VisibleManny' SCS template, resolved from the
		// class - a Blueprint CDO does not own SCS components) appends four parts here, in this fixed order:
		//     rig=dual
		//     vis.mesh=<visible mesh asset path>            the captured mesh; the calibration source
		//     vis.abp=<visible anim class path>             ABP_GenericRetarget_C
		//     vis.rtg=<the template's FIRST component tag>  the retargeter asset NAME the ABP resolves (None if untagged)
		// A SINGLE-mesh class appends NOTHING: absence == single. Deliberate, so the pre-P3 single-mesh Blueprint keeps a
		// byte-identical fingerprint and every take drifts exactly once, when the dual-mesh Blueprint lands (that edit also
		// changes mesh= to the UEFN sim mesh). Deterministic: asset paths and a name from class defaults only.
		// Limit: vis.rtg is the retargeter's NAME, not its content - editing the IK Retargeter asset in place does not drift.
		if (const USkeletalMeshComponent* VisTemplate = ATheatreCharacterProxy::FindVisibleMeshTemplate(ProxyClass))
		{
			Parts.Add(TEXT("rig=dual"));
			Parts.Add(FString::Printf(TEXT("vis.mesh=%s"), *GetPathNameSafe(VisTemplate->GetSkeletalMeshAsset())));
			Parts.Add(FString::Printf(TEXT("vis.abp=%s"), *GetPathNameSafe(VisTemplate->AnimClass.Get())));
			Parts.Add(FString::Printf(TEXT("vis.rtg=%s"), VisTemplate->ComponentTags.Num() > 0 ? *VisTemplate->ComponentTags[0].ToString() : TEXT("None")));
		}

		if (CdoDriver)
		{
			Parts.Add(FString::Printf(TEXT("driver=%.9g/%.9g/%.9g/%.9g/%d/%d/%.9g/%.9g/%d"),
				CdoDriver->AccelerationCmS2, CdoDriver->DecelerationCmS2, CdoDriver->GroundFriction, CdoDriver->TurningBoost,
				CdoDriver->bUseMeasuredGaitProfile ? 1 : 0, CdoDriver->bOrientRotationToMovement ? 1 : 0,
				CdoDriver->TurningRateDegS, CdoDriver->StandingTurnRateDegS, CdoDriver->bResolveGround ? 1 : 0));
		}
		else
		{
			Parts.Add(TEXT("driver=None"));
		}
		// B3: LAST, and only under the extended range, so the legacy string stays byte-identical to every pre-B3 take's.
		if (!UseLegacyRange())
		{
			Parts.Add(FString::Printf(TEXT("range=ext/%.9g/%.9g/%.9g"), GRangePreRollSeconds, GRangePostRollSeconds, GRangeHardCapAfterLastSeconds));
		}
		return FString::Join(Parts, TEXT(";"));
	}
}
