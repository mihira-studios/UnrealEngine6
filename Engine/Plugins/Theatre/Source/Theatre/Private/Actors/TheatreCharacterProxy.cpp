// Copyright 2026 Mihira Visual Labs

#include "Actors/TheatreCharacterProxy.h"

#include "MotionWarpingComponent.h"
#include "TheatreStageSettings.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeLock.h"
#include "NavigationSystem.h"
#include "Physics/TheatreEditorPhysicsStepper.h"
#include "Physics/TheatreStageCollision.h"
#include "TheatreGround.h"
#include "USDStageActor.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/UnrealType.h"
// SP2 get-up (2026-10-12). PoseSearch is a direct dependency (Theatre.Build.cs). The Chooser header comes through PoseSearch's PUBLIC
// dependency (include path only - UBT links direct dependencies only): only its inline code and virtuals are used, see EvaluateGetUpChooser.
#include "IObjectChooser.h"
#include "PoseSearch/AnimNode_PoseSearchHistoryCollector.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreCharacterProxy, Log, All);

ATheatreCharacterProxy::ATheatreCharacterProxy()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	// NOBODY POSSESSES THIS PAWN, AND THAT HAS TO BE SAID EXPLICITLY.
	//
	// APawn's own default is AutoPossessAI = EAutoPossessAI::PlacedInWorld (Pawn.cpp:53). These
	// proxies are spawned rather than placed, so today that default would not fire — but it is one
	// editor drag-and-drop away from spawning an AIController that fights UTheatreNavDriverComponent
	// for the transform, and the symptom would be a character that drifts or jitters with nothing in
	// the nav log to explain it. Disabled outright.
	//
	// bUseControllerRotationYaw is already false on APawn (Pawn.cpp:99) and is pinned here for the
	// same reason: the driver owns yaw, and a controller feeding rotation in would silently compete
	// with UpdateOrientation and with every authored standing turn.
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	Collider = CreateDefaultSubobject<UBoxComponent>(TEXT("Collider"));
	RootComponent = Collider;

	// The one and only INavMovementInterface implementer. See the header note — a second one steals
	// the PathFollowing binding silently.
	NavDriver = CreateDefaultSubobject<UTheatreNavDriverComponent>(TEXT("NavDriver"));
	NavDriver->SetUpdatedComponent(Collider);

	// Carried over from ATheatreActor unchanged, INCLUDING the fact that these literals are wrong —
	// AgentHeight 50 is off by roughly 3x for a biped. The drive harness overrides all three from the
	// CVars the navmesh was actually built with, and that override stays the single place the real
	// numbers live. They also size the driver's ground probe window, so a caller that skips the
	// override gets a probe sized for a 50cm agent.
	NavDriver->NavAgentProps.bCanWalk = true;
	NavDriver->NavAgentProps.AgentRadius = 50;
	NavDriver->NavAgentProps.AgentHeight = 50;
	NavDriver->NavAgentProps.AgentStepHeight = 20;

	PathFollowingComponent = CreateDefaultSubobject<UTheatrePathFollowingComponent>(TEXT("PathFollowingComponent"));

	// THE MESH AND WARP COMPONENTS ARE BUILT HERE, NOT AT RUNTIME. The Blueprint child sets the asset
	// and anim class on them (see the header). Created AFTER the driver on purpose - neither
	// implements INavMovementInterface, but construction order is what FindComponentByInterface
	// walks, and the driver staying first keeps that rule true by construction rather than by luck.
	SkelComp = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkelComp"));
	SkelComp->SetupAttachment(Collider);

	// The -90 degree yaw is the mesh's own authoring convention, NOT a facing correction. The
	// trajectory predictor READS it back (GetMeshFrameOffset) and applies it to every facing it
	// reports, because pose search compares facings in the mesh's frame. Change it here and the
	// predictor follows; do not "compensate" for it anywhere else.
	SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	SeatMeshOnFeet();

	MotionWarping = CreateDefaultSubobject<UMotionWarpingComponent>(TEXT("MotionWarping"));

	// Ragdoll pose path (see the header's RAGDOLL block). Configured here, registered DISABLED in RegisterActorTickFunctions,
	// enabled + wired only by StartRagdoll. TG_PostPhysics: after TG_EndPhysics, whose end waits for every EndPhysics tick's
	// completion - including the mesh's own (parallel) EndPhysics blend - so the two blends never overlap.
	for (FTheatreRagdollPoseTickFunction* T : { &RagdollBlendTick, &RagdollFlipTick })
	{
		T->bCanEverTick = true;
		T->bStartWithTickEnabled = false;
		T->TickGroup = TG_PostPhysics;
		T->EndTickGroup = TG_PostPhysics;
		T->bRunOnAnyThread = false;     // BlendInPhysicsInternal check()s the game thread
		T->bAllowTickBatching = false;  // the parallel blend parks on THIS function's own completion handle
	}
	RagdollBlendTick.Stage = ETheatreRagdollPoseStage::Blend;
	RagdollFlipTick.Stage = ETheatreRagdollPoseStage::Flip;
}

void ATheatreCharacterProxy::PostInitializeComponents()
{
	Super::PostInitializeComponents();

	// See the header for why this is here and not in BeginPlay. Set unconditionally: on a proxy with
	// no mesh asset the flag costs nothing, and gating it on the asset would re-create the old bug
	// for any mesh assigned later through MakeCharacter (which sets it again, idempotently).
	if (SkelComp)
	{
		SkelComp->SetUpdateAnimationInEditor(true);

		// THE MESH TICKS AFTER THE DRIVER, AND THAT IS A THREAD-SAFETY RULE, NOT A TIDINESS ONE.
		//
		// With DDCVar.ThreadSafeAnimationUpdate.Enable on, the locomotion ABP runs the trajectory
		// predictor on an animation WORKER (FParallelAnimationEvaluationTask, dispatched from this
		// mesh's tick). The predictor reads the driver's location, velocity, facing, approach stop and
		// standing-action state, and PathFollowing's path. The worker is only guaranteed to finish
		// before the mesh's own tick completes (SkeletalMeshComponent.cpp:3091-3096,
		// DontCompleteUntil) - NOT before other ticks in the same group start. Without this
		// prerequisite the mesh and the driver tick in arbitrary order, and on a frame where the
		// mesh goes first the predictor reads the driver while the game thread is writing it: a torn
		// vector or a half-updated standing action, i.e. one wrong forecast that looks exactly like a
		// motion-matching glitch. The driver already ticks after PathFollowing (its BeginPlay), so
		// this one edge sequences all three. The group drive's per-agent logic runs from the core
		// ticker, outside the world tick (LaunchEngineLoop.cpp:6103 vs 5859), and cannot overlap.
		if (NavDriver)
		{
			SkelComp->AddTickPrerequisiteComponent(NavDriver);
		}
	}

	// P2: after SkelComp's own wiring, so the visible mesh's prerequisite chain is driver -> sim -> visible.
	SetupDualRig();
}

void ATheatreCharacterProxy::MakeCharacter(USkeletalMesh* Mesh)
{
	// AN OVERRIDE ON TOP OF THE BLUEPRINT, NO LONGER A CONSTRUCTION STEP. This used to create the
	// motion-warping and mesh components with AddComponentByClass(bDeferredFinish=false) - which
	// already registers - and then called RegisterComponent again: the "Already registered.
	// Aborting." warning pair on every spawn. Both components are default subobjects now.
	if (!SkelComp)
	{
		return;
	}

	// P2 FIX (2026-10-10): PostInitializeComponents does NOT run for an actor spawned into the EDITOR world -
	// AActor::PostActorConstruction (Actor.cpp:4436-4446) gates Pre/Initialize/PostInitializeComponents on
	// World->AreActorsInitialized(), which only InitializeActorsForPlay sets (game worlds). Every Theatre proxy is
	// spawned into the editor world, so the PostInitializeComponents call never wired the dual rig: the first bake on
	// the dual-mesh Blueprint failed with "capture mesh mismatch ... the spawned proxy is single", and no RIG line was
	// logged. Every spawn path calls MakeCharacter (bake, read-back spike, nav drive, group drive), so wire it here.
	// SetupDualRig is idempotent (re-finds by name; tick prerequisites are AddUnique).
	//
	// The SkelComp -> NavDriver prerequisite from PostInitializeComponents has the SAME problem (the thread-safety rule
	// described there - the ABP's worker-thread trajectory predictor must not read the driver mid-write), so it is
	// re-added here too, BEFORE SetupDualRig so the chain is driver -> sim -> visible. Fixed 2026-10-10 as its own
	// slice, ahead of the P5 baseline re-record: it changes tick order, so the baseline must be recorded after it.
	if (NavDriver)
	{
		SkelComp->AddTickPrerequisiteComponent(NavDriver);
		UE_LOG(LogTheatreCharacterProxy, Log, TEXT("[Proxy] %s tick order: %s after %s (prerequisites %d)"),
			*GetName(), *SkelComp->GetName(), *NavDriver->GetName(), SkelComp->PrimaryComponentTick.GetPrerequisites().Num());
	}
	SetupDualRig();

	if (Mesh && SkelComp->GetSkeletalMeshAsset() != Mesh)
	{
		// P2: with a dual rig SkelComp is the SIM mesh, and the visible child retargets FROM it with a retargeter chosen
		// for the Blueprint's sim skeleton (RTG_UEFN_to_UE5_Mannequin). A per-character override (the settings'
		// SimulationSkeletalMesh, or a USD character's own mesh) lands on the sim mesh and the retarget source changes
		// under the retargeter. Not refused (pre-P2 behaviour is kept) - said out loud.
		if (VisibleMeshComp)
		{
			UE_LOG(LogTheatreCharacterProxy, Warning,
				TEXT("[Proxy] %s MakeCharacter replaces the SIM mesh %s with %s on a dual-mesh proxy - the visible mesh %s retargets from the sim mesh, so its retargeter must match %s's skeleton."),
				*GetName(), *GetPathNameSafe(SkelComp->GetSkeletalMeshAsset()), *GetPathNameSafe(Mesh), *VisibleMeshComp->GetName(), *GetNameSafe(Mesh));
		}
		SkelComp->SetSkeletalMesh(Mesh);
	}

	// Transitional: the ABP belongs on the Blueprint child (it only works with the interface that
	// child implements). The setting is honoured while it is still set so an ini that predates the
	// move keeps animating; clear it once the Blueprint's SkelComp carries the anim class.
	if (const TSubclassOf<UAnimInstance> TtrCharAnimOverride = UTheatreStageSettings::Get().SimulationAnimBlueprintClass)
	{
		if (SkelComp->GetAnimClass() != TtrCharAnimOverride)
		{
			SkelComp->SetAnimInstanceClass(TtrCharAnimOverride);
		}
	}

	SeatMeshOnFeet();

	// Idempotent with PostInitializeComponents; repeated so a proxy dressed after spawn by any other
	// path cannot end up with a mesh that never ticks its animation in the editor world.
	SkelComp->SetUpdateAnimationInEditor(true);

	// RE-INITIALISE THE ANIM INSTANCE ON THE FINISHED PAWN. Measured 2026-09-24: with the ABP set on
	// the Blueprint's SkelComp instead of via SetAnimInstanceClass here, characters moved but did not
	// animate. With a Blueprint-default anim class the instance is created and initialised at
	// OnRegister -> InitializeOnRegister -> InitAnim(true) (SkeletalMeshComponent.cpp:1036), which is
	// INSIDE PostSpawnInitialize - before the Blueprint's construction and PostInitializeComponents.
	// The old path created it here, after SpawnActor had returned a fully built pawn, and that is the
	// only ordering ever observed to animate. The ABP's BlueprintInitializeAnimation /
	// InitializeMoverPredictor query the pawn through BPI_SandboxCharacter_Pawn, so initialising
	// against a half-built one plausibly caches a failure. UNPROVEN - hence the probe: if "before"
	// shows a live instance of the right class with editor update on, and the fix works, init timing
	// was the cause. With an existing instance of the same class this re-runs InitializeAnimation
	// (the bForceReinit branch, SkeletalMeshComponent.cpp:1352) rather than spawning a new one.
	const UAnimInstance* Before = SkelComp->GetAnimInstance();
#if WITH_EDITOR
	const int32 UpdateInEditor = SkelComp->GetUpdateAnimationInEditor() ? 1 : 0;
#else
	const int32 UpdateInEditor = -1;
#endif
	UE_LOG(LogTheatreCharacterProxy, Log,
		TEXT("[Proxy] %s MakeCharacter PROBE before re-init: registered=%d mode=%d animClass=%s instance=%s updateInEditor=%d"),
		*GetName(), SkelComp->IsRegistered() ? 1 : 0, static_cast<int32>(SkelComp->GetAnimationMode()),
		*GetNameSafe(SkelComp->GetAnimClass()), *GetNameSafe(Before), UpdateInEditor);

	SkelComp->InitAnim(/*bForceReinit=*/true);

	const UAnimInstance* After = SkelComp->GetAnimInstance();
	UE_LOG(LogTheatreCharacterProxy, Log,
		TEXT("[Proxy] %s MakeCharacter PROBE after re-init: instance=%s (same object=%d)"),
		*GetName(), *GetNameSafe(After), (Before == After) ? 1 : 0);

	// P2: the visible mesh re-initialised AFTER the sim mesh - the order the montage spike's rig=dual measured
	// (BuildDualRig: sim InitAnim, then visible InitAnim). Its first init ran at registration, inside the spawn,
	// before this sim re-init; re-running it here re-resolves the retarget node against the finished sim mesh.
	if (VisibleMeshComp)
	{
		VisibleMeshComp->InitAnim(/*bForceReinit=*/true);
	}
}

void ATheatreCharacterProxy::SetAgentExtent(float RadiusCm, float HalfHeightCm)
{
	if (!Collider)
	{
		return;
	}

	Collider->SetBoxExtent(FVector(RadiusCm, RadiusCm, HalfHeightCm));
	SeatMeshOnFeet();
}

