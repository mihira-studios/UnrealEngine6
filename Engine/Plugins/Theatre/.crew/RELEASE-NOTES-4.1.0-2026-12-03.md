# Theatre 4.1.0 — 2026-12-03

SetDesg can now dress a set ("build my set for this scene" in chat): it proposes props as ghost stand-ins, you Accept
them in one step, and they are added to the project's catalog. Also: Generate It to build missing catalog assets, the
asset library now reads the warehouse catalog, "Loosen" for groups in choreoGRAPH, show sync (read-only scenes you
don't hold), and a save prompt on quit.

Covers everything since the 4.0.0 build (2026-11-19), including the fixes listed for 4.0.1. The splash screen shows
4.1.0.

**How to read the labels:** **Tested** = tested in Theatre by the lead or on the lead's test runs. **Preview** = built,
not yet tested in Theatre.

> **Read first: what changes the first time you use this build**
> - **Start Theatre from the launcher.** Placing a catalog asset and Generate It's Approve need `PROJECTS_ROOT_DIR`, which
>   the launcher sets. Theatre no longer assumes `T:`. If the variable is missing, those actions stop and name it.
> - **Dropping an asset no longer saves master.** Your drop stays in memory until you save (Ctrl+S) or autosave runs.
>   Characters are the exception: they still save master (see Known issues).
> - **Quitting with unsaved stage edits now asks first** (tested): **Save and Close**, **Close Without Saving** or **Cancel**.
>   Before, a quit between autosaves lost those edits without asking.
> - **Ctrl+Shift+S and Ctrl+Alt+Shift+S do nothing in Theatre.exe.** These Unreal "Save All" shortcuts could write
>   generated meshes into the show's Content. Ctrl+Z / Ctrl+Y work as before.
> - **Asset library tiles can be greyed out.** **Not generated** means the asset is in the catalog but nobody has made it
>   yet. Click it for Generate It. **Local only** means it is only on your machine; publish it before you place it.
> - **Show sync is on: a scene you haven't checked out opens read-only.** A badge on the viewport says who
>   holds it. Saves and take switches are refused, and a notice says why. Check the scene out in the launcher to edit it.
> - **Character takes with a weapon stance read BAKE CODE CHANGED** until you record them again. They still play.
> - **This build ships with theatre_py.** Each refuses to run with the other's older version.

## What's new

### Set dressing with SetDesg — Tested (Accept and catalog registration)
- **Start from the chat (Preview, field-tested in this release):** in Set Design, ask SetDesg to "build my set for
  this scene". SetDesg runs the research step (the scene's script context, the catalog and cited web sources; a few
  minutes) and Theatre shows the prop list in a notification with **Dress it** / **Cancel**. Only **Dress it** opens
  the proposal (the same as `Theatre.Dressing.Seed`, at the same spot in front of the camera); the agent never does.
  The list is saved under `Saved/TheatreDressing/`. Works from the docked and the viewport chat. This is the research
  step's first live use: if it fails, the chat shows its reason. Once a proposal is open, chat in Set Design goes to
  SetDesg, which can rearrange it (it never accepts).
- The console still works: `Theatre.Dressing.Seed <research json>`.
- In Set Design, SetDesg's dressing proposal shows up as **ghost stand-ins**: tinted and outlined, with the name on
  hover. Nothing goes into the scene until you Accept.
- **The dressing panel** has one row per item: name, size (w x d x h cm), why it was chosen, and status. Hover a row to
  highlight its ghost, or hover a ghost to highlight its row. Use **Accept** or **Reject**.
- **Accept** places every item in master in **one undo step** (one Ctrl+Z removes them all). It doesn't save. If any
  item fails, nothing is placed.
- After Accept, the items are **added to the project's catalog** in the background, and existing catalog assets are
  reused. If the catalog can't be reached, **Retry**. A refused item says why, and the rest are still added. **Close**
  hides the panel when you're done.
