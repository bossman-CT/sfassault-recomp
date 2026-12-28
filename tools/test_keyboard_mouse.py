"""Test: Controls > Presets > Keyboard and mouse (issue #297, src/keyboard_mouse.cpp).

    python tools/test_keyboard_mouse.py
    python tools/test_keyboard_mouse.py --exe build/other.exe

Plays live, hidden, silent and unpaced, each run in a folder of its own, with scripted keys (GCN_INPUT's
K<key>) and mouse movement. It needs the disc image, as every run of the game does. Runs:

  keys     The preset (SFASSAULT_PRESET=keyboard), then each of its keys, one after the other, at the title
           screens: the pad that the game reads must have that key's control, and nothing else.
  own      The preset, then the port's own keys in a second start on the same files: the old keys work and the
           new ones do nothing. The mouse options are off again.
  default  No preset: the port's own keys, as before. There is no controls.txt afterwards.
  change   The preset, and in a second start a changed line in controls.txt's menu block, as Controls > Remap
           writes it: the new key works, and the preset's key for that control does nothing.
  play     The preset on Single Stick, with Frame rate at 60 (30 on foot) and 120: the keys alone take the menus to a versus match on
           foot. There W moves the pilot, the mouse turns the aim right and forward looks up, and its left
           button shoots.

Results and logs stay in build/test-keyboard-mouse (ignored by git: they come from the game).
"""
import argparse
import concurrent.futures
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_vehicle_mouse import busy  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(ROOT, 'build', 'test-keyboard-mouse')
START = threading.Lock()

A, B, X, Y, START_, Z, L, R = 0x100, 0x200, 0x400, 0x800, 0x1000, 0x10, 0x40, 0x20
REST = (0, 128, 128, 128, 128, 0, 0)


def pad(buttons=0, sx=0, sy=0, cx=0, cy=0, l=0, r=0):
    return (buttons, 128 + sx, 128 + sy, 128 + cx, 128 + cy, l, r)


PRESET = {'W': pad(sy=100), 'A': pad(sx=-100), 'S': pad(sy=-100), 'D': pad(sx=100), 'Space': pad(Y),
          'Left Ctrl': pad(L, l=255), 'Q': pad(R, r=255), 'E': pad(A), 'C': pad(B), 'Left Shift': pad(X), 'F': pad(Z),
          'Up': pad(cy=100), 'Down': pad(cy=-100), 'Left': pad(cx=-100), 'Right': pad(cx=100), 'Return': pad(START_)}
OWN = {'X': pad(A), 'Z': pad(B), 'C': pad(X), 'S': pad(Y), 'D': pad(Z), 'Q': pad(L, l=255), 'W': pad(R, r=255),
       'Up': pad(sy=100), 'Down': pad(sy=-100), 'Left': pad(sx=-100), 'Right': pad(sx=100), 'Return': pad(START_),
       'E': REST, 'F': REST, 'A': REST, 'Space': REST, 'Left Shift': REST, 'Left Ctrl': REST}
FIRST, STEP = 100, 20  # the frames at which the keys go down
SAVED = 4000  # frames after a press of a preset: settings.txt is written two seconds later, by the PC's clock


def play(exe, home, end, script, env=None, options=()):
    """Runs the game live in the folder `home`: its log and its input log."""
    os.makedirs(home, exist_ok=True)
    settings = os.path.join(home, 'settings.txt')
    if not os.path.exists(settings):
        open(settings, 'w').close()
    shutil.rmtree(os.path.join(home, 'inputs'), ignore_errors=True)
    e = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_INPUT=script, GCN_EXIT_AT_FRAME=str(end), **(env or {}))
    for v in ('SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED', 'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED'):
        e[v] = '0'  # a controller of this PC must not play
    args = [exe, '--hidden', '--fast', '--scale=1', '--settings=settings.txt', '--input-log=inputs'] + [f'--set={o}' for o in options]
    with open(os.path.join(home, 'err.txt'), 'w') as err:
        with START:
            while busy():
                time.sleep(2)
            p = subprocess.Popen(args, cwd=home, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=err,
                                 creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW)
            time.sleep(1)
        try:
            p.wait(timeout=300)
        except subprocess.TimeoutExpired:
            p.kill()  # only the process started here
    text = open(os.path.join(home, 'err.txt'), errors='replace').read()
    if 'GCN_EXIT_AT_FRAME: stopping' not in text:
        raise RuntimeError(f'the run did not reach its end: see {home}')
    # buttons, stick_x, stick_y, cstick_x, cstick_y, trig_l, trig_r
    pads = []
    for line in open(os.path.join(home, 'inputs', 'inputs.txt')):
        c = line.split()
        if len(c) == 12 and c[0].isdigit() and c[2] == '0':
            pads.append((int(c[1]), tuple(int(v, 16) for v in c[4:11])))
    return text, pads


