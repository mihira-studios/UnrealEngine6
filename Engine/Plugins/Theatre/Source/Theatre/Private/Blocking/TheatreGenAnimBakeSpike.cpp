// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// SPIKE — the GenAnimTake kill shot (.crew/design/51-brief-gen-anim-take.md, Risks #1).
//
// QUESTION: can one nav-driven proxy AND its locomotion ABP be stepped by hand at a FIXED dt in
// Theatre's editor world, reading bones on every step, and does the same input give the same bones
// twice? Everything verified to date ran live on the editor's wall-clock tick; a take bake cannot.
//
// WHAT IT DOES. Spawns one SimulationProxyClass proxy, gives it a two-point path (no navmesh, no
// Recast - the question is the stepping, not the pathing), and runs a manual loop:
//     ++GFrameCounter  -> PathFollowing -> NavDriver -> TickAnimation -> RefreshBoneTransforms(null)
// in exactly the order the tick prerequisites enforce live (mesh after driver after PathFollowing).
// RefreshBoneTransforms with a null tick function evaluates SYNCHRONOUSLY on the game thread
// (SkeletalMeshComponent.cpp:~2920, bDoParallelEvaluation needs a TickFunction), so every read
// sees this step's pose. It does that TWICE with fresh proxies and compares.
//
// WHY ++GFrameCounter. The driver's request-freshness test is GFrameCounter-based (ApplyPlanarMotion):
// with the counter frozen inside one console command, every request stays "fresh" forever and a
// finished path never goes stale - the character would coast on its last direction. Advancing it is
// what a real frame does; it is monotonic, so nothing that reads it can go backwards. SPIKE-ONLY: a
// production baker must replace the frame-counter freshness with a step counter it owns.
//
// READ THE RESULT:
//   * "moved" ~= the requested distance, and "pose varied" well above 0 - both runs actually walked
//     under the ABP (not a sliding reference pose). If pose-varied is ~0 the ABP never ran in the loop.
//   * "max bone delta A vs B" - the determinism answer. ~0 (float noise) = deterministic. Centimetres
//     = the ABP/pose search depends on something the loop does not control (wall clock, RNG, history
//     carried between runs).
//   * "wall" vs "sim" seconds - whether a bake can run faster than realtime.
//
// Throwaway. Delete once the brief's architecture has consumed the answer.
// =====================================================================================

#include "Actors/TheatreActor.h"
#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavCornerRounding.h"
#include "Blocking/TheatreGenAnimRecordHooks.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "TheatreStageSettings.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBakeSpike, Log, All);

namespace TheatreGenAnimBakeSpike
{
	// Bones sampled per step. Pelvis and feet carry the locomotion; a hand proves the upper body is
	// animated too. All exist on both SKM_UEFN_Mannequin and SKM_Manny.
	static const TCHAR* GSampledBones[] = { TEXT("pelvis"), TEXT("foot_l"), TEXT("foot_r"), TEXT("hand_r") };
	static constexpr int32 GNumBones = UE_ARRAY_COUNT(GSampledBones);

	/** 0 = mesh TickComponent (default), 1 = TickAnimation + RefreshBoneTransforms(null). 10th spike arg. */
	static int32 GMeshTickMode = 0;

	struct FRunResult
	{
		bool bOk = false;
		TArray<FVector> Root;                 // feet location per step
		TArray<FVector> Bones[GNumBones];     // component-space bone locations per step
		// Recorder only (empty for the hand-stepped bake): per step, the path index being walked toward,
		// ground speed and gait - so a divergence in the CSV can be pinned to "at the corner" / "at the gait change".
		TArray<int32> Leg;
		TArray<float> SpeedCmS;
		TArray<uint8> Gait;
		int32 SettleStep = -1;                // first step of the settle window (speed < threshold for N frames)
		double WallSeconds = 0.0;
		FString AnimClass;
		FString Mesh;
	};

	/**
	 * RUN 2 PROBE. Run 2 (14:43) was deterministic to 0.0000cm - because nothing happened: foot_l
	 * moved 0.7cm over a 6m walk, the capsule slid under a standing pose. TickAnimation has no editor
	 * gate (SkeletalMeshComponent.cpp:1696), so the ABP IS updating and is choosing not to walk. These
	 * are the ABP's own decision variables (names from its name table), read by reflection so the log
	 * says which input it reads as "not moving", next to what the driver is actually reporting.
	 */
	// IsMoving / IsStarting / InAir are ABP FUNCTIONS, not variables (run 3 reported them <absent>).
	static const TCHAR* GAbpVars[] = { TEXT("HasMover"), TEXT("Speed2D"), TEXT("HasVelocity"), TEXT("HasAcceleration"),
		TEXT("MovementMode"), TEXT("MovementState"), TEXT("Gait"), TEXT("Stance"), TEXT("CurrentSelectedDatabase"),
		TEXT("CharacterProperties") };

