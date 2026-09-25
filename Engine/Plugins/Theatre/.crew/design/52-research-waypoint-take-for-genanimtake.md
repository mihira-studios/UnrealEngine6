# Research: the existing Waypoint Take, for TheatreGenAnimTake

Researched 2026-09-25 against `TTR-561-Character-Animation`. Read-only pass over source; no code changed.
Cross-referenced against `.crew/design/51-brief-gen-anim-take.md` (D1–D13).

## Verdict on the lead's recollection, up front

- **"A window pops up when the take is selected"** — roughly right, but it is not a *window*. It is a
  floating Slate card (`STheatreWaypointPanel`) mounted as a **viewport overlay**, not a separate OS window,
  tab, or modal dialog. See Part A §2.
- **"Recently changed to a simple interp between points"** — **wrong, or at least not what's in source
  today.** The path is a **centripetal Catmull-Rom spline** (arc-length reparameterised per segment for
  constant travel speed), C¹ at every waypoint, with reflected phantom control points at both ends. That is
  a deliberately *non*-simple interpolation — see the doc comment at
  `Source/Theatre/Public/Animation/TheatreWaypointCurve.h:8-20`. I did not run `git log`/`git blame` (out of
  scope for this read-only pass and against the "no git unless asked" house rule), so I can't confirm or
  deny that a branch merge touched this file recently — only that whatever is live now is a spline, not a
  lerp. Flag this back to the lead rather than treat either version of his memory as settled.

## Part A — How the waypoint take works today

### 1. Where it lives

- **Module split**: the take/section data model lives in `Theatre` (core module); the interactive
  authoring UI is a **separate, dedicated module**, `TheatreWaypointEditor`
  (`Source/TheatreWaypointEditor/`), registered in `Theatre.uplugin:55`.
  - **CLAUDE.md gap**: `TheatreWaypointEditor` is not in CLAUDE.md's "Ten C++ modules" table at all — the
    plugin actually ships **eleven** editor-loaded modules. Worth fixing when this doc lands, independent
    of GenAnimTake.
- **Take class**: `UTheatreWaypointTake : public UTheatreTakeBase`
  (`Source/Theatre/Public/TimelineObjects/TheatreWaypointTake.h:21`,
  `Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp`). Registered in the shared enum
  `ETheatreTakeType` alongside `AnimationTake`, `CameraControllerTake`, `CameraVCamTake`
  (`Source/Theatre/Public/TimelineObjects/TheatreTakeBase.h:20-26`) — there is **no factory/registry
  pattern**; each take type is its own `UTheatreTakeBase` subclass, and callers `NewObject`/`CreateTakeOfType`
  against the concrete class directly (see §1 creation menu below). A new take type (GenAnimTake) is added
  the same way: a new `ETheatreTakeType` enum value + a new subclass, no central registration table to update.
- **Section struct**: `FTheatreWaypointSection : public FTheatreTransformSectionBase : public FTheatreSectionBase`
  (`Source/Theatre/Public/TimelineObjects/TheatreSection.h:167-189`), held as
  `TArray<TInstancedStruct<FTheatreWaypointSection>> Sections` on the take
  (`TheatreWaypointTake.h:29-30`). `FTheatreSectionBase` carries a stable `FGuid SectionId`
  (`TheatreSection.h:23-24`), used to re-resolve a section safely instead of caching a raw `FStructView`
  into a reallocatable array.
- **Per-waypoint data**: `FTheatreWaypoint` (`TheatreSection.h:148-163`) — `Location`, `TravelTimeToNext`,
  `WaitTime`. No mark-kind (stop vs pass-through), no per-waypoint facing/hold/turn, no gait/speed override.
  Facing is a **per-section**, not per-waypoint, setting: `bAutoOrient` + `RotationOffset` on
  `FTheatreWaypointSection` (`TheatreSection.h:179-185`).
- **Registration alongside other take types**: the prim right-click menu in `STimelineOutliner`
  (`Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp:203-222`) adds a "Waypoint" entry
  (non-camera prims only) next to "Animation", each calling `CreateTakeOfType(Prim, <Class>::StaticClass())`.
  Camera prims get a different menu (Controller / VCam / Animation) in the branch above it
  (same file, ~155-195). This confirms: **take-type choice is a flat menu of hard-coded entries per prim
  kind**, not data-driven.
