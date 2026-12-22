# Task J — AssetLib/Timeline collapsed-strip gap (hidden-outliner chip + Media Panel)

## Root cause — hypothesis CORRECTED, not confirmed as stated

The brief's premise ("uses a hardcoded/stale margin instead of querying live") is **not** what was
found. `FTheatreEditorModule::MountMediaPanelOverlay()`'s `Padding_Lambda` (`TheatreEditor.cpp`) was
**already** calling `ITheatreViewportService::GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom)` live,
every layout pass, exactly per the Task GH pattern — that part was not broken.

**Actual bug**: the lambda then added `+ Gap` (`GetChromeGap()`) to that live value **unconditionally**,
in both the open-drawer and collapsed-drawer-tab cases. Read `STheatreChipDock::GetEdgeChromeExtent`
(`Source\Programs\TheatreEditor\Source\TheatreEditorLauncher\Private\STheatreChipDock.cpp:342-374`,
read fresh, not edited) to confirm: when a bottom panel is OPEN it returns `PanelExtent` (size + its own
built-in `DrawerFlushGain` inset) — a value that already wants one further chrome-gap of breathing room
above it, which is correct and intentional (comment: "Anchored ONE CHROME GAP above whatever currently
occupies the bottom edge"). When the panel is CLOSED it returns the collapsed drawer tab's own height —
and that value's doc comment explicitly says it exists so callers "clear the tab instead of clipping its
top edge," i.e. it IS the flush offset, with no additional gap wanted. The old code's blanket `+ Gap`
therefore left a `Gap`-sized (`GetDockChromeGap()`, ~`FloatPadding`) visible strip between the row and
the collapsed tab's top edge — exactly the reported symptom — while (correctly) preserving the intended
spacing in the open-drawer case.

Both reported elements — the hidden-outliner "Outliner (O)" restore chip and the `STheatreMediaPanel`
playback panel — are siblings inside the **same** `SBox`/`Padding_Lambda` in `MountMediaPanelOverlay()`,
so this is **one** shared positioning mechanism, not two. No separate chip-dock-panel-desc mechanism was
involved for either element (contra the brief's "two different fixes" contingency) — one fix covers both.

## Fix

`Source\TheatreEditor\Private\TheatreEditor.cpp`, `FTheatreEditorModule::MountMediaPanelOverlay()`
(the `Padding_Lambda` inside the top-level `SNew(SBox)...` around line 613-662):

- Added `bool bBottomPanelOpen`, set via `VS->IsDockPanelOpen(FName("TheatreAssetLibrary")) ||
  VS->IsDockPanelOpen(FName("TheatreTimeline"))` (both ids probed; `IsDockPanelOpen` returns `false` for
  an unregistered/unknown id per its own contract, so only the mode's actually-registered panel answers —
  no risk of miscounting since the two are mutually exclusive by mode).
- The chrome gap above the drawer is now `bBottomPanelOpen ? Gap : 0.f`, so:
  - **Open** drawer (Asset Library or Timeline expanded): unchanged — `BottomOffset + Gap`, same as
    before, no regression.
  - **Collapsed** drawer tab: `BottomOffset + 0.f` — flush against the tab's top edge.
- `BottomOffset` itself (the live `GetDockEdgeChromeExtent(Bottom)` query, with the `TheatreDrawerTabHeight`
  fallback) is untouched.

No other files touched. Did not enter `SCameraHudOverlay.cpp` or any `STheatreChipDock`/
`TheatreViewportService` launcher file for editing (read them fresh, read-only, to confirm the mechanism)
— per the parallel-task boundary warning, and because a launcher-side change would need a build to
verify a cross-module signature, which is out of bounds here anyway (no new API was needed).

## Compile-risk / runtime checkpoints (not build-verified — standing constraint honored, no build/launch run)

1. `FName("TheatreAssetLibrary")` / `FName("TheatreTimeline")` are the same literal id strings already
   used verbatim elsewhere in this same file (`SetAssetLibraryChipVisible`, `SetTimelinePanelVisible`,
   the `"TheatreOutliner"` restore-button visibility lambda) — no new dependency, no new include.
2. `ITheatreViewportService::IsDockPanelOpen` was already included/used in this file; no signature change,
   no header edit anywhere.
3. **Runtime checkpoint 1 (Set Design):** collapse the Asset Library strip (click it or press 3) — confirm
   the "Outliner (O)" restore chip (if the Outliner is also collapsed) sits flush against the top of the
   collapsed Asset Library tab, no visible gap. Expand it again — confirm the restore chip lifts back up
   with the same spacing as before this change (one chrome gap above the open strip).
4. **Runtime checkpoint 2 (Shot Design):** collapse the Timeline drawer — confirm BOTH the restore chip
   (if Outliner collapsed) and the Media Panel (play/pause/timestamp row) sit flush against the collapsed
   Timeline tab's top edge. Expand the Timeline again — confirm both slide back up to their prior
   (pre-fix, already-correct) expanded-state spacing, unchanged.
5. Only one bottom panel is ever registered at a time by construction (`MakeAssetLibraryDockDesc` /
   `MakeTimelineDockDesc` share `ToggleKey = "Three"` and are mutually exclusive per mode) — if that
   invariant is ever broken (both registered simultaneously), `bBottomPanelOpen` would OR their states
   together, which degrades gracefully (still correct: gap shown if either is open) rather than silently
   wrong.

## Standing constraint honored
No build run, no editor launch, no compile attempted.
