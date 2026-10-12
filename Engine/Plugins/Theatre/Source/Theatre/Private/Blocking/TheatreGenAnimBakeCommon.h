// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnim bake plumbing shared by the production baker (TheatreGenAnimBaker.cpp) and the
// spikes that proved it (TheatreGenAnimBakeSpike.cpp, TheatreGenAnimReadbackSpike.cpp) - orchestrator
// decision OD6. Every piece here was lifted out of a spike VERBATIM IN BEHAVIOUR so the lead can re-run
// the 72 Hz RecordPathSpike block and the Phase B read-back as regressions of the extraction:
//
//   * GatherCharacterComponents  - the /chr/ ground-trace ignore list, stand-ins included (spike run 1 and
//                                  the 2026-09-25 +84cm Collider hit).
//   * SpawnConfiguredProxy /     - the group drive's proxy setup, split at the RequestMove so the baker can
//     RequestPolylineMove          pre-roll in place before it asks for the path.
//   * FFixedStepClock            - FApp fixed step save / set / restore, one owner process-wide.
//   * IsCurrentFrameOnFixedStep  - the deferred-spawn gate, as a checkable predicate: a proxy must only ever be
//                                  ticked on the fixed step (the 72 Hz first-attempt failure, 7.5 / 2.5cm root,
//                                  was a proxy whose first tick ran on 1/60). The spikes keep their proven
//                                  "spawn on the first core tick" flag unchanged; the baker uses this gate.
//   * FOffDtCounter              - strict off-dt accounting (count, never discard).
//   * CaptureSourceFrame         - one FSourceFrame from the proxy mesh, as the read-back recorder took it.
//   * ReadPropertyForLog /       - the ABP decision-variable probe.
//     DescribeAbpVars
//   * Readback verify            - the Phase B stage-actor read-back comparison, driven one frame per editor
//                                  tick, with the summary line the lead already reads from the OW4 run.
//
// Logging: nothing here owns a log category the callers' lead-facing lines depend on. Functions either
// return their text for the caller to log, or take an FLogSink so every line lands in the caller's category.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AUsdStageActor;
class ATheatreCharacterProxy;
class FProperty;
class UPrimitiveComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTheatreNavDriverComponent;
class UWorld;

namespace TheatreGenAnimBakeCommon
{
	/** Every line the shared code emits goes through one of these, into the caller's own log category. */
	using FLogSink = TFunction<void(ELogVerbosity::Type /*Verbosity*/, const FString& /*Line*/)>;

	float ReadCVarFloat(const TCHAR* Name, float Fallback);

	/** Absolute, forward-slashed, collapsed, no duplicate slashes - for comparing layer / stage paths. */
	FString NormalizePath(const FString& In);

	/**
	 * Every primitive the USD stage resolves to a /chr/ prim, plus every component of an ATheatreActor stand-in
	 * linked to a /chr/ prim (the stand-in's Collider box sits exactly on the slot a bake spawns on). Handed to
	 * the driver's GroundIgnoredComponents. OutWarning (optional) receives the no-stage-actor warning text.
	 * StageActor (optional) is the stage actor to resolve prims against; null = the first one in World (the
	 * spikes' behaviour). The baker passes the one it validated.
	 */
	TArray<TWeakObjectPtr<UPrimitiveComponent>> GatherCharacterComponents(UWorld* World, FString* OutWarning = nullptr,
		AUsdStageActor* StageActor = nullptr);

	struct FProxySpawnParams
	{
		/** Feet position. The actor (collider centre) is spawned half an agent height above it. */
		FVector StartFeet = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		float SpeedCmS = 150.0f;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
		/** Disable every tick on the proxy (the dead hand-stepped path). The recorders and the baker leave them on. */
		bool bManualTick = false;
	};

