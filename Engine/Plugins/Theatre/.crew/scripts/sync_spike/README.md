# smb_race.py - SMB create-exclusive race spike

Implements `.crew/design/114-spike-plan-smb-cas-race-test.md` (slice A1 of doc 115 / slice 1 of doc 111).
One file, Python 3.13, **standard library only**, run as `python -I smb_race.py <subcommand>`.

**What it decides:** can a share host the show-sync store in trusted-network mode (every artist machine writes lock
and head records directly)? Everything rests on one primitive, create-exclusive. If two machines can both create the
same name, locks and version heads break, trusted-network mode is dead on that share, and the answer is service mode
only. A pass on `T:` proves `T:` only; every client NAS needs its own run.

## Safety rails

- `--root` must end in `_theatre_sync_spike`. First use creates `SPIKE_ROOT.txt` in it (create-exclusive); a root
  without the marker is refused (a non-empty folder without the marker is never adopted). The parent folder must
  already exist; the script never creates parent trees.
- Every write is under `<root>\<run-id>\`. The script never reads project data and never touches anything else.
- Deletes: only `cleanup` (marked root, this run directory only, never follows reparse points/symlinks, prints the file
  count, needs `--yes`) and each worker removing its **own** temp file inside the run directory (T4 losers).
- Workers accept commands over TCP, so every path they receive is validated (no `..`, no drive, no absolute) and the
  hello carries a nonce published on the share. The TCP port is open only while a coordinator runs.
- Windows/Linux: the same file runs on both (Linux for T9).

## Subcommands

| Subcommand | Does |
|---|---|
| `env --root R --run ID` | Run in an ADMINISTRATOR PowerShell (`Get-SmbConnection` is admin-only; without it dialect/signing are missing and E1 stays unverified). Takes a few minutes (PowerShell/CIM calls). Records this machine's environment (Windows build, `Get-SmbConnection` dialect/signing/encryption, LanmanWorkstation cache lifetimes, Offline Files, `net use`, DFS hints) to `<run>\env-<machine>.json` and a local copy in `local_results\` beside the script. |
| `coord ... --label L --workers N --tests t1,t2,... --rounds 1000 --port 47811` | Coordinator. Publishes its address in `<run>\coordinator-<label>.json` (and `coordinator.json`); workers need no hostname. Runs the tests, writes `label-<label>.json`, rebuilds `summary.json`, prints the summary. |
| `worker ... --label L --path-form drive\|unc\|dfs` | Worker. `unc` resolves the drive letter to its UNC path itself (`WNetGetConnectionW`). `dfs` needs `--root` to be the DFS path. Reconnects to the coordinator if its link drops (T8b). |
| `report ...` | Rebuilds `summary.json` from all `label-*.json` and `env-*.json` in the run and prints the table and the gate verdict. Exit code 0 = TRUSTED_OK, 2 = SERVICE_ONLY, 3 = INCONCLUSIVE. |
| `cleanup ... --yes` | Deletes this run directory only. Without `--yes` it only prints the count. |
| `selftest` | Coordinator + 2 workers on this machine against a local temp folder, plus a negative control and the refusal checks. No NAS needed. |

Tests: `t1` raw create race (AC5), `t2` lock algorithm race (doc 111 5.4), `t3` head advance race (5.3/6), `t4a`
rename-no-replace, `t4b` same-blob rename (4 MiB), `t5` visibility delay (3 methods), `t6` replace under readers,
`t8a` killed creator (TerminateProcess), `t8b` network drop (needs hands). T7 (path forms) = run `t1,t3` again with
other `--path-form` mixes under other labels; T9 (Linux) = a Linux worker with `--tests t1,t5`.

## The exclusive-create call, and why

`create_exclusive` is showsync's exact call since 1.1 (`open_create_new`: CreateFileW CREATE_NEW, share mode 0, write-through), one `write` of the whole record, `os.fsync`, `close`. 1.0 used `open(path, "xb")` (readers allowed during the write); RUN1 left 334 orphan records with it. Gate O1 reads INVESTIGATE (verdict INCONCLUSIVE) on any name no worker owns.
CPython maps `"x"` to `O_CREAT|O_EXCL`, which on Windows is `CreateFileW(..., CREATE_NEW)`: the **server** decides
whether the name exists, with no client-side `exists()` pre-check (a pre-check is exactly the race being tested).
A refusal is `FileExistsError`. This is the same call doc 111 specifies for the `smb` backend, so a pass is evidence
for the product. The name appears before the content, so a failure after `open` is a **torn record**; the harness
counts that worker as a creator of the name (`created=true`) for the exclusivity criteria.

## How the criteria are evaluated

- **S1** a round/generation/version with two or more creators, or a gap in the T2 generations, kills trusted mode.
- **S2** a second create succeeding on a name whose create had already returned in a killed (T8a) or dropped (T8b)
  creator kills trusted mode.
- **S3** every worker must read the winner's content by name within the stale bound (default 30 s). A *different*
  winner's content kills; an empty/torn/never-seen read is `INVESTIGATE` (verdict INCONCLUSIVE).
- **B1** every concurrent same-blob rename must read back bit-exact. **E1** see below. L1, V1, R1, H1 are reported but
  do not gate.
- **Verdict:** `SERVICE_ONLY` if any of S1/S2/S3/B1/E1 FAILS; `TRUSTED_OK` only if all five PASS; otherwise
  `INCONCLUSIVE`. `TRUSTED_OK` additionally needs complete coverage (see "Judgement calls" 1-3).

## Judgement calls where doc 114 is ambiguous (safer reading taken)

1. **No verdict on thin evidence.** Doc 114 says `TRUSTED_OK` if S1/S2/S3/B1/E1 pass. The script also requires: T1/T3
   on drive-letter, UNC and mixed forms (and DFS if a DFS label ran), T2/T4b/T8a on drive letters, the doc's round
   counts (1000 / 1000 / 1000 / 200 / 300 kills), and **two distinct machines** in every race. Anything less is
   `INCONCLUSIVE`, never `TRUSTED_OK`. The self-test therefore always ends INCONCLUSIVE and is stamped `SELF-TEST: NOT
   EVIDENCE`.
2. **Race not exercised.** If one worker wins 0 rounds in T1/T3 the label is flagged and the verdict is
   INCONCLUSIVE; re-run with `--jitter-ms 10`.
3. **E1 cannot be fully measured from a client.** Offline Files enabled on a client, or a UNC host that differs from the
   SMB server actually connected (DFS suspected), makes E1 `UNVERIFIED` (-> INCONCLUSIVE). Server-side `CachingMode` and
   DFS folder targets need the NAS admin. After checking, the lead re-runs
   `report --e1 pass --e1-note "<what was checked>"` (or `--e1 fail`). The attestation is stored in `summary.json`.
4. **`--rounds` governs t1/t2/t3/t4a/t6 only.** Doc 114's one `--rounds 1000` also appeared on a T8b block meaning 5;
   T4b/T5/T8a/T8b have their own flags (`--t4b-rounds 200`, `--t5-samples 200`, `--t8a-kills 300`, `--t8b-reps 5`).
5. **T2** runs a fixed per-worker quota of acquisitions (total = `--rounds`), not a shared counter; contention ends
   when the faster worker finishes its quota.
6. **T3 and the forward probe.** The head read is doc 111 5.3 verbatim (list, highest valid record, forward probe by
   exact name), which probes the very name that is then created (worst case for the not-found cache). `--stale-bound S`
   on the coordinator makes T3 also do the "fresh read" (a second probe after S seconds), which costs S seconds per
   round: use it with `--rounds 50-100`. Without the flag T3 does one probe and agreement reads wait up to 30 s.
7. **T5 methods.** (a) scandir polled from before the create; (b) by-name open first tried only after the create
   (cold); (c) by-name open polled from before the create (primed not-found cache). Latency is measured on each
   observer's own monotonic clock from receipt of the coordinator's "created" message (no cross-machine clocks), so
   it is under-reported by one LAN hop (about 1 ms); polling is every 50 ms.
8. **T8a.** Victim and prober rotate between workers. A fourth kill point, `post_fsync` (after the product's own
   fsync, before close), is added to doc 114's three. The child uses `buffering=0` so "after chunk k" is exact; its
   create call is the same `open_create_new`. T8b's victim is the connected worker whose machine differs from the
   coordinator's (else the last to join); the worker reconnects to the coordinator after the network returns, and
   the result travels over TCP, not the share.
9. **Workers delete their own T4 temp files** (doc 114 says nothing else is deleted; 4 MiB losers x 200 rounds would
   otherwise leave ~0.8 GB). They are inside the run directory.

## Store growth (doc 115 section 9 ruling 4)

The spike does **not** read project data, so it cannot measure payload growth. It reports what is cheap and honest:
bytes allocated on the NAS per record-sized file (sampled), a modeled **metadata** cost per check-in (7 small records
+ one manifest blob, `--model-files` default 2000), and the free space each sitting consumed. **Payload growth - bytes
of changed blobs added under `blobs/` per check-in for a typical scene, route caches included - belongs to the pilot.**
Record it there, per check-in, from the store itself.

## Result files

`<run>\summary.json` (criteria, verdict, per-test analysis, growth), `label-<label>.json`, `env-<machine>.json`,
`t1-<label>\rounds.jsonl` (one line per round per worker, the doc 114 fields plus extras), `t5-<label>\latency.jsonl`,
`t8a-<label>\kills.jsonl`, etc. Copy `summary.json` and `env-*.json` into `.crew/spikes/114/<run-id>/`.

## Self-test

```
C:\Python\Python313\python.exe -I smb_race.py selftest
```
Runs the whole protocol (all nine tests, including T8b with a simulated connection drop) against a local temp
folder, then proves the detector is not blind: workers started with a hidden `--broken-create` flag (non-exclusive
create) must produce `S1 FAIL` and `SERVICE_ONLY`. It also checks `cleanup` and the refusals. Takes about a minute.
