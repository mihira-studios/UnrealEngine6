# ADR — Camera Input-Context-Stack (replaces the Layout B/C toggle)

**Status:** Design for ratification. TIER=hard — every non-cosmetic call below was pressure-tested;
cosmetic/two-way calls are recorded as judgment calls, not escalated.
**Companion docs:** `15-camera-native-tracking-ADR.md`, `16-camera-console-panel-design.md`,
`17-camera-hud-overlay-design.md`, `18-camera-sensor-json-schema.md`, `19-camera-console-worklist.md`.
**Ground truth read directly from source** (not re-derived from the brief's paraphrase):
`Source/Theatre/Public/Input/TheatreInputSubsystem.h`, `Source/Theatre/Private/Input/TheatreInputSubsystem.cpp`,
`Source/Theatre/Private/Widgets/SViewportStatusMessage.cpp`, `Source/Theatre/Public/ITheatreViewportService.h`,
`Engine/Source/Runtime/CinematicCamera/Public/{CineCameraComponent,CineCameraSettings}.h`,
`Engine/Source/Runtime/CinematicCamera/Private/CineCameraComponent.cpp`.

---

## 0. Two corrections to the brief's own framing, verified against source

These change what I designed against, so they're called out before the ADR body rather than buried.

**(a) The "bIsCamera snapshot gap" the brief flags does NOT block the outliner launch button.**
The brief's context section says to check whether the *known* gap — "the legacy Xformable
schema-inheritance filter is inexpressible on `FNodeSnapshot`'s exact TypeName" (CLAUDE.md,
`STheatreOutliner::GetPrimCount`'s count-badge) — also blocks camera-type detection for the new
button. It does not, and the reason is concrete: `TheatreVmTypes.h:25,44` already carries a
dedicated `bool bIsCamera` field (`ENodeField::IsCamera`), populated in
`TheatreUsdPrimSource.cpp:118` via `Prim.IsA<pxr::UsdGeomCamera>()` — a **different, already-solved
bit** from the Xformable-inheritance one (`bIsXformable`, the count-badge's actual blocker).
`STimelineOutliner.cpp:410` (`PrimFilter == EPrimFiltersType::Camera && !Snapshot->bIsCamera`) and
the row-widget precedent at `STimelineOutliner.cpp:289` prove it's already load-bearing in
production. **No new snapshot bit is needed for either outliner's launch button.** (§ below, Doc
16 §2, cites both exact injection points this unlocks.)

**(b) The two existing viewport-overlay widgets in this plugin are broken in the Theatre.exe shell — do not copy their mechanism.**
`SViewportStatusMessage::CreateStatusMessageWidget` (`SViewportStatusMessage.cpp:58-66`) and
`STheatreToast::Show` (`STheatreToast.cpp:51-54`) both resolve their host via
`FLevelEditorModule::GetFirstActiveLevelViewport()` and **early-return if null** —
`SViewportStatusMessage.cpp`'s own comment admits it: *"Standalone Theatre shell has no Level
Editor viewport... Guard rather than crash. (re-hosted on the shell's viewport as follow-up work.)"*
That follow-up never landed for either widget. Concretely: **today, in Theatre.exe, camera-handler
status text and toast notifications silently don't render at all** — the guard swallows them. This
is a pre-existing bug, out of scope to fix here, but it means neither widget is valid prior art for
the new HUD. The plugin's actual up-to-date cross-host mechanism is
`ITheatreViewportService::AddViewportOverlay`/`RegisterDockPanel` (`ITheatreViewportService.h`),
already used in production by `TheatreEditor.cpp` for the Outliner, Asset Library, and Timeline
panels. Doc 17 designs the HUD against that bus, not against `SViewportStatusMessage`'s.

---

## 1. Decision: the context-stack shape

### 1.1 Interface — thin, additive over the existing `IInputProcessor` shape

No new base interface is introduced for input *handling itself*. `ITheatreSelectedActorInputHandler`
(`TheatreInputSubsystem.h:66-73`) already is "an `IInputProcessor` scoped to a selected actor" — that
shape is correct and stays. What's new is a **stack container** that owns push/pop/priority, replacing
the informal single-slot `SelectionInputProcessor` member with an ordered list, and a **shared state
blob** (`FCameraConsoleState`, per selected camera) that every pushed context reads/writes so hold-set,
current bindings, and tracking state survive across context pushes/pops.

```cpp
// New, Theatre module, Input/TheatreCameraContextStack.h
class ITheatreCameraInputContext : public ITheatreSelectedActorInputHandler
{
public:
    ITheatreCameraInputContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState)
        : ITheatreSelectedActorInputHandler(InActor), State(InState) {}
    // Called when pushed on top / when the context below it becomes top again after a pop.
    virtual void OnActivated() {}
    virtual void OnDeactivated() {}
protected:
    TSharedRef<FCameraConsoleState> State; // shared per-camera: bindings, held set, tracking target, gear
};

class FTheatreCameraContextStack
{
public:
    void Push(TSharedRef<ITheatreCameraInputContext> Ctx);   // registers with FTheatreInputListener at front
    void Pop();                                              // unregisters top, re-activates the new top
    void Reset(TSharedRef<ITheatreCameraInputContext> Root); // clears stack, installs Root (camera-select path)
    TSharedPtr<ITheatreCameraInputContext> Top() const;
private:
    TArray<TSharedRef<ITheatreCameraInputContext>> Contexts; // index 0 = top = highest priority
};
```

`FCameraConsoleState` (per selected camera, owned by `UTheatreInputSubsystem` alongside
`SelectedCameraActor`, destroyed/recreated exactly when the handler is today — `OnActorSelectionChanged`):
current 6-channel `TMap<EPhysicalChannel, ELogicalParam> Assignment`, `TSet<ELogicalParam> HeldParams`,
gear index, `bEnableLookAtTracking` mirror + target description (for the HUD, §Doc 17), all read by the
HUD overlay without it needing to reach into whichever context is currently on top.

### 1.2 Push/pop/priority semantics — answering brief item 14 directly

**Top-of-stack gets first refusal, per callback, independently** (`HandleKeyDownEvent`,
`HandleAnalogInputEvent`, etc. each resolve independently — a context can claim keys but pass through
analog, or vice versa). If it returns `true`, propagation stops for that event (occludes). If `false`,
the event flows to the next context down. **This is deliberately the exact shape
`FTheatreInputListener` already runs today** (`TheatreInputSubsystem.cpp:846-955`, the
`for (auto InputProcessor : InputProcessors) { if (Handle...()) return true; }` loop) — the stack
*is* `InputProcessors`, just now genuinely multi-entry with defined ordering, instead of the de facto
single-entry array it's been until now (only one handler is ever registered at a time today: camera
selection unregisters the previous handler before registering the new one, `OnActorSelectionChanged`
line 670-671). `FTheatreInputListener` itself needs **zero changes** — `RegisterInputProcessor`/
`UnregisterInputProcessor` already exist and already fan out this way; `FTheatreCameraContextStack`
is a thin ordering/lifecycle wrapper that calls them in the right sequence (Push = unregister nothing,
register new context at logical front by unregistering+re-registering everything below it in order —
concretely: `InputProcessors` in `FTheatreInputListener` becomes ordered by *insertion*, so Push
inserts new contexts and the stack always registers top-to-bottom at construction time; no change to
the fan-out loop itself).

**Three concrete context types**, one always resident + two transient overlays:

| Context | Lifetime | Pushed by | Popped by |
|---|---|---|---|
| `FCameraLiveOperationContext` | **Root.** Spawned on camera selection, replaces `FCameraInputHandler_LayoutB`/`_LayoutC` as ONE unified class. Lives until the camera is deselected. | `OnActorSelectionChanged` (was: spawn LayoutB/C) | Deselection (was: same) |
| `FCameraMenuNavContext` | Transient overlay. D-pad list browse for body/sensor-mode (console panel, Doc 16 §3). | Console panel's "Body" or "Sensor Mode" picker opening while a controller context exists | Panel confirm/cancel, or panel close |
| `FCameraTargetPickContext` | Transient overlay. Viewport-driven target selection (§3 below, answering brief item 8). | Console panel's "Pick Target…" button | Confirm/Cancel inside the context |

Global, camera-independent hotkeys (pilot toggle `C`, cycle camera `[`/`]`) stay exactly where they
are today — bound in `FTheatreInputListener::HandleKeyDownEvent` **after** the fan-out
(`TheatreInputSubsystem.cpp:883-910`). They are keyboard, not gamepad, and are orthogonal to which
camera-context is on top; nothing here touches that code path.

### 1.3 Why this is a two-way door (not escalated)

The stack shape is pure in-memory C++ state, invented fresh for this feature (today's "stack" is a
one-entry fiction) — there is no persisted schema, no cross-process contract, no serialized format.
Getting the push/pop ordering wrong is a compile-time-visible, same-day fix. Per `pushback-core`,
rigor is spent on the one-way doors below (§4, §5), not here.

---

## 2. Layout B/C fate — resolved, with rationale (brief item 12)

**Steelman of keeping both layouts as-is alongside the new model:** an operator who's muscle-memorized
Speed Gears or Trigger Throttle loses nothing, and the new dynamic-rebinding system could simply be a
third, opt-in mode. **Attack:** both legacy layouts bake **fixed axis assignments** (LT/RT=crane in B,
DPad U/D=crane in C, etc.) directly into their `TickExtended()`/`HandleKeyDownEvent()` overrides — that
is exactly the thing item 5's dynamic-rebinding system exists to replace. Keeping them "alongside"
would mean the operator picks between a world where axes are fixed and a world where they float,
which is a strictly worse mental model than one world, and it does not remove the channel-budget
problem below — it just makes it optional.

**The real constraint, verified by counting:** the "must keep working, unchanged" hotkeys (item 12's
list) already claim `A`, `B`, `X`, `Y`, `R3`, `L3`, `Share`. That leaves exactly **`LB`, `RB`,
`DPad-Up/Down/Left/Right`** — six digital inputs — unclaimed by anything on the preserve-list. Six is
**exactly** the number of physical continuous channels (§4), which is what the hold-toggle mechanism
(§4.2) needs one digital input per channel for. **There is no room left for a separate, fixed
gear-shift or throttle/brake input scheme** — LB/RB and the D-pad are now the hold-toggles, not free
for anything else, under the new model.

**Resolution:**
1. **Speed Gears' discrete 5-step multiplier table survives** (`GearSpeeds`/`GearNames`,
   `TheatreInputSubsystem.cpp:359-362`, verbatim, unchanged) as the **sole** speed-scaling mechanism.
   Trigger Throttle's continuous RT/LT-driven scheme is **retired outright** — its physical channels
   are now busy carrying real logical params (focal/focus/sensor-shift/pedestal) under the dynamic
   model, and a continuous throttle scheme has no channel left to live on without permanently
   reserving one, which is precisely what item 5 says to stop doing.
