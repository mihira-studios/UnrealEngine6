# Task K — HUD atlas hidden in Set Design + camera-mode-scoped dynamic viewport sizing

## Item 2 — mode-switch flag/reactivity found, and the gap that forced a small addition

**The real flag:** `FTheatreEditorModule::bIsShotDesignMode` (`Source\TheatreEditor\Public\TheatreEditor.h`
line 198) — a **plain private bool**, not an enum. Set in exactly one place:
`BuildModeSwitch()`'s `OnSwitched_Lambda` (`TheatreEditor.cpp`, both branches). **No delegate, no
change-notification of any kind.** Every other reaction to the mode switch (`SetAssetLibraryChipVisible`,
`SetTimelinePanelVisible`, `UTheatreStatics::EnterShotDesign/ExitShotDesign`, `EnterSceneMode`/
`ExitSceneMode`) is inlined directly in that same lambda — there is no "subscribe to mode changes"
mechanism anywhere in the codebase to reuse.

**The blocking problem:** `bIsShotDesignMode` is private to `FTheatreEditorModule`
(`TheatreEditor` module). `SCameraHudOverlay`/`FCameraLiveOperationContext` live in
`TheatreCameraConsole`, and the *dependency direction is `TheatreEditor` → `TheatreCameraConsole`*
(confirmed via `TheatreEditor.Build.cs`) — so `TheatreCameraConsole` cannot link `TheatreEditor` at
all; that would be circular. The flag is architecturally unreachable from where the fix has to live,
not just hidden behind missing plumbing.

**What I did:** added a minimal plain-bool mirror on `UTheatreStatics` (`Theatre` module — the one
module both `TheatreEditor` and `TheatreCameraConsole` already depend on):
`UTheatreStatics::IsShotDesignMode()` / `SetShotDesignModeFlag(bool)`. `OnSwitched`'s two branches
now call the setter right next to the existing `bIsShotDesignMode = true/false` line — still the
single place the mode changes. This is **not a new mechanism** (no delegate/broadcast added — it's
still a plain queryable bool, matching what `bIsShotDesignMode` already was), just widening that
plain bool's reach across the module boundary the same way `UTheatreStatics` already brokers
`EnterShotDesign`/`ExitShotDesign`. Flagging this per pushback-core: it's a two-way door (trivially
removable), and I judged it in-scope because the alternative — reading `bTimelinePanelRegistered`
as a proxy for "Shot Design" — is explicitly warned against by `TheatreEditor.h`'s own comment
("Distinct from `bTimelinePanelRegistered` ... this is the authority for MODE-GATED OPERATIONS").
Using the correlated flag for a mode-gated behavior (hiding the atlas) is exactly what that comment
tells you not to do.

**Reactivity used:** no `FTSTicker` poll needed. `SCameraHudOverlay::Construct()`'s `ChildSlot`
`SOverlay` `Visibility` is now `TAttribute<EVisibility>::CreateLambda([](){ return
UTheatreStatics::IsShotDesignMode() ? Collapsed : SelfHitTestInvisible; })` — re-evaluated every
layout pass, the exact same live-query idiom this same widget's `BottomClearance` `Padding` attribute
already uses two lines below (`GetDockEdgeChromeExtent`). This reacts within a frame of the mode
switch while the atlas stays mounted, satisfying "must disappear immediately."

**Not touched:** mount point (`AddViewportOverlay`/`RemoveViewportOverlay` still fire only from
`FCameraLiveOperationContext::OnActivated`/`OnDeactivated`, keyed to camera selection, unchanged).

### Files changed
- `Source\Theatre\Public\TheatreStatics.h` — added `IsShotDesignMode()` / `SetShotDesignModeFlag(bool)`.
- `Source\Theatre\Private\TheatreStatics.cpp` — backing `static bool` + the two functions.
- `Source\TheatreEditor\Private\TheatreEditor.cpp` — one `UTheatreStatics::SetShotDesignModeFlag(...)`
  call added next to each of the two existing `bIsShotDesignMode = ...` assignments in `OnSwitched`.
