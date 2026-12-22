from __future__ import annotations

from agents.stats import TurnStats, _agent_from_action_id


def test_observe_delegate_records_agent():
    s = TurnStats()
    s.observe_event({"type": "delegate", "parent": "jeeves", "child": "dunia"})
    assert "dunia" in s.agents_in_order


def test_observe_plan_records_agent():
    s = TurnStats()
    s.observe_event({"type": "plan", "agent": "niepce", "proposals": 1})
    assert s.agents_in_order == ["niepce"]


def test_exec_step_success_increments_proposals_and_tool():
    s = TurnStats()
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.niepce.0.0",
        "tool": "primlib.add_camera",
        "status": "success",
    })
    assert s.proposals_succeeded == 1
    assert s.tool_invocations == 1
    assert s.tool_by_name["primlib.add_camera"] == 1
    assert s.tool_by_agent["niepce"]["primlib.add_camera"] == 1


def test_exec_step_failed_records_failure_bucket():
    s = TurnStats()
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.dunia.1.0",
        "tool": "querylib.list_prims",
        "status": "failed",
        "error_kind": "bridge_error",
        "error": "bad path",
    })
    assert s.proposals_failed == 1
    assert s.tool_failures["querylib.list_prims"] == 1


def test_exec_step_skipped_records_skipped_bucket():
    s = TurnStats()
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.niepce.0.1",
        "tool": "primlib.set_camera_intrinsics",
        "status": "skipped",
    })
    assert s.proposals_skipped == 1
    assert s.tool_skipped["primlib.set_camera_intrinsics"] == 1


def test_exec_step_intermediate_states_ignored():
    s = TurnStats()
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.niepce.0.0",
        "tool": "primlib.add_camera",
        "status": "running",
    })
    assert s.tool_invocations == 0
    assert s.proposals_succeeded == 0


def test_capability_gap_recorded():
    s = TurnStats()
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.dunia.0.0",
        "status": "failed",
        "error_kind": "capability_gap",
        "error": "Lumiere not wired",
    })
    assert "Lumiere not wired" in s.capability_gaps


def test_record_llm_aggregates_per_agent_and_total():
    s = TurnStats()
    s.record_llm("jeeves", 100, 20, 120)
    s.record_llm("jeeves", 50, 10, 60)
    s.record_llm("niepce", 200, 30, 230)
    assert s.llm_total_invocations == 3
    assert s.llm_input_tokens == 350
    assert s.llm_output_tokens == 60
    assert s.llm_total_tokens == 410
    assert s.llm_by_agent["jeeves"].invocations == 2
    assert s.llm_by_agent["niepce"].input_tokens == 200


def test_agent_order_is_first_seen():
    s = TurnStats()
    s.record_agent("dunia")
    s.record_agent("niepce")
    s.record_agent("dunia")  # duplicate, ignored
    assert s.agents_in_order == ["dunia", "niepce"]


def test_to_dict_round_trip_includes_all_sections():
    s = TurnStats()
    s.record_llm("dunia", 100, 20, 120)
    s.observe_event({
        "type": "exec_step",
        "action_id": "turn_T1.dunia.0.0",
        "tool": "querylib.list_prims",
        "status": "success",
    })
    d = s.to_dict()
    assert d["llm"]["invocations"] == 1
    assert d["llm"]["by_agent"]["dunia"]["total_tokens"] == 120
    assert d["tools"]["invocations"] == 1
    assert d["tools"]["by_agent"]["dunia"]["querylib.list_prims"] == 1
    assert d["execution"]["succeeded"] == 1
    assert "wall_clock_ms" in d


def test_agent_from_action_id_parses_compiler_format():
    assert _agent_from_action_id("turn_20260512T120000123456Z_ABC.niepce.0.0") == "niepce"
    assert _agent_from_action_id("") == ""
    assert _agent_from_action_id("malformed") == ""


def test_format_human_is_nonempty_and_has_marker():
    s = TurnStats()
    s.record_llm("jeeves", 100, 20, 120)
    out = s.format_human()
    assert "[stats]" in out
    assert "LLM:" in out
