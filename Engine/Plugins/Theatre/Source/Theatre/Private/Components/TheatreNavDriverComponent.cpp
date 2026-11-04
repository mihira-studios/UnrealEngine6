// Copyright 2026 Mihira Visual Labs

#include "Components/TheatreNavDriverComponent.h"

#include "AI/Navigation/PathFollowingAgentInterface.h"
#include "Animation/TheatreTrajectoryPredictor.h"
#include "CollisionQueryParams.h"
#include "Components/SceneComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "MoveLibrary/MovementUtils.h"
#include "Navigation/PathFollowingComponent.h"
#include "TheatreGround.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavDriver, Log, All);

// Defaults ON while Phase 2 is open. The 0a spike already lost a round trip to a probe that
// defaulted off and produced an ambiguous silent run; do not repeat it.
static TAutoConsoleVariable<int32> CVarNavDriverTrace(
	TEXT("Theatre.Nav.DriverTrace"), 1,
	TEXT("Log every INavMovementInterface call UTheatreNavDriverComponent receives from PathFollowing, "
		 "throttled to ~1Hz for the per-frame ones. 1 = on (default while Stage C is open), 0 = off."),
	ECVF_Default);

// Overrides MaxSpeedCmS so a drive can be re-speeded from the console without a rebuild.
// -1 means "use the property". Also re-derives the braking distance, since that is v^2/2a.
// ---- THE MEASURED GAIT PROFILE ------------------------------------------------------------------
//
// MEASURED 2026-09-24, not chosen: Content/Python/scripts/tools/measure_gait_profile.py sampled the root
// motion of the payload's 30 forward Walk/Run/Sprint loop/start/stop clips (Saved/TheatreGaitProfile.json,
// brief .crew/design/51 addendum). Re-measure and replace this table whenever the payload is re-cut.
//
//   LoopCmS        - the speed the gait's loop was authored at. Band edges are the midpoints between them.
//   StartAccelCmS2 - effective acceleration of the start clips to 90% of loop speed (v^2 / 2d).
//   StopDecelCmS2  - effective deceleration of the stop clips (v0^2 / 2d). THE number the approach ramp must
//                    use: the shipped flat 400 was ~5x too hard for a walk stop (73) and too soft for a
//                    sprint stop (503), so the stop animation and the capsule could never finish together.
namespace TheatreGaitProfile
{
	struct FRow { float LoopCmS; float StartAccelCmS2; float StopDecelCmS2; };

	static constexpr FRow GRows[2][3] =
	{
		// Neutral stop decels: LEAD RULING 2026-11-04 (doc 104), chosen by eye with Theatre.GaitTrial.*: "Walk 800; run + sprint 1660".
		// The 2026-09-24 values (73.2 / 297.5 / 502.8) timed the stop from the clip's first frame, cruise included - a walk needed
		// 2.7 s / 2.7 m to stop. Re-measured braking-only (Saved/TheatreGaitProfile_remeasured_2026-11-03.json): ~1660 / ~1890 / ~1930.
		// Start accels unchanged. Relaxed (row 1) NOT re-measured or changed (unused while gaits stay Neutral).
		{ { 200.0f, 548.5f, 800.0f }, { 500.0f, 701.5f, 1660.0f }, { 700.0f, 456.6f, 1660.0f } }, // Neutral
		{ { 165.0f, 398.7f,  56.4f }, { 375.0f, 694.3f, 175.3f }, { 585.0f, 548.3f, 288.2f } }, // Relaxed
	};
}

static TAutoConsoleVariable<int32> CVarGaitStyle(
	TEXT("Theatre.Nav.Gait.Style"), 0,
	TEXT("Which measured gait profile row set to use: 0 = Neutral, 1 = Relaxed. Must match the pose-search "
		 "databases the locomotion ABP actually selects (the bake spike logs CurrentSelectedDatabase)."));

// Band edges. -1 (default) = derive from the measured profile: the midpoint between adjacent loop speeds.
static TAutoConsoleVariable<float> CVarGaitRunFromCmS(
	TEXT("Theatre.Nav.Gait.RunFromCmS"), -1.0f,
	TEXT("Cruise speed (cm/s) at or above which a character reports Run instead of Walk. -1 = midpoint of the "
		 "measured Walk and Run loop speeds (Neutral: 350). Read at animation time."));

static TAutoConsoleVariable<float> CVarGaitSprintFromCmS(
	TEXT("Theatre.Nav.Gait.SprintFromCmS"), -1.0f,
	TEXT("Cruise speed (cm/s) at or above which a character reports Sprint. -1 = midpoint of the measured "
		 "Run and Sprint loop speeds (Neutral: 600). Read at animation time."));

// ---- CORNER SPEED LIMIT ---------------------------------------------------------------------------
// The curve is POLICY, not measurement: a sharp corner is taken at the speed a person would take it,
// braking into it at the gait's measured stop deceleration and accelerating out at its measured start
// acceleration. Points (turn angle deg -> cm/s at the corner), linearly interpolated, scaled by SpeedScale:
//   < MinAngleDeg: no limit.  45 -> 500 (a run).  90 -> 250 (between walk and run).  180 -> 120.
// A 60 degree corner therefore allows ~420: a 650 sprinter slows to a fast run, a 450 runner barely
// notices, a walker never does.
static TAutoConsoleVariable<int32> CVarCornerEnable(
	TEXT("Theatre.Nav.Corner.Enable"), 1,
	TEXT("1 = slow down into sharp path corners (braking at the gait's measured stop deceleration). 0 = off: "
		 "corners are taken at full speed with an instant direction change."));

static TAutoConsoleVariable<float> CVarCornerMinAngleDeg(
	TEXT("Theatre.Nav.Corner.MinAngleDeg"), 20.0f,
	TEXT("Corners turning less than this (degrees) impose no speed limit."));

static TAutoConsoleVariable<float> CVarCornerSpeedScale(
	TEXT("Theatre.Nav.Corner.SpeedScale"), 1.0f,
	TEXT("Multiplier on the corner speed curve (45deg->500, 90deg->250, 180deg->120 cm/s). Higher = takes "
		 "corners faster."));

// Shared with the corner ROUNDING (TheatreNavCornerRounding reads it by name): the radius a corner is rounded to
// and the speed its curvature allows come from the same number, so a rounded corner is exactly as fast as its
// radius permits. ~0.6 g - a person cornering on foot without leaning into it.
static TAutoConsoleVariable<float> CVarCornerLatAccelCmS2(
	TEXT("Theatre.Nav.Corner.LatAccelCmS2"), 600.0f,
	TEXT("Lateral acceleration (cm/s^2) a character corners at. Drives the curvature speed cap "
		 "(v = sqrt(a*R) at a turn of radius R) and the radius pass-through corners are rounded to (R = v^2/a)."));

static TAutoConsoleVariable<float> CVarNavDriverSpeedCmS(
	TEXT("Theatre.Nav.DriverSpeedCmS"), -1.0f,
	TEXT("Cruise speed in cm/s for UTheatreNavDriverComponent. -1 = use the component's MaxSpeedCmS "
		 "property. This is the profile's CRUISE speed, not a constant — acceleration and the "
		 "approach ramp are applied on top of it."),
	ECVF_Default);