- Tested by the lead on beta (hem sc14, 2026-12-03): 11 stand-ins. Accept made 11 placements in one undo step in 1.27 s.
  Catalog registration covered 10 items: all reused, none new, none refused.
- Console: `Theatre.Dressing.Seed <research json> [x y z] [yaw]`, `Theatre.Dressing.Accept | Reject | Retry | Close |
  Refresh`, `Theatre.Dressing.Dump`.
- **Preview:** props the script names show their Generate It state in the panel, with an **Open** button. Props that are
  already approved are placed as the published asset, not as a stand-in.

### Generate It — Tested (build queue and Approve)
- **Generate It** builds a catalog asset that doesn't exist yet: a prop, environment, piece of foliage or vehicle.
  SetDesg builds it from blockout kit pieces. Open it from a **Not generated** tile in the asset library, or from the
  dressing panel.
- **One "Generate It" tab** holds a tab per asset and a shared preview viewport (Lit / Unlit / Wireframe). Each try is a
  version (v1, v2, ...). Use **Generate version vN**, **Stop**, **Discard all** or **Approve**. You can add reference images.
- **Builds run one at a time in a queue, and keep running when you close the tab.** When a build finishes, its tab
  opens, but only once you stop typing or dragging.
- **Approve is final.** It publishes the asset to your project folder, then to the studio drive. In the open sequence,
  stand-ins with that code are then swapped for the published asset, as one undo step.
- Proposing set dressing queues a first version for each script prop that has a catalog category.
- If you ask SetDesg a question in Generate It, the answer is shown and no version is made.

### Asset library and the warehouse — Tested (warehouse)
- The warehouse is live on dev, beta and prod with the same features (2026-12-02), and the lead tested a prod sign-in.
  Theatre, the launcher and the agents now get catalog data only from the warehouse. The old Imaginarium links are gone.
- **Preview:** the library opens straight away with the last catalog it loaded and refreshes in the background. If the
  refresh fails, you'll see "showing cached list". Thumbnails load as you scroll and are cached on your machine. There's
  a category filter, and categories that don't fit on the row go under "+ N".

### Scenes and shots
- **Shots from the script** (tested): if you enter Shot Design on a scene with no shots, and you launched it from the launcher,
  Theatre asks "The script has N shots for this scene (about S s). Create them?" Yes creates them all at once, in script
  order. Console: `Theatre.Shots.CreateFromCatalog`.
- **Preview: import a previz pack** from the DCC previz add-on: `Theatre.Previz.List`, `Theatre.Previz.Import <pack>`. This works in
  Shot Design on a scene that has no shots yet. It publishes the pack's environment and props, makes its shots, then
  places the environment, props and cameras (one camera take per shot). It saves master and can't be undone. Animated
  props, vehicles and characters are skipped and listed.
- **Preview: previz versions.** Publishing a previz assembly again makes a new version instead of overwriting the old one. When a
  scene is opened, Theatre says "<asset> vN is available" and offers **Update all** (one undo step) or **Not now**. A
  version that is missing on your machine raises an alarm. Scenes with older placements are offered **Upgrade**, after a
  backup. Console: `Theatre.Previz.Check`, `.Update`, `.Upgrade`.

