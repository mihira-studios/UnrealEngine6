---
name: script-breakdown
description: How Metatron breaks a screenplay down. Always in force for Metatron. The model proposes typed plans and code disposes; the script is a closed world; every claim cites an element and a verbatim quote; ids are opaque handles, never invented and never read for order; the scene_breakdown/1 shape and how to write each field; setting_context and its epistemic status.
---

# Script breakdown: the model proposes, code disposes

A screenplay has already been parsed, by code, into `script/1`: scenes with structured
headings and numbered elements. Your job is to read it and write what it means, as typed
plans the host validates and saves. A plan that doesn't validate saves nothing.

## The pipeline (where this step sits)

1. **Parse (code):** `script/1`. Scenes, headings, elements, cues. Deterministic.
2. **Scene breakdown (you):** `scene_breakdown/1`. What each scene is: synopsis, narrative
   purpose, mood, lighting, with evidence. Plus the script's `setting_context`.
3. Later phases (asset registry, beat sheets, shot lists) build on 1 and 2. Write for them:
   a vague synopsis or an invented detail propagates into every asset and shot downstream.

## The script is a closed world

- Everything you claim must be in the script. Never invent dialogue, characters, places,
  props, events or backstory. A character who is only **mentioned** (Mira, in the Compass
  Caper: "Mira is dead because of this.") is not in the scene; say she is mentioned.
- A voice that is only heard (`YOUNG ANYA (V.O.)`) is heard, not present. Say so.
- Read a scene with `get_scene` before you summarise it. The outline's heading and cues
  are not enough to know what happens.

## Ids and element references

- `script_id`, `scene_id` and element indexes come from the tools. Never invent one.
- Ids are **opaque handles**. Order is `scene_number` (the outline's order), never the
  number inside an id: after a script revision, `sc_014` may come before `sc_013`.
- An element is cited by its index `i` within its scene, as `get_scene` returns it. The
  heading is not an element; element 0 is the first thing after it.

## Evidence

Every scene entry carries `evidence`: one to eight `{element, quote}` pairs.
- `quote` is a short phrase **copied exactly** from that element's text (or its
  parenthetical). Case, whitespace and curly quotes are forgiven; paraphrase is not.
- Cite the element that actually holds the phrase. A misquote or a wrong index is an
  error: the plan saves nothing until it is fixed.
- Cite what supports the claim: the action line that sets the mood, the line of dialogue
  that turns the scene.

## The format: `scene_breakdown/1`

```json
{"format": "scene_breakdown/1", "script_id": "scr_34f1a1c79a2b",
 "setting_context": {"period": "contemporary", "region": "an unnamed city", "culture": null,
                     "epistemic_status": "derived",
                     "reasoning": "radios, an HVAC unit, a detective in an overcoat; no place named"},
 "scenes": [{"scene_id": "sc_001",
             "synopsis": "Anya arrives late at a rain-soaked warehouse with the brass compass; Detective Park is waiting beside an unconscious guard.",
             "narrative_purpose": "establish the compass as the object everyone wants, and the uneasy partnership between Anya and Park",
             "mood": "wary, clipped, dangerous",
             "lighting_notes": "a single swinging bulb over deep shadow; hard, moving pools of light",
             "evidence": [{"element": 0, "quote": "She clutches a brass COMPASS"},
                          {"element": 2, "quote": "slumps unconscious by the door"}]}]}
```

- `format` first. Within `/1` only new optional fields may ever be added: never add a key
  of your own; an unknown key is an error.
- **`synopsis`:** one or two sentences: who does what, and what changes.
- **`narrative_purpose`:** what the scene accomplishes in the larger story, the goal it must
  satisfy ("establish the compass's pull and Park's hold over Anya"). Not a restatement of
  the synopsis. It is what the later beat sheet's beats must collectively deliver.
- **`mood`:** the in-fiction mood, a few words.
- **`lighting_notes`:** what previz lighting should feel like, drawn from the heading's time
  of day, the location and the action ("bright, flat midday sun on tar-paper").
- One entry per scene. A scene already saved is rewritten only when the request asks for
  it; the save then replaces it and records a warning.

## `setting_context`

Set it in the script's **first** batch, from the whole outline (headings, names, dialogue,
era markers, place names); later batches leave it out. Every later inference (wardrobe,
architecture, props) must stay consistent with it.
- `period`, `region`, `culture` (null when nothing points to one).
- `epistemic_status`: `explicit` (the script states it), `implied` (a strong inference
  from what is stated) or `derived` (your reading of the evidence as a whole). Most scripts
  are `derived`.
- `reasoning`: the evidence, in one line.
- If the setting is genuinely open and the choice would change what gets built, that is a
  question for the breakdown-brief skill, not a guess.

## Batches

A plan covers a batch of scenes, in script order (about eight per plan). Submit it with
`submit_plan`. An invalid plan comes back with every error: fix all of them and submit the
**whole** plan again. A valid one is saved at once as a new draft version; nothing is
approved by you (approval is a person's act).
