"""
theatre_dispatch.py
=======================
Auto discovery command dispatcher.

C++ calls theatre_dispatch with a b64 string, where the b64 string is a
base 64 encoded JSON payload in the format of:
    {
        "cmd": "theatre_command_name",
        "args": [...],
        "kwargs": {...}
    }

Using base64 means C++ never has to worry about escaping special characters in the JSON, and we can
easily decode the payload in Python.

Typed values
------------
Python primitives (str, int, float, bool, list, dict) are passed through
as-is.  Values that map to USD Gf types carry a "__type__" discriminator:
 
    vec3    → Gf.Vec3f / Gf.Vec3d
    quatf   → Gf.Quatf
    transform → (location, rotation-as-quatf, scale) tuple, passed to
                the handler as separate keyword arguments

Time-sample dicts arrive as {str frame: typed-value}; orchestrators that
need int-keyed time samples coerce keys themselves (see save_animation).
Adding a new type is a one-liner in _DECODERS.
 
Return values
-------------
Handlers return a Python value (or None).  The dispatcher JSON-serialises
the result, which the C++ side receives as CmdEx.CommandResult — no quote
stripping required.
"""

from __future__ import annotations

import base64
import importlib
import json
import pkgutil
from typing import Any, Callable
import os, sys


PYTHON_CRASH_FILE_PREFIX = "TheatrePythonCrash-"   # + <pid>.log; C++ twin: FTheatreModule::StartupModule
_PYTHON_CRASH_KEEP_DAYS = 14


def _open_crash_trace_fd(path: str) -> int:
    """A write fd for `path` that UE's crash handler may MOVE while it is open. The handler moves every file
    registered with FGenericCrashContext::AddFile into the crash folder, and Windows refuses to rename a file
    whose open handle lacks FILE_SHARE_DELETE (Python's open() never asks for it): the move would retry for
    5 s inside the crash handler and then leave the file behind."""
    if os.name != "nt":
        return os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644)
    import ctypes
    import msvcrt
    from ctypes import wintypes
    create = ctypes.WinDLL("kernel32", use_last_error=True).CreateFileW
    create.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD,
                       wintypes.DWORD, wintypes.HANDLE]
    create.restype = wintypes.HANDLE
    generic_write, share_all, create_always, attr_normal = 0x40000000, 0x7, 2, 0x80
    handle = create(path, generic_write, share_all, None, create_always, attr_normal, None)
    if handle in (None, wintypes.HANDLE(-1).value):
        raise ctypes.WinError(ctypes.get_last_error())
    return msvcrt.open_osfhandle(handle, os.O_WRONLY)


def _enable_python_crash_trace() -> None:
    """On a native crash inside Python (access violation), write every thread's Python stack to
    <project>/Saved/Logs/TheatrePythonCrash-<pid>.log before UE's crash reporter runs. The minidump cannot
    name a Python line (the convoy Play / Record crashes of 2026-11-17 were only diagnosed - a failing CPU -
    from this trace). One file per session; the Theatre module registers the same path with the crash
    context, so the crash reporter attaches it to the report. On Windows faulthandler also writes on a
    first-chance access violation that is later handled (harmless noise); it never changes what happens to
    the exception."""
    import faulthandler
    if faulthandler.is_enabled():
        return
    try:
        import glob
        import time
        import unreal
        log_dir = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_log_dir())
        stale = time.time() - _PYTHON_CRASH_KEEP_DAYS * 86400
        for old in glob.glob(os.path.join(log_dir, PYTHON_CRASH_FILE_PREFIX + "*.log")):
            try:
                if os.path.getmtime(old) < stale:
                    os.remove(old)
            except OSError:
                pass
        fd = _open_crash_trace_fd(os.path.join(log_dir, f"{PYTHON_CRASH_FILE_PREFIX}{os.getpid()}.log"))
        os.write(fd, f"=== session {time.strftime('%Y-%m-%d %H:%M:%S')} pid {os.getpid()} ===\n".encode())
        faulthandler.enable(file=fd, all_threads=True)
        globals()["_crash_trace_fd"] = fd   # never closed: faulthandler writes to it at the crash
    except Exception:
        pass  # outside the editor (tests, tools) there is nothing to hook


_enable_python_crash_trace()

# pxr is lazily imported in _decode so that this module can be
# imported where pxr is not currently on sys.path without throwing an ImportError.
_pxr_imported = False


def _import_pxr():
    global _pxr_imported
    if not _pxr_imported:
        global Gf, Usd, Sdf, Vt
        from pxr import Gf, Usd, Sdf, Vt
        _pxr_imported = True


