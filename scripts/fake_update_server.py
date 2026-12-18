#!/usr/bin/env python3
"""A fake GitHub release for trying the updater end to end (docs/status/update-check.md, D2060). Stdlib only; runs on Windows and on the Steam Deck.

  python3 fake_update_server.py <kamata.exe> [--port 8765] [--version 9.9.9]

It packs <kamata.exe> as the release's Windows zip, in the package's layout (Kamata-<version>/kamata.exe, README.txt, LICENSE, THIRD_PARTY_NOTICES.txt; the README says it is the
fake), plus a decoy kamata.ini and career.kcar the updater must never take. It then serves, on 127.0.0.1:<port>:
  GET /repos/danisandoval/Kamata/releases/latest        the "latest release" answer: tag v<version>, the zip's asset with its sha256 digest
  GET /danisandoval/Kamata/releases/download/v<version>/Kamata-<version>-win64.zip   a 302 to /blob/<zip>, as GitHub redirects to its download host
  GET /blob/<zip>                                        the zip
Start Kamata with KAMATA_UPDATE_BASE=http://127.0.0.1:<port> (under Proton: in the launch options, `KAMATA_UPDATE_BASE=http://127.0.0.1:8765 %command%`). Each request is printed.
"""
import argparse
import hashlib
import http.server
import io
import json
import zipfile


def make_zip(exe_path, version):
    folder = "Kamata-%s/" % version
    with open(exe_path, "rb") as f:
        exe = f.read()
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(folder + "kamata.exe", exe)
        z.writestr(folder + "README.txt", "Kamata %s: the FAKE release of scripts/fake_update_server.py\n" % version)
        z.writestr(folder + "LICENSE", "fake licence of the fake release %s\n" % version)
        z.writestr(folder + "THIRD_PARTY_NOTICES.txt", "fake notices of the fake release %s\n" % version)
        z.writestr(folder + "kamata.ini", "; DECOY: an update must never take this file\n")
        z.writestr(folder + "career.kcar", "DECOY")
    return out.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--version", default="9.9.9")
    args = ap.parse_args()
    name = "Kamata-%s-win64.zip" % args.version
    blob = make_zip(args.exe, args.version)
    digest = hashlib.sha256(blob).hexdigest()
    latest = json.dumps({"tag_name": "v" + args.version, "assets": [{"name": name, "digest": "sha256:" + digest, "size": len(blob)}]}).encode()
    download = "/danisandoval/Kamata/releases/download/v%s/%s" % (args.version, name)

    class Handler(http.server.BaseHTTPRequestHandler):
        def send(self, code, body=b"", kind="application/octet-stream", location=None):
            self.send_response(code)
            if location:
                self.send_header("Location", location)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/repos/danisandoval/Kamata/releases/latest":
                self.send(200, latest, "application/json")
            elif self.path == download:
                self.send(302, location="http://127.0.0.1:%d/blob/%s" % (args.port, name))
            elif self.path == "/blob/" + name:
                self.send(200, blob)
            else:
                self.send(404)

    print("fake release v%s: %s, %d bytes, sha256 %s, on http://127.0.0.1:%d" % (args.version, name, len(blob), digest, args.port), flush=True)
    http.server.HTTPServer(("127.0.0.1", args.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
