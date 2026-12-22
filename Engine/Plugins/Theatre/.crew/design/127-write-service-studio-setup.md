# 127 - Theatre write service: studio setup spec

Status: for IT, 2026-11-20. Lead ruling 2026-11-20: "prefer service". The write service is now v1 work (it was
planned for v1.1). Design background: doc 111 section 16. This page is only what needs setting up and why.

## 0. Until this is set up: the interim store (2026-11-25)

The first test release doesn't wait for the service. It keeps its store in **`T:\.theatre-store`**, a folder
everyone on the `T:` whitelist can already write to, and the launchers write to it directly. Everything below is
still needed for the real deployment. One thing is needed **now**:

- [x] **No offline caching for the `T:` share** (lead confirmed 2026-11-25: no one caches `T:` for offline use; keep it so). The share must not be cached for offline use: on Windows,
      `Set-SmbShare -CachingMode None`; on a Samba NAS, `csc policy = disable`. Laptops must not mark `T:` "Always
      available offline". The locks work by "the first machine to create this file wins". An offline-cached copy
      lets two laptops both win.
- [ ] Please don't move, clean up or back-date `T:\.theatre-store`. Never restore it from a NAS snapshot: restore
      a snapshot to a new folder instead. Snapshots themselves are fine.

## 1. What it is, in one paragraph

Today, tools write to the NAS by logging on as a shared "super user" whose password is on every artist's machine.
The write service replaces that. It is a small Windows service on one studio server, and it is the **only** thing
allowed to write to the Theatre store share. Artists can read the share but not write to it. When an artist checks a
scene in, takes a lock or breaks one, their launcher asks the service over HTTPS. The request carries the artist's
normal Mihira sign-in (Cognito), and the service checks it before writing anything. The service runs as a **group
Managed Service Account (gMSA)**: Active Directory creates and changes its password, and no person, file or config
ever holds it.

What this gets us:
- **No password anywhere.** There is nothing to leak, rotate by hand or commit to git.
- **Locks can't be bypassed.** An artist can't write to the store from Explorer, so the lock rules hold.
- **Identity comes from the sign-in.** Who is writing comes from the Mihira sign-in, not from the machine's Windows
  account (Valkyrie needed a hotfix for laptops on another directory).
- **One audit trail.** Every write is logged with the artist's identity.

## 2. The picture

```
Artist machine (launcher + Theatre)
   |  reads   --->  \\<nas>\theatre-store   (read-only for artists)
   |  writes  --->  HTTPS :443  --->  Write service host (Windows Server, runs as gMSA)
                                           |  writes  --->  \\<nas>\theatre-store  (only the gMSA can write)
                                           |  HTTPS   --->  Cognito (checks the sign-in token)
```

## 3. Checklist for IT

### 3.1 Before you start (check these first)
- [x] **The NAS accepts Active Directory (Kerberos) accounts in its share and folder permissions.** Confirmed
      2026-11-25: the NAS is already joined to MVLHQ, so the gMSA can be granted rights on it directly. (The NAS-local
      account fallback is not needed.)
- [ ] The domain can issue gMSAs: a KDS root key exists. Check with `Get-KdsRootKey`. If there's none, create it
      once per forest with `Add-KdsRootKey -EffectiveImmediately`, and wait up to 10 hours for it to replicate.
- [x] How laptops reach the NAS: confirmed 2026-11-25, JumpCloud is no longer used. Machines are on MVLHQ, and `T:`
      is mapped at Windows sign-in for whitelisted users, while the laptop is in the office. Give that same whitelist
      **read** access to the new share (3.4); map it at sign-in the same way if you like, but the launcher reaches it
      by its UNC path, so a drive letter is optional.

### 3.2 The server
- [ ] Windows Server 2022 (2019 is fine), **joined to the MVLHQ domain**. A VM is fine.
- [ ] 4 vCPU, 8 GB RAM, 60 GB system disk. Uploads go straight to the share, not to local disk.
- [ ] **Network:** every check-in's files pass through this server on their way to the NAS. Put it on the same
      switch as the NAS, with the fastest link available (10 GbE if the NAS has it). A 1 GbE host will be the
      bottleneck for big check-ins.
- [ ] A fixed IP and an internal DNS name, e.g. `theatre-sync.<internal domain>`.

