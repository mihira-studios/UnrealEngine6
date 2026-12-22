# CHECKPOINT — 2026-09-14, end of session. MCP chain is LIVE and VERIFIED.

Written because the lead is restarting the Claude Code session. Read this first.

## The headline: it works end to end

`theatre_health` returned, against a running editor:

```json
{"bridge_port": 7878, "bridge_token_configured": true, "generated_tools": 104,
 "theatre_py_ok": true, "bridge_ok": true,
 "current_stage": "C:/projects/bb3/publish/sequences/sq01/sq01_scene.usda"}
```

`bridge_ok: true` with a real stage path proves the whole chain: MCP server -> `/exec`
-> editor's embedded Python -> live USD stage. The rebuilt C++ token path resolved.

## How it is wired right now

| Piece | State |
|---|---|
| MCP server | `python -m theatre_py.mcp_server.server`, cwd `C:\dev\python`, listening **8090** |
| Editor bridge | Theatre.exe listening **7878**; token at `%LOCALAPPDATA%\Theatre\.bridge_token` (present) |
| Claude Code registration | `theatre-http` -> `http://127.0.0.1:8090/mcp`, **project scope `...\Engine\Plugins\Theatre`** |
| Old stdio shim | **REMOVED** from `~/.claude.json`. Backup: `~/.claude.json.bak-20260914-165546` |

Required env vars for the server (both have NO default by lead ruling — a missing one
raises at startup naming the variable):

```powershell
$env:THEATRE_TOOLS_JSON        = "C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\Python\scripts\theatre_tools.json"
$env:THEATRE_BRIDGE_TOKEN_FILE = "$env:LOCALAPPDATA\Theatre\.bridge_token"
```

**Re-adding the shim, if ever needed:**
```
claude mcp add theatre -s local -- C:/Python/Python313/python.exe C:/dev/python/theatre_py/tools/theatre_mcp_shim.py
```

## THE ONE OUTSTANDING TEST — **DONE 2026-09-14. PASSED. Split brain is CLOSED.**

> Result, evidence and the protocol deviation (it WAS run against `sq01_scene.usda`,
> against the instruction below) are in `CHECKPOINT-2026-09-14-previz-suite-test.md` §1.
> 2147 -> 2148 prims with no save; 0 hits on disk; probe deleted. Do not re-run.
> Still unproven: whether the running editor's `AUsdStageActor` sees the unsaved edit.

**`define_prim` -> `list_prims` with NO `save_root_layer` in between.**

This is the only test that distinguishes today's architecture from the old one. If the new
prim appears, the split brain is genuinely closed (reads now go through `/exec` to the
editor's live stage). If it does not, reads are still resolving against disk and the
ruling-#1 change did not take effect.

**Do NOT run it against `sq01_scene.usda`** — that is a real project file and it is what the
lead currently has open. Use a throwaway stage, or a clearly-scratch prim path, and say which
you chose.

`tools/mcp_probe.py` in `theatre_py` drives any of the 104 tools WITHOUT restarting the
editor or the client:
```
cd C:\dev\python
python theatre_py\tools\mcp_probe.py theatre_health
python theatre_py\tools\mcp_probe.py list_prims "{\"stage_path\": \"...\"}"
```
After a session restart the tools should also appear natively as `mcp__theatre-http__*`.

## What landed this session

**theatre_py — 360 tests passing** (baseline at session start: 343).

- `is_facing` REWRITTEN. Had TWO defects: it took forward as USD camera **-Z for every prim**
  (Theatre's non-camera prims are Maya convention, forward **+Y**) so it answered props and
  characters INVERTED; and it was not skel-aware. Now delegates forward to
  `get_prim_basis_vectors` and locates both prims via the skel anchor.
- `get_prim_basis_vectors` non-uniform-scale defect FIXED via `GetOrthonormalized()` before
  `ExtractRotation()`. Measured: was **0.5176 off — the full 30°** on a 30°-rotated prim under
  scale (1,1,3), i.e. reported ~identity. Now exact (0.000000).
- `get_distance_between` made skel-aware. Shared rule now lives in ONE place:
  `utils/skel_bounds.anchor_or_xform_transform`, used by all three handlers.
- 6 tool descriptions fixed at source (5 shipped EMPTY — the generator reads
  `inspect.getdoc(fn)` and those files had only MODULE docstrings).
- `kit.json` 1.1.0 -> **1.2.0** (14 items; manny was already present).
- `theatre_tools.json` regenerated: **104 tools, zero empty descriptions, zero x-error stubs.**
- `Tools/AgentHost/.theatre_api_key` DELETED (was untracked — never in git history, so the
  earlier "it's in git history" claim was FALSE).

**mcp_server — rewritten around four lead rulings (2026-09-14).** See
`.crew/FINDINGS-theatre-mcp-integration.md` for the full record. Summary:

1. **Split brain closed** — everything stage-touching goes through `/exec`. Reads used to run
   in-process against DISK while writes went to the editor's live stage, so write-then-read
   returned the PRE-WRITE state with no error.
2. **Names kept BARE** (ADR 50) — `add_camera`, not `theatre_add_camera`. The five previz
   SKILL.md files reference 29 bare names; a prefix missed every one.
3. **Stale token defaults REMOVED** in both `mcp_server/bridge.py` and
   `theatre-agents/.../theatre_bridge/dispatch.py` (both pointed at the dead
   `Tools/AgentHost/` path, under the wrong filename).
4. **Previz work included** — surface is now GENERATED from `theatre_tools.json`, 104 tools,
   every previz handler reachable. `tools_write.py` retired (all 7 were 1:1 wrappers);
   `tools_read.py` keeps only 3 genuine composites.

## Still owed

1. **The split-brain verification test above.** Nothing else matters until it runs.
2. **Skel fixture test for `get_distance_between`** — posed character, identity Xform, anchor
   offset, proving the old code returned ZERO. The refactor is covered by the 8 convention
   tests; this specific discriminator is not written.
3. **`theatre_tools.json` is git-tracked and modified** — needs committing.
4. **`theatre-agents` route 3 not migrated** onto the shared bridge client; only its stale
   token was fixed. Caveat recorded in FINDINGS: do NOT move the bridge client into
   `theatre_py/python/utils/` — that puts an `httpx` dependency into the library core that
   UE's embedded Python imports. Use a sibling subpackage the core never imports.
5. **doc 47 §4's kill-shot argument rests on `compare_previz_fidelity`, which was dropped and
   never built.** The design is currently unfalsifiable by its own standard. Lead's call.

## Provenance

Every decision above labelled a ruling is traceable to a real lead message this session
(the four MCP rulings, the kit bump, `is_facing` must handle both, "fix get_distance_between
too", "remove the stale token"). Everything else is this session's own judgement and is
labelled as such in FINDINGS. No lead attribution is invented.
