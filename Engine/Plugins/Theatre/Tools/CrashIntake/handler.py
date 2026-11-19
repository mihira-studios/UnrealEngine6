"""AWS Lambda (function URL) behind Unreal's CrashReportClient `DataRouterUrl`: email each crash, folder attached.

Nothing is stored here: the email IS the record. The mail is tried three times. If all fail the function logs it
(CloudWatch) and returns 500 - which the crash reporter does NOT retry (CrashUpload.cpp: only a failed CONNECTION goes
to its failed list; a server error just cancels). The report is still on the artist's machine in Saved/Crashes (the
reporter never deletes it without -CleanCrashReports), and send_folder.py re-sends it.

The URL path carries a shared key (DataRouterUrl = https://<function url>/<key>): not an authorisation boundary - the
key ships in every Theatre install's config - but it keeps random scanners and bots out of the inbox. Reserved
concurrency (template.yaml) caps the damage of a leaked key.

Environment: MAIL_TO (comma separated), MAIL_FROM, INTAKE_KEY, MAX_ATTACH_BYTES (default 9 MB: SES SendRawEmail
takes 10 MB per message, MIME base64 included).
"""

from __future__ import annotations

import base64
import hmac
import io
import logging
import os
import time
import zipfile
from email.mime.application import MIMEApplication
from email.mime.multipart import MIMEMultipart
from email.mime.text import MIMEText

import boto3

import uecrash

log = logging.getLogger()
log.setLevel(logging.INFO)

_ses = boto3.client("ses")

# Kept when the whole folder is too big to attach, in this order of value (the minidump goes first).
_SMALL_FIRST = ("TheatrePythonCrash-", "CrashContext.runtime-xml", "CrashReportClient.ini", ".log")


def _reply(status: int, text: str) -> dict:
    return {"statusCode": status, "headers": {"Content-Type": "text/plain"}, "body": text}


def _key_ok(path: str) -> bool:
    expected = os.environ["INTAKE_KEY"]
    given = path.strip("/").split("/")[-1] if path else ""
    return bool(expected) and hmac.compare_digest(given.encode(), expected.encode())


def _zip(files: dict) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return buf.getvalue()


def _limit() -> int:
    # base64 in MIME grows the attachment by 4/3; leave room for the text part
    return int(int(os.environ.get("MAX_ATTACH_BYTES", str(9 * 1024 * 1024))) * 3 / 4)


def attachment(files: dict) -> tuple[bytes, list[str]]:
    """(zip bytes, names left out). Everything if it fits; else the minidump dropped; else the small files only."""
    data = _zip(files)
    if len(data) <= _limit():
        return data, []
    no_dump = {n: d for n, d in files.items() if not n.lower().endswith(".dmp")}
    data = _zip(no_dump)
    if len(data) <= _limit():
        return data, [n for n in files if n not in no_dump]
    kept: dict = {}
    for name in sorted(no_dump, key=lambda n: next((i for i, p in enumerate(_SMALL_FIRST) if p in n), 99)):
        trial = {**kept, name: no_dump[name]}
        if len(_zip(trial)) <= _limit():
            kept = trial
    return _zip(kept), [n for n in files if n not in kept]


def _send(subject: str, body: str, attach: bytes, attach_name: str) -> None:
    msg = MIMEMultipart()
    msg["Subject"] = subject
    msg["From"] = os.environ["MAIL_FROM"]
    to = [a.strip() for a in os.environ["MAIL_TO"].split(",") if a.strip()]
    msg["To"] = ", ".join(to)
    msg.attach(MIMEText(body, "plain", "utf-8"))
    if attach:
        part = MIMEApplication(attach, Name=attach_name)
        part["Content-Disposition"] = f'attachment; filename="{attach_name}"'
        msg.attach(part)
    for attempt in range(3):
        try:
            _ses.send_raw_email(Source=msg["From"], Destinations=to, RawMessage={"Data": msg.as_bytes()})
            return
        except Exception:
            if attempt == 2:
                raise
            log.warning("mail attempt %d failed, retrying", attempt + 1, exc_info=True)
            time.sleep(2 ** attempt)


def handler(event, _context):
    http = event.get("requestContext", {}).get("http", {})
    if http.get("method") != "POST":
        return _reply(405, "POST only")
    if not _key_ok(event.get("rawPath", "")):
        return _reply(403, "forbidden")

    raw = event.get("body") or ""
    body = base64.b64decode(raw) if event.get("isBase64Encoded") else raw.encode("latin-1")

    try:
        try:
            report = uecrash.parse(body)
        except uecrash.CrashFormatError as exc:
            # Never drop an upload: mail it raw with the reason (an engine upgrade changing the format lands here).
            _send(f"Theatre crash upload I could not read ({len(body):,} bytes)",
                  f"The crash intake could not unpack this upload: {exc}\nThe raw upload is attached.",
                  body if len(body) <= _limit() else b"", "upload.uecrash")
            log.warning("unreadable upload mailed raw: %s", exc)
            return _reply(200, "ok")

        summary = uecrash.summarise(report)
        attach, left_out = attachment(report.files)
        text = uecrash.render_text(summary)
        if left_out:
            text += ("\n\nLeft out of the attachment (too big for email): " + ", ".join(left_out)
                     + f"\nThey are still on {summary['computer'] or 'the machine'} under Saved/Crashes/{report.directory}")
        who = summary["computer"] or summary["user"] or "unknown machine"
        _send(f"Theatre crash on {who}: {summary['error'][:90]}", text, attach, f"{summary['guid']}.zip")
    except Exception:
        log.exception("mail failed")
        return _reply(500, "mail failed")    # not retried by the reporter; the folder stays on the artist's machine
    log.info("mailed %s (%d files, %s left out)", report.directory, len(report.files), left_out or "none")
    return _reply(200, "ok")
