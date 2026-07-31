# Styling inventory — commit `9089689ed83b`

**Verification checklist.** Every row below is independently checkable by direct inspection of the
merged tree (grep for the exact identifier / literal named in the "Exact value / definition" column).
The `Verified` column has since been filled for every row; its validity is bounded by the "Verification
stamp" table below.

---

## Preamble

| Field | Value |
|---|---|
| Commit SHA | `9089689ed83b2943a77dece92f4116f85ad64a89` |
| Subject | `Outliner Refactor & Styling and  #WIP Timeline Refactor & Styling` |
| Author / date | Killer Being &lt;rahul.p@mihira.studio&gt; — Fri Jul 24 13:01:00 2026 +0530 |
| Fork point | `ad62305af72977d581414617b4e5efcb74141df2` ("security updates, plus general tightening.") |
| Branch it arrives from | `origin/Theatre-3.1.0` (tip `a89f33721937`, a merge commit with no content of its own) |
| Target branch | `Theatre-3.1.0-OutlinerMVVM` |
| Diffstat | 37 files changed, 1011 insertions(+), 326 deletions(-) |
| Method | Full `git show` diff read for **every** one of the 37 files (no sampling), plus `git show <sha>:<path>` for the whole post-commit `FTheatreAppStyle.cpp`, `TheatreOutliner.cpp` and asset-tree listings where the diff alone was insufficient (pre-existing brush definitions, `ComputePrimCount`, `Theatre.Outliner.ListItemHeight`, SVG asset presence). |

### Verification stamp

| Field | Value |
|---|---|
| Verified against | branch `Theatre-3.1.0-OutlinerMVVM` |
| Verification baseline commit | `6b94c8ce3921` (the hand-re-application of the styling) |
| Amended after | `049e31bf9e64` (restored `FScopedTransaction` on the visibility toggle — see item 81) |
| Further amended after | `f23daa2d6543` (rewrote the stale-icon rationale comment block and added two widget includes in `TheatreUsdStageTreeView.cpp`; net +37 lines — 43 insertions, 6 deletions — at ~line 194) |
| Outstanding items | **none.** All 212 rows resolve to YES, YES-with-ratified-deviation, or N/A |

The `Verified` cells below are valid **only as of the commits named above**. If any file named in the
"Exact value / definition" or `Verified` columns changes, re-check the affected rows — a stale `Verified`
cell reads exactly like a fresh one. In particular: any bare `file:line` citation elsewhere in this
document is valid only as of the baseline commit and has shifted by roughly **+37 lines below line 194**
of `TheatreUsdStageTreeView.cpp` as of `f23daa2d6543` — locate facts by grepping the named
identifier/literal, not by trusting a line number.

### Conflicting files (confirmed by `git merge-tree --write-tree HEAD origin/Theatre-3.1.0`, read-only)

Exactly three files conflict. Everything else auto-merges.

1. `Engine/Plugins/Theatre/Source/TheatreEditor/Private/TheatreOutliner.cpp`
2. `Engine/Plugins/Theatre/Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp`  ← resolved `--ours` wholesale; **every** item below sourced here must be hand-re-applied against `FNodeSnapshot`
3. `Engine/Plugins/Theatre/Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp`

Notably **`TheatreUsdStageTreeView.h` auto-merges cleanly** — the `UE::TheatreOutlinerColumns` constants arrive with no action needed.

### Full file list with line counts (`+`/`-`)

| File | + | − |
|---|---|---|
| `Source/Theatre/Private/TimelineObjects/TheatreAnimTake.cpp` | 5 | 0 |
| `Source/Theatre/Private/TimelineObjects/TheatreCameraTake.cpp` | 6 | 1 |
| `Source/Theatre/Private/TimelineObjects/TheatreVCamTake.cpp` | 6 | 1 |
| `Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp` | 5 | 0 |
| `Source/Theatre/Public/ITheatreViewportService.h` | 9 | 0 |
| `Source/Theatre/Public/TimelineObjects/TheatreAnimTake.h` | 3 | 2 |
| `Source/Theatre/Public/TimelineObjects/TheatreCameraTake.h` | 2 | 1 |
| `Source/Theatre/Public/TimelineObjects/TheatreTakeBase.h` | 2 | 0 |
| `Source/Theatre/Public/TimelineObjects/TheatreVCamTake.h` | 2 | 1 |
| `Source/Theatre/Public/TimelineObjects/TheatreWaypointTake.h` | 1 | 0 |
| `Source/TheatreEditor/Private/Core/TheatreTabFactory.cpp` | 9 | 1 |
| `Source/TheatreEditor/Private/TheatreEditor.cpp` | 12 | 41 |
| **`Source/TheatreEditor/Private/TheatreOutliner.cpp`** | **80** | **6** |
| **`Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp`** | **212** | **129** |
| `Source/TheatreEditor/Private/TheatreUsdStageTreeView.h` | 15 | 0 |
| `Source/TheatreEditor/Private/Widgets/STheatreMediaPanel.cpp` | 12 | 3 |
| `Source/TheatreEditor/Private/Widgets/STheatreMediaPanel.h` | 5 | 2 |
| `Source/TheatreEditor/Public/TheatreEditor.h` | 5 | 3 |
| `Source/TheatreSlateStyle/Private/FTheatreAppStyle.cpp` | 128 | 9 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreBreadcrumb.cpp` | 67 | 10 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreHeader.cpp` | 1 | 0 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreHeaderTitle.cpp` | 1 | 0 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreIconButton.cpp` | 6 | 3 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreOutlineRow.cpp` **(new)** | 64 | 0 |
| `Source/TheatreSlateStyle/Private/Widgets/STheatreSubHeaderStrip.cpp` **(new)** | 41 | 0 |
| `Source/TheatreSlateStyle/Public/FTheatreAppStyle.h` | 4 | 0 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreBreadcrumb.h` | 6 | 4 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreHeader.h` | 3 | 0 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreHeaderTitle.h` | 5 | 1 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreIconButton.h` | 9 | 2 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreOutlineRow.h` **(new)** | 29 | 0 |
| `Source/TheatreSlateStyle/Public/Widgets/STheatreSubHeaderStrip.h` **(new)** | 30 | 0 |
| `Source/TheatreTimeline/Private/Widgets/STakeRow.cpp` | 52 | 60 |
| `Source/TheatreTimeline/Private/Widgets/STheatreTimeline.cpp` | 92 | 21 |
| **`Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp`** | **36** | **21** |
| `Source/TheatreTimeline/Public/Widgets/STheatreTimeline.h` | 17 | 0 |
| `Engine/Source/Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/STheatreChipDock.cpp` | 29 | 4 |

(Plugin-relative paths above are under `Engine/Plugins/Theatre/`, except the last row.)

### Note on the brief's acceptance-criterion 1 "7 brushes"

**The number 7 is wrong as a count of icon brushes, under every reading.** The real counts:

- **11** brand-new `Theatre.Icons.*` brush keys registered (Section A).
- **7** existing `Theatre.Icons.*` keys retargeted to a different asset/size (Section B) — this is
  almost certainly what "7" referred to, but it is the *retarget* count, not the icon-map count.
- **8** distinct brushes referenced by the Outliner icon map `GetIconForTreeItem` (Section N):
  7 mapped outcomes + 1 fallback.
- **18** total icon-brush registration changes in `FTheatreAppStyle::Initialize()`.

State this explicitly in any downstream verification: **the icon map is 8 brushes / 7 mapped outcomes,
and the style-set icon churn is 11 new + 7 retargeted.**

---

## Section A — NEW `Theatre.Icons.*` brush registrations (11)

All in `FTheatreAppStyle::Initialize()`, `Source/TheatreSlateStyle/Private/FTheatreAppStyle.cpp`.
All are `new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("<path>"), TEXT(".svg")), <size>)`.
`Icon16x16 = FVector2D(16,16)`, `Icon20x20 = FVector2D(20,20)`. Content root = `<Plugin>/Resources`.

| # | Item | Exact value / definition | Source site in 9089689 | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|
| 1 | `Theatre.Icons.CameraTake` | `icons/camera.svg`, `Icon16x16` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 2 | `Theatre.Icons.VCamTake` | `icons/photo-camera.svg`, `Icon16x16` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 3 | `Theatre.Icons.Shot` | `icons/clapperboard.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 4 | `Theatre.Icons.Filmstrip` | `icons/filmstrip.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 5 | `Theatre.Icons.Pause` | `icons/pause.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 6 | `Theatre.Icons.Stop` | `icons/stop.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 7 | `Theatre.Icons.Character` | `icons/person.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 8 | `Theatre.Icons.Environment` | `icons/mountain.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 9 | `Theatre.Icons.Props` | `icons/cube.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 10 | `Theatre.Icons.DirectionalLight` | `icons/sun.svg`, `Icon20x20` | `FTheatreAppStyle.cpp` `Initialize()` | No | arrives clean | YES |
| 11 | `Theatre.Icons.ChevronLeft` | `icons/chevron-left.svg`, `Icon16x16` | `FTheatreAppStyle.cpp` `Initialize()` (right after `Theatre.Icons.Back`) | No | arrives clean | YES |

## Section B — RETARGETED existing `Theatre.Icons.*` brushes (7)

| # | Item | Before (at `ad62305`) | After (at `9089689`) | Source site | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|---|
| 12 | `Theatre.Icons.AnimationTake` | `FSlateImageBrush(ResourcesDir / "AnimationTakeIcon.png", FVector2D(16,16))` | `FSlateVectorImageBrush("icons/motion-file.svg", Icon16x16)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 13 | `Theatre.Icons.WaypointTake` | `FSlateImageBrush(ResourcesDir / "WaypointTakeIcon.png", FVector2D(16,16))` | `FSlateVectorImageBrush("icons/waypoint-spline.svg", Icon16x16)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 14 | `Theatre.Icons.Play` | `FSlateImageBrush(ResourcesDir / "play.png", FVector2D(24,24))` | `FSlateVectorImageBrush("icons/play.svg", Icon20x20)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 15 | `Theatre.Icons.Rewind` | `FSlateImageBrush(ResourcesDir / "rewind.png", FVector2D(24,24))` | `FSlateVectorImageBrush("icons/chevrons-left.svg", Icon20x20)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 16 | `Theatre.Icons.Record` | `FSlateImageBrush(ResourcesDir / "record.png", FVector2D(24,24))` | `FSlateVectorImageBrush("icons/record.svg", Icon20x20)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 17 | `Theatre.Icons.Delete` | `FSlateImageBrush(ResourcesDir / "DeleteIcon.png", FVector2D(12,12))` | `FSlateVectorImageBrush("icons/trash.svg", Icon20x20)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |
| 18 | `Theatre.Icons.Timeline` | `FSlateVectorImageBrush("icons/filmstrip.svg", Icon16x16)` | `FSlateVectorImageBrush("icons/panel.svg", Icon16x16)` | `FTheatreAppStyle.cpp` | No | arrives clean | YES |

> Item 18 side-effect: the *filmstrip* artwork is no longer reachable via `Theatre.Icons.Timeline`;
> it moved to the new `Theatre.Icons.Filmstrip` (item 4) at 20x20 instead of 16x16.
> Item 15 side-effect: `Theatre.Icons.Rewind` and `Theatre.Icons.Back` now point at the **same**
> asset (`icons/chevrons-left.svg`), at 20x20 and 16x16 respectively.

## Section C — ⚠ MISSING SVG ASSETS (10) — blocking, not in the repo at all

`Engine/Plugins/Theatre/Resources/icons/` is covered by a `*` catch-all at `.gitignore:17`; the 34
tracked SVGs there were force-added individually. **Ten SVGs referenced by this commit were never
added.** Verified absent from: the commit tree, `origin/Theatre-3.1.0` tip, `HEAD`, and the working
copy on disk. `FSlateVectorImageBrush` on a missing file yields no artwork at runtime.

| # | Missing asset | Brush key(s) that reference it | Item ref | Action | Verified |
|---|---|---|---|---|---|
| 19 | `icons/motion-file.svg` | `Theatre.Icons.AnimationTake` | 12 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 20 | `icons/waypoint-spline.svg` | `Theatre.Icons.WaypointTake` | 13 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 21 | `icons/photo-camera.svg` | `Theatre.Icons.VCamTake` | 2 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 22 | `icons/pause.svg` | `Theatre.Icons.Pause` | 5 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 23 | `icons/stop.svg` | `Theatre.Icons.Stop` | 6 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 24 | `icons/play.svg` | `Theatre.Icons.Play` | 14 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 25 | `icons/record.svg` | `Theatre.Icons.Record` | 16 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 26 | `icons/trash.svg` | `Theatre.Icons.Delete` | 17 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 27 | `icons/panel.svg` | `Theatre.Icons.Timeline` | 18 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |
| 28 | `icons/chevron-left.svg` | `Theatre.Icons.ChevronLeft` | 11 | source/commit the asset | YES (registration present) - .svg ABSENT on disk |

Present and confirmed on disk (so the corresponding brushes will render): `camera.svg`,
`clapperboard.svg`, `filmstrip.svg`, `cube.svg`, `mountain.svg`, `person.svg`, `sun.svg`,
`point-light.svg`, `folder-open.svg`, `help-circle.svg`, `people.svg`, `plus.svg`, `chevrons-left.svg`,
`eye.svg`, `eye-off.svg`.

## Section D — Colour tokens

| # | Item | Exact value / definition | Source site in 9089689 | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|
| 29 | `Theatre.Colours.PanelBackground` **(new)** | `FLinearColor(FColor::FromHex(TEXT("#101119")))` | `FTheatreAppStyle::Initialize()`, colour-token block, immediately after `Theatre.Colours.Accent` | No | arrives clean | YES |
| 30 | **`Theatre.Colours.Warning` (new) — the "sun tint"** | `FLinearColor(FColor::FromHex(TEXT("#F2B84B")))` (no opacity modifier) | `FTheatreAppStyle::Initialize()`, immediately after `Theatre.Colours.TextMuted` | No | arrives clean | YES |
| 31 | `Theatre.Colours.TakeAnim` **(new)** | `FLinearColor(FColor::FromHex(TEXT("#4A9EFF")))` | `FTheatreAppStyle::Initialize()`, "Take-type accent colours" block | No | arrives clean | YES |
| 32 | `Theatre.Colours.TakeCamera` **(new)** | `FLinearColor(FColor::FromHex(TEXT("#EC4899")))` | same block | No | arrives clean | YES |
| 33 | `Theatre.Colours.TakeVCam` **(new)** | `FLinearColor(FColor::FromHex(TEXT("#22D3EE")))` | same block | No | arrives clean | YES |
| 34 | `Theatre.Panels.Background` **(changed brush)** | `new FSlateColorBrush(FLinearColor(FColor::FromHex("#101119")))` — was `#181614`; comment changed from "Baahubali_Previz_v07 Asset Library bar, user-supplied exact value" to "cool near-black panel fill, shared across all panels" | `FTheatreAppStyle::Initialize()`, first `Set` after `SetContentRoot` | No | arrives clean | YES |

