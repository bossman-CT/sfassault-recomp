"""Test: in an online match each player keeps their own controls, and both games stay the same (issue #303).

    python tools/test_online_controls.py
    python tools/test_online_controls.py --only foot-modern-original-60,arwing-120 --exe build/base/sfassault.exe

Each run is a match of two instances on this PC over 127.0.0.1 (tools/netplay.ps1), hidden, silent and unpaced.
The two sides have different settings. The players act one after the other, so what a player does comes
from that player's pad. The test reads both players' pilots and vehicles from the game's memory
(SFASSAULT_FRAMELOG_PEEK) on both sides.

The runs, each with the frame rate set to 60 (a versus match runs at 30 then, as in the original) and to 120:
  foot-<host>-<joiner>  modern (Controls > Presets > Modern) or original (the Original preset). Both press the same
                        controls. A Modern player turns with the right stick, walks sideways with the left one and
                        jumps with A. An Original player turns with the left stick and jumps with Y.
  foot-aim              the host is Modern with the gyro, the joiner Original with the mouse: each turns by the angle
                        that their own setting gives, and the joiner plays as Dual Stick only while the mouse is on
  foot-aim-swapped      the same with the sides changed
  arwing                the host has Two bank buttons, Tighter bank turns and the mouse, the joiner the game's own buttons,
                        no tighter turns and the gyro. The host's tighter turns count for both
  arwing-swapped        the same with the sides changed: neither has tighter turns
  tank-<side>-<preset>  the host or the joiner drives a Landmaster with the Modern or the Original preset (Modern: the right
                        stick turns it and A hovers; Original: the left stick, and Y), and the other player, on foot, has the
                        other preset. The Modern host has the gyro, the Modern joiner the mouse
  tank-join-mouse       a joiner with the Original preset and the mouse: Dual Stick, with the game's own buttons

Every run also checks that both sides are in sync (state hashes, input logs, the memory of both players at each
frame), and --lossy adds 10 % loss and lag. --replay plays the host's input log again and compares the players' memory.
Runs one match at a time, and waits while 4 or more heavy processes (sfassault, ninja) run. Results stay in
build/netplay (ignored by git: they come from the game).
"""
import argparse
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_vehicle_mouse import busy  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PEEK = '*802A2B60:3A0,*802A2BA8:3A0,**802A2B60+100:3A0,**802A2BA8+100:3A0'  # the two pilots, then their vehicles


