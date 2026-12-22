"""python -m pytest Tools/CrashIntake -q   (standard library + pytest; boto3 is stubbed)

Optional: THEATRE_CRASH_SAMPLE=<an unzipped UECC-Windows-... crash folder> runs the parser over a real report."""

from __future__ import annotations

import base64
import email
import io
import os
import struct
import sys
import types
import zipfile
import zlib

import pytest

sys.path.insert(0, os.path.dirname(__file__))
import uecrash  # noqa: E402

CONTEXT = b"""<?xml version="1.0" encoding="UTF-8"?>
<FGenericCrashContext><RuntimeProperties>
<CrashGUID>UECC-Windows-ABC_0002</CrashGUID>
<ErrorMessage>Unhandled Exception: EXCEPTION_ACCESS_VIOLATION 0x0000000000000000</ErrorMessage>
<EngineVersion>5.8.2-0+UE5</EngineVersion>
<BaseDir>C:/Theatre/engine/3.3.6/Engine/Binaries/Win64/</BaseDir>
<SecondsSinceStart>119</SecondsSinceStart>
<Misc.CPUBrand>Intel(R) Core(TM) i9-14900K</Misc.CPUBrand>
</RuntimeProperties></FGenericCrashContext>"""

LOG = "\n".join([
    "LogInit: Computer: MVLWS055",
    "LogInit: User: artist",
    "[t]LogTemp: Warning: [THEATRE-DIAG] noise",
    "[t]LogPython: [theatre_dispatch] animlib.preview_route_kinematic_session  args=[]  kwargs={'shot': 'sh001'}",
    "[t]LogWindows: Error: === Critical error: ===",
    "[t]LogWindows: Error: [Callstack] 0x00007ffacb45d6f9 python311.dll!UnknownFunction []",
]).encode()

TRACE = b"=== session x ===\nWindows fatal exception: access violation\n\nCurrent thread 0x1 (most recent call first):\n" \
        b'  File "_route_kinematic.py", line 192 in _mul\n'


def sample_files() -> dict:
    return {"CrashContext.runtime-xml": CONTEXT, "TheatreEditor.log": LOG,
            "TheatrePythonCrash-1234.log": TRACE, "UEMinidump.dmp": b"MDMP" + bytes(1000)}


def test_round_trip_is_exact():
    files = sample_files()
    report = uecrash.parse(uecrash.build("UECC-Windows-ABC_0002", files))
    assert report.directory == "UECC-Windows-ABC_0002"
    assert report.archive_name == "UECC-Windows-ABC_0002.uecrash"
    assert report.files == files


def test_header_layout_matches_the_engine():
    raw = zlib.decompress(uecrash.build("D", {"a.log": b"xy"}))
    assert raw[:3] == b"CR1"
    assert struct.unpack("<i", raw[3:7])[0] == 260                        # ansi[260]: padded length
    first_file = 3 + 4 + 260 + 4 + 260 + 8
    assert struct.unpack("<ii", raw[first_file - 8:first_file]) == (len(raw), 1)
    assert struct.unpack("<i", raw[first_file:first_file + 4])[0] == 0     # file index


def test_summary_names_what_a_person_needs():
    s = uecrash.summarise(uecrash.parse(uecrash.build("D", sample_files())))
    assert s["computer"] == "MVLWS055" and s["user"] == "artist"
    assert s["error"].startswith("Unhandled Exception: EXCEPTION_ACCESS_VIOLATION")
    assert s["callstack"] == ["0x00007ffacb45d6f9 python311.dll!UnknownFunction []"]
    assert "line 192 in _mul" in s["python_trace"]
    assert s["last_theatre_command"].startswith("animlib.preview_route_kinematic_session")
    assert all("THEATRE-DIAG" not in l for l in s["log_tail"])
    text = uecrash.render_text(s)
    assert "Theatre crashed on MVLWS055" in text and "i9-14900K" in text


def test_a_session_trace_without_a_crash_is_not_reported():
    files = sample_files()
    files["TheatrePythonCrash-1234.log"] = b"=== session x ===\n"
    assert uecrash.summarise(uecrash.parse(uecrash.build("D", files)))["python_trace"] == ""


@pytest.mark.parametrize("body", [b"", b"not zlib", zlib.compress(b"XYZ" + bytes(600))])
def test_garbage_is_refused(body):
    with pytest.raises(uecrash.CrashFormatError):
        uecrash.parse(body)


def test_path_traversal_in_a_file_name_is_flattened():
    report = uecrash.parse(uecrash.build("D", {"..\\..\\evil.txt": b"x"}))
    assert list(report.files) == ["evil.txt"]


def test_zip_bomb_is_refused(monkeypatch):
    monkeypatch.setattr(uecrash, "MAX_UNCOMPRESSED", 1000)
    with pytest.raises(uecrash.CrashFormatError):
        uecrash.parse(uecrash.build("D", {"big.bin": bytes(5000)}))


