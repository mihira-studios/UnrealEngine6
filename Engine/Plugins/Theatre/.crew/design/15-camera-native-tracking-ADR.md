# ADR — Native CineCamera Target-Tracking Wiring

**Status:** Design for ratification. Depends on Doc 14 (context stack, hold/track naming discipline).
**Ground truth:** `ACineCameraActor::LookatTrackingSettings` (`FCameraLookatTrackingSettings`),
`UCineCameraComponent::FocusSettings.TrackingFocusSettings` (`FCameraTrackingFocusSettings`) — both
documented (per the brief, engine-source-quoted) with `RelativeOffset` "relative to actor if tracking
an actor, relative to world otherwise." `querylib.get_bounds_centroid` (verified by reading
`C:\dev\python\theatre_py\python\querylib\get_bounds_centroid.py`), `primlib.set_prim_lookat`
(verified by reading `C:\dev\python\theatre_py\python\primlib\set_prim_lookat.py`).

---

## 1. Decision: where tracking gets set, and by what

Tracking is set **from the console panel** (Doc 16 §5, Pose/Aim section), never from a per-tick
input-context write. It is a **one-shot property set**, not a continuous control — exactly like the
brief's own framing ("decoupled aim/focus... locked target"). Concretely, on "Confirm" inside
`FCameraTargetPickContext` (Doc 14 §1.2, §3 below):

```cpp
// C++ (Theatre module), called on the game thread, direct property writes — NOT through
// theatre_dispatch: LookatTrackingSettings/TrackingFocusSettings are UE actor/component state,
// never USD. No dispatch call is involved in enabling live tracking.
ACineCameraActor* Cam = ...;
Cam->LookatTrackingSettings.bEnableLookAtTracking = true;
Cam->LookatTrackingSettings.ActorToTrack = TrackedActor;      // null for a fixed point
Cam->LookatTrackingSettings.RelativeOffset = TrackedActor ? FVector::ZeroVector : FixedWorldPoint;
Cam->LookatTrackingSettings.bAllowRoll = false; // operator can flip this in the panel

if (bAlsoTrackFocus)
{
    UCineCameraComponent* CineComp = Cam->GetCineCameraComponent();
    CineComp->FocusSettings.FocusMethod = ECameraFocusMethod::Tracking;
    CineComp->FocusSettings.TrackingFocusSettings.ActorToTrack = TrackedActor;
    CineComp->FocusSettings.TrackingFocusSettings.RelativeOffset = TrackedActor ? FVector::ZeroVector : FixedWorldPoint;
}
```

This is a direct actor/component property write, identical in *kind* to what
`FCameraInputHandlerBase::Tick` already does every frame (`SetActorRotation`, `SetFieldOfView`,
`FocusSettings.ManualFocusDistance =`, none of which touch USD) — it is **not** a USD write and
therefore is not subject to the VM-store `Request*` constraint at all (Doc 16 §1 resolves the
adjacent, harder question of what *is* a USD write — the static-pose commit — separately). No new
dispatch command is needed for enabling/disabling tracking itself.

---

## 2. Manual-override rule — resolved (brief item 7), with a verified precedent

**The choice:** does touching pan/tilt while tracking is enabled (a) get ignored, or (b) immediately
disable `bEnableLookAtTracking` and hand control back to the existing `CameraInput.X/Y`-driven path?

**Decision: (b).** The instant any nonzero analog value lands on a physical channel whose current
logical-param `Assignment` is Pan, Tilt, or Roll (Doc 14 §4.1), the live-operation context sets
`bEnableLookAtTracking = false` (and, if focus-tracking was also engaged,
`FocusSettings.FocusMethod` back to `Manual`) before applying that frame's rotation delta.

**This is not invented from nothing — it's the exact existing shape of the focus-near/far buttons**,
verified at `TheatreInputSubsystem.cpp:176-181`:
```cpp
if (bFocusNear || bFocusFar)
{
    CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;   // touch it, you own it
    ...
}
```
Touching a manual focus control **already** flips `FocusMethod` away from whatever it was, unconditionally, the instant the button is pressed. Applying the identical rule to `bEnableLookAtTracking` on stick touch is consistency with an already-shipped precedent, not a new UX invention.

**Steelman of option (a) (ignore-while-tracking), attacked:** (a) would make the pan/tilt stick
permanently dead any time tracking is on, which the operator would discover only by trying it and
getting nothing — a *worse* silent-failure mode than losing tracking on touch. It also has no
graceful path back to tracking (nothing "un-ignores" the stick), whereas (b) leaves tracking
one panel action away from re-enabling at any time. (b) wins on both responsiveness and
recoverability.

**HUD requirement this creates:** the readout (Doc 17) must show a distinct, unmissable
`TRACKING`/`MANUAL` state indicator, updated the same frame the override fires — this is exactly why
item 10 requires "hold" and "track" to be named and displayed distinctly; an operator who didn't
notice the override would otherwise be confused why the stick "took over."

