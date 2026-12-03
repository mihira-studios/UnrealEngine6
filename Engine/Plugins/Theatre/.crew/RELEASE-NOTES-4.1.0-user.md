# Theatre 4.1.0

**Before you start**
- Launch Theatre from the launcher. It updates itself first (to 2.2.0) and sets up your project, sign-in and the
  catalog. Theatre started any other way can't place catalog assets or use show sync.
- Scenes you haven't checked out open **read-only**. A badge shows who holds the scene. Check it out in the launcher to
  edit it.
- Dropping an asset no longer saves the scene straight away. Save with Ctrl+S, or wait for autosave. Characters still save
  on drop.
- Quitting with unsaved changes now asks: **Save and Close**, **Close Without Saving** or **Cancel**.
- Characters holding a weapon may show **BAKE CODE CHANGED**. They still play. Record them again to clear it.

**New**
- **Set dressing:** in Set Design, ask SetDesg in chat to **"build my set for this scene"**. It researches the scene (a
  few minutes) and shows its prop list in a notification. **Dress it** shows the props as ghost stand-ins; **Cancel**
  drops the list. Review them in the dressing panel (you can ask SetDesg in chat to rearrange them), then **Accept** to
  place them all as one undo step, or **Reject**. Accepted props are added to the project catalog. New this release:
  expect rough edges, and tell us what the list gets wrong.
- **Generate It:** greyed-out **Not generated** tiles in the asset library can be built from blockout pieces. Each try is
  a version. **Approve** publishes the asset and swaps it in wherever its stand-ins are. Builds keep running when you
  close the tab.
- **Asset library:** now reads the studio catalog. Tiles marked **Local only** are only on your machine. Publish them
  before you place them.
- **Shots from the script:** open Shot Design on a scene with no shots, and Theatre offers to create the script's shots
  in one go.
- **choreoGRAPH Loosen:** with two or more characters together, **Loosen** gives the followers slightly different paces
  and start times, so they stop moving in lockstep. Use **more**, **less** or **clear**. Each press is one undo step.
- **Weapon stances** now hold all the way to the start and end of the take.

**Fixed**
- Undoing a drop and then quitting no longer leaves a stray prim at the origin.
- Unreal's "Save All" can no longer write generated meshes into the show's files.
- Animation takes with a time offset activate again.
- Fixed a crash on quit.

**Known issues**
- Once autosave has run, undoing an Accept and then quitting can still leave the props in the scene. Save or undo
  before autosave.
- The docked chat panel doesn't show the agent's questions. Use the viewport chat or the choreoGRAPH chat.
- AI-generated meshes in Generate It aren't available yet.
