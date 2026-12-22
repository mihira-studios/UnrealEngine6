# ADR — Proxy Rehearsal Execution Environment: In-World Simulator, Not PIE, Not a Synthetic Preview World

**Status:** Proposed — awaiting lead ratification. **One-way door** (shapes the data-flow contract
between the pathfinding/solve step and every rehearsal/retarget component built on top of it —
reversing it later means re-architecting the rehearsal step, not a config flip).
**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §2.
**Context version:** UE 5.8.0 exact, this checkout. Source verification run live this session by
`unreal-engineer` against `C:\dev\UnrealEngine\Engine` and this plugin's own code — not general UE
knowledge, not memory notes taken on faith.

---

## Context

The brief's lead-suggested direction: rehearse the Manny proxy in a lightweight, non-PIE preview
world (à la asset-thumbnail preview mechanisms) — spawn a `UWorld` from the same USD-stage-actor
geometry and manually tick it, motivated by project memory claiming Theatre's shell (`Theatre.exe`)
skips normal editor init such that PIE is unreliable/costly.

**Every claim was checked against source, not accepted on the memory note's word.**

1. **Theatre.exe skipping EditorInit — CONFIRMED, root-caused.** `TheatreEditor.Target.cs:20`
   declares `TargetType.Editor` (same as stock `UnrealEditor.Target.cs:10`), but the custom launch
   module `TheatreEditorLauncher` (`TheatreEditorRun.cpp:414,508-536`) calls `GEngineLoop.Init()`
   directly and **deliberately skips** the global `EditorInit()` wrapper
   (`Engine\Source\Editor\UnrealEd\Private\UnrealEdGlobals.cpp:231-284`) — which is why
   `FUnrealEdMisc::OnInit()` (`UnrealEdMisc.cpp:293-306`, where the "Cmd" console executor is
   registered) never runs. The launcher's own code comments independently corroborate this (they had
   to hand-register `FViewportNavigationCommands` for the same reason).

2. **GEditor and PIE reachability — CONFIRMED reachable, NOT confirmed costly/unreliable.**
   `GEditor` is populated in the lower-level `FEngineLoop::Init()` (`LaunchEngineLoop.cpp:4792`,
   gated only on `GIsEditor && WITH_EDITOR`), which Theatre.exe *does* call. `PlayLevel.cpp`'s PIE
   machinery is built entirely on `GEditor`-member state with zero dependency on the skipped
   `FUnrealEdMisc` path. **Structurally, PIE is reachable in Theatre.exe.** Whether it's
   unreliable/costly *in practice* is a runtime claim no static read can settle — and is explicitly
   **not** claimed either way here (the team has already had to caveat other systems in this shell
   as "needs a live test," e.g. VCam per `TheatreEditorRun.cpp:165`).

3. **The proposed alternative — a synthetic non-PIE preview `UWorld` — is the piece that actually
   fails, not PIE.** Every engine precedent for "manually tick a non-PIE world," starting with
   `FPreviewScene` itself (`Engine\Source\Runtime\Engine\Private\PreviewScene.cpp:38-54`), explicitly
   **disables navigation at construction**: `.CreateNavigation(false)`, `.CreateAISystem(false)`
   (lines 48-49). No engine precedent in this checkout (Persona's `FAnimationEditorPreviewScene`,
   Material/Static-Mesh editors, thumbnail rendering) runs `UNavigationSystemV1` in a manually-ticked
   non-PIE world. Standing one up would be genuine, unbudgeted R&D — not an available capability the
   brief could assume.

4. **Theatre already has a proven, shipped, non-PIE, non-synthetic-world pattern of its own.**
   `ATheatreActor` (`Source/Theatre/Public/Actors/TheatreActor.h:64-67`) declares
   `ShouldTickIfViewportsOnly() const override { return true; }` and documents itself as a
   "simulation dummy... used in shot design mode to simulate movement and animations." Its existing
   consumer, `UTheatreWaypointTake`'s `FWaypointCaptureWorker`
   (`Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp:139-289`), **already does this
   feature's core mechanism today, in shipped code**: spawns the actor into the *current, already-
   loaded, already-composited* editor world, sets `GAllowActorScriptExecutionInEditor = true`, drives
   it with `UMoverComponent`/`UNavMoverComponent`/`UPathFollowingComponent`, and calls
   `UNavigationSystemV1::FindPathSync` against that world's real navmesh and real collision — because
   that world already has both.

---

## Decision — extend Theatre's existing in-world simulator pattern; reject the synthetic-preview-world direction; do not adopt PIE

**D1. Rehearsal runs in the current persistent editor world**, not a separate `UWorld`, not PIE. A
new `ATheatreBlockingProxyActor : public ATheatreActor` is spawned into that world for the duration
of a rehearsal and destroyed afterward (mirroring `FWaypointCaptureWorker`'s destructor-based
cleanup, including its "interrupted before finish → remove the section" safety net).

