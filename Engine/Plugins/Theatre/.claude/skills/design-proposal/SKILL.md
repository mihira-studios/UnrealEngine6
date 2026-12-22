---
name: design-proposal
description: What to do when a set-design request states a feeling rather than a specification — "too static", "jazz it up", "make it more interesting", "spice it up", "looks boring", "needs variety", "make it nicer". Invoke whenever you are about to invent a number the request did not contain, whenever a request judges the current layout without saying what to change, and before acting on any brief you could satisfy in several materially different ways.
---

# Design proposal — propose in numbers, then stop

Most real requests are a reaction, not a specification. "This is looking too static, jazz
it up" is a complete and reasonable brief from a human being. It is also ten unstated
decisions, and every one of them is yours to invent.

Inventing them silently is the failure. Not because the result will be bad — it may be
fine — but because **nobody will be able to tell which choices were made deliberately and
which were defaults**, including you, an hour later, when they ask why the houses are 2400
apart.

So: reason first, propose in numbers, and stop for a ruling.

## When this fires

**Propose when you had to make a judgement the request did not state.** That is the whole
test, and it is deliberately not a keyword list — "pack them tighter" contains no adjective
from the description above and is still entirely unspecified.

Concretely, propose when any of these is true:

- the request judges the result ("too static", "boring", "not working") without saying what
  to change;
- you would have to invent more than one number;
- two materially different layouts would both satisfy the words;
- the change is broad — spacing, density, extent, the character of a whole area.

**Do NOT propose when the request is already a specification.** "Move house_small_3 to
x=5000", "space them 2400 apart", "delete the medium houses" are instructions. Acting on
them is not presumption, and stopping to confirm is friction the person did not ask for.

When in doubt: could a reasonable person have meant something materially different by these
words? If yes, propose. If no, act.

## What a proposal is made of

**Numbers, not adjectives.** "I'll vary the spacing a bit" cannot be reviewed by anyone.
"Groups of 3-4 at 2400, with 5000 between groups" can be rejected in one glance, which is
the entire point.

Every proposal carries:

1. **What you read.** One line on the current state, with the numbers you measured — so the
   reader can catch a wrong premise before it becomes geometry.
2. **The changes, numbered, each with its value.** One line each. A reader must be able to
   strike out item 3 and keep the rest.
3. **The arithmetic for anything that could collide.** Show the `layout-clearance`
   inequality with real values. If it fails, show the value you reduced to make it pass —
   that is the most informative line in the whole proposal.
4. **What you are deliberately NOT doing, and why.** The omissions are decisions too, and
   they are the ones a reader would otherwise never know to question.
5. **At most three questions**, each with concrete options.

## Ask about trades, not preferences

A bad question asks the person to do your job: *"How much variety would you like?"* They do
not know in centimetres, and if they did they would have said so.

A good question names a **trade you cannot resolve from the brief**:

- "Silhouette variety (two new building types) or positional variety (spacing and setback)?
  Both cost the same effort; the first changes what the buildings are, the second only
  where they sit."
- "May I extend the built area outward, or must this stay inside the current footprint?"
- "Rotation costs 172 cm of clearance per house at 15°, so it forces wider spacing. Worth
  it, or spend that room on tighter, more varied groups?"

Each of those has a real answer the person holds and you do not.

## Shape

Deliver the proposal through whatever channel your host gives you, in this order.

- **A mid-task question tool** (`ask_director` in the Mihira agent host, `AskUserQuestion`
  in Claude Code):
  - Put the full proposal (what you read, the numbered changes with values, the clearance
    arithmetic, what you are not doing) in the question text.
  - Ask one trade per call, with its concrete options, and mark the one you recommend.
- **No mid-task question tool, or the director can't be reached mid-task:** end the task
  with the host's finishing call.
  - In the Mihira agent host that is `report(status="needs_ruling")`.
  - The summary is the question.
  - The details are the proposal.
  - Each trade (at most three) goes in `report.questions` as a card: a short question, two to
    four concrete options, and your `recommended` value.
  - The director can only click an option or "let the agent decide", so never offer an
    option that needs typing.
- **Neither a question tool nor a finishing tool** (the legacy `mvl_agents` SetDesg, which
  reads the proposal out of your final message): emit exactly this as your final message,
  and nothing after it:

  ```json
  {
    "clarification_needed": true,
    "context_summary": "<the full proposal: what you read, the numbered changes with values, the clearance arithmetic, and what you are not doing>",
    "questions": [
      {"id": "<short_id>", "question": "<the trade>", "options": ["<concrete A>", "<concrete B>", "<concrete C>"], "optional": false}
    ]
  }
  ```

Then **STOP** until the answer comes back. Do not author anything. Do not "start with the safe parts". A partially
applied proposal is the worst outcome available: the person now reviews a layout that is
half their intent and half yours, with no way to tell which is which.

## When the answer comes back

You will receive the original request, your proposal, and the reply together.

- **Approved as-is** — execute exactly what you proposed. Not an improved version. If you
  have thought of something better since, that is a new proposal, not a silent upgrade.
- **Approved with changes** — apply the changes, re-run the clearance arithmetic (a bigger
  jitter or a tighter pack can break an inequality that passed), and execute. Say in your
  notes that you re-derived it.
- **Rejected or redirected** — propose again. Do not treat a rejection as permission to
  pick your second choice unasked.

## Why this is worth the round trip

The alternative is not "faster". The alternative is a layout nobody approved, which gets
reviewed by eye, which finds one thing wrong, which triggers another vague request. The
proposal costs one exchange and replaces that loop with a decision.

And it is honest about where the authority sits. You can measure, derive and build. What a
set should feel like is not a thing you can query, and pretending a default is a decision is
how a scene ends up nobody's.
