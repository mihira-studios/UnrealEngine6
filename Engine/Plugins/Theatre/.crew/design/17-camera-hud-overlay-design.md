# Design — Live HUD Overlay (Binding Readout + Guides)

**Status:** Design for ratification. Depends on Doc 14 (context stack / channel state), Doc 16
(console panel, Guides section toggles).

---

## 1. Rendering approach — verified against prior art, and why the obvious prior art is wrong to copy

Two existing viewport-overlay widgets were checked as precedent: `SViewportStatusMessage`
(`Source/Theatre/Public/Widgets/SViewportStatusMessage.h`) and `STheatreToast`
(`Source/Theatre/Public/Widgets/STheatreToast.h`). **Both are dead in the Theatre.exe standalone
shell** — both resolve their host via `FLevelEditorModule::GetFirstActiveLevelViewport()` and
early-return on null (`SViewportStatusMessage.cpp:63-66`, comment admits it: *"Standalone Theatre
shell has no Level Editor viewport... Guard rather than crash... re-hosted on the shell's viewport as
follow-up work"* — that follow-up never shipped; `STheatreToast.cpp:52-54` has the identical
early-return with no comment at all). Copying either mechanism would ship a HUD that silently does
not render in the plugin's actual production host. **Do not use `SLevelViewport::AddOverlayWidget`.**

**Use `ITheatreViewportService::AddViewportOverlay`/`RemoveViewportOverlay`**
(`Source/Theatre/Public/ITheatreViewportService.h:206-209`) — the bus that already works in both hosts
(stock editor and Theatre.exe), verified in production use by `TheatreEditor.cpp`'s Outliner/Asset
Library/Timeline panel registration. This is a Slate overlay mounted **on top of the real viewport**,
never a synthetic previz canvas — satisfying the brief's explicit constraint directly, and doing so
through the mechanism that is actually load-bearing today rather than the one that quietly isn't.

### 1.1 Lifecycle

`SCameraHudOverlay` (new widget, `TheatreCameraConsole` module) is created once and reused (matching
the `StatusWidgetsContainer`/`ToastContainer` static-reuse pattern those two widgets got right, even
though their *hosting* call was wrong). `FCameraLiveOperationContext::OnActivated()`/`OnDeactivated()`
(Doc 14 §1.1) call `AddViewportOverlay`/`RemoveViewportOverlay` — the HUD is present exactly when a
camera's live-operation context is the resident root context, i.e. whenever a camera is selected,
regardless of whether a transient overlay context (menu-nav, target-pick) is currently on top of it.
It does not mount/unmount on every context push/pop — only on camera select/deselect — so opening the
console's body/sensor picker does not flicker the HUD away and back.

### 1.2 Structure — non-obstructing during a take (brief's explicit legibility requirement)

`SOverlay` full-viewport-sized, `SelfHitTestInvisible` at every level except the tiny confirm/cancel
affordance target-pick shows (mouse can still orbit/frame the viewport underneath):

```
SOverlay
├─ SCameraGuideLayer        (thirds / golden-ratio / safe-areas / aspect-mattes — §2)
└─ SVerticalBox              (binding readout — §3)
    └─ Slot, VAlign_Bottom, HAlign_Left, Padding(24, 0, 0, 24)
        └─ SBorder (Theatre.Panels.Background, semi-transparent) [ readout content ]
```

**Placement decision, my call:** bottom-left, small, ~180×90 Slate units, never full-width or
full-height — the brief requires "must not obstruct framing," which rules out anything covering the
center or top thirds where composition actually happens. Bottom-left is clear of the rule-of-thirds
guide lines (§2) and clear of any letterbox bar the aspect-matte guide draws (which reserves top/bottom
or left/right margins, never corners). Opacity ~70%, fading to ~25% when no channel has changed
assignment in the last 3 seconds (an `FCurveSequence`-driven idle-dim, same primitive `STheatreToast`
already uses for its fade, applied here for legibility-during-a-take rather than pure notification) —
so it's present-on-demand rather than a constant bright distraction once the operator has settled into
a shot.

---

## 2. Guides

Each guide is an independent toggle (Doc 16 §3, section 5) read by `SCameraGuideLayer::OnPaint`
(a `SLeafWidget`-derived custom painter — no widgets are laid out per-guide, they're drawn primitives,
matching how a grid/crosshair overlay is normally done in Slate rather than composing dozens of thin
`SBorder` line widgets):

- **Thirds** — 2 vertical + 2 horizontal lines at 1/3, 2/3 of the viewport rect.
- **Golden ratio** — 2+2 lines at `1/φ`, `1-1/φ` instead of 1/3, 2/3. **Judgment call: mutually
  exclusive with Thirds** (a segmented toggle, not two independent checkboxes) — both grids drawn
  simultaneously is visual noise with no compositional benefit, and no cinematography workflow uses
  both at once. Flagged in Doc 19.