void ATheatreCharacterProxy::SeatMeshOnFeet()
{
	// ORDER-INDEPENDENT ON PURPOSE. The formation spawn calls MakeCharacter BEFORE it sizes the
	// collider, so a one-shot offset in MakeCharacter would bake in UBoxComponent's default 32cm
	// extent. Both entry points call this, whichever runs last wins, and the result is the same.
	//
	// Unscaled extent: the relative location is expressed in the collider's own space, which already
	// carries its scale.
	if (!SkelComp || !Collider)
	{
		return;
	}

	SkelComp->SetRelativeLocation(FVector(0.0, 0.0, -Collider->GetUnscaledBoxExtent().Z));
}

// ---- P2 dual-mesh proxy (doc 77 §P2). Ported from the montage spike's rig=dual (BuildDualRig / LogRig / ProbeDualRig). --

const FName ATheatreCharacterProxy::VisibleMeshComponentName(TEXT("VisibleManny"));

const USkeletalMeshComponent* ATheatreCharacterProxy::FindVisibleMeshTemplate(UClass* ProxyClass)
{
	if (!ProxyClass || !ProxyClass->IsChildOf(ATheatreCharacterProxy::StaticClass()))
	{
		return nullptr;
	}
	// UE 5.8 Actor.cpp: walks the CDO's native components, then every SCS node of each Blueprint class in the hierarchy via
	// GetActualComponentTemplate (so a child Blueprint's override of an inherited VisibleManny wins), matching the name with
	// UActorComponent::ComponentTemplateNameSuffix ("_GEN_VARIABLE") stripped - i.e. the Blueprint variable name, which is
	// the runtime component name SetupDualRig matches.
	return AActor::GetActorClassDefaultComponentByName<USkeletalMeshComponent>(TSubclassOf<AActor>(ProxyClass), VisibleMeshComponentName);
}

namespace TheatreCharacterProxyPrivate
{
	static FString TickText(const USkeletalMeshComponent* C)
	{
		if (!C)
		{
			return TEXT("<none>");
		}
		FString Pre;
		for (const FTickPrerequisite& P : C->PrimaryComponentTick.GetPrerequisites())
		{
			Pre += FString::Printf(TEXT(" %s"), *GetNameSafe(P.PrerequisiteObject.Get()));
		}
		const UEnum* E = StaticEnum<ETickingGroup>();
		return FString::Printf(TEXT("tick group %s, enabled %d, prerequisites [%s ]"),
			E ? *E->GetNameStringByValue(static_cast<int64>(C->PrimaryComponentTick.TickGroup.GetValue())) : TEXT("?"),
			C->IsComponentTickEnabled() ? 1 : 0, *Pre);
	}

	static FString MeshText(const USkeletalMeshComponent* C)
	{
		if (!C)
		{
			return TEXT("<none>");
		}
		const USkeletalMesh* M = C->GetSkeletalMeshAsset();
		const UEnum* Vbato = StaticEnum<EVisibilityBasedAnimTickOption>();
#if WITH_EDITOR
		const int32 UpdateInEditor = C->GetUpdateAnimationInEditor() ? 1 : 0;
#else
		const int32 UpdateInEditor = -1;
#endif
		return FString::Printf(TEXT("%s: mesh %s (skeleton %s, %d bones) anim %s | visible %d VisibilityBasedAnimTickOption %s URO %d forcedLOD %d updateInEditor %d | attach parent %s rel T=%s R=%s | tags [%s] | %s"),
			*C->GetName(), *GetPathNameSafe(M), *GetPathNameSafe(M ? M->GetSkeleton() : nullptr), M ? M->GetRefSkeleton().GetNum() : 0,
			*GetNameSafe(C->AnimClass.Get()), C->IsVisible() ? 1 : 0,
			Vbato ? *Vbato->GetNameStringByValue(static_cast<int64>(C->VisibilityBasedAnimTickOption)) : TEXT("?"),
			C->bEnableUpdateRateOptimizations ? 1 : 0, C->GetForcedLOD(), UpdateInEditor,
			*GetNameSafe(C->GetAttachParent()), *C->GetRelativeLocation().ToCompactString(), *C->GetRelativeRotation().ToCompactString(),
			*FString::JoinBy(C->ComponentTags, TEXT(","), [](const FName& N) { return N.ToString(); }), *TickText(C));
	}
}

void ATheatreCharacterProxy::SetupDualRig()
{
	using namespace TheatreCharacterProxyPrivate;

	VisibleMeshComp = nullptr;
	if (!SkelComp)
	{
		return;
	}

	// BY EXACT NAME ONLY. A "first child skeletal mesh of SkelComp" fallback would silently adopt the next thing anyone
	// attaches there (a prop, a weapon) as the body P3 captures. The component TAG cannot be the key either:
	// ABP_GenericRetarget reads the FIRST tag as the retargeter's asset name ("IF THERE IS NO TAG, THE CHARACTER WILL
	// NOT RETARGET"), so a Theatre tag placed first would break retargeting with no error.
	TInlineComponentArray<USkeletalMeshComponent*> Skels(this);
	USkeletalMeshComponent* Found = nullptr;
	TArray<FString> Others;
	for (USkeletalMeshComponent* C : Skels)
	{
		if (!C || C == SkelComp)
		{
			continue;
		}
		if (C->GetFName() == VisibleMeshComponentName)
		{
			Found = C;
		}
		else
		{
			Others.Add(C->GetName());
		}
	}
	if (!Found)
	{
		// The pre-P2 Blueprint has exactly one skeletal mesh (SkelComp): this branch is silent for it.
		if (Others.Num() > 0)
		{
			UE_LOG(LogTheatreCharacterProxy, Warning,
				TEXT("RIG [%s] no component named '%s', but other skeletal mesh component(s) exist [%s] - NOT treated as the visible mesh (a misnamed VisibleManny?). Single-mesh proxy: capture/measure read %s."),
				*GetName(), *VisibleMeshComponentName.ToString(), *FString::Join(Others, TEXT(", ")), *SkelComp->GetName());
		}
		return;
	}
	VisibleMeshComp = Found;
	USkeletalMeshComponent* Sim = SkelComp;
	USkeletalMeshComponent* Vis = Found;

	// ---- Structural checks: each one, if wrong, renders/measures something else silently. Reported, not fixed:
	// they are Blueprint content the lead owns.
	TArray<FString> Bad;
	if (Vis->GetAttachParent() != Sim)
	{
		// RetargetFrom = ParentSkeletalMeshComponent walks GetAttachParent to the FIRST skeletal mesh ancestor
		// (AnimNode_RetargetPoseFromMesh.cpp:362-377).
		Bad.Add(FString::Printf(TEXT("attach parent is %s, not the sim mesh %s (the retarget node's source search walks the attach parents)"),
			*GetNameSafe(Vis->GetAttachParent()), *Sim->GetName()));
	}
	if (!Vis->GetRelativeTransform().Equals(FTransform::Identity, 1e-4))
	{
		Bad.Add(FString::Printf(TEXT("relative transform is %s, not identity"), *Vis->GetRelativeTransform().ToHumanReadableString()));
	}
	if (Vis->ComponentTags.Num() == 0 || Vis->ComponentTags[0].IsNone())
	{
		Bad.Add(TEXT("no component tag - ABP_GenericRetarget picks its retargeter from the FIRST tag; with none the visible mesh stays in its reference pose"));
	}
	if (!Vis->GetSkeletalMeshAsset() || !Vis->GetAnimClass())
	{
		Bad.Add(FString::Printf(TEXT("mesh %s / anim class %s missing"), *GetPathNameSafe(Vis->GetSkeletalMeshAsset()), *GetNameSafe(Vis->GetAnimClass())));
	}
	if (!Vis->IsVisible())
	{
		Bad.Add(TEXT("the visible mesh is not Visible"));
	}

	// ---- Wiring C++ owns, enforced on EVERY dual proxy so a Blueprint omission cannot change the result. Values are
	// BuildDualRig's (the configuration the spike measured). Each correction of a Blueprint value is listed.
	TArray<FString> Fixed;
	if (Sim->IsVisible())
	{
		// GASP: AC_VisualOverrideManager SetVisibility(false) on the UEFN mesh, NOT propagated (the visible mesh is its
		// child). Visible, not bHiddenInGame: Theatre runs in the EDITOR world, where bHiddenInGame hides nothing.
		Sim->SetVisibility(false, /*bPropagateToChildren=*/false);
		Fixed.Add(TEXT("sim SetVisibility(false, no propagate)"));
	}
	// A hidden mesh with the default option does not refresh its bones, and the visible mesh copies the sim mesh's
	// component-space pose: without RefreshBones it would retarget a stale pose. Both, as BuildDualRig sets both.
	for (USkeletalMeshComponent* C : { Sim, Vis })
	{
		if (C->VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
		{
			C->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			Fixed.Add(FString::Printf(TEXT("%s VisibilityBasedAnimTickOption=AlwaysTickPoseAndRefreshBones"), *C->GetName()));
		}
	}
	if (Vis->bEnableUpdateRateOptimizations)
	{
		Vis->bEnableUpdateRateOptimizations = false;
		Fixed.Add(TEXT("visible URO off"));
	}
	// LOD 0 on BOTH (SetForcedLOD(1) == LOD 0): the retarget source and the required-bones lookup for a warp-point bone
	// ('attach') must not depend on a LOD picked from a mesh that is never rendered. The baker / read-back already
	// force it on the sim mesh per run; this makes it hold for every consumer (the montage path, the group drive).
	for (USkeletalMeshComponent* C : { Sim, Vis })
	{
		if (C->GetForcedLOD() != 1)
		{
			C->SetForcedLOD(1);
			Fixed.Add(FString::Printf(TEXT("%s forcedLOD=1 (LOD 0)"), *C->GetName()));
		}
	}
	// Never a ground / navigation / overlap participant (the driver's probe ignores the owner anyway).
	if (Vis->GetCollisionEnabled() != ECollisionEnabled::NoCollision || Vis->GetGenerateOverlapEvents() || Vis->CanEverAffectNavigation())
	{
		Vis->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Vis->SetGenerateOverlapEvents(false);
		Vis->SetCanEverAffectNavigation(false);
		Fixed.Add(TEXT("visible collision/overlap/navigation off"));
	}
	// Same reason as SkelComp's (PostInitializeComponents): nothing animates in the editor world without it, and the
	// setter is a silent no-op on an unregistered component - registered by now.
	Vis->SetUpdateAnimationInEditor(true);
	// THE DETERMINISM EDGE (BuildDualRig's argument, UE 5.8 source): the retarget node copies the sim mesh's
	// component-space pose on the game thread in the visible mesh's PreUpdate; the sim's step-n pose is only there once
	// its parallel evaluation has COMPLETED, which is what a dependent tick waits on. Without this edge the copy reads
	// step n or n-1 depending on task scheduling - a one-step lag that flips between runs. GASP adds it in BP_Manny's
	// BeginPlay; here, so it cannot be missed (and BeginPlay may never run in the editor world).
	Vis->AddTickPrerequisiteComponent(Sim);

	const USkeletalMeshComponent* FirstFound = FindComponentByClass<USkeletalMeshComponent>();
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RIG [%s] dual-mesh proxy: SIM (anim, montages, warping, root motion, pose search, trajectory frame) %s"), *GetName(), *MeshText(Sim));
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RIG [%s] dual-mesh proxy: VISIBLE (render, capture, measure, bounds) %s"), *GetName(), *MeshText(Vis));
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RIG [%s] wiring applied: %s | first-found skeletal mesh (legacy lookups) = %s%s"), *GetName(),
		Fixed.Num() ? *FString::Join(Fixed, TEXT("; ")) : TEXT("none needed (the Blueprint already matches)"), *GetNameSafe(FirstFound),
		FirstFound == Sim ? TEXT(" (the sim mesh)") : TEXT(" (NOT the sim mesh - any remaining FindComponentByClass<USkeletalMeshComponent> site reads the visible mesh)"));
	if (Bad.Num() > 0)
	{
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RIG [%s] dual-mesh proxy MISCONFIGURED (Blueprint): %s"), *GetName(), *FString::Join(Bad, TEXT("; ")));
	}
}

bool ATheatreCharacterProxy::ProbeVisibleRetarget(const TCHAR* Context) const
{
	const USkeletalMeshComponent* Sim = SkelComp;
	const USkeletalMeshComponent* Vis = VisibleMeshComp;
	if (!Sim || !Vis)
	{
		return true; // single-mesh proxy: nothing retargets, nothing to report
	}

	// The node is read by reflection (Theatre does not depend on IKRig; no Build.cs change). Expected: the retargeter
	// whose asset NAME is the component's first tag (ABP_GenericRetarget's own rule: "the tag is simply the name of the
	// desired IK Retargeter asset"), and the sim mesh as the source it resolved.
	const FName WantName = Vis->ComponentTags.Num() > 0 ? Vis->ComponentTags[0] : NAME_None;
	const UAnimInstance* VisAnim = Vis->GetAnimInstance();
	bool bOk = false;
	int32 Nodes = 0;
	FString Out;
	if (VisAnim)
	{
		for (TFieldIterator<FStructProperty> It(VisAnim->GetClass()); It; ++It)
		{
			const UScriptStruct* S = It->Struct;
			if (!S || S->GetFName() != FName(TEXT("AnimNode_RetargetPoseFromMesh")))
			{
				continue;
			}
			++Nodes;
			const void* Node = It->ContainerPtrToValuePtr<void>(VisAnim);
			const FObjectPropertyBase* AssetP = CastField<FObjectPropertyBase>(S->FindPropertyByName(TEXT("IKRetargeterAsset")));
			const FObjectPropertyBase* SrcP = CastField<FObjectPropertyBase>(S->FindPropertyByName(TEXT("SourceMeshComponent")));
			const UObject* Asset = AssetP ? AssetP->GetObjectPropertyValue_InContainer(Node) : nullptr;
			const UObject* Src = SrcP ? SrcP->GetObjectPropertyValue_InContainer(Node) : nullptr;
			const bool bThis = Asset && !WantName.IsNone() && Asset->GetFName() == WantName && Src == Sim;
			bOk |= bThis;
			Out += FString::Printf(TEXT(" [node %s: IKRetargeterAsset=%s, SourceMeshComponent=%s%s]"), *It->GetName(), *GetPathNameSafe(Asset),
				*GetFullNameSafe(Src), bThis ? TEXT(" = EXPECTED") : TEXT(" != expected"));
		}
	}
	if (!VisAnim)
	{
		Out = TEXT(" no AnimInstance on the visible mesh");
	}
	else if (Nodes == 0)
	{
		Out = FString::Printf(TEXT(" NO AnimNode_RetargetPoseFromMesh property on %s"), *VisAnim->GetClass()->GetName());
	}

	auto Gap = [Sim, Vis](const TCHAR* Bone)
	{
		return FVector::Dist(Sim->GetSocketLocation(FName(Bone)), Vis->GetSocketLocation(FName(Bone)));
	};
	const FString Line = FString::Printf(TEXT("RIG STEP0 [%s] %s %s (want retargeter '%s' from %s):%s | visible vs sim: pelvis %.3f cm, hand_l %.3f cm, hand_r %.3f cm, foot_l %.3f cm, foot_r %.3f cm"),
		Context, *GetName(), bOk ? TEXT("RETARGETING") : TEXT("NOT RETARGETING"), *WantName.ToString(), *Sim->GetName(), *Out,
		Gap(TEXT("pelvis")), Gap(TEXT("hand_l")), Gap(TEXT("hand_r")), Gap(TEXT("foot_l")), Gap(TEXT("foot_r")));
	if (bOk)
	{
		UE_LOG(LogTheatreCharacterProxy, Log, TEXT("%s"), *Line);
	}
	else
	{
		// Warning here (read-only probe). P3: the CAPTURING callers (baker record step 0, read-back OnSample) turn a false
		// return on a dual rig into a hard refusal - a non-retargeting visible mesh is a reference pose.
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("%s - the visible mesh is in its reference pose (ABP_GenericRetarget's async load of the tagged retargeter has not landed, or the parent search failed)."), *Line);
	}
	return bOk;
}

