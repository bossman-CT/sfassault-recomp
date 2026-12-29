#!/usr/bin/env python3
"""The online matrix of a release: many matches of tools/netplay.ps1, with one PASS or FAIL line each.

    python tools/netplay_matrix.py                        # all runs, 3 at a time
    python tools/netplay_matrix.py --list                 # the names of the runs
    python tools/netplay_matrix.py 60-corneria far-120    # only these
    python tools/netplay_matrix.py --amd-dll <amdgl.dll>  # also the runs with the joiner on AMD graphics

The runs:
  <fps>-<stage>   all 12 versus stages at 60 and 120. The two sides have different settings
  long-<stage>    longer matches at 120
  far-<fps>       a far friend: 120 ms of lag each way, jitter and 3% loss, in real time
  loss-<fps>      10% loss, 30 ms of lag each way and jitter, in real time
  amd-<fps>-<stage>  only with --amd-dll, a local tool that gives one process to the AMD graphics

Each run is two hidden, silent copies of the game on 127.0.0.1. A run passes when netplay.ps1 says
"in sync", and when the logs show that the test was real: both games compared their states during the
whole match, the input logs are not empty, the loss and the lag were there, and AMD drew the picture.

Build the game first. The output stays in build/netplay/matrix-<name>: it holds game data.
Exit code 0 when every run passes. For a release, keep the first line and the last line with the result.
"""
import argparse
import hashlib
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STAGES = ("katina inner-sargasso outer-sargasso fichina sauria corneria space-station aparoid zoness titania "
          "great-fox simple1").split()
PLAY = 3600       # frames of play at 60 fps (netplay.ps1 -PlayFrames)
LONG = 14000
MENUS = 3810      # frames at 60 fps that netplay.ps1 -Stage takes at least before the play
HASH_EVERY = 60   # frames between two state checks of a session


def make_jobs(amd_dll):
    """name -> (fps, frames of play, loss in percent, lag in ms, other arguments of netplay.ps1)"""
    jobs = {}
    for fps in (60, 120):
        for stage in STAGES:
            jobs[f"{fps}-{stage}"] = (fps, PLAY, 0, 0, [
                "-Stage", stage, "-HostSet", "graphics.draw_distance=8", "-JoinArgs", "--scale=4 --aspect=21:9",
                "-JoinEnv", "TZ=JST-9"])
    for i, stage in enumerate(("corneria", "titania", "zoness", "outer-sargasso")):
        jobs[f"long-{stage}"] = (120, LONG, 0, 0, ["-Stage", stage, "-Seed", str(7 + i)])
    for fps in (60, 120):
        jobs[f"far-{fps}"] = (fps, PLAY, 3, 120, ["-Stage", "corneria", "-Jitter", "40"])
        jobs[f"loss-{fps}"] = (fps, PLAY, 10, 30, ["-Stage", "titania", "-Jitter", "20"])
    if amd_dll:
        for stage in ("corneria", "titania", "sauria"):
            for fps in (60, 120):
                jobs[f"amd-{fps}-{stage}"] = (fps, PLAY, 0, 0, [
                    "-Stage", stage, "-JoinEnv", f"SDL_OPENGL_LIBRARY={amd_dll}"])
    return jobs


