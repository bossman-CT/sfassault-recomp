"""Test: the mouse aims the Arwing and the Landmaster, the same at 60 and 120 (issue #118).

    python tools/test_vehicle_mouse.py --rails REC:FRAME --range REC:FRAME --tank REC:FRAME
    python tools/test_vehicle_mouse.py --rails saves/inputs/20261103-201727:5400 --only 120,off

Each REC is a recording (its folder) and FRAME a submitted frame at which player 1 flies on
rails (--rails), flies in all-range mode (--range) or drives the Landmaster with Dual Stick
(--tank). Give one or more. The test cuts the recording there (tools/cut_route.py), replays it
hidden, silent and unpaced, and plays on with scripted mouse movement (GCN_INPUT): right for half
a second, then back (towards the player) for half a second. It reads what the vehicle did from
the game's memory (SFASSAULT_FRAMELOG_PEEK) and the counts that arrived from SFASSAULT_AIMLOG.

For each part it runs:
  60    mouse aiming on, at 60: the mouse must turn or move the vehicle right, then up or down
  120   the same at 120: each count must turn or move it as far as at 60, within 20%
  off   the same mouse movement with mouse aiming off: nothing on the stick

The input script gives its counts at each input poll, and the number of polls differs from run
to run, so the test compares the movement for each count, not the movement.

Runs one game at a time, and waits while 4 or more heavy processes (sfassault, ninja) run.
Results and logs stay in build/test-vehicle-mouse (ignored by git: they come from the game).
"""
import argparse
import csv
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cut_route  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(ROOT, 'build', 'test-vehicle-mouse')
TB = 40500000.0
PUSH_X, PUSH_Y, PUSH, END = 0.5, 3.0, 0.5, 5.5  # seconds after the cut
TOLERANCE = 0.20


def busy():
    """Whether to hold a run back: another session measures speed (the file that
    SFASSAULT_QUIET_FILE names is less than 75 minutes old), or 4 heavy processes run."""
    quiet = os.environ.get('SFASSAULT_QUIET_FILE')
    if quiet and os.path.exists(quiet) and time.time() - os.path.getmtime(quiet) < 75 * 60:
        return True
    n = 0
    for name in ('sfassault.exe', 'ninja.exe'):
        out = subprocess.run(['tasklist', '/fo', 'csv', '/nh', '/fi', f'imagename eq {name}'],
                             capture_output=True, text=True).stdout
        n += sum(1 for r in csv.reader(io.StringIO(out)) if r and r[0].lower() == name)
    return n >= 4


