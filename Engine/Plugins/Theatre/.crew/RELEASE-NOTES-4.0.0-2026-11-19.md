# Theatre 4.0.0 — 2026-11-19

Theatre now keeps each sequence's timeline (shots, takes, which take is active) in USD, next to the scene, instead of
in Unreal assets. Also: a new mocap solver that turns a video into a Manny take, sits, falls and weapons in choreoGRAPH,
coloured object tags, and automatic crash reports.

Covers everything since the gen63 build (2026-11-04).

> **Read first: what changes the first time you open a scene with this build**
> - **"This scene was made with an older Theatre. Upgrade it?"** This upgrade moves the scene's timeline into USD. Choose
>   **Upgrade** when you are ready to work on that scene. It's per scene, on your own machine, and backed up to
>   `<sequence>/.theatre_backup/<time>/` first. Nothing is upgraded until you say so.
> - **After upgrading, enter any shot and leave it (or restart Theatre) before editing.** Until then the timeline still
>   shows the old data and refuses to save. Nothing is lost.
> - **If "older Theatre data differs" shows right after an upgrade, click "Import from older Theatre".** It adds nothing,
>   and the notice won't come back.
> - **An upgraded scene opens read-only in older Theatre builds.** Don't hand an upgraded scene to someone still on 3.x.
> - **This build and theatre_py ship together.** This build refuses an older theatre_py, and an older build refuses this
>   theatre_py.

## What's new

### Scenes: the timeline lives in USD (scene format 3)
- Each sequence gets a `<sequence>_theatre.usda` next to `<sequence>_scene.usda`. It holds the shot list, frame ranges,
  every take and which one is active. New sequences start with one.
- Every take click, take delete and active-take switch saves to that file first. The old Unreal asset is still updated
  after it, as a safety copy. Saving adds roughly 30 ms per click.
- **Shot edits on upgraded scenes**: add, delete, rename, duplicate, move earlier / later and resize all save to USD.
  **Apply** saves everything at once or nothing; **Discard** throws the edit away. A duplicated shot gets its own copies
  of the takes. Two shots whose names would be stored the same (`sh003-1` and `sh003_1`) are refused.
- **Found on disk**: take files in a shot's folder that the timeline doesn't list show in the take **+** menu, and can be
  added.
- **Missing timeline file**: if `<sequence>_theatre.usda` is gone, Theatre says so and offers **Rebuild**, and timeline
  saves are refused until then. Console: `Theatre.SceneData.Import`.
- **Agent camera moves (Niepce) and Python-registered camera takes show on the timeline straight away.**
- Upgrade from the console: `Theatre.Scene.Upgrade [path]`. Undo an upgrade for one scene:
  `.crew/scripts/c1_undo_format3_upgrade.py <sequence folder> --apply`.

### Mocap
- **Solve Mocap** (timeline, with a shot open): turn a video of one or two performers into an animation take on Manny.
  Trim the clip, solve it, then pick which character gets each performer in **Review**. MetaHumans aren't supported yet.

### choreoGRAPH
- **Sitting** (`sitOn`): **Pick the seat** on the sit beat, then click the seat. The character walks up, sits, and stays
  seated to the end of the take. Only allowed as the last beat of the last mark.
- **Falls**: a character can stop on its last mark and go limp (ragdoll), staying down. **Already down**: a character can
  start the shot already on the ground.
- **Standing takes**: a character with a single mark can be recorded in place (idle, turn, look around, fall, takedown)
  with no route.
- **Vault then drop**: a vault over a railing with a long drop behind it now plays the vault, then falls to the ground
  below, instead of walking onto the railing.
- **Weapons**: pistol, rifle and shotgun in the blockout kit; a character can hold one (the prop tab's **Weapon** pill).
  The new **Arms** row on a character's tab sets stances (hip, aim down sights) and actions, timed from a mark.
- **Face offset** on a prop's mark: yaw, pitch and roll on top of its facing (e.g. a car parked at an angle).
  Console: `Theatre.Blocking.FaceOffset <prop> <mark> <yaw> <pitch> <roll>|off`.

### Tags and render
- **Coloured object tags** come from one palette (`Content/Resources/ColourTagPalette.json`), used by the editor and the
  render's object-ID passes alike.

### Crash reports
- A Theatre crash is now sent through Unreal's crash reporter and emailed to the team: machine, user, error, the last
  Theatre command, the Python and native stacks, and the last 40 log lines. Python crashes are included. (Needs the
  intake set up once: `Tools/CrashIntake/README.md`.)

## Fixes
- **Clicking a character in the viewport selects the whole character**, not a part inside it, so dragging it no longer
  writes a stray transform into the shot. Its outline shows again.
- **Characters stand on the ground you see** on high-detail (Nanite) terrain. Before, they floated over dips and sank into
  rises.
- **Undoing, cancelling or not moving a drag writes nothing.** Before, it could re-write the prop's transform into the
  shot.
- **New shots**: `Theatre.Shot.Create <name> <frames>` makes exactly what the New Shot dialog makes. Add Shot bug fixed.
- **Animation take length** is read from the take file by one rule everywhere.
- Scene Editor: **Save Scene** is disabled there.

## Known issues
- **Don't run `Theatre.RebuildSceneClips` or `RepairShotCameras` on an upgraded scene.** They can bring back a deleted
  shot. (4.0.1 refuses them.)
- **Split shot is not available on upgraded scenes.**
- **Cameras brought in with `import_camera_take` don't show on an upgraded scene's timeline.** (Fix in 4.0.1.)
- The "older Theatre data differs" notice right after an upgrade (see Read first). (Fix in 4.0.1.)
- A character's **carry** stance is held back until it looks right: both hands are pulled onto the weapon. Takes that
  already use it still play.
