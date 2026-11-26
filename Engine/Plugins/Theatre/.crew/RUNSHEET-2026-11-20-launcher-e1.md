# Run sheet 2026-11-20: launcher slice E1 (multi-user show sync in the Mihira launcher)

Needs:
- The **D1 Theatre build** at `C:\dev\UnrealEngine` (`Engine\Binaries\Win64\Theatre.exe` built with `Source/Theatre/Private/Sync/`).
  The deployed `C:\Theatre` build has no D1 code, so every block launches the dev build (setup's `--dev-theatre`).
- The launcher **from source**: `C:\dev\python\mvl_launcher` (`python run.py`). showsync is read from
  `C:\dev\python\showsync\src` (nothing is installed). **Close the installed Mihira Launcher first**: one launcher at a time.
- Two steps. **Step A (blocks 0-11)**: a local temp store `C:\scratch\e1\store`. **Step B (blocks 12-16)**: the real NAS
  store root, on a scratch project. Nothing ever writes the real scene: `setup` points Theatre's RootPath AND the launcher at a
  scratch copy under `C:\scratch\e1\root`, and `restore` puts config.json, the project ini and the timeline uassets back.
- Scene for the happy path: **gen63 `sc04`** (17 KB, no previz / dprim references). The launcher opens the folder named by
  the row's code, so in block 1 check that the gen63 row you use launches `sc04` (the console prints
  `launched Theatre - project=gen63 sequence=sc04`). If no gen63 row opens `sc04`, stop and tell me which rows exist.
- Close Theatre with the window's X (the D1 save prompt hangs on the window close). "Kill Theatre" means the PowerShell line
  given in the block.
- The console drawer at the bottom of the project screen shows every `[sync]` line. Paste them when something differs.

**AMENDED 2026-11-24:** the scene is **gen63 `sc04`** = the launcher's "Scene 4" row. The launcher opens
`sc` + the scene number padded to two (`models.Sequence.launch_code`), so the folder must be `sc04`; the hand-made
`sc_04` / `sc050` folders are never listed. `C:/projects/gen63/publish/sequences/sc04` exists since 2026-11-24 (a new,
empty, format-3 scene Theatre created when the lead opened Scene 4), so setup copies it like any scene; no Upgrade
prompt in block 2. Setup ALSO redirects the dev build's own RootPath
(`Engine/Source/Programs/TheatreEditor/Config/DefaultTheatre.ini`, backed up and restored): the dev Theatre.exe never
reads the show project's ini, so before this fix it opened the real tree. Step B (gen63a) has no `sc04` yet: open
Scene 4 in gen63a once through the launcher BEFORE its setup (that creates it), then setup with `--seq sc04`.

## Block 0: setup (launcher and Theatre CLOSED, PowerShell)

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py setup --proj gen63 --seq sc04 --store C:\scratch\e1\store --dev-theatre C:\dev\UnrealEngine
C:\Python\Python313\python -m pytest -q -p no:cacheprovider tests\test_sync_engine.py tests\test_sync_config_state.py tests\test_sync_ui.py tests\test_e1_runsheet_tool.py
reg query HKLM\SOFTWARE\Microsoft\Cryptography /v MachineGuid /reg:64
```

Expect: `initialised scratch store C:\scratch\e1\store: <uuid> (trusted)`, `SETUP OK`; `62 passed`; your MachineGuid (note it:
it is the `machine_id` in every lock you take).

## Block 1: sync on, nothing in the store yet

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Sign in. Open the console drawer. Open project **gen63**.

Expect:
- Console: `[sync] checking scenes this machine has checked out...`, no error after it.
- In the scene list, under the sc04 row: `Not in the store`, and a **Sync** button whose menu has only
  `Import into the store…`. Rows for scenes with no local copy under `C:\scratch\e1\root` show `Not in the store` and no Sync
  button. (Every other gen63 scene has no local copy in the scratch root.)

## Block 2: first-time import (sc04 becomes v1)

In the launcher: sc04 row > **Sync > Import into the store…** > **Import**.

Expect: console `[sync] importing gen63/sc04...`, then the launch lines with `sequence=sc04`; Theatre starts.
(The MCP / agent dots go red after the 600 s bridge wait or earlier: there is no agent install in dev mode. Ignore them.)

In Theatre: open the scene as you normally do. **sc04 is scene format 1** (checked 2026-11-24: its master has no
`theatre:sceneFormat` stamp), so Theatre asks "made with an older Theatre ... Upgrade it?": click **Upgrade** (and **Yes**
if it asks to build the timeline from USD alone - this machine may hold no gen63 sc04 timeline). It upgrades the
scratch copy only; v1's record then reads `scene_format=3`. Then in the editor console:

```
Theatre.Sync.Status
```

In PowerShell (Theatre still open):

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py local C:\scratch\e1\root\gen63\publish\sequences\sc04
```

