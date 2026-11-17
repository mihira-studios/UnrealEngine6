import json
import socket
import urllib.parse

import pytest

from maya_previz_export.core.context import (
    NeedsPick, Refusal, Resolved, WarehouseClient, WarehouseError, WarehouseUnreachable,
    resolve_context,
)


class FakeWH:
    def __init__(self, codes=("alpha", "beta"), exc=None):
        self.codes, self.exc = codes, exc

    def list_project_codes(self):
        if self.exc:
            raise self.exc
        return list(self.codes)


def go(env=None, stored=None, scopes=("sc_01",), wh=None, shots=None, picks=None):
    return resolve_context(env or {}, stored, scopes, wh or FakeWH(), shots, picks or {})


def test_happy_rez_full():
    r = go(env={"MVL_PROJECT": "alpha", "MVL_SCOPE": "sc_01", "MVL_CONTAINER": "sh010"})
    assert r == Resolved("alpha", "sc_01", "sh010", "shot",
                         {"scope": "scene", "project": "env", "container": "env", "target": "env"})


def test_happy_stored():
    r = go(stored={"project": "beta", "scope": "sc_01", "container": "sh020", "target": "shot"})
    assert isinstance(r, Resolved) and (r.project, r.container) == ("beta", "sh020")
    assert r.sources["project"] == "stored"


def test_happy_picks_shot():
    r = go(picks={"project": "alpha", "target": "shot", "container": "sh030"}, shots=("sh030", "sh040"))
    assert isinstance(r, Resolved) and r.sources["container"] == "pick" and r.sources["project"] == "pick"


def test_happy_sequence_layout_pick():
    r = go(picks={"project": "alpha", "target": "sequence_layout"})
    assert r == Resolved("alpha", "sc_01", None, "sequence_layout",
                         {"scope": "scene", "project": "pick", "target": "pick"})


def test_scene_scope_refusal():
    for scopes in ((), ("a", "b")):
        r = go(scopes=scopes)
        assert isinstance(r, Refusal) and r.reason_code == "SCENE_SCOPE"


def test_scope_mismatch_shows_both():
    r = go(env={"MVL_SCOPE": "sc_02"})
    assert r.reason_code == "SCOPE_MISMATCH" and r.values == {"env": "sc_02", "scene": "sc_01"}


def test_stored_scope_mismatch():
    r = go(stored={"project": "alpha", "scope": "sc_02"})
    assert r.reason_code == "STORED_SCOPE_MISMATCH"
    assert r.values == {"stored": "sc_02", "scene": "sc_01"} and "clear" in r.message


def test_project_mismatch():
    r = go(env={"MVL_PROJECT": "alpha"}, stored={"project": "beta", "scope": "sc_01"})
    assert r.reason_code == "PROJECT_MISMATCH" and r.values == {"env": "alpha", "stored": "beta"}


def test_warehouse_unreachable_never_proceeds_offline():
    r = go(env={"MVL_PROJECT": "alpha", "MVL_CONTAINER": "sh1"}, wh=FakeWH(exc=WarehouseUnreachable("down")))
    assert r.reason_code == "WAREHOUSE_UNREACHABLE"


def test_warehouse_error():
    assert go(wh=FakeWH(exc=WarehouseError("400"))).reason_code == "WAREHOUSE_ERROR"


def test_project_unknown():
    r = go(env={"MVL_PROJECT": "zzz"})
    assert r.reason_code == "PROJECT_UNKNOWN" and r.values["project"] == "zzz"


def test_needs_pick_project_sorted():
    r = go(wh=FakeWH(codes=("b", "a", "c")))
    assert r == NeedsPick("project", ("a", "b", "c"))


def test_pick_not_in_list_project_and_container():
    assert go(picks={"project": "nope"}).reason_code == "PICK_NOT_IN_LIST"
    r = go(env={"MVL_PROJECT": "alpha"}, picks={"target": "shot", "container": "free_text"}, shots=("sh1",))
    assert r.reason_code == "PICK_NOT_IN_LIST"
    r = go(env={"MVL_PROJECT": "alpha"}, picks={"target": "banana"})
    assert r.reason_code == "PICK_NOT_IN_LIST"


def test_empty_warehouse():
    assert go(wh=FakeWH(codes=())).reason_code == "WAREHOUSE_EMPTY"


def test_container_mismatch():
    r = go(env={"MVL_PROJECT": "alpha", "MVL_CONTAINER": "sh1"},
           stored={"project": "alpha", "scope": "sc_01", "container": "sh2"})
    assert r.reason_code == "CONTAINER_MISMATCH" and r.values == {"env": "sh1", "stored": "sh2"}


def test_target_mismatch_env_container_vs_stored_sequence_layout():
    r = go(env={"MVL_PROJECT": "alpha", "MVL_CONTAINER": "sh1"},
           stored={"project": "alpha", "scope": "sc_01", "target": "sequence_layout"})
    assert r.reason_code == "TARGET_MISMATCH"


def test_env_container_ignores_sequence_layout_pick():
    r = go(env={"MVL_PROJECT": "alpha", "MVL_CONTAINER": "sh1"}, picks={"target": "sequence_layout"})
    assert r.target == "shot"


def test_needs_pick_target_when_no_env_container():
    assert go(env={"MVL_PROJECT": "alpha"}) == NeedsPick("target", ("shot", "sequence_layout"))


