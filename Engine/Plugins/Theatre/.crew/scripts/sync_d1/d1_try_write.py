"""Slice D1 run sheet, IN THE EDITOR: what theatre_py's write guard says about the scratch copy.

    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_try_write.py"

Prints sync_access's answer and the editor sequence C++ reported, then sends ONE write call through the AGENT entry
(theatre_dispatch_agent, what /exec and MCP use): stagelib.save_root_layer on the copy's scene root. On a read-only
copy it must come back "THEATRE_REFUSED: ... SequenceReadOnlyError ... READ-ONLY ...", having written nothing.
It refuses to send the write when the copy reads WRITABLE (saving the scene root from scene view is never wanted).
"""
import base64
import json

import unreal

from theatre_py.python.utils import sync_access, sync_lock

SCENE = "C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda"

access = sync_access.sequence_access(SCENE)
unreal.log(f"[d1] identity: {sync_lock.current_identity()}")
unreal.log(f"[d1] editor sequence (from C++): {sync_access.editor_sequence()}")
unreal.log(f"[d1] access: {access.to_dict() if access else None}")
if access is None or access.writable:
    unreal.log_warning("[d1] the copy reads WRITABLE here: not sending the write probe.")
else:
    from scripts import theatre_dispatch  # noqa: E402 - the module the editor imported at start-up

    payload = base64.b64encode(json.dumps({"cmd": "stagelib.save_root_layer", "args": [SCENE]}).encode()).decode()
    result = theatre_dispatch.theatre_dispatch_agent(payload)
    unreal.log(f"[d1] agent write probe -> {result}")
    unreal.log(f"[d1] REFUSED as expected: {result.startswith(theatre_dispatch.REFUSED_PREFIX) and 'READ-ONLY' in result}")
