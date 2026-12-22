"""Unattended editor driver (main agent, 2026-10-25 - the lead let the agent build + run spikes itself on cor sc_02 sh003).

Launch:
    Theatre.exe -showprojectpath=C:\\deployments\\packages\\TheatreProjects\\cor\\cor.uproject -NOSPLASH
with AGENT_DRIVER_PLAN=<path to a plan .json> and UE_PYTHONPATH=<a folder whose init_unreal.py execs this file> in the environment
(plus the lead's MVL_* / THEATRE_* block). NOT -ExecutePythonScript: the Python plugin quits the editor as soon as that script
returns (EditorPythonExecuter.cpp), i.e. right after this file registers its tick callback.

Plan JSON: {"steps": [step, ...], "timeout_s": 5400, "quit": true}
    {"wait_stage": true}                         stage actor present with a root layer, then a settle delay
    {"cmd": "Theatre.Shell.ShotDesign"}          one console command (or "cmds": [...] = one frame, like a pasted block)
    {"py": "C:/.../script.py"}                   run a python file (exec, in this interpreter)
    {"wait_log": "regex", "timeout_s": 600}      wait until a NEW log line (since this step began) matches
    {"wait_log_ever": "regex"}                   wait until ANY line of this session's log matches (e.g. a one-off startup line
                                                 that may already have been printed - the shell's mode switch mounting)
    {"wait_shot": "sh003"}                       wait until UTheatreTimeline's current shot is this one
    {"sleep_s": 5}                               wait (ticks keep running)
Every step and its outcome goes to <log dir>/agent_driver.txt; the run ends with "AGENT DRIVER DONE ok|FAILED ..." there and in
the editor log. Never raises SystemExit (house rule); quits with the QUIT_EDITOR console command when the plan says so.
"""
import json
import os
import re
import time

import unreal

_STATE = {}


def _log_dir():
    return unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_log_dir())


def _note(msg):
    line = f"[agent-driver] {time.strftime('%H:%M:%S')} {msg}"
    unreal.log(line)
    try:
        with open(os.path.join(_log_dir(), "agent_driver.txt"), "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError:
        pass


def _editor_log_path():
    d = _log_dir()
    cands = [os.path.join(d, n) for n in os.listdir(d) if n.endswith(".log") and "backup" not in n and n != "agent_driver.txt"]
    return max(cands, key=os.path.getmtime) if cands else None


def _log_size():
    p = _STATE.get("log_path")
    try:
        return os.path.getsize(p) if p else 0
    except OSError:
        return 0


def _new_log_text(from_start=False):
    """New editor-log text since the step began (or the whole session log), WITHOUT the driver's own lines (a step's note quotes
    its own wait pattern)."""
    p = _STATE.get("log_path")
    if not p:
        return ""
    try:
        with open(p, "r", encoding="utf-8", errors="replace") as f:
            f.seek(0 if from_start else _STATE["step_log_pos"])
            return "\n".join(l for l in f.read().splitlines() if "[agent-driver]" not in l)
    except OSError:
        return ""


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_ready():
    world = _world()
    if world is None:
        return False
    for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.UsdStageActor):
        try:
            if a.get_editor_property("root_layer").file_path:
                return True
        except Exception:
            return True
    return False


def _current_shot_name():
    try:
        tss = unreal.get_editor_subsystem(unreal.TheatreTimeline)
        shot = tss.get_current_shot() if tss else None
        return str(shot.get_editor_property("shot_name")) if shot else ""
    except Exception:
        return ""


def _console(cmd):
    unreal.SystemLibrary.execute_console_command(_world(), cmd)


def _finish(ok, why=""):
    _STATE["finished"] = True
    _note(f"AGENT DRIVER DONE {'ok' if ok else 'FAILED'} {why}".rstrip())
    unreal.unregister_slate_post_tick_callback(_STATE["handle"])
    if _STATE["plan"].get("quit", True):
        _console("QUIT_EDITOR")


def _begin_step():
    _STATE["step_t0"] = time.time()
    _STATE["step_log_pos"] = _log_size()
    _STATE["step_started"] = False


def _tick(_dt):
    # A console command can pump Slate (a shot load does), which calls this callback again from inside the first call: one at a time.
    if _STATE.get("in_tick") or _STATE.get("finished"):
        return
    _STATE["in_tick"] = True
    try:
        _tick_body()
    finally:
        _STATE["in_tick"] = False


def _tick_body():
    try:
        plan = _STATE["plan"]
        if time.time() - _STATE["t0"] > plan.get("timeout_s", 5400):
            _finish(False, "whole-run timeout")
            return
        steps = plan["steps"]
        i = _STATE["i"]
        if i >= len(steps):
            _finish(True)
            return
        s = steps[i]
        if not _STATE["step_started"]:
            _note(f"step {i + 1}/{len(steps)}: {json.dumps(s)}")
            _STATE["step_started"] = True
            if "cmd" in s:
                _console(s["cmd"])
            elif "cmds" in s:
                for c in s["cmds"]:
                    _console(c)
            elif "py" in s:
                with open(s["py"], "r", encoding="utf-8") as f:
                    code = compile(f.read(), s["py"], "exec")
                exec(code, {"__name__": "__main__", "__file__": s["py"]})
        done = True
        elapsed = time.time() - _STATE["step_t0"]
        if s.get("wait_stage"):
            done = _stage_ready() and elapsed > s.get("settle_s", 10)
        elif "wait_log" in s:
            done = re.search(s["wait_log"], _new_log_text()) is not None
        elif "wait_log_ever" in s:
            done = re.search(s["wait_log_ever"], _new_log_text(from_start=True)) is not None
        elif "wait_shot" in s:
            done = _current_shot_name() == s["wait_shot"] and elapsed > s.get("settle_s", 5)
        elif "sleep_s" in s:
            done = elapsed >= s["sleep_s"]
        if not done and elapsed > s.get("timeout_s", 900):
            _finish(False, f"step {i + 1} timed out after {elapsed:.0f}s: {json.dumps(s)}")
            return
        if done:
            _note(f"step {i + 1} done ({elapsed:.1f}s)")
            _STATE["i"] = i + 1
            _begin_step()
    except Exception as e:  # never let a driver bug leave the editor hanging
        _finish(False, f"driver error: {e!r}")


def main():
    plan_path = os.environ.get("AGENT_DRIVER_PLAN", "")
    if not plan_path or not os.path.isfile(plan_path):
        unreal.log_warning(f"[agent-driver] no plan (AGENT_DRIVER_PLAN={plan_path!r}) - doing nothing")
        return
    with open(plan_path, "r", encoding="utf-8") as f:
        plan = json.load(f)
    _STATE.update(plan=plan, i=0, t0=time.time(), log_path=_editor_log_path())
    _begin_step()
    _note(f"plan {plan_path}: {len(plan['steps'])} step(s), editor log {_STATE['log_path']}")
    _STATE["handle"] = unreal.register_slate_post_tick_callback(_tick)


main()
