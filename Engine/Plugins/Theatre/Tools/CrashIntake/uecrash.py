"""Read the crash report Unreal's CrashReportClient uploads to a DataRouterUrl, and summarise it for a person.

Wire format (engine source, Runtime/CrashReportCore/Private/CrashUpload.cpp, FCrashUploadToDataRouter):
POST <DataRouterUrl>?AppID=..&AppVersion=..&AppEnvironment=..&UploadType=crashreports&UserID=..
Content-Type application/octet-stream, body = ONE zlib stream of:

    header  'CR1' | DirectoryName (ansi[260]) | FileName (ansi[260]) | int32 UncompressedSize | int32 FileCount
    file*   int32 index | Filename (ansi[260]) | int32 byte count | bytes

ansi[N] = int32 length L (= max(len, N)) then L single bytes, zero padded. All integers little endian.
Pure standard library: no AWS here, so it is testable on any machine (test_uecrash.py).
"""

from __future__ import annotations

import re
import struct
import zlib
from dataclasses import dataclass, field
from xml.etree import ElementTree

MAX_UNCOMPRESSED = 512 * 1024 * 1024      # a crash folder is a few MB; refuse a zip bomb
MAX_FILES = 64
PYTHON_TRACE_PREFIX = "TheatrePythonCrash-"   # theatre_dispatch.py PYTHON_CRASH_FILE_PREFIX


class CrashFormatError(ValueError):
    pass


@dataclass
class CrashReport:
    directory: str
    archive_name: str
    files: dict = field(default_factory=dict)       # file name -> bytes, in upload order


class _Reader:
    def __init__(self, data: bytes):
        self.data, self.pos = data, 0

    def take(self, n: int) -> bytes:
        if n < 0 or self.pos + n > len(self.data):
            raise CrashFormatError(f"truncated crash archive (wanted {n} bytes at {self.pos} of {len(self.data)})")
        out = self.data[self.pos:self.pos + n]
        self.pos += n
        return out

    def int32(self) -> int:
        return struct.unpack("<i", self.take(4))[0]

    def ansi(self) -> str:
        return self.take(self.int32()).split(b"\0", 1)[0].decode("latin-1")


def decompress(body: bytes) -> bytes:
    d = zlib.decompressobj()
    try:
        out = d.decompress(body, MAX_UNCOMPRESSED)
        if d.unconsumed_tail:
            raise CrashFormatError(f"crash archive inflates past {MAX_UNCOMPRESSED} bytes")
        return out + d.flush()
    except zlib.error as exc:
        raise CrashFormatError(f"not a zlib stream: {exc}") from exc


def parse(body: bytes) -> CrashReport:
    r = _Reader(decompress(body))
    if r.take(3) != b"CR1":
        raise CrashFormatError("not an Unreal crash upload (no CR1 header)")
    report = CrashReport(directory=r.ansi(), archive_name=r.ansi())
    r.int32()                                       # uncompressed size, informative
    count = r.int32()
    if not 0 <= count <= MAX_FILES:
        raise CrashFormatError(f"implausible file count {count}")
    for _ in range(count):
        r.int32()                                   # index
        name = r.ansi()
        report.files[_safe_name(name)] = r.take(r.int32())
    return report


def build(directory: str, files: dict) -> bytes:
    """The inverse of parse(), byte for byte what the engine sends (tests, and a hand re-send of an old folder)."""
    def ansi(s: str, n: int = 260) -> bytes:
        raw = s.encode("latin-1")
        length = max(len(raw), n)
        return struct.pack("<i", length) + raw + b"\0" * (length - len(raw))

    body = b"".join(struct.pack("<i", i) + ansi(name) + struct.pack("<i", len(data)) + data
                    for i, (name, data) in enumerate(files.items()))
    header_len = 3 + 4 + 260 + 4 + 260 + 8
    header = (b"CR1" + ansi(directory) + ansi(directory + ".uecrash")
              + struct.pack("<ii", header_len + len(body), len(files)))
    return zlib.compress(header + body)


def _safe_name(name: str) -> str:
    base = re.split(r"[\\/]", name)[-1]
    if not base or base in (".", ".."):
        raise CrashFormatError(f"bad file name {name!r} in crash archive")
    return base


