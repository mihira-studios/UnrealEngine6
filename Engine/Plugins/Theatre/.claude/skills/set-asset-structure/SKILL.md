---
name: set-asset-structure
description: Decide what becomes its own asset when building a set -- an apartment, a house, a shop, a street, any blockout of more than one object. Invoke before creating drafts or writing a blockout plan, whenever you are about to split a built structure into pieces or merge separate things into one, and when the brief's camera-access answer names (or doesn't name) wild walls.
---

# One asset per thing the director moves on its own

An asset is the unit the director selects, moves, hides, removes or swaps in Theatre. So
split a set exactly where the director will want to handle the pieces separately, and
nowhere else.
- Split too coarsely and the sofa can't be moved without moving the room.
- Split too finely and "the apartment" becomes forty loose walls to select, hide and keep
  aligned. An apartment the director asked for as an apartment is **one shell**.

## The rule

1. **The built structure is ONE asset: the shell.** This means the floor, the walls, the
   ceiling, stairs, a balcony slab and its railing, door and window frames: everything that
   only ever moves together.
   - One shell for the whole apartment, not one per room.
   - Doors are gaps and windows are frames, inside the shell's walls.
2. **A wild piece is its own asset.** A wild piece is a wall, ceiling or facade the
   director will remove for camera access.
   - Make it wild only when the brief's camera-access answer names it.
   - Each wild piece is a separate asset. **The rest of the shell stays one asset**: two
     wild walls means the shell plus two wall assets, not every wall split.
   - When the answer is "no wild walls", or the brief never asked, the shell is whole.
3. **Each piece of furniture or a prop is its own asset**, placed inside the shell.
   - That includes built-ins (a kitchen counter run, a fitted wardrobe): previz moves them.
     Fold one into the shell only when the director says it's part of the structure.
   - Repeats share one asset placed N times: four dining chairs are one chair draft with
     four placements, never four drafts.
4. **Exteriors, the same way.**
   - A building is one asset. A facade or roof removed for interior shots is its own.
   - Repeated buildings, trees and props share drafts.
   - The ground is one asset, unless it's too large for one draft (below).
5. **Too many parts for one asset.** A draft holds at most 250 parts. Split a shell that
   needs more by **storey or wing**, never wall by wall. The blockout plan compiler splits
   an over-full type for you, and places the pieces together.

## How it looks

- **In a blockout plan** (`blockout-plan`):
  - one type `shell`, holding the floor slab, the walls with their openings, and the ceiling;
  - one type per wild piece;
  - one type per furniture item;
  - one instance each, and N instances for repeats.
- **By hand:**
  - one `create_assembly_draft` for the shell, then every structural part into it with
    `add_assembly_part`, then one `place_assembly_draft`;
  - each wild piece and each furniture item gets its own draft.
- **Tags** name what the director selects: `flat_shell`, `wall_east_wild`, `sofa`,
  `dining_chair`.

## Checking the layout

`check_layout` judges an assembly by its parts, so furniture inside one shell is measured
against the shell's walls, not against the box around the whole room.
- A sofa against a wall is a gap. A sofa through a wall is still an overlap.
- **Never `ignore` the shell** to quiet the check: that also drops every furniture-against-
  wall test.

## Report

List the assets you made: the shell, each wild piece (and that it's one
`remove_placeholder` away), and the furniture, with the repeated ones counted.
