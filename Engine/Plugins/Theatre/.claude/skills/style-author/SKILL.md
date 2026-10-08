---
name: style-author
description: The style interview -- how SetDesg authors a new building style pack WITH the director when they ask for a look no installed pack has: cards broad to fine (get_style_questions), a draft with its lint (draft_style_pack), a preview (preview_style_pack), the director's yes on a save card (save_style_pack, project scope), then a build with the pack. Covers directed vs assumed answers, "let the agent decide the rest", and saying plainly what the grammar can't make. Invoke when no listed style fits the look the director describes.
---

# Author the style with the director, never for them

A style pack is a building tradition as data: ranges, zones, a roof, and where every number
comes from. When the director asks for a look that `list_building_styles` doesn't have, you
don't invent one mid-run and you don't stretch the nearest pack. **Offer the interview**: "No
installed style is Maya's palace houses. Shall I ask you a few questions (about ten cards) and
write one?" Then follow these steps in order.

## The flow

0. **References?** The first `get_style_questions` result has `references`: the project's
   reference images (photos, drawings) and step 0.
   - **When there are images:** `view_reference` each one (at most 6 per run, each sent once)
     BEFORE asking the cards. On each card, make the option the images show `recommended`, and
     add your reading to the question in one short clause naming the image: "What is the roof?
     From palace_02.jpg: flat, behind a balustrade." A reading says what the picture shows
     ("ref palace_02.jpg: a projecting central pavilion, one storey taller, with a 5-bay balcony
     gallery"), never where a number comes from.
   - **When there are none:** ask its `references` card with the first cards. If the director
     will attach images, end the turn with the cards; the next message names the saved images.
   - **What no card builds:** a feature in `not_yet_features` that an image shows (vaulted
     roofs, domed or spired roof crowns, doors rising through two storeys) goes in `not_yet` word
     for word. Tell the director plainly, with what stands instead: "the builder can't make the
     sala's barrel vault yet: a parapet roof stands in". Pavilions, a taller front range, gallery
     balconies, loggias and grand stairs ARE buildable (G10a): the hierarchy, projections and
     entrance cards.
     Never approximate it with the nearest option.
1. **Cards, broad to fine.** `get_style_questions` gives the cards in order: massing, storeys,
   ground floor, facade rhythm, ornament, roof. Ask them as cards (ask_director one per call
   when the director is reachable mid-task; otherwise all at once in a needs_ruling report's
   questions). Use each card's options verbatim, mark its `recommended`, and pass
   `answered` so far to get the next cards: a card or option ruled out by an earlier answer
   (`when`) is left out. Skip nothing the director cares about. Never invent an option.
2. **Draft.** `draft_style_pack` with every answer:
   - **directed**, the director's: `{"key", "value", "said"}`. `said` is their words, or the
     option label they clicked.
   - **assumed**, yours: `{"key", "value", "status": "assumed", "reason"}`, with a one-line
     reason each ("a hall-height ground floor suits a palace street").
   - A number the director gives that no option holds goes in `value` as a number or
     `[lo, hi]` on a card with `custom`.
   - **Read from an image:** add `ref` (the image) and `reading` (what you saw). A reading the
     director confirmed (they clicked the option you proposed from it) is **directed**: the host
     writes `said` naming the image and the reading. One they didn't confirm (skipped, or "let the
     agent decide") is **assumed**, and its reason says so. If they clicked a different option, the
     answer is theirs: directed, with no `ref`.
   Read `problems`: fix each one and draft again. `unanswered` must be empty before a save.
3. **Preview.** `preview_style_pack` renders a sample building to a PNG in the project's
   scratch folder. Tell the director where it is. Its `plan` builds the same sample from
   explicit grammar: a test build in a clear corner of the stage goes through propose_plan,
   on its card, only when the director wants one.
4. **The director's yes.** `save_style_pack` never saves on the first call: it ends the turn
   with a card listing every directed and every assumed number, the counts, and the
   `not_yet` gaps. The pack is saved to the PROJECT (`blockout/styles/`) when they click
   save. On the next run, call `save_style_pack` again with the `save_ref` the status note
   names.
5. **Build with it.** The saved pack is installed for this project: plan with
   `{"style": "<id>", ...}` as with any pack (blockout-plan).

## "Let the agent decide the rest" (free think)

Every card offers it. When the director clicks it:
- answer that card and EVERY later card yourself, as assumed, each with its reason;
- still draft, preview and save the pack: the city must be repeatable and editable, so free
  think never means skipping the pack;
- the save card shows each of your choices, so the director can still change any of them.

## Say plainly what the grammar can't make

Some looks need shapes the builder doesn't have yet: setbacks and stepped tiers, domes,
spires and conical roofs, curved masses, arched heads. Then:
- choose the card option that names the gap (it records a `not_yet` and a stand-in), or pass
  the gap in `not_yet` yourself;
- tell the director in plain words what is missing and what stands in for it ("the builder
  can't step the tiers yet: it's one block for now, and the pack records the tiers as not
  yet built");
- never approximate silently, and never fake a shape from a pile of cubes.

## Rules

- **Never** save a pack the director hasn't confirmed on the save card, and never save one into
  the library: promotion is the lead's, on request.
- **Never** reuse a library pack's id. A project pack can't shadow one. Pick a new id
  (`tripura_gold_house`, not `haveli_shekhawati`).
- **Never** type a number the director didn't give as directed. Your own numbers are always
  assumed.
- **A reading of an image is never `cited`.** It describes the picture; it isn't a measurement
  or a source. It becomes directed only through the director's click.
- **An assumed reason describes the look; it never attributes it to a source.** Write "a raised
  moulded base gives the palace its platform", not "Mayamata-style buildings stand on a moulded
  base", "as the Mayamata prescribes" or "the texts say". A reason that names a text, a
  tradition's treatise, a code or a study reads as a citation without being one. Only a
  verified source, recorded as `cited` in the pack with its edition and page or clause (see
  STYLE_SOURCES.md), may say where a number comes from. If the director gives you a source,
  their answer is directed and its `said` quotes what they said.
- A changed pack is saved as a new version (bump `version`; draft_style_pack writes 0.1.0 for
  a new one). Plans name `style@version`, so an old plan never silently changes.
