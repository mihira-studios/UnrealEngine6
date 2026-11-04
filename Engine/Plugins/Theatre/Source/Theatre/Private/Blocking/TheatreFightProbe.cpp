// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// Directed fights v1, slice C0 - THE PROBE (doc 95 section 6 C0 + "Lead answers 2026-10-24" Q1: "Build ragdoll" with the probe
// first). LEAD-RUN. Writes nothing to USD; spawns two transient proxies, destroys them at the end. No CVars (a Theatre.Nav.* /
// Theatre.GenAnim.* CVar would enter every take's solver fingerprint - TheatreShotSimCommon.cpp ComputeSolverFingerprint; this
// file registers commands only, under Theatre.Fight.*). Touches no baker code: the GenAnim gate (sh001, md5 a0384c7a) cannot move.
//
//   Theatre.Fight.Probe x y z [yaw=0] [psia=<object path>] [model=gasp|track] [hold=0] [after=1.5] [psiaonly=1]
//   Theatre.Fight.Probe.Cancel
//
// x y z yaw = the VICTIM's feet + facing, UE cm / deg, on clear flat ground with ~3 m clear around it. The attacker is placed from
// the victim (lead ruling: victim-anchored) with TheatreFight::AttackerPoseFromVictim and the offset read off the PSIA.
// Default PSIA: PSIA_M_relaxed_takedown_stand_B (standing takedown from behind - Q3 "standing takedowns").
//
// WHAT EACH LINE ANSWERS (each link logs PASS / FAIL with its numbers; "info" lines have no verdict):
//   FIGHT PROBE L1 PSIA       - the interaction asset loads; it has an Attacker and a Victim role, each a root-motion montage; the
//                               victim montage carries exactly one ragdoll trigger notify; the pair offset (attacker in the victim's
//                               frame) computes, is planar, and puts the attacker 20-300 cm from the victim (MINE: closer = the
//                               characters would stand inside each other, i.e. the offset reading is wrong).
//   FIGHT PROBE PAIR (info)   - per role: Origin, root track at clip start, root lock (type + transform), sampler root at 0 (must
//                               equal Origin - proves the "sampler = Origin" source reading), the offset under BOTH readings
//                               (TheatreFight::EPairOffsetModel) and whether they agree. If they DIFFER, the CONTACT line of a
//                               run with each model= says which is right.
//   FIGHT PROBE CLIP (info)   - lengths, blend-ins, the ragdoll notify time, the victim's pelvis height above its feet at the
//                               notify (doc 95 Q1's number: how far down the clip already is when the ragdoll takes over), the
//                               attacker's notify census, the direction the offset implies vs the asset name's F/B/L/R.
//   FIGHT PROBE L2 PLAY       - both clips play on two characters in the editor world: both Montage_Play calls on ONE post-actor
//                               tick (the pinned-start convention, TheatreFight::PinFollowerStart), both instances alive and at the
//                               SAME position on every common step (<= 1e-4 s), each advancing one step (1/72 s) per tick.
//   FIGHT PROBE L3 NOTIFY     - the victim reaches its ragdoll trigger and the production StartRagdoll (TheatreRouteMontage::
//                               StartRagdollAtTrigger) accepts it: step, montage position vs the notify time.
//   FIGHT PROBE L4 PHYSICS    - physics runs in the editor world: the editor physics stepper is engaged on every armed tick and
//                               advanced exactly once per tick, and the bodies move (max body displacement >= 5 cm, MINE).
//                               Plus the pelvis drop, its lowest height above the feet, and the rest step.
//   FIGHT PROBE L5 RECORD     - the per-step pose is recordable: the baker's own recorder (CaptureSourceFrame on the VISIBLE mesh)
//                               returns a full pose on every armed step and that pose follows the physics (visible pelvis travel /
//                               sim pelvis body travel within 0.8-1.3, MINE: the retarget scales the pelvis ~1.033, CHECKPOINT
//                               2026-10-12; and it is not frozen).
//   FIGHT PROBE CONTACT (info) - closest attacker hand (hand_l / hand_r) to the victim's head / neck / spine / pelvis, when (attacker
//                               clip seconds) - the catalogue's contactSeconds candidate and the empirical check of the offset.
//   FIGHT PROBE POP (info)    - how far each character's pelvis moves relative to its own actor across the clip's blend-in (a big
//                               number = the clip's body does not start over the actor: the mark would have to move).
//   === Theatre.Fight.Probe END: L1 .. L5 ===
//
// Every exit path (end, Cancel, wall timeout, stall, off-dt step, world cleanup, stage reopen, editor exit) runs Finish: the victim's
// ragdoll stopped through the proxy's own StopRagdoll (stepper released), both proxies destroyed, the fixed step restored.
// Refused: while any fixed-step run (bake, spike) owns the clock, while the editor physics stepper is engaged, with a character proxy
// already in the world, with an sq01 stage loaded.
// =====================================================================================

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreRouteMontage.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Physics/TheatreEditorPhysicsStepper.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PoseSearch/PoseSearchAssetSampler.h"
#include "PoseSearch/PoseSearchInteractionAsset.h"
#include "TheatreStageSettings.h"
#include "USDStageActor.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreFightProbe, Log, All);

namespace TheatreFightProbe
{
	using namespace TheatreGenAnimBakeCommon;
	namespace TRM = TheatreRouteMontage;

	// ---- constants (each MINE unless it says where it came from) ----------------------------------------------------------------
	static constexpr double GProbeHz = 72.0;                 // fps 24 x substeps 3 (TheatreShotSimCommon.h GSubsteps), as every bake
	static constexpr double GProbePreRollSeconds = 0.5;      // the spikes' pre-roll (the ABP settles before anything plays)
	static constexpr double GProbeStallWallSeconds = 15.0;   // the spikes' stall rule
	static constexpr double GProbeWallTimeoutSeconds = 180.0;
	static constexpr int32 GProbeSpawnGateMaxFrames = 30;    // the spikes' spawn-gate bound
	static constexpr int32 GProbeMaxStepsAfterPlay = 900;    // 12.5 s: the longest takedown attacker clip is ~4.4 s
	static constexpr double GProbeTriggerSlackSeconds = 1.0; // the ragdoll spike's: a trigger never reached by notify + 1 s is a FAIL
	static constexpr double GProbeMinPairCm = 20.0;          // L1: closer = the two bodies coincide (the offset reading is wrong)
	static constexpr double GProbeMaxPairCm = 300.0;         // L1: farther = not a contact pair
	static constexpr double GProbeSamePosSec = 1e-4;         // L2: both clips at one position
	static constexpr double GProbeStepTolSec = 1e-4;         // L2: one step of advance per tick
	static constexpr double GProbeBodyMovedCm = 5.0;         // L4: "the bodies move"
	static constexpr double GProbeFollowRatioMin = 0.8;      // L5: visible pelvis travel / sim pelvis body travel
	static constexpr double GProbeFollowRatioMax = 1.3;
	static constexpr double GProbeFrozenCm = 1.0;            // L5: a visible pelvis that travels less than this over the window is frozen
	static constexpr double GProbePopWarnCm = 15.0;          // POP: a standing pelvis sits within ~10 cm of its root's projection
	static constexpr double GProbeGroundWarnCm = 5.0;        // doc 95 R7: the two feet heights differ by more than this -> warn

	static const TCHAR* GProbeDefaultPsia = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Takedowns/PSIA_M_relaxed_takedown_stand_B.PSIA_M_relaxed_takedown_stand_B");
	static const TCHAR* GProbeRetargeterPath = TEXT("/TheatreLocomotion/Characters/UE5_Mannequins/Rigs/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin");
	static const FName GProbePelvis(TEXT("pelvis"));
	static const FName GProbeAttackerRole(TEXT("Attacker"));
	static const FName GProbeVictimRole(TEXT("Victim"));

	static FString PV3(const FVector& V) { return FString::Printf(TEXT("(%.3f,%.3f,%.3f)"), V.X, V.Y, V.Z); }
	static FString PXf(const FTransform& T)
	{
		const FRotator R = T.Rotator();
		return FString::Printf(TEXT("t%s r(p%.3f y%.3f r%.3f) s%s"), *PV3(T.GetTranslation()), R.Pitch, R.Yaw, R.Roll, *T.GetScale3D().ToCompactString());
	}
	static const TCHAR* PassFail(bool b) { return b ? TEXT("PASS") : TEXT("FAIL"); }

	static bool ProbeTouchesSq01(const FString& Path)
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

