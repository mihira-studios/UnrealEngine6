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
| D1 | Theatre read-only and session | Read `checkout.json` (OS user + machine); `SetPermissionToSave(false)`; block writes in Python dispatch; UI badge; session-marker command-line arg; save-all-dirty prompt (says unsaved in-memory layers are not uploaded); broken-lock banner; `deps.json`; `Theatre.Sync.Prepare`. MERGES doc 111 slice 6 and doc 112 S5 (they overlap; one owner). | unreal + python | M | C2, C4 | AC1, AC2, AC3, AC4 | docs 111 slice 6, 112 S5 |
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