// Acceleration and deceleration, console-overridable so the profile can be dialled WITHOUT A
// BUILD. This is not a convenience: builds are the scarce resource on this work (four went to the
// 0a spike alone), and the right deceleration is an open question that wants several attempts.
// Deceleration in particular sets the braking distance as v^2/2a, so watch brakeDist in the
// RequestPathMove trace move as you change it.
//
// -1 = use the component property.
static TAutoConsoleVariable<float> CVarNavDriverAccelCmS2(
	TEXT("Theatre.Nav.DriverAccelCmS2"), -1.0f,
	TEXT("Acceleration in cm/s^2 for UTheatreNavDriverComponent. -1 = use AccelerationCmS2. "
		 "Mover's own walking default is 4000."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarNavDriverDecelCmS2(
	TEXT("Theatre.Nav.DriverDecelCmS2"), -1.0f,
	TEXT("Deceleration in cm/s^2 for UTheatreNavDriverComponent. -1 = use DecelerationCmS2. "
		 "Mover's own walking default is 4000, which at a 200cm/s cruise gives a 5cm braking "
		 "distance — a ~25ms stop. Lower it for a visible cinematic decel: the braking distance is "
		 "v^2/2a, so ~267 gives roughly 75cm."),
	ECVF_Default);

// Ground probe window. Both default to -1 = derive from the agent, so a correctly configured
// agent needs no tuning and a misconfigured one fails the same way the nav solve does.
static TAutoConsoleVariable<float> CVarGroundProbeUpCm(
	TEXT("Theatre.Nav.GroundProbeUpCm"), -1.0f,
	TEXT("How far ABOVE the feet the driver's ground trace starts, in cm. -1 = use the agent's "
		 "step height. Raising it lets the agent climb onto surfaces above its step height."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarGroundProbeDownCm(
	TEXT("Theatre.Nav.GroundProbeDownCm"), -1.0f,
	TEXT("How far BELOW the feet the driver's ground trace reaches, in cm. -1 = use the agent's "
		 "height. Beyond this the trace misses and the driver holds its current Z."),
	ECVF_Default);

// Downward corrections are rate-limited; upward ones are not. A straight-down trace can only
// ever find the surface directly beneath the feet, so an upward correction means "you are below
// the floor" and should be fixed at once — that is also how step-up works. A downward one means
// the floor fell away, and snapping to it instantly is a teleport off every ledge.
static TAutoConsoleVariable<float> CVarGroundSnapDownRateCmS(
	TEXT("Theatre.Nav.GroundSnapDownRateCmS"), 900.0f,
	TEXT("Maximum downward ground correction per second, in cm/s. Stops the agent teleporting to "
		 "the bottom of every ledge. Upward corrections are deliberately unclamped."),
	ECVF_Default);

// Spike S0-D (doc 71, 73-A2): does the ground probe stand agents on editor helpers (mark-handle spheres) instead
// of the stage? The probe is an OBJECT-type trace, which ignores the handles' ECR_Ignore channel responses, and
// its ignore list only holds the owner + characters. Off by default. When on, logs one line whenever the
// probe's hit actor/component CHANGES (not per frame), with the hit Z and the ground Z of a second trace that
// counts only the USD stage actor's own geometry. So "stood on a sphere" shows as a non-stage hit with a
// positive delta over the stage ground.
static TAutoConsoleVariable<int32> CVarGroundProbeDiag(
	TEXT("Theatre.Nav.GroundProbeDiag"), 0,
	TEXT("Spike S0-D diagnostic. 1 = log the ground probe's hit actor/component (on change) plus the "
		 "stage-only ground Z beneath the same feet, and the delta between them. 0 = off."),
	ECVF_Default);

UTheatreNavDriverComponent::UTheatreNavDriverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;

	// Same editor-tick gate as UTheatrePathFollowingComponent. Without it nothing in this
	// component runs in a non-PIE editor world and the actor stands still with a perfectly
	// healthy-looking PathFollowing status upstream.
	// bTickInEditor lives on UActorComponent (ActorComponent.h:294), not on PrimaryComponentTick.
	bTickInEditor = true;

	bWantsInitializeComponent = true;

	// FORCED FALSE, and it must stay false. See the header note: true (the engine default)
	// lets UpdateNavAgent overwrite AgentRadius/AgentHeight from the owner's collision
	// cylinder, discarding the values the navmesh corridor was actually eroded for.
	NavMovementProperties.bUpdateNavAgentWithOwnersCollision = false;

	// TRUE as of lead ruling A1 (2026-09-07). This selects which of FollowPathSegment's two
	// branches runs, and they are not equivalent:
	//   true  -> RequestPathMove, unit direction PRE-SCALED by SpeedPct against the remaining
	//            braking distance (PathFollowingComponent.cpp:1131-1149). The engine computes the
	//            approach ramp for us.
	//   false -> RequestDirectMove, raw (Target-Current)/dt with NO scaling (:1151-1160). This is
	//            what Phase 1 ran: 143 direct-move calls, 0 path-move, and a constant speed.
	//
	// The ramp is not cosmetic — it is what makes lead ruling A5's exact marks reachable. With the
	// agent-radius term gone the reach ball is the requested radius (5cm); a constant cruise speed
	// steps over it and termination falls through to HasReachedCurrentTarget's SegmentDot < 0
	// overshoot test (:1295-1300), which stops the actor PAST the mark. A5 and constant speed are
	// mutually exclusive.
	//
	// CONSEQUENCE TO KNOW: UPathFollowingComponent::ShouldStopMovementOnPathFinished returns FALSE
	// while this is true (:623-626), so the engine will NOT call StopMovementImmediately when a
	// path completes. Stopping is this component's job now — see ApplyPlanarMotion.
	NavMovementProperties.bUseAccelerationForPaths = true;

	NavAgentProps.bCanWalk = true;
	NavAgentProps.bCanJump = false;
	NavAgentProps.bCanSwim = false;
	NavAgentProps.bCanFly = false;
}

void UTheatreNavDriverComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	if (!UpdatedComponent.IsValid())
	{
		UpdatedComponent = Owner->GetRootComponent();
	}

	// UPathFollowingComponent::UpdatePathSegment bails outright when GetUpdatedObject()
	// returns null (PathFollowingComponent.cpp:1395) — silently, with the move still in
	// Moving status. Worth its own line: it is a distinct failure from "never reached".
	if (!UpdatedComponent.IsValid())
	{
		UE_LOG(LogTheatreNavDriver, Error,
			TEXT("[NavDriver] No updated component. GetUpdatedObject() will return null and "
				 "UPathFollowingComponent::UpdatePathSegment will bail every tick without moving anything."));
	}

	// THE FALSE-NEGATIVE GUARD. UpdateMovementComponent resolves the driver via
	// FindComponentByInterface, which returns the FIRST match in component order. If any other
	// component on this actor also implements INavMovementInterface and was constructed
	// earlier, the path follower binds to that one and this component never hears a thing —
	// observationally identical to "PathFollowing does not reach the interface at all".
	if (Owner->FindComponentByInterface<INavMovementInterface>() != static_cast<const INavMovementInterface*>(this))
	{
		UE_LOG(LogTheatreNavDriver, Error,
			TEXT("[NavDriver] ANOTHER component wins the INavMovementInterface lookup on %s. "
				 "PathFollowing will bind to it, not to this driver, and a 'never reached' result "
				 "would be an artefact of component order — NOT evidence about the mechanism."),
			*Owner->GetName());
	}

	// Deterministic ordering: PathFollowing ticks, calls Request*, then this component
	// consumes it in the SAME frame. Without the prerequisite the order is arbitrary and a
	// one-frame lag shows up as jitter that is easy to misread as a movement defect.
	if (UPathFollowingComponent* PathFollow = Owner->FindComponentByClass<UPathFollowingComponent>())
	{
		AddTickPrerequisiteComponent(PathFollow);
	}
}

void UTheatreNavDriverComponent::SetUpdatedComponent(USceneComponent* InUpdatedComponent)
{
	UpdatedComponent = InUpdatedComponent;

	// Seed the published facing intent from wherever the component actually is. Leaving it at
	// ZeroRotator would publish "+X" - a real facing, not an absent one - to the animation layer for
	// every frame between spawn and the first move request. On a proxy spawned facing its first path
	// segment that is a visible lie for the whole of the authored start hold.
	if (UpdatedComponent.IsValid())
	{
		FRotator Seed = UpdatedComponent->GetComponentRotation();
		Seed.Pitch = 0.0f;
		Seed.Roll = 0.0f;
		CurrentOrientationIntent = Seed;
	}
}

void UTheatreNavDriverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const bool bWasSettling = bNeedsInitialGroundSettle;
	const FVector StartLocation = UpdatedComponent.IsValid() ? UpdatedComponent->GetComponentLocation() : FVector::ZeroVector;

	// AN AUTHORED HOLD OR TURN OWNS THE FRAME, AND OWNS IT BEFORE ANYTHING ELSE RUNS.
	//
	// It takes the whole planar step, not a scale on it: a hold that merely damped the speed would
	// still creep off the mark the director placed, and the mark is the contract this is measured
	// against (5.0cm acceptance). It also takes yaw, because UpdateOrientation turns toward the
	// direction of TRAVEL and during a standing turn there is none - left to run it would spin the
	// actor back to face a velocity of zero, which is whatever ToOrientationRotator does with a zero
	// vector, and fight the authored target every frame.
	//
	// ResolveGround still runs. Z is not the standing action's business and a character holding for
	// three seconds on a slope must still sit on it.
	//
	// EXCEPT FOR THE LAST FEW CENTIMETRES ONTO THE MARK. A standing action that begins while the
	// character is still gliding in (the goal's action fires on the follower's reach test, ~4cm out
	// at ~58cm/s) waits for the glide to finish - see TickSettleToStop. Short-circuit order is the
	// mechanism: the hold's timer does not start until the character is actually standing on the mark.
	bSettledThisFrame = false;
	const bool bStandingActionOwnsFrame =
		(IsPerformingStandingAction() && TickSettleToStop(DeltaTime)) || TickStandingAction(DeltaTime);

	if (!bStandingActionOwnsFrame)
	{
		ApplyPlanarMotion(DeltaTime);

		// Order matters and is not arbitrary: orientation reads CurrentPlanarVelocity, which
		// ApplyPlanarMotion has just written, and ResolveGround only touches Z so it cannot disturb
		// either. Rotating before the motion would face the agent along last frame's velocity.
		//
		// Not while settling: the glide aims at the mark, which can sit a few cm to the side of the
		// travel line, and turning toward it would swing the body in the last frames of a stop.
		if (!bSettledThisFrame)
		{
			UpdateOrientation(DeltaTime);
		}
	}

	// Published for the animation graph. Cached rather than computed per call because a blendspace
	// and its transitions read it several times in one update, and Size2D is a square root.
	GroundSpeedCmS = static_cast<float>(CurrentPlanarVelocity.Size2D());

	if (bResolveGround)
	{
		ResolveGround(DeltaTime);
	}

	// Velocity is measured, not intended. Reporting the requested motion would hide exactly the
	// failure this driver is most likely to have — asking for movement that does not happen.
	//
	// The settle frame is excluded on purpose: it can legitimately move the agent by most of its
	// own height in one tick to correct a bad spawn, and dividing that by DeltaTime reports a
	// velocity in the thousands of cm/s that means nothing about how the character is moving.
	if (UpdatedComponent.IsValid() && DeltaTime > 0.0f && !bWasSettling)
	{
		CurrentVelocity = (UpdatedComponent->GetComponentLocation() - StartLocation) / DeltaTime;
	}
	else
	{
		CurrentVelocity = FVector::ZeroVector;
	}
}

float UTheatreNavDriverComponent::GetMaxSpeedForNavMovement() const
{
	// Feeds UPathFollowingComponent::UpdateDecelerationData, which derives the braking distance
	// straight from this value (PathFollowingComponent.cpp:1649-1657). It must track the speed
	// actually used in ApplyPlanarMotion or the agent decelerates over the wrong distance.
	// TODO(A1): becomes the profile's cruise speed.
	//
	// ANY-THREAD, NOT GAME-THREAD - and the same for the acceleration and deceleration getters below.
	// The trajectory predictor calls all three from BlueprintThreadSafeUpdateAnimation on an animation
	// worker (FParallelAnimationEvaluationTask), and GetInputAcceleration is a thread-safe BP getter.
	// GetValueOnGameThread there tripped IConsoleManager.h:1915's GetShadowIndex ensure the first time
	// GASP's DDCVar.ThreadSafeAnimationUpdate.Enable was actually defined (2026-09-24) - an ensure that
	// fires once and then stays silent, so it is not evidence the later calls were fine.
	const float CVarSpeed = CVarNavDriverSpeedCmS.GetValueOnAnyThread();
	return CVarSpeed > 0.0f ? CVarSpeed : MaxSpeedCmS;
}

float UTheatreNavDriverComponent::GetPathFollowingBrakingDistance(float MaxSpeed) const
{
	// v^2 / 2a. DERIVED, never chosen — ADR 33 D12's standing precedent for tolerances, and it
	// applies just as well to a distance that is a pure consequence of two other numbers.
	//
	// Guarded rather than clamped: a zero or negative deceleration has no physical stopping
	// distance, and inventing one would hide a misconfigured profile behind plausible motion. Fall
	// back to the interface default and let it be visibly wrong instead.
	const float Decel = GetEffectiveDecelerationCmS2();
	if (Decel <= 0.0f)
	{
		// NOT Super:: — this component's Super is UActorComponent, which knows nothing about path
		// following. The default lives on the interface and has to be named explicitly.
		return INavMovementInterface::GetPathFollowingBrakingDistance(MaxSpeed);
	}

	return (MaxSpeed * MaxSpeed) / (2.0f * Decel);
}

// Doc 104 trial (lead 2026-11-04: "agree with your rec" = check a stop deceleration by eye before applying a re-measure). One CVar per
// gait, both styles, -1 = the measured table. Deliberately NOT under Theatre.Nav.* / Theatre.GenAnim.*: the solver fingerprint enumerates
// those, and a new name there would read every take SOLVER CHANGED. The value still reaches the fingerprint through GetMeasuredGaitRow's
// `gait.*` line, so only a trial value changes it. Play only: a bake that WRITES refuses while one is set (GetStopDecelTrialSummary).
static TAutoConsoleVariable<float> CVarGaitTrialStopDecelWalk(TEXT("Theatre.GaitTrial.StopDecelWalkCmS2"), -1.0f,
	TEXT("TRIAL (doc 104): walk stop deceleration in cm/s^2 for the planner, preview and Play; -1 = the table (800 Neutral). Record is refused while set."));
static TAutoConsoleVariable<float> CVarGaitTrialStopDecelRun(TEXT("Theatre.GaitTrial.StopDecelRunCmS2"), -1.0f,
	TEXT("TRIAL (doc 104): run stop deceleration in cm/s^2; -1 = the table (1660 Neutral). Record is refused while set."));
static TAutoConsoleVariable<float> CVarGaitTrialStopDecelSprint(TEXT("Theatre.GaitTrial.StopDecelSprintCmS2"), -1.0f,
	TEXT("TRIAL (doc 104): sprint stop deceleration in cm/s^2; -1 = the table (1660 Neutral). Record is refused while set."));

static float GaitTrialStopDecel(int32 Gait)
{
	switch (Gait)
	{
	case 0: return CVarGaitTrialStopDecelWalk.GetValueOnAnyThread();
	case 1: return CVarGaitTrialStopDecelRun.GetValueOnAnyThread();
	default: return CVarGaitTrialStopDecelSprint.GetValueOnAnyThread();
	}
}

namespace TheatreGaitProfile
{
	static int32 StyleIndex()
	{
		return FMath::Clamp(CVarGaitStyle.GetValueOnAnyThread(), 0, 1);
	}

	static float StopDecel(int32 Style, int32 Gait)
	{
		const int32 G = FMath::Clamp(Gait, 0, 2);
		const float Trial = GaitTrialStopDecel(G);
		return Trial > 0.0f ? Trial : GRows[FMath::Clamp(Style, 0, 1)][G].StopDecelCmS2;
	}
}

FString UTheatreNavDriverComponent::GetStopDecelTrialSummary()
{
	static const TCHAR* const Names[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
	TArray<FString> Set;
	for (int32 G = 0; G < 3; ++G)
	{
		const float Trial = GaitTrialStopDecel(G);
		if (Trial > 0.0f)
		{
			Set.Add(FString::Printf(TEXT("%s %.1f"), Names[G], Trial));
		}
	}
	return FString::Join(Set, TEXT(", "));
}

void UTheatreNavDriverComponent::SetForcedGaitIndex(int32 InGaitIndex)
{
	ForcedGaitIndex.store(InGaitIndex, std::memory_order_relaxed);
}

int32 UTheatreNavDriverComponent::GetForcedGaitIndex() const
{
	return ForcedGaitIndex.load(std::memory_order_relaxed);
}

uint8 UTheatreNavDriverComponent::GetGaitIndex() const
{
	// doc 51 D20(1) / P4.D20: the baker's override wins outright when set. See SetForcedGaitIndex's
	// header comment for why a driven-outside-its-band leg needs this.
	const int32 Forced = ForcedGaitIndex.load(std::memory_order_relaxed);
	if (Forced >= 0)
	{
		return static_cast<uint8>(FMath::Clamp(Forced, 0, 2));
	}

	// Any-thread CVar reads: the caller is the locomotion ABP's thread-safe update. See
	// GetMaxSpeedForNavMovement for the ensure the game-thread accessor trips there.
	const TheatreGaitProfile::FRow* Rows = TheatreGaitProfile::GRows[TheatreGaitProfile::StyleIndex()];
	const float RunFromOverride = CVarGaitRunFromCmS.GetValueOnAnyThread();
	const float SprintFromOverride = CVarGaitSprintFromCmS.GetValueOnAnyThread();
	const float RunFrom = RunFromOverride > 0.0f ? RunFromOverride : 0.5f * (Rows[0].LoopCmS + Rows[1].LoopCmS);
	const float SprintFrom = SprintFromOverride > 0.0f ? SprintFromOverride : 0.5f * (Rows[1].LoopCmS + Rows[2].LoopCmS);

	const float CruiseCmS = GetMaxSpeedForNavMovement();
	if (CruiseCmS >= SprintFrom)
	{
		return 2;
	}
	if (CruiseCmS >= RunFrom)
	{
		return 1;
	}
	return 0;
}

float UTheatreNavDriverComponent::GetGaitStartAccelCmS2() const
{
	return TheatreGaitProfile::GRows[TheatreGaitProfile::StyleIndex()][GetGaitIndex()].StartAccelCmS2;
}

float UTheatreNavDriverComponent::GetGaitStopDecelCmS2() const
{
	return TheatreGaitProfile::StopDecel(TheatreGaitProfile::StyleIndex(), GetGaitIndex());
}

UTheatreNavDriverComponent::FGaitProfileRow UTheatreNavDriverComponent::GetMeasuredGaitRow(
	int32 InGaitIndex, int32 InStyleIndex)
{
	const int32 Style = FMath::Clamp(InStyleIndex, 0, 1);
	const int32 Gait = FMath::Clamp(InGaitIndex, 0, 2);
	const TheatreGaitProfile::FRow& Row = TheatreGaitProfile::GRows[Style][Gait];
	FGaitProfileRow Out;
	Out.NominalCruiseCmS = Row.LoopCmS;
	Out.StartAccelCmS2 = Row.StartAccelCmS2;
	Out.StopDecelCmS2 = TheatreGaitProfile::StopDecel(Style, Gait);
	return Out;
}

void UTheatreNavDriverComponent::GetGaitBandEdgesCmS(
	int32 InStyleIndex, double& OutRunFromCmS, double& OutSprintFromCmS)
{
	// Mirrors GetGaitIndex's own resolution exactly - same CVars, same midpoint fallback - so a static
	// caller and a live driver never classify the same cruise speed into two different gaits.
	const TheatreGaitProfile::FRow* Rows = TheatreGaitProfile::GRows[FMath::Clamp(InStyleIndex, 0, 1)];
	const float RunFromOverride = CVarGaitRunFromCmS.GetValueOnAnyThread();
	const float SprintFromOverride = CVarGaitSprintFromCmS.GetValueOnAnyThread();
	OutRunFromCmS = RunFromOverride > 0.0f ? RunFromOverride : 0.5 * (Rows[0].LoopCmS + Rows[1].LoopCmS);
	OutSprintFromCmS = SprintFromOverride > 0.0f ? SprintFromOverride : 0.5 * (Rows[1].LoopCmS + Rows[2].LoopCmS);
}

int32 UTheatreNavDriverComponent::GetGaitStyleIndex()
{
	return TheatreGaitProfile::StyleIndex();
}

float UTheatreNavDriverComponent::GetEffectiveAccelerationCmS2() const
{
	// Precedence: the CVar (a deliberate override), then the measured gait profile, then the property.
	const float CVarValue = CVarNavDriverAccelCmS2.GetValueOnAnyThread();
	if (CVarValue > 0.0f)
	{
		return CVarValue;
	}
	return bUseMeasuredGaitProfile ? GetGaitStartAccelCmS2() : AccelerationCmS2;
}

float UTheatreNavDriverComponent::GetEffectiveDecelerationCmS2() const
{
	const float CVarValue = CVarNavDriverDecelCmS2.GetValueOnAnyThread();
	return CVarValue > 0.0f ? CVarValue : DecelerationCmS2;
}

void UTheatreNavDriverComponent::ApplyPlanarMotion(float DeltaTime)
{
	// Motion is consumed, not latched. A request is good for the frame it arrived in and the one
	// after (tick order is pinned by the prerequisite added in BeginPlay; the +1 covers the case
	// where that component was not found). Once it goes stale the agent stops, so "PathFollowing
	// stopped asking" reads as a halt rather than as a runaway that drifts on after the path ends.
	if (DeltaTime <= 0.0f || !UpdatedComponent.IsValid())
	{
		return;
	}

	// Motion is consumed, not latched. A request is good for the frame it arrived in and the one
	// after (tick order is pinned by the prerequisite added in BeginPlay; the +1 covers the case
	// where that component was not found).
	const uint64 Now = GFrameCounter;
	const bool bRequestIsFresh = bHasEverBeenDriven && (Now >= LastRequestFrame) && ((Now - LastRequestFrame) <= 1);

	// A HARD STOP, AND A5 IS WHY IT IS NOT A COAST.
	//
	// With bUseAccelerationForPaths true the engine stops calling StopMovementImmediately on path
	// completion (ShouldStopMovementOnPathFinished, PathFollowingComponent.cpp:623-626), so the
	// only signal that the move ended is requests going stale. Decaying the carried velocity under
	// deceleration would be the physical answer and it is the WRONG one here: it costs a further
	// v^2/2a of travel PAST the mark, which at the Phase-1 numbers is the entire 5cm tolerance A5
	// just bought. The approach ramp has already brought the speed near zero by the time the mark
	// is reached, so there is nothing to decay gracefully.
	//
	// AMENDED 2026-09-23: the hard stop is now the fallback, not the rule. With the locomotion ABP
	// live, the follower's 5cm reach test ends the move while the approach ramp is still at ~58cm/s
	// (trace: 3.33 -> 0.97 cm/tick, then 0.00), and a one-frame stop from there reads as a warp on
	// the final step. The glide continues the SAME ramp TOWARD the mark and ends on it, so the A5
	// objection above (travel PAST the mark) does not apply - it lands closer, not further.
	if (!bRequestIsFresh)
	{
		if (!TickSettleToStop(DeltaTime))
		{
			CurrentPlanarVelocity = FVector::ZeroVector;
		}
		return;
	}

	// HORIZONTAL ONLY, and this is the fix for the 2026-09-07 run's 63cm climb.
	//
	// PendingMoveDirection's Z is the gap between the FEET and the target's height. Applying that to
	// the component ORIGIN — which sits half the agent's height above the feet — never closes the
	// gap, it just ascends: a constant dir Z of +0.13 and a 63cm rise over 487cm of travel on a path
	// whose endpoints differ by 1.4cm. Height belongs to ResolveGround and to nothing else.
	const FVector PlanarDirection = FVector(PendingMoveDirection.X, PendingMoveDirection.Y, 0.0).GetSafeNormal();
	if (PlanarDirection.IsNearlyZero())
	{
		CurrentPlanarVelocity = FVector::ZeroVector;
		return;
	}

	// THE SPEED PROFILE (lead ruling A1). Mover's own integrator, no simulation.
	//
	// UMovementUtils is "a collection of stateless static BP-accessible functions" by its own
	// header, and ComputeVelocity (MovementUtils.cpp:35) is the function UWalkingMode drives via
	// UGroundMovementUtils::ComputeControlledGroundMove (WalkingMode.cpp:117). Calling it directly
	// costs no component, no liaison, no mode FSM and no tick registration — which is the whole
	// reason A1 did not need the Mover simulation back. The Mover never predicted speed; it
	// integrated it from a settings asset, every step, with this.
	//
	// PendingThrottle is where the two halves meet: on the RequestPathMove branch PathFollowing has
	// ALREADY scaled its unit direction by SpeedPct against the remaining braking distance, so
	// DesiredSpeed inside ComputeVelocity works out to MaxSpeed * throttle
	// (the DirectionalIntent branch, MovementUtils.cpp:65-69). PathFollowing owns the ramp shape,
	// Mover's integrator owns the feel, this component owns neither.
	//
	// On the RequestDirectMove fallback branch the throttle is pinned at 1, so there is no approach
	// ramp — expected, and the reason A1 selected the acceleration branch.
	FComputeVelocityParams VelocityParams;
	VelocityParams.DeltaSeconds = DeltaTime;
	VelocityParams.InitialVelocity = CurrentPlanarVelocity;
	VelocityParams.MoveDirectionIntent = PlanarDirection * FMath::Clamp(PendingThrottle, 0.0f, 1.0f);
	VelocityParams.MoveInput = VelocityParams.MoveDirectionIntent;
	VelocityParams.MoveInputType = EMoveInputType::DirectionalIntent;
	// THE APPROACH CAP LOWERS THE CEILING, NEVER RAISES IT.
	//
	// The caller drops this as it closes on an authored mark, so the agent arrives ON the mark at
	// walking-out speed instead of crossing a trigger radius at full cruise and having its velocity
	// zeroed in a single frame. Measured 2026-09-22 before this existed: a stop from 188cm/s in one
	// tick, 23cm short of the mark the director placed.
	//
	// Deceleration stays at its own (aggressive) value on purpose. The integrator only has to TRACK
	// the cap, and the cap itself is the smooth curve - so the ramp a viewer sees is the caller's
	// shape, while the integrator keeps the tight authority over speed that A5's 5cm mark tolerance
	// depends on. Softening the integrator instead would slacken every stop in the system to fix one.
	VelocityParams.MaxSpeed = GetMaxSpeedForNavMovement();
	if (ApproachSpeedLimitCmS >= 0.0f)
	{
		VelocityParams.MaxSpeed = FMath::Min(VelocityParams.MaxSpeed, ApproachSpeedLimitCmS);
	}

	// THE CORNER SPEED LIMIT, from the path still to walk: current position, then every path vertex from
	// the one being walked toward. Same function and same inputs as the trajectory predictor's forecast.
	if (const UPathFollowingComponent* PathFollow = GetOwner() ? GetOwner()->FindComponentByClass<UPathFollowingComponent>() : nullptr)
	{
		const FNavPathSharedPtr Path = PathFollow->GetPath();
		if (Path.IsValid() && Path->IsValid())
		{
			const TArray<FNavPathPoint>& Points = Path->GetPathPoints();
			TArray<FVector, TInlineAllocator<16>> Ahead;
			Ahead.Add(GetFeetLocation());
			for (int32 i = static_cast<int32>(PathFollow->GetNextPathIndex()); i < Points.Num(); ++i)
			{
				Ahead.Add(Points[i].Location);
			}

			const FCornerCap Corner = ComputeCornerSpeedCap(Ahead, GetGaitStopDecelCmS2());
			if (Corner.CapCmS < VelocityParams.MaxSpeed)
			{
				VelocityParams.MaxSpeed = Corner.CapCmS;

				// Once per corner, when it first binds: which corner, how sharp, and what it allows.
				if (!Corner.Corner.Equals(LastLoggedCorner, 1.0))
				{
					LastLoggedCorner = Corner.Corner;
					UE_LOG(LogTheatreNavDriver, Log,
						TEXT("[NavDriver] %s corner %.0fdeg in %.0fcm: braking to %.0f cm/s at it (%s, cruise %.0f, gait decel %.0f)"),
						*GetNameSafe(GetOwner()), Corner.AngleDeg, Corner.DistCm, Corner.CornerSpeedCmS,
						Corner.RadiusCm > 0.0f ? *FString::Printf(TEXT("curvature R=%.0fcm"), Corner.RadiusCm) : TEXT("angle policy"),
						GetMaxSpeedForNavMovement(), GetGaitStopDecelCmS2());
				}
			}
		}
	}

	VelocityParams.Acceleration = GetEffectiveAccelerationCmS2();
	VelocityParams.Deceleration = GetEffectiveDecelerationCmS2();
	VelocityParams.Friction = GroundFriction;
	VelocityParams.TurningBoost = TurningBoost; // see the header: zero here is the orbit bug
	VelocityParams.bUseAccelerationForVelocityMove = true;

	CurrentPlanarVelocity = UMovementUtils::ComputeVelocity(VelocityParams);

	// Re-flattened after the integrator. ComputeVelocity has no reason to introduce Z here, but
	// letting any through would reintroduce the exact class of bug the split exists to kill, and a
	// silent 0.01 leak is far more expensive to find than this line is to keep.
	CurrentPlanarVelocity.Z = 0.0;

	// Unswept on purpose. A swept move can be blocked by world geometry, and a blocked agent is
	// hard to tell in the log from one that was never asked to move. The navmesh corridor is the
	// collision authority in v1 — Recast already guaranteed the agent fits everywhere it is sent.
	UpdatedComponent->AddWorldOffset(CurrentPlanarVelocity * DeltaTime, /*bSweep=*/false);
}

void UTheatreNavDriverComponent::ResolveGround(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!UpdatedComponent.IsValid() || !World)
	{
		return;
	}

	const FVector Feet = GetFeetLocation();
	if (!FNavigationSystem::IsValidLocation(Feet))
	{
		return;
	}

	const float AgentHeight = FMath::Max(NavAgentProps.AgentHeight, 50.0f);
	const float StepHeight = FMath::Max(NavAgentProps.AgentStepHeight, 10.0f);

	const float CVarUp = CVarGroundProbeUpCm.GetValueOnGameThread();
	const float CVarDown = CVarGroundProbeDownCm.GetValueOnGameThread();

	float UpCm = CVarUp > 0.0f ? CVarUp : StepHeight;
	float DownCm = CVarDown > 0.0f ? CVarDown : AgentHeight;

	// The settle pass widens the window in BOTH directions and skips the descent rate limit, so a
	// caller that placed the actor badly is corrected in one frame. A step-height-sized window
	// starts BELOW the surface when the feet are buried and misses the ground entirely — which is
	// exactly what the 2026-09-07 spawn bug would have produced.
	const bool bSettling = bNeedsInitialGroundSettle;
	if (bSettling)
	{
		UpCm = FMath::Max(UpCm, AgentHeight * 2.0f);
		DownCm = FMath::Max(DownCm, AgentHeight * 2.0f);
	}

	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);

	FCollisionQueryParams QueryParams;
	// Complex collision, deliberately. USD-imported environment meshes carry per-poly collision and
	// several in the probe scene were flagged by the nav gather as having no usable simple
	// representation at all; a simple-collision trace would miss the terrain and the agent would
	// silently stop tracking the surface.
	QueryParams.bTraceComplex = true;
	QueryParams.AddIgnoredActor(GetOwner());

	// Characters and sibling agents are not ground. See GroundIgnoredActors' declaration for the
	// measured failure this closes; without it the settle pass puts an agent on a character's head
	// and a convergence corner puts one agent on another's.
	for (const TWeakObjectPtr<AActor>& Ignored : GroundIgnoredActors)
	{
		if (AActor* Actor = Ignored.Get())
		{
			QueryParams.AddIgnoredActor(Actor);
		}
	}
	for (const TWeakObjectPtr<UPrimitiveComponent>& Ignored : GroundIgnoredComponents)
	{
		if (UPrimitiveComponent* Component = Ignored.Get())
		{
			QueryParams.AddIgnoredComponent(Component);
		}
	}

	// Only stage geometry is ground (TheatreGround::IsStageGround). A single object-type trace stopped on editor
	// handles and the bake proxy's collider (spike S0-D), so take the first multi-hit that passes the predicate.
	FHitResult Hit;
	const bool bHit = TheatreGround::TraceStageGround(
		World,
		Hit,
		Feet + FVector(0.0, 0.0, UpCm),
		Feet - FVector(0.0, 0.0, DownCm),
		ObjectParams,
		QueryParams);

	bNeedsInitialGroundSettle = false;

	// Spike S0-D diagnostic (see CVarGroundProbeDiag). Read-only: it never changes what the probe does.
	if (CVarGroundProbeDiag.GetValueOnGameThread() != 0)
	{
		UPrimitiveComponent* HitComponent = bHit ? Hit.GetComponent() : nullptr;
		if (HitComponent != LastDiagGroundComponent.Get() || bSettling)
		{
			LastDiagGroundComponent = HitComponent;

			// Second trace: same window, first hit passing the SAME predicate as the probe (TheatreGround).
			double StageGroundZ = 0.0;
			FHitResult StageHit;
			const bool bStageHit = TheatreGround::TraceStageGround(
				World,
				StageHit,
				Feet + FVector(0.0, 0.0, UpCm),
				Feet - FVector(0.0, 0.0, DownCm),
				ObjectParams,
				QueryParams);
			if (bStageHit)
			{
				StageGroundZ = StageHit.ImpactPoint.Z;
			}

			const bool bHitIsStage = bHit && TheatreGround::IsStageGround(Hit);
			UE_LOG(LogTheatreNavDriver, Warning,
				TEXT("[S0-D] %s owner=%s feet=%s  probeHit=%s actor=%s component=%s (%s) hitZ=%.2f  stageGroundZ=%s  delta=%s%s"),
				bSettling ? TEXT("SETTLE") : TEXT("change"),
				*GetNameSafe(GetOwner()),
				*Feet.ToCompactString(),
				bHit ? TEXT("yes") : TEXT("no"),
				*GetNameSafe(bHit ? Hit.GetActor() : nullptr),
				*GetNameSafe(HitComponent),
				HitComponent ? *HitComponent->GetClass()->GetName() : TEXT("none"),
				bHit ? Hit.ImpactPoint.Z : 0.0,
				bStageHit ? *FString::Printf(TEXT("%.2f"), StageGroundZ) : TEXT("none"),
				(bHit && bStageHit) ? *FString::Printf(TEXT("%+.2fcm"), Hit.ImpactPoint.Z - StageGroundZ) : TEXT("n/a"),
				(bHit && !bHitIsStage) ? TEXT("  <-- NOT STAGE GEOMETRY") : TEXT(""));
		}
	}

	if (!bHit)
	{
		const bool bFirstMiss = (GroundMissCount == 0);
		bHasGround = false;
		++GroundMissCount;

		// The first miss is logged unconditionally and at Warning. It is the single most
		// informative line this component can emit: it means the world under the agent has no
		// queryable collision, so the driver is holding its Z and every subsequent height is
		// whatever the caller happened to spawn it at. That failure is otherwise invisible on flat
		// ground and only shows up as an actor sinking into a hill three shots later.
		if (bFirstMiss)
		{
			UE_LOG(LogTheatreNavDriver, Warning,
				TEXT("[NavDriver] GROUND QUERY MISSED at feet=%s (probe +%.0f/-%.0f cm). No collision "
					 "beneath the agent — holding Z. If this repeats, the environment has no queryable "
					 "collision and height is whatever the spawn set, not the surface."),
				*Feet.ToCompactString(), UpCm, DownCm);
		}
		return;
	}

	const bool bFirstHit = (GroundHitCount == 0);
	bHasGround = true;
	++GroundHitCount;
	CurrentGroundLocation = Hit.ImpactPoint;
	CurrentGroundNormal = Hit.ImpactNormal;

	double Correction = Hit.ImpactPoint.Z - Feet.Z;

	// EaseUpOntoGround (route-baker/9): a root handed back under the ground rises at most GroundRiseLimitCmPerTick per tick for the
	// eased ticks instead of popping up at once. Counted once per resolve that reaches the ground, whatever the correction's sign.
	// REVIEW FIX (2026-10-14): only the BURIED depth is eased. The first GroundRiseEasedLeftCm of upward correction is limited per tick;
	// anything above it (a real step / ramp rising under the landing) is applied at once, as without the ease - before, every upward
	// correction during the eased ticks was capped, so a rise at the landing was slowed and then popped. The buried part is never more
	// than this tick's correction (ground that dropped away under the feet shrinks it), and shrinks by what was applied.
	if (GroundRiseTicksLeft > 0 && !bSettling)
	{
		--GroundRiseTicksLeft;
		const double Buried = FMath::Clamp(Correction, 0.0, GroundRiseEasedLeftCm);
		const double EasedNow = FMath::Min(Buried, GroundRiseLimitCmPerTick);
		GroundRiseEasedLeftCm = Buried - EasedNow;
		if (Correction > 0.0)
		{
			Correction = EasedNow + (Correction - Buried); // the eased share of the buried depth + every cm of rise beyond it
		}
		if (GroundRiseTicksLeft == 0)
		{
			GroundRiseEasedLeftCm = 0.0;
		}
	}

	// Downward only. See the CVar note: upward is "you are below the floor" and is fixed at once.
	if (Correction < 0.0 && !bSettling)
	{
		const double MaxDropThisFrame = static_cast<double>(CVarGroundSnapDownRateCmS.GetValueOnGameThread()) * DeltaTime;
		Correction = FMath::Max(Correction, -MaxDropThisFrame);
	}

	if (!FMath::IsNearlyZero(Correction))
	{
		UpdatedComponent->AddWorldOffset(FVector(0.0, 0.0, Correction), /*bSweep=*/false);
	}

	// The first hit is logged unconditionally too, with the correction it had to apply. A large
	// first correction is the signature of a caller placing the actor at the wrong height — which
	// is precisely how the 2026-09-07 harness spawn bug presented, and it took a full run and a
	// hand-computed feet-vs-origin comparison to spot. One line now instead.
	if (bFirstHit)
	{
		UE_LOG(LogTheatreNavDriver, Log,
			TEXT("[NavDriver] Ground acquired. feet=%s  ground=%s  normal=%s  first correction=%+.1fcm%s"),
			*Feet.ToCompactString(), *CurrentGroundLocation.ToCompactString(), *CurrentGroundNormal.ToCompactString(),
			Correction,
			FMath::Abs(Correction) > 10.0 ? TEXT("  <-- LARGE: the caller spawned this actor at the wrong height") : TEXT(""));
		if (FMath::Abs(Correction) > 10.0)
		{
			// A large first correction is not always a bad spawn: the trace may have hit something standing on
			// the spot (another character, a prop). Name it so the two cases are told apart from one log line.
			UE_LOG(LogTheatreNavDriver, Warning, TEXT("[NavDriver]   first ground hit was actor %s, component %s (%s)"),
				*GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()),
				Hit.GetComponent() ? *Hit.GetComponent()->GetClass()->GetName() : TEXT("none"));
		}
	}
}