- **Icon**: `Theatre.Icons.WaypointTake` registered in
  `Source/TheatreSlateStyle/Private/FTheatreAppStyle.cpp:198`. It is also reused (undocumented, "placeholder
  icon — see report") as the Shot-Design-mode icon on the Set/Shot Design toggle switch,
  `Source/TheatreEditor/Private/TheatreEditor.cpp:1798` — cosmetic reuse, not semantically about waypoints.

### 2. Selection → window flow

- **Owner**: `UTheatreWaypointEditorSubsystem : public UEditorSubsystem`
  (`Source/TheatreWaypointEditor/Public/TheatreWaypointEditorSubsystem.h:24`). Its own doc comment states
  the contract precisely: *"Selecting a waypoint section brings up the floating panel, spawns a draggable
  handle per waypoint, and draws the curve preview; deselecting tears all three down. Nothing here
  persists: the take's waypoint array is the only durable state."* (lines 16-22).
- **Trigger**: `UTheatreTimeline::OnSectionSelectionChanged` (bound in `Initialize`,
  `TheatreWaypointEditorSubsystem.cpp:196-198`) fires `HandleSectionSelectionChanged`
  (`.cpp:400-432`), which walks the current shot's `ActorTakes`, casts each to
  `UTheatreWaypointTake`, and matches the selected `FStructView` against `GetSectionIndex()`
  (`TheatreWaypointTake.cpp:143-154`, pointer-equality on struct memory). First match wins → `BeginEditing`;
  no match → `EndEditing`. **This is genuinely a "selection of a *section*", not directly "selection of a
  take"** — a take can have several sections (though `AddSection` always creates exactly one right now,
  spanning the whole shot, `TheatreWaypointTake.cpp:60-86` + `ApplyShotSpan`, `.cpp:542-556`).
- **The "window"**: `STheatreWaypointPanel`, a `SCompoundWidget`
  (`Source/TheatreWaypointEditor/Private/Widgets/STheatreWaypointPanel.h/.cpp`), mounted via
  `ITheatreViewportService::AddViewportOverlay` inside `MountPanel()`
  (`TheatreWaypointEditorSubsystem.cpp:684-718`) — **a viewport overlay card (bottom-right, self
  hit-test-invisible box), not a separate window, dockable tab, or modal dialog.** It is torn down by
  `RemoveViewportOverlay` in `UnmountPanel()` (`.cpp:720-732`), called from `EndEditing()`
  (`.cpp:466-509`), which fires on deselection, on the take being removed
  (`OnTakeRemoved` delegate, `TheatreWaypointTake.h:158`), or on a different shot loading
  (`HandleShotLoaded`, `.cpp:346-356`). Not modal — the 3D viewport, gizmos and other panels stay live and
  interactive underneath it.
- **What else the same selection spawns**: one `ATheatreWaypointHandle` actor per waypoint
  (`RebuildHandles`, `.cpp:581-613`) and a `UTheatreWaypointPathComponent` on a throwaway preview actor
  drawing the polyline (`RefreshPreview`, `.cpp:535-579`). Both are destroyed in `EndEditing`.

### 3. Waypoint authoring UX

- **Placement**: a toggle button ("Add Waypoints") in the panel arms `bPlacementArmed`
  (`STheatreWaypointPanel.cpp:448-454` → `UTheatreWaypointEditorSubsystem::SetPlacementArmed`,
  `.cpp:629-660`). While armed, an `IInputProcessor`
  (`FTheatreWaypointPlacementInput`, defined inline in `TheatreWaypointEditorSubsystem.cpp:45-179`) is
  registered with `UTheatreInputSubsystem` and intercepts left-clicks **over the 3D viewport specifically**
  (checked by widget-type at the deepest hit, not just "inside the viewport bounds" — this matters because
  in the standalone shell every panel is mounted *inside* the viewport widget,
  `IsCursorOverViewport`, `.cpp:111-126`). A click deprojects to world space
  (`ResolveWorldLocation`, `.cpp:129-176`, branching on the standalone shell's
  `ITheatreViewportService` vs. stock-editor `SLevelViewport` deprojection) and calls
  `PlaceWaypointAt` → `Take->AddWaypoint(...)` (`.cpp:662-670`). Escape disarms placement
  (`HandleKeyDownEvent`, `.cpp:85-100`).
- **Editing existing waypoints — two surfaces, same data**:
  - **In the viewport**: each `ATheatreWaypointHandle` is a real, selectable, transient actor with a
    sphere marker (`TheatreWaypointHandle.h/.cpp`) that you drag with the ordinary editor gizmo.
    `PostEditMove` (stock editor) or a listened `FCoreUObjectDelegates::OnObjectPropertyChanged` (standalone
    shell, whose ITF gizmo never calls `PostEditMove` — the subsystem explicitly documents this host
    difference, `TheatreWaypointEditorSubsystem.h:56-64`) both funnel into
    `Handle->CommitLocation(bFinished)` → `Take->SetWaypointLocation(...)`
    (`TheatreWaypointHandle.cpp:50-68`). Rebuilding handles on every edit would destroy the actor mid-drag,
    so handles are only rebuilt when the **count** changes (`HandleWaypointsChanged`, `.cpp:511-533`).
  - **In the panel**: one row per waypoint (`BuildRow`, `STheatreWaypointPanel.cpp:311-420`) — index,
    travel-time-to-next (disabled on the last waypoint — nothing to travel to), wait-time, delete button.
    A separate "Face Path" toggle + a 3-axis (pitch/yaw/roll) offset row apply to the whole **section**, not
    a single waypoint (`BuildOffsetBox`, `.cpp:247-309`), and the offset row is greyed out unless auto-orient
    is on (`IsAutoOrientEnabled`, `.cpp:235-245`).
  - Both surfaces read the take back on every paint/tick rather than caching, so a value changed in one
    place is immediately consistent in the other (explicit design comment, `.cpp:313-314`).