// ---- Ragdoll (SP2 -> production; see the header's RAGDOLL block). ---------------------------------------------------

namespace TheatreCharacterProxyPrivate
{
	static const FName GRagdollProfile(TEXT("Ragdoll"));
	// GASP's Get_RagdollTransform reads the literal "pelvis" (doc 78 F1); PA_UEFN_Mannequin has a body on it.
	static const FName GRagdollPelvisBone(TEXT("pelvis"));

	// Follow trace window, doc 78 §2.6's numbers: from the pelvis body 50 cm up to 300 cm down, stage ground only. A miss holds
	// the collider's Z (counted, logged once) rather than inventing a ground.
	static constexpr double GFollowTraceUpCm = 50.0;
	static constexpr double GFollowTraceDownCm = 300.0;

	// Rest rule: doc 78 §2.7 = doc 71 S2 step 2 (Architect proposal), the default the lead kept for Q2 until GASP's own
	// Ragdoll_UpdateBehaviors / NPC_GetupCheck numbers are read (doc 78 §4.3b). Seconds are converted to steps with the run's
	// fixed dt (step-counted, never wall-clock).
	static constexpr double GRestPelvisSpeedCmS = 2.0;
	static constexpr double GRestMaxBodySpeedCmS = 10.0;
	static constexpr double GRestHoldSeconds = 0.5;
	static constexpr double GRestCapSeconds = 6.0;

	// SP2 GET-UP (2026-10-12): GASP's OWN numbers, read from SandboxCharacter_Mover_Ragdoll's COMPILED BLUEPRINT BYTECODE (Kismet script
	// disassembled from the uasset; export / offset list in RUN-STATE "SP2 GET-UP"). Literals, not tuning.
	static const FName GRagdollSpine05Bone(TEXT("spine_05"));     // Get_RagdollTransform GetBoneTransform('spine_05'); Ragdoll_UpdateVelocities 'Spine_05'
	static constexpr double GGaspYawFreezeSeconds = 0.25;          // TriggerRagdoll: FreezeCapsuleRotation = true -> RetriggerableDelay(0.25) -> false
	static constexpr double GGaspRollingComSpeedCmS = 150.0;       // Ragdoll_PlayRollingGetups: VSizeXY(Ragdoll_COM_Velocity) > 150.0
	static constexpr double GGaspRollingNormalTolerance = 1.0e-4;  // Get_RagdollTargetOrientation: Normal(MakeVector(vx, vy, 0), 0.0001)
	static constexpr double GGaspRestSpeedCmS = 10.0;              // NearlyEqual_FloatFloat(Ragdoll_Speed, 0, 10); Ragdoll_Speed = VSize(v(Spine_05))
	static constexpr double GGaspRestDelaySeconds = 3.0;           // NPC_GetupCheck: DoOnce -> Delay(3.0) -> re-check -> ExitRagdoll
	static const TCHAR* GGetUpChooserPath = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Ragdoll/CHT_GetUpMontages.CHT_GetUpMontages");

	static const TCHAR* YawRuleText(ETheatreRagdollYawRule R)
	{
		switch (R)
		{
		case ETheatreRagdollYawRule::Off:    return TEXT("off (location only)");
		case ETheatreRagdollYawRule::Gasp:   return TEXT("gasp (Get_RagdollTargetOrientation read from GASP's bytecode - doc 78 Q1, lead to confirm)");
		case ETheatreRagdollYawRule::Frozen: return TEXT("frozen (trigger yaw held - doc 78 Q1 fallback)");
		}
		return TEXT("?");
	}

	static const TCHAR* RestRuleText(ETheatreRagdollRestRule R)
	{
		return R == ETheatreRagdollRestRule::Gasp
			? TEXT("gasp (|v spine_05| <= 10 cm/s -> 3.0 s Delay -> still <= 10)")
			: TEXT("doc71 (pelvis < 2 cm/s AND every body < 10 cm/s for 0.5 s)");
	}

	static const TCHAR* ModeText(ETheatrePawnModeOverride M)
	{
		switch (M)
		{
		case ETheatrePawnModeOverride::None:       return TEXT("None");
		case ETheatrePawnModeOverride::Traversing: return TEXT("Traversing");
		case ETheatrePawnModeOverride::Ragdoll:    return TEXT("Ragdoll");
		case ETheatrePawnModeOverride::GetUp:      return TEXT("GetUp");
		case ETheatrePawnModeOverride::InAir:      return TEXT("InAir");
		}
		return TEXT("?");
	}

	static int32 CountSimulatingBodies(const USkeletalMeshComponent* C)
	{
		int32 N = 0;
		if (C)
		{
			for (const FBodyInstance* B : C->Bodies)
			{
				N += (B && B->IsInstanceSimulatingPhysics()) ? 1 : 0;
			}
		}
		return N;
	}

	static const TCHAR* StepperText(FTheatreEditorPhysicsStepper::EAcquire A)
	{
		switch (A)
		{
		case FTheatreEditorPhysicsStepper::EAcquire::Stepping:  return TEXT("STEPPING (editor world: Theatre advances the solver)");
		case FTheatreEditorPhysicsStepper::EAcquire::NotNeeded: return TEXT("not needed (not an editor-context world: the engine steps it)");
		case FTheatreEditorPhysicsStepper::EAcquire::Refused:   return TEXT("REFUSED");
		}
		return TEXT("?");
	}
}

const FName ATheatreCharacterProxy::GetUpSnapshotName(TEXT("Ragdoll"));
const FName ATheatreCharacterProxy::GetUpPoseHistoryName(TEXT("PoseHistory"));

namespace TheatreCharacterProxyPrivate
{
	static FProperty* FindPrefixedProperty(const UStruct* S, const TCHAR* Prefix)
	{
		for (TFieldIterator<FProperty> It(S); It; ++It)
		{
			if (It->GetName().StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				return *It;
			}
		}
		return nullptr;
	}

	static UObject* ReadObjectField(const UScriptStruct* S, const void* Memory, const TCHAR* Name)
	{
		const FObjectPropertyBase* P = S ? CastField<FObjectPropertyBase>(S->FindPropertyByName(Name)) : nullptr;
		return (P && Memory) ? P->GetObjectPropertyValue_InContainer(Memory) : nullptr;
	}

