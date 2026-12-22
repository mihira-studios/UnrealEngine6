# 54 — Feasibility: keeping GenAnimTake out of the shot uasset, and a 72 Hz spike re-validation block

Scope note: this is a read-only feasibility read, requested as phase 2's first step per D16(14)
(`.crew/design/51-brief-gen-anim-take.md`, quoted verbatim below where relevant). No file outside
this one was written. No build was run. UE version assumed: whatever this checked-out engine fork
is (not independently verified — the plugin's own `.uplugin`/`.Build.cs` were not inspected for a
version pin in this pass).

---

## Part (b) — Can GenAnimTake be kept entirely out of `UTheatreShots` / the shot uasset?

**Short answer: not entirely, as the enumeration/selection/scrub machinery exists today — every one
of those three paths reads a serialized container on `UTheatreShots` or walks a serialized array by
name. It is feasible WITH CHANGES: either add a `Transient` (non-serialized) container to
`UTheatreShots` that is rebuilt from USD on shot load, or build a second, fully separate
enumeration/evaluation path that duplicates the relevant slice of `BuildTakesMap` /
`GetActiveTakeForPrim` / `DispatchEvaluations`. See §4 for the two options and §5 for the
recommendation.**

### 1. How takes are stored and enumerated today

- `UTheatreShots` (`Source/Theatre/Public/TimelineObjects/TheatreShots.h:29`) is a
  `UCLASS(BlueprintType) class THEATRE_API UTheatreShots : public UPrimaryDataAsset` — the shot
  **is** a uasset.
- Takes live in two plain, serialized, `Instanced` UObject arrays directly on that asset:
  `TheatreShots.h:43-44` `UPROPERTY(EditAnywhere, Instanced, Category="Shot") TArray<TObjectPtr<class UTheatreTakeBase>> ActorTakes;`
  and `TheatreShots.h:47-48` `CameraTakes` (same shape). These two arrays are the **source of
  truth** for "what takes exist in this shot" — nothing else persists that fact.
- `UTheatreShots::BuildTakesMap()` (`TheatreShots.cpp:326-363`) derives two **private, non-UPROPERTY,
  in-memory** lookup caches from those arrays: `TMap<FString, TArray<TObjectPtr<UTheatreTakeBase>>>
  ActorTakesMap` / `CameraTakesMap` (`TheatreShots.h:200-201`), keyed by `ParentPrimPath`. It seeds an
  empty array per `ShotPrims` entry first (`TheatreShots.cpp:331-342`), then appends every take from
  `ActorTakes`/`CameraTakes` whose `ParentPrimPath` matches (`TheatreShots.cpp:346-360`), and
  broadcasts `OnTakesMapUpdated` (`TheatreShots.cpp:362`). `BuildTakesMap` is called from
  `AddTakeForPrim` (`:220`), `RemoveTake` (`:243,248`), `AddPrimToShot` (`:166`), and
  `PopulateInitialPrims` (`:179`) — i.e. every mutation of `ActorTakes`/`CameraTakes` or `ShotPrims`
  rebuilds it.
- Public enumeration reads only ever go through these maps: `GetTakesForPrim` / `GetTakesForCamera`
  (`TheatreShots.cpp:30-40`), `FindTakesForPrim` / `FindTakesForCamera` (`:42-58`),
  `GetActiveTakeForPrim` (`:494-523`). There is no enumeration API that reads `ActorTakes`/
  `CameraTakes` directly except by walking them by hand (see §2 — the waypoint-editor precedent does
  exactly this).
- A take's own authoring content is a further `TInstancedStruct` array on the take object itself, e.g.
  `UTheatreAnimTake::Sections` (`TheatreAnimTake.h:40-41`,
  `TArray<TInstancedStruct<FTheatreAnimationSection>> Sections;`) and
  `UTheatreWaypointTake::Sections` (`TheatreWaypointTake.h:29-30`,
  `TArray<TInstancedStruct<FTheatreWaypointSection>> Sections;`). Every section struct derives from
  `FTheatreSectionBase`, which carries the stable identity referenced in the task:
  `TheatreSection.h:23-24`, `UPROPERTY() FGuid SectionId;` — "Stable identity for this section,
  assigned on creation. Used to re-resolve the section safely instead of caching a raw FStructView
  into the (reallocatable) array" (comment at `TheatreSection.h:21-22`).
- `UTheatreShots` also already has a live precedent for **Transient, non-serialized** state rebuilt
  per session: `UsdStageActor` (`TheatreShots.h:130-137`, `UPROPERTY(Transient, VisibleAnywhere, ...)
  TObjectPtr<class AUsdStageActor> UsdStageActor;`) and `ShotActors`
  (`TheatreShots.h:139-144`, `UPROPERTY(Transient, VisibleAnywhere, ...) TArray<TObjectPtr<class
  ATheatreActor>> ShotActors;`), both documented on the class itself as "will have to be rebuilt when
  we reload a shot" because "we can never be sure if the same [X] will always exist between two
  sessions" (comment at `TheatreShots.h:130-135`). This is the load-bearing precedent for §4 Option A.