void UTheatreNavDriverComponent::UpdateOrientation(float DeltaTime)
{
	if (!bOrientRotationToMovement || DeltaTime <= 0.0f || !UpdatedComponent.IsValid()
		|| CurrentPlanarVelocity.IsNearlyZero())
	{
		CurrentAngularVelocityDegrees = FVector::ZeroVector;
		return;
	}

	const FRotator CurrentRotation = UpdatedComponent->GetComponentRotation();

	// YAW ONLY, AND EXPLICITLY SO.
	//
	// CurrentPlanarVelocity is already flattened, so ToOrientationRotator gives zero pitch and
	// roll anyway — but pinning them here is load-bearing rather than defensive. GetFeetLocation
	// derives feet from UpdatedComponent->Bounds.BoxExtent.Z, and a box rotated in pitch or roll
	// grows its axis-aligned Z extent. That would move the feet WITHOUT the actor moving, which
	// would feed a phantom correction into the ground query and a phantom offset into every reach
	// test. Constraining rotation to yaw keeps the feet formula honest by construction.
	FRotator DesiredRotation = CurrentPlanarVelocity.GetSafeNormal().ToOrientationRotator();
	DesiredRotation.Pitch = 0.0f;
	DesiredRotation.Roll = 0.0f;
	// Doc 103 (turn on arrival): the body faces travel + the bake's offset. Guarded, not added unconditionally: at 0 the rotator is
	// left bit-for-bit as before (the GenAnim gate).
	if (FacingOffsetFromTravelDeg != 0.0f)
	{
		DesiredRotation.Yaw = FRotator::NormalizeAxis(DesiredRotation.Yaw + FacingOffsetFromTravelDeg);
	}

	// Published for the animation layer. Taken from the DESIRED rotation, not the current one - the
	// gap between the two is exactly what a turn looks like, and collapsing them would hide it.
	CurrentOrientationIntent = DesiredRotation;

	// Mover's own turn limiter, with Mover's own default rate (FGroundMoveParams::TurningRate =
	// 500, GroundMovementUtils.h). Same argument as A1's reuse of ComputeVelocity: the GAS turn
	// animations were authored against these numbers, so matching them is free fidelity.
	//
	// ComputeAngularVelocityDegrees, NOT the FRotator ComputeAngularVelocity, WHICH IS DEPRECATED
	// (UE_DEPRECATED(5.7), "Rotator is no longer used for angular velocity" - MovementUtils.h:283)
	// and is a hard compile error next release, not a warning. The WorldToGravity argument is gone
	// with it, which costs nothing: this call passed FQuat::Identity because Theatre's proxy is
	// Z-up only, per ADR 32's world axis work.
	//
	// THE SWAP IS BEHAVIOUR-PRESERVING HERE, AND ONLY HERE, FOR A REASON WORTH WRITING DOWN. The two
	// functions clamp differently - the deprecated one per Euler COMPONENT, this one on vector
	// MAGNITUDE - and that distinction was already load-bearing enough to be documented at the
	// publish call below. It does not bite in this function because the rotation is yaw-only by
	// construction: DesiredRotation has pitch and roll pinned to zero above, and NewRotation has
	// them pinned again below. With exactly one non-zero component, per-component and magnitude
	// clamping are the same clamp. Anything that ever lets pitch or roll through here changes that,
	// and the turn limit would then behave differently than it did before this edit.
	const FVector AngularVelocityDegrees = UMovementUtils::ComputeAngularVelocityDegrees(
		CurrentRotation, DesiredRotation, DeltaTime, TurningRateDegS);

	if (AngularVelocityDegrees.IsNearlyZero())
	{
		CurrentAngularVelocityDegrees = FVector::ZeroVector;
		return;
	}

	// Z is the yaw term of a ROTATION VECTOR (axis * angle), which is the convention this whole
	// component publishes in - see the note at the publish call below, and GetYawRateDegS which
	// reads the same slot. For a yaw-only rotation that term is the yaw rate in deg/s directly.
	FRotator NewRotation = CurrentRotation;
	NewRotation.Yaw += AngularVelocityDegrees.Z * DeltaTime;
	NewRotation.Pitch = 0.0f;
	NewRotation.Roll = 0.0f;
	UpdatedComponent->SetWorldRotation(NewRotation);

	// PUBLISHED FROM WHAT WE ACTUALLY DID, AND VIA THE ENGINE'S OWN CONVERSION. Both halves of
	// that matter.
	//
	// Convention first: an FRotator's Euler() is (Roll, Pitch, Yaw), but the engine's angular
	// velocity convention is a ROTATION VECTOR — axis * angle — as
	// UMovementUtils::ComputeAngularVelocityDegrees shows by construction
	// (MovementUtils.cpp:615-617: Diff.ToRotationVector() scaled to degrees). For a pure yaw turn
	// the two agree in the Z slot and diverge everywhere else, so hand-converting would have been
	// plausible-looking and wrong the moment anything but yaw appeared. Let the engine convert.
	//
	// And measured, not intended: derived from CurrentRotation -> NewRotation, the rotation that
	// was actually applied, with the turn limit passed as -1 so it is NOT clamped a second time.
	// ComputeAngularVelocity clamps per Euler component while ComputeAngularVelocityDegrees clamps
	// vector magnitude; re-clamping here would report a value the actor never turned at. Same
	// principle as CurrentVelocity being measured from displacement.
	CurrentAngularVelocityDegrees = UMovementUtils::ComputeAngularVelocityDegrees(
		CurrentRotation, NewRotation, DeltaTime, /*TurningRateLimit=*/ -1.0f);
}

