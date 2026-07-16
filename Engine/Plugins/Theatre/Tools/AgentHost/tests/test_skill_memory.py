"""
Tests: SkillMemory encode/decode, stale detection, load_for_agent, section parsing.
"""

from __future__ import annotations

import hashlib

import pytest

from agents.schemas.skill_memory import EncodedSkill, SkillSectionType
from agents.skill_memory import SkillMemory, _parse_skill_md

_FULL_SKILL = """\
# Test Skill

## Rules

- Never convert coordinates manually.
- Always use UE world space on the agent surface.

## Knowledge

- UE world is Z-up, centimeters.
- Camera local +X is forward.

## Operations

### apply_lookat
1. Resolve source prim SdfPath.
2. Call set_prim_lookat with preserve_up=True.
3. Verify the orient op was written.

## Ignored Section

This prose paragraph should be silently discarded.
"""

_MINIMAL_SKILL = """\
## Rules

- One rule only.

## Knowledge

- One fact only.
"""


# ---------------------------------------------------------------------------
# Parsing
# ---------------------------------------------------------------------------

class TestParsing:
    def test_rules_extracted(self):
        sections = _parse_skill_md(_FULL_SKILL)
        rule_secs = [s for s in sections if s.section_type == SkillSectionType.RULES]
        assert len(rule_secs) == 1
        assert len(rule_secs[0].entries) == 2
        assert "Never convert coordinates manually." in rule_secs[0].entries

    def test_knowledge_extracted(self):
        sections = _parse_skill_md(_FULL_SKILL)
        know_secs = [s for s in sections if s.section_type == SkillSectionType.KNOWLEDGE]
        assert len(know_secs) == 1
        assert len(know_secs[0].entries) == 2

    def test_operations_extracted_with_name(self):
        sections = _parse_skill_md(_FULL_SKILL)
        op_secs = [s for s in sections if s.section_type == SkillSectionType.OPERATIONS]
        assert len(op_secs) == 1
        assert op_secs[0].name == "apply_lookat"
        assert len(op_secs[0].entries) == 3

    def test_unknown_section_ignored(self):
        sections = _parse_skill_md(_FULL_SKILL)
        section_names = [s.name.lower() for s in sections]
        assert "ignored section" not in section_names

    def test_prose_not_in_entries(self):
        sections = _parse_skill_md(_FULL_SKILL)
        all_entries = [e for s in sections for e in s.entries]
        assert not any("prose" in e.lower() for e in all_entries)
        assert not any("silently" in e.lower() for e in all_entries)

    def test_entry_order_preserved(self):
        sections = _parse_skill_md(_FULL_SKILL)
        rules = next(s for s in sections if s.section_type == SkillSectionType.RULES)
        assert rules.entries[0].startswith("Never")
        assert rules.entries[1].startswith("Always")


# ---------------------------------------------------------------------------
# Encode / decode round-trip
# ---------------------------------------------------------------------------

class TestEncodeDecodeRoundTrip:
    def test_encode_sets_correct_metadata(self, tmp_path):
        path = tmp_path / "coord.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem = SkillMemory(skills_dir=tmp_path)
        encoded = mem.encode(path)

        assert encoded.skill_name == "coord"
        assert encoded.schema_version == 1
        assert encoded.source_digest == hashlib.sha256(path.read_bytes()).hexdigest()
        assert len(encoded.sections) >= 3

    def test_decode_contains_rule_entries(self, tmp_path):
        path = tmp_path / "test.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem = SkillMemory(skills_dir=tmp_path)
        fragment = mem.decode(mem.encode(path))
        assert "Never convert coordinates manually." in fragment

    def test_decode_contains_operation_steps(self, tmp_path):
        path = tmp_path / "test.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem = SkillMemory(skills_dir=tmp_path)
        fragment = mem.decode(mem.encode(path))
        assert "apply_lookat" in fragment
        assert "Resolve source prim SdfPath." in fragment

    def test_decode_strips_prose(self, tmp_path):
        path = tmp_path / "test.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem = SkillMemory(skills_dir=tmp_path)
        fragment = mem.decode(mem.encode(path))
        assert "prose paragraph" not in fragment
        assert "Ignored Section" not in fragment

    def test_decode_has_numbered_steps_for_operations(self, tmp_path):
        path = tmp_path / "test.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem = SkillMemory(skills_dir=tmp_path)
        fragment = mem.decode(mem.encode(path))
        assert "1. Resolve source prim SdfPath." in fragment


# ---------------------------------------------------------------------------
# Stale detection
# ---------------------------------------------------------------------------

class TestStaleDetection:
    def test_stale_when_nothing_persisted(self, tmp_path):
        path = tmp_path / "coord.md"
        path.write_text(_MINIMAL_SKILL)
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        assert mem.is_stale("coord", path)

    def test_not_stale_after_encode(self, tmp_path):
        path = tmp_path / "coord.md"
        path.write_text(_MINIMAL_SKILL)
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        mem.encode(path)  # populates in-memory cache
        assert not mem.is_stale("coord", path)

    def test_stale_after_file_changes(self, tmp_path):
        path = tmp_path / "coord.md"
        path.write_text(_MINIMAL_SKILL)
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        mem.encode(path)
        path.write_text(_MINIMAL_SKILL + "\n- An extra rule was added.")
        assert mem.is_stale("coord", path)


# ---------------------------------------------------------------------------
# load_for_agent
# ---------------------------------------------------------------------------

class TestLoadForAgent:
    def _write(self, tmp_path, name: str, content: str) -> None:
        (tmp_path / f"{name}.md").write_text(content, encoding="utf-8")

    def test_concatenates_multiple_skills(self, tmp_path):
        self._write(tmp_path, "skill_a", "## Rules\n\n- Rule A.\n\n## Knowledge\n\n- Fact A.\n")
        self._write(tmp_path, "skill_b", "## Rules\n\n- Rule B.\n\n## Knowledge\n\n- Fact B.\n")
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        result = mem.load_for_agent("jeeves", ["skill_a", "skill_b"])
        assert "skill_a" in result
        assert "skill_b" in result
        assert "Rule A." in result
        assert "Rule B." in result

    def test_missing_skill_skipped_gracefully(self, tmp_path):
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        result = mem.load_for_agent("jeeves", ["does_not_exist"])
        assert result == ""

    def test_empty_skill_list_returns_empty_string(self, tmp_path):
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        assert mem.load_for_agent("jeeves", []) == ""

    def test_skills_separated_by_divider(self, tmp_path):
        self._write(tmp_path, "sk1", "## Rules\n\n- X.\n\n## Knowledge\n\n- Y.\n")
        self._write(tmp_path, "sk2", "## Rules\n\n- A.\n\n## Knowledge\n\n- B.\n")
        mem = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        result = mem.load_for_agent("test", ["sk1", "sk2"])
        assert "---" in result


# ---------------------------------------------------------------------------
# Persistence (msgpack round-trip)
# ---------------------------------------------------------------------------

class TestPersistence:
    def test_persist_and_reload(self, tmp_path):
        path = tmp_path / "coord.md"
        path.write_text(_FULL_SKILL, encoding="utf-8")
        mem1 = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        encoded = mem1.encode(path)
        mem1.persist(encoded)

        # Fresh instance — no in-memory cache.
        mem2 = SkillMemory(skills_dir=tmp_path, memory_root=tmp_path)
        result = mem2.load_for_agent("test", ["coord"])
        assert "Never convert coordinates manually." in result