	/**
	 * Spawn + configure one proxy exactly as the group drive / RecordPathSpike do (SimulationProxyClass,
	 * MakeCharacter, Theatre.Nav.Agent* extent, ground-ignore list, BeginPlay, PathFollowing init), WITHOUT a
	 * move request. Returns null (OutError set, nothing left spawned) on failure. The caller owns
	 * GAllowActorScriptExecutionInEditor around this call, as the spikes do.
	 */
	ATheatreCharacterProxy* SpawnConfiguredProxy(UWorld* World, const FProxySpawnParams& Params, FString& OutError);

	/** Hand the proxy a polyline (feet positions, [0] = where it stands, Last = goal): no pathfinding, 5cm acceptance. */
	bool RequestPolylineMove(ATheatreCharacterProxy* Actor, TConstArrayView<FVector> Points, FString& OutError);

	/** Typed read of one reflected property for logs (nothing can come back silently empty - unknown types print their FProperty class). */
	FString ReadPropertyForLog(const FProperty* Prop, const void* Container, int32 Depth = 0);

	/** " HasMover=... Speed2D=... ..." - the locomotion ABP's decision variables, read by reflection. */
	FString DescribeAbpVars(const USkeletalMeshComponent* Skel);

	/** One recorded proxy pose: mesh world transform + component-space + bone-space transforms (source ref-skeleton order). Non-const: USkeletalMeshComponent::GetBoneSpaceTransforms is. */
	TheatreGenAnim::FSourceFrame CaptureSourceFrame(USkeletalMeshComponent& Skel);

	/**
	 * P3 (doc 77): the asset a spawned proxy of ProxyClass will CAPTURE from (== its GetVisibleMesh()'s asset), resolved
	 * WITHOUT spawning, for the calibration source. Dual class: the 'VisibleManny' SCS template's asset (never the CDO's
	 * components - a Blueprint CDO does not own SCS components). Single class: settings SimulationSkeletalMesh, else the
	 * CDO SkelComp asset (the pre-P3 order, unchanged). Mesh is null when nothing resolves; the caller refuses.
	 * The callers' RecordedMesh == Calibration.SourceMesh check is the backstop if the live instance disagrees.
	 */
	struct FCaptureSource
	{
		const USkeletalMesh* Mesh = nullptr;
		bool bDualRig = false;
		FString Origin;
	};
	FCaptureSource ResolveCaptureSource(UClass* ProxyClass);

	/** "capture mesh: <component> <asset path> (dual|single)" for the live proxy. */
	FString DescribeCaptureMesh(const ATheatreCharacterProxy& Actor);

	/** Strict off-dt accounting. The simulation already advanced with an off delta, so a frame can be COUNTED, never discarded. */
	struct FOffDtCounter
	{
		float Dt = 0.0f;
		int32 Count = 0;
		float MinDelta = TNumericLimits<float>::Max();
		float MaxDelta = 0.0f;

		explicit FOffDtCounter(float InDt = 0.0f) : Dt(InDt) {}

		/** Records the delta; true if it IS the fixed step (1e-6 s tolerance, the spike's). */
		bool Account(float DeltaSeconds);
	};

	/**
	 * FApp fixed step, owned. Engage saves the current UseFixedTimeStep/FixedDeltaTime and switches to Dt; Restore
	 * (idempotent; also the destructor) puts the saved values back. The switch is process-global - the whole editor
	 * runs on fake time while engaged - so at most ONE clock may be engaged at a time: Engage refuses while another
	 * is, and IsAnyEngaged lets every fixed-step user refuse up front.
	 */
	class FFixedStepClock
	{
	public:
		FFixedStepClock() = default;
		~FFixedStepClock();
		FFixedStepClock(const FFixedStepClock&) = delete;
		FFixedStepClock& operator=(const FFixedStepClock&) = delete;

		/** False (nothing changed) if any clock is already engaged. */
		bool Engage(double InDt);
		void Restore();

		bool IsEngaged() const { return bEngaged; }
		double GetDt() const { return Dt; }
		bool GetPrevUseFixedTimeStep() const { return bPrevUseFixedTimeStep; }
		double GetPrevFixedDeltaTime() const { return PrevFixedDeltaTime; }