	/**
	 * doc 78 §2.8 step 4: evaluate GASP's CHT_GetUpMontages exactly as On_RagdollMode_Exit does (bytecode): MakeChooserEvaluationContext
	 * -> AddChooserObjectInput(AnimInstance) -> AddChooserStructInput(IN {PoseHistory, MovementMode = Get_CurrentMovementMode() [OnGround
	 * by then], RollingGetup = Ragdoll_PlayRollingGetups()}) -> AddChooserStructInput(OUT {MontageStartTime = 0}) ->
	 * EvaluateObjectChooserBase(MakeEvaluateChooser(CHT), AnimMontage, false) -> GetChooserStructOutput(2).MontageStartTime.
	 *
	 * NO LINK DEPENDENCY ON THE CHOOSER MODULE. Theatre.Build.cs lists PoseSearch, which re-exports Chooser's INCLUDE path only; UBT links
	 * direct dependencies only (UEBuildModule.cs SetupPrivateLinkEnvironment / SetupPublicLinkEnvironment recurse into static libraries
	 * only). So nothing CHOOSER_API is called: the context is header-inline code, the table's parameter list is read by reflection
	 * (UChooserSignature::ContextData is a UPROPERTY), the FEvaluateChooser wrapper is built from its reflected UScriptStruct and evaluated
	 * through its VIRTUAL ChooseMulti - a vtable call into Chooser.dll, the exact function the Blueprint node ends in
	 * (ChooserFunctionLibrary.cpp:268-306 -> Chooser.cpp:928-931 UChooserTable::EvaluateChooser).
	 * PRODUCTION: add "Chooser" to Theatre.Build.cs (+ the plugin to Theatre.uplugin) and call UChooserTable::EvaluateChooser directly.
	 */
	static UAnimMontage* EvaluateGetUpChooser(UAnimInstance* Anim, const FPoseHistoryReference& History, bool bRolling, FTheatreGetUpResult& Out)
	{
		UObject* Table = LoadObject<UObject>(nullptr, GGetUpChooserPath);
		if (!Table || Table->GetClass()->GetName() != TEXT("ChooserTable"))
		{
			Out.Refusal = FString::Printf(TEXT("%s did not load as a ChooserTable (got %s)"), GGetUpChooserPath, Table ? *Table->GetClass()->GetName() : TEXT("nothing"));
			return nullptr;
		}
		const FArrayProperty* CDProp = FindFProperty<FArrayProperty>(Table->GetClass(), TEXT("ContextData"));
		const FStructProperty* CDInner = CDProp ? CastField<FStructProperty>(CDProp->Inner) : nullptr;
		if (!CDInner || CDInner->Struct != FInstancedStruct::StaticStruct())
		{
			Out.Refusal = FString::Printf(TEXT("%s has no TArray<FInstancedStruct> ContextData (Chooser API changed?)"), *Table->GetName());
			return nullptr;
		}
		FScriptArrayHelper CD(CDProp, CDProp->ContainerPtrToValuePtr<void>(Table));

		FChooserEvaluationContext Ctx;
		TArray<FInstancedStruct> Owned;
		Owned.Reserve(CD.Num()); // the context holds FStructViews INTO these: no reallocation after the first Add
		uint8* InMem = nullptr;
		const UScriptStruct* InStruct = nullptr;
		uint8* OutMem = nullptr;
		const UScriptStruct* OutStruct = nullptr;
		TArray<FString> Params;
		for (int32 I = 0; I < CD.Num(); ++I)
		{
			const FInstancedStruct& Entry = *reinterpret_cast<const FInstancedStruct*>(CD.GetRawPtr(I));
			const UScriptStruct* ES = Entry.GetScriptStruct();
			const FString Kind = ES ? ES->GetName() : FString(TEXT("<empty>"));
			if (Kind == TEXT("ContextObjectTypeClass"))
			{
				const UClass* C = Cast<UClass>(ReadObjectField(ES, Entry.GetMemory(), TEXT("Class")));
				if (!C || !Anim->IsA(C))
				{
					Out.Refusal = FString::Printf(TEXT("%s parameter %d wants an object of class %s; the SIM anim instance is a %s"), *Table->GetName(), I, *GetNameSafe(C), *Anim->GetClass()->GetName());
					return nullptr;
				}
				Ctx.AddObjectParam(Anim);
				Params.Add(FString::Printf(TEXT("[%d] object %s = %s"), I, *C->GetName(), *Anim->GetName()));
			}
			else if (Kind == TEXT("ContextObjectTypeStruct"))
			{
				const UScriptStruct* S = Cast<UScriptStruct>(ReadObjectField(ES, Entry.GetMemory(), TEXT("Struct")));
				if (!S)
				{
					Out.Refusal = FString::Printf(TEXT("%s parameter %d is a struct parameter with no struct"), *Table->GetName(), I);
					return nullptr;
				}
				FInstancedStruct& Mine = Owned.AddDefaulted_GetRef();
				Mine.InitializeAs(S);
				Ctx.AddStructViewParam(FStructView(S, Mine.GetMutableMemory()));
				if (FindPrefixedProperty(S, TEXT("PoseHistory_")))
				{
					InStruct = S;
					InMem = Mine.GetMutableMemory();
				}
				else if (FindPrefixedProperty(S, TEXT("MontageStartTime_")))
				{
					OutStruct = S;
					OutMem = Mine.GetMutableMemory();
				}
				Params.Add(FString::Printf(TEXT("[%d] struct %s"), I, *S->GetName()));
			}
			else
			{
				Out.Refusal = FString::Printf(TEXT("%s parameter %d is a %s - neither a class nor a struct parameter"), *Table->GetName(), I, *Kind);
				return nullptr;
			}
		}
		if (!InStruct || !OutStruct)
		{
			Out.Refusal = FString::Printf(TEXT("%s's parameters {%s} lack the IN struct (a PoseHistory_ field) or the OUT struct (a MontageStartTime_ field) - not the table doc 78 G1/G2 read"),
				*Table->GetName(), *FString::Join(Params, TEXT(", ")));
			return nullptr;
		}
		// IN by AUTHORED field name (the C++ names are mangled: MovementMode_10_..., RollingGetup_12_..., PoseHistory_2_...; OUT MontageStartTime_8_...).
		FProperty* MMProp = FindPrefixedProperty(InStruct, TEXT("MovementMode_"));
		FBoolProperty* RGProp = CastField<FBoolProperty>(FindPrefixedProperty(InStruct, TEXT("RollingGetup_")));
		FStructProperty* PHProp = CastField<FStructProperty>(FindPrefixedProperty(InStruct, TEXT("PoseHistory_")));
		FNumericProperty* STProp = CastField<FNumericProperty>(FindPrefixedProperty(OutStruct, TEXT("MontageStartTime_")));
		const bool bPHOk = PHProp && PHProp->Struct && PHProp->Struct->GetName() == TEXT("PoseHistoryReference");
		if (!MMProp || !RGProp || !bPHOk || !STProp || !STProp->IsFloatingPoint())
		{
			Out.Refusal = FString::Printf(TEXT("%s / %s fields: MovementMode %d, RollingGetup (bool) %d, PoseHistory (PoseHistoryReference) %d, OUT MontageStartTime (real) %d - expected all 1 (doc 78 G1/G2)"),
				*InStruct->GetName(), *OutStruct->GetName(), MMProp ? 1 : 0, RGProp ? 1 : 0, bPHOk ? 1 : 0, (STProp && STProp->IsFloatingPoint()) ? 1 : 0);
			return nullptr;
		}
		// MovementMode = OnGround BY NAME (doc 78 G4: never by number). GASP feeds Get_CurrentMovementMode() after Mover left Ragdoll for
		// Walking; the table's only enum literal is E_MovementMode::NewEnumerator4 = OnGround (G3).
		const UEnum* MMEnum = nullptr;
		if (const FEnumProperty* EP = CastField<FEnumProperty>(MMProp))
		{
			MMEnum = EP->GetEnum();
		}
		else if (const FByteProperty* BP = CastField<FByteProperty>(MMProp))
		{
			MMEnum = BP->Enum;
		}
		int64 OnGround = INDEX_NONE;
		for (int32 K = 0; MMEnum && K < MMEnum->NumEnums(); ++K)
		{
			if (MMEnum->GetDisplayNameTextByIndex(K).ToString() == TEXT("OnGround"))
			{
				OnGround = MMEnum->GetValueByIndex(K);
				Out.MovementModeEntry = FString::Printf(TEXT("OnGround (%s = %lld)"), *MMEnum->GetNameStringByIndex(K), OnGround);
				break;
			}
		}
		if (OnGround == INDEX_NONE)
		{
			Out.Refusal = FString::Printf(TEXT("%s.MovementMode's enum %s has no entry displayed 'OnGround'"), *InStruct->GetName(), *GetNameSafe(MMEnum));
			return nullptr;
		}
		void* MMPtr = MMProp->ContainerPtrToValuePtr<void>(InMem);
		if (const FEnumProperty* EP = CastField<FEnumProperty>(MMProp))
		{
			EP->GetUnderlyingProperty()->SetIntPropertyValue(MMPtr, OnGround);
		}
		else
		{
			CastField<FByteProperty>(MMProp)->SetPropertyValue(MMPtr, static_cast<uint8>(OnGround));
		}
		RGProp->SetPropertyValue_InContainer(InMem, bRolling);
		// PHProp->Struct IS FPoseHistoryReference's UScriptStruct (checked by name above): copy our native value through its struct ops.
		PHProp->Struct->CopyScriptStruct(PHProp->ContainerPtrToValuePtr<void>(InMem), &History);
		STProp->SetFloatingPointPropertyValue(STProp->ContainerPtrToValuePtr<void>(OutMem), 0.0);

		// FEvaluateChooser from its reflected struct (see above: not linked).
		UScriptStruct* EvalStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Chooser.EvaluateChooser"));
		bool bIsChooserBase = false;
		for (const UStruct* S = EvalStruct; S; S = S->GetSuperStruct())
		{
			bIsChooserBase |= S->GetName() == TEXT("ObjectChooserBase");
		}
		const FObjectPropertyBase* ChooserField = EvalStruct ? CastField<FObjectPropertyBase>(EvalStruct->FindPropertyByName(TEXT("Chooser"))) : nullptr;
		if (!EvalStruct || !bIsChooserBase || !ChooserField)
		{
			Out.Refusal = TEXT("/Script/Chooser.EvaluateChooser not found, not an FObjectChooserBase, or without a Chooser field (Chooser plugin not loaded / API changed)");
			return nullptr;
		}
		FInstancedStruct Eval;
		Eval.InitializeAs(EvalStruct);
		ChooserField->SetObjectPropertyValue_InContainer(Eval.GetMutableMemory(), Table);

		// The Chooser plugin's own AnimInstanceSync (ChooserFunctionLibrary.cpp:13-25), copied: GetProxyOnAnyThread is protected and
		// finishes any in-flight parallel anim task before the pose-search column reads the instance. A cast helper - never constructed.
		class UTheatreGetUpAnimSync : public UAnimInstance
		{
		public:
			static void Execute(UAnimInstance* A)
			{
				check(A);
				static_cast<UTheatreGetUpAnimSync*>(A)->GetProxyOnAnyThread<FAnimInstanceProxy>();
			}
		};
		UTheatreGetUpAnimSync::Execute(Anim);

		// FEvaluateChooser derives from FObjectChooserBase only (base at offset 0, InitializeAs ran its C++ constructor): the virtual call
		// lands in FEvaluateChooser::ChooseMulti -> UChooserTable::EvaluateChooser.
		UAnimMontage* Result = nullptr;
		const FObjectChooserBase* Chooser = reinterpret_cast<const FObjectChooserBase*>(Eval.GetMemory());
		const FObjectChooserBase::EIteratorStatus Status = Chooser->ChooseMulti(Ctx, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda(
			[&Result](UObject* Candidate) -> FObjectChooserBase::EIteratorStatus
			{
				// EvaluateObjectChooserBase(..., ObjectClass = AnimMontage, bResultIsClass = false): the first object of that class wins.
				if (UAnimMontage* M = Cast<UAnimMontage>(Candidate))
				{
					Result = M;
					return FObjectChooserBase::EIteratorStatus::Stop;
				}
				return FObjectChooserBase::EIteratorStatus::Failed;
			}));
		Out.StartTime = static_cast<float>(STProp->GetFloatingPointPropertyValue(STProp->ContainerPtrToValuePtr<void>(OutMem)));
		Out.ContextText = FString::Printf(TEXT("chooser %s params {%s} | IN MovementMode %s, RollingGetup %d, PoseHistory '%s' | status %d (0 continue, 1 stop, 2 failed)"),
			*Table->GetName(), *FString::Join(Params, TEXT(", ")), *Out.MovementModeEntry, bRolling ? 1 : 0, *ATheatreCharacterProxy::GetUpPoseHistoryName.ToString(),
			static_cast<int32>(Status));
		if (!Result)
		{
			Out.Refusal = FString::Printf(TEXT("%s returned no AnimMontage (%s)"), *Table->GetName(), *Out.ContextText);
		}
		return Result;
	}
}

void FTheatreRagdollPoseTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	// FActorTickFunction::ExecuteTick's gate (Actor.cpp:374-380), not the component helper's: this is an ACTOR-owned tick. In
	// a LEVELTICK_ViewportsOnly world tick (the editor world) only an owner that opts in runs; the proxy does
	// (ShouldTickIfViewportsOnly() is true), so the gate passes in Theatre's editor world - kept so this tick obeys the same
	// rule as every other tick on the actor.
	if (IsValid(Target) && (TickType != LEVELTICK_ViewportsOnly || static_cast<const AActor*>(Target)->ShouldTickIfViewportsOnly()))
	{
		Target->ExecuteRagdollPoseTick(Stage, DeltaTime * Target->CustomTimeDilation, *this);
	}
}

FString FTheatreRagdollPoseTickFunction::DiagnosticMessage()
{
	return FString::Printf(TEXT("%s[RagdollPose%s]"), *GetFullNameSafe(Target), Stage == ETheatreRagdollPoseStage::Blend ? TEXT("Blend") : TEXT("Flip"));
}

FName FTheatreRagdollPoseTickFunction::DiagnosticContext(bool /*bDetailed*/)
{
	return Target ? Target->GetClass()->GetFName() : NAME_None;
}

void ATheatreCharacterProxy::RegisterActorTickFunctions(bool bRegister)
{
	Super::RegisterActorTickFunctions(bRegister);

	if (bRegister)
	{
		for (FTheatreRagdollPoseTickFunction* T : { &RagdollBlendTick, &RagdollFlipTick })
		{
			if (!T->IsTickFunctionRegistered())
			{
				T->Target = this;
				// Disabled unless a ragdoll is already live (a re-registration mid-ragdoll keeps it running).
				T->SetTickFunctionEnable(bRagdolling && bRagdollPosePathLive);
				T->RegisterTickFunction(GetLevel());
			}
		}
	}
	else
	{
		// Before the components pre-unregister (Actor.cpp:6092-6093), so the sim mesh can still be put back.
		StopRagdoll(TEXT("tick functions unregistered (actor unregistering / world teardown)"));
		EndGetUp(TEXT("tick functions unregistered (actor unregistering / world teardown)"));
		for (FTheatreRagdollPoseTickFunction* T : { &RagdollBlendTick, &RagdollFlipTick })
		{
			if (T->IsTickFunctionRegistered())
			{
				T->UnRegisterTickFunction();
			}
		}
	}
}

void ATheatreCharacterProxy::Destroyed()
{
	StopRagdoll(TEXT("proxy destroyed"));
	EndGetUp(TEXT("proxy destroyed"));
	Super::Destroyed();
}

void ATheatreCharacterProxy::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopRagdoll(TEXT("EndPlay"));
	EndGetUp(TEXT("EndPlay"));
	Super::EndPlay(EndPlayReason);
}

void ATheatreCharacterProxy::WireRagdollPosePath(bool bWire)
{
	USkeletalMeshComponent* Sim = SkelComp;
	UWorld* World = GetWorld();
	if (bWire)
	{
		// TG_PostPhysics already orders the blend after TG_EndPhysics; the explicit edges say WHY it must be later: the
		// scene sync (world EndPhysics) has moved the component after the root body, and the SIM primary tick has finalized
		// this frame's anim pose (including a parallel anim evaluation's completion) that the blend reads for unsimulated bones.
		if (World)
		{
			RagdollBlendTick.AddPrerequisite(World, World->EndPhysicsTickFunction);
		}
		if (Sim)
		{
			RagdollBlendTick.AddPrerequisite(Sim, Sim->PrimaryComponentTick);
		}
		RagdollFlipTick.AddPrerequisite(this, RagdollBlendTick);
		// VisibleManny already depends on the SIM primary tick (SetupDualRig); this edge makes it wait for the FLIPPED physics
		// pose. Acyclic: the blend's own prerequisites (world EndPhysics, SIM primary <- NavDriver) never reach VisibleManny.
		if (VisibleMeshComp && VisibleMeshComp != Sim)
		{
			VisibleMeshComp->PrimaryComponentTick.AddPrerequisite(this, RagdollFlipTick);
			RagdollVisPrereqOn = VisibleMeshComp;
		}
	}
	else
	{
		if (USkeletalMeshComponent* Vis = RagdollVisPrereqOn.Get())
		{
			Vis->PrimaryComponentTick.RemovePrerequisite(this, RagdollFlipTick);
		}
		RagdollVisPrereqOn.Reset();
		RagdollFlipTick.RemovePrerequisite(this, RagdollBlendTick);
		if (Sim)
		{
			RagdollBlendTick.RemovePrerequisite(Sim, Sim->PrimaryComponentTick);
		}
		if (World)
		{
			RagdollBlendTick.RemovePrerequisite(World, World->EndPhysicsTickFunction);
		}
	}
}

