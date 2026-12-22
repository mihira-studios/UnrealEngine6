# Decision sheet — doc 47 open decisions OD-1, OD-2, OD-4, OD-12, OD-14

**For:** the lead. **Opened:** 2026-09-11. **Source:** `.crew/design/47-architecture-set-design-previz-agent-skills.md` §5,
`.crew/design/48-ADR-assembly-publish-location-and-tagging.md`.

**Why these five:** they gate everything that is currently dispatchable. OD-1/OD-4 gate the handler chain
`W4 → W5 → W8 → W9`; OD-2 gates `W1`/`W8`; OD-12/OD-14 gate `W19 → W22 → W20 → W13`, which doc 47 §12 names as
the critical path for demonstrating *anything* model-facing. OD-3, OD-5..OD-11, OD-15..OD-17 are deliberately
not here — they are either downstream, two-way, or content calls.

**How to rule:** write the answer on the `RULING:` line of each block, in your own words. Anything you write here
becomes the citable source for amending docs 47/48 — no agent re-derives it.

**Verification status of this sheet.** Every "verified on disk" line below was read from source on 2026-09-11,
not carried over from the architect's text. Line numbers are live.

---

## OD-1 — Do agent-emitted assemblies publish under the `dprims` category? **(ONE-WAY DOOR — ADR 48)**

**Question.** An assembly (stairs, a facade) built from kit primitives and flattened — does it publish to
`{RootPath}/{proj}/publish/{type}/dprims/{asset}/`, the same category as a copied kit primitive?

**Verified on disk.**

- `primlib/add_asset.py:83-95` — two guards make it a **biconditional**: `asset_category == "dprims"` requires a
  `blockout_tag`, and a `blockout_tag` requires `asset_category == "dprims"`. `BLOCKOUT_CATEGORY = "dprims"` at `:22`.
  So **any category other than `dprims` means modifying `add_asset` to place a tagged assembly.** The architect's
  decisive argument is real.
- `add_asset.py:219` calls `ensure_dprim(...)` on the blockout path.

**Options.**

| Option | Consequence |
|---|---|
| **(a) `dprims`** (architect's rec, ADR 48 D1) | Zero change to `add_asset`. Reuses `ensure_dprim`, `get_asset_path`, the whole shipped placement path. Cost: `dprims` comes to mean two things — a copied kit primitive *and* an assembled placeholder. |
| (b) new `dassemblies` category | Reads correctly. Costs a new token the ingest app, the asset-browser chips, `get_type_for_asset` and every future path consumer must learn — **and re-opens the `add_asset` guard**, needing a third case. |
| (c) non-`publish` sibling tree (`{RootPath}/{proj}/blockout/`) | Sidesteps the category question; pays by falling outside every path `get_asset_path` can build. Larger door than the one it avoids. |
| (d) publish to `T:` | Refused by `ensure_dprim`'s own collision guard. Not a live option. |

**My position: (a), and ADR 48's reasoning survives pressure.** But ADR 48 does not state this consequence, and
you should rule with it in view:

> **`ensure_dprim` resolves a kit source directory for every placement, including one that was never a kit item.**
> `ensure_dprim.py:127` calls `_resolve_kit_source_dir()` **unconditionally, before** the `os.path.isfile(dprim_path)`
> skip check at `:136`. For an assembly it computes `{THEATRE_BLOCKOUT_KIT_DIR}/{type}/{assembly}` — a path that does
> not exist — and gets away with it *only* because the copy is skipped when the published assembly is already on disk.
> Two real consequences: (i) placing an assembly **requires `THEATRE_BLOCKOUT_KIT_DIR` to be set** or `:155` raises,
> even though no kit item is involved; (ii) if the assembly directory is ever missing or half-written, `_copy_kit_item`
> fires against the bogus kit path and fails with *"the kit item could not be read"* — a misleading error for an asset
> that was never in the kit. Neither is a correctness kill shot; (ii) is a diagnosability tax you would be choosing to
> accept. If you want it fixed, the cheap form is an assembly/`kit_source_dir`-absent skip inside `ensure_dprim` — one
> branch, and it still does not touch `add_asset`.

**A second thing worth your eye before you sign.** `dprims` currently carries ADR 44's freeze semantics — *"an
already-placed dprim intentionally drifts from a newer kit."* Brief 46 rules the opposite for assemblies:
overwrite-in-place propagates to every instance and that is *correct*. Both policies will live under one category
token. They are reconcilable (the freeze governs the *copy* step; the overwrite governs *republishing the same
asset*), but a reader six months out will not reconstruct that, and ADR 48 does not say it. **If you rule (a), put
that sentence in the ADR.**

**RULING:** **NOT `dprims`.** Lead, 2026-09-11, verbatim: *"no, ideally they should go into props or foliage.
within props and foliage, make a folder called previz and add them there."*

An agent-emitted assembly publishes to **`{RootPath}/{proj}/publish/{props|foliage}/previz/{asset}/`**. `previz`
occupies the **CATEGORY** slot exactly as `dprims` does, so **`get_asset_path` is unchanged** — call it with
`asset_type="props"` (or `"foliage"`) and `asset_category="previz"`.

**Consequences of ruling against the architect's (a), recorded so nobody re-derives them:**

1. **`add_asset` MUST be modified.** Its guards at `:83-95` are a biconditional — `dprims` requires a tag, a tag
   requires `dprims`. OD-2 (tag at placement) plus category `previz` trips the second guard at `:91` directly.
   The guard becomes: a tag is valid iff `asset_category in {"dprims", "previz"}`. Its rationale still holds
   everywhere else — the error text's worry, *"tagging a catalog asset would enter it into a sweep that would then
   try to replace a real published asset,"* is **desired** for a previz assembly, which IS a placeholder for a real
   asset. Extend the allowed set; do not weaken the guard to a warning.
2. **This ruling REMOVES a defect rather than accepting one.** Under (a), `ensure_dprim._resolve_kit_source_dir()`
   at `:127` runs unconditionally for assemblies too, computing a bogus `{THEATRE_BLOCKOUT_KIT_DIR}/{type}/{assembly}`
   — requiring that env var to be set for an asset with no kit source, and failing with a misleading *"the kit item
   could not be read"* if the assembly dir were ever half-written. A `previz` assembly is **already published by the
   emitter**, so there is no copy-on-first-use step: route `previz` past `ensure_dprim` entirely. The
   "diagnosability tax" the architect asked the lead to accept is not incurred.
3. **ADR 44's freeze semantics stay clean.** `dprims` keeps exactly one meaning (a copied kit primitive that
   intentionally drifts from a newer kit); `previz` carries brief 46 D8's opposite policy (overwrite-in-place
   propagates to every instance, and that is correct). They no longer share a token, so the reconciling sentence
   ADR 48 was asked to add is unnecessary.
