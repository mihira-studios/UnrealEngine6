# 114 — Spike plan: SMB create-exclusive race test (the kill-shot for trusted-network mode)

Status: PLAN (architect, 2026-11-11). The script is not written yet; writing it is slice 1 of doc 111.
Design it tests: `111-architecture-show-sync-store-lock-transport.md` (sections 5, 8, 18).
Brief: `110-multi-user-show-sync-and-usd-scene-data-brief.md` ("Prove this on our own `T:` before any UI work", AC5).

## 1. Goal

Decide, with numbers, whether a client's SMB share can host the store in **trusted-network mode** (every artist
machine writes lock and head records directly). Doc 111 rests every exclusive decision on one primitive:
**create-exclusive** — create a file that must not already exist, and the server refuses all but one creator. If two
machines can both create the same name, locks and version heads both break and trusted-network mode is dead on that
share; the fallback is **service mode only** (one write service holds the only write credential, doc 111 section 16).

Secondary goals: measure how stale another machine's view of a directory can be (sets `STALE_BOUND_S`), learn what a
killed creator leaves behind (torn records), and record the share's configuration so a client can compare theirs.

## 2. Primitives under test, exactly as doc 111 defines them

| Name | Exact call sequence (Windows, Python 3.13 stdlib) | Used by the design for |
|---|---|---|
| **create_exclusive** | `f = open(path, "xb")` (CreateFileW `CREATE_NEW`) → `f.write(record)` → `f.flush()` → `os.fsync(f.fileno())` → `f.close()` | lock generations, head records, tombstones, audit, `unit.json` — **the thing under test** |
| **rename-no-replace** | write `tmp` fully → `os.rename(tmp, dst)` (fails if `dst` exists) | blob publish only, where a double success is harmless. Measured, not relied on. |
| **replace** | write `tmp` → `os.replace(tmp, dst)` | only the display-only `.seen` stamp. Measured for readers seeing a gap. |
| **list** | `os.scandir(dir)` names | head and lock directory reads |
| **by-name read** | `open(path, "rb").read()` | the head "forward probe" |

The spike uses **the same calls the product will use**, so a pass is evidence for the product, not for a lookalike.

## 3. Harness design

One file, `smb_race.py`, Python 3.13 **stdlib only** (no rez, no pip installs), runnable as
`python -I smb_race.py <subcommand> ...`. Proposed home in the repo:
`C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py`; the lead copies it to
`C:\theatre_sync_spike\smb_race.py` on every test machine.

**Roles**
- **coordinator** (machine A, one window): listens on TCP port 47811, publishes its address in
  `<run dir>\coordinator.json` on the share (so workers need no hostname typed in), runs the test plan, sends "GO
  round i" to every worker at once, collects results, writes the summary. It also checks agreement: after each round
  it asks every worker to read the winning file by name and report its content.
- **worker** (machine A second window, machine B, optional machine C, optional Linux client): connects, waits for GO,
  performs the primitive, reports `{result, error class, start/end ns, content seen}`.
- Rounds use **fresh names** (`<run>/t1/round-0001/gen-000001.json` etc.), so no round depends on another's cleanup.
- Start jitter: GO messages arrive within a few ms over the LAN; each worker also adds a random 0-2 ms delay per
  round so wins are not decided by which machine is always fastest. The summary reports the win split per machine; a
  100/0 split is flagged as "race not exercised" and that test is re-run with `--jitter-ms 10`.