---

## 3. Target-picking context UX (brief item 8 — undesigned in the brief, designed here)

`FCameraTargetPickContext` (Doc 14 §1.2) is entered from the console panel only (no gamepad chord to
enter it — avoids needing a new global controller binding on an already-fully-claimed digital budget,
Doc 14 §2). Once entered, it is a pushed context like any other and can use both mouse/viewport and
gamepad for the pick action itself.

Three sub-modes, selected by a segmented control in the panel (Doc 16 §5):

**(a) Track Prim.** Operator clicks any prim in the viewport — this reuses the *existing* selection
bus (`USelection::SelectionChangedEvent` → `UTheatreInputSubsystem::OnEditorSelectionChanged`,
already wired) with no new selection mechanism. The panel shows the picked prim's path live. Gamepad:
`FaceButton_Bottom` (A) = confirm the current viewport selection as the track target;
`FaceButton_Right` (B) = cancel, pop back to `FCameraLiveOperationContext` with no change. On confirm:
resolve the prim's generated actor via `AUsdStageActor::GetGeneratedComponent(PrimPath)->GetOwner()`
(the same resolution pattern already used in `OnUsdPrimChanged`, `TheatreInputSubsystem.cpp:767-768`)
and set `ActorToTrack` to it (§1).

**(b) Median of Characters.** Operator multi-selects 2-3 character prims (existing multi-select, no
new mechanism). Panel shows the live count/names and a "Compute & Set Fixed Point" button. On press:
one Python dispatch call —
```
UTheatreStatics::TheatreExecutePythonCmd(TEXT("get_bounds_centroid"), {StagePath, SelectedPrimPaths}, {})
```
— which is `querylib.get_bounds_centroid` (verified above: mean-of-AABB-centers, **already
skel-aware** — bakes `UsdSkel` deformation via `compute_skel_world_range` rather than collapsing a
posed character to a degenerate origin box, verified in the file's own docstring and code). The
returned `centroid` (UE cm) becomes `FixedWorldPoint` for §1's write (`ActorToTrack = nullptr`,
`RelativeOffset = centroid`), which is valid per the engine docs' own stated behavior for an unset
`ActorToTrack` ("relative to world otherwise") — no proxy actor is spawned.

**Known gap, disclosed rather than silently accepted:** `get_bounds_centroid` returns the AABB-center
centroid, not a head/eyeline joint average. For a standing human this sits near hip/torso height, not
eye-line — the brief's own framing name-checks "likely off a head/eyeline joint rather than a raw bbox
centroid" as the ideal. Building that requires a new query (e.g. an averaged head/neck-joint position
across the selected skeletons) that does not exist today in `querylib`. **Judgment call: ship v1 on
the existing `get_bounds_centroid` (zero new Python), and record the eye-line joint query as a named,
deferred follow-up** (Doc 19) rather than scope-creeping a new querylib atomic into this pass — bbox
centroid is a defensible default for "roughly where the group is," and blocking-point framing is
already an approximate, director-adjusted starting point, not a precision requirement.

**(c) Fixed Point.** Two entry paths, both one-shot, both producing a `FixedWorldPoint` for §1:
- *"Use current camera-look intersection"*: one raycast from the camera's current position/forward
  vector into the scene. Reuses `querylib.do_raycast` (existing atomic; confirmed present in the
  querylib listing) rather than a new C++ line-trace, keeping the "what's in the scene" query on the
  USD/Python side consistent with every other spatial query in this plugin.
- *"Drop point here"*: captures the current 3D cursor / raycast hit point directly as
  `FixedWorldPoint` with no persistent marker prim authored — deliberately minimal per the brief's own
  instruction ("this is a picking mode, not a new full UI"); nothing is written to USD for this path
  at all, since a fixed-point tracking target lives entirely in `FCameraLookatTrackingSettings`, a UE
  actor property, not stage state.

Exiting any of the three sub-modes (confirm or cancel) always pops back to `FCameraLiveOperationContext`.

---

## 4. What this ADR deliberately does not touch

- The per-tick tracking math itself (interpolation, `LookAtTrackingInterpSpeed`) is 100% engine-native
  (`ACineCameraActor`/`UCineCameraComponent`'s own tick). Nothing here reimplements it.
- `primlib.set_prim_lookat` (verified: one-shot, no-controller, static "point this prim at that prim
  now" USD authoring, respecting per-prim forward conventions — camera +X, Maya-rig +Y) is **not**
  used by live tracking. It is the atomic for the *static pose commit* path when an operator wants to
  bake a one-time look-at into the USD pose without engaging live `bEnableLookAtTracking` at all (Doc
  16 §1) — named here only so the boundary between "native live tracking" and "static USD-authored
  aim" is explicit and nobody reaches for the wrong tool.