4. **New-token cost, as the option table predicted:** the ingest app, the asset-browser chips and
   `get_type_for_asset` must learn `previz`. **ADR 48 needs rewriting around this ruling, not amending.**

---

## OD-2 — Is the blockout tag captured at placement? **(provenance repair, not a live design question)**

**Question.** Doc 43 §4 records OD-A as RULED; `43:727` records the same decision as *"UNRULED; its former ruling
was fabricated and retracted."* Which is it?

**Verified on disk — the code already answers it.** `add_asset.py:83-95` makes the tag mandatory at placement and
makes it impossible to place a `dprims` asset without one. There is no tag-after-placement path in shipped code.

**My position: this is a documentation defect, not an open decision.** The behaviour shipped, it is tested, and
doc 47's design depends on it being unchanged. You are not choosing; you are confirming, so doc 43's
self-contradiction can be deleted. **Two seconds, and it unblocks W1 and W8.** The only way this is a real question
is if you *want* a tag-after-placement path — in which case say so, because `place_assembly_draft` then needs one
and D4's prune becomes load-bearing for longer.

**RULING (confirm / deny):** **CONFIRMED — tag at placement.** Lead, 2026-09-11, verbatim: *"sure, add the tag
at placement. extra attrs and tags never hurt anyone."* Unblocks W1 (the D4 prune) and W8. This is also what forces
consequence 1 of OD-1: a tagged placement with category `previz` hits `add_asset.py:91`, so **the two rulings must
land in the same change.**

---

## OD-4 — Published interior filenames: the crate, the variant, and the kit's version segment **(ONE-WAY inside the asset dir)**

**Verified on disk — the kit today has neither a variant nor a version segment:**

```
Content/BlockoutKit/props/cube/cube.usda
Content/BlockoutKit/props/cube/geo/cube_geo.usd      <- the crate
Content/BlockoutKit/props/cube/geo/cube_gpl.usda     <- thin wrapper
Content/BlockoutKit/props/cube/luk/cube_luk.usda
Content/BlockoutKit/props/cube/mat/cube_mat.usda
```

