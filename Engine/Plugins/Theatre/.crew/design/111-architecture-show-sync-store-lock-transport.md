# 111 — Architecture: show sync store, locks and transport

Status: DESIGN (architect, 2026-11-11). Not reviewed, not ratified. Updated 2026-11-20 to match Theatre 4.0.0: only the
dprim unit key (section 4 unit table, 4.1 example, 10.1, 10.4) was corrected, from slice B4 (doc 115 section 19). Sections
9.5, 11 and 14 already carry the slice C4 corrections. Since this was written, the showsync store, locks and worktree were
built and tested on the memory platform only (doc 115 sections 11, 13, 19); **none of it is wired into Theatre in 4.0.0**
(no `checkout.json` reader in Theatre, no launcher integration), and nothing has run against the real share (sections 18
and 20 of doc 115).
Brief: `110-multi-user-show-sync-and-usd-scene-data-brief.md` (decisions D1-D11 there are the lead's; everything
else in this document is an **agent proposal** unless it quotes D1-D11).
Siblings written in parallel: 112 (scene-format-3 USD schema), 113 (previz pinning ADR amendment).
First executed slice: `114-spike-plan-smb-cas-race-test.md` (the SMB race spike). **No UI work starts until 114 passes.**

Read order for a newcomer: section 1 (summary), 4 (on-disk layout, the one-way door), 5 (algorithms), 11 (check-in),
then whatever you are building.

---

## 1. Summary

- A **store** on the share holds write-once, content-addressed **blobs** (file bytes) and **manifests** (a version's
  file list), plus per-unit **append-only directories** of small records: `head/` (one record per version) and `lock/`
  (one record per lock generation, plus tombstones for release and break).
- **Every exclusive decision is one primitive: create-exclusive** (create a new file; fail if it exists). Head advance
  = create `head/<N+1>`. Taking a lock = create `lock/gen-<G+1>`. Nothing is ever deleted or overwritten on the share
  except throwaway temp files and one display-only "last seen" stamp. There is no delete-then-recreate anywhere, so
  there is no ABA race.
- The working copy on disk stays exactly where Theatre expects it, because USD composes by **relative** paths. The
  launcher **materialises** a version into that tree, and diffs the tree against the base version by hash at check-in.
- **Check-in** = snapshot changed files into a local cache → upload missing blobs (verified) → upload manifest →
  create the next head record (**the commit point**) → release the lock (or keep it).
- **Theatre decides read-only on its own** from a small local file, `{seq}/.theatre_sync/checkout.json`. It never
  talks to the store.
- **Trusted-network mode and service mode use byte-identical records.** Service mode only changes *who* is allowed to
  write them (one service account), so a site moves between modes with no migration.
- Transport is a new package (proposed name **`showsync`**) with Valkyrie's action shape (`pre_execute` / `process` /
  `post_execute`, actions resolved per platform) but typed errors, an explicit registry, no credentials and no rez.

## 2. Findings in the code that change the brief's picture

| # | Finding | Evidence | Consequence |
|---|---|---|---|
| F1 | Sequences live at `{RootPath}/{proj}/publish/sequences/{seq}/`, **not** `{RootPath}/{proj}/sequences/{seq}/` as doc 110 says. | `theatre_py/python/stagelib/create_shot.py:37,46`; `primlib/set_shot_instance_transform.py:143-173` | The scene unit root is `.../publish/sequences/{seq}/`. Everything below uses that. 112/113 must too. |
| F2 | Local **environment assemblies** live under `{RootPath}/{proj}/publish/environments/{category}/` and `ensure_env_assembly` **re-saves** the shared assembly file when it reconciles sections. | `stagelib/ensure_env_assembly.py:11-21,51-54` | A fourth shared, mutable, out-of-scene dependency. Not covered by the three unit kinds in the working contract. See section 10 and open question Q3. |
| F3 | Project **style packs** live at `{RootPath}/{proj}/blockout/styles/*.json`. No USD layer references them. | `utils/blockout_style.py:107`, `utils/style_store.py:3` | Not a scene dependency; leaving it local does not break a scene. Listed as a known gap (Q4). |
| F4 | Valkyrie's `ValkyrieAction._execute` catches **every** exception, prints it, and returns a bool. | `valkyrie/core/valkyrie_action.py:155-181` | Unusable as-is for a CAS store: "someone else created it" must be distinguishable from "the network dropped". We keep the shape and change the error contract (section 17). |
| F5 | Valkyrie resolves actions with `importlib.util.find_spec("valkyrie.<platform>.<action>")`. | `valkyrie/core/valkyrie.py:85-106` | Fragile in a PyInstaller exe (modules are not discovered unless hidden-imported). We use an explicit registry. |
| F6 | Valkyrie's `Copy` writes straight to the destination and impersonates via environment variables. | `valkyrie/windows/copy.py:60-80` | Forbidden by D11; replaced by temp-then-rename and an injected credential provider. |
| F7 | The launcher spawns Theatre **detached** (it must outlive the launcher) and notices the exit by polling `Popen.poll()`. | `mvl_launcher/window/main_window.py:708-754` | Check-in on close happens only if the launcher is still running; otherwise at the next launcher start. Section 13 handles both. |
| F8 | Blocking proposals are anonymous in-memory layers; route preview scratch lives in `Saved/Theatre/RoutePreview`; bake diagnostics in `Saved/TheatreGenAnim`, `Saved/TheatreNav`. | `animlib/_proposal_layers.py:154,263,323`; `TheatreRoutePreviewLayer.cpp:58-61` | All local by design (D10). The dependency check in section 10 is what proves no saved layer points at them. |

## 3. Layering

```
launcher UI (mvl_launcher)            scene list, lock badges, exit watcher, admin break, import
   |
showsync.locks                         generations, tombstones, fencing, audit, inbox
showsync.store                         units, manifests, blobs, head records, check-in, fetch, rollback
showsync.worktree                      materialise, scan/diff, snapshot cache, orphaning, checkout.json  (local disk only)
   |
showsync.transport  (Backend)          create_exclusive, put (atomic, optional if-absent), read, list, stat, verify
   |
platforms: smb (v1) | memory (tests) | s3, azure (later: interface + contract tests only)
```

In **service mode** the launcher's `store`/`locks` calls that *write* go to the write service over HTTP instead of to
the backend; the service runs the same `store`/`locks` code against the `smb` platform. Reads always go straight to
the share (read-only access is enough).

## 4. On-disk store layout — Door: ONE-WAY (D1)

Store root is a share path configured per site, e.g. `\\nas\theatre-store`. It is **not** under the `T:` published
asset tree (D: non-goal; `T:` stays a direct absolute reference). The spike (doc 114) writes only under its own
scratch directory on `T:`.

**Interim exception (lead 2026-11-25, doc 115 section 24):** the first test release uses a trusted-mode store at
`T:\.theatre-store`, the only path under `T:` the launcher accepts.

```
{store_root}/
  store.json                                   create-once: {"format":1,"store_id":"<uuid4>","hash":"sha256",
                                               "mode":"trusted"|"service","service_url":..., "created_utc":...}
                                               (mode changes are an admin edit of this one file; see section 16)
  blobs/sha256/ab/cd/<64-hex>                  write-once file bytes AND manifests (a manifest is just a blob)
  tmp/<writer-id>/<64-hex>.part                in-flight uploads; owned by one writer; the only deletable files
  projects/{proj}/
    units/{kind}/{name...}/
      unit.json                                create-once identity: {"format":1,"kind","name","proj","created_by","created_utc"}
      head/000001.json                         one record per version, create-exclusive, never changed
      head/000002.json
      lock/gen-000001.json                     one record per lock generation, create-exclusive, never changed
      lock/gen-000001.released                 tombstone, create-exclusive
      lock/gen-000002.json
      lock/gen-000002.broken                   tombstone, create-exclusive
      lock/gen-000003.json
      lock/gen-000003.seen                     the ONLY overwritten record: display-only last-seen stamp
    audit/{YYYY-MM}/{utc}_{event}_{uuid}.json  one file per event, create-exclusive (never appended)
    inbox/{cognito-sub}/{utc}_{uuid}.json      notifications to a user, create-exclusive
```

Unit kinds and names (agent proposal; names restricted to `[A-Za-z0-9_.-]`, each segment ≤ 64 chars):

| Kind | `{name...}` | Local root it materialises to |
|---|---|---|
| `scene` | `{seq}` | `{RootPath}/{proj}/publish/sequences/{seq}/` |
| `assembly` | `{asset_type}/{asset}` | decided by doc 113 (previz tree) |
| `dprim` | `{asset_type}/{name}/{hash16}` (**three** segments; `hash16` = the first 16 hex digits of the content digest of the copied directory, doc 113 section 5) | `{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{hash16}/` |
| `environment` | `{category}` | `{RootPath}/{proj}/publish/environments/{category}/` — **proposed addition, Q3** |