		static bool IsAnyEngaged();

	private:
		bool bEngaged = false;
		double Dt = 0.0;
		bool bPrevUseFixedTimeStep = false;
		double PrevFixedDeltaTime = 0.0;
	};

	/**
	 * True when THIS frame's engine delta was already computed on the fixed step - the deferred-spawn gate, as a
	 * checkable predicate rather than "the first core tick after the command". Frame order (LaunchEngineLoop.cpp):
	 * UpdateTimeAndHandleMaxTickRate (5701) -> world tick (5859) -> Slate/console (5921) -> core ticker (6103). So
	 * from a core-ticker callback, true means the engine loop has demonstrably picked the fixed step up, and a proxy
	 * spawned now is first ticked next frame with that same delta. It can cost one extra frame of waiting over the
	 * spikes' unconditional first-core-tick spawn; it cannot spawn early.
	 */
	bool IsCurrentFrameOnFixedStep(double InDt);

	// ---------------------------------------------------------------------------------------------------------------
	// Stage-actor read-back verify (doc 53 section 12 verification item; OW4). Extracted from
	// TheatreGenAnimReadbackSpike.cpp's Verify so the baker's post-bake verify and the spike share one comparison.
	// ---------------------------------------------------------------------------------------------------------------

	struct FReadbackVerifySetup
	{
		/** Used in the BEGIN / ABORTED lines ("ReadbackSpike.Verify" for the spike). */
		FString Label = TEXT("ReadbackVerify");
		/** Where the per-frame verify-<stamp>.csv is written. */
		FString CsvDir;

		TWeakObjectPtr<AUsdStageActor> StageActor;
		TWeakObjectPtr<USkeletalMeshComponent> Target;
		FString AnimationPath;
		FString CachePath;
		double StartTimeCode = 0.0;
		double TimeCodesPerSecond = 0.0;
		int32 NumFrames = 0;
		/** W_c at record time; any drift during the verify fails it. */
		FTransform TargetToWorld = FTransform::Identity;
		FString TargetRootBone;

		/** Expected per-frame per-bone WORLD poses: Bones[b] at frame f = ExpPos[f][b] / ExpRot[f][b]. */
		TArray<FName> Bones;
		TArray<TArray<FVector>> ExpPos;
		TArray<TArray<FQuat>> ExpRot;

		int32 FrameStep = 1;
	};

	struct FReadbackVerifyResult
	{
		bool bCompleted = false;   // every frame measured (false = aborted, see AbortReason)
		bool bPass = false;
		FString AbortReason;
		int32 FramesChecked = 0;
		double MaxErrCm = 0.0;
		double RootErrCm = 0.0;
		double MaxRotErrDeg = 0.0;
		int32 OutOfBounds = 0;
		int32 OffsetFrames = 0;
		int32 AmbiguousFrames = 0;
		int32 MissingBones = 0;
		FString CsvPath;
		/** The "=== READBACK PASS/FAIL: ..." line, verbatim. */
		FString SummaryLine;
	};

	/**
	 * The stage actor's own C++ stage composes the cache (sample count == NumFrames, strongest translations spec in
	 * CachePath) and the target plays a UAnimSequence. Log = null: silent (the post-bake resync poll); otherwise the
	 * same lines the read-back spike always printed, FAIL line included.
	 */
	bool CheckReadbackPreconditions(const FReadbackVerifySetup& Setup, const FLogSink* Log);

	/** Starts the per-tick verify. False (logged) if one is already running or the setup is malformed. OnDone fires exactly once on true. */
	bool StartReadbackVerify(FReadbackVerifySetup&& Setup, FLogSink Log, TFunction<void(const FReadbackVerifyResult&)> OnDone);
	bool IsReadbackVerifyActive();
	/** Aborts a running verify (stage time + forced LOD restored, OnDone fires with the reason). No-op if none. */
	void CancelReadbackVerify(const TCHAR* Why);
}
