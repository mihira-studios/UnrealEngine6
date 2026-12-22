# Design — Camera Console Take-Mode, Dispatch-Order Bug Fix, 3-Tab Restructure

**Status:** Design for ratification. TIER=hard — every non-cosmetic call below was pressure-tested;
cosmetic/two-way calls are recorded as judgment calls, not escalated.
**Companion docs:** `14-camera-console-input-context-stack-ADR.md`, `15-camera-native-tracking-ADR.md`,
`16-camera-console-panel-design.md`, `17-camera-hud-overlay-design.md`, `19-camera-console-worklist.md`.
**Ground truth read directly from source, in full, before designing anything** (not re-derived from
the brief's paraphrase, per this pass's own instruction — and this is the pass where that instruction
paid off): `TheatreCameraContextStack.h/.cpp`, `FCameraLiveOperationContext.h/.cpp`,
`FCameraTargetPickContext.h/.cpp`, `FCameraMenuNavContext.h/.cpp`, `CameraConsoleState.h`,
`SCameraConsolePanel.h/.cpp`, `TheatreCameraConsoleModule.cpp`,
`Source/Theatre/Private/Input/TheatreInputSubsystem.cpp` (all of `FTheatreInputListener`),
`Engine/Source/Runtime/CinematicCamera/Public/{CineCameraActor,CineCameraSettings}.h`,
`Source/Theatre/Public/Widgets/STheatreToast.h`, `TheatreSlateStyle/Public/Widgets/STheatreIconToggleButton.h`.

---

## 0. Corrections to the brief's own framing, verified against source — read this section first

Doc 14 §1.2 asserted the context stack gives "top-of-stack first refusal, per callback, independently"
and that this is "the exact shape `FTheatreInputListener` already runs today." **That assertion does
not survive tracing the actual registration call sites, and the gap it hides is the single most
important finding in this pass** — more important than anything the brief itself asked me to resolve,
because it means two already-shipped, merged overlay contexts have dead gamepad code today.

### 0.1 The root context is *permanently* first-refusal, not "top-of-stack" — a confirmed, shipped bug

`FTheatreInputListener::InputProcessors` is a flat array. Its `HandleKeyDownEvent`/`HandleKeyUpEvent`/
`HandleAnalogInputEvent` (`TheatreInputSubsystem.cpp:329-430`) each run a first-refusal loop over that
flat array and return on the first `true`. `Tick()` (`TheatreInputSubsystem.cpp:321-327`) instead
**unconditionally cascades to every entry** — no early return, no refusal semantics at all. These are
two different dispatch shapes on the same array, which matters below.

The root (`FCameraLiveOperationContext`, aka `SelectionInputProcessor`) is registered exactly once, at
camera-selection time, directly against `UTheatreInputSubsystem::RegisterInputProcessor`
(`TheatreInputSubsystem.cpp:186-195`, inside `OnActorSelectionChanged`) — **outside and before** any
overlay ever exists. `TArray::AddUnique` appends, so the root becomes `InputProcessors[0]` and **stays
there for the entire lifetime of the selection.**

