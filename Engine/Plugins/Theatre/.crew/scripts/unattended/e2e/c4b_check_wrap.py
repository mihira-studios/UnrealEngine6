# The agent driver execs files without arguments: run c4b_attacker_check.py with trailer_1 as its argument.
import sys
_p = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4b_attacker_check.py"
sys.argv = [_p, "/world/sc_02/chr/trailer_1"]
with open(_p, encoding="utf-8") as _f:
    exec(compile(_f.read(), _p, "exec"), {"__name__": "__main__", "__file__": _p})