### 3.3 The service account (gMSA)
Names are suggestions. An account name must be 15 characters or fewer.

```powershell
# 1. A group for the computer(s) allowed to run the service
New-ADGroup -Name "theatre-writesvc-hosts" -GroupScope Global -GroupCategory Security
Add-ADGroupMember -Identity "theatre-writesvc-hosts" -Members "<SERVERNAME>$"
# (reboot the server once so it picks up the new group membership)

# 2. The gMSA
New-ADServiceAccount -Name "svc-theatre-wr" -DNSHostName "svc-theatre-wr.<ad domain>" `
  -PrincipalsAllowedToRetrieveManagedPassword "theatre-writesvc-hosts"

# 3. On the server
Install-ADServiceAccount -Identity "svc-theatre-wr"
Test-ADServiceAccount -Identity "svc-theatre-wr"      # must print True
```
- [ ] Give `MVLHQ\svc-theatre-wr$` the **"Log on as a service"** right on the server (Local Security Policy or GPO).
- [ ] Don't add it to any admin group.

### 3.4 The store share
A **new** share, not inside `T:`. The published-assets tree stays exactly as it is.

- [ ] Create `\\<nas>\theatre-store`.
- [ ] Share permissions: Authenticated Users = Change. NTFS does the real control.
- [ ] NTFS on the share root, **inheritance off**:

| Who | Permission |
|---|---|
| `MVLHQ\svc-theatre-wr$` (the gMSA) | Modify (this folder, subfolders and files) |
| The group of users whitelisted for `T:` today (3.1) | Read & execute |
| Pipeline / IT admins | Full control |
| Everyone else | nothing |

- [ ] Leave out the old Valkyrie super user. It doesn't need this share.
- [ ] Include the share in the NAS snapshot / backup schedule. Store files are written once and never changed, so
      snapshots stay small.

### 3.5 HTTPS
- [ ] A certificate for `theatre-sync.<internal domain>`, either from the studio's internal CA or a public CA (DNS
      validation). Artist machines must trust it.
- [ ] Install it in the server's Local Machine certificate store, with the private key **marked exportable**, and
      give the gMSA read access to the private key. (The service loads it at start-up. If studio policy forbids
      exportable keys, tell us: the alternative is TLS terminated by Windows http.sys or a reverse proxy, which
      changes only the server setup.)
- [ ] The certificate must carry Authority Key Identifier and Subject Key Identifier extensions (the launcher checks
      certificates strictly). AD Certificate Services adds both by default.
- [ ] Every artist machine must trust the issuing CA (Windows trust store), e.g. by GPO for an internal CA.
- [ ] Send us the thumbprint; it goes in the service config.

### 3.6 Firewall
- [ ] Inbound TCP 443 to the server **from artist subnets and the VPN only**.
- [ ] Outbound HTTPS from the server to `cognito-idp.us-east-1.amazonaws.com`, where the service fetches Cognito's
      public signing keys. Nothing else is needed outbound in v1.
- [ ] Server to NAS: SMB (445).

### 3.7 Cognito (Mihira sign-in)
- [ ] In the existing launcher user pool, create a group **`theatre-lock-admins`**. Its members may break someone
      else's lock. Every break is logged with a reason and moves the holder's work aside; nothing is deleted.
- [ ] Add these two users (confirmed by the lead 2026-11-25). In the Cognito console, find each one by email; the
      sub is there to confirm you have the right user:

      | User | Cognito sub |
      |---|---|
      | mukund.d@mihira.studio | `a406c408-9041-70d0-c302-38ceff60915c` |
      | ajay.y@mihira.studio | `04d6f4a8-70e1-705d-0805-67a34e3f376a` |

### 3.8 Installing the service (we provide the files)
We deliver `TheatreWriteService.exe` (a single exe, no Python install needed) and `install.ps1`, which:
- copies the exe to `C:\Program Files\TheatreWriteService\`;
- writes `C:\ProgramData\TheatreWriteService\config.json`. It holds **no secrets**:
  ```json
  {
    "format": 1,
    "store_root": "\\\\<nas>\\theatre-store",
    "listen": "0.0.0.0:443",
    "tls_cert_thumbprint": "<thumbprint>",
    "cognito_region": "us-east-1",
    "cognito_user_pool_id": "<pool id>",
    "cognito_app_client_id": "<launcher app client id>",
    "lock_admin_group": "theatre-lock-admins",
    "log_dir": "C:\\ProgramData\\TheatreWriteService\\logs",
    "max_blob_bytes": 53687091200
  }
  ```
  `max_blob_bytes` is the largest single file the service accepts, in bytes (default 50 GiB if left out; 0 = no limit).
  Config folder permissions: admins Full, gMSA Read. Logs folder: gMSA Modify.
- registers the Windows service:
  `sc.exe create TheatreWriteService binPath= "\"C:\Program Files\TheatreWriteService\TheatreWriteService.exe\"" obj= "MVLHQ\svc-theatre-wr$" start= delayed-auto`
  A gMSA has no password, so none is passed. `-Domain` is required (no default).
- sets recovery: `sc.exe failure TheatreWriteService reset= 86400 actions= restart/60000/restart/60000/restart/300000`
  and `sc.exe failureflag TheatreWriteService 1`;
- registers the Event Log source `TheatreWriteService` and gives SYSTEM Full control of the config folder.
- `install.ps1 -WhatIf` shows every step without doing it. Run that first.

**After install (pipeline team, not IT):** set `"mode": "service"` and `"service_url"` in the store's `store.json`.
Until then the service refuses writes and `healthz` reports `"writable": false`.

### 3.9 Checks after setup (please run all of these)
- [ ] `Test-ADServiceAccount svc-theatre-wr` prints True on the server.
- [ ] From an artist machine: you can open `\\<nas>\theatre-store` and **can't** create a file there ("Access denied").
- [ ] From an artist machine, `https://theatre-sync.<internal domain>/v1/healthz` returns `{"ok": true, ...}` with no
      certificate warning.
