# Theatre crash intake

Every Theatre crash on any machine is uploaded by Unreal's own crash reporter and emailed as a summary (machine, user,
error, last Theatre command, Python stack, native stack, last 40 log lines) with the crash folder zipped and attached.
Nothing is stored in the cloud: the email is the record.

```
Theatre.exe crashes
  -> CrashReportClient (stock UE) POSTs the report to DataRouterUrl          [Theatre program config]
  -> Lambda function URL (handler.py): checks the path key, unpacks (uecrash.py)
  -> SES email to MailTo, crash folder zipped (too big for email: the minidump is left out first, then the main log;
     the email names what was left out - it is still on the artist's machine under Saved/Crashes)
```

The Python crash trace travels too: `theatre_dispatch.py` writes `Saved/Logs/TheatrePythonCrash-<pid>.log` on a native
crash, and the Theatre module registers that path with `FGenericCrashContext::AddFile`, so the crash handler moves it
into the report folder.

## Deploy (once)

Needs the AWS CLI + SAM CLI with credentials for the target account. Region: us-east-1 (same as imaginarium).
`<recipient>` / `<sender>` below are studio addresses you choose.

1. **SES sender.** In SES (us-east-1) verify the studio's mail **domain** with Easy DKIM: SES gives three CNAME
   records to add to the domain's DNS. Verifying only one address works for a test, but mail sent by SES From a studio
   address without the domain's DKIM fails the domain's DMARC check if it publishes one, and Google Workspace then
   sends it to spam or drops it. While the account is in the SES sandbox every RECIPIENT must be verified too (SES
   mails a link to click). Leaving the sandbox is a support request; not needed for an internal list.
2. **Key.** Make one: `python -c "import secrets; print(secrets.token_urlsafe(32))"`
3. **Deploy** (from this folder):
   ```
   sam build
   sam deploy --guided --stack-name theatre-crash-intake --capabilities CAPABILITY_IAM --parameter-overrides IntakeKey=<key> MailTo=<recipient> MailFrom=<sender>
   ```
   `MailTo` takes a comma-separated list. The `FunctionUrl` output is the base URL.
4. **Test end to end** with an old crash folder (no crash needed):
   ```
   python send_folder.py https://<id>.lambda-url.us-east-1.on.aws/<key> "<unzipped UECC-Windows-... folder>"
   ```
   Expect `200 ok` and an email within a minute. `403` = wrong key.

## Turn it on in Theatre

Add to `Engine/Source/Programs/TheatreEditor/Config/DefaultEngine.ini` and ship it with the next install:

```
[CrashReportClient]
DataRouterUrl="https://<id>.lambda-url.us-east-1.on.aws/<key>"
bSendLogFile=true
bImplicitSend=true
bAllowToBeContacted=true
```

`bImplicitSend=true` sends without asking (the artist only sees that a report was sent); drop it to keep the
crash dialog's Send button.

## Tests

```
python -m pytest Tools/CrashIntake -q
```

Set `THEATRE_CRASH_SAMPLE` to an unzipped crash folder to also parse a real report and print its email.

## Notes

- **The key is not a password.** It is in every install's config. It keeps scanners out; reserved concurrency 2
  caps what a leaked key can cost. Rotate = redeploy with a new key + ship new config.
- **What leaves the machine:** the log (user name, machine name, project / shot paths), the minidump (process memory
  around the crash, which can include anything Theatre had loaded), the crash context - into the recipients' inboxes.
- **A failed email is not retried by the crash reporter** (engine `CrashUpload.cpp`: only a failed connection is
  queued for a later run; a server error just cancels). The function tries the mail three times, then logs to
  CloudWatch and returns 500. The report is still on the artist's machine in `Saved/Crashes/` - re-send it with
  `send_folder.py`.
- **Size:** a Lambda request is capped at 6 MB after base64 (about 4.5 MB of upload). The reporter zlib-compresses
  the folder: the 5.4 MB MVLWS055 report uploads as 0.63 MB. A full memory dump would not fit; Theatre writes
  minidumps only.
- **Wire format** is documented in `uecrash.py` from the engine source (`CrashUpload.cpp`, `FCrashUploadToDataRouter`);
  re-check it after an engine upgrade (the `CR1` header is the version marker).
