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