- **Per-waypoint params, confirmed exhaustive**: `Location`, `TravelTimeToNext`, `WaitTime`. That's it — no
  hold-vs-turn distinction, no per-waypoint gait/speed, no mark "kind".
- **Preview of orientation**: `ATheatreWaypointGhost` — a translucent copy of the driven prim's own mesh
  components (`BuildFrom`, `TheatreWaypointGhost.cpp:44-121`), shown when **exactly one** handle is selected
  (`HandleEditorSelectionChanged`, `TheatreWaypointEditorSubsystem.cpp:216-252`), posed with the path-facing
  rotation the take would actually apply at that waypoint (`SampleRotationAtWaypoint`,
  `TheatreWaypointTake.cpp:533-540`) so the preview can never disagree with playback. This is **not** a
  ghost of another take — see §6.

### 4. Data model & persistence

- **Storage**: waypoints, timings, and section auto-orient/offset live entirely inside the
  `UTheatreWaypointTake` UObject (via `TInstancedStruct<FTheatreWaypointSection>`), which itself lives
  inside `UTheatreShots::ActorTakes` — i.e., **in the shot's uasset, not USD.** The take's own header is
  explicit about this: *"The waypoints and the curve through them are authoring data and never reach USD."*
  (`TheatreWaypointTake.h:14-19`).
- **Save path**: authoring calls `MarkWaypointsDirty()` (`.cpp:346-368`) — `Shot->Modify()` +
  `MarkPackageDirty()` only, **no disk write per edit**. The comment on `SaveWaypoints()`
  (`TheatreWaypointTake.h:86-94`) explains why: `UTheatreShots::SaveShot` → `SavePackages` stalls and pops a
  save dialog, "once per waypoint nudge that is unusable." The actual flush happens exactly once, in
  `UTheatreWaypointEditorSubsystem::EndEditing()` (`.cpp:466-477`), i.e. on deselection — not per-drag,
  not per-panel-edit.
- **Undo/redo**: `GetParentShot()->Modify()` is called before most mutations (e.g.
  `InsertWaypoint`/`RemoveWaypoint`/`SetWaypointTiming`, `TheatreWaypointTake.cpp:209-296`) — standard
  `UObject::Modify()` transaction support, **not** an explicit `FScopedTransaction` wrapping a whole
  gesture. I did not find an `FScopedTransaction` anywhere in this module; a drag is many small `Modify()`
  calls (once per tick via `PostEditMove`/`CommitLocation`), which the stock editor's own transaction
  buffering already coalesces into one undo step per drag, but the shell's ITF gizmo path (fires on drag
  *end* only, one `CommitLocation(true)`) gets a single `Modify()` per edit regardless.
- **Section span vs. waypoint times**: a waypoint section is deliberately **not** sized to the authored
  path duration. `ApplyShotSpan()` (`.cpp:542-556`) always stretches the section to the whole shot; the
  curve clamps outside its own duration so the prim holds at the last waypoint for the remainder. Waypoint
  times (`TravelTimeToNext`, `WaitTime`) are **plain seconds**, converted against
  `GetTimelineFrameRate()` (`.cpp:42-47`, falls back to 24fps) wherever a frame number is needed.
- **What DOES reach USD**: only the **baked, recorded transforms**, and only while the take is "dirty"
  (see §5). The recording is written via `UTheatreStatics::SaveAnimationForPrim(...)`
  (`.cpp:799-801`) into a **versioned take file** in the shot's layout layer, tracked per-take in
  `AuthoredTakePaths` (`.h:196-209`) so a later re-record can evict every stale sublayer it produced, not
  just the last one (`RemoveAnimationPayload`/`EvictTakeSublayer`, `.cpp:964-1008`, calling the Python
  atomic `remove_camera_take_sublayer` — camera-named but generic).
- **Dead code found**: `UTheatreWaypointTake::WriteToUsd(pxr::UsdPrim&)`
  (`TheatreWaypointTake.cpp:1020-1087`) is a fully-implemented `pxr::UsdGeomXformable`/`UsdSkelAnimation`
  writer (translate/rotate ops, bone joints/translations/rotations/scales) but **`grep` across the whole
  `Source/` tree finds no caller anywhere** except the pure-virtual declaration in `TheatreTakeBase.h:181`
  and the override declaration in the header. It is superseded by the `FWaypointCaptureWorker` →
  `SaveAnimationForPrim` path and is dead. Do not treat it as documentation of the real USD write path.

### 5. Playback / evaluation