### Consumption sites of `Theatre.Colours.Warning` (item 30)

| # | Consumption site | Exact usage | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 35 | Outliner sun/directional-light icon tint | `GetIconColorForTreeItem()` returns `FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))` when parent is `lightrig` **and** prim `IsA("DistantLight")` | **YES** — `TheatreUsdStageTreeView.cpp` | **hand-re-apply** | YES (deviation, ratified) - site present but predicate narrowed to exact TypeName=="DistantLight" (not polymorphic IsA) - ratified as an accepted risk in brief 10 "Risks & open questions" (safe today; would break silently on a derived light schema) |
| 36 | Waypoint-take icon tint | `UTheatreWaypointTake::GetIconColor()` → `FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))` | No — `Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp` | arrives clean | YES |

### Colour tokens unchanged but with NEW consumption sites

| # | Token | Literal (unchanged) | New consumers introduced by this commit | Verified |
|---|---|---|---|---|
| 37 | `Theatre.Colours.Accent` | `#8B5CF6` | `Theatre.TableRow` blends (item 45); `Theatre.Breadcrumb.CurrentPill` (item 44); `STheatreHeader.IconColor` in both Timeline `BuildWidget()` branches (SCOPED OUT, items 96/97) | YES |
| 38 | `Theatre.Colours.TextPrimary` | `#F2F3F7` @ 0.95 | `STheatreOutlineRow` label (item 57); `Theatre.TableRow` text + selected-text (item 45); breadcrumb current-pill icon + label (items 68, 69) | YES |
| 39 | `Theatre.Colours.TextSecondary` | `#9AA1B0` @ 0.9 | `STheatreOutlineRow` default icon tint (item 55); `STheatreSubHeaderStrip` title (item 62); Outliner "V"/"P" labels (items 84, 86); Outliner help-circle (item 82); count badge (item 79); `GetIconColorForTreeItem` fallback (item 77); breadcrumb back chevron + back label (items 65, 66); Timeline/Take icon-button tints (SCOPED OUT) | YES |
| 40 | `Theatre.Colours.TextMuted` | `#6B7280` @ 0.7 | Outliner top + bottom `SSeparator` colour (items 88, 90); Timeline `"\|"` divider text (SCOPED OUT) | YES |
| 41 | `Theatre.Colours.ButtonDefault` | `#242736` @ 0.9 | Breadcrumb `BackButtonStyle()` hover colour (item 64) | YES |
| 42 | `Theatre.Colours.TrackLane` | `FColor(199, 207, 214, 20)` | `STakeRow::OnPaint` (SCOPED OUT, item 93) — tint unchanged, geometry changed | YES |

## Section E — Named widget styles / composite brushes

| # | Item | Exact value / definition | Source site | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|
| 43 | `FTheatreAppStyle::Blend(A, B, Alpha)` **(new static)** | Declared in `FTheatreAppStyle.h` as `static FLinearColor Blend(const FLinearColor& A, const FLinearColor& B, float Alpha);`. Implementation blends in **sRGB byte space, not linear**: `GammaA = A.ToFColorSRGB()`, `GammaB = B.ToFColorSRGB()`, per-channel `(uint8)FMath::RoundToInt(FMath::Lerp((float)GammaA.C, (float)GammaB.C, Alpha))` for R/G/B (alpha channel **not** blended — the `FColor` 3-arg ctor leaves A=255), then `return FLinearColor(GammaBlend);` | `FTheatreAppStyle.cpp`, directly above `MakeRoundedBrush`; decl in `FTheatreAppStyle.h` after `Disabled()` | No | arrives clean | YES |
| 44 | `Theatre.Breadcrumb.CurrentPill` **(new brush)** | `new FSlateRoundedBoxBrush(Blend(Get().GetColor("Theatre.Colours.PanelBackground"), Get().GetColor("Theatre.Colours.Accent"), 0.45f), 6.f)` — corner radius **6.f** | `FTheatreAppStyle::Initialize()`, immediately after the take-accent colour block, **before** the font tokens | No | arrives clean | YES |
| 45 | **`Theatre.TableRow` (new `FTableRowStyle`)** | See the full sub-table below | `FTheatreAppStyle::Initialize()`, braced block immediately before `FSlateStyleRegistry::RegisterSlateStyle(*StyleSet)` | No | arrives clean | YES |

### 45 — `Theatre.TableRow` sub-brushes and colours (all must be present)

Base: `FTableRowStyle RowStyle = FTableRowStyle::GetDefault();` — drop indicators and the parent-row
brush are **deliberately inherited from the engine default** (not overridden).

Locals:
- `const FLinearColor RowHoverTint(1.f, 1.f, 1.f, 0.05f);`
- `const FLinearColor Accent = Get().GetColor("Theatre.Colours.Accent");`
- `const FLinearColor PanelBackground = Get().GetColor("Theatre.Colours.PanelBackground");`
- `SelectedActive           = Blend(PanelBackground, Accent, 0.35f)`
- `SelectedActiveHovered    = Blend(PanelBackground, Accent, 0.45f)`
- `SelectedInactive         = Blend(PanelBackground, Accent, 0.2f)`
- `SelectedInactiveHovered  = Blend(PanelBackground, Accent, 0.28f)`

All brushes built with `MakeRoundedBrush(<colour>, 0.f)` — i.e. `FSlateBrush` with
`DrawAs = ESlateBrushDrawType::RoundedBox`, `OutlineSettings = FSlateBrushOutlineSettings(0.f)`,
`TintColor = FSlateColor(<colour>)`. **Corner radius is 0 on every row brush.**

| # | Setter | Exact argument | Verified |
|---|---|---|---|
| 45.1 | `SetEvenRowBackgroundBrush` | `FSlateNoResource()` | YES |
| 45.2 | `SetEvenRowBackgroundHoveredBrush` | `MakeRoundedBrush(RowHoverTint, 0.f)` | YES |
| 45.3 | `SetOddRowBackgroundBrush` | `FSlateNoResource()` | YES |
| 45.4 | `SetOddRowBackgroundHoveredBrush` | `MakeRoundedBrush(RowHoverTint, 0.f)` | YES |
| 45.5 | `SetActiveBrush` | `MakeRoundedBrush(SelectedActive, 0.f)` | YES |
| 45.6 | `SetActiveHoveredBrush` | `MakeRoundedBrush(SelectedActiveHovered, 0.f)` | YES |
| 45.7 | `SetInactiveBrush` | `MakeRoundedBrush(SelectedInactive, 0.f)` | YES |
| 45.8 | `SetInactiveHoveredBrush` | `MakeRoundedBrush(SelectedInactiveHovered, 0.f)` | YES |
| 45.9 | `SetActiveHighlightedBrush` | `MakeRoundedBrush(SelectedActive, 0.f)` (same as 45.5) | YES |
| 45.10 | `SetInactiveHighlightedBrush` | `MakeRoundedBrush(SelectedInactive, 0.f)` (same as 45.7) | YES |
| 45.11 | `SetSelectorFocusedBrush` | `FSlateNoResource()` | YES |
| 45.12 | `SetTextColor` | `FSlateColor(Get().GetColor("Theatre.Colours.TextPrimary"))` | YES |
| 45.13 | `SetSelectedTextColor` | `FSlateColor(Get().GetColor("Theatre.Colours.TextPrimary"))` | YES |
| 45.14 | Registration | `StyleSet->Set("Theatre.TableRow", RowStyle);` | YES |

**Derived values (informational — not literals in source; useful for eyeballing a screenshot).**
`Accent #8B5CF6 = (139,92,246)`, `PanelBackground #101119 = (16,17,25)`, blended per-channel in sRGB bytes:

| Alpha | Result | Hex |
|---|---|---|
| 0.20 (`SelectedInactive`) | (41, 32, 69) | `#292045` |
| 0.28 (`SelectedInactiveHovered`) | (50, 38, 87) | `#322657` |
| 0.35 (`SelectedActive`) | (59, 43, 102) | `#3B2B66` |
| 0.45 (`SelectedActiveHovered`, and `Theatre.Breadcrumb.CurrentPill`) | (71, 51, 124) | `#47337C` |

### 45 — `Theatre.TableRow` consumption sites (3)

| # | Consumer | Exact usage | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 46 | Outliner tree rows | `STheatreUsdOutlineTreeRow::Construct` → `STableRow<FTheatreUsdPrimViewModelRef>::FArguments().Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` | **YES** — `TheatreUsdStageTreeView.cpp` | **hand-re-apply** | YES (deviation) - row class is STheatreVmStageTreeRow / STableRow<TSharedPtr<FTheatreVmTreeItem>>; Style arg exact |
| 47 | Timeline prim rows | `STimelineOutliner::OnGenerateRow` → `SNew(STableRow<FName>, OwnerTable).Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` | **YES** — `STimelineOutliner.cpp` | **hand-re-apply** (in scope: adoption of shared styling in the timeline outliner) | YES |
| 48 | Timeline take rows | `STimelineOutliner::OnGenerateTakeRow` → `SNew(STableRow<TObjectPtr<UTheatreTakeBase>>, OwnerTable).Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` | **YES** — `STimelineOutliner.cpp` | **hand-re-apply** | YES |

## Section F — Float / scalar style keys and layout constants

