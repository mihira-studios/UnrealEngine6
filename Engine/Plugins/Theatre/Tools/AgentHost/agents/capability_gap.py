"""
Capability gap handler.

When an agent calls `request_missing_capability`, we want the request to
reach Mukund via Linear. Until Linear creds are wired (Phase 5), fall
back to writing a JSON file under `_capability_requests/` so dev
environments still work.

Always returns a structured rejection to the agent — the agent must
then choose another approach or stop.
"""

from __future__ import annotations

import json
import logging
import os
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import httpx

LOGGER = logging.getLogger("theatre.agents.capability_gap")

LINEAR_GRAPHQL_URL = "https://api.linear.app/graphql"
LINEAR_TIMEOUT_SECONDS = 15.0


def _local_fallback_dir() -> Path:
    # File lives at <plugin>/Tools/AgentHost/agents/capability_gap.py
    # parents: [0]=agents [1]=AgentHost [2]=Tools [3]=Theatre (plugin root)
    here = Path(__file__).resolve()
    plugin_root = here.parents[3]
    target = plugin_root / "Tools" / "AgentHost" / "_capability_requests"
    target.mkdir(parents=True, exist_ok=True)
    return target


def _write_local_json(agent: str, payload: dict[str, Any]) -> Path:
    target = _local_fallback_dir()
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S")
    filename = target / f"{stamp}_{agent}_{uuid.uuid4().hex[:6]}.json"
    filename.write_text(
        json.dumps({"agent": agent, "captured_at": stamp, **payload}, indent=2),
        encoding="utf-8",
    )
    return filename


async def _file_linear_ticket(
    api_key: str,
    team_id: str,
    label_id: str | None,
    title: str,
    body: str,
) -> str | None:
    """Create a Linear issue. Returns the issue identifier (e.g. TTR-249) or None on failure."""
    mutation = """
    mutation IssueCreate($title: String!, $body: String, $teamId: String!, $labelIds: [String!]) {
      issueCreate(input: { title: $title, description: $body, teamId: $teamId, labelIds: $labelIds }) {
        success
        issue { identifier }
      }
    }
    """
    variables = {
        "title": title,
        "body": body,
        "teamId": team_id,
        "labelIds": [label_id] if label_id else None,
    }
    headers = {"Authorization": api_key, "Content-Type": "application/json"}
    async with httpx.AsyncClient() as client:
        resp = await client.post(
            LINEAR_GRAPHQL_URL,
            headers=headers,
            json={"query": mutation, "variables": variables},
            timeout=LINEAR_TIMEOUT_SECONDS,
        )
    if resp.status_code != 200:
        LOGGER.warning("Linear GraphQL HTTP %d: %s", resp.status_code, resp.text)
        return None
    data = resp.json()
    issue = data.get("data", {}).get("issueCreate", {})
    if not issue.get("success"):
        LOGGER.warning("Linear issueCreate not successful: %s", data)
        return None
    return issue.get("issue", {}).get("identifier")


def make_handler():
    """Return an async handler suitable for `Agent.capability_gap_handler`.

    The handler is called as `handler(agent_name, arguments)` and returns the
    string the agent will see as the tool result.
    """
    api_key = os.environ.get("LINEAR_API_KEY")
    team_id = os.environ.get("LINEAR_TEAM_ID")  # the TTR team's UUID
    label_id = os.environ.get("LINEAR_CAPABILITY_GAP_LABEL_ID")  # optional

    async def handle(agent_name: str, arguments: dict[str, Any]) -> str:
        intended = arguments.get("intended_action", "")
        why = arguments.get("why_existing_tools_insufficient", "")
        suggested = arguments.get("suggested_signature", "")

        title = f"[agent:{agent_name}] needs {suggested.split('(')[0] or 'new capability'}"
        body = (
            f"**Filed by:** {agent_name}\n\n"
            f"**Intended action:** {intended}\n\n"
            f"**Why existing tools are insufficient:** {why}\n\n"
            f"**Suggested signature:**\n```python\n{suggested}\n```\n\n"
            f"_Captured by Theatre agent host at {datetime.now(timezone.utc).isoformat()}._"
        )

        ticket: str | None = None
        if api_key and team_id:
            try:
                ticket = await _file_linear_ticket(api_key, team_id, label_id, title, body)
            except Exception as exc:
                LOGGER.warning("Linear submission raised: %s; falling back to local file", exc)

        if ticket is None:
            path = _write_local_json(
                agent_name,
                {
                    "intended_action": intended,
                    "why_existing_tools_insufficient": why,
                    "suggested_signature": suggested,
                },
            )
            LOGGER.info("Capability gap captured locally: %s", path)
            return json.dumps(
                {
                    "status": "deferred",
                    "ticket": None,
                    "captured_at": str(path),
                    "guidance": (
                        "Linear unavailable; request was logged locally for Mukund to pick up. "
                        "Pick a different approach if possible; otherwise stop and explain "
                        "what is blocked to the user."
                    ),
                }
            )

        LOGGER.info("Capability gap filed as %s", ticket)
        return json.dumps(
            {
                "status": "deferred",
                "ticket": ticket,
                "guidance": (
                    f"Captured as {ticket}. Pick a different approach if possible; otherwise "
                    f"stop and explain to the user that {ticket} is blocking the request."
                ),
            }
        )

    return handle
