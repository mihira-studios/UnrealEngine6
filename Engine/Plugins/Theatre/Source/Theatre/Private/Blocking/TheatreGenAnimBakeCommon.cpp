// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimBakeCommon.h"

#include "Actors/TheatreActor.h"
#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Blocking/TheatreNavAreas.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Containers/Ticker.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "TheatreStageSettings.h"
#include "USDStageActor.h"
#include "Usd/TheatrePlaybackBounds.h"

#if USE_USD_SDK && WITH_EDITOR
#include "USDAssetUserData.h"
#include "USDMemory.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK && WITH_EDITOR

namespace TheatreGenAnimBakeCommon
{
	// The ONE copy (the baker used to carry an identical static one; with `using namespace TheatreGenAnimBakeCommon`
	// in the baker, a unity blob holding both .cpp files made every call ambiguous - C2668).
	FString NormalizePath(const FString& In)
	{
		FString P = FPaths::ConvertRelativePathToFull(In);
		FPaths::NormalizeFilename(P);
		FPaths::CollapseRelativeDirectories(P);
		FPaths::RemoveDuplicateSlashes(P);
		return P;
	}

	float ReadCVarFloat(const TCHAR* Name, float Fallback)
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
		return Var ? Var->GetFloat() : Fallback;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Ground-trace ignore list
	// ---------------------------------------------------------------------------------------------------------------

