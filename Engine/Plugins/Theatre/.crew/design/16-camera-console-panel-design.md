# Design — Per-Camera Console Slate Panel

**Status:** Design for ratification. Depends on Doc 14 (context stack), Doc 15 (tracking).

---

## 1. The static-pose-commit path — resolved (brief's hardest CLAUDE.md-adjacent call)

**The tension, stated precisely.** CLAUDE.md's hard rule: *"Outliner panels never touch USD
directly... structural edits (add/delete/duplicate/rename) through `Store->Request*` → `theatre_dispatch`
Python atomics."* The brief says the console is not exempt, and separately says to reuse "the existing
atomic already exists for one-shot transform authoring, e.g. `set_prim_transform`." **These two
sentences point at two different mechanisms, and conflating them would be wrong.** `Store->Request*`
(`TheatreUsdStageVm.h:64-68`, verified) is a closed set — `RequestDefinePrim`, `RequestDelete`,
`RequestDuplicate`, `RequestRename`, plus `SetVisibility`/`SetPayloadLoaded` for session state. **There
is no `RequestSetTransform` or any property-value `Request*` on the store at all.** This isn't an
oversight to route around — it's structural: `FNodeSnapshot` (`TheatreVmTypes.h:33-47`) carries
identity/structure/session fields only (name, type, payload, visibility, camera/xformable bits) and
**no transform or attribute value ever**. The VM never modeled property values, so there is nothing
in "the store's mutation path" for a pose commit to route through — extending `Request*` to cover
transforms would mean adding tracked state the VM's whole design (batch-diffed structural snapshots)
was never built to carry, for a value the VM has no reconciliation use for (a transform write changes
no node identity, no tree shape, no session flag).

**Resolution:** the static-pose-commit action calls `UTheatreStatics::TheatreExecutePythonCmd` directly
against `primlib.set_prim_transform` (verified present, `set_prim_transform.py`) and
`primlib.set_camera_intrinsics` (verified present, for lens fields) — **not** through
`Store->Request*`. This is not "the panel touching USD directly": it is the exact same
dispatch-through-`theatre_dispatch` boundary crossing `Request*` itself uses one layer down
(`TheatreVmStructuralOps.cpp` calls `RunStructuralDispatch` → the same Python bridge). The panel never
imports `pxr`, never opens a stage, never calls a `UsdWrappers` type — it calls a C++ static that
serializes JSON and hands it to Python, identically in kind to every other cross-boundary call in this
plugin. **The CLAUDE.md rule's actual invariant — "no direct pxr:: touches from UI code" — holds.**
Its literal wording — "through `Store->Request*`" — does not extend to a class of mutation the store
was never built to model, and inventing a fictitious `RequestSetTransform` that bypasses the VM's real
batch-diff machinery just to satisfy the letter of a sentence would be worse: it would imply
notice-confirmed reconciliation for a value the reconciler doesn't track, i.e. dead code that looks
load-bearing.

**Judgment call, recorded, and it is the one I'd escalate first if this were ratified wrong:** treating
"direct pxr:: touches" as the rule's real invariant (rather than "only ever call `Store->Request*`,
literally") is my reading of intent, not something the text states outright. If the lead disagrees,
the fallback is mechanical: add `FTheatreUsdStageVm::RequestSetTransform` as a thin pass-through to
the same `set_prim_transform` dispatch call with no new tracked state — same runtime behavior, just
routed through the store class for the sake of the letter. Flagged in Doc 19 for explicit sign-off.

### 1.1 What triggers a commit, and why "live edits are actor-local until commit or record" already satisfies item 11

Three ways pose/lens state changes on a selected camera, all already actor-local (no USD write) until
an explicit action:
1. **Gamepad live-operation** (Doc 14) — `SetActorRotation`/`AddActorWorldOffset`/
   `CurrentFocalLength`/`ManualFocusDistance`/`Filmback.Sensor*Offset`, every frame, exactly as today.
2. **Console sliders/spinboxes** (no controller) — same actor properties, set directly by the Slate
   widget's `OnValueChanged`, same actor-local shape.
