"""Turn theatre_py's versioned previz layout on / off IN THIS EDITOR SESSION ONLY (no file is changed; a restart is off).

Usage, in the editor console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/d2_previz_switch.py" on|off
For run sheet RUNSHEET-2026-11-20-previz.md. The shipped switch, stagelib/_wrapper_layers.PREVIZ_VERSIONED_LAYOUT_ON,
stays False in the file.
"""
import sys

import unreal

from theatre_py.python.stagelib import _wrapper_layers as wl
from theatre_py.python.utils import scene_format

want = (sys.argv[1:] or ["on"])[0].lower() == "on"
wl.PREVIZ_VERSIONED_LAYOUT_ON = want
unreal.log(f"d2_previz_switch: PREVIZ_VERSIONED_LAYOUT_ON={want} (session only); scene format "
           f"{scene_format.SCENE_FORMAT_VERSION}; layout enabled = {wl.previz_versioned_layout_enabled()}")