def keys_script(want):
    return ','.join(f'{FIRST + STEP * i}:K{k}:8' for i, k in enumerate(want)), FIRST + STEP * (len(want) + 1)


def wrong(pads, want):
    """The keys of `want` that gave the game another pad than theirs."""
    bad = []
    for i, (key, expect) in enumerate(want.items()):
        at = FIRST + STEP * i
        got = {p for f, p in pads if at <= f < at + STEP} - {REST}
        if got != ({expect} - {REST}):
            bad.append(f'{key}: {sorted(got)} not {expect}')
    return bad


def mouse_options(home):
    text = open(os.path.join(home, 'settings.txt')).read()
    return [m for m in ('onfoot', 'landmaster', 'arwing') if re.search(rf'controls\.{m}\.mouse = on', text)]


def block(home):
    path = os.path.join(home, 'controls.txt')
    return open(path).read() if os.path.exists(path) else ''


def keys(exe):
    home, bad = os.path.join(WORK, 'keys'), []
    s, end = keys_script(PRESET)
    _, pads = play(exe, home, end + SAVED, s, {'SFASSAULT_PRESET': 'keyboard'})
    bad += wrong(pads, PRESET)
    if len(mouse_options(home)) != 3:
        bad.append(f'the mouse is on for {mouse_options(home)} only')
    return bad, f'{len(PRESET)} keys, and the mouse on in {", ".join(mouse_options(home))}'


def own(exe):
    home = os.path.join(WORK, 'own')
    play(exe, home, SAVED, '', {'SFASSAULT_PRESET': 'keyboard'})
    if len(mouse_options(home)) != 3 or 'key Space' not in block(home):
        return ['the preset did not save the keys and the mouse'], ''
    s, end = keys_script(OWN)
    _, pads = play(exe, home, end + SAVED, s, {'SFASSAULT_PRESET': 'own_keys'})
    bad = wrong(pads, OWN)
    if mouse_options(home) or 'key' in block(home):
        bad.append(f'still there: the mouse in {mouse_options(home)}, lines in controls.txt: {"key" in block(home)}')
    return bad, f'{len(OWN)} keys, and the mouse off'


def default(exe):
    home = os.path.join(WORK, 'default')
    s, end = keys_script(OWN)
    _, pads = play(exe, home, end, s)
    bad = wrong(pads, OWN)
    if block(home):
        bad.append('there is a controls.txt')
    return bad, f'{len(OWN)} keys, and no controls.txt'


def change(exe):
    home = os.path.join(WORK, 'change')
    play(exe, home, 200, '', {'SFASSAULT_PRESET': 'keyboard'})
    text = block(home)
    if text.count('key Space') != 1:
        return ['no line with key Space in controls.txt'], ''
    with open(os.path.join(home, 'controls.txt'), 'w') as f:
        f.write(text.replace('key Space', 'key R'))
    want = dict(PRESET, R=pad(Y), Space=REST)
    s, end = keys_script(want)
    _, pads = play(exe, home, end, s)
    return wrong(pads, want), 'R in place of Space, and the other keys as they were'