def test_shot_source_undecided():
    r = go(env={"MVL_PROJECT": "alpha"}, picks={"target": "shot"}, shots=None)
    assert r.reason_code == "SHOT_SOURCE_UNDECIDED" and "MVL_CONTAINER" in r.message


def test_needs_pick_container():
    r = go(env={"MVL_PROJECT": "alpha"}, picks={"target": "shot"}, shots=("sh1", "sh2"))
    assert r == NeedsPick("container", ("sh1", "sh2"))


def test_stored_target_invalid():
    r = go(stored={"project": "alpha", "scope": "sc_01", "target": "weird"})
    assert r.reason_code == "STORED_TARGET_INVALID"


# --- WarehouseClient paging ------------------------------------------------------------------

def make_transport(rows, clamp, log=None, status=200):
    def t(url):
        q = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
        assert q["table"] == ["projects"]
        off, lim = int(q["offset"][0]), int(q["limit"][0])
        if log is not None:
            log.append(off)
        items = rows[off:off + min(lim, clamp)]
        return status, json.dumps({"items": items, "count": len(items)}).encode()
    return t


def rows(n):
    return [{"code": f"p{i:04d}", "name": "x"} for i in range(n)]


def client(t, **kw):
    return WarehouseClient(base_url="https://example.test/api/", transport=t, env={}, **kw)


def test_paging_clamped_server():
    log = []
    codes = client(make_transport(rows(506), 200, log)).list_project_codes()
    assert len(codes) == 506 and log == [0, 200, 400]


def test_paging_exact_multiple_needs_trailing_empty_page():
    log = []
    codes = client(make_transport(rows(400), 200, log)).list_project_codes()
    assert len(codes) == 400 and log == [0, 200, 400]


def test_paging_empty_first_page():
    assert client(make_transport([], 200)).list_project_codes() == []


def test_paging_small_total_needs_trailing_empty_page():
    # 3 rows could be "all of them" or "a clamp of 3": only an empty page proves it
    log = []
    assert len(client(make_transport(rows(3), 200, log)).list_project_codes()) == 3
    assert log == [0, 3]


def test_paging_runaway_guard():
    def endless(url):
        return 200, json.dumps({"items": [{"code": "x"}] * 5}).encode()
    with pytest.raises(WarehouseError, match="did not terminate"):
        client(endless).list_project_codes()


def test_runaway_guard_default_is_1000_pages():
    calls = []

    def endless(url):
        calls.append(url)
        return 200, json.dumps({"items": [{"code": "x"}]}).encode()
    with pytest.raises(WarehouseError):
        client(endless).list_project_codes()
    assert len(calls) == 1000


@pytest.mark.parametrize("status", [500, 502, 503])
def test_5xx_is_unreachable(status):
    with pytest.raises(WarehouseUnreachable):
        client(lambda u: (status, b"")).list_project_codes()


@pytest.mark.parametrize("exc", [TimeoutError("t"), socket.timeout("t"), ConnectionError("c")])
def test_transport_exception_is_unreachable(exc):
    def t(u):
        raise exc
    with pytest.raises(WarehouseUnreachable):
        client(t).list_project_codes()


@pytest.mark.parametrize("status", [400, 401, 403, 404])
def test_4xx_is_warehouse_error(status):
    with pytest.raises(WarehouseError):
        client(lambda u: (status, b"{}")).list_project_codes()


def test_bad_json_and_bad_shape():
    for body in (b"not json", b"[]", b'{"items": 3}', b"\xff\xfe"):
        with pytest.raises(WarehouseError):
            client(lambda u, b=body: (200, b)).list_project_codes()


def test_rows_without_code_skipped_and_dedup():
    r = [{"code": "a"}, {"name": "nocode"}, {"code": "a"}, {"code": ""}]
    assert client(make_transport(r, 200)).list_project_codes() == ["a"]


def test_base_url_resolution():
    assert WarehouseClient(env={"MVL_IMAGINARIUM_RECORDS_API": "https://x.test/v/"}).base_url == "https://x.test/v"
    assert WarehouseClient(env={}).base_url.startswith("https://v5djr21csh.execute-api.us-east-1.amazonaws.com/beta")
    assert not WarehouseClient(env={}).base_url.endswith("/")


def test_url_shape():
    seen = []

    def t(u):
        seen.append(u)
        return 200, b'{"items": []}'
    client(t).list_project_codes()
    assert seen == ["https://example.test/api/records?table=projects&limit=1000&offset=0"]


@pytest.mark.parametrize("blank", ["", "   ", "\t\n"])
def test_blank_env_vars_count_as_absent(blank):
    env = {"MVL_PROJECT": blank, "MVL_SCOPE": blank, "MVL_CONTAINER": blank}
    r = go(env=env, picks={"project": "alpha", "target": "shot", "container": "sh030"}, shots=("sh030",))
    assert isinstance(r, Resolved)
    assert r.sources["project"] == "pick" and r.sources["container"] == "pick"
    assert go(env=env, shots=("sh030",)) == NeedsPick("project", ("alpha", "beta"))


def test_env_container_never_yields_sequence_layout():
    env = {"MVL_PROJECT": "alpha", "MVL_CONTAINER": "sh010"}
    r = go(env=env, picks={"target": "sequence_layout"})
    assert isinstance(r, Resolved) and r.target == "shot"
    r2 = go(env=env, stored={"scope": "sc_01", "target": "sequence_layout"})
    assert isinstance(r2, Refusal)
    for res in (r, r2):
        assert getattr(res, "target", None) != "sequence_layout"