**D2. Ticking uses the existing `ShouldTickIfViewportsOnly()` mechanism** — no PIE session, no
`RequestPlaySession`, no GameInstance spin-up. This sidesteps the entirely-unverified "is PIE
reliable in Theatre.exe" question rather than resolving it — a deliberate scope reduction, not a
claim that PIE is broken.

**D3. Motion Matching hosts without new infrastructure.** `AnimNode_MotionMatching` and
`AnimNode_PoseSearchHistoryCollector` (`Engine\Plugins\Animation\PoseSearch\Source\Runtime\Public\PoseSearch\`)
are ordinary anim-graph nodes — no different in kind from any AnimBP node already proven to tick
correctly in a comparable non-PIE, continuously-ticking world (Persona's preview world genuinely
runs a live anim graph — root-motion consumption, LOD tracking, `AnimationEditorPreviewScene.cpp:1320-1341`).
An AnimBP on the proxy's `USkeletalMeshComponent` containing these nodes needs no special hosting.

**D4. Pathfinding and rehearsal share one world; no split needed.** Because the persistent editor
world already carries the shot-scoped navmesh (ADR 23) and real collision geometry, there is no need
for the "pathfind in world A, rehearse pose in world B" split that a synthetic preview world would
have forced (since that world can't run navigation at all). One environment, one source of truth.

### Why one-way

Whichever side of "shared live world" vs. "separate preview world" is chosen shapes the entire
data contract between pathfinding, rehearsal, and retarget (what's passed by reference vs. by value,
how cleanup/cancellation works, whether the human sees the rehearsal happen live in their own
viewport or in a separate pane). Reversing this after `blocklib.rehearse_blocking_take` and
`ATheatreBlockingProxyActor` are built means re-architecting the rehearsal step, not flipping a flag.

### Rejected alternatives

- **Synthetic non-PIE preview `UWorld` (the brief's literal suggestion).** Rejected: no navigation
  support by construction anywhere in this engine's precedent set (§ context, point 3); would be
  unbudgeted R&D to add; Theatre already has a working alternative that avoids the problem entirely.
- **PIE (`RequestPlaySession`).** Not rejected outright — it's structurally reachable — but not
  adopted either. Deliberately not chosen because it introduces new, unverified surface area
  (GameInstance/world-duplication interaction with Theatre's custom tick loop) with no offsetting
  benefit over the already-proven in-world-actor pattern. If a future need arises that the in-world
  pattern can't satisfy (e.g., true game-mode gameplay logic), PIE reachability is confirmed and
  available to revisit — not a dead end, just not today's answer.

---

## Consequences

- **Positive:** zero new execution-environment infrastructure — extends code Theatre already ships
  and has exercised; sidesteps the unresolved PIE-reliability question entirely rather than betting
  on it; navigation, collision, and (per D3) anim-graph/Motion Matching evaluation all work exactly
  as they do for any other editor-world actor, with no engine-precedent gap to work around.
- **Negative / accepted:** the rehearsal is visible in the director's own live viewport by
  construction (not a separate isolated preview pane) — this is arguably a feature for a review step
  (the human judges the performance in the actual shot context) but is a real behavioral difference
  from the brief's mental model of an isolated preview, and should be confirmed as acceptable UX, not
  assumed.
- **Deferred / open risk (recorded, not resolved here):** `ShouldTickIfViewportsOnly`-style ticking
  depends on some realtime viewport client existing for the world to tick at all (the same mechanism
  Persona's `FTickableEditorObject` visibility-gate descends from). Whether Theatre.exe's viewport
  stays realtime-ticking during an agent-triggered rehearsal when the user's attention is elsewhere
  (e.g., the chat panel) was **not empirically confirmed this session**. Concrete, buildable
  mitigations exist (force-realtime during rehearsal; an explicit manual tick pump, as
  `TheatreEditorRun.cpp`'s own main loop already does) — this is a two-way door, flagged in the main
  design doc §8.2, not silently assumed away.

---

## Ratification checklist for the lead

1. **D1–D2 accepted?** In-world simulator actor, `ShouldTickIfViewportsOnly`, no PIE, no synthetic
   preview world.
2. **D3 accepted?** Motion Matching hosted via ordinary AnimBP nodes on the proxy's skeletal mesh
   component, no special-cased ticking infrastructure.
3. **D4 accepted?** Pathfinding and rehearsal share the persistent editor world; no world-split
   architecture.
4. **Open risk in Consequences accepted as a tracked, not blocking, item** — to be closed by a build-
   time confirmation (force-realtime or manual tick pump) rather than before this ADR ships?

> **Ratification record:** _pending._
