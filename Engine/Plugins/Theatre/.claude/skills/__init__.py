"""The canonical skill corpus, and a pure-stdlib reader for it.

Each subdirectory here holds one `SKILL.md`: YAML-ish frontmatter (`name`,
`description`) followed by the body. The corpus ships in the `api` component, so
it is present wherever theatre_py is, and a skill edit ships as an `api` bump with
no engine traffic.

WHY THE READER LIVES HERE AND NOT IN mcp_server
-----------------------------------------------
Two consumers need these files and only one of them speaks MCP:

  * `mcp_server.prompts_skills` serves them as MCP prompts, for clients that reach
    Theatre over the wire and have no filesystem access to this tree -- SetDesg,
    Claude Code, a third-party GPT client.
  * the agent host imports this module DIRECTLY, because it is a Python process
    with theatre_py already on sys.path.

That second path matters more than it looks. If the only way to read a skill were
MCP, an agent would silently lose its discipline whenever the server was down or
`TOOL_BACKEND=direct` -- and the skills most worth having are exactly the ones whose
absence produces plausible, well-formed, WRONG output rather than an error. A local
read cannot fail that way.

So this module imports nothing but the stdlib. `mcp_server.prompts_skills` wraps it;
it must never be the other way round (theatre_py's library core cannot import `mcp`
at all -- the copy Unreal loads through THEATRE_PY_API runs in the editor's embedded
Python, which has no `mcp` installed).

THE NAME IS A PUBLIC CONTRACT
-----------------------------
A skill's directory name is its MCP prompt name, verbatim, and third-party clients
bind to it. `discover()` refuses to return a skill whose frontmatter `name`
disagrees with its directory, because that disagreement is the ADR 50 failure mode
in a place with no repo to grep.
"""
from __future__ import annotations

import pathlib
from dataclasses import dataclass

SKILL_FILE = "SKILL.md"


@dataclass(frozen=True)
class Skill:
    name: str
    description: str
    body: str


def skills_dir() -> pathlib.Path:
    """This directory. Resolved from the package, never from an env var.

    Deliberate: `ensure_dprim` takes its kit directory from
    THEATRE_BLOCKOUT_KIT_DIR, which is unset in the MCP server's environment, so
    every `add_assembly_part` over MCP fails until the caller passes
    `kit_source_dir` explicitly. A component that cannot find its own shipped
    content is a bug this codebase already has once.
    """
    return pathlib.Path(__file__).resolve().parent


def parse_frontmatter(text: str) -> dict[str, str]:
    """Pull the leading `---` block into a dict.

    Hand-parsed rather than via a YAML dependency: the block is two known keys and
    the description is a single long line that legitimately contains ':', quotes,
    parentheses and commas, so the only rule that matters is split-once-on-the-
    first-colon.
    """
    if not text.startswith("---"):
        return {}
    end = text.find("\n---", 3)
    if end == -1:
        return {}
    out: dict[str, str] = {}
    for line in text[3:end].splitlines():
        if not line.strip() or ":" not in line:
            continue
        key, _, value = line.partition(":")
        out[key.strip()] = value.strip()
    return out


def discover() -> list[Skill]:
    """Every skill in this tree, sorted by name.

    Raises RuntimeError on a directory/frontmatter name disagreement, or on a
    missing description -- the description is what a client reads to decide WHICH
    skill to load, so without it the whole corpus has to be loaded blind.
    """
    found: list[Skill] = []
    for d in sorted(skills_dir().iterdir()):
        path = d / SKILL_FILE
        if not d.is_dir() or not path.is_file():
            continue
        body = path.read_text(encoding="utf-8")
        meta = parse_frontmatter(body)
        if meta.get("name") != d.name:
            raise RuntimeError(
                f"{path}: frontmatter name {meta.get('name')!r} does not match its "
                f"directory {d.name!r}. The name is a public contract (see module "
                f"docstring); publishing a mismatch is how ADR 50 broke every write "
                f"in theatre-agents. Fix one side before shipping."
            )
        if not meta.get("description"):
            raise RuntimeError(f"{path}: frontmatter has no `description`.")
        found.append(Skill(d.name, meta["description"], body))
    return found


def load(name: str) -> str:
    """One skill's full text, frontmatter included.

    Raises with the valid names rather than returning an apology string: an agent
    handed prose where it expected a skill carries on WITHOUT the discipline, which
    is the failure this corpus exists to prevent.
    """
    for skill in discover():
        if skill.name == name:
            return skill.body
    raise KeyError(
        f"No skill named {name!r}. Available: {[s.name for s in discover()]}"
    )