FQuat UTheatreNavDriverComponent::GetFacingQuat() const
{
	return UpdatedComponent.IsValid() ? UpdatedComponent->GetComponentQuat() : FQuat::Identity;
}

UTheatreTrajectoryPredictor* UTheatreNavDriverComponent::GetTrajectoryPredictor()
{
	// Created on first request rather than in BeginPlay or the constructor. One creation site, no
	// ordering dependency: the ABP may ask for this before or after the actor begins play
	// depending on how the payload's graph is wired, and a null return there would present as
	// "motion matching produces no trajectory" with nothing in the log to say why.
	if (!TrajectoryPredictor)
	{
		TrajectoryPredictor = NewObject<UTheatreTrajectoryPredictor>(this, TEXT("TrajectoryPredictor"));
		TrajectoryPredictor->Setup(this);
	}

	return TrajectoryPredictor;
}

void UTheatreNavDriverComponent::RequestDirectMove(const FVector& MoveVelocity, bool bForceMaxSpeed)
{
	// MAGNITUDE DISCARDED HERE, DELIBERATELY, and so is Z. See the header. MoveVelocity is
	// (CurrentTarget - FeetLocation)/DeltaTime: its magnitude is unbounded and its Z is a
	// feet-relative height error that must not be consumed as motion.
	PendingMoveDirection = MoveVelocity.GetSafeNormal();
	PendingThrottle = 1.0f;
	LastRequestFrame = GFrameCounter;

	const bool bFirst = !bHasEverBeenDriven;
	bHasEverBeenDriven = true;
	++DirectMoveCallCount;

	// The first call is THE P1 answer and is logged unconditionally, outside the throttle and
	// outside the CVar — losing it to either would waste the build.
	if (bFirst)
	{
		UE_LOG(LogTheatreNavDriver, Log,
			TEXT("[NavDriver] *** P1 ANSWERED: PathFollowing REACHED the driver. *** "
				 "First RequestDirectMove: raw=%s (|v|=%.1f, discarded), dir=%s"),
			*MoveVelocity.ToCompactString(), MoveVelocity.Size(), *PendingMoveDirection.ToCompactString());
		return;
	}

	if (CVarNavDriverTrace.GetValueOnGameThread() != 0)
	{
		static double LastLogSeconds = 0.0;
		const double NowSeconds = FPlatformTime::Seconds();
		if (NowSeconds - LastLogSeconds >= 1.0)
		{
			LastLogSeconds = NowSeconds;

			// Both directions are printed. Printing only the raw 3D direction is what made the
			// 63cm climb easy to miss: dir Z sat at a constant +0.13 all run and read as noise.
			const FVector PlanarDirection = FVector(PendingMoveDirection.X, PendingMoveDirection.Y, 0.0).GetSafeNormal();
			UE_LOG(LogTheatreNavDriver, Log,
				TEXT("[NavDriver] RequestDirectMove #%d  raw=%s (|v|=%.1f, discarded)  dir=%s  planar=%s  "
					 "forceMax=%d  feet=%s  ground=%s"),
				DirectMoveCallCount, *MoveVelocity.ToCompactString(), MoveVelocity.Size(),
				*PendingMoveDirection.ToCompactString(), *PlanarDirection.ToCompactString(),
				bForceMaxSpeed ? 1 : 0,
				*GetFeetLocation().ToCompactString(),
				bHasGround ? *CurrentGroundLocation.ToCompactString() : TEXT("NONE"));
		}
	}
}

