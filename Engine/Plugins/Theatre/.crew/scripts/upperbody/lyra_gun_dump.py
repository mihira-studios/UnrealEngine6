"""READ-ONLY dump of everything Lyra knows about holding its guns, for the Theatre kit guns' grip + foregrip (doc 108, 2026-11-10).

Run ONCE, in the LYRA project's editor (C:/Unreal Projects/LyraStarterGame), Output Log -> Python:
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/lyra_gun_dump.py"
It changes nothing in Lyra. It writes one JSON next to itself (lyra_gun_dump.json); the main agent converts it offline into the
kit items' theatre:hold:grip / theatre:hold:foregrip (with the axis + unit conversion and sanity checks) - no Theatre editor needed.

What it collects (every transform in UE component space, cm, as location + quaternion xyzw + scale):
  per gun (rifle / pistol / shotgun):
    - the skeletal mesh's bones and sockets (Grip, Magazine, Muzzle, root, anything else), and its bounds
    - the static mesh's bounds (to prove SM and SK share a pivot: the kit was exported from the SM)
    - the equipment definitions that spawn it: attach socket + attach transform (Lyra's per-weapon offset on the hand)
    - the stance clips (hip / ADS / idle) at frame 0: hand_r, hand_l, ik_hand_gun, ik_hand_l, ik_hand_r, lowerarm_l/r
  the mannequin: the weapon_r / weapon_l sockets (bone + relative transform)
Anything it cannot find is listed under "missing" with the reason - it never stops halfway.
"""
import json
import os

import unreal

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lyra_gun_dump.json")
GUNS = ("rifle", "pistol", "shotgun")
HAND_BONES = ("root", "hand_r", "hand_l", "weapon_r", "weapon_l", "ik_hand_root", "ik_hand_gun", "ik_hand_r", "ik_hand_l",
              "lowerarm_r", "lowerarm_l")   # weapon_r / weapon_l: UE5 Manny's weapon BONES - Lyra attaches guns there
missing = []


def FULL_POSE(seq):
    """Every bone (fingers included) for the guns' hip / ADS stance clips - the hand bone bases are fixed from them."""
    n = seq.get_name()
    return n.endswith("Idle_Hipfire") or n.endswith("Idle_ADS")


def xf(t):
    """unreal.Transform -> plain dict (cm, quaternion xyzw)."""
    r = t.rotation
    return {"location": [t.translation.x, t.translation.y, t.translation.z],
            "rotation_xyzw": [r.x, r.y, r.z, r.w],
            "scale": [t.scale3d.x, t.scale3d.y, t.scale3d.z]}


def bounds(asset):
    try:
        b = asset.get_bounds()
        return {"origin": [b.origin.x, b.origin.y, b.origin.z], "extent": [b.box_extent.x, b.box_extent.y, b.box_extent.z]}
    except Exception as e:  # noqa: BLE001
        missing.append(f"bounds of {asset.get_path_name()}: {e}")
        return None


def assets_named(substrings, class_name=None):
    """Asset registry search under /Game and the game-feature plugins (ShooterCore etc.)."""
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    out = []
    for data in ar.get_all_assets():
        name = str(data.asset_name)
        cls = str(data.asset_class_path.asset_name) if hasattr(data, "asset_class_path") else str(data.asset_class)
        if class_name and cls != class_name:
            continue
        if all(s.lower() in name.lower() for s in substrings):
            out.append((str(data.package_name), name, cls))
    return out


def ref_pose_bones(skel_mesh):
    out = {}
    try:
        ext = unreal.AnimPoseExtensions
        getter = getattr(ext, "get_reference_pose", None) or getattr(ext, "get_ref_pose")
        pose = getter(skel_mesh.skeleton)
        for bone in unreal.AnimPoseExtensions.get_bone_names(pose):
            out[str(bone)] = xf(unreal.AnimPoseExtensions.get_bone_pose(pose, bone, unreal.AnimPoseSpaces.WORLD))
    except Exception as e:  # noqa: BLE001
        missing.append(f"ref pose of {skel_mesh.get_path_name()}: {e}")
    return out


def sockets(skel_mesh, names=None):
    out = {}
    try:
        count = skel_mesh.num_sockets()
        for i in range(count):
            s = skel_mesh.get_socket_by_index(i)
            n = str(s.socket_name)
            if names and n not in names:
                continue
            out[n] = {"bone": str(s.bone_name),
                      "relative": {"location": [s.relative_location.x, s.relative_location.y, s.relative_location.z],
                                   "rotation_pyr": [s.relative_rotation.pitch, s.relative_rotation.yaw, s.relative_rotation.roll],
                                   "scale": [s.relative_scale.x, s.relative_scale.y, s.relative_scale.z]}}
    except Exception as e:  # noqa: BLE001
        missing.append(f"sockets of {skel_mesh.get_path_name()}: {e}")
    return out


def clip_frame0(seq):
    out = {}
    try:
        opts = unreal.AnimPoseEvaluationOptions()
        pose = unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, 0, opts)
        names = [str(b) for b in unreal.AnimPoseExtensions.get_bone_names(pose)] if FULL_POSE(seq) else list(HAND_BONES)
        for bone in names:
            try:
                out[bone] = xf(unreal.AnimPoseExtensions.get_bone_pose(pose, bone, unreal.AnimPoseSpaces.WORLD))
            except Exception as e:  # noqa: BLE001
                out[bone] = None
                missing.append(f"{seq.get_name()} frame 0 bone {bone}: {e}")
    except Exception as e:  # noqa: BLE001
        missing.append(f"evaluate {seq.get_path_name()}: {e}")
    return out