3. **Recording** (`FCameraCaptureWorker`, unmodified, out of scope) — reads whatever (1) or (2) left on
   the actor, dense, every frame. No behavior change needed here at all: recording already "just
   works" against actor-local state regardless of what drove it, which is exactly the brief's own
   framing ("your job is only to make sure held params stop being written TO the actor").

**The gap this closes:** if the operator dials a pose via (1) or (2) and neither starts a recording
nor presses **Commit Pose**, the actor-local state is lost on the next stage resync (USD notice
recreates the generated actor from the *stage's* authored transform, which never changed). **Commit
Pose** (console button, always visible, enabled whenever the panel is open) reads the actor's current
`GetActorLocation/Rotation`, `CurrentFocalLength`, `ManualFocusDistance`, `Filmback.Sensor*Offset` and
calls `set_prim_transform` + `set_camera_intrinsics` once, synchronously, on click.

**Why item 11 ("no conflicting writes to the same xformOp") holds:** the console never writes USD on
a timer or on every slider tick — only actor-local state changes continuously; the only USD writes are
(a) **Commit Pose**, an explicit one-shot dispatch call, and (b) whatever `FCameraCaptureWorker`
authors during an active take (unmodified, out of scope, and mutually exclusive with (a) in practice —
Commit Pose is a not-recording action; nothing in this design calls it while `UTheatreCameraTake::
bIsRecording()` is true, and the panel should grey the button out while recording is active, matching
how `FCameraInputHandlerBase` already treats recording as an exclusive state). No two writers ever
target the same xformOp at overlapping times.

---

## 2. Outliner launch-affordance — exact injection points (both verified by reading the row-generation code, not inferred)

### 2.1 Scene outliner

File: `Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp`, class `STheatreVmStageTreeRow`
(local to this .cpp, constructed by `STheatreUsdStageTreeView::OnGenerateRow`). Its `Construct()`
(lines ~261-349) already builds a `Trailing` `SHorizontalBox` with three fixed-width slots (Eye /
Count-spacer / Payload, `UE::TheatreOutlinerColumns` constants in the paired `.h`) gated on
`Snapshot` (read once via `Store->FindNode(Item->Id)`, line 273). **Injection: add a fourth
`Trailing->AddSlot()`, gated on `Snapshot->bIsCamera` (already-verified field, §0 of Doc 14), holding
an `STheatreIconButton` that calls a new `OnOpenCameraConsole(Snapshot->Path)` callback** — same
pattern `STimelineOutliner::CreatePrimRowWidget` already uses for its own `bIsCamera`-gated icon
button (§2.2 below), so this is copy-the-neighbor, not new plumbing shape. The callback resolves to
`FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(PrimPath)` (new module, §4) — the row widget
itself does not know anything about camera-console internals, matching "outliner panels never touch
USD directly" (it isn't touching USD; it's invoking a module-level open call with a path string).

### 2.2 Timeline outliner

File: `Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp`, method
`STimelineOutliner::CreatePrimRowWidget(const FString& Prim)` (lines 273-331, verified read in full).
It already does exactly this shape for its own "active camera" button:
```cpp
if (Snapshot->bIsCamera)
{
    Trailing->AddSlot().AutoWidth().VAlign(VAlign_Center)
    [
        SNew(STheatreIconButton)
        ... .OnClicked(this, &STimelineOutliner::MakeCameraActive, Prim)
    ];
}
```
**Injection: add a second `bIsCamera`-gated slot** immediately alongside (before the always-present
"Add Take" button at line 309), wired to the same `FTheatreCameraConsoleModule::OpenConsoleForCamera`
call as §2.1, using `Prim` (already a resolved `FString` path in scope) directly.

Both sites pass a **prim path string**, never a `pxr::` handle or a `TheatreVm::FNodeId` — the
console module resolves the path to a live actor itself (via `AUsdStageActor::GetGeneratedComponent`,
the same resolution idiom used throughout `TheatreInputSubsystem.cpp`) at open time, so neither
outliner module gains a dependency on USD wrapper types it doesn't already have.

---

## 3. Panel structure

Five sections, top to bottom, each a collapsible `SExpandableArea` (matching the visual language
implied by `Theatre.Panels.Background`/`Theatre.TableRow` styles already in use elsewhere in
`TheatreEditor`/`TheatreTimeline`):

1. **Body** — manufacturer/model picker sourced from the JSON DB (Doc 18). No controller: a searchable
   combo list. With controller: pushes `FCameraMenuNavContext` (Doc 14 §1.2) — D-pad Up/Down moves the
   selection cursor through the flat body list, `A` drills into that body's Sensor-Mode list (same
   context, different sub-level state, not a new context type), `B` backs out one level or closes.
