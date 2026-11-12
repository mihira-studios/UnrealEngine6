# 110 — Brief: multi-user show sync + USD-only scene data

Status: BRIEF (ideation converged 2026-11-11, lead + main agent). Not designed, not built.
Next: architect → design docs for the store/lock/record format (D1, D4), the scene-format-3 schema (D8), the previz
pinning amendment to ADRs 48-50 (D7), and the transport package (D11).

## Problem

A Theatre show can only be worked on by one person on one machine. Two kinds of data resolve a Theatre scene:

- **USD data** under `{RootPath}/{proj}/publish/sequences/...` (corrected 2026-11-11; `create_shot.py:37`).
- **Per-show uassets** in the uproject: `UTheatreScene` / `UTheatreShots` and their instanced take UObjects, saved to
  `/Game/sequences/{seq}/` (`TheatreTimeline.cpp:622/798`).

Nothing shares, versions or locks either kind. Theatre is also distributed to **client studios that have no Perforce or
Git LFS licences**, and we will not resell those, so the fix must be free to redistribute and must run on
infrastructure clients already own.

## Goals

- Several users on one show, **one scene per user at a time**, pulling the same data from a shared server.
- `mvl_launcher` is the one path for fetch, check-out, check-in, lock and version history.
- Storage is pluggable:
  - v1 ships the on-prem SMB NAS backend (a `T:`-like share).
  - S3 and Azure Blob come later, behind the same interface.
  - Lore is a possible later adapter (see risks).
- **All scene and shot data now held in uassets moves into USD.**
  - USD is the source of truth.
  - Uassets are written in v1 for downgrade safety only and are **retired in the December release**.
- The uproject becomes a **toolkit**: versioned and shipped by the launcher's existing updater, never synced per show.

## Non-goals (v1)

- Two users in one scene, merging, branching, or the multiplayer editor.
- Shipping the S3 and Azure backends. Only the interface and its contract tests ship.
- Lore.
- Syncing anything in the uproject, including temporary USD cache assets and the downgrade uassets (lead accepted that
  downgrade safety is per machine).
- Holding a lock without ever having reached the server (taking a lock needs the server).
- Remote or off-site access to the `T:` published asset store.
- Modifying the pipeline's existing `valkyrie` repo (see D11).

## Users and key scenarios

- **Artist.**
  1. Picks a scene in the launcher.
  2. The launcher takes the scene lock and fetches the scene.
  3. The artist works in Theatre and closes it.
  4. The launcher checks in a new version and releases the lock.
  - Any other scene can be opened **read-only** at its latest version.
  - A scene someone else holds shows as locked, with who, which machine and since when.
- **Crash.** The lock is kept. The next launch offers to resume or check in.
- **Lock admin** (a Cognito group).
  - Can force-break a stale lock. The break is logged and the holder is notified.
  - The holder's next launch moves their unpublished local work to `{seq}/.orphaned/<user>_<UTC>/`. That work is never
    published automatically and never deleted.
- **previz author.**
  - Locks a single assembly and publishes a new version of it.
  - Every scene that uses it sees "brownstone v4 available, update?" and is never changed silently.
- **Downgrade.** An older Theatre build opens a scene using that machine's local uasset (if one exists).

## Constraints

- No paid or third-party-licensed version control. Everything must be redistributable at no cost.
- v1 storage is an SMB NAS whose Samba/Windows behaviour varies by client.
- Sign-in goes through the launcher's existing Cognito pool. On-prem clients therefore still depend on Mihira's AWS for
  sign-in (accepted).
- Doc 105's rule applies: a scene-format bump, an in-product upgrader and an old-format fixture test, all in the same
  change.
- Agents never build; the lead builds and tests. `theatre_py` is the external repo found through `THEATRE_PY_API`.
- The uproject is never written per show, except for temporary USD cache assets and the v1 downgrade uassets (both local
  only).

## Key decisions and rationale

