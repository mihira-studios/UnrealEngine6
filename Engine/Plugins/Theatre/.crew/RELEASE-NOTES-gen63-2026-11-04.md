# Theatre — gen63 build — 2026-11-04

choreoGRAPH now drives vehicles and cameras: cars and bikes follow their marks over the terrain, follow one another as a convoy, bikes
lean into turns, and a camera can ride along behind a vehicle without going through the ground. Characters stop more naturally, and
scenes made with older Theatre builds are upgraded in place, with a backup.

> **Read first: what changes the first time you open a scene with this build**
> - **"This scene was made with an older Theatre. Upgrade it?"** Choose **Upgrade**. A backup is written to
>   `<sequence>/.theatre_backup/<time>/` first, and the upgrade checks every shot before and after; nothing should move.
>   If a prop that has recorded animation can't be upgraded safely, it's left as it is and named in a warning: re-record
>   its take (choreoGRAPH **Record**) and it's upgraded then.
> - **Every character take shows SOLVER CHANGED** (new stopping speeds, below), and **every camera take shows BAKE CODE
>   CHANGED** (ground clearance, below). They still play exactly as before. **Play** shows the new result; **Record** keeps it.
>   Re-record when you next work on the shot — you don't have to do it all at once.

## What's new

### Vehicles and props in choreoGRAPH
- **Props and cameras with choreoGRAPH takes are in the cast automatically** when you open choreoGRAPH, after the characters.
  **+ Add** lists them too.
- **Follow Ground** (opt-in, per prop): a vehicle pitches and rolls with the terrain under its footprint. Works with both
  **Fixed** and **Face Travel** orientation.
- **Face Travel** points the prop's front along its path. The front is the asset's forward axis as modelled in Maya (+Z in
  Maya's Y-up, which is Theatre's forward). An asset modelled facing another way will drive sideways: fix it in the asset.
- **Bank into turns** (opt-in, per prop, for bikes): the vehicle leans into a turn by how hard it's turning, up to 45°, and
  leans about its tyre contact line. Toggle on the prop's take row. Off by default; with it off nothing changes.
- **Convoy (Follows)**: on a prop's take row, **Follows** makes it follow another cast prop, at a spacing in cm or a delay
  in seconds (new follows start 1200 cm back), with an optional offset to the right. A follower has no marks of its own.
- **Props in hand**: a prop can be held by a character's hand (rifles etc.) and moves with the recorded character.

### Cameras
- **Follow camera**: on a camera's take row, **Follows** puts the camera on a vehicle (a new follow starts 800 cm behind,
  250 cm up). **Capture offset** keeps wherever you've placed the camera relative to the vehicle at the current frame. Optional
  lag (seconds) and pitch/roll with the vehicle.
- **Ground clearance (on by default)**: every choreoGRAPH camera move stays at least 50 cm above the ground, lifting smoothly
  where its path would go under a dune; the aim is kept on its target. Change or turn off per camera on the take row.
- **New cameras are saved into the sequence's master** when you add them.
- **Camera bodies** show in Set Design and inside a shot, and are hidden in Shot Design's scene view (this was broken by
  Monday's lighting merge).

### Characters
- **More natural stops.** Walk, run and sprint stopping speeds were re-measured (walk 800, run and sprint 1660 cm/s²). The old
  walk value made characters take ~1.4 s and slide to stop; it's now ~0.3 s. This is why character takes show SOLVER CHANGED.
- **Walking around someone** (start before the shot, turn on arrival) plans and records the same way.

### Scenes and transforms
- **One transform layout for everything you place**: position / rotation / scale. Newly added assets get a default rotation
  and scale in the master, and dragging a prop in the viewport writes the same layout instead of a matrix. (Cameras, lights and
  basic shapes keep their existing layout.) This is what the "Upgrade it?" prompt converts in older scenes.
- Upgrade any time from the console: `Theatre.Scene.Upgrade`.

## Fixes
- **Playback no longer stutters or freezes** on shots with the new sky / lighting setup (the sky was being rebuilt on every
  frame of playback).
- **Playback keeps real time on heavy shots:** when a frame takes too long, playback skips ahead instead of trying to catch up
  every missed frame (which could freeze the editor). Camera and VCam recordings are unaffected (they sample what is on screen); a waypoint recording still steps through every frame.

## Known issues
- **Choose a sensible convoy offset.** A follower offset to the side by more than the leader's turning radius loops on the inside
  of tight turns; Record now warns you where ("... turns tighter than that ... path loops there").
- No articulated vehicles (wheels, suspension): vehicles are rigid.
- A taken-down character that folds up can briefly disappear at the edge of the screen (bounds), playback only.

## Console (optional; everything above is on the take row)
`Theatre.Blocking.Follow.Set <follower> <leader> <spacing|delay> <value> [right_cm]`, `Theatre.Blocking.Follow.Clear <follower>`,
`Theatre.Blocking.CamFollow.Set <camera> <vehicle> [lag_s] [pitchroll 0|1]`, `Theatre.Blocking.CamFollow.Capture <camera>`,
`Theatre.Blocking.CamFollow.Clear <camera>`, `Theatre.Blocking.CamClearance <camera> <cm|off>`,
`Theatre.Blocking.Bank <prop> <strength|off>`, `Theatre.Scene.Upgrade [stage path]`.

---
<!-- Internal, remove before sending: PENDING in this build (agents running 2026-11-04 evening) - convoy loop warning (then delete
the first known issue's last sentence), upgrade offer when a SHOT is opened directly (today: offered when the scene is opened),
preview of an old-layout prop matching its record. Ship plugin + theatre_py together (bake code keys + scene format must match).
Trial CVars Theatre.GaitTrial.* removed after the lead's commit - uncommitted. -->