bool ATheatreCharacterProxy::StartRagdoll(const FTheatreRagdollTrigger* Trigger)
{
	using namespace TheatreCharacterProxyPrivate;

	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::StartRagdoll off the game thread - ignored")))
	{
		return false;
	}
	if (bRagdolling)
	{
		return true;
	}
	if (bGettingUp)
	{
		// A new fall mid get-up: the get-up hands the root back first (seam + driver), so StartRagdoll snapshots a clean pawn.
		EndGetUp(TEXT("a new ragdoll started during the get-up"));
	}
	USkeletalMeshComponent* Sim = SkelComp;
	UWorld* World = GetWorld();
	if (!Sim || !World || !Sim->GetSkeletalMeshAsset() || !Sim->GetPhysicsAsset())
	{
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] START refused: sim mesh %s (asset %s), physics asset %s, world %s - nothing changed."),
			*GetName(), *GetNameSafe(Sim), Sim ? *GetPathNameSafe(Sim->GetSkeletalMeshAsset()) : TEXT("-"), Sim ? *GetPathNameSafe(Sim->GetPhysicsAsset()) : TEXT("-"),
			*GetNameSafe(World));
		return false;
	}

	// The stepper FIRST: a refusal must leave the proxy untouched.
	FString StepperWhy;
	const FTheatreEditorPhysicsStepper::EAcquire Hold = FTheatreEditorPhysicsStepper::Acquire(World, this, &StepperWhy);
	if (Hold == FTheatreEditorPhysicsStepper::EAcquire::Refused)
	{
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] START refused: the editor physics stepper refused (%s) - the bodies would freeze at dt 0. Nothing changed."),
			*GetName(), *StepperWhy);
		return false;
	}
	bRagdollStepperHeld = Hold == FTheatreEditorPhysicsStepper::EAcquire::Stepping;

	// Safety net for the stage-asset collision policy (doc 78 §3 B): the load/resync hooks normally did this already, and the
	// pass is idempotent (walks components, changes nothing). It logs only if it had to switch a mesh - which means a hook missed.
	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		TheatreStageCollision::ApplyComplexAsSimple(*It, TEXT("ragdoll start"));
	}

	// Snapshot everything StopRagdoll puts back. The relative transform + parent: the physics scene MoveComponent()s a
	// simulating root body's component every sync (PhysScene_Chaos.cpp ~:2703; SP2 measured it moving 65 cm / 74 deg), and
	// FBodyInstance::SetInstanceSimulatePhysics may detach it (BodyInstance.cpp ~:2675-2681).
	RagdollPrevSimProfile = Sim->GetCollisionProfileName();
	RagdollPrevSimCollision = Sim->GetCollisionEnabled();
	RagdollPrevSimObjectType = Sim->GetCollisionObjectType();
	RagdollPrevSimResponses = Sim->GetCollisionResponseToChannels();
	RagdollPrevSimParent = Sim->GetAttachParent();
	RagdollPrevSimSocket = Sim->GetAttachSocketName();
	RagdollPrevSimRelative = Sim->GetRelativeTransform();
	RagdollPrevColliderCollision = Collider ? Collider->GetCollisionEnabled() : ECollisionEnabled::NoCollision;
	RagdollPrevTransformMode = static_cast<uint8>(Sim->PhysicsTransformUpdateMode.GetValue());
	bRagdollPrevPhysicsState = Sim->IsPhysicsStateCreated();
	RagdollPrevOverride = AnimOverride;
	bRagdollDriverTouched = false;
	// The seam's first values, read BEFORE the driver is stopped below (StopMovementImmediately zeroes its planar velocity): the
	// ABP's first Ragdoll fetch then sees the velocity / ground the pawn had at the trigger, not a zero the follow has not filled yet.
	const FVector SeamVelocity0 = GetAnimVelocity();
	const FVector SeamGround0 = GetAnimGroundLocation();
	RagdollStats = FTheatreRagdollStats();
	RagdollStats.LastFollowGround = SeamGround0;
	// doc 78 Q1 / Q2 rules, latched for this ragdoll (SetRagdollRules; defaults = the verified behaviour).
	RagdollActiveYawRule = RagdollYawRule;
	RagdollActiveRestRule = RagdollRestRule;
	bRagdollHavePrevCom = false;
	RagdollLastComVelocity = FVector::ZeroVector;
	RagdollTriggerYawDeg = GetActorRotation().Yaw;
	RagdollStats.LastYawDeg = RagdollTriggerYawDeg;
	bRagdolling = true; // from here every failure goes through StopRagdoll, which reads the snapshot

	// BEFORE simulate (see the header): the component stays where the actor puts it and the blend reads the bodies against
	// it, instead of the mesh's EndPhysics tick dragging the component onto the root body every frame.
	Sim->PhysicsTransformUpdateMode = EPhysicsTransformUpdateMode::ComponentTransformIsKinematic;

	// The spike's ARM, for the SIM mesh. The collider first: the bodies must not start inside the proxy's own box.
	if (Collider)
	{
		Collider->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	Sim->SetCollisionProfileName(GRagdollProfile);
	if (Sim->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
	{
		Sim->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); // the profile is missing / disables it: the bodies need physics collision
	}
	if (!Sim->IsPhysicsStateCreated() || Sim->Bodies.Num() == 0)
	{
		Sim->RecreatePhysicsState(); // a NoCollision mesh (the Blueprint default) never instantiated its physics asset
	}
	if (Sim->Bodies.Num() == 0)
	{
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] START failed: %s created no bodies from %s - rolled back."),
			*GetName(), *Sim->GetName(), *GetPathNameSafe(Sim->GetPhysicsAsset()));
		StopRagdoll(TEXT("START failed: no bodies"));
		return false;
	}

	// GASP T6 step 1 - "stop any active montage if the input says so". After the last refusal on purpose: a stopped montage cannot
	// be restarted by StopRagdoll, so nothing is stopped for a ragdoll that does not happen. Still before simulate (GASP's order).
	FString TriggerText = TEXT("plain trigger (no notify)");
	if (Trigger)
	{
		int32 Stopped = 0;
		UAnimInstance* Anim = Sim->GetAnimInstance();
		if (Trigger->bStopActiveMontages && Anim)
		{
			for (const FAnimMontageInstance* MI : Anim->MontageInstances)
			{
				Stopped += (MI && MI->IsActive()) ? 1 : 0;
			}
			Anim->Montage_StopWithBlendSettings(Trigger->MontageBlendOut, nullptr); // nullptr = every active montage
		}
		TriggerText = FString::Printf(TEXT("notify %s on %s @ %.4f s (montage at %.4f s) | StopActiveMontages %d -> %s | MontageBlendOut %.3f s option %d mode %d | injury state '%s' (logged only: no PCC, Get_PropertiesForRagdoll answers defaults)"),
			*Trigger->SourceNotifyClass.ToString(), *Trigger->MontageName, Trigger->NotifyTimeSec, Trigger->MontagePositionSec,
			Trigger->bStopActiveMontages ? 1 : 0,
			Trigger->bStopActiveMontages ? *FString::Printf(TEXT("stopped %d active montage(s)%s"), Stopped, Anim ? TEXT("") : TEXT(" - NO anim instance")) : TEXT("montage keeps playing (reaches bodiless bones only)"),
			Trigger->MontageBlendOut.Blend.BlendTime, static_cast<int32>(Trigger->MontageBlendOut.Blend.BlendOption), static_cast<int32>(Trigger->MontageBlendOut.BlendMode),
			*Trigger->InjuryState);
	}

	// TELEPORT the (still kinematic) bodies onto this frame's anim pose BEFORE simulate (2026-10-11, SP2 trigger=notify). Kinematic
	// bodies follow the anim through kinematic TARGETS, which only the solver integrates - and the editor world hands the solver
	// dt 0 until the stepper engages (above, this call). So the physics-side particles sat at the pose they were created in
	// (spawn) while the game thread read back the targets: R1 (shove, 80 montage steps, 67.7 cm of root motion) started its fall
	// from the spawn pose at the spawn spot and replayed the trigger=now run to 4 decimals. GASP never sees this - its solver steps
	// every frame. Teleport sets the particles directly (PhysAnim.cpp:653-655: teleport moves the bodies even unsimulated) and
	// carries no velocity - the MOMENTUM HAND-OFF after simulate puts the anim's velocity back.
	Sim->UpdateKinematicBonesToAnim(Sim->GetComponentSpaceTransforms(), ETeleportType::TeleportPhysics, /*bNeedsSkinning*/ false, EAllowKinematicDeferral::DisallowDeferral);

	// Component-level simulate, as GASP's Trigger Ragdoll does (sets every body too), every body at full physics weight.
	// Under ComponentTransformIsKinematic the component-level IsSimulatingPhysics() still reads false - by design.
	Sim->SetSimulatePhysics(true);
	Sim->SetAllBodiesPhysicsBlendWeight(1.0f);

	// MOMENTUM HAND-OFF (2026-10-11, lead: "a very visible pause between the fall animation ending and the ragdoll triggering"). The
	// teleport above starts every body at rest, so a falling clip stopped dead and the pelvis needed ~80 ms of gravity to visibly move.
	// GASP's bodies inherit their kinematic velocity because its solver steps every frame; ours never stepped (dt 0), so derive the same
	// thing from the anim: per body, (this frame's world bone transform - last frame's) / dt, from CaptureRagdollPrevPose. World space,
	// so the root motion applied between the two frames is included. Only for a snapshot from exactly the previous frame.
	FString MomentumText = TEXT("none (no snapshot: bodies start at rest)");
	{
		const TArray<FTransform>& CS = Sim->GetComponentSpaceTransforms();
		const float Dt = World->GetDeltaSeconds();
		if (RagdollPrevPoseFrame != MAX_uint64 && RagdollPrevPoseFrame + 1 == GFrameCounter && RagdollPrevBonePose.Num() == CS.Num() && Dt > UE_KINDA_SMALL_NUMBER)
		{
			const FTransform CompTM = Sim->GetComponentTransform();
			double MaxLin = 0.0;
			FName MaxBone;
			int32 Set = 0;
			for (FBodyInstance* BI : Sim->Bodies)
			{
				if (!BI || !BI->IsValidBodyInstance() || !CS.IsValidIndex(BI->InstanceBoneIndex))
				{
					continue;
				}
				const FTransform Cur = CS[BI->InstanceBoneIndex] * CompTM;
				const FTransform& Prev = RagdollPrevBonePose[BI->InstanceBoneIndex];
				const FVector V = (Cur.GetLocation() - Prev.GetLocation()) / Dt;
				FQuat DQ = Cur.GetRotation() * Prev.GetRotation().Inverse();
				DQ.EnforceShortestArcWith(FQuat::Identity);
				FVector Axis;
				float Angle;
				DQ.ToAxisAndAngle(Axis, Angle);
				BI->SetLinearVelocity(V, false);
				BI->SetAngularVelocityInRadians(Axis * (Angle / Dt), false);
				++Set;
				if (V.Size() > MaxLin)
				{
					MaxLin = V.Size();
					MaxBone = Sim->GetBoneName(BI->InstanceBoneIndex);
				}
			}
			MomentumText = FString::Printf(TEXT("from the anim's last step (dt %.6f s): %d bodies, fastest %s %.1f cm/s"), Dt, Set, *MaxBone.ToString(), MaxLin);
		}
		else if (RagdollPrevPoseFrame != MAX_uint64)
		{
			MomentumText = FString::Printf(TEXT("none (snapshot from frame %llu, now %llu - stale: bodies start at rest)"), RagdollPrevPoseFrame, GFrameCounter);
		}
		RagdollPrevPoseFrame = MAX_uint64;
		RagdollPrevBonePose.Reset();
	}

	// doc 78 §2.2 step 2: the ragdoll owns the root, so the driver must not move the collider under the follow. The RECLAIM
	// pattern in reverse (TheatreMontageSpike.cpp:3834-3837). Its tick is restored at Stop to what it was here.
	if (NavDriver)
	{
		bRagdollPrevDriverTick = NavDriver->IsComponentTickEnabled();
		bRagdollDriverTouched = true;
		NavDriver->StopMovementImmediately();
		NavDriver->SetComponentTickEnabled(false);
	}

	// The pose path: editor world only (UWorld::WorldType == Editor is the engine's own condition for skipping the flip,
	// SkeletalMeshComponent.cpp:3351). Elsewhere the engine blends and flips in the mesh's EndPhysics tick by itself.
	bRagdollPosePathLive = World->WorldType == EWorldType::Editor;
	RagdollBlendFrame = MAX_uint64;
	if (bRagdollPosePathLive)
	{
		for (FTheatreRagdollPoseTickFunction* T : { &RagdollBlendTick, &RagdollFlipTick })
		{
			if (!T->IsTickFunctionRegistered())
			{
				// RegisterActorTickFunctions registers them at spawn; this covers an actor whose tick functions were
				// registered before this class had them (a hot reload) rather than leaving a silent dead pose path.
				T->Target = this;
				T->RegisterTickFunction(GetLevel());
			}
		}
		WireRagdollPosePath(true);
		RagdollBlendTick.SetTickFunctionEnable(true);
		RagdollFlipTick.SetTickFunctionEnable(true);
	}

	// The seam LAST (GASP queues Mover mode Ragdoll after simulate). IsRagdoll() is already true (bRagdolling); the override makes
	// GetAnimVelocity / GetAnimGroundLocation the follow's from the next step on. The ABP fetches it at the SIM mesh's next tick.
	{
		FTheatrePawnAnimOverride O;
		O.Mode = ETheatrePawnModeOverride::Ragdoll;
		O.Velocity = SeamVelocity0;
		O.GroundLocation = SeamGround0;
		O.bIsPlayingRootMotion = false;
		AnimOverride = O;
	}

	const USkeletalMeshComponent* Vis = VisibleMeshComp;
	UE_LOG(LogTheatreCharacterProxy, Log,
		TEXT("RAGDOLL [%s] START: %s | momentum %s | SIM %s profile '%s' (was '%s'), collision %d (was %d), physics transform mode %d (was %d; 1 = ComponentTransformIsKinematic), physics state was %d, bodies %d (simulating %d) | collider NoCollision (was %d) | nav driver %s | seam %s -> Ragdoll (IsRagdoll %d; velocity %s ground %s) | stepper %s | pose path %s | VISIBLE %s | follow yaw rule %s | rest rule %s"),
		*GetName(), *TriggerText, *MomentumText, *Sim->GetName(), *Sim->GetCollisionProfileName().ToString(), *RagdollPrevSimProfile.ToString(),
		static_cast<int32>(Sim->GetCollisionEnabled()), static_cast<int32>(RagdollPrevSimCollision.GetValue()),
		static_cast<int32>(Sim->PhysicsTransformUpdateMode.GetValue()), static_cast<int32>(RagdollPrevTransformMode), bRagdollPrevPhysicsState ? 1 : 0,
		Sim->Bodies.Num(), CountSimulatingBodies(Sim), static_cast<int32>(RagdollPrevColliderCollision.GetValue()),
		NavDriver ? *FString::Printf(TEXT("stopped + tick off (was %d)"), bRagdollPrevDriverTick ? 1 : 0) : TEXT("none"),
		ModeText(RagdollPrevOverride.Mode), IsRagdolling() ? 1 : 0, *AnimOverride.Velocity.ToCompactString(), *AnimOverride.GroundLocation.ToCompactString(),
		StepperText(Hold),
		bRagdollPosePathLive ? TEXT("LIVE (TG_PostPhysics: world EndPhysics + SIM tick -> follow -> blend -> flip -> VisibleManny; rest detector)") : TEXT("off (not an editor world: the engine blends + flips; NO follow, NO rest detector there)"),
		Vis && Vis != Sim ? *TickText(Vis) : TEXT("none (single-mesh proxy)"),
		YawRuleText(RagdollActiveYawRule), RestRuleText(RagdollActiveRestRule));
	return true;
}

void ATheatreCharacterProxy::CaptureRagdollPrevPose()
{
	const USkeletalMeshComponent* Sim = SkelComp;
	if (!Sim || bRagdolling)
	{
		return;
	}
	const TArray<FTransform>& CS = Sim->GetComponentSpaceTransforms();
	const FTransform CompTM = Sim->GetComponentTransform();
	RagdollPrevBonePose.SetNumUninitialized(CS.Num());
	for (int32 I = 0; I < CS.Num(); ++I)
	{
		RagdollPrevBonePose[I] = CS[I] * CompTM;
	}
	RagdollPrevPoseFrame = GFrameCounter;
}

