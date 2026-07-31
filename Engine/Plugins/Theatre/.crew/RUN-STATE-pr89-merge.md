# Run state — merge Theatre-3.1.0 into Theatre-3.1.0-OutlinerMVVM (PR #89)

Last updated: 2026-07-28

**Run status: COMPLETE**, except for the user-owned build / test / editor-smoke verification
(acceptance criteria 5 and 6 — see "Open items / handed to the user"). Everything else is done and
recorded below. Nothing has been pushed: **all commits are LOCAL** and
`origin/Theatre-3.1.0-OutlinerMVVM` is still at `d381043ca30c`.

## Recorded shas (pre-merge)

| What | SHA |
|---|---|
| HEAD before merge (Theatre-3.1.0-OutlinerMVVM) | `d381043ca30cc8d8ce12e82c973dc54d1ebf44c7` |
| origin/Theatre-3.1.0 | `a89f33721937714823c8703de12772a1e038eac2` |
| merge-base(HEAD, origin/Theatre-3.1.0) | `ad62305af72977d581414617b4e5efcb74141df2` |

merge-base confirmed to match expected `ad62305af729` (prefix match).

Tree status at capture time: clean of tracked-file changes. Only untracked entries present
(`.claude/`, `Engine/Plugins/Theatre/.claude/`, `Engine/Plugins/Theatre/.crew/*`,
`Engine/Plugins/Theatre/CLAUDE.md`) — all expected/allowed per task instructions.

## Commit chain produced by this run (all LOCAL, nothing pushed)

| SHA | Meaning |
|---|---|
| `d381043ca30c` | HEAD before merge; safety tag `pre-pr89-merge` points here |
| `a89f33721937` | `origin/Theatre-3.1.0` tip that was merged in |
| `ad62305af729` | merge-base / fork point |
| `d31a15947be8` | the merge commit (parents `d381043ca30c` + `a89f33721937`) |
| `cf800abc06c1` | `Add bIsXformable to FNodeSnapshot for the outliner category-folder count badge` — 5 files, 354 insertions, 0 deletions (includes 335 lines of new reconciler tests) |
| `6b94c8ce3921` | `Re-apply 9089689 outliner row styling against the MVVM FNodeSnapshot model` — 1 file, 308 insertions, 75 deletions |
| `049e31bf9e64` | Restored `FScopedTransaction` on the visibility toggle; also renamed a pre-existing shadowing local `Style`→`AppStyle` in the same file to clear a latent `C4458` |
| `f23daa2d6543` | Corrected the factually wrong stale-icon rationale comment and added two missing widget includes, same file. **This is the current HEAD of `Theatre-3.1.0-OutlinerMVVM`.** |

`9089689ed83b` (the styling commit this run exists to absorb) is confirmed an **ancestor of HEAD**,
reached via `a89f33721937`.

## Safety tag

`pre-pr89-merge` → `d381043ca30cc8d8ce12e82c973dc54d1ebf44c7` (created fresh this run; did not
previously exist). Confirmed equal to HEAD. NOT pushed.

## Baseline grep file

`C:\Users\MUKUND~1.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\d187bf74-1dbf-4542-ba17-e9fe600c6a9f\scratchpad\premerge-usd-grep-baseline.txt`

Pattern: `UsdStageActor|GetUsdStage|pxr::|IsCameraPrim`

Summary counts captured:

| Scope | Total matches |
|---|---|
| Source/TheatreEditor (current branch) | 70 |
| Source/TheatreTimeline (current branch) | 4 |
| TheatreOutliner.cpp @ 9089689 (incoming) | 41 |
| TheatreUsdStageTreeView.cpp @ 9089689 (incoming) | 0 |
| STimelineOutliner.cpp @ 9089689 (incoming) | 9 |

## Step table