def read(path):
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def check(name, job, code, output, folder):
    """The problems of a finished run, and the number of state checks."""
    fps, play, drop, lag, _ = job
    problems = []
    if code != 0 or "RESULT: in sync" not in output:
        bad = [l.strip() for l in output.splitlines()
               if re.search(r"desync|DIFFERENT|differ at|fatal|refused|still running|exit code [^0]|cannot|does not have", l, re.I)]
        problems.append(f"netplay.ps1 ended with {code}: " + (" / ".join(bad[:3]) or output.strip()[-200:]))
    frames = (MENUS + play) * (fps // 60)
    need = frames // HASH_EVERY * 9 // 10
    checks = []
    for side in ("host", "join"):
        log = read(folder / f"{side}-stderr.txt")
        m = re.search(r"\[netplay\] \d+ ticks, (\d+) state hashes compared and equal; \d+ packets sent \((\d+) dropped"
                      r".*?round trip ([\d.]+) ms", log)
        if not m:
            problems.append(f"{side}: its log has no summary of the state checks")
            continue
        checks.append(int(m[1]))
        if int(m[1]) < need:
            problems.append(f"{side}: only {m[1]} state checks, not {need} or more")
        if drop and not int(m[2]):
            problems.append(f"{side}: no packet was lost, but the run asks for {drop}% loss")
        if lag and float(m[3]) < 1.5 * lag:
            problems.append(f"{side}: a round trip of {m[3]} ms, but the run asks for {lag} ms each way")
    m = re.search(r"(\d+) frames in common", output)
    if not m or int(m[1]) < need:
        problems.append(f"the state logs have {m[1] if m else 'no'} frames in common, not {need} or more")
    m = re.search(r"input logs: the same over (\d+) lines", output)
    if not m or not int(m[1]):
        problems.append("the input logs are not the same, or they are empty")
    if name.startswith("amd-") and "[amdhook] on" not in read(folder / "join-stderr.txt"):
        problems.append("the joiner did not run on AMD")
    return problems, min(checks, default=0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", help="only these runs (default: all)")
    ap.add_argument("--exe", default="build/sfassault.exe", help="the built game (default: %(default)s)")
    ap.add_argument("--amd-dll", help="the DLL that gives the joiner to the AMD graphics")
    ap.add_argument("--jobs", type=int, default=3, help="matches at the same time, two games each (default: %(default)s)")
    ap.add_argument("--port", type=int, default=21000, help="the first UDP port on 127.0.0.1 (default: %(default)s)")
    ap.add_argument("--list", action="store_true", help="print the names and stop")
    args = ap.parse_args()

    dll = Path(args.amd_dll).resolve() if args.amd_dll else None
    if dll and not dll.is_file():
        ap.error(f"no file {dll}")
    jobs = make_jobs(dll)
    if args.list:
        print("\n".join(jobs))
        return 0
    unknown = [n for n in args.names if n not in jobs]
    if unknown:
        ap.error(f"no run named {', '.join(unknown)} (--list shows the names; amd-... needs --amd-dll)")
    exe = (ROOT / args.exe).resolve()
    if not exe.is_file():
        ap.error(f"no game {exe}: build it first")
    names = [n for n in jobs if not args.names or n in args.names]

    def run(name):
        job = jobs[name]
        fps, play, drop, lag, more = job
        tag = f"matrix-{name}"
        folder = ROOT / "build" / "netplay" / tag
        for old in ("host-stderr.txt", "join-stderr.txt"):  # an old log must not pass for a new one
            (folder / old).unlink(missing_ok=True)
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ROOT / "tools" / "netplay.ps1"),
               "-Fps", str(fps), "-PlayFrames", str(play), "-Tag", tag, "-Exe", str(exe), "-TimeoutMin", "25",
               "-Port", str(args.port + 10 * list(jobs).index(name)), *more]
        cmd += ["-Drop", str(drop), "-Lag", str(lag)] if drop or lag else ["-Fast"]
        start = time.time()
        r = subprocess.run(cmd, cwd=ROOT, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace",
                           creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
        problems, checks = check(name, job, r.returncode, r.stdout + r.stderr, folder)
        took = f"{time.time() - start:.0f} s"
        print(f"FAIL {name} ({took}): {'; '.join(problems)}" if problems else f"PASS {name} ({took}): {checks} state checks",
              flush=True)
        return not problems

    version = read(ROOT / "VERSION.txt").partition("\n")[0]
    if not version:
        version = "commit " + subprocess.run(["git", "describe", "--tags", "--match", "v[0-9]*", "--always", "--dirty", "--abbrev=10"], cwd=ROOT,
                                             capture_output=True, text=True).stdout.strip()
    print(f"{version}, game SHA-256 {hashlib.sha256(exe.read_bytes()).hexdigest()[:16]}, {len(names)} runs", flush=True)
    # The first run alone: it makes the unlocked memory card that the others copy.
    good = [run(names[0])]
    with ThreadPoolExecutor(max(1, args.jobs)) as pool:
        good += pool.map(run, names[1:])
    print(f"{good.count(True)} of {len(good)} passed")
    return 0 if all(good) else 1


if __name__ == "__main__":
    sys.exit(main())