	// ---- L1: the asset read ---------------------------------------------------------------------------------------------------

	/** One role as read off the asset. */
	struct FRoleRead
	{
		FName Role = NAME_None;
		TStrongObjectPtr<UAnimMontage> Montage;
		UAnimSequence* Seq = nullptr;      // the first slot's first segment's sequence (held by the montage)
		float SegAnimStart = 0.0f;
		int32 LockType = -1;               // ERootMotionRootLock on the sequence (the montage's PostLoad pushes its own into it)
		FString MontageLockText;           // the montage's own RootMotionRootLock, by reflection (for the log)
		bool bSeqRootMotion = false;
		TheatreFight::FPairRoleClip Clip;
		FTransform SamplerAt0 = FTransform::Identity;
		FVector PelvisAtStartCs = FVector::ZeroVector;  // pelvis in component space at clip start (root at its lock)
		bool bPelvisAtStart = false;
	};

	struct FAssetRead
	{
		TStrongObjectPtr<UPoseSearchInteractionAsset> Psia;
		FString PsiaPath;
		FRoleRead A, V;
		FTheatreRagdollTrigger Trigger;
		TRM::FRagdollTriggerRead TriggerRead;
		int32 AttackerTriggerNotifies = 0;
		double PelvisAtNotifyHeightCm = -1.0;
		FString NameDirection;  // F/B/L/R parsed off the PSIA name, or empty
	};

	/** The bone's component-space transform at sequence time T, the root (index 0) taken at RootLock - what renders while the clip plays. */
	static bool ComponentSpaceAt(const UAnimSequence& Seq, FName Bone, double T, const FTransform& RootLock, FTransform& Out)
	{
		const USkeleton* Skel = Seq.GetSkeleton();
		if (!Skel)
		{
			return false;
		}
		const FReferenceSkeleton& Ref = Skel->GetReferenceSkeleton();
		int32 Idx = Ref.FindBoneIndex(Bone);
		if (Idx == INDEX_NONE)
		{
			return false;
		}
		FTransform Acc = FTransform::Identity;
		const FAnimExtractContext Ctx(T);
		while (Idx > 0)
		{
			FTransform Local;
			Seq.GetBoneTransform(Local, FSkeletonPoseBoneIndex(Idx), Ctx, /*bUseRawData=*/false);
			Acc = Acc * Local;  // child first: Acc (in Local's frame) then Local
			Idx = Ref.GetParentIndex(Idx);
		}
		Out = Acc * RootLock;
		return true;
	}

	static bool ReadRole(const UPoseSearchInteractionAsset& Psia, FName Role, FRoleRead& Out, FString& OutError)
	{
		const FPoseSearchInteractionAssetItem* Item = Psia.Items.FindByPredicate([Role](const FPoseSearchInteractionAssetItem& I) { return I.Role.IsEqual(Role, ENameCase::IgnoreCase); });
		if (!Item)
		{
			FString Roles;
			for (const FPoseSearchInteractionAssetItem& I : Psia.Items)
			{
				Roles += I.Role.ToString() + TEXT(" ");
			}
			OutError = FString::Printf(TEXT("no '%s' role (roles: %s)"), *Role.ToString(), *Roles);
			return false;
		}
		UAnimMontage* M = Cast<UAnimMontage>(Item->Animation.Get());
		if (!M)
		{
			OutError = FString::Printf(TEXT("role %s's animation %s is not a montage"), *Role.ToString(), *GetPathNameSafe(Item->Animation.Get()));
			return false;
		}
		if (M->SlotAnimTracks.Num() != 1 || M->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() < 1)
		{
			OutError = FString::Printf(TEXT("%s has %d slot tracks (the sampler reads exactly one, PoseSearchAssetSampler.cpp ExtractRootTransformInternal)"), *M->GetName(), M->SlotAnimTracks.Num());
			return false;
		}
		const FAnimSegment& Seg = M->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
		UAnimSequence* Seq = Cast<UAnimSequence>(Seg.GetAnimReference().Get());
		if (!Seq)
		{
			OutError = FString::Printf(TEXT("%s's first segment is not a UAnimSequence"), *M->GetName());
			return false;
		}
		Out.Role = Item->Role;
		Out.Montage = TStrongObjectPtr<UAnimMontage>(M);
		Out.Seq = Seq;
		Out.SegAnimStart = Seg.ConvertTrackPosToAnimPos(0.0f);
		Out.LockType = static_cast<int32>(Seq->RootMotionRootLock.GetValue());
		Out.bSeqRootMotion = Seq->bEnableRootMotion;
		if (const FProperty* P = FindFProperty<FProperty>(UAnimMontage::StaticClass(), TEXT("RootMotionRootLock")))
		{
			Out.MontageLockText = ReadPropertyForLog(P, M);
		}

		Out.Clip.Origin = Item->Origin;
		Out.Clip.RootAtStart = Seq->ExtractRootTrackTransform(FAnimExtractContext(static_cast<double>(Out.SegAnimStart)), nullptr);
		switch (Out.LockType)
		{
		case ERootMotionRootLock::AnimFirstFrame:
			Out.Clip.RootLock = Seq->ExtractRootTrackTransform(FAnimExtractContext(0.0), nullptr);
			break;
		case ERootMotionRootLock::Zero:
			Out.Clip.RootLock = FTransform::Identity;
			break;
		default:
			Out.Clip.RootLock = (Seq->GetSkeleton() && Seq->GetSkeleton()->GetReferenceSkeleton().GetNum() > 0)
				? Seq->GetSkeleton()->GetReferenceSkeleton().GetRefBonePose()[0] : FTransform::Identity;
			break;
		}
		const UE::PoseSearch::FAnimationAssetSampler Sampler(Item->Animation, Item->Origin);
		Out.SamplerAt0 = Sampler.ExtractRootTransform(0.0f);

		FTransform PelvisCs;
		Out.bPelvisAtStart = ComponentSpaceAt(*Seq, GProbePelvis, Out.SegAnimStart, Out.Clip.RootLock, PelvisCs);
		Out.PelvisAtStartCs = PelvisCs.GetTranslation();
		return true;
	}

	static int32 CountTriggerNotifies(const UAnimMontage& M)
	{
		int32 N = 0;
		for (const FAnimNotifyEvent& Ev : M.Notifies)
		{
			const UObject* Obj = Ev.Notify ? static_cast<const UObject*>(Ev.Notify.Get()) : static_cast<const UObject*>(Ev.NotifyStateClass.Get());
			if (Obj && TRM::ClassChainNamed(Obj->GetClass(), TRM::GRagdollTriggerNotifyClass))
			{
				++N;
			}
		}
		return N;
	}

