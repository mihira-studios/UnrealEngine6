"""Slice C2 run-sheet check: print a sequence's scene data (sidecar revision, shots, registered takes) and the revision
stamps of this machine's scene / shot uassets, side by side. Read-only.

In the editor console (the sequence's name is MVL_SCOPE's, e.g. sc_02):
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c2_check_scene_data.py" C:/projects/cor/publish/sequences/sc_02
Outside the editor the uasset half is skipped.
"""
from __future__ import annotations

import sys


def main(seq_dir: str) -> None:
    from theatre_py.python.querylib.get_scene_data import get_scene_data

    data = get_scene_data(seq_dir)
    seq = data["sequence"]
    sidecar = data["sidecar"] or {}
    print(f"[c2] {seq}: scene format {data['scene_format']}, writable {data['writable']}, registry "
          f"{data['registry_source']}, sidecar revision {sidecar.get('revision')}, source {sidecar.get('source')}")
    for problem in data["problems"]:
        print(f"[c2]   problem {problem['code']}: {problem['message']}")
    stamps = {}
    try:
        import unreal

        scene = unreal.load_asset(f"/Game/sequences/{seq}/{seq}_master")
        if scene:
            stamps[None] = scene.get_editor_property("source_scene_data_revision")
        for shot in data["shots"]:
            asset = unreal.load_asset(f"/Game/sequences/{seq}/{seq}_{shot['name']}")
            stamps[shot["name"]] = asset.get_editor_property("source_scene_data_revision") if asset else "(no uasset)"
    except ImportError:
        pass
    if stamps:
        print(f"[c2]   scene uasset stamp: {stamps.get(None) or '(none)'}")
    for shot in data["shots"]:
        print(f"[c2]   shot {shot['name']}: id {shot.get('id')}, active camera {shot.get('active_camera')}, "
              f"{len(shot['takes'])} registered take(s), {len(shot['found_on_disk'])} found on disk, "
              f"{len(shot['dismissed'])} dismissed; uasset stamp {stamps.get(shot['name']) or '(none)'}")
        for take in shot["takes"]:
            print(f"[c2]     {take['type']:8} {take['name']!r:24} {take['prim']}  file {take['file']}  "
                  f"active {take['active']}  sections {len(take.get('sections', []))}")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else ".")
