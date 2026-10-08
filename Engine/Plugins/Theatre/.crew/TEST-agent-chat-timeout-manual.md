# Manual test — agent chat timeout / heartbeat / Stop

Written 2026-09-30 (the chat implementer's procedure, plus the cancel-on-destroy case the main agent added). Not
yet run.

1. Setup:
   - Project Settings → Plugins → Theatre Agents: set **Idle Time Out = 20** and leave **Total Time Out = 0**.
   - Start the mock:
     `python "C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\Python\scripts\tools\mock_agent_server.py" 8765`
   - Set `ChatBackendUrl` to `http://localhost:8765/chat`.
2. Open `http://localhost:8765/control` and use its **Long Run** tab.
3. **Long run stays alive:**
   - Send a prompt, then Long Run with interval 5 and duration 60.
   - Expect: busy for about 60 s, past the 20 s idle cap, and the indicator reads "still working (Ns)".
   - It ends with the reply, with no "Request failed" and no heartbeat entries in the history.
4. **Idle cutoff:**
   - Send a prompt, then Long Run with interval 0 and duration 60.
   - Expect: about 20 s after streaming starts, "Request failed: no response from agent service." (The mock's wait
     phase heartbeats every 15 s, which doesn't count as silence at 20 s.)
5. **Stop, docked panel (`STheatreAgentChat`):**
   - Send a prompt, then Long Run with interval 5 and duration 120.
   - Press Stop. Expect "Request stopped.", Send re-enables, and the mock prints "Widget disconnected...".
   - Send again immediately and confirm there's no stale "Request failed".
6. **Stop, viewport panel:** repeat step 5. The button reads "Stop" while busy and goes back to "Send" afterwards.
7. **Close mid-request (cancel-on-destroy):**
   - Start a Long Run (interval 5, duration 120), then close the panel or drawer.
   - Expect: the mock prints a disconnect within a few seconds.
   - Reopen: the panel is NOT busy, and history has NO "Request failed" and no leftover reply.
8. **Normal reply:** with Idle Time Out back at 120, a Normal Reply works as before.
9. **Deprecated key:**
   - Add `[/Script/TheatreAgentBridge.TheatreAgentSettings]` `TimeOut=300` to the project's
     `Config\DefaultEditor.ini`, then restart.
   - Expect exactly one `LogTheatreAgentSettings` warning, and no 300 s total cap.
   - Remove the key afterwards.

Host side (`theatre_agents`, lead): spec 62 requires heartbeats every ≤ 15 s and cancelling the turn on client
disconnect. Ship them WITH or BEFORE this panel build; the 120 s idle default is RULED.