**Safety rails (writes only under the dedicated scratch root, cleans nothing outside it)**
- `--root` must be a directory whose last component is `_theatre_sync_spike`; anything else is refused before any I/O.
- On first use the script creates `<root>\SPIKE_ROOT.txt` (create-exclusive) and refuses a root without it afterwards.
- Every write is under `<root>\<run-id>\`. The script never deletes anything except via `cleanup`, which deletes only
  `<root>\<run-id>\`, only if `SPIKE_ROOT.txt` is present, never follows reparse points (junctions/symlinks), and
  prints the file count first and asks for `--yes`.
- The script never touches `T:` outside `<root>`. It does not read project data.

**Subcommands**

| Subcommand | Does |
|---|---|
| `env` | Records this machine's environment to `<run>\env-<machine>.json` and a local copy (section 6). |
| `coord --tests ... --rounds N` | Coordinator. |
| `worker --path-form drive|unc|dfs` | Worker. `unc` resolves the drive letter to its UNC path itself (`WNetGetConnectionW`), so no path is typed. `dfs` takes `--root` explicitly. |
| `report` | Prints the summary table and verdicts from `<run>\summary.json`. |
| `cleanup --yes` | Removes this run's directory only. |

## 4. Tests

All counts per test per path form. "Winner" = a worker whose create (or rename) returned without error.

| Test | What each round does | Records |
|---|---|---|
| **T1 Raw create race (AC5)** | All workers `create_exclusive(round-i/gen-000001.json)` with their own id as content. 1000 rounds. | winners per round, error classes, agreement on content after the round |
| **T2 Lock algorithm race** | doc 111 section 5.4 in full on ONE shared lock directory: each worker repeatedly `acquire` (list → create `gen-<G+1>`); a winner holds for 0-20 ms, then creates `gen-<G>.released`; losers retry. 1000 acquisitions total. | per generation: number of workers that believed they held it; density (no gaps); time to acquire |
| **T3 Head advance race** | doc 111 section 5.3 + 6: each worker reads head (list + forward probe) and creates `head/<N+1>.json`, 1000 rounds on ONE head directory, no lock taken (worst case: lock bypassed). | per version number: creators; whether any worker committed with a stale parent that another committed too |
| **T4a Rename-no-replace race** | All workers write a temp then `os.rename` to the same name, different content. 1000 rounds. | double successes (informational: the design does not use rename for exclusivity) |
| **T4b Same-blob race** | All workers publish identical bytes (4 MiB) to the same content name by rename-no-replace. 200 rounds. | final bytes hash = expected in 100%? |
| **T5 Visibility delay** | Worker W creates a file and immediately tells the coordinator; every other worker polls every 50 ms: (a) `scandir` of the parent, (b) by-name open, (c) by-name open after having first probed the name and missed (primes the not-found cache). 200 samples each. | first-seen latency per method: p50, p99, max |
| **T6 Replace under readers** | W replaces one file 1000 times (alternating two contents); other workers read it in a tight loop. | reads that got NotFound, zero bytes, or a mix of both contents |
| **T7 Path forms** | T1 and T3 again with: all `drive`; all `unc`; A `drive` + B `unc` (mixed); `dfs` if the site has DFS namespaces. | as T1/T3 |
| **T8a Killed creator** | Worker B's child process creates a name, then is killed (TerminateProcess) at a random point: before write, mid-write (64 KiB record, killed after a random chunk), after write before close. Immediately after, worker A tries `create_exclusive` on the same name and reads it. 300 kills. | whether A's create was refused; file size A sees; does it change later (durable-handle replay) |
| **T8b Network drop (optional, needs hands on machine B)** | Worker B creates with a 60 s pause before writing; the lead disables B's network adapter during the pause for 30 s, then re-enables it. 5 repetitions. | as T8a, plus whether B's write eventually lands after reconnect |
| **T9 Linux client (optional)** | T1 and T5 from a Linux CIFS mount (`vers=3.1.1`) racing the Windows workers. | as T1/T5 |

## 5. Pass / fail

| Criterion | Pass | Effect of a fail |
|---|---|---|
| **S1 Safety, T1/T2/T3/T7 (every path form, mixed included), T9** | **0** rounds with two or more winners; **0** generations or versions with two holders/creators; T2 generations dense | **Kills trusted-network mode on this share.** |
| **S2 Safety, T8a/T8b** | **0** cases where A's create succeeded on a name whose create had returned success on B | **Kills trusted-network mode.** |
| **S3 Agreement** | 100% of rounds: every worker reads the winner's content (or an empty/torn file, T8 only) by name within `STALE_BOUND_S` | Kills trusted mode if any worker reads a *different* winner's content; otherwise investigate |
| **L1 Liveness, T1/T3** | Rounds with zero winners ≤ 0.5%, each with a recorded transport error | Not a kill. Investigate the error (AV, sharing violations); retry policy tuning. |
| **V1 Visibility, T5** | max first-seen latency ≤ 30 s for all three methods | Not a kill. Set `STALE_BOUND_S` = 2 × observed max (rounded up to 10 s) and re-run T3 with `--stale-bound` at that value. |
| **R1 Rename-no-replace, T4a** | informational | Any double success is recorded as "rename-no-replace not exclusive on this share"; design unaffected (blobs only). |
| **B1 Blob integrity, T4b** | 100% final bytes = expected | Fail = corruption under concurrent rename: **blocks** the blob path until understood (design change needed). |
| **H1 Replace, T6** | informational | Records whether `.seen` readers can see a gap; doc 111 already treats a missing/torn `.seen` as "unknown". |
| **E1 Environment** | Offline Files off for the share; no DFS folder with more than one target behind the store path | Either present and not fixable = **kills trusted mode** on that share (doc 111 section 8). |

**Overall verdict** (`summary.json.verdict`): `TRUSTED_OK` if S1, S2, S3, B1, E1 pass; `SERVICE_ONLY` if any of them
fails; `INCONCLUSIVE` if a test could not run (e.g. the race was never exercised, section 3) — re-run before deciding.
Doc 110's AC5 is satisfied on the reference NAS by T1 = 1000 rounds, exactly one winner each, across two machines.

## 6. What to record about the share and clients

Collected automatically by `env` on each client:
- Windows build; `Get-SmbConnection` (server, share, **dialect**, signing, encryption, continuous availability);
- `HKLM\System\CurrentControlSet\Services\LanmanWorkstation\Parameters`: `DirectoryCacheLifetime`,
  `FileInfoCacheLifetime`, `FileNotFoundCacheLifetime` (absent = Windows defaults 10 s / 10 s / 5 s);
- Offline Files: `Win32_OfflineFilesCache.Enabled`, and whether the share is cached;
- `net use` mapping of the drive letter to UNC; whether the UNC path is a DFS namespace (`dfsutil /pktinfo` if
  available; otherwise "unknown — ask the NAS admin");
- clock offset vs the coordinator (from the TCP handshake timestamps) — display only.

Needs the NAS admin (the lead asks them; paste the output into `<run>\nas-settings.txt`):
- Windows file server: `Get-SmbServerConfiguration | Format-List *`, `Get-SmbShare -Name <share> | Format-List *`
  (`CachingMode`, `ContinuouslyAvailable`), and `Get-DfsnFolderTarget` for any DFS path.
- Samba: `smbd -V`; `testparm -s` (look for `oplocks`, `level2 oplocks`, `kernel oplocks`, `smb2 leases`,
  `strict locking`, `posix locking`, `vfs objects`, `csc policy`, `clustering`); the backing filesystem (`df -T` on
  the share path); NAS vendor, model, firmware; snapshot schedule.

## 7. Result format

```
T:\_theatre_sync_spike\<run-id>\
  coordinator.json                 address + test plan
  env-<machine>.json               one per client
  nas-settings.txt                 pasted by the lead (optional)
  t1-drive\rounds.jsonl            one line per round per worker:
                                   {"test","round","worker","machine","path_form","op","result":"win|lose|error",
                                    "error":"AlreadyExists|PermissionDenied|Sharing|Network|Other","t0_ns","t1_ns",
                                    "content_seen","bytes_seen"}
  t5-unc\latency.jsonl             {"method","sample","latency_ms","observer","creator"}
  summary.json                     per test: counts, p50/p99/max, criterion verdicts; overall verdict