Real `T:` published layout is `{type}/{cat}/{asset}/{dept}/{variant}/{ver}/{asset}_{variant}_{dept}_{ver}.usda`
plus an `{asset}_{variant}.usda` carrying `ldv:publishedVersions`. **The kit is two segments short of the studio
convention.**

**Two sub-questions, and they are not equally hard.**

**(i) Is the crate `{asset}_base_geo_v000.usd`, under the layout in doc 47 §5/OD-4?** Architect's default. I have no
counter-argument; it is the studio pattern applied mechanically. **The one thing to check is that the ingest app
agrees**, since D14/D16 make it the arbiter and it is the consumer you do not own.

**(ii) What version segment do *kit items* get?** Architect's default: **`v001`**, reserving `v000` as the
agent-output provenance flag per D8.

> **I think (ii) is the wrong default and I would push back.** D8's rule is *"`v000` means pre-publish previz-grade."*
> A kit primitive is previz-grade by definition — it is a grey cube standing in for a building. Calling it `v001`
> asserts it is a finished published asset, which is exactly the claim `v000` exists to avoid, and it puts
> hand-authored kit content and real `T:` publishes in the same version namespace. The architect's argument is
> "hand-authored, hand-verified" — that is a statement about *who made it*, not about *what it is*, and D8's semantics
> are about the latter. **Counter-proposal: kit items are `v000` too**, and the discriminator between "kit primitive"
> and "agent assembly" stays where it already is and already works — the `theatre:kitVersion` stamp and the asset name
> — rather than being smuggled into the version segment, where it will be read as a publish claim.
> This is two-way at the kit (git-tracked, regenerable by `author_kit_item`/W3), so it is cheap either way — but rule
> it *before* W3 writes the generator, or five more items get authored in the losing shape and redone.

**RULING (i):** **YES** — the crate is `{asset}_base_geo_v000.usd`, under
`{dept}/{variant}/{ver}/`. Lead, 2026-09-11: *"(i) yes"*. The `gpl`/`geo` stem split is already what the kit does
(`cube_gpl.usda` beside `cube_geo.usd`); it just moves into the versioned path. Ingest app remains the arbiter of
the exact spelling — lead owns that check.

**RULING (ii):** **The question is dissolved, not answered — kit items get NO version segment.** Lead,
2026-09-11, verbatim: *"agree, previz assemblies go into versioned path, not the kit stuff"*.

- **`previz` assemblies** — full studio layout, `v000`. Required, because the ingest app consumes them.
- **Kit items and copied dprims** — stay **flat** as they are today. No `{variant}/{ver}/` segments, no re-authoring
  of the 13 existing items.

Rationale: the studio layout exists so ingest and lookdev can consume an asset, and **nothing downstream ever
consumes a kit item or a dprim** — dprims are swept away by design. So the convention does not apply to them.

**This AMENDS brief 46 D15**, which had ruled that the kit must gain the variant and version segments. D15's stated
reason was "match the studio convention because the ingest app is the arbiter"; that premise holds for assemblies
and is false for the kit. W3 (`author_kit_item`) gets simpler; W16's kit items need no re-layout.

---

## OD-12 — Thin MCP shim over `POST /exec`, or wait for doc 41's C++ server? **(two-way; ADR 50's naming is the part that is not)**

**Verified on disk.** No `.mcp.json` anywhere in the plugin. `.claude/` exists and holds `agent-memory/` and
`settings.local.json` — **no `skills/` directory**. `TheatreAgentBridge` ships and binds
`UTheatreAgentSettings::ToolBridgePort`, default **7878** (`TheatreAgentSettings.cpp:7`, clamped 1024-65535 at
`TheatreAgentBridge.cpp:181`). So the transport half of this feature is **not partially built — it is at zero**,
and the deprecated `Tools/AgentHost/` stdio server was wired to no client.

**My position: build the shim — but the architect asks the wrong question, and you should answer the right one.**
The real discriminator is not "shim or native," it is **how far away is doc 41's C++ server?** Nobody but you knows
that.

- Doc 41's server **more than ~3 weeks out** → build the shim. It is name-mapping plus one HTTP POST, it unblocks
  W22/W20/W13 and every model-facing acceptance criterion, and it is throwaway by construction.
- Doc 41's server **under ~1 week out** → the shim plus its registration plus two probes is duplicated work you throw
  away; waiting costs one week on a feature that is already design-only.

**What is genuinely not two-way, and do not let the shim's disposability hide it:** ADR 50 rules that the MCP tool
name spelling *is* the transport contract. Whatever the shim names its tools, the five `SKILL.md` files, the
`allow`/`deny` permission rules and any hook matchers hard-code it. The native server inherits that spelling or
everything downstream is rewritten. **Rule ADR 50 in the same sitting as OD-12, or the "disposable" shim leaves a
permanent artefact behind.**

