"""Theatre MCP server — exposes Content/Python/scripts dispatch commands as MCP tools.

`wire` is import-cheap (stdlib only) and re-exported eagerly. The server
module pulls in httpx + mcp; import it explicitly when you need it:

    from theatre_mcp.server import build_server, main
"""

from . import wire

__all__ = ["wire"]
