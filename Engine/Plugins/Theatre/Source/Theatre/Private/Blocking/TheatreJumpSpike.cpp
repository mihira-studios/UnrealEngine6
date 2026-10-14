// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// SPIKE J - one ballistic GAP jump in the fixed-step editor-world sim (doc 90 §5; lead ruling 2026-10-13 "JUMPS ... a SHORT
// spike first"). LEAD-RUN. Writes NOTHING to USD: the proxy and the two platforms are transient actors; the only files are the
// per-step CSVs and a determinism file under Saved/TheatreGenAnim/spike/.
//
//   Theatre.GenAnim.JumpSpike x0 y0 z0 x1 y1 z1 [gait=walk|run] [gap=150] [plath=60] [platd=300] [platw=150] [away=150]
//        [traj=arc|path] [chain=abp|montage] [runs=2] [landpulse=1] [flight=momentum|launch] [launch=500]
//   Theatre.GenAnim.JumpSpike.Cancel
//
//   x0 y0 z0 - the FLOOR point under the start (z0 = the stage floor there). The character spawns ON platform A, above x0.
//   x1 y1 z1 - any point further along the leg: its DIRECTION only (z1 ignored).
//   gait     - walk (default) or run: the driver cruises at the measured gait table's nominal speed (Theatre.Nav.Gait.Style row).
//   gap / plath / platd / platw - two transient blockout platforms, plath cm high, platd cm deep along the leg, platw wide, gap cm
//              apart. A spans [-50, platd - 50] cm along the leg from x0; B starts gap cm after A's far edge. Both are ATTACHED TO THE
//              STAGE ACTOR, so they are stage ground (TheatreGround) for the driver, the jump's trace and the seam. The floor under
//              the gap is the stage's own (plath below the tops: inside every probe window - doc 90 §3.1).
//   away     - the walk-on past the landing (must end >= 40 cm short of B's far edge).
//   traj     - arc (default): the trajectory predictor forecasts the arc while the jump owns the root (doc 90 §2.2 item 4).
//              path: the predictor is NOT told (today's forecast: the nav polyline) - the diagnostic for a J-P2 fail.
//   chain    - abp (default): the locomotion ABP must pick start / fall-loop / land from the seam (InAir, JustLanded, LandVelocity).
//              montage: the doc 90 §5.3 fallback - M_Relaxed_Jump_F_Start_<Gait>_Lfoot -> M_Relaxed_Jump_Loop_Fall ->
//              M_Relaxed_Jump_F_Land_<Gait>_<Light|Heavy>_Lfoot as dynamic slot montages, clip root motion DISCARDED (the root
//              stays on the identical arc), seam = Traversing (the P1 wiring only - independent of the doc 90a Blueprint edit).
//   runs     - 2 (default): two runs in one launch, compared for J-P3. 1: one run (J-P3 only against a previous launch).
//   landpulse- fetches JustLanded stays true after touchdown (GASP's latch length is UNVERIFIED - doc 90 §1.2).
//   flight   - momentum (default, doc 90 §3.2 step 2: T0 = d / v_in, no horizontal pop) | launch (T0 from a fixed vertical launch
//              speed, launch= cm/s, default Mover's 500). See TheatreRouteJump.h for why both exist.
//
// SEQUENCE (per run): platforms spawned and attached -> 2 frames -> proxy spawned on A (fixed-step gate) -> pre-roll 0.5 s -> walk
// straight along the leg at the gait's speed (a polyline past the landing: no approach stop before the take-off) -> TAKE-OFF on the
// step the feet are within half a step of travel of the planned take-off (10 cm before A's edge): the arc is planned from the ACTUAL
// feet to the landing (40 cm past B's edge, on B's top) with v_in = the driver's measured ground speed -> N closed-form steps
// (TheatreRouteJump::FJumpOwner) -> touchdown at step N on B: seam cleared, JustLanded pulse, driver handed back WITHOUT a velocity
// reset -> walk on `away` cm -> stand 0.5 s -> done.
//
// GATES (doc 90 §5.2):
//   J-P1 seam      - every recorded step compares the ABP's CharacterProperties (MovementMode, JustLanded, LandVelocity) with what the
//                    seam held after the previous step: InAir on every airborne fetch, OnGround otherwise, JustLanded true on the pulse
//                    fetch(es), LandVelocity.Z the written value. 0 mismatches. A fail names the pin and says "make the Blueprint edit
//                    first" (.crew/design/90a-jump-blueprint-pin-sheet.md). The run is NOT aborted: J-P3 / J-P4 do not depend on the
//                    Blueprint and are still measured; J-P2 is then NOT JUDGED (the ABP was never told it is in the air).
//   J-P2 selection - chain=abp: every step, what the LIVE selection node plays (motion matching OR the chooser-fed blend stacks -
//                    ReadMotionMatching): a *Jump*Start* pick within 3 steps of take-off, a *Land* pick within 3 steps of touchdown,
//                    then locomotion; *Loop_Fall* in between reported. chain=montage: the three named clips played at the planned steps.
//                    Both chains first run the READER SELF-TEST (2026-10-14): at least one live pick during the pre-jump walk, else an
//                    Error and "MM READER FAIL" on the END line (chain=abp: J-P2 = FAIL, unjudgeable; chain=montage: J-P2 unchanged).
//   J-P3 arc       - the root on every arc step, run A vs run B (<= 0.001 cm), and vs the previous launch's run A of the same
//                    configuration (determinism file).
//   J-P4 landing   - feet at step N vs the planned landing <= 1 cm, and 0 contact-guard steps.
//   J-P5           - LEAD-RUN, not here: the GenAnim gate md5 a0384c7a byte-identical, Route no-traversal bakes identical.
//
// Throwaway. The production pieces are TheatreRouteJump (planner + owner), the proxy's JUMP SEAM block and the predictor's arc branch.
// =====================================================================================

#include "Blocking/TheatreJumpSpike.h"

#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreRouteJump.h"
#include "Blocking/TheatreRouteMontage.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNode_AssetPlayerBase.h"
#include "Animation/AnimSequenceBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "PoseSearch/AnimNode_MotionMatching.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "USDStageActor.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreJumpSpike, Log, All);

namespace TheatreJumpSpike
{
	using namespace TheatreGenAnimBakeCommon;
	namespace TRM = TheatreRouteMontage;
	namespace TRJ = TheatreRouteJump;

	// Mirrors of the montage spike's harness values (same literals; nothing here enters a fingerprint).
	static constexpr double GHz = 72.0;
	static constexpr double GPreRollSeconds = 0.5;
	static constexpr double GSettleSpeedCmS = 0.5;
	static constexpr double GStandSeconds = 0.5;
	static constexpr double GGoalCrawlCmS = 10.0;
	static constexpr double GStallWallSeconds = 15.0;
	static constexpr int32 GSpawnGateMaxFrames = 30;
	static constexpr double GMaxSimSeconds = 60.0;
	static constexpr double GPhaseCapSeconds = 25.0;
	// Gates (doc 90 §5.2).
	static constexpr double GDeterminismCm = 0.001;     // J-P3
	static constexpr double GLandingGateCm = 1.0;       // J-P4
	static constexpr int32 GSelectionWindowSteps = 3;   // J-P2
	// Platform layout (TWO-WAY spike defaults, logged): x0 sits this far in from A's back edge; the take-off is this far before A's
	// far edge (the feet, not the toes); the landing this far past B's near edge (agent radius 34 + 6 - the climb spike's edge margin);
	// the walk-on stops this far short of B's far edge.
	static constexpr double GBackMarginCm = 50.0;
	static constexpr double GTakeOffInsetCm = 10.0;
	static constexpr double GLandInsetCm = 40.0;
	static constexpr double GEdgeMarginCm = 40.0;
	// Frames between the platforms' spawn and the proxy's (the platforms' bodies must be in the scene query structure before the
	// driver's first ground probe, or it glides the proxy off platform A at its snap-down rate).
	static constexpr int32 GPlatformSettleFrames = 2;
	// Montage-chain blend times (TWO-WAY spike defaults; GASP's jump clips are not montages, so there is no asset value to copy).
	static constexpr float GChainBlendInS = 0.1f;
	static constexpr float GChainBlendOutS = 0.2f;

	static const TCHAR* GCubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	static const TCHAR* GJumpDir = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Jump/");
	/** The slot the traversal montages play through is read off this montage at Start (doc 90 §5.3: "read it off a traversal montage"). */
	static const TCHAR* GSlotSourceMontage = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot");
	static const TCHAR* GRetargeterPath = TEXT("/TheatreLocomotion/Characters/UE5_Mannequins/Rigs/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin");

	enum class EPhase : uint8 { PreRoll, Walk, Air, WalkOn, Stand, Done };
	enum class EChain : uint8 { Abp, Montage };
	enum class ETraj : uint8 { Arc, Path };

	static const TCHAR* PhaseName(EPhase P)
	{
		switch (P)
		{
		case EPhase::PreRoll: return TEXT("PREROLL");
		case EPhase::Walk:    return TEXT("WALK");
		case EPhase::Air:     return TEXT("AIR");
		case EPhase::WalkOn:  return TEXT("WALKON");
		case EPhase::Stand:   return TEXT("STAND");
		case EPhase::Done:    return TEXT("DONE");
		}
		return TEXT("?");
	}

	struct FConfig
	{
		FVector FloorStart = FVector::ZeroVector;
		FVector DirPoint = FVector::ZeroVector;
		int32 GaitIndex = 0; // 0 walk, 1 run
		double GapCm = 150.0;
		double PlatHCm = 60.0;
		double PlatDCm = 300.0;
		double PlatWCm = 150.0;
		double AwayCm = 150.0;
		ETraj Traj = ETraj::Arc;
		EChain Chain = EChain::Abp;
		int32 Runs = 2;
		int32 LandPulse = 1;
		TRJ::EFlightTimeRule Flight = TRJ::EFlightTimeRule::Momentum;
		double LaunchSpeedCmS = TRJ::GMoverJumpUpwardsSpeedCmS;
	};

	/** The ABP's copy of the pawn (CharacterProperties), read by reflection. */
	struct FAbpCopy
	{
		bool bStruct = false;
		FString Mode = TEXT("<absent>");
		bool bVel = false, bGround = false, bJustLandedField = false, bLandVelField = false;
		FVector Velocity = FVector::ZeroVector;
		FVector Ground = FVector::ZeroVector;
		bool bJustLanded = false;
		FVector LandVelocity = FVector::ZeroVector;
	};

	/** What the seam held at the end of a post-tick = what the next world tick's fetch must read. */
	struct FSeamSnapshot
	{
		bool bValid = false;
		FString Mode;
		bool bJustLanded = false;
		FVector LandVelocity = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Ground = FVector::ZeroVector;
	};

	/** The locomotion selection's current pick: the LIVE selection node (motion matching OR a blend stack fed by a chooser) with the
	 *  highest blend weight. Anim "None" = no node was live this step. */
	struct FMmPick
	{
		int32 Nodes = 0;
		FString Anim = TEXT("-");
		FString Db = TEXT("-");
		float Time = -1.0f;
		float Cost = 0.0f;
		FString AllNodes;
		/** The node the pick came from ("MM <prop>" / "BlendStack <prop>"), its cached blend weight, and whether any node was live. */
		FString Node = TEXT("-");
		float Weight = 0.0f;
		bool bLive = false;
	};

	struct FStepRec
	{
		int32 Step = 0;
		double T = 0.0;
		EPhase Phase = EPhase::PreRoll;
		int32 K = INDEX_NONE;
		FVector Actor = FVector::ZeroVector;
		FVector Feet = FVector::ZeroVector;
		bool bPlan = false;
		FVector Plan = FVector::ZeroVector;
		FString SeamMode;
		FVector SeamVel = FVector::ZeroVector;
		FVector SeamGround = FVector::ZeroVector;
		bool bGroundHit = false;
		double ContactCm = 0.0;
		bool bJustLanded = false;
		FVector LandVel = FVector::ZeroVector;
		bool bAbpChecked = false;
		bool bAbpOk = true;
		FAbpCopy Abp;
		FMmPick Mm;
		FString Montage = TEXT("-");
		float MontagePos = -1.0f;
		float Speed = 0.0f;
		FVector Pelvis = FVector::ZeroVector;
		FVector FootL = FVector::ZeroVector;
		FVector FootR = FVector::ZeroVector;
		FString Events;
	};

