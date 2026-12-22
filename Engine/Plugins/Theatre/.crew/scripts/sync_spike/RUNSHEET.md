# SMB race spike — runsheet (doc 114, slice A1)

These are the commands for the full race test of the T: share, in order: install, one-time setup, the test sittings, then reading the
result. The script was self-tested on one machine against a local folder (SELFTEST PASSED, stamped NOT EVIDENCE). Nothing
has run against T: yet.

`report` exits 0 for TRUSTED_OK, 2 for SERVICE_ONLY and 3 for INCONCLUSIVE. For a re-run, replace every `RUN1` with
`RUN2`. Start each coordinator before its workers, or within a minute of them; workers wait up to 15 minutes for the
coordinator's address file.

Changes from doc 114 section 8:
- `env` runs in an administrator PowerShell.
- The T8b block uses `--t8b-reps 5` instead of `--rounds 5`.
- `report` takes an optional E1 attestation.
- Only sitting 1 runs T2.

```powershell
# ===== 8.0 BOTH machines, once: install the script (on B copy smb_race.py across first, then run lines 1 and 3 only)
New-Item -ItemType Directory -Force -Path "C:\theatre_sync_spike" | Out-Null
Copy-Item -Force "C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py" "C:\theatre_sync_spike\smb_race.py"
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" --version

# ===== 8.1 Machine A, ADMIN PowerShell, once: open the coordinator port
New-NetFirewallRule -DisplayName "theatre sync spike 47811" -Direction Inbound -Protocol TCP -LocalPort 47811 -Action Allow -Profile Domain,Private

# ===== 8.2 BOTH machines, ADMIN PowerShell (Get-SmbConnection needs elevation; takes a few minutes): record the environment
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" env --root "T:\_theatre_sync_spike" --run RUN1

# ===== 8.3 Sitting 1 (drive letter on both): T1 T2 T3 T4a T4b T5 T6 T8a   (20-30 min)
# Machine A, window 1 (coordinator)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label drive --workers 2 --tests t1,t2,t3,t4a,t4b,t5,t6,t8a --rounds 1000 --port 47811
# Machine A, window 2 (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive
# Machine B (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive

# ===== 8.4 Sitting 2 (UNC on both): T1 T3 T5
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label unc --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc

# ===== 8.5 Sitting 3 (mixed: A by drive letter, B by UNC): T1 T3
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --workers 2 --tests t1,t3 --rounds 1000 --port 47811
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form drive
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form unc

# ===== 8.6 Sitting 4, ONLY if the studio uses DFS namespaces for this share (replace \\DOMAIN\dfsroot\path)
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --path-form dfs
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "\\DOMAIN\dfsroot\path\_theatre_sync_spike" --run RUN1 --label dfs --path-form dfs

# ===== 8.7 OPTIONAL network drop (T8b), needs physical access to machine B
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --workers 2 --tests t8b --t8b-reps 5 --port 47811
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --path-form drive
# Machine B, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label netdrop --path-form drive
# When machine B's worker prints "HOLDING - DROP NETWORK NOW", in an ADMIN PowerShell on B (replace Ethernet with the Get-NetAdapter name); repeat for each of the 5 reps:
Disable-NetAdapter -Name "Ethernet" -Confirm:$false; Start-Sleep -Seconds 30; Enable-NetAdapter -Name "Ethernet" -Confirm:$false

# ===== 8.8 OPTIONAL Linux client (T9), bash on the Linux box (credentials file is root-only, never on the command line)
# sudo mkdir -p /mnt/theatre_spike
# sudo mount -t cifs "//NAS/SHARE" /mnt/theatre_spike -o vers=3.1.1,credentials=/root/.theatre_spike_cred,uid=$(id -u),gid=$(id -g)
# python3.13 -I ~/theatre_sync_spike/smb_race.py env --root /mnt/theatre_spike/_theatre_sync_spike --run RUN1
# python3.13 -I ~/theatre_sync_spike/smb_race.py worker --root /mnt/theatre_spike/_theatre_sync_spike --run RUN1 --label linux --path-form drive
# Machine A coordinator:  ... coord --root "T:\_theatre_sync_spike" --run RUN1 --label linux --workers 3 --tests t1,t5 --rounds 1000 --port 47811
# and the two Windows workers started with --label linux

# ===== 8.9 Machine A: read the verdict, copy results into the repo
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN1
New-Item -ItemType Directory -Force -Path "C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\spikes\114\RUN1" | Out-Null
Copy-Item -Force "T:\_theatre_sync_spike\RUN1\summary.json","T:\_theatre_sync_spike\RUN1\env-*.json" "C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\spikes\114\RUN1\"
# If E1 is the only INCONCLUSIVE reason, after the NAS admin confirms share CachingMode None and a single DFS folder target (and nas-settings.txt is pasted into the run dir):
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN1 --e1 pass --e1-note "CachingMode None, single DFS target, confirmed by <admin name> <date>"

# ===== 8.10 Machine A, ADMIN PowerShell: close the port afterwards
Remove-NetFirewallRule -DisplayName "theatre sync spike 47811"

# ===== 8.11 Clean up (only after the results are reviewed; add nothing else)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" cleanup --root "T:\_theatre_sync_spike" --run RUN1 --yes
```
