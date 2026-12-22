#!/usr/bin/env python3
"""smb_race.py - SMB create-exclusive race spike (doc 114, slice A1 / doc 111 slice 1).

Decides, with numbers, whether a share can host the show-sync store in trusted-network
mode.  Python 3.13, STDLIB ONLY.  Run as:  python -I smb_race.py <subcommand> ...

Subcommands: env | coord | worker | report | cleanup | selftest      (see README.md)

Safety rails (doc 114 section 3):
  * --root must end in `_theatre_sync_spike`; it carries a SPIKE_ROOT.txt marker.
  * Every write is under <root>/<run-id>/.  The script never touches anything else.
  * Deletes: `cleanup` (marked root, this run dir only, no reparse points) and each worker
    removing its OWN temp file inside the run dir (T4a/T4b losers).  Nothing else.
  * Nothing here reads project data.  Do not point --root at project data.
"""
from __future__ import annotations

import argparse
import ctypes
import errno
import hashlib
import json
import math
import os
import platform
import queue
import random
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import uuid
from collections import Counter
from concurrent.futures import Future
from concurrent.futures import TimeoutError as FutTimeout
from datetime import datetime, timezone

VERSION = "1.1"  # 1.1: create = showsync's exact CreateFileW call; O1 orphan gate; T3 forks
ROOT_DIRNAME = "_theatre_sync_spike"
MARKER_NAME = "SPIKE_ROOT.txt"
MARKER_MAGIC = "THEATRE_SYNC_SPIKE_ROOT"
DEFAULT_PORT = 47811
STALE_BOUND_DEFAULT = 30.0
IS_WIN = os.name == "nt"
ALL_TESTS = ["t1", "t2", "t3", "t4a", "t4b", "t5", "t6", "t8a", "t8b"]
DEFAULT_TESTS = "t1,t2,t3,t4a,t4b,t5,t6,t8a"
SCRIPT_PATH = os.path.abspath(__file__)

# Set by `worker --broken-create` ONLY (selftest negative control): makes create_exclusive
# non-exclusive so the harness can prove it detects a broken share.  Never set in a real run.
BROKEN_CREATE = False


class SpikeError(Exception):
    pass


# ----------------------------------------------------------------------------- small utils

def now_utc() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def log(msg: str) -> None:
    print(f"[{datetime.now().strftime('%H:%M:%S')}] {msg}", flush=True)


def sanitize(s: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]", "_", s)[:60] or "x"


def pct(vals, p):
    if not vals:
        return None
    s = sorted(vals)
    k = max(0, min(len(s) - 1, math.ceil(p / 100.0 * len(s)) - 1))
    return s[k]


def vstats(vals):
    vals = [v for v in vals if v is not None]
    return {"n": len(vals), "p50": pct(vals, 50), "p99": pct(vals, 99), "max": max(vals) if vals else None}


def jwrite(path: str, obj) -> None:
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1, sort_keys=True, default=str)


def jread(path: str):
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def safe_join(base: str, rel: str) -> str:
    """Join a relative path received over the network onto base; refuse anything that could escape."""
    if not isinstance(rel, str) or not rel:
        raise SpikeError("bad relative path")
    parts = rel.split("/")
    for p in parts:
        if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.\-]*", p):
            raise SpikeError(f"refused path component {p!r}")
    return os.path.join(base, *parts)


_NET_WINERR = {53, 54, 55, 56, 58, 59, 64, 65, 67, 69, 71, 121, 1167, 1219, 1222, 1231, 1232, 1236, 1450, 10054, 10060}
_NET_ERRNO = {errno.ETIMEDOUT, errno.ENETDOWN, errno.ENETUNREACH, errno.ECONNRESET, errno.ECONNABORTED,
              errno.EHOSTUNREACH}
if hasattr(errno, "ESTALE"):
    _NET_ERRNO.add(errno.ESTALE)


def classify_exc(e: BaseException) -> str:
    """AlreadyExists | PermissionDenied | Sharing | Network | NotFound | Other (doc 114 section 7 + NotFound)."""
    if isinstance(e, FileExistsError):
        return "AlreadyExists"
    w = getattr(e, "winerror", None)
    if w in (32, 33):
        return "Sharing"
    if w in _NET_WINERR:
        return "Network"
    if isinstance(e, PermissionError):
        return "PermissionDenied"
    if isinstance(e, FileNotFoundError):
        return "NotFound"
    if getattr(e, "errno", None) in _NET_ERRNO:
        return "Network"
    return "Other"


# ----------------------------------------------------------------------------- primitives under test

class CreatedThenFailed(Exception):
    """the create succeeded (the NAME is now taken) but write/fsync/close failed: a torn record."""

    def __init__(self, cause: BaseException):
        super().__init__(repr(cause))
        self.cause = cause


if IS_WIN:
    import msvcrt
    from ctypes import wintypes

    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _CreateFileW = _k32.CreateFileW
    _CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                             wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    _CreateFileW.restype = wintypes.HANDLE
    _CloseHandle = _k32.CloseHandle
    _CloseHandle.argtypes = [wintypes.HANDLE]
    _CloseHandle.restype = wintypes.BOOL
    _INVALID_HANDLE = wintypes.HANDLE(-1).value


def open_create_new(path: str):
    """The PRODUCT's create, byte for byte: showsync/platforms/smb/_win32.py `create_new` =
    CreateFileW(GENERIC_WRITE, share mode 0, CREATE_NEW, NORMAL | WRITE_THROUGH).

    v1.0 used open(path, "xb"), which also reaches CREATE_NEW but with FILE_SHARE_READ|WRITE, so
    another machine could open a record while it was still empty.  RUN1 (2026-11-17) left 334 empty,
    unclaimed files in T3 with that call; v1.1 measures the call showsync ships.  Share mode 0: a
    concurrent reader gets a sharing violation (winerror 32) until our handle closes.
    Returns an unbuffered binary file.  FileExistsError if the name is taken."""
    if not IS_WIN:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644)
    else:
        h = _CreateFileW(path, 0x40000000, 0, None, 1, 0x80 | 0x80000000, None)
        if h is None or h == _INVALID_HANDLE:
            code = ctypes.get_last_error()
            raise OSError(None, ctypes.FormatError(code), path, code)  # winerror -> FileExistsError etc.
        try:
            fd = msvcrt.open_osfhandle(h, os.O_WRONLY | os.O_BINARY)
        except BaseException:
            _CloseHandle(h)
            raise
    return os.fdopen(fd, "wb", buffering=0)


def is_sharing_violation(e: BaseException) -> bool:
    """winerror 32/33 from a Win32 call; Python's open() (the CRT's _wopen) reports the same
    sharing violation as a bare EACCES with no winerror (showsync's smb platform notes this too)."""
    if not isinstance(e, OSError):
        return False
    w = getattr(e, "winerror", None)
    return w in (32, 33) or (w is None and isinstance(e, PermissionError))


def create_exclusive(path: str, data: bytes) -> None:
    """doc 111 / 114 `create_exclusive` for the smb backend.

    f = open_create_new(path) -> CreateFileW(CREATE_NEW, share mode 0): the SERVER decides whether
    the name exists, with no client-side pre-check.  FileExistsError (ERROR_FILE_EXISTS) ==
    AlreadyExists.  Then ONE write of the whole record, os.fsync (SMB2 FLUSH), close.
    The name appears before the content, so a failure after open is a TORN record: the name is
    taken even though this call raised.  That is reported as CreatedThenFailed.
    """
    if BROKEN_CREATE:  # selftest negative control only
        with open(path, "wb") as bf:
            bf.write(data)
        return
    f = open_create_new(path)  # may raise FileExistsError / PermissionError / OSError: nothing created
    try:
        try:
            f.write(data)
            os.fsync(f.fileno())
        finally:
            f.close()
    except Exception as e:
        raise CreatedThenFailed(e) from e


def run_create(path: str, data: bytes) -> dict:
    """create_exclusive with outcome classification.  `created` is True when the name is taken by us."""
    t0 = time.time_ns()
    result, error, created, detail = "win", None, True, None
    try:
        create_exclusive(path, data)
    except FileExistsError:
        result, error, created = "lose", "AlreadyExists", False
    except CreatedThenFailed as e:
        result, error, created, detail = "error", classify_exc(e.cause), True, repr(e.cause)
    except OSError as e:
        result, error, created, detail = "error", classify_exc(e), False, repr(e)
    return {"result": result, "error": error, "created": created, "t0_ns": t0, "t1_ns": time.time_ns(),
            "detail": detail}


def read_wait(path: str, wait_s: float):
    """By-name read, retrying NotFound/Sharing until wait_s.  Returns (bytes|None, waited_ms, error)."""
    t0 = time.perf_counter()
    err = None
    while True:
        try:
            with open(path, "rb") as f:
                return f.read(), (time.perf_counter() - t0) * 1000.0, None
        except OSError as e:
            err = classify_exc(e)
        if time.perf_counter() - t0 >= wait_s:
            return None, (time.perf_counter() - t0) * 1000.0, err
        time.sleep(0.05)


def write_file_synced(path: str, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())


def list_names(d: str):
    with os.scandir(d) as it:
        return [e.name for e in it]


def det_bytes(seed: str, n: int) -> bytes:
    return random.Random(seed).randbytes(n)


# ----------------------------------------------------------------------------- root / paths / safety

def _last_component(path: str) -> str:
    p = path.rstrip("\\/")
    return re.split(r"[\\/]", p)[-1]


def check_root_name(root: str) -> None:
    if _last_component(root).lower() != ROOT_DIRNAME:
        raise SpikeError(f"--root must end in {ROOT_DIRNAME!r}; refused: {root!r}")


def check_run_id(run: str) -> None:
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,40}", run or ""):
        raise SpikeError(f"--run must match [A-Za-z0-9_-]{{1,40}}: {run!r}")


def marker_ok(root: str) -> bool:
    try:
        with open(os.path.join(root, MARKER_NAME), "r", encoding="utf-8", errors="replace") as f:
            return f.readline().startswith(MARKER_MAGIC)
    except OSError:
        return False


def init_root(root: str, allow_create: bool) -> None:
    """Validate the root and its marker.  Only env/coord/selftest may create the marker."""
    check_root_name(root)
    if not os.path.isdir(root):
        if not allow_create:
            raise SpikeError(f"root does not exist (run env/coord first): {root}")
        parent = os.path.dirname(root.rstrip("\\/"))
        if not os.path.isdir(parent):
            raise SpikeError(f"parent of root does not exist (not creating parents): {parent}")
        os.makedirs(root, exist_ok=True)
    if marker_ok(root):
        return
    if not allow_create:
        raise SpikeError(f"{MARKER_NAME} missing in {root}: refusing")
    entries = [n for n in list_names(root) if n != MARKER_NAME]
    if entries:
        time.sleep(2.0)  # another machine may be creating the marker right now
        if marker_ok(root):
            return
        raise SpikeError(f"{root} is not empty and has no {MARKER_NAME}: refusing to adopt it")
    text = (f"{MARKER_MAGIC} v1\ncreated_utc={now_utc()}\nmachine={socket.gethostname()}\n"
            f"Scratch area for smb_race.py (Theatre doc 114). Safe to delete when no run is active.\n")
    try:
        create_exclusive(os.path.join(root, MARKER_NAME), text.encode())
    except (FileExistsError, CreatedThenFailed):
        pass
    for _ in range(20):  # marker may be mid-write by another machine
        if marker_ok(root):
            return
        time.sleep(0.25)
    raise SpikeError(f"could not establish {MARKER_NAME} in {root}")


def unc_of_drive(root: str) -> str:
    """Resolve a mapped drive letter to its UNC path (WNetGetConnectionW)."""
    if root.startswith("\\\\"):
        return root
    if not IS_WIN or not re.match(r"^[A-Za-z]:", root):
        raise SpikeError(f"cannot resolve {root!r} to a UNC path (not a drive-letter path)")
    from ctypes import wintypes
    mpr = ctypes.WinDLL("mpr", use_last_error=True)
    buf = ctypes.create_unicode_buffer(1024)
    n = wintypes.DWORD(1024)
    rc = mpr.WNetGetConnectionW(root[:2], buf, ctypes.byref(n))
    if rc != 0:
        raise SpikeError(f"WNetGetConnectionW({root[:2]}) failed with {rc}: drive is not a mapped network drive "
                         f"(subst or local?)")
    return buf.value.rstrip("\\") + root[2:]


def root_for_form(root: str, form: str) -> str:
    if form == "drive":
        return root
    if form == "unc":
        return unc_of_drive(root)
    if form == "dfs":
        if not root.startswith("\\\\"):
            raise SpikeError("--path-form dfs needs --root to be the DFS namespace UNC path")
        return root
    raise SpikeError(f"unknown path form {form!r}")