# -- the summary a person reads ---------------------------------------------------------------------------------------

def _context(report: CrashReport) -> dict:
    raw = report.files.get("CrashContext.runtime-xml")
    if not raw:
        return {}
    try:
        root = ElementTree.fromstring(raw)
    except ElementTree.ParseError:
        return {}
    props = root.find("RuntimeProperties")
    return {} if props is None else {child.tag: (child.text or "").strip() for child in props}


def _log(report: CrashReport) -> list[str]:
    for name, data in report.files.items():
        if name.lower().endswith(".log") and not name.startswith(PYTHON_TRACE_PREFIX):
            return data.decode("utf-8", "replace").splitlines()
    return []


def _python_trace(report: CrashReport) -> str:
    for name, data in report.files.items():
        if name.startswith(PYTHON_TRACE_PREFIX):
            text = data.decode("utf-8", "replace")
            return text if "Fatal Python error" in text or "fatal exception" in text else ""
    return ""


def _log_value(lines: list[str], key: str) -> str:
    for line in lines[:3000]:
        m = re.search(rf"LogInit: {key}: (.+)$", line)
        if m:
            return m.group(1).strip()
    return ""


def summarise(report: CrashReport, tail: int = 40) -> dict:
    ctx, lines = _context(report), _log(report)
    crash_at = next((i for i, l in enumerate(lines) if "=== Critical error: ===" in l), len(lines))
    callstack = [l.split("[Callstack]", 1)[1].strip() for l in lines[crash_at:] if "[Callstack]" in l]
    if not callstack:                      # the log copy is taken before the handler logs the stack
        callstack = [l.strip() for l in (ctx.get("PCallStack") or ctx.get("CallStack") or "").splitlines() if l.strip()]
    before = [l for l in lines[:crash_at] if "THEATRE-DIAG" not in l and l.strip()]
    last_cmd = next((l.split("[theatre_dispatch]", 1)[1].strip() for l in reversed(before)
                     if "[theatre_dispatch]" in l), "")
    return {
        "guid": ctx.get("CrashGUID") or report.directory,
        "error": ctx.get("ErrorMessage") or "(no error message)",
        "type": ctx.get("CrashType", ""),
        "computer": _log_value(lines, "Computer"),
        "user": _log_value(lines, "User") or ctx.get("UserName", ""),
        "engine": ctx.get("EngineVersion", ""),
        "install": ctx.get("BaseDir", ""),
        "command_line": ctx.get("CommandLine", ""),
        "seconds_up": ctx.get("SecondsSinceStart", ""),
        "cpu": ctx.get("Misc.CPUBrand", ""),
        "gpu": ctx.get("Misc.PrimaryGPUBrand", ""),
        "callstack": callstack[:40],
        "python_trace": _python_trace(report),
        "last_theatre_command": last_cmd[:600],
        "log_tail": [l[:400] for l in before[-tail:]],
        "files": {name: len(data) for name, data in report.files.items()},
    }


def render_text(s: dict) -> str:
    out = [
        f"Theatre crashed on {s['computer'] or '?'} ({s['user'] or '?'})",
        "",
        f"Error:        {s['error']}",
        f"Up for:       {s['seconds_up']} s",
        f"Install:      {s['install']}",
        f"Engine:       {s['engine']}",
        f"Command line: {s['command_line']}",
        f"CPU / GPU:    {s['cpu']} / {s['gpu']}",
        f"Crash id:     {s['guid']}",
        "",
        "Last Theatre command:",
        f"  {s['last_theatre_command'] or '(none in the log)'}",
        "",
    ]
    if s["python_trace"]:
        out += ["Python stack at the crash (TheatrePythonCrash):", s["python_trace"].rstrip(), ""]
    out += ["Native call stack:"] + [f"  {l}" for l in s["callstack"] or ["(none)"]] + [""]
    out += [f"Last {len(s['log_tail'])} log lines before the crash:"] + [f"  {l}" for l in s["log_tail"]] + [""]
    out += ["Attached:"] + [f"  {n} ({b:,} bytes)" for n, b in s["files"].items()]
    return "\n".join(out)