- **Safe areas** — two nested inset rectangles (title-safe ~90%, action-safe ~95% of frame, standard
  broadcast-safe percentages) drawn as thin outlined rects, no fill.
- **Aspect mattes** — translucent black bars along whichever axis is needed to letterbox the
  **currently-selected sensor mode's** aspect ratio (Doc 18's `aspectRatio` field, parsed as `W:H`)
  against the viewport's actual on-screen aspect ratio. **Deliberately independent of the camera's own
  native `bConstrainAspectRatio`/`AspectRatio` property** (the mechanism the recent "letterboxing
  cameras to correct aspect ratios" work already wired up, per this repo's commit history) — the guide
  overlay lets the operator **preview** a catalog mode's framing without committing
  `bConstrainAspectRatio` to it, so browsing modes in the console (Doc 16 §3.2) never has a
  side-effect on the actual camera render until a mode is actually selected. If the operator's
  intent is closer to "just show me the real committed aspect," the guide simply matches what the
  native mechanism is already drawing — no double-letterboxing, since the guide draws directly over
  the viewport image using the same rect math, not a second competing crop.

All four read their state from `FCameraConsoleState` (Doc 14 §1.1) or the console panel's toggle set —
`SCameraGuideLayer` itself holds no state, it's a pure painter bound to whatever is currently toggled,
consistent with "Outliner panels never touch USD directly" extended to its logical conclusion here:
this overlay never reads or writes USD or the VM store at all; it paints UE viewport geometry and
actor-local camera properties only.

---

## 3. Binding readout — content and legibility

Exactly six rows, one per physical channel (Doc 14 §4), always in the same fixed screen position per
channel (top-to-bottom: `LS_Y, LS_X, RS_Y, RS_X, LT, RT`) so the operator's eye learns a stable
layout rather than re-scanning a re-ordered list every time a rebind happens:

```
LS▲▼  Dolly            LT    Pedestal −
LS◄►  Truck             RT    Pedestal +
RS▲▼  Tilt         [TRACKING → chr_hero]
RS◄►  Pan
```

Each row: a small fixed glyph for the physical channel (stick-direction icon or trigger icon — reused
from the existing `FTheatreAppStyle` icon set, not a new icon system) + the currently-assigned
logical-param name, or a dim placeholder (`— idle —`) if that channel is vacant (§ Doc 14 §4.5's "no
eligible candidate left" case). A param currently in `HeldParams` (Doc 14 §4.5) shows its OWN name
struck through in a dedicated small strip below the six rows ("Held: Roll, SensorShiftV") rather than
being silently absent — the operator should always be able to answer "what did I freeze?" without
opening the console panel.

**Tracking/manual state** (Doc 15 §2): a single always-visible line, `TRACKING → <target name>` or
`MANUAL`, colored distinctly (accent color for tracking, neutral for manual) — this is the one row
that isn't a channel binding, and it's the row most likely to matter mid-take (the operator needs to
know, at a glance and without looking away from framing, whether their next stick touch will silently
hand them control per Doc 15 §2's override rule).

**Naming discipline carried through to the UI text itself** (item 10): the readout never uses the word
"lock" anywhere — "Held" and "Tracking"/"Manual" only, matching the code-level naming in Doc 14 §5.

---

## 4. Amendment (2026-08-07) — thematic conformance: widget/token mapping, one new widget, one corrected claim

Per the user's hard constraint, this HUD must be styled exclusively through `FTheatreAppStyle::Get()`,
reusing the existing `TheatreSlateStyle/Widgets` catalog wherever it fits. Checked every element in §1-§3
against the actual widget headers and the actual style-set registrations in `FTheatreAppStyle.cpp`
(full file read, not skimmed) — one claim in §3 doesn't survive that check, and one genuinely new widget
is needed.

### 4.1 Binding-readout card — holds up, no change

§1.2's `SBorder` (`Theatre.Panels.Background`, semi-transparent) for the readout card is the *same*
brush `SViewportStatusMessage.cpp:78` already uses for its own floating viewport-overlay card. This is
the right precedent to copy — it's the one existing widget in this codebase that hosts a floating card
directly over the viewport, and it uses exactly this token. No correction needed here; this is a case
where the original design's instinct was right and re-verifying it just confirms that.

### 4.2 The one genuinely new widget — `STheatreHudBindingRow`

§3's six rows each need: a fixed physical-channel glyph, the assigned param name (or a dim placeholder),
and a "held" visual treatment — and §3 states this glyph is "reused from the existing `FTheatreAppStyle`
icon set, not a new icon system." **That claim does not hold.** The full icon registration list in
`FTheatreAppStyle.cpp` (lines 177-410, read in full) has zero gamepad stick/trigger glyphs — every
registered `Theatre.Icons.*` is either a take-type/asset-category icon or a toolbar tool icon. Reusing
"the existing icon set" for this is not possible as stated.

**Resolution, and it avoids the problem rather than routing around it:** don't add new icon *art* at
all. `LS▲▼`, `LS◄►`, `RS▲▼`, `RS◄►`, `LT`, `RT` in the mock (§3) are plain characters (the triangles are
ordinary Unicode glyphs, not icon-brush images) — rendering them as text via `STextBlock` needs no new
`.svg`/`.png` asset, no new `FSlateBrush` registration, and is a strictly smaller new-visual-surface
footprint than adding six stick/trigger icons would have been. This also sidesteps needing new art
assets produced by someone outside this build pass.

**New widget** (`TheatreSlateStyle/Public+Private/Widgets/STheatreHudBindingRow.h/.cpp`), used six times
by the HUD (§3, full-size) and once per bindable Lens param by the console (Doc 16 §5.4, `bCompact`):

```cpp
class THEATRESLATESTYLE_API STheatreHudBindingRow : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(STheatreHudBindingRow)
        : _GlyphText(FText::GetEmpty())        // e.g. "LS ▲▼" -- plain text, no icon asset
        , _AssignedLabel(FText::GetEmpty())    // empty -> renders PlaceholderText
        , _PlaceholderText(INVTEXT("— idle —"))
        , _bHeld(false)
        , _bCompact(false)
        {}
        SLATE_ARGUMENT(FText, GlyphText)
        SLATE_ATTRIBUTE(FText, AssignedLabel)
        SLATE_ARGUMENT(FText, PlaceholderText)
        SLATE_ATTRIBUTE(bool, bHeld)
        /** Compact: sized to sit beside one console slider (Doc 16 SS5.4) rather than as a fixed-position
         *  HUD row; drops the row's own held-strike affordance since the console has no separate
         *  "Held: ..." strip to match against (Doc 17 SS3's strip is HUD-only, non-compact). */
        SLATE_ARGUMENT(bool, bCompact)
    SLATE_END_ARGS()
    void Construct(const FArguments& InArgs);
};
```

Styling — every value below is an **already-registered** token, zero new `FTheatreAppStyle` accessors:

| Element | Token |
|---|---|
| Glyph text | `Theatre.Font.Small` / `Theatre.Colours.TextSecondary` |
| Assigned label (bound) | `Theatre.Font.Body` / `Theatre.Colours.TextPrimary` |
| Placeholder ("— idle —") | `Theatre.Font.Body` / `Theatre.Colours.TextMuted` |
| Held-state label | dimmed via `Theatre.Colours.TextMuted` |

**Checkpoint flagged, not resolved here (see Doc 19 §3):** "held" was originally specified as literal
strikethrough text. Slate's `FTextBlockStyle` has no built-in strikethrough decoration — the exact
mechanism (an `SOverlay` with a thin line brush over the text, vs. dropping the literal strike and
relying on the muted color plus the separate "Held: Roll, SensorShiftV" strip text alone) is an
implementation-time choice, not an architecture one; don't guess it here.

### 4.3 Guide layer colors — corrected, not left as "matches the native mechanism"

§2's aspect-mattes bullet asserts the guide "matches what the native mechanism is already drawing"
without naming a color. **Checked**: the native `bConstrainAspectRatio` letterbox bars (the recent
"letterboxing cameras to correct aspect ratios" commit) are drawn by UE's own camera/viewport-client
code, not by this plugin — grepped this entire plugin's `Source/` for `bConstrainAspectRatio`/
`letterbox`/`Letterbox`: **zero hits**. There is no `Theatre.Colours.*` token backing the native bars at
all; they're pure engine chrome, and engine safe-frame/letterbox bars render as opaque black. That means
the "match the native mechanism" instruction, taken literally, means **do not use a Theatre brand
color** for the aspect-matte guide fill — using the near-black-but-blue-tinted `Theatre.Panels.Background`
(`#101119`) here, which was the tempting reuse-a-token choice, would create a visible seam against the
real letterbox bars whenever both are on screen at once (exactly the risk Doc 19 checkpoint 11 tests
for). **Corrected fill: plain `FLinearColor::Black` at ~0.85 alpha**, deliberately not a style-token
lookup, because the thing it must match itself carries no Theatre styling.

The three line-drawing guides (thirds, golden-ratio, safe-areas) are pure Theatre-drawn UI with no
external element to match, so they correctly use a Theatre token: `Theatre.Colours.TextSecondary`, with
the alpha reduced at the call site for a faint line rather than full body-text contrast — the same
"reduce alpha locally rather than register a new token for one draw call" idiom `FTheatreAppStyle.cpp`
already uses for `PlaybackGuideAlpha` (a local `constexpr`, not a registered color, at line 415).

### 4.4 Tracking/Manual status line — no new widget

Same text/color switch as Doc 16 §5.4's Aim readout (`Theatre.Colours.Accent` tracking /
`Theatre.Colours.TextSecondary` manual) — a plain `STextBlock`, not wrapped in a widget, for the same
reason given there: one line, one color switch, not worth a wrapper on its own. (It does NOT share a
widget with `STheatreHudBindingRow` — that widget's shape is glyph+label+placeholder, which this line
isn't.)