| # | Step | Status | Notes |
|---|---|---|---|
| 0 | Pre-merge baseline + safety tag | DONE | Tag `pre-pr89-merge` created at HEAD `d381043c`; baseline grep file written; see above |
| 1 | Styling inventory `.crew/design/11-styling-inventory-9089689.md` | DONE | 827 lines, **212 numbered rows**, zero empty `Verified` cells. Produced *before* conflict resolution so the resolution had a checklist to work against. Correction to the brief: its "7 brushes" phrasing is **wrong** — the real figures are **11 new `Theatre.Icons.*` registrations + 7 retargeted**, and the outliner icon map is **8 brushes / 7 mapped outcomes**. |
| 2 | `git merge origin/Theatre-3.1.0` (conflicts expected in 3 files) | DONE | Merge commit `d31a15947be8fc6fdf4a5d70899d06f873d141e7` (parents `d381043c` + `a89f3372`). Conflicted in exactly the 3 predicted files; all else auto-merged and left untouched. NOTE: first `git merge` attempt failed with `could not write index` / `fatal: stash failed` due to a **stale zero-byte `.git/index.lock`** dated 10:20 (orphaned by GitHub Desktop, which is running against this repo). Verified no live git process owned it (the only `git.exe` instances were transient `ls-files --others` status polls with rotating PIDs), backed up `.git/index` → `.git/index.backup-pr89`, removed the lock, re-ran successfully. Backup deleted after the commit verified clean. |
| 3 | Resolve `TheatreUsdStageTreeView.cpp` --ours wholesale | DONE | `git checkout --ours` + `git add`. `git diff pre-pr89-merge -- <file>` is **empty** → byte-identical to the MVVM version. 0 conflict markers. Leakage count 0. Its 24 styling items remain deferred to step 6. |
| 4 | Resolve `TheatreOutliner.cpp` | DONE | Hand-resolved. Git auto-merged slots 1-3 of `Construct`; only 2 hunks needed manual work (include block; slots 4+5). Final `SVerticalBox` = 5 slots in required order: STheatreHeader (untouched, incl. `Subtitle_Lambda`) → STheatreSubHeaderStrip → SSeparator → bare `SAssignNew(UsdStageTreeView, STheatreUsdStageTreeView)` → SSeparator. `Theatre.TakeOutliner.Background` SBorder deleted. **`.OnPrimSelectionChanged(...)` dropped** — confirmed it does not exist in the MVVM `TheatreOutliner.h` either, so keeping THEIRS' line would have been a hard compile error. Includes added: `Widgets/STheatreSubHeaderStrip.h`, `Widgets/Images/SImage.h`, `Widgets/Layout/SBox.h`, `Widgets/Layout/SSeparator.h`, `Widgets/Text/STextBlock.h` (SBox/STextBlock verified absent beforehand and now genuinely used). THEIRS' other includes (`Styling/AppStyle.h`, `Subsystems/AssetEditorSubsystem.h`, `SButton/SComboBox/SComboButton/SEditableTextBox/SSpinBox`) rejected — they supported discarded old-model hunks. Leakage 27 = baseline 27, unchanged. |
| 5 | Resolve `STimelineOutliner.cpp` (MVVM version + STheatreOutlineRow only) | DONE | Hand-resolved. 3a/3b (`.Style(&...GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))` on both `STableRow`s) and 3d/3e (`SSimpleButton` → `STheatreIconButton`, `.VAlign(VAlign_Center)`) auto-merged correctly. Manual: rejected THEIRS' `IUsdStageModule`/`GetUsdStageActor`/`GetUsdStage().GetPrimAtPath` block, kept OURS' `FNodeId`/`FNodeSnapshot` reads + `!Snapshot` early-out; kept `Snapshot->bIsCamera` over `UsdPrim.IsA(TEXT("Camera"))`; **changed THEIRS' `.Label(FText::FromString(Prim))` (raw path) → `.Label(FText::FromString(Snapshot->Name.ToString()))`** (OURS' snapshot-derived leaf name). Adopted `STheatreOutlineRow` with no `.Icon`/`.IconColor`. Includes: removed now-unused `SSimpleButton.h`, rejected the 3 USD includes; `STheatreIconButton.h` + `STheatreOutlineRow.h` auto-merged in. Diff vs `pre-pr89-merge` contains **only** deltas 3a-3f — scope freeze held (`BuildPrimList`, `HandleStoreBatch`, `OnAddTake`, `SetFilter`, binding lifecycle all untouched). Leakage 1 (the pre-existing comment) = baseline 1. |
| 6 | Re-apply styling by hand against FNodeSnapshot | DONE | Commit `6b94c8ce3921` — 1 file, 308 insertions, 75 deletions. This is the verification baseline for inventory 11's `Verified` column. |
| 7 | `bIsXformable` on FNodeSnapshot + sync layer + count badge | DONE | Commit `cf800abc06c1` — 5 files, 354 insertions, 0 deletions (335 of them new reconciler tests). Shape as landed: a **bool** (not a count) on `FNodeSnapshot`; mirrored on the prim-source read struct; populated beside `TypeName` at `TheatreUsdPrimSource.cpp:122`; `ENodeField::IsXformable = 1 << 6` with `All` still `0xFFFF` and the enum still `uint16`; the reconciler both refreshes the snapshot **and** ORs the dirty bit. |
| 8 | Inventory line-by-line verification | DONE | All **212** rows resolved. **Outstanding items: none.** Four cells were subsequently corrected for staleness / mis-tagging: item **81** flipped `NO`→`YES` after `049e31bf` restored the transaction; items **35 / 77.6 / 77.9** retagged from a bare `NO` to `YES (deviation, ratified)` — they all describe the one ratified `IsA` → `TypeName` narrowing, recorded as an accepted risk in brief 10. |
| 9 | Post-merge USD-leakage grep vs baseline | DONE — **PASS, exact zero drift** | `Source/TheatreEditor` total **70**, `Source/TheatreTimeline` total **4**; every per-file count identical to the pre-merge baseline. Incoming `9089689` counts (`TheatreOutliner.cpp` 41, `STimelineOutliner.cpp` 9) did **not** land. Per-file table below. |
| 10 | Code-reviewer gate (criteria 1, 2, 4) | DONE | Verdict **`APPROVE-WITH-COMMENTS`**. **No blocker.** Criteria 1, 2 and 4 all **PASS**. Two MAJOR findings raised, both triaged **out of scope** by the lead — carried forward in "Open items / handed to the user" (#3 and #4). |

## USD-leakage grep — per-file (baseline vs post-merge)

Pattern `UsdStageActor|GetUsdStage|pxr::|IsCameraPrim`. This table was first run as the **acceptance
gate for steps 2-5** and re-run unchanged as the **formal step-9 gate** after the step-6 restyle;
both runs produced identical numbers.

| File | Baseline | Post-merge |
|---|---|---|
| `TheatreEditor/Public/TheatreOutliner.h` | 5 | 5 |
| `TheatreEditor/Private/TheatreOutliner.cpp` | 27 | 27 |
| `TheatreEditor/Private/TheatreUsdStageTreeView.h` | 1 | 1 |
| `TheatreEditor/Private/TheatreUsdStageTreeView.cpp` | 0 | 0 |
| `TheatreEditor/Private/TheatreEditor.cpp` | 16 | 16 |
| `TheatreEditor/Private/Widgets/STheatreUsdLayerStackView.cpp` | 12 | 12 |
| `TheatreEditor/Private/Widgets/STheatreUsdLayerStackView.h` | 9 | 9 |
| **TheatreEditor total** | **70** | **70** |
| `TheatreTimeline/Public/Widgets/STimelineOutliner.h` | 1 | 1 |
| `TheatreTimeline/Private/Widgets/STimelineOutliner.cpp` | 1 | 1 |
| `TheatreTimeline/Private/Widgets/STheatreTimeline.cpp` | 2 | 2 |
| **TheatreTimeline total** | **4** | **4** |

Zero new matches, zero new files, no per-file increase.

## Other post-merge checks (performed as acceptance for steps 2-5)

Merge commit: **`d31a15947be8fc6fdf4a5d70899d06f873d141e7`**

- Conflict markers: strict scan (`^<<<<<<< `, `^=======$`, `^>>>>>>> `) over `Engine/Plugins/Theatre`
  and `Engine/Source/Programs/TheatreEditor` → **none**. No unmerged index entries repo-wide.
  (A loose `^=======` regex false-positives on `theatre_dispatch.py:3` and
  `scene_view_implementation.md:621` — both are `=`-rule underlines, both untouched by this merge.)
- `UE::TheatreOutlinerColumns` in the auto-merged `TheatreUsdStageTreeView.h`: all three present
  (`CountColumnWidth = 14.f`, `EyeColumnWidth = 20.f`, `PayloadColumnWidth = 20.f`), above
  `#if USE_USD_SDK`. `.h` not modified. Step 6 relied on them.
- `STheatreIconButton.h`: `SLATE_ATTRIBUTE(const FSlateBrush*, Icon)` (line 35) — the
  `.Icon(this, &STimelineOutliner::GetActiveIcon, Prim)` bound delegate will compile.
  `SLATE_EVENT(FOnClicked, OnClicked)` present (line 51).
- New files arrived: `STheatreOutlineRow.h/.cpp`, `STheatreSubHeaderStrip.h/.cpp` (all 4 present).
- Build.cs: `TheatreSlateStyle` in `TheatreEditor.Build.cs:64` and `TheatreTimeline.Build.cs:29`.
  No Build.cs changes made.
- Auto-merged sanity checks (NOT rewritten): `TheatreEditor.cpp`/`.h` and
  `STheatreTimeline.cpp`/`.h` are coherent. `STheatreMediaPanel` was cleanly relocated out of
  `FTheatreEditorModule` (forward decl, member, include and its `SOverlay` slot all removed
  together) into `STheatreTimeline`'s new `SLATE_NAMED_SLOT(MediaControls)`, supplied at the sole
  construction site `TheatreTabFactory.cpp:26-32`, consumed at `STheatreTimeline.cpp:32` and
  `IsValid()`-guarded at both use sites. `TheatreOutlinerOverlayMaxWidth` (anon-namespace, 340.f)
  was replaced by public `FTheatreEditorModule::TheatreOutlinerOverlayWidth = 378.f` with both call
  sites updated. `ExtraOverflow` resolves to `ITheatreViewportService.h:83`;
  `MediaControlsTopOverflow` to `STheatreTimeline.h:23`. No dangling symbols, no duplicated members.

*(Historical note, now resolved: an earlier revision of this ledger recorded step 1 as PENDING while
`.crew/design/11-styling-inventory-9089689.md` already existed on disk, because step 1 was owned by a
different task. That discrepancy is reconciled — step 1 is DONE, see above.)*

## Open items / handed to the user

Items 1 and 2 are the **only two acceptance criteria that were NOT verified by this run.** Everything
else here is a deliberate deferral or a note for whoever picks this up next.

1. **Acceptance criterion 5 — test suites green: NOT VERIFIED.** The user prohibited all builds
   mid-run, and these cannot be checked any other way. `TheatreVmReconcilerTests` (41 tests,
   `Source/TheatreUsdOutlinerViewModels/Private/Tests/`) and `TheatreVmTreeBinderTests` (7 tests,
   `Source/TheatreUsdOutliner/Private/Tests/` — note: a **different module** than the brief stated)
   require a built editor. `TheatreVmPublicHeadersCompileTest` is **not an automation test at all** —
   it is a translation unit of public-header includes plus five `static_assert`s, verifiable only by
   compiling; it will never appear in an `Automation RunTests` tally. Command for the user:

   ```
   UnrealEditor.exe <DotFreeProject>.uproject -ExecCmds="Automation RunTests Theatre.Vm" -unattended -nopause -nosplash -nullrhi -testexit="Automation Test Queue Empty" -log
   ```

   Expect **48** tests. Two cautions: the project root path must contain **no `.` in any segment**
   (UE package-name restriction), and do **NOT** use
   `Engine/Source/Programs/TheatreEditor/TheatreEditor.uproject` — it sets
   `"DisableEnginePluginsByDefault": true` with no `Plugins[]` array, which suppresses Theatre
   entirely and yields a misleading "0 tests run".
2. **Acceptance criterion 6 — editor smoke test on a real stage: NOT VERIFIED, user-owned.** Open a
   real stage, expand `chr` / `cameras` / `lightrig`, toggle visibility, rename a prim, and confirm
   icons / labels / counts update through the VM path.
3. **MAJOR (out of scope — ticket it): stale icon / badge on rename.** In
   `TheatreUsdStageTreeView.cpp` the row's `Label_Lambda` re-resolves per paint, so **labels do
   refresh** — but the icon, the icon colour, and the category-badge-vs-payload-checkbox choice are
   resolved **once at row construction** and go stale on rename. The tree binder no-ops
   `NodeRenamed`/`FieldsChanged` and STreeView recycles rows, so rows are never regenerated. Fixing
   it requires widening `STheatreOutlineRow::Icon` from `SLATE_ARGUMENT` to `SLATE_ATTRIBUTE` and
   forwarding `IconColor`; that widget lives in **`TheatreSlateStyle`** and is shared with the
   scope-frozen timeline/take rows, so the fix was deliberately deferred. The rationale comment in
   the file has been corrected to describe the gap accurately.
4. **MAJOR (upstream defect, out of scope): `STheatreOutlineRow::IconColor` is declared
   `SLATE_ATTRIBUTE` but flattened by `.Get()` in `Construct`** — so any caller using
   `.IconColor_Lambda(...)` compiles and is then **silently frozen forever**. Arrived clean from
   `9089689`; **not introduced by this merge.** Fix is to forward the `TAttribute` instead of
   resolving it.
5. **MINOR (deferred — needs a compiler): dead include `#include "UsdWrappers/UsdPrim.h"` at
   `TheatreUsdStageTreeView.h:9`.** Nothing in that header uses `UE::FUsdPrim`, and a panel header
   pulling a USD wrapper header is against the MVVM boundary. Deliberately **not** removed: include
   removals cannot be validated without a build.
6. **Uncommitted worktree files, left alone on purpose:** `Engine/Plugins/Theatre/Theatre.uplugin`
   and `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs`. Both add the same two
   engine plugin enables (`RemoteSession`, `LiveLink`) for an unrelated, in-flight VCam companion-app
   feature. Confirmed **not required** for this branch to compile (no Theatre source references
   either plugin's API; the MVVM modules are already registered in the committed `.uplugin`). The
   user should finish or drop that work separately.
7. **Warning-baseline correction for future runs.** The pre-existing warning baseline is **larger**
   than previously recorded. In addition to `C5038` (`TheatreAgentSettings.cpp:7`) and `C4305`
   (`TheatreActor.cpp:127`), the following are **also pre-existing** and must not be misread as
   regressions: `C4305` at `STimeSlider.cpp:60`, `C5279` at `TheatreEditor.cpp:957`, and two
   monolithic-header warnings from `GameplayTags.h`.
8. **Build-verification status — read this before claiming the branch builds.** Builds **were** run
   earlier in this run, *before* the no-build constraint arrived. Net observed outcome at that time:
   all 8 Theatre modules compiled; the single error was a pre-existing `C4458` shadow, fixed in
   `049e31bf9e64`; `TheatreUsdStageTreeView.cpp` then compiled standalone (outside the unity blob)
   with zero errors and zero warnings. **Commits made AFTER the constraint have NOT been compiled.**
   The branch is therefore *not* fully build-verified — do not present it as such.

## Last known good

Rollback point: tag `pre-pr89-merge` (sha `d381043ca30cc8d8ce12e82c973dc54d1ebf44c7`) on branch
`Theatre-3.1.0-OutlinerMVVM`. If the merge goes wrong, reset the branch to this tag
(`git reset --hard pre-pr89-merge` — destructive, requires explicit confirmation before running)
rather than attempting to unwind a bad merge commit by hand.
