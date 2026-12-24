"""Test: bank left and bank right on two buttons in the Arwing, and the tighter bank turns (issue
#294, src/arwing_bank.cpp and src/arwing_turn.cpp).

    python tools/test_arwing_bank.py --rails REC:FRAME --range REC:FRAME[:RATE]
    python tools/test_arwing_bank.py --rails saves/routes/fortuna:5400 --only two-120

Each REC is a recording (its folder) and FRAME a submitted frame at which player 1 flies on rails
(--rails) or in all-range mode (--range). RATE is the game's own frame rate in that scene, if it is
not 60: 30 for a versus round for four. The test cuts the recording there (tools/cut_route.py),
replays it hidden, silent and unpaced, and plays on with a scripted controller (GCN_INPUT). It reads
what the game does with the pad from the vehicle in memory (SFASSAULT_FRAMELOG_PEEK).

Runs, for each place:
  two-60, two-120  Layout = Two bank buttons. LT and RT, pressed all the way, twice quickly and half
                   (SFASSAULT_HALF_TRIGGERS), with the stick to the other side and in the middle;
                   then the brake, the other buttons, and the keyboard's Q and W.
  original-60      Layout = Original: LT banks to the side of the stick, and RT brakes.
  turn-60          Turns with and without a bank and the brake, Tighter bank turns off.
  tight-60, tight-120  The same turns with Tighter bank turns on. On rails it must change nothing.
The last lines of each place compare the turns of its runs.

Runs three games at a time, and waits while 4 or more heavy processes (sfassault, ninja) run.
Results and logs stay in build/test-arwing-bank (ignored by git: they come from the game).
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cut_route  # noqa: E402
from test_vehicle_mouse import busy, place  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(ROOT, 'build', 'test-arwing-bank')
HALF = 2.7  # seconds after the cut: from here a trigger goes to its middle
END = 11.2
ROLL_LEFT, ROLL_RIGHT = 0x800, 0x1000
TWO = [(0.2, 0.4, 'Glt+SR'), (1.5, 1.7, 'Grt+SL'),              # all the way, against the stick
       (2.8, 2.9, 'Glt+SR'), (3.0, 3.1, 'Glt+SR'),              # twice quickly
       (4.2, 4.9, 'Glt+SR'), (5.2, 5.9, 'Grt+SL'),              # half, against the stick
       (6.2, 7.0, 'Grt'), (6.6, 7.4, 'Glt'),                    # the stick in the middle; both held
       (7.7, 8.2, 'Glb+SR'), (8.4, 8.5, 'Gy'), (8.7, 8.8, 'Gx'), (9.0, 9.1, 'Ga'), (9.3, 9.4, 'Gb'),
       (9.7, 9.9, 'KW'), (10.1, 10.3, 'KQ+SL'), (10.9, 11.0, 'Grb')]
TURNS = [(1.0, 2.0, 'SR'), (3.0, 4.0, 'Grt+SR'), (5.0, 6.0, 'Glt+SR'), (7.0, 8.0, 'Glb+SR'), (9.0, 10.0, 'Glb+Grt+SR')]
WHAT = ('no bank', 'a bank to the side of the turn', 'a bank to the other side', 'the brake', 'the brake and a bank')
OFF, ON = (90.0, 118.8, 90.0, 45.0, 55.8), (90.0, 162.0, 90.0, 45.0, 162.0)  # degrees a second, open flight
KINDS = {'two': ('two_bank_buttons', 'off', TWO), 'original': ('original', 'off', None),
         'turn': ('two_bank_buttons', 'off', TURNS), 'tight': ('two_bank_buttons', 'on', TURNS)}
ORIGINAL = [(4.2, 4.9, 'Glt+SR'), (5.2, 5.9, 'Glt+SL'), (7.7, 8.2, 'Grt+SR'), (10.9, 11.0, 'Grb')]
START = threading.Lock()


def f32(m, off):
    return struct.unpack('>f', struct.pack('>I', m[off // 4]))[0]


def run(name, route, cut, fps, native, layout, tight, script):
    """Plays on from `route`. Returns a row for each frame: the time, the bank, the brake, the flags
    of the buttons, the roll and the heading in degrees, and the D-pad that the game sees."""
    at = lambda s: cut + 10 + int(s * fps)  # noqa: E731
    log, err = os.path.join(WORK, name + '.log'), os.path.join(WORK, name + '.err')
    settings = os.path.join(WORK, name + '.txt')
    open(settings, 'w').close()
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_EXIT_AT_FRAME=str(at(END)), SFASSAULT_FRAMELOG=log,
               GCN_INPUT=','.join(f'{at(a)}:{keys}:{at(b) - at(a)}' for a, b, keys in script),
               SFASSAULT_FRAMELOG_PEEK='**802A2B60+100:3A0,8029A8B0:98', SFASSAULT_HALF_TRIGGERS=str(at(0 if script is TURNS else HALF)),
               SFASSAULT_FPS_MULT=str(fps // native), SFASSAULT_FPS_MULT_FROM=str(cut + 1))
    args = [os.path.join(ROOT, 'build', 'sfassault.exe'), '--hidden', '--fast', '--no-input-log', '--scale=1',
            '--replay=' + os.path.relpath(route, ROOT), '--settings=' + os.path.relpath(settings, ROOT),
            '--set=graphics.frame_rate=120', '--set=controls.arwing.buttons=' + layout, '--set=controls.arwing.tight_turns=' + tight]
    with START:
        while busy():
            time.sleep(5)
        with open(err, 'w') as e:
            p = subprocess.Popen(args, cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=e,
                                 creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW)
    try:
        code = p.wait(timeout=600)
    except subprocess.TimeoutExpired:
        p.kill()  # only the process started here
        code = 'timeout'
    text = open(err, errors='replace').read()
    if 'GCN_EXIT_AT_FRAME: stopping' not in text:
        raise SystemExit(f'{name}: the run did not reach its end (exit {code}): see {err}')
    if 'cannot be' in text:
        raise SystemExit(f'{name}: a setting was not taken: see {err}')
    shown = re.findall(r'game fps \d+ \(shown (\d+)\)', text)
    if shown[-1:] != [str(fps)]:
        raise SystemExit(f'{name}: the game runs at {shown[-1:]}, not {fps}: see {err}')
    rows = []
    for line in open(log):
        head, *mem = line.split('|')
        f = int(head.split()[0])
        if f <= cut + 10:
            continue
        m = [int(x, 16) for part in mem for x in part.split()]
        degrees = [((m[o // 4] + 32768) % 65536 - 32768) * 360 / 65536 for o in (0x98, 0x94)]
        rows.append(((f - cut - 10) / fps, f32(m, 0x13C), f32(m, 0x140), m[0x130 // 4] & 0xFFFF, *degrees, m[0x3A8 // 4] & 15))
    return rows


def between(rows, a, b):
    return [r for r in rows if a <= r[0] < b]


def turned(rows, col, a, b):
    sel = [r[col] for r in between(rows, a, b)]
    return sum((y - x + 180) % 360 - 180 for x, y in zip(sel, sel[1:]))


def new_flags(rows, a, b):
    """The game's button flags that went up in the time, all together."""
    out, last = 0, 0
    for r in rows:
        if a <= r[0] < b:
            out |= r[3] & ~last
        last = r[3]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--rails', metavar='REC:FRAME[:RATE]')
    ap.add_argument('--range', metavar='REC:FRAME[:RATE]')
    ap.add_argument('--only', default='two-60,two-120,original-60,turn-60,tight-60,tight-120', help='which runs')
    a = ap.parse_args()
    if not (a.rails or a.range):
        ap.error('give --rails or --range')
    os.makedirs(WORK, exist_ok=True)
    failed, jobs = 0, {}

    def check(ok, what):
        nonlocal failed
        failed += not ok
        print(('PASS  ' if ok else 'FAIL  ') + what, flush=True)

    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        for part in ('rails', 'range'):
            if not getattr(a, part):
                continue
            rec, cut, native = place(getattr(a, part), 60)
            route = os.path.join(WORK, 'route-' + part)
            shutil.rmtree(route, ignore_errors=True)
            cut_route.cut(rec, route, cut)
            for kind in a.only.split(','):
                what, fps = kind.split('-')
                layout, tight, script = KINDS[what]
                jobs[part, kind] = pool.submit(run, f'{part}-{kind}', route, cut, int(fps), native, layout, tight,
                                               script or ORIGINAL)
    turn, rates = {}, {}
    for (part, kind), job in jobs.items():
        rows, name = job.result(), f'{part} {kind}'
        if kind.startswith('t') and not kind.startswith('two'):
            # The rate of each turn, after the stick and the triggers are all the way over.
            rates[part, kind] = got = [-turned(rows, 5, a + 0.3, b - 0.05) / (b - a - 0.35 - 1 / int(kind.split('-')[1]))
                                       for a, b, _ in TURNS]
            for what, rate, want in zip(WHAT, got, ON if kind.startswith('tight') else OFF):
                if part == 'range':
                    check(abs(rate / want - 1) < 0.05, f'{name}: {what} turns at {rate:.1f} deg/s ({want} expected)')
            continue

        def banks(a, b, side, what):
            sel = between(rows, a + 0.1, b)
            roll = turned(rows, 4, a, b)
            check(all(r[1] == side for r in sel) and roll * side > 0,
                  f'{name}: {what} banks {"right" if side > 0 else "left"}, by {abs(roll):.0f} deg')

        def presses(a, b, flag, what):
            got = new_flags(rows, a, b)
            check(got == flag, f'{name}: {what}' + ('' if got == flag else f' (flags {got:04X}, not {flag:04X})'))

        def brakes(a, b, what):
            check(all(r[2] >= 0.2 and r[1] == 0 for r in between(rows, a + 0.15, b)), f'{name}: {what} brakes and does not bank')

        check(not any(r[6] & 3 for r in rows), f'{name}: the game sees no D-pad')
        if kind.startswith('two'):
            presses(0.2, 1.4, ROLL_LEFT, 'LT all the way rolls left once, the stick right')
            presses(1.5, 2.7, ROLL_RIGHT, 'RT all the way rolls right once, the stick left')
            presses(2.8, 2.98, 0, 'LT half does not roll')
            presses(2.98, 4.1, ROLL_LEFT, 'LT half, twice quickly, rolls left once')
            banks(4.2, 4.9, -1, 'LT half, the stick right,')
            banks(5.2, 5.9, 1, 'RT half, the stick left,')
            banks(6.2, 6.6, 1, 'RT half, the stick in the middle,')
            banks(6.6, 7.4, -1, 'LT half while RT is held')
            presses(4.2, 7.6, 0, 'none of them rolls')
            check(all(r[1] == 0 for r in between(rows, 7.45, 10.0)), f'{name}: no bank with both let go')
            brakes(7.7, 8.2, 'LB')
            for t, flag, what in ((8.4, 0x20, 'Y boosts'), (8.7, 0x10, 'X drops a bomb'), (9.0, 1, 'A shoots'),
                                  (9.3, 0 if part == 'rails' else 0x2000, 'B lands only in open flight')):
                presses(t, t + 0.25, flag, what)
            brakes(9.7, 9.9, "the keyboard's W")
            check(all(r[1] == -1 for r in between(rows, 10.2, 10.3)), f"{name}: the keyboard's Q banks to the stick's side, left")
        else:
            banks(4.2, 4.9, 1, 'LT half, the stick right,')
            banks(5.2, 5.9, -1, 'LT half, the stick left,')
            brakes(7.7, 8.2, 'RT')
        presses(10.9, 11.1, 0 if part == 'rails' else 0x4000, 'RB gets out only in open flight')
        turn[part, kind] = turned(rows, 4, 4.2, 4.9), turned(rows, 5, 4.2, 4.9)
    for part in ('rails', 'range'):
        if (part, 'two-60') in turn and (part, 'two-120') in turn:
            (r60, h60), (r120, h120) = turn[part, 'two-60'], turn[part, 'two-120']
            check(abs(r120 / r60 - 1) < 0.1 and abs(h120 - h60) < 5,
                  f'{part}: LT half for 0.7 s, the stick right: roll {r60:.1f} deg at 60 and {r120:.1f} at 120, '
                  f'turn {h60:.1f} and {h120:.1f}')
    if ('rails', 'turn-60') in rates and ('rails', 'tight-60') in rates:
        off, on = rates['rails', 'turn-60'], rates['rails', 'tight-60']
        check(all(abs(x - y) < 3 for x, y in zip(off, on)), 'rails: Tighter bank turns changes nothing: '
              + ', '.join(f'{x:.1f} and {y:.1f}' for x, y in zip(off, on)) + ' deg/s')
    print(f'{failed} failed' if failed else 'all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