def alloc_size(path: str):
    """Bytes allocated on disk for one file, or None."""
    try:
        if IS_WIN:
            from ctypes import wintypes
            k32 = ctypes.WinDLL("kernel32", use_last_error=True)
            k32.GetCompressedFileSizeW.restype = wintypes.DWORD
            hi = wintypes.DWORD(0)
            lo = k32.GetCompressedFileSizeW(path, ctypes.byref(hi))
            if lo == 0xFFFFFFFF and ctypes.get_last_error() != 0:
                return None
            return (hi.value << 32) | lo
        return os.stat(path).st_blocks * 512
    except Exception:
        return None


def dir_growth(path: str, sample: int = 150) -> dict:
    """Cheap storage accounting of a test dir: file count, logical bytes, avg ALLOCATED bytes of small files."""
    files = 0
    logical = 0
    small = []
    stack = [path]
    while stack:
        d = stack.pop()
        try:
            with os.scandir(d) as it:
                for e in it:
                    if e.is_symlink():
                        continue
                    if e.is_dir(follow_symlinks=False):
                        stack.append(e.path)
                    else:
                        try:
                            sz = e.stat(follow_symlinks=False).st_size
                        except OSError:
                            continue
                        files += 1
                        logical += sz
                        if sz <= 4096:  # record-sized files only: what a lock/head/audit record costs
                            small.append((e.path, sz))
        except OSError:
            continue
    allocs = []
    if small:
        step = max(1, len(small) // sample)
        for p, _sz in small[::step][:sample]:
            a = alloc_size(p)
            if a is not None:
                allocs.append(a)
    return {"files": files, "logical_bytes": logical, "small_files": len(small),
            "small_logical_bytes": sum(s for _p, s in small),
            "small_alloc_avg": (sum(allocs) / len(allocs)) if allocs else None, "alloc_sample_n": len(allocs)}


# ----------------------------------------------------------------------------- wire

class LineConn:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.buf = b""
        self.wlock = threading.Lock()

    def send(self, obj) -> None:
        data = (json.dumps(obj, separators=(",", ":")) + "\n").encode("utf-8")
        with self.wlock:
            self.sock.sendall(data)

    def recv(self):
        while b"\n" not in self.buf:
            chunk = self.sock.recv(1 << 16)
            if not chunk:
                return None
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line.decode("utf-8"))

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def tune_socket(s: socket.socket) -> None:
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)


def local_addrs():
    addrs = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            addrs.add(info[4][0])
    except OSError:
        pass
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("10.255.255.255", 1))
        addrs.add(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return sorted(a for a in addrs if not a.startswith("127."))


# ============================================================================= WORKER

class Worker:
    def __init__(self, args):
        self.args = args
        self.machine = socket.gethostname()
        self.wid = sanitize(f"{self.machine}-{os.getpid()}")
        self.form = args.path_form
        self.root = root_for_form(args.root, self.form)
        self.run_dir = os.path.join(self.root, args.run)
        self.conn = None
        self.connected = threading.Event()
        self.bye = False
        self.clock = {}
        self.t5 = None
        self.t6_stop = threading.Event()
        self.t8b = {}
        self.sim_drop = bool(getattr(args, "sim_drop", False))

    # -- connection management
    def path(self, rel: str) -> str:
        return safe_join(self.run_dir, rel)

    def coord_info(self):
        p = os.path.join(self.run_dir, f"coordinator-{sanitize(self.args.label)}.json")
        try:
            return jread(p)
        except (OSError, ValueError):
            return None

    def connect(self, deadline: float) -> bool:
        announced = False
        while time.time() < deadline:
            try:
                init_root(self.root, allow_create=False)
            except SpikeError as e:
                if not announced:
                    log(f"waiting for the spike root: {e}")
                    announced = True
                time.sleep(1.0)
                continue
            info = self.coord_info()
            if not info:
                if not announced:
                    log("waiting for the coordinator to publish its address on the share ...")
                    announced = True
                time.sleep(1.0)
                continue
            hosts = list(info.get("addrs", [])) + [info.get("host")]
            for host in [h for h in hosts if h]:
                try:
                    s = socket.create_connection((host, info["port"]), timeout=5)
                    s.settimeout(None)
                    tune_socket(s)
                    lc = LineConn(s)
                    t1 = time.time_ns()
                    lc.send({"type": "hello", "worker_id": self.wid, "machine": self.machine, "form": self.form,
                             "platform": sys.platform, "pid": os.getpid(), "python": platform.python_version(),
                             "nonce": info["nonce"], "t_worker_ns": t1, "root": self.root})
                    w = lc.recv()
                    t4 = time.time_ns()
                    if not w or w.get("type") != "welcome":
                        lc.close()
                        continue
                    off = ((w["t_coord_recv_ns"] - t1) + (w["t_coord_send_ns"] - t4)) // 2
                    self.clock = {"offset_ns": off, "rtt_ns": (t4 - t1) - (w["t_coord_send_ns"] - w["t_coord_recv_ns"])}
                    lc.send({"type": "clock", **self.clock})
                    self.conn = lc
                    self.connected.set()
                    log(f"connected to coordinator {host}:{info['port']} as {self.wid} (form={self.form})")
                    return True
                except (OSError, ValueError, KeyError):
                    continue
            time.sleep(1.0)
        return False

    def send(self, obj) -> None:
        deadline = time.time() + 900
        while True:
            self.connected.wait(timeout=max(0.1, deadline - time.time()))
            lc = self.conn
            if lc is not None and self.connected.is_set():
                try:
                    lc.send(obj)
                    return
                except OSError:
                    self.connected.clear()
                    lc.close()
            if time.time() > deadline:
                log("giving up sending a reply (no coordinator)")
                return
            time.sleep(0.1)

    def reply(self, cid, out: dict) -> None:
        out = dict(out)
        out["re"] = cid
        out.setdefault("ok", True)
        self.send(out)

    def run(self) -> int:
        deadline = time.time() + self.args.wait_s
        while True:
            if not self.connect(deadline):
                log("could not reach the coordinator; exiting")
                return 3
            deadline = time.time() + 600  # reconnect budget after a drop
            lc = self.conn
            try:
                while True:
                    msg = lc.recv()
                    if msg is None:
                        break
                    if msg.get("cmd") == "bye":
                        self.bye = True
                        log("coordinator says bye")
                        return 0
                    threading.Thread(target=self.dispatch, args=(msg,), daemon=True).start()
            except (OSError, ValueError):
                pass
            self.connected.clear()
            lc.close()
            if self.bye:
                return 0
            log("connection to the coordinator lost; reconnecting ...")

    def dispatch(self, msg) -> None:
        cid = msg.get("id")
        try:
            h = getattr(self, "h_" + str(msg["cmd"]), None)
            if h is None:
                raise SpikeError(f"unknown command {msg.get('cmd')!r}")
            out = h(msg)
            if out is not None:
                self.reply(cid, out)
        except Exception:
            self.reply(cid, {"ok": False, "error": traceback.format_exc()})

    def jitter(self, msg) -> None:
        j = float(msg.get("jitter_ms", 0) or 0)
        if j > 0:
            time.sleep(random.uniform(0, j) / 1000.0)

    # -- handlers
    def h_ping(self, msg):
        return {"pong": True}

    def h_create(self, msg):  # T1: contended create_exclusive
        p = self.path(msg["target"])
        self.jitter(msg)
        return run_create(p, msg["content"].encode())

    def h_read(self, msg):  # by-name read with NotFound retry (agreement checks)
        data, waited, err = read_wait(self.path(msg["target"]), float(msg.get("wait_s", 0)))
        return {"found": data is not None, "bytes": len(data) if data is not None else 0,
                "text": data.decode("utf-8", "replace")[:4000] if data is not None else None,
                "wait_ms": waited, "error": err}

    def h_hash(self, msg):  # T4b agreement: sha256 of the file
        data, waited, err = read_wait(self.path(msg["target"]), float(msg.get("wait_s", 0)))
        return {"found": data is not None, "bytes": len(data) if data is not None else 0,
                "sha256": hashlib.sha256(data).hexdigest() if data is not None else None,
                "wait_ms": waited, "error": err}

    # T2 -------------------------------------------------------------------
    @staticmethod
    def _lock_state(d):
        gens = {}
        for n in list_names(d):
            m = re.fullmatch(r"gen-(\d+)\.(json|released|broken|seen)", n)
            if m:
                gens.setdefault(int(m.group(1)), set()).add(m.group(2))
        if not gens:
            return 0, True
        g = max(gens)
        return g, bool(gens[g] & {"released", "broken"})

    def h_t2_run(self, msg):
        d = self.path(msg["dir"])
        quota = int(msg["quota"])
        hold_max = float(msg["hold_max_ms"]) / 1000.0
        t_end = time.perf_counter() + float(msg["timeout_s"])
        events, errs, anomalies = [], Counter(), []
        while len(events) < quota and time.perf_counter() < t_end:
            p0 = time.perf_counter()
            attempts = collisions = 0
            claimed = None
            while time.perf_counter() < t_end:
                attempts += 1
                try:
                    g, tomb = self._lock_state(d)
                except OSError as e:
                    errs[classify_exc(e)] += 1
                    time.sleep(0.02)
                    continue
                if g > 0 and not tomb:
                    time.sleep(random.uniform(0.001, 0.005))
                    continue
                gen = g + 1
                aid = uuid.uuid4().hex
                rec = json.dumps({"gen": gen, "acquire_id": aid, "holder": self.wid}).encode()
                r = run_create(os.path.join(d, f"gen-{gen:06d}.json"), rec)
                if r["result"] == "win" or r["created"]:
                    claimed = (gen, aid, r["result"] != "win", r["t1_ns"])
                    if r["result"] != "win":
                        errs[r["error"]] += 1
                    break
                if r["result"] == "lose":
                    collisions += 1
                    continue
                errs[r["error"]] += 1
                time.sleep(0.01)
            if claimed is None:
                break
            gen, aid, torn, t_won = claimed
            acquire_ms = (time.perf_counter() - p0) * 1000.0
            time.sleep(random.uniform(0, hold_max))
            released = False
            for attempt in range(25):
                r = run_create(os.path.join(d, f"gen-{gen:06d}.released"),
                               json.dumps({"gen": gen, "by": self.wid}).encode())
                if r["result"] == "win" or r["created"]:
                    released = True
                    break
                if r["result"] == "lose":
                    anomalies.append(f"gen {gen}: .released already existed")
                    released = True
                    break
                errs[r["error"]] += 1
                time.sleep(0.05 * (attempt + 1))
            events.append({"gen": gen, "acquire_id": aid, "torn": torn, "t_won_ns": t_won, "acquire_ms": acquire_ms,
                           "attempts": attempts, "collisions": collisions, "released": released})
            if not released:
                anomalies.append(f"gen {gen}: could not create .released (lock stuck)")
                break
        return {"events": events, "errors": dict(errs), "anomalies": anomalies}

    def h_verify_dir(self, msg):  # density / content check by name (+ listing for phantoms)
        d = self.path(msg["dir"])
        pattern = msg["pattern"]
        wait_s = float(msg.get("wait_s", 0))
        missing, mismatch = [], []
        for ns, ident in msg["expected"].items():
            n = int(ns)
            fn = f"gen-{n:06d}.json" if pattern == "gen" else f"{n:06d}.json"
            data, _w, _e = read_wait(os.path.join(d, fn), wait_s)
            if data is None:
                missing.append(n)
                continue
            try:
                rec = json.loads(data.decode())
                got = rec["acquire_id"] if pattern == "gen" else f"{rec['worker']}:{rec['round']}"
            except Exception:
                got = "<torn>"
            if got != ident:
                mismatch.append(n)
        present = []
        for nme in list_names(d):
            m = re.fullmatch(r"gen-(\d+)\.json", nme) if pattern == "gen" else re.fullmatch(r"(\d+)\.json", nme)
            if m:
                present.append(int(m.group(1)))
        return {"present": sorted(present), "missing": missing, "mismatch": mismatch}

    # T3 -------------------------------------------------------------------
    @staticmethod
    def _head_read(d):
        """doc 111 5.3: list, parse, highest VALID record, then forward probe by exact name."""
        nums = sorted(int(m.group(1)) for n in list_names(d) if (m := re.fullmatch(r"(\d+)\.json", n)))

        def valid(n):
            deadline = time.perf_counter() + 2.0  # an in-flight create holds share mode 0 for ms
            while True:
                try:
                    with open(os.path.join(d, f"{n:06d}.json"), "rb") as f:
                        return json.loads(f.read().decode()).get("version") == n
                except FileNotFoundError:
                    raise
                except OSError as e:
                    if is_sharing_violation(e) and time.perf_counter() < deadline:
                        time.sleep(0.01)
                        continue
                    return False
                except Exception:
                    return False

        top = nums[-1] if nums else 0
        n_valid = 0
        for n in reversed(nums):
            try:
                if valid(n):
                    n_valid = n
                    break
            except FileNotFoundError:
                continue
        k = max(n_valid, top) + 1
        while True:
            try:
                ok = valid(k)
            except FileNotFoundError:
                break
            top = k
            if ok:
                n_valid = k
            k += 1
        return n_valid, top

    def h_head_commit(self, msg):
        d = self.path(msg["dir"])
        first = self._head_read(d)
        second = None
        fw = msg.get("fresh_wait_s")
        if fw:
            time.sleep(float(fw))
            second = self._head_read(d)
        n_valid, top = second or first
        v = top + 1
        rec = json.dumps({"version": v, "parent": n_valid, "worker": self.wid, "round": msg["round"]}).encode()
        self.jitter(msg)
        r = run_create(os.path.join(d, f"{v:06d}.json"), rec)
        r.update({"version": v, "parent": n_valid, "first": list(first), "second": list(second) if second else None,
                  "target": f"{msg['dir']}/{v:06d}.json"})
        return r

    # T4 -------------------------------------------------------------------
    def h_rename_prep(self, msg):
        d = self.path(msg["dir"])
        if msg["kind"] == "blob":
            data = det_bytes(msg["seed"], int(msg["size"]))
        else:
            data = (f"{self.wid}-{msg['round']}-".encode() * 64)
        tmp = os.path.join(d, f"tmp-{self.wid}.part")
        write_file_synced(tmp, data)
        return {"prepped": True}

    def h_rename_go(self, msg):
        d = self.path(msg["dir"])
        tmp = os.path.join(d, f"tmp-{self.wid}.part")
        dst = os.path.join(d, "target.bin")
        self.jitter(msg)
        t0 = time.time_ns()
        result, error, detail = "win", None, None
        try:
            os.rename(tmp, dst)  # rename-no-replace: fails if dst exists
        except FileExistsError:
            result, error = "lose", "AlreadyExists"
        except OSError as e:
            result, error, detail = "error", classify_exc(e), repr(e)
        t1 = time.time_ns()
        if result != "win":
            try:
                os.remove(tmp)  # our OWN temp, inside the run dir
            except OSError:
                pass
        return {"result": result, "error": error, "created": result == "win", "t0_ns": t0, "t1_ns": t1,
                "detail": detail}

    # T5 -------------------------------------------------------------------
    def h_t5_arm(self, msg):
        st = {"t0": None, "evt": threading.Event(), "seen": {}, "threads": [],
              "first": {"a": threading.Event(), "c": threading.Event()}}
        self.t5 = st
        timeout = float(msg["timeout_s"])
        poll = float(msg.get("poll_ms", 50)) / 1000.0
        arm_t = time.perf_counter()

        def poller(m):
            d = self.path(msg["methods"][m]["dir"])
            name = msg["methods"][m]["name"]
            full = os.path.join(d, name)
            if m == "b":
                st["evt"].wait(timeout + 600)
            while True:
                try:
                    if m == "a":
                        found = name in set(list_names(d))
                    else:
                        with open(full, "rb"):
                            found = True
                except OSError:
                    found = False
                if m in st["first"]:
                    st["first"][m].set()
                now = time.perf_counter()
                if found:
                    st["seen"][m] = now
                    return
                t0 = st["t0"]
                if (t0 is not None and now - t0 > timeout) or now - arm_t > timeout + 600:
                    st["seen"][m] = None
                    return
                time.sleep(poll)

        for m in ("a", "b", "c"):
            t = threading.Thread(target=poller, args=(m,), daemon=True)
            st["threads"].append(t)
            t.start()
        for m in ("a", "c"):
            st["first"][m].wait(30)
        return {"armed": True}

    def h_t5_create(self, msg):
        out = {}
        for m in ("a", "b", "c"):
            p = os.path.join(self.path(msg["methods"][m]["dir"]), msg["methods"][m]["name"])
            out[m] = run_create(p, b'{"t5":1}')
        return {"created": out}

    def h_t5_created(self, msg):
        st = self.t5
        st["t0"] = time.perf_counter()
        st["evt"].set()
        for t in st["threads"]:
            t.join(float(msg["timeout_s"]) + 700)
        lat = {}
        for m in ("a", "b", "c"):
            seen = st["seen"].get(m)
            lat[m] = None if seen is None else max(0.0, seen - st["t0"]) * 1000.0
        return {"latency_ms": lat}

    # T6 -------------------------------------------------------------------
    def h_t6_init(self, msg):
        p = self.path(msg["target"])
        write_file_synced(p + ".tmp", b"A" * int(msg["size"]))
        os.replace(p + ".tmp", p)
        return {"inited": True}

    def h_t6_write(self, msg):
        p = self.path(msg["target"])
        size = int(msg["size"])
        retries = failures = done = 0
        t0 = time.perf_counter()
        for i in range(int(msg["iters"])):
            ch = b"B" if i % 2 == 0 else b"A"
            tmp = p + ".tmp"
            write_file_synced(tmp, ch * size)
            for _ in range(400):
                try:
                    os.replace(tmp, p)
                    done += 1
                    break
                except OSError:
                    retries += 1
                    time.sleep(0.002)
            else:
                failures += 1
        return {"replaced": done, "retries": retries, "failures": failures,
                "elapsed_s": time.perf_counter() - t0}

    def h_t6_read(self, msg):
        p = self.path(msg["target"])
        size = int(msg["size"])
        self.t6_stop.clear()
        c = Counter()
        while not self.t6_stop.is_set():
            try:
                with open(p, "rb") as f:
                    data = f.read()
            except FileNotFoundError:
                c["notfound"] += 1
                continue
            except OSError as e:
                c["err_" + classify_exc(e)] += 1
                continue
            c["reads"] += 1
            if len(data) == 0:
                c["zero"] += 1
            elif len(data) == size and (data == b"A" * size or data == b"B" * size):
                c["ok"] += 1
            elif set(data) <= {65, 66} and len(set(data)) == 2:
                c["mixed"] += 1
            else:
                c["other_torn"] += 1
        return {"counts": dict(c)}

    def h_t6_stop(self, msg):
        self.t6_stop.set()
        return {"stopped": True}

    # T8a ------------------------------------------------------------------
    def h_t8a_kill(self, msg):
        p = self.path(msg["target"])
        mode, size, chunk = msg["mode"], int(msg["size"]), int(msg["chunk"])
        stop_after = int(msg.get("stop_after", 0))
        cmd = [sys.executable, "-I", SCRIPT_PATH, "_child", "--path", p, "--mode", mode, "--seed", msg["target"],
               "--size", str(size), "--chunk", str(chunk)]
        if BROKEN_CREATE:
            cmd.append("--broken-create")
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                text=True, bufsize=1)
        q: queue.Queue = queue.Queue()

        def pump():
            for line in proc.stdout:
                q.put(line.strip())
            q.put(None)

        threading.Thread(target=pump, daemon=True).start()
        created = False
        last = None
        killed = False
        note = None
        try:
            while True:
                try:
                    line = q.get(timeout=90)
                except queue.Empty:
                    note = "child_timeout"
                    break
                if line is None:
                    note = "child_exited"
                    break
                last = line
                if line == "CREATED":
                    created = True
                    if mode == "pre_write":
                        break
                elif line.startswith("EXISTS"):
                    note = "child_create_refused"
                    break
                elif line.startswith("CHUNK ") and mode == "mid_write":
                    k = int(line.split()[1])
                    if k >= stop_after:
                        break
                    proc.stdin.write("go\n")
                    proc.stdin.flush()
                elif line in ("WROTE", "SYNCED") and mode in ("post_write", "post_fsync"):
                    break
        finally:
            try:
                proc.kill()  # TerminateProcess on Windows
                killed = True
            except OSError:
                pass
            try:
                proc.wait(timeout=20)
            except Exception:
                pass
        return {"created": created, "killed": killed, "last": last, "note": note, "mode": mode}

    def h_t8a_probe(self, msg):
        p = self.path(msg["target"])
        t0 = time.time_ns()
        r = run_create(p, b"PROBE-" + self.wid.encode())
        data, _w, err = read_wait(p, 0)
        exp = det_bytes(msg["target"], int(msg["size"]))
        sha = hashlib.sha256(data).hexdigest() if data is not None else None
        return {"create": r, "size": len(data) if data is not None else None, "sha256": sha,
                "prefix_ok": bool(data is not None and exp.startswith(data)), "read_error": err,
                "gap_ns": time.time_ns() - t0}

    def h_t8a_reread(self, msg):
        out = {}
        for rel in msg["targets"]:
            data, _w, err = read_wait(self.path(rel), 0)
            out[rel] = {"size": len(data) if data is not None else None,
                        "sha256": hashlib.sha256(data).hexdigest() if data is not None else None, "error": err}
        return {"files": out}

    # T8b ------------------------------------------------------------------
    def h_t8b_open(self, msg):
        p = self.path(msg["target"])
        f = open_create_new(p)  # create_exclusive's create step; the write is deliberately delayed
        self.t8b[msg["target"]] = (f, time.perf_counter())
        print("\n" + "=" * 60 + "\nHOLDING - DROP NETWORK NOW\n" + "=" * 60, flush=True)
        return {"opened": True}

    def h_t8b_finish(self, msg):
        f, t_open = self.t8b.pop(msg["target"])
        hold = float(msg["hold_s"])
        if self.sim_drop:  # selftest only: kill our own coordinator link mid-hold to exercise reconnect
            time.sleep(hold / 2.0)
            lc = self.conn
            self.connected.clear()
            if lc:
                lc.close()
            time.sleep(hold / 2.0)
        else:
            time.sleep(max(0.0, hold - (time.perf_counter() - t_open)))
        data = det_bytes(msg["target"], int(msg["size"]))
        outcome, err, detail = "written", None, None
        try:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        except Exception as e:
            outcome, err, detail = "write_failed", classify_exc(e), repr(e)
        try:
            f.close()
        except Exception as e:
            if outcome == "written":
                outcome, err, detail = "close_failed", classify_exc(e), repr(e)
        return {"outcome": outcome, "error": err, "detail": detail,
                "elapsed_s": time.perf_counter() - t_open}

    def h_t8b_probe(self, msg):
        return self.h_t8a_probe(msg)

    def h_t8b_reread(self, msg):
        data, _w, err = read_wait(self.path(msg["target"]), 0)
        exp = det_bytes(msg["target"], int(msg["size"]))
        return {"size": len(data) if data is not None else None, "full": data == exp, "error": err}


