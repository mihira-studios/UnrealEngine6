from __future__ import annotations

from datetime import datetime
from enum import Enum

from pydantic import BaseModel


class SkillSectionType(str, Enum):
    RULES = "rules"
    KNOWLEDGE = "knowledge"
    OPERATIONS = "operations"


class SkillSection(BaseModel):
    section_type: SkillSectionType
    name: str
    entries: list[str]


class EncodedSkill(BaseModel):
    skill_name: str
    schema_version: int = 1
    sections: list[SkillSection]
    source_digest: str          # SHA-256 of source .md — stale when changed
    encoded_at: datetime