def all_equipment():
    """Every Blueprint whose default object has ActorsToSpawn (Lyra equipment definitions): socket + attach transform per
    spawned actor. Matched to a gun afterwards by the actor's name (B_Rifle..., B_Pistol...) - a Blueprint default object
    does not carry its mesh components, so the mesh cannot be read here."""
    found = []
    for pkg, name, _ in assets_named([""], "Blueprint"):
        if not any(k in name for k in ("WID_", "ID_", "Equipment", "Weapon")):
            continue
        try:
            bp = unreal.load_asset(pkg)
            cdo = unreal.get_default_object(bp.generated_class())
            spawns = cdo.get_editor_property("actors_to_spawn")
        except Exception:  # noqa: BLE001
            continue
        for s in spawns or []:
            try:
                actor = s.get_editor_property("actor_to_spawn")
                found.append({"definition": pkg,
                              "actor": actor.get_path_name() if actor else None,
                              "attach_socket": str(s.get_editor_property("attach_socket")),
                              "attach_transform": xf(s.get_editor_property("attach_transform"))})
            except Exception as e:  # noqa: BLE001
                missing.append(f"equipment {pkg}: {e}")
    return found


def main():
    dump = {"lyra_project": unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "guns": {}, "mannequin": {}}

    for pkg, name, _ in assets_named(["SK_Mannequin"], "SkeletalMesh") + assets_named(["SKM_Manny"], "SkeletalMesh")             + assets_named(["SKM_Quinn"], "SkeletalMesh"):
        mesh = unreal.load_asset(pkg)
        dump["mannequin"][pkg] = {"skeleton": mesh.skeleton.get_path_name() if mesh.skeleton else None, "sockets": sockets(mesh),
                                  "ref_pose": ref_pose_bones(mesh)}       # EVERY bone (fingers: the hand bases' roll)
    # the sockets that live on the SKELETON asset (UE5 Manny keeps weapon_r there, not on the mesh)
    for pkg, name, _ in assets_named(["Mannequin"], "Skeleton") + assets_named(["Manny"], "Skeleton"):
        try:
            skel = unreal.load_asset(pkg)
            socks = {}
            for s in skel.get_editor_property("sockets") or []:
                socks[str(s.socket_name)] = {"bone": str(s.bone_name),
                    "relative": {"location": [s.relative_location.x, s.relative_location.y, s.relative_location.z],
                                 "rotation_pyr": [s.relative_rotation.pitch, s.relative_rotation.yaw, s.relative_rotation.roll],
                                 "scale": [s.relative_scale.x, s.relative_scale.y, s.relative_scale.z]}}
            dump["mannequin"]["skeleton:" + pkg] = {"sockets": socks}
        except Exception as e:  # noqa: BLE001
            missing.append(f"skeleton sockets {pkg}: {e}")

    for gun in GUNS:
        g = dump["guns"][gun] = {}
        sk = [a for a in assets_named(["SK_" + gun], "SkeletalMesh") if a[1].lower() == "sk_" + gun]             or [a for a in assets_named([gun], "SkeletalMesh") if "/weapons/" in a[0].lower()]
        g["skeletal_mesh_candidates"] = [a[0] for a in assets_named([gun], "SkeletalMesh")]
        sm = [a for a in assets_named(["SM_" + gun], "StaticMesh") if a[1].lower() == "sm_" + gun]
        if sk:
            mesh = unreal.load_asset(sk[0][0])
            g["skeletal_mesh"] = sk[0][0]
            g["bones"] = ref_pose_bones(mesh)
            g["sockets"] = sockets(mesh)
            g["sk_bounds"] = bounds(mesh)
        else:
            missing.append(f"{gun}: no SK_{gun} skeletal mesh found")
        if sm:
            g["static_mesh"] = sm[0][0]
            g["sm_bounds"] = bounds(unreal.load_asset(sm[0][0]))
        else:
            missing.append(f"{gun}: no SM_{gun} static mesh found")
        g["clips"] = {}
        for pkg, name, _ in assets_named(["MM_" + gun, "Idle"], "AnimSequence"):
            g["clips"][name] = {"path": pkg, "frame0": clip_frame0(unreal.load_asset(pkg))}
        if not g["clips"]:
            missing.append(f"{gun}: no MM_{gun}*Idle* clip found")

    dump["equipment"] = all_equipment()
    if not dump["equipment"]:
        missing.append("no equipment definition with ActorsToSpawn found (the attach offsets); ik_hand_gun in the clips still gives the gun-in-hand")
    dump["missing"] = missing
    with open(OUT, "w", encoding="utf-8") as fh:
        json.dump(dump, fh, indent=1)
    unreal.log(f"[lyra_gun_dump] wrote {OUT}: guns {list(dump['guns'])}, {sum(len(g.get('clips', {})) for g in dump['guns'].values())} clips, "
               f"{len(missing)} missing item(s)")
    for m in missing:
        unreal.log_warning(f"[lyra_gun_dump] missing: {m}")


main()
