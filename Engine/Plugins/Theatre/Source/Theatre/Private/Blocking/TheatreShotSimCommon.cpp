// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// Single definitions for TheatreShotSimCommon.h (doc 76 section 7, B2 slice S1): the LogTheatreGenAnimBake
// category, Say, and TheatreGenAnim::ComputeSolverFingerprint (declared, unchanged, in the public
// TheatreGenAnimBaker.h). The fingerprint body is moved from TheatreGenAnimBaker.cpp BYTE FOR BYTE - same
// Parts.Add order, same format strings, same inert-CVar rule - plus one block-scope using-directive so its
// unqualified constant names resolve to the same constants as before. Its output must stay byte-identical:
// TheatreGenAnimTake.cpp compares it as a plain string against every take's bake:solverFingerprint.
// 2026-10-13: also the Route fingerprint (moved verbatim from the baker) and CompareSolverFingerprints, the one out-of-date rule
// both take projections and both BEGIN lines apply.
// =====================================================================================

#include "Blocking/TheatreShotSimCommon.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/SecureHash.h"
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

	namespace
	{
		/** The Route fingerprint key of the beat clip list (the file's name, so the drift reason names it). */
		const TCHAR* const BeatClipListFingerprintKey = TEXT("beat_clips.json");

		/** md5 of the parsed beat clip list (Content/Direction/beat_clips.json), or "unreadable". */
		FString BeatClipListHash()
		{
			// The PARSED list (kinds sorted; each kind's clips in file order - the first is the default), not the file's bytes: a "notes"
			// or whitespace edit changes nothing a bake reads, so it must not flip takes. Read from disk on every call, exactly as the
			// bake's own resolver reads it (TheatreBeatClips::LoadClipList), so the two cannot disagree about which list is current.
			TheatreBeatClips::FClipList List;
			FString Error;
			if (!TheatreBeatClips::LoadClipList(List, Error))
			{
				return TEXT("unreadable"); // the bake refuses a clip beat then; a record made under a readable list reads changed
			}
			// Doc 108 (2026-11-06): the same text as always, minus `perform` (TheatreBeatClips::CanonicalBeatClipListText) - so adding
			// beats.perform / upper to the file flips no look-around take; the takes that use them carry ";upperclips=" instead.
			return FMD5::HashAnsiString(*TheatreBeatClips::CanonicalBeatClipListText(List));
		}
	}

	FString ComputeRouteSolverFingerprint(bool bWithBeatClipList)
	{
		// Moved verbatim from TheatreGenAnimBaker.cpp's ComputeRouteFingerprint (2026-10-13): same Parts, same format string, so a
		// Route record and this projection-side recomputation are the same string under the same build.
		using namespace TheatreShotSim;
		FString Base = ComputeSolverFingerprint();
		Base.RemoveFromEnd(FString::Printf(TEXT(";range=ext/%.9g/%.9g/%.9g"), GRangePreRollSeconds, GRangePostRollSeconds, GRangeHardCapAfterLastSeconds));
		Base += FString::Printf(TEXT(";route=%s;rrange=stored%.9g/warmup%.9g/post%.9g/cap%.9g/cutoff;beats=playback/1/split%.9g"),
			GRouteCodeVersion, GRangePreRollSeconds, GRouteAbpSettleSeconds, GRangePostRollSeconds, GRangeHardCapAfterLastSeconds, TheatreRouteTiming::GMaxTurnStepDeg);
		// 2026-10-13 (lead: "yes" - editing the clip list makes Route takes that baked a clip out of date): LAST, and only when asked,
		// so a take that played no clip keeps its exact pre-change string and never flips. Not "route=" / "code=" / "engine=", so
		// CompareSolverFingerprints reads a list edit as a SETTINGS change naming this key ("solver settings changed ... (beat_clips.json)").
		if (bWithBeatClipList)
		{
			Base += FString::Printf(TEXT(";%s=%s"), BeatClipListFingerprintKey, *BeatClipListHash());
		}
		return Base;
	}

	bool RouteFingerprintHasBeatClipList(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), BeatClipListFingerprintKey));
	}

	namespace
	{
		/** Slice X5: the Route fingerprint key of the traversal clip list (the "events" section of the same file). */
		const TCHAR* const TraversalClipListFingerprintKey = TEXT("beat_clips.json/events");
		/** Slice X5: the prefix of one mark's traversal decision key ("traversal@m003"). */
		const TCHAR* const TraversalDecisionKeyPrefix = TEXT("traversal@");

		/** md5 of the PARSED "events" section (classes sorted; each class's clips in file order with every field the selection and the
		 *  crossing read), or "unreadable". Same reasoning as BeatClipListHash: notes / whitespace never flip a take. */
		FString TraversalClipListHash()
		{
			TheatreBeatClips::FTraversalClipList List;
			FString Error;
			if (!TheatreBeatClips::LoadTraversalClips(List, Error))
			{
				return TEXT("unreadable");
			}
			TArray<FString> Classes;
			List.ClipsByClass.GetKeys(Classes);
			Classes.Sort();
			FString Canonical;
			for (const FString& Class : Classes)
			{
				Canonical += Class + TEXT(":");
				for (const TheatreBeatClips::FTraversalClipEntry& E : List.ClipsByClass.FindChecked(Class))
				{
					Canonical += FString::Printf(TEXT("%s/%s/%.9g/%.9g/%.9g|"), *E.ObjectPath, *E.Gait, E.MinHeightCm, E.MaxHeightCm, E.MaxClearDepthCm);
				}
				Canonical += TEXT("\n");
			}
			return FMD5::HashAnsiString(*Canonical);
		}
	}

	FString ComputeRouteSolverFingerprintWithTraversals(bool bWithBeatClipList, bool bWithTraversalClips, const TArray<FString>& TraversalDecisions)
	{
		FString Fingerprint = ComputeRouteSolverFingerprint(bWithBeatClipList);
		// Both parts LAST and only when there is something to say, so a take with no traversal keeps its exact string (no flip).
		if (bWithTraversalClips)
		{
			Fingerprint += FString::Printf(TEXT(";%s=%s"), TraversalClipListFingerprintKey, *TraversalClipListHash());
		}
		for (const FString& Decision : TraversalDecisions)
		{
			Fingerprint += FString::Printf(TEXT(";%s%s"), TraversalDecisionKeyPrefix, *Decision);
		}
		return Fingerprint;
	}

	bool RouteFingerprintHasTraversalClips(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), TraversalClipListFingerprintKey));
	}

	TArray<FString> RouteFingerprintTraversalDecisions(const FString& Fingerprint)
	{
		TArray<FString> Parts;
		Fingerprint.ParseIntoArray(Parts, TEXT(";"), /*InCullEmpty=*/true);
		TArray<FString> Out;
		for (const FString& Part : Parts)
		{
			if (Part.StartsWith(TraversalDecisionKeyPrefix, ESearchCase::CaseSensitive))
			{
				Out.Add(Part.RightChop(FCString::Strlen(TraversalDecisionKeyPrefix)));
			}
		}
		return Out;
	}

	namespace
	{
		/** Doc 94 6.2: the Route fingerprint key of the arrive-with re-time - a CODE key (CompareSolverFingerprints). */
		const TCHAR* const RouteSyncFingerprintKey = TEXT("sync");
	}

	FString WithRouteSyncPart(const FString& Fingerprint, bool bSynced)
	{
		return bSynced ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteSyncFingerprintKey, TheatreShotSim::GRouteSyncCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasSync(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteSyncFingerprintKey));
	}

	namespace
	{
		/** Doc 95: the paired-bake code key (CODE, CompareSolverFingerprints) and the pairs-catalogue key (settings). */
		const TCHAR* const RoutePairFingerprintKey = TEXT("pair");
		const TCHAR* const RoutePairsCatalogueFingerprintKey = TEXT("pairs");
	}

	FString WithRoutePairsPart(const FString& Fingerprint, bool bPaired)
	{
		return bPaired ? FString::Printf(TEXT("%s;%s=%s;%s=%s"), *Fingerprint, RoutePairFingerprintKey, TheatreShotSim::GRoutePairCodeVersion,
			RoutePairsCatalogueFingerprintKey, *TheatreFightPairs::PairCatalogueHash()) : Fingerprint;
	}

	bool RouteFingerprintHasPairs(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RoutePairFingerprintKey));
	}

	namespace
	{
		/** Doc 95 "As built (get-up)": the get-up's code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteGetUpFingerprintKey = TEXT("getup");
	}

	FString WithRouteGetUpPart(const FString& Fingerprint, bool bGetsUp)
	{
		return bGetsUp ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteGetUpFingerprintKey, TheatreShotSim::GRouteGetUpCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasGetUp(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteGetUpFingerprintKey));
	}

	namespace
	{
		/** Doc 103: the pre-shot start / turn on arrival code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteStrideFingerprintKey = TEXT("stride");
	}

	FString WithRouteStridePart(const FString& Fingerprint, bool bStride)
	{
		return bStride ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteStrideFingerprintKey, TheatreShotSim::GRouteStrideCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasStride(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteStrideFingerprintKey));
	}

	namespace
	{
		/** Doc 108 (stream C): the upper-body driver's code key (CODE, CompareSolverFingerprints) and its resolved clip list (settings). */
		const TCHAR* const RouteUpperFingerprintKey = TEXT("upper");
		const TCHAR* const RouteUpperClipsFingerprintKey = TEXT("upperclips");
	}

	FString WithRouteUpperPart(const FString& Fingerprint, bool bUpper, const FString& UpperClipsMd5)
	{
		return bUpper ? FString::Printf(TEXT("%s;%s=%s;%s=%s"), *Fingerprint, RouteUpperFingerprintKey, TheatreShotSim::GRouteUpperCodeVersion,
			RouteUpperClipsFingerprintKey, UpperClipsMd5.IsEmpty() ? TEXT("none") : *UpperClipsMd5) : Fingerprint;
	}

	bool RouteFingerprintHasUpper(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteUpperFingerprintKey));
	}

	namespace
	{
		/** Fall v1 (2026-11-11): the Route fall's code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteFallFingerprintKey = TEXT("fall");
	}

	FString WithRouteFallPart(const FString& Fingerprint, bool bFall)
	{
		return bFall ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteFallFingerprintKey, TheatreShotSim::GRouteFallCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasFall(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteFallFingerprintKey));
	}

	namespace
	{
		/** 2026-11-11: the vault-then-drop's code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteVaultDropFingerprintKey = TEXT("vaultdrop");
	}

	FString WithRouteVaultDropPart(const FString& Fingerprint, bool bVaultDrop)
	{
		return bVaultDrop ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteVaultDropFingerprintKey, TheatreShotSim::GRouteVaultDropCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasVaultDrop(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteVaultDropFingerprintKey));
	}

	namespace
	{
		/** 2026-11-11 (choreoGRAPH sitOn, S3): the Route sit's code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteSitFingerprintKey = TEXT("sit");
	}

	FString WithRouteSitPart(const FString& Fingerprint, bool bSit, const FString& SitValue)
	{
		return bSit ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteSitFingerprintKey, *SitValue) : Fingerprint;
	}

	bool RouteFingerprintHasSit(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteSitFingerprintKey));
	}

	namespace
	{
		/** Doc 129 ("Loosen a group"): the Loose code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteLooseFingerprintKey = TEXT("loose");
	}

	FString WithRouteLoosePart(const FString& Fingerprint, bool bLoose)
	{
		return bLoose ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteLooseFingerprintKey, TheatreShotSim::GRouteLooseCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasLoose(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteLooseFingerprintKey));
	}

	namespace
	{
		/** B5: the converted-character retarget's code key (CODE, CompareSolverFingerprints). */
		const TCHAR* const RouteRigFingerprintKey = TEXT("rig");
	}

	FString WithRouteRigPart(const FString& Fingerprint, bool bConverted)
	{
		return bConverted ? FString::Printf(TEXT("%s;%s=%s"), *Fingerprint, RouteRigFingerprintKey, TheatreShotSim::GRouteRigCodeVersion) : Fingerprint;
	}

	bool RouteFingerprintHasRig(const FString& Fingerprint)
	{
		return Fingerprint.Contains(FString::Printf(TEXT(";%s="), RouteRigFingerprintKey));
	}

	namespace
	{
		/** "key=value;key=value;..." -> ordered keys + map. A part with no '=' is its own key with an empty value (e.g. "genanim-fp/1"). */
		void SplitFingerprint(const FString& Fingerprint, TArray<FString>& OutKeys, TMap<FString, FString>& OutValues)
		{
			TArray<FString> Parts;
			Fingerprint.ParseIntoArray(Parts, TEXT(";"), /*InCullEmpty=*/true);
			for (const FString& Part : Parts)
			{
				FString Key = Part, Value;
				Part.Split(TEXT("="), &Key, &Value, ESearchCase::CaseSensitive, ESearchDir::FromStart);
				if (!OutValues.Contains(Key))
				{
					OutKeys.Add(Key);
				}
				OutValues.Add(Key, Value);
			}
		}
	}

	FSolverDrift CompareSolverFingerprints(const FString& Recorded, const FString& Current)
	{
		FSolverDrift Drift;
		// Case-INSENSITIVE, exactly the verdict of the FString != the GenAnim projection used before this rule existed.
		if (Recorded.IsEmpty() || Recorded.Equals(Current, ESearchCase::IgnoreCase))
		{
			return Drift;
		}
		Drift.bDrift = true;

		TArray<FString> RecordedKeys, CurrentKeys;
		TMap<FString, FString> RecordedValues, CurrentValues;
		SplitFingerprint(Recorded, RecordedKeys, RecordedValues);
		SplitFingerprint(Current, CurrentKeys, CurrentValues);

		// The bake code: the shared character-bake code version, the Route adapter's own version, the engine build, and (doc 94 6.2) the
		// arrive-with re-time's version - present only on synced Route takes, so a key absent on both sides changes nothing.
		// Doc 95: "pair" likewise, present only on paired Route takes; "getup" (doc 95 "As built (get-up)") only on a victim that gets up.
		// Kinematic prop takes (theatre_py _route_kinematic.fingerprint): "ground" (doc 100 G4) only on a Follow Ground take, "hold"
		// (doc 99 H3) only on a held take, "face" (faceTravel heading, route-face) only on a prop take that faces its travel - so
		// bumping any of them reads only those takes BAKE CODE CHANGED. "camfollow" (doc 102 P4) only on a follow camera.
		// 2026-11-04: "clear" (ground clearance) on every camera take with clearance on - the default, so every camera take that
		// predates it reads BAKE CODE CHANGED once; "bank" (bank into turns) only on a prop take with bank on.
		static const TCHAR* const CodeKeys[] = { TEXT("code"), TEXT("route"), TEXT("engine"), TEXT("sync"), TEXT("pair"), TEXT("getup"),
			TEXT("ground"), TEXT("hold"), TEXT("face"), TEXT("camfollow"), TEXT("convoy"), // convoy: doc 101 follower props only
			TEXT("stride"), // stride: doc 103 pre-shot start / turn on arrival takes only
			TEXT("clear"), TEXT("bank"), TEXT("tuck"), // tuck: doc 101 hairpin tuck, every follower with a lateral offset (2026-11-05)
			TEXT("upper"), // upper: doc 108 the upper-body driver, every take with upper-body items or a perform beat (2026-11-06)
			TEXT("fall"), // fall: fall v1 (stays down), every take that baked a fall beat (2026-11-11)
			TEXT("vaultdrop"), // vaultdrop: every take that baked a vault / hurdle over a lower far side (2026-11-11)
			TEXT("sit"), // sit: every take that baked a sit (the seat montage, seated to the end; 2026-11-11)
			TEXT("loose"), // loose: doc 129, every character take carrying a Loose value (departure delay / pace; 2026-11-23)
			TEXT("rig"), // rig: B5, every take of a converted DCC character (its own retarget; 2026-12-14)
			TEXT("faceoff") }; // faceoff: a marks-driven prop take with a face offset (yaw / pitch / roll on its heading; 2026-11-17)
		auto IsCodeKey = [](const FString& Key)
		{
			for (const TCHAR* Code : CodeKeys)
			{
				if (Key == Code)
				{
					return true;
				}
			}
			return false;
		};
		TArray<FString> CodeChanges;
		for (const TCHAR* Key : CodeKeys)
		{
			const FString* Was = RecordedValues.Find(Key);
			const FString* Now = CurrentValues.Find(Key);
			if ((Was || Now) && (!Was || !Now || !Was->Equals(*Now, ESearchCase::IgnoreCase)))
			{
				CodeChanges.Add(FString::Printf(TEXT("%s '%s' -> '%s'"), Key, Was ? **Was : TEXT("(none)"), Now ? **Now : TEXT("(none)")));
			}
		}

		// Slice X5: a traversal decision that flipped (lead 2026-10-13: "so a flip reads out of date") is named with its mark and both
		// decisions - it is neither the bake code nor a setting. Current keys first, then marks only the record has (now "none").
		auto IsDecisionKey = [](const FString& Key) { return Key.StartsWith(TraversalDecisionKeyPrefix, ESearchCase::CaseSensitive); };
		TArray<FString> DecisionChanges;
		for (const FString& Key : CurrentKeys)
		{
			const FString* Was = RecordedValues.Find(Key);
			if (IsDecisionKey(Key) && (!Was || !Was->Equals(CurrentValues.FindChecked(Key), ESearchCase::IgnoreCase)))
			{
				DecisionChanges.Add(FString::Printf(TEXT("%s: '%s' -> '%s'"), *Key.RightChop(FCString::Strlen(TraversalDecisionKeyPrefix)),
					Was ? **Was : TEXT("none"), *CurrentValues.FindChecked(Key)));
			}
		}
		for (const FString& Key : RecordedKeys)
		{
			if (IsDecisionKey(Key) && !CurrentValues.Contains(Key))
			{
				DecisionChanges.Add(FString::Printf(TEXT("%s: '%s' -> 'none'"), *Key.RightChop(FCString::Strlen(TraversalDecisionKeyPrefix)),
					*RecordedValues.FindChecked(Key)));
			}
		}

		// Everything else that differs, in the current fingerprint's order, then keys only the record has.
		TArray<FString> SettingChanges;
		for (const FString& Key : CurrentKeys)
		{
			const FString* Was = RecordedValues.Find(Key);
			if ((!Was || !Was->Equals(CurrentValues.FindChecked(Key), ESearchCase::IgnoreCase))
				&& !IsCodeKey(Key) && !IsDecisionKey(Key))
			{
				SettingChanges.Add(Key);
			}
		}
		for (const FString& Key : RecordedKeys)
		{
			if (!CurrentValues.Contains(Key) && !IsCodeKey(Key) && !IsDecisionKey(Key))
			{
				SettingChanges.Add(Key);
			}
		}
		constexpr int32 MaxNamed = 4;
		FString Settings;
		for (int32 I = 0; I < SettingChanges.Num() && I < MaxNamed; ++I)
		{
			Settings += (I > 0 ? TEXT(", ") : TEXT("")) + SettingChanges[I];
		}
		if (SettingChanges.Num() > MaxNamed)
		{
			Settings += FString::Printf(TEXT(" (+%d more)"), SettingChanges.Num() - MaxNamed);
		}

		if (CodeChanges.Num() > 0)
		{
			Drift.bBakeCodeChanged = true;
			Drift.Reason = FString::Printf(TEXT("out of date: the bake code changed since this take was baked (%s)%s - it still plays; re-bake to update it"),
				*FString::Join(CodeChanges, TEXT(", ")),
				SettingChanges.Num() > 0 ? *FString::Printf(TEXT("; settings also differ: %s"), *Settings) : TEXT(""));
		}
		else if (DecisionChanges.Num() > 0)
		{
			Drift.Reason = FString::Printf(TEXT("out of date: the solver changed its traversal decision (%s)%s - it still plays; re-bake to update it"),
				*FString::Join(DecisionChanges, TEXT("; ")), SettingChanges.Num() > 0 ? *FString::Printf(TEXT("; settings also differ: %s"), *Settings) : TEXT(""));
		}
		else
		{
			Drift.Reason = FString::Printf(TEXT("out of date: solver settings changed since this bake (%s) - it still plays; re-bake to update it"),
				SettingChanges.Num() > 0 ? *Settings : TEXT("the fingerprint text differs"));
		}
		if (CodeChanges.Num() > 0 && DecisionChanges.Num() > 0)
		{
			Drift.Reason += FString::Printf(TEXT("; the traversal decision also changed (%s)"), *FString::Join(DecisionChanges, TEXT("; ")));
		}
		return Drift;
	}
}