| # | Item | Exact value / definition | Source site | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|
| 49 | **`Theatre.Outliner.ListItemHeight`** | `StyleSet->Set("Theatre.Outliner.ListItemHeight", 20.f);` — **UNCHANGED by this commit** (pre-exists at `ad62305`; sits in the "Merged from the retired FTheatreUsdEditorStyle" block, comment `// Height of items in the stage/layer tree views`) | `FTheatreAppStyle.cpp` `Initialize()` | No | verify only — value must remain `20.f` | YES |
| 50 | `Theatre.Outliner.ListItemHeight` consumer — row min height **(NEW)** | `STheatreOutlineRow::Construct`: `SNew(SBox).MinDesiredHeight(FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight"))` wrapping the row's `SHorizontalBox` | `STheatreOutlineRow.cpp` | No | arrives clean | YES |
| 51 | `Theatre.Outliner.ListItemHeight` consumer — visibility widget box (pre-existing, moved) | `STheatreUsdOutlineTreeRow::MakeVisibilityWidget()`: `const float ItemSize = FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight");` then `SNew(SBox).HeightOverride(ItemSize).WidthOverride(ItemSize)` around the eye button, and the same `ItemSize` box for the no-visibility-attribute early-out | **YES** — `TheatreUsdStageTreeView.cpp` | **hand-re-apply** | YES |
| 52 | `UE::TheatreOutlinerColumns::CountColumnWidth` **(new)** | `constexpr float CountColumnWidth = 14.f;` | `TheatreUsdStageTreeView.h`, new `namespace UE::TheatreOutlinerColumns` placed above `#if USE_USD_SDK` | No (`.h` auto-merges) | arrives clean | YES |
| 53 | `UE::TheatreOutlinerColumns::EyeColumnWidth` **(new)** | `constexpr float EyeColumnWidth = 20.f;` | same namespace | No | arrives clean | YES |
| 54 | `UE::TheatreOutlinerColumns::PayloadColumnWidth` **(new)** | `constexpr float PayloadColumnWidth = 20.f;` | same namespace | No | arrives clean | YES |

> Column-order contract documented in the `UE::TheatreOutlinerColumns` comment: per-row layout is
> **`[Eye][Count spacer][Payload]`**; the eye sits under the `"V"` sub-header label; under `"P"` sits
> **either** the payload checkbox (prim rows) **or** the child count (category folders) — mutually
> exclusive. The Count column is an **empty spacer** in the rows, reproducing the gap between the
> `"V"` and `"P"` labels. Eye/Payload widths (20.f) match `Theatre.Outliner.ListItemHeight` (20.f).

## Section G — `STheatreOutlineRow` (NEW shared widget) — full composition

Files: `Source/TheatreSlateStyle/Public/Widgets/STheatreOutlineRow.h` (29 lines, new),
`Source/TheatreSlateStyle/Private/Widgets/STheatreOutlineRow.cpp` (64 lines, new).
Class: `class THEATRESLATESTYLE_API STheatreOutlineRow : public SCompoundWidget`.
Header doc-comment (verbatim, must be present): *"Shared in-row content for Outliner and both Timeline
outline views (Scene/Shot): [icon] [label] ...fill... [trailing slot]. Expand/collapse and indent are
owned by the hosting tree/list, not this widget. See Docs/UI_System_Decisions.md §5."*

### Declared arguments (exact names, macros, defaults, ordering)

| # | Arg | Macro | Default in `SLATE_BEGIN_ARGS` initializer | Verified |
|---|---|---|---|---|
| 55a | `Icon` | `SLATE_ARGUMENT(const FSlateBrush*, Icon)` | `_Icon(nullptr)` | YES |
| 55b | `IconColor` | `SLATE_ATTRIBUTE(FSlateColor, IconColor)` — comment: *"Left unset -> defaults to Theatre.Colours.TextSecondary in Construct."* | (no initializer — unset) | YES |
| 55c | `Label` | `SLATE_ATTRIBUTE(FText, Label)` | `_Label(FText::GetEmpty())` | YES |
| 55d | `Trailing` | `SLATE_NAMED_SLOT(FArguments, Trailing)` | — | YES |

Declaration order in `SLATE_END_ARGS` block: `Icon`, `IconColor`, `Label`, `Trailing`.

### Construct() Slate hierarchy (exact)

```
ChildSlot
[
  SBox
    .MinDesiredHeight( GetFloat("Theatre.Outliner.ListItemHeight") )   // = 20.f
  [
    SHorizontalBox  ("Content", built before ChildSlot)
      // Slot 1 — ONLY added when InArgs._Icon is non-null (raw pointer truthiness)
      + Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
        [ SImage
            .Image(InArgs._Icon)
            .ColorAndOpacity(IconColor)
            .DesiredSizeOverride(FVector2D(16.f, 16.f)) ]
      // Slot 2 — always
      + Slot().FillWidth(1.f).VAlign(VAlign_Center)
        [ STextBlock
            .Text(InArgs._Label)
            .Font(GetFontStyle("Theatre.Font.Body"))
            .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextPrimary"))) ]
      // Slot 3 — always (even when the trailing slot is empty)
      + Slot().AutoWidth().VAlign(VAlign_Center)
        [ InArgs._Trailing.Widget ]
  ]
]
```

| # | Fact to verify | Exact value | Verified |
|---|---|---|---|
| 55 | Icon slot default colour | `const FSlateColor IconColor = InArgs._IconColor.IsSet() ? InArgs._IconColor.Get() : FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));` | YES |
| 56 | Icon slot geometry | `AutoWidth`, `VAlign_Center`, `Padding(0.f, 0.f, 6.f, 0.f)`, `DesiredSizeOverride(FVector2D(16.f, 16.f))` | YES |
| 57 | Label slot | `FillWidth(1.f)`, `VAlign_Center`, font `Theatre.Font.Body`, colour `Theatre.Colours.TextPrimary` | YES |
| 58 | Trailing slot | `AutoWidth()`, `VAlign_Center`, hosts `InArgs._Trailing.Widget` verbatim | YES |
| 59 | Outer box | `SBox.MinDesiredHeight(GetFloat("Theatre.Outliner.ListItemHeight"))` — min, **not** `HeightOverride` | YES |
| 60 | Build guards | `BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION` / `END_SLATE_FUNCTION_BUILD_OPTIMIZATION` around `Construct` | YES |
| 61 | Includes | `Widgets/STheatreOutlineRow.h`, `FTheatreAppStyle.h`, `Widgets/Images/SImage.h`, `Widgets/Layout/SBox.h`, `Widgets/Text/STextBlock.h`, `Widgets/SBoxPanel.h`, `SlateOptMacros.h` | YES |

Consumers of `STheatreOutlineRow` introduced by this commit: Outliner tree row (item 71, CONFLICT),
`STimelineOutliner::CreatePrimRowWidget` (item 91, CONFLICT), `SOutlinerTakeRow` and
`SOutlinerShotsRow` in `STakeRow.cpp` (items 94, 95 — clean file, SCOPED OUT from the hand-re-apply
but arrive via the merge).

## Section H — `STheatreSubHeaderStrip` (NEW shared widget) — full composition

Files: `Public/Widgets/STheatreSubHeaderStrip.h` (30 lines, new),
`Private/Widgets/STheatreSubHeaderStrip.cpp` (41 lines, new).
Class: `class THEATRESLATESTYLE_API STheatreSubHeaderStrip : public SCompoundWidget`.
Header doc-comment (verbatim): *"Small label strip used below a panel's main header (Outliner;
Timeline Scene/Shot views): [TITLE label] ...fill... [optional trailing slot]. No background/border of
its own - callers that want a divider add their own SSeparator above/below it."*

| # | Arg | Macro | Default | Verified |
|---|---|---|---|---|
| 62a | `Title` | `SLATE_ATTRIBUTE(FText, Title)` | `_Title(FText::GetEmpty())` | YES |
| 62b | `VerticalPadding` | `SLATE_ARGUMENT(float, VerticalPadding)` — comment: *"Defaults to a comfortable stand-alone strip. Callers sharing this row's height with another widget (e.g. Timeline's time-scale ruler, which sizes its own font off the row's allotted height) should pass 0 so this strip doesn't inflate that row."* | **`_VerticalPadding(8.f)`** | YES |
| 62c | `Trailing` | `SLATE_NAMED_SLOT(FArguments, Trailing)` | — | YES |

```
ChildSlot
[
  SBox
    .Padding( FMargin(0.f, InArgs._VerticalPadding) )     // horizontal 0, vertical = arg (default 8.f)
  [
    SHorizontalBox
      + Slot().FillWidth(1.f).VAlign(VAlign_Center)
        [ STextBlock
            .Text(InArgs._Title)
            .Font(GetFontStyle("Theatre.Font.Label"))
            .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary"))) ]
      + Slot().AutoWidth().VAlign(VAlign_Center)
        [ InArgs._Trailing.Widget ]
  ]
]
```

| # | Fact to verify | Exact value | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 62 | Title text style | font `Theatre.Font.Label` (= `FCoreStyle::GetDefaultFontStyle("Bold", 10)`), colour `Theatre.Colours.TextSecondary` | No | arrives clean | YES |
| 63 | Padding / slots | `FMargin(0.f, VerticalPadding)`; title `FillWidth(1.f)` + `VAlign_Center`; trailing `AutoWidth()` + `VAlign_Center` | No | arrives clean | YES |
| 63a | Build guards + includes | `BEGIN/END_SLATE_FUNCTION_BUILD_OPTIMIZATION`; includes `FTheatreAppStyle.h`, `Widgets/Layout/SBox.h`, `Widgets/SBoxPanel.h`, `Widgets/Text/STextBlock.h`, `SlateOptMacros.h` | No | arrives clean | YES |

### Wiring sites of `STheatreSubHeaderStrip` (3)

| # | Site | Exact usage | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 63b | **Outliner** | `Title = FText::FromString(TEXT("OUTLINER"))`, with a populated `.Trailing()` (help icon + V/P labels — items 82–87). Hosted in an `SVerticalBox::Slot().AutoHeight().Padding(FMargin(12.f, 0.f, 16.f, 0.f))`. `VerticalPadding` **not** passed → default 8.f | **YES** — `TheatreOutliner.cpp` | **hand-re-apply** | YES |
| 63c | Timeline shot view | `Title = FText::FromString(TEXT("TAKES"))`, no trailing, replacing `SNullWidget::NullWidget` in the `FillWidth(OutlinerWidthCoef)` slot | No — `STheatreTimeline.cpp` | arrives clean (SCOPED OUT of re-apply) | YES |
| 63d | Timeline scene view | `Title = FText::FromString(TEXT("TIMECODE"))`, no trailing, same slot position | No — `STheatreTimeline.cpp` | arrives clean (SCOPED OUT of re-apply) | YES |

> Note the doc-comment's "pass 0 so this strip doesn't inflate that row" advice is **not followed** by
> either Timeline call site — both use the 8.f default. Flagged, not editorialised.

## Section I — `STheatreBreadcrumb` changes

Files: `Public/Widgets/STheatreBreadcrumb.h`, `Private/Widgets/STheatreBreadcrumb.cpp`.

### Header changes

| # | Item | Exact value / definition | Verified |
|---|---|---|---|
| 63e | New arg `CurrentIcon` | `SLATE_ARGUMENT(const FSlateBrush*, CurrentIcon)`, default `_CurrentIcon(nullptr)` | YES |
| 63f | New arg `BackLabel` | `SLATE_ARGUMENT(FText, BackLabel)`, default `_BackLabel(FText::GetEmpty())`; comment *"Text shown beside the back chevron (e.g. the parent view's name). Empty -> chevron only."* | YES |
| 63g | Existing args unchanged | `SLATE_ATTRIBUTE(FText, CurrentLabel)` (default `FText::GetEmpty()`), `SLATE_EVENT(FOnClicked, OnBackClicked)` | YES |
| 63h | Doc-comment rewritten | The old paragraph beginning *"Deliberately non-inverted affordance (fixes the open item flagged in Docs/UI_System_Decisions.md §2)…"* is **deleted** and replaced by the single line *"CurrentLabel renders as a filled accent pill with an optional leading icon."* | YES |

### `.cpp` — anonymous-namespace helper