| # | Decision | Door |
|---|---|---|
| D1 | **Build our own store on a publish model; do not adopt a version-control system.** Version files are write-once and **content-addressed**, the same model Lore uses, which keeps a later adapter cheap. Each scene has a current-version pointer changed only by compare-and-swap. No merging. *Why:* licences rule out Perforce and Git LFS, and Lore is not viable yet (see risks). | **One-way** (the store layout on disk) |
| D2 | **The lock unit is a whole scene** (the sequence directory: master, scene_clips, manifest, every shot, takes). This removes all conflicts between shots and over master. Matches the existing single-machine assumption in `report_asset_back_references`. | Two-way |
| D3 | **A lock blocks writes, not reads.** Any scene's latest version can be fetched read-only. **Theatre opens any scene whose lock it does not hold read-only**, on its own, independent of the launcher. | Two-way |
| D4 | **Lock records and pointers live inside the storage backend**, not in imaginarium (which has no authorizer and is unreachable on-prem). The store interface needs only: atomic put, put-if-absent, read, list, and compare-and-swap on the pointer. NAS: exclusive create plus a last-seen stamp. S3: conditional writes. Azure: ETag conditions or leases. | **One-way** (the record format) |
| D5 | **A checkout lock that persists across sessions.** <ul><li>Releasing: the **launcher** (its Theatre-exit watcher, not Theatre at shutdown) checks in, then releases the lock **only after a successful upload**.</li><li>Clean exit vs crash: Theatre writes a clean-shutdown marker as its last action. A missing marker means a crash: the lock is kept, and the next launch offers resume or check-in.</li><li>Unsaved work: Theatre offers "save all dirty layers" on close. Unsaved in-memory layers are not uploaded, and the prompt says so.</li><li>Failed check-in: the lock is kept and the launcher retries on the next start.</li><li>A manual "check in, keep lock" button exists.</li><li>A close produces a **check-in** (a new version, possibly half-finished). It is not an approval. Rollback to any earlier version is supported.</li></ul> | Two-way |
| D6 | **Force-break is limited to a Cognito "lock admin" group and is logged; the holder's work is moved to `.orphaned`.** Enforcement depends on the mode: <ul><li>**Service mode (the target):** a small write service on the client network holds the **only** credential with write access to the share. Artists have read-only access; every write and lock goes through the service.</li><li>**Trusted-network mode (no service):** lock and role checks happen in the UI only, and anyone with share write access can bypass them. Accepted for trusted studio networks.</li></ul> | Two-way |
| D7 | **previz assemblies:** a lock per assembly; new versions are published; **scenes pin a version**. This reverses "an overwrite propagates to every placed instance", so it amends ADRs 48-50 (unratified). **dprims:** publish-once and content-addressed. | **One-way** (the ADR amendment) |
| D8 | **Scene and shot data moves into USD**, in a dedicated sequence layer (working name `{seq}_theatre.usda`; the architect decides between that and master's `customLayerData`). <ul><li>Content: scene range, shot list and frames, `ShotPrims`, `ActiveCamera`, the camera and anim take registry, and section data (`TheatreSection.h`).</li><li>Camera takes become discoverable from USD. This removes today's rule that a take must be registered (`AdoptCameraTake`) or it is invisible in the timeline.</li><li>The **scene format goes to 3**, with an upgrader that reads the uassets.</li></ul> | **One-way** (the USD schema) |
| D9 | **v1 load order:** <ul><li>USD present → use it and **ignore any local uasset, even a newer one**.</li><li>USD absent → fall back to the uasset.</li><li>Save → write the USD first, then refresh the local uasset from what was saved.</li></ul> Uassets are never synced and are retired in December. | Two-way |
| D10 | **The uproject is a toolkit shipped by the existing updater.** Temporary USD cache assets are local to each machine, and nothing in USD may refer to one. | Two-way |
| D11 | **Transport = a NEW package written from scratch, modelled on `mihira-studios/valkyrie` but not forked or modified** (the lead's call: Valkyrie is in pipeline use, so leave it alone). <ul><li>**Keep from Valkyrie:** its structure of actions resolved per platform, with `pre_execute` / `process` / `post_execute`.</li><li>**Add:** the four store primitives (atomic temp-then-rename put, put-if-absent, compare-and-swap, list) plus hash verification after upload, resume and progress reporting.</li><li>**Backends are "platforms":** `smb` (v1), `s3` and `azure` (later), `memory` (tests).</li><li>**Must NOT carry over:** <ul><li>committed credentials or keys;</li><li>import-time rez dependencies (`REZ_PYWIN32_ROOT`);</li><li>the hard-coded `MVLHQ` domain;</li><li>a hard dependency on `mvl_core_pipeline` showspec (project paths are resolved by a pluggable function);</li><li>writing straight to the destination path (Valkyrie's `Copy` does this today).</li></ul></li><li>Impersonation is an optional, injected credential provider and is absent from the client build.</li><li>Must run on plain Python 3.13 inside the launcher's PyInstaller exe.</li><li>Working layering: transport (moving bytes) → store (versions, hashes, pointers) → locks → launcher UI.</li></ul> Converging with Valkyrie later is a separate decision, not part of this brief. | Two-way (package name and layout) |

## Risks and open questions

- **Biggest risk — compare-and-swap on SMB.**
  - In trusted-network mode, locks and pointers rely on exclusive-create being atomic on the client's NAS. Some
    Samba/oplock/DFS configurations break this.
  - Mitigations:
    - Ship a stress test that each client runs against their NAS before use.
    - Service mode avoids the problem entirely.
  - **Prove this on our own `T:` before any UI work.**
- **Security (outside this project, act now).** `mihira-studios/valkyrie` commits `VAL_KEY` as plain text in
  `package.py` (marked "TEMPORARY!") and commits both `configs/valkyrie.enc` and `configs/valkyrie.key`.
  - The `srvpipe` service account password can therefore be decrypted by anyone with repo or rez-package access or an
    artist's environment.
  - That account gets the take-ownership and restore privileges through `chown`.
  - Recommended (lead's call):
    - Rotate the `srvpipe` password.
    - Remove the key from `package.py` and from git history.
  - D11 forbids the same pattern in the new package.
- **Check-in on close publishes half-finished or broken work.** Mitigated by version history and rollback. We may later
  want an "approved" marker on top.
- **Unsaved in-memory layers are lost on close** unless the save prompt is airtight. Expect "my changes didn't sync"
  reports.
- **Stale pinned layers.** `utils/layer_registry` pins ignore changes on disk.
  - Never sync a scene while it is open.
  - After a read-only refresh, call `reload_pinned` or reopen the scene.
- **Scene size and check-in time on close** (route caches, takes, recordings). Content addressing deduplicates
  unchanged data; first check-ins will be slow.
- **Windows long paths** under a content-addressed store.
- **Lore** (researched 2026-11-11; github.com/EpicGames/lore):
  - What it is: MIT-licensed (redistribution is fine), Rust, pre-1.0, on-disk format still changing, releases every 1-2
    weeks.
  - Why not now: locks are advisory only (secondary source); it needs a central server; the reference storage is S3
    plus DynamoDB, with no filesystem or Azure backend documented; it has no built-in auth.
  - Unread so far: the server setup reference and the lock ADRs 00024 / 00030. Read them before ruling Lore out for
    good.
  - **Re-evaluate when** it reaches 1.0, enforced locking ships, and a filesystem or Azure backend is documented.
- **Open questions:**
  - Where scene data lives in USD (its own layer vs master `customLayerData`).
  - The full inventory of take and section fields to migrate.
  - First-time import of existing shows into the store.
  - Where the write service runs (container vs Windows service) and how it is deployed to clients.
  - The package name for D11.

## Acceptance criteria

1. **Locking and read-only access.** A holds sc01. B can fetch sc01 read-only but cannot take its lock, and Theatre
   opens sc01 read-only for B. B can take sc02 at the same time.
2. **Check-in on close.** A clean close of Theatre checks in version N+1, and the lock is released only after the upload
   succeeds. If the network is pulled mid-upload, the lock is kept and the next launch retries.
3. **Crash.** Killing Theatre mid-session keeps the lock, and the next launch offers resume or check-in.
4. **Force-break.** A lock admin breaks A's lock: the break is logged, A is notified, and A's next launch moves A's work
   to `.orphaned/` without publishing it. A non-admin cannot break a lock from the launcher. In service mode, a
   non-admin cannot write to the share at all.
5. **Lock race.** On the reference NAS, two machines race to take the same scene lock 1000 times; exactly one wins every
   time.
6. **USD only.** A scene with **no uassets** opens fully from USD alone, with every camera and anim take visible and
   switchable in the timeline.
7. **USD wins.** A local uasset newer than the fetched USD is ignored.
8. **Upgrade.** A format-2 scene with uassets upgrades to format 3 through the in-product upgrader (backed up, safe to
   re-run). An old-format fixture test covers it (doc 105).
9. **previz pinning.** Placing an assembly pins a version. A new version prompts the user and never changes a placed
   instance silently.
10. **Backend contract.** The transport and store contract test suite passes identically on the `smb` and `memory`
    backends.
11. **No secrets.** The client build contains no credentials, no rez dependency and no `MVLHQ` reference.

## Suggested next step

Orchestrator → architect, for:

- (a) the store, lock and record format and the transport package design (D1, D4, D11);
- (b) the scene-format-3 USD schema plus the uasset upgrader (D8, D9);
- (c) the previz pinning amendment to ADRs 48-50 (D7);
- (d) the SMB compare-and-swap test plan as the first piece of work.

Disciplines involved:

- **Python:** the new transport/store/lock package and the launcher integration; `theatre_py` handlers for the new layer
  and the upgrader.
- **Unreal:** loading timeline objects from USD, read-only mode, the clean-exit marker, the uasset fallback and its
  retirement.
- **QA:** the NAS race test and the backend contract suite.
- **Deployment:** the write service for client sites.
