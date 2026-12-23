#!/usr/bin/env python3
"""A stand-in for GitHub's releases list, to test the update in Play.bat (tools/play.ps1).

    python tools/update_test_server.py [--dir DIR] [--port 8765] [--ref REF] [--no-serve]

It packages REF (HEAD by default) as several test releases, writes the matching releases
lists, and serves them on 127.0.0.1 until you press Ctrl+C. Make REF a committed state:
make_release_zip.py packages commits, not the working folder.

The releases (the ZIPs differ only in the way that each test needs):
  v0.1.3  the "old" release: it also holds docs/old-only.txt and docs/changed.txt.
  v0.1.4  the "new" release: docs/changed.txt differs, docs/new-only.txt is new,
          docs/old-only.txt is gone, and src/bug_report.cpp has one more comment line.
  v0.1.5  does not build: CMake stops with an error (tests the restore).
  v0.1.6  has a different Play.bat, with a line after the block (tests that cmd does not
          read the new file while the old one runs).

  online-test-1, online-test-2  online test versions (docs/dev/netplay.md).
  v9.0.0  a newer normal release than any other here.

The lists, one file each; each is a JSON array like GitHub's API answer:
  releases-new       v0.1.4 and v0.1.3
  releases-bad       v0.1.5 and v0.1.3
  releases-play      v0.1.6
  releases-same      v0.1.3 only (no newer release)
  releases-digest    v0.1.4 with a wrong SHA-256 digest
  releases-nodigest  v0.1.4 without a digest
  releases-missing   v0.1.4 with a download address that gives 404
  releases-test      online-test-1 and v0.1.3: a normal version must pass over the first
  releases-test-new  online-test-2, v9.0.0, online-test-1 and v0.1.3
  releases-test-only online-test-2 alone
  releases-wrong     v9.0.0 whose ZIP is really online-test-2 (the launcher must refuse it)

To test: extract sfassault-recomp-v0.1.3.zip from DIR/srv, build it once (Play.bat
-NoUpdateCheck), then run Play.bat with the environment variable SFASSAULT_UPDATE_API set to
http://127.0.0.1:8765/releases-new. The variable makes the launcher read that list, and then
it accepts a download from any address. A normal run never reads it.
"""
import argparse
import hashlib
import http.server
import json
import subprocess
import sys
import zipfile
from functools import partial
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOP = "sfassault-recomp/"


def make_base(version, out, ref):
    name = ["--online-test", version.rpartition("-")[2]] if version.startswith("online-test-") else ["--version", version]
    subprocess.run([sys.executable, str(ROOT / "tools/make_release_zip.py"), "--out", str(out),
                    "--ref", ref, *name], check=True, stdout=subprocess.DEVNULL)
    return out / f"sfassault-recomp-{version}.zip"


def rewrite(src, dst, add=None, remove=(), modify=None):
    """Copy a release ZIP with changes; FILES.txt is written again to match."""
    add, modify = add or {}, modify or {}
    zin = zipfile.ZipFile(src)
    first = zin.infolist()[0]
    items = []
    for info in zin.infolist():
        rel = info.filename[len(TOP):]
        if rel in remove or rel == "FILES.txt" or rel in add:
            continue
        data = zin.read(info)
        items.append((info, rel, modify[rel](data) if rel in modify else data))
    for rel, data in add.items():
        info = zipfile.ZipInfo(TOP + rel, date_time=first.date_time)
        info.compress_type = zipfile.ZIP_DEFLATED
        items.append((info, rel, data))
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
        for info, _, data in items:
            z.writestr(info, data)
        info = zipfile.ZipInfo(TOP + "FILES.txt", date_time=first.date_time)
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, "".join(r + "\n" for r in sorted(r for _, r, _ in items)))
    return dst


def release(tag, zip_path, body, port, digest=None, url=None, with_digest=True):
    name = f"sfassault-recomp-{tag}.zip"
    asset = {"name": name, "size": zip_path.stat().st_size,
             "browser_download_url": url or f"http://127.0.0.1:{port}/{name}"}
    if with_digest:
        asset["digest"] = "sha256:" + (digest or hashlib.sha256(zip_path.read_bytes()).hexdigest())
    return {"tag_name": tag, "draft": False, "prerelease": True, "body": body, "assets": [asset]}