```
A copy of `summary.json` and every `env-*.json` goes into the repo at
`C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\<run-id>\` so agents can read the result without
touching `T:`.

## 8. What the lead runs by hand

Agents never run anything on the lead's machines; the lead runs every block below. Each block is complete and
pasteable into a PowerShell window; nothing assumes a previous block's variables. The run id is `RUN1`; for a re-run,
replace every `RUN1` in every block with `RUN2` (and so on).

Machines: **A** (coordinator + a worker; two PowerShell windows) and **B** (a worker). Both must see `T:` and be on the
same LAN. Python: `C:\Python\Python313\python.exe` (the launcher's system Python; any stock Python 3.13 works).

### 8.0 Both machines, once — install the script

```powershell
New-Item -ItemType Directory -Force -Path "C:\theatre_sync_spike" | Out-Null
Copy-Item -Force "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py" "C:\theatre_sync_spike\smb_race.py"
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" --version
```
(On machine B, if the repo is not checked out there, copy `smb_race.py` across by any means first, then run only the
first and last lines.)

### 8.1 Machine A, admin PowerShell, once — open the coordinator port

```powershell
New-NetFirewallRule -DisplayName "theatre sync spike 47811" -Direction Inbound -Protocol TCP -LocalPort 47811 -Action Allow -Profile Domain,Private
```

### 8.2 Both machines — record the environment

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" env --root "T:\_theatre_sync_spike" --run RUN1
```

### 8.3 Sitting 1: drive letter on both (T1, T2, T3, T4a, T4b, T5, T6, T8a)

Machine A, window 1 (coordinator):
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label drive --workers 2 --tests t1,t2,t3,t4a,t4b,t5,t6,t8a --rounds 1000 --port 47811
```
Machine A, window 2 (worker):
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive
```
Machine B (worker):
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive
```

### 8.4 Sitting 2: UNC on both (T1, T3, T5)

Machine A, window 1:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label unc --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
```
Machine A, window 2:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc
```
Machine B:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc
```