void UTheatreNavDriverComponent::RequestPathMove(const FVector& MoveInput)
{
	// Only reachable if bUseAccelerationForPaths is flipped true. Implemented rather than left
	// empty so that flipping it is a behaviour change, not a silent dead end. Here the magnitude
	// IS meaningful — FollowPathSegment scales the unit input down by SpeedPct while decelerating
	// (PathFollowingComponent.cpp:1143) — so it is kept as a throttle.
	PendingMoveDirection = MoveInput.GetSafeNormal();
	PendingThrottle = FMath::Clamp(static_cast<float>(MoveInput.Size()), 0.0f, 1.0f);
	LastRequestFrame = GFrameCounter;

	const bool bFirst = !bHasEverBeenDriven;
	bHasEverBeenDriven = true;
	++PathMoveCallCount;

	if (bFirst)
	{
		UE_LOG(LogTheatreNavDriver, Log,
			TEXT("[NavDriver] *** DRIVEN via RequestPathMove (acceleration branch, ruling A1). *** "
				 "First call: input=%s, throttle=%.2f"),
			*MoveInput.ToCompactString(), PendingThrottle);
		return;
	}

	// This is the hot path as of A1, so it carries the trace.
	//
	// THE RATE LIMIT USED TO EAT THE ONLY FRAMES THAT MATTER. PathFollowing only scales the throttle
	// below 1.0 inside the braking distance (PathFollowingComponent.cpp:1136-1146), and that window
	// is v^2/2a — at a 200cm/s cruise and Mover's 4000cm/s^2 default it is FIVE CENTIMETRES, about
	// 1.5 frames, roughly 25ms out of a 2.4s run. A 1Hz trace has essentially no chance of sampling
	// it, so the 2026-09-07 run reported "throttle stuck at 1.00" and that was an artefact of the
	// instrument, not a finding about the ramp.
	//
	// So: ANY frame where the throttle is off full is logged unconditionally, outside the rate
	// limit. Those frames are the deceleration, they are few by construction, and they are the
	// entire evidence for whether the ramp engages. Speed lagging throttle is CORRECT — that is the
	// accel/friction integration, not a fault.
	const bool bThrottleIsRamping = PendingThrottle < 0.999f;

	if (CVarNavDriverTrace.GetValueOnGameThread() != 0)
	{
		static double LastLogSeconds = 0.0;
		const double NowSeconds = FPlatformTime::Seconds();
		if (bThrottleIsRamping || NowSeconds - LastLogSeconds >= 1.0)
		{
			LastLogSeconds = NowSeconds;
			UE_LOG(LogTheatreNavDriver, Log,
				TEXT("[NavDriver] RequestPathMove #%d  throttle=%.3f%s  speed=%.1f/%.1f cm/s  "
					 "brakeDist=%.1fcm  accel=%.0f  decel=%.0f  feet=%s"),
				PathMoveCallCount, PendingThrottle,
				bThrottleIsRamping ? TEXT(" <-- RAMPING") : TEXT(""),
				CurrentPlanarVelocity.Size(), GetMaxSpeedForNavMovement(),
				GetPathFollowingBrakingDistance(GetMaxSpeedForNavMovement()),
				GetEffectiveAccelerationCmS2(), GetEffectiveDecelerationCmS2(),
				*GetFeetLocation().ToCompactString());
		}
	}
}