void ATheatreCharacterProxy::StopRagdoll(const TCHAR* Why)
{
	if (!bRagdolling)
	{
		return;
	}
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::StopRagdoll off the game thread - ignored")))
	{
		return;
	}
	bRagdolling = false;

	// The pose path first: nothing may blend or flip a mesh that has stopped simulating.
	if (bRagdollPosePathLive)
	{
		for (FTheatreRagdollPoseTickFunction* T : { &RagdollBlendTick, &RagdollFlipTick })
		{
			if (T->IsTickFunctionRegistered())
			{
				T->SetTickFunctionEnable(false);
			}
		}
		WireRagdollPosePath(false);
		bRagdollPosePathLive = false;
	}
	RagdollBlendFrame = MAX_uint64;

	int32 StillSimulating = -1;
	if (USkeletalMeshComponent* Sim = SkelComp)
	{
		Sim->SetSimulatePhysics(false); // component level; clears every body too
		Sim->SetAllBodiesPhysicsBlendWeight(0.0f);
		// After simulation is off, so no frame ever runs simulating bodies under the default (component-follows-body) mode.
		Sim->PhysicsTransformUpdateMode = static_cast<EPhysicsTransformUpdateMode::Type>(RagdollPrevTransformMode);
		// Back to the pre-ragdoll seat on the collider, which the follow has kept under the pelvis body (location only): the mesh
		// snaps back to its anim pose where the body lies, at the trigger's yaw - by design for this slice (no blend-out; TODO
		// doc 78 §2.8).
		USceneComponent* Parent = RagdollPrevSimParent.Get();
		if (Parent && Sim->GetAttachParent() != Parent)
		{
			Sim->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform, RagdollPrevSimSocket);
		}
		Sim->SetRelativeTransform(RagdollPrevSimRelative, /*bSweep=*/false, nullptr, ETeleportType::TeleportPhysics);
		// Collision. A named profile is restored BY NAME (re-applying responses would turn it into "Custom"); a Custom one by
		// its parts.
		if (RagdollPrevSimProfile == UCollisionProfile::CustomCollisionProfileName)
		{
			Sim->SetCollisionObjectType(RagdollPrevSimObjectType.GetValue());
			Sim->SetCollisionResponseToChannels(RagdollPrevSimResponses);
			Sim->SetCollisionEnabled(RagdollPrevSimCollision.GetValue());
		}
		else
		{
			Sim->SetCollisionProfileName(RagdollPrevSimProfile);
			if (Sim->GetCollisionEnabled() != RagdollPrevSimCollision.GetValue())
			{
				Sim->SetCollisionEnabled(RagdollPrevSimCollision.GetValue());
			}
		}
		// S2-P6 gap (found 2026-10-11): restoring a NoCollision PROFILE by name does not go through SetCollisionEnabled when the
		// profile already carries NoCollision, so EnsurePhysicsStateCreated (PrimitiveComponent.cpp:998-1006) never runs and the
		// bodies Start instantiated stay in the scene as kinematic, collisionless particles, moved every frame by
		// UpdateKinematicBonesToAnim. Recreate = destroy, then create only if ShouldCreatePhysicsState() (false for NoCollision).
		if (!bRagdollPrevPhysicsState && Sim->IsPhysicsStateCreated())
		{
			Sim->RecreatePhysicsState();
		}
		StillSimulating = TheatreCharacterProxyPrivate::CountSimulatingBodies(Sim);
	}
	if (Collider)
	{
		Collider->SetCollisionEnabled(RagdollPrevColliderCollision.GetValue());
	}
	// The driver's tick as it was at Start (a caller that froze it first - the montage consumer - unfreezes it itself).
	if (NavDriver && bRagdollDriverTouched)
	{
		NavDriver->SetComponentTickEnabled(bRagdollPrevDriverTick);
	}
	bRagdollDriverTouched = false;
	// The seam back to what it was at Start - only if it is still the ragdoll's (a caller that wrote it since owns it now).
	const ETheatrePawnModeOverride SeamAtStop = AnimOverride.Mode;
	if (AnimOverride.Mode == ETheatrePawnModeOverride::Ragdoll)
	{
		AnimOverride = RagdollPrevOverride;
	}
	const bool bHeld = bRagdollStepperHeld;
	FTheatreEditorPhysicsStepper::Release(this, Why);
	bRagdollStepperHeld = false;

	const USkeletalMeshComponent* SimNow = SkelComp;
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] STOP (%s): pose path off + unwired, bodies still simulating %d (-1 = no sim mesh), physics state %d (was %d before Start), sim re-seated + collision '%s'/%d restored, collider %d restored, nav driver tick %s, seam %s -> %s, stepper %s | ragdoll steps %d, follow steps %d (ground misses %d), rest %s | pose flips so far %d"),
		*GetName(), Why, StillSimulating, SimNow && SimNow->IsPhysicsStateCreated() ? 1 : 0, bRagdollPrevPhysicsState ? 1 : 0,
		*RagdollPrevSimProfile.ToString(), static_cast<int32>(RagdollPrevSimCollision.GetValue()),
		static_cast<int32>(RagdollPrevColliderCollision.GetValue()),
		NavDriver ? (NavDriver->IsComponentTickEnabled() ? TEXT("on") : TEXT("off")) : TEXT("-"),
		TheatreCharacterProxyPrivate::ModeText(SeamAtStop), TheatreCharacterProxyPrivate::ModeText(AnimOverride.Mode),
		bHeld ? TEXT("released") : TEXT("was not held"), RagdollStats.Steps, RagdollStats.FollowSteps, RagdollStats.FollowGroundMisses,
		RagdollStats.RestStep != INDEX_NONE ? *FString::Printf(TEXT("at step %d (quiet from %d)"), RagdollStats.RestStep, RagdollStats.RestOnsetStep) : TEXT("not reached"),
		RagdollFlipCount);
}

void ATheatreCharacterProxy::TickRagdollFollow(float DeltaSeconds)
{
	using namespace TheatreCharacterProxyPrivate;

	USkeletalMeshComponent* Sim = SkelComp;
	UWorld* World = GetWorld();
	const FBodyInstance* Pelvis = Sim ? Sim->GetBodyInstance(GRagdollPelvisBone) : nullptr;
	if (!Collider || !World || !Pelvis || !Pelvis->IsValidBodyInstance())
	{
		if (RagdollStats.FollowSteps == 0 && RagdollStats.Steps == 1)
		{
			UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] FOLLOW off: no valid '%s' body on %s (collider %s) - the actor stays where it was at the trigger."),
				*GetName(), *GRagdollPelvisBone.ToString(), *GetNameSafe(Sim), *GetNameSafe(Collider));
		}
		return;
	}

	// Post-sync body state (TG_PostPhysics: the scene's EndFrame has pulled this step's results into the body instances).
	const FVector BodyBefore = Pelvis->GetUnrealWorldTransform().GetLocation();
	const FVector From = Collider->GetComponentLocation();
	FVector To(BodyBefore.X, BodyBefore.Y, From.Z);

	// The collider's base on the stage ground under the pelvis. Same predicate and ignore lists as the driver's own probe (characters
	// are not ground: UTheatreNavDriverComponent::GroundIgnored*); object types WorldStatic/WorldDynamic, so the ragdoll's own
	// PhysicsBody bodies are never hit. Complex, as every Theatre ground trace (stage assets are complex-as-simple anyway).
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(TheatreRagdollFollow), /*bTraceComplex=*/true);
	QueryParams.AddIgnoredActor(this);
	if (NavDriver)
	{
		for (const TWeakObjectPtr<AActor>& A : NavDriver->GroundIgnoredActors)
		{
			if (AActor* Ig = A.Get()) { QueryParams.AddIgnoredActor(Ig); }
		}
		for (const TWeakObjectPtr<UPrimitiveComponent>& C : NavDriver->GroundIgnoredComponents)
		{
			if (UPrimitiveComponent* Ig = C.Get()) { QueryParams.AddIgnoredComponent(Ig); }
		}
	}
	FHitResult Hit;
	const bool bGround = TheatreGround::TraceStageGround(World, Hit, BodyBefore + FVector(0.0, 0.0, GFollowTraceUpCm),
		BodyBefore - FVector(0.0, 0.0, GFollowTraceDownCm), ObjectParams, QueryParams);
	if (bGround)
	{
		To.Z = Hit.ImpactPoint.Z + Collider->GetScaledBoxExtent().Z; // the collider's origin is its centre, its base the feet
		RagdollStats.LastFollowGround = Hit.ImpactPoint;
	}
	else if (RagdollStats.FollowGroundMisses++ == 0)
	{
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] FOLLOW step %d: no stage ground within +%.0f / -%.0f cm of the pelvis body %s - collider Z held at %.3f, GroundLocation kept %s (counted; logged once)."),
			*GetName(), RagdollStats.Steps, GFollowTraceUpCm, GFollowTraceDownCm, *BodyBefore.ToCompactString(), From.Z, *RagdollStats.LastFollowGround.ToCompactString());
	}

	// GASP's Ragdoll_COM_Velocity (Ragdoll_UpdateVelocities, bytecode: (GetSkeletalCenterOfMass - COM last frame) / world dt). Read
	// only: it feeds the Gasp yaw rule's rolling branch and the get-up's RollingGetup; with the yaw rule Off nothing moves on it.
	{
		const FVector Com = Sim->GetSkeletalCenterOfMass();
		RagdollLastComVelocity = (bRagdollHavePrevCom && DeltaSeconds > UE_SMALL_NUMBER) ? (Com - RagdollPrevCom) / DeltaSeconds : FVector::ZeroVector;
		RagdollStats.LastComPlanarSpeedCmS = RagdollLastComVelocity.Size2D();
		RagdollPrevCom = Com;
		bRagdollHavePrevCom = true;
	}

	// No sweep (the collider is NoCollision while ragdolling) and ETeleportType::None: the child SIM mesh's OnUpdateTransform ->
	// UpdateKinematicBonesToAnim moves KINEMATIC bodies only unless teleporting (PhysAnim.cpp:653-655), and every body simulates,
	// so the bodies are not dragged; None also skips ResetAnimInstanceDynamics (SkeletalMeshComponentPhysics.cpp:1938-1941).
	if (RagdollActiveYawRule == ETheatreRagdollYawRule::Off)
	{
		// Rotation untouched (the verified location-only follow); roll/pitch are always 0 (Z-up).
		Collider->SetWorldLocation(To, /*bSweep=*/false, nullptr, ETeleportType::None);
	}
	else
	{
		// doc 78 Q1. GASP's ragdoll mode sets the capsule rotation to the intent DIRECTLY each tick - no interpolation
		// (BP_MovementMode_Ragdoll.SimulationTick bytecode: TrySafeMoveAndSlide(..., Conv_VectorToRotator(OrientationIntent))); roll /
		// pitch 0 (MakeRotFromZX with Z up). Same teleport type as above, so the bodies are not moved: S2-P10 below still measures it.
		const double CurYaw = Collider->GetComponentRotation().Yaw;
		double NewYaw = CurYaw;
		const TCHAR* Branch = ComputeRagdollTargetYaw(DeltaSeconds, CurYaw, NewYaw);
		Collider->SetWorldLocationAndRotation(To, FRotator(0.0, NewYaw, 0.0), /*bSweep=*/false, nullptr, ETeleportType::None);
		const double StepDeg = FMath::Abs(FRotator::NormalizeAxis(NewYaw - CurYaw));
		RagdollStats.MaxYawStepDeg = FMath::Max(RagdollStats.MaxYawStepDeg, StepDeg);
		RagdollStats.LastYawDeg = NewYaw;
		if (StepDeg > 30.0)
		{
			UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] FOLLOW YAW step %d: %.2f -> %.2f deg (a %.2f deg turn in one step) via %s | COM planar %.1f cm/s | rule %s"),
				*GetName(), RagdollStats.Steps, CurYaw, NewYaw, StepDeg, Branch, RagdollStats.LastComPlanarSpeedCmS, YawRuleText(RagdollActiveYawRule));
		}
	}

	// S2-P10 as far as one frame can show it: a teleport of a simulated body would be visible here at once (SetGlobalPose on the
	// game-thread particle); a kinematic target would only land at the next step and is NOT caught by this read.
	const FVector BodyAfter = Pelvis->GetUnrealWorldTransform().GetLocation();
	RagdollStats.MaxBodyDragCm = FMath::Max(RagdollStats.MaxBodyDragCm, FVector::Dist(BodyBefore, BodyAfter));
	RagdollStats.MaxFollowStepCm = FMath::Max(RagdollStats.MaxFollowStepCm, FVector::Dist(From, To));
	++RagdollStats.FollowSteps;

	// The seam (doc 78 §2.6): velocity = the collider's follow delta / dt (GASP's mode velocity is MoveDelta / dt, F2); ground = the
	// trace hit (the last one on a miss). Only while the seam is still the ragdoll's.
	if (AnimOverride.Mode == ETheatrePawnModeOverride::Ragdoll)
	{
		AnimOverride.Velocity = DeltaSeconds > UE_SMALL_NUMBER ? (To - From) / DeltaSeconds : FVector::ZeroVector;
		AnimOverride.GroundLocation = RagdollStats.LastFollowGround;
	}
}