- **Two mutually-exclusive modes, gated by `NeedsRecapture()`** (`.cpp:370-375`, `= bWaypointsDirtySinceBake
  || GetTakeFilePath().IsEmpty()`):
  - **Dirty (recording) window**: `Evaluate(FFrameNumber)` (`.cpp:590-635`) drives the resolved target
    actor directly (`ResolveTargetActor()`, `.cpp:581-588`, via
    `AUsdStageActor::GetGeneratedComponent(ParentPrimPath)` — explicitly documented to possibly resolve to
    a *collapsed parent's* actor, not this prim's own) by sampling the spline
    (`SampleCurveAtFrame`/`SampleRotationAtFrame`). Simultaneously, `FWaypointCaptureWorker`
    (`.cpp:645-731`, constructed in `HandlePlaybackStateChanged` on `Playing`,
    `.cpp:885-936`) subscribes to `UTheatreTimeline::OnTheatreTimeChanged` and **samples the same curve**
    (not the actor, to avoid an evaluation-order race — explicit comment, `.cpp:637-644`) into
    `RecordedData`. On stop/destruction it writes the recording out (`WriteOut()`, `.cpp:733-827`).
  - **Baked (clean) mode**: `Evaluate()` returns immediately — "the baked take drives the prim, exactly
    like every other take type" (`.cpp:592-597`) — playback is USD-only from here; no per-frame C++
    evaluation, no recording.
- **What it drives**: an `AActor` resolved from the USD-generated component for the take's `ParentPrimPath`
  — i.e. this take type animates **any** xform prim (props, non-Manny actors), not specifically a
  character/skeleton. The recorded data is location+rotation only (`FTransformInfo`), no bone data is ever
  populated by the capture worker (the `BoneTransforms` map on `FTheatreWaypointSection` exists in the
  struct, `TheatreSection.h:175`, and `WriteToUsd`'s dead code writes it, but nothing live ever fills it).
- **Frame-rate coupling**: the timeline's own tick (`UTheatreTimeline::Tick`,
  `Source/Theatre/Private/Systems/TheatreTimeline.cpp:56-83`) already runs a **fixed-step accumulator**:
  real `DeltaTime` accumulates and `CurrentFrame` advances in exact `1/TargetFrameRate` increments (a
  `while` loop can process 0, 1, or several frames per real editor tick), and `OnTheatreTimeChanged` fires
  once per advanced frame. This means the waypoint take's frame *numbering* during a live recording is
  already decoupled from wall-clock jitter — but the **world tick itself** (physics, actor movement, the
  ABP) still runs on the real, variable `DeltaTime` underneath that accumulator; nothing here forces
  `FApp::SetFixedDeltaTime`/`SetUseFixedTimeStep` the way `Theatre.GenAnim.RecordSpike` does (per doc 51's
  addendum). Relevant precedent, not a solution: this pattern gives frame-locked *sampling*, not a
  frame-locked *simulation*.
- **No re-simulation at scrub time in baked mode** — matches D6's "bake, don't re-simulate" instinct, but
  only incidentally: the reason baked mode doesn't re-simulate is that USD is *already* driving the prim by
  then, not that a deliberate bake pipeline was built. There's no separate "solve" step distinguishable from
  "record a live play-through."

### 6. Viewport visualisation

- **Path line + waypoint markers**: `UTheatreWaypointPathComponent`, a real `UPrimitiveComponent` with a
  custom `FPrimitiveSceneProxy` (`TheatreWaypointPathComponent.cpp:20-102`) — deliberately **not** a
  component visualizer, because the standalone Theatre shell's viewport client never invokes the stock
  editor's visualizer-drawing path (explicit comment, `TheatreWaypointPathComponent.h:9-15`). Draws the
  dense spline polyline as line segments plus a 3-axis cross at each waypoint. Depth-priority `SDPG_Foreground`
  so it reads through set geometry.
- **Orientation preview**: the `ATheatreWaypointGhost` described in §3 — a single, real-mesh translucent
  stand-in, shown for the one currently-selected waypoint handle only.
- **Ghosting of *other* takes**: **does not exist.** Everything in this module scopes to the single
  currently-*edited* section (`ActiveTake`/`ActiveSectionIndex`, singular fields on the subsystem,
  `TheatreWaypointEditorSubsystem.h:97-98`). There is no code path that draws another take's path, marks, or
  arrival times while a different one is being edited. Doc 51's "ghosted read-only other takes" requirement
  is **new work**, not an extension of an existing ghosting mechanism — despite the name collision with
  `ATheatreWaypointGhost`, that class ghosts a *mesh pose*, not a *sibling take*.

### 7. Reusable vs. conflicting, at a glance