# -- the Lambda, boto3 stubbed --------------------------------------------------------------------------------------

@pytest.fixture
def lam(monkeypatch):
    calls = {"mail": [], "fail": 0}
    fake = types.ModuleType("boto3")

    class SES:
        def send_raw_email(self, **kw):
            if calls["fail"]:
                calls["fail"] -= 1
                raise RuntimeError("ses down")
            calls["mail"].append(kw)

    fake.client = lambda name: SES()
    monkeypatch.setitem(sys.modules, "boto3", fake)
    monkeypatch.setenv("MAIL_TO", "a@x.test, b@x.test")
    monkeypatch.setenv("MAIL_FROM", "a@x.test")
    monkeypatch.setenv("INTAKE_KEY", "k3y")
    sys.modules.pop("handler", None)
    import handler
    monkeypatch.setattr(handler.time, "sleep", lambda s: None)
    return handler, calls


def _event(path="/k3y", body=b"", method="POST"):
    return {"rawPath": path, "requestContext": {"http": {"method": method}},
            "isBase64Encoded": True, "body": base64.b64encode(body).decode(),
            "queryStringParameters": {"AppID": "UE-TheatreEditor"}}


def _attached(mail) -> tuple:
    msg = email.message_from_bytes(mail["RawMessage"]["Data"])
    parts = [p for p in msg.walk() if p.get_filename()]
    names = zipfile.ZipFile(io.BytesIO(parts[0].get_payload(decode=True))).namelist() if parts else []
    text = next(p for p in msg.walk() if p.get_content_type() == "text/plain").get_payload(decode=True).decode()
    return msg, names, text


def test_lambda_mails_the_whole_folder(lam):
    handler, calls = lam
    out = handler.handler(_event(body=uecrash.build("UECC-Windows-ABC_0002", sample_files())), None)
    assert out["statusCode"] == 200
    (mail,) = calls["mail"]
    assert mail["Destinations"] == ["a@x.test", "b@x.test"]
    msg, names, text = _attached(mail)
    assert msg["Subject"].startswith("Theatre crash on MVLWS055")
    assert set(names) == set(sample_files()) and "Left out" not in text


def test_lambda_drops_the_dump_first_then_big_logs(lam, monkeypatch):
    handler, calls = lam
    files = sample_files()
    files["UEMinidump.dmp"] = os.urandom(50_000)
    monkeypatch.setenv("MAX_ATTACH_BYTES", "20000")
    handler.handler(_event(body=uecrash.build("D", files)), None)
    _, names, text = _attached(calls["mail"][-1])
    assert "UEMinidump.dmp" not in names and "TheatreEditor.log" in names and "UEMinidump.dmp" in text

    files["TheatreEditor.log"] = os.urandom(50_000)              # incompressible: even without the dump too big
    handler.handler(_event(body=uecrash.build("D", files)), None)
    _, names, text = _attached(calls["mail"][-1])
    assert "TheatrePythonCrash-1234.log" in names and "CrashContext.runtime-xml" in names
    assert "TheatreEditor.log" not in names and "Saved/Crashes/D" in text


def test_lambda_retries_mail_then_reports_failure(lam):
    handler, calls = lam
    calls["fail"] = 2
    assert handler.handler(_event(body=uecrash.build("D", sample_files())), None)["statusCode"] == 200
    assert len(calls["mail"]) == 1
    calls["fail"] = 3
    assert handler.handler(_event(body=uecrash.build("D", sample_files())), None)["statusCode"] == 500


def test_lambda_refuses_a_wrong_key_and_get(lam):
    handler, calls = lam
    assert handler.handler(_event(path="/nope"), None)["statusCode"] == 403
    assert handler.handler(_event(method="GET"), None)["statusCode"] == 405
    assert not calls["mail"]


def test_lambda_mails_an_unreadable_upload_raw(lam):
    handler, calls = lam
    assert handler.handler(_event(body=b"garbage"), None)["statusCode"] == 200
    msg = email.message_from_bytes(calls["mail"][0]["RawMessage"]["Data"])
    assert "could not read" in msg["Subject"]
    assert [p.get_payload(decode=True) for p in msg.walk() if p.get_filename()] == [b"garbage"]


@pytest.mark.skipif(not os.environ.get("THEATRE_CRASH_SAMPLE"), reason="set THEATRE_CRASH_SAMPLE to a crash folder")
def test_a_real_crash_folder():
    folder = os.environ["THEATRE_CRASH_SAMPLE"]
    files = {n: open(os.path.join(folder, n), "rb").read() for n in sorted(os.listdir(folder))}
    s = uecrash.summarise(uecrash.parse(uecrash.build(os.path.basename(folder), files)))
    print(uecrash.render_text(s))
    assert s["error"] and s["computer"]