Expect:
- Status: `managed, WRITABLE (held_by_you), unit gen63/scene/sc04, session <32 hex>`. The session id equals the one in
  `session.json` below (the launcher's `-TheatreSessionMarker`).
- `checkout.json`: `"state": "held"`, holder `sub` = your Cognito sub, `machine_id` = your MachineGuid from block 0.
- `grant.json`: `"state": "held"`, `gen 1`. `session.json`: your session id, `pid` = Theatre's.

In Theatre: change something small (move a light), Save, close Theatre (X), answer the save prompt.

Expect, within ~2 s of Theatre exiting:
- Console: `[sync] Theatre closed - checking sc04 in...`, `[sync] sc04: checked in (v1); lock released`.

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py status C:\scratch\e1\store gen63/scene/sc04
C:\Python\Python313\python scripts\showsync_site.py local C:\scratch\e1\root\gen63\publish\sequences\sc04
```

Expect: `lock: free`; `v1 import by <your name> on <your machine> ... deps_verified=True scene_format=3`;
`checkout.json` `"state": "readonly"`; `clean markers: ['<session id>.clean']`.
Close and reopen the scene modal: the badge reads `Free - v1`, Sync menu `Open read-only`.

## Block 3: open = acquire + fetch, close = check in (v2)

In the launcher: sc04 > **Open →**.

Expect: the modal footer says `Checking out sc04…`, then it closes and Theatre starts. Console `[sync] checking out gen63/sc04...`.
Reopen the modal (while Theatre is up): badge `Checked out by you · just now · open in Theatre`; Sync menu items
`Check in, keep lock` / `Check in and release` are **disabled** (v1: only while Theatre is closed on the scene).

In Theatre: change something, Save, close (X).

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py status C:\scratch\e1\store gen63/scene/sc04
```

Expect: console `sc04: checked in (v2); lock released`; status `v2 checkin`, `lock: free`.

## Block 4: locked by someone else = read-only

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py hold C:\scratch\e1\store gen63/scene/sc04
```

Expect `HELD by E1 Other User on WS-OTHER: gen 3`. Close and reopen the scene modal.

Expect: amber badge `Locked by E1 Other User on WS-OTHER · just now`; Sync menu `Open read-only` (and `Break lock…` only if
your Cognito user is in `theatre-lock-admins`).

Click **Open →**. Expect a dialog `Checked out by someone else` ("... checked out by E1 Other User on WS-OTHER. You can open it
read-only."). Click **Open read-only**. Theatre opens the scene READ-ONLY (D1's red badge names E1 Other User). Close Theatre (X).

Expect: no check-in line in the console (a read-only session has nothing to check in).

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py unhold C:\scratch\e1\store gen63/scene/sc04
```

Expect `RELEASED gen 3`.

## Block 5: crash = lock kept + prompt (check in, keep lock)

Launcher: sc04 > **Open →**. In Theatre: change something, **Save**. Then in PowerShell:

```
Stop-Process -Name Theatre -Force
```

Expect, within ~2 s: a dialog **Theatre didn't close cleanly** ("... closed without its clean-close marker (it crashed or was
killed). Your lock is kept.") with **Resume / Check in, keep lock / Check in and release**. Click **Check in, keep lock**.

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py status C:\scratch\e1\store gen63/scene/sc04
```

Expect: a `Checked in` dialog (`... (v3); lock kept`); status `v3 checkin`, `lock: HELD gen 4 by <you>`. `deps_verified` is
True only if Theatre wrote `deps.json` after your last save; False is expected after a kill and is recorded, not hidden.
Reopen the modal: badge `Checked out by you · ...`; Sync menu items enabled now (Theatre is closed).

## Block 6: check in and release from the row (Theatre closed)

Launcher: sc04 > **Sync > Check in and release**.

Expect a dialog `Checked in` / `sc04: no changes; lock released.` Badge `Free - v3`.

## Block 7: quit warning + check-in at the next start

Launcher: sc04 > **Open →** (Theatre starts). Then in the launcher: avatar menu > **Quit**.

Expect a dialog **Theatre is still open** ("... on sc04. If you quit, your work checks in the next time you start the
launcher.") with **Keep running / Quit anyway**. Click **Quit anyway**.

In Theatre: change something, Save, close (X). Then:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Expect (after the automatic sign-in): console `[sync] checking scenes this machine has checked out...` then
`[sync] sc04: checked in (v4); lock released`. `showsync_site.py status ...` shows `v4 checkin`, `lock: free`.

## Block 8: store unreachable = nothing lost, retried at start

Launcher: sc04 > **Open →**. In Theatre change something, Save. Then (Theatre STILL OPEN):

```
Rename-Item C:\scratch\e1\store store_off
```

Close Theatre (X). Expect a dialog **Check-in did not finish** ("... not reachable ... Nothing is lost; check-ins are retried the
next time the launcher starts."). Quit the launcher (no warning: nothing is open). Then:

```
Rename-Item C:\scratch\e1\store_off store
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Expect: `[sync] sc04: checked in (v5); lock released` after sign-in.