### 2. How selection works (timeline selection → take → overlay card), and its identity key

- `STimelineOutliner` (module `TheatreTimeline`) builds one flat `SListView<FName>` of prim paths
  (`STimelineOutliner.cpp:78-84`). Each prim row's expandable body calls
  `CreateTakeRowWidgets(PrimStr)` (called at `:169`; defined `:700-711`), which does:
  `STimelineOutliner.cpp:704-705`
  ```
  SNew(SListView<TObjectPtr<UTheatreTakeBase>>)
      .ListItemsSource(Shot->FindTakesForPrim(Prim))
  ```
  — **a live raw pointer straight into the `ActorTakesMap`/`CameraTakesMap` value array** for that
  prim. A take that never enters those maps (i.e. never sits in `ActorTakes`/`CameraTakes`) **cannot
  appear as a row here**, full stop; this is the crux of the storage question for the per-prim take
  list UI specifically.
- Per-take rows come from `OnGenerateTakeRow` (`STimelineOutliner.cpp:177-198`) →
  `SNew(SOutlinerTakeRow, Take, TrackArea)` → `STakeRow.cpp:134-213`, which reads the take's icon/name
  directly off the `UTheatreTakeBase*` and iterates `Take->ForEachSection(...)`
  (`STakeRow.cpp:206-212`) to spawn one `STimelineSection` widget per authored section, each wrapping
  an `FStructView` pointing directly at that struct's memory inside the take's own `Sections` array.
- Clicking a section pushes its `FStructView` into `UTheatreTimeline::SelectedSections`
  (`Source/Theatre/Public/Systems/TheatreTimeline.h:175`, `TArray<FStructView> SelectedSections;`) and
  broadcasts `OnSectionSelectionChanged` (`TheatreTimeline.h:126`).