void UTheatreNavDriverComponent::StopMovementImmediately()
{
	PendingMoveDirection = FVector::ZeroVector;
	PendingThrottle = 0.0f;
	CurrentVelocity = FVector::ZeroVector;

	// The carried profile state has to go too, or the next move resumes at the old cruise speed
	// with no acceleration ramp — which would look like a teleport out of a standing start.
	CurrentPlanarVelocity = FVector::ZeroVector;
	CurrentAngularVelocityDegrees = FVector::ZeroVector;

	UE_LOG(LogTheatreNavDriver, Log, TEXT("[NavDriver] StopMovementImmediately at feet=%s"),
		*GetFeetLocation().ToCompactString());

	// Mirrors UNavMoverComponent, which overrides this specifically to also abort the active
	// path request (NavMoverComponent.h:126). Without it a stop leaves PathFollowing believing
	// it is still moving.
	StopActiveMovement();
}

void UTheatreNavDriverComponent::ResetMoveState()
{
	MovementState = NavAgentProps;
}

void UTheatreNavDriverComponent::SetPathFollowingAgent(IPathFollowingAgentInterface* InPathFollowingAgent)
{
	PathFollowingAgent = InPathFollowingAgent;

	// Unconditional, and earlier than any Request* call. UPathFollowingComponent::SetMovementComponent
	// calls this the moment it resolves the interface (PathFollowingComponent.cpp:706), so this line
	// separates "PathFollowing never found the driver" from "PathFollowing found it but never drove
	// it" — two failures that look identical if you only watch for movement.
	UE_LOG(LogTheatreNavDriver, Log, TEXT("[NavDriver] SetPathFollowingAgent(%s) — PathFollowing has BOUND to this driver."),
		InPathFollowingAgent ? TEXT("valid") : TEXT("null"));
}

IPathFollowingAgentInterface* UTheatreNavDriverComponent::GetPathFollowingAgent()
{
	return PathFollowingAgent.Get();
}

const IPathFollowingAgentInterface* UTheatreNavDriverComponent::GetPathFollowingAgent() const
{
	return PathFollowingAgent.Get();
}

FVector UTheatreNavDriverComponent::GetLocation() const
{
	return UpdatedComponent.IsValid() ? UpdatedComponent->GetComponentLocation() : FVector(FLT_MAX);
}

FVector UTheatreNavDriverComponent::GetFeetLocation() const
{
	if (!UpdatedComponent.IsValid())
	{
		return FNavigationSystem::InvalidLocation;
	}

	// Same formula as ATheatreActor::GetNavAgentLocation, and as UNavMoverComponent::GetFeetLocation
	// before it (NavMoverComponent.cpp:137-148). All of them MUST agree: PathFollowing reads feet
	// from here for target/goal tests and block sampling, while the nav system reads the actor's. A
	// divergence shows up as an agent that never reaches a goal it is standing on.
	return UpdatedComponent->GetComponentLocation() - FVector(0.0, 0.0, UpdatedComponent->Bounds.BoxExtent.Z);
}

FBasedPosition UTheatreNavDriverComponent::GetFeetLocationBased() const
{
	// No dynamic movement bases in v1 — the proxy walks on static navmesh. Absolute position
	// with a null base is the correct answer here, not a stub.
	FBasedPosition BasedPosition;
	BasedPosition.Set(nullptr, GetFeetLocation());
	return BasedPosition;
}

FVector UTheatreNavDriverComponent::GetForwardVector() const
{
	return UpdatedComponent.IsValid() ? UpdatedComponent->GetForwardVector() : FVector::ForwardVector;
}

void UTheatreNavDriverComponent::GetSimpleCollisionCylinder(float& CollisionRadius, float& CollisionHalfHeight) const
{
	// NOTE: this feeds the acceptance test via HasReachedInternal's
	// Max(RadiusThreshold, GoalRadius + AgentRadius * 1.1). On the 2026-09-07 run the box collider
	// yielded ~48cm here, which swallowed the requested 5cm acceptance radius whole. Open lead
	// decision — see ATheatreActor::GetMoveGoalReachTest.
	if (const AActor* Owner = GetOwner())
	{
		Owner->GetSimpleCollisionCylinder(CollisionRadius, CollisionHalfHeight);
		return;
	}

	CollisionRadius = 0.0f;
	CollisionHalfHeight = 0.0f;
}

FVector UTheatreNavDriverComponent::GetSimpleCollisionCylinderExtent() const
{
	const AActor* Owner = GetOwner();
	return Owner ? Owner->GetSimpleCollisionCylinderExtent() : FVector::ZeroVector;
}

TObjectPtr<UObject> UTheatreNavDriverComponent::GetUpdatedObject() const
{
	return TObjectPtr<UObject>(UpdatedComponent.Get());
}

void UTheatreNavDriverComponent::UpdateNavAgent(const UObject& ObjectToUpdateFrom)
{
	// Intentionally a no-op while bUpdateNavAgentWithOwnersCollision is false, which the
	// constructor forces. Deriving the agent from the owner's collision cylinder would overwrite
	// the radius/height the navmesh was built with, and the mismatch presents as wall-clipping or
	// an unexplained path refusal — attributed to the nav solve, not to this line. If this ever
	// needs to do work, the agent CVars must be re-applied after it.
	if (!NavMovementProperties.bUpdateNavAgentWithOwnersCollision)
	{
		return;
	}

	float BoundRadius = 0.0f;
	float BoundHalfHeight = 0.0f;
	if (const AActor* ActorToUpdateFrom = Cast<AActor>(&ObjectToUpdateFrom))
	{
		ActorToUpdateFrom->GetSimpleCollisionCylinder(BoundRadius, BoundHalfHeight);
		NavAgentProps.AgentRadius = BoundRadius;
		NavAgentProps.AgentHeight = BoundHalfHeight * 2.0f;
	}
}

// =====================================================================================
// Authored standing actions.
//
// WHY THE PATH FOLLOWER IS NOT TOLD ANYTHING. UPathFollowingComponent advances its segment on the
// agent's POSITION, so an agent that does not move does not advance and the hold needs no
// cooperation from it. That is the whole reason this lives in the driver rather than in a custom
// follower: suppressing motion IS the pause.
//
// THE ONE EXCEPTION IS BLOCK DETECTION, AND IT WOULD HAVE BITTEN SILENTLY. UPathFollowingComponent
// enables it by default and samples every BlockDetectionInterval; an agent that has not moved far
// enough across the sample window is declared blocked and the move is ABORTED with
// EPathFollowingResult::Blocked. A three-second authored hold is a textbook trigger. The failure
// would have surfaced as "the drive aborts partway on some characters" - a nav-looking symptom,
// three layers from its cause.
// =====================================================================================

