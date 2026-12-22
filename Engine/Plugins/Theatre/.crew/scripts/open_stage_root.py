"""Open any USD file as the stage actor's root (for test scratch copies outside the launch context).

Theatre's own Open (FTheatreEditorModule::OpenFile) only opens {RootPath}/{MVL_PROJECT}/publish/sequences/{MVL_SCOPE},
and Theatre.exe has no USD Stage editor, so a scratch copy such as C:/scratch/a0/sc_02 cannot be opened from the UI.

Usage, in the editor console:
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/a0/sc_02/sc_02_scene.usda

This calls AUsdStageActor::SetRootLayer directly - the same thing the USD Stage editor's File > Open does - so it skips
FTheatreOpenUsdStage's extras (stale-shot-sublayer strip, set_edit_target, default light rig). The scene-format guard
does not depend on them: TheatreSceneFormat hooks every stage actor's OnStageChanged.
"""
import os
import sys

import unreal


def main(argv):
    if len(argv) < 2:
        unreal.log_error("open_stage_root: usage: py \"<this script>\" <path to .usda>")
        return
    path = argv[1].replace("\\", "/")
    if not os.path.isfile(path):
        unreal.log_error(f"open_stage_root: no such file {path}")
        return
    # get_all_level_actors misses an RF_Transient stage actor; get_all_actors_of_class does not.
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    actors = list(unreal.GameplayStatics.get_all_actors_of_class(world, unreal.UsdStageActor))
    if not actors:
        unreal.log_error("open_stage_root: no USD stage actor in the level (open any scene the normal way first)")
        return
    if len(actors) > 1:
        unreal.log_warning(f"open_stage_root: {len(actors)} stage actors; using {actors[0].get_name()}")
    actors[0].set_root_layer(path)
    unreal.log(f"open_stage_root: {actors[0].get_name()} root = {path}")


main(sys.argv)
