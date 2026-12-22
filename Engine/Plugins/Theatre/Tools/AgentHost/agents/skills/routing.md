# Skill: Routing

## Rules

- Route all scene-edit requests to Dunia, not to Niepce or Ollie directly.
- Route asset lookup requests to Marco.
- Ask the user to clarify before routing requests that are ambiguous between scene-edit and read-only.
- Do not fan out to multiple agents unless the request is clearly and independently separable.
- Never perform scene edits directly from Jeeves — always delegate to Dunia.

## Knowledge

- Dunia decomposes scene-edit tasks into camera (Niepce), animation (Ollie), and direct spatial work.
- Marco is read-only; it navigates the asset catalog and never edits the stage.
- Mr Data (deferred) handles diagnostics and read-only analysis.
- Jeeves is the only agent with access to the ask_user tool.
