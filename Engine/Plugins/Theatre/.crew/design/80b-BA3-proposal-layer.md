# 80b - BA3: the proposal layer (model half)

Status: DESIGN + model half WRITTEN, 2026-10-12 (unreal-engineer, opus). Ghost rendering + tray (BA3b) not started.
Parent: doc 80 (brief), 80a (BA1). Sources read, cited inline as file:line. theatre_py paths are under
`C:\dev\python\theatre_py\python\`; plugin paths under `Engine\Plugins\Theatre\`.

## 0. The question first: what can "Accept = one undo step" mean here?

### What exists (from source)

| Fact | Evidence |
|---|---|
| Route / direction atomics write the file through `save=True` by default; every one also takes `save=False` = author in memory, nothing on disk. Pinned layers make a chain of `save=False` calls accumulate on one object. | `animlib/_route_take.py:13-21`, `commit` :311-317; `utils/layer_registry.py` (module docstring) |
| Arcs (route + `_direction`) are authored IN MEMORY in the edits layer and never saved by the atomics; the shot loader re-adds them. | `_route_take.py:1080-1083`; `animlib/_direction.py:328-332`; `Source/Theatre/Private/TimelineObjects/TheatreRouteTake.cpp:391-441` |
| A multi-file op (moment) writes direction first, then route files in takeId order; a failure after step 1 is LINK_BROKEN. With `save=False` nothing reaches disk. | `animlib/_direction_links.py:18-23`, `_apply_chip_steps` :212-226, `create_moment_op` :291-299 |
| **Route has NO undo of any kind today.** No C++ caller writes Route marks yet (C5 tray unbuilt); grep of `Source/` for `route_mark`/`StoreUndo`: only GenAnim. | grep, 2026-10-12 |
| The ONLY Theatre undo for USD file writes is GenAnim's: a snapshot `FCommandChange` (`FTheatreGenAnimSnapshotChange`) stored with `GUndo->StoreUndo` in a transaction opened AFTER the write; Revert/Apply call a Python restore with `expected_current`; every Python write runs only with `GUndo == nullptr && !GIsTransacting` (queued otherwise). Restore never touches `bake:*` nor `nextMarkSerial`. Create/Delete are NOT undoable. | `Source/Theatre/Private/Blocking/TheatreGenAnimEdit.cpp:240-369, :441, :474-499`; `Public/Blocking/TheatreGenAnimEdit.h:8-21`; `animlib/restore_gen_anim_marks.py` docstring; doc 55 PF6 (:87) |
| The USD stage actor's transactor is unusable for these files: it records nothing outside a transaction (F-1) and, inside one, replays the change into the stage's edit target = the edits layer -> SHADOWED take (F-2). | doc 55 :19-31 |
| A route file is NOT only the block: per-take bake records and per-mark/per-beat bake timings live in it. | `animlib/_route_bake_records.py:7-10, :417-428` |

### Options

| Option | Verdict |
|---|---|
| (a) Snapshot every touched layer's BYTES, undo = write them back | Rejected as stated: a bake between Accept and Ctrl+Z writes bake records into the same route file, so a byte restore either refuses (file changed) or erases bake output - which the agent/blocks must never touch (doc 80 lead answer 2). It also rewinds `nextSerial` (names "never reused", `add_route_mark.py:13-14`). |
| (b) Accept with `save=False` on pinned layers, one save pass, layer-state undo | **Adopted for Accept atomicity**: the whole replay is in memory, gated, then saved in create_moment order. |
| (c) No undo; Reject-before-Accept is the net | Viable fallback, but the brief and R1 ("accepted marks are ordinary marks") make an un-undoable multi-file write the only un-undoable Blocking edit. Not chosen. |
| (d) UE transaction around the writes (USD transactor) | Ruled out by F-2. |

### Decision (mine; two-way door - see section 6)

**Accept = in-memory replay through the real atomics + integrity gate + ordered save, recorded as ONE PF6-style
`FCommandChange` that carries a BLOCK snapshot of every touched file.** It is PF6 generalised from one GenAnim take to
N Route/direction files, not a new class of mechanism:

1. `accept_blocking_proposal` snapshots every route layer of the shot + the direction layer (text + dirty flag), replays
   the op list through the real atomics with `save=False`, runs the integrity gate (section 3) on the in-memory result;
   any failure -> EXACT in-memory rollback, nothing on disk. Pass -> save the changed layers: direction first, then route
   layers by takeId (create_moment's order). Returns `layers: [{path, kind, order, before_text, after_text, before_key,
   after_key}]`.
2. C++ (BA3b) stores that list in one `FCommandChange`. Revert = `restore_blocking_layers(target=before, expected=after_key)`,
   Apply = `(target=after, expected=before_key)` - exactly PF6's protocol, queued out of transactions (F-2).
3. The restore is a **block sync**, not a byte write: specs/attributes are synced to the target EXCEPT `theatre:route:bake:*`
   (left as they are - an undo after a bake leaves the take STALE, as PF6 does) and the serial counters (`nextSerial`,
   `nextSlot`, `nextParticipant`, `nextExchange`, `nextMember`), which become `max(target, current)` so names are never
   reused. The `*_key` values are sha256 over a canonical dump of the block (bake attrs and counters excluded), so a bake
   between Accept and undo does not block the undo, and any BLOCK edit in between does (refused, all files untouched -
   "cannot undo past an external edit", doc 55 6.4).
4. All-or-nothing: every file's key is checked before the first write; the restore is integrity-gated too; save order as
   Accept. A file already at its target is skipped (the PF6 "replayed step" no-op).
5. A file that did not exist before Accept gets a SHELL as its before-state (route: the slot root with its primPath,
   no take; direction: the empty containers). Undo therefore removes the takes/places the proposal created and leaves
   a saved, empty, still-referenced file - never a dangling arc. This deliberately goes past PF6's "create not undoable",
   whose reason (an arc outside any transaction, PF7) does not arise: the arc and the file both stay valid.

**One-way door?** No. No schema or file-format change; the snapshot lives only in the undo buffer; the handler names are
an internal contract with BA3b. Rollback cost of the decision = delete the handlers. **No lead ruling is required to
proceed**; the items in section 6 are rulings I took and the lead may overturn.

## 1. Where the proposal lives: Python module state

`animlib/_blocking_proposal.py` holds `{(stage_path, shot): Proposal}` in process memory (UE's embedded Python; the
dispatcher never reloads lib modules - `theatre_dispatch.py:162-185`). Reasons: both writers reach it through the one
dispatch path (agent: `/exec` -> `theatre_dispatch_agent`, game thread; user ghost edits: C++ `CallPython`), validation
is Python (section 4), and C++ stays a projection exactly like `UTheatreRouteTake` (D2). Rejected: a C++ editor object
(would need a second copy of every Route rule) and a scratch layer (would recompose the stage per edit and is one save
away from disk). Cost: an editor restart or a deliberate module reload drops an open proposal = an implicit Reject
(nothing was written). One open proposal per shot.

A proposal = an ORDERED OP LIST of real atomic calls (`{seq, cmd, kwargs, creates, source}`), never a copy of marks.
Entities the proposal creates are named by HANDLES (`@take1`, `@mark3`, `@place1`, `@moment1`, `@group1`, `@beat2`,
`@event1`), because GUIDs and serials are minted again on every replay. A later op may use a handle anywhere an id/name
goes (`take_path`, `take_id`, `mark_name`, `participants[].mark`, `place_id`, `target="place:@place1"`, order lists...).
The minted GUID of a proposal-created take/moment/place/group is REFUSED as input (it is transient); a minted serial
name of a proposal-created mark/beat/event is rewritten to its handle at record time (else an external edit that
shifts serials would silently retarget the op).

## 2. How an op is validated (so a proposal can never hold an op a write would refuse)

Every `propose_*` call appends the op and REPLAYS THE WHOLE LIST through the real atomics with `save=False`
(the exact code path Accept runs), then rolls the layers back exactly (`Reload(force)` for a clean on-disk layer,
`ImportFromString` otherwise; new layers + their edits-layer arcs torn down). If any op refuses, the new op is
dropped and its error returned verbatim. So validation is not a re-implementation of `validate_marks` - it IS the
atomic (which runs `validate_marks` `_route_take.py:621` and every other refusal). R4 is enforced on top: every take an
op names, and every take an op creates, must derive `character`.

Consequences, stated: (i) between call start and end the composed stage transiently holds the proposal (no disk, no
take sheet: the C++ projection refresh is coalesced to the next tick, after rollback); (ii) each call costs one full
replay (2x notices on the touched layers) - unmeasured, BA3b must instrument it; (iii) it MUST run with no UE
transaction open (F-2), so the BA3b ghost-edit path uses GenAnim's RunOrDefer gate; (iv) an external edit to the base
is detected by comparing block keys at every replay (`base_changed`, revision bump); an op that no longer applies
marks the proposal `broken` (Accept refused) until dropped.

## 3. Integrity gate (Accept, every replay, every undo/redo)

`get_shot_direction`'s model before vs after: refuse on any NEW cycle (edge signature kind/from/via/target/to_take),
NEW deadlock (take_id/before/after), NEW link problem (code/moment/take/mark/beat), or a take that newly reads a hard
state / INVALID. Pre-existing problems are tolerated (they were not the proposal's). The last criterion is stricter than
the brief's three (section 6).

## 4. BA1 consumption

`querylib.preview_blocking_proposal(stage_path, shot, take_ref?)` runs BA1's `solve_marks` (`querylib/_route_solve_preview.py`)
on each proposed CHARACTER take's marks from the latest replay - the `get_route_take` mark view, i.e. marks-as-data, the
shape BA1 was built for. Place-ref marks get their location from the proposed direction view's slot world location (BA1
refuses location-less marks). Times after a moment chip carry BA1's `unsynchronised` caveat (brief limit 2).

## 5. Tool surface (atomic-first)

28 typed mirrors, one per whitelisted atomic, `animlib.propose_<atomic>` - same arguments minus `stage_path`/`shot`
handling/`save`, same docstring + a proposal note (built from the real function, so signatures cannot drift; a pytest
asserts it). Whitelist = Route marks/beats/events (12), `create_route_take`, moments (8), groups (3), places (4).
Nothing that bakes, activates, records or repairs (R3; repair stays a user action). Lifecycle:
`animlib.open_blocking_proposal`, `querylib.get_blocking_proposal`, `animlib.drop_blocking_proposal_ops`,
`animlib.reject_blocking_proposal` (agent may withdraw), `querylib.preview_blocking_proposal`, and two USER-ONLY
handlers, `animlib.accept_blocking_proposal` and `animlib.restore_blocking_layers` (`THEATRE_AGENT_REFUSED`, enforced in
`theatre_dispatch_agent`, so neither `/exec` nor MCP can accept for the user). Rejected: one `apply_proposal(ops)` (an
untyped fat call - the agent loses per-argument schemas and the atomic-first rule).

## 6. Rulings I took (lead may overturn; all two-way)

1. Undo of an Accept that created takes removes them and leaves saved empty shells (section 0 item 5).
2. Undo after a bake restores the block and keeps the bake record (take reads STALE) - PF6 precedent.
3. Undo/redo are integrity-gated (refused with no write if they would create a cycle/deadlock/link problem).
4. Gate adds "no take newly hard/INVALID" to the brief's three.
5. Proposals must be opened explicitly; `open` is idempotent per shot (`replace=True` discards the old one).
6. Accept saves a touched layer WHOLE: an unrelated unsaved in-memory edit already in that layer is saved with it
   (and its undo restores the pre-Accept in-memory state, including that edit).
7. A save failure mid-Accept returns `ok` with `unsaved: [...]` and the full undo payload (memory is consistent, disk
   is partial = LINK_BROKEN-class, visible); it is not raised, so the undo step is still recorded.

## 7. Open items for the lead

- Doc 80's "Accept = one undo step" is the main agent's wording, not a verbatim ruling; this note makes it real. If the
  lead prefers (c) (Accept final), drop `restore_blocking_layers` + the C++ change; nothing else moves.
- `theatre_tools.json` not regenerated (the committed file is already modified in the working tree); BA4 needs it.
- `theatre_dispatch.py` gained the `THEATRE_AGENT_REFUSED` check (`_agent_refusal`); `gen_theatre_api.py` leaves
  such handlers out of the agent tool spec.
- **Pre-existing hazard, made more frequent by BA3:** `/exec` dispatches with no `GUndo`/`GIsTransacting` gate
  (`Source/TheatreAgentBridge/Private/TheatreAgentBridge.cpp:95-110` gates only the bake lock). A viewport drag holds a
  transaction open across ticks, so an agent write that lands mid-drag is recorded by the USD transactor and replayed
  into the edits layer on Ctrl+Z (F-2 -> SHADOWED). True today for every agent Route write; every BA3 propose call
  writes and reverts. Fix belongs in AgentBridge (defer the hop while a transaction is open) - BA3b item 1.
- A proposal that creates a take/place adds and removes an in-memory arc in the edits layer on every replay: content
  identical afterwards, but the layer's dirty flag is left set if it was clean.

## 8. What BA3b (C++ / Slate) needs from the model

1. AgentBridge: defer `/exec` dispatch while `GUndo != nullptr || GIsTransacting` (see 7). Every BA3 call from C++
   (ghost edit, Accept, Reject, undo/redo restore) goes through GenAnim's RunOrDefer gate, never inside the gizmo's
   transaction.
2. `UTheatreBlockingProposalLibrary::NotifyProposalChanged(StagePath, Shot, ProposalId, Revision, Status)`
   (BlueprintCallable static; Python calls it as `notify_proposal_changed`) -> broadcast a multicast delegate on the
   NEXT tick (never re-enter Python from inside the notify). Status: open | accepted | rejected.
3. On notify / Blocking enter: `querylib.get_blocking_proposal` -> ghost projection. Key everything by `take_ref` and
   mark `ref` (handles for proposed things; ids/names inside a created take change every replay). Draw marks with
   `status` added/changed; `direction.places` / `moments` for chips. Tray change list = `changes`; Accept enabled iff
   `accept_ready`; show `accept_blockers`, `broken`, `base_changed`, `integrity`.
4. Ghost path: debounced `querylib.preview_blocking_proposal` on revision change; `previews[].result.driven_polyline`
   per take, `mark_refs[i]` maps solver mark i back to the ghost; label post-moment times `unsynchronised`.
5. Hand edits on drag END only (each call is a full replay): `animlib.propose_blocking_op(cmd, kwargs, source="user")`
   with `take_path=take_ref`, `mark_name=ref` (e.g. `animlib.set_route_mark {location}`).
6. Accept: `animlib.accept_blocking_proposal(proposal_id, revision)` with the revision the tray SHOWS. On ok, ONE
   `FCommandChange` storing `layers[]` {path, kind, order, before_text, after_text, before_key, after_key} as opaque
   strings; Revert -> `animlib.restore_blocking_layers(layers=[{path, kind, order, target_text=before_text,
   expected_key=after_key}])`, Apply -> (after_text, before_key). Copy GenAnim's HasExpired (shot changed, bake lock)
   and refusal -> invalidate-history pattern (per shot). `state == PARTIAL_SAVE` -> persistent error notification
   listing `unsaved`.
7. Reject: `animlib.reject_blocking_proposal(proposal_id)`. Then `TheatreRoute::RefreshProjection` after accept /
   restore.
8. Ghost drawing: move `Source/TheatreWaypointEditor/Private/TheatreWaypointGhost.cpp`'s technique to Route (doc 75 C6).