- [ ] Service status is Running, and it survives a server reboot.
- [ ] Send us the outputs. We then run a check-in, a lock, a release and an admin break from two machines.

## 4. Day to day

- **If the service is down:** artists can still open scenes and keep working on their own machines. Check-ins and new
  locks wait, and the launcher retries. Nothing is lost. There is one server in v1; a second one can come later.
- **Monitoring:** poll `GET /v1/healthz`; warnings and errors also go to the Windows Event Log (source
  `TheatreWriteService`).
- **Logs:** `C:\ProgramData\TheatreWriteService\logs`, rotated daily and kept 30 days. Every lock, check-in and break
  is also written to the store's own `audit` folder.
- **Updates:** we ship a new exe and `install.ps1 -Upgrade`. The service restarts in a few seconds, and in-flight
  uploads resume.
- **Password rotation:** none to do. AD changes the gMSA password itself, every 30 days by default.

## 5. What the service does NOT do in v1

- **No AWS / S3 writes** (lead 2026-11-20). Locks live on the NAS, behind this service. The service is the one place
  that decides who holds a lock, so moving locks or copies to AWS later (client delivery in v1.1, remote artists and
  an offsite copy in v2) changes the service, not every artist's launcher.
- It doesn't touch `T:` (the published-asset tree) or the old Valkyrie. Valkyrie keeps working as it does today.

## 6. Open questions (IT and the lead)

| # | Question | Who |
|---|---|---|
| 1 | ~~Is the NAS joined to MVLHQ?~~ **Answered 2026-11-25: yes.** | IT |
| 2 | ~~How do laptops read `T:` today?~~ **Answered 2026-11-25:** no JumpCloud; domain sign-in maps `T:` for whitelisted users, in the office. Name that group for 3.4. | IT |
| 3 | Which server / VM, and its link speed to the NAS? | IT |
| 4 | DNS name and certificate source (internal CA or public)? | IT |
| 5 | Artist subnets for the firewall rule. `T:` is only mapped in the office today: is there a VPN that should reach the service too, or is v1 office-only? | IT / Lead |
| 6 | ~~Who's in `theatre-lock-admins`?~~ **Answered 2026-11-25:** two users, listed in 3.7. | Lead |
| 7 | Can the certificate's private key be exportable (3.5)? If not, we use http.sys / a reverse proxy. | IT |
| 8 | At go-live, lock down `T:\.theatre-store` where it is (section 0: inheritance off, gMSA Modify, artists Read), or move it to the new share in 3.4? Locking it down needs no data move. | Lead |
