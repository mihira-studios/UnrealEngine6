import httpx
import pytest
import respx

from theatre_mcp.server import (
    BRIDGE_TOKEN_HEADER,
    TheatreBridgeTokenError,
    _forward_to_bridge,
    load_bridge_token,
    resolve_bridge_token_path,
)

BRIDGE_URL = "http://localhost:7878"


# --- load_bridge_token (mirrors test_key.py) ---


def test_loads_from_env_path(tmp_path, monkeypatch):
    token_file = tmp_path / "token.txt"
    token_file.write_text("bridge-secret-abc123\n", encoding="utf-8")
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(token_file))

    assert load_bridge_token() == "bridge-secret-abc123"


def test_strips_surrounding_whitespace(tmp_path, monkeypatch):
    token_file = tmp_path / "token.txt"
    token_file.write_text("  \tbridge-secret-xyz\n\n  ", encoding="utf-8")
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(token_file))

    assert load_bridge_token() == "bridge-secret-xyz"


def test_missing_file_raises(tmp_path, monkeypatch):
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(tmp_path / "nope.txt"))

    with pytest.raises(TheatreBridgeTokenError, match="not found"):
        load_bridge_token()


def test_empty_file_raises(tmp_path, monkeypatch):
    token_file = tmp_path / "empty.txt"
    token_file.write_text("   \n\t\n", encoding="utf-8")
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(token_file))

    with pytest.raises(TheatreBridgeTokenError, match="empty"):
        load_bridge_token()


def test_resolve_path_default_when_unset(monkeypatch):
    monkeypatch.delenv("THEATRE_BRIDGE_TOKEN_FILE", raising=False)
    p = resolve_bridge_token_path()
    assert p.name == ".theatre_bridge_token"
    # Default sits inside Tools/AgentHost — the same file the C++ bridge reads.
    assert p.parent.name == "AgentHost"


# --- _forward_to_bridge attaches the auth header ---


@pytest.fixture
def token_env(tmp_path, monkeypatch):
    token_file = tmp_path / "token.txt"
    token_file.write_text("bridge-secret-abc123\n", encoding="utf-8")
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(token_file))
    return token_file


@pytest.mark.asyncio
async def test_forward_attaches_token_header(token_env):
    with respx.mock:
        route = respx.post(f"{BRIDGE_URL}/exec").mock(
            return_value=httpx.Response(200, json={"ok": True, "result": "done"})
        )
        async with httpx.AsyncClient() as client:
            result = await _forward_to_bridge(client, BRIDGE_URL, "primlib.add_camera", {"name": "cam"})

    assert result == "done"
    sent = route.calls.last.request
    assert sent.headers[BRIDGE_TOKEN_HEADER] == "bridge-secret-abc123"


@pytest.mark.asyncio
async def test_forward_missing_token_raises_before_sending(tmp_path, monkeypatch):
    monkeypatch.setenv("THEATRE_BRIDGE_TOKEN_FILE", str(tmp_path / "nope.txt"))
    with respx.mock:
        route = respx.post(f"{BRIDGE_URL}/exec")
        async with httpx.AsyncClient() as client:
            with pytest.raises(TheatreBridgeTokenError, match="not found"):
                await _forward_to_bridge(client, BRIDGE_URL, "primlib.add_camera", {"name": "cam"})
        # Fail-closed: no request left the client without the header.
        assert not route.called


@pytest.mark.asyncio
async def test_forward_auth_rejection_names_token_file(token_env):
    with respx.mock:
        respx.post(f"{BRIDGE_URL}/exec").mock(return_value=httpx.Response(401))
        async with httpx.AsyncClient() as client:
            with pytest.raises(RuntimeError, match="rejected auth"):
                await _forward_to_bridge(client, BRIDGE_URL, "primlib.add_camera", {"name": "cam"})