# ----------------------------------------------------------------------------- child (T8a victim process)

def cmd_child(args) -> int:
    global BROKEN_CREATE
    BROKEN_CREATE = bool(args.broken_create)
    data = det_bytes(args.seed, args.size)
    try:
        # same create call as the product (open_create_new); unbuffered, so every write is one WriteFile
        f = open(args.path, "wb", buffering=0) if BROKEN_CREATE else open_create_new(args.path)
    except FileExistsError:
        print("EXISTS", flush=True)
        return 2
    print("CREATED", flush=True)
    if args.mode == "pre_write":
        time.sleep(120)
        return 0
    if args.mode == "mid_write":
        pos, k = 0, 0
        while pos < len(data):
            f.write(data[pos:pos + args.chunk])
            pos += args.chunk
            k += 1
            print(f"CHUNK {k}", flush=True)
            if sys.stdin.readline().strip() != "go":
                return 0
        return 0
    f.write(data)
    print("WROTE", flush=True)
    if args.mode == "post_fsync":
        os.fsync(f.fileno())
        print("SYNCED", flush=True)
    time.sleep(120)
    return 0


# ============================================================================= COORDINATOR

class HarnessError(Exception):
    pass


class Coordinator:
    def __init__(self, port: int, nonce: str):
        self.nonce = nonce
        self.lock = threading.Lock()
        self.cv = threading.Condition(self.lock)
        self.conns = {}
        self.info = {}
        self.order = []
        self.futures = {}
        self.next_id = 1
        self.srv = socket.create_server(("0.0.0.0", port), backlog=16)
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                s, addr = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(s, addr), daemon=True).start()

    def _serve(self, s, addr):
        tune_socket(s)
        lc = LineConn(s)
        wid = None
        try:
            hello = lc.recv()
            if not hello or hello.get("type") != "hello" or hello.get("nonce") != self.nonce:
                lc.close()
                return
            t2 = time.time_ns()
            lc.send({"type": "welcome", "t_coord_recv_ns": t2, "t_coord_send_ns": time.time_ns()})
            wid = hello["worker_id"]
            with self.cv:
                old = self.conns.get(wid)
                self.conns[wid] = lc
                if wid not in self.info:
                    self.order.append(wid)
                    log(f"worker joined: {wid} machine={hello.get('machine')} form={hello.get('form')} "
                        f"from {addr[0]}")
                else:
                    log(f"worker reconnected: {wid}")
                self.info.setdefault(wid, {}).update(hello)
                self.cv.notify_all()
            if old is not None:
                old.close()
            while True:
                msg = lc.recv()
                if msg is None:
                    break
                self._on_msg(wid, msg)
        except (OSError, ValueError):
            pass
        finally:
            with self.cv:
                if wid is not None and self.conns.get(wid) is lc:
                    del self.conns[wid]
            lc.close()

    def _on_msg(self, wid, msg):
        if "re" in msg:
            with self.lock:
                fut = self.futures.pop(msg["re"], None)
            if fut is not None:
                fut.set_result(msg)
        elif msg.get("type") == "clock":
            with self.lock:
                self.info.setdefault(wid, {})["clock_offset_ms"] = msg["offset_ns"] / 1e6
                self.info[wid]["clock_rtt_ms"] = msg["rtt_ns"] / 1e6

    def wait_workers(self, n: int, timeout: float):
        end = time.time() + timeout
        with self.cv:
            while len(self.conns) < n:
                rem = end - time.time()
                if rem <= 0:
                    raise HarnessError(f"only {len(self.conns)} of {n} workers connected")
                self.cv.wait(timeout=min(rem, 5.0))
        return list(self.order)

    def req(self, wid: str, cmd: str, **kw) -> Future:
        end = time.time() + 15
        while True:
            with self.lock:
                lc = self.conns.get(wid)
                if lc is not None:
                    cid = self.next_id
                    self.next_id += 1
                    fut: Future = Future()
                    self.futures[cid] = fut
                    break
            if time.time() > end:
                raise HarnessError(f"worker {wid} not connected")
            time.sleep(0.1)
        try:
            lc.send({"id": cid, "cmd": cmd, **kw})
        except OSError as e:
            raise HarnessError(f"send to {wid} failed: {e}")
        return fut

    def req_all(self, wids, cmd, per=None, **kw):
        out = {}
        for w in wids:
            extra = dict(per[w]) if per and w in per else {}
            out[w] = self.req(w, cmd, **{**kw, **extra})
        return out

    @staticmethod
    def wait(futs: dict, timeout: float) -> dict:
        end = time.time() + timeout
        out = {}
        for w, f in futs.items():
            try:
                r = f.result(timeout=max(0.1, end - time.time()))
            except FutTimeout:
                raise HarnessError(f"timeout waiting for {w}")
            if not r.get("ok", True):
                raise HarnessError(f"{w}: {r.get('error')}")
            out[w] = r
        return out

    def call(self, wid, cmd, timeout=120, **kw):
        return self.wait({wid: self.req(wid, cmd, **kw)}, timeout)[wid]

    def broadcast(self, cmd, timeout=120, **kw):
        return self.wait(self.req_all(list(self.order), cmd, **kw), timeout)

    def close(self):
        for w in list(self.conns):
            try:
                self.conns[w].send({"cmd": "bye"})
            except OSError:
                pass
        time.sleep(0.5)
        try:
            self.srv.close()
        except OSError:
            pass


