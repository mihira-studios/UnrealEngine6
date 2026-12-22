# Step 6 of 6 - remove the temporary staged Lyra copy and the drift scratch (doc 108 stream A). Run LAST, once steps 3-5 are happy.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_06_cleanup_stage.py"
#   Option:  force   = skip the two safety refusals below (you accept dangling references / an unrun drift check)
#
# Deletes ONLY: the 88 assets lyra_01 staged (listed by name, not "everything under Characters/Heroes/Mannequin") and everything in
# /Game/TheatreLyraDrift/. Never touches TheatreLocomotion, the Lyra project, or any other /Game content.
# Refuses (unless `force`) when (a) any retargeted result in .../Animations/Lyra/ still depends on a /Game package - deleting the
# staged copy would leave a dangling reference - or the dependency query is unavailable, or (b) lyra_04 never wrote its result file.
# After the delete it reloads a few results from disk to prove they stand on their own. Re-running after a clean state is a no-op PASS.
import os
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402

importlib.reload(L)
import unreal  # noqa: E402

DRIFT_JSON = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_drift_result.json"


def staged_object_paths():
    out = []
    for rel, _src in L.stage_files():
        pkg = "/Game/" + rel[: -len(".uasset")]
        out.append("%s.%s" % (pkg, pkg.rsplit("/", 1)[-1]))
    return out


def main(run):
    force = "force" in L.flags()
    staged = [p for p in staged_object_paths() if L.exists(p)]
    scratch = unreal.EditorAssetLibrary.list_assets(L.DRIFT_SCRATCH, recursive=True, include_folder=False) if \
        unreal.EditorAssetLibrary.does_directory_exist(L.DRIFT_SCRATCH) else []
    if not staged and not scratch:
        run.log("nothing staged, no scratch - already clean")
        return

    if not os.path.exists(DRIFT_JSON):
        (run.warn if force else run.fail)("lyra_04 never wrote %s - run the drift check before removing its inputs (or use `force`)" % DRIFT_JSON)
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    leaks = {}
    try:
        opts = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True,
                                                     include_searchable_names=False, include_soft_management_references=False,
                                                     include_hard_management_references=False)
        for p in unreal.EditorAssetLibrary.list_assets(L.DEST, recursive=True, include_folder=False):
            pkg = str(p).split(".")[0]
            for dep in ar.get_dependencies(unreal.Name(pkg), opts) or []:
                if str(dep).startswith("/Game/") and not str(dep).startswith(L.DRIFT_SCRATCH):
                    leaks.setdefault(pkg.rsplit("/", 1)[-1], []).append(str(dep))
    except Exception as exc:  # noqa: BLE001
        (run.warn if force else run.fail)("cannot query asset dependencies from Python (%s) - cannot prove the results are free of /Game references" % exc)
    for k, v in sorted(leaks.items()):
        (run.warn if force else run.fail)("%s depends on %s" % (k, v))
    if run.fails:
        return

    # scratch first (it references the staged skeleton), then the staged files
    n_deleted = 0
    for p in scratch:
        if unreal.EditorAssetLibrary.delete_asset(str(p)):
            n_deleted += 1
        else:
            run.warn("could not delete scratch asset " + str(p))
    for p in staged:
        if unreal.EditorAssetLibrary.delete_asset(p):
            n_deleted += 1
        else:
            run.fail("could not delete " + p + " (still referenced? open in an editor tab?)")
    run.log("deleted %d asset(s)" % n_deleted)

    # empty folders (delete_directory refuses non-empty ones' contents only if referenced; these are empty by now)
    for folder in (L.DRIFT_SCRATCH, L.LYRA_MANNEQUIN + "/Animations/AimOffsets", L.LYRA_MANNEQUIN + "/Animations/Locomotion/Rifle",
                   L.LYRA_MANNEQUIN + "/Animations/Locomotion", L.LYRA_MANNEQUIN + "/Animations/Actions", L.LYRA_MANNEQUIN + "/Animations",
                   L.LYRA_MANNEQUIN + "/Meshes", L.LYRA_MANNEQUIN + "/Rig", L.LYRA_MANNEQUIN, "/Game/Characters/Heroes", "/Game/Characters"):
        if unreal.EditorAssetLibrary.does_directory_exist(folder) and not unreal.EditorAssetLibrary.list_assets(folder, recursive=True, include_folder=False):
            unreal.EditorAssetLibrary.delete_directory(folder)

    content = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()).replace("\\", "/").rstrip("/")
    left = [rel for rel, _src in L.stage_files() if os.path.exists(content + "/" + rel)]
    if left:
        run.fail("%d staged file(s) still on disk, e.g. %s/%s - close any editor tab showing them and re-run" % (len(left), content, left[0]))
        return

    # the results must stand alone
    unreal.EditorAssetLibrary.save_directory(L.DEST, only_if_is_dirty=True, recursive=True)
    for n in ("AO_MM_Rifle_Idle_Hipfire", "MM_Rifle_Fire", "MM_Rifle_Idle_Hipfire"):
        if L.load(L.dest_object(n)) is None:
            run.fail("result %s no longer loads after the cleanup" % n)
    ao = L.load(L.dest_object("AO_MM_Rifle_Idle_Hipfire"))
    if ao is not None:
        try:
            nulls = [s for s in ao.get_editor_property("sample_data") if s.get_editor_property("animation") is None]
            if nulls:
                run.fail("AO_MM_Rifle_Idle_Hipfire has %d sample(s) whose animation no longer resolves" % len(nulls))
        except Exception as exc:  # noqa: BLE001
            run.warn("could not read the aim offset's samples to re-check them (%s)" % exc)
    run.log("staged Lyra copy and drift scratch removed; results in %s stand alone" % L.DEST)


L.guarded("lyra_06_cleanup_stage", main)
