#!/usr/bin/env python3
"""Make the release ZIP: this repository's source and the pinned gcn-recomp source.

The ZIP holds only files that git tracks: the source, the scripts and Play.bat. It never
holds game data, recompiled code or a built game. CI runs tools/check_no_game_data.py over
its contents (.github/workflows/release-zip.yml).

    python tools/make_release_zip.py [--out DIR] [--ref REF]

It writes DIR/sfassault-recomp-<version>.zip (DIR is dist/ by default), with one top
folder, sfassault-recomp/. REF is the commit to package (HEAD by default). gcn-recomp is
the commit that REF pins, so the gcn-recomp checkout must have that commit.
"""
import argparse
import io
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
    args = ap.parse_args()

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
    version = git("describe", "--tags", "--always", "--abbrev=7", commit).decode().strip()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    zip_path = out / f"{TOP}-{version}.zip"
    with zipfile.ZipFile(zip_path, "w", compresslevel=9) as z:
        files = add_archive(z, main_tar, "")
        files += add_archive(z, sub_tar, "gcn-recomp/")
        # Which source this is, for bug reports: there is no .git folder in the ZIP.
        stamp = f"sfassault-recomp {version} ({commit})\ngcn-recomp {sub}\n"
        info = zipfile.ZipInfo(f"{TOP}/VERSION.txt", date_time=_time(commit_time))
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, stamp)
        files.append("VERSION.txt")
    print(f"{zip_path}: {len(files)} files, {zip_path.stat().st_size // 1024} KiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
