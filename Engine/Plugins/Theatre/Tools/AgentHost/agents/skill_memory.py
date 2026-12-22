"""
SkillMemory — encode/decode/persist per-agent skill markdown files.

Encoding rules:
  1. Only ## Rules, ## Knowledge, ## Operations sections are encoded.
  2. Bullet items under Rules/Knowledge become individual entries.
  3. Under Operations each ### <name> heading is a SkillSection; numbered steps are entries.
  4. All other prose is discarded.
  5. Entry order is source order; whitespace is normalised to single spaces.

Persistence: <memory_root>/skills/<skill_name>.msgpack (optional; encode-on-demand if missing).
"""

from __future__ import annotations

import hashlib
import logging
import re
from datetime import datetime, timezone
from pathlib import Path

import msgpack

from agents.schemas.skill_memory import EncodedSkill, SkillSection, SkillSectionType
from theatre_core.paths import memory_root as _default_memory_root

LOGGER = logging.getLogger("theatre.agents.skill_memory")

SKILL_SCHEMA_VERSION = 1

_BULLET = re.compile(r"^[-*]\s+(.+)$", re.MULTILINE)
_NUMBERED = re.compile(r"^\d+\.\s+(.+)$", re.MULTILINE)

_H2_TO_TYPE: dict[str, SkillSectionType] = {
    "rules": SkillSectionType.RULES,
    "knowledge": SkillSectionType.KNOWLEDGE,
    "operations": SkillSectionType.OPERATIONS,
}


def _normalise(text: str) -> str:
    return " ".join(text.split())


def _parse_skill_md(text: str) -> list[SkillSection]:
    sections: list[SkillSection] = []
    # Split on ## headings (keep heading text + body pairs)
    parts = re.split(r"^## (.+)$", text, flags=re.MULTILINE)
    # parts: [pre, heading1, body1, heading2, body2, ...]
    i = 1
    while i < len(parts) - 1:
        h2_key = parts[i].strip().lower()
        body = parts[i + 1]
        i += 2
        section_type = _H2_TO_TYPE.get(h2_key)
        if section_type is None:
            continue
        if section_type == SkillSectionType.OPERATIONS:
            # Split on ### sub-headings
            sub_parts = re.split(r"^### (.+)$", body, flags=re.MULTILINE)
            j = 1
            while j < len(sub_parts) - 1:
                op_name = sub_parts[j].strip()
                op_body = sub_parts[j + 1]
                j += 2
                entries = [_normalise(m.group(1)) for m in _NUMBERED.finditer(op_body)]
                if entries:
                    sections.append(SkillSection(
                        section_type=section_type,
                        name=op_name,
                        entries=entries,
                    ))
        else:
            entries = [_normalise(m.group(1)) for m in _BULLET.finditer(body)]
            if entries:
                sections.append(SkillSection(
                    section_type=section_type,
                    name=h2_key,
                    entries=entries,
                ))
    return sections


class SkillMemory:
    def __init__(
        self,
        skills_dir: Path | None = None,
        memory_root: Path | None = None,
    ) -> None:
        self._skills_dir = skills_dir or (Path(__file__).resolve().parent / "skills")
        self._memory_root = memory_root or _default_memory_root()
        self._cache: dict[str, EncodedSkill] = {}

    # ------------------------------------------------------------------
    # Core API
    # ------------------------------------------------------------------

    def encode(self, skill_path: Path) -> EncodedSkill:
        """Parse a skill .md → EncodedSkill and cache it."""
        raw_bytes = skill_path.read_bytes()
        source_digest = hashlib.sha256(raw_bytes).hexdigest()
        text = raw_bytes.decode("utf-8")
        encoded = EncodedSkill(
            skill_name=skill_path.stem,
            schema_version=SKILL_SCHEMA_VERSION,
            sections=_parse_skill_md(text),
            source_digest=source_digest,
            encoded_at=datetime.now(timezone.utc),
        )
        self._cache[skill_path.stem] = encoded
        return encoded

    def decode(self, encoded: EncodedSkill) -> str:
        """EncodedSkill → minimal prompt fragment (directives only, no prose)."""
        lines: list[str] = []
        for section in encoded.sections:
            if section.section_type == SkillSectionType.RULES:
                lines.append(f"## Rules: {section.name}")
                lines.extend(f"- {e}" for e in section.entries)
            elif section.section_type == SkillSectionType.KNOWLEDGE:
                lines.append(f"## Knowledge: {section.name}")
                lines.extend(f"- {e}" for e in section.entries)
            elif section.section_type == SkillSectionType.OPERATIONS:
                lines.append(f"## Operations: {section.name}")
                lines.extend(f"{i}. {e}" for i, e in enumerate(section.entries, 1))
            lines.append("")
        return "\n".join(lines).strip()

    def load_for_agent(self, agent_name: str, skill_names: list[str]) -> str:
        """Decode all named skills and return a concatenated prompt fragment."""
        fragments: list[str] = []
        for name in skill_names:
            encoded = self._cache.get(name) or self._load_or_encode(name)
            if encoded is None:
                LOGGER.warning("[skill_memory] skill %r not found for agent %r", name, agent_name)
                continue
            fragment = self.decode(encoded)
            if fragment:
                fragments.append(f"# Skill: {name}\n\n{fragment}")
        return "\n\n---\n\n".join(fragments)

    def is_stale(self, skill_name: str, skill_path: Path) -> bool:
        """True if the persisted source_digest differs from the current file hash."""
        encoded = self._cache.get(skill_name) or self._load_persisted(skill_name)
        if encoded is None:
            return True
        return encoded.source_digest != hashlib.sha256(skill_path.read_bytes()).hexdigest()

    def persist(self, encoded: EncodedSkill) -> None:
        path = self._memory_root / "skills" / f"{encoded.skill_name}.msgpack"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(msgpack.packb(encoded.model_dump(mode="json"), use_bin_type=True))
        LOGGER.debug("Persisted skill %r → %s", encoded.skill_name, path)

    # ------------------------------------------------------------------
    # Internal helpers
    # ------------------------------------------------------------------

    def _load_or_encode(self, skill_name: str) -> EncodedSkill | None:
        cached = self._load_persisted(skill_name)
        if cached is not None:
            self._cache[skill_name] = cached
            return cached
        skill_path = self._skills_dir / f"{skill_name}.md"
        if not skill_path.is_file():
            return None
        return self.encode(skill_path)

    def _load_persisted(self, skill_name: str) -> EncodedSkill | None:
        path = self._memory_root / "skills" / f"{skill_name}.msgpack"
        if not path.is_file():
            return None
        try:
            raw = msgpack.unpackb(path.read_bytes(), raw=False)
            return EncodedSkill.model_validate(raw)
        except Exception as exc:
            LOGGER.warning("Failed to load skill %r: %s", skill_name, exc)
            return None