class Ctx:
    def __init__(self, args, coord: Coordinator, run_dir: str, label: str):
        self.args = args
        self.coord = coord
        self.run_dir = run_dir
        self.label = label
        self.workers = list(coord.order)
        self.stale = float(args.stale_bound) if args.stale_bound is not None else STALE_BOUND_DEFAULT
        self.jitter = float(args.jitter_ms)

    def rel(self, test, *parts):
        return "/".join([f"{test}-{self.label}", *parts])

    def abs(self, rel):
        return os.path.join(self.run_dir, *rel.split("/"))

    def mk(self, rel):
        os.makedirs(self.abs(rel), exist_ok=True)

    def winfo(self, w):
        i = self.coord.info[w]
        return i.get("machine"), i.get("form")

    def write_jsonl(self, test, name, rows):
        self.mk(f"{test}-{self.label}")
        with open(self.abs(self.rel(test, name)), "w", encoding="utf-8") as f:
            for r in rows:
                f.write(json.dumps(r, separators=(",", ":"), default=str) + "\n")


def _row(ctx, test, rnd, w, op, r, **extra):
    m, form = ctx.winfo(w)
    row = {"test": test, "round": rnd, "worker": w, "machine": m, "path_form": form, "op": op,
           "result": r.get("result"), "error": r.get("error"), "t0_ns": r.get("t0_ns"), "t1_ns": r.get("t1_ns"),
           "content_seen": None, "bytes_seen": None}
    row.update(extra)
    return row


def _classify_read(rd: dict, expected_worker: str) -> str:
    if not rd.get("found"):
        return "never_seen"
    if rd["bytes"] == 0:
        return "empty"
    try:
        who = json.loads(rd["text"]).get("worker")
    except Exception:
        return "torn"
    return "ok" if who == expected_worker else "different"


def _win_split(ctx, wins: Counter) -> dict:
    split = {w: wins.get(w, 0) for w in ctx.workers}
    total = sum(split.values())
    exercised = total > 0 and all(v > 0 for v in split.values()) if len(ctx.workers) > 1 else False
    return {"split": split, "race_exercised": exercised,
            "min_share": (min(split.values()) / total) if total else None}


# ----- T1 / T3 (barrier rounds) ---------------------------------------------------------

def run_t1(ctx: Ctx):
    rounds = ctx.args.rounds
    ctx.mk(ctx.rel("t1"))
    coord, W = ctx.coord, ctx.workers
    rows, wins, errs = [], Counter(), Counter()
    multi = zero = s3_kill = s3_inv = 0
    read_ms = []
    for i in range(1, rounds + 1):
        rel = ctx.rel("t1", f"round-{i:04d}", "gen-000001.json")
        ctx.mk(ctx.rel("t1", f"round-{i:04d}"))
        per = {w: {"content": json.dumps({"worker": w, "round": i}, separators=(",", ":"))} for w in W}
        res = coord.wait(coord.req_all(W, "create", per=per, target=rel, jitter_ms=ctx.jitter), 120)
        creators = [w for w in W if res[w]["result"] == "win" or res[w].get("created")]
        winners = [w for w in W if res[w]["result"] == "win"]
        for w in W:
            if res[w]["result"] != "win":
                errs[res[w]["error"]] += 1
        for w in winners:
            wins[w] += 1
        rd = {}
        if creators:
            rd = coord.wait(coord.req_all(W, "read", target=rel, wait_s=ctx.stale), ctx.stale + 120)
        if len(creators) >= 2:
            multi += 1
        elif not creators:
            zero += 1
        elif len(winners) == 1:
            for w in W:
                c = _classify_read(rd[w], winners[0])
                read_ms.append(rd[w]["wait_ms"])
                if c == "different":
                    s3_kill += 1
                elif c != "ok":
                    s3_inv += 1
        for w in W:
            rows.append(_row(ctx, "t1", i, w, "create_exclusive", res[w],
                             content_seen=(rd.get(w) or {}).get("text"), bytes_seen=(rd.get(w) or {}).get("bytes"),
                             wait_ms=(rd.get(w) or {}).get("wait_ms")))
        if i % 100 == 0:
            log(f"t1: {i}/{rounds} rounds, multi-winner={multi}, zero-winner={zero}")
    ctx.write_jsonl("t1", "rounds.jsonl", rows)
    ws = _win_split(ctx, wins)
    an = {"rounds": rounds, "s1": multi, "s3_kill": s3_kill, "s3_investigate": s3_inv, "zero_winner_rounds": zero,
          "multi_winner_rounds": multi, "error_classes": dict(errs), "read_wait_ms": vstats(read_ms),
          "wins": dict(wins), **ws}
    line = (f"{rounds} rounds, {multi} multi-winner, {zero} zero-winner, wins {dict(wins)}, "
            f"agreement: {s3_kill} different / {s3_inv} unreadable")
    return an, line


def run_t3(ctx: Ctx):
    rounds = ctx.args.rounds
    coord, W = ctx.coord, ctx.workers
    head = ctx.rel("t3", "head")
    ctx.mk(head)
    fresh = ctx.stale if ctx.args.stale_bound is not None else None
    rows, wins, errs = [], Counter(), Counter()
    multi = zero = s3_kill = s3_inv = 0
    stale_first = stale_fixed = 0
    claimed: dict = {}
    parents: Counter = Counter()
    expected_head = 0
    read_ms = []
    for i in range(1, rounds + 1):
        kw = {"dir": head, "round": i}
        if fresh:
            kw["fresh_wait_s"] = fresh
        res = coord.wait(coord.req_all(W, "head_commit", jitter_ms=ctx.jitter, **kw), 120 + (fresh or 0))
        creators = [w for w in W if res[w]["result"] == "win" or res[w].get("created")]
        winners = [w for w in W if res[w]["result"] == "win"]
        for w in W:
            if res[w]["result"] != "win":
                errs[res[w]["error"]] += 1
            f0 = res[w].get("first")
            if f0 is not None and f0[0] < expected_head:
                stale_first += 1
                s2 = res[w].get("second")
                if s2 and s2[0] >= expected_head:
                    stale_fixed += 1
        for w in winners:
            wins[w] += 1
        by_version: dict = {}
        for w in creators:
            by_version.setdefault(res[w]["version"], []).append(w)
        rd = {}
        if creators:
            tgt = res[creators[0]]["target"]
            rd = coord.wait(coord.req_all(W, "read", target=tgt, wait_s=ctx.stale), ctx.stale + 120)
        if any(len(v) >= 2 for v in by_version.values()):
            multi += 1
        elif not creators:
            zero += 1
        elif len(winners) == 1:
            for w in W:
                c = _classify_read(rd[w], winners[0])
                read_ms.append(rd[w]["wait_ms"])
                if c == "different":
                    s3_kill += 1
                elif c != "ok":
                    s3_inv += 1
        for w in winners:
            claimed[res[w]["version"]] = f"{w}:{i}"
            parents[res[w]["parent"]] += 1
        if winners:
            expected_head = res[winners[0]]["version"]
        for w in W:
            r = res[w]
            rows.append(_row(ctx, "t3", i, w, "head_commit", r, version=r.get("version"), parent=r.get("parent"),
                             first=r.get("first"), second=r.get("second"),
                             content_seen=(rd.get(w) or {}).get("text"), bytes_seen=(rd.get(w) or {}).get("bytes")))
        if i % 100 == 0:
            log(f"t3: {i}/{rounds} rounds, multi-creator={multi}, zero-winner={zero}")
    ctx.write_jsonl("t3", "rounds.jsonl", rows)
    ver = coord.call(W[0], "verify_dir", timeout=ctx.stale + 120, dir=head, pattern="head",
                     expected={str(k): v for k, v in claimed.items()}, wait_s=ctx.stale)
    mx = max(claimed) if claimed else 0
    gaps = [v for v in range(1, mx + 1) if v not in claimed]
    phantoms = [v for v in ver["present"] if v not in claimed]
    forks = sum(c - 1 for c in parents.values() if c > 1)
    s1 = multi + len(ver["mismatch"]) + forks
    ws = _win_split(ctx, wins)
    an = {"rounds": rounds, "s1": s1, "s3_kill": s3_kill, "s3_investigate": s3_inv + len(ver["missing"]),
          "zero_winner_rounds": zero, "multi_winner_rounds": multi, "error_classes": dict(errs),
          "read_wait_ms": vstats(read_ms), "wins": dict(wins), "gaps": gaps, "unclaimed_versions": phantoms,
          "content_mismatch": ver["mismatch"], "stale_first_reads": stale_first,
          "stale_fixed_by_second_probe": stale_fixed, "fresh_read": bool(fresh), "forks": forks,
          **ws}
    line = (f"{rounds} rounds{' (fresh-read ' + str(fresh) + ' s)' if fresh else ''}, {multi} multi-creator, "
            f"{zero} zero-winner, {forks} forks, {len(gaps)} gaps, {len(phantoms)} unclaimed (orphans), "
            f"stale first reads {stale_first}, "
            f"wins {dict(wins)}")
    return an, line