	struct FRunData
	{
		TArray<FStepRec> Steps;
		bool bOk = false;
		FOffDtCounter OffDt;
		double WallSeconds = 0.0;
		// Take-off / touchdown.
		int32 TakeOffStep = INDEX_NONE;
		int32 TouchdownStep = INDEX_NONE;
		int32 PulseEndStep = INDEX_NONE;
		TRJ::FJumpPlan Plan;
		FVector PlannedTakeOff = FVector::ZeroVector;
		double TakeOffResidualCm = 0.0;
		double TakeOffSpeedCmS = 0.0;
		FVector LandedFeet = FVector::ZeroVector;
		double LandErrCm = -1.0;
		double ClosedFormResidueCm = -1.0;
		int32 ContactSteps = 0;
		double MaxContactCm = 0.0;
		int32 GroundMisses = 0;
		bool bHeavy = false;
		// J-P1.
		int32 Checked = 0;
		int32 AirFetches = 0, AirOk = 0;
		int32 PulseFetches = 0, PulseOk = 0;
		int32 ModeMis = 0, JustLandedMis = 0, LandVelMis = 0, VelMis = 0, GroundMis = 0;
		int32 FirstMisStep = INDEX_NONE;
		FString FirstMisText;
		FString AirModeRead; // what the ABP read on the first airborne fetch
		// Montage chain (J-P2 for chain=montage).
		int32 StartPlayStep = INDEX_NONE, LoopPlayStep = INDEX_NONE, LandPlayStep = INDEX_NONE;
		int32 LoopPlannedStep = INDEX_NONE;
		bool bStartPlayed = false, bLoopPlayed = false, bLandPlayed = false;
		FString StartClip, LoopClip, LandClip;
		// Root motion drained + discarded (nothing else drains ExtractedRootMotion on this pawn).
		int32 DrainedSteps = 0;
		double DrainedCm = 0.0;
	};

	struct FSpike
	{
		bool bActive = false;
		FConfig Cfg;
		double Dt = 1.0 / GHz;
		int32 PreRollSteps = 36;
		int32 StandSteps = 36;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<AUsdStageActor> Stage;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
		// Geometry (Start).
		FVector LegDir = FVector::ForwardVector;
		double LegYaw = 0.0;
		double GroundZ = 0.0;
		double TopZ = 0.0;
		double EdgeA = 0.0, EdgeB = 0.0;
		FVector SpawnFeet = FVector::ZeroVector;
		FVector TakeOffPlan = FVector::ZeroVector;
		FVector Landing = FVector::ZeroVector;
		FVector WalkGoal = FVector::ZeroVector;
		FVector AwayEnd = FVector::ZeroVector;
		double CruiseCmS = 0.0;
		// Montage chain assets (Start).
		FName Slot = NAME_None;
		TStrongObjectPtr<UAnimSequenceBase> StartSeq, LoopSeq, LandLightSeq, LandHeavySeq;
		double HeavyThreshold = -1.0;
		FString HeavyThresholdName;

		int32 RunIndex = 0;
		FRunData Runs[2];

		// Per-run live state.
		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		TWeakObjectPtr<AActor> PlatA, PlatB;
		bool bPlatformsUp = false;
		int32 PlatformFrames = 0;
		TRJ::FJumpOwner Owner;
		EPhase Phase = EPhase::PreRoll;
		int32 PhaseStartStep = 0;
		int32 WorldTicks = 0;
		int32 StillSteps = 0;
		FVector PathGoal = FVector::ZeroVector;
		FSeamSnapshot Expected;
		FString LastMmAnim;
		/** Per selection node (anim instance + node property): the asset and accumulated time it showed at the previous read. */
		TMap<FString, TPair<FString, float>> MmPrev;
		bool bPendingSpawn = false;
		int32 SpawnWaitFrames = 0;
		bool bRunDone = false;
		FString PendingAbort;
		double StartWall = 0.0;
		double RunWallStart = 0.0;
		double LastTickWall = 0.0;
		FString Stamp;

		FDelegateHandle PostTickHandle;
		FDelegateHandle CleanupHandle;
		FDelegateHandle ExitHandle;
		FTSTicker::FDelegateHandle TickerHandle;

		/** The floor point Along cm from x0 along the leg (Z = z0), and the same point on the platforms' tops. */
		FVector FloorPoint(double Along) const { return FVector(Cfg.FloorStart.X, Cfg.FloorStart.Y, GroundZ) + LegDir * Along; }
		FVector TopPoint(double Along) const { return FloorPoint(Along) + FVector(0.0, 0.0, Cfg.PlatHCm); }
	};
	static FSpike G;
	static FFixedStepClock GClock;

	bool IsRunning() { return G.bActive; }

	// -----------------------------------------------------------------------------------------------------------------
	// Small helpers (copied from TheatreMontageSpike.cpp, static there)
	// -----------------------------------------------------------------------------------------------------------------