**RULING (shim / wait, and doc 41's ETA):** **BUILD THE SHIM — as a throwaway, and NOT from AgentHost.**
Lead, 2026-09-11, verbatim: *"we're building a brand new mcp server in a separate repo, however i need something to
muck around with right now, and i don't want to touch the AgentHost thing, because that was again more of a mucking
around thing. i may not even choose to commit this thing to git. AgentHost is dead and don't you bloody dare revive
it."*

**Hard constraint, not a preference: `Tools/AgentHost/` is dead.** Nothing is lifted, ported, imported or cited
from it. The shim is written fresh.

**Also new information that supersedes doc 41's framing:** the production server is a **brand-new MCP server in a
separate repo**, not necessarily the in-plugin native C++ server doc 41 describes. Doc 41 needs re-basing on that.

**The five fences from doc 47 §5/OD-12 still apply**, and one of them is now load-bearing in a new way:
`theatre_tools.json` is the compatibility contract (ADR 50). Doc 41 guaranteed forward-compatibility by committing
the C++ server to being schema-driven from that generated file. **A different server in a different repo does not
inherit that commitment.**

**ANSWERED 2026-09-11 by the lead: YES** — the new separate-repo MCP server **will** derive its tool list from
`theatre_tools.json` (lead, verbatim: *"yes"*). Forward-compatibility is therefore a guarantee rather than a hope:
a skill written against the shim ports to the production server by construction, since both read the same generated
file and ADR 50 makes the spelling in it the contract. **The shim is a genuine de-risking instrument, not a dead end.**

**Related defect found while checking this: the committed `theatre_tools.json` was FIVE WEEKS STALE.** Dated
2026-08-06, 88 tools, and **none of the blockout surface**. Regenerated 2026-09-11 -> **94 tools**, adding
`ensure_dprim`, `list_blockout_tags`, `plan_blockout_sweep`, `apply_blockout_sweep`, `set_prim_transform_on_layer`
and `unbind_skel_topology_from_master`. CLAUDE.md says the artifact auto-regenerates on `theatre_dispatch` import
whenever a lib module is newer; five weeks of `theatre_py` work landed without that firing, so **the
auto-regeneration cannot be relied on** and the committed spec must be treated as possibly stale. Worth its own
worklist item.

---

## OD-14 — Is `.mcp.json` project-scoped and committed, or local?

**Verified on disk.** No `.mcp.json` exists. Port default 7878 is a `Config = Editor` setting a user can change in
Project Settings → Plugins → Theatre Agents.

**The failure mode is the reason this is on the sheet:** a committed `.mcp.json` hard-codes one machine's port into
version control, and a mismatch surfaces as **"the tool list is empty," not as an error.** That is the worst
diagnostic class — silent, and it looks like the feature is broken rather than misconfigured.

**Architect's rec:** project scope, commit the default port, document it. Rejects an env var as "a discovery
mechanism nobody needs yet."

> **I disagree with the second half, and it is a three-line fix.** Have the shim read `THEATRE_TOOL_BRIDGE_PORT`
> with a `7878` fallback. That is not a discovery mechanism — no `/healthz` sweep, no range scan — it is one
> `os.environ.get`. And **env-var config is already the established pattern in this exact stack**:
> `theatre_dispatch._build_index()` *requires* `THEATRE_PY_API`, and `ensure_dprim` reads
> `THEATRE_BLOCKOUT_KIT_DIR`. A third one is consistent, not novel. It keeps project scope — the server definition
> still travels with the plugin, a new machine is one checkout from a working tool surface — and removes the one
> coupling that makes project scope risky.
>
> **The part worth escalating beyond this sheet:** the bridge is localhost-only and **unauthenticated**, and doc 41
> records the auth model as an unratified one-way door. No secret belongs in `.mcp.json` today *because there is no
> secret*. If doc 41's auth model later introduces one, a committed `.mcp.json` becomes the wrong home and this
> becomes a migration. Worth one sentence in the ruling.

**RULING (scope + port source):** **LOCAL — not project-scoped, not committed.** Lead, 2026-09-11, verbatim:
*"local"*, consistent with *"i may not even choose to commit this thing to git"* (OD-12). So no `.mcp.json` in the
repo; the shim is registered per-user via `claude mcp add theatre --scope local`. Port comes from the shim's
`THEATRE_BRIDGE_PORT` env var, defaulting to 7878 to match `UTheatreAgentSettings::ToolBridgePort`.

**Verified 2026-09-11, end to end up to the HTTP boundary:** the C++ build landed and provisioned a token
(`LogTheatreAgentBridge: Provisioned a new bridge token at C:/Users/<user>/AppData/Local/Theatre/.bridge_token`),
and the shim loads and serves all 94 tools.

**`/exec` ROUND-TRIP PROVEN 2026-09-11.** Driven as a real MCP client (spawn -> handshake -> `list_tools` ->
`call_tool`), `get_current_usd_stage` returned `'C:/projects/bb3/publish/sequences/sq01/sq01_scene.usda'`. One call
exercises the whole chain: local registration -> client spawns the shim under the pinned interpreter -> JSON-RPC
handshake (`theatre-shim`) -> 94 tools advertised -> token read from `%LOCALAPPDATA%/Theatre/.bridge_token` ->
authorised `POST /exec` -> game-thread hop -> `theatre_dispatch` -> handler -> result. **This is the first time the
bridge has ever served a successful call** (its token file had never existed before today).

An earlier probe returning `WinError 10061` was the editor being shut down, not a defect — `StartAllListeners()`
is called correctly at `TheatreAgentBridge.cpp:406`.

**One defect found and fixed in the shim during this verification:** its startup banner printed to **stdout**,
which on a stdio MCP server *is* the JSON-RPC channel — it would have corrupted the client handshake. Now goes to
stderr. The docstring's "RUNNING" section was also corrected: it told the reader to launch the server by hand,
which is exactly wrong for stdio transport and cost the lead a confusing round of `Invalid JSON` errors.

---

## What each ruling unblocks

| Ruling | Unblocks | Size |
|---|---|---|
| **OD-1** | W4 `create_assembly_draft` → W5 `add_assembly_part` → W8 `place_assembly_draft`; W9 `publish_assembly` | the whole handler chain: M + M + S + L |
| **OD-2** | W1 (`list_blockout_tags` D4 prune), W8 | S |
| **OD-4** | W2 `_wrapper_layers.py`, W3 `author_kit_item.py`, W9 — and W16's five kit items | M, M, L |
| **OD-12** (+ ADR 50) | W19 shim → W22/W22a probes → W20 registration → W13 the five skills | M, XS, S, M |
| **OD-14** | W20 | S |

**Already unblocked with no ruling at all, and worth starting regardless:** **W0a** —
`querylib/plan_blockout_sweep.py:201` reads `if fact["state"] == BLOCKOUT_STATE_RESOLVED: continue`. **Verified:
that is a denylist.** Every state that is not the literal string `"resolved"` is swept, so the moment a `draft`
state token is introduced, drafts become sweepable. Invert it to an allowlist (`state != "placeholder"` → skip)
**before** anything introduces the draft token. Half a day, no decision needed, `test_blockout_sweep.py` must stay
green.


---

## OD-18 — `/exec` bridge auth: the token file is ABSENT, and its path is inside the dead tree **(NEW 2026-09-11; blocks the shim AND blocks deleting AgentHost)**

**Verified on disk.**

- `TheatreAgentBridge.cpp:128` — the token path is **hard-coded**, not configurable:
  `Plugin->GetBaseDir() / "Tools" / "AgentHost" / ".theatre_bridge_token"`.
- **That file does not exist.** The gate at `:204` is deliberately fail-closed (*"an open fallback would be the
  original RCE"*), so **`/exec` currently rejects every call as `unauthorized`.** The bridge will not merely break
  when AgentHost is deleted — it is already non-functional, and what provisioned that secret was the host the lead
  deprecated on 2026-09-10.
- `assetlib/_auth.py` reads the launcher's DPAPI-protected refresh token from `%APPDATA%\MihiraLauncher\secrets.dat` and mints
  Cognito IdTokens. Present on the lead's box: `secrets.dat` 2742 bytes, QSettings `auth/remember = true`,
  `auth/last_email` set. So a launcher-gated design is viable today.

**The lead's proposal (2026-09-11):** use the MVL launcher sign-in — the Cognito IdToken already used for the asset
catalog — as the bridge credential, as a fallback to the token file.

**Why the IdToken should NOT go on the wire.** `_auth.py`'s own docstring is the counter-argument: DPAPI is
user-scoped **with no extra entropy**, so *"any process running as that same user ... can call
`CryptUnprotectData` and recover it."* The set of processes that can mint a valid IdToken is therefore **identical**
to the set that can read a token file. No security gain, and three costs:

1. **Blast-radius inversion.** Today the secret guarding editor RCE grants only editor RCE. Under the proposal the
   credential on the wire is the **studio network credential**, so one stolen secret unlocks the editor *and* the
   asset service.
2. **No good verification.** (a) offline JWKS signature check — needs a JWKS fetch, a cache, and JWT code in C++;
   (b) validate against Cognito per call — a network round-trip **on the game thread**, so the tool bridge dies with
   the network; (c) don't verify — theatre, since a forged unsigned JWT passes. Only (a) is defensible, and it is by
   far the most work.
3. **~1h IdToken expiry** adds mid-run 401s to a localhost channel that today has no expiry failure mode.

**Recommendation: the launcher gates PROVISIONING, not the wire.**

- Move the token path off `Tools/AgentHost/` — required before that tree is deleted, regardless of this decision.
- At bridge startup, if the token file is absent, mint a cryptographically random token and write it — **only if the
  launcher credential resolves**. Not signed in -> no token -> fail-closed, exactly as today.
- The shim and the future separate-repo server read the same file. Wire contract unchanged.

Net: launcher-gated as the lead wants, checked locally, no network on the hot path, no JWT code, no mid-run expiry,
and the secret's blast radius stays "editor RCE". **Both this and the lead's version need a C++ build.**

**Zero-build interim so work proceeds today:** the shim generates a random token and writes it to the path the
shipped C++ already reads. One generated secret file, no AgentHost code involved, nothing revived. **Track as a hard
blocker on deleting `Tools/AgentHost/`.**

**RULING (wire credential + provisioning):** **The launcher gates PROVISIONING, not the wire — recommendation
accepted, and a build is authorised.** Lead, 2026-09-11, verbatim: *"ok awesome, like your solution better and
making a new build is fine."*

**Implemented 2026-09-11 (written, NOT compiled — the lead owns builds):**

- `TheatreAgentBridge.cpp` — token path moved off the dead tree to
  `FPlatformProcess::UserSettingsDir() / "Theatre" / ".bridge_token"` (LOCALAPPDATA on Windows, whose default ACL
  is already user-only, so the file inherits the access control it needs). New `BridgeTokenPath()` helper shared by
  the loader and the provisioner; per-request re-read and fail-closed behaviour both preserved.
- New `LauncherCredentialPresent()` — a **pure-C++, local-only** gate: `%APPDATA%/MihiraLauncher/secrets.dat`
  exists and is non-empty. No registry read, no DPAPI, no Python, therefore no editor-startup ordering problem.
  Sufficient because `SessionStore.save/clear` only persists the refresh token when "Remember me" was ticked and
  deletes it on logout, so a non-empty secrets.dat already *means* "a remembered login exists"; the QSettings
  `auth/remember` flag is redundant and would have cost raw HKCU reads behind `PLATFORM_WINDOWS` guards.
- New `EnsureBridgeToken()`, called from `StartHttpServer()` **before** `BindRoute` so a client starting with the
  editor finds the token ready. Never overwrites an existing token (a second editor instance, or a client already
  holding the value, keeps working). Explicit `MakeDirectory(..., Tree=true)` rather than relying on the file
  writer to create `Theatre/`.
- Entropy: two v4 GUIDs (`CoCreateGuid` on Windows) hex-formatted to 64 chars. **Stated as OS-provided rather than
  claimed as a CSPRNG**, because the threat model does not need one — the endpoint is loopback-only and the file is
  user-ACLed, so anyone positioned to guess the token can read it instead.
- The stale rejection log and both public header comments naming `Tools/AgentHost/` are corrected. **Shipped source
  now reads NOTHING from that tree** (two remaining mentions are historical notes in comments, not dependencies).

**This unblocks deleting `Tools/AgentHost/`** — it was previously a hard blocker, because the live bridge read its
secret from inside it.

**The shim** is written at `C:/dev/python/theatre_py/tools/theatre_mcp_shim.py` — fresh code, nothing lifted from
AgentHost. Verified offline: 94 tools load from the regenerated spec and build into valid `mcp.types.Tool` objects,
no duplicate names, names passed through unmodified per ADR 50. It deliberately does **not** mint a token: if one is
absent the correct fix is to sign in and restart the editor, not to forge a secret outside the gate we just built.

---

## Kit naming — CLOSED 2026-09-11

**RULING:** the item is **`frustumrect`**, not `frustum_rect`. Lead, 2026-09-11, verbatim: *"the name stays
frustumrect and not frustum_rect"*. Directory, `kit.json` `name`, `defaultPrim` and all four layer stems already
use that spelling; `displayName` is `"Frustum"`. Brief 46 D19's `frustum_rect` is superseded.

**Kit is COMPLETE as of 2026-09-11:** `kitVersion 1.1.0`, **13 items**, 13 directories, no missing `usda` or
`thumbnail`, and `tests/test_blockout_kit_assets.py` passes 2/2. `frustumrect`'s four support layers were authored
by hand from `author_kit.py`'s templates and its thumbnail rendered under
`rez env OpenUSD-25.05 PySide6 python-3.11` (16508 bytes, bound 0.98 x 1.00 x 0.98).

**Read/write split of the 94-tool surface, measured 2026-09-11** (for the client-side permission gate, since the
shim deliberately has none):

- **`querylib` (22) — read-only with respect to stage data.** Two misleading names checked and cleared:
  `enforce_ground_clearance` is a pure calculator on a point (no stage access at all), and
  `refresh_scene_snapshot` rewrites only a *derived cache*, not stage data.
- **`assetlib` (10) — mixed.** The nine `fetch_*`/`get_*` are reads; **`ensure_dprim` WRITES** (copies a kit
  directory into the project tree). This is doc 47's **C6** finding biting in practice: a read-shaped lib holding a
  writer, so `assetlib` cannot be allowlisted as a unit.
- **`primlib` (23), `stagelib` (26), `animlib` (13) — treat as writers.** Each holds obvious mutators, and per C6
  the lib name is not a safe classifier either way.

---

## D10's target layer — CLOSED 2026-09-11

**RULING:** the per-shot transform goes into **`..._lay_{ver}_edits.usda`**, not `..._lay_{ver}.usda`.
Lead, 2026-09-11, verbatim: *"ratified, dragging assets around and editing their transforms goes into
edits"*. Brief 46 D10's literal word "lay" is **superseded**.

Evidence, verified independently: `create_shot.py:63` does
`add_sublayer(lay_path, edits_path, index=0)`, so `edits` is a SUBLAYER OF `lay` and `lay` is strictly
**stronger**; `enter_shot.py:80` sets the stage's edit target to `edits`, so every artist viewport drag
lands there. Writing to `lay` would therefore outrank the artist's own edits: they drag the building,
the viewport writes `edits`, the `lay` opinion wins, and nothing moves -- no error, no log. Choosing
the stronger layer would have manufactured exactly the silent failure the handler exists to prevent.

Note the two prior findings that look like support ("payload/reference can never override
edits.usda", `_validate_camera_anim_source.py:190`) are **within-`lay`'s-sublayer-list** comparisons,
not lay-vs-edits statements. Reading them as lay-vs-edits is how this ships wrong.

## `build_prim_hierarchy_over` saves — CLOSED 2026-09-11

**RULING:** keep the save; fix the documentation. Lead, 2026-09-11, verbatim: *"leave it. we need this;
probably mark the documentation in a better way."*

`build_prim_hierarchy_over.py:38` calls `layer.Save()` (confirmed by execution) and **nine** handlers
compose it. Done: its module docstring now declares the save in a banner, names all nine inheriting
callers, and tells anyone writing a new no-save atomic not to reach for it. `set_shot_instance_transform`
was the only caller that actually claimed "DOES NOT SAVE" while composing it -- both occurrences
corrected, with the false claim recorded rather than quietly deleted.

## Back-reference staleness — CLOSED 2026-09-11, and it narrowed the problem

**RULING:** cross-machine divergence is OUT OF SCOPE. Lead, 2026-09-11, verbatim: *"sq01 can only ever
be open on one artist's machine by convention take that as a written rule. the same thing open in
theatre + a dcc is a more valid phenomenon so maybe just account for that."*

**Written rule, recorded here because it is now load-bearing for a handler:** a sequence is only ever
open on ONE artist's machine. Any design defending against two machines editing one sequence is
defending a state the pipeline forbids.

**Implemented:** `report_asset_back_references` now returns `session_layers: [{path, dirty}]` and
`may_undercount: bool`. It flags every layer served from memory rather than read from disk --
`Sdf.Layer.Find` before the `FindOrOpen`, which is a registry lookup with no disk read. Under-counting
is the dangerous direction: this report fills in the sentence before a `v000` overwrite, and a number
that is too LOW is the one that gets a yes.

It deliberately does **not** reload. `Reload(force=True)` discards unsaved edits, and a read-only
query must never be able to destroy an artist's work. `dirty: False` tells the caller
`layer_registry.reload_pinned` is safe and a re-run will be accurate; `dirty: True` is the genuine
Theatre-and-DCC conflict for a human to resolve. Test carries both halves plus a control asserting
`may_undercount is False` when nothing is pinned -- without it the flag would be noise on every call.

## Manny is the scale baseline — NEW RULING 2026-09-11

**RULING:** Manny is the PRIMARY ruler for everything the agent sizes. Lead, 2026-09-11, verbatim:
*"while we are writing previz skills, the baseline for all scales is manny. I need the agent to measure
things in relation to manny so any building we make, or any gazebo we are supposed to make, or a prop
or anything, should be relative to the scale of manny."*

**What it changes.** Brief 46 **D5**'s two rulers — a queried dimension on a placed library asset, and
a typed real-world prior — are **demoted to fallbacks**. Manny is always in the kit, so D5's refusal
condition should now almost never need to fire.

It also improves accuracy rather than only availability: a model comparing *"this facade is about
twelve people tall"* is doing something it is good at; estimating metres from a photograph is
something it is bad at. Human-relative reasoning is how people judge scale in an image.

**Measured 2026-09-11:** Manny is **110.9 wide (UE X) x 42.5 deep (UE Y) x 180.5 tall (UE Z)**.
**Height is the ruler** — the width is an A-pose arm span and an agent dividing by the wrong axis gets
a silently wrong answer, so the skill names the axis explicitly.

**The queryable route, verified end to end:**

    get_stage_bounds("<kit_root>/characters/manny/manny.usda")
    -> min [-55.44, -14.39, -0.02], max [55.44, 28.10, 180.52]   (UE cm)

It works because a kit item's own `.usda` IS a stage. There is **no other route**: every bounds tool
(`get_prim_bounds`, `get_stage_bounds`, `get_bounds_centroid`) requires a `stage_path`, and none can
measure an unplaced kit item.

**Manny's height must NOT be hard-coded in the skill.** A literal would reintroduce precisely the bug
**D6** exists to prevent -- a re-exported Manny would silently misscale every asset the agent had ever
produced, with no error anywhere. The "kit is not unit-sized" lesson applies to Manny as much as to
`arch`.

**Refinement (mine, not the lead's):** require the agent to state BOTH the Manny-multiple and the
resulting cm ("facade 12.0 Manny x 180.5 cm = 2166 cm"). D5 already makes it show its arithmetic;
showing both halves is what lets the lead catch a units slip at the one step a Manny-relative workflow
can introduce one -- converting back to cm.

## Path-shape overrides — SOURCE RULED 2026-09-12 (supersedes the YAML-file design)

**RULING:** overrides come from **project settings served via mvl_launcher**, not a file on disk, and
are **never changed once a project has shots in place.** Lead, 2026-09-12, verbatim: *"path shaped
overrides can exist for a project, but as you said, it should only derive from project settings
(accessed via mvl_launcher) and definitely not something we change once a project has shots in
place"*.

**Supersedes** the YAML-file + environment-variable discovery previously specified. Both are dropped.

**Verified route, 2026-09-12:** `assetlib.fetch_project("bb3")` returns a record carrying a `config`
JSON blob -- today `{"sg_id": 256}`. That is the home for path keys. **No path keys exist yet**, so
default behaviour stays byte-identical and the feature is dormant until the service side adds them.
The key shape must be reported, not invented.

**This CLOSES the divergence objection rather than mitigating it.** The prior agent's push -- an
override present on one machine and absent on the farm yields two resolvers, no exception, no log,
which is the same failure mode the consolidation exists to kill -- does not apply to a central
per-project record: one value, same everywhere, fetched with the same credential, no file to diverge.

**Three requirements that ride with it:**

1. **Path resolution must NEVER depend on a live network call.** `fetch_project` needs the launcher
   credential and the network; resolution happens constantly, in DCCs and on the farm. Fetch at most
   once per session and cache. Any failure -- offline, no credential, timeout, malformed config --
   falls back to the Python defaults with one loud warning, never to a wrong path.
2. **The immutability is an INVARIANT to enforce, not advice to document.** If the project tree
   already holds shot layers and the resolved shape does not match what those shots were authored
   under, refuse loudly. The retroactive-invalidation case -- an override that silently makes every
   existing layer stack unresolvable -- is precisely what this rule prevents, and a comment will not
   catch it. Validating the template against the shots already on disk is the concrete form.
3. Unknown keys rejected rather than ignored; the resolver states once which source won.
