# 115 - Slice plan: multi-user show sync + USD-only scene data

Status: APPROVED by the lead 2026-11-11 ("read them, docs lookk good. go"), including the one-way doors in section 6. Phase A (A0 C++, A0 py + A3, A1 script, A2) started 2026-11-11. `showsync` home: `C:/dev/python/showsync` (main agent's call, two-way).
Date: 2026-11-11.

Inputs:

| Doc | Content |
|---|---|
| 110 | Brief (acceptance criteria AC1-AC11) |
| 111 | Store, lock, transport design (package working name `showsync`) |
| 112 | Scene format 3: USD-only scene data, schema and upgrader |
| 113 | Previz version pinning (ADR amendment, proposed) |
| 114 | SMB race spike plan |

Everything marked "agent proposal" below is a proposal for the lead to confirm. Nothing here is a lead ruling.

## 1. Standing rules

- The lead builds and runs everything. Agents never build Unreal or run the editor. The lead gets full pasteable command blocks, never deltas.
- Agents do no git work.
- Doc 105 rule: the scene-format bump, its upgrader and the old-format fixture tests land in ONE change.
- Code review runs only after the lead has tested.
- `theatre_py` is the external repo (`C:\dev\python\theatre_py`).

## 2. Acceptance criteria key (from brief 110)

| AC | Meaning |
|---|---|
| AC1 | Locking and read-only |
| AC2 | Check-in on close; lock released only after upload; retry |
| AC3 | Crash keeps the lock; resume or check-in |
| AC4 | Force-break is logged, notified and orphans the work; a non-admin cannot break; in service mode a non-admin cannot write |
| AC5 | 1000-race on the reference NAS |
| AC6 | USD-only scene opens with all takes |
| AC7 | A newer local uasset is ignored |
| AC8 | Format 2 to 3 upgrade plus fixture |
| AC9 | Previz pinning |
| AC10 | Contract suite identical on `smb` and `memory` |
| AC11 | No secrets, rez or MVLHQ in the client build |

## 3. Slice table

### Phase A - start now, in parallel (no dependencies between them)

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| A1 | SMB race spike | Lead runs doc 114 on `T:` from two machines: 1000-race lock, head CAS race, put-if-absent race, visibility-staleness measurement, kill-mid-create. Gate: a fail kills trusted-network mode and makes service mode the only v1 mode. KILL-SHOT: must be executed first. | qa + python (harness script) | S | none | AC5 | doc 114 |
| A2 | `showsync` core | Action/registry/typed errors, `memory` + `smb` platforms, fault injection, primitive contract test suite, AC11 scan test over the built dist. Its `smb` results are only trusted after A1 passes. | python | M | none to write | AC10, AC11 | doc 111 slice 2 |
| A3 | Scene-data core (python) | `{seq}_theatre.usda` reader/writer; rebuild shot list, frames, GenAnim and Route takes from USD; camera take discovery from disk; cache-path guard (D10); newer-format guards. Does not bump the format yet. | python | M | none | AC6 (partial) | doc 112 S1 |

### Phase B - store and upgrade logic (python)

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| B1 | Store | Manifests, blobs, head records, commit point, fetch, rollback-as-new-version. | python | M | A2 | AC2, AC10 | doc 111 slice 3 |
| B2 | Locks | Generations, release/break tombstones, `fence_version`, audit log, holder inbox. | python | M | A2, B1 | AC1, AC4, AC5 | doc 111 slice 4 |
| B3 | Upgrade 2 to 3 (Python step) | Fill-only merge from exporter JSON, no-uasset path with second confirmation, report, golden JSON fixtures. | python | M | A3 | AC8 | doc 112 S2 |
| B4 | Previz versioned layout + publish | Versioned layout, publish under assembly lock, content-addressed dprims. | python | M | B1, B2 (for the lock) | AC9 | doc 113 S1 + S5 |

### Phase C - Unreal and pinning

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| C1 | Uasset exporter + upgrade wiring | Exporter, upgrade wiring, `CurrentVersion = 3`, newer format opens read-only, automation test. | unreal | M | B3 | AC8 | doc 112 S3 |
| C2 | Load/save from USD | In-memory timeline objects; single save function (USD first, then uasset refresh with revision stamp); divergence warning + explicit import; "Found on disk" takes. | unreal | L | A3 | AC6, AC7 | doc 112 S4 |
| C3 | Previz pins | `add_asset` pins; list/version queries; back-references per version; `update_previz_pin`. | python | M | B4 | AC9 | doc 113 S2 + S3 |
| C4 | Worktree | Materialise by copy with journal, edit scan, snapshot, orphaning, checkout. `checkout.json` is written for held AND read-only fetches. | python | M | B1, B2 | AC1, AC3, AC4 | doc 111 slice 5 |

FORMAT-3 BUNDLE (doc 105): A3 + B3 + C1 + C2 + the previz format step (doc 113 S6, slice D3) ship in ONE release with the version bump and fixtures. Nothing that bumps the format merges alone.

### Phase D - Theatre sync integration

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| D1 | Theatre read-only and session | Read `checkout.json` (Cognito `sub` + `machine_id`, doc 111 "Store format version"; how Theatre learns the current `sub` is D1's to design); `SetPermissionToSave(false)`; block writes in Python dispatch; UI badge; session-marker command-line arg; save-all-dirty prompt (says unsaved in-memory layers are not uploaded); broken-lock banner; `deps.json`; `Theatre.Sync.Prepare`. MERGES doc 111 slice 6 and doc 112 S5 (they overlap; one owner). | unreal + python | M | C2, C4 | AC1, AC2, AC3, AC4 | docs 111 slice 6, 112 S5 |
| D2 | Previz update-on-open | Check on open, missing-pinned-version alarm, prompt, read-only gating, one undo step. | unreal | M | C3 | AC9 | doc 113 S4 |
| D3 | Previz format step | Format step, adoption of existing trees, conflict re-home, 3 fixtures. Part of the format-3 bundle. | python + unreal | M | B4, C3 | AC9 | doc 113 S6 |

### Phase E - launcher and service

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| E1 | Launcher | Lock badges (who/machine/since); acquire + fetch; exit-watcher check-in; crash prompt; start-up retry; "check in, keep lock" (v1: only while Theatre is closed on that scene - agent proposal); admin break; quit warning; first-time import. | launcher (python) | L | B1, B2, C4, D1 | AC1, AC2, AC3, AC4 | doc 111 slice 7 |
| E2 | Write service | Semantic API; Cognito JWT verification + lock-admin group claim; Windows service under a gMSA (agent proposal); ACL runbook. AC4 requires service mode, so E2 is v1 work, not "later". | python + deployment | L | B1, B2 | AC4 (service mode) | doc 111 slice 8 |

### Phase F - verification and surface

| # | Slice | What it delivers | Discipline | Size | Depends on | AC | Source |
|---|---|---|---|---|---|---|---|
| F1 | Two-machine end-to-end on `T:` | Lead runs. E2 needed for the service-mode half. | qa | M | E1 (E2 for service mode) | AC1-AC5, AC10 | doc 111 slice 9 |
| F2 | Lead run sheet | AC6/AC7/AC8 with full pasteable command blocks. | qa | S | format-3 bundle | AC6-AC8 | doc 112 S6 |
| F3 | Previz "never silent" tests | Byte-compare tests. | qa | M | C3 | AC9 | doc 113 S7 |
| F4 | Skills and docs | Skills, CLAUDE.md sections, regenerate `theatre_tools.json` deliberately (the mtime auto-regeneration is known to go stale). | python / docs | S | C3, D1 | none | doc 113 S8 |

## 4. Proposed first three slices

1. A1 - SMB spike (lead runs it; kill-shot).
2. A2 - `showsync` core + contract suite.
3. A3 - scene-data core.

A2 and A3 do not depend on the spike's outcome to be written, so they run in parallel with it. If A1 fails, A2's `smb` platform is still needed by the write service, so no work is wasted.

## 5. Cross-doc reconciliations made by the orchestrator

Each is an agent proposal for the lead to confirm.

1. **Scene unit root.** It is `{RootPath}/{proj}/publish/sequences/{seq}/` (verified by doc 111 against `create_shot.py`), not the brief's `{RootPath}/{proj}/sequences/{seq}/`. Doc 113's requirement that scenes, assemblies and dprims share one `publish/` tree is therefore already met.
2. **Pin form.** Doc 113 pins by version number in the payload path. Doc 111 says version numbers can have gaps (a torn head number is burned) and asks pins to also record the manifest sha256. Reconciliation: the path stays the pin (doc 113's reason holds: an attribute alone can drift from what composes). Also author `theatre:previz:manifestSha256` as an integrity check only; a mismatch on open is a loud warning, never a silent re-resolve. A burned number is never materialised, so gaps are harmless in paths.
3. **Read-only vs unmanaged.** Docs 111 and 112 both say a scene directory with no `.theatre_sync/` is unmanaged and writable (so dev scenes still work on day one). That is only safe for AC1 if the launcher writes `.theatre_sync/` with a non-held state on every READ-ONLY fetch too. C4 must do this, and D1 must treat "`.theatre_sync/` present but no matching held checkout" as read-only.
4. **First-time import vs format 3.** Doc 111 imports a scene as-is (format 2). Doc 112 proposes the store refuse anything below format 3, because a machine without the uassets that upgrades first loses the author's waypoint data, section names and inactive takes. Reconciliation: import must run on the machine that holds the scene's uassets. Import checks in version 1 as-is (format 2; this keeps the old format in history, which is doc 111's reason for excluding `.theatre_backup/`), then immediately runs the 2 to 3 upgrade and checks in version 2 under the same lock. After import the store refuses check-ins below format 3.
5. **Format-3 sharing.** Doc 113's previz step shares scene format 3 with doc 112 (doc 113 Q2) if both ship in the same release, which the format-3 bundle makes the plan.

## 6. One-way doors needing the lead

**Store (doc 111)**

- Append-only layout with create-exclusive as the only exclusivity primitive.
- Record JSON shapes and blob fan-out.
- Torn records count as existing; versions may have gaps.
- Fencing via `fence_version`.
- Identical records in trusted and service mode.

**Scene format 3 (doc 112)**

- The separate `{seq}_theatre.usda` data file, never composed into a stage.
- Its prim/attribute names, types and relative-path rule.
- The upgrade's take-id recipe.
- The registry stores existence + metadata; active state comes from `lay` sublayers.
- The waypoint data field.

**Previz (doc 113)**

- The version in the payload path.
- Per-version directory layout (changes the crate filename the lead earlier ruled on; needs its own ruling).
- Path number = store version number; legacy = 0.
- Dprim hash directory and 16-char length.
- Scene-format bump plus `theatre:previz:layoutVersion` stamp.

## 7. Open questions for the lead

Each: question, proposed default (agent proposal), why.

| # | Question | Proposed default | Why |
|---|---|---|---|
| 1 | Downgrade vs AC7 (doc 112 Q1). Already-shipped Theatre builds do not refuse a newer format. | Keep D9 (USD wins); detect divergence via the missing revision stamp; warn with what differs; offer an explicit fill-only "Import from older Theatre". All builds from this change on refuse or open read-only a newer format. | Verified: `TheatreSceneFormat.cpp` returns silently when the found format >= `CurrentVersion`, and `theatre_py` does not refuse either. An old build opens a format-3 scene, and what it changes only in its uasset is invisible to format 3. |
| 2 | Upgrade on a machine with no uassets (doc 112 Q2). | Require second confirmation; record "built from USD only"; plus reconciliation 4. | Avoids silent loss of waypoint data, section names and inactive takes. |
| 3 | Newer-format behaviour (doc 112 Q4). | Open read-only with a loud notice. | Doc 105 says refuse; read-only still writes nothing and is more useful. This amends doc 105 wording. |
| 4 | December retirement scope (doc 112 Q7). | Stop writing uassets but keep the read-only exporter. | Doc 105 requires reading every older format. |
| 5 | Is `theatre_py` pinned to each Theatre build? (doc 112 Q6) | Ask. | Decides whether the guards protect any shipped build. |
| 6 | Waypoint data stored in UE units as versioned JSON (doc 112 Q5). | Yes, units in field names. | Avoids a silent rotation-conversion bug like the ADR 45 scale bug. Exception to the UE-coords-on-agent-surface / USD-native-inside convention; only Unreal reads it. |
| 7 | Package name (doc 111 Q1). | `showsync`. | Plain, no collisions. |
| 8 | Lock-admin Cognito group (doc 111 Q2). | `theatre-lock-admin`. | Needs creating in the pool. |
| 9 | Local environment assemblies `publish/environments/{cat}` (doc 111 Q3). | A fourth unit kind `environment` with the assembly rules. | They are shared and mutable (`ensure_env_assembly` re-saves them). Otherwise check-in must refuse every scene that uses one. Affects doc 113 too. |
| 10 | Store root (doc 111 Q5). | A separate share or folder, not `T:`. | Per doc 111. |
| 11 | Write service host (doc 111 Q6). | Windows service under a gMSA (no stored password); container second. | Per doc 111. |
| 12 | "Check in, keep lock" (doc 111 Q7). | v1 only while Theatre is closed on that scene. | In-editor checkpoint later. |
| 13 | Empty check-in (doc 111 Q8). | No new version; lock still released. | Per doc 111. |
| 14 | Who may import a scene (doc 111 Q9). | Any signed-in user, first import wins; but see reconciliation 4 (must be the uasset-holding machine). | Per doc 111 plus reconciliation 4. |
| 15 | Break notification (doc 111 Q10). | Inbox file + launcher toast + Theatre banner; no email. | Per doc 111. |
| 16 | Stale bound (doc 111 Q11). | 30 s, revised by the spike. | Per doc 111. |
| 17 | AC2 wording. | Amend AC2: a clean close checks in only while the launcher is running; if Theatre was started without the launcher, the check-in happens at the next launcher start. | The exit watcher lives in the launcher. |
| 18 | DFS with multiple targets, or Offline Files on a client share. | Confirm trusted mode is refused on such shares. | They break trusted mode regardless of the spike; doc 111 adds detection. |
| 19 | Previz (doc 113). | Q1 accept per-version layout and `_v{NNN}` names (the ingest-app owner must agree). Q3 the launcher moves the assembly head on publish, triggered from Theatre. Q4 draft placements at check-in: warn, not refuse. Q5 default update action = all placements of the asset in the scene, with "Choose...". Q6 do not serve `publish_assembly` to agents in this change. Q7 when the user did not pick, pin the newest local version, resolved to a number before writing. | Per doc 113 section 10. |
| 20 | Scene with no `.theatre_sync/` (doc 112 Q3) and project style packs (doc 111 Q4). | Unmanaged scene stays writable (subject to reconciliation 3). Style packs not synced in v1. | Listed so every open question in docs 111-113 appears in this plan. |

## 8. Security note (outside this project)

Brief 110 recommends rotating the srvpipe password and removing the Valkyrie key from `package.py` and git history. That is the lead's call; act now, independent of this plan.

## 9. Lead rulings 2026-11-11 (recorded by the main agent)

The lead agreed to the main agent's four changes, chose the pin-hash default and agreed to the assemblies default. The
lead's verbatim words: "agree with your changes; go with your pin-hash call. theatre_py is pinned to the theatre build,
but it can independently be patched up and distributed (ie, doesn't require a new build of theatre). agree with the
assemblies."

1. **Newer-format guard ships first, on its own** — in the next release, ahead of format 3. Every build from then on
   opens a scene whose format is newer than its own read-only, with a loud notice; it never silently returns. This
   supersedes open question 3's "changes doc 105 wording" (the wording change goes with it). New slice **A0**, ahead of
   A1-A3.
2. **Service mode moves out of v1 unless the A1 spike fails.** v1 = trusted-network mode only. The service-mode clause of
   acceptance criterion 4 moves to v1.1. The record format stays identical across both modes, so switching later needs
   no migration. If A1 fails, service mode comes back into v1 as the only mode.
3. **Read-only is keyed on the Cognito user (`sub`) plus a stable machine ID,** not the OS user or domain
   (Mihira's JumpCloud laptops report inconsistent domains). `checkout.json` carries both. This affects docs 111/112 and
   slices C4/D1.
4. **Measure how fast the store grows** in the A1 spike or the first pilot (bytes added per check-in for a typical
   scene, route caches included). No garbage collection in v1; the number decides when it is needed.
5. **Pin hash:** the version number in the payload path IS the pin. The content hash only checks integrity: a
   mismatch gives a loud warning and is never silently re-resolved. This overrides doc 111 §25.
6. **theatre_py is pinned to each Theatre build but can be patched and distributed on its own.** Consequences (main
   agent's proposals):
   - A theatre_py-only patch must **never** bump `SCENE_FORMAT_VERSION` or any schema version, because the C++ twin
     (`TheatreSceneFormat.h CurrentVersion`) can only change with a Theatre build. Every format bump ships as a Theatre
     build together with its matching theatre_py version.
   - theatre_py declares the range of Theatre builds it is compatible with, and the dispatcher refuses to load outside
     that range.
   - The **Python half of the A0 guard can ship early as a theatre_py patch**: handlers refuse to write to a scene whose
     format is newer than theirs. That partly protects installs already in the field before their C++ is rebuilt. The
     C++ open path still needs a build.
7. **Environment assemblies** (`publish/environments/...`) become a fourth unit kind and follow the previz assembly
   rules: a lock per asset, numbered versions, pinned by scenes.

Still awaiting the lead: approval of the one-way doors in section 6, and approval of this plan as a whole (including
A0) before any implementation starts.

## 10. Carry-forward from A0 (C++ half, 2026-11-11, unbuilt)

Gaps that slice D1 (the read-only mode for a scene the user has not locked) must close. They do not matter much for
A0, because a newer-format scene is rare today.

- **The uasset save gate is keyed on the first `AUsdStageActor` in the editor world**, not on each package's own
  sequence. That is fine while only one sequence is open at a time.
- **Layers opened after the hook runs are not locked.** This includes GenAnim/Route cache writers
  (`TheatreGenAnimCacheWriter.cpp:1186`) and any layer opened separately later. D1 must decide whether a read-only
  scene refuses bakes outright. The main agent's proposal: refuse Play/Record in a read-only scene.
- **Autosave on a read-only stage logs a warning on every interval.** Throttle it in D1.

## 11. Carry-forward from A2 (showsync core, 2026-11-11)

The main agent accepted all of these. Each is a two-way door.

- **`OutcomeUnknown`:** `create_exclusive` is never retried automatically. A failure after the request may have reached
  the server raises `OutcomeUnknown`. **B1 (head) and B2 (lock) must resolve it by reading the record back and comparing
  `checkin_id` / `acquire_id`.** Doc 111 does not cover this case.
- **`put` is exclusive only for content-addressed data.** On Samba, rename-no-replace is check-then-rename. Records
  always use `create_exclusive`. Measuring hard-link publish (`CreateHardLinkW`) as a truly exclusive alternative is
  deferred: add it to a later spike run only if a non-content-addressed `put` is ever needed.
- **`put(if_absent=False)` raises `PermissionDenied`;** `replace_hint` is the only way to overwrite. This settles a
  contradiction inside doc 111 (§18 vs its own test).
- **Digest format:** bare 64-character hex in the store; the launcher's updater uses `sha256:<hex>`; `parse_digest` /
  `as_prefixed` convert between them.
- **`writer_id` must be stable per launcher install, not per process,** so an upload after a restart can resume. B1
  owns this.
- **Retries:** 4 attempts with 0.5 / 1 / 2 s backoff for the operations safe to repeat. On smb, a transient
  access-denied while a file is being renamed into place is retried for about 1.5 s. The A1 spike should measure how
  long that window is on the real share.
- **The smb backend never creates the store root;** creating it is an admin step.
- **AC11 vs the launcher dist:** a trial scan of `mvl_launcher\dist\MihiraLauncher` found 35 hits, all third-party (CA
  bundles, AWS doc example keys, Qt TLS PEM header strings, botocore credential code). There were zero hits for
  MVLHQ, rez or SUPER_USER. Decision (main agent): add an allowlist `tools/ac11_allowlist.json`, where every entry
  names the third-party path and a reason. Rules stay strict for first-party code. The launcher packaging slice (E1)
  owns this.
- **Not yet verified:** the `\?\UNC\` long-path form on a real share. Run with `SHOWSYNC_TEST_SHARE` once on T:.

## 12. Lead ruling 2026-11-12: anim takes are out of scope

The A3 finisher reported that character anim takes don't fit doc 112's model: they are activated by a payload on lay's
`Animation` prim, and it claimed their caches are "usually outside the sequence". The lead's correction, verbatim:
"anim takes are animations which have been exported from something like maya, and are stored in a path similar to
this: ..\<prjname>\publish\sequences\sq01\0010\takes\<assetname>\anim\<versionnum> please leave these alone".

What this means:
- **Anim takes live inside the sequence folder,** so the scene lock covers them and they sync with the scene. No new
  unit kind and no path exception are needed.
- **The scene-data registry, discovery and writer do not model anim takes.** No slice changes how they are authored,
  activated or registered.
- **The A3 open question is closed.** Do not raise it again in later slices.

## 13. Carry-forward from B1/B2 (showsync store + locks, 2026-11-13)

Built in `C:\dev\python\showsync` (`showsync.store`, `showsync.locks`, `showsync.worktree.checkout`). Every item
below is an **agent decision** (the B1/B2 implementer's), not a lead ruling, unless it cites one. All are two-way
doors unless marked.

**Records**

- **`machine_id` is in every identity block** (`by`, `holder`, `created_by`) beside `sub`, `name`, `os_user`,
  `machine`. This follows lead ruling 3 (section 9): `checkout.json` is copied from the lock record, so the lock
  record has to carry the machine id. Additive to the doc 111 section 4.1 shapes, which are a ratified one-way door;
  no store record exists anywhere yet, so it is still free to change. **Lead visibility item.**
- `checkout.json` format 1, the store format guard and the shared fixture: see doc 111 "Store format version (lead
  2026-11-13)". Added state `readonly` for read-only fetches (reconciliation 3). Identity comparison is ASCII
  case-insensitive (GUID-style machine ids vary in case).
- Unit name segments per kind: scene 1, assembly 2, dprim 2, environment 1 (a fixed count, so one unit's directory
  can never be a sub-path of another's). **B4 must revisit dprim**: doc 113 section 5 keys a dprim unit by its
  content hash, which may need a third segment.
- Only canonical zero-padded names (`000124.json`, `gen-000042.json`) count as versions or generations; a stray
  `124.json` is ignored, so two names can never claim one number.
- Manifests are canonical ASCII JSON; a manifest whose bytes are not canonical is refused on read. Excluded paths are
  refused at build (not silently filtered: a scanner bug should be loud). A path that is both a file and a directory
  is refused. Manifest paths may start with `tmp/` (only store keys reserve it).

**OutcomeUnknown (section 11 carry-forward)**

- One helper, `store._create.create_record`, resolves every record write: after AlreadyExists or OutcomeUnknown it
  reads the key back. Ours = done; someone else's = lost; NotFound after OutcomeUnknown = never created, so the
  create is retried (at most 3 times; a retry that collides is resolved the same way); still unreadable =
  OutcomeUnknown propagates, and the journal retries the whole operation with the same id. "Ours" is decided by
  `checkin_id` (head), `acquire_id` (lock), creator `sub` + `machine_id` (`unit.json`), exact content (`.broken`), or
  "anything at this key" (`.released`, audit, inbox: unique or idempotent keys).
- A torn record at a number a writer needs is re-read once after `STALE_BOUND_S` before it counts as burned, so an
  in-flight writer is never mistaken for a dead one. Costs 30 s, only on the rare torn path.

**Commit**

- **No 30 s "fresh read" before a commit** (doc 111 section 5.3 asks for one). The create is the compare-and-swap: a
  stale view can only aim at a number that already exists, which collides at the server and is resolved by
  read-back. The force-break keeps the fresh read, because its `fence_version` depends on it.
- Check order: own `checkin_id` already committed (so a retry still succeeds after the lock was released) → grant
  live (record ours, no tombstone) → head equals parent → manifest verifies and every blob it lists exists (one stat
  per blob) → claim → after the create, re-read the tombstones and raise `Fenced` if a break with a lower
  `fence_version` raced the commit.
- Every commit needs a live lock grant, including `import` and `publish`. Lock-free publish-once for dprims (doc 113
  section 5) is B4's to add.
- Rollback targets must be on the current history chain (abandoned versions are refused); rolling back to the head
  is refused.

**Locks**

- **Torn generations are never completed in place.** Doc 111 section 5.2 offers "complete it or release it"; only
  release is safe, because two clients can both believe they might own a torn record. A grant is returned only after
  the client saw its own valid record, so no live grant ever rests on a torn one. A torn generation still torn after
  `STALE_BOUND_S` is tombstoned `.released` by `recover_acquire` (journal path) or by ANY `acquire` that finds it
  (it waits `STALE_BOUND_S` once, then releases it and takes the next generation). Lead "go" 2026-11-17, replacing
  "found by anyone else reads held (record incomplete) until its creator recovers or an admin breaks it": race-spike
  RUN1 (T3) saw an exclusive create leave an empty name while reporting AlreadyExists (334 of 1000 rounds, Python's
  `open("xb")`), so no creator knows it is one and only an admin could have freed the unit.
- **A torn `.broken` means broken but fences nothing.** It blocks the holder's own pre-commit check, but carries no
  `fence_version`. Fencing everything of that generation would retroactively hide versions everyone already fetched.
- `release` of a broken generation raises `LockLost(state="broken")` instead of writing `.released`: the holder's
  work must go to `.orphaned`. Breaking is allowed only on the current generation; breaking an already-broken one
  returns the existing record.
- Break authority is a caller-supplied `BreakAuthority`. `GroupClaimAuthority(groups, admin_group=...)` takes the
  group name from the caller with **no default**, because the group name (section 7 Q8) has not been ruled.
  `DenyBreak` is the safe stand-in.
- `acquire` makes at most 3 attempts when a generation keeps changing hands mid-acquire; a commit steps over at
  most 16 burned numbers in a row.

**Audit, inbox, writer id, fetch**

- Audit and inbox records are written after the operation they report. A failed write is logged at ERROR and
  reported (`audit_written` / `notice_posted` on the result), and never undoes the operation. Audit lives in
  `showsync.store` (not `locks`, as doc 111 section 17 sketched) because a commit writes audit events and the store
  must not import the lock layer. Events: `unit.create`, `lock.acquire`, `lock.release`, `lock.release_torn`,
  `lock.break`, `version.commit` (`detail.kind` = checkin / import / publish / rollback).
- `writer_id` = `w-<32 hex>` in `<state_dir>/writer_id` (the launcher passes its local state directory). It is
  created once and published no-replace, so two launcher instances starting together agree.
- `fetch_version` re-hashes a cached blob before reusing it and replaces a corrupt entry.

**Open (not blocking B1/B2)**

- **Unit names that differ only by case** (`sc_01`, `SC_01`) are one directory on a Windows server and two on a
  case-sensitive Samba share. The layout stays as doc 111 section 4 says. Proposal for E1: import refuses a name
  that case-folds onto an existing unit (one listing).
- `rollback` reads every head record to check the chain. Fine at today's sizes; page it if histories reach
  thousands of versions.
- The real-share variants (53 store/lock tests) have not run on `T:`; they are in RUNSHEET-2026-11-12 block 6.

## 14. Carry-forward from C2 read path (2026-11-13, unbuilt)

The read half of slice C2 (doc 112 S4). Research: `116-c2-read-path-research.md`. Every item below is an **agent
decision** (the C2 implementer's), not a lead ruling, unless it cites one. All are two-way doors; none changes what
is stored in USD.

**What was built**

- `UTheatreTimeline::LoadScene` first asks `TheatreSceneData::LoadSceneFromUsd`. No sidecar file = one file check and
  the uasset path runs unchanged (every format-2 scene today). A sidecar that theatre_py reads = transient scene, shot
  and take objects built from `querylib.get_scene_data`; USD wins; this machine's uasset is loaded only to compare.
- The pure rules (parse, mapping, display-active rule, diff, doc 112 section 3.4 table) are in
  `Private/Usd/TheatreSceneData.*`, tested by `Theatre.SceneData.*` (6 tests).

**Decisions**

1. **The read path is dormant until the format bump.** theatre_py reads the sidecar only at `3 <= format <=
   SCENE_FORMAT_VERSION` (= 2). To test it now: a read-only `preview_format_3` flag on `get_scene_data` (reads a
   format-3 sidecar while theatre_py writes 2; `writable` stays false) and the CVar `Theatre.SceneData.PreviewFormat3`.
   No format version was bumped (lead ruling 6). The flag is a no-op once theatre_py writes 3.
2. **A scene built from USD is always READ-ONLY in this build.** At format 3, A0 already makes it read-only. If it is
   ever writable (C1 bumps `CurrentVersion` before the save half lands), `TheatreSceneFormat::LockReadOnly` locks it,
   with a notice. So an edit can never land in the uasset only and be silently reverted on the next load.
3. **Objects live in the transient package** (doc 112 3.2 said `/Temp/TheatreScene/{seq}`): Save All never sees them,
   and `MarkPackageDirty` is a no-op on them.
4. **Object identity is kept.** The scene is rebuilt only when no shot or scene draft is open and the sidecar, master
   or preview setting changed. A scene not built from the sidecar is never swapped out while a shot is open.
5. **Anim takes come from this machine's uasset, unchanged** (ruling 12): `UTheatreAnimTake`s are duplicated into the
   in-memory shot. Registry `anim` entries are not built (noted as `ANIM_TAKE_NOT_MODELLED`). Discovery files typed
   `anim` are neither built nor listed as Found on disk; that also keeps out choreoGRAPH's prop recordings
   (`route` prefix), which the Route projection already shows.
6. **Waypoint payload not read.** Its JSON layout belongs to the C1 exporter and does not exist. A waypoint take built
   from USD shows its sections and bake, no path, with a warning; the payload string is kept in memory unchanged.
7. **Take id** = new transient `UTheatreTakeBase::SceneDataTakeId` (FGuid; registry uuids round-trip as text). Not
   `TakeId`: GenAnim and Route takes already declare `FString TakeId`.
8. **Which take list** follows the prim on the stage (`IsCameraPrim`), as doc 112 says; camera / VCam takes always go
   to the camera list.
9. **Unregistered sublayered files** show as active takes named after their version folder, one section spanning
   the shot (deterministic section id). **Display-active rule**: a prim with nothing active shows its newest
   registered take that has no file; a recorded take that is not sublayered is never shown active.
10. **ActiveCamera** not stored = `FindDefaultActiveCamera` (CreateShot's rule, doc 112 5.3). **ShotPrims** not stored =
    empty (SyncMissingPrimsToShot adds chr / camera slots on shot load, in memory).
11. **Diff**: every uasset is stamp-less until the save half, so it is always compared (doc 112 3.4 row 4). Takes match
    by file, then prim + type + name; anim takes never compared; ShotPrims / ActiveCamera only where USD stores them.
    One persistent notice, details in `LogTheatreSceneData`. "Import from older Theatre" is a stub button.
12. **Found on disk** = `UTheatreShots::FoundOnDiskTakes` (in memory), listed in the take "+" menu as a disabled
    "Add to shot" entry. Doc 112 described a timeline row; the menu is the smaller surface. Anim-typed files excluded.
13. **Not handled in this half**: format 3 with the sidecar missing (doc 112 3.1 row 2: build in memory, read-only,
    "Rebuild scene data") - it can only occur once format 3 is current, so it belongs with C1 / the save half.
    A Python failure or an unreadable sidecar falls back to the uasset path with a loud notice (today's behaviour).

**Findings for the next slices**

- **Anim duration unit (one-way door, schema).** Doc 112 / A3 store `theatre:section:animationDurationSeconds`, but
  C++ `FTheatreAnimationSection::AnimationDuration` holds FRAMES (`TheatreAnimTake.cpp:140, 151`). Moot while ruling 12
  keeps anim takes out of the registry; fix the name or convert before anything writes it.
- **TAKE_TYPE_MISMATCH is wrong for camera waypoint / animation takes.** The take menu creates them
  (`STimelineOutliner.cpp:302-326`); theatre_py flags any non-camera, non-vcam take on a camera prim. The upgrader
  (B3) will report every one.
- **Anim takes on a fresh machine** (no uasset) disappear from the timeline at format 3 (their USD still plays):
  ruling 12 keeps them out of the registry and doc 112 D9 never opens the uasset. Needs a lead decision before C1.
- Ungated uasset writes on a read-only scene: `WriteSceneAsset`, `CreateNewShotAsset`, `CreateDuplicateShotAsset`
  (and `CreateScene`, which the USD path never reaches). D1's.
- `RunUpgrade` on a sequence locked by `LockReadOnly` says "made with a newer Theatre"; reword when the save half
  lands.
- `theatre_tools.json` will regenerate on the next editor start (the `get_scene_data` signature gained
  `preview_format_3`); not regenerated by hand here (F4).
- Full theatre_py suite: 3266 passed, 9 failed, none in scene data (light master save, kit item, blockout style CRLF,
  camera move, route kinematic preview). Block 1's "0 failed" no longer holds; not investigated here.


## 15. Lead rulings 2026-11-13 (recorded by the main agent; answers to doc 117 section 7 and the C2 read-path report)

1. A shot folder with NO window in the scene clips layer is **not a shot** (doc 112's own rule). theatre_py
   `scene_data` (the windowless append at `utils/scene_data.py:181`) and the C2 read mapping must both drop such
   folders (report them as a problem, never list them).
2. Every shot gets a **permanent shot id** (`theatre:shot:id`) in the `{seq}_theatre.usda` sidecar, from sidecar
   version 1. Rename keeps it.
3. **Duplicate gives new take ids; rename keeps them.**
4. Anim takes on a machine with no uasset: **show them**, read-only, from what is on disk. Reading only; nothing about
   anim takes on disk changes (section 12 still holds).
5. The Cognito lock-break group is deferred ("we'll take that on later"). Until named, `DenyBreak` stands: nobody breaks.
6. `machine_id` in every identity block of every store record (section 13): **agreed**.

Also 2026-11-13: `BeginSceneDraft` (`TheatreTimeline.cpp`) held a pasted copy of `LoadShot`'s body, so the first draft
edit on a scene with shots entered shot 1 instead of starting the draft (lead hit it on Add Shot). Fixed by the main
agent (pasted block removed; `RefreshCameraBodyVisibility` moved into `LoadShot` after `OnShotLoaded`). Unbuilt.

## 16. Carry-forward from the 2026-11-13 rulings (unbuilt)

Implements section 15 rulings 1-4 in theatre_py (`utils/scene_data.py`, `querylib/get_scene_data.py`,
`stagelib/write_shot_data.py`) and the C2 read path (`TheatreSceneData.*`, `TheatreSceneDataLoad.cpp`,
`TheatreSceneDataTypes.h`, `TheatreAnimTake.*`, `TheatreTakeBase.h`, `TheatreShots.cpp`). Doc 112 (sections 1, 2.3,
2.4, the anim take note, 7), doc 116-c2 (mapping rows) and doc 117 (section 5, the additions table, section 7) are
updated. No format version was bumped (ruling 6 in section 9). Everything below is an **agent decision** unless it
cites section 15. All are two-way doors except where marked.

**Ruling 1: a windowless shot folder is not a shot**

1. "A clips layer exists" = `{seq}_scene_clips.usda` is a file. With it, a shot folder with no window is left out and
   reported `SHOT_FOLDER_NOT_IN_SCENE`; a clips layer with no window at all means no shots. With no clips layer the
   folders are the shots, by name (doc 112's own fallback). theatre_py reports which as `shot_list_source`
   (`clips` | `folders`).
2. A sidecar record for such a folder reads `REGISTRY_SHOT_NOT_IN_SCENE` (new code, split from `REGISTRY_SHOT_UNKNOWN`,
   which keeps meaning "no shot root"). The record is not removed: no writer removes records yet (doc 117's
   `remove_shot_record`).
3. The C++ mapping applies the rule itself (`BuildShotModels`), not only trusting theatre_py, because theatre_py and
   Theatre ship separately (doc 112 Q6). With no `shot_list_source` (an older theatre_py) it infers "clips" when any
   shot has a window.

**Ruling 2: the permanent shot id**

4. A new id is a random uuid4, not a uuid5 of the name: a shot recreated under a deleted shot's name (doc 117 risk 12)
   must not inherit its identity. Re-running the C1 upgrade stays idempotent because the writer is set-if-unset.
   Becomes one-way once a sidecar is live.
5. The writer accepts a record `id` only while none is stored (the rename / move case). It refuses an id that differs
   from the stored one ("never changed") and an id another shot holds (so a duplicate cannot inherit). A stored id
   that is not a UUID refuses the write rather than being kept or replaced.
6. A missing id reads as null with no problem record (the ruling: not an error); the next write assigns one. Two shots
   holding one id read as `SHOT_ID_DUPLICATE`.
7. C++ carries the id in `FShotData` / `FShotModel` only, not on `UTheatreShots`: nothing reads it yet, and the save
   half never has to send it back (the writer keeps it).

**Ruling 3: duplicate gives new take ids, rename keeps them**

8. Written into doc 112 section 2.4 and doc 117 section 5. A duplicate also gets a new shot id. Section ids follow their
   take (new on duplicate, kept on rename): an agent proposal the lead has not ruled on. No duplicate or rename helper
   exists in the scene-data code (only `write_shot_record` / `add_take_to_shot`), so no code changed for this ruling.

**Ruling 4: DCC anim takes shown read-only from disk**

9. **Telling them apart, by path shape.** A DCC anim take is a USD layer in `{shot}/takes/<asset>/anim/<v>/` where the
   version folder is a bare version (`^v?\d+$`: `v001`; bb3 `sq01/0010` is the evidence). Theatre's own take folders
   are always `<prefix>_vNNN` (`next_take_version`). So choreoGRAPH's prop recordings (`takes/<prim>/route/route_vNNN/`,
   typed anim by their prim) and a `save_animation` take with the default prefix (`takes/<prim>/anim/anim_vNNN/`) are
   never DCC anim takes. The two discoveries are disjoint by construction (tested).
10. Every USD layer in a DCC version folder is shown as its own take, named after the file stem. bb3 has stray files
    beside the real export (`..._anim_v001__.usda`, `test.usda`); they show too. Picking "the" file by a naming rule
    would guess.
11. Active = lay payloads the file (any prim spec in lay, any list-op position), the way `load_skel_anim_to_layer`
    activates it. Not sublayers.
12. Prim = the master prim named after the asset folder when it is unique, else the payload holder's ancestor of that
    name. Unresolved = `TAKE_PRIM_UNRESOLVED`, not shown.
13. "Covered by the uasset" is per FILE: a take carried from this machine's uasset whose `GetTakeUsdPath` is the same
    file (case- and slash-insensitive). A uasset take pointing outside the sequence covers nothing, so the disk file
    shows beside it.
14. **Length.** Shown in FRAMES, the unit `FTheatreAnimationSection::AnimationDuration` holds (`InitFromFile` stores
    `LastFrame - FirstFrame + 1`; `GetTakeLength` returns it as frames). Read from the file: `startTimeCode` /
    `endTimeCode` from a metadata-only open, else the first and last time sample (full anonymous open), scaled by
    shot fps / the file's time codes per second (USD's own scaling of a payloaded layer). Inclusive count. No range =
    0, logged. The section spans the shot, as `AddSection` makes it.
15. **Read-only.** `UTheatreAnimTake::bDiskReadOnly` (transient): every mutator refuses and logs (activate,
    deactivate, add / remove section, rename, retarget, split, set file). New `UTheatreTakeBase::IsReadOnlyTake()`;
    `UTheatreShots::ActivateTakeForPrim` refuses to switch to or away from such a take, `RemoveTake` refuses it. Nothing
    under the anim take folders is written, moved, renamed or registered (tested: bytes and mtimes unchanged, no
    sidecar created, never in the registry after a registry write of the same shot). The UI does not mark them yet: a
    click logs a refusal.

**Findings (report only)**

- **Duration unit, unchanged.** Doc 112 / A3 name the sidecar field `theatre:section:animationDurationSeconds` (double,
  seconds); C++ `AnimationDuration` holds frames. Nothing writes the field (section 12). Not changed, per the brief.
  Also: `AddSection`'s dialog path never sets `AnimationDuration`, so uasset anim takes made that way report a length
  of 0 while the same file shown from disk reports its real length.
- `theatre_tools.json` was not regenerated (the `get_scene_data` docstring changed); regenerate deliberately before
  committing (CLAUDE.md).
- `DuplicateObject` drops the transient read-only flag. Only the uasset duplicate path could copy such a take, and that
  path is refused on a read-only scene.

**As built 2026-11-13 (the lead's four fixes; unbuilt, Python tested)**

Supersedes item 10 (every layer shown) and part of item 15 (activation refused) above.

- **Only the export is a take.** In a DCC version folder only `{seq}_{shot}_{prim}_anim_{version}.usd|usda|usdc` counts
  ({prim} = the take folder, {version} = the version folder; compared case-insensitively). Survey: bb3 on T: (sq01, 23
  exports) and its local copy (sq01 + sq02, 134 exports) all follow it, lower-case, prim = folder name, letter shots
  included (`sq01_0070A_chain1_anim_v001.usda`); no other project has DCC anim folders. Strays (local sq01/0010 only:
  `..._anim_v001__.usda` x2, `__sq01_0010_kattap1_anim_v001.usda`, `test.usda`) are listed per shot in
  `dcc_anim_ignored` (`file`, `prim_name`, `version`, `reason`) and printed; not a problem record. C++ consumes
  `dcc_anim_takes` and never filters files itself, so no C++ twin; the new key is ignored by older C++.
- **Anim take length, one rule.** `querylib.get_anim_file_length(file_path, shot_layer)` (read, agent-refused, so not
  in `theatre_tools.json`) returns `anim_file_time_range` with the shot root's fps found from any file of the shot.
  `UTheatreAnimTake::ReadAnimFileFrames` calls it; `AddSection` now sets `AnimationDuration` (FRAMES, inclusive) from it;
  `UTheatreShots::FillMissingAnimTakeLengths` (from `UTheatreTimeline::LoadShot`) fills takes saved with 0, in memory,
  no `Modify` / dirty. Covers character, prop and camera anim takes (`UTheatreAnimTake` in both lists). Units documented,
  nothing renamed: `AnimationDuration` = frames; sidecar `animationDurationSeconds` = seconds (unused for anim takes).
- **VCam button makes a VCam take.** `SCameraConsoleTimelineBar::OnAddTakeClicked(true)` creates `UTheatreVCamTake`;
  Controller keeps `AddTakeClass` (viewfinder injects `UTheatreCameraTake`; Blocking's bar hides the take sheet).
- **Read-only disk takes switch.** `UTheatreAnimTake::SetTakeActiveState` and `UTheatreShots::ActivateTakeForPrim` no
  longer refuse them; `RemoveTake` and every edit of file / sections / name still refuse. Agent decision: every
  USD-built timeline is locked read-only (`LockReadOnly`: lay's permission to save is off), and the saving atomics
  raised on `Save()` after a partial edit, so `load_skel_anim_to_layer` / `unload_skel_anim_from_layer` now swap the
  payload in memory only when lay may not be saved (nothing written; matches the lock's "edited in memory" contract).
  Also: an anim take (de)activated with no lay layer open now only flips its flag (was a Python call with an empty
  path). Not handled: a DCC take on a CAMERA prim (none exist in the data) activates through `import_camera_take`,
  which writes a new take file and would hit the same save refusal on a locked sequence.

## 17. Lead rulings 2026-11-16 (recorded by the main agent)

- **Waypoint payloads are not exported** (answer to the open one-way door before C1). Waypoint takes are no longer
  created (doc 118 ruling 1), so C1 writes no waypoint payload layout. Existing waypoint takes stay readable from their
  uasset only. This removes the payload-layout decision rather than making it.
- **Lock breaking: Cognito user pool `Imaginarium-prod` (id ending `9l2hfj`).** Not yet named: the GROUP inside that
  pool whose members may break locks (E2's lock-admin claim, `cognito:groups`). Proposed: a new group
  `showsync-lock-admin`, so lock breaking is not tied to a group that grants other rights. Until a group is named,
  nobody can break locks (as before).
- Still open: doc 117 slices (the quick fix and shot management on format 3), doc 118 (retire the + / import by copy).

## 18. A1 result: SMB race test RUN2 (2026-11-17, recorded by the main agent)

Laptop MVLLPT04 + a Windows Sandbox on the same laptop as machine B, `\\nas01\TheatreSandbox`, smb_race 1.1 (showsync's
exact CreateFileW call). Evidence: `.crew/spikes/114/RUN2/` (RUN1, superseded: `.crew/spikes/114/RUN1/`).

- **Exclusivity holds on every path form** (drive, UNC, mixed): 0 double winners in T1 (3000 rounds) and T2 (1000 lock
  acquisitions), 0 double creators and 0 forks in T3 (3000 rounds), no second create after 300 killed creators, every
  concurrent-rename blob intact. Gate criteria S1 S2 S3 B1 E1 PASS.
- **O1 (orphans): 767 empty records in T3** (drive 200, UNC 269, mixed 298). Each is a 0-byte name that only the round's
  loser tried; its create took ~15 ms instead of ~1 ms and reported AlreadyExists. Almost all come after the folder
  outgrew the SMB client's directory cache (~500 entries). Mechanism unproven. **Accepted (main agent; lead may
  overrule):** never a second owner; showsync waits `stale_bound_s` before burning a version or tombstoning a lock
  generation, so the cost is a 30 s stall on a same-instant collision. The tool prints INCONCLUSIVE for O1 alone; that
  is read as decided.
- **Cache facts for the design:** listing visibility ~9.9 s (DirectoryCacheLifetime), by-name read 11-14 ms, not-found
  cache ~4.9 s. `STALE_BOUND_S` stays 30 (tool suggests 20; machine B shared the laptop's NIC).
- **A1 passed, so ruling 2 (section 9) applies: v1 = trusted-network mode only; E2 (write service) and the
  service-mode clause of AC4 are v1.1.** (The E2 row in the slice table predates ruling 2.) Caveat: machine B was a
  sandbox on the same laptop. One 5d sitting with a real second machine (runsheet block 5) confirms it before v1
  ships; if that sitting fails, ruling 2's fallback applies (service mode back in v1 as the only mode). Building
  on trusted mode meanwhile costs nothing to undo: records are identical in both modes (doc 111 section 16).
- Rename-no-replace (T4a) double-succeeded 125/1000 (Samba check-then-rename): showsync only renames content-addressed
  blobs, where either rename is correct. Never use rename as a lock.
- Open: the NAS admin's `nas-settings.txt` (server-side CachingMode / DFS) for E1.

## 19. Phase B/C go (2026-11-17)

The lead said go after A1. Started in parallel: **B3** (upgrade 2 -> 3, theatre_py) and **C4** (worktree, showsync).
Their carry-forward notes are folded in here when they report.

**dprim unit key, for B4 (main agent decision, 2026-11-17; two-way until the first dprim record is written).**
A dprim unit has **three** name segments: `{proj}/dprim/{asset_type}/{name}/{hash16}`, e.g.
`cor/dprim/props/cube/3f2a9c01d4e5b678`. This matches doc 113 section 5's directory `dprims/{name}/{hash16}/` under
`publish/{asset_type}/`, and keeps the fixed-count rule (section 13: one unit's directory can never be a sub-path of
another's). `UNIT_KINDS["dprim"]` goes from 2 to 3 in B4, not now (no dprim record exists, and C4 is editing showsync
in parallel). Its one version is `000001`, committed put-if-absent without a lock (doc 113 section 5 point 2; the
lock-free path is B4's to add, section 13 "Commit"). Rejected: keying by `{name}` with the hash only inside the
manifest, because two kits with the same `kitVersion` but different bytes would then share one unit, which is the
failure doc 113 section 5 rejects.

**C4 worktree: BUILT 2026-11-17** (`C:\dev\python\showsync\src\showsync\worktree\`; showsync suite 385 passed,
126 skipped, re-run by the main agent; ruff clean; mypy strict clean per the implementer). Memory platform only: none
of it has run against the real share yet (block 6 covers the store, not the worktree).

- API: `checkout` (held / read-only, both write `checkout.json`; resumes after a crash), `checkin` (doc 111 section 11
  steps 1-7 from a journal, resumable at every step), `recover_broken` (section 14 step 5), `sync_broken_state`;
  building blocks `materialise`, `scan`, `snapshot`, `LocalLock`. Errors `WorktreeBusy`, `SessionOpen`,
  `LocalChanges`, `JournalConflict`, `FileUnstable`.
- New local formats (format 1 each; two-way but sticky: a later launcher must read them): `base.json` (+ sha256 per
  file), `grant.json`, `journal.json`, `.orphaned/<os_user>_<UTC>[_readonly|_preimport][-N]/orphan.json`. Doc 111
  section 9.5 updated. Audit `orphan.moved` carries counts only.
- Implementer decisions (agent, two-way): acquire journaled in `grant.json`, not `journal.json`; after a release
  `checkout.json` stays as `readonly` (never deleted; doc 111 sections 11 and 14 corrected); "read-only tree" means
  `checkout.json`, never file attributes (a read-only attribute breaks `os.replace`); materialise never overwrites
  local work (orphan by default, or refuse); import = create_unit + held checkout + checkin(kind=import); directory
  links in a unit are refused; the snapshot writes into `LocalBlobCache` directly (B1 has no add API).
- **For E1 (review when it lands):** `session_open` is a required callback; passing `lambda _: False` removes the
  guard against changing a tree Theatre has open. It must be backed by `session.json` + pid checks.
- **Visible change for dev scenes:** a failed held checkout leaves `.theatre_sync/` behind, so that tree then opens
  read-only (correct for AC1).
- **Known gap:** the scan's size + mtime fast path misses a same-size edit that also restores the mtime; `verify=True`
  catches it and nothing calls it automatically yet. Decide in E1 (e.g. verify before every check-in).
- Small B1 follow-ups: `store/fetch.py` does not cache the manifest locally (worked around via the journal);
  `LocalBlobCache` has no add API.

**B3 upgrade 2 -> 3: BUILT 2026-11-17, OFF until C1** (`theatre_py/python/stagelib/_scene_data_upgrade.py`,
`stagelib/diff_uasset_export.py` (dry run, agent-refused), `upgrade_scene_format.py` now runs steps in order;
`utils/scene_data.py` `write_shot_records`). Tests: 34 new; full theatre_py suite 3356 passed, 1 failed (pre-existing,
`test_blockout_style` CRLF, unrelated); upgrade + scene-data suites 117 passed, re-run by the main agent.

- **Gate:** a step runs only when `previous < target <= SCENE_FORMAT_VERSION`; the version is still 2, so today's
  behaviour is byte-identical (pinned by `test_unbumped_theatre_py_never_runs_the_step`). C1 bumps Python
  `SCENE_FORMAT_VERSION` and C++ `CurrentVersion` together; format 1 then runs 1 -> 2 -> 3 into one backup.
- **Export contract for C1: `theatre_uasset_export/1`**, pinned by golden files
  `tests/fixtures/uasset_export_sq78_v1.json` (+ `_empty_v1`); full shape in the module docstring. Strict keys
  (a waypoint payload key is refused, section 17), paths relative to the sequence folder, anim takes exported for the
  report but never registered (section 12). Two-way until December.
- **Second confirmation** (`USD_ONLY_CONFIRMATION_REQUIRED`, re-call with `usd_only_confirmed=True`) whenever ANY scene
  shot is missing from the export, and for an export with zero shots (an old build's auto-created empty uasset).
- **One-way once a sidecar is live (agent decisions):** take-id namespace uuid5(URL, "theatre:scene-data:take-id") =
  `8e5b48dd-4ca1-50ec-94a7-f5c1dfd65d2e`; the file part of the id key is the "./posix" relative path, case-folded.
- **Deviation from doc 112 5.3 (agent, two-way):** a usd-only shot stores no ActiveCamera / ShotPrims; C2 derives both
  on load, so a Python copy of the C++ CreateShot rule cannot drift from it.
- **Open:**
  - A3 bug: `utils/scene_data.py:130` normcases paths, so stored relative paths are lowercased on Windows
    (`./SH010/Take_A.usda` -> `./sh010/take_a.usda`). Harmless on NTFS, wrong on a case-sensitive share and in what is
    shown. Take ids are unaffected (they case-fold). Cheapest to fix before any format-3 sidecar is live.
  - Doc 118 R3 (copy outside anim takes in at the format-3 upgrade) conflicts with section 12; not built. Lead call.
  - Doc 112 5.4 `waypoint_payloads` is obsolete (now `waypoint_paths_not_exported`); 5.1's backup dir is picked by
    Python, which copies the export in as `uasset_export.json`.

## 20. 2026-11-18: go for everything; no network drives

The lead said "go for everything" (A3 path fix, C1, B4) and: "we don't have the network drives anymore so no tests can
be run".

- **No share = no share tests.** Blocked: runsheet block 6 (contract tests on the share), the real-second-machine 5d
  sitting (section 18's pre-ship confirmation), and anything in E1 against a real share. Everything built from here is
  verified on showsync's memory platform and local temp dirs only. **v1 trusted-network mode now rests on one sitting
  with machine B on the same laptop.** That stays a v1 ship blocker (main agent): if the drives are gone for good rather
  than for now (lead 2026-11-18: temporary, back 2026-11-19), the transport choice in doc 111 (SMB share as the store) is reopened, and nothing SMB-specific should
  be built until it is. C1 and B4 are not SMB-specific.
- **A3 path-case bug: FIXED 2026-11-18** (main agent, `theatre_py/python/utils/scene_data.py`): stored paths keep the
  file's own case; only comparisons case-fold (`normalised_path`), via new `_real()`. Also the `dcc_anim_ignored` list.
  Take ids unchanged (they case-fold the path themselves). No sidecar was live, so no data to fix. Test updated (it
  asserted the bug) + `test_relative_asset_keeps_the_files_case`; scene-data + both upgrade suites 99 passed.
- **Doc 118 R3 (copy outside anim takes in at the format-3 upgrade): NOT built (main agent).** The lead's section 12
  ruling keeps anim takes out of the upgrade and is newer than R3; "go for everything" did not reopen it. If outside
  takes must come in, the place is an explicit, user-run import (C2's "Found on disk"), never the upgrade.
- Started: C1 (uasset exporter + format 3; the live theatre_py stays at `SCENE_FORMAT_VERSION = 2` until the lead has
  built, then `.crew/scripts/c1_enable_format3.py` flips it) and B4 (previz versioning + publish).

**B4 previz versioning: BUILT 2026-11-18, OFF** (showsync `worktree/publish.py` `publish_dprim` /
`publish_assembly_version`, `commit(require_version=)`, `VersionUnavailable`, `UNIT_KINDS["dprim"] = 3`,
`content_digest`; theatre_py `assetlib/publish_assembly.py`, `assetlib/ensure_dprim.py`, `stagelib/_wrapper_layers.py`,
`utils/content_digest.py` + `utils/sync_lock.py` (copies of showsync code: the editor's Python 3.11 cannot import
showsync, 3.13), `primlib/add_asset.py` guard). Re-run by the main agent: showsync 401 passed 126 skipped; theatre_py
B4 + publish + dprim suites 101 passed. `theatre_tools.json` regenerated (2 descriptions only). Old layouts (flat v000,
`dprims/{name}/`) still read; fixture tests for both.

- **Two switches (main agent):** the implementer gated B4 on `SCENE_FORMAT_VERSION >= 3` only, so C1's format flip would
  also have turned it on while placing a versioned assembly still refuses (C3). Added `_wrapper_layers.
  PREVIZ_VERSIONED_LAYOUT_ON = False`: B4 writes only when both are on; C3 flips it. Test
  `test_format3_alone_does_not_turn_the_layout_on`.
- **Implementer decisions (two-way unless noted):** content digest = sha256 of canonical `{format:1, files:[path,
  sha256, size]}` over final bytes, not the manifest hash (circular: the unit name holds the hash); no
  `theatre:dprim:contentHash` stamp in USD (stamping changes the hashed bytes; doc 113 section 5 contradicts itself);
  a torn dprim version 1 is stepped over (up to 16), after RUN2's orphans; `theatre:previz:layoutVersion = 2` stamped
  from B4 (one-way per version: published versions are immutable); a failed versioned publish deletes its staging dir;
  the draft crate keeps `_v000`. Lock read from `{asset}/.theatre_sync/checkout.json`; with no identity until D1 a
  managed assembly always refuses, an unmanaged one publishes.
- **ACCEPTED by the lead 2026-11-19 ("ok on the dprim change"); changes ratified ADR 44:** new dprim placements always write the hashed path, so the "frozen copy"
  becomes per placement, not per project: after a kit update, new placements get the new kit, old ones keep theirs.
- **Out of date:** doc 113 section 5 (stamp vs final-bytes hash, R6 manifest hash), section 6 (legacy adoption as
  version 0 vs store versions from 1; legacy `dprims/{name}/` now contains hashed sub-units, so D3 adoption must exclude
  16-hex subdirectories), doc 111 unit table + 10.4 (dprim key, `head/000001` strictly).
- **Open:** nothing calls the store yet (assembly commit is returned only, doc 113 Q3; dprim publish at check-in is
  E1); with the switch on, `ensure_dprim` copies and hashes the kit item on every placement (slower big batches);
  ingest-app acceptance of `v{NNN}` (Q1); in-editor rename of a `v{NNN}` dir while USD holds layers is untested.

**C1 uasset exporter + format 3: WRITTEN 2026-11-18, UNBUILT, OFF by default.** C++ `Private/Usd/TheatreUassetExport.h/.cpp`
(writes `theatre_uasset_export/1` byte-identical in layout to Python's `json.dumps(indent=2)`; in-memory scene uasset
first, else loaded read-only; to `Saved/Theatre/SceneUpgrade/`, deleted on success / decline), `TheatreSceneFormat`
(`CurrentVersion = 3`, `RunUpgrade(path, Ask|Confirmed|Refuse)`, second-confirmation Yes/No dialog defaulting to No;
console `Theatre.Scene.Upgrade [path] [usd-only]`, without the flag it writes nothing), tests
`Theatre.SceneData.UassetExport(+Rules)`, `Theatre.SceneFormat.SequenceDir`, `.Format3`; `Theatre.uplugin` Version 2,
theatre_py `THEATRE_BUILD_MAX = 2`. Scripts `.crew/scripts/c1_enable_format3.py [--revert]` (also raises
`THEATRE_BUILD_MIN` to 2) and `c1_undo_format3_upgrade.py`. Run sheet `.crew/RUNSHEET-2026-11-18-c1-format3.md`.
Re-run by the main agent: scene-format, scene-data, upgrade and previz suites 194 passed at format 2 AND forced 3.

- **Format 3 behind a console variable (main agent):** as written, building C1 made every format-2 scene offer an
  upgrade that theatre_py (still 2) answers with "behind", and an upgraded scene opens read-only until C2's save half
  exists. Added `TheatreSceneFormat::ActiveVersion()` = 3 only when `Theatre.SceneFormat.Format3 1`, else 2; every
  offer / classify / upgrade use reads it (the constexpr stays 3 = what the build CAN write); the export runs only at
  3. With it off a format-3 scene opens READ-ONLY as newer. Default flips with C2.
- **Implementer fix, real bug:** `primlib/_take_trs_upgrade.py` converted on re-record only when the sequence format
  EQUALLED `SCENE_FORMAT_VERSION`: at 3 every format-2 sequence would silently stop converting. Now `>= 2`
  (`scene_format.TRS_SCENE_FORMAT`), with a test that failed on the old code.
- **Implementer fix:** the 2->3 duration check flagged every C++ float duration (100 frames @ 24 = 4.1666665 s).
- **Export repairs (implementer; accepted by the main agent, two-way until the first real sidecar):** a section with no
  id or a repeated id gets a deterministic id from seq|shot|take|index; a take whose prim is not an absolute prim path
  is left out and logged (not a refused upgrade); a second take object with the same name exports under its object
  path. An anim take's `LastImportedTakeFilePath` is used only when absolute (skeletal targets store "True"/"False").
- **B4 vs format 3:** 21 previz tests failed at a forced format 3 because B4 switched on with it. Fixed by B4's second
  switch (above) plus pinning two legacy tests to 2.
- **Still open:** section 14 item 13 (a new sequence at format 3 gets no sidecar; `create_scene_stage`) — C2's or a
  small follow-up, must land before format 3 goes on by default; the uasset is keyed by sequence name only (same
  name in two projects shares one, as C2); a modal from a notification button is untested in Theatre.exe; nothing
  compiled yet (most likely nits per the implementer: `<charconv>`, the `FJsonSerializer::Serialize` overload).
- **Doc 112 out of date:** 5.1 (file handoff, Shots list, in-memory first), 5.4 `waypoint_payloads`, 5.5 golden has no
  waypoint payload, 6.2 / S3 newer -> read-only was built in A0, section 1 LastImportedTakeFilePath, F7 float durations.
- The implementer ran one read-only `git config core.autocrlf` (against the no-git rule); nothing else.

## 21. Beta build: scene format 3 + scene data in USD (lead 2026-11-19)

Lead: "roll in the scene format upgrade and uasset deprecation. i want to hand a build out which has those features".
Main agent decisions (two-way unless noted):

- **The beta = A3 + B3 + C1 + C2 save half (save to USD first, uasset refreshed; divergence warning + explicit import;
  section 14 item 13).** "Found on disk" takes only if done in time. **Previz (B4/C3/D3) is OUT**: it has its own switch
  (`PREVIZ_VERSIONED_LAYOUT_ON`) and its own `theatre:previz:layoutVersion` stamp, so it does not need to share the
  scene format bump. This amends the "format-3 bundle" note under the Phase C table.
- **One switch, in theatre_py:** C++ `ActiveVersion()` = min(`CurrentVersion`, what theatre_py writes, asked once per
  session); CVar `Theatre.SceneFormat.Format3` becomes a kill switch (default 1, 0 = force 2). The beta is turned on by
  shipping theatre_py with `c1_enable_format3.py` applied (format 3, build MIN 2) and off by `--revert`, no rebuild.
- **One-way for anyone who upgrades:** an upgraded scene is format 3 (an older build opens it read-only); the sidecar
  shape, take-id recipe and export contract become permanent with the first artist's upgrade. Rollback per scene =
  `c1_undo_format3_upgrade.py` (restores master from the upgrade's backup) + the uasset, which every save refreshes;
  being verified by the C2 implementer.
- **Gate before handing it out:** lead build -> C1 run sheet + the C2 run sheet on cor sc_02 -> one format-1 upgrade
  -> flip theatre_py -> ship plugin and theatre_py TOGETHER (build 2 refuses an older theatre_py).

**C3 previz pins: BUILT 2026-11-19, OFF (not in the beta)** (theatre_py `querylib/list_previz_pins.py`,
`querylib/list_assembly_versions.py`, `stagelib/update_previz_pin.py` (write-stage + THEATRE_AGENT_REFUSED, doc 113
section 7), `querylib/_previz_pin_scan.py`; `add_asset(previz_version=None)`; `report_asset_back_references`
`by_version`; skill `assembly-publish` branches on `versioned_layout_enabled`). `theatre_tools.json` 270 -> 272
(`list_previz_pins`, `list_assembly_versions`; `add_asset` gains `previz_version`). Re-run by the main agent: previz +
placement suites 111 passed; implementer: 222 passed at format 2 and forced 3, full suite 3425 passed.

- **A pin = the version in the payload path only** (doc 113 section 2). `theatre:previz:manifestSha256` (doc 115
  section 5 reconciliation 2) NOT authored: main agent agrees, it is additive later and theatre_py has no store
  manifest hash; reconciliation 2 is amended accordingly.
- Switch off: placement as before (a versioned assembly refused; `previz_version=0` = legacy tree). `update_previz_pin`
  edits master in memory (no save) after a backup to `.theatre_backup/<UTC>/master/`; checks the scene lock only when
  `.theatre_sync/` exists (D1 should take that over).
- **Not safe to flip after C3:** needs D2 (missing-pin alarm, an update action, undo), D3 (adoption; must skip hashed
  dprim subfolders) and store wiring (commit assembly versions, scene deps) — else another machine gets an empty prim.
- Doc 113 out of date: section 4 signature lacks `allow_older`, "one undoable step" is D2's; section 3 back-refs are
  per version interface; section 7 "local store index" does not exist (head from `checkout.json`); section 6 fixture (a)
  assumes D3.

**C2 save half: WRITTEN 2026-11-19, C++ unbuilt** (theatre_py `utils/scene_data.py` `merge_editor_shot_record` /
`save_editor_shot_record`, `stagelib/save_shot_data.py` + `stagelib/import_scene_data.py` (agent-refused),
`querylib/get_scene_format_version.py`, `create_scene_stage.py` item 13; C++ `Usd/TheatreSceneDataSave.*` (the one save,
uasset refresh, stale-timeline guard, import, `Theatre.SceneData.Import`), `TheatreSceneDataLoad.*`, `TheatreSceneFormat.*`,
`TheatreTimeline.cpp` (all saves via `SaveShot`), `STimelineOutliner.cpp` (Found on disk), tests
`Theatre.SceneData.Save.*`, `Theatre.SceneFormat.ActiveVersion`; `.crew/scripts/c2_check_scene_data.py`). Re-run by the
main agent: save + scene-data + 2->3 suites 113 passed at format 2 and forced 3; implementer full suite 3484 passed both
ways (1 known CRLF failure). `theatre_tools.json` regenerated by the main agent: +`get_scene_format_version`, nothing else.

- `ActiveVersion()` = min(CurrentVersion, theatre_py's format, floor 2), asked once per session; CVar = kill switch.
- Rollback: undo script REWRITTEN (it used to copy the pre-upgrade master back, losing post-upgrade master work): now
  restamps 3 -> 2 in place and moves the sidecar to `.theatre_backup/<UTC>_rollback/`. Lost to the format-2 timeline:
  saves made while the refresh was held, Python-registered takes not yet saved from the editor, refused stale edits,
  ids / dismissed list.
- Implementer decisions (two-way unless noted): merge-safe save (deletes only takes in the editor's base id set);
  new takes get the upgrade's id recipe; uasset refresh = duplicate of the in-memory shot stamped
  `SourceSceneDataRevision` (doc 112 3.3/3.4 shape, one-way); refresh held while a stamp-less uasset differs, until
  import; missing sidecar = soft lock (scene-data saves refused, USD saveable; deviates from doc 112 "read-only");
  no lock after an in-session upgrade (a timeline loaded from the uasset refuses saves until re-entry).
- **Beta blockers found:** (1) shot add / delete / rename / duplicate / move / resize / split are REFUSED on format-3
  scenes (doc 117 work); (2) `UTheatreSceneDataLibrary::ReloadShotSceneData` does not exist, so Niepce / Python
  `register_camera_take` at format 3 is invisible until a reload. Both handed to one agent 2026-11-19 (main agent).
- Risks: nothing compiled; `DuplicateObject` + `SavePackage` refresh untested in the editor; each take click = one
  sidecar write + two package saves (unmeasured).
- Out of date: doc 112 3.1 row 2, 3.3, 3.4, S4; this doc section 14 items 2, 11, 12, 13 and the RunUpgrade reword are DONE.


**Beta blockers: DONE 2026-11-19, C++ unbuilt.** Re-run by the main agent: shot-record + save + scene-data + both
upgrade suites 144 passed at format 2 and forced 3; implementer full suite 3501 passed both ways (1 known CRLF
failure). Tool surface unchanged (new handlers are agent-refused). Run sheet in the implementer's report, scripts
`.crew/scripts/beta_reload_check.py`, `beta_shot_records.py`.

- **Python-registered takes at format 3:** new `UTheatreSceneDataLibrary::ReloadShotSceneData(ShotName, bOutReloaded)
  -> FString` (`Theatre/Public/Statics/TheatreSceneDataLibrary.h`), `utils/ue_bridge.reload_shot_scene_data`; format 2
  still `AdoptCameraTake`. **Bug fixed in the C2 save:** the returned save base included others' takes, so every
  Niepce take was dismissed by the editor's next save. `register_camera_take` at format 3 no longer overwrites the
  shot's ActiveCamera (matches format 2's AddTakeForPrim).
- **Shot edits at format 3:** add / delete / rename / duplicate / move / resize via `ApplySceneDraftToSceneData`
  (format-2 body untouched), ordered by the pure `PlanShotStructureApply` (additive steps, then the playlist as commit
  point, then deletions); new agent-refused `stagelib.create_shot_record`, `copy_shot_record` (new shot / take / section
  ids, ruling 15.3), `move_shot_record` (ids kept), `remove_shot_record`; `write_shot_records(remove=)`. Sanitised-name
  collisions refused at format 3 (doc 117 risk 10); `/Game` uassets no longer consulted for names (risk 12).
  `Theatre.Shot.Create` fixed (doc 117 item 14; the one change also visible at format 2).
- Implementer decisions (two-way): format-3 Apply is all-or-nothing (reverse rollback, draft kept); a rename's record
  moves BEFORE the playlist (the writer refuses one id in two records) - a crash between leaves the old name in the
  playlist with no record; **delete removes the shot's record** (lossy, as format 2 deleting the shot uasset; folder
  kept, not a shot per ruling 15.1); split refused at format 3; undo = the draft (Discard), no FScopedTransaction;
  exit_shot unchanged (passes on the beta path).
- Open: `Theatre.RebuildSceneClips` / `RepairShotCameras` still walk `/Game` uassets (doc 117 risk 9): with a held
  refresh a deleted shot's uasset survives and Repair could put it back in the playlist - tell beta users not to run
  them on format-3 scenes. Add / resize still use `create_shot`'s env-built path (risk 6). Per-click re-read cost
  unmeasured. Flaky by test order: `test_m5_camera_takes::test_both_reads_leave_every_layer_dirty_flag_unchanged`.

**Beta run sheet: PASSED 2026-11-19 (lead, cor sc_02 + sc_03, blocks 0-9; restored and verified identical to backup).**
Upgrade 2->3 (8 shots, 11 takes) and 1->3 (sc_03: NO shots, master path only); saves USD first then uasset stamp
(~25 ms + ~7 ms per click vs ~2.5 s existing take switch); import; Niepce registration ALL PASS; create / rename /
duplicate (sh005: 3 takes -> new shot, take and section ids, files re-pointed to the copy) / move / resize / delete;
missing sidecar + rebuild (byte-size identical to the original).

- **Fixed after the run (unbuilt):** every "leave the shot and re-enter Shot Design" notice said the wrong thing:
  re-entering Shot Design does not reload the timeline (it loads once, when its widget is built); LEAVING A SHOT does.
  Now "Enter any shot and leave it (or restart Theatre)" (TheatreSceneFormat.cpp, TheatreSceneDataSave.cpp x4,
  TheatreTimeline.cpp). Saves were refused meanwhile, nothing lost.
- **Known, not fixed for the beta (main agent):** right after an upgrade, a take the upgrade registered from a shot's
  layout or from disk (never in the uasset, e.g. an `import_camera_take` camera) shows a persistent "older Theatre data
  differs" notice and holds the uasset refresh, because the uassets are unstamped. The real fix stamps the uassets at
  upgrade time (new package-save code in the upgrade path: not before a handout). Beta users: click "Import from
  older Theatre" (adds nothing, releases the hold).
- **Cleanup:** take names stored as the literal "None" (FName None via ToString, every C++ writer and reader alike, so
  it round-trips); a future fix must read "None" == empty. First take click after an import saved twice (harmless).
- **Untested:** 1->3 on a format-1 sequence WITH shots (sc_01 / sc_04); a take click while the sidecar is missing
  (the REFUSED line; same guard as the stale-timeline refusal, which was seen).

## 22. Docs reconciled 2026-11-20

The design docs now describe Theatre 4.0.0. Each carries "Updated 2026-11-20 to match Theatre 4.0.0" in its header. The
"out of date" notes in sections 14, 16, 19, 20 and 21 above are fixed as follows (the notes themselves are left as written).

| Out-of-date note | Fixed in |
|---|---|
| Doc 112: 5.1 file handoff, Shots list, in-memory first; 5.4 `waypoint_payloads` -> `waypoint_paths_not_exported`; 5.5 golden has no waypoint payload; 6.2 / S3 newer -> read-only built in A0; section 1 `LastImportedTakeFilePath`; F7 float durations; 3.1 row 2; 3.3; 3.4; S4; 5.3 usd-only stores no ActiveCamera / ShotPrims (section 19 deviation) | Doc 112, rewritten (sections 1, 3, 4, 5, 6; its last table maps each note) |
| Doc 112 sections 1, 2.3, 2.4, anim take note, 7 (the section 16 edits) | Doc 112, sections 1, 2 and 11 |
| Doc 113: section 5 stamp vs final-bytes hash, R6 manifest hash; section 6 adoption as version 0 vs store versions from 1, and the 16-hex subfolder exclusion for D3; section 4 `allow_older`, undo is D2's; section 3 back-refs per version interface; section 7 no local store index; section 6 fixture (a) assumes D3 | Doc 113, rewritten (sections 2-7 and 9). Its final section 12 is reserved for the D2 / D3 "As built" notes |
| Doc 111: unit table, 10.4 (dprim key, `head/000001`); sections 9.5, 11, 14 (C4) | Doc 111: unit table, 4.1 example, 10.1, 10.4 and the status line fixed now. 9.5, 11 and 14 already carried the C4 corrections (checked) |
| Doc 117: beta blockers (`ApplySceneDraftToSceneData`, `PlanShotStructureApply`, the shot-record handlers, risks 6, 9, 10, 12, `Theatre.Shot.Create`); `RebuildSceneClips` / `RepairShotCameras` being changed to refuse on format-3 scenes (4.0.1) | Doc 117, rewritten (sections 2, 5, 6) |
| Section 14 items 2, 11, 12, 13 and the `RunUpgrade` reword | Done in code (section 21); described in doc 112 sections 3 and 4 |

Not changed: docs 119 and 120, `.crew/RUN-STATE.md`, CLAUDE.md, `theatre_tools.json`, any code. The agent skills needed no
change: `theatre_py/skills/assembly-publish` already branches on `versioned_layout_enabled`, and no skill describes scene
data, shot creation or camera take registration. The plugin's `.claude/skills/assembly-publish/SKILL.md` is an older copy
without that branch (correct for 4.0.0's default, out of step with theatre_py's).

Contradictions found while reconciling (each is listed in the doc it affects): the timeline model is still keyed on
`MVL_SCOPE` (doc 112 section 9, doc 117 risk 6); `TakeUsdPath` is a live field, not "no reader" (doc 112 section 1); the
shot file tools are still not agent-refused (doc 117 risk 7); the store cannot commit a legacy previz tree as "version 0"
(doc 113 section 2); comments in `upgrade_scene_format.py`, `_scene_data_upgrade.py` and `theatre_compat.py` still say the
format is 2 and MIN is 1.

## 23. Lead rulings 2026-11-20 (recorded by the main agent)

- **4.0.0 is deployed** (format 3 by default). `Theatre.uplugin` `VersionName` = "4.0.1" for the next build; `Version`
  = 3 (main agent: 4.0.1 changes a C++ -> Python call, `import_camera_take register_take`; theatre_py MIN = MAX = 3, so a
  4.0.0 / 4.0.1 mix is refused at load instead of failing on camera takes).
- **4.0.1 =** Rebuild / Repair refused on format 3; uassets stamped at upgrade; "None" take names read as empty; one
  save after an import; `import_camera_take` registered at format 3; run sheet incl. missing-sidecar click and cor sc_01
  1->3 with shots.
- **Stop writing uassets = 4.1.0** (one-way per scene; also needs the `MVL_SCOPE` uasset fallback in `LoadSceneFromUsd`
  gone first, docs pass finding 2).
- **Previz (D2, D3, store wiring) and sync go ahead now.**
- **The new Valkyrie = showsync** ("use showsync itself for the transfers"). Not a third package.
- **AWS:** final form = studio and offsite at once. v1: no S3 (locks maybe later, behind the service). v1.1: client
  delivery. v2: remote artists + offsite copy.
- **Write service (E2) is v1** (lead: "prefer service"), Windows service under a gMSA, no password anywhere; this
  supersedes "service mode out of v1" (section 9 ruling 2). IT setup spec: doc 127. Locks stay on the NAS behind the
  service, so a later move of locks to AWS changes the service, not clients.
- **Old Valkyrie service-account password: not rotated now** (lead's call; it is in git beside its key).

- **Built 2026-11-20 (C++ unbuilt; Python, showsync, launcher tested):** 4.0.1 fixes; previz D2 / D3 / store wiring / F3
  (switch still OFF; converter re-pins byte-identical adopted placements to v001); D1 Theatre read-only + session (+ no
  file written while viewing a read-only scene); E2 write service (showsync_service, stdlib HTTPS, gMSA); E1 launcher
  (mvl_launcher `services/sync/`). Run sheets `.crew/RUNSHEET-2026-11-20-{4.0.1,previz,sync-d1,launcher-e1}.md`.
- **Main-agent decisions 2026-11-20 (two-way unless noted):** build number 3 (4.0.1 changes a C++ -> Python call);
  `time_offset` ignored with a warning until implemented; machine id = Windows `MachineGuid` (ONE-WAY at the first real
  lock; cloned VMs must be sysprepped); lock-free dprim publish through the service (content digest must match the
  unit name; a torn `000001` is stepped over); 50 GiB per-blob cap, no quota / GC in v1; "Abandon import" releases the
  lock and keeps every file; an abandoned unit's `unit.json` stays and a unit with no version and no lock reads as
  unmanaged, so anyone may re-import that name (amends doc 111 section 15 "a second importer is told who imported it").
- **Go-live order:** existing scenes reference legacy dprims / previz drafts, so previz must be switched on and the
  layout converter run before they can be imported into sync. Until then only gen63 / gen63a `sc050` is clean.

## 24. Interim store for the first test release (lead 2026-11-25, recorded by the main agent)

Lead: "for the first test release: put the store in T:\.theatre-store <- everyone has write access here and it will make
on-floor testing possible faster ... everything else remains the same." IT builds the real deployment (doc 127) in
parallel.

- **Store:** `T:\.theatre-store`, **trusted mode** (`store.json` `mode: trusted`; doc 111 section 16). Clients write
  directly; there is no write service. The admin check on a lock break is in the launcher UI only (D6 accepted this).
- **Launcher** (`mvl_launcher/services/sync/settings.py`): an empty `showsync.store_root` now means
  `INTERIM_STORE_ROOT` (`T:\.theatre-store`), so the release turns sync on for every machine, including ones whose
  `config.json` was seeded before; `off` (config or `MVL_SHOWSYNC_STORE`) turns it off. `check_store_root` still refuses
  every path under `PROJECTS_ROOT_DIR` except exactly `<root>\.theatre-store`. Tests updated (393 passed).
- **Amends doc 111 section 4** ("not under the `T:` published asset tree") for this one folder, for the interim only.
- **Before the release (lead):** `python scripts\showsync_site.py init T:\.theatre-store` once (creates `store.json`,
  trusted mode).
- **Going to service mode later (my recommendation, not yet ruled):** keep the store where it is. Deploy the
  service, flip `store.json` `mode` to `service`, and break ACL inheritance on `T:\.theatre-store` (gMSA Modify,
  artists Read). Doc 111 section 16: no data migration. Moving it to a new share instead means copying the folder and
  re-pinning every launcher to the new root.
- **Risks accepted for the test:**
  - Any artist can delete or edit store files from Explorer. Immutability depends on people leaving it alone.
  - The two-machine race test (doc 114) has run from ONE machine only (section 18). The floor test is the first
    multi-machine run.
  - The launcher does NOT yet check Offline Files (doc 111's CSC row says it should). Offline caching of `T:` on a
    laptop can let two machines both "win" the same lock. IT must confirm caching is off for the `T:` share.
- **Lead answers 2026-11-25:** "no one caches T: for offline use" (Offline Files risk closed for the interim; the
  launcher check is still owed before any site that does cache). Deletions: "a risk i'm willing to live with for the
  alpha release". Sync on by default for every launcher user: "fine with this". Still open: running the two-machine
  race test before the release, which is optional.

## 25. Previz go-live tooling, all projects (2026-11-25, built by the main agent's crew, NOT RUN on real data)

Census (read-only, all of C:\projects): 7 of 20 sequences ready (all empty ones); 391 drafts behind 616 placements
(cor 370); none ever published; every draft flattens. The layout converter never touched drafts, so a new handler was needed.

- **Built:** `utils/sync_readiness.py` + `.crew/scripts/sync_readiness.py` (read-only report + `approvals.json`: per
  scene rows pin each draft's content hash, per-draft rows override); `utils/previz_golive.py` +
  `.crew/scripts/previz_publish_drafts.py` / `previz_convert_scenes.py` (dry run by default; `--apply` refuses while
  Unreal/Theatre runs, with the switch OFF, on managed scenes, unsaved master, the un-adopted v000 order trap, or a
  draft edited since approval); new `stagelib.promote_draft_placements` (agent-refused; master only; draft -> `v{NNN}`,
  blockoutState placeholder; proof = same gprims + world bound within 0.1 cm (main agent's tolerance), else master
  restored). Classifier fixes in `utils/sync_deps.py`: relative paths anchored to their layer; Route bake provenance
  lists are info, never a refusal; published-root test by real path (UNC / drive spelling).
- **Rehearsal on copies** (cor sc_01, bb3 sq01, gen63 sc02): 23 drafts published + promoted, 0.0 cm bound change,
  re-runs no-ops. 26 new tests; theatre_py suite 3718 passed, 1 pre-existing failure (a CRLF style json).
- **Lead order:** flip `PREVIZ_VERSIONED_LAYOUT_ON` in shipped theatre_py -> readiness + approve -> publish -> convert.
- **Findings:** bb3 sq01's local catalog copies are NOT twins of T: (12 of 13 differ; some depend on `P:`), so it waits
  for the catalog unit kind (doc 133 8c). Flattened shot clips and masters hold absolute `C:/projects/...` paths inside
  the scene: sync works only while every machine's RootPath is `C:/projects`.

## 26. Dev override `-TheatreDevNoLocks` (lead 2026-11-26, built by the main agent, UNBUILT C++)

Lead: devs run Theatre without the launcher and need a command-line override (like `-showprojectpath=`) that turns the
lock / read-only checks off.

- **Scope:** only MANAGED scenes (`.theatre_sync/` present) were ever read-only without the launcher; unmanaged scenes
  were always writable. With the flag, a managed scene that would open read-only for a show sync reason opens WRITABLE,
  reason `dev_override`, amber viewport badge, one warning per sequence in `LogTheatreSync`.
- **Nothing reaches the launcher (my call):** under the override Theatre writes NOTHING into `.theatre_sync/` - no
  session.json, no clean-close marker, no deps.json (Theatre.Sync.Prepare writes to `Saved/Theatre/Sync/` instead), no
  "save before check-in" close prompt, no lock-lost watcher. So the launcher never checks dev edits in and never sees
  the session. Consequence: a launcher started while such a Theatre is open does not know it is open.
- **Not bypassed (my call):** a scene made with a newer Theatre stays read-only (writing it with older code corrupts it,
  which is a different safety); previz ASSEMBLY publishes into a managed assembly stay refused (a local-only `v{NNN}`
  takes a number the store will give someone else: pins diverge across machines).
- **Code:** C++ `TheatreSync::IsDevLockOverride()` (`Public/Sync/TheatreSyncAccess.h`, `FParse::Param`, read once);
  `TheatreSync.cpp` Evaluate / EnsureSession / badge / Poll / close guard / Prepare. theatre_py
  `utils/sync_access.dev_lock_override()` reads the same token from `unreal.SystemLibrary.get_command_line()`; tests in
  `tests/test_sync_access.py` (5 new).
- **Risk the lead owns:** a dev's edits to a managed scene under the flag diverge from the store; the next launcher
  refresh / import of that scene may overwrite or orphan them. The badge says so.
- **Badge moved to the window title bar (lead 2026-11-26, UNBUILT):** the show sync badge (green / red / amber) now sits
  in Theatre.exe's main-window title bar, left of the window buttons, via the stock `IWindowTitleBar::
  UpdateBackgroundContent` on `FGlobalTabmanager::GetRootWindow()` - plugin-only, no launcher (Theatre.exe) change. Falls
  back to the old viewport overlay only when the window has no Slate title bar.

- **Launcher dev build override (lead 2026-11-27, "yes, add the override"; built, launcher tests 485 passed):** the
  first real sc01 import ran the INSTALLED Theatre 4.0.0 (2026-11-20), which writes no `session.json` / `deps.json`:
  sc01 went in as v1 with `requires: []`, `deps_verified=false`, no environment / previz committed (11 MB store).
  `mvl_launcher/core/config.py` `_dev_override`: `MVL_DEV_ENGINE_ROOT` replaces the `engine` part (exe, plugin Python,
  Blockout Kit), `MVL_DEV_THEATRE_PY_API` the `api` component; unset = unchanged; printed at launcher startup.
- **FIRST REAL ENVIRONMENT CHECK-IN, PASS (2026-11-27, lead's dev build via the override, `T:\.theatre-store`):** gen63
  sc01 after the go-live run (format 2 -> 3 upgrade, previz versioned layout ON, SUV draft published v001 + promoted
  with 0.0 cm bound change, 2 legacy dprims converted). Launcher: "Checked in environment desert v001", "Committed
  previz ... suv_fullsize_yfwd v001", "Published 2 blockout primitive(s)", "sc01: checked in (v2)". Store read back:
  sc01 v2 (203 files, deps verified) requires suv v1, manny dprim, rifle dprim, desert v1 (49 files). No crash on
  close (the earlier crash was the installed 4.0.0's shutdown). **Fetch side PASS (same day, one machine):** sc01 and
  the desert moved aside, sc01 opened from the launcher: both materialised (sc01 v2, desert v1, 49 files), byte-
  identical to the originals except sc01's `.theatre_backup/` (local-only, correctly not synced). A real second
  machine is still the floor test.
- **Launcher "Finishing up" overlay (lead 2026-11-27, tested OK the same day):** after Theatre exits, a non-dismissable
  overlay (`widgets/busy_overlay.py`) blocks the launcher while the agent host / MCP stop and show sync checks the scene
  in (controller `closing_changed`, emitted before the outcome so a crash / failure dialog is never under it); opening
  a scene is refused meanwhile. No "continue in background" option.
- **`PREVIZ_VERSIONED_LAYOUT_ON = True` shipped (lead flipped it 2026-11-27, go-live step 1):** 20 theatre_py tests
  assumed the old default (legacy flat layout + the "switch is off" guard). Fixed in tests only: `tests/conftest.py`
  pins it off for the five legacy-layout modules, the `ensure_dprim` concurrency worker pins it in its child process,
  the guard is now `test_the_live_switch_is_on`. Suite: 3904 passed, 1 pre-existing CRLF style-json failure.

## 27. Locally generated assets: AI Genesis meshes, terrain builder chunks (lead 2026-11-26, recorded by the main agent, NOT BUILT)

Lead: AI Genesis (tripo / fal / ...) and the coming terrain builder write finished-format assets into the LOCAL
`publish/` tree; they are not on `T:` at first (maybe never), and show sync must carry them. Today such a path is
`outside_unit` in `utils/sync_deps.py`, so a scene using one is REFUSED at check-in.

- **Lead answers:** (1) references are relative; the lead is moving `T:` references to relative ones, downloading the
  asset locally when it is missing (= doc 132 section 8 copy-on-add). (2) Names come from the warehouse. (3) Size: ~200 MB
  of mesh, a few GB with shaders and textures.
- **My call: no new unit kind. Generated assets use the `catalog` kind already designed in doc 132 section 8.3 / doc 133
  slice 8c** (content-addressed `publish/{type}/{category}/{asset}/{hash16}/` + `theatre_catalog.json`, publish-once, no
  lock). A different content is a different directory, so two users can never collide on one name and nothing is ever
  overwritten; a re-generation is a new `{hash16}`. My earlier proposal (a fifth kind with assembly rules + a lock) is
  withdrawn: it duplicated this.
- **What the generators must do:** write into that exact layout through the same staging + one-rename finalize
  (`assetlib.catalog_copy`, doc 133 8a), with the digest from `utils/content_digest` (golden vector shared with
  showsync; a re-implementation must pass it), and a `theatre_catalog.json` carrying the warehouse `asset_id` /
  `version_ids` (register in the warehouse first). Every dependency inside `{hash16}/` (closure check), relative.
- **Terrain (checked 2026-11-26 on `C:/projects/gen63/publish/environments/desert`): it is an ENVIRONMENT, not a
  catalog asset.** The exporter writes `environments/{cat}/{cat}/{cat}.usda` (the `ensure_env_assembly` root shape: one
  `prepend payload` + `xformOp:translate` per chunk) plus one studio-layout asset per chunk (`dtchnk_XXYY/`, variant
  `terrType=base`, `geo/v001/*.usdc`); desert = 16 chunks, 113 MB, mesh only. Scenes reference it relatively
  (`../../../environments/desert/desert/desert.usda`, gen63 sc01 / sc02). So it is the existing `environment` unit
  (`{proj}/environment/desert`, whole category = one unit, so a fetch can never mix chunks of two exports). My
  `publish/terrain/` proposal is withdrawn.
- **Gap found: the environment unit is only half built.** theatre_py `sync_deps` emits the `environment` dep (version
  null) and the store knows the kind, but showsync `worktree/previz.py` turns any `environment` dep into
  `unsupported_dep`: a scene that uses an environment (gen63 sc01 / sc02 today) is REFUSED at check-in. No pin either:
  ruling 7 (section 9) says environments follow the assembly rules incl. scene pins; as built a fetch would take head.
- **My calls for the environment slice:** (a) scenes PIN the environment version they were checked in against, like
  previz (a re-export moves the ground under every recorded take, feet / clearance / nav: silent wrong output);
  updating is an explicit step. (b) ~~The exporter writes a whole export into staging and swaps it in with one rename~~
  WITHDRAWN 2026-11-26 (lead: "this is almost like a dcc export for us; i don't think we need an export to temp for
  this": a separate app, sporadic manual exports once v1 is locked). A torn export checked in is a bad version that the
  next export replaces (two-way). What the exporter MUST still do, written in place: (b1) keep
  `environments/{cat}/.theatre_sync/` - wiping it makes a managed terrain unmanaged and every re-export is then refused
  `environment_differs` (no base = can't tell a re-export from someone's divergent copy); (b2) delete chunk dirs the new
  split no longer has, or they are checked in as part of the terrain.
  (c) `ensure_env_assembly` must not reconcile a terrain root: mid-export it would add a chunk payload with no translate
  (at the origin) and save the builder's file; the builder owns `{cat}.usda`.
- **Environment unit BUILT 2026-11-26 (main agent; lead: "go for environment changes"; not run on real data):**
  showsync `worktree/environment.py`: `commit_environment` at a scene check-in (unchanged -> pin its version; unmanaged
  + not in store -> import v1; unmanaged + same bytes as head -> adopt; changed -> next version under the environment
  lock, taken directly (a held checkout would re-materialise and orphan the re-export), released at once; refusals:
  `environment_locked`, `environment_behind` (store moved past this tree's base), `environment_differs`, `missing`)
  and `fetch_environment` on open (materialise where none, clean tree FORWARD to the pin, never backward:
  `newer_kept` / `local_changes` / `local_differs` / `locked_here` are launcher notes, not refusals). The pin is a
  record + check: one directory holds one version per machine. Launcher `services/sync/engine.py`
  `_commit_environments` (environment rows split off before the previz resolver, any refusal refuses the scene
  check-in with the scene lock kept) + `_fetch_environments`. theatre_py `ensure_env_assembly` never reconciles a
  managed category (`{cat}/.theatre_sync/`) - my call (c) above. Tests: showsync `tests/worktree/test_environment.py`
  (16), launcher `tests/test_sync_environments.py` (4, real fake-Theatre), theatre_py `test_env_assembly.py` (+2),
  `test_sync_deps_environment.py` (1). Suites: showsync 726 passed / 129 skipped, launcher 479 passed.
  NOT done: the exporter's (b1) + (b2), the terrain builder's to build. No environment
  checkout UI: a re-export is checked in only with a scene that uses it.
- **Size:** the store's blobs are content-addressed, so textures shared between versions upload once. Costs that remain:
  check-in copies changed files into the local blob cache (a second local copy of each new asset), every artist holds
  every asset their sequences use (doc 132 section 19), and a few GB per new asset over the VPN.
- **Order:** doc 132 decision 11 (approve the `catalog` kind; default approve) -> doc 133 8a + 8c. 8c can ship before
  the copy-on-add UI (8b / 9): it is only the store kind + the `_classify_publish` rule.

## 28. 4.1.0 beta check-in failure "put open part: Permission denied" (2026-12-07; NOT fixed, cause open - see 28a)

- **Seen:** lead, 4.1.0 beta (launcher 2.2.0), gen63 sc04 check-in failed; lock and work kept. `T:` left
  `tmp/w-58fc.../<sha>.part`, 525 bytes = the complete `sc04_scene.usda`. ACLs on `T:\.theatre-store` are fine (Everyone M).
- **Cause (my reading, the launcher console's `put ... retry` line would confirm the first step):** something on the client
  (AV / indexer) held the just-written part with no write sharing. Python's `open()` goes through the C runtime, which turns
  that sharing violation into a bare EACCES with no winerror, so `map_os_error` called it a real ACL denial
  (`PermissionDenied`, never retried). Reads already retried this (`_with_transient_retry`); the put path did not. Same
  family as the slice 8a rename finding.
- **Fix (showsync `platforms/smb/__init__.py`):** every put-path file op (stat / open / verify / discard / publish rename of
  the part) retries a transient denial for ~6.5 s (`_PUT_TRANSIENT_RETRIES = 25`); a real denial still surfaces as
  `PermissionDenied` after that. Test `tests/test_smb_put_scanner_hold.py` reproduces the bare EACCES with a real
  read-only share-mode handle. Suite: 736 passed.
- **Needs a launcher release** (showsync is bundled in the launcher exe). Until then: restart the launcher; its start-up
  recovery re-runs the check-in and resumes from the complete part.

### 28a. Correction (2026-12-08): the fix above did not fix it; cause still unknown

- The retry shipped in launcher 2.2.1 and the check-in still failed. The antivirus / indexer story in 28 was a guess
  with no evidence of a holder; disregard it. The retry is harmless and stays, but it fixes nothing here.
- **Measured:** the part (now 2748 bytes, last written 2026-12-07 15:29) is held open on nas01 by a reader that denies
  write sharing, for hours: an open for read with deny-write succeeds; an open for write fails "being used by another
  process" (sharing violation, not an ACL denial). Still held with the launcher fully closed; Windows Restart Manager
  finds no local process holding it. The 525-byte part seen in the morning was released at some point, so the holder
  lets go eventually, then grabs the next part.
- **Chain (inferred, unconfirmed: no launcher log line):** the hold blocks the publish rename (part -> object) -> the
  transport retries the put -> the retry re-opens the complete part for append -> the C runtime reports the sharing
  violation as bare EACCES -> "put open part: Permission denied" on every later attempt.
- **Who holds it:** unknown. Listing nas01's open files needs NAS admin (NetFileEnum = access denied for the lead and
  for this machine). The IT admin is investigating (lead, 2026-12-08); his explanation decides the fix.
- **Not done, on the lead's word ("no point"):** a client-side fallback that writes a fresh part under a new name when
  the old one is held. It would not help if the holder grabs every new part before the rename.

### 28b. Cause found (2026-12-10): the writing laptop's own SMB client, not the NAS

- **Seen:** gen63 sc04 check-in at 13:13 failed "put open part: Permission denied" on all 10 vehicle uploads. At 16:00
  every file the launcher wrote 13:13-13:16 (10 parts in `tmp/w-58fc...`, 10 catalog `unit.json`) was still held:
  an exclusive open failed, a read open that refuses others write access succeeded (the holder is a READER).
- **Ruled out, measured:** the launcher (fully quit, still held); any local process (Restart Manager: none); the NAS
  or the share in general, and dot folders (the lead's `nas_hold_probe.ps1` wrote 80 fresh files on T: and V:, laptop
  and mvlws010, none held, while those 20 stayed held).
- **Decisive:** the lead rebooted the laptop at 16:16; all 20 were free at once. Relaunched launcher: sc04 checked in (v5), 10
  vehicles published from the stuck parts; the 12 files it wrote were free afterwards. So Windows' SMB client on the writing
  machine kept opens alive after the program closed them (no process owns them, a reboot / server-side session drop clears
  them; the "SMB restart on the NAS fixed it" report fits: that drops every client's session).
- **Why our upload trips on it:** the verify step (`_win32.digest_unbuffered`) reads with share READ only, which denies
  others write and delete; a lingering copy of that open refuses the next append ("put open part") and the publish rename.
- **Fix (built 2026-12-10, lead: "yes"; needs a launcher release):** showsync `platforms/smb/_win32.py`: the verify read
  (`digest_unbuffered`) and the part's append handle (new `open_append`, CreateFileW OPEN_ALWAYS; was Python `open("ab")`)
  share READ | WRITE | DELETE, so a lingering open blocks no append, rename or discard. Records keep `create_new`'s share 0
  (writer handle, not implicated). Side effect, wanted: a part still held by someone else now fails as "being used by another
  process" (retryable) instead of a misleading "Permission denied". Tests `tests/test_smb_put_scanner_hold.py` (+4: the old share
  mode reproduced blocking append and rename; a put with our own lingering read completes with NO retry; append / rename /
  delete during a verify; `open_append`); suite 747 passed, 129 skipped; ruff clean. Until the release: if it recurs, reboot the
  machine that checked in, then restart the launcher (no NAS restart, no IT). The write service is NOT the fix for this (it
  would just move the same client behaviour to its server). The IT question is reduced to a low-priority one about the NAS's
  SMB caching settings.

## 29. Publishing a scene's drafts, any machine, agent-reachable (2026-12-08, built by the main agent, untested in Theatre)

Artists built SetDesg drafts before Generate It existed; show sync refuses every scene that places one, and the
go-live batches (section 25) only run on one machine with the editor closed.

- **Lead rulings 2026-12-08:**
  - Drafts at check-in: "refuse is fine". Supersedes row 19 Q4 / doc 113 Q4 ("warn"). The code already refused.
  - "this needs to be a generic thing", on the artist's machine, not a one-time batch.
  - Agents may publish drafts "if the user asks the agent to publish the drafts / approves them". Supersedes row 19
    Q6 / doc 113 Q6 for this one path (`publish_assembly` itself is still not bound to any agent).
  - Consent: "agent plans, user clicks", and only at "agent/theatre_py level" (no engine rebuild).
- **Built (theatre_py):** `utils/scene_drafts.py` (plan + apply); `querylib.plan_scene_drafts` (read: each draft
  placed in master -> publish as vNNN / already published, move placements / cannot + reason; a plan token pinning the
  drafts' content hashes and the placements); `assetlib.publish_scene_drafts(stage_path, plan_token)` (write-stage,
  NOT agent-refused): re-plans, refuses a stale token, then shows the user a native Yes / No dialog
  (`unreal.EditorDialog.show_message`, EditorScriptingUtilities, already in the TheatreEditor target) and only on Yes
  runs flatten_assembly -> publish_assembly (recipe `draft_content_hash`, source `publish_scene_drafts`) ->
  promote_draft_placements per draft. Outside the editor it refuses. Master is changed in memory, backed up and
  geometry-proven, not saved. A draft already published from its current content only has its placements moved.
  Skill `skills/publish-scene-drafts`; `assembly-publish` points to it. `theatre_tools.json` regenerated.
  Tests `tests/test_scene_drafts.py` (8).
- **Built (theatre-agents):** SetDesg binds both tools when Theatre has them (`DRAFTS_TOOLS`, stage injected, publish
  counted as a write) and offers the skill if the corpus has it; Jeeves routes "publish the drafts" to SetDesg. Test
  `tests/unit/test_setdesg_scene_drafts.py`.
- **Needs the lead's test in Theatre (unverified):** that the dialog shows from an agent `/exec` / MCP call in
  Theatre.exe and blocks until answered (agents wait up to 600 s). Ships with the theatre_py (api) and agents
  components; no engine build.
- **Not done:** drafts placed in a shot layer rather than master are listed, not moved (promote is master-only).
  The launcher's refusal message does not yet name the fix (launcher release).

## 30. Stand-in characters linked to catalog characters (2026-12-08, built by the main agent, untested in Theatre)

gen63 sc02 places manny 13 times by role tag (`hero` x1, `goon` x12, flat legacy dprim = the `legacy_dprim` check-in
problem). Lead: "we need to be able to promote manny to a proper character the manny may be tagged with".

- **Lead rulings 2026-12-08:** "A. Link now, swap later" (over publishing manny's files into the catalog slot on T:,
  or a project-local stand-in character). "i am building an ingest pipeline which will ensure that we always maintain
  manny's skeleton joint for joint" (so the later swap needs no retarget / re-record).
- **The check-in blocker is separate:** the flat `dprims/manny/manny.usda` path; the previz layout upgrade re-points
  it at the existing hashed copy (`293058bd47142c9c`). Linking does not change it.
- **Built (theatre_py):** `utils/character_standins.py`; `querylib.plan_character_standins(stage_path, mapping=None)`
  (read: stand-in character placements = slots payloading a `characters` dprim, grouped by `theatre:blockoutTag`;
  catalog characters from the warehouse listing; name-likeness suggestions, a hint only; with a mapping: changes +
  plan token); `primlib.link_character_standins(stage_path, mapping, plan_token)` (write-stage; native Yes / No dialog
  as in section 29; writes `custom string theatre:standsInFor = "characters/<category>/<name>"` on each slot in
  master, in memory, backed up, unsaved). Mapping values must be catalog characters; tags must exist. Additive
  attribute, no format bump. Skill `skills/character-standins`. Tests `tests/test_character_standins.py` (10).
  Dry plan on the real sc02 (cached gen63 listing): suggests hero -> characters/primary/hero, nothing for goon
  (henchman or villain_army: the user's call).
- **Built (theatre-agents):** SetDesg binds the pair when Theatre has it (`STANDIN_TOOLS`, shared
  `plan_then_confirm_tools`), offers the skill if present; Jeeves routes it to SetDesg.
- **Later, not built: the swap**, per character, when its real files exist: re-point the placements, rebind master at
  the new skel root (the blockout sweep's unbind + bind), move take animation `<slot>/manny/root/Animation` ->
  `<slot>/<char>/root/Animation` in the take layers after proving the joint lists match; refuse otherwise. Needs the
  ingest to keep `<asset>/root` (SkelRoot) and the `Animation` leaf name, as manny does.


## 31. Same-named previz assets on two machines (2026-12-08, built by the main agent, untested in Theatre / launcher)

**Found (read-only look at the store, 2026-12-08):** gen63's store holds one previz assembly,
`props/suv_fullsize_yfwd` v001, committed with the lead's sc01 on 2026-11-27 (byte-identical to the lead's local v001).
The lead's six other sc02 draft publishes (`goon_rifle_prop`, five `vehicles_plus_y_*`) are local only; sc02 will not be
checked in. sc03 is checked out on the artist's machine since 2026-12-04, never checked in (an unfinished import).
Theatre numbers a publish above the versions ON DISK (`next_assembly_version`) and cannot read the store, so an artist
draft named like a store assembly took that assembly's number for other geometry: check-in refused (`store_differs`),
and the store's version can then never be fetched over the local folder (put-if-absent refuses). The lead's machine has
the reverse trap: if the artist checks in one of those six names with other files, the lead's local v001 blocks opening
sc03 (delete those local versions if sc02 is only a test).

**Lead: "do 1 and 2".**

1. **Launcher (mvl_launcher `SyncEngine._fetch_assembly_heads`):** every launch that can see the store (held, read-only,
   import, unmanaged) brings the store's NEWEST version of every previz assembly of the project onto the machine where
   that version's folder is missing (`list_units` + `read_head` + showsync `fetch_requirements`). Only heads; existing
   folders are not hashed or touched; a failure is a launch note, never a refusal. Effect: Theatre numbers above the
   store, and the store's version is on disk for (2). Test: `test_every_previz_assets_newest_version_is_fetched_for_any_scene`.
   Cost: one list + one head read per assembly unit per launch. Needs a launcher release.
2. **theatre_py (`utils.scene_drafts`, plan format 2):** a draft whose name already has a numbered version here with
   other geometry (not published from this draft's current content) is `choose`, never guessed: `choices={asset: "use" |
   "publish"}` on `plan_scene_drafts` / `publish_scene_drafts`, the user's pick. `use` = placements move onto the
   existing version (`promote_draft_placements(prove_same_geometry=False)`, new kwarg, default unchanged); `publish` =
   the next number, and the dialog says scenes on the older version will be offered it as an update (the pin check
   offers any newer local version). The plan carries both sizes (w x d x h UE cm) and `animated_prims` (placements the
   scene manifest declares animated). A `choose` row is never done. The same applies to one machine's draft edited
   after it was published (behaviour change: that used to publish the next number without asking). Skill
   `publish-scene-drafts` updated; lead script `.crew/scripts/scene_drafts_check.py` takes `<asset>=use|publish`.
   `theatre_tools.json` regenerated (278 tools). Tests: 5 new in `tests/test_scene_drafts.py`.
- **Not done:** renaming a draft to avoid a name (no renamer exists); detecting a local never-checked-in version that
  differs from the store's same number (the launcher skips existing folders; check-in still reports it).

## 32. gen63 sc03 check-in refused: 4 drafts + 612 "missing" (2026-12-08, main agent; fixes untested in Theatre)

Found by `.crew/scripts/checkin_diag.py` (read-only) on the artist's machine:
- **Drafts: a false refusal in `promote_draft_placements`' proof.** The four were published (v001 from the current
  draft content), but the move was refused: "bound moves" 2-3 cm (container doors), 13 cm (SUV hatch), 393 cm
  (Blackhawk). Reproduced: with a ROTATED placement, one `ComputeWorldBound(placement)` box depends on how deep the
  parts sit (BBoxCache unions children in each ancestor's frame) and a published version nests them one level deeper
  than its draft; every mesh's own world box was identical. Fixed: the proof compares each Gprim's own world box
  (`_measure` `gprim_bounds`, `_bound_delta`); the error names the mesh. Regression test
  `test_promote_proves_a_rotated_placement_of_rotated_parts`; a genuinely moved part is still refused (existing test).
  Unrotated placements (sc02's 25) were never affected.
- **612 "missing": 61 shot clips name take files in shot folders that no longer exist** (`s03`, `sh004-2`,
  `statue-1-1-2-...`), never a lay / take / shot root. A flattened clip holds absolute asset paths; duplicated / renamed
  shots kept clips flattened under the old folder. Repair = the product's own leave-shot work for those shots:
  `.crew/scripts/refresh_stale_clips.py` (dry run default; `apply` backs up then per shot `add_shot_clip(
  update_playlist=False)` with the shot root's time codes + the scene data's active camera, then one
  `rebuild_scene_clips` in the playlist's own order). `Theatre.RebuildSceneClips` is refused at format 3.
- **Open (root cause):** shot duplicate / rename at format 3 leaves the clip naming the old folder; it will recur.

## 33. An environment's ground props travel with it (2026-12-09, main agent; lead: "take this up"; untested in Theatre / launcher)

- **The hole (live in the store on 12-09):** a previz-import environment payloads its ground props from
  `props/{env}/{asset}/{hash16}/`, outside its unit `environments/{env}/`. The scene walk stopped at the environment, so
  nothing refused and nothing uploaded them: the store held `gen63/environment/omanDesert` v1 with none of its 13 ground
  props (Landscape_*, Mound). Another machine gets the terrain without the dunes, and choreoGRAPH's ground is wrong, silently.
- **Why one side is not enough:** a per-scene walk misses the forward fetch. `fetch_environment` moves a clean
  environment FORWARD to the newest version; a scene pinned to v1 opening against v2 fetches only what IT requires, never v2's
  dunes. So the environment must carry its own requirements.
- **Built (four parts, one change):**
  - theatre_py `utils/env_requires.py`: `environments/{env}/theatre_env_requires.json` (format 1, rows unit / path /
    content_digest; deterministic bytes). Written by `publish_previz_pack` (also onto a reused environment that lacks it).
  - theatre_py `utils/sync_deps` rule 4: `environment_uses` walks every section of each environment the scene places;
    catalog copies it uses become scene deps; one not in the list = `environment_requires_stale`; anything else outside the
    folder = `outside_unit` / `missing` / `digest_mismatch`. sc04 dry run: 1.7 s, 13 stale, nothing else.
  - showsync `worktree/environment.py`: `commit_environment` publishes every listed copy BEFORE the environment (refuses
    `environment_requires_missing` / `_differs` / `_unreadable` / `store_differs`), so a version never enters the store without
    its closure; `fetch_environment` fetches every listed copy of the environment ON DISK after its own step, whatever it did;
    problems come back as sentences (`requires_problems`). No list = the old behaviour.
  - launcher `engine.py`: notes for published / fetched copies; every `requires_problems` is a WARNING note.
  - Upgrade (theatre_py `stagelib/_previz_pack_upgrade.py`, step 4 of `upgrade_previz_layout`, offered by the existing
    on-open notice, no rebuild): flat 12-01 import props are copied into their content-named folders (flat kept) and
    re-pointed in master (absolute stays absolute) and in the environment's assembly; the list is written from what the
    environment actually uses. Old-format fixture: `tests/test_previz_pack_upgrade.py`.
- **Main agent's calls (two-way doors):** no new store kind and no store-format bump (the list is a file in the unit; the
  manifest `requires` of an environment version was the alternative, but it cannot be added to an unchanged version);
  the import no longer refuses a flat folder beside the content-named ones (the upgrade keeps flat folders for other scenes);
  only flat folders carrying the import's stamp are moved (a hand copy is reported, never moved); no previz-layout stamp bump
  (detection is by path shape + stamp, like the dprim step).
- **Tests:** theatre_py 210 (incl. 4 rule-4 fixtures, publish list, the upgrade); showsync 743 (7 new: publish-first,
  refusals, fetch, **kept-newer still fetches**, older-launcher store gap reported); launcher 499 (3 new end to end:
  import -> check in -> open elsewhere; a Theatre without rule 4 still carries the dunes; **moved forward by another scene**).
- **sc04 / omanDesert in practice:** upgrade sc04 (writes the list into omanDesert), close; the check-in publishes the 13
  ground props, then omanDesert v2 under its lock. Machines that already opened sc04 get them on their next open.
- **Release coupling:** the theatre_py, showsync and launcher parts ship together. A new Theatre with an old launcher refuses
  at check-in (`environment_requires_stale` until upgraded, then catalog deps the old launcher does publish); an old Theatre
  with a new launcher is covered by the environment's own list.
