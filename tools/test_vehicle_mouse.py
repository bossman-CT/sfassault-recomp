"""Test: the mouse aims the Arwing and the Landmaster, the same at 60 and 120, and the gyro aims
in each mode (issue #118).

    python tools/test_vehicle_mouse.py --rails REC:FRAME --range REC:FRAME --tank REC:FRAME
    python tools/test_vehicle_mouse.py --rails saves/inputs/20261103-201727:5400 --only 120,off
    python tools/test_vehicle_mouse.py --foot versus

Each REC is a recording (its folder) and FRAME a submitted frame at which player 1 flies on
rails (--rails), flies in all-range mode (--range) or drives the Landmaster with Dual Stick
(--tank), or is on foot with Dual Stick (--foot, gyro only). Give one or more. For --foot, "versus"
makes the recording first, as tools/test_mouse_aim.py does. The test cuts the
recording there (tools/cut_route.py), replays it hidden, silent and unpaced, and plays on with scripted mouse movement (GCN_INPUT): right for half
a second, then back (towards the player) for half a second. It reads what the vehicle did from
the game's memory (SFASSAULT_FRAMELOG_PEEK) and the counts that arrived from SFASSAULT_AIMLOG.

For each part it runs (off first: what the vehicle does there with no aiming, such as the end of
the recording's last turn, is taken off the other runs' movement):
  60    mouse aiming on, at 60: the mouse must turn or move the vehicle right, then up or down
  120   the same at 120: each count must turn or move it as far as at 60, within 20%
  off   the same mouse movement with mouse aiming off: nothing on the stick
  gyro  the mode's Gyro on, with a made-up turn (SFASSAULT_GYRO_TEST) right and up for half a
        second: the aim follows. Then the two mouse buttons press the game's buttons.
On foot, one run makes several gyro movements, slow and quick, to each side and up and down. With
Camera = Free the test reads the camera, and with Camera = Original the aim (the pilot's body follows
the aim late). Each movement must turn it by the controller's angle, within 20% or 1.7 degrees (one
frame at 60 at the game's top speed):
  modern    Aiming = Modern with its Gyro aiming at speed 1, at 30, 60 and 120 (issue #300)
  stick     Gyro with the game's aiming at speed 1, at 60; with Camera = Free it turns twice as far
On foot the stick of Modern is also pushed, at 30, 60 and 120: its speed, and the time that its
acceleration takes, must be the same as at 60 within 10%.

The input script gives its counts at each input poll, and the number of polls differs from run
to run, so the test compares the movement for each count, not the movement. The counts are few
enough that the ship does not reach the edge of its path on rails. RATE is the game's own frame
rate in that scene, if it is not the usual one: 60 for the Arwing and 30 for the Landmaster and on
foot, but 30 for an Arwing in a versus round for four.

Runs one game at a time (on foot --jobs, 3), and waits while 4 or more heavy processes (sfassault, ninja) run.
Results and logs stay in build/test-vehicle-mouse (ignored by git: they come from the game).
"""
import argparse
import concurrent.futures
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
COUNTS = 240  # a second, if there were one poll a frame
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


