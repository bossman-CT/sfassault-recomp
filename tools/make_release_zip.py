#!/usr/bin/env python3
"""Make the release ZIP: this repository's source and the pinned gcn-recomp source.

The ZIP holds only files that git tracks: the source, the scripts and Play.bat. It never
holds game data, recompiled code or a built game. CI runs tools/check_no_game_data.py over
its contents (.github/workflows/release-zip.yml).

    python tools/make_release_zip.py [--out DIR] [--ref REF] [--version NAME | --online-test N]

It writes DIR/sfassault-recomp-<version>.zip (DIR is dist/ by default), with one top
folder, sfassault-recomp/. REF is the commit to package (HEAD by default). gcn-recomp is
the commit that REF pins, so the gcn-recomp checkout must have that commit.

The version is the name that "git describe" gives REF from the release tags (v*), for example
v0.1.2. --version sets another name. Only tests use it.

--online-test N makes the ZIP of an online test version (docs/dev/netplay.md, "The online test
version"). Its version is online-test-N, and that name in VERSION.txt is the marker: only a build
from such a folder has online play. A normal ZIP never gets such a name.

Two files in the ZIP are not in git:
  VERSION.txt  the version and the commits, for bug reports and for the launcher's update
               check (Play.bat compares it with the newest release);
  FILES.txt    every other file in the ZIP, one path per line. When Play.bat installs a
               newer release over this one, it deletes only the files that this list names
               and that the new release does not have.
"""
import argparse
import io
import re
import subprocess
import sys
import tarfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOP = "sfassault-recomp"
# Folders for Claude sessions' own settings; nothing a player needs.
SKIP_DIRS = (".claude/",)


def git(*args, cwd=ROOT):
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, check=True).stdout


def add_archive(z, tar_bytes, prefix):
    """Copy git archive's tar output into the ZIP under prefix; return the paths added."""
    added = []
    with tarfile.open(fileobj=io.BytesIO(tar_bytes)) as t:
        for m in t.getmembers():
            if not m.isfile() or m.name.startswith(SKIP_DIRS):
                continue  # folders are implied; git archive has no other kind of entry here
            info = zipfile.ZipInfo(f"{TOP}/{prefix}{m.name}", date_time=_time(m.mtime))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (m.mode & 0xFFFF) << 16
            z.writestr(info, t.extractfile(m).read())
            added.append(f"{prefix}{m.name}")
    return added


def _time(ts):
    # A ZIP date has no time zone: Explorer and tar.exe read it as local time. A file
    # dated in the future makes CMake configure again on every build, until ninja stops
    # with "manifest 'build.ninja' still dirty". So use the commit time minus one day,
    # which is in the past in every time zone.
    return time.gmtime(max(ts - 86400, 315532800))[:6]  # ZIP dates start in 1980


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=str(ROOT / "dist"))
    ap.add_argument("--ref", default="HEAD")
    ap.add_argument("--version", help="name the ZIP and VERSION.txt with this, not git describe")
    ap.add_argument("--online-test", type=int, metavar="N", help="make online test version N, with online play")
    args = ap.parse_args()
    if args.version and (args.online_test is not None or args.version.startswith("online-test")):
        ap.error("--version cannot name an online test version: use --online-test N alone")
    if args.online_test is not None and args.online_test < 1:
        ap.error("--online-test takes a number from 1")

    commit = git("rev-parse", args.ref).decode().strip()
    pin = git("ls-tree", commit, "gcn-recomp").decode().split()
    if len(pin) < 3 or pin[1] != "commit":
        sys.exit(f"{args.ref} has no gcn-recomp submodule")
    sub = pin[2]
    sub_dir = ROOT / "gcn-recomp"
    try:
        sub_tar = git("archive", "--format=tar", sub, cwd=sub_dir)
    except subprocess.CalledProcessError:
        sys.exit(f"gcn-recomp has no commit {sub}: run 'git submodule update --init' first")
    # git archive applies .gitattributes, so .bat and .ps1 files get CRLF line endings.
    main_tar = git("archive", "--format=tar", commit)
    commit_time = int(git("log", "-1", "--format=%ct", commit).decode())
    # Only release tags: a build after the tag online-test-1 is not that test version.
    release = ("describe", "--tags", "--match", "v[0-9]*")
    version = args.version or git(*release, "--always", "--abbrev=7", commit).decode().strip()
    test_line = ""
    if args.online_test is not None:
        version = f"online-test-{args.online_test}"
        # The launcher tells the player when a newer normal version than this exists.
        base = git(*release, "--abbrev=0", commit).decode().strip()
        if not re.fullmatch(r"v\d+\.\d+\.\d+", base):
            sys.exit(f"the newest release tag before {args.ref} is {base}, not vX.Y.Z")
        test_line = f"online test version, made after release {base}\n"

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    zip_path = out / f"{TOP}-{version}.zip"
    with zipfile.ZipFile(zip_path, "w", compresslevel=9) as z:
        files = add_archive(z, main_tar, "")
        files += add_archive(z, sub_tar, "gcn-recomp/")
        # Which source this is, for bug reports: there is no .git folder in the ZIP.
        stamp = f"sfassault-recomp {version} ({commit})\ngcn-recomp {sub}\n{test_line}"
        info = zipfile.ZipInfo(f"{TOP}/VERSION.txt", date_time=_time(commit_time))
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, stamp)
        files.append("VERSION.txt")
        # The launcher's update reads this list from the old release, so it must be exact.
        # It does not list itself.
        listing = "".join(f"{name}\n" for name in sorted(files))
        info = zipfile.ZipInfo(f"{TOP}/FILES.txt", date_time=_time(commit_time))
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, listing)
        files.append("FILES.txt")
    print(f"{zip_path}: {len(files)} files, {zip_path.stat().st_size // 1024} KiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