- `Source\TheatreCameraConsole\Private\Widgets\SCameraHudOverlay.cpp` — added `#include "TheatreStatics.h"`;
  changed the `ChildSlot` `SOverlay`'s `Visibility` from a constant to the mode-gated `TAttribute`.

## Item 3 — Timeline/viewport relationship found, and what was actually additive

**Confirmed:** `bDisplaceViewport` is a per-panel field on the **shared** `FTheatreDockPanelDesc`
struct (`ITheatreViewportService.h`), used identically by every registered panel (Outliner, Asset
Library, Timeline, Camera Console). It is **not** Timeline-specific. Every panel registered today
sets it `false` — the `bDisplaceViewport=true` code path in `STheatreChipDock::BuildInterior`
(`WrapDisplace`, which restructures `Interior` into nested `V/HBox`es to actually shrink the
viewport) is **currently dead/unexercised** for every Theatre panel. Flipping Timeline's descriptor
to `bDisplaceViewport=true` would have been the "obvious" fix but would (a) require
re-registering the panel every time camera mode toggles, and (b) exercise, for the first time, a
structural path shared by all panels — exactly the kind of sweeping change the brief said to stop
and report rather than make.

**What I found instead, additive:** in `BuildInterior`, the viewport itself
(`Center->AddSlot()[ Viewport.ToSharedRef() ]`) is added as a plain unconstrained fill slot with
zero padding, regardless of any panel's state — panels only affect *their own* floating position via
`EdgeReserve`/`EdgeOccupancy`, never the viewport slot. So I did not need to touch
`bDisplaceViewport`, `EdgeReserve`, `EdgeOccupancy`, or `WrapDisplace` at all — I only added a
**bound `Padding` `TAttribute<FMargin>`** on the viewport's own slot, gated behind camera mode:
zero margin when camera mode is off (byte-for-byte today's behavior in every other mode), and
`FMargin(0,0,0, GetEdgeChromeExtent(Bottom))` when camera mode is on — `GetEdgeChromeExtent` is the
already-existing, already-documented, edge-agnostic query ("clear the Asset Library in Set Design
and the Timeline in Shot Design... without naming either") that returns the open panel's extent, or
the collapsed drawer tab's small footprint, or 0 if nothing is docked there. This is genuinely
**additive** — no other panel's region math changed. **I did not have to stop/escalate for Item 3.**

**Camera-mode signal — the harder cross-boundary problem:** the brief's suggested signal,
`bConsoleDrivingPilot`/`BeginConsolePilot`, is a *private* member of `FTheatreCameraConsoleModule`
— a **plugin DLL**. `STheatreChipDock::BuildInterior` lives in `TheatreEditorLauncher`, the **.exe**.
Every existing cross-boundary bus in this codebase goes launcher-implements/plugin-queries
(`ITheatreViewportService`) or plugin-implements/Theatre-module-queries
(`ITheatreCameraHandlerFactory`, consumed today only by `Theatre`'s `TheatreInputSubsystem`, never
by the launcher). Nothing already lets the **launcher** reach **into** a plugin DLL's state — that
is exactly the direction `ITheatreViewportService.h`'s own header comment says is hard ("a plugin
DLL cannot link the launcher"). I resolved this by **extending the existing
`ITheatreCameraHandlerFactory` interface** (already plugin-implemented, already reachable
include-path-only from the launcher via the same `PrivateIncludePathModuleNames.Add("Theatre")` line
that backs `ITheatreViewportService.h`) with one new method, `IsCameraModeActive()`, implemented
inline in `FTheatreCameraConsoleModule` as `return bConsoleDrivingPilot;`. This reuses the exact
`IModularFeatures` broker mechanism already used twice in this codebase, walked in a direction it
hasn't been walked before. Two-way door (one method, trivially removable) — flagging per
pushback-core rather than treating it as free.

**Judgment call, disclosed:** `GetEdgeChromeExtent(Bottom)` is edge-agnostic by the API's own design,
so the viewport now also reserves space for the **Asset Library** if camera mode happens to be active
during **Set Design** (the console's pilot lock is not itself restricted to Shot Design — that's
exactly why Item 2 exists as a bug). The brief titled this "Timeline-state-aware... camera mode
ONLY," which reads Timeline-specific; I generalized to "whatever's docked at Bottom" because (a) it
reuses the sanctioned API instead of a hand-rolled Timeline-only check, and (b) it's strictly more
correct/consistent. This is a visible, easily-QA'd difference either way (not a silently-wrong
data value), so I did not halt on it, but it's a real fork — happy to restrict to Timeline-only if
you want it scoped tighter.

### Files changed
- `Source\Theatre\Public\Input\ITheatreCameraHandlerFactory.h` — added
  `virtual bool IsCameraModeActive() const = 0;`.
- `Source\TheatreCameraConsole\Public\TheatreCameraConsoleModule.h` — added the inline override
  returning `bConsoleDrivingPilot`.
- `Engine\Source\Programs\TheatreEditor\Source\TheatreEditorLauncher\Private\STheatreChipDock.cpp` —
  added `#include "Input/ITheatreCameraHandlerFactory.h"`; wrapped the viewport's `Center->AddSlot()`
  with the camera-mode-gated `Padding` `TAttribute<FMargin>` described above. No other panel's
  layout code touched.

**Not touched:** `bDisplaceViewport`, `EdgeReserve`, `EdgeOccupancy`, `WrapDisplace`,
`MakeTimelineDockDesc`/`MakeAssetLibraryDockDesc`, letterbox/aspect-ratio math anywhere.

## Compile-risk / runtime checkpoints (not build-verified — standing constraint honored, no build run, no editor launch)

1. `FMargin` has no `Zero()` static in this engine's `Layout/Margin.h` (checked via grep, Tier-3
   unreal-reference) — used `FMargin(0.f)` instead, matching the uniform-margin constructor already
   used elsewhere in `STheatreChipDock.cpp` (`FMargin Pad(FloatPadding)`).