def run_t2(ctx: Ctx):
    coord, W = ctx.coord, ctx.workers
    d = ctx.rel("t2", "lock")
    ctx.mk(d)
    total = ctx.args.rounds
    quota = math.ceil(total / len(W))
    timeout = max(120.0, total * 0.5)
    res = coord.wait(coord.req_all(W, "t2_run", dir=d, quota=quota, hold_max_ms=20, timeout_s=timeout), timeout + 120)
    claims: dict = {}
    rows = []
    acq_ms, attempts_l, errs, anomalies = [], [], Counter(), []
    per_worker = Counter()
    for w in W:
        for e in res[w]["events"]:
            claims.setdefault(e["gen"], []).append((w, e))
            acq_ms.append(e["acquire_ms"])
            attempts_l.append(e["attempts"])
            per_worker[w] += 1
            rows.append({"test": "t2", "worker": w, "machine": ctx.winfo(w)[0], "path_form": ctx.winfo(w)[1],
                         "op": "acquire", **e})
        errs.update(res[w]["errors"])
        anomalies += [f"{w}: {a}" for a in res[w]["anomalies"]]
    ctx.write_jsonl("t2", "rounds.jsonl", rows)
    multi = {g: [c[0] for c in v] for g, v in claims.items() if len(v) > 1}
    mx = max(claims) if claims else 0
    gaps = [g for g in range(1, mx + 1) if g not in claims]
    expected = {str(g): v[0][1]["acquire_id"] for g, v in claims.items()}
    vres = coord.wait(coord.req_all(W, "verify_dir", dir=d, pattern="gen", expected=expected, wait_s=ctx.stale),
                      ctx.stale * 3 + 120)
    mism, miss, phantoms = set(), set(), set()
    for w in W:
        mism |= set(vres[w]["mismatch"])
        miss |= set(vres[w]["missing"])
        phantoms |= {g for g in vres[w]["present"] if g not in claims}
    n_acq = sum(per_worker.values())
    s1 = len(multi) + len(gaps) + len(mism - set(multi))
    ws = _win_split(ctx, per_worker)
    an = {"rounds": n_acq, "s1": s1, "s3_kill": 0, "s3_investigate": len(miss), "zero_winner_rounds": 0,
          "generations": mx, "multi_holder_generations": {str(k): v for k, v in multi.items()}, "gaps": gaps,
          "content_mismatch": sorted(mism), "unclaimed_generations": sorted(phantoms),
          "acquire_ms": vstats(acq_ms), "attempts_per_acquisition": vstats(attempts_l), "acquisitions": dict(per_worker),
          "error_classes": dict(errs), "anomalies": anomalies, **ws}
    line = (f"{n_acq} acquisitions, {mx} generations, {len(multi)} with >1 holder, {len(gaps)} gaps, "
            f"{len(phantoms)} unclaimed, acquire p50/p99/max ms {an['acquire_ms']['p50']:.0f}/"
            f"{an['acquire_ms']['p99']:.0f}/{an['acquire_ms']['max']:.0f}" if acq_ms else "no acquisitions")
    return an, line


# ----- T4 ---------------------------------------------------------------------------------

def _rename_rounds(ctx: Ctx, test: str, rounds: int, kind: str, size: int):
    coord, W = ctx.coord, ctx.workers
    rows, errs = [], Counter()
    doubles = 0
    b1_fail = 0
    reads = 0
    for i in range(1, rounds + 1):
        d = ctx.rel(test, f"round-{i:04d}")
        ctx.mk(d)
        seed = f"{test}-{ctx.label}-{i}"
        coord.wait(coord.req_all(W, "rename_prep", dir=d, kind=kind, seed=seed, size=size, round=i), 180)
        res = coord.wait(coord.req_all(W, "rename_go", dir=d, jitter_ms=ctx.jitter), 120)
        winners = [w for w in W if res[w]["result"] == "win"]
        if len(winners) >= 2:
            doubles += 1
        for w in W:
            if res[w]["result"] != "win":
                errs[res[w]["error"]] += 1
        hs = {}
        if kind == "blob" and winners:
            hs = coord.wait(coord.req_all(W, "hash", target=f"{d}/target.bin", wait_s=ctx.stale), ctx.stale + 180)
            exp = hashlib.sha256(det_bytes(seed, size)).hexdigest()
            for w in W:
                reads += 1
                if hs[w].get("sha256") != exp:
                    b1_fail += 1
        for w in W:
            rows.append(_row(ctx, test, i, w, "rename_no_replace", res[w],
                             content_seen=(hs.get(w) or {}).get("sha256"), bytes_seen=(hs.get(w) or {}).get("bytes")))
        if i % 100 == 0:
            log(f"{test}: {i}/{rounds}")
    ctx.write_jsonl(test, "rounds.jsonl", rows)
    return rows, dict(errs), doubles, b1_fail, reads


def run_t4a(ctx: Ctx):
    n = ctx.args.rounds
    _rows, errs, doubles, _b, _r = _rename_rounds(ctx, "t4a", n, "text", 0)
    an = {"rounds": n, "double_success_rounds": doubles, "error_classes": errs,
          "rename_no_replace_exclusive": doubles == 0, "s1": 0}
    return an, f"{n} rounds, {doubles} double successes (informational)"


def run_t4b(ctx: Ctx):
    n = ctx.args.t4b_rounds
    _rows, errs, doubles, b1, reads = _rename_rounds(ctx, "t4b", n, "blob", 4 << 20)
    an = {"rounds": n, "reads": reads, "b1_fail": b1, "double_success_rounds": doubles, "error_classes": errs,
          "s1": 0}
    return an, f"{n} rounds x {len(ctx.workers)} readers, {b1} hash mismatches, {doubles} double renames"


# ----- T5 ---------------------------------------------------------------------------------

def run_t5(ctx: Ctx):
    coord, W = ctx.coord, ctx.workers
    if len(W) < 2:
        raise HarnessError("t5 needs at least 2 workers")
    for m in ("a", "b", "c"):
        ctx.mk(ctx.rel("t5", f"m-{m}"))
    samples = ctx.args.t5_samples
    timeout = float(ctx.args.t5_timeout_s)
    lat = {"a": [], "b": [], "c": []}
    notseen = Counter()
    rows = []
    for s in range(1, samples + 1):
        creator = W[s % len(W)]
        obs = [w for w in W if w != creator]
        methods = {m: {"dir": ctx.rel("t5", f"m-{m}"), "name": f"s{s:04d}-{creator[-12:]}.json"} for m in "abc"}
        coord.wait(coord.req_all(obs, "t5_arm", methods=methods, timeout_s=timeout, poll_ms=50), 120)
        coord.call(creator, "t5_create", methods=methods)
        res = coord.wait(coord.req_all(obs, "t5_created", timeout_s=timeout), timeout + 900)
        for w in obs:
            for m in "abc":
                v = res[w]["latency_ms"][m]
                if v is None:
                    notseen[m] += 1
                else:
                    lat[m].append(v)
                rows.append({"method": m, "sample": s, "latency_ms": v, "observer": w, "creator": creator})
        if s % 20 == 0:
            log(f"t5: {s}/{samples}")
        time.sleep(0.2)
    ctx.write_jsonl("t5", "latency.jsonl", rows)
    st = {m: vstats(lat[m]) for m in "abc"}
    allv = [v for m in "abc" for v in lat[m]]
    mx = max(allv) if allv else None
    an = {"rounds": samples, "latency_ms": st, "not_seen": dict(notseen), "max_ms": mx, "s1": 0,
          "method_names": {"a": "scandir of parent", "b": "by-name open (cold)",
                           "c": "by-name open after a miss (primed not-found cache)"}}
    line = ", ".join(f"{m}: p50/p99/max {st[m]['p50']:.0f}/{st[m]['p99']:.0f}/{st[m]['max']:.0f} ms"
                     for m in "abc" if st[m]["n"]) + (f"; NOT SEEN {dict(notseen)}" if notseen else "")
    return an, line


# ----- T6 ---------------------------------------------------------------------------------

def run_t6(ctx: Ctx):
    coord, W = ctx.coord, ctx.workers
    if len(W) < 2:
        raise HarnessError("t6 needs at least 2 workers")
    writer, readers = W[0], W[1:]
    ctx.mk(ctx.rel("t6"))
    target = ctx.rel("t6", "replaced.bin")
    size = 16384
    coord.call(writer, "t6_init", target=target, size=size)
    rfuts = coord.req_all(readers, "t6_read", target=target, size=size)
    time.sleep(1.0)
    wres = coord.call(writer, "t6_write", timeout=600, target=target, size=size, iters=ctx.args.rounds)
    coord.broadcast("t6_stop")
    rres = coord.wait(rfuts, 120)
    tot = Counter()
    for w in readers:
        tot.update(rres[w]["counts"])
    anomalies = {k: v for k, v in tot.items() if k not in ("reads", "ok")}
    an = {"rounds": wres["replaced"], "writer": writer, "writer_result": wres, "reader_counts": dict(tot),
          "gap_or_torn_reads": sum(v for k, v in tot.items() if k in ("notfound", "zero", "mixed", "other_torn")),
          "s1": 0}
    line = (f"{wres['replaced']} replaces ({wres['retries']} retries, {wres['failures']} failed), "
            f"{tot['reads']} reads: ok {tot['ok']}, anomalies {anomalies or 'none'}")
    return an, line


# ----- T8a --------------------------------------------------------------------------------

def run_t8a(ctx: Ctx):
    coord, W = ctx.coord, ctx.workers
    if len(W) < 2:
        raise HarnessError("t8a needs at least 2 workers")
    n = ctx.args.t8a_kills
    ctx.mk(ctx.rel("t8a"))
    modes = ["pre_write", "mid_write", "post_write", "post_fsync"]
    size, chunk = 65536, 4096
    nchunks = size // chunk
    rows = []
    probed: dict = {}
    s2 = 0
    ran = 0
    states = Counter()
    for k in range(1, n + 1):
        victim, prober = W[k % len(W)], W[(k + 1) % len(W)]
        mode = modes[k % 4]
        rel = ctx.rel("t8a", f"kill-{k:04d}.rec")
        stop_after = random.randint(1, nchunks - 1)
        kr = coord.call(victim, "t8a_kill", timeout=180, target=rel, mode=mode, size=size, chunk=chunk,
                        stop_after=stop_after)
        pr = None
        if kr["created"]:
            ran += 1
            pr = coord.call(prober, "t8a_probe", timeout=120, target=rel, size=size)
            probed.setdefault(prober, []).append(rel)
            if pr["create"]["result"] == "win" or pr["create"]["created"]:
                s2 += 1
            sz = pr["size"]
            states[f"{mode}:" + ("missing" if sz is None else "empty" if sz == 0 else
                                 "full" if (sz == size and pr["prefix_ok"]) else "partial")] += 1
        rows.append({"test": "t8a", "kill": k, "mode": mode, "victim": victim, "prober": prober,
                     "stop_after": stop_after, "child": kr, "probe": pr})
        if k % 50 == 0:
            log(f"t8a: {k}/{n} kills, create-succeeded-after-create={s2}")
    log(f"t8a: waiting {ctx.args.t8_settle_s} s before re-reading every torn file ...")
    time.sleep(float(ctx.args.t8_settle_s))
    changed = 0
    for w, rels in probed.items():
        rr = coord.call(w, "t8a_reread", timeout=600, targets=rels)["files"]
        for row in rows:
            if row["probe"] and row["prober"] == w:
                later = rr.get(row["child"] and row["probe"] and ctx.rel("t8a", f"kill-{row['kill']:04d}.rec"))
                row["reread"] = later
                if later and later["size"] != row["probe"]["size"]:
                    changed += 1
    ctx.write_jsonl("t8a", "kills.jsonl", rows)
    an = {"rounds": ran, "kills_requested": n, "s2": s2, "states": dict(states), "size_changed_later": changed,
          "s1": 0}
    line = (f"{ran} kills with a returned create, {s2} second creates SUCCEEDED, states {dict(states)}, "
            f"{changed} files changed size after the settle")
    return an, line


# ----- T8b --------------------------------------------------------------------------------

def run_t8b(ctx: Ctx):
    coord, W = ctx.coord, ctx.workers
    if len(W) < 2:
        raise HarnessError("t8b needs at least 2 workers")
    my_machine = socket.gethostname()
    cand = [w for w in W if coord.info[w].get("machine") != my_machine]
    victim = (cand or W)[-1]
    prober = [w for w in W if w != victim][0]
    reps = ctx.args.t8b_reps
    hold = float(ctx.args.t8b_hold_s)
    size = 65536
    ctx.mk(ctx.rel("t8b"))
    log(f"t8b: victim = {victim} (drop ITS network during each hold), prober = {prober}")
    rows = []
    s2 = 0
    landed = 0
    for r in range(1, reps + 1):
        rel = ctx.rel("t8b", f"rep-{r:02d}.rec")
        coord.call(victim, "t8b_open", target=rel)
        log(f"t8b rep {r}/{reps}: HOLDING - the victim machine's worker is holding for {hold:.0f} s. "
            f"DROP ITS NETWORK NOW (see README).")
        ffut = coord.req(victim, "t8b_finish", target=rel, hold_s=hold, size=size)
        time.sleep(max(1.0, hold / 3.0))
        pr = coord.call(prober, "t8a_probe", timeout=180, target=rel, size=size)
        if pr["create"]["result"] == "win" or pr["create"]["created"]:
            s2 += 1
        fin = coord.wait({victim: ffut}, hold + 900)[victim]
        time.sleep(10)
        rr = coord.call(prober, "t8b_reread", timeout=120, target=rel, size=size)
        if rr["full"]:
            landed += 1
        rows.append({"test": "t8b", "rep": r, "probe": pr, "finish": fin, "reread": rr})
        log(f"t8b rep {r}: probe create={pr['create']['result']}, victim write={fin['outcome']} "
            f"({fin['error']}), landed full={rr['full']}")
    ctx.write_jsonl("t8b", "reps.jsonl", rows)
    an = {"rounds": reps, "s2": s2, "writes_landed_after_reconnect": landed, "victim": victim, "s1": 0}
    line = f"{reps} reps, {s2} second creates SUCCEEDED, victim write landed in full {landed}/{reps}"
    return an, line