def signed(v, bits=16):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def number(m, off):
    return struct.unpack('>f', struct.pack('>I', m[off // 4]))[0]


def byte(m, off):
    return m[off // 4] >> (24 - 8 * (off % 4)) & 0xFF


WAIT = {30: 6.5, 120: 14.5}  # seconds from the start of play in netplay.ps1 until the match lets the players move


class Match:
    """One match: `sides` is (settings, variables, presses) for the host and the joiner. A press is (second, keys, seconds)."""

    def __init__(self, name, stage, fps, seconds, sides, exe, lossy, setup=0.0):
        # A versus match runs at 30 frames a second with the 60 setting, as the game does, and at 120 with 120.
        times, self.setting, fps = fps // 60, fps, 30 if fps == 60 else fps
        self.name, self.fps, self.setup = name, fps, WAIT[fps] + setup
        self.out = os.path.join(ROOT, 'build', 'netplay', name)
        shutil.rmtree(self.out, ignore_errors=True)
        args = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', os.path.join(ROOT, 'tools', 'netplay.ps1'),
                '-Stage', stage, '-Fps', str(self.setting), '-PlayFrames', str(int(self.at(seconds) / times)), '-Tag', name, '-JoinPad', '1',
                '-Fast', '-Exe', exe, '-Delay', '4' if lossy else '3']
        if lossy:
            args += ['-Drop', '10', '-Lag', '10', '-Jitter', '10']
        for side, (options, extra, presses) in zip(('Host', 'Join'), sides):
            env = {'SFASSAULT_FRAMELOG': os.path.join(self.out, side.lower() + '-frames.txt'), 'SFASSAULT_FRAMELOG_PEEK': PEEK,
                   'SFASSAULT_MODELOG': '1', 'SFASSAULT_AIMLOG': '1', **{k: self.fill(v) for k, v in extra.items()}}
            args += [f'-{side}Env', ';'.join(f'{k}={v}' for k, v in env.items())]
            if options:
                args += [f'-{side}Set', ';'.join(options)]
            args += [f'-{side}Play', ','.join(f'{self.at(t)}:{keys}:{max(1, round(n * fps))}' for t, keys, n in presses) or '0:MX0:1']
        while busy():
            time.sleep(5)
        done = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        self.said = done.stdout + done.stderr
        with open(os.path.join(self.out, 'said.txt'), 'w') as f:
            f.write(self.said)
        self.synced = done.returncode == 0 and 'RESULT: in sync' in self.said
        begin = re.search(r'play starts at frame (\d+)', self.said)
        self.start = int(begin.group(1)) if begin else 0
        self.text = [self.read(s + '-stderr.txt') for s in ('host', 'join')]
        self.logs = [self.rows(s + '-frames.txt') for s in ('host', 'join')]

    def at(self, t):
        return int((t + self.setup) * self.fps)

    def fill(self, value):
        """{@t} in a variable is the frame at t seconds of the test, and {+t} a number of frames."""
        value = re.sub(r'\{@(-?[\d.]+)\}', lambda m: '{%d}' % self.at(float(m.group(1))), value)
        return re.sub(r'\{\+([\d.]+)\}', lambda m: str(round(float(m.group(1)) * self.fps)), value)

    def read(self, name):
        try:
            return open(os.path.join(self.out, name), errors='replace').read()
        except OSError:
            return ''

    def rows(self, name):
        """frame: the memory of the two pilots and the two vehicles."""
        out = {}
        for line in self.read(name).splitlines():
            head, *mem = line.split('|')
            if len(mem) == 4 and int(head.split()[0]) >= self.start:
                out[int(head.split()[0])] = mem
        return out

    def between(self, a, b):
        first = self.start + self.at(a)
        return [[[int(x, 16) for x in part.split()] for part in self.logs[0][f]]
                for f in range(first, self.start + self.at(b)) if f in self.logs[0]]


def turned(rows, get):
    """Degrees, to the right positive, of an angle that is 65536 a turn to the left."""
    v = [get(r) for r in rows]
    return -sum(signed(b - a) for a, b in zip(v, v[1:])) * 360 / 65536


def foot_yaw(p):
    return lambda r: r[p][0x1E0 // 4]


def ride_yaw(p):
    return lambda r: r[2 + p][0x94 // 4]


def height(rows, p):
    return max(number(r[p], 0x74) for r in rows) - number(rows[0][p], 0x74)


def walked(rows, p):
    a, b = rows[0][p], rows[-1][p]
    return math.hypot(number(b, 0x70) - number(a, 0x70), number(b, 0x78) - number(a, 0x78))


def setting(rows, p):
    return byte(rows[-1][p], 0x136)


MODERN, ORIGINAL = {'SFASSAULT_PRESET': 'modern'}, {'SFASSAULT_PRESET': 'original'}
NAMES = {0: 'Single Stick', 1: 'R Button Run', 2: 'Dual Stick'}
STEP = 8.0       # seconds for each player's turn on foot


def foot_presses(t):
    return [(t + 0.5, 'CR', 0.6), (t + 2.0, 'SR', 0.6), (t + 3.5, 'Ga', 0.15), (t + 5.5, 'Gy', 0.15)]


def foot_checks(m, check, p, modern):
    """What player `p` did with the presses above, and that the other player did nothing."""
    who, t = f'{m.name}: player {p + 1} ({"Modern" if modern else "Original"})', STEP * p
    right, left, a, y = (m.between(t + x, t + z) for x, z in ((0.5, 1.9), (2.0, 3.4), (3.5, 5.4), (5.5, 7.5)))
    have, want = setting(right, p), 2 if modern else 0
    check(have == want == setting(y, p), f'{who} plays as {NAMES.get(have, have)}')
    turn = [turned(r, foot_yaw(p)) for r in (right, left)]
    side = walked(left, p)
    if modern:
        check(turn[0] > 20 and abs(turn[1]) < 2 and side > 3,
              f'{who}: the right stick turns ({turn[0]:.0f} degrees), the left stick walks sideways ({side:.1f} units)')
    else:
        check(abs(turn[0]) < 2 and turn[1] > 20 and side < 1,
              f'{who}: the right stick does not turn ({turn[0]:.0f} degrees), the left stick does ({turn[1]:.0f})')
    up = [height(r, p) for r in (a, y)]
    check(up[0 if modern else 1] > 2 and up[1 if modern else 0] < 0.5, f'{who}: {"A" if modern else "Y"} jumps (A {up[0]:.1f}, Y {up[1]:.1f} units up)')
    still = max(abs(turned(r, foot_yaw(1 - p))) + walked(r, 1 - p) for r in (right, left))
    check(still < 1, f'{who}: the other player does not move')


def counts(m, p, a, b):
    """The mouse's counts to the right that reached player `p`'s pad."""
    lo, hi = m.start + m.at(a), m.start + m.at(b)
    return sum(float(x) for f, x in re.findall(r'\[aim\] frame (\d+) port 1 [^:]*: mouse (\S+) \S+,', m.text[p]) if lo <= int(f) < hi)


def foot(presets):
    def go(name, fps, exe, lossy, check):
        # As a Modern player's settings.txt has it. Before #303 the host's value counted for both.
        dual = ['controls.dual_stick_default=on']
        sides = [(dual if modern else [], dict(MODERN if modern else ORIGINAL), foot_presses(STEP * p)) for p, modern in enumerate(presets)]
        m = Match(name, 'katina', fps, 2 * STEP, sides, exe, lossy)
        if m.ready(check):
            for p, modern in enumerate(presets):
                foot_checks(m, check, p, modern)
        return m
    return go


def mouse_step(fps):
    return 6 if fps == 60 else 2  # counts a poll


GYRO, GYRO_FOR = 40, 0.5  # degrees a second, seconds


def foot_aim(gyro):
    """Player `gyro` has Modern with the gyro, the other one Original with the mouse, which goes off and on again."""
    def go(name, fps, exe, lossy, check):
        sides = [None, None]
        sides[gyro] = (['controls.onfoot.gyro=on', 'controls.onfoot.gyro_sensitivity=1'],
                       dict(MODERN, SFASSAULT_GYRO_TEST=f'{GYRO},0,{{@1}},{{+{GYRO_FOR}}}'), [])
        # The setting 1 (R Button Run) of the variable must do nothing online.
        sides[1 - gyro] = (['controls.onfoot.mouse=on'], dict(SFASSAULT_TEST_CONTROLS='1,1,{@0},{@5},{@7}'),
                           [(3, f'MX{mouse_step(fps)}', 0.5), (5.5, 'SR', 0.5), (8, f'MX{mouse_step(fps)}', 0.5)])
        m = Match(name, 'katina', fps, 10, sides, exe, lossy)
        if not m.ready(check):
            return m
        q = 1 - gyro
        r = m.between(1, 2.5)
        got, want = turned(r, foot_yaw(gyro)), GYRO * GYRO_FOR
        check(abs(got / want - 1) < 0.2 and setting(r, gyro) == 2, f'{name}: player {gyro + 1}: the gyro turned {want:.0f} degrees, the aim {got:.1f}')
        check(abs(turned(r, foot_yaw(q))) < 0.5, f'{name}: player {q + 1} does not turn with it')
        for t, when in ((3, 'before'), (8, 'after')):
            r, n = m.between(t, t + 1.8), counts(m, q, t, t + 1.8)
            got = turned(r, foot_yaw(q))
            check(n > 30 and abs(got / (n * 0.08) - 1) < 0.2 and setting(r, q) == 2,
                  f'{name}: player {q + 1}: {n:.0f} counts of the mouse {when} the pause turn the aim {got:.1f} degrees ({n * 0.08:.1f} expected), as {NAMES.get(setting(r, q))}')
            check(abs(turned(r, foot_yaw(gyro))) < 0.5, f'{name}: player {gyro + 1} does not turn with it')
        r = m.between(5.5, 6.9)
        check(setting(r, q) == 0 and turned(r, foot_yaw(q)) > 20,
              f'{name}: player {q + 1} with the mouse off: {NAMES.get(setting(r, q))}, and the left stick turns ({turned(r, foot_yaw(q)):.0f} degrees)')
        return m
    return go


def ready(m, check):
    check(m.synced, f'{m.name}: both sides are in sync')
    same = sum(m.logs[1].get(f) == v for f, v in m.logs[0].items() if f in m.logs[1])
    both = len(set(m.logs[0]) & set(m.logs[1]))
    check(same == both > 100, f'{m.name}: the players are the same on both sides in {same} of {both} frames')
    shown = re.findall(r'game fps \d+ \(shown (\d+)\)', m.text[0])[-1:]
    check(shown == [str(m.fps)], f'{m.name}: the match runs at {shown} frames a second')
    return m.synced and both > 100


Match.ready = ready


FLY = 4.5   # seconds for each player's turn in the Arwing
BACK = 2.2  # before them, both turn round: the game turns a ship that leaves the area, after about 12 s straight on


def arwing(two, mouse, tight):
    """Player `two` has Two bank buttons, player `mouse` the mouse and the other one the gyro. `tight` is who has
    Tighter bank turns on. Both fly from the start of a match in Outer Sargasso."""
    def go(name, fps, exe, lossy, check):
        sides = []
        for p in 0, 1:
            t = BACK + FLY * p
            options = ['controls.arwing.buttons=' + ('two_bank_buttons' if p == two else 'original'),
                       'controls.arwing.tight_turns=' + ('on' if p == tight else 'off')]
            presses = [(t + 0.2, 'Glt+SR', 0.6), (t + 1.2, ('Grt' if p == two else 'Glt') + '+SR', 1.2)]
            extra = {'SFASSAULT_HALF_TRIGGERS': '{@0}'}
            if p == mouse:
                options.append('controls.arwing.mouse=on')
                presses.append((t + 3, f'MX{mouse_step(fps)}', 0.5))
            else:
                options.append('controls.arwing.gyro_stick=on')
                extra['SFASSAULT_GYRO_TEST'] = f'90,0,{{@{t + 3}}},{{+0.5}}'
            presses.insert(0, (0, 'SL', 2.0))
            sides.append((options, extra, presses))
        m = Match(name, 'outer-sargasso', fps, BACK + 2 * FLY, sides, exe, lossy)
        if not m.ready(check):
            return m
        for p in 0, 1:
            who, t = f'{name}: player {p + 1}', BACK + FLY * p
            bank = {number(r[2 + p], 0x13C) for r in m.between(t + 0.4, t + 0.75)}
            check(bank == {-1.0 if p == two else 1.0}, f'{who}: LT with the stick to the right banks '
                  f'{"left (Two bank buttons)" if p == two else "to the side of the stick (Original)"}: {sorted(bank)}')
            r = m.between(t + 1.6, t + 2.3)
            rate, want = turned(r, ride_yaw(p)) / ((len(r) - 1) / m.fps), 162.0 if tight == 0 else 118.8
            check(abs(rate / want - 1) < 0.05, f'{who}: a bank turn turns {rate:.1f} degrees a second ({want}: the host has Tighter bank turns {"on" if tight == 0 else "off"})')
            r = m.between(t + 3, t + 4.4)
            got = turned(r, ride_yaw(p))
            check(got > 5, f'{who}: the {"mouse" if p == mouse else "gyro"} to the right turns the ship {got:.1f} degrees')
            other = [abs(number(r[3 - p], f)) for r in m.between(t + 0.1, t + 4.4) for f in (0x134, 0x13C)]  # its stick and its bank
            check(max(other) == 0, f'{who}: the other ship gets no stick and no bank')
        return m
    return go


RIDE = 12.0  # seconds to walk to the Landmaster and get in
ROUND = ',-36,-54,-8,-66'  # the joiner's way on Corneria, x and z: straight on there is a ledge


def tank(rider, modern, mouse=False, gyro=False):
    """Player `rider` gets into a Landmaster (Titania for the host, Corneria for the joiner), with the Modern preset or the Original one, and with the mouse
    or the gyro. The other player stays on foot and has the other preset."""
    def go(name, fps, exe, lossy, check):
        sides = [([], dict(ORIGINAL if modern else MODERN), []) for _ in range(2)]
        dual, options = modern or mouse, []
        extra = dict(MODERN if modern else ORIGINAL, SFASSAULT_TEST_RIDE='7,{@%d}%s' % (-RIDE, ROUND if rider else ''))
        # The button that must not hover comes first: the Landmaster goes on rising for a while.
        still, hover = ('Gy', 'Ga') if modern else ('Ga', 'Gy')
        presses = [(0.5, 'CR', 0.5), (2.0, 'SR', 0.5), (3.5, still, 0.3), (6.5, hover, 0.3)]
        if mouse:
            options.append('controls.landmaster.mouse=on')
            presses.insert(2, (4.5, f'MX{mouse_step(fps)}', 0.5))
        if gyro:
            options.append('controls.landmaster.gyro_stick=on')
            extra['SFASSAULT_GYRO_TEST'] = '60,0,{@4.5},{+0.5}'
        sides[rider] = (options, extra, presses)
        m = Match(name, 'corneria' if rider else 'titania', fps, 8.5, sides, exe, lossy, RIDE)
        if not m.ready(check):
            return m
        v = 2 + rider
        who = f'{name}: player {rider + 1} ({"Modern" if modern else "Original"}{", mouse" if mouse else ""}{", gyro" if gyro else ""})'
        if f'[ride] player {rider + 1} is in: Landmaster' not in m.text[rider] or not any(m.between(0, 0.1)[0][v]):
            check(False, f'{who} did not get into a Landmaster')
            return m
        r = m.between(0.5, 1.9)
        have, foot_has = byte(r[-1][v], 0x307), setting(r, 1 - rider)
        check(have == (2 if dual else 0), f'{who} drives as {NAMES.get(have, have)}')
        check(foot_has == (0 if modern else 2), f'{who}: the other player, on foot, plays as {NAMES.get(foot_has, foot_has)}')
        turn = [turned(m.between(a, a + 1.4), ride_yaw(rider)) for a in (0.5, 2.0)]
        check(turn[0 if dual else 1] > 15 and abs(turn[1 if dual else 0]) < 5,
              f'{who}: the {"right" if dual else "left"} stick turns (right {turn[0]:.0f}, left {turn[1]:.0f} degrees)')
        up = [max(number(x[v], 0x84) for x in r) - number(r[0][v], 0x84) for r in (m.between(3.5, 5.5), m.between(6.5, 8.4))]
        check(up[0] < 0.5 and up[1] > 1, f'{who}: {hover[1].upper()} hovers ({up[1]:.1f} units up), {still[1].upper()} does not ({up[0]:.1f})')
        if mouse or gyro:
            got = turned(m.between(4.5, 6.4), ride_yaw(rider))
            check(got > 5, f'{who}: the {"mouse" if mouse else "gyro"} to the right turns it {got:.1f} degrees')
        return m
    return go


CASES = {
    'foot-modern-original': foot((True, False)),
    'foot-original-modern': foot((False, True)),
    'foot-aim': foot_aim(0),
    'foot-aim-swapped': foot_aim(1),
    'arwing': arwing(0, 0, 0),
    'arwing-swapped': arwing(1, 1, 1),
    'tank-host-modern': tank(0, True, gyro=True),
    'tank-host-original': tank(0, False),
    'tank-join-modern': tank(1, True, mouse=True),
    'tank-join-original': tank(1, False),
    'tank-join-mouse': tank(1, False, mouse=True),
}


def replay(m, exe, check):
    """Plays the host's input log of a match again: the players' memory must be the same in each frame."""
    log, again = os.path.join(m.out, 'replay-frames.txt'), os.path.join(m.out, 'again')
    shutil.rmtree(again, ignore_errors=True)
    shutil.copytree(os.path.join(m.out, 'host-inputs'), again)
    open(os.path.join(m.out, 'again.txt'), 'w').close()
    last = max(m.logs[0])
    # The test's variables would write to an offline game: a replay of a session must ignore this one.
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GCN_EXIT_AT_FRAME=str(last), SFASSAULT_FRAMELOG=log, SFASSAULT_FRAMELOG_PEEK=PEEK,
               SFASSAULT_TEST_CONTROLS='1,1,1')
    while busy():
        time.sleep(5)
    with open(os.path.join(m.out, 'again-stderr.txt'), 'w') as e:
        p = subprocess.Popen([os.path.join(ROOT, exe), '--hidden', '--fast', '--no-input-log', '--scale=1',
                              '--replay=' + os.path.relpath(again, ROOT), '--settings=' + os.path.relpath(os.path.join(m.out, 'again.txt'), ROOT)],
                             cwd=ROOT, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=e,
                             creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW)
        try:
            p.wait(timeout=900)
        except subprocess.TimeoutExpired:
            p.kill()  # only the process started here
    rows = m.rows('replay-frames.txt')
    both = [f for f in m.logs[0] if f in rows]
    same = sum(rows[f] == m.logs[0][f] for f in both)
    check(same == len(both) > 100, f'{m.name}: a replay of the match has the same players in {same} of {len(both)} frames')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--only', help='which runs, by name with or without -60 or -120, with commas (all)')
    ap.add_argument('--exe', default=os.path.join('build', 'sfassault.exe'))
    ap.add_argument('--lossy', action='store_true')
    ap.add_argument('--replay', action='store_true')
    ap.add_argument('--keep', action='store_true', help='keep the logs of runs that pass')
    a = ap.parse_args()
    failed = 0

    def check(ok, what):
        nonlocal failed
        failed += not ok
        print(('PASS  ' if ok else 'FAIL  ') + what, flush=True)

    for case, go in CASES.items():
        for fps in 60, 120:
            name = f'{case}-{fps}'
            if a.only and not {case, name} & set(a.only.split(',')):
                continue
            before = failed
            m = go('oc-' + name + ('-lossy' if a.lossy else ''), fps, a.exe, a.lossy, check)
            if a.replay and m.logs[0]:
                replay(m, a.exe, check)
            if failed == before and not a.keep:
                shutil.rmtree(m.out, ignore_errors=True)
    print(f'{failed} failed' if failed else 'all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
