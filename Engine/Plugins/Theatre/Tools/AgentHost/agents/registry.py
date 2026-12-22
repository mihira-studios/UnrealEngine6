"""
Build the Theatre agent hierarchy from allowlist JSON configs.

Entry point: build_jeeves(http_client) → JeevesRunner

System prompt assembly (per-agent):
  [role contract — from system_prompts/<name>.md]
  [decoded skill fragments — from SkillMemory.load_for_agent()]
"""

from __future__ import annotations

import json
import logging
from pathlib import Path

import httpx

from agents.dunia import DuniaRunner
from agents.episode_memory import EpisodeMemory
from agents.jeeves import JeevesRunner
from agents.llm_factory import build_from_allowlist
from agents.lumiere import LumiereRunner
from agents.marco import MarcoRunner
from agents.memory import SceneMemory
from agents.metatron import MetatronRunner
from agents.mr_data import MrDataRunner
from agents.niepce import NiepceRunner
from agents.ollie import OllieRunner
from agents.scene_context import SceneContext
from agents.schemas.config import AgentAllowlist
from agents.skill_memory import SkillMemory
from agents.stats import StatsCallback
from agents.tool_signatures import ToolSignatureCatalog
from agents.tools import ToolCatalog, make_dispatch_caller

LOGGER = logging.getLogger("theatre.agents.registry")

HERE = Path(__file__).resolve().parent
ALLOWLISTS_DIR = HERE / "allowlists"
PROMPTS_DIR = HERE / "system_prompts"

# Skills loaded for each agent (order sets the prompt fragment order).
_AGENT_SKILLS: dict[str, list[str]] = {
    "jeeves":   ["coordinate_safety", "scene_graph", "routing", "hitl"],
    "dunia":    ["coordinate_safety", "usd_conventions", "scene_graph", "spatial_semantics", "scene_context", "asset_catalog"],
    "niepce":   ["coordinate_safety", "usd_conventions", "cinematography", "camera_placement"],
    "ollie":    ["coordinate_safety", "animation", "timing"],
    "lumiere":  ["coordinate_safety", "lighting"],
    "marco":    ["coordinate_safety", "scene_graph", "asset_catalog", "scene_context"],
    "metatron": [],
    "mr_data":  ["coordinate_safety", "scene_graph", "scene_context"],
}


def _load_allowlist(name: str) -> AgentAllowlist:
    path = ALLOWLISTS_DIR / f"{name}.json"
    if not path.is_file():
        raise FileNotFoundError(
            f"Allowlist for agent {name!r} not found at {path}. "
            "Each agent must have an allowlist JSON. Executor fails closed without it."
        )
    raw = json.loads(path.read_text(encoding="utf-8"))
    return AgentAllowlist.model_validate(raw)


def _assemble_prompt(role_md: str, skill_fragment: str, signature_fragment: str = "") -> str:
    parts = [role_md.rstrip()]
    if skill_fragment:
        parts.append(skill_fragment)
    if signature_fragment:
        parts.append(signature_fragment)
    return "\n\n---\n\n".join(parts)