| # | Item | Exact value / definition | Verified |
|---|---|---|---|
| 64 | `BackButtonStyle()` **(new)** | Anonymous-namespace function returning `const FButtonStyle&` to a function-local `static const FButtonStyle Style = FTheatreAppStyle::MakeFlatButtonStyle(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), 6.f);` — **corner radius 6.f**. Comment: *"Themed flat style for the auto-width back button (chevron + parent label), so the hover fill hugs the content instead of a fixed-width box."* | YES |

`MakeFlatButtonStyle(Hover, R)` expands to: Normal = `MakeTransparentBrush(R)`, Hovered =
`MakeRoundedBrush(Hover, R)`, Pressed = `MakeRoundedBrush(FLinearColor(0,0,0,0.15f), R)`, Disabled =
`MakeTransparentBrush(R)`, NormalPadding = `FMargin(0.f)`, PressedPadding = `FMargin(0.f)`.

### Back segment — replaced widget class

**Before:** `SNew(STheatreIconButton).Width(20.f).Height(20.f).bFlat(true).Icon(GetBrush("Theatre.Icons.Back")).OnClicked(...)`
**After:**

```
SButton
  .ButtonStyle(&BackButtonStyle())
  .ContentPadding(FMargin(6.f, 3.f))
  .OnClicked(InArgs._OnBackClicked)
[
  SHorizontalBox
    + Slot().AutoWidth().VAlign(VAlign_Center)
        .Padding(0.f, 0.f, InArgs._BackLabel.IsEmpty() ? 0.f : 4.f, 0.f)
      [ SImage
          .Image(GetBrush("Theatre.Icons.ChevronLeft"))
          .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary")))
          .DesiredSizeOverride(FVector2D(14.f, 14.f)) ]
    + Slot().AutoWidth().VAlign(VAlign_Center)
      [ STextBlock
          .Visibility(InArgs._BackLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
          .Text(InArgs._BackLabel)
          .Font(GetFontStyle("Theatre.Font.Label"))
          .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary"))) ]
]
```

| # | Fact | Exact value | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 65 | Back button widget class change | `STheatreIconButton` → raw `SButton` with `BackButtonStyle()`, `ContentPadding(FMargin(6.f, 3.f))` | No | arrives clean | YES |
| 66 | Back chevron brush change | `Theatre.Icons.Back` → **`Theatre.Icons.ChevronLeft`**, `DesiredSizeOverride(14.f, 14.f)`, tint `Theatre.Colours.TextSecondary` | No | arrives clean | YES |
| 67 | Back-label conditional padding | icon slot right-padding is `InArgs._BackLabel.IsEmpty() ? 0.f : 4.f`; label `Visibility` is `Collapsed` when empty | No | arrives clean | YES |

### Current segment — plain text → filled pill

**Before:** `SNew(STextBlock).Text(CurrentLabel).Font("Theatre.Font.Body").ColorAndOpacity(TextSecondary)`
**After:**

```
SBorder
  .BorderImage( GetBrush("Theatre.Breadcrumb.CurrentPill") )
  .Padding( FMargin(10.f, 4.f) )
[
  SHorizontalBox
    + Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
      [ SImage
          .Image(InArgs._CurrentIcon)
          .Visibility(InArgs._CurrentIcon ? EVisibility::Visible : EVisibility::Collapsed)
          .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextPrimary")))
          .DesiredSizeOverride(FVector2D(14.f, 14.f)) ]
    + Slot().AutoWidth().VAlign(VAlign_Center)
      [ STextBlock
          .Text(InArgs._CurrentLabel)
          .Font(GetFontStyle("Theatre.Font.Label"))
          .ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextPrimary"))) ]
]
```

| # | Fact | Exact value | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|
| 68 | Pill container | `SBorder` with `BorderImage = Theatre.Breadcrumb.CurrentPill`, `Padding(FMargin(10.f, 4.f))` | No | arrives clean | YES |
| 69 | Current label restyle | font `Theatre.Font.Body` → **`Theatre.Font.Label`**; colour `TextSecondary` → **`TextPrimary`** | No | arrives clean | YES |
| 70 | Current icon slot | `AutoWidth`, `VAlign_Center`, `Padding(0,0,6,0)`, `DesiredSizeOverride(14,14)`, tint `TextPrimary`, `Collapsed` when `CurrentIcon == nullptr` | No | arrives clean | YES |
| 70a | Include churn | `Widgets/STheatreIconButton.h` removed; `Widgets/Images/SImage.h`, `Widgets/Input/SButton.h`, `Widgets/Layout/SBorder.h` added | No | arrives clean | YES |
| 70b | Middle separator slot | The middle `SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)` between back and current segments is **unchanged** by this commit | No | verify unchanged | YES |

Breadcrumb call site changed by this commit: `STheatreTimeline::BuildWidget()` shot-view branch adds
`.CurrentIcon(GetBrush("Theatre.Icons.Filmstrip"))` and `.BackLabel(FText::FromString(TEXT("Shots")))`
(item 98 — clean file, SCOPED OUT of hand-re-apply).

## Section J — `STheatreHeader` / `STheatreHeaderTitle` / `STheatreIconButton`

| # | Item | Exact value / definition | Source site | Conflicting file? | Action | Verified |
|---|---|---|---|---|---|---|
| 70c | `STheatreHeader` new arg | `SLATE_ARGUMENT(FSlateColor, IconColor)`, default `_IconColor(FSlateColor(FLinearColor::White))`; added `#include "Styling/SlateColor.h"`; declared after `Subtitle`, before the named slots | `STheatreHeader.h` | No | arrives clean | YES |
| 70d | `STheatreHeader` passthrough | `.IconColor(InArgs._IconColor)` added to the inner `SNew(STheatreHeaderTitle)` (after `.Subtitle(...)`) | `STheatreHeader.cpp` `Construct` | No | arrives clean | YES |
| 70e | `STheatreHeaderTitle` new arg | `SLATE_ARGUMENT(FSlateColor, IconColor)`, default `_IconColor(FSlateColor(FLinearColor::White))`; added `#include "Styling/SlateColor.h"`; doc-comment gains *"IconColor tints the leading icon (defaults to white so untinted callers render the icon's native monochrome fill)."* | `STheatreHeaderTitle.h` | No | arrives clean | YES |
| 70f | `STheatreHeaderTitle` application | `.ColorAndOpacity(InArgs._IconColor)` added to the leading `SNew(SImage)` (which keeps `.DesiredSizeOverride(FVector2D(16.f, 16.f))`) | `STheatreHeaderTitle.cpp` `Construct` | No | arrives clean | YES |
| 70g | `STheatreIconButton` — `Icon` becomes an attribute | `SLATE_ARGUMENT(const FSlateBrush*, Icon)` → **`SLATE_ATTRIBUTE(const FSlateBrush*, Icon)`**; the `_Icon(nullptr)` initializer is **removed**; guard changes from `if (InArgs._Icon)` to `if (InArgs._Icon.IsSet())`. Comment: *"Icon brush - attribute so callers can drive a state-dependent icon (e.g. visibility toggle)."* | `STheatreIconButton.h` / `.cpp` | No | arrives clean | YES |
| 70h | `STheatreIconButton` new arg `IconColor` | `SLATE_ARGUMENT(FSlateColor, IconColor)`, default `_IconColor(FSlateColor(FLinearColor::White))`; applied as `.ColorAndOpacity(InArgs._IconColor)` on the inner `SImage`. Comment: *"Tint applied to the icon. Defaults to white (icon's native monochrome fill)."* Added `#include "Styling/SlateColor.h"` | `STheatreIconButton.h` / `.cpp` | No | arrives clean | YES |
| 70i | `STheatreIconButton` new arg `IconSize` | `SLATE_ARGUMENT(float, IconSize)`, default `_IconSize(0.f)`; consumed as `const float IconSize = InArgs._IconSize > 0.f ? InArgs._IconSize : InArgs._Height * 0.75f;` → `DesiredSizeOverride(FVector2D(IconSize, IconSize))`. Comment: *"Explicit icon square size; 0 = derive from Height (Height * 0.75)."* | `STheatreIconButton.h` / `.cpp` | No | arrives clean | YES |
| 70j | `STheatreIconButton` corner-radius clamp | `const float cornerRadius = FMath::Min(InArgs._CornerRadius, FMath::Min(InArgs._Width, InArgs._Height) * 0.5f);` (was `InArgs._CornerRadius` raw). Comment: *"Clamp to half the smaller side: a radius larger than that renders as a malformed (pentagon-like) rounded box in Slate, so cap it to a clean pill/circle instead."* Default `_CornerRadius(20.f)` unchanged | `STheatreIconButton.cpp` `Construct` | No | arrives clean | YES |
| 70k | `STheatreIconButton` arg ordering | New declaration order after `DefaultBtnColor`: `IconColor`, `IconSize`, then `IsFocusable` | `STheatreIconButton.h` | No | arrives clean | YES |

## Section K — `TheatreUsdStageTreeView.cpp` — EVERYTHING HERE MUST BE HAND-RE-APPLIED

Conflicting file, resolved `--ours`. Post-merge this file is the MVVM version and **none** of the
below is present unless re-applied against `FNodeSnapshot`.

### K.1 — Row class replacement

| # | Item | Exact value / definition | Source site | Action | Verified |
|---|---|---|---|---|---|
| 71 | New row class | `class STheatreUsdOutlineTreeRow : public STableRow<FTheatreUsdPrimViewModelRef>` — empty `SLATE_BEGIN_ARGS(STheatreUsdOutlineTreeRow){} SLATE_END_ARGS()`; `void Construct(const FArguments& InArgs, const FTheatreUsdPrimViewModelRef& InTreeItem, const TSharedRef<STableViewBase>& OwnerTable)`; private member `FTheatreUsdPrimViewModelPtr TreeItem;` | file-scope, replacing the deleted column classes | **hand-re-apply** | YES (deviation) - class STheatreVmStageTreeRow, item TSharedPtr<FTheatreVmTreeItem>, ctor (OwnerTable, Item, StoreWeak) |
| 72 | Row factory swap | `STheatreUsdStageTreeView::OnGenerateRow`: `return SNew(STheatreUsdTreeRow<FTheatreUsdPrimViewModelRef>, InDisplayNode, OwnerTable, SharedData);` → `return SNew(STheatreUsdOutlineTreeRow, InDisplayNode, OwnerTable);` | `OnGenerateRow` | **hand-re-apply** | YES (deviation) - SNew(STheatreVmStageTreeRow, OwnerTable, InDisplayNode, GetStore()) |
| 73 | Deleted classes | `FTheatreUsdStageNameColumn` (incl. `OnPrimNameComitted`, `OnPrimNameUpdated`, `OwnerTree`, `GetTextColor`), `FTheatreUsdStagePayloadColumn`, `FTheatreUsdStageVisibilityColumn` — all **removed**. `FTheatreUsdStagePrimTypeColumn` survives, **moved to the top** of the file (its body is unchanged: `SBox.VAlign(VAlign_Center)[ STextBlock.Text(TreeItem->RowData, &FTheatreUsdPrimModel::GetType) ]`) | file-scope | **hand-re-apply** (as a deletion) | N/A - the three column classes never existed in the MVVM file (FTheatreUsdStagePrimTypeColumn is also absent; no columns are registered, so no impact) |
| 74 | Header row hidden | `STheatreUsdStageTreeView::SetupColumns()` body becomes exactly: `HeaderRowWidget->ClearColumns();` then `HeaderRowWidget->SetVisibility(EVisibility::Collapsed);`. **Deleted:** the `Visibility` column (`FixedWidth(24.f)`), the `Prim` column (`FillWidth(70.f)`, header text `LOCTEXT("SceneObjects", "Scene Objects")`, `bIsMainColumn = true`), and the `Payload` column (`FixedWidth(24.f).HAlignHeader(HAlign_Center).HAlignCell(HAlign_Center)`, header text `LOCTEXT("Payload", "P")`) | `SetupColumns()` | **hand-re-apply** | YES |
| 75 | Scrollbar gutter reservation | In `STheatreUsdStageTreeView::Construct`, immediately after the base `STheatreUsdOutlinerTreeView::Construct(...)`: `if (ScrollBar.IsValid()) { ScrollBar->SetScrollbarDisabledVisibility(EVisibility::Hidden); }`. Comment: *"Hidden, not Collapsed, when the scrollbar isn't needed: reserves its fixed-width gutter so rows stay aligned with the sub-header's V/P column labels regardless of whether the list is currently scrollable."* Requires `#include "Widgets/Layout/SScrollBar.h"` | `Construct` | **hand-re-apply** | YES |
| 75a | New includes | `Widgets/Layout/SScrollBar.h`, `Widgets/STheatreOutlineRow.h`, `Widgets/Text/STextBlock.h` added to the include block | top of file | **hand-re-apply** | YES |