- **The overlay-card precedent (closest existing analog to GenAnimTake's authoring-before-USD state)
  is `UTheatreWaypointEditorSubsystem`.** Its selection handler,
  `HandleSectionSelectionChanged` (`Source/TheatreWaypointEditor/Private/TheatreWaypointEditorSubsystem.cpp:400-432`),
  resolves *which take object owns the selected section* by walking the shot's serialized array
  **by name, directly**:
  `TheatreWaypointEditorSubsystem.cpp:414`
  ```
  for (UTheatreTakeBase* Take : Shot->ActorTakes)
  ```
  then `Cast<UTheatreWaypointTake>(Take)` and `WaypointTake->GetSectionIndex(Selected)` (a pointer-
  identity match against that take's own `Sections` memory) — **not** through `FindTakesForPrim` or
  either map. This is the single most important fact for the feasibility question: the one piece of
  "selection → take" identity resolution that already ships walks `ActorTakes` by field name, not
  through an abstraction. Any code copying this pattern for GenAnimTake inherits the same dependency
  unless rewritten.
- Once resolved, `BeginEditing(Take, SectionIndex)` (`TheatreWaypointEditorSubsystem.cpp:434-464`)
  only ever holds a **weak pointer** to the take object —
  `TheatreWaypointEditorSubsystem.h:97`, `TWeakObjectPtr<UTheatreWaypointTake> ActiveTake;` — and
  mounts the overlay panel off that pointer. Nothing about `BeginEditing`/`MountPanel`/
  `STheatreWaypointPanel` itself requires the take to live inside a `UPROPERTY` array; it works
  against any live `UObject`. `TheatreWaypointEditor`'s own `.Build.cs` confirms it depends only on
  `Theatre` (for `UTheatreShots`/`UTheatreWaypointTake`) and USD/Slate modules — **not** on the
  `TheatreTimeline` widget module at all
  (`Source/TheatreWaypointEditor/TheatreWaypointEditor.Build.cs:12-41`), so the overlay-card half of
  this UX genuinely does not require the timeline outliner's row machinery.
- Identity key for **selection** is therefore two-layered: `FStructView` (a raw memory pointer, valid
  only until the owning array reallocates) is what actually flows through
  `UTheatreTimeline::SelectedSections`/`OnSectionSelectionChanged`; `FTheatreSectionBase::SectionId`
  (a `FGuid`, `TheatreSection.h:24`) is the stable key used to *re-resolve* a section safely
  afterward (`UTheatreWaypointTake::GetSectionIndexById`, `TheatreWaypointTake.h:47`). Identity key
  for **the take itself** is a bare `UObject*`/`TWeakObjectPtr` — nothing in the overlay-card half
  depends on the take's storage location.

### 3. How a take is evaluated/scrubbed, and how one-active-take is enforced

- `UTheatreTimeline::SetCurrentTime` (`Source/Theatre/Private/Systems/TheatreTimeline.cpp:198-210`)
  calls `DispatchEvaluations(CurrentFrame)` on every scrub (`:207`).
- `DispatchEvaluations` (`TheatreTimeline.cpp:248-284`): for the loaded shot, iterates
  `CurrentShot->ShotPrims` (`TheatreShots.h:62-63`, a plain serialized `TArray<FString>` — itself
  independent of the take arrays, populated by `AddPrimToShot`/`PopulateInitialPrims`) and for each
  prim:
  `TheatreTimeline.cpp:259-262`
  ```
  if (UTheatreTakeBase* Take = CurrentShot->GetActiveTakeForPrim(Prim))
  {
      Take->Evaluate(CurrentFrame);
  }
  ```
  with a symmetric branch for "no shot loaded, evaluate every shot in the scene"
  (`TheatreTimeline.cpp:265-280`, using a per-shot frame offset).
- `GetActiveTakeForPrim` (`TheatreShots.cpp:494-523`) looks the prim up in `ActorTakesMap` (falling
  back to `CameraTakesMap`) and returns the first entry with `IsTakeActive() == true`. **The scrub
  path can only ever discover and `Evaluate()` a take that is present in one of these two maps** —
  which, per §1, are built exclusively from `ActorTakes`/`CameraTakes`. A take that never enters
  those arrays is invisible to `DispatchEvaluations`, with no error — it would simply never be
  scrubbed.
- One-active-take enforcement is `ActivateTakeForPrim` (`TheatreShots.cpp:274-285`): it looks up the
  *current* active take for `PrimPath` via `GetActiveTakeForPrim` (i.e. via the same maps), calls
  `SetTakeActiveState(false)` on it, `SetTakeActiveState(true)` on the incoming one, then `SaveShot()`
  (`MarkPackageDirty()` + `UEditorLoadingAndSavingUtils::SavePackages`, `TheatreShots.cpp:266-272`).
  This exclusivity is **scoped to whatever the maps contain** — it has no way to arbitrate between a
  registered take and an unregistered (e.g. purely transient, non-map) take object for the same prim;
  each would independently believe itself the sole active take.
- This is not actually a gap for GenAnimTake **as the background describes it**: "activation of a
  baked result reuses the TheatreAnimTake path ... one active take per prim, reportedly enforced by
  `UTheatreShots::ActivateTakeForPrim`" — i.e. the thing that gets activated and fights for
  exclusivity is a bona fide `UTheatreAnimTake` wrapping the baked `SkelAnimation` (already fully
  supported, already registered in `ActorTakes` exactly like any DCC-imported anim take). The
  GenAnimTake proper — the authoring object holding marks/goals/the bake's staleness hash — is never
  itself put through `ActivateTakeForPrim` under that design, so keeping *it* out of the map has no
  bearing on the one-active-take invariant. **I could not verify this hand-off mechanism from source**
  (no `UTheatreGenAnimTake` class exists yet to inspect) — it is stated only in the task's own
  background and in D8 (`51-brief-gen-anim-take.md` line 63: *"One activation path. The bake's output
  is the artifact `TheatreAnimTake` already consumes ... GenAnimTake hands off to that machinery
  rather than growing a second one."*), which I am treating as an architectural commitment already
  made by the brief, not something this read re-derives.

### 4. Options for a take that is not serialized into the shot uasset

**Option A — `UPROPERTY(Transient)` container(s) directly on `UTheatreShots`, rebuilt from USD on
shot load.**
- Precedent already exists on this exact class: `UsdStageActor` and `ShotActors`
  (`TheatreShots.h:130-144`), both `Transient`, both explicitly documented as "rebuilt when we reload
  a shot" because cross-session identity can't be assumed.
- What changes: add e.g. `UPROPERTY(Transient) TArray<TObjectPtr<UTheatreGenAnimTake>>
  GenAnimTakes;` to `TheatreShots.h`; extend `BuildTakesMap()` (`TheatreShots.cpp:326`) to fold these
  into `ActorTakesMap` (or a third transient map) so `FindTakesForPrim` /
  `GetActiveTakeForPrim` / `DispatchEvaluations` see them without further changes; add a
  rebuild-from-USD step (walk `/world/{scope}/takes/<take>`, per D17's per-character
  `..._genanim.usda` reference file, and reconstruct `UTheatreGenAnimTake` objects + resolve the
  `rel` back to the character via `theatre:genAnim:takeId`) into `OnShotLoad()`
  (`TheatreShots.cpp:60-73`) or wherever `UTheatreStatics::EnterShot` actually runs (that call site
  was not opened in this read — **could not verify** its exact hook point beyond the comment at
  `TheatreShots.cpp:65-70` naming it).
- What breaks / risk:
  - **Serialization**: none — `Transient` is excluded from `Serialize()`, so it never round-trips
    through the `.uasset` on disk. This *does* satisfy "kept out of the shot uasset" in the sense of
    "never written to the package file." It does **not** satisfy a stricter reading of "kept out of
    `UTheatreShots`" if that means "not even a runtime member of the class" — this is a real
    ambiguity in the instruction I am flagging rather than silently picking a side (see the
    over-engineering note at the end of this section).
  - **Dirty-package marking / save**: `SaveShot()` (`TheatreShots.cpp:266-272`) calls
    `MarkPackageDirty()` unconditionally on every `AddTakeForPrim`/`RemoveTake`/`ActivateTakeForPrim`.
    If GenAnimTake authoring flows are wired through those same entry points, they would still dirty
    and re-save the shot package for a change that lives entirely in USD — a real risk of spurious
    saves/prompts unless GenAnimTake gets its own entry points that skip `SaveShot()`.
  - **Undo/transactions**: `Modify()` is called on `UTheatreShots` and on individual takes elsewhere
    (e.g. `AddTakeForPrim`, `TheatreShots.cpp:203,206`). `Transient` only affects *disk*
    serialization, not the *transaction* buffer — a Transient UPROPERTY still participates in
    editor undo/redo within a live session. Whether GenAnimTake *should* hook UE's undo system at all
    (vs. relying purely on USD as the undo/redo substrate, given D2's "USD is the source of truth")
    is an open design question this read surfaces but does not resolve.
  - **GC**: safe — a `Transient` `UPROPERTY` is still a normal GC reference path through the owning
    `UTheatreShots`, identical to `ShotActors`/`UsdStageActor` today. No new dangling-pointer class of
    bug beyond what those two already accept.
  - **Copy/paste / duplicate-shot**: **could not determine from source** whether/how "duplicate shot"
    is implemented (not found in the files read for this task) — `StaticDuplicateObject`'s default
    behavior does still duplicate `Transient` properties within the same process (Transient only
    gates *serialization*, not in-memory duplication), so a naive duplicate would hand the new shot
    the *same* `UTheatreGenAnimTake` objects the original had, which is almost certainly wrong (the
    duplicate should re-derive from its own USD state, or from none). This is a real risk that needs
    an explicit `PostDuplicate`-style clear-and-rebuild step; flagging as unverified/open rather than
    asserting a specific mechanism exists to catch it.
  - **Rebuild-on-load correctness**: the exact trap `UsdStageActor` already documents applies again —
    "we can never be sure if the same [object] will always exist between two sessions"
    (`TheatreShots.h:132-135`) — a GenAnimTake rebuild must run every `OnShotLoad`, never assume the
    transient array survived a reload, and must not race `SetUsdStageActor()`'s own re-resolution.

**Option B — a wholly separate registry/object outside `UTheatreShots` entirely** (e.g. an
`EditorSubsystem`-owned table keyed by `(UsdStagePath/ShotName, PrimPath)` or directly by
`theatre:genAnim:takeId`), which the shot never references.
- What changes: new class/module; `CreateTakeRowWidgets` (`STimelineOutliner.cpp:700-711`) would need
  a second, parallel data source merged alongside `Shot->FindTakesForPrim(Prim)` if GenAnimTake is to
  appear in the same per-prim take list at all; `DispatchEvaluations` (`TheatreTimeline.cpp:248-284`)
  would need a second loop over the registry (it has no way to reach it today); any other code that
  currently walks "all takes for a prim" by going through the shot (e.g.
  `FixUpDegenerateCameraFocusDistances`'s take-file-path scan, `TheatreShots.cpp:108-131`) would
  silently miss GenAnimTakes unless individually updated.
- What breaks/risk: cleanest possible separation from `UTheatreShots`'s save/dirty/duplicate
  semantics (honors the literal instruction fully), at the cost of forking three pieces of machinery
  (`BuildTakesMap`, `GetActiveTakeForPrim`, `DispatchEvaluations`) that today assume exactly one
  source of takes per prim, plus every future feature built against "enumerate this prim's takes"
  needing to know there are now two places to look.

**Option C (recommended shape — see §5) — hybrid: no entry in `ActorTakes`/`CameraTakes` (so
GenAnimTake is invisible to `BuildTakesMap`/`GetActiveTakeForPrim`/`DispatchEvaluations`/`SaveShot`),
but give the GenAnimTake authoring UI its own dedicated entry point that holds a bare
`TWeakObjectPtr<UTheatreGenAnimTake>` the same way `UTheatreWaypointEditorSubsystem::ActiveTake`
already does (`TheatreWaypointEditorSubsystem.h:97`), instead of trying to make it appear as a row in
`STimelineOutliner`'s per-prim take list at all.** This reuses the half of the WaypointTake precedent
that does not depend on shot-array storage (the overlay card / `BeginEditing` weak-pointer pattern)
and deliberately declines to reuse the half that does (`FindTakesForPrim`-backed `SListView`,
`Shot->ActorTakes`-walking selection resolution). D15/D16(9) already point this direction
independently: D15 (`51-brief-gen-anim-take.md` line 69) specifies "selecting the take opens a
viewport overlay card ... no live path preview" as the entire v1 interaction model, and D16(9) (line
70) says "Hide `/world/{scope}/takes` in the outliner" — i.e. the design has already decided
GenAnimTake is not meant to read as an ordinary per-prim take row in the first place, which removes
the pressure to make it fit `FindTakesForPrim`'s map at all.

### 5. Verdict

**Feasible-with-changes.** GenAnimTake cannot be kept out of `UTheatreShots` *and* participate in
today's enumeration (`FindTakesForPrim`/the `SListView` in `STimelineOutliner`) or scrub
(`DispatchEvaluations`) paths unchanged — both are hard-wired to the serialized `ActorTakes`/
`CameraTakes` arrays via `BuildTakesMap`'s derived maps. It *can* be kept out of the **serialized
package** (satisfying "out of the shot uasset" in the sense that matters for D2 — USD stays the
source of truth, nothing about GenAnimTake round-trips through the `.uasset` file) via a `Transient`
UPROPERTY rebuilt from USD every shot load (Option A), or via a fully separate registry (Option B).

**My proposal (labelled as mine, not a ruling): Option C** — never register GenAnimTake in
`ActorTakes`/`CameraTakes`, give it its own small transient holder (could be as light as a
`TMap<FGuid, TObjectPtr<UTheatreGenAnimTake>>` living on `UTheatreShots` as `Transient` purely so
something GC-roots it and so a shot-scoped "give me my GenAnimTakes" query exists, or could live one
level up as suggested in Option B — the choice between "transient member of UTheatreShots" and
"separate registry" is a two-way door and does not need to be resolved by this read), rebuilt from
the D17 per-character `..._genanim.usda` reference file on `OnShotLoad`, and build its own overlay-
card entry point modeled on `UTheatreWaypointEditorSubsystem` rather than trying to make it a
`STimelineOutliner` take-row. This sidesteps `SaveShot()`'s dirty-marking entirely (GenAnimTake
authoring never calls the shot's own save path), sidesteps the duplicate-shot risk in Option A
(nothing in the take arrays to accidentally share), and matches D15/D16(9)'s already-stated UX
(no outliner row, dedicated card). The cost is that `DispatchEvaluations`/scrub needs its own small
addition to also evaluate/preview an active GenAnimTake bake result — **except D8 already removes
that need**: the *baked, activated* result is a real `UTheatreAnimTake` in the ordinary arrays, so the
existing scrub path evaluates it with zero changes; only the *authoring-time* preview (dragging a
mark, per D15 "no live path preview... the path is drawn after the next navmesh solve") needs new
code, and that is a viewport/overlay concern, not a `DispatchEvaluations` concern.

**What I could not determine from source in this read:**
- The actual "duplicate shot" / copy-paste implementation (not present in the files opened for this
  task) — cannot confirm how a `Transient` GenAnimTake array would behave under it.
- The exact hook point of `UTheatreStatics::EnterShot` / where a GenAnimTake rebuild-from-USD step
  would actually be inserted (only its existence and effect are documented at
  `TheatreShots.cpp:65-70`; the function body itself was not opened).
- Whether a `UTheatreGenAnimTake` class exists yet at all (it does not appear in
  `Source/Theatre/**/TimelineObjects/`, matching the brief's own "phase 2" framing — this class is
  still to be written).
- The content of docs 52/53 (waypoint-take-for-GenAnimTake research and the doc-53 review) beyond
  what D15/D16 quote — out of scope for this read per the task's own framing, but they likely already
  contain a more specific UI answer than §4 derives independently.

---

## Part (c) — 72 Hz `RecordPathSpike` console block on the same L path

### What the code supports (file:line)

- `RecordPathSpike` (`Source/Theatre/Private/Blocking/TheatreGenAnimBakeSpike.cpp:1061-1158`),
  registered as the console command `Theatre.GenAnim.RecordPathSpike`
  (`:1160-1164`). Usage string (`:1071-1072`):
  `Theatre.GenAnim.RecordPathSpike seconds hz x0 y0 z0 x1 y1 z1 s1 [x2 y2 z2 s2 ...]`
  (`s_i` = cruise cm/s on the leg **into** point i).
- **Hz is a free runtime argument, not hardcoded**: `const float Hz = FCString::Atof(*Args[1]);`
  (`:1083`), `GRecord.Dt = 1.0f / FMath::Max(1.0f, Hz);` (`:1121`),
  `GRecord.NumSteps = FMath::Max(1, FMath::RoundToInt(Seconds * Hz));` (`:1122`). The same pattern
  (Hz as `Args[7]`) is used by the straight-line `Record`/`RecordSpike` command (`:1009-1010,1021-
  1022`). `FApp::SetFixedDeltaTime(GRecord.Dt)` / `FApp::SetUseFixedTimeStep(true)` (`:1129-1130`) is
  what actually pins the editor world's per-frame delta to exactly `1/Hz` seconds
  (`UEngine::UpdateTimeAndHandleMaxTickRate`, per the file's own header comment at `:668-674`,
  citing `UnrealEngine.cpp:3015` / `EditorEngine.cpp:1967` — not re-verified against engine source in
  this pass). **72 Hz is reachable with zero code changes** — it is a console argument, exactly like
  60 Hz was.
- **A/B determinism comparison is intrinsic to the command, not a second thing to run.** Every
  `RecordPathSpike` invocation always runs run A, then run B, then calls `Report(A, B, ...)`
  (`:771-772`, and the ticker-driven completion at `:969-981`), which logs the
  `DETERMINISM A vs B (seeded)` line (`:614-618`) — root delta and MOVING/STANDING max bone delta.
  D14 (`51-brief-gen-anim-take.md` line 68) narrows what must pass: *"two solves of the same input in
  one process must produce an identical root/capsule trajectory (held at ≤0.0001cm ...); bone deltas
  are not checked."* The acceptance criteria section (line 108) states the pass bar as **≤0.001cm**
  on the root trajectory — I am quoting both numbers as written (0.0001cm in D14's prose, 0.001cm in
  the acceptance criteria) rather than silently picking one; they disagree by 10x and that
  discrepancy is in the brief itself, not introduced here.
- Corner rounding is on by default and applies automatically to any interior ("via") point:
  `Theatre.Nav.Corner.Round` default `1` (`Source/Theatre/Private/Blocking/TheatreNavCornerRounding.cpp:7-10`),
  `Theatre.Nav.Corner.MinRadiusCm` default `50.0f` (`:12-15`); the driver's curvature/speed-cap term
  `Theatre.Nav.Corner.LatAccelCmS2` defaults `600.0f`
  (`Source/Theatre/Private/Components/TheatreNavDriverComponent.cpp:90-93`). None of these need to be
  set to reproduce the defaults — they are listed explicitly below anyway, per the "full block, no
  deltas" rule, so the run is self-contained regardless of what a prior console session left behind.
- `Theatre.Nav.DriverSpeedCmS` **must be `-1`** (its documented default,
  `TheatreNavDriverComponent.cpp:95-100`) — `RecordPath` itself warns if it is not:
  `TheatreGenAnimBakeSpike.cpp:1093-1098`, *"Theatre.Nav.DriverSpeedCmS = %.0f OVERRIDES every
  per-leg speed - set it to -1 for this spike."*
- `Theatre.Nav.AgentRadiusCm` / `Theatre.Nav.AgentHeightCm` have **no registered
  `TAutoConsoleVariable` anywhere in `Source/Theatre`** — they are read ad hoc via
  `IConsoleManager::Get().FindConsoleVariable(Name)` with the spike's own in-file fallbacks
  (`34.0f`/`180.0f`, `TheatreGenAnimBakeSpike.cpp:278-279`), and separately, the group drive
  (`TheatreNavGroup.cpp:1737-1744`) actively **refuses to run** unless both are `> 0`, telling the
  operator to "Set Theatre.Nav.AgentRadiusCm / AgentHeightCm ... " on the console first. I am
  including explicit `34` / `180` in the block below to match every value already used in this
  session's own spike runs (checkpoint line 46-47) — I did not re-derive these from a character
  asset and am not asserting they are "correct" for any particular Manny rig, only that they match
  precedent in this codebase.

### The L-path coordinates — resolved

The checkpoint and the doc-51 addenda give the **via and goal** points for "the clean 90° L" by name
and coordinate:
> *"clean 90° L (hero1_1 → via0 5454.6,347.6 → goal 5367.4,1343.8, navmesh-checked)"*
(`CHECKPOINT-2026-09-24-genanim-bake-spike.md:93-94`)

They do not give the `z` for `via0`/`goal` (only `x,y` pairs), nor `hero1_1`'s own `x0 y0 z0` (only the
mark's name). Both gaps are now closed:

- **`via0`/`goal` z = `-0.5`.** Every coordinate pair in these two documents that does carry a `z` is
  `-0.5` (flat ground plane), including the straight-line `RecordSpike` test in the same checkpoint
  (`:46-47`). This is an **inference from the ground plane being flat at that value everywhere else in
  these two documents**, not a value either source states outright for this specific L-path run — stated
  plainly rather than silently treated as given.
- **`hero1_1`'s `x0 y0 z0` = the live composed stage value**, read directly with pxr against production
  (this task's own Task-2(a) check, same session): `x0 y0 z0 = 4109.77 229.94 -0.5` (UE cm, stage actor
  at identity, composed world position of `hero1_1`'s SkelRoot/root joint at the shot's start time code
  — the slot's own Xform world position and the root joint's rest-pose world position coincide for this
  rig, since neither `manny` nor `Skeleton` carries a translation of its own below the slot). This is a
  read of the actual authored mark, not an inference.

No blocker remains here.

### The console block (72 Hz, same L path, full — no deltas)

**Before running:** restart the editor (clean process, no state left by a prior console session);
open sq02, enter shot sh001 in Shot mode; do **not** run Test A or a group drive this session (a
leftover proxy from either amplifies Chooser draws in the recorded run, per an earlier session's
finding); confirm no leftover `ATheatreCharacterProxy` actors remain in the level from a previous run
(check the outliner) before typing anything below; put the Output Log on a second monitor so it can be
read without alt-tabbing over the viewport; do not touch the keyboard/mouse in the editor viewport while
either run is in flight (`FApp::SetUseFixedTimeStep` pins the frame delta, not input latency — clicking
into the viewport is still a real, recordable disturbance to the run).

```
rem --- reset state that a prior session/spike may have left non-default ---
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
rem RESOLVED: TheatreNavDriverComponent.cpp:109-113 registers -1 as the CVar's own default;
rem GetEffectiveAccelerationCmS2 (:399-406) only honors the CVar when its value is > 0.0f, so 0 and -1
rem are BEHAVIOURALLY IDENTICAL (both fall through to the measured gait profile, then AccelerationCmS2).
rem The checkpoint's "set 0 first" instruction and the CVar's documented "-1" default are therefore
rem equivalent, not a real discrepancy - this block uses -1 (the registered default) and that is
rem sufficient regardless of what a Test A run may have left behind this session.

rem --- required agent extents (group-drive/spike shared; TheatreNavGroup.cpp:1737-1744 refuses to
rem run at all without these set >0; spike falls back to the same 34/180 if unset) ---
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180

rem --- corner rounding, explicit even though these are the defaults (full-block rule) ---
Theatre.Nav.Corner.Round 1
Theatre.Nav.Corner.MinRadiusCm 50
Theatre.Nav.Corner.LatAccelCmS2 600

rem --- abort any stale run from a previous command before starting a clean one (shared GRecord state,
rem confirmed at TheatreGenAnimBakeSpike.cpp:1065 - RecordPathSpike itself names this as the abort for
rem its own kind of run, not just for the straight-line RecordSpike) ---
Theatre.GenAnim.RecordSpike.Abort

rem --- the run itself: 15s @ 72 Hz, same L (hero1_1 -> via0 -> goal), 450 cm/s cruise on both legs
rem     (matching the "cap on @450" variant from the 60 Hz validation, checkpoint lines 92-95).
rem     x0 y0 z0 = hero1_1's own composed world position, read live with pxr this session (Task 2(a) of
rem     the same pass that produced this block); via0/goal are the checkpoint's own numbers verbatim,
rem     z=-0.5 inferred from every other z in these two source documents (see above) ---
rem     seconds hz  x0      y0     z0    x1(via0) y1     z1    s1   x2(goal) y2      z2    s2
Theatre.GenAnim.RecordPathSpike 15 72 4109.77 229.94 -0.5 5454.6 347.6 -0.5 450 5367.4 1343.8 -0.5 450

rem --- optional second run at the walk speed variant also validated at 60 Hz (checkpoint line 95) ---
Theatre.GenAnim.RecordPathSpike 15 72 4109.77 229.94 -0.5 5454.6 347.6 -0.5 150 5367.4 1343.8 -0.5 150
```

### Log lines to read (in the order they appear)

1. `=== RecordPathSpike BEGIN N authored points -> M driven, PPPPcm path, S world frames @ fixed
   0.013889s (T.TTs sim); FApp fixed step now 1 (was 0, 0.0000s) ===` (`:1132-1136`) — confirms `hz`
   actually landed as `dt = 1/72 = 0.013889...s` and that fixed time step was OFF before (a nonzero
   "was 1" here means a previous run did not clean up — re-run the Abort command above first).
2. `leg into 1: ...` / any `RoundCorners` log lines (`:1139-1145`) — confirms the corner got rounded
   (radius derived from the 450 or 150 cruise speed) rather than taken as a raw pivot.
3. `ground trace ignores N stage character component(s).` (`:1146-1147`) — must be `> 0` on a stage
   with any `/chr/` prims open, per the file's own header note (`:225-231`) about the run that
   *didn't* have this and got a false +180cm pop.
4. Per-second `t=%.2fs ABP:... HasMover=...` lines (`LogAbpState`, `:159-181`, emitted for run A only,
   `:882`) — `HasMover` must read `true` from very early (the 09-25 clean-run baseline hit this at
   t=0.02s per the checkpoint, line 87).
5. `[A] mesh=... anim=... moved %.1fcm of %.1fcm pose varied: ...` and the same for `[B]` (`:567-573`)
   — sanity that both runs actually walked the path (not a standing slide).
6. `[A] settled (speed < 0.5 cm/s for 30 frames) from t=...` / `[B] ...` (`:609-612`) — the settle
   threshold must fire (a "NEVER" here reproduces the still-open glide-never-finishes issue,
   checkpoint item 3, line 61-64 — not a 72 Hz-specific failure, but worth knowing it's still there).
7. **The pass/fail line**: `DETERMINISM A vs B (seeded): max root delta %.4fcm | MOVING (t<...) max
   bone delta ... | STANDING max bone delta ...` (`:614-618`). Only the **root delta** number is the
   actual gate: PASS is **≤0.001cm** (the brief's acceptance criterion, also the threshold doc 53 §12
   step 8 uses). D14's "≤0.0001cm" is not a second, stricter threshold — it is the *observed* 60 Hz
   baseline result, not an acceptance bar. A result that lands in `(0.0001cm, 0.001cm]` still **PASSES**
   but must be reported as **worse than the 60 Hz baseline**, not silently folded into "passed, same as
   before." Bone deltas remain diagnostic only (D14: Chooser randomness accepted as a source of bone-
   level, non-root variation).
8. `[A] frame delta: min ... max ..., off-dt frames 0 of N (dt 0.013889s)` and the same for `[B]`
   (`:766-769`) — **off-dt frames must be exactly 0 for both.** Nonzero means the fixed step did not
   actually reach the world this run (compiled out, clamped, or dilated) and invalidates every
   determinism number above, per the file's own warning text at `:769` ("NOT A FIXED-STEP RECORDING,
   determinism below is meaningless").
9. `=== recordpathspike END csv -> .../Saved/TheatreNav/recordpathspike-<timestamp>.csv ===`
   (adapted from `:658`, prefix set to `"recordpathspike"` at `:1116`) — the per-step CSV, for
   locating exactly where (if anywhere) A and B diverge, same columns as the straight-line spike
   (`:621-633`).

### Interaction with 24 fps sampling

`TheatreGenAnimBakeSpike.cpp` itself contains **no 24 fps subsampling logic today** — I grepped the
whole file for any `24`-based frame-rate or "sample every Nth step" logic and found none;
`RecordPathSpike`/`RecordSpike` only ever compare same-rate bone samples between two runs, they never
extract or write a 24 fps `SkelAnimation` track. So there is no file:line in this file describing
"samples every 3rd step" — that behavior belongs to the not-yet-written production baker (per the
brief's own phase-2 framing), not to this spike.

That said, the arithmetic the task is pointing at is real and worth stating plainly: the stage runs
at 24 fps (CLAUDE.md, "USD Stage Convention" — "Stage metadata defaults: ... 24 fps"), and D7
(`51-brief-gen-anim-take.md` line 62) requires the bake to be "sampled exactly on stage frames —
never the editor's wall clock." A future step that reduces a Hz-rate bake down to one authored
`SkelAnimation` key per stage frame needs `Hz` to be an **integer multiple of 24** for "take every
Nth sample" to land exactly on a stage-frame boundary with no remainder: at 72 Hz, `72 / 24 = 3`
exactly (sample every 3rd step); at 60 Hz, `60 / 24 = 2.5` — not an integer, so no fixed "every Nth
step" rule can hit every stage frame exactly. I believe — though this is my own inference from the
arithmetic and D16(11)'s wording, not something either source states outright — that this is why
D16(11) (`51-brief-gen-anim-take.md` line 70) ties the bake rate specifically to 72 Hz: *"Bake rate
72 Hz, after the spike re-validates determinism at 72 Hz."* If that inference is wrong (i.e. 72 Hz
was chosen for an unrelated reason), the practical takeaway is unchanged either way: **this spike's
own determinism check (§ pass/fail line above) does not exercise any 24 fps subsampling at all — it
compares raw per-step bone/root positions at whatever Hz you pass it — so a 72 Hz PASS here says
nothing about whether a later "every 3rd step → 24 fps track" extraction is correct.** That extraction
would need its own, separate verification once the production baker writes it (e.g.: bake at 72 Hz,
extract every 3rd sample, and confirm the extracted samples' timestamps land exactly on `1/24`-second
boundaries with zero remainder) — nothing in this codebase does that today, so there is nothing to
cite for it beyond this reasoning.

### Blockers, summarized

All four items below were open questions in the prior pass of this file. None remain blockers now:

1. **RESOLVED. `hero1_1`'s starting coordinates.** Not recorded in the checkpoint/doc-51 addenda, but
   now read live off the composed production stage with pxr (this pass's own Task 2(a)):
   `x0 y0 z0 = 4109.77 229.94 -0.5` (UE cm). The block above uses this value, not a placeholder.
2. **RESOLVED, not a real discrepancy. `Theatre.Nav.DriverAccelCmS2`.** The checkpoint's "set 0 first"
   and the CVar's documented `-1` default are **behaviourally identical**:
   `GetEffectiveAccelerationCmS2()` (`TheatreNavDriverComponent.cpp:399-406`) only applies the CVar when
   its value is `> 0.0f`; both `0` and `-1` fall through to the same measured-gait-profile/property path.
   The block uses `-1` (the CVar's own registered default, `:109-113`).
3. **RESOLVED. D14 (≤0.0001cm) vs. the acceptance criteria (≤0.001cm).** These are not competing
   thresholds: **≤0.001cm is the PASS bar** (the brief's acceptance criterion, also used by doc 53 §12
   step 8); D14's ≤0.0001cm is the *observed* 60 Hz baseline, not a second gate. A result in
   `(0.0001cm, 0.001cm]` passes but must be flagged as worse than the 60 Hz baseline, per the log-line
   note above.
4. **No code change is required to reach 72 Hz** — `hz` is a plain console argument on both
   `RecordSpike` and `RecordPathSpike` (`TheatreGenAnimBakeSpike.cpp:1083,1121-1122`), and both the
   argument order (`seconds hz x0 y0 z0 x1 y1 z1 s1 [...]`, `:1071-1072`) and the abort command
   (`Theatre.GenAnim.RecordSpike.Abort`, shared `GRecord` state, confirmed applicable to a
   `RecordPathSpike` run at `:1065`) were verified directly against source in this pass. Not a blocker;
   stated here for completeness.

The 24 fps subsampling caveat from the previous pass still stands and is **not** resolved by the above:
this spike's determinism check compares raw per-step samples at whatever Hz it is given and exercises no
24 fps extraction at all, so a 72 Hz PASS here says nothing about whether a later "every 3rd sample → 24
fps track" extraction (72 Hz being chosen because `72 / 24 = 3` exactly, unlike 60 Hz's `2.5`) is
correct. That remains a separate, not-yet-written verification for the production baker.