void ATheatreCharacterProxy::TickRagdollRest(float DeltaSeconds)
{
	using namespace TheatreCharacterProxyPrivate;

	const USkeletalMeshComponent* Sim = SkelComp;
	if (!Sim || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}
	double PelvisSpeed = -1.0, MaxSpeed = 0.0, Spine05Speed = -1.0;
	FName MaxBone = NAME_None;
	for (const FBodyInstance* BI : Sim->Bodies)
	{
		if (!BI || !BI->IsValidBodyInstance() || !BI->IsInstanceSimulatingPhysics())
		{
			continue;
		}
		const double S = BI->GetUnrealWorldVelocity().Size();
		const FName Bone = Sim->GetBoneName(BI->InstanceBoneIndex);
		if (S > MaxSpeed)
		{
			MaxSpeed = S;
			MaxBone = Bone;
		}
		if (Bone == GRagdollPelvisBone)
		{
			PelvisSpeed = S;
		}
		if (Bone == GRagdollSpine05Bone)
		{
			Spine05Speed = S; // GASP's Ragdoll_Speed = VSize(GetPhysicsLinearVelocity('Spine_05'))
		}
	}
	RagdollStats.LastPelvisSpeedCmS = PelvisSpeed;
	RagdollStats.LastMaxBodySpeedCmS = MaxSpeed;
	RagdollStats.LastSpine05SpeedCmS = Spine05Speed;
	if (RagdollStats.RestStep != INDEX_NONE || PelvisSpeed < 0.0)
	{
		return; // already at rest (recorded once), or no pelvis body to judge by
	}

	// Seconds -> steps with this run's fixed dt (36 / 432 / 216 steps at 72 Hz).
	const int32 CapSteps = FMath::Max(1, FMath::RoundToInt(GRestCapSeconds / DeltaSeconds));
	const int32 HoldSteps = FMath::Max(1, FMath::RoundToInt(GRestHoldSeconds / DeltaSeconds));
	if (RagdollActiveRestRule == ETheatreRagdollRestRule::Gasp)
	{
		// GASP (bytecode): Ragdoll_UpdateBehaviors calls NPC_GetupCheck on every tick with NearlyEqual(Ragdoll_Speed, 0, 10); NPC_GetupCheck
		// is DoOnce -> Delay(3.0) -> (still within 10 AND still Ragdoll) ? ExitRagdoll : nothing -> the DoOnce resets. NOT "quiet for
		// 3 s": two samples 3 s apart. Delay(3.0) at a fixed 1/72 completes on the 216th step (float accumulation can make it 217 in
		// GASP - one step, inside doc 78's +-1 step).
		const bool bQuietG = Spine05Speed >= 0.0 && Spine05Speed <= GGaspRestSpeedCmS;
		const int32 DelaySteps = FMath::Max(1, FMath::RoundToInt(GGaspRestDelaySeconds / DeltaSeconds));
		if (Spine05Speed < 0.0 && RagdollStats.Steps == 1)
		{
			UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] rest rule gasp: no simulating '%s' body on %s - the GASP rule can never fire; only the %.0f s cap ends this ragdoll."),
				*GetName(), *GRagdollSpine05Bone.ToString(), *Sim->GetName(), GRestCapSeconds);
		}
		if (RagdollStats.GaspRestCheckStep == INDEX_NONE)
		{
			if (bQuietG)
			{
				RagdollStats.GaspRestArmStep = RagdollStats.Steps;
				RagdollStats.GaspRestCheckStep = RagdollStats.Steps + DelaySteps;
			}
		}
		else if (RagdollStats.Steps >= RagdollStats.GaspRestCheckStep)
		{
			if (bQuietG)
			{
				RagdollStats.RestStep = RagdollStats.Steps;
				RagdollStats.RestOnsetStep = RagdollStats.GaspRestArmStep;
				const FBodyInstance* Pelvis = Sim->GetBodyInstance(GRagdollPelvisBone);
				UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] AT REST at ragdoll step %d (GASP rule: |v spine_05| <= %.0f cm/s armed the %.1f s Delay at step %d = %d steps; still %.3f cm/s at the check) | now pelvis %.3f cm/s, fastest %s %.3f cm/s | pelvis body %s | an exit follows only if the caller asks (ExitRagdollToGetUp)"),
					*GetName(), RagdollStats.RestStep, GGaspRestSpeedCmS, GGaspRestDelaySeconds, RagdollStats.GaspRestArmStep, DelaySteps, Spine05Speed,
					PelvisSpeed, *MaxBone.ToString(), MaxSpeed, Pelvis ? *Pelvis->GetUnrealWorldTransform().GetLocation().ToCompactString() : TEXT("-"));
				return;
			}
			// The DoOnce resets: the next quiet step re-arms a fresh 3 s Delay.
			RagdollStats.GaspRestArmStep = INDEX_NONE;
			RagdollStats.GaspRestCheckStep = INDEX_NONE;
		}
	}
	else
	{
		const bool bQuiet = PelvisSpeed < GRestPelvisSpeedCmS && MaxSpeed < GRestMaxBodySpeedCmS;
		RagdollStats.QuietSteps = bQuiet ? RagdollStats.QuietSteps + 1 : 0;
		if (RagdollStats.QuietSteps >= HoldSteps)
		{
			RagdollStats.RestStep = RagdollStats.Steps;
			RagdollStats.RestOnsetStep = RagdollStats.Steps - HoldSteps + 1;
			const FBodyInstance* Pelvis = Sim->GetBodyInstance(GRagdollPelvisBone);
			UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] AT REST at ragdoll step %d (quiet since step %d; rule: pelvis body < %.1f cm/s AND every body < %.1f cm/s for %d steps = %.2f s, doc 78 §2.7 / Q2 default) | now pelvis %.3f cm/s, fastest %s %.3f cm/s | pelvis body %s | an exit follows only if the caller asks (ExitRagdollToGetUp)"),
				*GetName(), RagdollStats.RestStep, RagdollStats.RestOnsetStep, GRestPelvisSpeedCmS, GRestMaxBodySpeedCmS, HoldSteps, HoldSteps * DeltaSeconds,
				PelvisSpeed, *MaxBone.ToString(), MaxSpeed, Pelvis ? *Pelvis->GetUnrealWorldTransform().GetLocation().ToCompactString() : TEXT("-"));
			return;
		}
	}
	if (!RagdollStats.bSettleCapReached && RagdollStats.Steps >= CapSteps)
	{
		RagdollStats.bSettleCapReached = true;
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] did not settle within %.1f s (%d steps; rule %s): pelvis %.3f cm/s, spine_05 %.3f cm/s, fastest %s %.3f cm/s, doc71 quiet run %d of %d, gasp delay armed at step %d - doc 78 §2.7 cap: a caller may exit anyway (with a card warning)."),
			*GetName(), GRestCapSeconds, CapSteps, RestRuleText(RagdollActiveRestRule), PelvisSpeed, Spine05Speed, *MaxBone.ToString(), MaxSpeed,
			RagdollStats.QuietSteps, HoldSteps, RagdollStats.GaspRestArmStep);
	}
}

void ATheatreCharacterProxy::SetRagdollRules(ETheatreRagdollYawRule InYaw, ETheatreRagdollRestRule InRest)
{
	// Read by the NEXT StartRagdoll only (latched there): a ragdoll never changes rule halfway.
	RagdollYawRule = InYaw;
	RagdollRestRule = InRest;
}

const TCHAR* ATheatreCharacterProxy::ComputeRagdollTargetYaw(float DeltaSeconds, double CurrentYawDeg, double& OutYawDeg)
{
	using namespace TheatreCharacterProxyPrivate;

	OutYawDeg = CurrentYawDeg;
	if (RagdollActiveYawRule == ETheatreRagdollYawRule::Frozen)
	{
		OutYawDeg = RagdollTriggerYawDeg;
		++RagdollStats.YawFrozenSteps;
		return TEXT("frozen (rule)");
	}
	// GASP: TriggerRagdoll sets Ragdoll_FreezeCapsuleRotation and a RetriggerableDelay(0.25) clears it; while set,
	// Get_RagdollTargetOrientation returns Conv_RotatorToVector(K2_GetActorRotation()) = hold the current yaw.
	const int32 FreezeSteps = FMath::Max(1, FMath::RoundToInt(GGaspYawFreezeSeconds / FMath::Max(static_cast<double>(DeltaSeconds), UE_SMALL_NUMBER)));
	if (RagdollStats.Steps <= FreezeSteps)
	{
		++RagdollStats.YawFrozenSteps;
		return TEXT("frozen (first 0.25 s)");
	}
	// Ragdoll_PlayRollingGetups() == VSizeXY(Ragdoll_COM_Velocity) > 150 -> Normal(MakeVector(vx, vy, 0), 0.0001); the mode turns the
	// vector into the capsule rotation with Conv_VectorToRotator.
	if (RagdollStats.LastComPlanarSpeedCmS > GGaspRollingComSpeedCmS)
	{
		OutYawDeg = FVector(RagdollLastComVelocity.X, RagdollLastComVelocity.Y, 0.0).GetSafeNormal(GGaspRollingNormalTolerance).Rotation().Yaw;
		++RagdollStats.YawRollingSteps;
		return TEXT("rolling (COM planar velocity)");
	}
	// Otherwise the rotation of Get_RagdollTransform: MakeRotFromZX(Z = (0,0,1), X = R.Z > 0 ? (spine_05 - pelvis) * -1 : spine_05 - pelvis),
	// R = GetRightVector(spine_05 world rotation), both from GetBoneTransform(World). GASP reads those BONES in ProduceInput, i.e. last
	// frame's blended pose; a body's frame IS its bone's frame, and this step's bodies are the newest copy of that pose - so Theatre is
	// one step fresher than GASP here (stated, not hidden; the bones are not usable now - the read buffer holds the anim pose until
	// this tick's blend + flip).
	const USkeletalMeshComponent* Sim = SkelComp;
	const FBodyInstance* Pelvis = Sim ? Sim->GetBodyInstance(GRagdollPelvisBone) : nullptr;
	const FBodyInstance* Spine = Sim ? Sim->GetBodyInstance(GRagdollSpine05Bone) : nullptr;
	if (!Pelvis || !Spine || !Pelvis->IsValidBodyInstance() || !Spine->IsValidBodyInstance())
	{
		if (RagdollStats.YawMissingBodySteps++ == 0)
		{
			UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] FOLLOW YAW: no valid '%s' / '%s' body on %s - yaw HELD (counted; logged once)."),
				*GetName(), *GRagdollPelvisBone.ToString(), *GRagdollSpine05Bone.ToString(), *GetNameSafe(Sim));
		}
		return TEXT("held (no spine_05 / pelvis body)");
	}
	const FTransform SpineTM = Spine->GetUnrealWorldTransform();
	const FVector Right = SpineTM.GetRotation().GetAxisY();
	const FVector Axis = SpineTM.GetLocation() - Pelvis->GetUnrealWorldTransform().GetLocation();
	// UKismetMathLibrary::MakeRotFromZX == FRotationMatrix::MakeFromZX(Z, X).Rotator() - including its degenerate case (X parallel to Z).
	OutYawDeg = FRotationMatrix::MakeFromZX(FVector::UpVector, Right.Z > 0.0 ? -Axis : Axis).Rotator().Yaw;
	++RagdollStats.YawTorsoSteps;
	return TEXT("torso (pelvis -> spine_05)");
}

bool ATheatreCharacterProxy::ExitRagdollToGetUp(FTheatreGetUpResult& Out)
{
	using namespace TheatreCharacterProxyPrivate;

	Out = FTheatreGetUpResult();
	auto Refuse = [this, &Out](const FString& Why)
	{
		Out.bOk = false;
		Out.Refusal = Why;
		UE_LOG(LogTheatreCharacterProxy, Warning, TEXT("RAGDOLL [%s] GETUP REFUSED: %s | the ragdoll continues (physics untouched; a snapshot / pose-history write already made is harmless - the ABP reads the snapshot only in its Blend Out state)."),
			*GetName(), *Why);
		return false;
	};
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::ExitRagdollToGetUp off the game thread - ignored")))
	{
		return false;
	}
	USkeletalMeshComponent* Sim = SkelComp;
	UAnimInstance* Anim = Sim ? Sim->GetAnimInstance() : nullptr;
	if (!bRagdolling)
	{
		return Refuse(TEXT("not ragdolling"));
	}
	if (!bRagdollPosePathLive)
	{
		return Refuse(TEXT("the pose path is not live (not an editor world) - this get-up is built on the editor-world pose path only"));
	}
	if (RagdollBlendFrame != GFrameCounter || !Sim || !Anim)
	{
		return Refuse(FString::Printf(TEXT("this frame's physics blend + flip has not run (blend frame %llu, now %llu) or there is no SIM anim instance (%s) - call it after TG_PostPhysics of the same frame (e.g. a post-actor tick), or the snapshot reads the ANIM pose, not the bodies"),
			RagdollBlendFrame, GFrameCounter, *GetNameSafe(Anim)));
	}
	const FAnimNode_PoseSearchHistoryCollector_Base* History = UPoseSearchLibrary::FindPoseHistoryNode(GetUpPoseHistoryName, Anim);
	if (!History)
	{
		return Refuse(FString::Printf(TEXT("no pose history node named '%s' on %s (doc 78 Q4: GASP's literal, read from On_RagdollMode_Exit's bytecode)"),
			*GetUpPoseHistoryName.ToString(), *Anim->GetClass()->GetName()));
	}

	// doc 78 Q3 (bytecode): RollingGetup = Ragdoll_PlayRollingGetups() = VSizeXY(Ragdoll_COM_Velocity) > 150, evaluated at the exit.
	Out.ComPlanarSpeedCmS = RagdollStats.LastComPlanarSpeedCmS;
	Out.bRollingGetup = Out.ComPlanarSpeedCmS > GGaspRollingComSpeedCmS;
	Out.ExitRagdollStep = RagdollStats.Steps;
	Out.SimComponentAtSnapshot = Sim->GetComponentTransform();
	const int32 PelvisIdx = Sim->GetBoneIndex(GRagdollPelvisBone);
	const TArray<FTransform>& CS = Sim->GetComponentSpaceTransforms();
	Out.PelvisCsAtSnapshot = CS.IsValidIndex(PelvisIdx) ? CS[PelvisIdx].GetLocation() : FVector::ZeroVector;

	// GASP's On_RagdollMode_Exit in its order (bytecode): [capsule collision profile reset = the collider restore inside StopRagdoll]
	// -> SavePoseSnapshot('Ragdoll') -> OverridePoseHistoryFromOwningMesh(anim, 'PoseHistory') -> CHT_GetUpMontages -> play. Both reads
	// take the SIM mesh's read buffer, which THIS frame's flip filled with the physics pose (checked above), in the frame of the component
	// the follow placed: snapshot, pose history and montage root share one frame (doc 78 §2.8, no re-seat pop by construction).
	Anim->SavePoseSnapshot(GetUpSnapshotName);
	UPoseSearchLibrary::OverridePoseHistoryFromOwningMesh(Anim, GetUpPoseHistoryName);
	UAnimMontage* M = EvaluateGetUpChooser(Anim, History->GetPoseHistoryReference(), Out.bRollingGetup, Out);
	if (!M)
	{
		return Refuse(Out.Refusal);
	}
	// Play BEFORE the physics comes off, so a refusal still leaves a ragdoll (a stopped ragdoll cannot be resumed). GASP:
	// PlayMoverMontage(montage, rate 1.0, StartingPosition = MontageStartTime, section None, bShouldStopAllMontages = true).
	if (Anim->Montage_Play(M, 1.0f, EMontagePlayReturnType::MontageLength, Out.StartTime, /*bStopAllMontages=*/true) <= 0.0f)
	{
		return Refuse(FString::Printf(TEXT("Montage_Play(%s @ %.4f s) refused (wrong skeleton for %s / no slot?)"), *M->GetName(), Out.StartTime, *GetPathNameSafe(Sim->GetSkeletalMeshAsset())));
	}

	// Physics off NOW (doc 78 §2.8 step 5): Theatre's non-ragdoll state is fully kinematic, so GASP's one-frame PCC delay is not needed
	// ("This delay is NOT necessary if the default profile is fully kinematic", G6). Releases the stepper; restores collision, driver, seam.
	const int32 UsersBefore = FTheatreEditorPhysicsStepper::NumUsers();
	StopRagdoll(TEXT("get-up hand-off (doc 78 §2.8)"));

	// The get-up owns the root until EndGetUp: the driver stays frozen whatever StopRagdoll restored, and the seam reports GetUp ->
	// OnGround to the ABP (Q5), which leaves its Ragdoll machine for 'Blend Out Pose' (the 'Ragdoll' snapshot; transition crossfade 0.0).
	bGettingUp = true;
	bGetUpDriverTouched = false;
	if (NavDriver)
	{
		bGetUpPrevDriverTick = NavDriver->IsComponentTickEnabled();
		bGetUpDriverTouched = true;
		NavDriver->StopMovementImmediately();
		NavDriver->SetComponentTickEnabled(false);
	}
	{
		FTheatrePawnAnimOverride O;
		O.Mode = ETheatrePawnModeOverride::GetUp;
		O.Velocity = FVector::ZeroVector; // at rest; the consumer writes the applied root motion from the next step on
		O.GroundLocation = RagdollStats.LastFollowGround;
		O.bIsPlayingRootMotion = M->HasRootMotion();
		AnimOverride = O;
	}
	Out.Montage = M;
	Out.bOk = true;
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] GETUP: %s @ %.4f s (length %.4f, root motion %d) | rolling get-up %d (COM planar %.2f cm/s; > %.0f = rolling, doc 78 Q3 GASP rule) | %s | snapshot '%s' + pose history '%s' at ragdoll step %d | SIM comp %s yaw %.3f, pelvis CS %s | physics off: stepper users %d -> %d | seam GetUp (IsRagdoll %d, IsTraversing %d -> the ABP reads OnGround), nav driver frozen (was %d) | yaw rule %s"),
		*GetName(), *M->GetName(), Out.StartTime, M->GetPlayLength(), M->HasRootMotion() ? 1 : 0, Out.bRollingGetup ? 1 : 0, Out.ComPlanarSpeedCmS, GGaspRollingComSpeedCmS,
		*Out.ContextText, *GetUpSnapshotName.ToString(), *GetUpPoseHistoryName.ToString(), Out.ExitRagdollStep,
		*Out.SimComponentAtSnapshot.GetLocation().ToCompactString(), Out.SimComponentAtSnapshot.Rotator().Yaw, *Out.PelvisCsAtSnapshot.ToCompactString(),
		UsersBefore, FTheatreEditorPhysicsStepper::NumUsers(), IsRagdoll() ? 1 : 0, IsTraversing() ? 1 : 0, bGetUpPrevDriverTick ? 1 : 0, YawRuleText(RagdollActiveYawRule));
	return true;
}

