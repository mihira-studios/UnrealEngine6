# Unattended editor runs (main agent, 2026-10-25)

The lead let the MAIN agent build and run Theatre.exe itself "for the next couple of sessions" (from 2026-10-25), on cor sc_02
**sh003** (sh001 = GenAnim gate, sh002 = the lead's). Subagents still never build or run.

- Build: `C:\dev\UnrealEngine6\UnrealEngine6\Engine\Build\BatchFiles\Build.bat TheatreEditor Win64 Development -WaitMutex` (no editor running).
- Run a plan: `pwsh -File run_plan.ps1 -Plan plans\<plan>.json` (sets the lead's MVL_* / THEATRE_* env, points UE_PYTHONPATH at
  `driver_boot\` whose init_unreal.py execs `..\agent_driver.py` when AGENT_DRIVER_PLAN is set, waits for exit, greps the log).
  NOT -ExecutePythonScript (the editor quits when that script returns). Theatre.exe faults in stock shutdown after QUIT_EDITOR
  (exit -1073741819) - harmless.
- Plan steps (agent_driver.py docstring): wait_stage, wait_log_ever (e.g. "mounted mode switch overlay" before Theatre.Shell.ShotDesign
  - the switch is built late), cmd / cmds, py, wait_log, wait_shot, sleep_s.
- Screenshots: start `shot_watcher.ps1` as a job alongside the run; a `py e2e/shot.py` step requests one (shots\shot_NN.png, 4K,
  DPI-aware). Run UI shots BEFORE any automation tests (the Message Log window pops up over the view).
- Log: `C:\dev\UnrealEngine6\UnrealEngine6\Engine\Source\Programs\TheatreEditor\Saved\Logs\TheatreEditor.log`.
- Console twins used: Theatre.Shot.Load, Theatre.Shell.ShotDesign, Theatre.Blocking.Enter/Play/Record/Tab/Focus/Group.*,
  Theatre.Blocking.Ties.*, Theatre.Blocking.Pair.Side/Replace, Theatre.Route.Row.*, Theatre.Route.Bake, Theatre.PlaybackBounds.
- Useful plans: plan_facing.json (recipe + screenshots + takedown Record + tests + gate), plan_combined2.json (side by side + row
  edits), plan_ui3.json (tray screenshots). GenAnim gate block = the sh001 steps in plan_fight1.json.
- csv_to_pairs.py: the lead's takedown CSV -> beat_clips.json "pairs" (dry run, then --write).