def _decode_vec3(value: dict[str, Any]) -> Any:
    _import_pxr()
    return Gf.Vec3f(value["x"], value["y"], value["z"])


def _decode_quatf(value: dict[str, Any]) -> Any:
    _import_pxr()
    return Gf.Quatf(value["w"], Gf.Vec3f(value["x"], value["y"], value["z"]))


def _decode_transform(value: dict[str, Any]) -> dict:
    _import_pxr()
    return {
        "location": _decode(value["location"]),
        "rotation": _decode(value["rotation"]),
        "scale": _decode(value["scale"]),
    }

# Maps the __type__ tag to a decoder function
_DECODERS: dict[str, Callable[[dict], Any]] = {
    "vec3": _decode_vec3,
    "quatf": _decode_quatf,
    "transform": _decode_transform,
}


def _decode(value: Any) -> Any:
    """
    Recursively decode a JSON value into its python/USD equivalent.
    Plain JSON types (str, int, float, bool) are returned as-is.
    Lists are decoded element-wise.
    Dicts with a "__type__" key are dispatched to the appropriate decoder.
    """
    if isinstance(value, list):
        return [_decode(v) for v in value]
    
    if isinstance(value, dict):
        type_tag = value.get("__type__")
        if type_tag is not None:
            decoder = _DECODERS.get(type_tag)
            if decoder is None:
                raise ValueError(f"Unknown type tag: {type_tag}")
            return decoder(value)
        
        # Plain dict -> (timesamples, string keys)
        return {k: _decode(v) for k, v in value.items()}
    
    return value  # str, int, float, bool are returned as-is


# Auto-Discovery
_LIBS = ("primlib", "animlib", "assetlib", "stagelib", "querylib")
_COLLISION_SENTINEL = object()                  # used to detect if a command is already registered by a previous import

_CMD_TO_DOTTED: dict[str, Any] = {}             # "add_camera" -> "theatre_py.python.primlib.add_camera" | _COLLISION_SENTINEL
_NAMESPACED:    dict[str, str] = {}             # "primlib.add_camera" -> "theatre_py.python.primlib.add_camera"
_LOADED:        dict[str, Callable] = {}        # cmd -> resolved <callable> (lazy)
_COLLISIONS:    dict[str, list[str]] = {}       


_UPLUGIN_PATH = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..",
                                              "Theatre.uplugin"))


def theatre_build(uplugin_path: str = _UPLUGIN_PATH) -> int:
    """This Theatre build's number: the integer "Version" of Theatre.uplugin (Content/Python/scripts -> plugin root).
    Raises RuntimeError when it cannot be read: a build that cannot say what it is cannot check compatibility."""
    try:
        with open(uplugin_path, encoding="utf-8-sig") as handle:
            version = json.load(handle).get("Version")
    except (OSError, ValueError) as exc:
        raise RuntimeError(f"theatre_dispatch: cannot read the Theatre build number from {uplugin_path}: {exc}") from exc
    if isinstance(version, bool) or not isinstance(version, int):
        raise RuntimeError(f"theatre_dispatch: {uplugin_path} has no integer \"Version\" (got {version!r})")
    return version


def _check_theatre_py_compat(uplugin_path: str = _UPLUGIN_PATH) -> None:
    """Refuse to load a theatre_py that does not support this Theatre build (lead ruling 2026-11-11, doc 115 section 9
    ruling 6: theatre_py is patched and shipped on its own, so it declares the builds it supports). A theatre_py with no
    declaration predates the rule and is refused too."""
    try:
        from theatre_py.python.utils import theatre_compat
    except ImportError as exc:
        raise RuntimeError(
            "theatre_dispatch: the theatre_py at THEATRE_PY_API declares no supported Theatre builds "
            "(theatre_py/python/utils/theatre_compat.py is missing): it is older than this Theatre build. Install the "
            f"theatre_py that ships with this build. ({exc})") from exc
    theatre_compat.check_theatre_build(theatre_build(uplugin_path))