void ATheatreCharacterProxy::EndGetUp(const TCHAR* Why)
{
	if (!bGettingUp)
	{
		return;
	}
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::EndGetUp off the game thread - ignored")))
	{
		return;
	}
	bGettingUp = false;
	const ETheatrePawnModeOverride SeamWas = AnimOverride.Mode;
	if (AnimOverride.Mode == ETheatrePawnModeOverride::GetUp)
	{
		AnimOverride = FTheatrePawnAnimOverride(); // doc 78 §2.8 step 8: ClearAnimStateOverride (only if the seam is still the get-up's)
	}
	if (NavDriver && bGetUpDriverTouched)
	{
		NavDriver->SetComponentTickEnabled(bGetUpPrevDriverTick);
	}
	bGetUpDriverTouched = false;
	UE_LOG(LogTheatreCharacterProxy, Log, TEXT("RAGDOLL [%s] GETUP END (%s): seam %s -> %s, nav driver tick %s (as it was before the get-up)"),
		*GetName(), Why, TheatreCharacterProxyPrivate::ModeText(SeamWas), TheatreCharacterProxyPrivate::ModeText(AnimOverride.Mode),
		NavDriver ? (NavDriver->IsComponentTickEnabled() ? TEXT("on") : TEXT("off")) : TEXT("-"));
}

void ATheatreCharacterProxy::ExecuteRagdollPoseTick(ETheatreRagdollPoseStage Stage, float DeltaSeconds, FTickFunction& ThisTickFunction)
{
	USkeletalMeshComponent* Sim = SkelComp;
	if (!bRagdolling || !bRagdollPosePathLive || !Sim || !Sim->IsRegistered())
	{
		return;
	}
	if (Stage == ETheatreRagdollPoseStage::Blend)
	{
		++RagdollStats.Steps;
		// Follow BEFORE the blend (doc 78 §2.4): the blend reads the bodies against the component transform as it is now. Moving
		// the parent between the blend and the flip (or after the flip, before VisibleManny) would leave the pose expressed in
		// the pre-move frame and drawn in the post-move one - a gap equal to the follow delta.
		TickRagdollFollow(DeltaSeconds);
		// The rest detector only reads body velocities (synced at EndPhysics); it does not depend on the blend.
		TickRagdollRest(DeltaSeconds);
		// BlendInPhysicsInternal's own preconditions (PhysAnim.cpp:424-434): without them it writes nothing, and then there
		// is nothing to flip either.
		if (!Sim->GetSkeletalMeshAsset() || Sim->Bodies.Num() == 0 || !CollisionEnabledHasPhysics(Sim->GetCollisionEnabled()))
		{
			return;
		}
		// Deprecated-public, and the ONLY public entry to the blend (see the header). Passing THIS tick function is what
		// makes the parallel path legal: it parks its completion task on our completion handle (PhysAnim.cpp:452), so the
		// flip tick - which depends on us - runs after the blended pose is in the buffer.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Sim->BlendInPhysics(ThisTickFunction);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		RagdollBlendFrame = GFrameCounter;
		return;
	}
	if (RagdollBlendFrame != GFrameCounter)
	{
		return; // no blend this frame: flipping now would show the stale half of the buffer
	}
#if WITH_EDITOR
	// The blend wrote the EDITABLE half; FinalizeBoneTransform only flips when bNeedToFlipSpaceBaseBuffers is set
	// (SkinnedMeshComponent.cpp ~:4902), and the editor-world RefreshBoneTransforms already spent it on the anim pose.
	// "Called after modifying Component Space Transforms externally" - exactly one flip (SP2: bone/body gap 0.00 cm).
	Sim->ApplyEditedComponentSpaceTransforms();
	++RagdollFlipCount;
#endif
}

// ---- P1 pawn state seam (doc 77). See the header block for the threading argument. ----------------------------------

bool ATheatreCharacterProxy::IsTraversing() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::IsTraversing off the game thread - the seam is game-thread data"));
	return AnimOverride.Mode == ETheatrePawnModeOverride::Traversing;
}

bool ATheatreCharacterProxy::IsRagdoll() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::IsRagdoll off the game thread - the seam is game-thread data"));
	return bRagdolling;
}

FVector ATheatreCharacterProxy::GetAnimVelocity() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::GetAnimVelocity off the game thread - the seam is game-thread data"));
	if (HasAnimStateOverride())
	{
		return AnimOverride.Velocity;
	}
	// Unset = the pre-P1 Blueprint wire (GetNavDriver -> GetPlanarVelocity), value for value. Zero without a driver,
	// which is what the Blueprint's accessed-None call returned.
	return NavDriver ? NavDriver->GetPlanarVelocity() : FVector::ZeroVector;
}

FVector ATheatreCharacterProxy::GetAnimGroundLocation() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::GetAnimGroundLocation off the game thread - the seam is game-thread data"));
	if (HasAnimStateOverride())
	{
		return AnimOverride.GroundLocation;
	}
	return NavDriver ? NavDriver->GetGroundLocation() : FVector::ZeroVector;
}

bool ATheatreCharacterProxy::GetIsPlayingRootMotion() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::GetIsPlayingRootMotion off the game thread - the seam is game-thread data"));
	return HasAnimStateOverride() && AnimOverride.bIsPlayingRootMotion;
}

void ATheatreCharacterProxy::SetAnimStateOverride(const FTheatrePawnAnimOverride& InOverride)
{
	// Refused, not raced: the ABP reads this during the mesh tick on the game thread. A write from anywhere else could
	// land mid-read of the struct.
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::SetAnimStateOverride off the game thread - ignored")))
	{
		return;
	}
	AnimOverride = InOverride;
	if (AnimOverride.Mode == ETheatrePawnModeOverride::None)
	{
		AnimOverride = FTheatrePawnAnimOverride(); // a None override carries no stale velocity / ground
	}
}

void ATheatreCharacterProxy::ClearAnimStateOverride()
{
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::ClearAnimStateOverride off the game thread - ignored")))
	{
		return;
	}
	AnimOverride = FTheatrePawnAnimOverride();
}

// ---- Jump seam (doc 90 §2.2). Same threading contract as the P1 seam above; the forecast is the one any-thread read. -------------

bool ATheatreCharacterProxy::IsInAir() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::IsInAir off the game thread - the seam is game-thread data"));
	return AnimOverride.Mode == ETheatrePawnModeOverride::InAir;
}

bool ATheatreCharacterProxy::GetAnimJustLanded() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::GetAnimJustLanded off the game thread - the seam is game-thread data"));
	return AnimLanding.bJustLanded;
}

FVector ATheatreCharacterProxy::GetAnimLandVelocity() const
{
	ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::GetAnimLandVelocity off the game thread - the seam is game-thread data"));
	return AnimLanding.LandVelocity;
}

void ATheatreCharacterProxy::SetAnimLanding(bool bInJustLanded, const FVector& InLandVelocity)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::SetAnimLanding off the game thread - ignored")))
	{
		return;
	}
	AnimLanding.bJustLanded = bInJustLanded;
	AnimLanding.LandVelocity = InLandVelocity;
}

void ATheatreCharacterProxy::ClearAnimLanding()
{
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::ClearAnimLanding off the game thread - ignored")))
	{
		return;
	}
	AnimLanding = FTheatrePawnLanding();
}

void ATheatreCharacterProxy::SetJumpArcForecast(const FTheatreJumpArcForecast& InForecast)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::SetJumpArcForecast off the game thread - ignored")))
	{
		return;
	}
	FScopeLock Lock(&JumpForecastLock);
	JumpForecast = InForecast;
	bHasJumpForecast = true;
}

void ATheatreCharacterProxy::ClearJumpArcForecast()
{
	if (!ensureMsgf(IsInGameThread(), TEXT("ATheatreCharacterProxy::ClearJumpArcForecast off the game thread - ignored")))
	{
		return;
	}
	FScopeLock Lock(&JumpForecastLock);
	JumpForecast = FTheatreJumpArcForecast();
	bHasJumpForecast = false;
}

bool ATheatreCharacterProxy::GetJumpArcForecast(FTheatreJumpArcForecast& OutForecast) const
{
	// Any thread (the predictor's Predict / GetCurrentState run in the mesh's parallel anim update). A copy under the lock.
	FScopeLock Lock(&JumpForecastLock);
	if (!bHasJumpForecast)
	{
		return false;
	}
	OutForecast = JumpForecast;
	return true;
}

const FNavAgentProperties& ATheatreCharacterProxy::GetNavAgentPropertiesRef() const
{
	INavMovementInterface* NavMovementInterface = FindComponentByInterface<INavMovementInterface>();
	return NavMovementInterface
		? NavMovementInterface->GetNavAgentPropertiesRef()
		: FNavAgentProperties::DefaultProperties;
}

FVector ATheatreCharacterProxy::GetNavAgentLocation() const
{
	// Computed from the collider DIRECTLY, and it MUST stay identical to
	// UTheatreNavDriverComponent::GetFeetLocation. PathFollowing reads feet from the driver while the
	// nav system reads them from here; a divergence between the two presents as an agent that never
	// arrives at a goal it is already standing on.
	//
	// APawn's own implementation is derived from BaseEyeHeight, which is meaningless for this proxy —
	// overriding is not optional. And note there is deliberately no null-and-fall-through chain: a
	// constant InvalidLocation makes every block sample identical, UPathFollowingComponent::IsBlocked()
	// goes true, and the run aborts in a way OBSERVATIONALLY IDENTICAL to correct block detection.
	if (!Collider)
	{
		return FNavigationSystem::InvalidLocation;
	}

	return Collider->GetComponentLocation() - FVector(0.0, 0.0, Collider->Bounds.BoxExtent.Z);
}

void ATheatreCharacterProxy::GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset,
	FVector& GoalOffset, float& GoalRadius, float& GoalHalfHeight) const
{
	// CAUTION — this feeds the acceptance test, and the requested acceptance radius is usually a Max
	// LOSER against it: UPathFollowingComponent::HasReachedInternal takes
	// Max(RadiusThreshold, GoalRadius + AgentRadius * MinAgentRadiusPct) with MinAgentRadiusPct = 1.1
	// (PathFollowingComponent.cpp:136, 1446), and the box collider yields an agent radius near 48cm.
	// That is an OPEN LEAD DECISION (brief 37 D3) and is deliberately NOT worked around here.
	GoalOffset = FVector::ZeroVector;
	GetSimpleCollisionCylinder(GoalRadius, GoalHalfHeight);
}