### K.2 — Category-folder helpers (namespace `UE::TheatreUsdStageTreeView::Private`)

| # | Item | Exact definition (verbatim) | Action | Verified |
|---|---|---|---|---|
| 76 | `CategoryFolderNames` | `static const TArray<FString> CategoryFolderNames = { TEXT("chr"), TEXT("prp"), TEXT("fol"), TEXT("env"), TEXT("cameras"), TEXT("lightrig") };` — **6 entries, this exact order.** Comment: *"Standard Theatre stage hierarchy (see plugin CLAUDE.md): /world/{scope}/{category}/..."* | **hand-re-apply** | YES |
| 76a | `IsCategoryFolder` | `static bool IsCategoryFolder(const FTheatreUsdPrimViewModelRef& TreeItem) { return CategoryFolderNames.Contains(TreeItem->UsdPrim.GetName().ToString()); }` — matches on the prim's **own** name only; **no depth/parent check** (any prim anywhere named e.g. `chr` qualifies) | **hand-re-apply** | YES (deviation) - takes const FNodeSnapshot*; own-name-only match preserved |
| 76b | `GetCategoryFolderChildCount` | `static int32 GetCategoryFolderChildCount(const FTheatreUsdPrimViewModelRef& TreeItem) { int32 Count = 0; for (const UE::FUsdPrim& Child : TreeItem->UsdPrim.GetChildren()) { if (Child.IsA(TEXT("Xformable"))) { ++Count; } } return Count; }` — **immediate children only**, filtered to `IsA("Xformable")`, non-recursive. Comment: *"Same rule as STheatreOutliner::ComputePrimCount() (one per placed asset, not every Xformable prim nested inside a payload)."* | **hand-re-apply** | YES (deviation) - Store->GetChildren + bIsXformable snapshot bit; immediate-children-only preserved |

### K.3 — `GetIconForTreeItem` — full decision tree, verbatim

Signature: `static const FSlateBrush* GetIconForTreeItem(const FTheatreUsdPrimViewModelRef& TreeItem)`
in namespace `UE::TheatreUsdStageTreeView::Private`.

Preceding comment (verbatim, must be preserved or restated): *"Classifies category folders
(chr/env/prp — own name match) and individual assets one level under a category folder
(chr/cameras/lightrig — parent name match). Category folders with no group icon yet
(cameras/lightrig/fol), individual assets under categories with no specific icon yet (prp/fol/env),
the stage/world/scope rows, and anything nested deeper than one level under a category folder fall
through to the placeholder."*

```
const FString OwnName = TreeItem->UsdPrim.GetName().ToString();

if (OwnName == TEXT("chr"))  return GetBrush("Theatre.Icons.Actors");
if (OwnName == TEXT("env"))  return GetBrush("Theatre.Icons.Environment");
if (OwnName == TEXT("prp"))  return GetBrush("Theatre.Icons.Props");

if (TreeItem->ParentItem)
{
    const FString ParentName = TreeItem->ParentItem->UsdPrim.GetName().ToString();

    if (ParentName == TEXT("chr"))      return GetBrush("Theatre.Icons.Character");
    if (ParentName == TEXT("cameras"))  return GetBrush("Theatre.Icons.Camera");
    if (ParentName == TEXT("lightrig"))
        return TreeItem->UsdPrim.IsA(TEXT("DistantLight"))
             ? GetBrush("Theatre.Icons.DirectionalLight")
             : GetBrush("Theatre.Icons.PointLight");
}

return GetBrush("Theatre.Icons.FolderOpen");     // fallback
```

(`GetBrush(X)` above is literally `FTheatreAppStyle::Get().GetBrush(X)` at every site.)

| # | Branch | Condition (exact) | Brush returned | Brush's registered asset & size | Action | Verified |
|---|---|---|---|---|---|---|
| 77.1 | own-name | `OwnName == TEXT("chr")` | `Theatre.Icons.Actors` | `icons/people.svg` @ **48×48** | **hand-re-apply** | YES |
| 77.2 | own-name | `OwnName == TEXT("env")` | `Theatre.Icons.Environment` | `icons/mountain.svg` @ 20×20 (new, item 8) | **hand-re-apply** | YES |
| 77.3 | own-name | `OwnName == TEXT("prp")` | `Theatre.Icons.Props` | `icons/cube.svg` @ 20×20 (new, item 9) | **hand-re-apply** | YES |
| 77.4 | parent-name (guarded by `if (TreeItem->ParentItem)`) | `ParentName == TEXT("chr")` | `Theatre.Icons.Character` | `icons/person.svg` @ 20×20 (new, item 7) | **hand-re-apply** | YES - parent lookup null-checked via Store->FindNode(Snapshot->Parent) |
| 77.5 | parent-name | `ParentName == TEXT("cameras")` | `Theatre.Icons.Camera` | `icons/camera.svg` @ **48×48** | **hand-re-apply** | YES |
| 77.6 | parent-name + type | `ParentName == TEXT("lightrig")` **&&** `TreeItem->UsdPrim.IsA(TEXT("DistantLight"))` | `Theatre.Icons.DirectionalLight` | `icons/sun.svg` @ 20×20 (new, item 10) | **hand-re-apply** | YES (deviation, ratified) - exact Snapshot->TypeName == "DistantLight" replaces polymorphic UsdPrim.IsA("DistantLight") - ratified as an accepted risk in brief 10 "Risks & open questions" (safe today; would break silently on a derived light schema) |
| 77.7 | parent-name + type | `ParentName == TEXT("lightrig")` **&&** not `DistantLight` | `Theatre.Icons.PointLight` | `icons/point-light.svg` @ 20×20 | **hand-re-apply** | YES - PointLight outcome intact (else-arm of the narrowed test, see 77.6) |
| 77.8 | **fallback** | everything else (incl. `fol`, `cameras`, `lightrig` as own names; stage/world/scope rows; depth > 1 under a category) | `Theatre.Icons.FolderOpen` | `icons/folder-open.svg` @ 20×20 | **hand-re-apply** | YES |

**String literals compared against, exhaustive:** `"chr"`, `"env"`, `"prp"` (own name); `"chr"`,
`"cameras"`, `"lightrig"` (parent name); `"DistantLight"` (USD schema type via `IsA`).
**Distinct brushes referenced: 8.** **Mapped (non-fallback) outcomes: 7.**

> Sizing note worth carrying into the re-apply: two of the eight brushes (`Theatre.Icons.Actors`,
> `Theatre.Icons.Camera`) are registered at **48×48**, while the other six are 20×20/16×16.
> `STheatreOutlineRow` forces `DesiredSizeOverride(16,16)` on the icon regardless, so they render
> at 16px — but the underlying brush sizes are inconsistent. Recorded, not editorialised.

### K.4 — `GetIconColorForTreeItem` — full decision tree, verbatim

Signature: `static FSlateColor GetIconColorForTreeItem(const FTheatreUsdPrimViewModelRef& TreeItem)`.
Preceding comment (verbatim): *"Icons are muted grey by default; the sun (directional light) is the
one warm accent."*

```
if (TreeItem->ParentItem
    && TreeItem->ParentItem->UsdPrim.GetName().ToString() == TEXT("lightrig")
    && TreeItem->UsdPrim.IsA(TEXT("DistantLight")))
{
    return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"));
}

return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));
```

| # | Branch | Condition (exact, all three ANDed) | Colour | Action | Verified |
|---|---|---|---|---|---|
| 77.9 | warm accent | `TreeItem->ParentItem` non-null **&&** parent name `== TEXT("lightrig")` **&&** `TreeItem->UsdPrim.IsA(TEXT("DistantLight"))` | `Theatre.Colours.Warning` = `#F2B84B` | **hand-re-apply** | YES (deviation, ratified) - same IsA -> exact TypeName narrowing as 77.6 - ratified as an accepted risk in brief 10 "Risks & open questions" (safe today; would break silently on a derived light schema) |
| 77.10 | fallback | all other rows | `Theatre.Colours.TextSecondary` = `#9AA1B0` @ 0.9 | **hand-re-apply** | YES |

**Only two outcomes. There is no per-take / per-category colour branching here.** The sun tint is the
*only* non-grey icon in the Outliner.

### K.5 — Row trailing-controls composition (`STheatreUsdOutlineTreeRow::Construct`)

Comment (verbatim): *"Trailing controls sit in fixed-width columns matching the sub-header's "V"/"P"
labels (UE::TheatreOutlinerColumns, TheatreUsdStageTreeView.h) so they line up vertically down every
row: the eye under "V" and, under "P", either the payload checkbox (prim rows) or the child count
(category folders) - the two are mutually exclusive. The middle column is an empty spacer matching the
sub-header's gap between the "V" and "P" labels."*

```
TSharedRef<SHorizontalBox> Trailing = SNew(SHorizontalBox);

// column 1 — eye
Trailing->AddSlot().AutoWidth()
[ SBox.WidthOverride(UE::TheatreOutlinerColumns::EyeColumnWidth)      // 20.f
      .HAlign(HAlign_Center)
   [ MakeVisibilityWidget() ] ];

// column 2 — empty spacer
Trailing->AddSlot().AutoWidth()
[ SBox.WidthOverride(UE::TheatreOutlinerColumns::CountColumnWidth) ]; // 14.f — NO content, NO align

// column 3 — count badge OR payload checkbox (mutually exclusive)
Trailing->AddSlot().AutoWidth()
[ SBox.WidthOverride(UE::TheatreOutlinerColumns::PayloadColumnWidth)  // 20.f
      .HAlign(HAlign_Center).VAlign(VAlign_Center)
   [ IsCategoryFolder(InTreeItem)
       ? StaticCastSharedRef<SWidget>(SNew(STextBlock)
            .Text(FText::AsNumber(GetCategoryFolderChildCount(InTreeItem)))
            .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
            .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))))
       : MakePayloadWidget() ] ];

STableRow<FTheatreUsdPrimViewModelRef>::Construct(
    STableRow<FTheatreUsdPrimViewModelRef>::FArguments()
    .Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
    .Content()
    [
      SNew(STheatreOutlineRow)
      .Icon(GetIconForTreeItem(InTreeItem))
      .IconColor(GetIconColorForTreeItem(InTreeItem))
      .Label_Lambda([this]() -> FText { return TreeItem->RowData->GetName(); })
      .Trailing() [ Trailing ]
    ],
    OwnerTable);
```

| # | Item | Exact value / definition | Action | Verified |
|---|---|---|---|---|
| 78 | Trailing column order & widths | slot 1 eye `WidthOverride(20.f)` `HAlign_Center`; slot 2 spacer `WidthOverride(14.f)` (no content, no alignment); slot 3 `WidthOverride(20.f)` `HAlign_Center` + `VAlign_Center`. All three `AutoWidth()`. No padding on any of the three slots | **hand-re-apply** | YES - constants used in both files, no hard-coded literals |
| 79 | **Category-folder count badge** | Rendered **only** when `IsCategoryFolder(InTreeItem)` is true. Widget: `STextBlock`. Text: `FText::AsNumber(GetCategoryFolderChildCount(InTreeItem))` — plain localized integer, **no parentheses, brackets, prefix, suffix, or padding**. Font: `Theatre.Font.Body` (= Regular 9). Colour: `Theatre.Colours.TextSecondary`. Slot: the **third/"P"** trailing column, `SBox.WidthOverride(20.f).HAlign(HAlign_Center).VAlign(VAlign_Center)`. **Computed once at row construction — static, does not update when children change.** | **hand-re-apply** | YES (deviation, approved) - Text_Lambda instead of eager FText::AsNumber; font/colour/slot/format exact |
| 80 | Count/payload mutual exclusion | Ternary inside the "P" column: category folders get the count, everything else gets `MakePayloadWidget()`. The `StaticCastSharedRef<SWidget>(...)` on the true branch is required for ternary type unification | **hand-re-apply** | YES |
| 80a | No manual expander | Comment (verbatim): *"STableRow::ConstructChildren already adds its own SExpanderArrow + indentation for TreeView-mode rows (see STableRow.h), so Content() here must be just the row's own widgets — adding another SExpanderArrow on top produces two arrows."* No `SExpanderArrow` is constructed in this file | **hand-re-apply** | YES - comment present; no SExpanderArrow constructed (both matches are in that comment) |
| 80b | Label binding | `.Label_Lambda([this]() -> FText { return TreeItem->RowData->GetName(); })` — bound lambda, not a static `FText`, so renames refresh | **hand-re-apply** | YES (deviation) - Label_Lambda re-reads Store->FindNode(Id)->Name |

