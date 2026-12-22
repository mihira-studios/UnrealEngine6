"""Unattended sit test: refresh the timeline projection (the seat probe), then bake the take sit_setup.py chose (sh003, the agent's shot)."""
import json, os
import unreal
_sp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sit_state.json")
st = json.load(open(_sp)) if os.path.exists(_sp) else None
if st is None:
    print("[e2e] %s: no sit_state.json (setup failed) - skipped (Route.Bake REFUSED by e2e)" % os.path.basename(__file__))
for c in () if st is None else ("Theatre.Route.Take.Refresh", f"Theatre.Route.Bake {st['take_path']} verify"):
    print(f"[e2e] sit_bake: {c}")
    unreal.SystemLibrary.execute_console_command(None, c)