def build_jeeves(
    http_client: httpx.AsyncClient | None = None,
    episode_memory: EpisodeMemory | None = None,
) -> JeevesRunner:
    """Construct the full agent hierarchy. Returns a JeevesRunner."""
    client = http_client or httpx.AsyncClient()
    catalog = ToolCatalog.load()
    dispatch = make_dispatch_caller(catalog, client)

    # Load allowlists — fail closed if any are missing.
    jeeves_al   = _load_allowlist("jeeves")
    dunia_al    = _load_allowlist("dunia")
    niepce_al   = _load_allowlist("niepce")
    ollie_al    = _load_allowlist("ollie")
    lumiere_al  = _load_allowlist("lumiere")
    marco_al    = _load_allowlist("marco")
    metatron_al = _load_allowlist("metatron")
    mr_data_al  = _load_allowlist("mr_data")

    # Build LLMs.
    jeeves_llm   = build_from_allowlist(jeeves_al)
    dunia_llm    = build_from_allowlist(dunia_al)
    niepce_llm   = build_from_allowlist(niepce_al)
    ollie_llm    = build_from_allowlist(ollie_al)
    lumiere_llm  = build_from_allowlist(lumiere_al)
    marco_llm    = build_from_allowlist(marco_al)
    metatron_llm = build_from_allowlist(metatron_al)
    mr_data_llm  = build_from_allowlist(mr_data_al)

    # Per-agent invoke config. The StatsCallback is attached at invoke time
    # (not via with_config on the LLM) because with_structured_output and
    # bind_tools re-create the runnable from the underlying chat model and
    # drop pre-wrapped bindings. Passing via config= on each ainvoke survives.
    _stats_cb = StatsCallback()

    def _cb(name: str) -> dict:
        return {"callbacks": [_stats_cb], "tags": [f"agent:{name}"]}

    # Build skill memory + tool-signature catalog, then assemble system prompts.
    skills = SkillMemory()
    signatures = ToolSignatureCatalog()

    def _prompt(name: str, allowlist: AgentAllowlist) -> str:
        role_md = (PROMPTS_DIR / f"{name}.md").read_text(encoding="utf-8")
        skill_fragment = skills.load_for_agent(name, _AGENT_SKILLS.get(name, []))
        sig_fragment = signatures.fragment_for(allowlist.allow)
        return _assemble_prompt(role_md, skill_fragment, sig_fragment)

    # Build sub-agents.
    scene_mem = SceneMemory(dispatch=dispatch)
    scene_ctx = SceneContext(dispatch=dispatch, scene_memory=scene_mem)

    niepce   = NiepceRunner(allowlist=niepce_al,   llm=niepce_llm,   system_prompt=_prompt("niepce", niepce_al),     invoke_config=_cb("niepce"))
    ollie    = OllieRunner(allowlist=ollie_al,     llm=ollie_llm,    system_prompt=_prompt("ollie", ollie_al),       invoke_config=_cb("ollie"))
    lumiere  = LumiereRunner(allowlist=lumiere_al, llm=lumiere_llm,  system_prompt=_prompt("lumiere", lumiere_al),   invoke_config=_cb("lumiere"))
    marco    = MarcoRunner(allowlist=marco_al,     llm=marco_llm,    dispatch=dispatch, system_prompt=_prompt("marco", marco_al),       invoke_config=_cb("marco"))
    metatron = MetatronRunner(allowlist=metatron_al, llm=metatron_llm, system_prompt=_prompt("metatron", metatron_al), invoke_config=_cb("metatron"))
    mr_data  = MrDataRunner(allowlist=mr_data_al,  llm=mr_data_llm,  dispatch=dispatch, system_prompt=_prompt("mr_data", mr_data_al),   invoke_config=_cb("mr_data"))

    dunia = DuniaRunner(
        allowlist=dunia_al,
        llm=dunia_llm,
        dispatch=dispatch,
        niepce=niepce,
        ollie=ollie,
        lumiere=lumiere,
        scene_context=scene_ctx,
        system_prompt=_prompt("dunia", dunia_al),
        invoke_config=_cb("dunia"),
    )
    jeeves = JeevesRunner(
        allowlist=jeeves_al,
        llm=jeeves_llm,
        dunia=dunia,
        marco=marco,
        metatron=metatron,
        mr_data=mr_data,
        system_prompt=_prompt("jeeves", jeeves_al),
        scene_memory=scene_mem,
        episode_memory=episode_memory,
        invoke_config=_cb("jeeves"),
    )

    LOGGER.info("Built agent hierarchy: jeeves → dunia → [niepce, ollie, lumiere]; jeeves → [marco, metatron, mr_data]")
    return jeeves
