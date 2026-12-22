# Brief: Merge `Theatre-3.1.0` into `Theatre-3.1.0-OutlinerMVVM` (PR #89)

Status: approved 2026-07-28. Handed to orchestrator.

## Problem

`Theatre-3.1.0-OutlinerMVVM` (6 commits, ~9k lines: VM store, reconciler, tree binder) forked
from `ad62305af729` and has since missed exactly one mainline commit — `9089689ed83b`
*"Outliner Refactor & Styling and #WIP Timeline Refactor & Styling"* (merged to
`Theatre-3.1.0` as PR #88). Landing MVVM without that commit's visual work would regress the
3.1.0 look; merging it naively would silently half-apply it, because the styling and the MVVM
rewrite target the same three files.

Most of the "3.1.0 style" — reusable header (`623634fc3ea1`), SVG icons (`0f2a9ee1b453`),
UI refactor (`0a2e6b2`) — predates the fork and is **already on the branch**. The exposure is
one commit wide, not two branches wide.

### Merge facts (verified 2026-07-28)

Fork point: `ad62305af729`.

`git merge-tree --write-tree Theatre-3.1.0-OutlinerMVVM origin/Theatre-3.1.0` yields exactly
three conflicts; everything else auto-merges:

```
Engine/Plugins/Theatre/Source/TheatreEditor/Private/TheatreOutliner.cpp
Engine/Plugins/Theatre/Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp
Engine/Plugins/Theatre/Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp
```

Favourable fact: `9089689` extracted the outliner row styling into
`TheatreSlateStyle/Public/Widgets/STheatreOutlineRow.h` — a model-agnostic
`SCompoundWidget` taking `Icon`, `IconColor`, `Label`, `Trailing`. New file, zero conflict,
and it is exactly the seam the MVVM `FNodeSnapshot` needs. Same for `STheatreSubHeaderStrip`.

Also verified clean: `theatre_tools.json` shows −2132 lines on the MVVM branch but the tool
count is 79 before and 79 after. Pure reformat. Not a regression; do not investigate.

## Goals

- Merge `origin/Theatre-3.1.0` into `Theatre-3.1.0-OutlinerMVVM` with the MVVM architecture
  intact.
- Every visual change in `9089689` present and verified on the merged branch.
- Zero USD/pxr access reintroduced into `TheatreEditor` or `TheatreTimeline` panel code.
- Branch left in a state where MVVM → `Theatre-3.1.0` is the immediate next step.

## Non-goals

- Completing or restyling the in-flight timeline refactor. `STimelineOutliner.cpp` takes
  MVVM's version plus `STheatreOutlineRow` adoption; the rest of the timeline restyle happens
  after MVVM lands, against the VM API.
- Any change to reconciler, sync layer, or `Request*` op semantics beyond the one snapshot
  field below.
- Touching `theatre_tools.json`.
- Refactoring `STheatreOutliner`'s legacy toolbar bridge (`GetSelectedPrims` /
  `SetSelectedPrims`) — separately ticketed.
- Pushing, opening/merging the GitHub PR, or any remote mutation. Local branch only.

## Key decisions & rationale

| Decision | Rationale | Door |
|---|---|---|
| Merge direction `3.1.0 → MVVM`, land after | Hand re-application of styling gets its own iteration space; the second merge is free because ancestry records the first | two-way |
| `TheatreUsdStageTreeView.cpp` resolved `--ours` wholesale, styling re-applied by hand | 341 changed lines vs. a 1090-line rewrite of the same file; a textual merge produces plausible-but-wrong output | two-way |
| Add `bool bIsXformable` to `FNodeSnapshot` | `IsA("Xformable")` is an abstract base schema; the concrete `TypeName` token cannot answer it. Required by the category-folder count badge. Computed in `TheatreUsdPrimSource.cpp` beside `TypeName`. Store the **bool**, not the count — the count is derived state and rots on every add/remove | **one-way** (ADR-03 public contract) |
| Icon + colour logic ports as-is, no other new fields | Keys on own `Name` (`chr`/`env`/`prp`), parent's `Name` via the `Parent` id (`chr`/`cameras`/`lightrig`), and `TypeName` (`DistantLight`) — all already on `FNodeSnapshot` | two-way |
| Timeline scoped out; single owner enforces the freeze | The owner of the in-flight timeline refactor is the same person doing this merge — no cross-team negotiation, just discipline | two-way |