## Block 9: lock broken while Theatre is open (banner) = work moved to .orphaned

Launcher: sc04 > **Open →**. In Theatre change something and **Save** (this is the unpublished work). Then:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py break C:\scratch\e1\store gen63/scene/sc04 run sheet block 9
```

Expect `BROKEN gen 7 (now=True) fence_version=5 notice_posted=True` (gens so far: 1 import, 2 block 3, 3 the fake
hold, 4 block 5-6, 5 block 7, 6 block 8, 7 now). Within ~1 minute (setup set the poll to 1 minute):
- console `[sync] Your lock on gen63/scene/sc04 was broken by E1 Fake Admin: run sheet block 9` and
  `[sync] Your lock on sc04 was broken. Theatre shows it; your work moves aside once it closes.`;
- Theatre shows D1's broken-lock notice (`checkout.json` is now `"state": "broken"`).

Close Theatre (X). Expect a dialog **Your lock was broken** naming `...\sc04\.orphaned\<you>_<UTC>`.

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py local C:\scratch\e1\root\gen63\publish\sequences\sc04
Get-ChildItem -Recurse C:\scratch\e1\root\gen63\publish\sequences\sc04\.orphaned | Select-Object -First 20 FullName
```

Expect: `checkout.json` `"state": "readonly"`; `.orphaned` holds one `<you>_<UTC>` folder with `orphan.json` and `files\...` =
the layer(s) you saved in this block. The tree itself is back at v5.

## Block 10: admin break from the launcher (only if you are in `theatre-lock-admins`)

