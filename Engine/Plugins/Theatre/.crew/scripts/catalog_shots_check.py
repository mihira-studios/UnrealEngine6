# Doc 136 section 5, live check helper (2026-11-26): what the OPEN scene's USD holds for its shots after "create the
# scene's shots from the script" - per shot in playlist order: frames (start..end, count), Theatre's permanent shot id
# and the catalog uuid (theatre:shot:catalogId) in its sidecar record. Read-only.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/catalog_shots_check.py"
import base64, json, os  # noqa: E401

import unreal
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_actors_of_class(unreal.UsdStageActor)
stage = actors[0].get_editor_property("root_layer").file_path if actors else ""
print("MVL_SEQUENCE_ID=%s  MVL_SCOPE=%s  stage=%s" % (os.environ.get("MVL_SEQUENCE_ID"), os.environ.get("MVL_SCOPE"), stage))
if stage:
    from theatre_py.python.utils import scene_data  # THEATRE_PY_API is on sys.path once theatre_dispatch is imported

    data = call("querylib.get_scene_data", stage_path=stage)
    records = (scene_data.read_sidecar(data["sequence_dir"]) or {}).get("shots", {})
    print("sequence %s: scene format %s, registry %s, writable %s" % (
        data["sequence"], data["scene_format"], data["registry_source"], data["writable"]))
    for shot in data["shots"]:
        rec = records.get(shot["name"]) or {}
        start, end = shot.get("shot_start_frame"), shot.get("shot_end_frame")
        count = end - start + 1 if start is not None and end is not None else None   # both ends included (timeline)
        print("  %-8s frames %s..%s = %s frames  shot id %s  catalogId %s" % (
            shot["name"], start, end, count, rec.get("id"), rec.get("catalog_shot_id", "-")))
    print("%d shot(s); problems: %s" % (len(data["shots"]), sorted({p["code"] for p in data.get("problems", [])})))