	TArray<TWeakObjectPtr<UPrimitiveComponent>> GatherCharacterComponents(UWorld* World, FString* OutWarning, AUsdStageActor* StageActor)
	{
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Out;
		if (!StageActor)
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				StageActor = *It;
				break;
			}
		}
		if (!StageActor)
		{
			if (OutWarning)
			{
				*OutWarning = TEXT("No AUsdStageActor - stage characters are NOT excluded from the ground trace.");
			}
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

	// ---------------------------------------------------------------------------------------------------------------
	// Proxy spawn
	// ---------------------------------------------------------------------------------------------------------------

	ATheatreCharacterProxy* SpawnConfiguredProxy(UWorld* World, const FProxySpawnParams& Params, FString& OutError)
	{
		if (!World)
		{
			OutError = TEXT("spawn failed.");
			return nullptr;
		}
		const float AgentRadiusCm = ReadCVarFloat(TEXT("Theatre.Nav.AgentRadiusCm"), 34.0f);
		const float AgentHeightCm = ReadCVarFloat(TEXT("Theatre.Nav.AgentHeightCm"), 180.0f);

		UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		// Transient: a level save mid-bake must never write the proxy into the .umap. Deliberately NOT hidden from
		// the outliner - a leftover proxy has to stay findable so it can be deleted (the baker refuses while one exists).
		SpawnParams.ObjectFlags |= RF_Transient;
		ATheatreCharacterProxy* Actor = World->SpawnActor<ATheatreCharacterProxy>(ProxyClass,
			Params.StartFeet + FVector(0.0, 0.0, AgentHeightCm * 0.5), Params.Rotation, SpawnParams);
		if (!Actor)
		{
			OutError = TEXT("spawn failed.");
			return nullptr;
		}
#if WITH_EDITOR
		// Gizmo-locked: a drag mid-run is a silent trajectory jump. Code-driven movement is unaffected.
		Actor->SetLockLocation(true);
#endif

		UTheatreNavDriverComponent* Driver = Actor->GetNavDriver();
		UTheatrePathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>();
		// Same order as the group drive: MakeCharacter first, since it is what (re)builds the anim instance.
		Actor->MakeCharacter(UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous());
		USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh();
		if (!Driver || !PathFollow || !Skel)
		{
			OutError = TEXT("proxy is missing driver/pathfollow/mesh.");
			World->DestroyActor(Actor);
			return nullptr;
		}

		Driver->NavAgentProps.AgentRadius = AgentRadiusCm;
		Driver->NavAgentProps.AgentHeight = AgentHeightCm;
		Driver->MaxSpeedCmS = Params.SpeedCmS;
		Driver->GroundIgnoredComponents = Params.GroundIgnored;
		Actor->SetAgentExtent(AgentRadiusCm, AgentHeightCm * 0.5f);
		if (!Actor->HasActorBegunPlay())
		{
			Actor->DispatchBeginPlay();
		}
		if (!PathFollow->HasBeenInitialized())
		{
			PathFollow->InitializeComponent();
		}

		if (Params.bManualTick)
		{
			Actor->SetActorTickEnabled(false);
			PathFollow->SetComponentTickEnabled(false);
			Driver->SetComponentTickEnabled(false);
			Skel->SetComponentTickEnabled(false);
		}
		return Actor;
	}

	bool RequestPolylineMove(ATheatreCharacterProxy* Actor, TConstArrayView<FVector> Points, FString& OutError)
	{
		UTheatrePathFollowingComponent* PathFollow = Actor ? Actor->GetComponentByClass<UTheatrePathFollowingComponent>() : nullptr;
		if (!PathFollow || Points.Num() < 2)
		{
			OutError = FString::Printf(TEXT("RequestMove needs a proxy with PathFollowing and >= 2 points (%d)."), Points.Num());
			return false;
		}
		FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(TArray<FVector>(Points), /*InBase=*/nullptr);
		FAIMoveRequest MoveRequest(Points.Last());
		MoveRequest.SetAcceptanceRadius(5.0f);
		MoveRequest.SetUsePathfinding(false);
		MoveRequest.SetProjectGoalLocation(false);
		if (!PathFollow->RequestMove(MoveRequest, Path).IsValid())
		{
			OutError = TEXT("RequestMove refused the path.");
			return false;
		}
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// ABP probe
	// ---------------------------------------------------------------------------------------------------------------

	// IsMoving / IsStarting / InAir are ABP FUNCTIONS, not variables (bake spike run 3 reported them <absent>).
	static const TCHAR* GAbpVars[] = { TEXT("HasMover"), TEXT("Speed2D"), TEXT("HasVelocity"), TEXT("HasAcceleration"),
		TEXT("MovementMode"), TEXT("MovementState"), TEXT("Gait"), TEXT("Stance"), TEXT("CurrentSelectedDatabase"),
		TEXT("CharacterProperties") };

	/**
	 * TYPED read, not ExportText: bake spike run 3 found every variable and exported every one as an EMPTY string,
	 * which is indistinguishable from "value is blank". Anything this does not know prints its FProperty type, so
	 * nothing can come back silently empty again.
	 */
	FString ReadPropertyForLog(const FProperty* Prop, const void* Container, int32 Depth)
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
				Out += FString::Printf(TEXT("%s=%s "), *FieldName, *ReadPropertyForLog(*It, StructPtr, Depth + 1));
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

	FString DescribeAbpVars(const USkeletalMeshComponent* Skel)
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
					Value = ReadPropertyForLog(Prop, Anim);
				}
			}
			Line += FString::Printf(TEXT(" %s=%s"), Name, *Value);
		}
		return Line;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Capture, off-dt, clock
	// ---------------------------------------------------------------------------------------------------------------

	TheatreGenAnim::FSourceFrame CaptureSourceFrame(USkeletalMeshComponent& Skel)
	{
		TheatreGenAnim::FSourceFrame Frame;
		Frame.MeshToWorld = Skel.GetComponentTransform();
		Frame.ComponentSpace = Skel.GetComponentSpaceTransforms();
		Frame.BoneSpace = Skel.GetBoneSpaceTransforms();
		return Frame;
	}

	FCaptureSource ResolveCaptureSource(UClass* ProxyClass)
	{
		FCaptureSource Out;
		if (!ProxyClass)
		{
			ProxyClass = ATheatreCharacterProxy::StaticClass();
		}
		if (const USkeletalMeshComponent* VisTemplate = ATheatreCharacterProxy::FindVisibleMeshTemplate(ProxyClass))
		{
			// DUAL: the visible mesh is what is captured. SimulationSkeletalMesh (if set) replaces the SIM mesh only
			// (MakeCharacter warns), so it never names the calibration source here.
			Out.Mesh = VisTemplate->GetSkeletalMeshAsset();
			Out.bDualRig = true;
			Out.Origin = FString::Printf(TEXT("%s's '%s' SCS template"), *ProxyClass->GetName(), *ATheatreCharacterProxy::VisibleMeshComponentName.ToString());
			return Out;
		}
		// SINGLE: the pre-P3 resolution, order unchanged (settings override, else the CDO's SkelComp asset - a native
		// default subobject, so the CDO does own it, Blueprint edits included).
		Out.Mesh = UTheatreStageSettings::Get().SimulationSkeletalMesh.LoadSynchronous();
		Out.Origin = TEXT("settings SimulationSkeletalMesh");
		if (!Out.Mesh)
		{
			const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
			const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSimMesh() : nullptr;
			Out.Mesh = CdoMesh ? CdoMesh->GetSkeletalMeshAsset() : nullptr; // MakeCharacter(null) keeps the Blueprint's asset
			Out.Origin = FString::Printf(TEXT("%s CDO SkelComp"), *ProxyClass->GetName());
		}
		return Out;
	}

	FString DescribeCaptureMesh(const ATheatreCharacterProxy& Actor)
	{
		const USkeletalMeshComponent* Capture = Actor.GetVisibleMesh();
		return FString::Printf(TEXT("capture mesh: %s %s (%s)"), *GetNameSafe(Capture),
			*GetPathNameSafe(Capture ? Capture->GetSkeletalMeshAsset() : nullptr), Actor.HasDualRig() ? TEXT("dual") : TEXT("single"));
	}

	bool FOffDtCounter::Account(float DeltaSeconds)
	{
		MinDelta = FMath::Min(MinDelta, DeltaSeconds);
		MaxDelta = FMath::Max(MaxDelta, DeltaSeconds);
		if (!FMath::IsNearlyEqual(DeltaSeconds, Dt, 1e-6f))
		{
			++Count;
			return false;
		}
		return true;
	}

	namespace
	{
		/** The one engaged clock, process-wide. Game thread only (FApp's fixed step is read by the engine loop on it). */
		FFixedStepClock* GEngagedClock = nullptr;

		/**
		 * LAST RESORT at module unload / static destruction: a clock whose owner never ran its own restore (a
		 * crashed-out ticker, a subsystem torn down out of order) must not leave the process on fake time. Every
		 * owner restores explicitly first; this only catches what they missed.
		 */
		struct FClockUnloadGuard
		{
			~FClockUnloadGuard()
			{
				if (GEngagedClock)
				{
					GEngagedClock->Restore();
				}
			}
		};
		FClockUnloadGuard GClockUnloadGuard;
	}

	FFixedStepClock::~FFixedStepClock()
	{
		Restore();
	}

	bool FFixedStepClock::Engage(double InDt)
	{
		if (GEngagedClock || InDt <= 0.0)
		{
			return false;
		}
		bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
		PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		Dt = InDt;
		// Same order the spikes always used: the delta first, then the switch.
		FApp::SetFixedDeltaTime(InDt);
		FApp::SetUseFixedTimeStep(true);
		bEngaged = true;
		GEngagedClock = this;
		return true;
	}

	void FFixedStepClock::Restore()
	{
		if (!bEngaged)
		{
			return;
		}
		FApp::SetUseFixedTimeStep(bPrevUseFixedTimeStep);
		FApp::SetFixedDeltaTime(PrevFixedDeltaTime);
		bEngaged = false;
		if (GEngagedClock == this)
		{
			GEngagedClock = nullptr;
		}
	}

	bool FFixedStepClock::IsAnyEngaged()
	{
		return GEngagedClock != nullptr;
	}

	bool IsCurrentFrameOnFixedStep(double InDt)
	{
		return FApp::UseFixedTimeStep()
			&& FMath::IsNearlyEqual(FApp::GetFixedDeltaTime(), InDt, 1e-9)
			&& FMath::IsNearlyEqual(FApp::GetDeltaTime(), InDt, 1e-6);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Read-back verify
	// ---------------------------------------------------------------------------------------------------------------

#if USE_USD_SDK && WITH_EDITOR

	namespace
	{
		constexpr double GGateCm = 0.1; // doc 53 section 12 gate


		void Say(const FLogSink* Log, ELogVerbosity::Type Verbosity, const FString& Line)
		{
			if (Log && *Log)
			{
				(*Log)(Verbosity, Line);
			}
		}

		struct FFrameResult
		{
			int32 FrameIndex = 0;
			double MaxErrCm = 0.0;
			FName WorstBone;
			double RootErrCm = 0.0;
			double MaxRotErrDeg = 0.0;
			double RootRotErrDeg = 0.0;
			double PelvisRotErrDeg = 0.0;
			bool bRootInBounds = true;
			bool bPelvisInBounds = true;
			int32 BestOffset = 0;
			bool bTimeAmbiguous = false;
			FVector RootRead = FVector::ZeroVector;
			FVector RootExpected = FVector::ZeroVector;
		};

		struct FVerifyRun
		{
			bool bActive = false;
			FReadbackVerifySetup Setup;
			FLogSink Log;
			TFunction<void(const FReadbackVerifyResult&)> OnDone;
			TArray<int32> TargetIndex;
			int32 RootBone = INDEX_NONE;
			int32 PelvisBone = INDEX_NONE;
			int32 MissingBones = 0;
			TArray<int32> Frames;
			int32 Cursor = 0;
			bool bAwaitingRead = false;
			int32 TimeOverridden = 0;
			float OriginalTime = 0.0f;
			int32 PreviousForcedLod = 0;
			double MaxWcDriftCm = 0.0;
			TArray<FFrameResult> Results;
			FTSTicker::FDelegateHandle Ticker;
			bool bInTick = false;
		};
		FVerifyRun GVerify;

		void MeasureFrame(FVerifyRun& V, int32 F)
		{
			USkeletalMeshComponent* C = V.Setup.Target.Get();
			const TArray<TArray<FVector>>& ExpPos = V.Setup.ExpPos;
			const TArray<TArray<FQuat>>& ExpRot = V.Setup.ExpRot;
			FFrameResult R;
			R.FrameIndex = F;
			const FBox Box = C->Bounds.GetBox();
			V.MaxWcDriftCm = FMath::Max(V.MaxWcDriftCm, FVector::Dist(C->GetComponentLocation(), V.Setup.TargetToWorld.GetLocation()));
			for (int32 B = 0; B < V.Setup.Bones.Num(); ++B)
			{
				const int32 Idx = V.TargetIndex[B];
				if (Idx == INDEX_NONE)
				{
					continue;
				}
				const FTransform W = C->GetBoneTransform(Idx);
				const double Err = FVector::Dist(W.GetLocation(), ExpPos[F][B]);
				const double RotErr = FMath::RadiansToDegrees(W.GetRotation().GetNormalized().AngularDistance(ExpRot[F][B].GetNormalized()));
				if (Err > R.MaxErrCm)
				{
					R.MaxErrCm = Err;
					R.WorstBone = V.Setup.Bones[B];
				}
				R.MaxRotErrDeg = FMath::Max(R.MaxRotErrDeg, RotErr);
				if (B == V.RootBone)
				{
					R.RootErrCm = Err;
					R.RootRotErrDeg = RotErr;
					R.RootRead = W.GetLocation();
					R.RootExpected = ExpPos[F][B];
					R.bRootInBounds = Box.IsInsideOrOn(W.GetLocation());
				}
				if (B == V.PelvisBone)
				{
					R.PelvisRotErrDeg = RotErr;
					R.bPelvisInBounds = Box.IsInsideOrOn(W.GetLocation());
				}
			}
			// Time-origin probe: which recorded frame does the read-back root actually sit on?
			// Offset 0 is the baseline and wins ties: while the character stands still every neighbouring frame is
			// equally close, and a -3..+3 scan keeping the FIRST best reported -3 for the whole end idle (2026-09-25:
			// "-3:35" = exactly the idle). Moving off 0 needs a real improvement; one frame of offset is ~6cm at walk
			// and ~0.4cm at the 10cm/s crawl, both far above the threshold. Frames where the root does not move across
			// the +-3 window cannot say anything about time and are counted as ambiguous instead.
			constexpr double OffsetImprovementCm = 1e-3;
			double Best = ExpPos.IsValidIndex(F) ? FVector::Dist(R.RootRead, ExpPos[F][V.RootBone]) : TNumericLimits<double>::Max();
			R.BestOffset = 0;
			for (int32 K = -3; K <= 3; ++K)
			{
				if (K != 0 && ExpPos.IsValidIndex(F + K))
				{
					const double D = FVector::Dist(R.RootRead, ExpPos[F + K][V.RootBone]);
					if (D < Best - OffsetImprovementCm)
					{
						Best = D;
						R.BestOffset = K;
					}
				}
			}
			const int32 Lo = FMath::Max(0, F - 3), Hi = FMath::Min(ExpPos.Num() - 1, F + 3);
			R.bTimeAmbiguous = ExpPos.IsValidIndex(Lo) && ExpPos.IsValidIndex(Hi)
				&& FVector::Dist(ExpPos[Lo][V.RootBone], ExpPos[Hi][V.RootBone]) < OffsetImprovementCm;
			V.Results.Add(R);
		}

		void FinishVerify(const TCHAR* AbortReason)
		{
			FVerifyRun& V = GVerify;
			if (!V.bActive)
			{
				return;
			}
			V.bActive = false;
			if (!V.bInTick)
			{
				FTSTicker::GetCoreTicker().RemoveTicker(V.Ticker);
			}
			// Moved out first: OnDone may start anything, including another verify.
			const FLogSink Log = MoveTemp(V.Log);
			const TFunction<void(const FReadbackVerifyResult&)> OnDone = MoveTemp(V.OnDone);
			V.Log = nullptr;
			V.OnDone = nullptr;
			const FLogSink* L = &Log;

			if (AUsdStageActor* A = V.Setup.StageActor.Get())
			{
				A->SetTime(V.OriginalTime);
			}
			if (USkeletalMeshComponent* C = V.Setup.Target.Get())
			{
				C->SetForcedLOD(V.PreviousForcedLod);
			}

			FReadbackVerifyResult Out;
			Out.FramesChecked = V.Results.Num();
			Out.MissingBones = V.MissingBones;
			if (AbortReason)
			{
				Say(L, ELogVerbosity::Error, FString::Printf(TEXT("=== %s ABORTED: %s (after %d frames). Stage time restored to %.1f. ==="),
					*V.Setup.Label, AbortReason, V.Results.Num(), V.OriginalTime));
				Out.AbortReason = AbortReason;
				if (OnDone)
				{
					OnDone(Out);
				}
				return;
			}
			if (V.Results.Num() == 0)
			{
				Say(L, ELogVerbosity::Error, FString::Printf(TEXT("=== %s: no frames measured. ==="), *V.Setup.Label));
				Out.AbortReason = TEXT("no frames measured");
				if (OnDone)
				{
					OnDone(Out);
				}
				return;
			}

			const double StartTimeCode = V.Setup.StartTimeCode;
			const FFrameResult* Worst = &V.Results[0];
			double MaxRootErr = 0.0, MaxRotErr = 0.0;
			int32 FirstOver = INDEX_NONE, OutOfBounds = 0, FirstOutOfBounds = INDEX_NONE, OffsetFrames = 0, AmbiguousFrames = 0;
			TMap<int32, int32> OffsetHistogram;
			FVector MeanRootDelta = FVector::ZeroVector;
			for (const FFrameResult& R : V.Results)
			{
				if (R.MaxErrCm > Worst->MaxErrCm)
				{
					Worst = &R;
				}
				MaxRootErr = FMath::Max(MaxRootErr, R.RootErrCm);
				MaxRotErr = FMath::Max(MaxRotErr, R.MaxRotErrDeg);
				if (FirstOver == INDEX_NONE && R.MaxErrCm > GGateCm)
				{
					FirstOver = R.FrameIndex;
				}
				if (!R.bRootInBounds || !R.bPelvisInBounds)
				{
					++OutOfBounds;
					FirstOutOfBounds = FirstOutOfBounds == INDEX_NONE ? R.FrameIndex : FirstOutOfBounds;
				}
				if (R.bTimeAmbiguous)
				{
					++AmbiguousFrames; // stationary: says nothing about time, excluded from the offset gate
				}
				else
				{
					OffsetFrames += R.BestOffset != 0 ? 1 : 0;
					OffsetHistogram.FindOrAdd(R.BestOffset)++;
				}
				MeanRootDelta += R.RootRead - R.RootExpected;
			}
			MeanRootDelta /= double(V.Results.Num());

			// Failure-pattern discriminators over the root's own path.
			const FFrameResult& First = V.Results[0];
			const FFrameResult& Last = V.Results.Last();
			const FFrameResult& Mid = V.Results[V.Results.Num() / 2];
			const FVector De = Last.RootExpected - First.RootExpected;
			const FVector Dr = Last.RootRead - First.RootRead;
			const double Ratio = De.Size2D() > 1.0 ? Dr.Size2D() / De.Size2D() : 0.0;
			const double AngleDeg = FMath::RadiansToDegrees(FMath::Atan2(De.X * Dr.Y - De.Y * Dr.X, De.X * Dr.X + De.Y * Dr.Y));
			auto Turn = [](const FVector& A, const FVector& B, const FVector& C)
			{
				return ((B - A).X * (C - B).Y - (B - A).Y * (C - B).X);
			};
			const double TurnE = Turn(First.RootExpected, Mid.RootExpected, Last.RootExpected);
			const double TurnR = Turn(First.RootRead, Mid.RootRead, Last.RootRead);
			FString Hist;
			for (const TPair<int32, int32>& Pair : OffsetHistogram)
			{
				Hist += FString::Printf(TEXT(" %+d:%d"), Pair.Key, Pair.Value);
			}

			// Per-frame CSV.
			FString Csv = TEXT("frame_index,timecode,max_err_cm,worst_bone,root_err_cm,max_rot_err_deg,root_in_bounds,pelvis_in_bounds,best_offset,root_read_x,root_read_y,root_read_z,root_exp_x,root_exp_y,root_exp_z\n");
			for (const FFrameResult& R : V.Results)
			{
				Csv += FString::Printf(TEXT("%d,%.1f,%.5f,%s,%.5f,%.4f,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n"), R.FrameIndex, StartTimeCode + R.FrameIndex,
					R.MaxErrCm, *R.WorstBone.ToString(), R.RootErrCm, R.MaxRotErrDeg, R.bRootInBounds ? 1 : 0, R.bPelvisInBounds ? 1 : 0, R.BestOffset,
					R.RootRead.X, R.RootRead.Y, R.RootRead.Z, R.RootExpected.X, R.RootExpected.Y, R.RootExpected.Z);
			}
			const FString CsvPath = FPaths::Combine(V.Setup.CsvDir, FString::Printf(TEXT("verify-%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
			FFileHelper::SaveStringToFile(Csv, *CsvPath);

			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  frames checked %d (%.1f..%.1f); bones compared %d (missing on target %d)"),
				V.Results.Num(), StartTimeCode + First.FrameIndex, StartTimeCode + Last.FrameIndex, V.Setup.Bones.Num() - V.MissingBones, V.MissingBones));
			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  POSITION: max %.5fcm at frame %.1f bone %s; ROOT max %.5fcm; first frame over %.2fcm: %s"),
				Worst->MaxErrCm, StartTimeCode + Worst->FrameIndex, *Worst->WorstBone.ToString(), MaxRootErr, GGateCm,
				FirstOver == INDEX_NONE ? TEXT("none") : *FString::Printf(TEXT("%.1f"), StartTimeCode + FirstOver)));
			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  ROTATION: max %.4fdeg over all bones; FACING root/pelvis rot err start %.4f/%.4fdeg, end %.4f/%.4fdeg"),
				MaxRotErr, First.RootRotErrDeg, First.PelvisRotErrDeg, Last.RootRotErrDeg, Last.PelvisRotErrDeg));
			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  TIME ORIGIN: best-matching recorded frame offset histogram {%s } (all +0 = aligned); frames off: %d; stationary (ambiguous, excluded): %d"),
				*Hist, OffsetFrames, AmbiguousFrames));
			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  BOUNDS: root/pelvis outside the component Bounds on %d frame(s)%s"),
				OutOfBounds, FirstOutOfBounds == INDEX_NONE ? TEXT("") : *FString::Printf(TEXT(", first %.1f"), StartTimeCode + FirstOutOfBounds)));
			Say(L, ELogVerbosity::Log, FString::Printf(TEXT("  PATH: expected root displacement %.2fcm, read-back %.2fcm (ratio %.5f), heading difference %.3fdeg, "
				"turn sign expected %s / read-back %s; mean root offset (read - expected) %s; W_c drift %.4fcm"),
				De.Size2D(), Dr.Size2D(), Ratio, AngleDeg, TurnE > 1.0 ? TEXT("L") : (TurnE < -1.0 ? TEXT("R") : TEXT("straight")),
				TurnR > 1.0 ? TEXT("L") : (TurnR < -1.0 ? TEXT("R") : TEXT("straight")), *MeanRootDelta.ToString(), V.MaxWcDriftCm));

			const bool bPass = Worst->MaxErrCm <= GGateCm && MaxRotErr <= 1.0 && OutOfBounds == 0 && OffsetFrames == 0
				&& V.MissingBones == 0 && V.TimeOverridden == 0 && V.MaxWcDriftCm <= 1e-3;
			const FString Summary = FString::Printf(TEXT("=== READBACK %s: max %.4fcm (gate %.2f) root %.4fcm rot %.3fdeg | bounds-out %d | time-offset frames %d | missing bones %d | "
				"time overridden %d | W_c drift %.4fcm | csv %s ==="),
				bPass ? TEXT("PASS") : TEXT("FAIL"), Worst->MaxErrCm, GGateCm, MaxRootErr, MaxRotErr, OutOfBounds, OffsetFrames, V.MissingBones,
				V.TimeOverridden, V.MaxWcDriftCm, *CsvPath);
			Say(L, ELogVerbosity::Log, Summary);

			Out.bCompleted = true;
			Out.bPass = bPass;
			Out.MaxErrCm = Worst->MaxErrCm;
			Out.RootErrCm = MaxRootErr;
			Out.MaxRotErrDeg = MaxRotErr;
			Out.OutOfBounds = OutOfBounds;
			Out.OffsetFrames = OffsetFrames;
			Out.AmbiguousFrames = AmbiguousFrames;
			Out.CsvPath = CsvPath;
			Out.SummaryLine = Summary;
			if (OnDone)
			{
				OnDone(Out);
			}
		}

		bool VerifyTick(float /*DeltaTime*/)
		{
			FVerifyRun& V = GVerify;
			if (!V.bActive)
			{
				return false;
			}
			TGuardValue<bool> InTick(V.bInTick, true);
			AUsdStageActor* A = V.Setup.StageActor.Get();
			USkeletalMeshComponent* C = V.Setup.Target.Get();
			if (!A || !C)
			{
				FinishVerify(TEXT("stage actor or its generated component went away (stage reloaded?)"));
				return false;
			}
			if (V.bAwaitingRead)
			{
				const float Want = static_cast<float>(V.Setup.StartTimeCode + V.Frames[V.Cursor]);
				if (!FMath::IsNearlyEqual(A->GetTime(), Want, 1e-3f))
				{
					// Something else (timeline, Sequencer) moved the stage between ticks.
					if (++V.TimeOverridden > 3)
					{
						FinishVerify(*FString::Printf(TEXT("stage time keeps being moved off %.1f (now %.3f) - close the Theatre timeline / Sequencer"), Want, A->GetTime()));
						return false;
					}
					A->SetTime(Want);
					return true;
				}
				MeasureFrame(V, V.Frames[V.Cursor]);
				V.bAwaitingRead = false;
				if (++V.Cursor >= V.Frames.Num())
				{
					FinishVerify(nullptr);
					return false;
				}
			}
			// Set this tick, read next tick: the translator updates the pose synchronously on SetTime
			// (FUsdSkelSkeletonTranslator::UpdateComponents), but reading a full tick later also catches anything deferred.
			A->SetTime(static_cast<float>(V.Setup.StartTimeCode + V.Frames[V.Cursor]));
			V.bAwaitingRead = true;
			return true;
		}
	}

	bool CheckReadbackPreconditions(const FReadbackVerifySetup& Setup, const FLogSink* Log)
	{
		AUsdStageActor* StageActor = Setup.StageActor.Get();
		USkeletalMeshComponent* Target = Setup.Target.Get();
		if (!StageActor || !Target)
		{
			Say(Log, ELogVerbosity::Error, TEXT("=== READBACK FAIL (precondition): no stage actor / generated skeletal mesh component. ==="));
			return false;
		}

		// Preconditions, as the stage actor's own C++ stage sees them.
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::UsdStageRefPtr Stage{static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage()};
			const pxr::UsdPrim Anim = Stage ? Stage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*Setup.AnimationPath))) : pxr::UsdPrim();
			const pxr::UsdAttribute Tr = Anim ? Anim.GetAttribute(pxr::TfToken("translations")) : pxr::UsdAttribute();
			std::vector<double> Samples;
			if (Tr)
			{
				Tr.GetTimeSamples(&Samples);
			}
			const pxr::SdfPropertySpecHandleVector Stack = Tr ? Tr.GetPropertyStack(pxr::UsdTimeCode::Default()) : pxr::SdfPropertySpecHandleVector();
			const FString Strongest = Stack.empty() ? FString(TEXT("<none>")) : NormalizePath(UTF8_TO_TCHAR(Stack.front()->GetLayer()->GetRealPath().c_str()));
			Say(Log, ELogVerbosity::Log, FString::Printf(TEXT("  composed translations: %d samples%s, strongest layer %s"),
				static_cast<int32>(Samples.size()), Samples.empty() ? TEXT("") : *FString::Printf(TEXT(" %.1f..%.1f"), Samples.front(), Samples.back()), *Strongest));
			if (static_cast<int32>(Samples.size()) != Setup.NumFrames || !FPaths::IsSamePath(Strongest, Setup.CachePath))
			{
				Say(Log, ELogVerbosity::Error, FString::Printf(TEXT("=== READBACK FAIL (precondition): the stage actor's stage does not compose the cache (%d samples, strongest %s; want %d from %s). "
					"If the Python activation is invisible here, that IS the registry answer - see RegistryProbe. ==="),
					static_cast<int32>(Samples.size()), *Strongest, Setup.NumFrames, *Setup.CachePath));
				return false;
			}
		}
		UAnimSequence* Played = Cast<UAnimSequence>(Target->AnimationData.AnimToPlay.Get());
		if (!Played)
		{
			Say(Log, ELogVerbosity::Error, FString::Printf(TEXT("=== READBACK FAIL (precondition): %s plays no UAnimSequence - the translator did not rebuild the animation. ==="),
				*Target->GetPathName()));
			return false;
		}
		if (Log)
		{
			const UUsdAnimSequenceAssetUserData* UserData = Played->GetAssetUserData<UUsdAnimSequenceAssetUserData>();
			const IConsoleVariable* ForceRaw = IConsoleManager::Get().FindConsoleVariable(TEXT("a.ForceEvalRawData"));
			Say(Log, ELogVerbosity::Log, FString::Printf(TEXT("  played anim %s: %d sampled keys, %.4fs, import framerate %.3f, compressed data valid %d (a.ForceEvalRawData=%d), "
				"StageStartOffsetSeconds %.6f -> TIME ORIGIN frame %.3f (want %.1f), scale %.4f; animation mode %d"),
				*Played->GetName(), Played->GetNumberOfSampledKeys(), Played->GetPlayLength(), Played->ImportFileFramerate, Played->IsCompressedDataValid() ? 1 : 0,
				ForceRaw ? ForceRaw->GetInt() : -1, UserData ? UserData->StageStartOffsetSeconds : -1.0f,
				UserData ? UserData->StageStartOffsetSeconds * Setup.TimeCodesPerSecond : -1.0, Setup.StartTimeCode,
				UserData ? UserData->StageScaleSeconds : -1.0f, static_cast<int32>(Target->GetAnimationMode())));
			// The bounds check below reads THIS component (the stage actor's generated playback component, not a proxy),
			// so it measures what the renderer culls with, TheatrePlaybackBounds included.
			Say(Log, ELogVerbosity::Log, FString::Printf(TEXT("  bounds source: physics asset %s, bComponentUseFixedSkelBounds %d (no physics asset => mesh bounds shifted by the root bone's translation, "
				"times BoundsScale) | %s"),
				*GetNameSafe(Target->GetPhysicsAsset()), Target->bComponentUseFixedSkelBounds ? 1 : 0, *TheatrePlaybackBounds::Describe(Target)));
		}
		return true;
	}

	bool StartReadbackVerify(FReadbackVerifySetup&& Setup, FLogSink Log, TFunction<void(const FReadbackVerifyResult&)> OnDone)
	{
		const FLogSink* L = &Log;
		if (GVerify.bActive)
		{
			Say(L, ELogVerbosity::Warning, TEXT("Verify already running."));
			return false;
		}
		AUsdStageActor* StageActor = Setup.StageActor.Get();
		USkeletalMeshComponent* Target = Setup.Target.Get();
		if (!StageActor || !Target || Setup.NumFrames < 1 || Setup.ExpPos.Num() != Setup.NumFrames || Setup.ExpRot.Num() != Setup.NumFrames)
		{
			Say(L, ELogVerbosity::Error, FString::Printf(TEXT("%s: malformed setup (stage actor %d, target %d, %d frames, %d/%d expected rows)."),
				*Setup.Label, StageActor ? 1 : 0, Target ? 1 : 0, Setup.NumFrames, Setup.ExpPos.Num(), Setup.ExpRot.Num()));
			return false;
		}

		FVerifyRun V;
		V.Setup = MoveTemp(Setup);
		V.TargetIndex.SetNum(V.Setup.Bones.Num());
		for (int32 B = 0; B < V.Setup.Bones.Num(); ++B)
		{
			V.TargetIndex[B] = Target->GetBoneIndex(V.Setup.Bones[B]);
			V.MissingBones += V.TargetIndex[B] == INDEX_NONE ? 1 : 0;
			V.RootBone = V.Setup.Bones[B].ToString() == V.Setup.TargetRootBone ? B : V.RootBone;
			V.PelvisBone = V.Setup.Bones[B] == FName(TEXT("pelvis")) ? B : V.PelvisBone;
		}
		if (V.RootBone == INDEX_NONE || V.PelvisBone == INDEX_NONE)
		{
			Say(L, ELogVerbosity::Error, FString::Printf(TEXT("expected poses lack the root (%s) or pelvis."), *V.Setup.TargetRootBone));
			return false;
		}
		const int32 FrameStep = FMath::Max(1, V.Setup.FrameStep);
		for (int32 F = 0; F < V.Setup.NumFrames; F += FrameStep)
		{
			V.Frames.Add(F);
		}
		if (V.Frames.Last() != V.Setup.NumFrames - 1)
		{
			V.Frames.Add(V.Setup.NumFrames - 1); // always include the end (facing / displacement checks)
		}

		V.Log = MoveTemp(Log);
		V.OnDone = MoveTemp(OnDone);
		V.OriginalTime = StageActor->GetTime();
		V.PreviousForcedLod = Target->GetForcedLOD();
		Target->SetForcedLOD(1);
		V.bActive = true;
		GVerify = MoveTemp(V);
		// Move off the first frame first, so the first SetTime is a real change (SetTime early-outs on equality).
		StageActor->SetTime(static_cast<float>(GVerify.Setup.StartTimeCode - 1.0));
		Say(&GVerify.Log, ELogVerbosity::Log, FString::Printf(TEXT("=== %s BEGIN: %d frames (step %d), %d bones, one frame per editor tick ==="),
			*GVerify.Setup.Label, GVerify.Frames.Num(), FrameStep, GVerify.Setup.Bones.Num()));
		GVerify.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&VerifyTick));
		return true;
	}

	bool IsReadbackVerifyActive()
	{
		return GVerify.bActive;
	}

	void CancelReadbackVerify(const TCHAR* Why)
	{
		FinishVerify(Why ? Why : TEXT("cancelled"));
	}

#else // USE_USD_SDK && WITH_EDITOR

	bool CheckReadbackPreconditions(const FReadbackVerifySetup&, const FLogSink* Log)
	{
		if (Log && *Log)
		{
			(*Log)(ELogVerbosity::Error, TEXT("Read-back verify needs USE_USD_SDK && WITH_EDITOR."));
		}
		return false;
	}

	bool StartReadbackVerify(FReadbackVerifySetup&&, FLogSink Log, TFunction<void(const FReadbackVerifyResult&)>)
	{
		if (Log)
		{
			Log(ELogVerbosity::Error, TEXT("Read-back verify needs USE_USD_SDK && WITH_EDITOR."));
		}
		return false;
	}

	bool IsReadbackVerifyActive()
	{
		return false;
	}

	void CancelReadbackVerify(const TCHAR*)
	{
	}

#endif // USE_USD_SDK && WITH_EDITOR
}