RUNNERS = {"t1": run_t1, "t2": run_t2, "t3": run_t3, "t4a": run_t4a, "t4b": run_t4b, "t5": run_t5, "t6": run_t6,
           "t8a": run_t8a, "t8b": run_t8b}


def cmd_coord(args) -> int:
    root = args.root
    check_run_id(args.run)
    init_root(root, allow_create=True)
    label = sanitize(args.label)
    tests = [t.strip().lower() for t in args.tests.split(",") if t.strip()]
    bad = [t for t in tests if t not in RUNNERS]
    if bad:
        raise SpikeError(f"unknown test(s) {bad}; valid: {','.join(ALL_TESTS)} "
                         f"(T7 = rerun t1,t3 with other path forms; T9 = rerun t1,t5 with a Linux worker)")
    run_dir = os.path.join(root, args.run)
    os.makedirs(run_dir, exist_ok=True)
    nonce = uuid.uuid4().hex
    coord = Coordinator(args.port, nonce)
    info = {"format": 1, "tool": f"smb_race {VERSION}", "run": args.run, "label": label, "port": args.port,
            "addrs": list(args.addr or []) + local_addrs(), "host": socket.gethostname(), "nonce": nonce,
            "plan": {"tests": tests, "rounds": args.rounds, "workers": args.workers}, "started_utc": now_utc()}
    jwrite(os.path.join(run_dir, f"coordinator-{label}.json"), info)
    jwrite(os.path.join(run_dir, "coordinator.json"), info)
    log(f"coordinator listening on port {args.port}; waiting for {args.workers} workers (label {label}) ...")
    try:
        free_before = shutil.disk_usage(root).free
    except OSError:
        free_before = None
    started = now_utc()
    results = {}
    try:
        coord.wait_workers(args.workers, args.wait_s)
        ctx = Ctx(args, coord, run_dir, label)
        for t in tests:
            log(f"=== {t.upper()} ===")
            t0 = time.time()
            try:
                an, line = RUNNERS[t](ctx)
                results[t] = {"status": "DONE", "analysis": an, "line": line, "seconds": time.time() - t0,
                              "fresh_read": bool(t == "t3" and args.stale_bound is not None)}
                try:
                    results[t]["growth"] = dir_growth(ctx.abs(f"{t}-{label}"))
                except Exception:
                    pass
                log(f"{t}: {line}")
            except Exception as e:
                results[t] = {"status": "ERROR", "error": f"{type(e).__name__}: {e}",
                              "trace": traceback.format_exc(), "seconds": time.time() - t0}
                log(f"{t}: ERROR {e}")
        workers = []
        for w in coord.order:
            i = coord.info[w]
            workers.append({"id": w, "machine": i.get("machine"), "form": i.get("form"), "platform": i.get("platform"),
                            "python": i.get("python"), "clock_offset_ms": i.get("clock_offset_ms"),
                            "clock_rtt_ms": i.get("clock_rtt_ms")})
    finally:
        coord.close()
    try:
        free_after = shutil.disk_usage(root).free
    except OSError:
        free_after = None
    forms = sorted({w["form"] for w in workers})
    plats = {w["platform"] for w in workers}
    machines = sorted({w["machine"] for w in workers})
    if "dfs" in forms:
        kind = "dfs"
    elif forms == ["drive", "unc"]:
        kind = "mixed"
    else:
        kind = forms[0] if len(forms) == 1 else "mixed"
    label_doc = {"format": 1, "run": args.run, "label": label, "form_kind": kind, "forms": forms,
                 "machines": machines, "has_linux": any(p.startswith("linux") for p in plats), "workers": workers,
                 "started_utc": started, "finished_utc": now_utc(), "tests": results,
                 "args": {"rounds": args.rounds, "jitter_ms": args.jitter_ms, "stale_bound": args.stale_bound,
                          "model_files": args.model_files},
                 "growth": {"free_before": free_before, "free_after": free_after}, "selftest": bool(args.selftest)}
    jwrite(os.path.join(run_dir, f"label-{label}.json"), label_doc)
    summ = build_summary(root, args.run)
    print(render_summary(summ))
    return 0


# ============================================================================= SUMMARY

MIN_ROUNDS = {"t1": 1000, "t2": 1000, "t3": 1000, "t4b": 200, "t8a": 300}
S1_COVERAGE = {"drive": ["t1", "t2", "t3"], "unc": ["t1", "t3"], "mixed": ["t1", "t3"]}


def _ceil10(x):
    return int(math.ceil(x / 10.0) * 10) if x else 10


def build_summary(root: str, run: str, e1_override=None, e1_note=None) -> dict:
    run_dir = os.path.join(root, run)
    labels = []
    for n in sorted(os.listdir(run_dir)):
        if re.fullmatch(r"label-.+\.json", n):
            labels.append(jread(os.path.join(run_dir, n)))
    envs = []
    for n in sorted(os.listdir(run_dir)):
        if re.fullmatch(r"env-.+\.json", n):
            try:
                envs.append(jread(os.path.join(run_dir, n)))
            except (OSError, ValueError):
                pass
    selftest = any(l.get("selftest") for l in labels)
    best: dict = {}   # (form_kind, test) -> list of (label, analysis, test_doc)
    errors, gaps, flags = [], [], []
    for l in labels:
        for t, td in l["tests"].items():
            if td["status"] != "DONE":
                errors.append(f"{t} in {l['label']}: {td.get('error')}")
                continue
            best.setdefault((l["form_kind"], t), []).append((l, td))

    def runs(kind, t, fresh=False):
        return [(l, td) for l, td in best.get((kind, t), []) if bool(td.get("fresh_read")) == fresh]

    def violations(tests, key):
        total, where = 0, []
        for (kind, t), lst in best.items():
            if t in tests:
                for l, td in lst:
                    v = td["analysis"].get(key, 0)
                    if v:
                        total += v
                        where.append(f"{t}/{l['label']}: {v}")
        return total, where

    def covered(kind, t, min_rounds):
        lst = runs(kind, t)
        if not lst:
            gaps.append(f"{t} not run with path form '{kind}'")
            return False
        ok = True
        for l, td in lst:
            if len(l["machines"]) < 2:
                gaps.append(f"{t}/{l['label']}: workers all on ONE machine ({l['machines'][0]}); a real race needs two")
                ok = False
        if max(td["analysis"].get("rounds", 0) for _l, td in lst) < min_rounds:
            gaps.append(f"{t} '{kind}': fewer than {min_rounds} rounds (reduced run)")
            ok = False
        for l, td in lst:
            if t in ("t1", "t3") and td["analysis"].get("race_exercised") is False:
                flags.append(f"{t}/{l['label']}: race not exercised (win split {td['analysis'].get('split')}); "
                             f"re-run with --jitter-ms 10")
                ok = False
        return ok

    kinds_present = {k for (k, _t) in best}
    crit = {}
    # S1
    v, where = violations({"t1", "t2", "t3"}, "s1")
    cov = True
    for kind in set(S1_COVERAGE) | ({"dfs"} if "dfs" in kinds_present else set()):
        for t in S1_COVERAGE.get(kind, ["t1", "t3"]):
            cov &= covered(kind, t, MIN_ROUNDS[t])
    crit["S1"] = ("FAIL" if v else "PASS" if cov else "INCONCLUSIVE",
                  f"{v} violations ({', '.join(where)})" if v else
                  "no round/generation/version had two creators; locks dense" if cov else "coverage incomplete")
    # S2
    v2, where2 = violations({"t8a", "t8b"}, "s2")
    cov2 = covered("drive", "t8a", MIN_ROUNDS["t8a"])
    crit["S2"] = ("FAIL" if v2 else "PASS" if cov2 else "INCONCLUSIVE",
                  f"{v2} second-creates succeeded on a taken name ({', '.join(where2)})" if v2 else
                  "no second create ever succeeded after a killed/dropped creator" if cov2 else "t8a coverage incomplete")
    # S3
    kill, w3 = violations({"t1", "t3"}, "s3_kill")
    inv, w3i = violations({"t1", "t2", "t3"}, "s3_investigate")
    if kill:
        crit["S3"] = ("FAIL", f"{kill} reads saw a DIFFERENT winner's content ({', '.join(w3)})")
    elif inv:
        crit["S3"] = ("INVESTIGATE", f"{inv} reads empty/torn/never seen within the stale bound ({', '.join(w3i)})")
    elif runs("drive", "t1") and runs("drive", "t3"):
        crit["S3"] = ("PASS", "every worker read the winner's content within the stale bound")
    else:
        crit["S3"] = ("INCONCLUSIVE", "t1/t3 not run with drive letters")
    # L1
    zr = [(l["label"], t, td["analysis"]["zero_winner_rounds"], td["analysis"]["rounds"])
          for (kind, t), lst in best.items() if t in ("t1", "t3") for l, td in lst]
    bad = [f"{lb}/{t}: {z}/{r}" for lb, t, z, r in zr if r and z / r > 0.005]
    crit["L1"] = ("FAIL" if bad else "PASS" if zr else "NOT_RUN",
                  ("zero-winner rounds above 0.5%: " + ", ".join(bad) + " (not a kill: see error classes)") if bad
                  else "zero-winner rounds <= 0.5%")
    # V1 / stale bound
    t5max = [td["analysis"]["max_ms"] for (k, t), lst in best.items() if t == "t5" for _l, td in lst
             if td["analysis"].get("max_ms") is not None]
    notseen = sum(sum(td["analysis"]["not_seen"].values()) for (k, t), lst in best.items() if t == "t5"
                  for _l, td in lst)
    stale_suggest = None
    if t5max:
        mx = max(t5max) / 1000.0
        stale_suggest = _ceil10(2 * mx)
        crit["V1"] = ("PASS" if mx <= 30 and not notseen else "FAIL",
                      f"max first-seen {mx:.1f} s; suggested STALE_BOUND_S = {stale_suggest} (design default 30)"
                      + (f"; {notseen} samples never seen" if notseen else ""))
    else:
        crit["V1"] = ("NOT_RUN", "t5 not run")
    # R1, H1
    dbl = sum(td["analysis"]["double_success_rounds"] for (k, t), lst in best.items() if t == "t4a" for _l, td in lst)
    crit["R1"] = ("INFO", f"{dbl} rounds where two renames both succeeded (informational)"
                  if any(t == "t4a" for (_k, t) in best) else "t4a not run")
    h = [td["analysis"]["reader_counts"] for (k, t), lst in best.items() if t == "t6" for _l, td in lst]
    crit["H1"] = ("INFO", "; ".join(f"readers: {c}" for c in h) if h else "t6 not run")
    # B1
    b1, wb = violations({"t4b"}, "b1_fail")
    covb = covered("drive", "t4b", MIN_ROUNDS["t4b"])
    crit["B1"] = ("FAIL" if b1 else "PASS" if covb else "INCONCLUSIVE",
                  f"{b1} blob reads with wrong bytes" if b1 else "every concurrent-rename blob read back intact"
                  if covb else "t4b coverage incomplete")
    # O1: an exclusive create that left a name nobody owns (RUN1: 334/1000 in T3 with v1.0's call).
    # Never a second owner, so not an S1 kill; but showsync must burn the number (versions) or
    # tombstone it after the stale bound (locks), so any orphan needs the lead's look.
    orph, wo = 0, []
    for (kind, t), lst in best.items():
        for l, td in lst:
            a = td["analysis"]
            n_o = len(a.get("unclaimed_versions", [])) if t == "t3" else (
                len(a.get("unclaimed_generations", [])) if t == "t2" else 0)
            if n_o:
                orph += n_o
                wo.append(f"{t}/{l['label']}: {n_o}")
    if orph:
        crit["O1"] = ("INVESTIGATE", f"{orph} names created that no worker owns ({', '.join(wo)}); "
                                     f"showsync burns / tombstones them - decide if the rate is acceptable")
    elif runs("drive", "t3"):
        crit["O1"] = ("PASS", "every created name has an owner (no orphan records)")
    else:
        crit["O1"] = ("NOT_RUN", "t3 not run")
    # E1
    crit["E1"] = _eval_e1(envs, e1_override, e1_note)
    gating = ["S1", "S2", "S3", "B1", "O1", "E1"]
    if any(crit[c][0] == "FAIL" for c in gating):
        verdict = "SERVICE_ONLY"
    elif all(crit[c][0] == "PASS" for c in gating):
        verdict = "TRUSTED_OK"
    else:
        verdict = "INCONCLUSIVE"
    reasons = [f"{c}: {crit[c][1]}" for c in gating if crit[c][0] not in ("PASS",)]
    # store growth
    growth = _growth_report(labels, best)
    # AC5
    t1d = runs("drive", "t1")
    ac5 = bool(t1d and any(td["analysis"]["rounds"] >= 1000 and td["analysis"]["s1"] == 0
                           and td["analysis"]["zero_winner_rounds"] == 0 and len(l["machines"]) >= 2 for l, td in t1d))
    summary = {"format": 1, "tool": f"smb_race {VERSION}", "run": run, "root": root, "utc": now_utc(),
               "selftest": selftest, "verdict": verdict,
               "verdict_note": {"TRUSTED_OK": "trusted-network mode is viable on THIS share",
                                "SERVICE_ONLY": "trusted-network mode is dead on this share; service mode only",
                                "INCONCLUSIVE": "do not decide; see reasons"}[verdict],
               "criteria": {k: {"status": v[0], "detail": v[1]} for k, v in crit.items()},
               "reasons": reasons, "coverage_gaps": sorted(set(gaps)), "flags": sorted(set(flags)),
               "test_errors": errors, "ac5_doc110": ac5, "suggested_stale_bound_s": stale_suggest,
               "store_growth": growth, "labels": [l["label"] for l in labels],
               "workers": [w for l in labels for w in l["workers"]],
               "tests": {f"{t}/{l['label']}": {"form": l["form_kind"], "status": td["status"], "line": td.get("line"),
                                               "analysis": td.get("analysis"), "error": td.get("error")}
                         for l in labels for t, td in l["tests"].items()}}
    jwrite(os.path.join(run_dir, "summary.json"), summary)
    return summary


