# Shared helpers for the look-around Route-bake test (lb_*.py), 2026-10-13 (doc 84). Not run on its own.
# Stage: cor sc_02 sh001 (fair game), character paler_1 - via rb_lib. Never bb3 sq01.
import json
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib  # noqa: E402
import rb_lib  # noqa: E402

importlib.reload(rb_lib)
from rb_lib import *  # noqa: E402,F401,F403

CLIPS_JSON = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/Content/Direction/beat_clips.json"
SIGNATURE = [[], ["lookAround"], []]


def listed_clips():
    """The lookAround clips of Content/Direction/beat_clips.json, in order (the first is the default)."""
    with open(CLIPS_JSON, encoding="utf-8") as fh:
        return json.load(fh)["beats"]["lookAround"]["clips"]


def asset_name(path):
    tail = path.rsplit("/", 1)[-1]
    return tail.rsplit(".", 1)[-1] if "." in tail else tail


def expected_clip(variant):
    """What the resolver must pick: the variant (an object path, or a listed clip's asset name), else the first listed."""
    clips = listed_clips()
    if not variant:
        return clips[0]
    if variant.startswith("/"):
        return variant
    hits = [c for c in clips if asset_name(c).lower() == variant.lower()]
    return hits[0] if len(hits) == 1 else None


def the_take():
    """This test's take on paler_1: START -> STOP 400 cm along +X with [lookAround] -> GOAL 300 cm along +Y. Made on first use."""
    view = find_take(SIGNATURE)  # noqa: F405
    if view:
        return view, False
    return make_take([(400.0, 0.0, [dict(kind="lookAround")]), (400.0, 300.0, [])]), True  # noqa: F405


def look_beat(view):
    stop = view["marks"][1]
    return stop, next(b for b in stop["beats"] if b["kind"] == "lookAround")
