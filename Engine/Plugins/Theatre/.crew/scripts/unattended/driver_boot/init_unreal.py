# Agent driver boot: on UE_PYTHONPATH only for the agent's unattended runs. -ExecutePythonScript would QUIT the editor when the
# script returns (EditorPythonExecuter), so the driver is started from init_unreal.py instead. Acts only when AGENT_DRIVER_PLAN is set.
import os

if os.environ.get("AGENT_DRIVER_PLAN"):
    _path = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/agent_driver.py"
    with open(_path, "r", encoding="utf-8") as _f:
        exec(compile(_f.read(), _path, "exec"), {"__name__": "agent_driver", "__file__": _path})
