# Task I — Camera Console slider widget (Pose X/Y/Z/Pitch/Yaw/Roll, Lens Focal/Focus/Sensor-Shift-H/V)

Third of the batch of `TheatreCameraConsole` bug fixes. Scope: a new reusable `STheatreSlider` in
`TheatreSlateStyle`, plus swapping the listed `SCameraConsolePanel.cpp` fields from bare
`STheatreNumericBox<float>` to it.

## Widget inventory check (step 1 of the brief)

Re-read `Source\TheatreSlateStyle\Public\Widgets\` and `Private\Widgets\` fresh rather than
trusting the brief's cached list. It is accurate as of this pass: `STheatreIconButton`,
`STheatreIconToggleButton`, `STheatreToggleSwitch`, `STheatreNumericBox`, `STheatreDropDown`,
`STheatreHeader`/`STheatreHeaderTitle`, `STheatreSubHeaderStrip`, `STheatreOutlineRow`,
`STheatreBreadcrumb`, `STheatreAssetItem`, `STheatreHudBindingRow`. No slider primitive. Confirmed
before writing anything new.

## Was engine `SSlider` usable directly, or did this need a custom paint?

**Partially.** `SSlider` (`Widgets/Input/SSlider.h`, Slate module) gives real drag/keyboard/
controller mechanics and a `Value` attribute that takes the ACTUAL value in `[MinValue,MaxValue]`
(not normalized 0-1, despite a stale header comment saying otherwise — confirmed against
`SSlider.cpp`'s `GetNormalizedValue()`/`CommitValue()`), so no manual normalization math was needed
for wiring `OnValueChanged`.

But read `SSlider::OnPaint` (`SSlider.cpp`) before assuming it gives "track+fill+thumb": **it
doesn't**. It paints exactly ONE flat-coloured bar (`Style->NormalBarImage`, tinted by
`SliderBarColor`) across the FULL track width, then the thumb on top — there is no distinct
"filled up to the thumb / unfilled past it" segment at all. I also checked the reference artifact's
own CSS (`ImaginariumCamera-ViewRig.jsx`'s `.slider` class) expecting to find that fill and it
isn't there either — the reference is *also* a flat single-tone track (`background:
var(--ctrl-brd)`) with just a round thumb, no fill. So the brief's framing ("SSlider already gives
you track/fill/thumb... matching the reference artifact's actual composition") overstates what
either the reference or `SSlider` alone provides.

Given the bug being fixed is explicitly "no visible track, fill, or thumb at all," I built the fill
anyway rather than mechanically matching the flatter reference, since a filled-to-thumb look is the
stronger, more universally legible slider affordance and the brief names "fill" explicitly as a
requirement. No custom `OnPaint` override was needed to get it: `STheatreSlider` layers an
`SProgressBar` (fill visual, driven by `Percent`) UNDER an `SSlider` whose own `SliderBarColor` is
set fully transparent (so only its thumb shows, positioned by the same `Value`/`Min`/`Max` the
`SProgressBar`'s `Percent` is computed from). Both are engine widgets composed via `SOverlay` — no
custom Slate paint code anywhere in this widget.

One disclosed cosmetic trade-off from that composition: `SSlider` indents its track by one
thumb-width on each side by default (`IndentHandle`); set to `false` here so the thumb's 0%/100%
line up with the `SProgressBar` fill's edges, at the cost of the thumb being able to slightly
overhang the two ends of the track. Purely visual, not a data-correctness issue.

## Style registration

No `FSliderStyle`/`FProgressBarStyle` existed anywhere in `TheatreSlateStyle` before this pass
(grepped, confirmed empty). Registered both in `FTheatreAppStyle.cpp`:
- `Theatre.Slider` (`FSliderStyle`) — thumb = `Theatre.Colours.Accent` (14px circle, matching the
  reference's thumb size), bar = `Theatre.Colours.TextMuted` (4px, matching the reference's bar
  height), hover/disabled derived via the file's existing `Hovered()`/`Disabled()` rules. No new
  colours invented.
- `Theatre.Slider.Track` (`FProgressBarStyle`) — background = `TextMuted`, fill = `Accent`, fill
  animation disabled (a shimmering fill reads as "loading a task," not "here is a value").

## Min/Max ranges chosen, and why (the real judgment calls)

None of these fields had an existing bound anywhere to reuse — checked three places before
picking numbers: the current `STheatreNumericBox` call sites (none pass `.MinValue`/`.MaxValue`),
engine metadata (`CineCameraComponent.h`/`CineCameraSettings.h` — `CurrentFocalLength`,
`ManualFocusDistance`, `Filmback.Sensor{Horizontal,Vertical}Offset` all carry **no**
`ClampMin`/`UIMin`/`UIMax`), and this module's own gamepad rig (`FCameraLiveOperationContext` adds
Pan/Tilt/Roll deltas with **no** clamp — a free-look rig). So every number below is a disclosed
judgment call, recorded as a comment at the constants' declaration site in
`SCameraConsolePanel.cpp` as well as here:

| Field | Range | Rationale |
|---|---|---|
| Pose X/Y/Z | ±10000 cm (±100 m) | **Highest-risk pick.** World position has no scene-scale convention anywhere in Theatre to anchor to. Generous enough for typical set/interior/exterior blocking; a camera actually parked further than 100 m from the origin (e.g. a very large open-world environment) will have its position silently clamped back inside this window on the FIRST slider touch (`SSlider::CommitValue` clamps to `[Min,Max]`). This is visible immediately in the viewport, not undetectable, but it is a real, disclosed limitation, not a "safe" default. **Runtime checkpoint: before relying on these sliders on an unusually large set, confirm the camera's current X/Y/Z all sit within ±10000.** |
| Pitch | ±90° | Deliberately NOT the ±180°/±360° the brief suggested choosing between — standard cinematography tilt convention (look straight down = -90, straight up = +90); past 90° the camera is upside-down, which isn't a meaningful slider position. No existing codebase precedent pinned this differently. |
| Yaw / Roll | ±180° each | Full pan / dutch-angle convention; matches `FRotator`'s own normalized range. |
| Focal | 4–300 mm | No lens-asset min/max exists in `CameraSensorDB` (it stores sensor gate dimensions, not focal length) and no engine clamp exists either. 4–1000mm is sometimes quoted as "the" UE convention, but on a LINEAR slider that squeezes the common 24–70mm "normal" range into the first ~7% of the track; 300mm keeps it usable while still covering long-tele use. |
| Focus distance | 0–3000 cm (30 m) | `ManualFocusDistance` defaults to 100000.f (1km) with zero clamp metadata in the engine. 30m covers most narrative focus-pull blocking; beyond that, the existing "Pick Target"/tracking flow is the intended tool, not a manual drag. |
| Sensor Shift H/V | ±15 mm each | Sized to real shift-lens mechanical travel (~11–17mm), independent of whichever sensor Body/Mode is selected (Theatre's own sensor catalog ranges from ~15mm to ~44mm sensor width across bodies, so a shift bound tied to sensor size would be wildly inconsistent lens-to-lens). |

Step sizes (keyboard/controller nav only — **no effect on mouse-drag precision**, which is
continuous): 10cm for position, 1° for rotation, 1mm for focal, 10cm for focus, 0.5mm for sensor
shift. Not load-bearing; picked for a reasonable number of key-presses to cross the range.

## What was NOT touched

- **F-stop** stays a plain `STheatreNumericBox<float>` — not in the brief's swap list, and its
  values are typically picked from a lens's own discrete stop set rather than a continuous drag.
- Pose's `MakeLocRow`/`MakeRotRow` no longer build a separate `STextBlock` label next to the
  control — `STheatreSlider` renders its own label row (matching the reference `Sld` component's
  actual composition: label left, live value right, control below), so the old external label
  would have been a duplicate.
- All `OnValueChanged`/actor-property-set handlers (`OnFocalLengthChanged`,
  `OnLocationComponentChanged`, etc.) are untouched — only the control swapped, per the brief.

## Compile-risk / runtime checkpoints (not run — build/editor launch is explicitly the user's step)

1. `STheatreSlider.h`/`.cpp` are new files under `TheatreSlateStyle` — first build after this pass
   needs to pick them up via the module's response file / UBT glob; if using an IDE project that
   was generated before this pass, regenerate project files first.
2. `FTheatreAppStyle.cpp`'s new block calls `Hovered()`/`Disabled()`/`MakeRoundedBrush()` — private
   statics of `FTheatreAppStyle` — from inside `Initialize()`, exactly like every other block in
   that function; should compile, but it's new enough surface area to double check against any
   build warnings-as-errors for unused variables if a color ends up dead in some `#if` config (none
   expected here — no platform `#if`s were added).
3. Visual: confirm the fill (`SProgressBar`) and the thumb (`SSlider`) actually line up — the
   `IndentHandle(false)` trade-off above means the thumb can slightly overhang the two track ends;
   confirm that reads as acceptable rather than broken.
4. Functional: drag the Pitch slider to its max (+90) and confirm the camera visibly rotates the
   same as typing +90 into the old numeric box used to; same check for one location axis dragged to
   an extreme, watching for the ±100m clamp behavior described above if the camera's actual position
   is near or past that bound.
5. Functional: type an exact value into the small numeric box next to any slider (e.g. Focal) and
   confirm it still commits via the same `OnValueChanged` path as dragging — this is the "must not
   regress the ability to type an exact number" requirement from the brief.