2. **Sensor / Mode** — same list-browse shape as Body, one level down, filtered to the selected body's
   `modes[]`. Selecting a mode calls `set_camera_intrinsics` (`horizontal_aperture_mm`/
   `vertical_aperture_mm` from `gateWidthMm`/`gateHeightMm`) **immediately** (not deferred to Commit
   Pose) — sensor/mode selection is a discrete catalog pick, not a continuously-dialed value, so there
   is no "dial it and lose it on resync" risk the way there is for continuous pose/lens (§1); it commits
   on selection the same way `RequestRename`/`RequestDefinePrim` commit on confirm, for the same
   reason (it's a discrete choice, not a live value stream). `pv` (provenance) is shown next to every
   mode entry as a small badge (`official`/`derived`/`mixed`, or whatever string the JSON carries —
   see Doc 18 §3 on why this must not be a closed enum).
3. **Lens** — focal (mm), f-stop, focus distance (cm), sensor-shift H/V (mm) as slider+spinbox pairs.
   No controller: direct `OnValueChanged` → actor-local property (§1.1); the same properties the
   live-operation context's optical channels drive, so the console and the gamepad are just two input
   sources into the *same* actor state — never a second, competing write path. With controller: these
   are exactly the channel-bindable optical params from Doc 14 §4 — the section shows the current
   `Assignment`/`Held` state per param (small physical-channel glyph next to each slider) rather than
   duplicating Doc 17's full HUD.
4. **Pose** — location/rotation numeric fields (UE cm/degrees, matching the Agent Surface convention),
   **Commit Pose** button (§1.1), and the **Aim** subsection: current tracking state (readout, mirrors
   Doc 15/17), "Pick Target…" button (pushes `FCameraTargetPickContext`, Doc 15 §3), "Disable
   Tracking" button (one-shot `bEnableLookAtTracking = false`, no dispatch call — pure actor state).
5. **Guides** — checkboxes for thirds / golden-ratio / safe-areas / aspect-mattes, toggling the HUD
   overlay's guide layers (Doc 17 §2) — this section owns no rendering itself, only the toggle state,
   which the HUD overlay widget reads.

### 3.1 Read path

The panel reads camera identity/liveness the same way `STimelineOutliner` already does (§2.2's own
`Store`/`ResolvedPrimIds`/`FindNode` pattern) — on open, resolve the passed prim path to a
`TheatreVm::FNodeId` via the shared store (`Store->ResolveByPath`), hold a `FTheatreVmBinding`, and
re-read `FindNode(Id)` on every relevant batch to detect the underlying prim disappearing (stage
resync deletes/renames it) and close or re-title itself accordingly. It reads **no transform/lens
values from the store** (the VM never carries those, §1) — those come from the live actor
(`ACineCameraActor`/`UCineCameraComponent` properties, polled once on open and continuously while a
controller or slider is actively changing them) and, at rest, from whatever was last committed to USD
(read back via `primlib.get_prim_transform`/camera intrinsic getters on open, so the panel doesn't show
stale values from a previous session).

---

## 4. Module placement

**New module: `TheatreCameraConsole`** (Editor-only, `PostEngineInit`, matching every other Theatre
editor module). **Verified reason this must be a new module, not an addition to `TheatreEditor` or
`TheatreTimeline`:** `TheatreEditor.Build.cs` already depends on `TheatreTimeline` (line 56,
verified) and `TheatreTimeline.Build.cs` has no reverse dependency (verified) — the module graph is
one-directional today. The console needs to be opened from **both** outliners (§2), and putting it in
either one would force the other to gain a new dependency edge (`TheatreTimeline → TheatreEditor`,
which doesn't exist and shouldn't start existing for this feature, or a second parallel edge
`TheatreEditor → TheatreTimeline` piggy-backing unrelated console code onto an edge that already
exists for other reasons — either way, muddying a currently-clean one-directional graph). A sibling
leaf module — depended on by both `TheatreEditor` and `TheatreTimeline`, itself depending only on
`Theatre` (dispatch, `ITheatreViewportService`, actor types) and `TheatreUsdOutlinerViewModels`
(store reads) — adds exactly two new edges, both terminal, mirroring how both outliner modules
already depend on `TheatreUsdOutlinerViewModels`.

```
Theatre  TheatreUsdOutlinerViewModels
   ▲               ▲
   └───────┬───────┘
     TheatreCameraConsole   ← new. Panel widget, FCameraConsoleState, the three input
        ▲        ▲            contexts (Doc 14), OpenConsoleForCamera(FString).
        │        │
 TheatreEditor  TheatreTimeline   ← each gains ONE new dependency edge on the console module;
                                     TheatreEditor→TheatreTimeline edge is untouched.
```

Public surface: `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(const FString& PrimPath)` —
the only symbol either outliner module needs to know about (§2). The panel itself registers via
`ITheatreViewportService::RegisterDockPanel` (Doc 17 §1) the first time it's opened, matching the
Outliner/Asset-Library/Timeline registration pattern in `TheatreEditor.cpp` (verified,
`MakeAssetLibraryDockDesc`/`MakeTimelineDockDesc`/the Outliner's inline `FTheatreDockPanelDesc` block).

---

## 5. Amendment (2026-08-07) — thematic conformance: widget/token mapping, no new visual language

The user has made it a hard constraint: the console must look like the rest of Theatre, not invent its
own chrome. This section maps every element in §3 to an existing `STheatreXxx` widget or `FTheatreAppStyle`
token, corrects two places where §3's own citations don't hold up against the actual source, and names
the one genuinely new widget this feature needs (specified in full in Doc 17 §4, since the HUD is where
it's used six times over — this section only says how the console reuses it).

### 5.1 Panel chrome — correcting §3's own citation

§3's header claims the five sections should match "the visual language implied by
`Theatre.Panels.Background`/`Theatre.TableRow` styles already in use elsewhere." Checked against the
actual registrations in `FTheatreAppStyle.cpp`: `Theatre.Panels.Background` (`#101119`, a plain
`FSlateColorBrush`) is correct — it's the exact brush every other Theatre dock panel wraps itself in
(`TheatreOutliner.cpp:165`, `STheatreAssetLibrary.cpp:218`, `STheatreTimeline.cpp:279/518`,
`TheatreEditor.cpp:1501`, `SViewportStatusMessage.cpp:78`, `STheatreHeader.cpp:128` — verified, all read).
**`Theatre.TableRow` is wrong for this job**: it's an `FTableRowStyle` (selection/hover brushes for
`STableRow`-based tree/list rows — Outliner, Timeline), not a panel-section container style; the console's
five sections are not selectable rows. Corrected mapping:

- **Panel root**: `SBorder` (`BorderImage = Theatre.Panels.Background`) wrapping an `STheatreHeader`
  (`Icon = Theatre.Icons.Camera`, `Title = "Camera Console"`, `Subtitle` = the resolved camera's display
  name/path, live-bound per §3.1's read path) above the five sections in an `SScrollBox` — the same
  header atom every other dock panel already uses (`STheatreHeader.h`), so the console's title bar reads
  identically to the Outliner/Asset Library/Timeline's, not as a one-off.
- **Each of the five sections' `SExpandableArea::HeaderContent()`**: an `STheatreSubHeaderStrip`
  (`Title` = "Body" / "Sensor / Mode" / "Lens" / "Pose" / "Guides") — the same small label-strip atom
  Outliner/Timeline already use below their own headers, rather than inventing bespoke section-title
  markup.

### 5.2 `SExpandableArea` chrome — a real gap found, not a style nicety

§3 treats "collapsible `SExpandableArea`" as self-evidently on-theme because it's already used once in
this codebase (`STimelineOutliner.cpp:97`, cited in Doc 19 §0's neighboring precedent). **Verified against
the actual engine header** (`Engine/Source/Runtime/Slate/Public/Widgets/Layout/SExpandableArea.h:36-91`):
`SExpandableArea`'s *default* `_BorderImage` is `FCoreStyle::Get().GetBrush("ExpandableArea.Border")` and
its default `_Style` is `FCoreStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea")` — stock
engine chrome, not Theatre's. The one existing precedent gets away with this because its `SExpandableArea`
sits *inside* an already-fully-themed `STableRow` (`.Style(&FTheatreAppStyle::Get().GetWidgetStyle
<FTableRowStyle>("Theatre.TableRow"))`, `STimelineOutliner.cpp:95`) — the bare engine border there is a
faint outline against a dark row that's already carrying the theme, easy to miss. **The console's
`SExpandableArea` instances are not incidental — they ARE the top-level container for each of the five
sections**, so an unthemed engine border/arrow here would be visibly stock chrome sitting inside an
otherwise fully-Theatre panel. This is exactly the "no new visual language" constraint being broken by
omission, not by any explicit choice.

**Fix — cheaper than it first looks, because `SExpandableArea` already exposes per-instance overrides**
(confirmed at `SExpandableArea.h:57-63`, not something that needs a new composite style struct):
```cpp
SNew(SExpandableArea)
.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
.BorderBackgroundColor(FLinearColor::White)   // brush already carries its own tint; White = pass it through unmultiplied, same idiom every other Theatre.Panels.Background consumer already uses
.BodyBorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
.HeaderContent() [ SNew(STheatreSubHeaderStrip).Title(...) ]
.BodyContent() [ /* section controls */ ]
```
No new brush token needed for the border. The one remaining stock element is the collapse/expand chevron
glyph (`FExpandableAreaStyle::CollapsedImage`/`ExpandedImage`, `SlateTypes.h:1234-1240` — confirmed this
struct owns only those two brushes, nothing else, so it is NOT the source of the border chrome above).
**Recommended, not blocking (two-way door):** register one small `FExpandableAreaStyle` — reusing the
already-registered `Theatre.Icons.ChevronDown`/`Theatre.Icons.ChevronLeft` brushes for
`ExpandedImage`/`CollapsedImage` rather than new art — as `"Theatre.ExpandableArea"`, and pass
`.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("Theatre.ExpandableArea"))`. If
skipped, the stock triangle glyph is the only non-Theatre pixel left in the whole panel — small enough
to ship without, but cheap enough to fix that there's no reason not to.

### 5.3 Body / Sensor-Mode lists — why `STheatreDropDown` is the wrong reuse, not just a style choice

`STheatreDropDown` is the obvious first guess for "searchable combo list" (§3 item 1) purely from the
name — checked its actual contract (`STheatreDropDown.h:24-42`) and it doesn't fit, for functional
reasons, not cosmetic ones: it takes a flat `TArray<FString>` of `Options` with no per-item trailing
content (so nowhere to put the `pv` provenance badge item 2 requires), no built-in text-filter box (the
"searchable" part of "searchable combo list" isn't something it does at all), and its popup is
click-to-open/select-to-close — it has no mode where a controller can D-pad-browse the open list while
mouse focus is elsewhere, which item 1/2's controller path needs. Using it here would look like reuse
and quietly fail to do the job.

**Correct mapping**: `SSearchBox` (`.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>
("Theatre.SearchBox"))` — the exact styling call `STheatreAssetLibrary.cpp:176-179` already uses,
verified) above an `SListView<TSharedPtr<FCameraBodyEntry>>` (Body) or
`SListView<TSharedPtr<FCameraModeEntry>>` (Sensor/Mode) whose `OnGenerateRow` returns an
`STheatreOutlineRow` (`Label` = body/mode name, `Trailing` = the `pv` badge for Sensor/Mode rows only).
The badge itself is a small inline `SBorder` built with `FTheatreAppStyle::MakeRoundedBrush` — not a new
widget, one-off enough (single call site) that centralizing it would be premature. Suggested (two-way,
cosmetic) color mapping using only already-registered tokens, since `pv` is an open string set (Doc 18
§3) and must degrade gracefully for values outside the three known ones:

| `pv` value | Token |
|---|---|
| `official` | `Theatre.Colours.TextPrimary` on `Theatre.Colours.Accent`-tinted pill |
| `derived` | `Theatre.Colours.TextSecondary` on transparent/outline pill |
| `mixed` | `Theatre.Colours.Warning` (`#F2B84B`) — a real data-quality flag, matching what Doc 18 §1.3 already treats it as |
| anything else | `Theatre.Colours.TextMuted` fallback, never an unhandled/blank pill |

No new color tokens required.

### 5.4 Lens / Pose numeric fields, buttons, and the channel-glyph gap

- **Focal / f-stop / focus-distance / sensor-shift H/V, and Pose's location/rotation fields**: each is one
  `STheatreNumericBox<float>` (`STheatreNumericBox.h` — already styled via `FTheatreAppStyle::
  MakeRoundedInputStyle`, exact fit, no changes needed).
- **The "small physical-channel glyph next to each slider" (§3 item 3)**: this is the one genuinely new
  piece in this pass — **`STheatreHudBindingRow`**, specified in full in Doc 17 §4 because the HUD needs
  six full-size instances of it and the console needs one compact instance per bindable Lens param. Both
  callers are new widgets in the same feature, both need the identical assigned/vacant/held visual rule,
  so it's centralized once in `TheatreSlateStyle` rather than written twice. The console instance passes
  `bCompact = true` (Doc 17 §4.2).
- **Commit Pose**: `STheatreIconButton` with `DefaultBtnColor = Theatre.Colours.Accent` (already a
  supported constructor arg — this is a primary action, so it gets the accent tint every other primary
  action pill in the plugin gets), `.IsEnabled(!bIsRecording)` — plain inherited `SWidget` attribute,
  no new plumbing.
- **"Pick Target…" / "Disable Tracking"**: `STheatreIconButton` with `bFlat = true` (secondary actions).
- **Aim's tracking/manual readout inside the Pose section**: a plain `STextBlock`
  (`Theatre.Colours.Accent` when tracking, `Theatre.Colours.TextSecondary` when manual) — deliberately
  **not** a new widget; it's a one-line, one-call-site color switch and doesn't earn a wrapper (contrast
  with §5.4's channel glyph, which is reused across two widgets and therefore does).

### 5.5 Guides section

- **Thirds / Golden-ratio (mutually exclusive, §3 item 5 / Doc 17 §2)**: `STheatreToggleSwitch`
  (`LeftLabel = "Thirds"`, `RightLabel = "Golden"`) — an exact, purpose-built fit; this widget's own
  doc comment (`STheatreToggleSwitch.h:18-27`) describes precisely this "exactly one side active" shape.
- **Safe areas / Aspect mattes (independent booleans)**: two `STheatreIconToggleButton` instances —
  matches how every other independent on/off affordance in the plugin is built, not a raw `SCheckBox`.

### 5.6 Module dependency — the fix Doc 19 §1.2 is missing

Every widget above is either an existing `STheatreXxx` type or the new `STheatreHudBindingRow` — both
live in `TheatreSlateStyle`, and `FTheatreAppStyle::Get()` is called directly by the panel for the
`SExpandableArea`/`SSearchBox` styling in §5.1-5.3. **`TheatreCameraConsole.Build.cs`'s dependency list
as drafted in Doc 19 §1.2 does not include `TheatreSlateStyle` at all** — see Doc 19 §1.0/§1.2 amendment
for the fix; this is a hard compile blocker for `SCameraConsolePanel.cpp`, not a style-consistency nit.