def _eval_e1(envs, override, note):
    if override:
        return ("PASS" if override == "pass" else "FAIL", f"lead attestation: {override} - {note or 'no note'}")
    if not envs:
        return ("INCONCLUSIVE", "no env-*.json recorded (run the `env` subcommand on every machine)")
    problems = []
    for e in envs:
        m = e.get("machine")
        if e.get("offline_files_enabled") is True:
            problems.append(f"{m}: Offline Files is ENABLED on the client (confirm the share's CachingMode = None)")
        if e.get("dfs_suspected") is True:
            problems.append(f"{m}: the UNC host differs from the SMB server it connected to: DFS namespace "
                            f"suspected (confirm a single folder target)")
        if e.get("dfs_suspected") is None and e.get("platform_family") == "windows":
            problems.append(f"{m}: DFS referral could not be checked from this client (Get-SmbConnection needs an "
                            f"ELEVATED shell; run `env` as administrator, and confirm with the NAS admin)")
        if e.get("offline_files_enabled") is None and e.get("platform_family") == "windows":
            problems.append(f"{m}: Offline Files state could not be read")
    if problems:
        return ("INCONCLUSIVE", "UNVERIFIED: " + "; ".join(problems) + ". After checking with the NAS admin re-run "
                "`report --e1 pass --e1-note \"...\"` (or --e1 fail).")
    return ("PASS", f"Offline Files off / absent and no DFS referral detected on {len(envs)} machine(s); "
            f"server-side settings still need the NAS admin's nas-settings.txt")


def _growth_report(labels, best):
    small = []
    free_delta = []
    per_test = {}
    for l in labels:
        g = l.get("growth", {})
        if g.get("free_before") is not None and g.get("free_after") is not None:
            free_delta.append({"label": l["label"], "free_bytes_consumed": g["free_before"] - g["free_after"]})
        for t, td in l["tests"].items():
            gr = td.get("growth")
            if gr:
                per_test[f"{t}/{l['label']}"] = gr
                if gr.get("small_alloc_avg"):
                    small.append(gr["small_alloc_avg"])
    avg = (sum(small) / len(small)) if small else None
    mf = 2000
    for l in labels:
        mf = l.get("args", {}).get("model_files") or mf
    model = None
    if avg:
        # modeled check-in METADATA: head + gen + released + seen + 3 audit records, each at the measured
        # per-small-file allocation, plus one manifest blob (~140 B per file entry, rounded up to allocation unit).
        records = 7
        manifest_logical = 140 * mf + 200
        unit = max(avg, 512)
        manifest_alloc = math.ceil(manifest_logical / unit) * unit
        model = {"records_per_checkin": records, "avg_small_file_alloc_bytes": avg, "model_files": mf,
                 "manifest_logical_bytes": manifest_logical,
                 "metadata_bytes_on_disk_per_checkin": records * avg + manifest_alloc}
    return {"per_test": per_test, "free_space_consumed": free_delta, "metadata_model": model,
            "note": ("This measures METADATA overhead only (records + manifest, and the NAS's small-file allocation). "
                     "Payload growth - bytes of changed blobs added per check-in for a typical scene, route caches "
                     "included (doc 115 section 9 ruling 4) - depends on real scene content and belongs to the "
                     "PILOT: record the bytes added under blobs/ per check-in there. The spike does not read "
                     "project data.")}


def render_summary(s: dict) -> str:
    L = []
    L.append("=" * 78)
    L.append(f"SMB race spike summary - run {s['run']}" + ("   [SELF-TEST: NOT EVIDENCE]" if s["selftest"] else ""))
    L.append(f"root: {s['root']}")
    ms = sorted({w['machine'] for w in s["workers"]})
    L.append(f"machines: {', '.join(ms)};  labels: {', '.join(s['labels'])}")
    L.append("=" * 78)
    L.append("TESTS")
    for k, t in sorted(s["tests"].items()):
        tag = "ERROR" if t["status"] != "DONE" else "done "
        L.append(f"  {k:<14} [{t['form']:<5}] {tag} {t.get('line') or t.get('error')}")
    L.append("")
    L.append("CRITERIA (gating: S1 S2 S3 B1 O1 E1)")
    for c in ("S1", "S2", "S3", "L1", "V1", "R1", "B1", "O1", "H1", "E1"):
        v = s["criteria"][c]
        L.append(f"  {c}  {v['status']:<12} {v['detail']}")
    L.append("")
    L.append(f"Doc 110 AC5 (T1: 1000 rounds, exactly one winner each, two machines): "
             f"{'MET' if s['ac5_doc110'] else 'NOT MET'}")
    if s.get("suggested_stale_bound_s"):
        L.append(f"Suggested STALE_BOUND_S from T5: {s['suggested_stale_bound_s']} (doc 111 default 30)")
    for g in s["coverage_gaps"]:
        L.append(f"  coverage gap: {g}")
    for g in s["flags"]:
        L.append(f"  flag: {g}")
    for g in s["test_errors"]:
        L.append(f"  test error: {g}")
    sg = s["store_growth"]
    L.append("")
    L.append("STORE GROWTH (doc 115 ruling 4)")
    m = sg.get("metadata_model")
    if m:
        L.append(f"  modeled check-in METADATA on this NAS: ~{m['metadata_bytes_on_disk_per_checkin'] / 1024:.1f} KiB on "
                 f"disk ({m['records_per_checkin']} records x {m['avg_small_file_alloc_bytes']:.0f} B allocated "
                 f"+ manifest of {m['model_files']} files)")
    for fd in sg["free_space_consumed"]:
        L.append(f"  free space consumed by label {fd['label']}: {fd['free_bytes_consumed'] / (1 << 20):.1f} MiB "
                 f"(noisy if others use the share)")
    L.append("  PAYLOAD growth per check-in is NOT measurable here: it belongs to the pilot.")
    L.append("")
    L.append(f"GATE VERDICT: {s['verdict']}  -  {s['verdict_note']}")
    for r in s["reasons"]:
        L.append(f"   - {r}")
    if s["selftest"]:
        L.append("   (self-test: single machine, reduced rounds - the verdict above is only a harness check)")
    L.append("=" * 78)
    return "\n".join(L)


def cmd_report(args) -> int:
    check_root_name(args.root)
    check_run_id(args.run)
    init_root(args.root, allow_create=False)
    s = build_summary(args.root, args.run, args.e1, args.e1_note)
    print(render_summary(s))
    return {"TRUSTED_OK": 0, "SERVICE_ONLY": 2, "INCONCLUSIVE": 3}[s["verdict"]]


# ============================================================================= ENV

def _ps(cmd: str, timeout: int = 40):
    try:
        r = subprocess.run(["powershell.exe", "-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
                            "-Command", cmd], capture_output=True, text=True, timeout=timeout)
        out = (r.stdout or "").strip()
        if r.returncode != 0 and not out:
            return {"error": (r.stderr or "").strip()[:500]}
        try:
            return json.loads(out) if out else None
        except ValueError:
            return {"raw": out[:3000]}
    except Exception as e:
        return {"error": repr(e)}


def _run_txt(cmd, timeout=30):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return (r.stdout or r.stderr or "").strip()[:6000]
    except Exception as e:
        return f"unavailable: {e!r}"


def collect_env(root: str, run: str) -> dict:
    e = {"format": 1, "tool": f"smb_race {VERSION}", "utc": now_utc(), "machine": socket.gethostname(),
         "run": run, "root": root, "python": sys.version, "platform": platform.platform(),
         "platform_family": "windows" if IS_WIN else "linux" if sys.platform.startswith("linux") else sys.platform}
    if IS_WIN:
        e["windows_version"] = list(sys.getwindowsversion())[:5]
        try:
            e["unc_of_root"] = unc_of_drive(root)
        except SpikeError as ex:
            e["unc_of_root"] = f"unresolved: {ex}"
        e["smb_connections"] = _ps("Get-SmbConnection | Select-Object ServerName,ShareName,UserName,Credential,Dialect,"
                                   "Redirected,NumOpens,ContinuouslyAvailable,Encrypted,Signed | ConvertTo-Json -Compress")
        e["smb_mapping"] = _ps("Get-SmbMapping | Select-Object LocalPath,RemotePath,Status | ConvertTo-Json -Compress")
        off = _ps("Get-CimInstance -ClassName Win32_OfflineFilesCache | Select-Object Enabled,Active,Locked | "
                  "ConvertTo-Json -Compress")
        e["offline_files_raw"] = off
        en = None
        if isinstance(off, dict) and "Enabled" in off:
            en = bool(off["Enabled"])
        elif isinstance(off, dict) and "error" in off:
            en = None
        elif off is None:
            en = False  # class returned nothing: feature absent
        e["offline_files_enabled"] = en
        try:
            import winreg
            vals = {}
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                                r"SYSTEM\CurrentControlSet\Services\LanmanWorkstation\Parameters") as k:
                for name in ("DirectoryCacheLifetime", "FileInfoCacheLifetime", "FileNotFoundCacheLifetime",
                             "DirectoryCacheEntriesMax", "FileInfoCacheEntriesMax", "FileNotFoundCacheEntriesMax"):
                    try:
                        vals[name] = winreg.QueryValueEx(k, name)[0]
                    except OSError:
                        vals[name] = "absent (Windows default: 10 s dir / 10 s file-info / 5 s not-found)"
            e["lanman_workstation"] = vals
        except Exception as ex:
            e["lanman_workstation"] = {"error": repr(ex)}
        e["net_use"] = _run_txt(["net", "use"])
        dfs = shutil.which("dfsutil")
        e["dfsutil_pktinfo"] = _run_txt([dfs, "/pktinfo"]) if dfs else "unknown - dfsutil not installed; ask the NAS admin"
        # DFS heuristic: the host the root was addressed by vs the server SMB actually connected to
        suspected = None
        try:
            unc = e["unc_of_root"] if isinstance(e["unc_of_root"], str) and e["unc_of_root"].startswith("\\\\") else None
            conns = e["smb_connections"]
            if isinstance(conns, dict):
                conns = [conns]
            if unc and isinstance(conns, list) and conns and "error" not in conns[0]:
                host = unc.split("\\")[2].split(".")[0].lower()
                servers = {str(c.get("ServerName", "")).split(".")[0].lower() for c in conns}
                suspected = host not in servers
        except Exception:
            suspected = None
        e["dfs_suspected"] = suspected
    else:
        e["uname"] = _run_txt(["uname", "-a"])
        mounts = []
        try:
            with open("/proc/mounts", "r") as f:
                for line in f:
                    parts = line.split()
                    if len(parts) >= 4 and root.startswith(parts[1]) and parts[2] in ("cifs", "smb3", "nfs", "nfs4"):
                        mounts.append(line.strip())
        except OSError:
            pass
        e["mounts"] = mounts
        e["offline_files_enabled"] = False
        e["dfs_suspected"] = None
    e["needs_nas_admin"] = ("Windows server: Get-SmbServerConfiguration | Format-List *; Get-SmbShare -Name <share> | "
                            "Format-List * (CachingMode, ContinuouslyAvailable); Get-DfsnFolderTarget. Samba: smbd -V; "
                            "testparm -s; df -T on the share path; vendor/model/firmware; snapshot schedule. "
                            "Paste into <run>\\nas-settings.txt")
    return e


def cmd_env(args) -> int:
    check_run_id(args.run)
    init_root(args.root, allow_create=True)
    run_dir = os.path.join(args.root, args.run)
    os.makedirs(run_dir, exist_ok=True)
    e = collect_env(args.root, args.run)
    name = f"env-{sanitize(e['machine'])}.json"
    jwrite(os.path.join(run_dir, name), e)
    ldir = args.local_dir or os.path.join(os.path.dirname(SCRIPT_PATH), "local_results", args.run)
    try:
        os.makedirs(ldir, exist_ok=True)
        jwrite(os.path.join(ldir, name), e)
    except OSError as ex:
        log(f"could not write the local copy: {ex}")
    log(f"wrote {os.path.join(run_dir, name)}")
    log(f"offline_files_enabled={e.get('offline_files_enabled')} dfs_suspected={e.get('dfs_suspected')}")
    return 0


