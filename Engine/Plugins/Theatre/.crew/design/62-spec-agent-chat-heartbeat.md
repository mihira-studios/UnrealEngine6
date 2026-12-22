# 62 - Spec: agent chat heartbeat (host -> editor)

Implementing repo: `theatre_agents` (the agent host). Owner: the lead.
Consumer: `STheatreAgentChat` / `STheatreViewportAgentChat` in the Theatre plugin.

## Risk first: this is STRICTER than today

The panels used to cut a request off after 600 s total AND 600 s of silence (one setting fed both timers).
They now cut off after **120 s of silence** (`IdleTimeOut`, default 120, floor 10) and have **no total cap**
(`TotalTimeOut`, default 0 = none).

A host that does not heartbeat and goes quiet for more than 120 s (LLM reasoning, a slow tool call) will be
dropped by the panel after 120 s, where today it would survive up to 600 s. So:

- **Land the panel change and the host change together, or ship the host heartbeat first.** Panel-first
  is the only order that breaks working long turns. The 120 s default is RULED (lead, 2026-09-30: "keep the
  idle default at 120"). There is no 600 s transition default, so this ordering is the only protection.
- The panel does not undo host-side work when it drops a request. Unless the host implements the requirement
  below, the host keeps running.

## REQUIRED: a client disconnect cancels the turn

The panels now abort the HTTP request on **Stop**, on **panel close**, and on the **idle timeout**. All the
editor can do is drop the connection. If the host treats that as "nobody is listening" and carries on, the agent
keeps issuing `/exec` tool calls that **mutate the live stage after the user pressed Stop**. Nothing errors, and
the edits land with no UI showing that a turn is still running. Because there is no total cap any more, only the
host can end a runaway turn.

- On client disconnect, the host MUST cancel the turn: stop the LLM call, stop issuing further `/exec`/MCP tool
  calls, and cancel delegated sub-agents.
- A tool call already in flight on the editor may complete. The host MUST NOT issue the next one.
- Detect the disconnect on the streaming response (a failed write, or the framework's disconnect signal), not
  only between steps. Heartbeats help here: a heartbeat write to a closed socket is the earliest reliable
  detection point.
- Log the cancellation host-side, with the turn id.

## The line

Exactly one JSON object per line on the existing NDJSON chat stream:

```
{"type":"heartbeat"}
```

- Newline-terminated (`\n`), and **flushed per line**. A buffered heartbeat is no heartbeat: the idle timer
  is reset by bytes arriving at the editor, not by the host having written them.
- No other fields are read. Extra fields are ignored.

## Cadence

Emit at most **15 s** apart during any step that can go silent: LLM reasoning, tool calls, waiting on the
editor's `/exec` bridge, delegation to a sub-agent. 15 s against a 120 s default leaves room for several
lost or delayed lines. Do not rely on a user having raised `IdleTimeOut`.

Heartbeating should be driven by a timer independent of the work (a background task/thread), not by
"between steps", otherwise the longest step is exactly where it goes silent.

## Stream end

`final` still ends the turn (`status: "ok"` or `"clarification_needed"`). Heartbeats are only valid before
it. Closing the connection after `final` is unchanged.

## Editor behaviour

- `heartbeat` produces no chat-history entry.
- The busy indicator changes from "thinking" to "still working (Ns)" after the first heartbeat of a turn.
  A host that never heartbeats keeps the plain indicator.
- Unknown `type` values are still silently ignored, as before.
- The user can press Stop in either panel, and closing a panel mid-turn is also a Stop. Both abort the HTTP
  request. The host MUST then cancel the turn; see "REQUIRED: a client disconnect cancels the turn" above.

## Backward compatibility

- Panels built before this change ignore `heartbeat` (unknown type falls through the dispatch chain), so
  the host can ship it first with no ill effect. They still get cut by their own timers; heartbeat bytes
  keep their activity timer alive too, so old panels benefit.
- No change to the request body, `final`, `tool_call`, `tool_result`, `delegate`, `ask_user`,
  `approval_request` or `error`.