`FTheatreCameraContextStack::Push`/`Pop`/`Reset` (`TheatreCameraContextStack.cpp`) only ever
unregister+reregister the contexts inside their *own* local `Contexts` array — the transient overlays
(`FCameraMenuNavContext`, `FCameraTargetPickContext`). The root is never in that array (it owns the
stack, it isn't pushed onto it) and is never touched by `ReregisterAll()`. Every overlay push therefore
appends its context to `InputProcessors` **after** the root, which has occupied index 0 since selection
and never moves.

**Net effect:** `InputProcessors == [Root, ...overlays in stack order]`, always, for as long as a camera
is selected. The root gets first refusal on every key/analog event **unconditionally** — regardless of
whether an overlay is currently on top of its own `ContextStack`. Doc 14's claimed "top-of-stack" ordering
only holds *among overlays relative to each other*; it never holds relative to the root, contrary to
what Doc 14 §1.2/§3 asserts and what the brief's framing for this pass assumes ("matching the exact
pattern `FCameraTargetPickContext` already uses").

### 0.2 The concrete, currently-shipped consequence: two overlays' gamepad paths are dead code

`FCameraLiveOperationContext::HandleKeyDownEvent` claims, unconditionally returning `true` in every
branch: `Gamepad_FaceButton_Bottom` (record start/stop, lines 538-577), `Gamepad_FaceButton_Right`
(record stop/cancel, lines 578-589), and all four D-Pad directions via `HoldToggleChannelForKey`
(lines 526-535).

`FCameraTargetPickContext::HandleKeyDownEvent` uses `Gamepad_FaceButton_Bottom` (confirm Track-Prim) and
`Gamepad_FaceButton_Right` (cancel). `FCameraMenuNavContext::HandleKeyDownEvent` uses
`Gamepad_DPad_Up`/`Down` (cursor move) and the same two face buttons (confirm/back).

Given §0.1's ordering, the root's handler runs **first** for every one of these keys, on every event,
whether or not `FCameraTargetPickContext`/`FCameraMenuNavContext` is pushed — and it always returns
`true`. The fan-out loop stops there. **`FCameraTargetPickContext::ConfirmTrackPrim()`/`Cancel()` and
`FCameraMenuNavContext::MoveCursor()`/`Confirm()`/`Back()` are unreachable via gamepad today.** This is
not a hypothetical risk introduced by this pass's new context — it is a pre-existing, shipped defect in
merged code, found by tracing the actual registration order rather than trusting Doc 14's description of
it. (Their non-gamepad entry points — mouse/panel buttons for Target-Pick's other two sub-modes, the
mouse Body/Mode list for Menu-Nav — are unaffected; only the gamepad confirm/cancel/cursor paths are
dead.)

### 0.3 The fix this pass needs anyway, and it repairs §0.2 as a side effect

This pass needs the take-mode overlay to actually intercept `LB`/`RB`/`LT`/`RT`/both sticks/etc. while
armed, and to let `FaceButton_Bottom`/`Right` fall through to the (bug-fixed) root record-trigger. That
is *exactly* the capability §0.1 shows is currently missing. The fix is a small, surgical, additive
change confined to the three `Handle*` entry points of `FCameraLiveOperationContext` — no change to
`FTheatreCameraContextStack`, `FTheatreInputListener`, or the registration mechanism itself:

```cpp
bool FCameraLiveOperationContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
    if (TSharedPtr<ITheatreCameraInputContext> Overlay = ContextStack.Top())
    {
        if (Overlay->HandleKeyDownEvent(SlateApp, InKeyEvent))
        {
            return true;
        }
    }
    // ... existing body, byte-for-byte unchanged ...
}
```

Same one-line guard prepended to `HandleKeyUpEvent` and `HandleAnalogInputEvent`. Nothing in the
existing body changes; when `ContextStack.Top()` is null (no overlay pushed — the common case), behavior
is provably identical to today. When an overlay *is* pushed, it now genuinely gets first look, which is
what Doc 14 always claimed and what this pass's take-mode context structurally requires.

**Side effect, disclosed not hidden:** this also makes `FCameraTargetPickContext`'s and
`FCameraMenuNavContext`'s gamepad A/B/D-Pad paths reachable for the first time. That is a correctness
fix, not a behavior change anyone asked for — flagging it because "I changed root's dispatch and two
already-shipped overlays started reacting to buttons they always claimed to react to" is exactly the
kind of surprise a reviewer should be told about up front, not discover in a diff.

**Known, accepted residue (two-way, not fixed here):** the overlay is *also* still independently
registered in the flat `InputProcessors` array (its own `ReregisterAll()` entry, unrelated to the new
delegation call). For an event neither the root's delegation call nor the root's own body claims, the
flat loop will still reach the overlay's own slot afterward and call it a second time — always
returning the same `false` both times, since these are pure boolean queries with no side effects on a
`false` path. This is a harmless, wasted second call, not a correctness bug. Removing it cleanly would
mean `FTheatreCameraContextStack::Push`/`Pop`/`Reset` stop calling `Sub->RegisterInputProcessor` at all
for overlays and root's `Tick()` gains a matching explicit `ContextStack.Top()->Tick()` delegation — a
larger, structural change to code three other overlay classes depend on, for a purely cosmetic/perf
win. Not done in this pass; recorded in §11 (judgment call #1).

### 0.4 The brief's `GetGeneratedComponent` instruction is superseded by its own other instruction — no new resolution path needed

The brief asks that autofocus/aim-lock target resolution go "prim → generated actor via the existing
`GetGeneratedComponent`-style lookup," and *separately* asks that the new aim-lock setting reuse
`LookatTrackingSettings`/`bEnableLookAtTracking` "exactly as `FCameraTargetPickContext` already sets
them." Tracing the actual types shows these two instructions are in tension, and the second one wins
by construction: `FCameraLookatTrackingSettings::ActorToTrack` (`CineCameraActor.h:58`) and
`FCameraTrackingFocusSettings::ActorToTrack` (`CineCameraSettings.h:216`) are **both**
`TSoftObjectPtr<AActor>`, and `FCameraTargetPickContext::ApplyTrackingAndClose` (line 233-235) already
assigns a **live, resolved `AActor*`** into the first one. By the time take-mode reads it, the actor is
already resolved and cached — there is no USD prim path left to resolve, so
`AUsdStageActor::GetGeneratedComponent` has nothing to do here. Concretely, autofocus reuses the
identical field pair, uniformly covering both the tracked-actor and the fixed-world-point sub-modes
(the same "actor set → relative, actor null → absolute-world" dual mode both structs already implement,
per `CineCameraComponent.cpp:558-568`):

```cpp
CineCamera->FocusSettings.TrackingFocusSettings.ActorToTrack   = CineCameraActor->LookatTrackingSettings.ActorToTrack;
CineCamera->FocusSettings.TrackingFocusSettings.RelativeOffset = CineCameraActor->LookatTrackingSettings.RelativeOffset;
```

`GetGeneratedComponent` would only re-enter the picture if take-mode needed to resolve a *fresh* prim
path never routed through Pick-Target — nothing in this pass's scope does that.

### 0.5 A second, independently-found crash bug: the Menu-Nav "zero sensor modes" case is an out-of-bounds access, not merely "undefined"

The brief asks me to define Body & Sensor's empty-state (currently "undefined"). Reading
`FCameraMenuNavContext::Confirm()` shows it is worse than undefined — it is a live out-of-bounds read:

```cpp
// Sensor/Mode leaf:
const FCameraModeEntry& Mode = (*Catalog)[BodyIndex].Modes[ModeIndex];
```

`MoveCursor()` correctly guards `NumModes == 0` (no-op, cursor doesn't move — line 41-45), but `Confirm()`
has no matching guard. If the operator drills into a body with zero compatible sensor modes and presses
`A` (`Gamepad_FaceButton_Bottom`), `ModeIndex` is still its default `0`, and `Modes[0]` on an empty
`TArray` is an out-of-bounds access. This is in scope to fix alongside the record-trigger guard (§2) —
same class of defect (an unguarded dereference/index on a path that can legitimately be empty), same
fix shape (early-out before the access).

---

## 1. Context-stack integration — concrete answer to the brief's central question

**Resolved mechanism (§0.3's delegation fix) plus a precise claim/pass-through table** for the new
`FCameraTakeRecordingContext`, pushed by the panel's Add-Take → Controller path, popped on
stop/cancel/recording-complete:

| Physical input | Claimed by take-mode context? | Why |
|---|---|---|
| `LS_X`, `LS_Y`, `RS_X`, `RS_Y`, `LT`, `RT` (analog) | **Yes, always** — drives take-mode's own `Tick()` via §5's resolved mapping | This is the whole point of the static scheme; it must never share these with the live rig's `Assignment`/`ChannelAccum` |
| `LB`, `RB` | **Yes, always** (Pedestal-equivalent, §4) | Same reason; also pre-empts the live rig's gear-chord/hold-toggle meanings, which must not fire mid-take |
| `Gamepad_DPad_*` | **Yes, no-op** | Not part of take-mode's own mapping; passing through would silently mutate the live rig's `Assignment`/`HeldParams` *while the take is armed and those mutations have no visible effect*, only to surface confusingly once the take ends and the root becomes authoritative again — a silent-later-surprise, not a here-and-now one. Claimed and swallowed instead. |
| `Gamepad_FaceButton_Left`/`Top` (X/Y, focus near/far) | **Yes, no-op** | Root's digital nudge writes `FocusMethod=Manual` + `ManualFocusDistance` directly — if passed through it would silently fight whichever focus disposition §5's mapping already resolved (autofocus-tracking or stick-driven manual) |
| `Gamepad_Special_Right` (gear-chord modifier) | **Yes, no-op** | Meaningless once `LB`/`RB` are claimed; passing through only sets root's private `bSpecialRightDown`, harmless but pointless — claimed for hygiene, not necessity |
| `Gamepad_Special_Left` (horizontal-movement toggle) | **Yes, no-op** | Same "don't silently scramble root's persistent toggle state for after the take" reasoning as D-Pad |
| `Gamepad_LeftThumbstick` (L3 recentre) | **Yes, no-op** | Recentres pitch/roll to 0 immediately on the actor — would visibly jerk a Held/AimLocked rotation axis mid-take |
| `Gamepad_RightThumbstick` (R3 axis-lock toggle) | **Yes, no-op** | Same class of leak as D-Pad/Special_Left — toggles a root-private bool with no take-time effect but a confusing later one |
| `Gamepad_FaceButton_Bottom` (A) | **No — deliberately not claimed** | Falls through to root's (bug-fixed, §2) record start/stop. This is the actual hook the brief asked for: arming ≠ recording: arming pushes the context and locks the control scheme; `A` afterward is still what starts/stops the `UTheatreCameraTake` recording, exactly as it does today for the live rig |
| `Gamepad_FaceButton_Right` (B) | **No — deliberately not claimed** | Falls through to root's existing stop-without-commit/cancel-countdown logic, unchanged |

Everything in the "Yes" rows is implemented by `FCameraTakeRecordingContext::HandleKeyDownEvent`/
`HandleAnalogInputEvent` returning `true` unconditionally for those keys (writing into its own private
per-frame channel accumulator, mirroring — but never touching — the root's `ChannelAccum` shape). The
two "No" rows are simply absent from its `Handle*` overrides, so they return `false` and reach root via
§0.3's delegation, landing on root's ordinary body exactly as if no overlay were pushed.

**Tick():** unaffected by §0.3 (Tick already cascades unconditionally to every registered `IInputProcessor`,
root and overlay alike — no refusal semantics to fix there). `FCameraTakeRecordingContext::Tick()` applies
its own resolved mapping every frame; root's `Tick()` keeps running every frame too, but since its
`ChannelAccum` is never written while the overlay claims every analog channel, `ApplyMovementAndRotation`/
`ApplyOpticalChannels`/`ApplyFocusNearFar` all evaluate to true no-ops (zero-value adds, no state writes)
for the duration of the take. Accepted as harmless (a few extra float comparisons/frame), not worth adding
a Tick-side short-circuit for.

**Arming/lifecycle:** `SCameraConsolePanel`'s Add-Take flow (§7) constructs an `FTakeControlLockState`
snapshot from the panel's checkboxes, then calls
`FTheatreCameraConsoleModule::Get().PushOverlayContext(CameraActor.Get(), MakeShared<FCameraTakeRecordingContext>(CameraActor.Get(), State.ToSharedRef(), LockState))`
— identical call shape to `OnPickTargetClicked`'s existing `FCameraTargetPickContext` push. Pop happens
from inside the context itself when the take stops/is cancelled (mirrors `FCameraTargetPickContext::Close()`/
`FCameraMenuNavContext`'s own `PopOverlayContext` calls) — the context observes `UTheatreCameraTake::bIsRecording()`
transition-to-false in its own `Tick()` (poll, not a delegate — no existing recording-stopped delegate
was found in `UTheatreCameraTake`; a future follow-up could add one) and pops itself the frame after
recording ends.

---

## 2. Bug-fix guards (in scope this pass)

### 2.1 `FCameraLiveOperationContext.cpp:552` — `GetSourcePrimPath` on a possibly-invalid actor

```cpp
if (Key == EKeys::Gamepad_FaceButton_Bottom)
{
    if (UTheatreCameraTake::bIsRecording())
    {
        UTheatreCameraTake::StopRecording(true);
    }
    else if (!Actor.IsValid())
    {
        STheatreToast::Show(FText::FromString(TEXT("No camera actor selected -- cannot start recording.")));
    }
    else if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
    {
        if (UTheatreShots* Shot = TSS->GetCurrentShot())
        {
            IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
            AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
            const FString CameraPrim = UsdStageActor.GetSourcePrimPath(Actor.Get());
            if (CameraPrim.IsEmpty())
            {
                STheatreToast::Show(FText::FromString(TEXT("Could not resolve this camera to a USD prim -- cannot start recording.")));
            }
            else
            {
                Shot->AddPrimToShot(CameraPrim);
                // ... existing CamTake lookup/create/AddSection body, unchanged ...
            }
        }
    }
    return true;
}
```

Two guards, matching this file's own existing idiom exactly (`Actor.IsValid()` is already used 3x
elsewhere in this same file; `STheatreToast::Show(const FText&, float Duration=5.f, int32 FontSize=12)`
per `Source/Theatre/Public/Widgets/STheatreToast.h:24`, already used two lines below the bug for the
"take already exists" case): (a) `Actor.IsValid()` before `Actor.Get()` is ever dereferenced —
covers a stale weak pointer (e.g. the camera actor destroyed by a stage resync the input context hasn't
yet been torn down for); (b) `CameraPrim.IsEmpty()` after resolution — `GetSourcePrimPath` degrading to
an empty string on failure is the same contract `FCameraTargetPickContext::ConfirmTrackPrim` already
codes defensively against (line 121: `if (!PrimPath.IsEmpty())`), so this guard is not a new assumption,
it's applying an already-established contract at a call site that skipped it. Every branch still
`return true` — this key is always consumed, matching the pre-fix behavior exactly.

### 2.2 `FCameraMenuNavContext::Confirm()` — out-of-bounds on a body with zero sensor modes

```cpp
if (Level == ECameraMenuNavLevel::Body)
{
    Level = ECameraMenuNavLevel::SensorMode;
    ModeIndex = 0;
    OnCursorChanged.ExecuteIfBound();
    return;
}

// Sensor/Mode leaf -- guard added:
if (!(*Catalog)[BodyIndex].Modes.IsValidIndex(ModeIndex))
{
    // Empty-state (brief's ask, §9): no-op, stay at the (empty) leaf level. The panel is
    // responsible for rendering "No compatible sensor modes" in place of the list (§9) --
    // this context only needs to not crash when A is pressed here.
    return;
}
const FCameraModeEntry& Mode = (*Catalog)[BodyIndex].Modes[ModeIndex];
...
```

---

## 3. `FCameraTakeRecordingContext` — the new overlay

`Source/TheatreCameraConsole/Private/Contexts/FCameraTakeRecordingContext.h/.cpp`. Thin Slate/input
shim over the pure arbitration in §5 — this class owns exactly: its own 6-entry `float ChannelAccum[6]`
(mirroring, never sharing, `FCameraLiveOperationContext`'s array), the `FTakeControlLockState` snapshot
it was constructed with, an `FTakeControlMapping` recomputed fresh every `Tick()` (cheap and pure, so no
cache-invalidation surface — recompute-per-frame beats a stale cache here), and the actual
`AddActorLocalOffset`/`SetActorRotation`/`SetCurrentFocalLength`/`ManualFocusDistance`/`LookatTrackingSettings`
writes, applying whatever §5 resolved. `HandleKeyDownEvent`/`HandleAnalogInputEvent` implement exactly
the claim table in §1; `HandleKeyUpEvent` is not overridden (base default `false` is correct — every
claimed key here is a persistent per-frame analog read or an intentional key-down no-op, none of which
need a key-up counterpart).

Constructed by `SCameraConsolePanel`'s Add-Take flow (§7) with an `FTakeControlLockState` snapshot taken
at arm-time; the panel's lock checkboxes are **not** live-editable once armed — "locked-at-setup" is
literal. If the user wants mid-take reconfiguration later, that is a new brief, not an extension of this
one's contract.

---

## 4. Terminology collisions — two found, both resolved the same way, both flagged

### 4.1 `LB`/`RB` "truck up/down" (the brief's own flagged collision)

This codebase's `ELogicalParam` vocabulary (`CameraConsoleState.h:40-41`, `ApplyMovementAndRotation`)
already fixes `Truck` = lateral (`AddActorLocalOffset(FVector(Dolly, Truck, 0))`) and `Pedestal` =
vertical (`AddActorWorldOffset(FVector(0, 0, Pedestal))`). "Truck up/down" is self-contradictory in that
vocabulary. **Resolved: `LB`/`RB` drive the functionally-vertical axis** — reusing the existing
`Pedestal` name in the take-mode's own enum (`ETakeChannelAction::Pedestal`) rather than inventing a
third synonym, `RB`=increase/up, `LB`=decrease/down (mirrors the live rig's existing `RT`-increases/
`LT`-decreases `Pedestal` convention exactly, Doc 14 §4.3). The panel's UI copy/lock-icon label may still
read "Truck ↕" per the brief's own allowance if that reads better to an operator — the **code** identifier
is `Pedestal`, not `Truck`, specifically so a future reader greps one name for "vertical" across both
systems instead of two.

### 4.2 Left-stick-X "pan" vs. this codebase's `Pan` = yaw rotation — a second, brief-introduced collision, found while implementing §4.1's fix

The brief's literal text: "left stick = dolly (Y) / pan (X); right stick = pitch (Y) / yaw (X)." Taken
literally, both left-stick-X *and* right-stick-X would be "pan"/yaw — two physical channels driving the
same rotation, which cannot be what's intended (nothing frees a lateral-translation channel then). This
is the identical shape of ambiguity the brief itself flagged and pre-authorized a resolution method for
in §4.1 — so applying that same method rather than a fresh halt: this codebase's `ELogicalParam::Pan` is
already, unambiguously, a rotation (`Rot.Yaw += PanValue`, `SetActorRotation`), and `ELogicalParam::Truck`
is already the lateral-translation concept the left stick's X axis obviously means when paired with
Dolly (Y) on the same stick — "pan" here reads as the common cinematography-slang use ("panning across a
scene" = moving sideways), not this codebase's technical term. **Resolved: left-stick-X =
`ETakeChannelAction::Truck` (lateral), right-stick-X = `ETakeChannelAction::Yaw` (rotation, matching the
brief's literal word here, where it isn't ambiguous).** This makes take-mode's default 4-stick-axis
mapping (Dolly/Truck/Pitch/Yaw) identical in shape to the live rig's own default (Dolly/Truck/Tilt/Pan,
Doc 14 §4.3) — same stick feel before and during a take, differing only in staticness, which is a
coherent operator experience and not a coincidence worth re-deriving from scratch.

**Why this does not trip `over-engineering-guard`'s hard-tier HALT, despite being a real ambiguity with a
silently-plausible wrong reading:** identical reasoning to Doc 14 §4.2's own precedent for exactly this
class of call — a wrong stick-axis assignment is immediately visible the first time the operator nudges
the stick during a take (the camera moves sideways when they expected to rotate, or vice versa), and is a
one-line swap to fix. It is cinematography-domain control-scheme ergonomics, not a persisted schema or a
silently-wrong *data* value nobody would notice. Flagged in §11 for explicit sign-off rather than a hard
halt, following the precedent the brief's own §4.1 ask already established as this repo's accepted
practice for this exact category.

---

## 5. The pure arbitration table — `FTakeControlArbitration`

`Source/TheatreCameraConsole/Private/TakeMode/FTakeControlArbitration.h/.cpp`. Zero Slate/`FKey`/
`IInputProcessor`/engine-input dependencies — only `CoreMinimal.h` (for `TOptional`, basic types). This
is the file qa-engineer unit-tests without hardware or an editor instance.

```cpp
enum class ETakeRotationAxis : uint8 { Pitch, Yaw, Roll };

enum class ETakeChannelAction : uint8
{
    Idle,
    Dolly, Truck, Pitch, Yaw, Pedestal, Roll,
    FocusDistance, FocalLength
};

enum class ERotationDrive : uint8 { Manual, Held, AimLocked };

/** INPUT -- pure data, snapshotted once at arm-time (Add-Take flow), immutable for the take's duration. */
struct FTakeControlLockState
{
    bool bFocusDistanceUnlocked = false;
    bool bFocalLengthUnlocked   = false;
    bool bAimLockEnabled        = false;   // only meaningful if bTargetDesignated is also true
    bool bTargetDesignated      = false;   // mirrors FCameraConsoleState::bEnableLookAtTracking at arm-time
    /** Operator's single reclaimed-axis pick. Consulted only when exactly one focus param is
     *  active and aim-lock is off; ignored (moot) otherwise -- see the resolution algorithm. */
    TOptional<ETakeRotationAxis> ReclaimedRotationAxis;
};

/** OUTPUT -- pure data. */
struct FTakeControlMapping
{
    ETakeChannelAction LS_X = ETakeChannelAction::Truck;
    ETakeChannelAction LS_Y = ETakeChannelAction::Dolly;
    ETakeChannelAction RS_X = ETakeChannelAction::Yaw;
    ETakeChannelAction RS_Y = ETakeChannelAction::Pitch;
    ETakeChannelAction LB   = ETakeChannelAction::Pedestal;
    ETakeChannelAction RB   = ETakeChannelAction::Pedestal;
    ETakeChannelAction LT   = ETakeChannelAction::Roll;
    ETakeChannelAction RT   = ETakeChannelAction::Roll;

    ERotationDrive PitchDrive = ERotationDrive::Manual;
    ERotationDrive YawDrive   = ERotationDrive::Manual;
    ERotationDrive RollDrive  = ERotationDrive::Manual;

    /** True -> FocusSettings.FocusMethod = Tracking this frame. False -> Manual; if additionally
     *  neither RS_Y nor LT/RT resolves to FocusDistance/FocalLength, hold-last-value (never write
     *  ManualFocusDistance), per the existing FocusMethod::Manual-never-Disabled precedent
     *  (FCameraLiveOperationContext.cpp:394, "touch it, you own it"). */
    bool bAutofocusActive = false;
};

FTakeControlMapping ResolveTakeControlMapping(const FTakeControlLockState& Locks);
```

**The algorithm, stated once, no hand-waving:**

```
ResolveTakeControlMapping(Locks):
    Mapping = defaults shown above (all rotation drives = Manual, bAutofocusActive = false)
    NumFocusActive = (Locks.bFocusDistanceUnlocked ? 1 : 0) + (Locks.bFocalLengthUnlocked ? 1 : 0)

    # --- Rotation disposition ---
    if Locks.bAimLockEnabled and Locks.bTargetDesignated:
        Pitch/Yaw/RollDrive = AimLocked
        Mapping.RS_X = Mapping.RS_Y = Idle
        Mapping.LT   = Mapping.RT   = Idle        # may be overwritten by the optics claim below
    elif NumFocusActive >= 1:
        Pitch/Yaw/RollDrive = Held               # all three freeze, unconditionally, the instant
        Mapping.RS_X = Mapping.RS_Y = Idle        # any one focus param is unlocked
        if NumFocusActive == 1 and Locks.ReclaimedRotationAxis.IsSet():
            axis = Locks.ReclaimedRotationAxis.GetValue()
            SetDrive(axis) = Manual
            Mapping.LT = Mapping.RT = ActionFor(axis)   # triggers repurposed to the chosen axis
        else:
            Mapping.LT = Mapping.RT = Idle            # default Roll-via-triggers suspended too;
                                                        # NumFocusActive==2 always overwrites this
                                                        # in the optics claim below regardless
    # else: NumFocusActive == 0 and aim-lock off -> rotation defaults stand untouched.

    # --- Optics claim (independent of, and evaluated after, the rotation branch) ---
    if NumFocusActive == 1:
        Mapping.RS_Y = Locks.bFocusDistanceUnlocked ? FocusDistance : FocalLength
        Mapping.RS_X = Idle
    elif NumFocusActive == 2:
        Mapping.RS_Y = FocusDistance                  # priority: distance takes the stick
        Mapping.RS_X = Idle
        Mapping.LT = Mapping.RT = FocalLength          # focal takes the triggers, unconditionally --
                                                         # overwrites whatever the rotation branch set,
                                                         # even under aim-lock (rotation is already fully
                                                         # spoken for there, so triggers are free either way)

    Mapping.bAutofocusActive = (NumFocusActive == 0) and Locks.bTargetDesignated

    return Mapping
```

**Named edge case, not left implicit:** when both focus params are active, the triggers are always
claimed by focal length, so the "reclaim exactly one rotation axis via the triggers" affordance is
**unavailable** — all three rotation axes are permanently `Held` with no manual override, for the
duration of that configuration. This falls directly out of the stated rules; the panel (§7) should grey
out the axis-reclaim picker whenever both focus checkboxes are ticked, rather than showing a control that
silently does nothing.

**`bAllowRoll` under aim-lock — inherited, not touched, matching existing precedent.**
`FCameraLookatTrackingSettings::bAllowRoll` (`CineCameraActor.h:64-66`, "True to allow user-defined roll")
is exactly the flag that makes the brief's "fully overrides pitch/yaw/roll" claim true when `false`
(engine's native look-at default). Take-mode does **not** set it — it inherits whatever the Pick-Target
flow last left it as, mirroring `FCameraTargetPickContext::ApplyTrackingAndClose`'s own explicit choice
not to touch it (line 236: "left as whatever the operator last set in the panel"). Disclosed consequence:
if the operator had earlier set `bAllowRoll=true` via the panel, aim-lock's roll override is not actually
total — roll stays free. Two-way, cheap to override later if this surprises anyone (§11).

---

## 6. Autofocus target resolution — see §0.4

Fully resolved above; no new resolution path, no `GetGeneratedComponent` call. `bAutofocusActive` (§5)
gates `FocusSettings.FocusMethod = Tracking` vs `Manual`; when `Manual` and no focus channel is
manually driven either, `ManualFocusDistance` is simply never written this frame (hold-last-value,
matching the `::Manual`-never-`::Disabled` precedent cited throughout this doc and the brief).

---

## 7. Panel changes — 3-tab restructure + Add-Take flow

### 7.1 Tab restructure — reuse the five existing section builders, swap only the outer chrome

`SCameraConsolePanel::Construct` currently lays all five `BuildXSection()` calls into one `SScrollBox`
(lines 184-206). Replace with a `SWidgetSwitcher` (stock Slate, zero new asset) driven by three tab-header
buttons built from the already-shipped `STheatreIconButton` (`bFlat=true`, `DefaultBtnColor` swapped to
`Theatre.Colours.Accent` when active — the same active/inactive color affordance `OnCommitPoseClicked`'s
button already uses elsewhere in this file) — no new widget, no new token:

| Tab | Contains (each still its own `SScrollBox` wrapping the unmodified builders) |
|---|---|
| **Body & Sensor** | `BuildBodySection()`, `BuildSensorModeSection()` — unchanged bodies |
| **Lens & Pose** | `BuildLensSection()`, `BuildPoseSection()` (+ new Add-Take control, §7.2) — unchanged bodies, one addition |
| **Guides** | `BuildGuidesSection()` — unchanged body |

None of the five `BuildXSection()` methods change their own internals — only `Construct()`'s outer
`SScrollBox`-of-five becomes a 3-way `SWidgetSwitcher` of per-tab `SScrollBox`es, each holding the
subset above. `ActiveTabIndex` is a new `int32` member, defaulting to 0 (Body & Sensor), set by each
tab-header button's `OnClicked`.

### 7.2 Add-Take flow (Lens & Pose tab, appended after `BuildPoseSection()`'s existing content)

New method `SCameraConsolePanel::BuildAddTakeSection()`, an `SExpandableArea` matching the existing five
(same `Theatre.Panels.Background` border fix from Doc 16 §5.2, same `STheatreSubHeaderStrip` header
idiom). Contents, in order:

1. **VCam / Controller choice** — two `STheatreIconButton`s (segmented-by-color, same idiom as the tab
   headers above); "VCam" routes to the existing, untouched `UTheatreVCamTake::StartCapture()` path
   (`Source/Theatre/Public/TimelineObjects/TheatreVCamTake.h`) — out of scope for this pass, wired only
   as the sibling choice the brief's "vcam/controller choice" phrase names. "Controller" reveals the
   lock-configuration block below.
2. **Lock-configuration block** (Controller path only): two `STheatreIconToggleButton`s
   (`Source/TheatreSlateStyle/Public/Widgets/STheatreIconToggleButton.h`, already shipped — reused
   exactly as the Guides section's Safe-Areas/Aspect-Mattes toggles already use it, `.Label`/`.bIsToggled`/
   `.OnToggled`) for "Focus Distance" / "Focal Length"; one more for "Auto-Orient" (aim-lock, disabled/
   greyed via `IsEnabled_Lambda` unless `State->bEnableLookAtTracking` is true — a target must already be
   designated via Pick Target before aim-lock can be armed, per §5); a 3-way axis picker (Pitch/Yaw/Roll,
   same tab-header segmented idiom) for the single reclaimed rotation axis, enabled only when exactly one
   focus checkbox is ticked and Auto-Orient is off, per §5's named edge case.
3. **Arm button** — `STheatreIconButton` labeled "Arm Take", builds an `FTakeControlLockState` snapshot
   from the three toggles + axis picker + `State->bEnableLookAtTracking`, and pushes
   `FCameraTakeRecordingContext` per §1/§3.

### 7.3 Lock icons — glyph approach, citing the established precedent directly

Doc 17 §4.2 already resolved this exact question for the HUD's stick/trigger glyphs: "don't add new icon
art at all... plain characters via `STextBlock`... no new `.svg`/`.png` asset, no new `FSlateBrush`
registration." Applying the identical resolution here: the lock affordances are the already-shipped
`STheatreIconToggleButton` instances from §7.2, whose `.Label` text is simply prefixed with a plain
Unicode glyph distinguishing locked/held (`●`) from live/unlocked (`○`) state — **not** passed through
that widget's `.Icon` slot (which wants an `FSlateBrush*`, i.e. new art, and is deliberately left unused
here for exactly the reason Doc 17 §4.2 avoided it). Applies to all 8 controls the brief names (6 motion
axes' worth of context via the axis-reclaim picker, plus Focus Distance/Focal Length, plus Auto-Orient) —
no 9th control needed since the per-axis lock state is fully implied by which of the two focus toggles
and the axis picker are set, per §5; there is no independent "lock" toggle per rotation axis to render an
icon for beyond the 3-way picker itself.

**Checkpoint, not resolved here** (mirrors Doc 17 §4.2's own unresolved strikethrough item): `●`/`○` are
this doc's placeholder pick for "obviously monochrome, guaranteed glyph coverage in the default Slate
font" — visually confirm they read clearly at the panel's control-row font size before treating this as
final; swap-cost is one string literal if they don't.

### 7.4 Empty-state (Body & Sensor, zero compatible sensor modes)

Beyond §2.2's crash guard: when `SelectedBody->Modes.Num() == 0`, `RebuildModeList()` should populate
`FilteredModes` as empty (it already will, naturally, once `SelectedBody`'s own list is empty — no new
branch needed there) and the Sensor-Mode list view's area should render a single, non-interactive
`STextBlock` reading "No compatible sensor modes" (`Theatre.Colours.TextMuted`) in place of an empty
`SListView`, via the same `SWidgetSwitcher`-on-`FilteredModes.Num()` idiom already common in this
codebase for "list vs. empty label" — cheap, two-way, no data model change.

---

## 8. Forward-looking note — NOT THIS PASS — Enhanced-Input-styled successor, ADR-seed

The user's stated long-term direction is first-class, editor-authorable "Input Atoms"/"Mappings" mapped
onto Theatre's camera-console actions, in the spirit of Enhanced Input but without actually adopting
Enhanced Input assets (standing constraint, unchanged, not revisited here). This pass's structure is
already the right shape to migrate from later, without a rewrite, specifically because:

- **`ETakeChannelAction` (§5) is already a pure logical-action enum, decoupled from `EPhysicalChannel`
  exactly the way the live rig's `ELogicalParam` is decoupled from its own 6 channels (Doc 14 §4.1).** A
  future "Mapping" data asset would replace the *fixed* channel→action table in `FTakeControlMapping`'s
  defaults with an *authored* one; `ResolveTakeControlMapping`'s lock-arbitration logic does not need to
  change at all, since it already operates purely on `ETakeChannelAction` values, never on raw `FKey`s.
- **The pure/impure split (§5's `FTakeControlArbitration` vs. §3's `FCameraTakeRecordingContext`) is the
  exact seam a future "Input Atom" resolver would slot into** — the impure shim's only job would change
  from "poll 6 fixed `FKey`s" to "poll whatever the authored Mapping asset names," while the pure
  arbitration function's contract (`FTakeControlLockState` in, `FTakeControlMapping` out) would not need
  to change at all.
- **Not done now, deliberately:** no data asset, no `UDataAsset`/`UPrimaryDataAsset` for "Input Atoms," no
  editor-authoring UI, no attempt to make `FTakeControlLockState`/`FTakeControlMapping` themselves
  `UPROPERTY`-reflected or Blueprint-exposed. Introducing any of that now would be scope creep against an
  explicit "do NOT build this now" instruction, and premature — the live rig's own 10-param/6-channel
  model (Doc 14 §4) is the closer, already-shipped precedent for what an eventual unification of *both*
  systems onto one authored-mapping model would look like, and that unification is itself a bigger
  question (does the live rig's dynamic rebind algorithm and take-mode's static lock-arbitration algorithm
  become ONE resolver, or stay two?) that this pass does not have the brief to answer.

---

## 9. Judgment calls made in this pass — flagged for explicit sign-off (hard tier: named, not buried)

| # | Call | Where | Door |
|---|---|---|---|
| 1 | Root delegates to `ContextStack.Top()` first in all three `Handle*` methods (§0.3), fixing the always-first-refusal bug; the overlay's *own* independent `InputProcessors` registration is left in place, producing a harmless double-call-returning-false for unclaimed events rather than removing that registration path outright. | §0.3 | Two-way (provably harmless residue — both calls are idempotent boolean queries with no side effects on the `false` path); the fuller fix (stop registering overlays with `FTheatreInputListener` directly, have root's `Tick()` explicitly delegate too) is real but has broader blast radius than this pass's scope justifies. Flagged for awareness. |
| 2 | Repairing §0.2's dead-gamepad-code finding is a **side effect** of the delegation fix, not something separately re-verified against `FCameraTargetPickContext`'s/`FCameraMenuNavContext`'s full intended behavior. | §0.2/§0.3 | **The one call in this pass I'd want the lead to actually read and confirm, not rubber-stamp** — it changes dispatch behavior for two already-shipped, merged overlay contexts that this pass did not otherwise touch. Runtime checkpoint in §10 covers verifying it doesn't regress anything. |
| 3 | `LB`/`RB` → `Pedestal` (vertical), reusing the live rig's existing name rather than the brief's literal "Truck." | §4.1 | Two-way, brief pre-authorized this resolution method explicitly. |
| 4 | Left-stick-X → `Truck` (lateral), right-stick-X → `Yaw`, resolving a *second*, brief-introduced "pan" collision the brief itself didn't flag. | §4.2 | Two-way, same reasoning class as #3 and Doc 14 §4.2's own precedent — flagged for the lead's eyes once, not a hard halt. |
| 5 | Focus-claim priority: distance wins the stick over focal length when both are active; focal length gets the triggers only in the both-active case. | §5 | Two-way, directly transcribed from the brief's own stated rule, not invented. |
| 6 | `bAllowRoll` inherited from Pick-Target flow, never written by take-mode/aim-lock. | §5 | Two-way, matches existing `FCameraTargetPickContext` precedent exactly; disclosed consequence (aim-lock's roll override isn't total if the operator earlier set `bAllowRoll=true`) named, not hidden. |
| 7 | Recording-stop detection for auto-popping `FCameraTakeRecordingContext` is a `Tick()` poll on `UTheatreCameraTake::bIsRecording()`, not a delegate — no existing "recording stopped" delegate was found on `UTheatreCameraTake`. | §1 | Two-way; a delegate would be cleaner but is a `UTheatreCameraTake` change outside this pass's file list — noted as a clean follow-up, not blocking. |
| 8 | Lock-icon glyphs (`●`/`○`) are a placeholder pick pending a visual check, per Doc 17 §4.2's own precedent of leaving exact glyph/mechanism choices as a flagged checkpoint rather than architecture. | §7.3 | Two-way, one-string-literal cost to change. |
| 9 | 3-tab restructure uses a stock `SWidgetSwitcher` + reused `STheatreIconButton` tab headers rather than a new dedicated tab widget. | §7.1 | Two-way, cosmetic, zero new visual surface — matches this repo's established "check before adding a new widget" discipline (Doc 19 #10/#11/#13). |
| 10 | Take-mode's lock configuration is a **constructor-time immutable snapshot** — not live-editable once armed. | §3 | Structural but reversible later; directly matches the brief's own "locked-at-setup" wording, not an invented restriction. |

---

## 10. Named checkpoints for the user (nobody on this build compiles or runs the editor)

**Compile-only checkpoints:**
1. `FCameraLiveOperationContext`'s three `Handle*` methods compile with the new `ContextStack.Top()`
   delegation guard prepended — confirm `ITheatreCameraInputContext`'s `Handle*` signatures are visible
   from this file (they already are; `ContextStack` is already a member, `TheatreCameraContextStack.h`
   already included).
2. `FCameraTakeRecordingContext` and `FTakeControlArbitration` compile with zero Slate/`FKey`/
   `IInputProcessor` includes leaking into `FTakeControlArbitration.h` specifically — this is what makes
   it unit-testable without hardware; a stray `#include "InputCoreTypes.h"` or similar in that header
   would defeat the whole point of §5's pure/impure split.
3. `SCameraConsolePanel.cpp`'s `SWidgetSwitcher` restructure compiles against the five existing
   `BuildXSection()` return types unchanged (`TSharedRef<SWidget>`) — no signature changes needed on any
   of them.
4. `STheatreIconToggleButton` reuse for the lock checkboxes compiles against its actual shipped
   `SLATE_ARGUMENT`/`SLATE_EVENT` names (`.Label`, `.bIsToggled`, `.OnToggled`) — confirmed present in
   `STheatreIconToggleButton.h:36-45`, no new accessor needed.

**Runtime/manual-verification checkpoints (visual/interactive — architect cannot verify these):**
1. **Highest-value check in this pass:** with a gamepad attached, open the console, click "Pick Target...",
   select an actor in the viewport, press `A`/`B` — confirm `FCameraTargetPickContext::ConfirmTrackPrim()`/
   `Cancel()` now actually fire (§0.2's repaired dead code). Do the equivalent for D-Pad Browse
   (`FCameraMenuNavContext`) — press D-Pad Up/Down to move the cursor, `A` to confirm/drill, `B` to back
   out. Both were previously silently unreachable by gamepad; confirm they now work **and** confirm
   nothing about the live rig's own A/B/D-Pad behavior regressed when no overlay is pushed (judgment
   call #2's stated risk).
2. Arm a Controller take with nothing unlocked: confirm left stick drives dolly/lateral, right stick
   drives pitch/yaw, `LB`/`RB` drive vertical, `LT`/`RT` drive roll differential, and none of it touches
   the live rig's HUD binding readout (Doc 17) or `HeldParams` state.
3. Unlock Focus Distance only: confirm right stick now drives focus distance, all three rotation axes
   freeze at their arm-time values, and pressing X/Y (digital focus nudge) does nothing (claimed no-op,
   §1). Reclaim Roll via the axis picker: confirm `LT`/`RT` now drive roll instead of sitting idle.
4. Unlock both Focus Distance and Focal Length: confirm the axis-reclaim picker greys out (§5's named
   edge case) and `LT`/`RT` drive focal length while the stick drives focus distance.
5. Enable Auto-Orient with a target already designated via Pick Target: confirm rotation is fully
   native-look-at-driven, and that focus distance/focal length can *still* be manually unlocked
   simultaneously (§5's aim-lock/optics independence).
6. With nothing manually driving focus and a target designated, confirm `FocusMethod` reads `Tracking`
   and the focus plane visibly follows the target; with no target designated, confirm focus simply holds
   its last value (no `Manual`-mode snap, no crash).
7. Press `A` during an armed-but-not-yet-recording take: confirm it starts the actual
   `UTheatreCameraTake` recording (root's fixed record-trigger, §2.1) using the take-mode's locked
   scheme, not the live rig's dynamic one.
8. Trigger the record-trigger bug's original failure mode directly: select a camera, ensure no
   `AUsdStageActor`/current shot exists (or the actor becomes momentarily invalid via a resync), press
   `A` — confirm a toast appears and nothing crashes (§2.1).
9. Drill a D-Pad Browse session into a camera body with zero compatible sensor modes, press `A` at the
   leaf level — confirm no crash (§2.2) and the panel shows "No compatible sensor modes" (§7.4) rather
   than an empty list.
10. Open the 3-tab restructured panel — confirm all five original sections render correctly split across
    the three tabs, with no loss of any control that existed pre-restructure, and that switching tabs
    doesn't reset any in-progress D-Pad Browse or Pick-Target overlay state.
11. Visually confirm the `●`/`○` lock glyphs (§7.3) are legible at the panel's control-row font size;
    swap the literal if not.
