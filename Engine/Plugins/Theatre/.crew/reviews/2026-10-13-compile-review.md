# Compile/link review — 2026-10-13 (read-only reviewer; saved by the coordinator)

Verdict: no WILL-NOT-COMPILE / LINK errors found in the unbuilt batch. One RUNTIME blocker.

## Must-fix
1. TheatreGenAnimSolveWorld.cpp StitchRouteWithTraversals: `Out.MarkWaypointIndex.Init(INDEX_NONE, NumMarks)` (:127) and the leg
   loop only assigns [Mark] for Mark >= 1, so index 0 stays INDEX_NONE. TheatreGenAnimSolver::Solve requires
   InMarkWaypointIndex[0] == 0 (:504) -> every solve with a used traversal (stored or auto climb) fails "InMarkWaypointIndex is
   not strictly increasing / in range at mark 0"; Theatre.Route.Traversal.Stitch.* asserts {0,2,4} / {0,3}
   (TraversalPlanTest:180, 279, 366). Fix: set Out.MarkWaypointIndex[0] = 0 (the plain stitch does, :65). VERIFIED by coordinator.

## Minor
- Unity-build leak: Tests/TheatreRouteTimingTest.cpp:23-27 `using namespace TheatreRouteTiming;` inside an anonymous namespace;
  TheatreGenAnimBaker.cpp:430 file-scope `using namespace TheatreGenAnimBakerPrivate;`.
- STheatreBlockingActorTab.cpp:1040: CheckTraversal per card rebuild -> beat_clips.json parse + sync asset load + 72 Hz sampling;
  possible hitch; cache per (mark, pin, obstacle).
- Duplicated obstacle-path resolution: TheatreRouteTraversal.cpp:392 vs FTheatreBlockingMode::ResolveObstaclePrimPath;
  TheatreRouteEdit.cpp:731 RteHitPrimPath vs TheatreRouteTraversal.cpp:423 HitPrimPath.
- TheatreGenAnimSolveWorld.cpp:177-178: AddPoint(LandingUE) can coalesce with the obstacle mark (< 1 cm) -> "malformed piece".

Checked OK: engine signatures (MotionWarping ExtractComponentSpacePose, FBoneContainer ctor, AUsdStageActor const getters,
FJsonObject, TOptional, BoneIndices), all changed-API callers, Build.cs deps, THEATRE_API exports used by TheatreEditor,
UCLASS/.generated.h order, LOCTEXT namespaces (48 files), unique automation test names, struct initialisers.