def run(name, route, cut, fps, native, setting, counts):
    """Plays on from `route` and returns the game's log and its memory log's rows."""
    push = int(fps * PUSH)
    script = f'{cut + int(fps * PUSH_X)}:MX{counts}:{push},{cut + int(fps * PUSH_Y)}:MY{counts}:{push}'
    log, err = os.path.join(WORK, name + '.log'), os.path.join(WORK, name + '.err')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_INPUT=script, GCN_EXIT_AT_FRAME=str(cut + int(fps * END)),
               SFASSAULT_AIMLOG='1', SFASSAULT_MODELOG='1', SFASSAULT_FRAMELOG=log,
               SFASSAULT_FRAMELOG_PEEK='**802A2B60+100:300')
    rate = 60
    if fps != native:
        rate = 120  # a replay holds its recording's rate; this one is in force from its end
        env.update(SFASSAULT_FPS_MULT=str(fps // native), SFASSAULT_FPS_MULT_FROM=str(cut + 1))
    args = [os.path.join(ROOT, 'build', 'sfassault.exe'), '--hidden', '--fast', '--no-input-log', '--scale=1',
            '--replay=' + os.path.relpath(route, ROOT), '--settings=' + os.path.relpath(os.path.join(WORK, 'settings.txt'), ROOT),
            f'--set=graphics.frame_rate={rate}'] + ([f'--set={setting}=on'] if setting else [])
    while busy():
        time.sleep(15)
    with open(err, 'w') as e:
        p = subprocess.Popen(args, cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=e,
                             creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW)
        try:
            code = p.wait(timeout=1200)
        except subprocess.TimeoutExpired:
            p.kill()  # only the process started here
            code = 'timeout'
    text = open(err, errors='replace').read()
    if 'GCN_EXIT_AT_FRAME: stopping' not in text or 'parted from its recording' in text:
        raise SystemExit(f'{name}: the run did not reach its end (exit {code}): see {err}')
    rows = []
    for line in open(log):
        head, mem = line.split('|')[:2]
        f, t = head.split()[:2]
        if int(f) > cut:
            rows.append((int(t) / TB, [int(x, 16) for x in mem.split()]))
    t0 = rows[0][0]
    return text, [(t - t0, m) for t, m in rows]


def s32(m, off):
    v = m[off // 4]
    return v - (1 << 32) if v >> 31 else v


def number(m, off):
    return struct.unpack('>f', struct.pack('>I', m[off // 4]))[0]


def angle(off):
    return lambda a, b: ((s32(b, off) - s32(a, off) + 32768) % 65536 - 32768) * 360 / 65536


def offset(off):
    return lambda a, b: number(b, off) - number(a, off)


# What the vehicle's object holds (docs/dev/onfoot-controls.md): the change along each axis, the
# unit, the game's own frame rate there and the setting.
PARTS = {
    'rails': (offset(0x2B4), offset(0x2B8), 'units', 60, 'controls.arwing.mouse', 'Arwing'),
    'range': (angle(0x94), angle(0x90), 'deg', 60, 'controls.arwing.mouse', 'Arwing'),
    'tank': (angle(0x94), angle(0x2E4), 'deg', 30, 'controls.landmaster.mouse', 'Landmaster'),
}


def total(rows, change, a, b):
    """The change between `a` and `b` seconds, added up frame by frame (an angle may pass 180)."""
    sel = [m for t, m in rows if a <= t <= b]
    return sum(change(x, y) for x, y in zip(sel, sel[1:]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for part in PARTS:
        ap.add_argument('--' + part, metavar='REC:FRAME')
    ap.add_argument('--only', default='60,120,off', help='which runs, of 60,120,off')
    a = ap.parse_args()
    only = a.only.split(',')
    os.makedirs(WORK, exist_ok=True)
    open(os.path.join(WORK, 'settings.txt'), 'w').close()
    failed = ran = 0

    def check(ok, what):
        nonlocal failed
        failed += not ok
        print(('PASS  ' if ok else 'FAIL  ') + what, flush=True)

    for part, (dx, dy, unit, native, setting, mode) in PARTS.items():
        spec = getattr(a, part)
        if not spec:
            continue
        ran += 1
        rec, frame = spec.rsplit(':', 1)
        cut = int(frame)
        route = os.path.join(WORK, 'route-' + part)
        shutil.rmtree(route, ignore_errors=True)
        cut_route.cut(rec, route, cut)
        per = {}
        for kind in only:
            fps = 120 if kind == '120' else 60
            text, rows = run(f'{part}-{kind}', route, cut, fps, native, '' if kind == 'off' else setting, 720 // fps)
            check(re.findall(r'player 1: ([^,]*),', text)[-1:] == [mode], f'{part} {kind}: player 1 is in the {mode}')
            polls = [(float(x), float(y), int(u), int(v)) for x, y, u, v in
                     re.findall(r'\[aim\].*mouse (\S+) (\S+), stick (\S+) (\S+)', text)]
            if kind == 'off':
                check(not polls, f'{part} off: the mouse gives nothing')
                continue
            nx, ny = sum(p[0] for p in polls), sum(p[1] for p in polls)
            check(nx > 0 and ny > 0, f'{part} {kind}: {nx:.0f} counts right and {ny:.0f} back arrived')
            check(any(p[0] and p[2] > 0 for p in polls), f'{part} {kind}: counts reach the stick in the poll that brings them')
            x, y = total(rows, dx, PUSH_X, PUSH_Y), total(rows, dy, PUSH_Y, END)
            per[kind] = (x / max(nx, 1), y / max(ny, 1))
            check(abs(x) > 2 and abs(y) > 2, f'{part} {kind}: right moved it {x:.1f} {unit}, back {y:.1f} {unit} '
                                             f'({per[kind][0]:.4f} and {per[kind][1]:.4f} a count)')
        if '60' in per and '120' in per:
            for axis, u, v in zip(('left and right', 'up and down'), per['60'], per['120']):
                check(u and abs(v / u - 1) <= TOLERANCE, f'{part}: {axis}, 120 gives {v / u if u else 0:.2f} times what 60 gives')
    if not ran:
        ap.error('give --rails, --range or --tank')
    print(f'{failed} failed' if failed else 'all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