# ============================================================================= CLEANUP

def _is_reparse(path: str) -> bool:
    try:
        st = os.lstat(path)
    except OSError:
        return False
    if os.path.islink(path):
        return True
    return bool(getattr(st, "st_file_attributes", 0) & 0x400)


def cmd_cleanup(args) -> int:
    check_root_name(args.root)
    check_run_id(args.run)
    if not marker_ok(args.root):
        raise SpikeError(f"{MARKER_NAME} not present in {args.root}: refusing to delete anything")
    run_dir = os.path.join(args.root, args.run)
    if not os.path.isdir(run_dir):
        log(f"nothing to clean: {run_dir} does not exist")
        return 0
    if _is_reparse(run_dir):
        raise SpikeError(f"{run_dir} is a reparse point/symlink: refusing")
    files, dirs, links = [], [], []
    stack = [run_dir]
    while stack:
        d = stack.pop()
        dirs.append(d)
        with os.scandir(d) as it:
            for e in it:
                if _is_reparse(e.path):
                    links.append(e.path)
                elif e.is_dir(follow_symlinks=False):
                    stack.append(e.path)
                else:
                    files.append(e.path)
    log(f"{run_dir}: {len(files)} files in {len(dirs)} directories" + (f"; {len(links)} reparse points will be left" if links else ""))
    if not args.yes:
        log("dry run. Re-run with --yes to delete.")
        return 0
    for f in files:
        try:
            os.chmod(f, 0o666)
        except OSError:
            pass
        os.remove(f)
    for d in sorted(dirs, key=len, reverse=True):
        try:
            os.rmdir(d)
        except OSError as e:
            log(f"left {d}: {e}")
    log("cleanup done" + (f" (reparse points left in place: {links})" if links else ""))
    return 0


# ============================================================================= SELFTEST

def _free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def _selftest_case(py, root, tmp, run, label, tests, rounds, extra, broken):
    port = _free_port()
    base_c = [py, "-I", SCRIPT_PATH, "coord", "--root", root, "--run", run, "--label", label, "--workers", "2",
              "--tests", tests, "--rounds", str(rounds), "--port", str(port), "--addr", "127.0.0.1", "--selftest"] + extra
    logc = open(os.path.join(tmp, f"{run}-coord.log"), "w")
    c = subprocess.Popen(base_c, stdout=logc, stderr=subprocess.STDOUT)
    ws = []
    for i in range(2):
        cmd = [py, "-I", SCRIPT_PATH, "worker", "--root", root, "--run", run, "--label", label, "--path-form",
               "drive", "--wait-s", "60", "--sim-drop"]
        if broken:
            cmd.append("--broken-create")
        ws.append(subprocess.Popen(cmd, stdout=open(os.path.join(tmp, f"{run}-w{i}.log"), "w"),
                                   stderr=subprocess.STDOUT))
    rc = c.wait(timeout=900)
    for w in ws:
        try:
            w.wait(timeout=30)
        except subprocess.TimeoutExpired:
            w.kill()
    logc.close()
    return rc


def _selftest_share0(tmp) -> bool:
    p = os.path.join(tmp, "share0-probe.json")
    f = open_create_new(p)
    try:
        try:
            open_create_new(p).close()
            return False  # second create succeeded: not exclusive
        except FileExistsError:
            pass
        if not IS_WIN:
            return True  # POSIX has no share modes; exclusivity checked above
        try:
            with open(p, "rb"):
                return False  # readable while held: not share mode 0
        except OSError as e:
            return is_sharing_violation(e)
    finally:
        f.close()


def cmd_selftest(args) -> int:
    py = sys.executable
    tmp = tempfile.mkdtemp(prefix="smbrace_selftest_", dir=args.tmp_dir)
    root = os.path.join(tmp, ROOT_DIRNAME)
    os.mkdir(root)
    init_root(root, allow_create=True)
    n = args.rounds
    ok = True
    log(f"selftest scratch: {tmp}")
    try:
        log("--- positive run: coordinator + 2 workers, local temp folder, all tests ---")
        extra = ["--jitter-ms", "2", "--t4b-rounds", "6", "--t5-samples", "4", "--t5-timeout-s", "20",
                 "--t8a-kills", "16", "--t8b-reps", "1", "--t8b-hold-s", "4", "--t8-settle-s", "2", "--model-files", "500"]
        _selftest_case(py, root, tmp, "ST-OK", "local", "t1,t2,t3,t4a,t4b,t5,t6,t8a,t8b", n, extra, False)
        s = build_summary(root, "ST-OK")
        print(render_summary(s))
        checks = {
            "all 9 tests ran": all(f"{t}/local" in s["tests"] and s["tests"][f"{t}/local"]["status"] == "DONE"
                                   for t in ALL_TESTS),
            "no test errors": not s["test_errors"],
            "S1 not FAIL": s["criteria"]["S1"]["status"] != "FAIL",
            "S2 not FAIL": s["criteria"]["S2"]["status"] != "FAIL",
            "S3 not FAIL": s["criteria"]["S3"]["status"] not in ("FAIL",),
            "B1 not FAIL": s["criteria"]["B1"]["status"] != "FAIL",
            "t1 had one winner per round": s["tests"]["t1/local"]["analysis"]["multi_winner_rounds"] == 0
            and s["tests"]["t1/local"]["analysis"]["zero_winner_rounds"] == 0,
            "t8a made kills": s["tests"]["t8a/local"]["analysis"]["rounds"] > 0,
            "t8b victim write landed after sim-drop reconnect": s["tests"]["t8b/local"]["analysis"]["writes_landed_after_reconnect"] == 1,
            "verdict is not TRUSTED_OK on one machine": s["verdict"] != "TRUSTED_OK",
            "O1 PASS (no orphan records)": s["criteria"]["O1"]["status"] == "PASS",
            "create is share mode 0 (a reader of an in-flight record is refused)": _selftest_share0(tmp),
        }
        log("--- negative control: worker --broken-create (non-exclusive create) must be DETECTED ---")
        _selftest_case(py, root, tmp, "ST-NEG", "neg", "t1,t2,t3", max(20, n // 2), ["--jitter-ms", "2"], True)
        sn = build_summary(root, "ST-NEG")
        checks["negative control: S1 FAIL"] = sn["criteria"]["S1"]["status"] == "FAIL"
        checks["negative control: verdict SERVICE_ONLY"] = sn["verdict"] == "SERVICE_ONLY"
        print(f"negative control: S1={sn['criteria']['S1']['status']} ({sn['criteria']['S1']['detail'][:120]}) "
              f"verdict={sn['verdict']}")
        log("--- cleanup subcommand (dry run, then --yes) ---")
        for run in ("ST-OK", "ST-NEG"):
            for yes in (False, True):
                subprocess.run([py, "-I", SCRIPT_PATH, "cleanup", "--root", root, "--run", run] +
                               (["--yes"] if yes else []), check=True)
        checks["cleanup removed the run dirs, kept the marker"] = (
            not os.path.exists(os.path.join(root, "ST-OK")) and not os.path.exists(os.path.join(root, "ST-NEG"))
            and marker_ok(root))
        # refusals
        bad = subprocess.run([py, "-I", SCRIPT_PATH, "env", "--root", os.path.join(tmp, "elsewhere"), "--run", "X"],
                             capture_output=True, text=True)
        checks["refuses a root not named _theatre_sync_spike"] = bad.returncode != 0
        os.mkdir(os.path.join(tmp, "stray"))
        stray = os.path.join(tmp, "stray", ROOT_DIRNAME)
        os.mkdir(stray)
        open(os.path.join(stray, "precious.txt"), "w").write("x")
        bad = subprocess.run([py, "-I", SCRIPT_PATH, "cleanup", "--root", stray, "--run", "R1", "--yes"],
                             capture_output=True, text=True)
        checks["cleanup refuses a root without SPIKE_ROOT.txt"] = bad.returncode != 0 and os.path.exists(
            os.path.join(stray, "precious.txt"))
        print("\nSELFTEST CHECKS")
        for k, v in checks.items():
            print(f"  [{'ok' if v else 'FAIL'}] {k}")
        ok = all(checks.values())
    finally:
        if args.keep:
            log(f"kept {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print("SELFTEST " + ("PASSED" if ok else "FAILED"))
    return 0 if ok else 1


# ============================================================================= CLI

def cmd_worker(args) -> int:
    global BROKEN_CREATE
    BROKEN_CREATE = bool(args.broken_create)
    check_run_id(args.run)
    check_root_name(args.root)
    w = Worker(args)
    return w.run()


def build_parser():
    p = argparse.ArgumentParser(prog="smb_race.py", description="SMB create-exclusive race spike (doc 114)")
    p.add_argument("--version", action="version", version=f"smb_race {VERSION} (doc 114)")
    sub = p.add_subparsers(dest="cmd", required=True)

    def common(sp, run=True):
        sp.add_argument("--root", required=True, help=f"scratch root; last component must be {ROOT_DIRNAME}")
        if run:
            sp.add_argument("--run", required=True, help="run id, e.g. RUN1")

    e = sub.add_parser("env", help="record this machine's environment")
    common(e)
    e.add_argument("--local-dir", help="where to put the local copy (default: next to the script)")
    e.set_defaults(fn=cmd_env)

    c = sub.add_parser("coord", help="coordinator")
    common(c)
    c.add_argument("--label", default="run", help="sitting label, e.g. drive / unc / mixed")
    c.add_argument("--workers", type=int, default=2)
    c.add_argument("--tests", default=DEFAULT_TESTS)
    c.add_argument("--rounds", type=int, default=1000, help="rounds for t1,t2(acquisitions),t3,t4a, t6 iterations")
    c.add_argument("--port", type=int, default=DEFAULT_PORT)
    c.add_argument("--jitter-ms", type=float, default=2.0)
    c.add_argument("--stale-bound", type=float, default=None,
                   help="seconds; read-agreement wait (default 30). If given, T3 also uses fresh reads (wait this long "
                        "between two head probes): costs this many seconds per T3 round, so lower --rounds")
    c.add_argument("--t4b-rounds", type=int, default=200)
    c.add_argument("--t5-samples", type=int, default=200)
    c.add_argument("--t5-timeout-s", type=float, default=120)
    c.add_argument("--t8a-kills", type=int, default=300)
    c.add_argument("--t8b-reps", type=int, default=5)
    c.add_argument("--t8b-hold-s", type=float, default=60)
    c.add_argument("--t8-settle-s", type=float, default=35)
    c.add_argument("--model-files", type=int, default=2000, help="files per scene for the manifest-size model")
    c.add_argument("--addr", action="append", help="extra address to advertise to workers")
    c.add_argument("--wait-s", type=float, default=900, help="how long to wait for workers")
    c.add_argument("--selftest", action="store_true", help=argparse.SUPPRESS)
    c.set_defaults(fn=cmd_coord)

    w = sub.add_parser("worker", help="worker")
    common(w)
    w.add_argument("--label", default="run")
    w.add_argument("--path-form", choices=["drive", "unc", "dfs"], default="drive")
    w.add_argument("--wait-s", type=float, default=900)
    w.add_argument("--broken-create", action="store_true", help=argparse.SUPPRESS)
    w.add_argument("--sim-drop", action="store_true", help=argparse.SUPPRESS)
    w.set_defaults(fn=cmd_worker)

    r = sub.add_parser("report", help="rebuild and print the summary and gate verdict")
    common(r)
    r.add_argument("--e1", choices=["pass", "fail"], help="lead attestation for E1 after checking with the NAS admin")
    r.add_argument("--e1-note", help="what was checked")
    r.set_defaults(fn=cmd_report)

    cl = sub.add_parser("cleanup", help="delete THIS run's directory only")
    common(cl)
    cl.add_argument("--yes", action="store_true")
    cl.set_defaults(fn=cmd_cleanup)

    st = sub.add_parser("selftest", help="coordinator + 2 workers on this machine against a local temp folder")
    st.add_argument("--rounds", type=int, default=40)
    st.add_argument("--keep", action="store_true")
    st.add_argument("--tmp-dir", default=None)
    st.set_defaults(fn=cmd_selftest)

    ch = sub.add_parser("_child")
    ch.add_argument("--path", required=True)
    ch.add_argument("--mode", required=True)
    ch.add_argument("--seed", required=True)
    ch.add_argument("--size", type=int, required=True)
    ch.add_argument("--chunk", type=int, required=True)
    ch.add_argument("--broken-create", action="store_true")
    ch.set_defaults(fn=cmd_child)
    return p


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.fn(args)
    except SpikeError as e:
        print(f"REFUSED: {e}", file=sys.stderr)
        return 1
    except HarnessError as e:
        print(f"HARNESS ERROR: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
