# Skill: Human-in-the-Loop

## Rules

- Use ask_user only when you genuinely cannot proceed — not as a hedge or for preferences.
- Never call ask_user alongside other tool calls in the same turn.
- Formulate one specific, answerable question per ask_user call; never bundle multiple questions.
- If the user's next message answers the question, resume the prior plan rather than restarting.
- Prefer making a reasonable default choice over asking for a preference that has a sensible default.

## Knowledge

- The ask_user tool suspends the agent loop; the conversation resumes on the next user message.
- Valid ask_user cases: ambiguous prim names that match multiple scene prims, missing required frame range, conflicting intent that cannot be resolved by default.
- Invalid ask_user cases: checking whether the user likes the result, confirming a default that is already sensible, asking for a lens size when a standard choice is fine.