	/** L1. False = a FAIL (logged); OutRead filled as far as it got. */
	static bool ReadAsset(const FString& PsiaPathIn, FAssetRead& Out)
	{
		FString Path = PsiaPathIn;
		if (!Path.Contains(TEXT(".")))
		{
			Path += TEXT(".") + FPackageName::GetShortName(Path);
		}
		Out.PsiaPath = Path;
		UPoseSearchInteractionAsset* Psia = LoadObject<UPoseSearchInteractionAsset>(nullptr, *Path);
		if (!Psia)
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("FIGHT PROBE L1 PSIA FAIL: %s did not load as a UPoseSearchInteractionAsset."), *Path);
			return false;
		}
		Out.Psia = TStrongObjectPtr<UPoseSearchInteractionAsset>(Psia);
		FString Error;
		if (!ReadRole(*Psia, GProbeAttackerRole, Out.A, Error) || !ReadRole(*Psia, GProbeVictimRole, Out.V, Error))
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("FIGHT PROBE L1 PSIA FAIL: %s: %s."), *Psia->GetName(), *Error);
			return false;
		}
		const FString Name = Psia->GetName();
		const int32 Us = Name.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		Out.NameDirection = Us != INDEX_NONE ? Name.Mid(Us + 1) : FString();

		Out.AttackerTriggerNotifies = CountTriggerNotifies(*Out.A.Montage.Get());
		if (!TRM::ReadRagdollTrigger(*Out.V.Montage.Get(), Out.Trigger, Out.TriggerRead, Error))
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("FIGHT PROBE L1 PSIA FAIL: the victim montage %s: %s."), *Out.V.Montage->GetName(), *Error);
			return false;
		}
		FTransform PelvisAtNotify;
		if (ComponentSpaceAt(*Out.V.Seq, GProbePelvis, Out.V.Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].ConvertTrackPosToAnimPos(Out.Trigger.NotifyTimeSec),
			Out.V.Clip.RootLock, PelvisAtNotify))
		{
			Out.PelvisAtNotifyHeightCm = PelvisAtNotify.GetTranslation().Z;
		}
		return true;
	}

	// ---- run state --------------------------------------------------------------------------------------------------------------

	struct FCharRun
	{
		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		bool bPlayed = false;
		float PrevPos = -1.0f;
		bool bDone = false;           // attacker: its clip ended
		FVector PelvisRelAtPlay = FVector::ZeroVector;  // pelvis relative to the actor (actor frame) on the play step
		double PopCm = 0.0;           // max |pelvis rel actor - at play| over the blend-in
	};

	struct FState
	{
		bool bActive = false;
		bool bPendingSpawn = false;
		bool bRunComplete = false;
		FString PendingAbort;
		TWeakObjectPtr<UWorld> World;
		double Dt = 1.0 / GProbeHz;
		int32 PreRollSteps = 0;
		int32 HoldSteps = 0;
		int32 AfterSteps = 0;
		int32 SpawnWaitFrames = 0;
		double StartWall = 0.0;
		double LastTickWall = 0.0;
		int32 WorldTicks = 0;
		FOffDtCounter OffDt;

		// Config.
		TheatreFight::FContactPose Victim;
		TheatreFight::EPairOffsetModel Model = TheatreFight::EPairOffsetModel::Gasp;
		FAssetRead Asset;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;

		// Placement (computed at spawn, from the live victim's mesh-to-actor).
		TheatreFight::FPairOffset Offset;
		TheatreFight::FContactPose Attacker;

		FCharRun A, V;
		int32 PlayStep = INDEX_NONE;   // world step since the pre-roll ended on which BOTH Montage_Play calls ran

		// L2.
		int32 CommonSteps = 0;
		double MaxPosDiff = 0.0;
		double MaxAdvanceErr = 0.0;
		/** Clip seconds per real second (montage RateScale x instance play rate), for the report. */
		double VRate = 0.0;
		double ARate = 0.0;
		int32 MissingInstanceSteps = 0;
		FString L2Fail;

		// L3.
		int32 ArmStep = INDEX_NONE;
		float ArmPos = -1.0f;
		bool bArmOk = false;
		FString L3Fail;

		// L4 / L5 (armed window).
		int32 ArmedTicks = 0;
		int32 StepperNotEngagedTicks = 0;
		int32 StepperOffByTicks = 0;
		int64 StepperCountSeen = 0;
		TArray<FVector> BodyStart;     // per Sim->Bodies index, at the first armed step
		double MaxBodyMovedCm = 0.0;
		FVector SimPelvisBodyStart = FVector::ZeroVector, SimPelvisBodyEnd = FVector::ZeroVector;
		double SimPelvisBodyTravelCm = 0.0;
		double PelvisMinHeightCm = TNumericLimits<double>::Max();
		double PelvisHeightAtArmCm = 0.0;
		FVector VisPelvisStart = FVector::ZeroVector, VisPrev = FVector::ZeroVector, SimPrev = FVector::ZeroVector;
		double VisPelvisTravelCm = 0.0;
		int32 CaptureBadSteps = 0;

		// CONTACT.
		double ContactMinCm = TNumericLimits<double>::Max();
		float ContactAttackerPos = -1.0f;
		FString ContactPair;
		bool bContactAfterArm = false;

		// Hooks.
		FDelegateHandle PostTickHandle, CleanupHandle, ExitHandle;
		FTSTicker::FDelegateHandle TickerHandle;
		TArray<TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>> StageHooks;
	};

	static FState G;
	static FFixedStepClock GProbeClock;

	// ---- teardown ---------------------------------------------------------------------------------------------------------------

	static void DestroyActors(const TCHAR* Why)
	{
		UWorld* World = G.World.Get();
		for (FCharRun* C : { &G.V, &G.A })
		{
			ATheatreCharacterProxy* Actor = C->Actor.Get();
			if (!Actor)
			{
				continue;
			}
			if (Actor->IsRagdolling())
			{
				Actor->StopRagdoll(*FString::Printf(TEXT("Theatre.Fight.Probe: %s"), Why)); // releases the editor physics stepper
			}
			if (World)
			{
				World->DestroyActor(Actor);
			}
			C->Actor.Reset();
		}
	}

	static void Report();

	static void Finish(const FString& Why, bool bOk)
	{
		if (!G.bActive)
		{
			return;
		}
		G.bActive = false;
		FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTickHandle);
		FWorldDelegates::OnWorldCleanup.Remove(G.CleanupHandle);
		FCoreDelegates::OnEnginePreExit.Remove(G.ExitHandle);
		for (const TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>& H : G.StageHooks)
		{
			if (AUsdStageActor* Stage = H.Key.Get())
			{
				Stage->OnStageChanged.Remove(H.Value);
			}
		}
		G.StageHooks.Reset();
		if (bOk)
		{
			Report(); // before the actors go: nothing in it reads them, but keep the order the lead reads (verdicts, then cleanup)
		}
		DestroyActors(bOk ? TEXT("run end") : TEXT("exit"));
		GProbeClock.Restore();
		UE_LOG(LogTheatreFightProbe, Log, TEXT("  Theatre.Fight.Probe finished: %s (fixed step restored to %d, %.4f s; both proxies destroyed; stepper engaged %d users %d - expected 0 / 0)"),
			*Why, GProbeClock.GetPrevUseFixedTimeStep() ? 1 : 0, GProbeClock.GetPrevFixedDeltaTime(),
			FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers());
		if (!bOk)
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("=== Theatre.Fight.Probe END ABORTED: %s ==="), *Why);
		}
		G.Asset = FAssetRead(); // drop the strong references
	}

	static void OnWorldCleanup(UWorld* World, bool, bool)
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

	// ---- spawn ------------------------------------------------------------------------------------------------------------------

	static ATheatreCharacterProxy* SpawnOne(UWorld* World, const TheatreFight::FContactPose& Pose, FString& OutError)
	{
		FProxySpawnParams Spawn;
		Spawn.StartFeet = Pose.FeetCm;
		Spawn.Rotation = FRotator(0.0, Pose.YawDeg, 0.0);
		Spawn.GroundIgnored = G.GroundIgnored;
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;
		ATheatreCharacterProxy* Actor = SpawnConfiguredProxy(World, Spawn, OutError);
		GAllowActorScriptExecutionInEditor = bPrevAllowScript;
		return Actor;
	}

	static bool SpawnPair()
	{
		UWorld* World = G.World.Get();
		if (!World)
		{
			G.PendingAbort = TEXT("the editor world went away");
			return false;
		}
		FMath::RandInit(0x7EA7); // seeded per spawn, as every spike and the baker do
		FMath::SRandInit(0x7EA7);
		LoadObject<UObject>(nullptr, GProbeRetargeterPath);

		FString Error;
		ATheatreCharacterProxy* Vic = SpawnOne(World, G.Victim, Error);
		if (!Vic || !Vic->GetSimMesh())
		{
			G.PendingAbort = FString::Printf(TEXT("victim proxy: %s"), *Error);
			return false;
		}
		G.V.Actor = Vic;

		// The placement, from the LIVE sim mesh's mesh-to-actor (the class's BP may differ from the C++ default).
		const FTransform MeshToActor = Vic->GetSimMesh()->GetRelativeTransform();
		if (!TheatreFight::ComputePairOffset(G.Asset.A.Clip, G.Asset.V.Clip, MeshToActor, G.Model, G.Offset, Error))
		{
			G.PendingAbort = FString::Printf(TEXT("pair offset at spawn: %s"), *Error);
			return false;
		}
		G.Attacker = TheatreFight::AttackerPoseFromVictim(G.Victim, G.Offset);
		ATheatreCharacterProxy* Att = SpawnOne(World, G.Attacker, Error);
		if (!Att || !Att->GetSimMesh())
		{
			G.PendingAbort = FString::Printf(TEXT("attacker proxy: %s"), *Error);
			return false;
		}
		G.A.Actor = Att;
		// Production plays the two characters in SEPARATE bakes (doc 95 "no shared simulation"): nothing of one may touch the other here
		// either. The attacker's collider would catch the victim's ragdoll bodies; the victim's own collider goes NoCollision at
		// StartRagdoll (the proxy's rule), the attacker's is switched off now (the actor is destroyed at the end - nothing to restore).
		if (UBoxComponent* Box = Att->GetCollider())
		{
			Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}

		// doc 95 R7: the ground under the attacker vs the victim's feet height.
		FString GroundText = TEXT("no driver");
		if (UTheatreNavDriverComponent* D = Att->GetNavDriver())
		{
			FHitResult Hit;
			GroundText = TRM::TraceGroundUnder(*Att, *D, G.Attacker.FeetCm, G.GroundIgnored, Hit)
				? FString::Printf(TEXT("stage ground under the attacker Z %.2f (victim feet Z %.2f: diff %.2f cm%s)"), Hit.ImpactPoint.Z, G.Victim.FeetCm.Z,
					Hit.ImpactPoint.Z - G.Victim.FeetCm.Z, FMath::Abs(Hit.ImpactPoint.Z - G.Victim.FeetCm.Z) > GProbeGroundWarnCm ? TEXT(" - OVER 5 cm: R7, uneven contact ground") : TEXT(""))
				: TEXT("NO stage ground under the attacker's spot (it stands on the victim's feet height)");
		}
		UE_LOG(LogTheatreFightProbe, Log, TEXT("  SPAWN victim %s at feet %s yaw %.3f | attacker %s at feet %s yaw %.3f (model %s, offset %s yaw %.3f, from the live mesh-to-actor %s) | %s"),
			*Vic->GetName(), *PV3(G.Victim.FeetCm), G.Victim.YawDeg, *Att->GetName(), *PV3(G.Attacker.FeetCm), G.Attacker.YawDeg, TheatreFight::LexToString(G.Model),
			*PV3(G.Offset.AttackerInVictimCm), G.Offset.YawDeg, *PXf(MeshToActor), *GroundText);
		return true;
	}

	// ---- per step ---------------------------------------------------------------------------------------------------------------

	static FVector BoneWorld(const USkeletalMeshComponent& Mesh, FName Bone)
	{
		return Mesh.GetBoneIndex(Bone) != INDEX_NONE ? Mesh.GetBoneLocation(Bone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
	}

	static FVector PelvisRelActor(const ATheatreCharacterProxy& Actor)
	{
		return Actor.GetActorTransform().InverseTransformPosition(BoneWorld(*Actor.GetSimMesh(), GProbePelvis));
	}

	/** Plays the role's montage on the proxy as the ragdoll spike's notify path does (driver frozen, root motion extracted, own blend-in,
	 *  auto blend-out OFF - TheatreRouteMontage::PlayReactionMontage). */
	static bool PlayRole(ATheatreCharacterProxy& Actor, UAnimMontage& M, FString& OutError)
	{
		USkeletalMeshComponent* Sim = Actor.GetSimMesh();
		UAnimInstance* Anim = Sim ? Sim->GetAnimInstance() : nullptr;
		UTheatreNavDriverComponent* Driver = Actor.GetNavDriver();
		if (!Anim || !Driver)
		{
			OutError = FString::Printf(TEXT("%s: anim instance %s, nav driver %s"), *Actor.GetName(), *GetNameSafe(Anim), *GetNameSafe(Driver));
			return false;
		}
		TRM::FreezeDriver(*Driver);
		int32 Original = -1;
		if (TRM::EnsureMontageRootMotionExtracted(*Anim, Original))
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("  %s: ABP RootMotionMode was %d -> RootMotionFromMontagesOnly for the run."), *Actor.GetName(), Original);
		}
		FMontageBlendSettings S;
		if (TRM::PlayReactionMontage(*Anim, M, S) <= 0.0f)
		{
			OutError = FString::Printf(TEXT("Montage_PlayWithBlendSettings(%s) refused on %s (skeleton %s)"), *M.GetName(), *Actor.GetName(), *GetPathNameSafe(Sim->GetSkeletalMeshAsset()));
			return false;
		}
		return true;
	}

	/** Drain (every step), and while the role owns its root: apply the root motion live + write the Traversing seam. */
	static void ConsumeRole(ATheatreCharacterProxy& Actor, bool bApply)
	{
		USkeletalMeshComponent* Sim = Actor.GetSimMesh();
		const FRootMotionMovementParams Ex = Sim->ConsumeRootMotion(); // nothing else drains it on this pawn
		if (!bApply)
		{
			return;
		}
		FVector WorldT = FVector::ZeroVector;
		if (Ex.bHasRootMotion)
		{
			WorldT = TRM::ApplyLiveRootMotion(Actor, *Sim, Ex.GetRootMotionTransform()).GetTranslation();
		}
		if (UTheatreNavDriverComponent* Driver = Actor.GetNavDriver())
		{
			FTheatrePawnAnimOverride O;
			FHitResult Hit;
			TRM::WriteRootOwnerSeam(Actor, ETheatrePawnModeOverride::Traversing, Ex.bHasRootMotion, WorldT / G.Dt, Driver->GetGroundLocation(), G.GroundIgnored, O, Hit);
		}
	}

	static void TrackContact(const USkeletalMeshComponent& ASim, const USkeletalMeshComponent& VSim, float AttackerPos, bool bArmed)
	{
		static const FName Hands[] = { FName(TEXT("hand_l")), FName(TEXT("hand_r")) };
		static const FName Targets[] = { FName(TEXT("head")), FName(TEXT("neck_01")), FName(TEXT("spine_05")), FName(TEXT("spine_03")), GProbePelvis };
		for (const FName H : Hands)
		{
			if (ASim.GetBoneIndex(H) == INDEX_NONE)
			{
				continue;
			}
			const FVector HP = ASim.GetBoneLocation(H, EBoneSpaces::WorldSpace);
			for (const FName T : Targets)
			{
				if (VSim.GetBoneIndex(T) == INDEX_NONE)
				{
					continue;
				}
				const double D = FVector::Dist(HP, VSim.GetBoneLocation(T, EBoneSpaces::WorldSpace));
				if (D < G.ContactMinCm)
				{
					G.ContactMinCm = D;
					G.ContactAttackerPos = AttackerPos;
					G.ContactPair = FString::Printf(TEXT("%s -> %s"), *H.ToString(), *T.ToString());
					G.bContactAfterArm = bArmed;
				}
			}
		}
	}

	static bool AttackerWindowDone(int32 WStep)
	{
		const bool bArmedEnough = G.ArmStep != INDEX_NONE && (WStep - G.ArmStep) >= G.AfterSteps;
		return G.A.bDone && bArmedEnough;
	}

	static void OnPostActorTick(UWorld* World, ELevelTick, float DeltaSeconds)
	{
		if (!G.bActive || G.bPendingSpawn || G.bRunComplete || !G.PendingAbort.IsEmpty() || World != G.World.Get())
		{
			return;
		}
		ATheatreCharacterProxy* Vic = G.V.Actor.Get();
		ATheatreCharacterProxy* Att = G.A.Actor.Get();
		USkeletalMeshComponent* VSim = Vic ? Vic->GetSimMesh() : nullptr;
		USkeletalMeshComponent* ASim = Att ? Att->GetSimMesh() : nullptr;
		USkeletalMeshComponent* VVis = Vic ? Vic->GetVisibleMesh() : nullptr;
		if (!VSim || !ASim || !VVis)
		{
			G.PendingAbort = TEXT("a proxy (or its meshes) went away mid-run");
			return;
		}
		G.LastTickWall = FPlatformTime::Seconds();
		if (!G.OffDt.Account(DeltaSeconds))
		{
			G.PendingAbort = FString::Printf(TEXT("off-dt world tick %d: delta %.6f s != fixed %.6f s"), G.WorldTicks, DeltaSeconds, G.Dt);
			return;
		}
		const int32 Tick = G.WorldTicks++;
		const int32 WStep = Tick - G.PreRollSteps; // world step since the pre-roll ended
		const bool bVicArmed = G.ArmStep != INDEX_NONE;

		// Drain both every step from the first tick (nothing else consumes ExtractedRootMotion on these pawns).
		ConsumeRole(*Vic, G.V.bPlayed && !Vic->IsRagdolling());
		ConsumeRole(*Att, G.A.bPlayed && !G.A.bDone);

		if (WStep < G.HoldSteps)
		{
			return; // pre-roll + hold: the ABPs settle on idle
		}

		UAnimMontage* AM = G.Asset.A.Montage.Get();
		UAnimMontage* VM = G.Asset.V.Montage.Get();
		UAnimInstance* AAnim = ASim->GetAnimInstance();
		UAnimInstance* VAnim = VSim->GetAnimInstance();

		if (G.PlayStep == INDEX_NONE)
		{
			// THE PINNED START: both Montage_Play calls on this one post-actor tick (TheatreFight::PinFollowerStart's convention).
			FString Error;
			G.V.PelvisRelAtPlay = PelvisRelActor(*Vic);
			G.A.PelvisRelAtPlay = PelvisRelActor(*Att);
			if (!PlayRole(*Vic, *VM, Error) || !PlayRole(*Att, *AM, Error))
			{
				G.L2Fail = Error;
				G.PendingAbort = FString::Printf(TEXT("L2 PLAY: %s"), *Error);
				return;
			}
			G.V.bPlayed = G.A.bPlayed = true;
			G.PlayStep = WStep;
			const TheatreFight::FPinnedStart Pin = TheatreFight::PinFollowerStart(WStep, WStep, G.Dt);
			UE_LOG(LogTheatreFightProbe, Log, TEXT("  PLAY both @ step %d (pinned: attacker play step %d = victim's, hold %d, late %d) - %s on the victim, %s on the attacker; drivers frozen, root motion applied live"),
				WStep, Pin.PlayStep, Pin.HoldSteps, Pin.bLate ? 1 : 0, *VM->GetName(), *AM->GetName());
			return; // first advance is the next world tick, on both
		}

		const FAnimMontageInstance* VInst = VAnim ? VAnim->GetInstanceForMontage(VM) : nullptr;
		const FAnimMontageInstance* AInst = AAnim ? AAnim->GetInstanceForMontage(AM) : nullptr;
		const float VPos = VInst ? VInst->GetPosition() : -1.0f;
		const float APos = AInst ? AInst->GetPosition() : -1.0f;
		const int32 Since = WStep - G.PlayStep;

		// POP: pelvis relative to its own actor across the blend-in.
		for (TPair<FCharRun*, const UAnimMontage*> C : { TPair<FCharRun*, const UAnimMontage*>(&G.V, VM), TPair<FCharRun*, const UAnimMontage*>(&G.A, AM) })
		{
			const ATheatreCharacterProxy* Actor = C.Key->Actor.Get();
			const float BlendIn = C.Value->BlendIn.GetBlendTime();
			if (Actor && Since * G.Dt <= BlendIn + G.Dt && !(C.Key == &G.V && bVicArmed))
			{
				C.Key->PopCm = FMath::Max(C.Key->PopCm, FVector::Dist2D(PelvisRelActor(*Actor), C.Key->PelvisRelAtPlay));
			}
		}

		// L2: one position on both, one step per tick (while both are alive and the victim is not ragdolling).
		if (!bVicArmed)
		{
			if (!VInst || !AInst)
			{
				++G.MissingInstanceSteps;
				if (G.L2Fail.IsEmpty())
				{
					G.L2Fail = FString::Printf(TEXT("step %d: victim instance %d, attacker instance %d"), WStep, VInst ? 1 : 0, AInst ? 1 : 0);
				}
			}
			else
			{
				++G.CommonSteps;
				G.MaxPosDiff = FMath::Max(G.MaxPosDiff, static_cast<double>(FMath::Abs(VPos - APos)));
				// One step of CLIP time = Dt x the montage's authored RateScale x the instance's play rate (main agent 2026-10-25: the
				// takedown montages are authored at RateScale 1.2 - GASP's own pace - so their clip position advances 1.2 x Dt per tick;
				// the first run read that as a 0.0028 s "advance error").
				const double VStep = G.Dt * VM->RateScale * VInst->GetPlayRate();
				const double AStep = G.Dt * AM->RateScale * AInst->GetPlayRate();
				if (G.V.PrevPos >= 0.0f)
				{
					G.MaxAdvanceErr = FMath::Max(G.MaxAdvanceErr, FMath::Abs((VPos - G.V.PrevPos) - VStep));
					G.MaxAdvanceErr = FMath::Max(G.MaxAdvanceErr, FMath::Abs((APos - G.A.PrevPos) - AStep));
				}
				else
				{
					// The first advance from 0: exactly one step too.
					G.MaxAdvanceErr = FMath::Max(G.MaxAdvanceErr, FMath::Abs(VPos - VStep));
					G.MaxAdvanceErr = FMath::Max(G.MaxAdvanceErr, FMath::Abs(APos - AStep));
				}
				G.VRate = VM->RateScale * VInst->GetPlayRate();
				G.ARate = AM->RateScale * AInst->GetPlayRate();
			}
			G.V.PrevPos = VPos;
			G.A.PrevPos = APos;
		}

		// The attacker's clip end (auto blend-out is off: the instance terminates at its end).
		if (!G.A.bDone && (!AInst || APos >= AM->GetPlayLength() - 1e-4f))
		{
			G.A.bDone = true;
			Att->ClearAnimStateOverride(); // the consumer's Traversing seam, cleared by its owner (the ragdoll spike's RECLAIM rule)
			if (UTheatreNavDriverComponent* D = Att->GetNavDriver())
			{
				TRM::HandRootToDriver(*D, /*bStopMovement=*/true);
			}
			UE_LOG(LogTheatreFightProbe, Log, TEXT("  attacker clip done @ step %d (%d steps after the play, pos %.4f / %.4f)"), WStep, Since, APos, AM->GetPlayLength());
		}
		if (AInst && APos >= 0.0f)
		{
			TrackContact(*ASim, *VSim, APos, bVicArmed);
		}

		// L3: the victim's trigger.
		if (!bVicArmed)
		{
			if (!VInst)
			{
				G.L3Fail = FString::Printf(TEXT("the victim montage is gone at step %d before its notify %.4f s"), WStep, G.Asset.Trigger.NotifyTimeSec);
				G.PendingAbort = TEXT("L3 NOTIFY: ") + G.L3Fail;
				return;
			}
			if (TRM::ReachedRagdollTrigger(VPos, G.Asset.Trigger.NotifyTimeSec))
			{
				G.bArmOk = TRM::StartRagdollAtTrigger(*Vic, G.Asset.Trigger, VM) && Vic->IsRagdolling();
				G.ArmStep = WStep;
				G.ArmPos = VPos;
				G.StepperCountSeen = FTheatreEditorPhysicsStepper::GetStepCount();
				G.PelvisHeightAtArmCm = BoneWorld(*VSim, GProbePelvis).Z - G.Victim.FeetCm.Z;
				UE_LOG(LogTheatreFightProbe, Log, TEXT("  TRIGGER @ step %d (%d after the play): victim pos %.4f >= notify %.4f -> StartRagdoll %s (ragdolling %d, stepper engaged %d users %d); pelvis %.2f cm above the feet"),
					WStep, Since, VPos, G.Asset.Trigger.NotifyTimeSec, G.bArmOk ? TEXT("accepted") : TEXT("REFUSED"), Vic->IsRagdolling() ? 1 : 0,
					FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers(), G.PelvisHeightAtArmCm);
				if (!G.bArmOk)
				{
					G.L3Fail = TEXT("StartRagdollAtTrigger refused (see the proxy's log above)");
					G.PendingAbort = TEXT("L3 NOTIFY: ") + G.L3Fail;
				}
				return;
			}
			// Not yet: snapshot the pose so StartRagdoll can hand the anim's velocity to the bodies (the proxy's momentum hand-off).
			Vic->CaptureRagdollPrevPose();
			if (Since > FMath::CeilToInt((G.Asset.Trigger.NotifyTimeSec + GProbeTriggerSlackSeconds) / G.Dt))
			{
				G.L3Fail = FString::Printf(TEXT("the victim reached only %.4f s after %d steps; notify at %.4f s"), VPos, Since, G.Asset.Trigger.NotifyTimeSec);
				G.PendingAbort = TEXT("L3 NOTIFY: ") + G.L3Fail;
			}
			return;
		}

		// L4 / L5: the armed window (from the tick after the arm: the first simulated physics step).
		if (WStep > G.ArmStep)
		{
			++G.ArmedTicks;
			if (!FTheatreEditorPhysicsStepper::IsEngaged())
			{
				++G.StepperNotEngagedTicks;
			}
			const int64 Now = FTheatreEditorPhysicsStepper::GetStepCount();
			if (Now - G.StepperCountSeen != 1)
			{
				++G.StepperOffByTicks;
			}
			G.StepperCountSeen = Now;

			const FBodyInstance* PB = VSim->GetBodyInstance(GProbePelvis);
			const FVector SimPelvisBody = PB ? PB->GetUnrealWorldTransform().GetLocation() : BoneWorld(*VSim, GProbePelvis);
			const TheatreGenAnim::FSourceFrame Frame = CaptureSourceFrame(*VVis);
			const int32 VisPelvisIdx = VVis->GetBoneIndex(GProbePelvis);
			const bool bFrameOk = Frame.ComponentSpace.Num() == VVis->GetNumBones() && Frame.ComponentSpace.Num() > 0 && Frame.ComponentSpace.IsValidIndex(VisPelvisIdx);
			const FVector VisPelvis = bFrameOk ? (Frame.ComponentSpace[VisPelvisIdx] * Frame.MeshToWorld).GetLocation() : FVector::ZeroVector;
			G.CaptureBadSteps += bFrameOk ? 0 : 1;

			if (G.ArmedTicks == 1)
			{
				G.BodyStart.Reset();
				for (const FBodyInstance* B : VSim->Bodies)
				{
					G.BodyStart.Add(B ? B->GetUnrealWorldTransform().GetLocation() : FVector::ZeroVector);
				}
				G.SimPelvisBodyStart = SimPelvisBody;
				G.VisPelvisStart = VisPelvis;
			}
			else
			{
				G.SimPelvisBodyTravelCm += FVector::Dist(SimPelvisBody, G.SimPrev);
				G.VisPelvisTravelCm += bFrameOk ? FVector::Dist(VisPelvis, G.VisPrev) : 0.0;
			}
			for (int32 I = 0; I < VSim->Bodies.Num() && I < G.BodyStart.Num(); ++I)
			{
				if (const FBodyInstance* B = VSim->Bodies[I])
				{
					G.MaxBodyMovedCm = FMath::Max(G.MaxBodyMovedCm, FVector::Dist(B->GetUnrealWorldTransform().GetLocation(), G.BodyStart[I]));
				}
			}
			G.SimPrev = SimPelvisBody;
			G.VisPrev = VisPelvis;
			G.SimPelvisBodyEnd = SimPelvisBody;
			G.PelvisMinHeightCm = FMath::Min(G.PelvisMinHeightCm, SimPelvisBody.Z - G.Victim.FeetCm.Z);
		}

		if (AttackerWindowDone(WStep))
		{
			G.bRunComplete = true; // finished from the core ticker, never from inside the world tick's broadcast (actors are destroyed there)
			return;
		}
		if (Since > GProbeMaxStepsAfterPlay)
		{
			G.PendingAbort = FString::Printf(TEXT("cap: %d steps after the play (attacker done %d, armed %d ticks)"), Since, G.A.bDone ? 1 : 0, G.ArmedTicks);
		}
	}

	// ---- verdicts ---------------------------------------------------------------------------------------------------------------

	/** L1 + PAIR + CLIP lines, at the command (before anything spawns). Returns the L1 verdict. */
	static bool LogAssetLines(const FAssetRead& R, const FTransform& MeshToActorGuess, TheatreFight::EPairOffsetModel Model, TheatreFight::FPairOffset& OutChosen)
	{
		static const TCHAR* LockNames[] = { TEXT("RefPose"), TEXT("AnimFirstFrame"), TEXT("Zero") };
		for (const FRoleRead* Role : { &R.A, &R.V })
		{
			UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE PAIR (info) %s: %s (seq %s, segment start %.4f s) | Origin %s | root track at clip start %s | root lock %s (montage says %s) = %s | sampler root at 0 %s (%s Origin) | pelvis at clip start (component space) %s"),
				*Role->Role.ToString(), *Role->Montage->GetName(), *Role->Seq->GetName(), Role->SegAnimStart, *PXf(Role->Clip.Origin), *PXf(Role->Clip.RootAtStart),
				(Role->LockType >= 0 && Role->LockType < 3) ? LockNames[Role->LockType] : TEXT("?"), *Role->MontageLockText, *PXf(Role->Clip.RootLock), *PXf(Role->SamplerAt0),
				Role->SamplerAt0.Equals(Role->Clip.Origin, 1e-3) ? TEXT("==") : TEXT("!= - the source reading is WRONG,"), Role->bPelvisAtStart ? *PV3(Role->PelvisAtStartCs) : TEXT("<no pelvis>"));
		}

		TheatreFight::FPairOffset Gasp, Track;
		FString EG, ET;
		const bool bG = TheatreFight::ComputePairOffset(R.A.Clip, R.V.Clip, MeshToActorGuess, TheatreFight::EPairOffsetModel::Gasp, Gasp, EG);
		const bool bT = TheatreFight::ComputePairOffset(R.A.Clip, R.V.Clip, MeshToActorGuess, TheatreFight::EPairOffsetModel::Track, Track, ET);
		double DCm = 0.0, DDeg = 0.0;
		if (bG && bT)
		{
			TheatreFight::OffsetDifference(Gasp, Track, DCm, DDeg);
		}
		const bool bAgree = bG && bT && DCm <= TheatreFight::GModelAgreeCm && DDeg <= TheatreFight::GModelAgreeDeg;
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE PAIR (info) offset = attacker feet in the victim's frame (X fwd, Y right), mesh-to-actor %s: gasp %s yaw %.3f tilt %.3f | track %s yaw %.3f tilt %.3f | %s"),
			*PXf(MeshToActorGuess), bG ? *PV3(Gasp.AttackerInVictimCm) : *EG, Gasp.YawDeg, Gasp.TiltDeg, bT ? *PV3(Track.AttackerInVictimCm) : *ET, Track.YawDeg, Track.TiltDeg,
			bAgree ? *FString::Printf(TEXT("MODELS AGREE (%.3f cm, %.3f deg) - one run settles it"), DCm, DDeg)
				: *FString::Printf(TEXT("MODELS DIFFER by %.2f cm / %.2f deg - this run uses model=%s; run again with the other and compare the CONTACT lines"), DCm, DDeg, TheatreFight::LexToString(Model)));

		const bool bChosenOk = Model == TheatreFight::EPairOffsetModel::Gasp ? bG : bT;
		OutChosen = Model == TheatreFight::EPairOffsetModel::Gasp ? Gasp : Track;
		const double Dist = OutChosen.AttackerInVictimCm.Size2D();
		double Angle = 0.0;
		const TheatreFight::EPairDirection Dir = TheatreFight::ClassifyDirection(OutChosen, &Angle);
		TheatreFight::EPairDirection NameDir;
		const bool bNameDir = TheatreFight::ParsePairDirection(R.NameDirection, NameDir);

		const UAnimMontage& AM = *R.A.Montage.Get();
		const UAnimMontage& VM = *R.V.Montage.Get();
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE CLIP (info) attacker %s %.4f s (blend-in %.3f, root motion %d/%d) | victim %s %.4f s (blend-in %.3f, root motion %d/%d) | victim ragdoll notify %s @ %.4f s (stop montages %d, injury '%s'%s) | victim pelvis %.2f cm above its feet at the notify | attacker carries %d ragdoll notify(ies) (ignored: victims only, doc 78 Q9) | offset direction %s (%.1f deg) vs the asset name '%s' -> %s"),
			*AM.GetName(), AM.GetPlayLength(), AM.BlendIn.GetBlendTime(), AM.HasRootMotion() ? 1 : 0, R.A.bSeqRootMotion ? 1 : 0,
			*VM.GetName(), VM.GetPlayLength(), VM.BlendIn.GetBlendTime(), VM.HasRootMotion() ? 1 : 0, R.V.bSeqRootMotion ? 1 : 0,
			*R.TriggerRead.NotifyObjectName, R.Trigger.NotifyTimeSec, R.Trigger.bStopActiveMontages ? 1 : 0, *R.Trigger.InjuryState,
			R.TriggerRead.Missing.Num() ? *FString::Printf(TEXT("; defaults used for %s"), *FString::Join(R.TriggerRead.Missing, TEXT(", "))) : TEXT(""),
			R.PelvisAtNotifyHeightCm, R.AttackerTriggerNotifies, TheatreFight::LexToString(Dir), Angle, *R.NameDirection,
			bNameDir ? (NameDir == Dir ? TEXT("matches") : TEXT("DIFFERS (the catalogue's `direction` must be checked against the asset)")) : TEXT("name has no F/B/L/R"));

		TArray<FString> Fails;
		if (!bChosenOk) { Fails.Add(FString::Printf(TEXT("offset (%s): %s"), TheatreFight::LexToString(Model), Model == TheatreFight::EPairOffsetModel::Gasp ? *EG : *ET)); }
		if (!AM.HasRootMotion() || !VM.HasRootMotion()) { Fails.Add(TEXT("a montage has no root motion")); }
		if (bChosenOk && OutChosen.TiltDeg > TheatreFight::GMaxPairTiltDeg) { Fails.Add(FString::Printf(TEXT("tilt %.2f deg > %.1f"), OutChosen.TiltDeg, TheatreFight::GMaxPairTiltDeg)); }
		if (bChosenOk && (Dist < GProbeMinPairCm || Dist > GProbeMaxPairCm)) { Fails.Add(FString::Printf(TEXT("the attacker stands %.2f cm from the victim (outside %.0f-%.0f: the bodies would coincide or not touch)"), Dist, GProbeMinPairCm, GProbeMaxPairCm)); }
		const bool bPass = Fails.Num() == 0;
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE L1 PSIA %s: %s | roles Attacker + Victim, notify @ %.4f s, model %s offset %s yaw %.3f (%.2f cm, %s)%s"),
			PassFail(bPass), *R.PsiaPath, R.Trigger.NotifyTimeSec, TheatreFight::LexToString(Model), *PV3(OutChosen.AttackerInVictimCm), OutChosen.YawDeg, Dist, TheatreFight::LexToString(Dir),
			bPass ? TEXT("") : *(TEXT(" | ") + FString::Join(Fails, TEXT("; "))));
		return bPass;
	}

	static bool GL1Pass = false;

	static void Report()
	{
		const bool bL2 = G.L2Fail.IsEmpty() && G.CommonSteps > 0 && G.MaxPosDiff <= GProbeSamePosSec && G.MaxAdvanceErr <= GProbeStepTolSec && G.MissingInstanceSteps == 0;
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE L2 PLAY %s: both played @ step %d on one tick; %d common steps, max position difference %.6f s (<= %.4f), max per-step advance error %.6f s (<= %.4f; clip rate victim %.3f, attacker %.3f), steps with a missing instance %d%s"),
			PassFail(bL2), G.PlayStep, G.CommonSteps, G.MaxPosDiff, GProbeSamePosSec, G.MaxAdvanceErr, GProbeStepTolSec, G.VRate, G.ARate, G.MissingInstanceSteps,
			G.L2Fail.IsEmpty() ? TEXT("") : *(TEXT(" | first: ") + G.L2Fail));

		const bool bL3 = G.bArmOk && G.L3Fail.IsEmpty();
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE L3 NOTIFY %s: trigger %s @ %.4f s reached at step %d (%d after the play), victim pos %.4f (overshoot %.4f s, one step %.4f s), StartRagdoll %s%s"),
			PassFail(bL3), *G.Asset.TriggerRead.NotifyObjectName, G.Asset.Trigger.NotifyTimeSec, G.ArmStep, G.ArmStep != INDEX_NONE ? G.ArmStep - G.PlayStep : -1, G.ArmPos,
			G.ArmPos - G.Asset.Trigger.NotifyTimeSec, G.Dt, G.bArmOk ? TEXT("accepted") : TEXT("refused / not reached"), G.L3Fail.IsEmpty() ? TEXT("") : *(TEXT(" | ") + G.L3Fail));

		const ATheatreCharacterProxy* Vic = G.V.Actor.Get();
		const FTheatreRagdollStats* St = Vic ? &Vic->GetRagdollStats() : nullptr;
		const bool bL4 = bL3 && G.ArmedTicks > 0 && G.StepperNotEngagedTicks == 0 && G.StepperOffByTicks == 0 && G.MaxBodyMovedCm >= GProbeBodyMovedCm;
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE L4 PHYSICS %s: %d armed ticks; stepper not engaged on %d, not exactly one advance on %d; max body displacement %.2f cm (>= %.0f) | pelvis body %s -> %s (drop %.2f cm), %.2f cm above the feet at the trigger, lowest %.2f cm | rest %s"),
			PassFail(bL4), G.ArmedTicks, G.StepperNotEngagedTicks, G.StepperOffByTicks, G.MaxBodyMovedCm, GProbeBodyMovedCm, *PV3(G.SimPelvisBodyStart), *PV3(G.SimPelvisBodyEnd),
			G.SimPelvisBodyStart.Z - G.SimPelvisBodyEnd.Z, G.PelvisHeightAtArmCm, G.ArmedTicks > 0 ? G.PelvisMinHeightCm : -1.0,
			St ? (St->RestStep != INDEX_NONE ? *FString::Printf(TEXT("at ragdoll step %d"), St->RestStep) : TEXT("not reached in the window")) : TEXT("?"));

		const double Ratio = G.SimPelvisBodyTravelCm > KINDA_SMALL_NUMBER ? G.VisPelvisTravelCm / G.SimPelvisBodyTravelCm : 0.0;
		const bool bL5 = bL4 && G.CaptureBadSteps == 0 && G.VisPelvisTravelCm >= GProbeFrozenCm && Ratio >= GProbeFollowRatioMin && Ratio <= GProbeFollowRatioMax;
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE L5 RECORD %s: CaptureSourceFrame (the baker's recorder) on the VISIBLE mesh, %d armed steps, %d without a full pose; visible pelvis travel %.2f cm vs sim pelvis body %.2f cm (ratio %.3f, %.1f-%.1f; frozen under %.0f cm)"),
			PassFail(bL5), G.ArmedTicks, G.CaptureBadSteps, G.VisPelvisTravelCm, G.SimPelvisBodyTravelCm, Ratio, GProbeFollowRatioMin, GProbeFollowRatioMax, GProbeFrozenCm);

		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE CONTACT (info): closest %s %.2f cm at attacker clip %.4f s (%s the victim's ragdoll) - model %s"),
			G.ContactMinCm < TNumericLimits<double>::Max() ? *G.ContactPair : TEXT("<no hand / target bones>"), G.ContactMinCm < TNumericLimits<double>::Max() ? G.ContactMinCm : -1.0,
			G.ContactAttackerPos, G.bContactAfterArm ? TEXT("after") : TEXT("before"), TheatreFight::LexToString(G.Model));
		UE_LOG(LogTheatreFightProbe, Log, TEXT("FIGHT PROBE POP (info): pelvis moved relative to its own actor over the blend-in: victim %.2f cm, attacker %.2f cm%s"),
			G.V.PopCm, G.A.PopCm, (G.V.PopCm > GProbePopWarnCm || G.A.PopCm > GProbePopWarnCm) ? TEXT(" - OVER 15 cm: the clip's body does not start over its actor") : TEXT(""));

		UE_LOG(LogTheatreFightProbe, Log, TEXT("=== Theatre.Fight.Probe END: L1 %s | L2 %s | L3 %s | L4 %s | L5 %s ==="),
			PassFail(GL1Pass), PassFail(bL2), PassFail(bL3), PassFail(bL4), PassFail(bL5));
	}

	// ---- core ticker ------------------------------------------------------------------------------------------------------------

	static bool OnCoreTick(float)
	{
		if (!G.bActive)
		{
			return false;
		}
		const double Now = FPlatformTime::Seconds();
		if (G.bRunComplete)
		{
			Finish(TEXT("run complete"), true);
			return false;
		}
		if (!G.PendingAbort.IsEmpty())
		{
			// An abort after L1 still reports what it measured, so the lead sees which link broke.
			const FString Why = G.PendingAbort;
			if (G.PlayStep != INDEX_NONE)
			{
				Report();
			}
			Finish(Why, false);
			return false;
		}
		if (Now - G.StartWall > GProbeWallTimeoutSeconds)
		{
			Finish(FString::Printf(TEXT("wall timeout (%.0f s)"), GProbeWallTimeoutSeconds), false);
			return false;
		}
		if (G.bPendingSpawn)
		{
			if (!IsCurrentFrameOnFixedStep(G.Dt))
			{
				if (++G.SpawnWaitFrames > GProbeSpawnGateMaxFrames)
				{
					Finish(FString::Printf(TEXT("the engine loop never picked the fixed step up in %d frames (delta %.6f s)"), GProbeSpawnGateMaxFrames, FApp::GetDeltaTime()), false);
					return false;
				}
				return true;
			}
			G.bPendingSpawn = false;
			if (!SpawnPair())
			{
				Finish(G.PendingAbort, false);
				return false;
			}
			G.LastTickWall = Now;
			return true;
		}
		if (Now - G.LastTickWall > GProbeStallWallSeconds)
		{
			Finish(FString::Printf(TEXT("no world tick for %.0f s - is the editor world ticking (minimised / throttled)?"), GProbeStallWallSeconds), false);
			return false;
		}
		return true;
	}

	// ---- console ----------------------------------------------------------------------------------------------------------------

	static void Start(const TArray<FString>& Args)
	{
		static const TCHAR* Usage = TEXT("Usage: Theatre.Fight.Probe x y z [yaw=0] [psia=<object path>] [model=gasp|track] [hold=0] [after=1.5] [psiaonly=1]  (x y z yaw = the VICTIM's feet + facing, UE cm / deg; the attacker is placed from the PSIA offset)");
		if (G.bActive)
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("Theatre.Fight.Probe already running - Theatre.Fight.Probe.Cancel stops it."));
			return;
		}
		if (Args.Num() < 3)
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("%s"), Usage);
			return;
		}

		TheatreFight::FContactPose Victim;
		Victim.FeetCm = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		FString PsiaPath = GProbeDefaultPsia;
		TheatreFight::EPairOffsetModel Model = TheatreFight::EPairOffsetModel::Gasp;
		double HoldSec = 0.0, AfterSec = 1.5;
		bool bPsiaOnly = false;
		for (int32 I = 3; I < Args.Num(); ++I)
		{
			FString Key, Value;
			if (!Args[I].Split(TEXT("="), &Key, &Value))
			{
				UE_LOG(LogTheatreFightProbe, Warning, TEXT("Bad option '%s'. %s"), *Args[I], Usage);
				return;
			}
			if (Key == TEXT("yaw"))           { Victim.YawDeg = FCString::Atod(*Value); }
			else if (Key == TEXT("psia"))     { PsiaPath = Value; }
			else if (Key == TEXT("model"))
			{
				if (!TheatreFight::ParsePairOffsetModel(Value, Model)) { UE_LOG(LogTheatreFightProbe, Warning, TEXT("Bad model '%s' (gasp | track). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("hold"))     { HoldSec = FMath::Clamp(FCString::Atod(*Value), 0.0, 5.0); }
			else if (Key == TEXT("after"))    { AfterSec = FMath::Clamp(FCString::Atod(*Value), 0.1, 6.0); }
			else if (Key == TEXT("psiaonly")) { bPsiaOnly = FCString::Atoi(*Value) != 0; }
			else { UE_LOG(LogTheatreFightProbe, Warning, TEXT("Unknown option '%s'. %s"), *Key, Usage); return; }
		}

		UE_LOG(LogTheatreFightProbe, Log, TEXT("=== Theatre.Fight.Probe BEGIN victim feet %s yaw %.3f | psia %s | model %s | hold %.3f s | ragdoll window %.3f s | %.0f Hz fixed step%s ==="),
			*PV3(Victim.FeetCm), Victim.YawDeg, *PsiaPath, TheatreFight::LexToString(Model), HoldSec, AfterSec, GProbeHz, bPsiaOnly ? TEXT(" | PSIA ONLY (no world)") : TEXT(""));

		// L1 at the command: everything about the asset is a refusal here, not an abort mid-run.
		FAssetRead Asset;
		GL1Pass = ReadAsset(PsiaPath, Asset);
		if (!GL1Pass)
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("=== Theatre.Fight.Probe END: L1 FAIL (nothing spawned) ==="));
			return;
		}
		// The mesh-to-actor of the class (the C++ proxy's sim mesh relative transform); SpawnPair recomputes from the live victim.
		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		ProxyClass = ProxyClass ? ProxyClass : ATheatreCharacterProxy::StaticClass();
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const FTransform MeshToActorGuess = (Cdo && Cdo->GetSimMesh()) ? Cdo->GetSimMesh()->GetRelativeTransform() : FTransform(FRotator(0.0, -90.0, 0.0), FVector(0.0, 0.0, -90.0));
		TheatreFight::FPairOffset Chosen;
		GL1Pass = LogAssetLines(Asset, MeshToActorGuess, Model, Chosen);
		if (!GL1Pass)
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("=== Theatre.Fight.Probe END: L1 FAIL (nothing spawned) ==="));
			return;
		}
		if (bPsiaOnly)
		{
			UE_LOG(LogTheatreFightProbe, Log, TEXT("=== Theatre.Fight.Probe END: L1 PASS (psiaonly=1: L2-L5 not run) ==="));
			return;
		}

		// World refusals (the ragdoll spike's set).
		if (FFixedStepClock::IsAnyEngaged())
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("REFUSED: the FApp fixed step is owned by another run (a bake or a spike)."));
			return;
		}
		if (FTheatreEditorPhysicsStepper::IsEngaged())
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("REFUSED: the editor physics stepper is engaged by %d user(s) - the probe would not own its physics."), FTheatreEditorPhysicsStepper::NumUsers());
			return;
		}
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("REFUSED: no editor world."));
			return;
		}
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (ProbeTouchesSq01(It->RootLayer.FilePath))
			{
				UE_LOG(LogTheatreFightProbe, Error, TEXT("REFUSED: the loaded stage %s is under sq01 - sq01 is off-limits."), *It->RootLayer.FilePath);
				return;
			}
		}
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				UE_LOG(LogTheatreFightProbe, Error, TEXT("REFUSED: a character proxy (%s) already exists in the world (the stepper steps every dynamic body) - close the bake / spike that owns it."), *It->GetName());
				return;
			}
		}

		FTSTicker::GetCoreTicker().RemoveTicker(G.TickerHandle);
		G = FState();
		G.World = World;
		G.Dt = 1.0 / GProbeHz;
		G.OffDt = FOffDtCounter(static_cast<float>(G.Dt));
		G.PreRollSteps = FMath::Max(1, FMath::RoundToInt(GProbePreRollSeconds / G.Dt));
		G.HoldSteps = FMath::RoundToInt(HoldSec / G.Dt);
		G.AfterSteps = FMath::Max(1, FMath::RoundToInt(AfterSec / G.Dt));
		G.Victim = Victim;
		G.Model = Model;
		G.Asset = MoveTemp(Asset);
		G.StartWall = FPlatformTime::Seconds();
		G.LastTickWall = G.StartWall;
		FString Warning;
		G.GroundIgnored = GatherCharacterComponents(World, &Warning);
		if (!Warning.IsEmpty())
		{
			UE_LOG(LogTheatreFightProbe, Warning, TEXT("  %s"), *Warning);
		}
		if (!GProbeClock.Engage(G.Dt))
		{
			UE_LOG(LogTheatreFightProbe, Error, TEXT("REFUSED: the FApp fixed step is owned by another run."));
			G = FState();
			return;
		}
		G.bActive = true;
		G.bPendingSpawn = true;
		G.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnPostActorTick);
		G.CleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnWorldCleanup);
		G.ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		G.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnCoreTick));
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			const FDelegateHandle H = It->OnStageChanged.AddLambda([]()
			{
				if (G.bActive && G.PendingAbort.IsEmpty())
				{
					G.PendingAbort = TEXT("a USD stage was (re)opened mid-run");
				}
			});
			G.StageHooks.Add(TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>(*It, H));
		}
	}

	static void Cancel(const TArray<FString>&)
	{
		if (!G.bActive)
		{
			UE_LOG(LogTheatreFightProbe, Log, TEXT("Theatre.Fight.Probe is not running."));
			return;
		}
		const ATheatreCharacterProxy* Vic = G.V.Actor.Get();
		UE_LOG(LogTheatreFightProbe, Log, TEXT("  CANCEL requested: played %d, armed %d, victim ragdolling %d"), G.PlayStep != INDEX_NONE ? 1 : 0, G.ArmStep != INDEX_NONE ? 1 : 0, (Vic && Vic->IsRagdolling()) ? 1 : 0);
		Finish(TEXT("cancelled by user"), false);
	}

	static FAutoConsoleCommand GFightProbeCmd(
		TEXT("Theatre.Fight.Probe"),
		TEXT("Directed fights v1 probe (doc 95 C0). Usage: Theatre.Fight.Probe x y z [yaw=0] [psia=<object path>] [model=gasp|track] [hold=0] [after=1.5] [psiaonly=1]. ")
		TEXT("x y z yaw = the victim's feet + facing; the attacker is placed from the interaction asset's offset. Logs FIGHT PROBE L1 PSIA / L2 PLAY / L3 NOTIFY / L4 PHYSICS / L5 RECORD (PASS/FAIL) ")
		TEXT("plus PAIR / CLIP / CONTACT / POP info lines. Writes nothing to USD."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));

	static FAutoConsoleCommand GFightProbeCancelCmd(
		TEXT("Theatre.Fight.Probe.Cancel"),
		TEXT("Stops a running Theatre.Fight.Probe: the victim's ragdoll stopped (stepper released), both proxies destroyed, the fixed step restored."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Cancel));
}