void UTheatreNavDriverComponent::BeginStandingAction(
	const FTheatreNavAction& InAction, const FVector& InTravelDirection)
{
	if (!UpdatedComponent.IsValid())
	{
		return;
	}

	StandingAction = InAction;
	StandingHoldRemainingSec = FMath::Max(0.0f, InAction.HoldSeconds);
	StandingTurnTotalDeg = 0.0f;
	StandingTurnDurationSec = 0.0f;
	bStandingTurnPending = false;

	const float CurrentYawDeg = static_cast<float>(UpdatedComponent->GetComponentRotation().Yaw);

	// Resolve the target yaw. KeepTravelDirection resolves to no turn at all rather than to the
	// current yaw, so that a hold authored on its own does not publish a zero-length turn the
	// animation graph would still have to branch on.
	bool bWantsTurn = false;
	float TargetYawDeg = CurrentYawDeg;

	switch (InAction.Facing)
	{
	case ETheatreNavFacing::UseMarkArrow:
		TargetYawDeg = InAction.FacingYawDeg;
		bWantsTurn = true;
		break;

	case ETheatreNavFacing::RelativeDelta:
	{
		// Relative to the direction of TRAVEL, not to the actor's current yaw. Those differ by
		// whatever the rate limiter has not caught up on yet, and a director who says "turn 90 left
		// at this mark" means 90 degrees off the way the character was walking - not 90 degrees off
		// a facing that happened to still be mid-correction when it arrived.
		const FVector Direction = InTravelDirection.GetSafeNormal2D();
		const float BaseYawDeg = Direction.IsNearlyZero()
			? CurrentYawDeg
			: static_cast<float>(Direction.ToOrientationRotator().Yaw);

		TargetYawDeg = BaseYawDeg + InAction.TurnDeltaDeg;
		bWantsTurn = true;
		break;
	}

	case ETheatreNavFacing::KeepTravelDirection:
	default:
		break;
	}

	if (bWantsTurn)
	{
		// SIGNED and wrapped to (-180, 180]. FindDeltaAngleDegrees does the wrap; doing it by hand
		// is how a 350 degree spin gets authored by accident in place of a 10 degree correction.
		StandingTurnTotalDeg = FMath::FindDeltaAngleDegrees(CurrentYawDeg, TargetYawDeg);
		StandingTargetYawDeg = TargetYawDeg;

		// Below a degree there is nothing to watch and the animation would be a pop. Treat it as no
		// turn rather than as a very short one.
		//
		// AND SAY SO. Measured 2026-09-22: an authored `arrow 180` on a character that arrived facing
		// 178.8 degrees was discarded here, and because the trace log sits at the BOTTOM of this
		// function the whole action vanished without a single line - while the drive still reported
		// "goal action complete". An authored instruction silently doing nothing, with a log that
		// reads like it worked, is the exact failure mode the rest of this feature is built to refuse.
		if (FMath::Abs(StandingTurnTotalDeg) < 1.0f)
		{
			UE_LOG(LogTheatreNavDriver, Log,
				TEXT("[NavDriver] authored turn DISCARDED: %.2fdeg is below the 1.0deg floor (already "
					 "facing %.1fdeg, wanted %.1fdeg). The hold, if any, still runs."),
				StandingTurnTotalDeg, CurrentYawDeg, TargetYawDeg);

			bWantsTurn = false;
			StandingTurnTotalDeg = 0.0f;
		}
		else
		{
			StandingTurnDurationSec =
				FMath::Abs(StandingTurnTotalDeg) / FMath::Max(1.0f, StandingTurnRateDegS);
		}
	}

	if (!bWantsTurn && StandingHoldRemainingSec <= 0.0f)
	{
		StandingPhase = ETheatreStandingPhase::None;
		return;
	}

	// Ordering. Both read completely differently on camera and neither is more correct, so it is the
	// author's call and not a house rule - see FTheatreNavAction::bTurnBeforeHold.
	if (bWantsTurn && (InAction.bTurnBeforeHold || StandingHoldRemainingSec <= 0.0f))
	{
		StandingPhase = ETheatreStandingPhase::Turn;
	}
	else
	{
		StandingPhase = ETheatreStandingPhase::Hold;
		bStandingTurnPending = bWantsTurn;
	}

	// Stop dead. Carrying velocity into a hold would drift the character off the mark for as long as
	// the ramp took to bleed out, which is exactly the error the mark acceptance measures.
	//
	// By the time this runs the approach cap has already brought the speed near zero, so this is now
	// a rounding-off rather than the hard stop it used to be. It stays because the cap is advisory -
	// a mark reached from a standing start, or one the ramp had no room to act on, must still not
	// carry velocity into the hold.
	//
	// UNLESS THE CHARACTER IS STILL GLIDING ONTO THE MARK. Then velocity and the stop point are kept
	// and TickSettleToStop finishes the ramp before the action's own timer starts - stopping dead here
	// is exactly the one-frame stop from ~58cm/s that read as a warp at the goal.
	ClearApproachSpeedLimit();
	if (!IsWithinSettleRange())
	{
		ClearApproachStop();
		CurrentPlanarVelocity = FVector::ZeroVector;
	}
	PendingMoveDirection = FVector::ZeroVector;
	PendingThrottle = 0.0f;

	if (!bSuppressedBlockDetection)
	{
		if (const AActor* Owner = GetOwner())
		{
			if (UPathFollowingComponent* PathFollow = Owner->FindComponentByClass<UPathFollowingComponent>())
			{
				PathFollow->SetBlockDetectionState(false);
				bSuppressedBlockDetection = true;
			}
		}
	}

	if (CVarNavDriverTrace.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogTheatreNavDriver, Log,
			TEXT("[NavDriver] STANDING ACTION begin  hold=%.2fs  turn=%+.1fdeg over %.2fs  order=%s"),
			StandingHoldRemainingSec, StandingTurnTotalDeg, StandingTurnDurationSec,
			InAction.bTurnBeforeHold ? TEXT("turn-then-hold") : TEXT("hold-then-turn"));
	}
}

bool UTheatreNavDriverComponent::TickStandingAction(float DeltaTime)
{
	if (StandingPhase == ETheatreStandingPhase::None)
	{
		return false;
	}

	if (!UpdatedComponent.IsValid() || DeltaTime <= 0.0f)
	{
		return true;
	}

	// The agent is standing on its mark, by definition, for every phase of this.
	CurrentPlanarVelocity = FVector::ZeroVector;
	PendingMoveDirection = FVector::ZeroVector;
	PendingThrottle = 0.0f;
	CurrentAngularVelocityDegrees = FVector::ZeroVector;

	if (StandingPhase == ETheatreStandingPhase::Hold)
	{
		StandingHoldRemainingSec -= DeltaTime;
		if (StandingHoldRemainingSec > 0.0f)
		{
			return true;
		}

		StandingHoldRemainingSec = 0.0f;
		StandingPhase = bStandingTurnPending
			? ETheatreStandingPhase::Turn
			: ETheatreStandingPhase::None;
		bStandingTurnPending = false;

		if (StandingPhase == ETheatreStandingPhase::None)
		{
			RestoreBlockDetection();
		}
		return true;
	}

	// ---- Turn -------------------------------------------------------------------------------
	const FRotator CurrentRotation = UpdatedComponent->GetComponentRotation();
	const float RemainingDeg = FMath::FindDeltaAngleDegrees(
		static_cast<float>(CurrentRotation.Yaw), StandingTargetYawDeg);

	// During an authored turn the intent is the AUTHORED yaw, not the direction of travel - there is
	// no direction of travel. This is the case that makes GetOrientationIntent worth publishing at
	// all: velocity is zero here and facing is changing fast.
	CurrentOrientationIntent = FRotator(0.0f, StandingTargetYawDeg, 0.0f);

	const float StepDeg = StandingTurnRateDegS * DeltaTime;

	if (FMath::Abs(RemainingDeg) <= StepDeg)
	{
		// LAND EXACTLY ON THE AUTHORED YAW. Stepping by the rate and stopping "close enough" leaves a
		// residual of up to one frame of rotation, and the next path segment then starts from a
		// facing nobody authored. Snap the last fraction of a degree.
		FRotator Final = CurrentRotation;
		Final.Yaw = StandingTargetYawDeg;
		Final.Pitch = 0.0f;
		Final.Roll = 0.0f;
		UpdatedComponent->SetWorldRotation(Final);

		CurrentAngularVelocityDegrees = FVector(0.0, 0.0, RemainingDeg / DeltaTime);

		// Any hold budget still unspent belongs AFTER the turn - that is the turn-then-hold ordering,
		// and it is the only way budget can survive to this point. In the hold-then-turn ordering the
		// hold already ran itself down to zero before the turn started, so this reads false there
		// without needing to consult bTurnBeforeHold a second time.
		bStandingTurnPending = false;

		if (StandingHoldRemainingSec > 0.0f)
		{
			StandingPhase = ETheatreStandingPhase::Hold;
		}
		else
		{
			StandingPhase = ETheatreStandingPhase::None;
			RestoreBlockDetection();
		}
		return true;
	}

	const float SignedStep = FMath::Sign(RemainingDeg) * StepDeg;

	FRotator NewRotation = CurrentRotation;
	NewRotation.Yaw += SignedStep;
	NewRotation.Pitch = 0.0f;
	NewRotation.Roll = 0.0f;
	UpdatedComponent->SetWorldRotation(NewRotation);

	// Published from what we actually did, same rule as UpdateOrientation.
	CurrentAngularVelocityDegrees = FVector(0.0, 0.0, SignedStep / DeltaTime);
	return true;
}

void UTheatreNavDriverComponent::RestoreBlockDetection()
{
	if (!bSuppressedBlockDetection)
	{
		return;
	}

	if (const AActor* Owner = GetOwner())
	{
		if (UPathFollowingComponent* PathFollow = Owner->FindComponentByClass<UPathFollowingComponent>())
		{
			PathFollow->SetBlockDetectionState(true);
		}
	}

	bSuppressedBlockDetection = false;
}

FVector UTheatreNavDriverComponent::GetInputAcceleration() const
{
	// Intent, not outcome - see the header note. PendingMoveDirection is a unit vector whose
	// magnitude was already discarded on arrival, so the scale has to come from the effective
	// acceleration rather than from the request.
	//
	// ZERO WHENEVER THE DRIVER WILL NOT ACT ON THE REQUEST, which is the same two cases
	// ApplyPlanarMotion refuses it in. PendingMoveDirection is not cleared by either: PathFollowing
	// keeps calling RequestPathMove through a hold (the path is still active - it has to be, the
	// character resumes it), and after the path ends the last request simply goes stale. Reporting
	// intent in either state told the ABP "wants to walk" while velocity was zero, and it played a
	// walk cycle on the spot. Measured 2026-09-23: agent [0] walked in place through its 2s start hold.
	//
	// A HELD intent (SetHeldInputDirection) wins over both: it is set only while a traversal clip owns the root and the route goes on
	// from it, which is exactly when the request is stale and the intent is still real.
	if (!HeldInputDirection.IsZero())
	{
		return HeldInputDirection * GetEffectiveAccelerationCmS2();
	}
	if (IsPerformingStandingAction())
	{
		return FVector::ZeroVector;
	}

	const uint64 Now = GFrameCounter;
	const bool bRequestIsFresh = bHasEverBeenDriven && (Now >= LastRequestFrame) && ((Now - LastRequestFrame) <= 1);
	if (!bRequestIsFresh)
	{
		return FVector::ZeroVector;
	}

	const FVector Planar = FVector(PendingMoveDirection.X, PendingMoveDirection.Y, 0.0).GetSafeNormal();
	if (Planar.IsNearlyZero())
	{
		return FVector::ZeroVector;
	}

	return Planar * GetEffectiveAccelerationCmS2() * FMath::Clamp(PendingThrottle, 0.0f, 1.0f);
}

void UTheatreNavDriverComponent::SetHeldInputDirection(const FVector& Direction)
{
	ensure(IsInGameThread());
	HeldInputDirection = FVector(Direction.X, Direction.Y, 0.0).GetSafeNormal();
}