def _build_index() -> None:
    """
    Scan each lib subpackage for dipatchable modules.
    Does NOT execute module bodies; pkgutil.iter_modules is filesystem-only.
    """
    _CMD_TO_DOTTED.clear()
    _NAMESPACED.clear()
    _LOADED.clear()
    _COLLISIONS.clear()
    
    # Adding in the external location for the theatre python api.
    ttr_py_api_loc = os.environ.get("THEATRE_PY_API")#, "C:/theatre/theatre_py")
    print(f"theatre_dispatch: adding theatre python api location to sys.path: {ttr_py_api_loc}")
    if not ttr_py_api_loc:
        raise ValueError("theatre_dispatch: THEATRE_PY_API environment variable is not set")

    if ttr_py_api_loc not in sys.path:
        sys.path.append(ttr_py_api_loc)

    _check_theatre_py_compat()

    for lib in _LIBS:
        try:
            pkg = importlib.import_module(f"theatre_py.python.{lib}")
        except ModuleNotFoundError:
            print(f"theatre_dispatch: warning: could not import library 'theatre_py.python.{lib}'; skipping")
            continue
        for modinfo in pkgutil.iter_modules(pkg.__path__):
            name = modinfo.name
            if name.startswith("_"):
                continue
            dotted = f"theatre_py.python.{lib}.{name}"
            _NAMESPACED[f"{lib}.{name}"] = dotted

            current = _CMD_TO_DOTTED.get(name)
            if current is None:
                _CMD_TO_DOTTED[name] = dotted
            elif current is _COLLISION_SENTINEL:
                _COLLISIONS[name].append(dotted)
            else:
                _COLLISIONS[name] = [current, dotted]
                _CMD_TO_DOTTED[name] = _COLLISION_SENTINEL


def _resolve(cmd: str) -> Callable:
    fn = _LOADED.get(cmd)
    if fn is not None:
        return fn
    
    dotted: Any = _NAMESPACED.get(cmd)
    if dotted is None:
        bare = _CMD_TO_DOTTED.get(cmd)
        if bare is _COLLISION_SENTINEL:
            candidates = _COLLISIONS.get(cmd, [])
            raise ValueError(
                f"theatre_dispatch: ambiguous command '{cmd}'; use 'lib.cmd' form. Candidates: {candidates}"
            )
        if bare is None:
            raise ValueError(f"theatre_dispatch: unknown command '{cmd}'")
        dotted = bare

    module = importlib.import_module(dotted)
    fn_name = cmd.split(".")[-1]
    fn = getattr(module, fn_name, None)
    if not callable(fn):
        raise ValueError(f"theatre_dispatch: '{dotted}' does not resolve to a callable '{fn_name}'")
    _LOADED[cmd] = fn
    return fn


_build_index() 


# Auto-generate theatre_api.pyi when any lib modules is newer than the stub.
# The stub is committed to git; devs see diffs when the surface changes.
try:
    from scripts.tools.gen_theatre_api import is_stale, generate as _gen_api
    if is_stale():
        _gen_api()
except Exception as _e:
    print(f"theatre_dispatch: stub generation skipped: {_e}")


_QUIET_CMDS = frozenset({"fetch_assets_poll", "assetlib.fetch_assets_poll",
                         "get_chat_token_poll", "assetlib.get_chat_token_poll",
                         "register_dressing_poll", "assetlib.register_dressing_poll",
                         "get_dressing_proposal", "querylib.get_dressing_proposal"})
"""Commands polled on a timer; not echoed per call (see theatre_dispatch)."""


def theatre_dispatch(b64_payload: str) -> str:
    """
    Decode the base64-encoded JSON payload, dispatch to the appropriate handler, 
    and return the result as a JSON string.
    """
    json_str = base64.b64decode(b64_payload).decode("utf-8")
    payload = json.loads(json_str)

    cmd = payload["cmd"]
    args = payload.get("args", [])
    kwargs = payload.get("kwargs", {})

    # Diagnostic: every call (agent, smoke test, console) shows up in the UE
    # Python log. Helpful for debugging "what did the agent actually pass?".
    # Except the asset library's background-fetch poll (4 calls/s while a fetch
    # runs); its outcome is logged once by the C++ side (LogTheatreAssetLibrary).
    if cmd not in _QUIET_CMDS:
        print(f"[theatre_dispatch] {cmd}  args={args}  kwargs={kwargs}")

    handler = _resolve(cmd)

    decoded_args = [_decode(a) for a in args]
    decoded_kwargs: dict[str, Any] = {}
    for k, v in kwargs.items():
        decoded = _decode(v)
        if isinstance(v, dict) and v.get("__type__") == "transform":
            # Transform values expand into loc/rot/scale kwargs
            decoded_kwargs.update(decoded)
        else:
            decoded_kwargs[k] = decoded

    result = handler(*decoded_args, **decoded_kwargs)
    if result is None:
        return ""
    if isinstance(result, str):
        return result
    return json.dumps(result)