### Show sync — Tested (locks)
- Show sync is **on for every launch from the launcher**. Its store is `<site root>/.theatre-store` unless the site
  configures one (or sets it `off`). A scene you don't hold on this
  machine opens read-only. A badge shows who holds it ("Checked out by you" when it's yours). If an admin breaks your
  lock, a banner tells you, and your later saves won't be published. When you close a scene you hold, Theatre asks you
  to save first, because unsaved work isn't uploaded. Console: `Theatre.Sync.Status`, `Theatre.Sync.Prepare`.

### choreoGRAPH — Tested (Loosen); the rest preview
- **Loosen** (Cast view, with 2 or more characters together) breaks up the "marching band". It gives followers a small
  pace change and staggered starts, and never changes the leader. **more** / **less** / **clear** adjust it. Each press
  is one Ctrl+Z.
  - Loosen switches the sync to "stops".
  - **Show all** lists the whole cast again.
  - A character tab gets a **Pace %** field and a "leaves +x s" field on its START and STOP cards.
  - Console: `Theatre.Blocking.Group.Loosen [more|less|clear]`, `.Group.ShowAll 0|1`,
    `Theatre.Blocking.Loose.Pace <name> <percent|off>`, `.Loose.Delay <name> <mark> <seconds|off>`.
- **Weapon stances hold to the edges of the take.** A stance that starts at the shot start, or runs to the end of the
  take, no longer blends back to a plain walk in the first and last quarter second.
- The choreoGRAPH agent can now plan a Loosen as a proposal.

### Agent chat
- **Preview:** the sign-in token is fetched in the background, so the first message of the hour no longer freezes the
  editor. If there's no token, the message is sent anyway and the chat says so.

## Fixes
- **Fixes listed for 4.0.1** (preview):
  - `Theatre.RebuildSceneClips` and `Theatre.RepairShotCameras` now refuse to run on an upgraded scene.
  - Cameras brought in with `import_camera_take` show on the timeline.
  - The "older Theatre data differs" notice no longer appears right after an upgrade.
  - Unnamed takes no longer show as "None".
- **Animation takes with a time offset activate again.** The offset is ignored for now, with a log line. Before, the
  take failed to activate.
- (tested) **A drop followed by Ctrl+Z and quit no longer leaves an orphan prim at the origin** in master (not for characters).
- (tested) **Generated meshes no longer become unsaved /Game packages** that Save All could write into the show's Content.
- (tested) **The USD Stage editor's save prompt** no longer lists Theatre's own session layer (outliner visibility, previews).
  This applies only in UnrealEditor, and the USDStageEditor module has to be rebuilt.
- **Read-only scenes:** opening one no longer writes the sky gradient image into the scene folder, and every take type
  refuses to switch takes.
- **choreoGRAPH:** if you restore a remembered group when entering choreoGRAPH, cameras and unticked characters keep
  their own mark handles. A "Walk on" last mark now says "(won't record yet)".
- Fixed a crash on quit caused by the Generate It preview viewport.

## Known issues / not in this build
- **Autosave can save master after an Accept.** Once the USD autosave countdown has fired, Ctrl+Z then quitting doesn't
  protect master.
- **Builds queued by a dressing proposal fail** with "No response from the agent service" when the agents host isn't
  running. The next build of that asset becomes v2.
- **Characters dropped in Shot Design still save master**, so Ctrl+Z then quitting can leave the character in the file.
- **The docked agent chat panel drops the agent's question cards.** Use the viewport chat or the choreoGRAPH chat.
- **The catalog tools don't check project membership yet.** This is a priority for the next version.
- **Not in this build:**
  - AI Genesis in Generate It. The code is there, but the agents host Theatre launches has no AI Genesis address, so
    asking for an AI mesh answers "not connected".
  - Library thumbnails made at Approve.
  - A way to answer Generate It's questions in the tab.
- Carried over from 4.0.0:
  - Split shot isn't available on upgraded scenes.
  - The **carry** stance is still held back.
  - A "Walk on" last mark can't be recorded.

## Ships together
- **Theatre (this build) and theatre_py** must be updated together: Theatre build 4 (4.1.0) pairs only with a theatre_py
  that accepts build 4. A 4.0.x theatre_py refuses this build, and this theatre_py refuses a 4.0.x build.
- **theatre-agents** (the agents host): SetDesg's dressing mode, Generate It mode and the warehouse catalog source.
- **mvl_launcher 2.2.0 or later** sets the project, the sequence, your identity and the warehouse address for Theatre,
  and runs show sync. Launcher 2.1.6 and older don't set these, so the asset library, shots from the script, catalog
  registration and show sync don't work with them. The launcher updates itself before this build installs.
- **The warehouse** is a service that is already deployed, so nothing needs installing on artist machines.
- **UnrealEditor users only:** rebuild the USDStageEditor module to get the save-prompt fix.
