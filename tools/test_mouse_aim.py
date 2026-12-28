"""Test: the mouse aims on foot and in the Landmaster with every controller setting (issue #297).

    python tools/test_mouse_aim.py --foot versus --tank REC:FRAME
    python tools/test_mouse_aim.py --foot versus --only single-60,dual-60

REC is a recording (its folder) and FRAME a submitted frame at which player 1 is on foot (--foot) or
drives the Landmaster (--tank), with room to turn. For --foot, "versus" makes the recording first: a
versus match on Katina Outpost, with the script of tools/netplay-scripts/vs-katina.txt. The test cuts
the recording there (tools/cut_route.py), replays it hidden, silent and unpaced, and plays on with scripted mouse movement:
right, then forward, then back, each for half a second. SFASSAULT_TEST_CONTROLS gives player 1's
profile the controller setting and the Invert Y of the run. The test reads what the pilot or the
Landmaster did from the game's memory (SFASSAULT_FRAMELOG_PEEK) and the counts from SFASSAULT_AIMLOG.

The runs, for each of --foot and --tank:
  <setting>-<fps>          single, rrun or dual at 60 or 120: right turns to the right, forward looks up,
                           back looks down, and each count turns as far as with dual-60, within 20%
  <setting>-<fps>-turned   the same with Invert mouse up and down on: forward looks down, back up
  no-<setting>             the profile's Invert Y at NO: the mouse is the same
  flip-<setting>           Controls > Aiming > Flip on: the mouse is the same
  off-<setting>            Mouse aiming off: nothing moves, and the game keeps the profile's setting
On foot also:
  modern, modern-turned    Aiming = Modern
  free                     Camera = Free and Aim = Free, with Single Stick
  toggle                   in a match that is live from the start, Mouse aiming goes off and on again: the
                           profile's setting comes back and goes, and a replay of the match is the same
--board REC:FRAME:RATE is a frame at which player 1 stands at a Landmaster with nothing pressed: the
pilot gets in (Z) with Mouse aiming on for both, and the mouse must aim the Landmaster.

Runs --jobs games at the same time (3), and waits while 4 or more heavy processes (sfassault, ninja)
run. Results and logs stay in build/test-mouse-aim (ignored by git: they come from the game).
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
WORK = os.path.join(ROOT, 'build', 'test-mouse-aim')
TB = 40500000.0
RIGHT, UP, DOWN, PUSH, END = 0.7, 1.9, 3.1, 0.5, 4.3  # seconds after the cut
VERSUS = 6200  # the frame to cut the versus match at: its round has begun
COUNTS = 240  # a second, if there were one poll a frame
TOLERANCE = 0.20
SETTINGS = {'single': 0, 'rrun': 1, 'dual': 2}
GROUP = {'foot': 'controls.onfoot', 'tank': 'controls.landmaster', 'board': 'controls.landmaster'}
MODE = {'foot': 'on foot', 'tank': 'Landmaster', 'board': 'Landmaster'}
START = threading.Lock()  # one start at a time, so that each start counts the ones before it


def cases(part):
    """name: (setting, fps, invert, mouse up/down turned, options)"""
    group, out = GROUP[part], {}
    keep = ['controls.onfoot.camera=original'] if part != 'tank' else []  # the recording's own would stay
    on = keep + [f'{group}.mouse=on']
    turn = on + [f'{group}.mouse_invert_y=on']
    for s in SETTINGS:
        for fps in (60, 120):
            out[f'{s}-{fps}'] = (s, fps, 0, 0, on)
            out[f'{s}-{fps}-turned'] = (s, fps, 0, 1, turn)
        out[f'no-{s}'] = (s, 60, 1, 0, on)
        out[f'flip-{s}'] = (s, 60, 0, 0, on + [f'{group}.flip_y=on'])
        out[f'off-{s}'] = (s, 60, 0, None, keep)
    if part == 'foot':
        modern = ['controls.onfoot.scheme=modern']
        free = modern + ['controls.onfoot.camera=free', 'controls.onfoot.aim=free']
        for fps in (60, 120):
            out[f'modern-{fps}'] = ('single', fps, 0, 0, on + modern)
            out[f'free-{fps}'] = ('single', fps, 0, 0, on + free)
        out['modern-turned'] = ('single', 60, 0, 1, turn + modern)
    if part == 'board':
        return {s: (s, 60, 0, 0, keep + ['controls.onfoot.mouse=on', 'controls.landmaster.mouse=on']) for s in SETTINGS}
    return out


def play(args, home, env, err):
    """Runs the game in the folder `home` when there is room, with its log in `err`: its exit code."""
    with open(err, 'w') as e:
        with START:
            while busy():
                time.sleep(3)
            p = subprocess.Popen(args, cwd=home, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=e,
                                 creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW)
            time.sleep(1)
        try:
            return p.wait(timeout=900)
        except subprocess.TimeoutExpired:
            p.kill()  # only the process started here
            return 'timeout'


def run(exe, name, route, cut, native, case):
    """Replays `route` to the frame `cut` and plays on as `case` says. Returns the game's log, and for each
    frame its number, its time since the cut, and the memory of the pilot and of the vehicle."""
    setting, fps, invert, _, options = case
    n = int(fps * PUSH)
    c = COUNTS // fps
    late = 1.5 if name.startswith('board') else 0  # seconds to get in first
    end = cut + int(fps * (END + late))
    at = [cut + int(fps * (t + late)) for t in (RIGHT, UP, DOWN)]
    log, err = os.path.join(WORK, name + '.log'), os.path.join(WORK, name + '.err')
    own = os.path.join(WORK, name + '.run')  # a folder of its own: the replay writes its memory card there
    shutil.rmtree(own, ignore_errors=True)
    shutil.copytree(route, os.path.join(own, 'route'))
    open(os.path.join(own, 'settings.txt'), 'w').close()
    script = f'{at[0]}:MX{c}:{n},{at[1]}:MY-{c}:{n},{at[2]}:MY{c}:{n}'
    if late:
        script = f'{cut + 5}:Z:{fps // 5},' + script
    test = f'{SETTINGS[setting]},{invert},{cut + 1}'
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_INPUT=script, GCN_EXIT_AT_FRAME=str(end), SFASSAULT_AIMLOG='1', SFASSAULT_MODELOG='1',
               SFASSAULT_TEST_CONTROLS=test, SFASSAULT_FRAMELOG=log,
               SFASSAULT_FRAMELOG_PEEK='*802A2B60+100:280,**802A2B60+100:300',
               SFASSAULT_FPS_MULT=str(fps // native), SFASSAULT_FPS_MULT_FROM=str(cut + 1))
    args = [exe, '--hidden', '--fast', '--no-input-log', '--scale=1', '--replay=route', '--settings=settings.txt',
            '--set=graphics.frame_rate=120'] + [f'--set={o}' for o in options]
    code = play(args, own, env, err)
    shutil.rmtree(own, ignore_errors=True)
    text = open(err, errors='replace').read()
    if 'GCN_EXIT_AT_FRAME: stopping' not in text:
        raise RuntimeError(f'the run did not reach its end (exit {code}): see {err}')
    rows = []
    for line in open(log):
        cells = line.split('|')
        f, t = cells[0].split()[:2]
        if int(f) >= cut:
            rows.append((int(f), int(t) / TB, [int(x, 16) for x in cells[1].split()], [int(x, 16) for x in cells[2].split()]))
    t0 = rows[0][1] + late
    return text, [(f, t - t0, p, v) for f, t, p, v in rows]


def versus(exe, name='versus', more='', options=(), extra=None):
    """Plays a versus match live (player 1 on foot with Dual Stick) and returns its recording as REC:FRAME."""
    home = os.path.join(WORK, name)
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(home)
    open(os.path.join(home, 'settings.txt'), 'w').close()
    lines = open(os.path.join(ROOT, 'tools', 'netplay-scripts', 'vs-katina.txt')).read().splitlines()
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_EXIT_AT_FRAME=str(VERSUS), SFASSAULT_MODELOG='1', **(extra or {}))
    env['GCN_INPUT'] = ','.join(x.split(':', 1)[1].strip() for x in lines if x[:5] in ('host:', 'join:')) + more
    for v in ('SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED', 'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED'):
        env[v] = '0'  # a controller of this PC must not play
    args = [exe, '--hidden', '--fast', '--scale=1', '--settings=settings.txt', '--set=graphics.frame_rate=60']
    play(args + [f'--set={o}' for o in options], home, env, os.path.join(home, 'err.txt'))
    found = [d for d, _, files in os.walk(home) if 'inputs.txt' in files]
    if len(found) != 1:
        raise RuntimeError(f'the versus match left no recording: see {home}')
    return f'{found[0]}:{VERSUS}'


def toggle(exe):
    """A live match in which Mouse aiming goes off and on again, and its replay: the controller settings
    that player 1 had on foot, how many frames the replay has the same, and how many there are."""
    log = {'SFASSAULT_FRAMELOG': 'log', 'SFASSAULT_FRAMELOG_PEEK': '*802A2B60+100:280'}
    rec, _, _ = place(versus(exe, 'toggle', ',5850:MX8:20,5900:MX8:20,6000:MX8:20,6100:MY-8:20', ['controls.onfoot.mouse=on'],
                             dict(log, SFASSAULT_TEST_CONTROLS='0,0,5700,5890,5960')), 30)
    home, again = os.path.join(WORK, 'toggle'), os.path.join(WORK, 'toggle-again')
    shutil.rmtree(again, ignore_errors=True)
    shutil.copytree(rec, os.path.join(again, 'route'))
    open(os.path.join(again, 'settings.txt'), 'w').close()
    play([exe, '--hidden', '--fast', '--no-input-log', '--scale=1', '--replay=route', '--settings=settings.txt'], again,
         dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_EXIT_AT_FRAME=str(VERSUS), SFASSAULT_TEST_CONTROLS='0,0,5700', **log),
         os.path.join(again, 'err.txt'))
    text = open(os.path.join(home, 'err.txt'), errors='replace').read()
    # The frame's number and the pilot's memory. The times in a line go by the PC's clock.
    one, two = ([(x.split()[0], x.split('|')[1]) for x in open(os.path.join(d, 'log'))] for d in (home, again))
    seen = [x for x in re.findall(r'player 1: on foot, ([^(]*) \(', text)]
    return seen, sum(x == y for x, y in zip(one, two)), max(len(one), len(two)), len(set(m for _, m in one))


def signed(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def number(v):
    return struct.unpack('>f', struct.pack('>I', v))[0]


def measure(part, text, rows, cut, fps):
    """(turned right, looked up while forward, looked up while back) in degrees, and the counts of each."""
    import math

    def yaw(r):  # to the right positive
        return -signed(r[2][(0x1E0 - 0x100) // 4], 16) if part == 'foot' else -signed(r[3][0x94 // 4], 16)

    def pitch(r):  # up positive
        if part == 'foot':
            return math.degrees(math.asin(max(-1.0, min(1.0, number(r[2][(0x370 - 0x100) // 4])))))
        return signed(r[3][0x2E4 // 4], 32) * 360 / 65536

    def pick(a, b):
        return [r for r in rows if a <= r[1] < b]
    right = pick(RIGHT, UP)
    turned = sum(signed(yaw(b) - yaw(a), 16) for a, b in zip(right, right[1:])) * 360 / 65536
    up, down = pick(UP, DOWN), pick(DOWN, END + 1)
    moves = [(int(f), float(x), float(y)) for f, x, y in re.findall(r'\[aim\] frame (\d+) port 1 [^:]*: mouse (\S+) (\S+),', text)]
    n = (sum(x for f, x, y in moves), -sum(y for f, x, y in moves if y < 0), sum(y for f, x, y in moves if y > 0))
    return (turned, pitch(up[-1]) - pitch(up[0]), pitch(down[-1]) - pitch(down[0])), n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--foot', metavar='REC:FRAME[:RATE]')
    ap.add_argument('--tank', metavar='REC:FRAME[:RATE]')
    ap.add_argument('--board', metavar='REC:FRAME[:RATE]')
    ap.add_argument('--only', help='which runs, by name, with commas (all)')
    ap.add_argument('--exe', default=os.path.join('build', 'sfassault.exe'))
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--set', action='append', default=[], metavar='KEY=VALUE', help='one more setting for every run')
    ap.add_argument('--measure', action='store_true', help='print the numbers and check nothing (an old build)')
    a = ap.parse_args()
    if not a.foot and not a.tank and not a.board:
        ap.error('give --foot, --tank or --board')
    os.makedirs(WORK, exist_ok=True)
    failed, jobs = 0, []

    def check(ok, what):
        nonlocal failed
        failed += not ok
        print(('PASS  ' if ok else 'FAIL  ') + what, flush=True)

    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for part in GROUP:
            if not getattr(a, part):
                continue
            spec = getattr(a, part)
            rec, cut, native = place(versus(os.path.join(ROOT, a.exe)) if spec == 'versus' else spec, 30)
            route = os.path.join(WORK, 'route-' + part)
            shutil.rmtree(route, ignore_errors=True)
            cut_route.cut(rec, route, cut)
            for name, case in cases(part).items():
                if a.only and name not in a.only.split(','):
                    continue
                case = (*case[:4], case[4] + a.set)
                jobs.append((part, name, case, cut, pool.submit(run, os.path.join(ROOT, a.exe), f'{part}-{name}', route, cut, native, case)))
        if a.foot and not a.measure and (not a.only or 'toggle' in a.only.split(',')):
            seen, same, count, kinds = toggle(os.path.join(ROOT, a.exe))
            check(seen[-4:] == ['Single Stick', 'Dual Stick', 'Single Stick', 'Dual Stick'], f'toggle: player 1 has {", ".join(seen)}')
            check(same == count and kinds > 100, f'toggle: the replay of the match is the same in {same} of {count} frames')
        per = {}
        for part, name, case, cut, job in jobs:
            what = f'{part} {name}'
            try:
                text, rows = job.result()
            except RuntimeError as e:
                check(False, f'{what}: {e}')
                continue
            setting, fps, _, turned, _ = case
            (x, up, down), n = measure(part, text, rows, cut, fps)
            line = f'{what}: right {x:+.1f}, forward {up:+.1f}, back {down:+.1f} degrees ({n[0]:.0f}, {n[1]:.0f}, {n[2]:.0f} counts)'
            if a.measure:
                print(line, flush=True)
                continue
            shown = re.findall(r'game fps \d+ \(shown (\d+)\)', text)[-1:]
            state = re.findall(r'player 1: ([^(]*) \(', text)[-1:]
            if turned is None:
                own = {'single': 'Single Stick', 'rrun': 'R Button Run', 'dual': 'Dual Stick'}[setting]
                check(abs(x) < 1 and abs(up) < 1 and abs(down) < 1 and state == [f'{MODE[part]}, {own}'], f'{line}, {state}')
                continue
            sign = -1 if turned else 1
            check(x > 5 and up * sign > 3 and down * sign < -3 and shown == [str(fps)] and state == [f'{MODE[part]}, Dual Stick'],
                  f'{line} at {shown[0] if shown else "?"}, {state}')
            per[part, name] = [abs(v) / max(c, 1) for v, c in zip((x, up, down), n)]
        for (part, name), v in per.items():
            base = per.get((part, 'free-60' if name.startswith('free') else 'dual-60'))
            if base and v is not base:
                ratio = [p / max(q, 1e-9) for p, q in zip(v, base)]
                check(all(abs(r - 1) <= TOLERANCE for r in ratio[:2]),
                      f'{part} {name}: a count turns {ratio[0]:.2f} and looks up {ratio[1]:.2f} times what it does with Dual Stick at 60')
    print(f'{failed} failed' if failed else 'done' if a.measure else 'all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