## Risks & open questions

- **Kill shot — the ancestry trap.** Once `9089689` is in the branch's ancestry, git records it
  as fully applied. Any styling not re-applied during this merge becomes invisible forever; the
  later MVVM → `Theatre-3.1.0` merge will not re-offer it. Mitigation is the inventory, built
  **before** any conflict marker is touched.
- **Self-collision.** Any timeline work written against `AUsdStageActor` / `GetUsdStage()` /
  `UTheatreStatics::IsCameraPrim` between now and landing is dead code — MVVM deletes that
  access pattern from `STimelineOutliner.cpp` (ADR-06 §C). Owner is aware.
- Open: `ENodeField` bit for `bIsXformable`, or declare it immutable-per-node-id in the ADR?
  The bit is cheap; `SetTypeName` authoring is rare but not impossible.
- `IsA("DistantLight")` → `TypeName == "DistantLight"` is a polymorphic→exact narrowing. Safe
  today; would break silently on a derived light schema.

## Acceptance criteria

1. Written inventory of every visual change in `9089689`, produced **before** conflict
   resolution: icon map (7 brushes), `Theatre.Colours.Warning` sun tint, `Theatre.TableRow`
   widget style, `STheatreOutlineRow` composition, category-folder count badge,
   `STheatreSubHeaderStrip` wiring, `STheatreBreadcrumb` changes,
   `Theatre.Outliner.ListItemHeight`.
2. Each inventory line verified present on the merged branch by direct inspection — not
   "it compiles," not a side-by-side eyeball.
3. `bIsXformable` on `FNodeSnapshot`, populated in the sync layer; the count badge renders
   correct numbers on `chr` / `env` / `prp`.
4. `grep -rE 'UsdStageActor|GetUsdStage|pxr::|IsCameraPrim'` over `TheatreEditor/` and
   `TheatreTimeline/` returns nothing new versus pre-merge.
5. Existing suites green: `TheatreVmReconcilerTests`, `TheatreVmTreeBinderTests`,
   `TheatreVmPublicHeadersCompileTest`.
6. Editor smoke: open a real stage, expand `chr` / `cameras` / `lightrig`, toggle visibility,
   rename a prim, confirm icons/labels/counts update through the VM path.

## Reference — the icon logic being ported

From `9089689:.../TheatreUsdStageTreeView.cpp`, `GetIconForTreeItem` /
`GetIconColorForTreeItem`:

- own name `chr` → `Theatre.Icons.Actors`; `env` → `Theatre.Icons.Environment`;
  `prp` → `Theatre.Icons.Props`
- parent name `chr` → `Theatre.Icons.Character`; `cameras` → `Theatre.Icons.Camera`
- parent name `lightrig` → `IsA("DistantLight")` ? `Theatre.Icons.DirectionalLight` :
  `Theatre.Icons.PointLight`
- fallback → `Theatre.Icons.FolderOpen`
- colour: `Theatre.Colours.TextSecondary`, except the directional light under `lightrig`
  which is `Theatre.Colours.Warning`
- category folders additionally render `FText::AsNumber(count of children where
  IsA("Xformable"))` in the trailing slot

## Next step

Orchestrator → unreal-engineer (Slate/C++ merge + `bIsXformable`), then code-reviewer gated on
criteria 1, 2 and 4. Discipline: Unreal only. No Python, no backend.