Skip if your Cognito user is not in the group (the break button is shown from the token's `cognito:groups`; trusted mode).

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py hold C:\scratch\e1\store gen63/scene/sc04
```

Reopen the scene modal. sc04 > **Sync > Break lock…**. Expect a dialog `Break E1 Other User's lock on sc04?` with a reason
field; **Break lock** stays disabled until the reason is non-blank. Type `run sheet block 10`, click **Break lock**.

Expect a `Lock broken` dialog. `showsync_site.py status C:\scratch\e1\store gen63/scene/sc04` shows
`lock: free (highest gen 8)`.

## Block 11: a scene that uses legacy previz is refused, never half-checked-in

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py restore
C:\Python\Python313\python scripts\e1_runsheet.py setup --proj cor --seq sc01 --store C:\scratch\e1\store --dev-theatre C:\dev\UnrealEngine
C:\Python\Python313\python run.py
```

(Quit the launcher before the first line.) Open project **cor**, Scene 1 row (`sc01`) > **Sync > Import into the store…** >
**Import**. In Theatre run `Theatre.Sync.Prepare`, then close Theatre (X).

Expect a dialog **Check-in did not finish**: "sc01 can't be checked in: it uses files outside the store. Fix them in Theatre,
then close it again. Your lock and work are kept." followed by `legacy_dprim: ...` / `draft: ...` lines naming
`characters/dprims/manny/...`, `props/previz/.../draft/...`. `status ... cor/scene/sc01` shows NO version and the lock HELD by you.
(cor sc01 is the real-data case: every scene on legacy dprims or previz drafts is refused until the previz adoption step, D3.)

Clean up the held lock:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py break C:\scratch\e1\store cor/scene/sc01 run sheet block 11 cleanup
```

Expect `BROKEN ...`; within a minute the launcher shows **Your lock was broken** and moves the WHOLE scratch copy of sc01 to
`sc01\.orphaned\<you>_<UTC>\` (an import that never published is entirely unpublished work; nothing is deleted). This is the
current design's answer to "an import that can't finish"; see the E1 report's open question. Quit the launcher, then:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py restore
```

Expect `RESTORE OK`. Step A is done.

## Block 11a: Abandon import (an import held but never checked in; launcher and Theatre CLOSED)

Added 2026-11-20 with the launcher's **Sync > Abandon import…**. Own scratch dir and own scratch store
(`C:\scratch\e1b`), so it does not depend on blocks 1-11; the same scene as the happy path. Every PowerShell block sets
`E1_SCRATCH` itself: run each one whole, in any window.

```
$env:E1_SCRATCH = 'C:\scratch\e1b'
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python -m pytest -q -p no:cacheprovider tests\test_sync_abandon_import.py
C:\Python\Python313\python scripts\e1_runsheet.py setup --proj gen63 --seq sc04 --store C:\scratch\e1b\store --dev-theatre C:\dev\UnrealEngine
(Get-ChildItem -Recurse -File -Force C:\scratch\e1b\root\gen63\publish\sequences\sc04 | Measure-Object Length -Sum) | Format-List Count,Sum
C:\Python\Python313\python run.py
```

Expect `13 passed`; `initialised scratch store C:\scratch\e1b\store: <uuid> (trusted)`, `SETUP OK`; a file `Count` and `Sum`
(note both). The launcher starts.

Sign in, open **gen63** > sc04 > **Sync > Import into the store…** > **Import**. Theatre starts. Reopen the scene modal (Theatre
still up): the Sync menu has `Abandon import…` **disabled** (only while Theatre is closed on the scene). Then kill Theatre so the
import is NOT checked in:

```
Stop-Process -Name Theatre -Force
```

In the **Theatre didn't close cleanly** dialog click outside it (dismiss). Reopen the modal: sc04's Sync menu has
`Check in, keep lock`, `Check in and release` and `Abandon import…`, all enabled. Click **Abandon import…**: the dialog says
nothing is moved or deleted. Click **Abandon import**.

Expect a dialog **Import abandoned**: "sc04: import abandoned; the lock is released. Your local files are where they were and
the scene is not managed by show sync any more." The badge reads `Not in the store (an earlier import was never checked in)`
and the Sync menu has only `Import into the store…`.

```
$env:E1_SCRATCH = 'C:\scratch\e1b'
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py status C:\scratch\e1b\store gen63/scene/sc04
C:\Python\Python313\python scripts\showsync_site.py local C:\scratch\e1b\root\gen63\publish\sequences\sc04
(Get-ChildItem -Recurse -File -Force C:\scratch\e1b\root\gen63\publish\sequences\sc04 | Measure-Object Length -Sum) | Format-List Count,Sum
Test-Path C:\scratch\e1b\root\gen63\publish\sequences\sc04\.theatre_sync, C:\scratch\e1b\root\gen63\publish\sequences\sc04\.orphaned
Get-Content "$env:LOCALAPPDATA\MihiraLauncher\showsync\checkouts.json"
```

Expect: status prints `lock: free (highest gen 1)` and **no** `v1` line (`unit.json` stays in the store: it is create-once);
`local` prints `(absent)` for every file, `clean markers: (none)`, `.orphaned: (none)`; the file `Count` and `Sum` equal the ones noted after setup (plus whatever Theatre saved before the
kill: nothing, if you did not save); `False`, `False`; `checkouts.json` has no `gen63/scene/sc04` entry.

Quit the launcher and start it again:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Sign in. Expect **no** crash dialog for sc04 (the abandoned import left nothing to recover). Then import it again: sc04 > **Sync > Import into the store…** >
**Import**, Save in Theatre, close (X). Expect `[sync] sc04: checked in (v1); lock released` (the empty unit is reused).
Quit the launcher, then:

```
$env:E1_SCRATCH = 'C:\scratch\e1b'
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py restore
```

Expect `RESTORE OK`.

## Block 12: Step B setup on the real NAS store (launcher and Theatre CLOSED)

Pick the store mode the NAS is in.

**Trusted mode** (no write service yet). If `\\<nas>\theatre-store\store.json` does not exist, the store is not initialised;
initialising it is a ONE-TIME admin step (it creates `store.json`, nothing else):

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py init \\<nas>\theatre-store
C:\Python\Python313\python scripts\e1_runsheet.py setup --proj gen63a --seq sc04 --store \\<nas>\theatre-store --dev-theatre C:\dev\UnrealEngine
```

**Service mode** (doc 127 done by IT, `store.json` says `"mode": "service"`): no init.

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py setup --proj gen63a --seq sc04 --store \\<nas>\theatre-store --service-url https://theatre-sync.<internal domain> --dev-theatre C:\dev\UnrealEngine
```

Expect `SETUP OK` (setup never initialises a NAS store). **Scratch project gen63a**: everything Step B writes lands under
`projects/gen63a/` in the real store and STAYS (the store is append-only; nothing deletes). Use no other project.

## Block 13: Step B import + open + close

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Open **gen63a** > sc04 > **Sync > Import into the store…** > **Import**. Save in Theatre, close (X). Then **Open →**, change
something, Save, close (X).

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\showsync_site.py status \\<nas>\theatre-store gen63a/scene/sc04
```

Expect: `checked in (v1); lock released`, then `checked in (v2); lock released`; status `v2 checkin`, `v1 import`, `lock: free`.
Service mode also: the records' `by` name is the same display name as in Step A (both modes use one rule).

## Block 14: Step B crash + start-up retry

Open **gen63a** sc04 > **Open →**, change, Save, then:

```
Stop-Process -Name Theatre -Force
```

In the crash dialog click outside it (dismiss: it is asked again at the next start). Quit the launcher, then:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python run.py
```

Expect the crash dialog again after sign-in. Click **Check in and release**: `Checked in` (`v3`), badge `Free - v3`.

## Block 15: Step B service mode only: sign-in and the break button

- The **Break lock…** item is shown iff the write service's `/v1/whoami` says `lock_admin: true` for you (the token's groups are
  not consulted in service mode).
- Sign out (avatar menu), sign in again, open gen63a sc04 and close Theatre: the check-in must still work (a fresh token).
  If the service answers 401 at any point, the dialog says **Sign in again**; paste the console lines.

## Block 16: restore

Quit the launcher and Theatre, then:

```
cd C:\dev\python\mvl_launcher
C:\Python\Python313\python scripts\e1_runsheet.py restore
```

Expect `RESTORE OK`. `C:\scratch\e1` is left for inspection; delete it when done. The installed launcher's config.json is
exactly as before block 0 (show sync OFF).