### K.6 — Visibility (eye) widget — moved from `FTheatreUsdStageVisibilityColumn` onto the row

| # | Item | Exact value / definition | Action | Verified |
|---|---|---|---|---|
| 81 | `OnToggleVisibility()` | Now a zero-arg member (was `OnToggleVisibility(const FTheatreUsdPrimViewModelPtr)`). Body unchanged: `FScopedTransaction Transaction(FText::Format(LOCTEXT("VisibilityTransaction", "Toggle Visibility of prim '{0}'"), FText::FromName(TreeItem->UsdPrim.GetName())));` then `TreeItem->ToggleVisibility(); return FReply::Handled();` | **hand-re-apply** | YES (restored in 049e31bf) - FScopedTransaction present in BuildVisibilityWidget() (the OnClicked_Lambda body) in TheatreUsdStageTreeView.cpp, LOCTEXT key "VisibilityTransaction" preserved, prim name from Snapshot->Name; Store->SetVisibility still scopes none of its own (no nested transaction) |
| 81a | `GetVisibilityBrush(const TSharedPtr<SButton> Button) const` | Renamed from `GetBrush(TreeItem, Button)`; drops the tree-item param. Body (brush selection between the visible/invisible icons on hover) **unchanged** | **hand-re-apply** | YES (deviation, approved) - Image_Lambda; brush-on-hover logic byte-equivalent to upstream |
| 81b | `GetVisibilityForegroundColor(const TSharedPtr<SButton> Button) const` | Renamed from `GetForegroundColor(Treeitem, TableRow, Button)`. Guard becomes `if (!Button.IsValid()) return FSlateColor::UseForeground();`. `bIsRowHovered` now `IsHovered()` (row's own, was `TableRow->AsWidget()->IsHovered()`); `bIsRowSelected` now `IsItemSelected()` (was `TableRow->IsItemSelected()`); `bIsPrimVisible` now `TreeItem->RowData->IsVisible()`. Remaining branch logic unchanged | **hand-re-apply** | YES (deviation, approved) - ColorAndOpacity_Lambda; guard + all three branches equivalent (AsWidget()->IsHovered(), IsItemSelected()) |
| 81c | `MakeVisibilityWidget()` | Replaces `GenerateWidget`. `const float ItemSize = FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight");` No-visibility-attribute early-out returns an empty `SBox` at `ItemSize`. Button: `SNew(SButton).ContentPadding(0).ButtonStyle(&FTheatreAppStyle::Get(), "Theatre.Button.NoBorder").OnClicked(this, &STheatreUsdOutlineTreeRow::OnToggleVisibility).ToolTip(SNew(SToolTip).Text(LOCTEXT("GeomImageable", "Toggle the visibility of this prim"))).HAlign(HAlign_Center).VAlign(VAlign_Center)`. Image: `SNew(SImage).Image(this, &STheatreUsdOutlineTreeRow::GetVisibilityBrush, Button).ColorAndOpacity(this, &STheatreUsdOutlineTreeRow::GetVisibilityForegroundColor, Button)`. Wrapped in `SBox.HeightOverride(ItemSize).WidthOverride(ItemSize)` | **hand-re-apply** | YES |

### K.7 — Payload checkbox — moved onto the row, visibility semantics changed

| # | Item | Exact value / definition | Action | Verified |
|---|---|---|---|---|
| 81d | `GetPayloadCheckState() const` | `if (TreeItem->RowData->HasPayload()) { return TreeItem->RowData->IsLoaded() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; } return ECheckBoxState::Unchecked;` | **hand-re-apply** | YES (deviation, approved) - IsChecked_Lambda on bPayloadLoaded; upstream's HasPayload gate is subsumed by the Hidden visibility |
| 81e | `OnPayloadCheckStateChanged(ECheckBoxState)` | `Checked → TreeItem->UsdPrim.Load();` `Unchecked → TreeItem->UsdPrim.Unload();` `default → break;` | **hand-re-apply** | YES (deviation, approved) - Store->SetPayloadLoaded -> Prim.Load(UsdLoadWithDescendants)/Unload |
| 81f | **`MakePayloadWidget()` — Collapsed → Hidden** | `SNew(SCheckBox).Visibility_Lambda([this]() -> EVisibility { return TreeItem->RowData->HasPayload() ? EVisibility::Visible : EVisibility::Hidden; })` — **was `EVisibility::Collapsed`**. Comment (verbatim): *"Hidden, not Collapsed: a Collapsed child zeroes the wrapping SBox width."* Also `.ToolTipText(LOCTEXT("TogglePayloadToolTip", "Toggle Payload"))`, `.IsChecked(this, &STheatreUsdOutlineTreeRow::GetPayloadCheckState)`, `.OnCheckStateChanged(this, &STheatreUsdOutlineTreeRow::OnPayloadCheckStateChanged)` | **hand-re-apply** | YES - EVisibility::Hidden confirmed (not Collapsed), comment present |
| 81g | Payload control class | Deliberately the **engine `SCheckBox`**, not a themed icon toggle. Comment (verbatim): *"Engine SCheckBox, not a themed icon toggle — there's no Theatre icon pair for payload loaded/unloaded state yet, so this keeps the exact control the old Payload column used rather than approximating one."* | **hand-re-apply** | YES |

## Section L — `TheatreOutliner.cpp` (CONFLICT — hand-re-apply)

All inside `STheatreOutliner::Construct`, in the `SVerticalBox` under the outer
`SBorder.Padding(0.0f).BorderImage(GetBrush("Theatre.Panels.Background"))`.

### Slot order AFTER the commit (5 slots — order is itself a verifiable fact)

1. `AutoHeight().Padding(0.f)` → `STheatreHeader` (unchanged: `Icon = Theatre.Icons.Scene`, `Title = "Scene"`, `Subtitle_Lambda` → `"%d objects"` from `GetPrimCount()`)
2. `AutoHeight().Padding(FMargin(12.f, 0.f, 16.f, 0.f))` → **`STheatreSubHeaderStrip`** (new)
3. `AutoHeight()` → **`SSeparator`** (new)
4. `FillHeight(1.0f).Padding(0.f)` → `STheatreUsdStageTreeView` (**no longer wrapped in an `SBorder`**)
5. `AutoHeight()` → **`SSeparator`** (new)

| # | Item | Exact value / definition | Source site | Action | Verified |
|---|---|---|---|---|---|
| 82 | Sub-header slot padding | `SVerticalBox::Slot().AutoHeight().Padding(FMargin(12.f, 0.f, 16.f, 0.f))` — left 12, top 0, right 16, bottom 0 | `STheatreOutliner::Construct` | **hand-re-apply** | YES |
| 82a | Sub-header title | `SNew(STheatreSubHeaderStrip).Title(FText::FromString(TEXT("OUTLINER")))` — literal `"OUTLINER"`, uppercase, no localization macro | same | **hand-re-apply** | YES |
| 83 | Sub-header trailing — help icon | First trailing slot: `SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)` → `SNew(SImage).Image(GetBrush("Theatre.Icons.HelpCircle")).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary"))).DesiredSizeOverride(FVector2D(16.f, 16.f))` | same | **hand-re-apply** | YES |
| 84 | Sub-header trailing — **"V" label** | `SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)` → `SBox.WidthOverride(UE::TheatreOutlinerColumns::EyeColumnWidth).HAlign(HAlign_Center)` → `STextBlock.Text(FText::FromString(TEXT("V"))).Font(GetFontStyle("Theatre.Font.Label")).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary")))` | same | **hand-re-apply** | YES |
| 85 | Sub-header trailing — spacer | `SHorizontalBox::Slot().AutoWidth()` (no `VAlign`) → `SBox.WidthOverride(UE::TheatreOutlinerColumns::CountColumnWidth)` — empty | same | **hand-re-apply** | YES - spacer slot has no VAlign and no content; asymmetry reproduced |
| 86 | Sub-header trailing — **"P" label** | `SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)` → `SBox.WidthOverride(UE::TheatreOutlinerColumns::PayloadColumnWidth).HAlign(HAlign_Center)` → `STextBlock.Text(FText::FromString(TEXT("P"))).Font(GetFontStyle("Theatre.Font.Label")).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary")))` | same | **hand-re-apply** | YES |
| 87 | Trailing comment | Verbatim: *"Column headers for the rows' trailing controls - purely labels, not interactive. Same fixed widths and order as the row controls themselves (UE::TheatreOutlinerColumns, TheatreUsdStageTreeView.h): V (visibility), an unlabeled spacer matching the count column, then P (payload)."* | same | **hand-re-apply** | YES |
| 88 | Separator ABOVE the tree | `SVerticalBox::Slot().AutoHeight()` → `SNew(SSeparator).Orientation(Orient_Horizontal).Thickness(1.f).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextMuted")))` | same | **hand-re-apply** | YES |
| 89 | **`Theatre.TakeOutliner.Background` border REMOVED** | The tree view was previously wrapped in `SNew(SBorder).BorderImage(GetBrush("Theatre.TakeOutliner.Background"))`. That `SBorder` is **deleted**; the slot now holds `SAssignNew(UsdStageTreeView, STheatreUsdStageTreeView).OnPrimSelectionChanged(this, &STheatreOutliner::OnPrimSelectionChanged)` directly. Slot remains `FillHeight(1.0f).Padding(0.f)` | same | **hand-re-apply** | YES (deviation, approved) - SBorder gone, bare SAssignNew; OnPrimSelectionChanged dropped, selection wired via Store->OnSelectionChanged (TheatreOutliner.cpp:131) |
| 90 | Separator BELOW the tree | `SVerticalBox::Slot().AutoHeight()` → `SNew(SSeparator).Orientation(Orient_Horizontal).Thickness(1.f).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextMuted")))` — identical to item 88 | same | **hand-re-apply** | YES |
| 90a | New includes | `Widgets/STheatreSubHeaderStrip.h`, `Widgets/Images/SImage.h`, `Widgets/Layout/SSeparator.h` | top of file | **hand-re-apply** | YES |
| 90b | `ComputePrimCount()` | **UNCHANGED by this commit** (pre-exists). Counts only `Xformable` immediate children of the 6 category folders under `/world/{scope}/`. Feeds the header subtitle `"%d objects"` and is the stated rule that `GetCategoryFolderChildCount` (item 76b) mirrors per-folder | `STheatreOutliner::ComputePrimCount` | verify unchanged | YES (unchanged by these commits) - but the MVVM body is UNFILTERED, so the row's "only Xformable" description no longer holds; see divergence finding |

## Section M — `STimelineOutliner.cpp` (CONFLICT)

**IN SCOPE for the merge: the `STheatreOutlineRow` adoption (and the `Theatre.TableRow` styling that
comes with it, items 47/48). Everything else in this file is inventoried below and marked.**

| # | Item | Exact value / definition | Source site | In scope? | Action | Verified |
|---|---|---|---|---|---|---|
| 47 | Prim row style | `.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` on `SNew(STableRow<FName>, OwnerTable)` | `OnGenerateRow` | **IN SCOPE** | **hand-re-apply** | YES |
| 48 | Take row style | `.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` on `SNew(STableRow<TObjectPtr<UTheatreTakeBase>>, OwnerTable)` | `OnGenerateTakeRow` | **IN SCOPE** | **hand-re-apply** | YES |
| 91 | **`STheatreOutlineRow` adoption** | `CreatePrimRowWidget` now returns `SNew(STheatreOutlineRow).Label(FText::FromString(Prim)).Trailing()[ Trailing ]` instead of a hand-rolled `SHorizontalBox` whose first slot was `FillWidth(1.f).Padding(0,2)` → `STextBlock.Text(FText::FromString(Prim))`. **No `.Icon` / `.IconColor` is passed** — timeline prim rows render icon-less. The early `SNullWidget::NullWidget` return for an invalid `UsdPrim` is retained and now happens **before** the trailing box is built | `STimelineOutliner::CreatePrimRowWidget` | **IN SCOPE** | **hand-re-apply** | YES (deviation, approved) - Label from Snapshot->Name, not FText::FromString(Prim) |
| 91a | Trailing box construction order | `TSharedRef<SHorizontalBox> Trailing = SNew(SHorizontalBox);` is created after the prim-validity check; camera button added first (conditional), then the add-take button (always) | same | **IN SCOPE** | **hand-re-apply** | YES |
| 91b | Camera "make active" button — class + styling | `SSimpleButton` → `SNew(STheatreIconButton).bFlat(true).Width(24.f).Height(24.f).IconSize(16.f).CornerRadius(6.f).IconColor(FSlateColor(GetColor("Theatre.Colours.TextSecondary"))).Icon(this, &STimelineOutliner::GetActiveIcon, Prim).OnClicked(this, &STimelineOutliner::MakeCameraActive, Prim)`. Slot gains `.VAlign(VAlign_Center)`. Condition unchanged: `UsdPrim.IsA(TEXT("Camera"))`. **Note: `.Icon` is now a bound delegate — this depends on item 70g (Icon became `SLATE_ATTRIBUTE`)** | same | **IN SCOPE** (arrives with the row adoption) | **hand-re-apply** | YES (deviation) - condition is Snapshot->bIsCamera (pre-existing MVVM; source fills it with polymorphic IsA<UsdGeomCamera>); styling exact |
| 91c | Add-take button — class + styling | `SSimpleButton` → `SNew(STheatreIconButton).bFlat(true).Width(24.f).Height(24.f).IconSize(16.f).CornerRadius(6.f).IconColor(FSlateColor(GetColor("Theatre.Colours.TextSecondary"))).Icon(GetBrush("Theatre.Icons.Take")).OnClicked(this, &STimelineOutliner::OnAddTake, Prim)`. Slot gains `.VAlign(VAlign_Center)` | same | **IN SCOPE** | **hand-re-apply** | YES |
| 91d | Include churn | `SSimpleButton.h` removed; `Widgets/STheatreIconButton.h` and `Widgets/STheatreOutlineRow.h` added | top of file | **IN SCOPE** | **hand-re-apply** | YES |

**No other visual change exists in `STimelineOutliner.cpp`** — the remaining diff hunks are pure
whitespace/blank-line churn. Nothing in this file is SCOPED OUT.

## Section N — SCOPED OUT (in-flight Timeline restyle) — arrives via the merge, no hand-re-apply

These land in **non-conflicting** files, so they arrive with the merge whether or not they are wanted.
Recorded here so the record is complete; they are **not** part of the hand-re-apply work.

### N.1 — `STakeRow.cpp` (52+/60−) — SCOPED OUT

| # | Item | Exact value / definition | Source site | Verified |
|---|---|---|---|---|
| 92 | Section vertical centring | `OnArrangeChildren`: `FSlateLayoutTransform(1, FVector2D(StartPixel, AllottedGeometry.GetLocalSize().Y/2))` → `FSlateLayoutTransform(1, FVector2D(StartPixel, (AllottedGeometry.GetLocalSize().Y - Size.Y) / 2.f))` | `STakeRow::OnArrangeChildren` | YES |
| 93 | Track-lane background geometry | `OnPaint`: `FSlateLayoutTransform(FVector2f(0, AllottedGeometry.Size.Y/2))` → `FSlateLayoutTransform(FVector2f(0.f, 0.f))`. Brush `Theatre.Section.Background` and tint `Theatre.Colours.TrackLane` unchanged | `STakeRow::OnPaint` | YES |
| 94 | `SOutlinerTakeRow` recomposition | Outer `SBorder(BorderImage = "Theatre.TakeOutliner.Background")` → `SBox.Padding(FMargin(20.f, 0.f, 0.f, 0.f))`. Inner content → `SNew(STheatreOutlineRow).Icon(Take ? Take->GetIcon() : nullptr).IconColor(Take ? Take->GetIconColor() : FSlateColor()).Label(FText::FromString("Take"))` with three trailing `STheatreIconButton`s in this order: **Delete** (`Theatre.Icons.Delete`, `OnClicked → DeleteTake`), **Add Section** (`Theatre.Icons.Plus`, `→ AddSection`), **Active take** (`.Icon(this, &SOutlinerTakeRow::GetActiveIcon)`, `→ ActivateTake`). Every button: `.bFlat(true).Width(24.f).Height(24.f).IconSize(16.f).CornerRadius(6.f).IconColor(FSlateColor(GetColor("Theatre.Colours.TextSecondary")))`. All three slots `AutoWidth()` + `VAlign_Center`, **no padding** (the old `Padding(2,0)` is gone) | `SOutlinerTakeRow::Construct` | YES |
| 95 | `SOutlinerShotsRow` recomposition | Same `SBorder` → `SBox.Padding(FMargin(20.f, 0.f, 0.f, 0.f))` swap; content → `SNew(STheatreOutlineRow).Label(FText::FromString(WeakScene->GetSceneName().ToString()))` (**no icon**) with one trailing `STheatreIconButton` (Add Shots: `Theatre.Icons.Plus`, `→ AddShot`, same `.bFlat/24/24/16/6/TextSecondary` recipe) | `SOutlinerShotsRow::Construct` | YES |
| 95a | Include churn | `SSimpleButton.h` removed; `Widgets/Layout/SBox.h`, `Widgets/STheatreIconButton.h`, `Widgets/STheatreOutlineRow.h` added | top of file | YES |

### N.2 — `STheatreTimeline.cpp` / `.h` (92+/21− and 17+) — SCOPED OUT

| # | Item | Exact value / definition | Source site | Verified |
|---|---|---|---|---|
| 96 | Header icon tint (shot view) | `SNew(STheatreHeader).Icon(GetBrush("Theatre.Icons.Timeline")).IconColor(FSlateColor(GetColor("Theatre.Colours.Accent")))` | `BuildWidget()` shot-mode branch | YES |
| 97 | Header icon tint (scene view) | Same `.IconColor(Accent)` addition | `BuildWidget()` scene-mode branch | YES |
| 98 | Breadcrumb call-site args | `.CurrentIcon(GetBrush("Theatre.Icons.Filmstrip"))` and `.BackLabel(FText::FromString(TEXT("Shots")))` | `BuildWidget()` shot-mode `LeftExtra` | YES |
| 99 | "Actors" filter button | `SSimpleButton.Text("Actors")` → `SNew(STheatreIconButton).bFlat(true).CornerRadius(6.f).Width(70.f).Height(26.f).Label(FText::FromString("Actors")).OnClicked(this, &STheatreTimeline::FilterActors)`. Wrapping `SBorder.BorderBackgroundColor(this, &STheatreTimeline::GetActorFilterBackgroundColour)` retained | `BuildWidget()` | YES |
| 100 | "Camera" filter button | Same conversion, `Label("Camera")`, `OnClicked → FilterCameras`, `Width(70.f) Height(26.f) CornerRadius(6.f)` | `BuildWidget()` | YES |
| 101 | `"\|"` divider restyle | `STextBlock.Text(FText::FromString("\|"))` gains `.Font(GetFontStyle("Theatre.Font.Label")).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextMuted")))` | `BuildWidget()` | YES |
| 102 | **New "Add Selected Prim" button** | New `SHorizontalBox::Slot().AutoWidth().Padding(16.f, 0.f, 0.f, 0.f).VAlign(VAlign_Center)` → `SNew(STheatreIconButton).bFlat(true).CornerRadius(6.f).Width(170.f).Height(30.f).Label(FText::FromString("Add Selected Prim")).OnClicked_Lambda(...→ TL->AddPrimToCurrentShot(CurrentPrim))`. Marked in-source: *"Temporary button, for testing take rendering; remove once no longer needed."* | `BuildWidget()` shot-mode `LeftExtra` | YES |
| 103 | Playback-range label restyle | The `"Playback Range: "` and `" : "` `STextBlock`s gain `.Font(GetFontStyle("Theatre.Font.Body")).ColorAndOpacity(FSlateColor(GetColor("Theatre.Colours.TextSecondary")))` | `MakePlaybackControlsWidget()` | YES |
| 104 | Sub-header strips | Shot view `"TAKES"`, scene view `"TIMECODE"` — replacing `SNullWidget::NullWidget` in the `FillWidth(OutlinerWidthCoef)` slot (items 63c/63d) | `BuildWidget()` | YES |
| 105 | Time-slider alignment | The `FillWidth(TrackAreaWidthCoef)` slot hosting `SNew(STimeSlider).DesiredSize(FVector2f(100,15))` gains `.VAlign(VAlign_Bottom)` — in **both** branches | `BuildWidget()` | YES |
| 106 | `MediaControls` named slot | `SLATE_NAMED_SLOT(FArguments, MediaControls)` added; member `TSharedPtr<SWidget> MediaControls;`; assigned `MediaControls = InArgs._MediaControls.Widget;` first thing in `Construct` | `STheatreTimeline.h` / `.cpp` | YES |
| 107 | `MediaControlsTopOverflow` | `static constexpr float MediaControlsTopOverflow = 64.f;` | `STheatreTimeline.h` | YES |
| 108 | `MediaControlsLeftInsetOffset` | `static constexpr float MediaControlsLeftInsetOffset = -8.f;` (cancels the 8px inset `STheatreChipDock::WrapPanelForDisplay` adds when `bWrapInStrip`) | `STheatreTimeline.h` | YES |
| 109 | Root becomes an `SOverlay` | Both branches: the root `SBorder(Theatre.Panels.Background)` is now wrapped in `SOverlay` slot 1; slot 2 is `.HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(MediaControlsLeftInsetOffset, -MediaControlsTopOverflow, 0.f, 0.f))` hosting `MediaControls.IsValid() ? MediaControls.ToSharedRef() : SNullWidget::NullWidget` | `BuildWidget()` | YES |

### N.3 — Media panel / editor module / tab factory — SCOPED OUT

| # | Item | Exact value / definition | Source site | Verified |
|---|---|---|---|---|
| 110 | `STheatreMediaPanel` new arg | `SLATE_ARGUMENT(float, Width)`, default `_Width(0.f)`, comment *"Fixed panel width in Slate units; 0 = size to content."* Applied as an outer `SNew(SBox).WidthOverride(InArgs._Width > 0.f ? FOptionalSize(InArgs._Width) : FOptionalSize())` wrapping the existing `SBorder` | `STheatreMediaPanel.h` / `.cpp` | YES |
| 111 | Media panel Stop icon | `FAppStyle::Get().GetBrush("Sequencer.Stop")` → `FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Stop")` | `STheatreMediaPanel::Construct` | YES |
| 112 | Media panel Pause icon | `FAppStyle::Get().GetBrush("Animation.Pause")` → `FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Pause")` | `STheatreMediaPanel::GetPlayPauseIcon` | YES |
| 113 | Media panel focus | `.IsFocusable(false)` added to the Rewind `STheatreIconButton`, the play/pause `SButton`, and the Stop `STheatreIconButton` | `STheatreMediaPanel::Construct` | YES |
| 114 | **`FTheatreEditorModule::TheatreOutlinerOverlayWidth`** | `static constexpr float TheatreOutlinerOverlayWidth = 378.f;` — **public**, replaces the removed anonymous-namespace `constexpr float TheatreOutlinerOverlayMaxWidth = 340.f;` | `TheatreEditor.h` | YES |
| 115 | Outliner card sizing: cap → hard clamp | `SNew(SBox).MaxDesiredWidth(TheatreOutlinerOverlayMaxWidth)` → `SNew(SBox).WidthOverride(TheatreOutlinerOverlayWidth)` (**340 max → 378 fixed**) | `FTheatreEditorModule::BuildOutlinerOverlay` | YES |
| 116 | Viewport media-panel overlay removed | The `SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(8.f)[ SAssignNew(MediaPanel, STheatreMediaPanel) ]` is deleted from `BuildTheatreViewport`; the `TSharedPtr<STheatreMediaPanel> MediaPanel;` member and the `class STheatreMediaPanel;` fwd-decl are removed from `TheatreEditor.h`; include swapped to `Widgets/STheatreTimeline.h` | `TheatreEditor.cpp` / `.h` | YES |
| 117 | Timeline dock desc overflow | `Desc.ExtraOverflow = STheatreTimeline::MediaControlsTopOverflow;` added in `MakeTimelineDockDesc` | `TheatreEditor.cpp` | YES |
| 118 | Media panel re-hosted in the Timeline tab | `FSlateWidgetRegistry::Get().Register(TabId_Timeline, ...)` now returns `SNew(STheatreTimeline).MediaControls()[ SNew(STheatreMediaPanel).Width(FTheatreEditorModule::TheatreOutlinerOverlayWidth) ]` | `TheatreTabFactory::RegisterAll` | YES |

### N.4 — `ITheatreViewportService.h` + `STheatreChipDock.cpp` — SCOPED OUT

| # | Item | Exact value / definition | Source site | Verified |
|---|---|---|---|---|
| 119 | `FTheatreDockPanelDesc::ExtraOverflow` | `float ExtraOverflow = 0.f;` with a 6-line doc-comment about perpendicular-facing overflow feeding `EdgeReserve`/`EdgeOccupancy` | `ITheatreViewportService.h` | YES |
| 120 | `bShowLeftChipStrip` | `constexpr bool bShowLeftChipStrip = false;` in the anonymous namespace; both `EdgeHasChips` lambdas (in `RebuildLayout` and `BuildInterior`) short-circuit `return false;` for `ETheatreDockEdge::Left`. Effect: the left chip gutter is no longer reserved | `STheatreChipDock.cpp` | YES |
| 121 | Edge strip hit-testing | `SNew(SBorder).BorderImage(&TransparentStripBrush)` gains `.Visibility(EVisibility::SelfHitTestInvisible)` | `STheatreChipDock::BuildStrip` | YES |
| 122 | Overflow-aware gap halving | Both `EdgeOccupancy` and `EdgeReserve` lambdas: `return Size + (EdgeHasChips(Edge) ? ChipGutterV : 0.f) + FloatPadding;` → `const float NormalGap = (EdgeHasChips(Edge) ? ChipGutterV : 0.f) + FloatPadding; const float Gap = P.Desc.ExtraOverflow > 0.f ? NormalGap * 0.5f : NormalGap; return Size + P.Desc.ExtraOverflow + Gap;` | `STheatreChipDock::BuildInterior` | YES |
| 122a | Unchanged constants (context) | `FloatPadding = 16.f`, `ExpandedFloor = 480.f` — untouched | `STheatreChipDock.cpp` | YES - FloatPadding = 16.f, ExpandedFloor = 480.f untouched |

### N.5 — Take icon colours (`Source/Theatre/`) — arrives clean, feeds item 94

| # | Item | Exact value / definition | Source site | Verified |
|---|---|---|---|---|
| 123 | `UTheatreTakeBase::GetIconColor` **(new pure virtual)** | `virtual FSlateColor GetIconColor() const PURE_VIRTUAL(UTheatreTakeBase::GetIconColor, return FSlateColor(););` plus `#include "Styling/SlateColor.h"` | `TheatreTakeBase.h` | YES |
| 124 | `UTheatreAnimTake::GetIconColor` | returns `FSlateColor(GetColor("Theatre.Colours.TakeAnim"))` = `#4A9EFF`. Icon unchanged: `Theatre.Icons.AnimationTake` | `TheatreAnimTake.cpp/.h` | YES |
| 125 | `UTheatreCameraTake::GetIcon` **(changed)** | `Theatre.Icons.WaypointTake` → **`Theatre.Icons.CameraTake`** | `TheatreCameraTake.cpp` | YES |
| 126 | `UTheatreCameraTake::GetIconColor` | returns `FSlateColor(GetColor("Theatre.Colours.TakeCamera"))` = `#EC4899` | `TheatreCameraTake.cpp/.h` | YES |
| 127 | `UTheatreVCamTake::GetIcon` **(changed)** | `Theatre.Icons.WaypointTake` → **`Theatre.Icons.VCamTake`** | `TheatreVCamTake.cpp` | YES |
| 128 | `UTheatreVCamTake::GetIconColor` | returns `FSlateColor(GetColor("Theatre.Colours.TakeVCam"))` = `#22D3EE` | `TheatreVCamTake.cpp/.h` | YES |
| 129 | `UTheatreWaypointTake::GetIconColor` | returns `FSlateColor(GetColor("Theatre.Colours.Warning"))` = `#F2B84B`. Icon unchanged: `Theatre.Icons.WaypointTake` | `TheatreWaypointTake.cpp/.h` | YES |

## Section O — Font / text styles

| # | Item | Exact value / definition | Changed by this commit? | Verified |
|---|---|---|---|---|
| 130 | `Theatre.Font.Heading` | `FCoreStyle::GetDefaultFontStyle("Bold", 13)` | No | YES |
| 131 | `Theatre.Font.Label` | `FCoreStyle::GetDefaultFontStyle("Bold", 10)` | No — but **newly consumed** by `STheatreSubHeaderStrip` title, Outliner V/P labels, breadcrumb back label, breadcrumb current label, Timeline `"\|"` divider | YES |
| 132 | `Theatre.Font.Body` | `FCoreStyle::GetDefaultFontStyle("Regular", 9)` | No — but **newly consumed** by `STheatreOutlineRow` label, the category count badge, Timeline playback-range labels; **removed** from the breadcrumb current label (item 69) | YES |
| 133 | `Theatre.Font.Small` | `FCoreStyle::GetDefaultFontStyle("Regular", 8)` | No; no new consumers | YES |

No new font key is registered by this commit. No `FTextBlockStyle` is registered by this commit.

## Section P — Unclassified — must be reviewed

| # | Item | Why it is unclassified | Verified |
|---|---|---|---|
| 134 | `Theatre.TakeOutliner.Background` brush is now orphaned in the Outliner and Take rows | The brush registration survives in `FTheatreAppStyle.cpp` (line ~140), but both its former consumers were removed (item 89 in `TheatreOutliner.cpp`, items 94/95 in `STakeRow.cpp`). Unclear whether the intent is to delete the key or keep it for other consumers. Needs a decision, not a mechanical re-apply. | YES (reviewed) - do NOT delete the key: live consumer remains at STheatreUsdLayerStackView.cpp:90 |
| 135 | Count badge is computed once at row construction | `FText::AsNumber(GetCategoryFolderChildCount(InTreeItem))` is evaluated eagerly in `Construct`, not bound via `Text_Lambda`. Whether the static behaviour is intended or an oversight is not determinable from the diff — but under MVVM the equivalent value would naturally come from the snapshot, so the re-apply has to make an explicit choice. | YES (reviewed) - resolved as Text_Lambda; see item 79 |
| 136 | `IsCategoryFolder` has no depth guard | Any prim in the tree whose own name is one of the six category strings gets the count badge instead of a payload checkbox, regardless of where it sits in the hierarchy. Consistent with the source but potentially unintended; record the behaviour either way. | YES - confirmed, and documented in-code as deliberate looseness |
| 137 | `FTheatreAppStyle::Blend` does not blend alpha | The 3-argument `FColor` constructor leaves `A = 255`, so `Blend()` always returns a fully opaque colour regardless of the inputs' alpha. Correct for the two current call sites (both inputs are opaque), but it is an undocumented property of a newly-public API. | YES - confirmed, 3-arg FColor ctor leaves A=255 |
| 138 | Two icon brushes in the Outliner map are registered at 48×48 | `Theatre.Icons.Actors` and `Theatre.Icons.Camera` (items 77.1, 77.5) vs 20×20 for the other six. Masked today by `STheatreOutlineRow`'s `DesiredSizeOverride(16,16)`; will surface anywhere the brush is used without that override. | YES - confirmed, Actors/Camera at 48x48 |
| 139 | `STheatreSubHeaderStrip` `VerticalPadding` guidance not followed at the Timeline call sites | The arg's own doc-comment says Timeline's ruler row should pass `0`; both Timeline call sites (items 63c/63d) use the 8.f default while the adjacent `STimeSlider` slot gained `VAlign(VAlign_Bottom)` (item 105). Possibly intentional, possibly the reason `VAlign_Bottom` was needed. | YES - confirmed, both Timeline call sites use the 8.f default |
| 140 | `STheatreIconButton::Icon` argument-macro change is a source-compat break | `SLATE_ARGUMENT` → `SLATE_ATTRIBUTE` (item 70g). Every existing `.Icon(...)` caller still compiles (implicit `TAttribute` construction), but any code reading `InArgs._Icon` as a raw pointer does not. Only relevant if the MVVM branch added such a caller. | YES (reviewed) - no raw-pointer _Icon reader on STheatreIconButton anywhere; no source break |

---

## Item-count summary

| Section | Items |
|---|---|
| A — new icon brushes | 11 (1–11) |
| B — retargeted icon brushes | 7 (12–18) |
| C — missing SVG assets | 10 (19–28) |
| D — colour tokens + consumers | 14 (29–42) |
| E — widget styles / `Blend` / `Theatre.TableRow` | 20 = 6 + 14 sub-rows (43–48, 45.1–45.14) |
| F — floats / layout constants | 6 (49–54) |
| G — `STheatreOutlineRow` | 11 = 7 + 4 arg rows (55–61, 55a–55d) |
| H — `STheatreSubHeaderStrip` | 9 = 2 + 3 + 4 (62–63, 62a–62c, 63a–63d) |
| I — `STheatreBreadcrumb` | 13 = 7 + 4 + 2 sub-rows (64–70, 63e–63h, 70a–70b) |
| J — Header / HeaderTitle / IconButton | 9 (70c–70k) |
| K — `TheatreUsdStageTreeView.cpp` | 32 (71–81g incl. 77.1–77.10) |
| L — `TheatreOutliner.cpp` | 12 (82–90b) |
| M — `STimelineOutliner.cpp` | 7 = 5 + 2 (91, 91a–91d, + 47/48 cross-ref) |
| N — SCOPED OUT | 40 = 38 + 2 (92–129, incl. 95a, 122a) |
| O — fonts | 4 (130–133) |
| P — unclassified | 7 (134–140) |

*(Per-section counts corrected 2026-07-28 by mechanical recount: `grep -n '^| *[0-9]' <file>`, matches
bucketed by `## Section` heading span. Corrected: H 10→9, I 12→13, J 11→9, K 24→32, L 11→12, M 6→7,
N 38→40; A/B/C/D/E/F/G/O/P were already correct. K's previous "24" conflated this section's row count
with a different figure — the 24 **hand-re-apply items** spanning items 35, 46, 51 and 71–81g (see
"Items requiring HAND-RE-APPLY" below), which pulls in cross-references from Sections D/E and is not
Section K's row count. Section E's 20 excludes four rows that match the row regex but aren't checklist
items — the `0.20`/`0.28`/`0.35`/`0.45` "Derived values" sub-table rows under item 45. Corrected
subtotal: **212**, matching the grand total below — the previous (wrong) per-section numbers summed to
202.)*

**Total numbered checklist items: 141 plain numbered rows + 24 decimal sub-rows + 47 lettered sub-rows
= 212 numbered rows (71 lettered/decimal sub-rows, not 31 — an earlier draft of this line undercounted).**
(Items `47`/`48` appear twice by design — once in their home section and once as a Section M
cross-reference — so a recount that finds two entries for each is correct, not an error.
The file was **827** lines — not 828 — as of the verification baseline `6b94c8ce3921`; the later
amendments listed in the Verification stamp added a few lines on top of that, so treat the **212 row
count**, not the line count, as the stable invariant to recount against.)

**Items requiring HAND-RE-APPLY (conflicting files only): 41**
— `TheatreUsdStageTreeView.cpp` items 35, 46, 51, 71–81g (24 items incl. the 10 decision-tree rows);
`TheatreOutliner.cpp` items 63b, 82–90b (11 items);
`STimelineOutliner.cpp` items 47, 48, 91, 91a–91d (6 items).

**Items that arrive clean (verify only): 130.**