	static const TCHAR* RL() { return G.RunIndex == 0 ? TEXT("A") : TEXT("B"); }
	static FString V3(const FVector& V) { return FString::Printf(TEXT("(%.3f,%.3f,%.3f)"), V.X, V.Y, V.Z); }
	static FString CsvSafe(FString S) { S.ReplaceInline(TEXT(","), TEXT(";")); S.ReplaceInline(TEXT("\n"), TEXT(" ")); return S; }
	static FString SpikeDir() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("spike")); }
	static const TCHAR* GaitName(int32 Gait) { return Gait == 1 ? TEXT("run") : TEXT("walk"); }
	static const TCHAR* GaitClip(int32 Gait) { return Gait == 1 ? TEXT("Run") : TEXT("Walk"); }

	static bool TouchesSq01(const FString& Path)
	{
		TArray<FString> Parts;
		Path.Replace(TEXT("\\"), TEXT("/")).ParseIntoArray(Parts, TEXT("/"), true);
		for (const FString& Part : Parts)
		{
			if (Part.Equals(TEXT("sq01"), ESearchCase::IgnoreCase) || Part.StartsWith(TEXT("sq01_"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	/** Display names compared without spaces, case-insensitively ("In Air" == "InAir"). */
	static bool SameMode(const FString& A, const FString& B)
	{
		return A.Replace(TEXT(" "), TEXT("")).Equals(B.Replace(TEXT(" "), TEXT("")), ESearchCase::IgnoreCase);
	}

	static FString ModeOf(const ATheatreCharacterProxy& Actor)
	{
		// The Blueprint's Select chain (doc 77a + doc 78 §4.1 + doc 90a): Ragdoll over InAir over Traversing over the OnGround default.
		if (Actor.IsRagdoll())    { return TEXT("Ragdoll"); }
		if (Actor.IsInAir())      { return TEXT("InAir"); }
		if (Actor.IsTraversing()) { return TEXT("Traversing"); }
		return TEXT("OnGround");
	}

	static FAbpCopy ReadAbpCopy(const UAnimInstance* Anim)
	{
		FAbpCopy C;
		const FStructProperty* SP = Anim ? FindFProperty<FStructProperty>(Anim->GetClass(), TEXT("CharacterProperties")) : nullptr;
		if (!SP || !SP->Struct)
		{
			return C;
		}
		C.bStruct = true;
		const void* StructPtr = SP->ContainerPtrToValuePtr<void>(const_cast<UAnimInstance*>(Anim));
		for (TFieldIterator<FProperty> It(SP->Struct); It; ++It)
		{
			// User-defined struct fields are <Name>_<n>_<GUID>; "LandVelocity_..." does not start with "Velocity_".
			const FString Name = It->GetName();
			const void* P = It->ContainerPtrToValuePtr<void>(const_cast<void*>(StructPtr));
			if (Name.StartsWith(TEXT("MovementMode_"), ESearchCase::CaseSensitive))
			{
				const UEnum* E = nullptr;
				int64 V = 0;
				if (const FEnumProperty* EP = CastField<FEnumProperty>(*It))
				{
					E = EP->GetEnum();
					V = EP->GetUnderlyingProperty()->GetSignedIntPropertyValue(P);
				}
				else if (const FByteProperty* BP = CastField<FByteProperty>(*It))
				{
					E = BP->Enum;
					V = BP->GetPropertyValue(P);
				}
				C.Mode = E ? E->GetDisplayNameTextByValue(V).ToString() : FString::Printf(TEXT("%lld"), V);
			}
			else if (Name.StartsWith(TEXT("JustLanded_"), ESearchCase::CaseSensitive))
			{
				if (const FBoolProperty* B = CastField<FBoolProperty>(*It))
				{
					C.bJustLanded = B->GetPropertyValue(P);
					C.bJustLandedField = true;
				}
			}
			else if (const FStructProperty* VP = CastField<FStructProperty>(*It); VP && VP->Struct == TBaseStructure<FVector>::Get())
			{
				const FVector Value = *static_cast<const FVector*>(P);
				if (Name.StartsWith(TEXT("Velocity_"), ESearchCase::CaseSensitive))            { C.Velocity = Value; C.bVel = true; }
				else if (Name.StartsWith(TEXT("GroundLocation_"), ESearchCase::CaseSensitive)) { C.Ground = Value; C.bGround = true; }
				else if (Name.StartsWith(TEXT("LandVelocity_"), ESearchCase::CaseSensitive))   { C.LandVelocity = Value; C.bLandVelField = true; }
			}
		}
		return C;
	}

	/** A float / double member of the anim class whose name contains Key (GASP's HeavyLandSpeedThreshold). */
	static bool ReadAbpNumber(const UAnimInstance* Anim, const TCHAR* Key, double& Out, FString& OutName)
	{
		if (!Anim)
		{
			return false;
		}
		for (TFieldIterator<FProperty> It(Anim->GetClass()); It; ++It)
		{
			if (!It->GetName().Contains(Key))
			{
				continue;
			}
			const void* P = It->ContainerPtrToValuePtr<void>(const_cast<UAnimInstance*>(Anim));
			if (const FDoubleProperty* D = CastField<FDoubleProperty>(*It)) { Out = D->GetPropertyValue(P); OutName = It->GetName(); return true; }
			if (const FFloatProperty* F = CastField<FFloatProperty>(*It))   { Out = F->GetPropertyValue(P); OutName = It->GetName(); return true; }
		}
		return false;
	}

	/** A blend stack node (FAnimNode_BlendStack_Standalone or a child - FAnimNode_MotionMatching is one) by its struct chain's NAME:
	 *  the BlendStack module is not a dependency of Theatre, and every read below is a virtual of FAnimNode_AssetPlayerBase (Engine). */
	static bool IsBlendStackNodeStruct(const UStruct* S)
	{
		static const FName Standalone(TEXT("AnimNode_BlendStack_Standalone"));
		for (; S; S = S->GetSuperStruct())
		{
			if (S->GetFName() == Standalone)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * The locomotion selection on every anim instance of the mesh (linked layers included).
	 *
	 * 2026-10-14: the old reader looked ONLY at FAnimNode_MotionMatching::GetMotionMatchingState().SearchResult and read "None @ 0.000
	 * in None (cost 3.4e38)" - a default-constructed result - from step 0 to the end of every run (both chains), so that node never
	 * ran a single search. Our SandboxCharacter_Mover_ABP holds BOTH setups: the motion-matching node and GASP's chooser-fed
	 * "experimental" state machine (two BlendStack nodes, CHT_MoverCharacterAnimations_PoseMatch, E_ExperimentalStateMachineState).
	 * The ABP's name table references DDCVar.LocomotionSetupMover (= 1 in DefaultEngine.ini) and NOT DDCVar.ExperimentalStateMachine.Enable
	 * (the CVar the spawn line printed); every bake log since 2026-09 reads the ABP's own CurrentSelectedDatabase = None. Conclusion
	 * (this reader settles it on the next run): LocomotionSetupMover 1 selects the blend-stack state machine, the MM node is never
	 * relevant, and the walking pose comes from a BlendStack node.
	 *
	 * So the reader takes EVERY selection node - motion matching and blend stack alike, both FAnimNode_AssetPlayerBase - and reads
	 * what it actually PLAYS (GetAnimAsset = the newest blend-stack player, GetAccumulatedTime, GetCachedBlendWeight), plus the MM
	 * search result's database / cost for an MM node. A node is LIVE this step when its cached weight > 0, it has an asset, and that
	 * asset or its time changed since the previous read (the weight a blend-list branch leaves behind is never cleared - only state
	 * machines clear it - so a stale branch would otherwise keep "winning"). The pick = the live node with the highest weight.
	 */
	static FMmPick ReadMotionMatching(USkeletalMeshComponent& Skel)
	{
		FMmPick Out;
		Out.Anim = TEXT("None");
		Out.Db = TEXT("None");
		Skel.ForEachAnimInstance([&Out](UAnimInstance* AI)
		{
			const IAnimClassInterface* Aci = AI ? IAnimClassInterface::GetFromClass(AI->GetClass()) : nullptr;
			if (!Aci)
			{
				return;
			}
			for (const FStructProperty* SP : Aci->GetAnimNodeProperties())
			{
				if (!SP || !SP->Struct || !SP->Struct->IsChildOf(FAnimNode_AssetPlayerBase::StaticStruct()) || !IsBlendStackNodeStruct(SP->Struct))
				{
					continue;
				}
				const bool bMm = SP->Struct->IsChildOf(FAnimNode_MotionMatching::StaticStruct());
				const FAnimNode_AssetPlayerBase* Node = SP->ContainerPtrToValuePtr<FAnimNode_AssetPlayerBase>(AI);
				const UAnimationAsset* Asset = Node->GetAnimAsset();
				const FString Anim = GetNameSafe(Asset);
				const float Time = Node->GetAccumulatedTime();
				const float Weight = Node->GetCachedBlendWeight();
				FString Db = TEXT("chooser");
				float Cost = 0.0f;
				if (bMm)
				{
					const FPoseSearchBlueprintResult& R = static_cast<const FAnimNode_MotionMatching*>(Node)->GetMotionMatchingState().SearchResult;
					Db = GetNameSafe(R.SelectedDatabase.Get());
					Cost = R.SearchCost;
				}
				const FString Key = FString::Printf(TEXT("%s.%s"), *GetNameSafe(AI), *SP->GetName());
				const TPair<FString, float>* Prev = G.MmPrev.Find(Key);
				const bool bAdvanced = !Prev || Prev->Key != Anim || !FMath::IsNearlyEqual(Prev->Value, Time, 1e-6f);
				const bool bLive = Asset && Weight > 0.0f && bAdvanced;
				G.MmPrev.Add(Key, TPair<FString, float>(Anim, Time));
				const FString NodeName = FString::Printf(TEXT("%s %s"), bMm ? TEXT("MM") : TEXT("BlendStack"), *SP->GetName());
				if (bLive && (!Out.bLive || Weight > Out.Weight))
				{
					Out.bLive = true;
					Out.Anim = Anim;
					Out.Db = Db;
					Out.Time = Time;
					Out.Cost = Cost;
					Out.Node = NodeName;
					Out.Weight = Weight;
				}
				Out.AllNodes += FString::Printf(TEXT(" [%s.%s: %s @%.3f w %.3f %s in %s]"), *GetNameSafe(AI->GetClass()), *NodeName, *Anim, Time, Weight,
					bLive ? TEXT("LIVE") : (Asset && Weight > 0.0f ? TEXT("stale") : TEXT("idle")), *Db);
				++Out.Nodes;
			}
		});
		return Out;
	}

	/**
	 * J-P2's precondition (2026-10-14): the reader must SEE the walk before the jump - at least one live pick on a WALK step before the
	 * take-off. False = the reader is blind and nothing J-P2 says can be trusted (logged as an Error, and the END line says so).
	 */
	static bool ReaderSelfTest(const FRunData& R, const TCHAR* L)
	{
		int32 WalkSteps = 0, LiveSteps = 0, Changes = 0;
		FString Seen, LastNodes, Prev;
		for (const FStepRec& S : R.Steps)
		{
			if (S.Phase != EPhase::Walk || (R.TakeOffStep != INDEX_NONE && S.Step >= R.TakeOffStep))
			{
				continue;
			}
			++WalkSteps;
			LastNodes = S.Mm.AllNodes;
			if (!S.Mm.bLive)
			{
				continue;
			}
			++LiveSteps;
			if (S.Mm.Anim != Prev)
			{
				++Changes;
				if (Changes <= 6)
				{
					Seen += FString::Printf(TEXT(" %d:%s(%s, %s)"), S.Step, *S.Mm.Anim, *S.Mm.Node, *S.Mm.Db);
				}
				Prev = S.Mm.Anim;
			}
		}
		const bool bPass = WalkSteps > 0 && LiveSteps > 0;
		if (bPass)
		{
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P2 READER [%s] self-test PASS: live picks on %d of %d pre-jump WALK steps, %d distinct in a row; first:%s"),
				L, LiveSteps, WalkSteps, Changes, *Seen);
		}
		else
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("J-P2 READER [%s] self-test FAIL: %s - the reader cannot see what the ABP plays, so J-P2 is UNJUDGEABLE. Nodes on the last walk step:%s"),
				L, WalkSteps == 0 ? TEXT("no WALK step before the take-off was recorded") : *FString::Printf(TEXT("no live selection node on any of the %d pre-jump WALK steps"), WalkSteps),
				LastNodes.IsEmpty() ? TEXT(" <no motion-matching / blend-stack node on any anim instance of the sim mesh>") : *LastNodes);
		}
		return bPass;
	}

	static bool IsJumpStart(const FString& A) { return A.Contains(TEXT("Jump")) && A.Contains(TEXT("Start")); }
	static bool IsJumpLoop(const FString& A)  { return A.Contains(TEXT("Jump")) && A.Contains(TEXT("Loop_Fall")); }
	static bool IsJumpLand(const FString& A)  { return A.Contains(TEXT("Land")); }
	static bool IsJumpAny(const FString& A)   { return A.Contains(TEXT("Jump")) || A.Contains(TEXT("Land")); }

	// -----------------------------------------------------------------------------------------------------------------
	// Platforms
	// -----------------------------------------------------------------------------------------------------------------

	/** One transient platform box: BlockAll, no navigation, ATTACHED to the stage actor (= stage ground, TheatreGround). */
	static AActor* SpawnPlatform(UWorld* World, double AlongCentreCm, const TCHAR* Label, FString& OutError)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, GCubePath);
		AUsdStageActor* Stage = G.Stage.Get();
		if (!World || !Cube || !Stage)
		{
			OutError = FString::Printf(TEXT("platform %s: %s"), Label, !Cube ? TEXT("the cube mesh did not load") : (!Stage ? TEXT("no stage actor") : TEXT("no world")));
			return nullptr;
		}
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		P.ObjectFlags |= RF_Transient;
		const FVector Centre = G.FloorPoint(AlongCentreCm) + FVector(0.0, 0.0, 0.5 * G.Cfg.PlatHCm);
		AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Centre, FRotator(0.0, G.LegYaw, 0.0), P);
		if (!Box)
		{
			OutError = FString::Printf(TEXT("platform %s: SpawnActor failed"), Label);
			return nullptr;
		}
		UStaticMeshComponent* SM = Box->GetStaticMeshComponent();
		SM->SetMobility(EComponentMobility::Movable);
		SM->SetCanEverAffectNavigation(false);
		SM->SetStaticMesh(Cube);
		SM->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		SM->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		// /Engine/BasicShapes/Cube is 100 cm, pivot centred: X = depth (along the leg), Y = width, Z = height.
		Box->SetActorScale3D(FVector(G.Cfg.PlatDCm / 100.0, G.Cfg.PlatWCm / 100.0, G.Cfg.PlatHCm / 100.0));
		Box->AttachToActor(Stage, FAttachmentTransformRules::KeepWorldTransform);
		if (Box->GetAttachParentActor() != Stage)
		{
			OutError = FString::Printf(TEXT("platform %s: AttachToActor(%s) did not take - it would not be stage ground"), Label, *Stage->GetName());
			World->DestroyActor(Box);
			return nullptr;
		}
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] PLATFORM %s %s: centre %s, %.0f x %.0f x %.0f cm (d x w x h), top Z %.2f, attached to %s (stage ground)"),
			RL(), Label, *Box->GetName(), *V3(Centre), G.Cfg.PlatDCm, G.Cfg.PlatWCm, G.Cfg.PlatHCm, G.TopZ, *Stage->GetName());
		return Box;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Teardown
	// -----------------------------------------------------------------------------------------------------------------

	static void Report();

	static void DestroyRunActors()
	{
		// Every exit path comes through here: the owner gives back the seam / forecast / driver first, then the actors go.
		G.Owner.Abort();
		UWorld* World = G.World.Get();
		if (ATheatreCharacterProxy* Actor = G.Actor.Get())
		{
			Actor->ClearAnimStateOverride();
			Actor->ClearAnimLanding();
			Actor->ClearJumpArcForecast();
			if (World)
			{
				World->DestroyActor(Actor);
			}
		}
		G.Actor.Reset();
		for (TWeakObjectPtr<AActor>* W : { &G.PlatA, &G.PlatB })
		{
			if (AActor* Box = W->Get())
			{
				if (World)
				{
					World->DestroyActor(Box);
				}
			}
			W->Reset();
		}
		G.bPlatformsUp = false;
		G.PlatformFrames = 0;
	}

	static void Finish(const FString& Why, bool bReport)
	{
		if (!G.bActive)
		{
			return;
		}
		G.bActive = false;
		FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTickHandle);
		FWorldDelegates::OnWorldCleanup.Remove(G.CleanupHandle);
		FCoreDelegates::OnEnginePreExit.Remove(G.ExitHandle);
		GClock.Restore();
		DestroyRunActors();
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  JumpSpike finished: %s (fixed time step restored to %d, %.4fs; proxy + platforms destroyed)"),
			*Why, GClock.GetPrevUseFixedTimeStep() ? 1 : 0, GClock.GetPrevFixedDeltaTime());
		if (bReport)
		{
			Report();
		}
		else
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("=== JumpSpike END ABORTED (gait=%s chain=%s traj=%s): %s ==="), GaitName(G.Cfg.GaitIndex),
				G.Cfg.Chain == EChain::Montage ? TEXT("montage") : TEXT("abp"), G.Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"), *Why);
		}
		G.StartSeq.Reset();
		G.LoopSeq.Reset();
		G.LandLightSeq.Reset();
		G.LandHeavySeq.Reset();
	}

	static void OnWorldCleanup(UWorld* World, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
	{
		if (G.bActive && World == G.World.Get())
		{
			Finish(TEXT("the editor world is being cleaned up (map change?)"), false);
		}
	}

	static void OnEnginePreExit()
	{
		Finish(TEXT("the editor is exiting"), false);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Spawn
	// -----------------------------------------------------------------------------------------------------------------

	static bool SpawnPlatforms()
	{
		UWorld* World = G.World.Get();
		FString Error;
		AActor* A = SpawnPlatform(World, 0.5 * (G.EdgeA - GBackMarginCm), TEXT("A (take-off)"), Error);
		AActor* B = A ? SpawnPlatform(World, G.EdgeB + 0.5 * G.Cfg.PlatDCm, TEXT("B (landing)"), Error) : nullptr;
		G.PlatA = A;
		G.PlatB = B;
		if (!A || !B)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] %s"), RL(), *Error);
			return false;
		}
		G.bPlatformsUp = true;
		G.PlatformFrames = 0;
		return true;
	}

	static bool SpawnRun()
	{
		UWorld* World = G.World.Get();
		if (!World)
		{
			G.PendingAbort = TEXT("the editor world went away");
			return false;
		}
		// Seeded per spawn, as every spike and the baker do.
		FMath::RandInit(0x7EA7);
		FMath::SRandInit(0x7EA7);

		FProxySpawnParams Spawn;
		Spawn.StartFeet = G.SpawnFeet;
		Spawn.Rotation = G.LegDir.Rotation();
		Spawn.SpeedCmS = static_cast<float>(G.CruiseCmS);
		Spawn.GroundIgnored = G.GroundIgnored;
		LoadObject<UObject>(nullptr, GRetargeterPath); // resident before the visible mesh's ABP_GenericRetarget asks (as the montage spike)
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;
		FString Error;
		ATheatreCharacterProxy* Actor = SpawnConfiguredProxy(World, Spawn, Error);
		GAllowActorScriptExecutionInEditor = bPrevAllowScript;
		if (!Actor)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] proxy %s"), RL(), *Error);
			return false;
		}
		G.Actor = Actor;
		USkeletalMeshComponent* Skel = Actor->GetSimMesh();
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (!Anim)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] the proxy's sim mesh has no anim instance"), RL());
			return false;
		}
		const FMmPick Mm = ReadMotionMatching(*Skel);
		double Threshold = -1.0;
		FString ThresholdName;
		const bool bThreshold = ReadAbpNumber(Anim, TEXT("HeavyLandSpeedThreshold"), Threshold, ThresholdName);
		if (G.RunIndex == 0)
		{
			G.HeavyThreshold = bThreshold ? Threshold : -1.0;
			G.HeavyThresholdName = bThreshold ? ThresholdName : FString();
		}
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] spawned %s (%s, %s) anim %s | gait index %d (cruise %.2f cm/s) | selection nodes (motion matching + blend stack) %d%s | ABP %s = %s | DDCvar.LocomotionSetupMover %.0f, DDCVar.ExperimentalStateMachine.Enable %.0f, Theatre.Nav.Gait.Style %.0f"),
			RL(), *Actor->GetName(), *GetNameSafe(Actor->GetClass()), Actor->HasDualRig() ? TEXT("dual-mesh") : TEXT("single-mesh"), *GetNameSafe(Anim->GetClass()),
			Actor->GetNavDriver()->GetGaitIndex(), G.CruiseCmS, Mm.Nodes, *Mm.AllNodes,
			bThreshold ? *ThresholdName : TEXT("HeavyLandSpeedThreshold"), bThreshold ? *FString::Printf(TEXT("%.3f"), Threshold) : TEXT("<not found on the anim class>"),
			ReadCVarFloat(TEXT("DDCvar.LocomotionSetupMover"), -999.0f), ReadCVarFloat(TEXT("DDCVar.ExperimentalStateMachine.Enable"), -999.0f),
			ReadCVarFloat(TEXT("Theatre.Nav.Gait.Style"), -999.0f));
		if (Mm.Nodes == 0 && G.Cfg.Chain == EChain::Abp)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("  [%s] no motion-matching / blend-stack node found on any anim instance of the sim mesh - J-P2 cannot read the picks (the reader self-test will FAIL)."), RL());
		}
		if (G.Cfg.Chain == EChain::Montage)
		{
			if (!bThreshold)
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] chain=montage: the ABP's HeavyLandSpeedThreshold is not readable - the land clip (Light / Heavy) cannot be chosen by GASP's own rule, and it is not guessed"), RL());
				return false;
			}
			int32 Prev = -1;
			if (TRM::EnsureMontageRootMotionExtracted(*Anim, Prev))
			{
				UE_LOG(LogTheatreJumpSpike, Warning, TEXT("  [%s] chain=montage: ABP RootMotionMode was %d (no montage root motion extracted) -> RootMotionFromMontagesOnly for the run, so the clips' root is locked and their (discarded) root motion cannot slide the mesh off the arc."), RL(), Prev);
			}
		}

		// Per-run state.
		G.Owner = TRJ::FJumpOwner();
		G.Phase = EPhase::PreRoll;
		G.PhaseStartStep = 0;
		G.WorldTicks = 0;
		G.StillSteps = 0;
		G.PathGoal = G.WalkGoal;
		G.Expected = FSeamSnapshot();
		G.LastMmAnim.Reset();
		G.MmPrev.Reset();
		G.bRunDone = false;
		G.RunWallStart = FPlatformTime::Seconds();
		G.LastTickWall = G.RunWallStart;
		FRunData& R = G.Runs[G.RunIndex];
		R = FRunData();
		R.OffDt = FOffDtCounter(static_cast<float>(G.Dt));
		return true;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Per step
	// -----------------------------------------------------------------------------------------------------------------

	static void EnterPhase(EPhase P, int32 Step)
	{
		G.Phase = P;
		G.PhaseStartStep = Step;
		G.StillSteps = 0;
	}

	/** TheatreMontageSpike's goal approach, verbatim in behaviour. */
	static void ApplyGoalApproach(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, const FVector& Goal)
	{
		const float Override = ReadCVarFloat(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), -1.0f);
		const float DecelCmS2 = FMath::Max(1.0f, Override > 0.0f ? Override : Driver->GetGaitStopDecelCmS2());
		Driver->SetApproachStop(Goal, DecelCmS2, /*InArrivalCm=*/0.0f, static_cast<float>(GGoalCrawlCmS));
		Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(FVector::Dist2D(Actor->GetActorLocation(), Goal)));
	}

	static UAnimMontage* PlayChainClip(UAnimInstance* Anim, UAnimSequenceBase* Seq, int32 LoopCount, int32 Step, const TCHAR* What)
	{
		UAnimMontage* M = Anim && Seq ? Anim->PlaySlotAnimationAsDynamicMontage(Seq, G.Slot, GChainBlendInS, GChainBlendOutS, 1.0f, LoopCount) : nullptr;
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] CHAIN %s @ step %d: %s on slot %s (blend in %.2f / out %.2f s, loops %d) -> %s"),
			RL(), What, Step, *GetNameSafe(Seq), *G.Slot.ToString(), GChainBlendInS, GChainBlendOutS, LoopCount, M ? *M->GetName() : TEXT("REFUSED"));
		return M;
	}

	/** J-P1: compare the ABP's copy (this world tick's fetch) with what the seam held after the previous post-tick. */
	static void CheckReadBack(UAnimInstance* Anim, int32 Step, FStepRec& Rec)
	{
		FRunData& R = G.Runs[G.RunIndex];
		Rec.Abp = ReadAbpCopy(Anim);
		if (!G.Expected.bValid)
		{
			return;
		}
		const FSeamSnapshot& E = G.Expected;
		const FAbpCopy& C = Rec.Abp;
		const bool bModeOk = C.bStruct && SameMode(C.Mode, E.Mode);
		const bool bJlOk = C.bJustLandedField && C.bJustLanded == E.bJustLanded;
		const bool bLvOk = C.bLandVelField && FMath::IsNearlyEqual(C.LandVelocity.Z, E.LandVelocity.Z, 1e-6);
		const bool bVelOk = C.bVel && C.Velocity.Equals(E.Velocity, 1e-6);
		const bool bGroundOk = C.bGround && C.Ground.Equals(E.Ground, 1e-6);
		Rec.bAbpChecked = true;
		Rec.bAbpOk = bModeOk && bJlOk && bLvOk;
		++R.Checked;
		R.ModeMis += bModeOk ? 0 : 1;
		R.JustLandedMis += bJlOk ? 0 : 1;
		R.LandVelMis += bLvOk ? 0 : 1;
		R.VelMis += bVelOk ? 0 : 1;
		R.GroundMis += bGroundOk ? 0 : 1;
		if (SameMode(E.Mode, TEXT("InAir")))
		{
			if (R.AirFetches == 0)
			{
				R.AirModeRead = C.Mode;
			}
			++R.AirFetches;
			R.AirOk += bModeOk ? 1 : 0;
		}
		if (E.bJustLanded)
		{
			++R.PulseFetches;
			R.PulseOk += (bJlOk && bLvOk) ? 1 : 0;
		}
		if (!Rec.bAbpOk && R.FirstMisStep == INDEX_NONE)
		{
			R.FirstMisStep = Step;
			R.FirstMisText = FString::Printf(TEXT("step %d: MovementMode %s (seam %s)%s | JustLanded %s (seam %d)%s | LandVelocity.Z %s (seam %.4f)%s"),
				Step, *C.Mode, *E.Mode, bModeOk ? TEXT("") : TEXT(" MISMATCH"),
				C.bJustLandedField ? (C.bJustLanded ? TEXT("1") : TEXT("0")) : TEXT("<absent>"), E.bJustLanded ? 1 : 0, bJlOk ? TEXT("") : TEXT(" MISMATCH"),
				C.bLandVelField ? *FString::Printf(TEXT("%.4f"), C.LandVelocity.Z) : TEXT("<absent>"), E.LandVelocity.Z, bLvOk ? TEXT("") : TEXT(" MISMATCH"));
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("JUMP SEAM [%s] ABP READ-BACK first mismatch at %s"), RL(), *R.FirstMisText);
		}
	}

	static void SnapshotSeam(const ATheatreCharacterProxy& Actor)
	{
		G.Expected.bValid = true;
		G.Expected.Mode = ModeOf(Actor);
		G.Expected.bJustLanded = Actor.GetAnimJustLanded();
		G.Expected.LandVelocity = Actor.GetAnimLandVelocity();
		G.Expected.Velocity = Actor.GetAnimVelocity();
		G.Expected.Ground = Actor.GetAnimGroundLocation();
	}

	/** Step 0 (after the pre-roll): the platforms are stage ground and the proxy stands on A. Any miss aborts - nothing measured. */
	static bool VerifyStage(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, FString& OutError)
	{
		auto Probe = [Actor, Driver](const FVector& At, AActor* Want, const TCHAR* What, FString& Err) -> bool
		{
			FHitResult Hit;
			const bool bHit = TRJ::TraceJumpGround(*Actor, *Driver, At, At.Z, G.GroundZ, G.GroundIgnored, Hit);
			const bool bOk = bHit && Hit.GetActor() == Want && FMath::Abs(Hit.ImpactPoint.Z - G.TopZ) <= 0.5;
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] STAGE step 0: %s %s -> %s (Z %s vs top %.2f) %s"), RL(), What, *V3(At),
				bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("NO HIT"), bHit ? *FString::Printf(TEXT("%.3f"), Hit.ImpactPoint.Z) : TEXT("-"), G.TopZ, bOk ? TEXT("OK") : TEXT("FAIL"));
			if (!bOk)
			{
				Err = FString::Printf(TEXT("%s is not the platform's top as stage ground (hit %s) - the jump would not land where it is planned"), What, bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("nothing"));
			}
			return bOk;
		};
		if (!Probe(G.TakeOffPlan, G.PlatA.Get(), TEXT("take-off point on A"), OutError) || !Probe(G.Landing, G.PlatB.Get(), TEXT("landing point on B"), OutError))
		{
			return false;
		}
		const FVector Feet = Driver->GetFeetLocation();
		if (FMath::Abs(Feet.Z - G.TopZ) > 1.0)
		{
			OutError = FString::Printf(TEXT("after the pre-roll the feet are at Z %.3f, not on platform A's top %.2f - the driver did not stand on it (scene query late?)"), Feet.Z, G.TopZ);
			return false;
		}
		// Info: the floor under the gap (the seam's GroundLocation over it).
		FHitResult GapHit;
		const FVector GapMid = G.FloorPoint(0.5 * (G.EdgeA + G.EdgeB)) + FVector(0.0, 0.0, G.Cfg.PlatHCm);
		const bool bGap = TRJ::TraceJumpGround(*Actor, *Driver, GapMid, GapMid.Z, G.GroundZ, G.GroundIgnored, GapHit);
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] STAGE step 0: feet %s on A (top %.2f) | ground under the gap's middle: %s"), RL(), *V3(Feet), G.TopZ,
			bGap ? *FString::Printf(TEXT("%s at Z %.3f (z0 %.3f)"), *GetNameSafe(GapHit.GetActor()), GapHit.ImpactPoint.Z, G.GroundZ)
				: TEXT("NO stage ground within the jump's window - the seam falls back to the landing point over the gap"));
		return true;
	}

	static bool TakeOff(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, UAnimInstance* Anim, int32 Step, FStepRec& Rec)
	{
		FRunData& R = G.Runs[G.RunIndex];
		const FVector Feet = Driver->GetFeetLocation();
		R.PlannedTakeOff = G.TakeOffPlan;
		R.TakeOffResidualCm = FVector::Dist2D(Feet, G.TakeOffPlan);
		R.TakeOffSpeedCmS = Driver->GetGroundSpeedCmS();
		FString Error;
		// From the ACTUAL feet (the hand-off rule's residual is <= half a step of travel): no pop at step 1.
		if (!TRJ::PlanGapJump(Feet, G.Landing, R.TakeOffSpeedCmS, G.Cfg.Flight, G.Cfg.LaunchSpeedCmS, G.Dt, TRJ::GGravityCmS2, R.Plan, Error))
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] take-off at step %d: %s"), RL(), Step, *Error);
			return false;
		}
		TRJ::FOwnerConfig OC;
		OC.SeamMode = G.Cfg.Chain == EChain::Montage ? ETheatrePawnModeOverride::Traversing : ETheatrePawnModeOverride::InAir;
		OC.bLandingPulse = G.Cfg.Chain == EChain::Abp;
		OC.bPublishForecast = G.Cfg.Traj == ETraj::Arc;
		OC.ExitSpeedCmS = R.TakeOffSpeedCmS;
		OC.PostLandTravelCm = G.Cfg.AwayCm;
		if (!G.Owner.Begin(*Actor, R.Plan, G.GroundIgnored, OC, Error))
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] take-off at step %d: %s"), RL(), Step, *Error);
			return false;
		}
		R.TakeOffStep = Step;
		R.ClosedFormResidueCm = FVector::Dist(TRJ::FeetAtStep(R.Plan, R.Plan.Steps), G.Landing);
		const TRJ::FJumpPlan& P = R.Plan;
		// Heavy vs light by the value the seam will PUBLISH as LandVelocity (the last step's displacement / dt), against the ABP's own
		// threshold, by magnitude (the sign of GASP's comparison is UNVERIFIED; a landing's Z is negative).
		const double PublishedLandVz = TRJ::SeamVelocityAtStep(P, P.Steps).Z;
		R.bHeavy = G.HeavyThreshold >= 0.0 && FMath::Abs(PublishedLandVz) > G.HeavyThreshold;
		UE_LOG(LogTheatreJumpSpike, Log,
			TEXT("JUMP TAKE-OFF [%s] step %d: feet %s (%.2f cm from the planned take-off %s), speed %.2f cm/s (cruise %.2f) | ARC rule %s: d %.2f cm, dz %+.2f cm, T0 %.4f s -> N %d steps, T %.4f s | Vh %s (%.2f cm/s), Vz %.2f cm/s, g %.0f | apex %.2f cm over the take-off at %.3f s | touchdown Vz %.2f cm/s, published LandVelocity.Z %.2f (%s vs the ABP threshold %s) | landing %s, closed-form residue %.3e cm | seam %s, forecast %s, landing pulse %s"),
			RL(), Step, *V3(Feet), R.TakeOffResidualCm, *V3(G.TakeOffPlan), R.TakeOffSpeedCmS, G.CruiseCmS, TRJ::FlightTimeRuleName(P.Rule), P.DistanceCm, P.DropCm,
			P.FlightSecondsRaw, P.Steps, P.Arc.FlightSeconds, *V3(P.Arc.HorizontalVelocity), P.HorizontalSpeedCmS, P.Arc.VerticalVelocity, P.Arc.GravityCmS2,
			P.ApexOverTakeOffCm, P.ApexSeconds, P.TouchdownVzCmS, PublishedLandVz, R.bHeavy ? TEXT("HEAVY") : TEXT("light"),
			G.HeavyThreshold >= 0.0 ? *FString::Printf(TEXT("%.2f"), G.HeavyThreshold) : TEXT("<unread>"), *V3(G.Landing), R.ClosedFormResidueCm,
			G.Cfg.Chain == EChain::Montage ? TEXT("Traversing (chain=montage)") : TEXT("InAir"), G.Cfg.Traj == ETraj::Arc ? TEXT("ARC") : TEXT("PATH (not told)"),
			OC.bLandingPulse ? *FString::Printf(TEXT("%d fetch(es)"), G.Cfg.LandPulse) : TEXT("off"));
		if (P.ApexOverTakeOffCm > 150.0 || P.HorizontalSpeedCmS > R.TakeOffSpeedCmS * 1.25 + 1.0)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("JUMP TAKE-OFF [%s]: this arc is outside GASP's authored range (apex %.1f cm, horizontal %.1f vs entry %.1f cm/s; GASP's clips assume ~128 cm apex / ~1.02 s flat at Mover's 500 cm/s launch). It still measures J-P1/J-P3/J-P4; read J-P2 with that in mind (flight=launch is the other rule)."),
				RL(), P.ApexOverTakeOffCm, P.HorizontalSpeedCmS, R.TakeOffSpeedCmS);
		}
		Rec.Events += TEXT(" TAKEOFF");
		if (G.Cfg.Chain == EChain::Montage)
		{
			R.StartClip = GetNameSafe(G.StartSeq.Get());
			R.LoopClip = GetNameSafe(G.LoopSeq.Get());
			R.bStartPlayed = PlayChainClip(Anim, G.StartSeq.Get(), 1, Step, TEXT("START")) != nullptr;
			R.StartPlayStep = Step;
			// The loop takes over before the start clip's own blend-out, if the flight outlasts it.
			const double StartLen = G.StartSeq.IsValid() ? G.StartSeq->GetPlayLength() : 0.0;
			const int32 LoopAt = Step + FMath::Max(1, FMath::RoundToInt((StartLen - GChainBlendOutS) / G.Dt));
			R.LoopPlannedStep = LoopAt < Step + P.Steps ? LoopAt : INDEX_NONE;
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] CHAIN plan: start %.3f s long -> loop at step %s, land at step %d (touchdown)"), RL(), StartLen,
				R.LoopPlannedStep != INDEX_NONE ? *FString::FromInt(R.LoopPlannedStep) : TEXT("- (the flight ends first)"), Step + P.Steps);
		}
		EnterPhase(EPhase::Air, Step);
		return true;
	}

	static void Touchdown(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, UAnimInstance* Anim, int32 Step, const TRJ::FStepOut& O, FStepRec& Rec)
	{
		FRunData& R = G.Runs[G.RunIndex];
		R.TouchdownStep = Step;
		R.LandedFeet = Driver->GetFeetLocation();
		R.LandErrCm = FVector::Dist(R.LandedFeet, G.Landing);
		R.ContactSteps = G.Owner.GetContactSteps();
		R.MaxContactCm = G.Owner.GetMaxContactCm();
		R.GroundMisses = G.Owner.GetGroundMisses();
		R.PulseEndStep = G.Cfg.Chain == EChain::Abp ? Step + G.Cfg.LandPulse : INDEX_NONE;
		Rec.Events += TEXT(" TOUCHDOWN");
		if (G.Cfg.Chain == EChain::Montage)
		{
			UAnimSequenceBase* Land = R.bHeavy ? G.LandHeavySeq.Get() : G.LandLightSeq.Get();
			R.LandClip = GetNameSafe(Land);
			R.bLandPlayed = PlayChainClip(Anim, Land, 1, Step, R.bHeavy ? TEXT("LAND (heavy)") : TEXT("LAND (light)")) != nullptr;
			R.LandPlayStep = Step;
		}
		// Walk on along the leg from the landing (the driver has the root back, its walk velocity kept).
		const FVector From = R.LandedFeet;
		FString Error;
		if (!RequestPolylineMove(Actor, TArray<FVector>{ From, G.AwayEnd }, Error))
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] walk-on after the touchdown: %s"), RL(), *Error);
			return;
		}
		G.PathGoal = G.AwayEnd;
		ApplyGoalApproach(Actor, Driver, G.PathGoal);
		UE_LOG(LogTheatreJumpSpike, Log,
			TEXT("JUMP TOUCHDOWN [%s] step %d (k %d = N): feet %s vs planned %s -> %.6f cm | seam velocity at touchdown %s (LandVelocity), contact-guard steps %d (max %.4f cm), jump-trace ground misses %d | seam now %s (JustLanded %d) | driver tick ON (walk velocity kept: planar %s), walk on %.0f cm to %s"),
			RL(), Step, O.K, *V3(R.LandedFeet), *V3(G.Landing), R.LandErrCm, *V3(O.SeamVelocity), R.ContactSteps, R.MaxContactCm, R.GroundMisses,
			*ModeOf(*Actor), Actor->GetAnimJustLanded() ? 1 : 0, *V3(Driver->GetPlanarVelocity()), G.Cfg.AwayCm, *V3(G.AwayEnd));
		EnterPhase(EPhase::WalkOn, Step);
	}

	static void OnPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
	{
		if (!G.bActive || G.bPendingSpawn || G.bRunDone || !G.PendingAbort.IsEmpty() || World != G.World.Get())
		{
			return;
		}
		ATheatreCharacterProxy* Actor = G.Actor.Get();
		USkeletalMeshComponent* Skel = Actor ? Actor->GetSimMesh() : nullptr;
		USkeletalMeshComponent* Meas = Actor ? Actor->GetVisibleMesh() : nullptr;
		UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
		UTheatrePathFollowingComponent* PathFollow = Actor ? Actor->GetComponentByClass<UTheatrePathFollowingComponent>() : nullptr;
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (!Skel || !Meas || !Driver || !PathFollow || !Anim)
		{
			G.PendingAbort = TEXT("the proxy (or its mesh / driver / path following / anim instance) went away mid-run");
			return;
		}
		G.LastTickWall = FPlatformTime::Seconds();
		FRunData& R = G.Runs[G.RunIndex];
		if (!R.OffDt.Account(DeltaSeconds))
		{
			G.PendingAbort = FString::Printf(TEXT("off-dt world tick %d (run %s): delta %.6fs != fixed %.6fs"), G.WorldTicks, RL(), DeltaSeconds, G.Dt);
			return;
		}
		const int32 Tick = G.WorldTicks++;
		const int32 Step = Tick - (G.PreRollSteps - 1);

		// Nothing else drains ExtractedRootMotion on this pawn (chain=montage's clips extract it): drained and DISCARDED every tick.
		const FRootMotionMovementParams Rm = Anim->ConsumeExtractedRootMotion(1.0f);
		if (Rm.bHasRootMotion)
		{
			++R.DrainedSteps;
			R.DrainedCm += Rm.GetRootMotionTransform().GetTranslation().Size();
		}
		if (Step < 0)
		{
			return; // pre-roll: standing on A, not recorded
		}
		if (Step == 0)
		{
			FString Error;
			if (!VerifyStage(Actor, Driver, Error))
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] %s. Nothing measured."), RL(), *Error);
				return;
			}
			if (Actor->HasDualRig())
			{
				Actor->ProbeVisibleRetarget(*FString::Printf(TEXT("jumpspike run %s step 0"), RL())); // logs RIG STEP0; a fail only affects the pelvis / feet columns
			}
		}

		FStepRec Rec;
		Rec.Step = Step;
		Rec.T = Step * G.Dt;
		Rec.Phase = G.Phase;

		// ---- J-P1: what this world tick's ABP fetch read vs what the seam held after the previous step.
		CheckReadBack(Anim, Step, Rec);

		// ---- PHASE LOGIC (the owner moves the body here; the ABP sees it next world tick).
		const double PhaseSeconds = (Step - G.PhaseStartStep) * G.Dt;
		if (PhaseSeconds > GPhaseCapSeconds || Step * G.Dt > GMaxSimSeconds)
		{
			G.PendingAbort = FString::Printf(TEXT("phase %s exceeded its cap (%.1fs in phase, %.1fs sim)"), PhaseName(G.Phase), PhaseSeconds, Step * G.Dt);
			return;
		}
		if (R.PulseEndStep != INDEX_NONE && Step == R.PulseEndStep)
		{
			G.Owner.EndLandingPulse();
			Rec.Events += TEXT(" PULSE_END");
		}
		switch (G.Phase)
		{
		case EPhase::PreRoll:
			if (Step == 0)
			{
				FString Error;
				if (!RequestPolylineMove(Actor, TArray<FVector>{ Driver->GetFeetLocation(), G.WalkGoal }, Error))
				{
					G.PendingAbort = Error;
					return;
				}
				EnterPhase(EPhase::Walk, Step);
			}
			break;
		case EPhase::Walk:
		{
			const double Remaining = FVector::Dist2D(Driver->GetFeetLocation(), G.TakeOffPlan);
			if (TRM::ReachedHandOff(Remaining, 0.0, Driver->GetGroundSpeedCmS(), G.Dt))
			{
				if (!TakeOff(Actor, Driver, Anim, Step, Rec))
				{
					return;
				}
			}
			else if (PathFollow->GetStatus() != EPathFollowingStatus::Moving && Step > G.PhaseStartStep)
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] the walk ended %.2f cm short of the take-off point"), RL(), Remaining);
				return;
			}
			break;
		}
		case EPhase::Air:
		{
			TRJ::FStepOut O;
			if (!G.Owner.Step(O))
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] the jump owner refused step %d"), RL(), Step);
				return;
			}
			Rec.K = O.K;
			Rec.ContactCm = O.ContactCm;
			Rec.bGroundHit = O.bGroundHit;
			if (O.ContactCm > TRJ::GContactToleranceCm)
			{
				Rec.Events += FString::Printf(TEXT(" CONTACT:%.3fcm"), O.ContactCm);
			}
			if (G.Cfg.Chain == EChain::Montage && Step == R.LoopPlannedStep && !O.bTouchdown)
			{
				R.bLoopPlayed = PlayChainClip(Anim, G.LoopSeq.Get(), 100, Step, TEXT("LOOP")) != nullptr;
				R.LoopPlayStep = Step;
			}
			if (O.bTouchdown)
			{
				Touchdown(Actor, Driver, Anim, Step, O, Rec);
				if (!G.PendingAbort.IsEmpty())
				{
					return;
				}
			}
			break;
		}
		case EPhase::WalkOn:
			ApplyGoalApproach(Actor, Driver, G.PathGoal);
			if (PathFollow->GetStatus() != EPathFollowingStatus::Moving && Step > G.PhaseStartStep)
			{
				EnterPhase(EPhase::Stand, Step);
			}
			break;
		case EPhase::Stand:
			ApplyGoalApproach(Actor, Driver, G.PathGoal);
			G.StillSteps = Driver->GetGroundSpeedCmS() < GSettleSpeedCmS ? G.StillSteps + 1 : 0;
			if (G.StillSteps >= G.StandSteps)
			{
				EnterPhase(EPhase::Done, Step);
			}
			break;
		case EPhase::Done:
			break;
		}

		// ---- What the NEXT world tick's fetch must read.
		SnapshotSeam(*Actor);

		// ---- RECORD (after the move: the pose of step n on the root of step n).
		Rec.Actor = Actor->GetActorLocation();
		Rec.Feet = Driver->GetFeetLocation();
		if (Rec.K != INDEX_NONE || (R.TakeOffStep == Step))
		{
			Rec.K = Rec.K != INDEX_NONE ? Rec.K : 0;
			Rec.bPlan = true;
			Rec.Plan = TRJ::FeetAtStep(R.Plan, Rec.K);
		}
		Rec.SeamMode = G.Expected.Mode;
		Rec.SeamVel = G.Expected.Velocity;
		Rec.SeamGround = G.Expected.Ground;
		Rec.bJustLanded = G.Expected.bJustLanded;
		Rec.LandVel = G.Expected.LandVelocity;
		Rec.Mm = ReadMotionMatching(*Skel);
		if (const UAnimMontage* M = Anim->GetCurrentActiveMontage())
		{
			Rec.Montage = M->GetName();
			Rec.MontagePos = Anim->Montage_GetPosition(M);
		}
		Rec.Speed = Driver->GetGroundSpeedCmS();
		Rec.Pelvis = Meas->GetSocketLocation(FName(TEXT("pelvis")));
		Rec.FootL = Meas->GetSocketLocation(FName(TEXT("foot_l")));
		Rec.FootR = Meas->GetSocketLocation(FName(TEXT("foot_r")));
		if (Rec.Mm.Anim != G.LastMmAnim)
		{
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("  [%s] MM PICK step %d (%s%s): %s @ %.3f in %s (cost %.3f) from %s w %.3f%s"), RL(), Step, PhaseName(Rec.Phase),
				Rec.K != INDEX_NONE ? *FString::Printf(TEXT(" k %d"), Rec.K) : TEXT(""), *Rec.Mm.Anim, Rec.Mm.Time, *Rec.Mm.Db, Rec.Mm.Cost, *Rec.Mm.Node, Rec.Mm.Weight,
				Rec.Mm.Nodes > 1 ? *FString::Printf(TEXT(" | all nodes:%s"), *Rec.Mm.AllNodes) : TEXT(""));
			G.LastMmAnim = Rec.Mm.Anim;
		}
		UE_LOG(LogTheatreJumpSpike, Verbose, TEXT("  [%s] s=%d t=%.4f %s k=%d feet=%s seam=%s v=%s JL=%d | ABP mode=%s JL=%d LVz=%.3f %s | MM %s (%s)%s"),
			RL(), Step, Rec.T, PhaseName(Rec.Phase), Rec.K, *V3(Rec.Feet), *Rec.SeamMode, *V3(Rec.SeamVel), Rec.bJustLanded ? 1 : 0,
			*Rec.Abp.Mode, Rec.Abp.bJustLanded ? 1 : 0, Rec.Abp.LandVelocity.Z, Rec.bAbpChecked ? (Rec.bAbpOk ? TEXT("ok") : TEXT("MISMATCH")) : TEXT("-"),
			*Rec.Mm.Anim, *Rec.Mm.Db, *Rec.Events);
		R.Steps.Add(MoveTemp(Rec));
		if (G.Phase == EPhase::Done)
		{
			R.WallSeconds = FPlatformTime::Seconds() - G.RunWallStart;
			R.bOk = true;
			G.bRunDone = true;
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Core ticker: platforms, spawn gate, run hand-over, timeouts, abort
	// -----------------------------------------------------------------------------------------------------------------

	static bool OnCoreTick(float /*DeltaTime*/)
	{
		if (!G.bActive)
		{
			return false;
		}
		const double Now = FPlatformTime::Seconds();
		if (!G.PendingAbort.IsEmpty())
		{
			Finish(G.PendingAbort, false);
			return false;
		}
		if (Now - G.StartWall > 600.0)
		{
			Finish(TEXT("wall timeout (600 s)"), false);
			return false;
		}
		if (G.bPendingSpawn)
		{
			if (!G.bPlatformsUp)
			{
				if (!SpawnPlatforms())
				{
					Finish(G.PendingAbort, false);
					return false;
				}
				return true;
			}
			if (++G.PlatformFrames <= GPlatformSettleFrames)
			{
				return true;
			}
			if (!IsCurrentFrameOnFixedStep(G.Dt))
			{
				if (++G.SpawnWaitFrames > GSpawnGateMaxFrames)
				{
					Finish(FString::Printf(TEXT("the engine loop never picked the fixed step up in %d frames (delta %.6fs)"), GSpawnGateMaxFrames, FApp::GetDeltaTime()), false);
					return false;
				}
				return true;
			}
			G.bPendingSpawn = false;
			if (!SpawnRun())
			{
				Finish(G.PendingAbort, false);
				return false;
			}
			return true;
		}
		if (Now - G.LastTickWall > GStallWallSeconds)
		{
			Finish(FString::Printf(TEXT("no world tick for %.0f s - is the editor world ticking (minimised / throttled)?"), GStallWallSeconds), false);
			return false;
		}
		if (!G.bRunDone)
		{
			return true;
		}
		const FRunData& R = G.Runs[G.RunIndex];
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  run %s complete: %d steps (%.2fs sim) in %.2fs wall; off-dt %d; root motion drained + discarded on %d steps (%.3f cm)"),
			RL(), R.Steps.Num(), R.Steps.Num() * G.Dt, R.WallSeconds, R.OffDt.Count, R.DrainedSteps, R.DrainedCm);
		DestroyRunActors();
		if (G.RunIndex + 1 < G.Cfg.Runs)
		{
			G.RunIndex = 1;
			G.bRunDone = false;
			G.bPendingSpawn = true; // platforms again, then the same fixed-step gate
			G.SpawnWaitFrames = 0;
			return true;
		}
		Finish(TEXT("all runs complete"), true);
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Report
	// -----------------------------------------------------------------------------------------------------------------

	static void WriteCsv(int32 RunIdx)
	{
		const FRunData& R = G.Runs[RunIdx];
		FString Csv = TEXT("run,step,t,phase,k,actor_x,actor_y,actor_z,feet_x,feet_y,feet_z,plan_x,plan_y,plan_z,plan_err_cm,seam_mode,seam_vx,seam_vy,seam_vz,seam_ground_z,jump_ground_hit,contact_cm,seam_just_landed,seam_land_vz,abp_mode,abp_vz,abp_just_landed,abp_land_vz,abp_checked,abp_ok,mm_anim,mm_db,mm_time,mm_cost,montage,montage_pos,speed,pelvis_z,foot_l_z,foot_r_z,events\n");
		for (const FStepRec& S : R.Steps)
		{
			Csv += FString::Printf(TEXT("%s,%d,%.5f,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,"), RunIdx == 0 ? TEXT("A") : TEXT("B"), S.Step, S.T, PhaseName(S.Phase), S.K,
				S.Actor.X, S.Actor.Y, S.Actor.Z, S.Feet.X, S.Feet.Y, S.Feet.Z);
			Csv += S.bPlan ? FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,"), S.Plan.X, S.Plan.Y, S.Plan.Z, FVector::Dist(S.Plan, S.Feet)) : FString(TEXT("nan,nan,nan,nan,"));
			Csv += FString::Printf(TEXT("%s,%.4f,%.4f,%.4f,%.4f,%d,%.4f,%d,%.4f,"), *S.SeamMode, S.SeamVel.X, S.SeamVel.Y, S.SeamVel.Z, S.SeamGround.Z, S.bGroundHit ? 1 : 0, S.ContactCm,
				S.bJustLanded ? 1 : 0, S.LandVel.Z);
			Csv += FString::Printf(TEXT("%s,%.4f,%d,%.4f,%d,%d,"), *CsvSafe(S.Abp.Mode), S.Abp.Velocity.Z, S.Abp.bJustLanded ? 1 : 0, S.Abp.LandVelocity.Z, S.bAbpChecked ? 1 : 0, S.bAbpOk ? 1 : 0);
			Csv += FString::Printf(TEXT("%s,%s,%.4f,%.4f,%s,%.4f,%.3f,%.4f,%.4f,%.4f,%s\n"), *CsvSafe(S.Mm.Anim), *CsvSafe(S.Mm.Db), S.Mm.Time, S.Mm.Cost, *CsvSafe(S.Montage), S.MontagePos,
				S.Speed, S.Pelvis.Z, S.FootL.Z, S.FootR.Z, *CsvSafe(S.Events));
		}
		const FString Path = FPaths::Combine(SpikeDir(), FString::Printf(TEXT("jumpspike-%s-%s-%s-%s-%s-%s.csv"), GaitName(G.Cfg.GaitIndex),
			G.Cfg.Chain == EChain::Montage ? TEXT("montage") : TEXT("abp"), G.Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"),
			TRJ::FlightTimeRuleName(G.Cfg.Flight), RunIdx == 0 ? TEXT("A") : TEXT("B"), *G.Stamp));
		const bool bOk = FFileHelper::SaveStringToFile(Csv, *Path);
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  per-step csv (run %s) -> %s%s"), RunIdx == 0 ? TEXT("A") : TEXT("B"), *Path, bOk ? TEXT("") : TEXT("  [WRITE FAILED]"));
	}

	/** J-P1 for one run. */
	static bool ReportSeam(const FRunData& R, const TCHAR* L)
	{
		const bool bAbp = G.Cfg.Chain == EChain::Abp;
		const bool bPass = R.Checked > 0 && R.ModeMis == 0 && R.JustLandedMis == 0 && R.LandVelMis == 0 && (!bAbp || (R.AirFetches > 0 && R.PulseFetches > 0));
		UE_LOG(LogTheatreJumpSpike, Log,
			TEXT("J-P1 [%s] seam read-back: %d steps checked | airborne fetches %d (expected %s; read back on %d) | landing-pulse fetches %d (JustLanded + LandVelocity.Z read back on %d) | mismatches: MovementMode %d, JustLanded %d, LandVelocity.Z %d (info: Velocity %d, GroundLocation %d)%s -> %s"),
			L, R.Checked, R.AirFetches, bAbp ? TEXT("InAir") : TEXT("Traversing (chain=montage)"), R.AirOk, R.PulseFetches, R.PulseOk, R.ModeMis, R.JustLandedMis, R.LandVelMis,
			R.VelMis, R.GroundMis, R.FirstMisStep != INDEX_NONE ? *FString::Printf(TEXT(" | first: %s"), *R.FirstMisText) : TEXT(""), bPass ? TEXT("PASS") : TEXT("FAIL"));
		if (!bPass && bAbp)
		{
			if (R.AirFetches > 0 && R.AirOk < R.AirFetches)
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("J-P1 [%s] FAIL: the ABP read MovementMode '%s' while the seam said InAir -> BP_TheatreCharacter's Get_PropertiesForAnimation has no InAir branch yet. MAKE THE BLUEPRINT EDIT FIRST (.crew/design/90a-jump-blueprint-pin-sheet.md, section 2 A). J-P2 below is NOT JUDGED."),
					L, *R.AirModeRead);
			}
			if (R.JustLandedMis > 0)
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("J-P1 [%s] FAIL: Just Landed did not read back -> the Make S_CharacterPropertiesForAnimation 'Just Landed' pin is not wired to Get Anim Just Landed. MAKE THE BLUEPRINT EDIT FIRST (doc 90a section 2 B)."), L);
			}
			if (R.LandVelMis > 0)
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("J-P1 [%s] FAIL: Land Velocity did not read back -> the 'Land Velocity' pin is not wired to Get Anim Land Velocity. MAKE THE BLUEPRINT EDIT FIRST (doc 90a section 2 C)."), L);
			}
			if (R.Checked == 0 || R.AirFetches == 0 || R.PulseFetches == 0)
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("J-P1 [%s] FAIL: nothing to judge (checked %d, airborne fetches %d, pulse fetches %d) - the run did not reach the jump / landing."), L, R.Checked, R.AirFetches, R.PulseFetches);
			}
		}
		return bPass;
	}

	/** J-P2 for one run (chain=abp: the MM picks; chain=montage: the clips played at the planned steps). Returns the reader self-test
	 *  (both chains: the pre-jump walk is the ABP's in both). */
	static bool ReportSelection(const FRunData& R, const TCHAR* L, bool bSeamPass)
	{
		const bool bReader = ReaderSelfTest(R, L);
		if (G.Cfg.Chain == EChain::Montage)
		{
			const bool bLoopOk = R.LoopPlannedStep == INDEX_NONE || (R.bLoopPlayed && R.LoopPlayStep == R.LoopPlannedStep);
			const bool bPass = R.bStartPlayed && R.StartPlayStep == R.TakeOffStep && bLoopOk && R.bLandPlayed && R.LandPlayStep == R.TouchdownStep;
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P2 [%s] chain=montage: START %s at step %d (take-off %d) %s | LOOP %s %s | LAND %s at step %d (touchdown %d) %s -> %s"),
				L, *R.StartClip, R.StartPlayStep, R.TakeOffStep, R.bStartPlayed ? TEXT("played") : TEXT("REFUSED"),
				*R.LoopClip, R.LoopPlannedStep == INDEX_NONE ? TEXT("not needed (the flight ends inside the start clip)") : *FString::Printf(TEXT("at step %d (planned %d) %s"), R.LoopPlayStep, R.LoopPlannedStep, R.bLoopPlayed ? TEXT("played") : TEXT("REFUSED")),
				*R.LandClip, R.LandPlayStep, R.TouchdownStep, R.bLandPlayed ? TEXT("played") : TEXT("REFUSED"), bPass ? TEXT("PASS") : TEXT("FAIL"));
			return bReader;
		}
		// The pick sequence around the jump.
		int32 StartStep = INDEX_NONE, LoopStep = INDEX_NONE, LandStep = INDEX_NONE, LocoStep = INDEX_NONE;
		FString StartAnim, LoopAnim, LandAnim, LocoAnim, StartDb, LandDb, Seq;
		FString Prev;
		bool bNodes = false;
		for (const FStepRec& S : R.Steps)
		{
			bNodes |= S.Mm.Nodes > 0;
			if (S.Mm.Anim != Prev && R.TakeOffStep != INDEX_NONE && S.Step >= R.TakeOffStep - 1)
			{
				Seq += FString::Printf(TEXT(" %d:%s(%s)"), S.Step, *S.Mm.Anim, *S.Mm.Db);
			}
			Prev = S.Mm.Anim;
			if (R.TakeOffStep == INDEX_NONE)
			{
				continue;
			}
			if (StartStep == INDEX_NONE && S.Step > R.TakeOffStep && S.Step <= R.TakeOffStep + GSelectionWindowSteps && IsJumpStart(S.Mm.Anim))
			{
				StartStep = S.Step; StartAnim = S.Mm.Anim; StartDb = S.Mm.Db;
			}
			if (LoopStep == INDEX_NONE && S.Step > R.TakeOffStep && (R.TouchdownStep == INDEX_NONE || S.Step <= R.TouchdownStep) && IsJumpLoop(S.Mm.Anim))
			{
				LoopStep = S.Step; LoopAnim = S.Mm.Anim;
			}
			if (LandStep == INDEX_NONE && R.TouchdownStep != INDEX_NONE && S.Step > R.TouchdownStep && S.Step <= R.TouchdownStep + GSelectionWindowSteps && IsJumpLand(S.Mm.Anim))
			{
				LandStep = S.Step; LandAnim = S.Mm.Anim; LandDb = S.Mm.Db;
			}
			if (LocoStep == INDEX_NONE && LandStep != INDEX_NONE && S.Step > LandStep && !IsJumpAny(S.Mm.Anim) && S.Mm.Anim != TEXT("None"))
			{
				LocoStep = S.Step; LocoAnim = S.Mm.Anim;
			}
		}
		const bool bPass = bNodes && StartStep != INDEX_NONE && LandStep != INDEX_NONE && LocoStep != INDEX_NONE && StartStep < LandStep;
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P2 [%s] chain=abp traj=%s: start %s | fall-loop %s | land %s | locomotion after %s -> %s%s"),
			L, G.Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"),
			StartStep != INDEX_NONE ? *FString::Printf(TEXT("%s from %s at step %d (take-off %d, window %d)"), *StartAnim, *StartDb, StartStep, R.TakeOffStep, GSelectionWindowSteps) : *FString::Printf(TEXT("NONE within %d steps of take-off %d"), GSelectionWindowSteps, R.TakeOffStep),
			LoopStep != INDEX_NONE ? *FString::Printf(TEXT("%s at step %d"), *LoopAnim, LoopStep) : TEXT("none (info only)"),
			LandStep != INDEX_NONE ? *FString::Printf(TEXT("%s from %s at step %d (touchdown %d)"), *LandAnim, *LandDb, LandStep, R.TouchdownStep) : *FString::Printf(TEXT("NONE within %d steps of touchdown %d"), GSelectionWindowSteps, R.TouchdownStep),
			LocoStep != INDEX_NONE ? *FString::Printf(TEXT("%s at step %d"), *LocoAnim, LocoStep) : TEXT("none"),
			!bReader ? TEXT("FAIL (the reader self-test saw no pick during the pre-jump walk - unjudgeable)")
				: (!bSeamPass ? TEXT("NOT JUDGED (J-P1 failed: the ABP was not told it is in the air)") : (bPass ? TEXT("PASS") : TEXT("FAIL"))),
			!bNodes ? TEXT(" | no motion-matching / blend-stack node was readable") : TEXT(""));
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P2 [%s] picks from take-off - 1 on:%s"), L, Seq.IsEmpty() ? TEXT(" <none>") : *Seq);
		if (bReader && bSeamPass && !bPass && G.Cfg.Traj == ETraj::Arc)
		{
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P2 [%s] next (doc 90 §5.2): rerun with traj=path to see whether the forecast decides it, then chain=montage (the fallback) before calling the ABP unusable."), L);
		}
		return bReader;
	}

	/** The arc's root per k for a run (k = 0 at the take-off step). */
	static TMap<int32, FVector> ArcRoots(const FRunData& R)
	{
		TMap<int32, FVector> Out;
		for (const FStepRec& S : R.Steps)
		{
			if (S.bPlan && S.K != INDEX_NONE)
			{
				Out.Add(S.K, S.Actor);
			}
		}
		return Out;
	}

	static FString ConfigKey()
	{
		return FString::Printf(TEXT("x0=%s dir=%s gait=%s gap=%.2f plath=%.2f platd=%.2f platw=%.2f away=%.2f chain=%s traj=%s flight=%s launch=%.2f landpulse=%d"),
			*V3(G.Cfg.FloorStart), *V3(G.LegDir), GaitName(G.Cfg.GaitIndex), G.Cfg.GapCm, G.Cfg.PlatHCm, G.Cfg.PlatDCm, G.Cfg.PlatWCm, G.Cfg.AwayCm,
			G.Cfg.Chain == EChain::Montage ? TEXT("montage") : TEXT("abp"), G.Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"), TRJ::FlightTimeRuleName(G.Cfg.Flight),
			G.Cfg.LaunchSpeedCmS, G.Cfg.LandPulse);
	}

	static FString DeterminismPath(const FString& Key)
	{
		return FPaths::Combine(SpikeDir(), FString::Printf(TEXT("jumpspike-determinism-%08x.txt"), GetTypeHash(Key)));
	}

	/** J-P3: run A vs run B, and run A vs the previous launch (same configuration). Writes this launch's run A for the next. */
	static bool ReportDeterminism()
	{
		const FRunData& A = G.Runs[0];
		const TMap<int32, FVector> RootsA = ArcRoots(A);
		bool bPass = RootsA.Num() > 0;
		bool bJudged = false;
		if (G.Cfg.Runs >= 2)
		{
			const FRunData& B = G.Runs[1];
			const TMap<int32, FVector> RootsB = ArcRoots(B);
			double MaxArc = 0.0, MaxAll = 0.0;
			int32 MaxK = INDEX_NONE, Common = 0;
			for (const TPair<int32, FVector>& P : RootsA)
			{
				if (const FVector* Q = RootsB.Find(P.Key))
				{
					const double D = FVector::Dist(P.Value, *Q);
					if (D > MaxArc) { MaxArc = D; MaxK = P.Key; }
					++Common;
				}
			}
			const int32 NAll = FMath::Min(A.Steps.Num(), B.Steps.Num());
			for (int32 I = 0; I < NAll; ++I)
			{
				MaxAll = FMath::Max(MaxAll, FVector::Dist(A.Steps[I].Actor, B.Steps[I].Actor));
			}
			const bool bSame = RootsA.Num() == RootsB.Num() && Common == RootsA.Num() && A.TakeOffStep == B.TakeOffStep && A.Plan.Steps == B.Plan.Steps;
			const bool bOk = bSame && MaxArc <= GDeterminismCm;
			bPass &= bOk;
			bJudged = true;
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P3 arc A vs B (one launch): %d arc steps (A take-off %d N %d | B take-off %d N %d), max root diff %.6f cm at k %d (<= %.3f) | whole run %d steps, max %.6f cm (info) -> %s"),
				Common, A.TakeOffStep, A.Plan.Steps, B.TakeOffStep, B.Plan.Steps, MaxArc, MaxK, GDeterminismCm, NAll, MaxAll, bOk ? TEXT("PASS") : TEXT("FAIL"));
		}

		const FString Key = ConfigKey();
		const FString Path = DeterminismPath(Key);
		FString Prev;
		if (FFileHelper::LoadFileToString(Prev, *Path))
		{
			TArray<FString> Lines;
			Prev.ParseIntoArrayLines(Lines);
			FString PrevKey, PrevStamp;
			TMap<int32, FVector> RootsP;
			for (const FString& Line : Lines)
			{
				FString K, V;
				if (Line.Split(TEXT("="), &K, &V))
				{
					if (K == TEXT("key")) { PrevKey = V; }
					else if (K == TEXT("stamp")) { PrevStamp = V; }
					continue;
				}
				TArray<FString> F;
				Line.ParseIntoArray(F, TEXT(","));
				if (F.Num() == 4)
				{
					RootsP.Add(FCString::Atoi(*F[0]), FVector(FCString::Atod(*F[1]), FCString::Atod(*F[2]), FCString::Atod(*F[3])));
				}
			}
			if (PrevKey != Key)
			{
				UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P3 arc vs previous launch %s: NOT compared - different configuration."), *PrevStamp);
			}
			else
			{
				double MaxD = 0.0;
				int32 MaxK = INDEX_NONE, Common = 0;
				for (const TPair<int32, FVector>& P : RootsA)
				{
					if (const FVector* Q = RootsP.Find(P.Key))
					{
						const double D = FVector::Dist(P.Value, *Q);
						if (D > MaxD) { MaxD = D; MaxK = P.Key; }
						++Common;
					}
				}
				const bool bOk = Common == RootsA.Num() && Common == RootsP.Num() && MaxD <= GDeterminismCm;
				bPass &= bOk;
				bJudged = true;
				UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P3 arc run A vs previous launch %s: %d arc steps in common (this %d, previous %d), max root diff %.6f cm at k %d (<= %.3f; the file keeps 6 decimals) -> %s"),
					*PrevStamp, Common, RootsA.Num(), RootsP.Num(), MaxD, MaxK, GDeterminismCm, bOk ? TEXT("PASS") : TEXT("FAIL"));
			}
		}
		else
		{
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P3 arc vs previous launch: no previous launch of this configuration (%s) - restart the editor and run the same block again for the cross-launch half."), *Path);
		}
		FString Out = FString::Printf(TEXT("key=%s\nstamp=%s\n"), *Key, *G.Stamp);
		TArray<int32> Ks;
		RootsA.GetKeys(Ks);
		Ks.Sort();
		for (int32 K : Ks)
		{
			const FVector& V = RootsA[K];
			Out += FString::Printf(TEXT("%d,%.6f,%.6f,%.6f\n"), K, V.X, V.Y, V.Z);
		}
		if (RootsA.Num() > 0)
		{
			FFileHelper::SaveStringToFile(Out, *Path);
		}
		return bPass && bJudged;
	}

	static void Report()
	{
		bool bP1All = true, bP4All = true, bReaderAll = true;
		for (int32 I = 0; I < G.Cfg.Runs; ++I)
		{
			WriteCsv(I);
		}
		for (int32 I = 0; I < G.Cfg.Runs; ++I)
		{
			const FRunData& R = G.Runs[I];
			const TCHAR* L = I == 0 ? TEXT("A") : TEXT("B");
			const bool bSeam = ReportSeam(R, L);
			bP1All &= bSeam;
			bReaderAll &= ReportSelection(R, L, bSeam || G.Cfg.Chain == EChain::Montage);
			const bool bP4 = R.TouchdownStep != INDEX_NONE && R.LandErrCm >= 0.0 && R.LandErrCm <= GLandingGateCm && R.ContactSteps == 0;
			bP4All &= bP4;
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P4 [%s] landing: feet at step N %s vs planned %s -> %.6f cm (<= %.1f; closed-form residue %.3e cm) | contact-guard steps %d (max %.4f cm; must be 0) | jump-trace ground misses %d (info) -> %s"),
				L, *V3(R.LandedFeet), *V3(G.Landing), R.LandErrCm, GLandingGateCm, R.ClosedFormResidueCm, R.ContactSteps, R.MaxContactCm, R.GroundMisses, bP4 ? TEXT("PASS") : TEXT("FAIL"));
		}
		const bool bP3 = ReportDeterminism();
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("J-P5 no regression: LEAD-RUN, not measured here - the GenAnim gate md5 a0384c7a and a no-traversal Route bake (byte-identical)."));
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("=== JumpSpike END gait=%s chain=%s traj=%s flight=%s runs=%d | J-P1 %s | J-P2 see above | J-P3 %s | J-P4 %s | MM READER %s ==="),
			GaitName(G.Cfg.GaitIndex), G.Cfg.Chain == EChain::Montage ? TEXT("montage") : TEXT("abp"), G.Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"),
			TRJ::FlightTimeRuleName(G.Cfg.Flight), G.Cfg.Runs, bP1All ? TEXT("PASS") : TEXT("FAIL"), bP3 ? TEXT("PASS") : TEXT("FAIL / not judged"), bP4All ? TEXT("PASS") : TEXT("FAIL"),
			bReaderAll ? TEXT("PASS (saw the pre-jump walk)") : TEXT("FAIL - BLIND, J-P2 UNJUDGEABLE (see the J-P2 READER errors)"));
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Command
	// -----------------------------------------------------------------------------------------------------------------

	static UAnimSequenceBase* LoadJumpClip(const FString& Name)
	{
		return LoadObject<UAnimSequenceBase>(nullptr, *FString::Printf(TEXT("%s%s.%s"), GJumpDir, *Name, *Name));
	}

	static void Start(const TArray<FString>& Args)
	{
		static const TCHAR* Usage = TEXT("Usage: Theatre.GenAnim.JumpSpike x0 y0 z0 x1 y1 z1 [gait=walk|run] [gap=150] [plath=60] [platd=300] [platw=150] [away=150] "
			"[traj=arc|path] [chain=abp|montage] [runs=2] [landpulse=1] [flight=momentum|launch] [launch=500]   (x0 y0 z0 = the FLOOR under the start; x1 = direction only)");
		if (G.bActive)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("JumpSpike already running - Theatre.GenAnim.JumpSpike.Cancel stops it."));
			return;
		}
		if (FFixedStepClock::IsAnyEngaged())
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("FApp fixed step is owned by another run (a bake or a spike) - not starting."));
			return;
		}
		if (Args.Num() < 6)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("%s"), Usage);
			return;
		}
		FConfig Cfg;
		Cfg.FloorStart = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		Cfg.DirPoint = FVector(FCString::Atod(*Args[3]), FCString::Atod(*Args[4]), FCString::Atod(*Args[5]));
		for (int32 I = 6; I < Args.Num(); ++I)
		{
			FString Key, Value;
			if (!Args[I].Split(TEXT("="), &Key, &Value))
			{
				UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Bad option '%s'. %s"), *Args[I], Usage);
				return;
			}
			Key = Key.ToLower();
			if (Key == TEXT("gait"))
			{
				if (Value.Equals(TEXT("walk"), ESearchCase::IgnoreCase))     { Cfg.GaitIndex = 0; }
				else if (Value.Equals(TEXT("run"), ESearchCase::IgnoreCase)) { Cfg.GaitIndex = 1; }
				else { UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Unknown gait '%s' (walk|run). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("gap"))       { Cfg.GapCm = FMath::Max(10.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("plath"))     { Cfg.PlatHCm = FMath::Max(5.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("platd"))     { Cfg.PlatDCm = FMath::Max(100.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("platw"))     { Cfg.PlatWCm = FMath::Max(80.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("away"))      { Cfg.AwayCm = FMath::Max(10.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("runs"))      { Cfg.Runs = FMath::Clamp(FCString::Atoi(*Value), 1, 2); }
			else if (Key == TEXT("landpulse")) { Cfg.LandPulse = FMath::Clamp(FCString::Atoi(*Value), 1, 72); }
			else if (Key == TEXT("launch"))    { Cfg.LaunchSpeedCmS = FMath::Max(1.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("traj"))
			{
				if (Value.Equals(TEXT("arc"), ESearchCase::IgnoreCase))       { Cfg.Traj = ETraj::Arc; }
				else if (Value.Equals(TEXT("path"), ESearchCase::IgnoreCase)) { Cfg.Traj = ETraj::Path; }
				else { UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Unknown traj '%s' (arc|path). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("chain"))
			{
				if (Value.Equals(TEXT("abp"), ESearchCase::IgnoreCase))          { Cfg.Chain = EChain::Abp; }
				else if (Value.Equals(TEXT("montage"), ESearchCase::IgnoreCase)) { Cfg.Chain = EChain::Montage; }
				else { UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Unknown chain '%s' (abp|montage). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("flight"))
			{
				if (Value.Equals(TEXT("momentum"), ESearchCase::IgnoreCase))    { Cfg.Flight = TRJ::EFlightTimeRule::Momentum; }
				else if (Value.Equals(TEXT("launch"), ESearchCase::IgnoreCase)) { Cfg.Flight = TRJ::EFlightTimeRule::LaunchSpeed; }
				else { UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Unknown flight '%s' (momentum|launch). %s"), *Value, Usage); return; }
			}
			else { UE_LOG(LogTheatreJumpSpike, Warning, TEXT("Unknown option '%s'. %s"), *Key, Usage); return; }
		}
		const FVector Dir = (Cfg.DirPoint - Cfg.FloorStart).GetSafeNormal2D();
		if (Dir.IsNearlyZero())
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("x1 gives no horizontal direction from x0. %s"), Usage);
			return;
		}
		// The layout along the leg (see GBackMarginCm ...).
		const double EdgeA = Cfg.PlatDCm - GBackMarginCm;
		const double EdgeB = EdgeA + Cfg.GapCm;
		const double AwayEndAlong = EdgeB + GLandInsetCm + Cfg.AwayCm;
		if (AwayEndAlong > EdgeB + Cfg.PlatDCm - GEdgeMarginCm)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("away=%.0f leaves platform B: the walk-on would end %.1f cm along B (B is %.0f deep; it must end >= %.0f short of the far edge). Lower away= or raise platd=."),
				Cfg.AwayCm, AwayEndAlong - EdgeB, Cfg.PlatDCm, GEdgeMarginCm);
			return;
		}

		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("No editor world."));
			return;
		}
		AUsdStageActor* Stage = nullptr;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (TouchesSq01(It->RootLayer.FilePath))
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("REFUSED: the loaded stage %s is under sq01 - sq01 is off-limits."), *It->RootLayer.FilePath);
				return;
			}
			Stage = Stage ? Stage : *It;
		}
		if (!Stage)
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("REFUSED: no AUsdStageActor in the editor world - the platforms must be stage ground (attached to it). Open a stage (cor sc_02 sh002) first."));
			return;
		}
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("REFUSED: a character proxy (%s) already exists in the world - delete it first."), *It->GetName());
				return;
			}
		}

		FTSTicker::GetCoreTicker().RemoveTicker(G.TickerHandle);
		G = FSpike();
		G.Cfg = Cfg;
		G.World = World;
		G.Stage = Stage;
		G.Dt = 1.0 / GHz;
		G.PreRollSteps = FMath::Max(1, FMath::RoundToInt(GPreRollSeconds / G.Dt));
		G.StandSteps = FMath::Max(1, FMath::CeilToInt(GStandSeconds / G.Dt - 1e-9));
		G.Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
		G.StartWall = FPlatformTime::Seconds();
		G.LegDir = Dir;
		G.LegYaw = Dir.Rotation().Yaw;
		G.GroundZ = Cfg.FloorStart.Z;
		G.TopZ = G.GroundZ + Cfg.PlatHCm;
		G.EdgeA = EdgeA;
		G.EdgeB = EdgeB;
		G.SpawnFeet = G.TopPoint(0.0);
		G.TakeOffPlan = G.TopPoint(EdgeA - GTakeOffInsetCm);
		G.Landing = G.TopPoint(EdgeB + GLandInsetCm);
		G.WalkGoal = G.TopPoint(EdgeB + Cfg.PlatDCm - GEdgeMarginCm);
		G.AwayEnd = G.TopPoint(AwayEndAlong);
		G.CruiseCmS = UTheatreNavDriverComponent::GetMeasuredGaitRow(Cfg.GaitIndex, UTheatreNavDriverComponent::GetGaitStyleIndex()).NominalCruiseCmS;

		// The montage chain's assets, up front (a missing clip refuses here, not mid-air).
		if (Cfg.Chain == EChain::Montage)
		{
			const FString G1 = GaitClip(Cfg.GaitIndex);
			G.StartSeq.Reset(LoadJumpClip(FString::Printf(TEXT("M_Relaxed_Jump_F_Start_%s_Lfoot"), *G1)));
			G.LoopSeq.Reset(LoadJumpClip(TEXT("M_Relaxed_Jump_Loop_Fall")));
			G.LandLightSeq.Reset(LoadJumpClip(FString::Printf(TEXT("M_Relaxed_Jump_F_Land_%s_Light_Lfoot"), *G1)));
			G.LandHeavySeq.Reset(LoadJumpClip(FString::Printf(TEXT("M_Relaxed_Jump_F_Land_%s_Heavy_Lfoot"), *G1)));
			const UAnimMontage* SlotSrc = LoadObject<UAnimMontage>(nullptr, GSlotSourceMontage);
			G.Slot = SlotSrc && SlotSrc->SlotAnimTracks.Num() > 0 ? SlotSrc->SlotAnimTracks[0].SlotName : NAME_None;
			if (!G.StartSeq.IsValid() || !G.LoopSeq.IsValid() || !G.LandLightSeq.IsValid() || !G.LandHeavySeq.IsValid() || G.Slot.IsNone())
			{
				UE_LOG(LogTheatreJumpSpike, Error, TEXT("=== JumpSpike REFUSED (chain=montage): start %s loop %s land light %s heavy %s, slot %s (read off %s) - a clip or the slot did not resolve under %s ==="),
					*GetNameSafe(G.StartSeq.Get()), *GetNameSafe(G.LoopSeq.Get()), *GetNameSafe(G.LandLightSeq.Get()), *GetNameSafe(G.LandHeavySeq.Get()), *G.Slot.ToString(),
					GSlotSourceMontage, GJumpDir);
				G = FSpike();
				return;
			}
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("  CHAIN (doc 90 §5.3, Relaxed set): start %s (%.3f s) -> loop %s (%.3f s) -> land %s / %s, slot %s (read off the vault montage), clip root motion DISCARDED, seam Traversing"),
				*G.StartSeq->GetName(), G.StartSeq->GetPlayLength(), *G.LoopSeq->GetName(), G.LoopSeq->GetPlayLength(), *G.LandLightSeq->GetName(), *G.LandHeavySeq->GetName(), *G.Slot.ToString());
		}

		// A paper plan at the nominal cruise (the real one is planned at the take-off from the measured feet + speed).
		TRJ::FJumpPlan Preview;
		FString PlanError;
		const bool bPreview = TRJ::PlanGapJump(G.TakeOffPlan, G.Landing, G.CruiseCmS, Cfg.Flight, Cfg.LaunchSpeedCmS, G.Dt, TRJ::GGravityCmS2, Preview, PlanError);
		UE_LOG(LogTheatreJumpSpike, Log,
			TEXT("=== JumpSpike BEGIN gait=%s (cruise %.2f cm/s) chain=%s traj=%s flight=%s runs=%d landpulse=%d | floor x0 %s, leg yaw %.2f | platforms %.0f high, %.0f deep, %.0f wide, gap %.0f: A [%.0f, %.0f] B [%.0f, %.0f] cm along the leg, tops Z %.2f | take-off %s, landing %s, walk-on to %s | %.0f Hz fixed step ==="),
			GaitName(Cfg.GaitIndex), G.CruiseCmS, Cfg.Chain == EChain::Montage ? TEXT("montage") : TEXT("abp"), Cfg.Traj == ETraj::Path ? TEXT("path") : TEXT("arc"),
			TRJ::FlightTimeRuleName(Cfg.Flight), Cfg.Runs, Cfg.LandPulse, *V3(Cfg.FloorStart), G.LegYaw, Cfg.PlatHCm, Cfg.PlatDCm, Cfg.PlatWCm, Cfg.GapCm,
			-GBackMarginCm, EdgeA, EdgeB, EdgeB + Cfg.PlatDCm, G.TopZ, *V3(G.TakeOffPlan), *V3(G.Landing), *V3(G.AwayEnd), GHz);
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  PLAN PREVIEW at the nominal cruise: %s"),
			bPreview ? *FString::Printf(TEXT("rule %s, d %.1f cm -> N %d steps (%.4f s), Vh %.1f cm/s, Vz %.1f cm/s, apex %.1f cm, touchdown Vz %.1f cm/s"),
				TRJ::FlightTimeRuleName(Preview.Rule), Preview.DistanceCm, Preview.Steps, Preview.Arc.FlightSeconds, Preview.HorizontalSpeedCmS, Preview.Arc.VerticalVelocity,
				Preview.ApexOverTakeOffCm, Preview.TouchdownVzCmS) : *FString::Printf(TEXT("REFUSED: %s"), *PlanError));
		if (!bPreview)
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("=== JumpSpike REFUSED: the jump cannot be planned (%s) ==="), *PlanError);
			G = FSpike();
			return;
		}
		UE_LOG(LogTheatreJumpSpike, Log, TEXT("  JUMP SEAM (doc 90 §2.2): %s; the trajectory predictor %s. Gates J-P1..J-P4 at the end; the per-step line is Verbose (log LogTheatreJumpSpike Verbose)."),
			Cfg.Chain == EChain::Montage ? TEXT("seam Traversing in flight (the P1 wiring), no landing pulse - independent of the doc 90a Blueprint edit")
				: TEXT("seam InAir in flight, JustLanded + LandVelocity at touchdown - J-P1 needs the doc 90a Blueprint edit (step 0 of the test list)"),
			Cfg.Traj == ETraj::Arc ? TEXT("forecasts the ARC while the jump owns the root") : TEXT("is NOT told (it forecasts the nav polyline, today's behaviour)"));
		if (ReadCVarFloat(TEXT("Theatre.Nav.DriverSpeedCmS"), -1.0f) > 0.0f)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("  Theatre.Nav.DriverSpeedCmS > 0 overrides the gait speed - set it to -1."));
		}
		if (EdgeA - GTakeOffInsetCm < 150.0)
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("  only %.0f cm of walk-up before the take-off: the driver may not reach the gait's cruise (raise platd=)."), EdgeA - GTakeOffInsetCm);
		}

		FString Warning;
		G.GroundIgnored = GatherCharacterComponents(World, &Warning, Stage);
		if (!Warning.IsEmpty())
		{
			UE_LOG(LogTheatreJumpSpike, Warning, TEXT("  %s"), *Warning);
		}
		if (!GClock.Engage(G.Dt))
		{
			UE_LOG(LogTheatreJumpSpike, Error, TEXT("FApp fixed step is owned by another run - not starting."));
			G = FSpike();
			return;
		}
		G.bActive = true;
		G.bPendingSpawn = true; // the platforms first, then the proxy once the engine loop is demonstrably on the fixed step
		G.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnPostActorTick);
		G.CleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnWorldCleanup);
		G.ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		G.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnCoreTick));
	}

	static void Cancel(const TArray<FString>& /*Args*/)
	{
		if (!G.bActive)
		{
			UE_LOG(LogTheatreJumpSpike, Log, TEXT("JumpSpike is not running."));
			return;
		}
		Finish(TEXT("cancelled by user"), false);
	}

	static FAutoConsoleCommand GStartCmd(
		TEXT("Theatre.GenAnim.JumpSpike"),
		TEXT("SPIKE J (doc 90 §5). One ballistic gap jump between two transient platforms in the 72 Hz fixed-step editor-world sim: walk -> take-off -> "
			 "closed-form arc (whole 1/72 s steps, lands exactly on the planned point) -> touchdown -> walk on. Usage: Theatre.GenAnim.JumpSpike x0 y0 z0 x1 y1 z1 "
			 "[gait=walk|run] [gap=150] [plath=60] [platd=300] [platw=150] [away=150] [traj=arc|path] [chain=abp|montage] [runs=2] [landpulse=1] "
			 "[flight=momentum|launch] [launch=500]. x0 y0 z0 = the FLOOR under the start, x1 = direction only. Gates J-P1 (the ABP reads InAir / JustLanded / "
			 "LandVelocity back - needs the doc 90a Blueprint edit), J-P2 (MM start -> loop -> land), J-P3 (arc identical across runs, 0.001 cm), J-P4 (landing <= 1 cm, "
			 "0 contacts). Writes nothing to USD."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));

	static FAutoConsoleCommand GCancelCmd(
		TEXT("Theatre.GenAnim.JumpSpike.Cancel"),
		TEXT("Stops a running JumpSpike: restores the fixed step, destroys the proxy and the platforms."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Cancel));
}