def in_play(exe, fps):
    home = os.path.join(WORK, f'play-{fps}')
    names = {'A': 'KE', 'B': 'KC', 'START': 'KReturn', 'SD': 'KS', 'SR': 'KD'}
    lines = open(os.path.join(ROOT, 'tools', 'netplay-scripts', 'vs-katina.txt')).read().splitlines()
    host = next(x for x in lines if x.startswith('host:')).split(':', 1)[1].strip()
    join = next(x for x in lines if x.startswith('join:')).split(':', 1)[1].strip()
    times = fps // 60  # the menus run at the frame rate too
    steps = []
    for part in host.split(','):
        at, what, n = part.split(':')
        if what == 'SR':
            continue  # the press that takes the profile to Dual Stick: here it stays Single Stick
        steps.append(f'{int(at) * times}:{names[what]}:{int(n) * times}')
    for part in join.split(','):
        at, what, n = part.split(':')
        steps.append(f'2/{int(at[2:]) * times}:{what}:{int(n) * times}')
    # The round starts near frame 6100 (12650 at 120): the pilot takes no input before that.
    t = [f * times for f in (6400, 6500, 6560, 6620, 6680)]
    steps += [f'{t[0]}:KW:{60 * times}', f'{t[1]}:MX8:{30}', f'{t[2]}:MY-8:{30}', f'{t[3]}:MBL:{20 * times}']
    text, pads = play(exe, home, t[4], ','.join(steps),
                      {'SFASSAULT_PRESET': 'keyboard', 'SFASSAULT_MODELOG': '1', 'SFASSAULT_FRAMELOG': 'log',
                       'SFASSAULT_FRAMELOG_PEEK': '*802A2B60+70:12,*802A2B60+100:280'}, [f'graphics.frame_rate={fps}'])
    rows = {}
    for line in open(os.path.join(home, 'log')):
        c = line.split('|')
        rows[int(c[0].split()[0])] = [[int(v, 16) for v in x.split()] for x in c[1:3]]

    def number(v):
        return struct.unpack('>f', struct.pack('>I', v))[0]

    def place(f):
        return [number(v) for v in rows[f][0]]

    def yaw(f):
        v = rows[f][1][(0x1E0 - 0x100) // 4] & 0xFFFF
        return -(v - 65536 if v > 32767 else v) * 360 / 65536

    def pitch(f):
        return math.degrees(math.asin(max(-1.0, min(1.0, number(rows[f][1][(0x370 - 0x100) // 4])))))
    walked = math.dist(place(t[0]), place(t[1] - 1))
    turned = (yaw(t[2] - 1) - yaw(t[1]) + 180) % 360 - 180
    looked = pitch(t[3] - 1) - pitch(t[2])
    shot = any(t[3] <= f < t[4] and p[0] & R and p[6] == 255 for f, p in pads)
    bad = []
    if not re.search(r'player 1: on foot, Dual Stick', text):
        bad.append('player 1 is not on foot as Dual Stick')
    if walked < 5:
        bad.append(f'W moved the pilot {walked:.1f}')
    if turned < 3:
        bad.append(f'the mouse to the right turned the aim {turned:.1f} degrees')
    if looked < 3:
        bad.append(f'the mouse forward moved the aim up {looked:.1f} degrees')
    if not shot:
        bad.append('the left button did not give R')
    return bad, f'W walks {walked:.1f} units, the mouse turns {turned:+.1f} and looks up {looked:+.1f} degrees, left button shoots'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', default=os.path.join(ROOT, 'build', 'sfassault.exe'))
    ap.add_argument('--only', help='which runs, by name, with commas (all)')
    a = ap.parse_args()
    exe = os.path.abspath(a.exe)
    runs = {'keys': lambda: keys(exe), 'own': lambda: own(exe), 'default': lambda: default(exe), 'change': lambda: change(exe),
            'play-60': lambda: in_play(exe, 60), 'play-120': lambda: in_play(exe, 120)}
    if a.only:
        runs = {k: v for k, v in runs.items() if k in a.only.split(',')}
    failed = False
    for name in runs:
        shutil.rmtree(os.path.join(WORK, name), ignore_errors=True)
    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        for name, job in [(n, pool.submit(f)) for n, f in runs.items()]:
            try:
                bad, said = job.result()
            except (RuntimeError, OSError, KeyError) as e:
                bad, said = [str(e)], ''
            failed |= bool(bad)
            print(f'{"FAIL" if bad else "PASS"}  {name}: {"; ".join(bad) or said}', flush=True)
    print('some failed' if failed else 'all passed')
    return failed


if __name__ == '__main__':
    sys.exit(main())
