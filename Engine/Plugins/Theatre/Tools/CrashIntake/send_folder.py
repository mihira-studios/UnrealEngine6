"""Send an existing crash folder to the intake exactly as the crash reporter would (an end-to-end test, or a re-send).

    python send_folder.py <DataRouterUrl> <unzipped UECC-Windows-... folder>
"""

import os
import sys
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import uecrash  # noqa: E402


def main(url: str, folder: str) -> None:
    files = {n: open(os.path.join(folder, n), "rb").read()
             for n in sorted(os.listdir(folder)) if os.path.isfile(os.path.join(folder, n))}
    body = uecrash.build(os.path.basename(os.path.normpath(folder)), files)
    query = "?AppID=UE-TheatreEditor&AppVersion=manual&AppEnvironment=Release&UploadType=crashreports&UserID="
    req = urllib.request.Request(url + query, data=body, method="POST",
                                 headers={"Content-Type": "application/octet-stream"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        print(resp.status, resp.read().decode(errors="replace"), f"({len(body):,} bytes sent)")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