void UTheatreNavDriverComponent::SeedPlanarVelocity(const FVector& Velocity)
{
	ensure(IsInGameThread());
	CurrentPlanarVelocity = FVector(Velocity.X, Velocity.Y, 0.0);
	CurrentVelocity = CurrentPlanarVelocity;
	GroundSpeedCmS = static_cast<float>(CurrentPlanarVelocity.Size2D());
	UE_LOG(LogTheatreNavDriver, Log, TEXT("[NavDriver] SeedPlanarVelocity %.1f cm/s toward %s at feet=%s"),
		GroundSpeedCmS, *CurrentPlanarVelocity.GetSafeNormal2D().ToCompactString(), *GetFeetLocation().ToCompactString());
}

void UTheatreNavDriverComponent::EaseUpOntoGround(double DepthCm, int32 Ticks)
{
	ensure(IsInGameThread());
	if (Ticks <= 0 || !(DepthCm > 0.0))
	{
		GroundRiseLimitCmPerTick = 0.0;
		GroundRiseTicksLeft = 0;
		GroundRiseEasedLeftCm = 0.0;
		return;
	}
	GroundRiseLimitCmPerTick = DepthCm / static_cast<double>(Ticks);
	GroundRiseTicksLeft = Ticks;
	GroundRiseEasedLeftCm = DepthCm; // review fix 2026-10-14: only this much of the rise is eased (ResolveGround)
}

UTheatreNavDriverComponent::FCornerCap UTheatreNavDriverComponent::ComputeCornerSpeedCap(
	TConstArrayView<FVector> PolylineAhead, float InDecelCmS2)
{
	FCornerCap Result;
	if (CVarCornerEnable.GetValueOnAnyThread() == 0 || PolylineAhead.Num() < 3)
	{
		return Result;
	}

	const float MinAngleDeg = CVarCornerMinAngleDeg.GetValueOnAnyThread();
	const float Scale = FMath::Max(0.01f, CVarCornerSpeedScale.GetValueOnAnyThread());
	const double Decel = FMath::Max(1.0, static_cast<double>(InDecelCmS2));

	// Far enough to brake from any gait: v^2/2a from a 1000 cm/s ceiling at the gentlest measured stop
	// (~56) would be ~90m, which nothing needs; 30m covers a sprint (700^2/2/503 = 4.9m) with room.
	static constexpr double LookaheadCm = 3000.0;

	// DEDUPLICATE FIRST. Detour can emit waypoints 0.0014cm apart (2026-09-22), and the angle between two
	// near-coincident segments is floating-point noise - the same trap the via-mark turn fell into.
	TArray<FVector, TInlineAllocator<16>> P;
	P.Add(PolylineAhead[0]);
	for (int32 i = 1; i < PolylineAhead.Num(); ++i)
	{
		if (FVector::Dist2D(PolylineAhead[i], P.Last()) >= 1.0)
		{
			P.Add(PolylineAhead[i]);
		}
	}

	double Along = 0.0;
	for (int32 i = 1; i + 1 < P.Num(); ++i)
	{
		Along += FVector::Dist2D(P[i - 1], P[i]);
		if (Along > LookaheadCm)
		{
			break;
		}

		const FVector In = FVector(P[i] - P[i - 1]).GetSafeNormal2D();
		const FVector Out = FVector(P[i + 1] - P[i]).GetSafeNormal2D();
		if (In.IsNearlyZero() || Out.IsNearlyZero())
		{
			continue;
		}
		const float AngleDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(In, Out)), -1.0f, 1.0f)));

		// CURVATURE TERM - evaluated at every vertex, below the angle threshold too, because that is exactly
		// where a split turn or a rounded arc hides. Circumradius R = abc / (4 * area); collinear = no limit.
		//
		// PATH VERTICES ONLY (i >= 2). P[0] is the live feet position, a few cm off the line whenever the
		// steering lags; with the feet 1.5cm short of a vertex and 10deg off, the circle through them is ~60cm
		// and a straight leg would brake for a corner that is not there.
		float CurvatureSpeed = TNumericLimits<float>::Max();
		float CurvatureRadius = 0.0f;
		if (i >= 2)
		{
			const double A = FVector::Dist2D(P[i - 1], P[i]);
			const double B = FVector::Dist2D(P[i], P[i + 1]);
			const double C = FVector::Dist2D(P[i - 1], P[i + 1]);
			const FVector E1 = P[i] - P[i - 1];
			const FVector E2 = P[i + 1] - P[i - 1];
			const double Area2 = FMath::Abs(E1.X * E2.Y - E1.Y * E2.X); // twice the triangle area
			if (Area2 > UE_KINDA_SMALL_NUMBER)
			{
				const double R = (A * B * C) / (2.0 * Area2);
				CurvatureRadius = static_cast<float>(R);
				CurvatureSpeed = static_cast<float>(FMath::Sqrt(FMath::Max(1.0f, CVarCornerLatAccelCmS2.GetValueOnAnyThread()) * R)) * Scale;
			}
		}

		// The ANGLE policy curve (see the CVar block). Below 45 it blends from "no limit" at MinAngleDeg to 500,
		// so a corner just over the threshold is not a sudden brake.
		float CornerSpeed = TNumericLimits<float>::Max();
		if (AngleDeg < MinAngleDeg)
		{
			// angle term does not apply; the curvature term alone decides
		}
		else if (AngleDeg <= 45.0f)
		{
			const float T = FMath::Clamp((AngleDeg - MinAngleDeg) / FMath::Max(1.0f, 45.0f - MinAngleDeg), 0.0f, 1.0f);
			CornerSpeed = FMath::Lerp(1000.0f, 500.0f, T);
		}
		else if (AngleDeg <= 90.0f)
		{
			CornerSpeed = FMath::Lerp(500.0f, 250.0f, (AngleDeg - 45.0f) / 45.0f);
		}
		else
		{
			CornerSpeed = FMath::Lerp(250.0f, 120.0f, FMath::Clamp((AngleDeg - 90.0f) / 90.0f, 0.0f, 1.0f));
		}
		if (CornerSpeed < TNumericLimits<float>::Max())
		{
			CornerSpeed *= Scale;
		}

		const bool bCurvatureBinds = CurvatureSpeed < CornerSpeed;
		const float Binding = FMath::Min(CornerSpeed, CurvatureSpeed);
		if (Binding >= 1000.0f * Scale)
		{
			continue; // nothing a character on foot would ever reach
		}

		const float Allowed = static_cast<float>(FMath::Sqrt(FMath::Square(static_cast<double>(Binding)) + 2.0 * Decel * Along));
		if (Allowed < Result.CapCmS)
		{
			Result.CapCmS = Allowed;
			Result.Corner = P[i];
			Result.AngleDeg = AngleDeg;
			Result.DistCm = static_cast<float>(Along);
			Result.CornerSpeedCmS = Binding;
			Result.RadiusCm = bCurvatureBinds ? CurvatureRadius : 0.0f;
		}
	}
	return Result;
}

float UTheatreNavDriverComponent::ComputeApproachSpeedCap(double InDistCm, float InDecelCmS2, float InArrivalCm, float InFloorCmS)
{
	// v = sqrt(2 a s): the speed that still brings the character to rest exactly InArrivalCm short
	// of the point. Shared by the group drive (which applies it) and the trajectory predictor (which
	// forecasts it) - two copies of this formula drifting apart is precisely the mismatch that made
	// the stop slide.
	const double Decel = FMath::Max(1.0, static_cast<double>(InDecelCmS2));
	const double Room = FMath::Max(0.0, InDistCm - static_cast<double>(InArrivalCm));
	return FMath::Max(InFloorCmS, static_cast<float>(FMath::Sqrt(2.0 * Decel * Room)));
}

namespace TheatreNavDriverPrivate
{
	// How far from the rest point the glide will still act. Deliberately small: it exists to finish
	// the last few cm the follower's 5cm reach test leaves on the table, NOT to steer. A request that
	// goes stale mid-path (an aborted move, a lost path) must stop dead where it is, not slide toward
	// a mark metres away through whatever lies between - the navmesh corridor is only the collision
	// authority while the follower is steering.
	static constexpr double SettleRangeCm = 15.0;

	// Close enough to call it on the mark. Below a millimetre the ramp's speed is ~3cm/s and the
	// remaining travel is invisible.
	static constexpr double SettleDoneCm = 0.1;
}

bool UTheatreNavDriverComponent::IsWithinSettleRange() const
{
	if (!bHasApproachStop || !UpdatedComponent.IsValid() || CurrentPlanarVelocity.IsNearlyZero())
	{
		return false;
	}

	const double DistCm = FVector::Dist2D(UpdatedComponent->GetComponentLocation(), ApproachStopPoint);
	return DistCm <= TheatreNavDriverPrivate::SettleRangeCm;
}

bool UTheatreNavDriverComponent::TickSettleToStop(float DeltaTime)
{
	if (DeltaTime <= 0.0f || !IsWithinSettleRange())
	{
		return false;
	}

	const FVector Here = UpdatedComponent->GetComponentLocation();
	const FVector ToStop = FVector(ApproachStopPoint.X - Here.X, ApproachStopPoint.Y - Here.Y, 0.0);
	const double DistCm = ToStop.Size();

	if (DistCm <= TheatreNavDriverPrivate::SettleDoneCm)
	{
		CurrentPlanarVelocity = FVector::ZeroVector;
		ClearApproachStop();
		return false;
	}

	// The SAME ramp the approach used, continued to zero at the point itself (arrival 0, no floor),
	// and never faster than the character is already going - the glide only ever decelerates.
	// Clamped to the remaining distance so the last step lands on the mark instead of past it.
	//
	// ENTERING BELOW THE RAMP STILL DECELERATES. min(current, ramp) alone holds the entry speed
	// until the ramp comes down to meet it: measured 2026-09-24, agent [2] at 350 cm/s reached the
	// glide at 21.6 cm/s 4.7cm out (PathFollowing's own braking had pulled it under the ramp), held
	// 0.36 cm/tick flat for 12 ticks, then stopped in the last 0.6cm - a crawl-then-stop. So brake
	// this tick at a = v^2/2d, the constant deceleration that lands exactly on the point from the
	// current speed. On the ramp that IS the ramp's decel; below it, it is gentler, never flat.
	// (Evaluating sqrt(2ad) with that a just returns v - the braking has to be applied over dt.)
	const double EntryCmS = CurrentPlanarVelocity.Size2D();
	const double LandingDecelCmS2 = (EntryCmS * EntryCmS) / (2.0 * DistCm);
	const double BrakedCmS = FMath::Max(0.0, EntryCmS - LandingDecelCmS2 * DeltaTime);
	const double RampCmS = ComputeApproachSpeedCap(DistCm, ApproachStopDecelCmS2, 0.0f, 0.0f);
	const double SpeedCmS = FMath::Min(BrakedCmS, RampCmS);
	const double StepCm = FMath::Min(SpeedCmS * DeltaTime, DistCm);

	const FVector Direction = ToStop / DistCm;
	CurrentPlanarVelocity = Direction * SpeedCmS;
	UpdatedComponent->AddWorldOffset(Direction * StepCm, /*bSweep=*/false);

	bSettledThisFrame = true;
	return true;
}