	/**
	 * TYPED read, not ExportText: run 3 found every variable and exported every one as an EMPTY string,
	 * which is indistinguishable from "value is blank". Anything this does not know prints its FProperty
	 * type, so nothing can come back silently empty again.
	 */
	static FString ReadProperty(const FProperty* Prop, const void* Container, int32 Depth = 0)
	{
		if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
		{
			const void* StructPtr = StructProp->ContainerPtrToValuePtr<void>(Container);
			if (StructProp->Struct == TBaseStructure<FVector>::Get())
			{
				const FVector& V = *static_cast<const FVector*>(StructPtr);
				return FString::Printf(TEXT("(%.1f,%.1f,%.1f)"), V.X, V.Y, V.Z);
			}
			if (Depth >= 1)
			{
				return FString::Printf(TEXT("<%s>"), *StructProp->Struct->GetName());
			}
			// One level into a Blueprint struct (S_CharacterPropertiesForAnimation): what the pawn HANDS
			// the ABP through the BPI. Field names of a user struct carry a GUID suffix; keep the head.
			FString Out = TEXT("{");
			for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
			{
				FString FieldName = It->GetName();
				int32 Underscore;
				if (FieldName.FindChar(TEXT('_'), Underscore))
				{
					FieldName.LeftInline(Underscore);
				}
				Out += FString::Printf(TEXT("%s=%s "), *FieldName, *ReadProperty(*It, StructPtr, Depth + 1));
			}
			return Out.TrimEnd() + TEXT("}");
		}
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Prop))
		{
			return Bool->GetPropertyValue_InContainer(Container) ? TEXT("true") : TEXT("false");
		}
		if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Prop))
		{
			const int64 V = EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(EnumProp->ContainerPtrToValuePtr<void>(Container));
			return EnumProp->GetEnum() ? EnumProp->GetEnum()->GetDisplayNameTextByValue(V).ToString() : FString::Printf(TEXT("%lld"), V);
		}
		if (const FByteProperty* Byte = CastField<FByteProperty>(Prop))
		{
			const uint8 V = Byte->GetPropertyValue_InContainer(Container);
			return Byte->Enum ? Byte->Enum->GetDisplayNameTextByValue(V).ToString() : FString::Printf(TEXT("%d"), V);
		}
		if (const FNumericProperty* Num = CastField<FNumericProperty>(Prop))
		{
			const void* Ptr = Num->ContainerPtrToValuePtr<void>(Container);
			return Num->IsFloatingPoint() ? FString::Printf(TEXT("%.2f"), Num->GetFloatingPointPropertyValue(Ptr))
			                              : FString::Printf(TEXT("%lld"), Num->GetSignedIntPropertyValue(Ptr));
		}
		if (const FObjectPropertyBase* Obj = CastField<FObjectPropertyBase>(Prop))
		{
			return GetNameSafe(Obj->GetObjectPropertyValue_InContainer(Container));
		}
		return FString::Printf(TEXT("<%s>"), *Prop->GetClass()->GetName());
	}

	static void LogAbpState(const USkeletalMeshComponent* Skel, const UTheatreNavDriverComponent* Driver, int32 Step, float Dt)
	{
		const UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		FString Line;
		for (const TCHAR* Name : GAbpVars)
		{
			FString Value = TEXT("<absent>");
			if (Anim)
			{
				if (const FProperty* Prop = Anim->GetClass()->FindPropertyByName(FName(Name)))
				{
					Value = ReadProperty(Prop, Anim);
				}
			}
			Line += FString::Printf(TEXT(" %s=%s"), Name, *Value);
		}
		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("    t=%.2fs ABP:%s | driver: vel=%.1f inputAccel=%.0f ground=%.1f gait=%d | visTick=%d recentlyRendered=%d"),
			(Step + 1) * Dt, *Line,
			Driver->GetVelocityForNavMovement().Size2D(), Driver->GetInputAcceleration().Size2D(),
			Driver->GetGroundSpeedCmS(), static_cast<int32>(Driver->GetGaitIndex()),
			static_cast<int32>(Skel->VisibilityBasedAnimTickOption), Skel->bRecentlyRendered ? 1 : 0);
	}

	/**
	 * RUN 6 PARTITION (19:04 - ticking the actor changed nothing, so the Event-Tick theory is FALSE).
	 * Calls the pawn's Get_PropertiesForAnimation OURSELVES and dumps what it returns, next to the ABP's view
	 * of its owner. Pawn returns real motion => the pawn is fine and the ABP is not asking (a gate decided
	 * elsewhere). Pawn returns defaults => the pawn side is what the loop fails to feed.
	 */
	static void LogPawnSide(AActor* Actor, const USkeletalMeshComponent* Skel, const TCHAR* When)
	{
		const UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		FString Returned = TEXT("<no Get_PropertiesForAnimation on actor>");
		if (UFunction* Fn = Actor ? Actor->FindFunction(FName(TEXT("Get_PropertiesForAnimation"))) : nullptr)
		{
			uint8* Parms = static_cast<uint8*>(FMemory_Alloca(FMath::Max<int32>(1, Fn->ParmsSize)));
			FMemory::Memzero(Parms, Fn->ParmsSize);
			for (TFieldIterator<FProperty> It(Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				It->InitializeValue_InContainer(Parms);
			}
			Actor->ProcessEvent(Fn, Parms);
			Returned.Reset();
			for (TFieldIterator<FProperty> It(Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
				{
					Returned += FString::Printf(TEXT("%s=%s "), *It->GetName(), *ReadProperty(*It, Parms));
				}
			}
			for (TFieldIterator<FProperty> It(Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				It->DestroyValue_InContainer(Parms);
			}
		}
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("    [%s] ABP owner pawn=%s | PAWN RETURNS: %s"),
			When, *GetNameSafe(Anim ? Anim->TryGetPawnOwner() : nullptr), *Returned);
	}

	static float ReadCVar(const TCHAR* Name, float Fallback)
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
		return Var ? Var->GetFloat() : Fallback;
	}

	/**
	 * Every primitive the USD stage resolves to a /chr/ prim - the same set the group drive excludes
	 * from its ground trace (TheatreNavGroup.cpp, "ground trace ignores N character component(s)").
	 * Run 1 of this spike (2026-09-24) skipped it: the proxy spawned on hero1_1's own spot, the trace
	 * hit that Manny's head, the driver lifted it +180.5cm in one step, and the ABP read the pop as
	 * airborne - feet moved 2-5cm over a 6m walk and the bones diverged 46cm between runs.
	 */
	static TArray<TWeakObjectPtr<UPrimitiveComponent>> GatherCharacterComponents(UWorld* World)
	{
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Out;
		AUsdStageActor* StageActor = nullptr;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			StageActor = *It;
			break;
		}
		if (!StageActor)
		{
			UE_LOG(LogTheatreBakeSpike, Warning, TEXT("No AUsdStageActor - stage characters are NOT excluded from the ground trace."));
			return Out;
		}
		// TActorIterator, not GetAllLevelActors: the latter filters RF_Transient and misses every
		// USD-spawned actor (the group drive's own note on the same loop).
		for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
		{
			TInlineComponentArray<UPrimitiveComponent*> Components;
			(*ActorIt)->GetComponents(Components);
			// A character's Theatre stand-in (ATheatreActor, linked to a /chr/ prim) is not USD-generated, so the
			// source-prim test below misses it - and its Collider box sits exactly on the slot a bake spawns on,
			// which put the proxy's first ground hit 84cm up on the stand-in's lid (2026-09-25 read-back run).
			const ATheatreActor* TheatreActor = Cast<ATheatreActor>(*ActorIt);
			const bool bCharacterStandIn = TheatreActor
				&& TheatreNavAreas::CategoryFromPrimPath(TheatreActor->GetLinkedPrim()) == ETheatreNavCategory::Chr;
			for (UPrimitiveComponent* Component : Components)
			{
				if (Component && (bCharacterStandIn
					|| TheatreNavAreas::CategoryFromPrimPath(StageActor->GetSourcePrimPath(Component)) == ETheatreNavCategory::Chr))
				{
					Out.Add(Component);
				}
			}
		}
		return Out;
	}

	/**
	 * Spawn + configure one proxy exactly as Theatre.NavGroupDrive does (MakeCharacter, agent size,
	 * BeginPlay, PathFollowing init) and hand it the polyline Points (feet positions; [0] = start, Last =
	 * goal, anything between = a PASS-THROUGH corner, exactly what an action-less via mark is to the group
	 * drive: a path vertex with no approach). bManualTick disables every tick on it BEFORE the move is
	 * requested, for the hand-stepped bake; the realtime recorder leaves them on so the world ticks it like a
	 * live proxy. Returns null (and logs) on any failure; nothing is left spawned.
	 */
	static ATheatreCharacterProxy* SpawnProxy(UWorld* World, TConstArrayView<FVector> Points,
		float SpeedCmS, const TCHAR* Label, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& CharacterComponents,
		bool bManualTick, const TOptional<float>& SpawnYawDeg = TOptional<float>())
	{
		check(Points.Num() >= 2);
		const FVector& StartFeet = Points[0];
		const FVector& GoalFeet = Points.Last();
		const float AgentRadiusCm = ReadCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 34.0f);
		const float AgentHeightCm = ReadCVar(TEXT("Theatre.Nav.AgentHeightCm"), 180.0f);

		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}

		// Face the FIRST leg, not the goal: on an L the goal is off to the side.
		const FVector Dir = (Points[1] - StartFeet).GetSafeNormal2D();
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		// SpawnYawDeg is set only by the hooked (read-back) recorder, which must start on the character's own
		// measured facing; unset keeps the first-leg facing every existing spike uses.
		const FRotator SpawnRotation = SpawnYawDeg.IsSet() ? FRotator(0.0, SpawnYawDeg.GetValue(), 0.0) : Dir.Rotation();
		ATheatreCharacterProxy* Actor = World->SpawnActor<ATheatreCharacterProxy>(ProxyClass,
			StartFeet + FVector(0.0, 0.0, AgentHeightCm * 0.5), SpawnRotation, SpawnParams);
		if (!Actor)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] spawn failed."), Label);
			return nullptr;
		}

		UTheatreNavDriverComponent* Driver = Actor->GetNavDriver();
		UTheatrePathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>();
		// Same order as the group drive: MakeCharacter first, since it is what (re)builds the anim instance.
		Actor->MakeCharacter(UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous());
		USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh();
		if (!Driver || !PathFollow || !Skel)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] proxy is missing driver/pathfollow/mesh."), Label);
			World->DestroyActor(Actor);
			return nullptr;
		}

		Driver->NavAgentProps.AgentRadius = AgentRadiusCm;
		Driver->NavAgentProps.AgentHeight = AgentHeightCm;
		Driver->MaxSpeedCmS = SpeedCmS;
		Driver->GroundIgnoredComponents = CharacterComponents;
		Actor->SetAgentExtent(AgentRadiusCm, AgentHeightCm * 0.5f);
		if (!Actor->HasActorBegunPlay())
		{
			Actor->DispatchBeginPlay();
		}
		if (!PathFollow->HasBeenInitialized())
		{
			PathFollow->InitializeComponent();
		}

		if (bManualTick)
		{
			Actor->SetActorTickEnabled(false);
			PathFollow->SetComponentTickEnabled(false);
			Driver->SetComponentTickEnabled(false);
			Skel->SetComponentTickEnabled(false);
		}

		FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(TArray<FVector>(Points), /*InBase=*/nullptr);
		FAIMoveRequest MoveRequest(GoalFeet);
		MoveRequest.SetAcceptanceRadius(5.0f);
		MoveRequest.SetUsePathfinding(false);
		MoveRequest.SetProjectGoalLocation(false);
		if (!PathFollow->RequestMove(MoveRequest, Path).IsValid())
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] RequestMove refused the path."), Label);
			World->DestroyActor(Actor);
			return nullptr;
		}
		return Actor;
	}

	static FRunResult RunOnce(UWorld* World, const FVector& StartFeet, const FVector& GoalFeet,
		float SpeedCmS, int32 NumSteps, float Dt, const TCHAR* Label,
		const TArray<TWeakObjectPtr<UPrimitiveComponent>>& CharacterComponents)
	{
		FRunResult Result;

		const float AgentRadiusCm = ReadCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 34.0f);
		const float AgentHeightCm = ReadCVar(TEXT("Theatre.Nav.AgentHeightCm"), 180.0f);

		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}

		const FVector Dir = (GoalFeet - StartFeet).GetSafeNormal2D();
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		// Same spawn lift and facing as the group drive (TheatreNavGroup.cpp): root is the collider
		// CENTRE, so spawn half a height above the feet, facing the first segment.
		ATheatreCharacterProxy* Actor = World->SpawnActor<ATheatreCharacterProxy>(ProxyClass,
			StartFeet + FVector(0.0, 0.0, AgentHeightCm * 0.5), Dir.Rotation(), SpawnParams);
		if (!Actor)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] spawn failed."), Label);
			return Result;
		}

		UTheatreNavDriverComponent* Driver = Actor->GetNavDriver();
		UTheatrePathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>();
		USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh();
		if (!Driver || !PathFollow || !Skel)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] proxy is missing driver/pathfollow/mesh."), Label);
			World->DestroyActor(Actor);
			return Result;
		}

		Driver->NavAgentProps.AgentRadius = AgentRadiusCm;
		Driver->NavAgentProps.AgentHeight = AgentHeightCm;
		Driver->MaxSpeedCmS = SpeedCmS;
		Driver->GroundIgnoredComponents = CharacterComponents;
		Actor->SetAgentExtent(AgentRadiusCm, AgentHeightCm * 0.5f);
		Actor->MakeCharacter(UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous());
		if (!Actor->HasActorBegunPlay())
		{
			Actor->DispatchBeginPlay();
		}
		if (!PathFollow->HasBeenInitialized())
		{
			PathFollow->InitializeComponent();
		}

		// THE LIVE WORLD TICK MUST NOT ALSO DRIVE THIS ACTOR. The loop runs inside one console command,
		// so no world tick can interleave with it - but the proxy outlives the loop by nothing (it is
		// destroyed below), and disabling here makes that true by construction rather than by timing.
		Actor->SetActorTickEnabled(false);
		PathFollow->SetComponentTickEnabled(false);
		Driver->SetComponentTickEnabled(false);
		Skel->SetComponentTickEnabled(false);

		TArray<FVector> Points = { StartFeet, GoalFeet };
		FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(Points, /*InBase=*/nullptr);
		FAIMoveRequest MoveRequest(GoalFeet);
		MoveRequest.SetAcceptanceRadius(5.0f);
		MoveRequest.SetUsePathfinding(false);
		MoveRequest.SetProjectGoalLocation(false);
		if (!PathFollow->RequestMove(MoveRequest, Path).IsValid())
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("[%s] RequestMove refused the path."), Label);
			World->DestroyActor(Actor);
			return Result;
		}

		Result.AnimClass = GetNameSafe(Skel->GetAnimClass());
		Result.Mesh = GetNameSafe(Skel->GetSkeletalMeshAsset());

		// SAME SEED EVERY RUN. The ABP's idle/stop selection may draw on the global RNG; if seeding
		// removes the A/B divergence, the production baker must seed too, and that is the whole fix.
		FMath::RandInit(0x7EA7);
		FMath::SRandInit(0x7EA7);

		// State at the end of setup, BEFORE step 1: if HasMover is decided once at init, it is already false here.
		if (Label[0] == TEXT('A'))
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  [A] after setup, before step 1:"));
			LogAbpState(Skel, Driver, -1, Dt);
			LogPawnSide(Actor, Skel, TEXT("setup"));
		}

		const double WallStart = FPlatformTime::Seconds();
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			++GFrameCounter; // see the file header - spike-only

			PathFollow->TickComponent(Dt, LEVELTICK_All, nullptr);
			Driver->TickComponent(Dt, LEVELTICK_All, nullptr);

			// THE ACTOR TICKS TOO - found by run 5's partition (18:55). Live proxies report HasMover=true and a
			// populated CharacterProperties; inside this loop both stayed at defaults, because the actor's tick was
			// disabled above and never called by hand. BP_TheatreCharacter has an Event Tick (ReceiveTick in its
			// name table) - evidently where CharacterProperties is refreshed for Get_PropertiesForAnimation to
			// return. After the driver (so it reads this step's motion), before the anim update (which reads it).
			// A PRODUCTION BAKER MUST DO THE SAME: the pawn's Blueprint tick is part of the animation data path.
			Actor->TickActor(Dt, LEVELTICK_All, Actor->PrimaryActorTick);

			if (GMeshTickMode == 0)
			{
				// RUN 7 (default): the mesh's REAL TickComponent, as a live frame runs it - TickPose, update-rate
				// handling, RefreshBoneTransforms, post-evaluation, notify dispatch. Run 6 (19:12) proved the
				// pawn answers Get_PropertiesForAnimation with real motion INSIDE the loop, yet the ABP's
				// CharacterProperties/HasMover never populated - while live they do, even though a console-time
				// call to the same pawn function returns defaults. So the ABP's population rides on something in
				// the live per-frame path that TickAnimation+RefreshBoneTransforms skips. Outside the tick task
				// graph the tick function's completion handle is invalid, so evaluation still runs synchronously
				// (SkeletalMeshComponent.cpp:~2920) and the bone reads below see this step's pose.
				Skel->TickComponent(Dt, LEVELTICK_All, &Skel->PrimaryComponentTick);
			}
			else
			{
				// Mode 1: runs 1-6's direct path, kept for the A/B comparison.
				Skel->TickAnimation(Dt, /*bNeedsValidRootMotion=*/false);
				Skel->RefreshBoneTransforms(nullptr);
			}

			// Once per simulated second, run A only (B would repeat it verbatim - it is deterministic).
			if (Label[0] == TEXT('A') && (Step % FMath::Max(1, FMath::RoundToInt(1.0f / Dt))) == 0)
			{
				LogAbpState(Skel, Driver, Step, Dt);
				LogPawnSide(Actor, Skel, TEXT("loop"));
			}

			Result.Root.Add(Driver->GetFeetLocation());
			for (int32 B = 0; B < GNumBones; ++B)
			{
				Result.Bones[B].Add(Skel->GetSocketTransform(FName(GSampledBones[B]), RTS_Component).GetLocation());
			}
		}
		Result.WallSeconds = FPlatformTime::Seconds() - WallStart;

		World->DestroyActor(Actor);
		Result.bOk = true;
		return Result;
	}

	static double PoseRange(const TArray<FVector>& Samples)
	{
		FBox Box(ForceInit);
		for (const FVector& P : Samples)
		{
			Box += P;
		}
		return Box.IsValid ? Box.GetSize().Size() : 0.0;
	}

	static void Report(const FRunResult& A, const FRunResult& B, double PathLengthCm,
		int32 NumSteps, float Dt, const TCHAR* CsvPrefix);

	static void Run(const TArray<FString>& Args)
	{
		if (Args.Num() < 6)
		{
			UE_LOG(LogTheatreBakeSpike, Warning,
				TEXT("Usage: Theatre.GenAnim.BakeSpike x0 y0 z0 x1 y1 z1 [seconds=6] [hz=60] [speedCmS=150]  "
					 "(feet positions, UE cm; a straight line on flat ground - e.g. a character's start and goal marks)"));
			return;
		}

		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("No editor world."));
			return;
		}

		const FVector Start(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		const FVector Goal(FCString::Atod(*Args[3]), FCString::Atod(*Args[4]), FCString::Atod(*Args[5]));
		const float Seconds = Args.IsValidIndex(6) ? FCString::Atof(*Args[6]) : 6.0f;
		const float Hz = Args.IsValidIndex(7) ? FCString::Atof(*Args[7]) : 60.0f;
		const float Speed = Args.IsValidIndex(8) ? FCString::Atof(*Args[8]) : 150.0f;
		GMeshTickMode = Args.IsValidIndex(9) ? FCString::Atoi(*Args[9]) : 0;
		const float Dt = 1.0f / FMath::Max(1.0f, Hz);
		const int32 NumSteps = FMath::Max(1, FMath::RoundToInt(Seconds * Hz));

		// Blueprint script (the ABP's calls into BP_TheatreCharacter through the BPI) only runs in an
		// editor world while this is set - same window the drives open.
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;

		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("=== BakeSpike BEGIN %.0fcm straight line, %d steps @ %.0f Hz (%.2fs sim), speed %.0f cm/s, mesh tick mode %d (%s) ==="),
			FVector::Dist2D(Start, Goal), NumSteps, Hz, NumSteps * Dt, Speed, GMeshTickMode,
			GMeshTickMode == 0 ? TEXT("TickComponent") : TEXT("TickAnimation+Refresh"));

		const TArray<TWeakObjectPtr<UPrimitiveComponent>> CharacterComponents = GatherCharacterComponents(World);
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("  ground trace ignores %d stage character component(s)."), CharacterComponents.Num());

		const FRunResult A = RunOnce(World, Start, Goal, Speed, NumSteps, Dt, TEXT("A"), CharacterComponents);
		const FRunResult B = RunOnce(World, Start, Goal, Speed, NumSteps, Dt, TEXT("B"), CharacterComponents);

		GAllowActorScriptExecutionInEditor = bPrevAllowScript;

		if (!A.bOk || !B.bOk)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("=== BakeSpike FAILED to run (see above) ==="));
			return;
		}

		Report(A, B, FVector::Dist2D(Start, Goal), NumSteps, Dt, TEXT("bakespike"));
	}

	/** A-vs-B summary, determinism split MOVING/STANDING, per-step CSV. Shared by both spikes. */
	static void Report(const FRunResult& A, const FRunResult& B, double PathLengthCm,
		int32 NumSteps, float Dt, const TCHAR* CsvPrefix)
	{
		for (const FRunResult* R : { &A, &B })
		{
			const TCHAR* L = (R == &A) ? TEXT("A") : TEXT("B");
			UE_LOG(LogTheatreBakeSpike, Log,
				TEXT("  [%s] mesh=%s anim=%s  moved %.1fcm of %.1fcm  pose varied: pelvis %.1fcm foot_l %.1fcm hand_r %.1fcm  wall %.3fs for %.2fs sim (%.1fx realtime)"),
				L, *R->Mesh, *R->AnimClass,
				FVector::Dist2D(R->Root[0], R->Root.Last()), PathLengthCm,
				PoseRange(R->Bones[0]), PoseRange(R->Bones[1]), PoseRange(R->Bones[3]),
				R->WallSeconds, NumSteps * Dt, (NumSteps * Dt) / FMath::Max(1e-6, R->WallSeconds));
		}

		// Arrival = first step after which run A's root never moves again. Splits the verdict into the
		// walk and the stop+idle, because the two have different suspects (pose search vs idle RNG).
		int32 ArrivalStep = NumSteps;
		for (int32 S = NumSteps - 1; S > 0; --S)
		{
			if (FVector::Dist2D(A.Root[S], A.Root[S - 1]) > 0.01)
			{
				ArrivalStep = S + 1;
				break;
			}
		}

		double MaxRootDelta = 0.0;
		double MaxBoneDelta[2] = { 0.0, 0.0 };
		int32 WorstStep[2] = { -1, -1 };
		FString WorstBone[2];
		for (int32 S = 0; S < NumSteps; ++S)
		{
			const int32 Phase = (S < ArrivalStep) ? 0 : 1;
			MaxRootDelta = FMath::Max(MaxRootDelta, FVector::Dist(A.Root[S], B.Root[S]));
			for (int32 Bn = 0; Bn < GNumBones; ++Bn)
			{
				const double D = FVector::Dist(A.Bones[Bn][S], B.Bones[Bn][S]);
				if (D > MaxBoneDelta[Phase])
				{
					MaxBoneDelta[Phase] = D;
					WorstStep[Phase] = S;
					WorstBone[Phase] = GSampledBones[Bn];
				}
			}
		}

		for (const FRunResult* R : { &A, &B })
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  [%s] settled (speed < 0.5 cm/s for 30 frames) %s"),
				(R == &A) ? TEXT("A") : TEXT("B"),
				R->SettleStep >= 0 ? *FString::Printf(TEXT("from t=%.2fs"), (R->SettleStep + 1) * Dt) : TEXT("NEVER - run too short, or the glide never finishes"));
		}

		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("  DETERMINISM A vs B (seeded): max root delta %.4fcm | MOVING (t<%.2fs) max bone delta %.4fcm (%s @ t=%.3fs) | STANDING max bone delta %.4fcm (%s @ t=%.3fs)"),
			MaxRootDelta, ArrivalStep * Dt,
			MaxBoneDelta[0], *WorstBone[0], (WorstStep[0] + 1) * Dt,
			MaxBoneDelta[1], *WorstBone[1], (WorstStep[1] + 1) * Dt);

		// Per-step CSV so a divergence can be located, not just sized.
		FString Csv = TEXT("step,t,rootA_x,rootA_y,rootB_x,rootB_y");
		for (int32 Bn = 0; Bn < GNumBones; ++Bn)
		{
			Csv += FString::Printf(TEXT(",%s_A_z,%s_B_z,%s_delta"), GSampledBones[Bn], GSampledBones[Bn], GSampledBones[Bn]);
		}
		// Appended after the original columns so older CSVs and readers keyed by name still line up. Full 3D per
		// bone (the z-only CSV could not see sideways drift across runs), plus each run's leg / speed / gait so a
		// divergence can be pinned to "at the corner" or "at the gait change".
		for (int32 Bn = 0; Bn < GNumBones; ++Bn)
		{
			Csv += FString::Printf(TEXT(",%s_A_x,%s_A_y,%s_B_x,%s_B_y"), GSampledBones[Bn], GSampledBones[Bn], GSampledBones[Bn], GSampledBones[Bn]);
		}
		Csv += TEXT(",legA,speedA,gaitA,legB,speedB,gaitB\n");
		for (int32 S = 0; S < NumSteps; ++S)
		{
			Csv += FString::Printf(TEXT("%d,%.4f,%.3f,%.3f,%.3f,%.3f"), S, (S + 1) * Dt,
				A.Root[S].X, A.Root[S].Y, B.Root[S].X, B.Root[S].Y);
			for (int32 Bn = 0; Bn < GNumBones; ++Bn)
			{
				Csv += FString::Printf(TEXT(",%.3f,%.3f,%.4f"), A.Bones[Bn][S].Z, B.Bones[Bn][S].Z,
					FVector::Dist(A.Bones[Bn][S], B.Bones[Bn][S]));
			}
			for (int32 Bn = 0; Bn < GNumBones; ++Bn)
			{
				Csv += FString::Printf(TEXT(",%.4f,%.4f,%.4f,%.4f"), A.Bones[Bn][S].X, A.Bones[Bn][S].Y, B.Bones[Bn][S].X, B.Bones[Bn][S].Y);
			}
			for (const FRunResult* R : { &A, &B })
			{
				Csv += R->Leg.IsValidIndex(S)
					? FString::Printf(TEXT(",%d,%.3f,%d"), R->Leg[S], R->SpeedCmS[S], static_cast<int32>(R->Gait[S]))
					: FString(TEXT(",-1,-1,-1"));
			}
			Csv += TEXT("\n");
		}
		const FString CsvPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreNav"),
			FString::Printf(TEXT("%s-%s.csv"), CsvPrefix, *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
		FFileHelper::SaveStringToFile(Csv, *CsvPath);
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("=== %s END  csv -> %s ==="), CsvPrefix, *CsvPath);
	}

	// =================================================================================================
	// REALTIME-RECORD VARIANT (the brief's Risks #1 fallback). Run 8 (2026-09-24 19:37, mode 0 =
	// the mesh's real TickComponent) failed exactly like runs 4-7: inside a hand-stepped loop the ABP
	// never populates CharacterProperties/HasMover, while live proxies do. Rather than a ninth partition,
	// this stops stepping by hand: the proxy keeps ALL its ticks and the WORLD ticks it over real editor
	// frames - the one path observed to animate.
	//
	// FIXED dt WITHOUT HAND-STEPPING. FApp::SetUseFixedTimeStep makes UEngine::UpdateTimeAndHandleMaxTickRate
	// (UnrealEngine.cpp:3015) set the frame delta to FApp::GetFixedDeltaTime() and NOT sleep - the engine
	// "lies about how fast it is going" - and the editor world ticks with exactly that delta
	// (EditorEngine.cpp:1967, GEngine->Tick(FApp::GetDeltaTime())). So each real frame advances the sim by
	// exactly dt regardless of how long the frame took: no wall clock in the sim, and it may run faster
	// or slower than realtime. The switch is process-global - the whole editor runs on fake time for the
	// duration - and is restored on finish, abort and timeout.
	//
	// SAMPLING. FWorldDelegates::OnWorldPostActorTick, after every tick group has run, so the mesh's
	// (possibly parallel) evaluation has completed and the bone reads see this frame's pose. Spawn/destroy
	// happen on the core ticker, OUTSIDE the world tick, so A and B are both spawned between frames and
	// both sampled from their first world tick.
	//
	// READ THE RESULT - same summary as the bake spike, plus:
	//   * "off-dt frames": world ticks whose DeltaSeconds != dt. MUST be 0. Non-zero means the fixed step is
	//     not reaching the world (compiled out - WITH_FIXED_TIME_STEP_SUPPORT - or clamped/dilated) and
	//     the run is NOT a fixed-step recording; determinism numbers are then meaningless.
	//   * The per-second ABP lines: HasMover must read TRUE here. If it is false this spawn differs from
	//     the group drive's, not from the tick path.
	// =================================================================================================

	struct FRecordState
	{
		bool bActive = false;
		TWeakObjectPtr<UWorld> World;
		FVector Start = FVector::ZeroVector;
		FVector Goal = FVector::ZeroVector;
		float Speed = 150.0f;
		float Dt = 1.0f / 60.0f;
		int32 NumSteps = 0;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> CharacterComponents;

		// RecordPathSpike. Driven = the (corner-rounded) polyline handed to PathFollowing; DrivenSource maps each
		// driven point to its authored vertex; LegSpeeds[i] = cruise on the leg INTO authored vertex i (D5).
		// RecordSpike leaves Driven empty and drives Start -> Goal at Speed.
		TArray<FVector> Driven;
		TArray<int32> DrivenSource;
		TArray<float> LegSpeeds;
		double PathLengthCm = 0.0;
		FString CsvPrefix = TEXT("recordspike");
		int32 StillFrames[2] = { 0, 0 };
		int32 LastLeg[2] = { -1, -1 };

		int32 RunIndex = 0;       // 0 = A, 1 = B
		bool bRunDone = false;    // set by the post-tick sampler, consumed by the core ticker
		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		FRunResult Results[2];
		int32 OffDtFrames[2] = { 0, 0 };
		/** Run A's spawn is deferred to the first core tick after the command: the command runs AFTER that frame's
		 *  world tick, and a proxy spawned there is first simulated with the PRE-switch delta (measured 1/60 at a
		 *  72 Hz record) - run B, spawned from the core ticker, never was, so A and B started from different states
		 *  (2026-09-25: 7.5cm root divergence at 72 Hz; 60 Hz only passed because 1/60 IS its fixed step). */
		bool bPendingSpawn = false;
		float MinDelta[2] = { TNumericLimits<float>::Max(), TNumericLimits<float>::Max() };
		float MaxDelta[2] = { 0.0f, 0.0f };
		double RunWallStart = 0.0;
		double StartWall = 0.0;
		double TimeoutSeconds = 60.0;

		bool bPrevUseFixedTimeStep = false;
		double PrevFixedDeltaTime = 0.0;

		FDelegateHandle PostTickHandle;
		FTSTicker::FDelegateHandle TickerHandle;

		// Hooked single-run recorder only (StartHookedPathRecord). Defaults reproduce RecordSpike /
		// RecordPathSpike exactly: two runs, first-leg facing, no hooks.
		int32 NumRuns = 2;
		TOptional<float> SpawnYawDeg;
		TFunction<void(ATheatreCharacterProxy*)> OnSpawned;
		TFunction<void(ATheatreCharacterProxy*, int32)> OnSample;
		TFunction<void(bool, int32, int32)> OnComplete;
	};
	static FRecordState GRecord;

	static void FinishRecord(const TCHAR* Why, bool bReport)
	{
		if (!GRecord.bActive)
		{
			return;
		}
		GRecord.bActive = false;

		FWorldDelegates::OnWorldPostActorTick.Remove(GRecord.PostTickHandle);
		// Not RemoveTicker here: this can run from inside the ticker's own callback, which unregisters
		// itself by returning false once bActive is cleared.

		FApp::SetUseFixedTimeStep(GRecord.bPrevUseFixedTimeStep);
		FApp::SetFixedDeltaTime(GRecord.PrevFixedDeltaTime);

		if (ATheatreCharacterProxy* Actor = GRecord.Actor.Get())
		{
			if (UWorld* World = GRecord.World.Get())
			{
				World->DestroyActor(Actor);
			}
		}
		GRecord.Actor.Reset();

		UE_LOG(LogTheatreBakeSpike, Log, TEXT("  RecordSpike finished: %s (fixed time step restored to %d, %.4fs)"),
			Why, GRecord.bPrevUseFixedTimeStep ? 1 : 0, GRecord.PrevFixedDeltaTime);

		// Hooked single run: no A/B comparison exists, the caller owns the result. Moved out first so the
		// hook may start anything it likes without seeing its own closure in GRecord.
		if (GRecord.OnComplete)
		{
			TFunction<void(bool, int32, int32)> Hook = MoveTemp(GRecord.OnComplete);
			GRecord.OnComplete = nullptr;
			GRecord.OnSample = nullptr;
			GRecord.OnSpawned = nullptr;
			Hook(bReport, GRecord.OffDtFrames[0], GRecord.Results[0].Root.Num());
			return;
		}

		if (!bReport)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("=== recordspike FAILED - no comparison ==="));
			return;
		}

		for (int32 R = 0; R < 2; ++R)
		{
			UE_LOG(LogTheatreBakeSpike, Log,
				TEXT("  [%s] frame delta: min %.6fs max %.6fs, off-dt frames %d of %d (dt %.6fs)%s"),
				R == 0 ? TEXT("A") : TEXT("B"), GRecord.MinDelta[R], GRecord.MaxDelta[R],
				GRecord.OffDtFrames[R], GRecord.NumSteps, GRecord.Dt,
				GRecord.OffDtFrames[R] > 0 ? TEXT("  <-- NOT A FIXED-STEP RECORDING, determinism below is meaningless") : TEXT(""));
		}
		Report(GRecord.Results[0], GRecord.Results[1], GRecord.PathLengthCm, GRecord.NumSteps, GRecord.Dt,
			*GRecord.CsvPrefix);
	}

	/**
	 * THE GROUP DRIVE'S GOAL APPROACH, mirrored (TheatreNavGroup.cpp ~1391-1405: goal case of the action pump).
	 * Missing from the first two RecordSpike runs, and it is why they stopped DEAD: without it the driver brakes
	 * at the integrator's 4000 cm/s^2 (brakeDist 2.8cm, 150 -> 0 in three frames) - the 2026-09-23 "slide/jump to
	 * the end point" that the group drive fixed. Session 2 (20:36) diverged by 11-67cm starting at EXACTLY that
	 * stop frame (step 248) after 247 bit-identical walking steps, so the stop has to be the production stop
	 * before its determinism means anything. Called every frame, as the pump does.
	 */
	static void ApplyGoalApproach(ATheatreCharacterProxy* Actor, const FVector& Goal)
	{
		UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
		if (!Driver)
		{
			return;
		}
		const float Override = ReadCVar(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), -1.0f);
		const float DecelCmS2 = FMath::Max(1.0f, Override > 0.0f ? Override : Driver->GetGaitStopDecelCmS2());
		Driver->SetApproachStop(Goal, DecelCmS2, /*InArrivalCm=*/0.0f, /*InFloorCmS=*/10.0f);
		Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(FVector::Dist2D(Actor->GetActorLocation(), Goal)));
	}

	static bool SpawnRecordRun()
	{
		UWorld* World = GRecord.World.Get();
		const TCHAR* Label = GRecord.RunIndex == 0 ? TEXT("A") : TEXT("B");
		if (!World)
		{
			return false;
		}

		// Seeded right before each spawn, as the bake spike does per run. Other editor systems may draw on
		// the global RNG between frames, which the hand-stepped loop never had to contend with - if A/B
		// diverge only in the STANDING phase, suspect this first.
		FMath::RandInit(0x7EA7);
		FMath::SRandInit(0x7EA7);

		// Same window the group drive opens around its spawn (and closes straight after, NavGroup.cpp:2209):
		// the live ticks that animate run with the flag at its prior value, so it is NOT held open here.
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;
		const TArray<FVector> Points = GRecord.Driven.Num() >= 2 ? GRecord.Driven : TArray<FVector>{ GRecord.Start, GRecord.Goal };
		const float FirstLegSpeed = GRecord.LegSpeeds.Num() >= 2 ? GRecord.LegSpeeds[1] : GRecord.Speed;
		ATheatreCharacterProxy* Actor = SpawnProxy(World, Points, FirstLegSpeed, Label,
			GRecord.CharacterComponents, /*bManualTick=*/false, GRecord.SpawnYawDeg);
		GAllowActorScriptExecutionInEditor = bPrevAllowScript;
		if (!Actor)
		{
			return false;
		}
		if (GRecord.OnSpawned)
		{
			GRecord.OnSpawned(Actor);
		}

		GRecord.Actor = Actor;
		GRecord.bRunDone = false;
		ApplyGoalApproach(Actor, GRecord.Goal);
		if (GRecord.RunIndex == 0)
		{
			const float Override = ReadCVar(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), -1.0f);
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  goal approach: stop decel %.0f cm/s^2 (%s), crawl floor 10 cm/s"),
				Override > 0.0f ? Override : Actor->GetNavDriver()->GetGaitStopDecelCmS2(),
				Override > 0.0f ? TEXT("OVERRIDDEN by Theatre.Nav.Group.MarkApproachDecelCmS2") : TEXT("gait profile"));
		}
		FRunResult& Result = GRecord.Results[GRecord.RunIndex];
		Result = FRunResult();
		USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh();
		Result.AnimClass = GetNameSafe(Skel->GetAnimClass());
		Result.Mesh = GetNameSafe(Skel->GetSkeletalMeshAsset());
		GRecord.RunWallStart = FPlatformTime::Seconds();

		if (GRecord.RunIndex == 0)
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  [A] after setup, before the first world tick:"));
			LogAbpState(Skel, Actor->GetNavDriver(), -1, GRecord.Dt);
		}
		return true;
	}

	static void OnRecordPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
	{
		if (!GRecord.bActive || GRecord.bRunDone || GRecord.bPendingSpawn || World != GRecord.World.Get())
		{
			return;
		}
		ATheatreCharacterProxy* Actor = GRecord.Actor.Get();
		USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
		UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
		if (!Skel || !Driver)
		{
			GRecord.bRunDone = true; // the ticker sees an incomplete run and aborts
			return;
		}

		const int32 R = GRecord.RunIndex;
		FRunResult& Result = GRecord.Results[R];
		const int32 Step = Result.Root.Num();

		GRecord.MinDelta[R] = FMath::Min(GRecord.MinDelta[R], DeltaSeconds);
		GRecord.MaxDelta[R] = FMath::Max(GRecord.MaxDelta[R], DeltaSeconds);
		if (!FMath::IsNearlyEqual(DeltaSeconds, GRecord.Dt, 1e-6f))
		{
			// Strict: the simulation already advanced with this delta, so it cannot be discarded - only counted.
			++GRecord.OffDtFrames[R];
			UE_LOG(LogTheatreBakeSpike, Warning, TEXT("  [%s] OFF-DT frame at step %d: delta %.6fs != fixed %.6fs"),
				R == 0 ? TEXT("A") : TEXT("B"), Step, DeltaSeconds, GRecord.Dt);
		}

		Result.Root.Add(Driver->GetFeetLocation());
		for (int32 B = 0; B < GNumBones; ++B)
		{
			Result.Bones[B].Add(Skel->GetSocketTransform(FName(GSampledBones[B]), RTS_Component).GetLocation());
		}
		if (GRecord.OnSample)
		{
			// Same instant as the recorder's own reads: after every tick group, before this frame's approach update.
			GRecord.OnSample(Actor, Step);
		}

		if (R == 0 && (Step % FMath::Max(1, FMath::RoundToInt(1.0f / GRecord.Dt))) == 0)
		{
			LogAbpState(Skel, Driver, Step, GRecord.Dt);
		}

		// PER-LEG CRUISE (RecordPathSpike, D5): the speed of the leg INTO the authored vertex being walked toward.
		// Arc samples map to their corner, so the switch lands AFTER the arc, where the next leg begins. Set before
		// the approach below, which reads the gait (and so the stop decel) from the cruise speed.
		int32 Leg = -1;
		if (const UPathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>())
		{
			if (PathFollow->GetStatus() == EPathFollowingStatus::Moving)
			{
				const int32 Next = static_cast<int32>(PathFollow->GetNextPathIndex());
				Leg = GRecord.DrivenSource.IsValidIndex(Next) ? GRecord.DrivenSource[Next] : Next;
				if (GRecord.LegSpeeds.IsValidIndex(Leg) && GRecord.LegSpeeds[Leg] > 0.0f)
				{
					Driver->MaxSpeedCmS = GRecord.LegSpeeds[Leg];
				}
			}
		}
		if (Leg != GRecord.LastLeg[R] && Leg >= 0)
		{
			GRecord.LastLeg[R] = Leg;
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("    [%s] t=%.3fs now on leg into vertex %d: cruise %.0f cm/s, speed %.1f, gait %d"),
				R == 0 ? TEXT("A") : TEXT("B"), (Step + 1) * GRecord.Dt, Leg, Driver->MaxSpeedCmS,
				Driver->GetGroundSpeedCmS(), static_cast<int32>(Driver->GetGaitIndex()));
		}
		Result.Leg.Add(Leg);
		Result.SpeedCmS.Add(Driver->GetGroundSpeedCmS());
		Result.Gait.Add(Driver->GetGaitIndex());

		// SETTLE. The approach's glide decays asymptotically and never declares itself done (09-24/25 runs), so a
		// baker needs an explicit threshold: below 0.5 cm/s for 30 consecutive frames, after the path is done.
		GRecord.StillFrames[R] = (Leg < 0 && Driver->GetGroundSpeedCmS() < 0.5f) ? GRecord.StillFrames[R] + 1 : 0;
		if (Result.SettleStep < 0 && GRecord.StillFrames[R] >= 30)
		{
			Result.SettleStep = Step - 29;
		}

		// Between world ticks, as the group drive's pump does - takes effect on the next frame.
		ApplyGoalApproach(Actor, GRecord.Goal);

		if (Result.Root.Num() >= GRecord.NumSteps)
		{
			Result.WallSeconds = FPlatformTime::Seconds() - GRecord.RunWallStart;
			Result.bOk = true;
			GRecord.bRunDone = true;
		}
	}

	static bool OnRecordCoreTick(float /*DeltaTime*/)
	{
		if (!GRecord.bActive)
		{
			return false;
		}
		if (FPlatformTime::Seconds() - GRecord.StartWall > GRecord.TimeoutSeconds)
		{
			UE_LOG(LogTheatreBakeSpike, Error,
				TEXT("  RecordSpike timed out after %.0fs wall (run %s had %d of %d frames). Is the editor world ticking? "
					 "A minimised/throttled editor delivers few frames."),
				GRecord.TimeoutSeconds, GRecord.RunIndex == 0 ? TEXT("A") : TEXT("B"),
				GRecord.Results[GRecord.RunIndex].Root.Num(), GRecord.NumSteps);
			FinishRecord(TEXT("timeout"), false);
			return false;
		}
		if (GRecord.bPendingSpawn)
		{
			GRecord.bPendingSpawn = false;
			if (!SpawnRecordRun())
			{
				FinishRecord(TEXT("run A spawn failed"), false);
				return false;
			}
			return true;
		}
		if (!GRecord.bRunDone)
		{
			return true;
		}

		const bool bRunOk = GRecord.Results[GRecord.RunIndex].bOk;
		if (ATheatreCharacterProxy* Actor = GRecord.Actor.Get())
		{
			if (UWorld* World = GRecord.World.Get())
			{
				World->DestroyActor(Actor);
			}
		}
		GRecord.Actor.Reset();

		if (!bRunOk)
		{
			FinishRecord(TEXT("proxy lost mid-run"), false);
			return false;
		}
		if (GRecord.RunIndex + 1 < GRecord.NumRuns)
		{
			GRecord.RunIndex = 1;
			if (!SpawnRecordRun())
			{
				FinishRecord(TEXT("run B spawn failed"), false);
				return false;
			}
			return true;
		}

		FinishRecord(TEXT("both runs complete"), true);
		return false;
	}

	static void RecordAbort(const TArray<FString>& /*Args*/)
	{
		FinishRecord(TEXT("aborted by user"), false);
	}

	static void Record(const TArray<FString>& Args)
	{
		if (GRecord.bActive)
		{
			UE_LOG(LogTheatreBakeSpike, Warning, TEXT("RecordSpike already running - Theatre.GenAnim.RecordSpike.Abort stops it."));
			return;
		}
		if (Args.Num() < 6)
		{
			UE_LOG(LogTheatreBakeSpike, Warning,
				TEXT("Usage: Theatre.GenAnim.RecordSpike x0 y0 z0 x1 y1 z1 [seconds=6] [hz=60] [speedCmS=150]"));
			return;
		}
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("No editor world."));
			return;
		}

		const float Seconds = Args.IsValidIndex(6) ? FCString::Atof(*Args[6]) : 6.0f;
		const float Hz = Args.IsValidIndex(7) ? FCString::Atof(*Args[7]) : 60.0f;

		// An Abort from the console clears bActive but leaves the previous ticker registered until its next
		// call; drop it now so a quick re-run cannot end up with two tickers driving one state.
		FTSTicker::GetCoreTicker().RemoveTicker(GRecord.TickerHandle);
		GRecord = FRecordState();
		GRecord.World = World;
		GRecord.Start = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		GRecord.Goal = FVector(FCString::Atod(*Args[3]), FCString::Atod(*Args[4]), FCString::Atod(*Args[5]));
		GRecord.Speed = Args.IsValidIndex(8) ? FCString::Atof(*Args[8]) : 150.0f;
		GRecord.PathLengthCm = FVector::Dist2D(GRecord.Start, GRecord.Goal);
		GRecord.Dt = 1.0f / FMath::Max(1.0f, Hz);
		GRecord.NumSteps = FMath::Max(1, FMath::RoundToInt(Seconds * Hz));
		// Generous: fake time means frames, not seconds, set the pace; this only catches a stalled world.
		GRecord.TimeoutSeconds = FMath::Max(60.0, 2.0 * 10.0 * Seconds);
		GRecord.StartWall = FPlatformTime::Seconds();
		GRecord.CharacterComponents = GatherCharacterComponents(World);

		GRecord.bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
		GRecord.PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		FApp::SetFixedDeltaTime(GRecord.Dt);
		FApp::SetUseFixedTimeStep(true);

		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("=== RecordSpike BEGIN %.0fcm straight line, %d world frames @ fixed %.6fs (%.2fs sim), speed %.0f cm/s; "
				 "FApp fixed step now %d (was %d, %.4fs) ==="),
			FVector::Dist2D(GRecord.Start, GRecord.Goal), GRecord.NumSteps, GRecord.Dt, GRecord.NumSteps * GRecord.Dt,
			GRecord.Speed, FApp::UseFixedTimeStep() ? 1 : 0, GRecord.bPrevUseFixedTimeStep ? 1 : 0, GRecord.PrevFixedDeltaTime);
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("  ground trace ignores %d stage character component(s)."),
			GRecord.CharacterComponents.Num());

		GRecord.bActive = true;
		GRecord.RunIndex = 0;
		// Spawn deferred to the first core tick (see FRecordState::bPendingSpawn): the fixed step set above only
		// takes effect from the NEXT frame's delta.
		GRecord.bPendingSpawn = true;
		GRecord.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnRecordPostActorTick);
		GRecord.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnRecordCoreTick));
	}

	/**
	 * THE CORNER / GAIT-CHANGE SPIKE (doc 51, after the 09-25 zero-radius-corner finding). Same world-ticked,
	 * fixed-dt, A-vs-B recorder as RecordSpike, but along an authored polyline:
	 *   seconds hz  x0 y0 z0  x1 y1 z1 s1  [x2 y2 z2 s2 ...]
	 * s_i = cruise (cm/s) on the leg INTO point i (D5 - "arrive at mark 2 running"). Every interior point is a
	 * PASS-THROUGH mark (D13), so its corner is rounded exactly as the group drive rounds it - no navmesh limit
	 * here: the caller vouches the space is open (the Test A L was checked against the solve's navmesh).
	 * Only the last point gets the goal-approach stop.
	 */
	static void RecordPath(const TArray<FString>& Args)
	{
		if (GRecord.bActive)
		{
			UE_LOG(LogTheatreBakeSpike, Warning, TEXT("A record spike is already running - Theatre.GenAnim.RecordSpike.Abort stops it."));
			return;
		}
		if (Args.Num() < 9 || (Args.Num() - 5) % 4 != 0)
		{
			UE_LOG(LogTheatreBakeSpike, Warning,
				TEXT("Usage: Theatre.GenAnim.RecordPathSpike seconds hz x0 y0 z0 x1 y1 z1 s1 [x2 y2 z2 s2 ...]  "
					 "(s_i = cruise cm/s on the leg INTO point i)"));
			return;
		}
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("No editor world."));
			return;
		}

		const float Seconds = FCString::Atof(*Args[0]);
		const float Hz = FCString::Atof(*Args[1]);
		TArray<FVector> Authored = { FVector(FCString::Atod(*Args[2]), FCString::Atod(*Args[3]), FCString::Atod(*Args[4])) };
		TArray<float> LegSpeeds = { 0.0f };
		for (int32 A = 5; A + 3 < Args.Num(); A += 4)
		{
			Authored.Add(FVector(FCString::Atod(*Args[A]), FCString::Atod(*Args[A + 1]), FCString::Atod(*Args[A + 2])));
			LegSpeeds.Add(FMath::Max(1.0f, FCString::Atof(*Args[A + 3])));
		}

		// A run's cruise must come from the per-leg speeds, not a console override that pins every leg.
		const float SpeedOverride = ReadCVar(TEXT("Theatre.Nav.DriverSpeedCmS"), -1.0f);
		if (SpeedOverride > 0.0f)
		{
			UE_LOG(LogTheatreBakeSpike, Warning,
				TEXT("  Theatre.Nav.DriverSpeedCmS = %.0f OVERRIDES every per-leg speed - set it to -1 for this spike."), SpeedOverride);
		}

		// Round exactly as the group drive does; each corner at the speed of the leg INTO it.
		TArray<FVector> Driven = Authored;
		TArray<int32> Source;
		TArray<FString> RoundLog;
		TheatreNavCornerRounding::RoundCorners(Driven, /*InOutActions=*/nullptr, /*MaxRadiiCm=*/TConstArrayView<float>(),
			LegSpeeds[1], TheatreNavCornerRounding::ReadSettings(), RoundLog, LegSpeeds, &Source);

		FTSTicker::GetCoreTicker().RemoveTicker(GRecord.TickerHandle);
		GRecord = FRecordState();
		GRecord.World = World;
		GRecord.Start = Authored[0];
		GRecord.Goal = Authored.Last();
		GRecord.Speed = LegSpeeds[1];
		GRecord.Driven = MoveTemp(Driven);
		GRecord.DrivenSource = MoveTemp(Source);
		GRecord.LegSpeeds = LegSpeeds;
		GRecord.CsvPrefix = TEXT("recordpathspike");
		for (int32 I = 1; I < GRecord.Driven.Num(); ++I)
		{
			GRecord.PathLengthCm += FVector::Dist2D(GRecord.Driven[I - 1], GRecord.Driven[I]);
		}
		GRecord.Dt = 1.0f / FMath::Max(1.0f, Hz);
		GRecord.NumSteps = FMath::Max(1, FMath::RoundToInt(Seconds * Hz));
		GRecord.TimeoutSeconds = FMath::Max(60.0, 2.0 * 10.0 * Seconds);
		GRecord.StartWall = FPlatformTime::Seconds();
		GRecord.CharacterComponents = GatherCharacterComponents(World);

		GRecord.bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
		GRecord.PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		FApp::SetFixedDeltaTime(GRecord.Dt);
		FApp::SetUseFixedTimeStep(true);

		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("=== RecordPathSpike BEGIN %d authored points -> %d driven, %.0fcm path, %d world frames @ fixed %.6fs (%.2fs sim); "
				 "FApp fixed step now %d (was %d, %.4fs) ==="),
			Authored.Num(), GRecord.Driven.Num(), GRecord.PathLengthCm, GRecord.NumSteps, GRecord.Dt, GRecord.NumSteps * GRecord.Dt,
			FApp::UseFixedTimeStep() ? 1 : 0, GRecord.bPrevUseFixedTimeStep ? 1 : 0, GRecord.PrevFixedDeltaTime);
		for (int32 I = 1; I < Authored.Num(); ++I)
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  leg into %d: %.0fcm at %.0f cm/s"),
				I, FVector::Dist2D(Authored[I - 1], Authored[I]), LegSpeeds[I]);
		}
		for (const FString& Line : RoundLog)
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  %s"), *Line);
		}
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("  ground trace ignores %d stage character component(s)."),
			GRecord.CharacterComponents.Num());

		GRecord.bActive = true;
		GRecord.RunIndex = 0;
		// Spawn deferred to the first core tick (see FRecordState::bPendingSpawn): the fixed step set above only
		// takes effect from the NEXT frame's delta.
		GRecord.bPendingSpawn = true;
		GRecord.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnRecordPostActorTick);
		GRecord.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnRecordCoreTick));
	}

	bool IsRecordActive()
	{
		return GRecord.bActive;
	}

	/**
	 * RecordPath's setup, one run, with hooks. Deliberately a copy of RecordPath's body rather than a refactor
	 * of it: RecordPathSpike carries the lead's 72 Hz run and must not change by a byte. Any drift between the
	 * two is visible side by side here.
	 */
	bool StartHookedPathRecord(FHookedPathRecordParams&& Params)
	{
		if (GRecord.bActive)
		{
			UE_LOG(LogTheatreBakeSpike, Warning, TEXT("A record spike is already running - Theatre.GenAnim.RecordSpike.Abort stops it."));
			return false;
		}
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("No editor world."));
			return false;
		}
		if (Params.Authored.Num() < 2 || Params.LegSpeeds.Num() != Params.Authored.Num() || Params.NumSteps < 1 || !Params.OnComplete)
		{
			UE_LOG(LogTheatreBakeSpike, Error, TEXT("StartHookedPathRecord: malformed params (%d points, %d speeds, %d steps, completion hook %s)."),
				Params.Authored.Num(), Params.LegSpeeds.Num(), Params.NumSteps, Params.OnComplete ? TEXT("set") : TEXT("MISSING"));
			return false;
		}

		const float SpeedOverride = ReadCVar(TEXT("Theatre.Nav.DriverSpeedCmS"), -1.0f);
		if (SpeedOverride > 0.0f)
		{
			UE_LOG(LogTheatreBakeSpike, Warning,
				TEXT("  Theatre.Nav.DriverSpeedCmS = %.0f OVERRIDES every per-leg speed - set it to -1 for this spike."), SpeedOverride);
		}

		TArray<FVector> Driven = Params.Authored;
		TArray<int32> Source;
		TArray<FString> RoundLog;
		TheatreNavCornerRounding::RoundCorners(Driven, /*InOutActions=*/nullptr, /*MaxRadiiCm=*/TConstArrayView<float>(),
			Params.LegSpeeds[1], TheatreNavCornerRounding::ReadSettings(), RoundLog, Params.LegSpeeds, &Source);

		FTSTicker::GetCoreTicker().RemoveTicker(GRecord.TickerHandle);
		GRecord = FRecordState();
		GRecord.World = World;
		GRecord.Start = Params.Authored[0];
		GRecord.Goal = Params.Authored.Last();
		GRecord.Speed = Params.LegSpeeds[1];
		GRecord.Driven = MoveTemp(Driven);
		GRecord.DrivenSource = MoveTemp(Source);
		GRecord.LegSpeeds = Params.LegSpeeds;
		GRecord.CsvPrefix = Params.CsvPrefix;
		for (int32 I = 1; I < GRecord.Driven.Num(); ++I)
		{
			GRecord.PathLengthCm += FVector::Dist2D(GRecord.Driven[I - 1], GRecord.Driven[I]);
		}
		GRecord.Dt = 1.0f / FMath::Max(1.0f, Params.Hz);
		GRecord.NumSteps = Params.NumSteps;
		GRecord.TimeoutSeconds = Params.TimeoutSeconds;
		GRecord.StartWall = FPlatformTime::Seconds();
		GRecord.CharacterComponents = GatherCharacterComponents(World);
		GRecord.NumRuns = 1;
		GRecord.SpawnYawDeg = Params.SpawnYawDeg;
		GRecord.OnSpawned = MoveTemp(Params.OnSpawned);
		GRecord.OnSample = MoveTemp(Params.OnSample);
		GRecord.OnComplete = MoveTemp(Params.OnComplete);

		GRecord.bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
		GRecord.PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		FApp::SetFixedDeltaTime(GRecord.Dt);
		FApp::SetUseFixedTimeStep(true);

		UE_LOG(LogTheatreBakeSpike, Log,
			TEXT("=== HookedPathRecord BEGIN %d authored points -> %d driven, %.0fcm path, %d world frames @ fixed %.6fs (%.2fs sim), spawn yaw %s; "
				 "FApp fixed step now %d (was %d, %.4fs) ==="),
			Params.Authored.Num(), GRecord.Driven.Num(), GRecord.PathLengthCm, GRecord.NumSteps, GRecord.Dt, GRecord.NumSteps * GRecord.Dt,
			GRecord.SpawnYawDeg.IsSet() ? *FString::Printf(TEXT("%.3f deg"), GRecord.SpawnYawDeg.GetValue()) : TEXT("first leg"),
			FApp::UseFixedTimeStep() ? 1 : 0, GRecord.bPrevUseFixedTimeStep ? 1 : 0, GRecord.PrevFixedDeltaTime);
		for (int32 I = 1; I < Params.Authored.Num(); ++I)
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  leg into %d: %.0fcm at %.0f cm/s"),
				I, FVector::Dist2D(Params.Authored[I - 1], Params.Authored[I]), Params.LegSpeeds[I]);
		}
		for (const FString& Line : RoundLog)
		{
			UE_LOG(LogTheatreBakeSpike, Log, TEXT("  %s"), *Line);
		}
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("  ground trace ignores %d stage character component(s)."),
			GRecord.CharacterComponents.Num());

		GRecord.bActive = true;
		GRecord.RunIndex = 0;
		// Spawn deferred to the first core tick (see FRecordState::bPendingSpawn): the fixed step set above only
		// takes effect from the NEXT frame's delta.
		GRecord.bPendingSpawn = true;
		GRecord.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnRecordPostActorTick);
		GRecord.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnRecordCoreTick));
		return true;
	}

	static FAutoConsoleCommand GRecordPathSpikeCmd(
		TEXT("Theatre.GenAnim.RecordPathSpike"),
		TEXT("SPIKE (doc 51). RecordSpike along an authored polyline with per-leg cruise speeds and rounded pass-through "
			 "corners. Usage: Theatre.GenAnim.RecordPathSpike seconds hz x0 y0 z0 x1 y1 z1 s1 [x2 y2 z2 s2 ...]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RecordPath));

	static FAutoConsoleCommand GRecordSpikeCmd(
		TEXT("Theatre.GenAnim.RecordSpike"),
		TEXT("SPIKE (doc 51 Risks #1 fallback). One proxy walks a straight line ticked by the WORLD over real editor "
			 "frames at a forced fixed dt (FApp fixed time step), twice, compared. "
			 "Usage: Theatre.GenAnim.RecordSpike x0 y0 z0 x1 y1 z1 [seconds=6] [hz=60] [speedCmS=150]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Record));

	static FAutoConsoleCommand GRecordSpikeAbortCmd(
		TEXT("Theatre.GenAnim.RecordSpike.Abort"),
		TEXT("Stops a running RecordSpike and restores the engine's time step."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RecordAbort));

	/**
	 * THE PARTITION (run 4, 18:45): inside the manual loop the ABP reported HasMover=false and an all-default
	 * CharacterProperties (Velocity 0) while the driver reported 150 cm/s. This reads the SAME variables off
	 * the LIVE proxies of a running Theatre.NavGroupDrive. Live true + populated => the loop skips whatever
	 * populates them; live false as well => locomotion is not coming through the path this spike assumes.
	 */
	static void ProbeLive(const TArray<FString>& /*Args*/)
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			return;
		}
		int32 Count = 0;
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (USkeletalMeshComponent* Skel = It->GetSkeletalMesh())
			{
				if (UTheatreNavDriverComponent* Driver = It->GetNavDriver())
				{
					UE_LOG(LogTheatreBakeSpike, Log, TEXT("  LIVE %s:"), *It->GetName());
					LogAbpState(Skel, Driver, 0, 0.0f);
					LogPawnSide(*It, Skel, TEXT("live"));
					++Count;
				}
			}
		}
		UE_LOG(LogTheatreBakeSpike, Log, TEXT("=== ProbeLive: %d live proxy(ies) (GAllowActorScriptExecutionInEditor=%d) ==="),
			Count, GAllowActorScriptExecutionInEditor ? 1 : 0);
	}

	static FAutoConsoleCommand GProbeLiveCmd(
		TEXT("Theatre.GenAnim.ProbeLive"),
		TEXT("SPIKE. Logs the locomotion ABP's decision variables on every live ATheatreCharacterProxy. Run it WHILE "
			 "Theatre.NavGroupDrive is moving the characters."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ProbeLive));

	static FAutoConsoleCommand GBakeSpikeCmd(
		TEXT("Theatre.GenAnim.BakeSpike"),
		TEXT("SPIKE (doc 51 kill shot). Fixed-step manual bake of one proxy + locomotion ABP along a straight "
			 "line, run twice, compared. Usage: Theatre.GenAnim.BakeSpike x0 y0 z0 x1 y1 z1 [seconds=6] [hz=60] [speedCmS=150]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Run));
}