Numbers: version and generation numbers are decimal, zero-padded to **6** digits for sort order; readers **parse the
integer** and never rely on width, so width can grow past 999999 without a format change.

### 4.1 Records

All records are UTF-8 JSON, ≤ 64 KiB, with `"format": 1`. Readers refuse a higher major format loudly (same rule as
the launcher's `current.json`). Times are ISO-8601 UTC strings and are **display only**: no decision in this design
reads a timestamp.

**Manifest** (stored as a blob; its address is the sha256 of its bytes, serialised canonically: sorted keys, no
whitespace):
```json
{"format":1, "unit":"cor/scene/sc_01",
 "files":[{"path":"sc_01_scene.usda","sha256":"<hex>","size":1234}, ...],
 "requires":[{"unit":"cor/dprim/props/cube/3f2a9c01d4e5b678","version":1,"manifest":"<hex>"}, ...],
 "exclude_rules":1, "scene_format":3,
 "deps_verified":true}
```
- `path` is relative, forward slashes, NFC, no `.`/`..` segments, no drive, no Windows reserved names; two paths that
  differ only by case are rejected (Windows shares are case-insensitive).
- `requires` is the scene's dependency closure on other units (section 10), pinned by version **and** manifest hash.
- `deps_verified` is false only for a check-in made without a fresh dependency report (crash path, section 10).

**Head record** `head/<N>.json` — one version:
```json
{"format":1, "version":124, "parent":123, "manifest":"<hex>",
 "kind":"checkin"|"rollback"|"import"|"publish",
 "rolled_back_to":87,                     (rollback only)
 "lock_gen":42, "checkin_id":"<uuid4>",
 "by":{"sub":"<cognito sub>","name":"<display>","os_user":"...","machine":"..."},
 "utc":"2026-11-11T10:22:03Z", "message":"close of Theatre session", "tool":"mvl_launcher 2.4.0"}
```

**Lock generation** `lock/gen-<G>.json`:
```json
{"format":1, "gen":42, "unit":"cor/scene/sc_01", "acquire_id":"<uuid4>",
 "holder":{"sub":"...","name":"...","os_user":"...","machine":"..."},
 "base_version":123, "utc":"...", "tool":"..."}
```
**Tombstones**: `gen-<G>.released` `{"format":1,"gen":42,"by":{...},"last_version":124,"utc":...}`;
`gen-<G>.broken` `{"format":1,"gen":42,"by":{admin},"reason":"...","fence_version":124,"utc":...}`.
**Last seen** `gen-<G>.seen`: `{"format":1,"gen":42,"client_utc":"...","tool":"..."}` (section 7).

## 5. Algorithms

### 5.1 Why append-only, not a mutable pointer (the orchestrator's question 1)

A compare-and-swap on a *mutable* pointer file cannot be built from create-exclusive alone: you need "replace only if
the current content is X", and SMB has no conditional write. Options evaluated:

| Option | How | Verdict |
|---|---|---|
| **Append-only records (chosen)** | Version N+1 exists iff `head/<N+1>` was created; lock generation G+1 exists iff `gen-<G+1>` was created. | Needs only create-exclusive, the one primitive Samba maps to a kernel-atomic `open(O_CREAT|O_EXCL)`. History is free. Identical algorithm on S3 (`If-None-Match: *`) and Azure (`If-None-Match: *`), so no backend needs a different format. Cost: a listing per head read (hundreds to low thousands of small entries per unit — fine). |
| Rename-over (`os.replace(tmp, HEAD)`) | Write temp, replace pointer. | **Rejected.** Replace is unconditional: two writers both "win", last one silently overwrites. Not a CAS at all. |
| Rename-no-replace as the claim | Write full temp record, `os.rename` to the target name (fails if it exists). | Gives atomic name+content (no torn records), but Samba implements "fail if exists" as check-then-rename unless the server uses `renameat2(RENAME_NOREPLACE)`; atomicity across clients is **not** guaranteed by the kernel. The spike measures it (114 test 4); we do not depend on it for exclusivity. Used for blobs, where a double success is harmless (same bytes). |
| Lockfile + rewrite pointer | Create `HEAD.lock` exclusively, rewrite `HEAD`, delete lock. | **Rejected.** Needs delete + recreate (ABA: a slow holder deletes a lock it no longer owns after an admin break), a crashed holder leaves the lock forever, and the pointer rewrite is still a torn-write hazard. |
| Byte-range locks (`msvcrt.locking`) | OS lock on a share file. | **Rejected.** Released on process death or disconnect, so a lock cannot persist across sessions (D5), and Samba `posix locking`/`strict locking` settings vary by client (doc 110 risk). |

### 5.2 Create-exclusive on SMB and torn records

`create_exclusive` on `smb` = `open(path, "xb")` (CreateFileW `CREATE_NEW`), one `write` of the whole record, `flush`,
`os.fsync` (SMB2 FLUSH), close. The name appears at the server **before** the content. A crash or disconnect between
create and write leaves a **torn record**: the file exists, empty or unparseable. Rules:

- A torn record **still counts as existing** for exclusivity (nobody else can claim that number).
- Torn **head** record: readers skip it. Head = the highest-numbered *valid* record (section 5.3). The number is
  burned; the next commit claims the next number. Versions are therefore monotonic but may have gaps (the working
  contract said "monotonically numbered" — still true).
- Torn **lock** generation: shown as "held (record incomplete)". The creator knows it created it (its local journal,
  section 9.5, records the `acquire_id` before the create) and on its next start either completes the record (opens
  the existing file for write — the one sanctioned in-place write, only ever by the proven creator) or writes a
  `.released` tombstone. Without a journal, a lock admin breaks it. **Superseded 2026-11-17 (doc 115 section 13):**
  any acquirer releases a generation still torn after `STALE_BOUND_S`; it is never completed in place.
- A record that later becomes valid (a slow writer completing it) is handled by the head rule below, not by trying
  to forbid it.

On S3/Azure the create carries its content in one request, so torn records cannot occur; the rules are still in the
shared code and the `memory` backend can inject torn records (contract tests).

### 5.3 Reading the head

```
entries = list(head/) -> parse ints
for N in descending order:
    rec = read(head/N)                      # TornRecord -> skip
    if fenced(rec): skip                    # 5.5
    return rec
return None                                 # unit has no version
```
Then a **forward probe**: try `read(head/N+1)`, `N+2`, ... by exact name until NotFound. Opening by name goes to the
server and bypasses the directory-listing cache (section 8). A **fresh read** (used before a force-break and before a
commit) is list + forward probe, repeated once after `STALE_BOUND_S` if the first probe found nothing new.

History = follow `parent` from the head. A valid record not on that chain (possible only after a torn-then-completed
or fenced record) is shown as "abandoned", never silently merged.

### 5.4 Locks

```
acquire(unit):
    gens = list(lock/) ; G = highest gen number seen (0 if none)
    if gen-G exists and has no .released/.broken tombstone -> raise LockHeld(holder of gen-G)
    journal "acquiring gen G+1, acquire_id"      (local, before the create)
    create_exclusive(lock/gen-<G+1>.json)          AlreadyExists -> raise LockHeld / retry status read
    return grant(G+1)
release(grant):  create_exclusive(gen-<G>.released)     AlreadyExists is fine (idempotent)
break(G, admin): fresh head read -> create_exclusive(gen-<G>.broken, fence_version = head) ; audit ; inbox
status(unit):    highest gen; held unless tombstoned; if both tombstones exist, .broken wins
```
**Why a stale listing can never grant two holders:** generations are dense (G+1 is only ever created by someone who
saw G). If the true highest generation is H ≥ the G a client saw, then `gen-<G+1>` already exists whenever H > G, so
the client's create collides at the server. Correctness depends on exactly two things: create-exclusive is atomic at
the server, and nobody creates a generation out of sequence. Stale reads only cost a retry or a "locked" display that
is a few seconds old.

### 5.5 Fencing a broken holder

The dangerous sequence: admin breaks A's gen 42; B takes gen 43; A's launcher (offline when the break happened)
retries its pending check-in and claims `head/000124` with `lock_gen: 42`.

Rule: a head record whose `lock_gen` has a `.broken` tombstone is **invalid if its version > the tombstone's
`fence_version`**. The admin's break records the head it saw (fresh read). Every reader applies the rule, so A's late
commit is skipped by everyone and B commits normally. A's launcher, on next contact, sees its generation broken and its
own commit fenced, and orphans the work (section 14) — nothing is lost, nothing is published.

Residual: if A commits in the few seconds between the admin's fresh read and the tombstone create, A's legitimate
commit is fenced too. Same outcome (A's work orphaned locally, not lost), and readers who fetched it in that window see
the head step back once. Accepted; the break UI's fresh read keeps the window to seconds.

Before every commit the committer also re-reads its own generation's tombstones (cheap, catches the common case early).

## 6. CAS for the head, in one sentence

`commit(unit, manifest, parent=N, lock_gen=G, checkin_id)` = check G is live → `create_exclusive(head/<N+1>)`.
AlreadyExists → read `head/<N+1>`; if its `checkin_id` is ours, this is a retry of our own success (return it);
otherwise raise `PreconditionFailed("head moved")`. With working locks this never fires; it is the second line of
defence for trusted-network mode and broken locks.

## 7. The last-seen stamp (the orchestrator's question 2)

D5 locks never expire and only a lock admin breaks them, so last-seen has exactly one job: **help a human decide
whether a lock is stale.** Rules (agent proposal):
- Written by the holder's launcher with `put(replace)` on start, after every check-in, and every 15 min while a
  session is open. Overwritten, never trusted for ordering, never used to auto-release.
- Content is the **holder's own clock** (`client_utc`). We do not trust SMB mtimes: an SMB client may set timestamps
  itself, and NAS clocks drift independently. The launcher showing it says "last seen 3 h ago (by the holder's
  clock)" and also shows the holder's machine.
- Skew hint: the reader compares the stamp with the file's server-reported mtime; if they differ by more than 5 min it
  appends "(holder's clock may be off)". Display only.
- Missing or torn `.seen` = "last seen: unknown". Never an error.

## 8. SMB behaviours the design must survive (the orchestrator's question 5)

| Hazard | Effect | How the design copes |
|---|---|---|
| Directory cache (`DirectoryCacheLifetime`, default 10 s) | A listing on machine B can miss entries A created seconds ago. | All exclusivity is by create, which the server decides. Head reads add a by-name forward probe. Listings are only ever *under*-reporting, which costs retries, never double ownership. |
| Not-found cache (`FileNotFoundCacheLifetime`, default 5 s) | After B looked for a name and missed, B keeps "not found" for seconds. | The forward probe never pre-checks a name it is about to create. A fresh read waits `STALE_BOUND_S` before its second probe. |
| File-info cache (`FileInfoCacheLifetime`, default 10 s) | `stat` size/mtime stale. | Never used for decisions; blob existence is confirmed by create/rename outcome or by reading. |
| Oplocks / leases | B may read cached bytes of a file. | Records and blobs are write-once, so a cached copy is never wrong — except a torn record cached as empty: readers retry a torn record by name after `STALE_BOUND_S` before treating it as burned for display purposes (exclusivity is unaffected). |
| Upload verify served from the client cache | Read-back after write may come from the redirector's cache, not the server disk. | Read-back uses an unbuffered open (`FILE_FLAG_NO_BUFFERING`, via ctypes) after closing the write handle. Honest limit: this proves the server returned the right bytes, not that the server's disk is healthy. In service mode the service hashes on the server host. |
| DFS namespaces with **multiple folder targets** (DFS-R replicas) | Two clients referred to two replicas can both "win" a create. **Breaks the design outright.** | Store root must resolve to a **single** target. The spike records the referral (`Get-DfsnFolderTarget`/`dfsutil`), and the launcher refuses a store root whose `store.json` contains a different `store_id` from the one recorded at init (detects being pointed at a different replica). |
| Offline Files / client-side caching (CSC) | Creates can be satisfied locally while "offline" and synced later: two winners. | Required site setting: CSC disabled for the store share (`Set-SmbShare -CachingMode None` on Windows servers; `csc policy = disable` on Samba). The launcher checks the client side (`Win32_OfflineFilesCache`) and refuses to take locks if the share is cached offline. |
| Samba `kernel oplocks`, `strict locking`, `posix locking` | Affect byte-range locks and oplock interplay. | We use no byte-range locks. Create-exclusive maps to `open(O_EXCL)` regardless. Recorded by the spike. |
| Samba on a clustered FS (CTDB) or a NAS re-exporting NFS | `O_EXCL` atomicity depends on the backing filesystem. | Spike must run against the actual client NAS. NFS-backed shares are unsupported in trusted mode unless the spike passes on them. |
| NAS snapshots (shadow copies) | Snapshots are read-only point-in-time copies; restoring one would roll back records. | Snapshots are fine (and a good backup). **Restoring** a snapshot over the live store is forbidden in the runbook: it can resurrect a released generation number and let two clients create the same next number. A restore goes to a new store root. |
| Antivirus scanning | Holds handles briefly; renames can fail with sharing violations. | Retried with backoff (transport); never interpreted as AlreadyExists. |

`STALE_BOUND_S = 30` (agent proposal; three times the largest Windows default). The spike measures the real worst
case; if it exceeds 30 s the constant is raised, not the algorithm changed.

## 9. The local working tree (the orchestrator's question 3)

### 9.1 Materialisation

USD composes sublayers, clip `assetPaths` and payloads by relative path, so a version must exist as normal files at
the normal path. The launcher materialises (never Theatre):

1. Take the machine-local lock `{seq}/.theatre_sync/.lock` (same pattern as the launcher's `InstallLock`: OS lock,
   released on death; serialises two launcher instances).
2. Refuse if a Theatre session is open on this scene (section 9.4).
3. Download each needed blob into the **local blob cache** `%LOCALAPPDATA%\MihiraLauncher\showsync\blobs\sha256\ab\cd\<hex>`
   (verifying sha256 on arrival; resumable per file as in the launcher's transport).
4. Write `.theatre_sync/journal.json` (section 9.5) listing the target manifest.
5. For each file: copy cache → `{path}.showsync-tmp` beside the target → `os.replace` onto the target. Files the base
   manifest listed, that the new manifest does not, and whose on-disk hash still equals the base hash, are moved to
   `.theatre_sync/trash/<utc>/` (never deleted while the journal is open; reaped after success).
6. Write `.theatre_sync/base.json` (the manifest hash plus, per file, the `size` and `mtime_ns` observed right after
   writing — the fast path for edit detection), delete the journal.

A crash at any step leaves the journal; the next run resumes from it. Files are **copied, never hard-linked** from the
cache: a hard link would let an in-place write by any tool corrupt the cache and every other tree sharing it (the
launcher's own ruling on engine materialisation, CLAUDE.md "engine is fetch-only", is the precedent).

### 9.2 Detecting local edits

For each file in the base manifest: if `size` and `mtime_ns` equal `base.json`'s → unchanged (fast path); otherwise
hash it. Files on disk not in the base manifest and not excluded → added. Base files missing → deleted. A
"verify fully" option hashes everything (for the rare tool that preserves mtime and size).

### 9.3 Exclusions (every manifest, every scan)

| Path (relative to the unit root) | Excluded | Why |
|---|---|---|
| `.theatre_sync/` | yes | Local bookkeeping (working contract). |
| `.orphaned/` | yes | Unpublished work by definition (D6). |
| `.theatre_backup/` | **yes — decided** | Doc 105 upgrade backups. On a managed scene the pre-upgrade state is already a store version (the upgrade runs on a checked-out scene and its result is the next version), so history makes the backup redundant; uploading it would also double every upgraded scene's size. Backups stay on the machine that ran the upgrade, as today. First-time import (section 15) imports *before* upgrading, so the old format is preserved in the store too. |
| `Thumbs.db`, `desktop.ini`, `.DS_Store`, `~$*`, `*.showsync-tmp` | yes | OS / tool noise. |
`exclude_rules: 1` in the manifest names this list; changing it bumps the number.

### 9.4 Refresh of a read-only scene and pinned layers

theatre_py pins layers for the life of the process (`utils/layer_registry`), and USD memory-maps `.usdc` crate files
(Windows refuses to replace a mapped file). So: **the launcher never materialises a scene that a running Theatre has
open.** v1 rule (agent proposal, simplest safe rule): the launcher refuses to materialise *any* scene while a Theatre
process it launched is running, except the explicit "fetch for later" into a scene directory that has no
`.theatre_sync/session.json` from a live process. A newer version of a read-only scene is shown as "v128 available"
and applied the next time the scene is opened through the launcher. In-editor refresh (reopen + `reload_pinned`) is a
later Theatre feature, not v1.

A read-only tree with local modifications (should not happen; possible by hand or by a bug) is never overwritten: the
modified files move to `.orphaned/<os_user>_<utc>_readonly/` first, then the refresh proceeds.

### 9.5 Local files per scene (all under `{seq}/.theatre_sync/`, never uploaded)

| File | Writer | Content |
|---|---|---|
| `checkout.json` | launcher | Working contract, section 12. |
| `base.json` | launcher | Manifest hash + version of the materialised tree, per-file sha256/size/mtime (format 1, C4). |
| `grant.json` | launcher | The lock acquire in flight or held: state `acquiring`/`held`, acquire_id, gen, holder, base_version (format 1, C4; kept out of `journal.json` so an acquire never shares the journal slot). |
| `journal.json` | launcher | In-flight operation: acquiring (acquire_id), materialising, checking in (checkin_id, snapshot manifest hash, step). |
| `session.json` | launcher | Session id, Theatre pid, start time, marker path. |
| `sessions/<session-id>.clean` | **Theatre** | The clean-shutdown marker (section 13). |
| `deps.json` | **Theatre** | Dependency report (section 10). |
| `.lock` | launcher | Machine-local OS lock. |
| `trash/` | launcher | Files a materialise is replacing, until the journal completes. |

Orphaned work (C4, format 1): `{seq}/.orphaned/<os_user>_<UTCcompact>[_readonly|_preimport][-N]/` holding `orphan.json`, `files/<relpath>` and `pending_checkin/<relpath>` (a check-in snapshot that never published).

The launcher also keeps `%LOCALAPPDATA%\MihiraLauncher\showsync\checkouts.json`: the list of scene directories this
machine holds locks for, so the start-up retry pass does not need to walk the disk.

## 10. Dependency closure (the orchestrator's question 4)

### 10.1 What lives where (grepped in theatre_py and Theatre source, 2026-11-11)

| Data | Location | Inside the scene unit? |
|---|---|---|
| scene root, scene_clips, scene_manifest | `{seq}/` | yes |
| master | `{seq}/master/` | yes |
| shot roots, lay, edits | `{seq}/{shot}/...`, `{seq}/{shot}/lay/layout/{ver}/` | yes |
| flattened shot clips | `{seq}/{shot}/clip/{seq}_{shot}_clip.usda` (`flatten_stage_for_clip.py:26`) | yes |
| camera takes (Niepce, DCC, controller) | `{shot}/takes/<cam>/<prefix>/<prefix>_vNNN/` (`create_camera_anim_take.py:76`, `import_camera_animation.py:51`) | yes |
| flat anim takes | `{layout_dir}/takes/<prim>/` (`create_anim_take.py:19`) | yes |
| Route take files + bake artifacts (`.usdc` recordings) | `{shot}/takes/{slotKey}/..._route.usda`, `.../route_<8hex>/route_<8hex>_vNNN/*.usdc` (`stagelib/_route_paths.py:8-13`) | yes |
| GenAnim take files + caches | `{shot}/takes/{slot}/..._genanim.usda`, `.../genanim_<8hex>/..._vNNN/*.usdc` (`stagelib/_gen_anim_paths.py:8-10`) | yes |
| direction file + derived direction bakes | `{shot}/takes/_direction/...`, `.../_direction/bakes/{layoutVersion}/` (`_route_paths.py:279-288`) | yes |
| upgrade backups | `{seq}/.theatre_backup/` | excluded (9.3) |
| skeletal anim caches payloaded by `load_skel_anim_to_layer` | path supplied by the caller (`load_skel_anim_to_layer.py:118`) | **not determined by grep** — the closure check classifies it at run time |
| dprims | `{RootPath}/{proj}/publish/{type}/dprims/{name}/{hash16}/` for new placements (relative payloads); older flat copies at `dprims/{name}/` stay readable | no → unit `dprim` |
| previz assemblies | `{RootPath}/{proj}/publish/{props|foliage}/previz/{asset}/` | no → unit `assembly` (doc 113) |
| local environment assemblies | `{RootPath}/{proj}/publish/environments/{category}/` | no → unit `environment` (proposed, Q3) |
| style packs | `{RootPath}/{proj}/blockout/styles/` | no; not USD-referenced; known gap (Q4) |
| published finished assets | `T:/...` (absolute) | out of scope, stays absolute |
| route preview scratch, bake CSVs, nav dumps, BlockingCast.ini | `{uproject}/Saved/...` | local by design (D10); must never be referenced |
| blocking proposals | anonymous in-memory layers | not on disk |
| per-show uassets | `/Game/sequences/{seq}/` in the uproject | never synced (D9) |

### 10.2 The rule: nothing silently left local

Every asset path reachable from the scene's layers (sublayers, references, payloads, value-clip `assetPaths` and
manifests, plus every file under the unit root) is classified:

| Class | Action |
|---|---|
| Inside the scene unit root | In the manifest. |
| Inside a known unit's local root (`dprim`, `assembly`, `environment`) | Recorded in `requires` with that unit's version + manifest hash. If the unit has local changes or has never been published, check-in publishes or refuses per that unit's rules (doc 113 for assemblies; dprims are publish-once, section 10.4). |
| Under the `T:` published store | Allowed, absolute, not recorded. |
| Anything else (another drive, `Saved/`, a user folder, another sequence, a missing file) | **Check-in refused**, listing each path and the layer that references it. |

### 10.3 Who computes it

The launcher has no `pxr` (plain Python 3.13 in a PyInstaller exe). **Theatre** computes the closure with
`UsdUtils.ComputeAllDependencies` over the scene root plus every shot root (plus the scene_clips layer), and writes
`deps.json` = `{"utc", "files": {relpath: sha256 of each USD file scanned}, "deps": [{path, class, unit?}]}` at every
"save all" and as part of clean shutdown (before the marker). The launcher accepts `deps.json` only if every USD file
it lists still hashes the same (it hashes them anyway for the manifest). After a crash `deps.json` may be stale; the
launcher then still checks in (D5: crash must offer check-in) but stamps `deps_verified: false` on the manifest, and
Theatre re-verifies and warns on next open. Not silent: the flag is in the version history and the launcher says so.

Owner: a non-dispatchable theatre_py helper (`utils/sync_deps.py`, agent proposal) called by a small Theatre C++ hook,
so the rules live in Python next to `scene_format.find_sequence_dir`.

### 10.4 dprims

A `dprim` unit is keyed by **content**: `{proj}/dprim/{asset_type}/{name}/{hash16}` (doc 115 section 19; built in slice B4
as `UNIT_KINDS["dprim"] = 3` segments, `showsync.worktree.publish.publish_dprim`). It has exactly one valid version,
`head/000001`, committed **put-if-absent without a lock** (D7: publish-once). The digest is the sha256 of the canonical
`{format: 1, files: [path, sha256, size]}` over the directory's final bytes, not the manifest hash (the unit name would
otherwise hold the hash of a file that contains the name). A torn record at `000001` (an empty name left by a loser of
the create-exclusive race, doc 115 section 18) is stepped over, up to 16 numbers, so a torn `000001` cannot make a dprim
unpublishable; every valid version holds the same content.

At a scene check-in, any dprim in `requires` that the store does not have is published first. Two users who copied the
**same** kit bytes get the same unit and the second publish is a no-op. Two users on **different** kit bytes get
**different units** (different `hash16`), so there is no conflict to refuse and each scene keeps the shape it was blocked
out against. The old "refuse with both kit versions named" rule no longer applies. The only refusal is an
`IntegrityError`: an existing version that holds different content from the directory its own digest names, which means
the digest definitions disagree and is a bug, never something to overwrite. A dprim never changes after publish.
Nothing calls `publish_dprim` from Theatre or the launcher yet (doc 115 section 20).

## 11. Check-in protocol (the orchestrator's question 9)

| Step | What | Crash here → state | Retry does |
|---|---|---|---|
| 0 | Preconditions: hold live gen G (local `checkout.json` + fresh read of `lock/`), not fenced. | nothing written | re-check |
| 1 | Journal `{checkin_id (new uuid4), step: snapshot}`. Scan tree vs base (9.2). Copy every changed/added file into the local blob cache (address = its sha256). Build the manifest; store it in the cache too. Journal the manifest hash. | journal + cache only | resumes; if the tree changed since, the journal's snapshot still wins (it is what was closed) |
| 2 | Upload missing blobs: `put(blobs/.., if_absent, expected_sha256)` → transport writes `tmp/<writer>/<hex>.part` (resumable by offset), verifies size + sha256 by unbuffered read-back, then rename-no-replace into place. AlreadyExists = success. | partial `.part` files | resume from `.part` size; a verify mismatch discards the part and restarts that blob |
| 3 | Upload the manifest blob the same way. | as 2 | as 2 |
| 4 | Re-read own generation's tombstones; fresh head read must equal base version N. Head moved → stop, report (should be impossible with a live lock). | nothing new | re-check |
| 5 | **COMMIT POINT:** `create_exclusive(head/<N+1>.json)` with `checkin_id`, `lock_gen: G`. Read it back. | record exists (maybe torn) | read `head/<N+1>`: our `checkin_id` → done; torn → claim the next number; someone else's → stop, report |
| 6 | Update `base.json` to N+1, `checkout.json.base_version = N+1`, clear journal. Audit event `version.commit`. | committed, local bookkeeping stale | step 5's read-back recognises our own record; redo 6 |
| 7 | (close path or "check in and release") `create_exclusive(gen-<G>.released)`; rewrite `checkout.json` with `state: readonly` (C4, doc 115 reconciliation 3; never deleted); mark tree read-only; audit `lock.release`. "Check in, keep lock" stops at 6. | committed, lock still held | release again (AlreadyExists = done) |

Properties:
- **Readers never see half a version**: a head record is created only after every blob and the manifest exist.
- **Idempotent**: `checkin_id` identifies our own commit; blobs are content-addressed.
- **The lock is released only after step 5 succeeded** (D5, AC2). Network pulled mid-upload → step 2/3 fails → lock
  kept, journal kept → retried at the next launcher start (section 13.3).
- **Nothing to upload** (no changes) → no version is created; the lock is still released. (Agent proposal: an empty
  check-in is noise in the history.)

**Rollback** (the orchestrator asked to confirm or argue): confirmed. A rollback to version K is a new version N+1
whose manifest **is** K's manifest (`kind: "rollback"`, `rolled_back_to: K`), committed through the same steps with a
lock held. The head never moves backwards: moving it backwards would require deleting records, which reintroduces ABA
and destroys the audit trail. The rollback is then materialised like any new version, and the holder's local edits
(if any) are orphaned first, never overwritten.

## 12. Theatre's read-only decision (the orchestrator's question 6; D3)

Theatre finds the sequence directory with the existing rule (`scene_format.find_sequence_dir`: nearest ancestor `D`
with `D/master/{D}_master.usda`) and reads `D/.theatre_sync/checkout.json`:

```json
{"format":1, "unit":"cor/scene/sc_01", "state":"held"|"broken",
 "base_version":123, "lock_gen":42,
 "holder":{"sub":"...","name":"...","os_user":"jdoe","machine":"WS-042"},
 "acquired_utc":"...", "broken":{"by":"...","reason":"...","utc":"..."}}
```

| Situation | Theatre opens the scene |
|---|---|
| No `.theatre_sync/` directory at all | **writable** — an unmanaged scene (not in a store yet: today's behaviour, and the dev workflow without the launcher). |
| `.theatre_sync/` exists, `checkout.json` absent | read-only |
| `checkout.json` present, `state: held`, `os_user` = `%USERNAME%` and `machine` = `%COMPUTERNAME%` (case-insensitive) | **writable** |
| present but another user/machine, unparseable, unknown major format, or `state: broken` | read-only, with the reason in the banner |

**Superseded 2026-11-13 for the comparison** (section "Store format version", lead ruling 3 of doc 115): only `state`, `holder.sub` and `holder.machine_id` decide access; `os_user` / `machine` are display only. How Theatre learns the current `sub` without a sign-in is open for slice D1. Original text:

Theatre compares the **OS** user and machine, not the Cognito identity, so it needs no sign-in and works without the
launcher (D3). Theatre never reads the store in v1 (agent proposal): keeping transport out of the editor means one
place (the launcher) owns network state, and the record above is what the launcher learned.

**Record present but the store says broken:** the launcher learns it (start-up, the 5-minute poll while a session is
open, or before a check-in), rewrites `checkout.json` with `state: broken`, and drops an inbox notice. Theatre watches
the file (directory watcher on `.theatre_sync/`) and, on `broken`: shows a persistent notification ("Your lock on sc01
was broken by <admin>: <reason>. You can keep saving; your changes will be moved to .orphaned and not published.") and
switches the open layers to read-only. The launcher never touches the tree while Theatre is open; the orphan move
happens after Theatre exits.

How Theatre enforces read-only (for 112/unreal): `SetPermissionToSave(false)` on every layer under the unit root (the
same Sdf guard covers C++ and every theatre_py `Save()`), plus a banner and disabled save actions.

## 13. Sessions and the launcher (the orchestrator's question 12, part 1)

### 13.1 Launch
1. Acquire (or confirm) the lock, materialise, write `checkout.json`.
2. Write `session.json` with a new `session_id` and the marker path `{seq}/.theatre_sync/sessions/<session_id>.clean`.
3. Spawn Theatre with `-TheatreSessionMarker="<that path>"` appended to the existing pre-quoted command line
   (`launch_service.launch_sequence`), and record the pid.

### 13.2 Exit
Theatre, at clean exit: offer "save all dirty layers" (unsaved in-memory layers are not uploaded and the prompt says
so — D5), write `deps.json`, then write the marker as its **last** action. The launcher's existing exit watcher
(`MainWindow._poll_theatre_exit` → `_on_theatre_closed`) gains one step:

| Marker present? | Launcher does |
|---|---|
| yes (clean) | check in (section 11) and release; progress in the console drawer; failure → keep lock, queue retry |
| no (crash) | keep the lock; prompt: **Resume** (relaunch Theatre on the scene) / **Check in, keep lock** / **Check in and release** |

### 13.3 Launcher not running at Theatre exit
Theatre is detached and may outlive the launcher (F7). At every launcher start, a **recovery pass** walks
`checkouts.json`: for each scene with a `session.json` whose pid is not alive → marker present = do the deferred
check-in; marker absent = crash prompt. Any `journal.json` with a pending check-in is retried. This is also the
"failed check-in retries on next start" path (D5, AC2).

Quitting the launcher while a managed session is open (agent proposal): warn "Theatre is still open on sc01. If you
quit, your work checks in the next time you start the launcher." with Quit anyway / Keep running.

### 13.4 "Check in, keep lock"
A button on the scene row while the user holds the lock. v1 (agent proposal): enabled only when no Theatre session is
open on that scene, because copying files Theatre is mid-way through saving can capture a torn layer. A later slice can
add an in-editor checkpoint (Theatre saves all and pauses saves for the seconds it takes to snapshot into the local
blob cache; the upload then runs in the background).

### 13.5 Launcher reuse

| Launcher piece | Reuse |
|---|---|
| `updater/hashing.py` (`sha256:<hex>`, streamed 1 MiB) | **Idea + format.** showsync carries its own copy (it must not import the launcher); the same digest string format. |
| `updater/transport.py` retry/backoff, parallel workers, resume-by-reuse, `_long_path` | **Idea.** Same constants as starting points (4 retries, 0.5/1/2 s, 8 workers). |
| `updater/progress.py` lane model | **Shared interface**: showsync reports progress through a callback the launcher adapts to `ProgressState`. |
| `updater/locking.py` `InstallLock` | **Pattern** for the machine-local `.theatre_sync/.lock`. |
| `main_window.py` exit watcher, `is_theatre_running`, `mutation_guard` | **Extended** (13.2, 9.4). |
| `core/threads.CallableWorker` | All store I/O off the UI thread. |
| Staging + `.mvl-complete.json` marker + `os.replace(staging, final)` | **Does not apply** to scenes: a scene tree cannot be swapped whole (fixed relative paths, open handles, user files, `.orphaned`). Per-file replace + journal instead. |
| `planner` materialise-by-hardlink | **Does not apply** (9.1: copy, never link). |
| Immutable releases, `current.json` as the only pointer | **Does not apply**: scene heads are mutable-by-append and multi-writer; there is no single local pointer of truth. |

## 14. Force-break and orphaning (the orchestrator's question 10; D6, AC4)

1. Lock admin opens the scene's lock panel in the launcher. The launcher shows the break action only if the ID token's
   `cognito:groups` contains the lock-admin group (agent proposal: `theatre-lock-admin`). Trusted mode: this check is
   in the UI only (bypassable, accepted by D6). Service mode: the service verifies it (section 16).
2. Reason is required. The launcher does a fresh head read, then `create_exclusive(gen-<G>.broken)` with
   `fence_version`. AlreadyExists with `.broken` = already broken; with only `.released` → the holder released
   meanwhile; still writes `.broken` (precedence: broken wins; harmless because the holder's work is published).
3. Audit event `lock.break` and an inbox notice to the holder's `sub`.
4. **Notifying the holder** (agent proposal): the holder's launcher reads its inbox at start and every 5 minutes while
   running, and polls its held generations on the same timer. On a break: a toast, `checkout.json` → `state: broken`,
   and Theatre (if open) shows the notice (section 12). If the holder's launcher is offline, they learn at next start.
   No email in v1.
5. **Holder's next launch** (or right after Theatre exits): the launcher computes local changes vs base (9.2), plus any
   pending snapshot in the journal, and **moves** them to `{seq}/.orphaned/<os_user>_<UTC>/` preserving relative
   paths, with `orphan.json` (`{base_version, lock_gen, broken record, files}`). Then it materialises the current head
   read-only and rewrites `checkout.json` with `state: readonly` (C4; never deleted). Never published, never deleted (D6). Audit `orphan.moved` (counts only).
   A fenced commit of the holder's (5.5) is treated the same way: its files are orphaned too.

**Audit format**: one JSON file per event under `projects/{proj}/audit/{YYYY-MM}/`, name
`{utc compact}_{event}_{uuid}.json`, content `{"format":1,"event","unit","gen","version","by":{...},"utc","detail":{...}}`.
Created with create-exclusive (never appended: concurrent SMB appends from several clients interleave). Trusted mode:
written by clients, forgeable by anyone with write access (stated, accepted). Service mode: written only by the service.

## 15. First-time import of existing shows (the orchestrator's question 11)

Agent proposal:
1. Precondition: the scene is not in the store (`unit.json` absent). The sequence directory on the importer's machine
   is the source.
2. The importer opens it in Theatre (unmanaged → writable) and runs **Prepare for sync** (console
   `Theatre.Sync.Prepare`), which writes `deps.json`. Any "anything else" dependency (10.2) must be fixed first.
3. The launcher's **Import scene** action: `create_exclusive(unit.json)` (a second importer of the same name fails
   here and is told who imported it), publishes required dprim/assembly/environment units first, then the scene as
   version 1 (`kind: "import"`) at **whatever scene format it is**, taking and keeping the lock.
4. The importer then upgrades in Theatre (doc 105/112 upgrader) and closes → version 2. History therefore holds the
   pre-upgrade format; `.theatre_backup/` stays excluded.
5. Other machines that have their own unmanaged copy of the same sequence: the launcher detects a local tree with no
   `.theatre_sync/` whose name matches a store unit, and offers "replace with the store's version" — the local copy is
   moved to `.orphaned/<os_user>_<utc>_preimport/` first.
Who may import: any signed-in user (agent proposal; import is additive and the first import wins).

## 16. Trusted-network and service modes (the orchestrator's question 7; D6)

**Same records, same layout, same code** in both. `store.json.mode` says which; a launcher configured for direct
writes refuses to write to a store whose `mode` is `service` (defence in depth on top of the ACL). Moving a site from
trusted to service = deploy the service, flip `mode`, change share ACLs. No data migration.

Service API (HTTP + JSON, minimal; semantic operations, never raw primitives — a raw "create any file" endpoint would
re-open every bypass the service exists to close):

| Method | Path | Rule enforced by the service |
|---|---|---|
| `GET` | `/v1/whoami` | token valid; returns sub, name, groups |
| `HEAD`/`PUT` | `/v1/blobs/sha256/{hex}` | streams to temp, hashes on the server, refuses a mismatch, rename-into-place; resumable with `Content-Range` |
| `POST` | `/v1/units/{proj}/{kind}/{name}/lock` | acquire for the caller (holder identity from the token, never the body) |
| `POST` | `.../lock/{gen}/release` | caller is the holder |
| `POST` | `.../lock/{gen}/break` | caller in lock-admin group; reason required |
| `POST` | `.../lock/{gen}/seen` | caller is the holder |
| `POST` | `.../head` | body `{parent, manifest, lock_gen, checkin_id, kind, message}`; caller holds live `lock_gen`; manifest and every blob it lists exist; `create_exclusive` |
| `POST` | `/v1/units/{proj}/{kind}/{name}` | create `unit.json` (import) |
| `POST` | `/v1/inbox/{sub}` | service-internal on break |

Reads (head, manifests, blobs, lock status) go straight to the share with read-only access. All writes on the host are
serialised per unit by an in-process mutex, so in service mode correctness no longer depends on SMB create-exclusive
across clients at all.

**Auth**: the launcher sends the Cognito ID token (`Authorization: <id_token>`, raw, as `api_client` does today). The
service verifies the JWT signature against the pool's JWKS (fetched over HTTPS, cached, refreshed on unknown `kid`),
`iss`, `aud` = the launcher's app client id, `token_use = id`, `exp`; lock admin = `cognito:groups` contains the
configured group. Consequence: the service host needs outbound HTTPS to Cognito (consistent with the accepted
sign-in dependency).

**Deployment** (open question Q6, agent proposal default): a **Windows service** running as a **group Managed Service
Account (gMSA)** that alone has write ACLs on the store share; artists get read. Rationale: client studios on SMB are
overwhelmingly Windows/AD shops; a gMSA means *no password exists in any config file* (the credential is the machine
identity, rotated by AD), which is exactly the anti-pattern D11 calls out. Second packaging: an OCI container for
Linux/NAS hosts, with the share credential supplied by the host's secret store. Same code; TLS terminated by the
service (site certificate) or a reverse proxy.

## 17. The transport package (the orchestrator's question 13; D11)

Proposed name: **`showsync`** (agent proposal; plain, says what it is, no collision with `valkyrie`, `theatre_py` or
`mvl_launcher` names). Pure Python 3.13 stdlib on the client; the service adds only a JWT library
(e.g. `PyJWT` + `cryptography`, server side only).

```
showsync/
  __init__.py
  core/
    action.py         Action base: keyword-only INPUTS/OUTPUTS, state enum, pre_execute/process/post_execute
    registry.py       explicit {(platform, action): class} table, filled at import of each platform package
    errors.py         typed errors (section 18)
    credentials.py    CredentialProvider protocol; NullCredentials (the client default)
    paths.py          ProjectRootResolver protocol (pluggable, replaces showspec); key validation; long paths
    progress.py       ProgressFn, adapters
  platforms/
    memory/           thread-safe dict store + optional multiprocessing server (for process races)
    smb/              create_exclusive, put, read, list, stat, verify, partials
    s3/  azure/       later: stubs that run the contract suite against emulators
  transport.py        Backend facade built from the registry
  store/              units.py manifest.py blobs.py head.py commit.py fetch.py rollback.py
  locks/              generations.py fence.py audit.py inbox.py
  worktree/           scan.py materialise.py snapshot.py orphan.py checkout.py journal.py
  service/            server.py (stdlib http.server + TLS), auth.py (JWT), client.py (the service-mode writer)
  testing/            contract/ (suites), faults.py (fault-injection backend wrapper)
  _extras/impersonation/   NOT in the client distribution (separate package `showsync-impersonation`)
```

| From Valkyrie | Verdict |
|---|---|
| Action class with `INPUTS`/`OUTPUTS`, keyword-only construction, state enum, `pre_execute`/`process`/`post_execute` | **Kept** |
| Actions resolved per platform | **Kept**, via an explicit registry instead of `importlib.find_spec` (PyInstaller) |
| `_execute` swallowing every exception to a bool + `print` | **Changed**: errors propagate as typed exceptions; `logging`, never `print` |
| Committed key / encrypted credential files / plaintext key in package metadata | **Forbidden** (D11). Described abstractly: a decryption key committed beside the ciphertext it unlocks is no protection at all. |
| Import-time rez environment dependencies | **Forbidden** |
| Hard-coded corporate domain name | **Forbidden** |
| Hard dependency on the pipeline's showspec | **Forbidden**: `ProjectRootResolver` is injected |
| Writing straight to the destination | **Forbidden**: every put is temp → verify → rename |
| Impersonation via environment-named super user | Replaced by an optional injected `CredentialProvider`; absent from the client build |

**AC11 check** (a test that runs in CI on the built PyInstaller `dist/` folder and on the `showsync` sdist):
fails on any of: case-insensitive `MVLHQ`; `REZ_` or `import rez`; files named `*.key`, `*.enc`, `*.pem`, `*.pfx`;
private-key headers; Fernet-shaped tokens (`[A-Za-z0-9_-]{43}=`); `SUPER_USER`; the module name of the impersonation
extra; `password` / `secret` assignments with a literal value. An allow-list file with reviewed exceptions, each with
a reason. It also asserts `showsync._extras` is absent from `dist/`.

## 18. Primitive interface (the orchestrator's question 14)

```python
from __future__ import annotations
from dataclasses import dataclass
from typing import BinaryIO, Callable, Protocol

ProgressFn = Callable[[int], None]          # bytes just transferred (may be negative on a rewind)

@dataclass(frozen=True)
class ObjectInfo:
    key: str
    size: int
    modified_utc: str | None                 # backend-reported; display only

class StoreError(Exception): ...
class NotFound(StoreError): ...
class AlreadyExists(StoreError): ...
class TornRecord(StoreError): ...            # exists but empty/unparseable (smb only in practice)
class IntegrityError(StoreError): ...        # size/sha256 mismatch after upload or on fetch
class PermissionDenied(StoreError): ...      # ACL, or a direct write to a service-mode store
class TransportError(StoreError):            # network/IO; retryable unless .retryable is False
    retryable: bool
class PreconditionFailed(StoreError): ...    # store/lock level: head moved, generation fenced/broken
class LockHeld(PreconditionFailed):
    holder: dict; gen: int

class Backend(Protocol):
    platform: str                            # "smb" | "memory" | "s3" | "azure"

    def create_exclusive(self, key: str, data: bytes) -> None:
        """Create `key` with `data`; AlreadyExists if any object (even torn) has that key. Records only, <= 64 KiB."""

    def put(self, key: str, source: BinaryIO, size: int, *, if_absent: bool,
            expected_sha256: str | None, writer_id: str,
            progress: ProgressFn | None = None) -> None:
        """Atomic: readers see NotFound or the whole object, never a prefix. Writes to a writer-owned temp,
        resumes from a previous partial of the same key, verifies size and (if given) sha256 by an uncached
        read-back, then publishes. if_absent and the key exists -> AlreadyExists (caller decides if that is OK)."""

    def read(self, key: str, *, max_bytes: int = 64 << 20) -> bytes: ...          # NotFound
    def open_read(self, key: str) -> BinaryIO: ...                                # NotFound; streaming
    def stat(self, key: str) -> ObjectInfo: ...                                   # NotFound
    def list(self, prefix: str) -> list[str]:
        """Names of immediate children of `prefix` (one level). May under-report recent creates for up to
        STALE_BOUND_S on smb; never reports an object that does not exist."""
    def replace_hint(self, key: str, data: bytes) -> None:
        """Unconditional overwrite. Allowed ONLY for keys ending in `.seen`. Anything else -> PermissionDenied."""
    def discard_partial(self, key: str, writer_id: str) -> None:
        """Delete this writer's temp for `key`. The only delete the interface offers."""
```

Keys are `/`-separated, validated by `core/paths.py` (same rules as manifest paths), and joined to the root with the
`\\?\UNC\server\share\...` extended prefix on Windows.

| Primitive | `smb` | `memory` | `s3` (later) | `azure` (later) |
|---|---|---|---|---|
| create_exclusive | `open("xb")` + write + fsync; torn possible | dict insert under a lock; torn injectable | `PutObject` with `If-None-Match: *` (412 → AlreadyExists) | `Put Blob` with `If-None-Match: *` (409/412 → AlreadyExists) |
| put (atomic, if_absent) | temp `.part` → verify → `os.rename` (no replace; exists → AlreadyExists) or `os.replace` | atomic dict swap | single `PutObject` or multipart (resume = list parts), `If-None-Match` for if_absent, `x-amz-checksum-sha256` | `Put Block` + `Put Block List` (resume = uncommitted blocks), `If-None-Match` |
| list | `os.scandir` | snapshot of keys; staleness injectable | `ListObjectsV2` with delimiter (strongly consistent) | `List Blobs` with delimiter |
| verify | unbuffered read-back + sha256 | hash | trust the SHA-256 checksum the PUT returned | read-back (Azure offers MD5/CRC64, not SHA-256) |

S3/Azure never use leases or If-Match: the append-only layout makes create-if-absent the only conditional needed, so
every backend runs the same algorithm and one contract suite.

## 19. Contract test suite (AC10: identical pass on `smb` and `memory`)

Run as one pytest parametrised over backends: `memory`, `smb` against a local temp directory (hermetic, every CI run),
`smb` against a real share (`SHOWSYNC_TEST_SHARE=\\server\share\scratch`, run by hand on the reference NAS).
Concurrency tests run with threads and with `multiprocessing` (16 processes; on `memory` via its multiprocessing
server). `faults.py` wraps any backend with injectable faults: `crash_after_create_before_write`, `crash_mid_put(at)`,
`crash_before_rename`, `crash_after_rename`, `fail_n_times(op, n)`, `stale_list(seconds)`, `bit_flip_on_upload`.

| Test | Proves |
|---|---|
| `test_create_exclusive_then_read_roundtrip` | basic create/read |
| `test_create_exclusive_existing_raises_already_exists` | collision is typed, original content unchanged |
| `test_create_exclusive_race_exactly_one_winner` | 16 procs × 1000 keys: exactly one success per key |
| `test_torn_record_counts_as_existing` | after `crash_after_create_before_write`, a second create fails; read raises TornRecord |
| `test_put_never_exposes_partial` | concurrent readers see NotFound or the full bytes |
| `test_put_if_absent_existing_keeps_original` | if_absent never overwrites |
| `test_put_if_absent_same_content_race` | 16 writers, same blob: all end in success-or-AlreadyExists, bytes intact |
| `test_put_resumes_from_partial` | `crash_mid_put` then retry transfers only the remainder and verifies |
| `test_put_bit_flip_detected_and_not_published` | corrupt upload → IntegrityError, key still absent |
| `test_read_missing_raises_not_found` | typed NotFound |
| `test_list_never_reports_nonexistent` / `test_list_converges_within_bound` | listing safety and staleness bound |
| `test_replace_hint_only_for_seen_keys` | no other overwrite path exists |
| `test_discard_partial_cannot_touch_published_keys` | the only delete is scoped |
| `test_key_validation` | rejects `..`, absolute, drive, reserved names, case-only duplicates; accepts 400-char keys |
| `test_head_commit_creates_n_plus_1` | store commit |
| `test_head_commit_conflict_precondition_failed` | CAS loses cleanly |
| `test_head_commit_retry_recognises_own_checkin_id` | idempotent retry |
| `test_torn_head_is_skipped_and_number_burned` | gaps allowed, head resolution correct |
| `test_late_completed_head_record_resolves_deterministically` | highest valid wins; history marks abandoned |
| `test_fenced_head_after_break_is_invalid` | section 5.5 |
| `test_stale_list_never_double_commits` | `stale_list(30)`: two committers, one version |
| `test_checkin_crash_at_each_step_then_retry` | parametrised over steps 1-7: invariants hold, final state = one new version, lock released only after commit |
| `test_rollback_is_new_version_with_old_manifest` | head never moves back |
| `test_fetch_verifies_every_blob` | corrupted blob on fetch → IntegrityError |
| `test_manifest_excludes_sync_orphaned_backup` | exclusions |
| `test_lock_acquire_free_creates_next_gen` | locks |
| `test_lock_acquire_held_raises_lock_held_with_holder` | holder info for the UI |
| `test_lock_race_exactly_one_holder` | 16 procs × 1000 acquire/release cycles: never two live holders of one generation (AC5 on `memory`; the NAS run is doc 114) |
| `test_release_then_acquire_gets_g_plus_1` | generations dense |
| `test_break_and_release_race_broken_wins` | precedence |
| `test_torn_lock_completed_from_creator_journal` | torn lock recovery |
| `test_stale_list_cannot_grant_second_holder` | section 5.4 argument, executed |
| `test_audit_event_per_operation` | acquire, release, break, commit, rollback, import |
| `test_materialise_resume_after_crash` / `test_local_edit_detected` / `test_refresh_orphans_local_edits_never_deletes` | worktree (backend-independent, run once) |
| `test_service_*` (non-admin break 403, non-holder head 403, bad/expired/wrong-audience token 401) | service rules (service suite) |
| `test_client_build_has_no_secrets_rez_or_domain` | AC11 |

## 20. Long paths, garbage, integrity (the orchestrator's question 8)

- **Long paths.** Store keys are short (`blobs/sha256/ab/cd/<64>` ≈ 85 chars). The working tree is the problem: route
  artifacts reach `{RootPath}/{proj}/publish/sequences/{seq}/{shot}/takes/{slot}/route_<8hex>/route_<8hex>_v001/
  {seq}_{shot}_{slot}_route_<8hex>_v001.usdc`. showsync uses `\\?\` for every local and UNC path. Theatre and USD are
  outside our control: the launcher warns when a materialised path exceeds 240 characters and recommends a short
  `RootPath`.
- **Garbage.** Blobs uploaded by a check-in that never committed stay forever in v1. **No GC in v1**, deliberately: on
  a write-once store a collector racing an in-flight check-in can delete a blob that check-in already uploaded and is
  about to reference; the version then commits with a missing blob, and nobody finds out until a fetch fails. A future
  GC must run only inside the service (single writer), under a store-wide maintenance lock that check-ins also take,
  mark-and-sweep from every head record of every unit, and only collect blobs unreferenced **and** older than 30 days.
  Writers reap their own `tmp/<writer-id>/` parts older than 7 days.
- **Integrity.** Every blob is verified by sha256 after upload (before it gets its real name) and after every
  download. Manifests are blobs, so the head record's `manifest` hash seals the file list.

## 21. Decisions in this document

| # | Decision | Door |
|---|---|---|
| A1 | Append-only `head/` and `lock/gen-*` directories; create-exclusive is the only exclusivity primitive; no deletes of records. | **Door: one-way** (record format and layout, D1/D4) |
| A2 | Record JSON shapes in 4.1 (`format: 1`), store layout in section 4, blob fan-out `blobs/sha256/ab/cd/<hex>`. | **Door: one-way** |
| A3 | Torn records count as existing; torn head numbers are burned; version numbers may have gaps. | **Door: one-way** (readers depend on it) |
| A4 | Fencing by `fence_version` in the break tombstone. | **Door: one-way** |
| A5 | Manifest exclusions incl. `.theatre_backup/`; versioned by `exclude_rules`. | Two-way (bump `exclude_rules`) |
| A6 | Last-seen = holder's clock, display only, no expiry. | Two-way |
| A7 | Materialise by copy (never link), per-file replace with a journal; never while Theatre has it open. | Two-way |
| A8 | Theatre decides read-only from `checkout.json` by OS user + machine; never reads the store in v1. | Two-way |
| A9 | Theatre computes dependency closure (`deps.json`); check-in refuses unknown local dependencies. | Two-way |
| A10 | Rollback = new version with an old manifest. | Two-way (follows from A1) |
| A11 | Service API is semantic, not raw primitives; same records in both modes. | **Door: one-way** for "same records in both modes" (a site's data must survive a mode switch); the API shape itself is two-way (versioned `/v1`) |
| A12 | Cognito ID token verified by the service; group claim for lock admin. | Two-way |
| A13 | Package `showsync`, explicit registry, typed errors. | Two-way |
| A14 | No GC in v1. | Two-way |

## 22. Risks that remain after this design

| Risk | Status |
|---|---|
| Client NAS whose create-exclusive is not atomic (clustered Samba, NFS-backed, DFS multi-target) | Detected by doc 114 run on that NAS; fallback service mode only. |
| Admin break racing a commit (5.5 residual) | Work orphaned locally, never lost; head may step back once. |
| Theatre crash leaves `deps.json` stale | Check-in flagged `deps_verified: false`; Theatre re-verifies on next open. |
| Half-finished work published on close (doc 110) | Unchanged by this design; history + rollback. |
| Launcher closed while Theatre runs | Check-in deferred to next launcher start (13.3); quit warning. |
| Restoring a NAS snapshot over the live store | Runbook forbids; would break generation density. |
| Trusted-mode audit is forgeable | Accepted (D6); service mode fixes it. |

## 23. Open questions for the lead (each with the default this design assumes)

| Q | Question | Default (agent proposal) and why |
|---|---|---|
| Q1 | Package name. | `showsync` — plain, no collisions. |
| Q2 | Lock-admin Cognito group name. | `theatre-lock-admin` — needs creating in the pool. |
| Q3 | Local environment assemblies (`publish/environments/{category}/`) are shared, mutable and re-saved by `ensure_env_assembly`. | Add a fourth unit kind `environment` with the assembly rules (lock per unit, versions, scenes pin). Without it, check-in must refuse every scene that uses a local environment, which blocks real work. |
| Q4 | Project style packs (`blockout/styles/`). | Not synced in v1 (no scene references them); a later `project` unit. |
| Q5 | Where the store root lives. | A separate share (or folder) from `T:`, configured per site in `store.json` + launcher config. |
| Q6 | Write service deployment. | Windows service under a gMSA (no stored password); container as the second packaging. |
| Q7 | "Check in, keep lock" while Theatre is open. | v1 only when Theatre is closed on that scene; in-editor checkpoint later. |
| Q8 | Empty check-in (no changes). | Creates no version; lock still released. |
| Q9 | Who may import a scene. | Any signed-in user; first import wins. |
| Q10 | Holder notification channel. | Inbox file + launcher toast + Theatre banner; no email in v1. |
| Q11 | `STALE_BOUND_S`. | 30 s, revised by doc 114's measurement. |

## 24. Build slices (for the orchestrator)

| # | Slice | Discipline | Size | Depends on | AC |
|---|---|---|---|---|---|
| 1 | SMB race spike (doc 114): script + lead runs it on `T:` | qa + python | S | — | 5 (evidence), gates trusted mode |
| 2 | `showsync` core: action/registry/errors, `memory` + `smb` backends, faults, contract suite (primitive tests), AC11 scan | python | M | 1 | 10, 11 |
| 3 | Store: manifests, blobs, head resolution, commit, fetch, rollback, store tests | python | M | 2 | 2, 10 |
| 4 | Locks: generations, tombstones, fencing, audit, inbox, lock tests | python | M | 2, 3 | 1, 4, 5 |
| 5 | Worktree: materialise, scan, snapshot cache, journal, orphaning, `checkout.json` | python | M | 3, 4 | 1, 3, 4 |
| 6 | Theatre side: read-only from `checkout.json` (`SetPermissionToSave`), `-TheatreSessionMarker`, save-all prompt, broken-lock watcher + banner, `deps.json` writer (`utils/sync_deps.py`), `Theatre.Sync.Prepare` | unreal + python | M | contract only | 1, 2, 3, 4 |
| 7 | Launcher: lock badges, acquire+fetch on open, exit-watcher check-in, crash prompt, start-up recovery pass, keep-lock button, admin break UI, quit warning, import | launcher | L | 3, 4, 5, 6 | 1, 2, 3, 4 |
| 8 | Write service + JWT auth + Windows-service/gMSA packaging + ACL runbook | python + deployment | L | 3, 4 | 4 (service part) |
| 9 | End-to-end acceptance on `T:` with two machines | qa | M | 7 (8 for service mode) | 1, 2, 3, 4, 5, 10 |

## 25. Cross-doc working contract (owned here)

Unchanged, with these **refinements** (112/113 must read them):
1. Scene unit root is `{RootPath}/{proj}/publish/sequences/{seq}/` (F1), not `{RootPath}/{proj}/sequences/{seq}/`.
2. Version numbers are monotonic but **may have gaps** (torn/fenced numbers are burned). A pin (doc 113) records
   **version number and manifest sha256**, and a consumer trusts the hash.
3. **Proposed fourth unit kind `environment`** (Q3) — pending the lead.
4. `checkout.json` gains `state` (`held` | `broken`), `os_user`, `machine` inside `holder`, and Theatre compares
   **OS user + machine**; a scene directory with **no `.theatre_sync/` at all is unmanaged and writable**.
5. Marker path: `{seq}/.theatre_sync/sessions/<session_id>.clean`, passed as `-TheatreSessionMarker="<path>"`.
   Theatre writes `deps.json` immediately before the marker.
6. Exclusions: `.theatre_sync/`, `.orphaned/`, `.theatre_backup/` (decided, 9.3), plus OS noise and
   `*.showsync-tmp`.

## Store format version (lead 2026-11-13)

Added with slices B1/B2. Same rule as Theatre's scene format (doc 105): read every older format, write only the
current one, and never guess at a newer one.

**`store.json`** carries an integer `format` (the store format; the key already in section 4). Missing means 1.
Current = 1 (`showsync.store.STORE_FORMAT_VERSION`).

| `store.json` says | Client behaviour |
|---|---|
| `format` = the client's own | read and write |
| `format` newer than the client's | **read-only**: no lock acquire, release, break or last-seen stamp; no unit create; no blob upload; no check-in or rollback (no head advance); no audit or inbox record. Head, history, manifests and fetch still work. The UI says "update the launcher". |
| `format` older than the client's | read-only until an explicit store upgrade (none exists at format 1) |
| `format` not a positive integer, or `hash` not `sha256`, or an unknown `mode` | refused loudly (`TornRecord` / `UnsupportedFormat`); not even reads |
| `mode: "service"` | read-only for a direct-writing client (section 16) |

Refused writes raise `StoreReadOnly` (a `PermissionDenied`) carrying the reason. Every write path checks the guard
before touching the share, so a read-only client writes nothing. Individual records keep their own `format` and
the section 4.1 rule: a newer record format is refused loudly (`UnsupportedFormat`), never skipped. A store format
bump is what announces a record format change.

**`checkout.json`** (`{seq}/.theatre_sync/checkout.json`, section 12) also carries an integer `format`, missing
means 1, current = 1 (`showsync.worktree.CHECKOUT_FORMAT_VERSION`). A reader that finds a newer format treats the
scene as read-only. Format 1 is the section 12 shape with two changes that follow lead ruling 3 in doc 115
(read-only is keyed on the Cognito `sub` plus a stable machine id, not on the OS user):

- `holder` carries `machine_id` beside `sub`, `name`, `os_user`, `machine`. Writable requires `state: "held"` and
  `holder.sub` + `holder.machine_id` equal to the current user's (ASCII case-insensitive). `os_user` and `machine`
  are display only.
- `state` may also be `"readonly"`: what the launcher writes after a read-only fetch, so a managed scene is never
  taken for an unmanaged one (doc 115 reconciliation 3). Any state other than `held` is read-only, including
  states a future format adds.

Only `state`, `holder.sub` and `holder.machine_id` decide access. Unknown extra fields are ignored, so adding a
field is not a format bump.

**Shared fixture — both sides must test against it.** `C:\dev\python\showsync\tests\fixtures\checkout\`:

| File | Content |
|---|---|
| `cases.json` | One case per rule: the exact file text (or none), whether `.theatre_sync/` exists, the current `sub` and machine id, and the expected access (`writable` / `readonly`) plus a reason code (`unmanaged`, `held_by_you`, `no_checkout`, `unparseable`, `newer_format`, `lock_broken`, `not_held`, `no_identity`, `other_user`, `other_machine`). |
| `checkout_v1_held.json` | The golden file the launcher writes for a held checkout (canonical JSON). |

showsync runs every case against its reference implementation (`showsync.worktree.decide`,
`tests/store/test_formats.py`). Theatre's C++ reader (slice D1) must run the same cases in an automation test
and get the same access and reason for each. A change to the rule changes `cases.json` first, so a side that
disagrees fails its own test. How Theatre learns the current `sub` and machine id is slice D1's to decide; with
neither known, the answer is read-only (`no_identity`).