### 8.5 Sitting 3: mixed — A by drive letter, B by UNC (T1, T3)

Machine A, window 1:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --workers 2 --tests t1,t3 --rounds 1000 --port 47811
```
Machine A, window 2:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form drive
```
Machine B:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form unc
```

### 8.6 Sitting 4 (only if the studio uses DFS namespaces for this share)

The NAS admin supplies the DFS path to the same folder; it replaces `\\DOMAIN\dfsroot\path` below in all three
blocks.

Machine A, window 1:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
```
Machine A, window 2:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --path-form dfs
```
Machine B:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --path-form dfs
```

### 8.7 Optional: network drop (T8b) — needs physical access to machine B

Machine A, window 1:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --workers 2 --tests t8b --rounds 5 --port 47811
```
Machine A, window 2:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --path-form drive
```
Machine B, window 1:
```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --path-form drive
```
When machine B's worker prints `HOLDING - DROP NETWORK NOW`, in an admin PowerShell on machine B (replace `Ethernet`
with the adapter name `Get-NetAdapter` shows):
```powershell
Disable-NetAdapter -Name "Ethernet" -Confirm:$false; Start-Sleep -Seconds 30; Enable-NetAdapter -Name "Ethernet" -Confirm:$false
```

### 8.8 Optional: Linux client (T9)

```bash
sudo mkdir -p /mnt/theatre_spike
sudo mount -t cifs "//NAS/SHARE" /mnt/theatre_spike -o vers=3.1.1,credentials=/root/.theatre_spike_cred,uid=$(id -u),gid=$(id -g)
python3.13 -I ~/theatre_sync_spike/smb_race.py env --root /mnt/theatre_spike/_theatre_sync_spike --run RUN1
python3.13 -I ~/theatre_sync_spike/smb_race.py worker --root /mnt/theatre_spike/_theatre_sync_spike --run RUN1 --label linux --path-form drive
```
(`/root/.theatre_spike_cred` is a root-only file the lead creates with `username=` / `password=` / `domain=` lines;
never paste credentials on the command line.) Pair it with a coordinator started with `--label linux --workers 3
--tests t1,t5` on machine A and the two Windows workers using `--label linux`.

### 8.9 Machine A — read the verdict, copy results into the repo

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN1
New-Item -ItemType Directory -Force -Path "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN1" | Out-Null
Copy-Item -Force "T:\_theatre_sync_spike\RUN1\summary.json","T:\_theatre_sync_spike\RUN1\env-*.json" "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN1\"
```

### 8.10 Machine A, admin PowerShell — close the port afterwards

```powershell
Remove-NetFirewallRule -DisplayName "theatre sync spike 47811"
```

### 8.11 Clean up (only after the results are reviewed)

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" cleanup --root "T:\_theatre_sync_spike" --run RUN1 --yes
```

Expected duration: sitting 1 about 20-30 minutes (T5 dominates if visibility is slow), sittings 2-4 about 10 minutes
each.

## 9. What the result decides

| Verdict on `T:` | Next |
|---|---|
| `TRUSTED_OK` | Slices 2-7 of doc 111 proceed; the same script ships to clients as the "run this before you use your NAS" stress test (doc 110 risk mitigation). `STALE_BOUND_S` set from T5. |
| `SERVICE_ONLY` | Trusted-network mode is not offered on that share. Slice 8 (write service) moves ahead of slice 7, and the launcher ships with service mode as the only write path. The design's record format does not change. |
| `INCONCLUSIVE` | Re-run the failing test with `--jitter-ms 10` and/or a third machine before deciding. |

A pass on `T:` proves `T:` only. Every client site runs the same script against its own NAS before enabling
trusted-network mode; the launcher records the site's verdict in `store.json` (agent proposal) and refuses
trusted-mode writes to a store without a `TRUSTED_OK` stamp.

## 10. Open questions

| Q | Question | Default (agent proposal) |
|---|---|---|
| S-Q1 | Is a dedicated folder at `T:\_theatre_sync_spike` acceptable, or does `T:` policy want it elsewhere? | That path; any folder on the same share whose last component is `_theatre_sync_spike` works. |
| S-Q2 | Third machine for the race? | Two is the AC5 requirement; a third raises contention cheaply if one is free. |
| S-Q3 | Should the client stress test gate the launcher (refuse trusted mode without a `TRUSTED_OK` stamp)? | Yes — a failing share otherwise silently gives two artists the same lock. |