def build(directory, ref, port):
    srv = directory / "srv"
    srv.mkdir(parents=True, exist_ok=True)

    def zipname(tag):
        return srv / f"sfassault-recomp-{tag}.zip"

    old = rewrite(make_base("v0.1.3", directory / "base", ref), zipname("v0.1.3"),
                  add={"docs/old-only.txt": b"only the old release has this\n", "docs/changed.txt": b"old text\n"})
    new = rewrite(make_base("v0.1.4", directory / "base", ref), zipname("v0.1.4"),
                  add={"docs/new-only.txt": b"only the new release has this\n", "docs/changed.txt": b"new text\n"},
                  modify={"src/bug_report.cpp": lambda d: d + b"\n/* test: changed in v0.1.4 */\n"})
    bad = rewrite(make_base("v0.1.5", directory / "base", ref), zipname("v0.1.5"),
                  modify={"CMakeLists.txt": lambda d: d + b'\nmessage(FATAL_ERROR "test: this release does not build")\n'})

    def new_bat(data):
        text = data.decode().replace("@echo off\r\n", "@echo off\r\nrem a new line: it moves every later line\r\n", 1)
        return (text + "echo GARBAGE-AFTER-THE-BLOCK\r\n").encode()

    play = rewrite(make_base("v0.1.6", directory / "base", ref), zipname("v0.1.6"), modify={"Play.bat": new_bat})
    test1, test2, normal = (make_base(v, srv, ref) for v in ("online-test-1", "online-test-2", "v9.0.0"))
    test_notes = "An early test of online versus.\r\n\r\n- One change (test).\r\n"
    tests = [release("online-test-2", test2, test_notes, port), release("v9.0.0", normal, "A newer normal release.", port),
             release("online-test-1", test1, test_notes, port), release("v0.1.3", old, "old", port)]
    wrong = rewrite(test2, srv / "wrong.zip")
    notes = ("A small update to v0.1.3. It adds a test line and a test file.\r\n\r\n"
             "> [!IMPORTANT]\r\n> **This release contains no game code or data.**\r\n\r\n"
             "## Changes\r\n\r\n- One change that is easy to read (test).\r\n- Another change.\r\n")
    lists = {
        "releases-new": [release("v0.1.4", new, notes, port), release("v0.1.3", old, "old", port)],
        "releases-bad": [release("v0.1.5", bad, "A release that does not build.", port), release("v0.1.3", old, "old", port)],
        "releases-play": [release("v0.1.6", play, "Play.bat changes in this release.", port)],
        "releases-same": [release("v0.1.3", old, "old", port)],
        "releases-digest": [release("v0.1.4", new, notes, port, digest="0" * 64)],
        "releases-nodigest": [release("v0.1.4", new, notes, port, with_digest=False)],
        "releases-missing": [release("v0.1.4", new, notes, port, url=f"http://127.0.0.1:{port}/does-not-exist.zip")],
        "releases-test": tests[2:],
        "releases-test-new": tests,
        "releases-test-only": tests[:1],
        "releases-wrong": [release("v9.0.0", wrong, "A wrong file.", port, url=f"http://127.0.0.1:{port}/wrong.zip")],
    }
    for name, data in lists.items():
        (srv / name).write_text(json.dumps(data), encoding="utf-8")
    return srv


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dir", default=str(ROOT / "dist" / "update-test"), help="where the ZIPs and lists go")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--ref", default="HEAD")
    ap.add_argument("--no-serve", action="store_true", help="only write the files")
    args = ap.parse_args()
    srv = build(Path(args.dir), args.ref, args.port)
    print(f"Test releases are in {srv}")
    if args.no_serve:
        return 0
    print(f"Serving on http://127.0.0.1:{args.port}/ (Ctrl+C stops it). Example:")
    print(f"  $env:SFASSAULT_UPDATE_API = 'http://127.0.0.1:{args.port}/releases-new'")
    handler = partial(http.server.SimpleHTTPRequestHandler, directory=str(srv))
    with http.server.ThreadingHTTPServer(("127.0.0.1", args.port), handler) as httpd:
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