| Piece | Reusable as-is? | Notes |
|---|---|---|
| Take-type registration (`ETheatreTakeType` + subclass + context-menu entry) | **Yes**, pattern only | No registry to touch; add an enum value + a menu entry, same as every other type. |
| Selection→overlay-panel flow (`UEditorSubsystem` + `OnSectionSelectionChanged` + `ITheatreViewportService::AddViewportOverlay`) | **Yes**, pattern | This *is* what "a window pops up on selection" should mean for GenAnimTake too — an overlay card, not a real window. |
| `FTheatreWaypointCurve` (Catmull-Rom, arc-length-parameterised) | **Partially** | Good for a *pass-through* mark's rounded routing in spirit, but D13 needs exact stops + split legs + corner radius derived from speed/turn-radius (v ≤ √(a·r)), which this curve does not do — it has no concept of "stop mark" at all, and no gait. |
| `UTheatreWaypointPathComponent` (custom scene-proxy path draw) | **Yes** | Same need: draw a polyline + markers in both hosts (shell + stock editor). Extend for arrival-time labels and rounded-corner rendering. |
| `ATheatreWaypointHandle` (transient, gizmo-draggable, value-array-backed actor) | **Yes, as UX pattern** | Good precedent for authoring marks by dragging in-viewport while keeping USD/uasset as the source of truth, provided it's re-plumbed to write USD instead of a uasset field. |
| `ATheatreWaypointGhost` (mesh-accurate orientation preview) | **Maybe, different job** | Built for "preview a static pose at a selected point", not "ghost a whole other take's baked path". Different enough to treat as a new component, reusing only the mesh-copy technique. |
| Data model (`FTheatreWaypoint`, per-section auto-orient) | **No** | No mark kind, no per-waypoint hold/turn/gait, facing is per-section not per-mark. `FTheatreNavAction`/`ATheatreNavMark` (a *different*, non-UI, console-driven system for the group drive) is a closer structural match for hold/turn/facing semantics than this is. |
| Dirty/bake state machine (`bWaypointsDirtySinceBake`, `NeedsRecapture`) | **Conceptually yes, mechanically no** | The stale-flag idea is right (doc 51 wants exactly this: "an edited take shows stale until re-recorded"), but the mechanism (drive the actor live + record whatever comes out) is the opposite of D6/D7 (solve once, bake at a fixed step, never re-simulate at scrub time). |
| Persistence (uasset-only marks, USD-only baked samples) | **No — direct conflict with D2** | This is the core architectural mismatch. See Part B. |
| Eviction of stale sublayers (`AuthoredTakePaths` + `remove_camera_take_sublayer`) | **Yes** | Exactly the "re-record supersedes, don't stack" problem GenAnimTake also has. |

---

## Part B — GenAnimTake on similar lines (PROPOSAL)

Everything below is **my proposal**, not a lead ruling. Nothing here is quoted from the lead except where
doc 51 itself already quotes him verbatim (D11, D13) — I have not invented any new attributed quotes.

### B1. Take registration

- Add `ETheatreTakeType::GenAnimTake` next to the existing four
  (`TheatreTakeBase.h:20-26`). Add `UTheatreGenAnimTake : public UTheatreTakeBase` in `Theatre` (core
  module), mirroring `UTheatreWaypointTake`'s shape (`GetNumSections`/`AddSection`/`GetSection(Mutable)`/
  `Evaluate`/`BakeTake`/icon getters).
  - **Conflict with D2**: `UTheatreTakeBase`'s existing contract (`ParentPrimPath`, `TakeFilePath`,
    `bIsBaked`, and every subclass's own `UPROPERTY` section array) is a **UObject-owns-the-data** design.
    D2 wants the opposite: USD owns marks/take-identity/params/stale-hash, and the take UObject is a
    *rebuilt projection*. Proposal: **do not add a new `TArray<TInstancedStruct<FSection>>` UPROPERTY to
    the new take at all.** Instead, `UTheatreGenAnimTake` holds only transient/cache state (a
    `TWeakObjectPtr`-safe read cache rebuilt from a `theatre_dispatch` query on load/on USD-notice), and
    every mutator (`AddMark`, `SetMarkTiming`, ...) round-trips through Python atomics that author the
    `edits` layer directly — no `Shot->Modify()`/`MarkPackageDirty()` step for mark data at all (there is
    nothing left in the uasset to mark dirty). This is the single biggest structural change from the
    waypoint take and should be flagged to the architect explicitly, since `UTheatreTakeBase` was written
    assuming per-type authoring data lives on the UObject.
- Register in the same context menu as `UTheatreWaypointTake`
  (`STimelineOutliner.cpp:203-222`), scoped to **Manny-only prims** per doc 51's v1 constraint — needs a
  runtime check (e.g. read `theatre:skelRootSuffix` or the resolved skeleton asset) rather than the current
  flat camera-vs-non-camera branch; this is new logic, not reuse.
- Icon: register a new `Theatre.Icons.GenAnimTake` brush (`FTheatreAppStyle.cpp`) — do **not** reuse
  `Theatre.Icons.WaypointTake` (already double-booked as the Shot Design mode icon,
  `TheatreEditor.cpp:1798`, itself flagged "placeholder — see report"; a third meaning on top of two
  existing ones is asking for the wrong icon to show up somewhere).

### B2. Selection → editor-window flow