def run(name, route, cut, fps, native, options, counts, gyro=None, extra=None):
    """Plays on from `route` with `options` (key=value) and returns the game's log and its memory
    log's rows. The input is `counts` of mouse movement a poll, or, with `gyro` (degrees a second
    right and up), a turn of the controller and then the left and the right mouse button."""
    push = int(fps * PUSH)
    if gyro:
        script = f'{cut + int(fps * PUSH_Y)}:MBL:{push // 2},{cut + int(fps * (PUSH_Y + 1))}:MBR:{push // 2}'
    else:
        script = f'{cut + int(fps * PUSH_X)}:MX{counts}:{push},{cut + int(fps * PUSH_Y)}:MY{counts}:{push}'
    log, err = os.path.join(WORK, name + '.log'), os.path.join(WORK, name + '.err')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_INPUT=script, GCN_EXIT_AT_FRAME=str(cut + int(fps * END)),
               SFASSAULT_AIMLOG='1', SFASSAULT_MODELOG='1', SFASSAULT_FRAMELOG=log,
               SFASSAULT_FRAMELOG_PEEK='**802A2B60+100:300', **(extra or {}))
    if gyro:
        env['SFASSAULT_GYRO_TEST'] = f'{gyro[0]},{gyro[1]},{cut + int(fps * PUSH_X)},{push}'
    # A replay holds its recording's frame rate. From its end this one is in force: the 120
    # setting, held at the multiple of the scene's own rate that gives `fps`.
    env.update(SFASSAULT_FPS_MULT=str(fps // native), SFASSAULT_FPS_MULT_FROM=str(cut + 1))
    args = [os.path.join(ROOT, 'build', 'sfassault.exe'), '--hidden', '--fast', '--no-input-log', '--scale=1',
            '--replay=' + os.path.relpath(route, ROOT), '--settings=' + os.path.relpath(os.path.join(WORK, 'settings.txt'), ROOT),
            '--set=graphics.frame_rate=120'] + ([f'--set={o}' for o in options])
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
    if 'GCN_EXIT_AT_FRAME: stopping' not in text:
        raise SystemExit(f'{name}: the run did not reach its end (exit {code}): see {err}')
    shown = re.findall(r'game fps \d+ \(shown (\d+)\)', text)
    if shown[-1:] != [str(fps)]:
        raise SystemExit(f'{name}: the game runs at {shown[-1:]}, not {fps}: see {err}')
    if 'parted from its recording' in text:
        print(f'note  {name}: the replay parted from its recording (it need not match, only be the same in each run)')
    rows, start = [], None
    for line in open(log):
        head, mem = line.split('|')[:2]
        f, t = head.split()[:2]
        if int(f) == cut:
            start = mem.split()
        if int(f) > cut:
            rows.append((int(t) / TB, [int(x, 16) for x in mem.split()]))
    t0 = rows[0][0]
    return text, [(t - t0, m) for t, m in rows], start


def s32(m, off):
    v = m[off // 4]
    return v - (1 << 32) if v >> 31 else v


def number(m, off):
    return struct.unpack('>f', struct.pack('>I', m[off // 4]))[0]


def angle(off):
    return lambda a, b: ((s32(b, off) - s32(a, off) + 32768) % 65536 - 32768) * 360 / 65536


def offset(off):
    return lambda a, b: number(b, off) - number(a, off)


# What the vehicle's object holds (docs/dev/onfoot-controls.md): the change along each axis and
# its units (in all-range mode the ship levels its own pitch, so its height tells), the game's own
# frame rate there, the settings' group, the mode, and the game's buttons (PAD_ bits) that the
# left and the right mouse button press.
PARTS = {
    'rails': (offset(0x2B4), offset(0x2B8), ('units', 'units'), 60, 'controls.arwing', 'Arwing', 0x100, 0x200),
    'range': (angle(0x94), offset(0x74), ('deg', 'units up'), 60, 'controls.arwing', 'Arwing', 0x100, 0x200),
    'tank': (angle(0x94), angle(0x2E4), ('deg', 'deg'), 30, 'controls.landmaster', 'Landmaster', 0x20, 0x100),
}


def total(rows, change, a, b):
    """The change between `a` and `b` seconds, added up frame by frame (an angle may pass 180)."""
    sel = [m for t, m in rows if a <= t <= b]
    return sum(change(x, y) for x, y in zip(sel, sel[1:]))


def place(spec, usual):
    """REC:FRAME or REC:FRAME:RATE (REC may hold a drive's colon)."""
    rec, frame, rate = re.fullmatch(r'(.+?):(\d+)(?::(\d+))?', spec).groups()
    return rec, int(frame), int(rate or usual)


def signed(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


GYROS = [(30, 10, 0.5), (-30, -10, 0.5), (5, 0, 1.0), (0, 5, 1.0), (0, -20, 0.5), (90, 0, 0.4), (-300, 0, 0.1)]
STICKS = [('CR20', 1.0), ('CL40', 1.0), ('CR70', 1.0), ('CL100', 1.0)]
REST = 0.8  # seconds between two movements


def play_on_foot(name, exe, route, cut, native, fps, options, gyros=(), sticks=()):
    """Plays on from `route` on foot, with the movements of `gyros` or `sticks` one after the other.
    Returns the game's log and, for each movement, how far the view turned: (right, up on the stick) in
    degrees, and for a stick how far right in the half second after the view starts to turn."""
    moves, script, at = [], [], cut + round(fps * PUSH_X)
    for m in gyros or sticks:
        n = round(fps * m[-1])
        script.append(f'{m[0]},{m[1]},{at},{n}' if gyros else f'{at}:{m[0]}:{n}')
        moves.append((at, at + n + round(fps * (REST - 0.05))))
        at += n + round(fps * REST)
    free = 'controls.onfoot.camera=free' in options
    own, err = os.path.join(WORK, name + '.run'), os.path.join(WORK, name + '.err')
    shutil.rmtree(own, ignore_errors=True)
    shutil.copytree(route, os.path.join(own, 'route'))  # the replay writes its memory card there
    open(os.path.join(own, 'settings.txt'), 'w').close()
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_EXIT_AT_FRAME=str(at + 2), SFASSAULT_MODELOG='1',
               SFASSAULT_TEST_CONTROLS=f'2,0,{cut + 1}', SFASSAULT_FPS_MULT=str(fps // native),
               SFASSAULT_FPS_MULT_FROM=str(cut + 1), SFASSAULT_FREEAIM_FROM=str(cut + 1),
               # the camera task's yaw and pitch, or the pilot's aim: pitch and yaw in one word (docs/dev/free-aim.md)
               SFASSAULT_FREEAIM_LOG='c+54,c+50' if free else 'p+1E0')
    for v in ('SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED', 'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED'):
        env[v] = '0'  # a controller of this PC must not play
    env['SFASSAULT_GYRO_TEST' if gyros else 'GCN_INPUT'] = (';' if gyros else ',').join(script)
    from test_mouse_aim import play
    code = play([exe, '--hidden', '--fast', '--no-input-log', '--scale=1', '--replay=route', '--settings=settings.txt',
                 '--set=graphics.frame_rate=120'] + [f'--set={o}' for o in options], own, env, err)
    shutil.rmtree(own, ignore_errors=True)
    text = open(err, errors='replace').read()
    if 'GCN_EXIT_AT_FRAME: stopping' not in text:
        raise RuntimeError(f'the run did not reach its end (exit {code}): see {err}')
    seen = {int(f): [int(x, 16) for x in re.findall(r'=([0-9A-F]{8})\(', rest)] for f, rest in re.findall(r'\[freeaim\] (\d+) (.*)', text)}
    # Right lowers the yaw. Up on the stick looks up with the free camera, and down with the game's Invert Y (YES).
    view = {f: (-v[0], v[1]) if free else (-v[0], v[0] >> 16) for f, v in seen.items()}

    def turned(a, b):
        rows = [view[f] for f in range(a, b) if f in view]
        return [sum(signed(q[i] - p[i], 16) for p, q in zip(rows, rows[1:])) * 360 / 65536 for i in (0, 1)]
    out = []
    for a, b in moves:
        # From the frame that turns it: an unpaced run can read the pad a frame or two late.
        first = next((f for f in range(a, b) if f in view and f + 1 in view and view[f + 1] != view[f]), a)
        out.append((*turned(a, b), turned(first, first + round(fps * 0.5) + 1)[0]))
    return text, out


def foot(exe, route, cut, native, jobs, check):
    """On foot: the gyro turns the free camera, and the aim with the game's camera, at each frame rate.
    The stick of Aiming = Modern turns the same way at each frame rate."""
    modern, runs = ['controls.onfoot.scheme=modern'], {}
    for camera in ('original', 'free'):
        cam = [f'controls.onfoot.camera={camera}']
        for fps in (30, 60, 120):
            runs[f'foot modern gyro {camera} {fps}'] = (fps, cam + modern + ['controls.onfoot.gyro=on', 'controls.onfoot.gyro_sensitivity=1'], 1)
        runs[f'foot stick gyro {camera} 60'] = (60, cam + ['controls.onfoot.gyro_stick=on'], 2 if camera == 'free' else 1)
    for fps in (30, 60, 120):
        runs[f'foot modern stick {fps}'] = (fps, ['controls.onfoot.camera=original'] + modern, 0)
    pushed = {}
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        started = {name: pool.submit(play_on_foot, name.replace(' ', '-'), exe, route, cut, native, fps, options,
                                     *((GYROS, ()) if times else ((), STICKS)))
                   for name, (fps, options, times) in runs.items()}
        for name, job in started.items():
            fps, options, times = runs[name]
            try:
                text, moved = job.result()
            except RuntimeError as e:
                check(False, f'{name}: {e}')
                continue
            check(re.findall(r'player 1: ([^(]*) \(', text)[-1:] == ['on foot, Dual Stick'] and
                  re.findall(r'game fps \d+ \(shown (\d+)\)', text)[-1:] == [str(fps)],
                  f'{name}: player 1 is on foot with Dual Stick, at {fps}')
            if not times:
                pushed[fps] = moved
                continue
            wants = re.findall(r'player 1 wants:([^(]*) \(', text)[-1:]
            check('gyro' in ''.join(wants), f'{name}: aiming wants{"".join(wants) or " nothing"}')
            for (x, y, t), got in zip(GYROS, moved):
                want = [round(fps * t) / fps * v * times for v in (x, y)]
                off = max(abs(g - w) - max(1.68, abs(w) * TOLERANCE) for g, w in zip(got, want))
                # The game's own aiming drops small pushes: a slow turn is only checked with Modern and the free camera.
                slow = 'stick gyro original' in name and max(abs(x), abs(y)) <= 5
                line = (f'{name}: {x}, {y} degrees a second for {t} s turned it {got[0]:+.1f}, {got[1]:+.1f} '
                        f'degrees of {want[0]:+.1f}, {want[1]:+.1f}')
                if slow:
                    print('note  ' + line)
                else:
                    check(off <= 0, line)
    for fps in (30, 120):
        for (press, t), got, base in zip(STICKS, pushed.get(fps, ()), pushed.get(60, ())):
            near = [abs(g - b) <= max(abs(b) * 0.1, 1.68) for g, b in ((got[0], base[0]), (got[2], base[2]))]
            check(all(near), f'foot modern stick {press} for {t} s turns {got[0]:+.1f} degrees at {fps} and {base[0]:+.1f} at 60, '
                             f'in its first half second {got[2]:+.1f} and {base[2]:+.1f}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for part in (*PARTS, 'foot'):
        ap.add_argument('--' + part, metavar='REC:FRAME[:RATE]')
    ap.add_argument('--exe', default=os.path.join('build', 'sfassault.exe'), help='for --foot')
    ap.add_argument('--jobs', type=int, default=3, help='for --foot')
    ap.add_argument('--only', default='60,120,off,gyro', help='which runs, of 60,120,off,gyro')
    a = ap.parse_args()
    only = a.only.split(',')
    os.makedirs(WORK, exist_ok=True)
    open(os.path.join(WORK, 'settings.txt'), 'w').close()
    failed = ran = 0

    def check(ok, what):
        nonlocal failed
        failed += not ok
        print(('PASS  ' if ok else 'FAIL  ') + what, flush=True)

    def moved(rows, base, change, a, b):
        return total(rows, change, a, b) - (total(base, change, a, b) if base else 0)

    for part, (dx, dy, unit, usual, group, mode, left, right) in PARTS.items():
        spec = getattr(a, part)
        if not spec:
            continue
        ran += 1
        rec, cut, native = place(spec, usual)
        route = os.path.join(WORK, 'route-' + part)
        shutil.rmtree(route, ignore_errors=True)
        cut_route.cut(rec, route, cut)
        per, base, first = {}, None, None
        for kind in sorted(only, key=lambda k: k != 'off'):
            fps = 120 if kind == '120' else 60
            options = {'off': [], 'gyro': [f'{group}.mouse=on', f'{group}.gyro_stick=on']}.get(kind, [f'{group}.mouse=on'])
            text, rows, start = run(f'{part}-{kind}', route, cut, fps, native, options, COUNTS // fps, (30, 30) if kind == 'gyro' else None)
            check(re.findall(r'player 1: ([^,]*),', text)[-1:] == [mode], f'{part} {kind}: player 1 is in the {mode}')
            first = first or start
            check(start and start == first, f'{part} {kind}: starts from the same state as the first run')
            polls = [(float(x), float(y), int(u), int(v)) for x, y, u, v in
                     re.findall(r'\[aim\].*mouse (\S+) (\S+), stick ([+-]\d+) ([+-]\d+)', text)]
            if kind == 'off':
                check(not polls, f'{part} off: the mouse gives nothing')
                base = rows
                continue
            if kind == 'gyro':
                x, y = moved(rows, base, dx, PUSH_X, PUSH_Y), moved(rows, base, dy, PUSH_X, PUSH_Y)
                check(abs(x) > 1 and abs(y) > 1, f'{part} gyro: right and up moved it {x:.1f} {unit[0]} and {y:.1f} {unit[1]}')
                check(all(p[2] >= 0 and p[3] >= 0 for p in polls) and any(p[2] for p in polls) and any(p[3] for p in polls),
                      f'{part} gyro: the stick goes right and up')
                held = [int(b, 16) for b in re.findall(r'\[aim\].*buttons (\w+)', text)]
                check(any(b & left for b in held) and any(b & right for b in held), f'{part} gyro: both mouse buttons press the game\'s')
                if '60' in per:  # 0.15 s of full stick, as 125 counts give
                    print(f'      as {x / per["60"][0]:.0f} and {abs(y / per["60"][1]):.0f} counts would (125 expected)', flush=True)
                continue
            nx, ny = sum(p[0] for p in polls), sum(p[1] for p in polls)
            check(nx > 0 and ny > 0, f'{part} {kind}: {nx:.0f} counts right and {ny:.0f} back arrived')
            check(any(p[0] and p[2] > 0 for p in polls), f'{part} {kind}: counts reach the stick in the poll that brings them')
            x, y = moved(rows, base, dx, PUSH_X, PUSH_Y), moved(rows, base, dy, PUSH_Y, END)
            per[kind] = (x / max(nx, 1), y / max(ny, 1))
            check(abs(x) > 2 and abs(y) > 2, f'{part} {kind}: right moved it {x:.1f} {unit[0]}, back {y:.1f} {unit[1]} '
                                             f'({per[kind][0]:.4f} and {per[kind][1]:.4f} a count)')
        if '60' in per and '120' in per:
            for axis, u, v in zip(('left and right', 'up and down'), per['60'], per['120']):
                check(u and abs(v / u - 1) <= TOLERANCE, f'{part}: {axis}, 120 gives {v / u if u else 0:.2f} times what 60 gives')
    if a.foot and 'gyro' in only:
        ran += 1
        exe = os.path.join(ROOT, a.exe)
        if a.foot == 'versus':
            import test_mouse_aim
            os.makedirs(test_mouse_aim.WORK, exist_ok=True)
            a.foot = test_mouse_aim.versus(exe)
        rec, cut, native = place(a.foot, 30)
        route = os.path.join(WORK, 'route-foot')
        shutil.rmtree(route, ignore_errors=True)
        cut_route.cut(rec, route, cut)
        foot(exe, route, cut, native, a.jobs, check)
    if not ran:
        ap.error('give --rails, --range, --tank or --foot')
    print(f'{failed} failed' if failed else 'all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