# ---------------------------------------------------------------------------
# Agent entry point
# ---------------------------------------------------------------------------

REFUSED_PREFIX = "THEATRE_REFUSED:"
"""Leads the string theatre_dispatch_agent returns for a refused call. TheatreAgentBridge.cpp
matches it (after the repr quote the bridge adds) and answers {"ok": false, "error": ...}.
Keep the two in sync. A raised exception cannot carry the message: ExecPythonCommandEx only
reports failure as a bool."""


def _canonical_cmd(cmd: str) -> str:
    """`lib.cmd` form of `cmd`. A bare name resolves through the index, so `get_prim_bounds`
    and `primlib.get_prim_bounds` are judged identically. Unknown/ambiguous stays as given:
    the guard then treats it as a write and the dispatch raises its own error."""
    if "." in cmd:
        return cmd
    dotted = _CMD_TO_DOTTED.get(cmd)
    if isinstance(dotted, str):
        return f"{dotted.split('.')[-2]}.{cmd}"
    return cmd


def _bound_arguments(cmd: str, args: list, kwargs: dict) -> dict[str, Any]:
    """Parameter name -> value, so a POSITIONAL cam_name/stage_path is seen like a keyword one.
    Empty if the call does not bind: the real dispatch will raise the TypeError."""
    import inspect
    try:
        return dict(inspect.signature(_resolve(cmd)).bind_partial(*args, **kwargs).arguments)
    except (TypeError, ValueError):
        return {}


def _agent_refusal(cmd: str) -> str | None:
    """A handler module that declares THEATRE_AGENT_REFUSED = "<why>" is user-only: theatre_dispatch_agent refuses
    it (e.g. animlib.accept_blocking_proposal -- the user accepts a Blocking proposal, never an agent; doc 80 R1).
    Unknown/ambiguous commands return None here; the real dispatch raises its own error for them."""
    try:
        fn = _resolve(cmd)
    except ValueError:
        return None
    module = sys.modules.get(getattr(fn, "__module__", "") or "")
    reason = getattr(module, "THEATRE_AGENT_REFUSED", None)
    return str(reason) if reason else None


def theatre_dispatch_agent(b64_payload: str) -> str:
    """Entry for callers that are agents (everything arriving over the /exec bridge, i.e. MCP and
    the agent host). Refuses a write to the scene camera cam_<scope> BEFORE dispatching, then calls
    theatre_dispatch. Theatre's own C++ and the Python bake use theatre_dispatch / the handlers
    directly and are never blocked.

    A refusal returns REFUSED_PREFIX + message; nothing was changed. See
    theatre_py/python/utils/scene_camera.py for the rule."""
    from theatre_py.python.utils import scene_camera

    payload = json.loads(base64.b64decode(b64_payload).decode("utf-8"))
    cmd = payload["cmd"]
    args = payload.get("args") or []
    kwargs = payload.get("kwargs") or {}
    canonical = _canonical_cmd(cmd)
    refused = _agent_refusal(cmd)
    if refused:
        print(f"[theatre_dispatch_agent] {cmd}  refused: {refused}")
        return f"{REFUSED_PREFIX} {cmd}: {refused}"
    try:
        scene_camera.check(canonical, [args, kwargs])
        if not scene_camera.is_read(canonical):
            def _list_cameras(stage_path: str):
                return _resolve("querylib.list_cameras_on_stage")(stage_path)
            scene_camera.check_names(canonical, _bound_arguments(cmd, args, kwargs), _list_cameras)
    except scene_camera.SceneCameraRefused as refusal:
        print(f"[theatre_dispatch_agent] {cmd}  {refusal}")
        return f"{REFUSED_PREFIX} {refusal}"
    # A raised exception reaches the bridge only as a traceback, of which it keeps the LAST line: a multi-line
    # message (propose_ops' integrity refusal lists its problems above its advice) lost everything but the
    # advice, and the choreoGRAPH agent bisected blind until its call cap. Return the whole message instead,
    # on one line (the bridge repr-quotes the result), in the traceback's "module.Type: message" form.
    try:
        return theatre_dispatch(b64_payload)
    except Exception as exc:
        import traceback
        traceback.print_exc()
        kind = type(exc)
        name = kind.__qualname__ if kind.__module__ == "builtins" else f"{kind.__module__}.{kind.__qualname__}"
        message = " | ".join(line.strip() for line in str(exc).splitlines() if line.strip())
        return f"{REFUSED_PREFIX} {name}: {message}"