2. Speed Gears is re-triggered as a **modifier chord**: hold `Gamepad_Special_Right` (was: layout
   switch — see below) + tap `LB`/`RB` = gear down/up, reusing the exact `CurrentGear` clamp logic.
   `LB`/`RB` alone (Special_Right not held) keep their new meaning (hold-toggle on `LS_X`/`LS_Y`, §4.2).
   This is a standard modifier-chord pattern; the live-operation context checks
   `SlateApp.GetModifierKeys()`-equivalent gamepad state (Special_Right currently down) before routing
   LB/RB, so the two meanings never collide ambiguously.
3. The multiplier applies **exactly where it does today and nowhere new**: only to
   `MovementInput`/`VerticalInput`-derived translation speed (`Tick()`'s `Speed = GetSpeedMultiplier()
   * 100.f`, applied to `AddActorLocalOffset`/`AddActorWorldOffset`/the vertical branch). Rotation and
   optical channels are **not** speed-scaled — this isn't a new restriction, it's the literal existing
   behavior (`GetSpeedMultiplier()` is never read outside the translation/vertical branches in
   `FCameraInputHandlerBase::Tick`, verified above).
4. `Gamepad_Special_Right` changes role from "SwitchLayout" (dead — "Layout" as a concept no longer
   exists, so there is nothing to regress: item 12 itself invites this) to "gear-modifier chord hold."
   `UTheatreInputSubsystem::SwitchLayout()` is deleted; `CVarCameraLayout` is deleted.

**Judgment call, recorded:** the LB/RB↔Special_Right chord and the retirement of Trigger Throttle
(vs. e.g. keeping both schemes selectable from the console UI as a settings dropdown with no gamepad
binding) are mine. Trigger Throttle's *name and identity* end here; if the user wants a
throttle-feel speed control back, it can be re-added as a console-only (mouse) control with zero
gamepad-channel cost — flagged in Doc 19 for the orchestrator to raise.

---

## 3. Hotkey / behavior preservation table (item 1's literal "no regression" bar)

| Input | Today (`TheatreInputSubsystem.cpp`) | Under this design |
|---|---|---|
| `Gamepad_LeftY`/`LeftX` | `MovementInput.Y`/`.X` accumulate (base handler, both layouts) | Routed through `Assignment[LS_Y]`/`[LS_X]` to whichever logical param currently owns that channel (default: dolly/truck) — same accumulate-then-zero-per-Tick shape |
| `Gamepad_RightY`/`RightX` | `CameraInput.Y`/`.X` accumulate | Routed through `Assignment[RS_Y]`/`[RS_X]` (default: tilt/pan) |
| `Gamepad_LeftTriggerAxis`/`RightTriggerAxis` | Layout-specific (crane in B, throttle in C) | Routed through `Assignment[LT]`/`[RT]` (default: pedestal via complementary pairing, §4.3) |
| `Gamepad_RightThumbstick` (R3) | `bAxisLocked` toggle, unrelated "Lock" concept — **not renamed, not touched** | Unchanged, verbatim (line 219-227) |
| `Gamepad_Special_Left` (Share) | `bHorizontalMovement` toggle | Unchanged, verbatim (line 229-237) |
| `Gamepad_Special_Right` (View) | `SwitchLayout()` | **Repurposed**: gear-modifier chord hold (§2.2) |
| `Gamepad_FaceButton_Left`/`Top` (X/Y) | Focus near/far, sets `FocusMethod=Manual` while held | Unchanged, verbatim (line 204-205, 308-309) — see §Doc 15 for why this is the precedent for tracking-override |
| `Gamepad_FaceButton_Bottom`/`Right` (A/B) | Record start/stop, cancel | Unchanged, verbatim (line 252-301) — occluded only while `FCameraMenuNavContext`/`FCameraTargetPickContext` is on top (§1.2) |
| `Gamepad_LeftThumbstick` (L3) | Recentre pitch/roll to 0 | Unchanged, verbatim (line 207-217) |
| `Gamepad_LeftShoulder`/`RightShoulder` (LB/RB) | Gear shift (B) / zoom (C) | **New**: hold-toggle on `LS_X`/`LS_Y` alone; gear-step when chorded with Special_Right (§2.2, §4.2) |
| `Gamepad_DPad_*` | Roll/zoom (B) / crane/roll (C) | **New**: hold-toggle on `RS_X`/`RS_Y`/`LT`/`RT` (§4.2) |
| `C` key | Pilot toggle | Unchanged (`FTheatreInputListener`, line 883-893) |
| `[`/`]` keys | Cycle camera | Unchanged (line 896-910) |

---

## 4. The 10-logical-param / 6-physical-channel model and the anti-flicker rebinding algorithm

### 4.1 Verified channel inventory (engine source, not assumed)

| Logical param | Native UE property driven, per-tick | Verified at |
|---|---|---|
| Dolly / Truck / Pedestal | `AddActorLocalOffset`/`AddActorWorldOffset` (existing `MovementInput`/`VerticalInput` shape) | `TheatreInputSubsystem.cpp:148-164` (unchanged mechanism) |
| Pan / Tilt / Roll | `Actor->SetActorRotation()` off `CameraInput.X/Y/Z` (existing shape) | `TheatreInputSubsystem.cpp:142-146` |
| Focal | `UCineCameraComponent::CurrentFocalLength` (mm) via `SetCurrentFocalLength()` — **not** the base handler's generic `Camera->SetFieldOfView()`, which stays byte-for-byte as-is for nothing since ZoomInput is retired (see below) | `CineCameraComponent.h:64-66,100` |
| Focus | `FocusSettings.ManualFocusDistance`, `FocusMethod=Manual` while driven (existing shape, unchanged) | `TheatreInputSubsystem.cpp:174-193` |
| Sensor-shift H/V | `Filmback.SensorHorizontalOffset`/`SensorVerticalOffset` (mm) — confirmed **live, per-tick-consumed**, not vestigial: `GetHorizontalProjectionOffset()`/`GetVerticalProjectionOffset()` read them every `GetCameraView()` call and feed `DesiredView.OffCenterProjectionOffset` | `CineCameraSettings.h:27-33`, `CineCameraComponent.cpp:333-364,603-604` |

**Judgment call, recorded:** "focal" as a logical param drives `CurrentFocalLength` (mm), not the
base handler's `SetFieldOfView` (degrees). This matches the CLAUDE.md Agent Surface convention
(lens/focal always mm) and the JSON sensor DB's own units (Doc 18). The existing `ZoomInput`/
`SetFieldOfView` code path in `FCameraInputHandlerBase::Tick` is **retired** along with Layout B/C
(nothing else in the preserve-list uses it) rather than kept as a second, parallel zoom mechanism.

### 4.2 Hold-toggle → physical-channel mapping (fixed table, my call — see Doc 19 for the flag)

| Button | Physical channel held |
|---|---|
| `LB` | `LS_X` |
| `RB` | `LS_Y` |
| `DPad_Left` | `RS_X` |
| `DPad_Up` | `RS_Y` |
| `DPad_Right` | `LT` |
| `DPad_Down` | `RT` |

This mapping is a **two-way door**, not an over-engineering-guard trigger: a wrong button-to-channel
pairing is immediately visible in the HUD readout (Doc 17) the first time it's pressed, and is a
one-line table edit to change — it does not produce silently-plausible-wrong *data*, only an
ergonomic choice the operator can object to on sight. Persistent toggle (press-to-hold-on,
press-again-to-release), matching the existing `bAxisLocked`/`bHorizontalMovement` precedent exactly
— **not** momentary-while-held.

### 4.3 Default assignment and priority order

Fixed priority order (index 0 = first to claim a freed channel), my call, recorded:

```
0 Pan   1 Tilt   2 Dolly   3 Truck   4 Pedestal   5 Roll
6 Focus 7 Focal  8 SensorShiftH   9 SensorShiftV
```

Default (nothing held): `LS_Y=Dolly, LS_X=Truck, RS_Y=Tilt, RS_X=Pan`. `LT`/`RT` default to a
**complementary pair on Pedestal** (`RT` increases, `LT` decreases) — this generalizes, rather than
invents, the existing LT/RT-complementary-pair idiom already used by both Layout B (crane) and Layout
C (throttle: `RightTriggerAxis` add / `LeftTriggerAxis` subtract into one signed accumulator,
`TheatreInputSubsystem.cpp:427-436,534-543`). Roll has **no default physical channel** — it is
optical-tier-adjacent by having no stick slot in the 4-stick-axis default set, and only acquires a
channel once one is freed by a hold (matching its being ranked above Focus but below the 4
stick-claimed params in §4.3's order... — see note below on this exact edge case).

**Note on the Roll/Pedestal edge case:** with only 4 stick axes defaulting to
Dolly/Truck/Tilt/Pan and both triggers paired onto Pedestal, Roll (priority 5) has no default
channel — the same is true of Focus/Focal/SensorShiftH/V (6-9). This is intended: the default state
gives the operator the 4-DOF stick feel they already have today, plus bidirectional crane, and Roll
joins the "must free a channel to get me" pool alongside optical, exactly where item 4's framing
("10 logical params contending for 6 channels") puts it. If the trigger-pairing heuristic (§4.4)
instead frees one trigger individually (e.g. only `LT` vacates), the freed single trigger takes
whatever the priority order says is next **as a unidirectional nudge** (§4.4) — most likely Roll,
since it's next in line after the four stick-claimed core params.

### 4.4 Trigger complementary-pairing heuristic

When a hold-toggle vacates a trigger channel (`LT` or `RT` alone), the rebind check first asks: *is
the other trigger currently bound to the same logical param, and is that param still eligible
(unheld)?* If yes, do nothing extra — the pairing already exists, only the freed trigger's own
reassignment proceeds normally. If the vacated trigger was one half of a complementary pair and the
partner is **also** about to be reassigned in the same event (both triggers held simultaneously,
e.g. holding all of Pedestal at once), both triggers reassign independently per §4.5 and may or may
not re-pair depending on what's next in the priority queue — no special-cased re-pairing forcing is
attempted beyond the initial default. A single trigger bound alone to a bidirectional param (no
partner) drives it **unidirectionally only** (increase-only) — this is a disclosed, HUD-visible
degraded mode (Doc 17 shows "RT → Focus (+ only)" in that case), not a silent limitation.

### 4.5 The rebind algorithm — precise, stated once, no hand-waving (item 5)

State, per selected camera (lives in `FCameraConsoleState`):
```
Assignment: Channel -> LogicalParam   // exactly one entry per non-vacant channel; always ≤ 6 entries
Held: set<LogicalParam>
```

**Trigger: a hold-toggle button transitions OFF→ON (rising edge only).**
```
OnHoldToggleOn(Channel):
    Param = Assignment.get(Channel)          // may be absent if channel was already vacant
    if Param is not null:
        Held.add(Param)
        Assignment.remove(Channel)           // channel is now vacant
    Candidate = highest-priority param in (AllParams - Held - Assignment.values())
    if Candidate exists:
        Assignment[Channel] = Candidate
    # else: channel stays vacant — every remaining eligible param already has a channel,
    #       or no eligible params remain. Correct, not a bug: "no idle channel while
    #       unlocked params remain" (item 5) is satisfied because none remain.
```

**Trigger: a hold-toggle button transitions ON→OFF (persistent-toggle release).**
```
OnHoldToggleOff(Channel's paired Param):
    Held.remove(Param)
    # Deliberately NO reassignment here. Param re-enters the eligible pool and waits its
    # turn — it reclaims a channel only the next time SOME OTHER hold-toggle vacates one
    # and Param is that event's highest-priority eligible candidate.
```

**Why this is flicker-free, stated as an invariant:** at most one `Assignment` entry changes per
hold-toggle-ON event; hold-toggle-OFF events **never** trigger a reassignment. A channel/param
binding that is not the direct subject of the current event's vacancy is *provably* untouched by it —
there is no cascading re-shuffle, no per-frame recomputation, and no scenario where releasing one hold
bumps a second, unrelated channel. Rapid on/off toggling of the same button is therefore also
flicker-free: ON reassigns once; OFF does nothing; a second ON either re-reassigns that same channel
(if its current occupant is still eligible... it won't be, since it's still Held until explicitly
un-held) or is a no-op if the channel is already vacant with nothing eligible left.

**Trade-off, disclosed rather than hidden:** un-holding a param does not "snap back" to its original
channel. The HUD (Doc 17) shows live bindings at all times specifically so this is never a silent
surprise — the operator sees immediately that an unheld param is waiting for a channel rather than
assuming it's live again.

### 4.6 What Tick() does with a param that currently has no channel

Nothing — no special-case code. `HandleAnalogInputEvent` only ever writes into whichever
`ELogicalParam` accumulator `Assignment` currently maps a channel to; an unassigned param's
accumulator is never touched, stays at its zero-init value, and `Tick()`'s existing
"zero every accumulator at end of frame" pattern (`TheatreInputSubsystem.cpp:196-199`, unchanged)
means an unassigned param simply never moves. `Held` params are automatically excluded because they
have no `Assignment` entry by construction (§4.5 removes it at the moment of holding) — no defensive
double-check needed.

---

## 5. Naming discipline (item 10)

`Held`/`bHeld`/hold-toggle in all new code — never "lock." `bEnableLookAtTracking`/`Tracking` in all
new code for the native-tracking concept (Doc 15) — never "lock." The pre-existing `bAxisLocked`
(R3, axis-snap) is an unrelated, already-shipped concept that happens to use "Lock" in its name; it is
preserved verbatim and is explicitly **not** related to either Hold or Track — call this out in code
review so nobody conflates the three.