- **Reuse the subsystem pattern wholesale**: a new `UTheatreGenAnimEditorSubsystem : public UEditorSubsystem`
  (probably its own module, `TheatreGenAnimEditor`, mirroring `TheatreWaypointEditor`'s existing
  module boundary — Slate/actor-authoring code kept out of `Theatre` core, matching the plugin's own
  module-boundary convention) binds `UTheatreTimeline::OnSectionSelectionChanged`, mounts/unmounts a
  viewport-overlay panel via `ITheatreViewportService::AddViewportOverlay`, exactly like
  `TheatreWaypointEditorSubsystem::MountPanel/UnmountPanel`. This satisfies doc 51's "a small marks panel
  opens" / "deselects → panel closes" scenario with a proven mechanism.
- **Conflict**: `HandleSectionSelectionChanged`'s match loop
  (`TheatreWaypointEditorSubsystem.cpp:410-428`) walks `Shot->ActorTakes` and pointer-matches
  `FStructView` memory against each take's own array. If GenAnimTake sections are **not** stored as
  UPROPERTY array elements (per B1's USD-source-of-truth stance), that memory-identity match has nothing to
  match against. Proposal: key selection resolution by the **stable mark/section GUID already read back
  from USD**, not by struct-memory pointer equality — closer to how `GetSectionIndexById(FGuid)`
  already works on `UTheatreWaypointTake` (`TheatreWaypointTake.h:47`) than to the pointer-based
  `GetSectionIndex(FStructView)`.
- **On BeginEditing**: instead of "rebuild handles from the UObject array" (`RebuildHandles`,
  `TheatreWaypointEditorSubsystem.cpp:581-613`), the new subsystem should **read marks from USD** via
  `theatre_dispatch` (a `querylib` read, e.g. a `list_gen_anim_marks`-shaped call) and build handles/panel
  rows from that response. Every mutation (drag, panel edit) calls a `theatre_dispatch` write atomic
  immediately — no `MarkWaypointsDirty()`-then-flush-on-deselect batching, because there is no uasset dirty
  flag to batch against. This does trade away the "one flush on deselect, no stall per nudge" benefit the
  waypoint take earned deliberately (`TheatreWaypointTake.h:86-94`); the fix used elsewhere in this codebase
  for exactly this stall (per-atomic `Sdf.Layer` opens with no save,
  CLAUDE.md's "Sdf's layer registry holds only WEAK references" section) is directly applicable: author into
  the pinned `edits` layer via `create_or_open_layer`-family no-save atomics per keystroke/drag-tick, and
  **save once** on the same "editing session ends" boundary the waypoint take already uses
  (deselect / take-removed / shot-changed) — same trigger, different plumbing underneath.

### B3. Mark authoring UX

- **Reuse**: the click-to-place `IInputProcessor` pattern (`FTheatreWaypointPlacementInput`) for adding
  marks in the viewport; the drag-handle-actor pattern (`ATheatreWaypointHandle`) for repositioning; the
  panel-row-per-item pattern (`STheatreWaypointPanel::BuildRow`) for a marks list.
- **Extend, materially**:
  - **Mark kind (D13)**: a per-mark enum, **Pass-through vs. Stop**, closer to
    `ATheatreNavMark::ETheatreNavMarkRole` (`TheatreNavMark.h:40-58`, which already distinguishes
    Start/Goal/Via) than to anything in the waypoint take, which has no kind concept at all. Consider
    literally reusing `FTheatreNavAction` (`TheatreNavAction.h:64-112`) — it already has `HoldSeconds`,
    `Facing` (`KeepTravelDirection`/`UseMarkArrow`/`RelativeDelta`), `TurnDeltaDeg`, and an `IsNoOp()` that
    D13 explicitly says stop-vs-pass-through should share ("Same stop/no-op definition as the group drive's
    pump (`IsNoOp`)"). That struct is already USD-agnostic value data, not tied to `ATheatreNavMark`'s
    actor — a strong reuse candidate for the "hold/turn" part of a GenAnimTake mark.
  - **Leg time (D3)**: unlike `TravelTimeToNext` (authored *on* the waypoint, applying to the *next* leg —
    already exactly D3's "leg time counts from departure of the previous mark" shape, so this part
    transfers directly), the panel must additionally show the **running absolute arrival time**, display-only
    (D3) — the current panel shows only the per-waypoint field, never a computed running total; new UI.
  - **Gait override (D5)**: no analogue exists anywhere in the waypoint take. New per-mark field, applying
    to the leg *into* that mark.
  - **Per-leg time from *previous mark's departure*, not previous mark's arrival**: confirm the solver/panel
    distinguish "hold ends, THEN the leg timer starts" — `FTheatreWaypointCurve::Build` already does this
    correctly in spirit (`Cursor += TravelTime + NextWait`, `TheatreWaypointCurve.cpp:44`), i.e. wait-then-travel
    ordering is a good precedent to copy, just re-solved (see B5) instead of spline-interpolated.
- **Facing UI**: the waypoint panel's per-section "Face Path" toggle + XYZ offset boxes
  (`STheatreWaypointPanel.cpp:69-128`) has no GenAnimTake equivalent need — a walking character's facing is
  derived from the solve (heading into the next leg), not an authored constant offset on a whole section.
  Drop this UI surface rather than port it.

### B4. Viewport visualisation

- **Reuse `UTheatreWaypointPathComponent` directly** for line + marker drawing (it's host-agnostic and
  already solves the "shell has no component-visualizer path" problem, `TheatreWaypointPathComponent.h:9-15`).
  Extend it (or add a sibling proxy) for:
  - **Rounded corners at pass-through marks** (D13) — the existing spline already *looks* rounded because
    it's a Catmull-Rom curve, but that's not the same thing as D13's speed-derived corner radius; the drawn
    geometry should come from the **solved** path (post gait/turn-radius solve), not from a generic spline
    fit through the raw mark locations. Do not reuse `FTheatreWaypointCurve` for this — its interpolation
    has no speed or turn-radius awareness (confirmed empirically by doc 51's own addenda: the *nav group
    drive's* separate `FollowPathSegment` turned out to have zero-radius corners regardless of speed cap, a
    different code path from this curve, but the lesson — "rounding must be geometric, driven by radius, not
    an artifact of whatever curve fit happens to look smooth" — applies here too).
  - **Arrival-time labels per mark** — no precedent in the waypoint-take code; new draw work (likely a
    `FCanvasTextItem`/`TextRenderComponent`-style label per knot, or Slate widgets in screen-space projected
    from world marks).
  - **Ghosted other takes, toggleable** — genuinely new, per §6 of Part A. Proposal: a second, always-present
    (not tied to any one take's edit session) component/subsystem that, for every `UTheatreGenAnimTake` in
    the current shot **other than** the one currently being edited, draws its already-baked path +
    marks + per-mark arrival time in a dimmed/ghost material, and a single visibility toggle (doc 51's "a
    toggle hides ghosts"). This should probably live at the shot/timeline level (e.g. driven by
    `UTheatreTimeline`'s own take list), not inside the per-take editor subsystem, since it needs visibility
    into every take simultaneously and must keep drawing while a *different* take is the one being edited.
- **Proximity warning (D10)**: rendering "A and B within 30cm at 2.4s" needs the ghost renderer to compare
  baked sample sets across takes at matching authored times — new computation, no existing analogue.

### B5. Data flow: USD marks → projection → solve → bake → SkelAnimation

This is where the two systems diverge most sharply, and where I'd push back hardest on any temptation to
reuse the waypoint take's *evaluation* code:

- **Marks in USD, not the uasset (D2)** — direct replacement of §4's uasset-only storage. Concretely: no
  `FTheatreWaypoint`-style array on the take UObject; author into the shot's `edits` layer via new
  `primlib`/`stagelib` atomics (schema TBD — flagged as the one-way door in doc 51, architect's call).
- **Take UObject as a rebuilt projection** — the take's in-memory `Sections`-equivalent cache should be
  rebuilt from a USD read on load and on relevant USD notices, mirroring how
  `TheatreUsdOutlinerViewModels` already treats USD notices as the sole source of structural truth for the
  outliner (CLAUDE.md's "Outliner panels never touch USD directly" section) — that pattern, not the
  waypoint take's uasset-owns-it pattern, is the closer precedent inside this codebase for D2's intent.
- **No live "record while scrubbing/playing" step** — replace `FWaypointCaptureWorker`'s
  drive-the-actor-and-capture-whatever-happens design entirely. GenAnimTake's Record button should: (1)
  solve the whole path/gait plan for one leg-set (independent per character, D11) at a fixed step
  (D7 — this is exactly what `Theatre.GenAnim.RecordSpike` (per doc 51's addenda, in
  `Source/Theatre/Private/Blocking/TheatreGenAnimBakeSpike.cpp`, currently uncommitted/dirty per the repo's
  git status) already spikes: world-ticked fixed-dt stepping of the proxy + ABP, not the timeline's
  wall-clock accumulator described in Part A §5), (2) capture bone transforms per frame, (3) write via the
  existing `SaveAnimationForPrim`/`save_animation` → `load_skel_anim_to_layer` machinery (D8 — this part
  **is** directly reusable, both from the waypoint take's own capture-to-`save_animation` plumbing and from
  the camera-take equivalent). The waypoint take's `Evaluate()`-drives-actor-during-record-window design
  (`TheatreWaypointTake.cpp:590-635`) should **not** be copied — it exists because the waypoint take has no
  separate solve step at all (the spline *is* the plan and the playback both), which is precisely the
  "re-simulate at evaluation time" shape D6 rejects.
- **Staleness (doc 51: "an edited take shows stale until re-recorded")** — same *concept* as
  `bWaypointsDirtySinceBake`/`NeedsRecapture()`, but D2 wants the stale hash **in USD**, not a
  `UPROPERTY(bool)` on the take UObject. Proposal: a `theatre:genAnimStaleHash` (or similar)
  custom attr on the take's USD prim, compared against a hash of the current mark set at load/read time;
  the take UObject exposes a derived `bool IsStale()` computed from that comparison, not a persisted flag of
  its own.
- **Per-character independence (D11)** — reuse nothing from the waypoint take here; it never had a
  multi-character coupling problem to avoid (each waypoint take always drove exactly one prim). The
  precedent to avoid coupling instead lives in the **group drive** code
  (`Source/Theatre/Private/Blocking/TheatreNavGroup.cpp`) — explicitly, per D11(b), the group drive's
  arrive-together pacing "must not run in the baker."

### B6. Record / stale workflow

- Reuse: versioned-take-file + eviction-of-every-prior-file pattern
  (`AuthoredTakePaths`/`RemoveAnimationPayload`/`EvictTakeSublayer`, `TheatreWaypointTake.cpp:964-1008`) —
  GenAnimTake will have exactly the same "re-record supersedes, don't stack sublayers" problem, and this
  mechanism (calling the generic, camera-misnamed `remove_camera_take_sublayer` atomic) already solves it
  for the layout layer. It should work unmodified for GenAnimTake's baked `SkelAnimation` sublayers too,
  since D8 hands off to the same `TheatreAnimTake`-consumed artifact shape.
- New: doc 51's "Record" button and "re-record" affordance have no direct UI precedent in the waypoint
  take (which starts recording automatically on Play, `HandlePlaybackStateChanged`,
  `TheatreWaypointTake.cpp:885-936` — there is no separate "Record" action, playing IS recording while
  dirty). GenAnimTake's UX is explicitly a distinct button, decoupled from ordinary timeline playback
  (doc 51 goals: "Presses Record → fixed-step bake → scrubbable result"), so this is new panel/subsystem
  wiring, not a port.

### Conflicts with doc 51, listed explicitly

| Doc 51 decision | Waypoint-take reality | My resolution |
|---|---|---|
| D2 — USD is source of truth, take UObject is a projection | Marks/timings/facing live only in the shot uasset; only baked samples reach USD | Do not give the new take type a UPROPERTY section array at all; every mutator is a `theatre_dispatch` write; the UObject cache is rebuilt from USD reads (B1, B5) |
| D6 — bake, don't re-simulate | `Evaluate()` drives the live actor and records whatever comes out, during the very same play that produces the bake | Replace with a distinct solve step + fixed-step bake pipeline (already spiked separately per doc 51's addenda); do not reuse `Evaluate()`'s dual-purpose drive/record design (B5) |
| D7 — fixed-timestep bake on stage frames | `UTheatreTimeline::Tick`'s accumulator frame-locks the *sampling cadence* but not the *world tick* underneath it | Reuse the accumulator idea for frame numbering only; the actual fixed-dt world stepping needs the separate `RecordSpike`-style mechanism doc 51 already spiked (B5) |
| D11 — per-character solve, never coupled | N/A — waypoint take never had multiple characters to couple | No conflict, but explicitly avoid porting anything from the group drive's arrive-together pacing into the new bake path (B5) |
| D13 — two mark kinds, two trajectories (rounded pass-through, exact stop) | One curve type, no mark-kind concept, C¹ spline through every point unconditionally | New mark-kind field (reuse `FTheatreNavAction`-shaped hold/turn data, not `FTheatreWaypoint`); new solver-driven corner geometry, not `FTheatreWaypointCurve` (B3, B4) |
| Doc 51 "ghosted other takes" goal | No mechanism ghosts sibling takes today (`ATheatreWaypointGhost` ghosts a mesh pose, not a take) | New, shot-scoped (not per-edit-session) ghost renderer (B4) |
| D3 — leg time from previous mark's *departure* | `FTheatreWaypointCurve` already orders wait-then-travel correctly | Direct conceptual reuse, mechanically re-solved rather than spline-interpolated (B3) |

### Open questions for the lead

1. **Module boundary**: should GenAnimTake's authoring UI get its own new module (mirroring
   `TheatreWaypointEditor`'s separation from `Theatre` core), or fold into an existing one? The plugin's own
   convention (and CLAUDE.md's dependency-direction rule) argues for a new module, but that's a call, not a
   fact.
2. **Selection-matching key**: is a stable per-mark/per-take GUID read back from USD (my B2 proposal)
   acceptable, or does the architect have a different id scheme already in mind for the D2 schema (this
   overlaps directly with "mark ordering, stable IDs" in doc 51's own open Risks list)?
3. **Should `FTheatreNavAction` be reused verbatim for hold/turn**, or does GenAnimTake need its own struct
   because the group drive's `bAuthored`/`FacingYawDeg` resolution semantics (resolved once at roster-build
   time from a transient actor, `TheatreNavAction.h:91-98`) don't fit a USD-persisted, always-current mark?
4. **Is the eviction/versioned-sublayer mechanism (`remove_camera_take_sublayer` reused across three take
   types now) meant to keep expanding informally, or does it want a real name/rename now that a third,
   non-camera consumer is arriving?**
5. **CLAUDE.md fix**: independent of GenAnimTake, should I (or whoever owns docs) add `TheatreWaypointEditor`
   to CLAUDE.md's module table now, given it's an existing, real gap this research surfaced?