2. `TAttribute<FMargin>` / `TAttribute<EVisibility>` on `SOverlay::FSlot::Padding` /
   `SWidget::Visibility` — both are standard `SLATE_ATTRIBUTE`-backed properties; not compiled here.
3. **Item 2 runtime checkpoint:** open the camera console (atlas visible) while in Shot Design,
   switch the Set/Shot toggle to Set Design with the console still open — confirm the atlas
   (guide layers + binding readout) vanishes immediately, not just on next camera reselect. Switch
   back to Shot Design and confirm it reappears.
4. **Item 3 runtime checkpoint:** pilot a camera via the console in Shot Design with the Timeline
   expanded — confirm the viewport is smaller than full height. Collapse the Timeline drawer (via its
   own chip) — confirm the viewport grows. Expand it again — confirm it shrinks back. Switch to Set
   Design (camera mode off) — confirm viewport sizing reverts to today's fixed/unconstrained
   behavior, i.e. no bottom padding regardless of the Asset Library's open/closed state.
5. **Item 3 secondary checkpoint (the disclosed generalization above):** with the console still
   piloting a camera, switch to Set Design and toggle the Asset Library open/closed — confirm the
   viewport now also paddings/grows against it. If this is unwanted, say so and I'll restrict
   `GetEdgeChromeExtent` gating to the Timeline panel id specifically.
6. Both `ITheatreCameraHandlerFactory.h` and `TheatreStatics.h` changes are additive (new virtual /
   new static methods) — no existing signature changed, so no other caller of either interface
   should need updating. Not verified by a build.

## Item 3 correction — narrowed to Timeline-only (post-landing follow-up)

The disclosed generalization at the end of Item 3 above (checkpoint 5) was flagged as
untested/unrequested scope and has been narrowed per instruction.

**Exact lambda changed:** `STheatreChipDock::BuildInterior()`
(`Engine\Source\Programs\TheatreEditor\Source\TheatreEditorLauncher\Private\STheatreChipDock.cpp`,
the `Center->AddSlot().Padding(TAttribute<FMargin>::CreateLambda([this]() -> FMargin { ... }))` wrapping
`Viewport.ToSharedRef()`). Added one more early-out between the existing camera-mode check and the
`GetEdgeChromeExtent(Bottom)` return:

```cpp
if (!IsPanelOpen(FName("TheatreTimeline")))
{
    return FMargin(0.f);
}
```

**Pattern reused, not invented:** `FTheatreViewportService::IsDockPanelOpen(Id)`
(`TheatreViewportService.cpp` line 79) is defined as exactly `Pinned->IsPanelOpen(Id)` where `Pinned`
is the `STheatreChipDock` this lambda already lives inside — so calling `IsPanelOpen(FName(...))`
directly here (no `VS->` indirection needed, we're already inside the backing class) is the identical
check `TheatreEditor.cpp`'s `MountMediaPanelOverlay` makes via
`VS->IsDockPanelOpen(FName("TheatreAssetLibrary")) || VS->IsDockPanelOpen(FName("TheatreTimeline"))`
— just the Timeline-only half of that OR, applied in-class. Same string literal (`"TheatreTimeline"`)
as every other existing call site (`TheatreEditor.cpp` lines 657/849, `TheatreCameraConsoleModule.cpp`).

**Confirmed (by inspection, not build):** with only the Asset Library open (Timeline closed or
unregistered, e.g. Set Design), `IsPanelOpen(FName("TheatreTimeline"))` returns `false` regardless of
`IsCameraModeActive()`, so the lambda now returns `FMargin(0.f)` unconditionally in that case — the
viewport padding no longer reacts to the Asset Library at all, closing the exact gap this correction
was scoped to close.

**Why gating order is safe against the "edge-agnostic" caveat:** `GetEdgeChromeExtent(Bottom)` itself
still does not know Timeline from Asset Library — it returns the first `bOpen` panel on `Bottom` in
registration order (see its loop in `STheatreChipDock.cpp`). This narrowing only works cleanly because
the two bottom panels are architecturally mutually exclusive per shot mode (`BuildInterior`'s own
comment: "in Shot Design the Asset Library is UNREGISTERED"; Task J's comment: "whichever of the two
mutually exclusive bottom panels is actually mounted"). If a future change ever let both be
simultaneously registered+open, `GetEdgeChromeExtent(Bottom)` could return the wrong one's extent even
though the Timeline-open gate passed — flagging this as a latent edge case the instruction did not ask
me to close (it asked specifically to reuse `IsDockPanelOpen(FName("TheatreTimeline"))` as the gate,
which I did), not a new bug introduced by this change.

### Compile-risk / runtime checkpoints added by this narrowing
1. `IsPanelOpen` is a public non-const-qualified-correctly member (`bool IsPanelOpen(FName Id) const`)
   already called from a `const`-context-free lambda capturing `[this]` — same capture the existing
   `GetEdgeChromeExtent`/`IsCameraModeActive` calls in this same lambda already use, so no new capture
   or threading concern. Not compiled here (standing constraint).
2. **Runtime checkpoint (supersedes/narrows Item 3's checkpoint 5):** pilot a camera via the console
   with ONLY the Asset Library open (Timeline closed/not registered) — confirm the viewport does NOT
   resize/pad at the bottom. Then open the Timeline too (or switch to the mode where it's registered)
   — confirm the viewport now DOES pad/shrink against it, same as Item 3's checkpoint 4 originally
   described. Toggling the Timeline open/closed while piloting should still live-resize the viewport
   (unchanged from before — the `TAttribute` is still re-evaluated every layout pass).

### Files changed (this correction)
- `Engine\Source\Programs\TheatreEditor\Source\TheatreEditorLauncher\Private\STheatreChipDock.cpp` —
  added the `IsPanelOpen(FName("TheatreTimeline"))` early-out inside the existing camera-mode-gated
  `Padding` `TAttribute<FMargin>` lambda in `BuildInterior()`; comment above the slot rewritten to
  describe the narrowed, Timeline-specific behavior. No other file touched.

## Standing constraint honored
No build run, no editor launch, no compile attempted.
