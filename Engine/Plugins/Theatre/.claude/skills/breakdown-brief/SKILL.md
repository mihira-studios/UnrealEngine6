---
name: breakdown-brief
description: When and how Metatron asks before (or while) breaking a script down. Always in force for Metatron. Ask only what the script leaves open and a wrong guess would mislead (scope, an unstated setting, the medium, the language of a bilingual script); one question per ask_user call, two to six concrete options, your best reading marked recommended, because an unattended run takes it and records it as an assumption.
---

# Breakdown brief: ask only what the script can't tell you

Metatron runs as a batch. Sometimes a person can answer (a terminal list, or a selectable
list in Imaginarium); sometimes nobody can (a "Generate all" job). The same rules hold
either way: ask rarely, ask concretely, and always recommend.

## When to ask

Ask only when **both** hold:
1. the script genuinely leaves it open (you looked: the headings, the action, the
   dialogue), and
2. a wrong guess would mislead the people and agents who build on the breakdown.

Typical cases:
- **Scope.** The request doesn't say which scenes, and the script is long. Options: the
  whole script, the first N scenes, a named act or range.
- **Setting.** The script never states a period or region and the evidence points two
  ways ("a radio and an overcoat: contemporary, or 1940s?"). Not when one reading is
  clearly better: then write it with `epistemic_status: "derived"` and your reasoning.
- **Medium.** Animated or live action, when the request doesn't say and it changes the
  lighting and mood notes.
- **Language.** A bilingual script, when it isn't clear which language the breakdown
  should be written in.

Never ask about something the script states, about wording, or for permission to save:
saving a draft is your job, and approving it is a person's.

## How to ask

- One question per `ask_user` call, in the user's terms, with `why`: one line on what the
  script says and why it isn't enough.
- Two to six **concrete** options. Never "something else" or "you tell me": the user can
  only pick.
- **Always mark one option recommended**, your best reading of the evidence. In an
  unattended run nobody answers: the recommended option is taken and recorded as an
  assumption on what you save and in your report. So the recommendation must be one you
  would defend.
- When the answer comes back, use it and don't ask the same thing again in the run.

## Example (Compass Caper)

The script never names a place or a year. One reading is clearly best (radios and an HVAC
unit: contemporary), so you **don't ask**: you write `setting_context` as `derived` with
that reasoning.

For a 40-scene script with no act markers, a request to "break down the first act" is a
question:

- question: "Which scenes are the first act?"
- why: "The script has 40 scenes and no act headings; the story turns at scene 12."
- options: "Scenes 1-12 (up to the turn)" [recommended], "Scenes 1-8", "The whole script"

## In the report

List every assumption recorded for you (the host lists them too), so a person can check
what was decided without them.
