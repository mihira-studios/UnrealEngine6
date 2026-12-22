# Findings: Theatre MCP tool results are JSON-encoded twice

**Date:** 2026-09-29. **Found by:** the M2 (Niepce) code review in `theatre-agents`, then
checked against the source in this session. **Status:** fix written on a theatre_py branch,
**not merged**. The host copes with both forms. **Not verified live yet.**

## What goes wrong

A list or dict result from any generated Theatre MCP tool reaches the client as a JSON
**string** containing JSON, not as JSON:

    wire today:   "[\n  \"/world/sq01/cameras/cam_a\"\n]"      <- decodes to a str
    intended:     ["/world/sq01/cameras/cam_a"]                <- decodes to a list

## The encoding chain (all read from source)

| # | Layer | What it does | Where |
|---|---|---|---|
| 1 | `theatre_dispatch` (in UE Python) | str passes through unquoted, None becomes `""`, anything else goes through `json.dumps` | `Content/Python/scripts/theatre_dispatch.py:231-234` |
| 2 | C++ bridge | runs `theatre_dispatch('<b64>')` as an **EvaluateStatement**, so `CommandResult` is the `repr()` of layer 1's string | `Source/TheatreAgentBridge/Private/TheatreAgentBridge.cpp:48,52,60` |
| 3 | `bridge.exec_call` (theatre_py MCP) | `_unwrap_command_result` undoes the repr with `ast.literal_eval`, and returns layer 1's **JSON text** | `theatre_py/mcp_server/bridge.py:76-98, 134-163` |
| 4 | `tools_generated._call` | `json.dumps(result)` on that text: **the second encode** | `theatre_py/mcp_server/tools_generated.py:102-104` |

Layer 2's repr is a known extra layer. `bridge.py:146-150` calls its own unwrap a
workaround whose real fix belongs in C++. Layer 4 is the bug recorded here.

A bare str result survives: layer 1 passes it through, and layer 4's single dump quotes
it correctly. So `add_camera`'s prim path works today, and every list or dict result
(camera lists, transforms, quaternions, placement candidates) doesn't.

## Who it hurts

- **Code that parses results: broken.** The mihira_agents host (Niepce) checks
  `isinstance(data, list)`, reads `translate` from a transform dict, and parses quaternions
  into its rotation ledger. Against the double-encoded form, every guarded camera write was
  rejected and look-at rotations from Theatre were never recorded.
- **Claude Code and other LLM harness clients: cosmetic.** The model reads the tool result
  as text and sees past the escaped quotes, which is why this looked fine in daily
  Claude Code use. The cost is extra tokens, and on big payloads a little more room for
  the model to misread something.
- **Why no test caught it:** both of the host's test fakes returned native lists, which
  FastMCP sends as one text block per item. No real Theatre build sends that form.

## Fix

**theatre_py:** branch `fix/mcp-single-encode`, commit `4eebb38`, off `origin/main`.
Worktree: `C:\dev\python\theatre_py-wt-encode`. **Not merged, not pushed.**

    return json.dumps(_decoded(result), indent=2, default=str)    # decode once, encode once

It reuses `tools_read._decoded`. Its test, `tests/test_mcp_call_encoding.py`, fails on 5 of
6 cases without the fix. One visible change: a handler returning None now sends `null`
instead of `""`. `_decoded` passes anything that isn't a str through unchanged, so if
`exec_call` ever returns parsed objects the fix does nothing, which is safe.

**Host (theatre-agents `mihira_agents`):** `agents/theatre.py` `TheatreTool` accepts
**both** forms. When a result is a string that decodes to a non-string, it takes the
decoded value. Every Niepce test runs against both wire forms (`testing/theatre_wire.py`,
`wire="single"` / `"legacy"`). Delete the shim once every supported Theatre build has the
theatre_py fix.

**Not addressed:** layer 2's `repr()`. The durable fix is for the C++ bridge to return raw
JSON. `_unwrap_command_result` is forward-compatible with that change and can then be deleted.

## Before merging the theatre_py fix

- Every Theatre MCP client stops receiving the double-encoded form. Check that nothing
  decodes it deliberately. `mvl_agents` (the old agents, which have no dependents) is the
  only suspect found.
- Live check, in Claude Code or with `scripts/run_niepce.py`: call `list_cameras_on_stage`
  and look at the raw result. `\"` inside it means the double encoding. A clean array means
  the fix is live.

Cross-references: theatre-agents `mihira_agents/docs/THEATRE_PY_PUNCHLIST.md` P14, and
`FINDINGS-theatre-mcp-integration.md` in this folder (the three routes into dispatch).
