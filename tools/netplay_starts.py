#!/usr/bin/env python3
"""Many short netplay starts at the same time on one PC (issue #305, docs/dev/netplay.md).

    python tools/netplay_starts.py --starts 300 --pairs 4
    python tools/netplay_starts.py --exe build/t305/old/sfassault.exe --folder build/t305/old

Each start is a host and a joiner over 127.0.0.1, hidden, silent and unpaced, that play the
menus of the script vs-katina to --frames. All sessions run in one folder (--folder), so they
share its saves folder; --own-folders separates them. The host saves a game file at about frame
700, so a start can meet the files of a session that is further on.

A start passes when both sides exit with code 0 and their state hashes are the same at every
60th frame to the end (one side can lack the last one).

The logs of a start that fails stay in <out>/<number>. The others are deleted. No start begins
while the game runs from the main checkout's build folder (someone plays) or in a quiet window.
"""
import argparse, os, random, re, shutil, subprocess, sys, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOW = {'creationflags': 0x4000 | 0x08000000} if os.name == 'nt' else {}  # BelowNormal, no window


def main_checkout():
    git = subprocess.run(['git', 'rev-parse', '--path-format=absolute', '--git-common-dir'], cwd=ROOT, capture_output=True, text=True)
    return os.path.dirname(git.stdout.strip()) if git.returncode == 0 else ROOT


def someone_plays(main):
    if os.name != 'nt':
        return False
    exe = os.path.normcase(os.path.normpath(os.path.join(main, 'build', 'sfassault.exe')))
    out = subprocess.run(['powershell', '-NoProfile', '-Command', '(Get-Process sfassault -ErrorAction SilentlyContinue).Path'],
                         capture_output=True, text=True).stdout
    return any(os.path.normcase(line.strip()) == exe for line in out.splitlines())


def quiet(main):
    try:
        return time.time() - os.path.getmtime(os.path.join(main, 'build', 'quiet-window.txt')) < 75 * 60
    except OSError:
        return False


def script(name):
    text = open(os.path.join(ROOT, 'tools', 'netplay-scripts', name + '.txt')).read()
    return [re.search(rf'^{side}:\s*(.*)$', text, re.M).group(1).strip() for side in ('host', 'join')]


def rows(path):
    try:
        return [line.split() for line in open(path) if not line.startswith('#')]
    except OSError:
        return []


def start(a, number, presses, folder):
    """One session. Returns '' or what went wrong."""
    out = os.path.join(a.out, str(number))
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    port = 20000 + number % 20000
    procs = []
    for i, side in enumerate(('host', 'join')):
        env = {k: v for k, v in os.environ.items() if not k.startswith(('GCN_', 'SFASSAULT_'))}
        env.update({v: '0' for v in ('SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED',
                                     'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED')})
        env.update(SDL_AUDIODRIVER='dummy', GCN_INPUT=presses[i], GCN_EXIT_AT_FRAME=str(a.frames),
                   GCN_STATE_HASH='60:' + os.path.join(out, side + '-hash.txt'))
        settings = os.path.join(out, side + '-settings.txt')
        with open(settings, 'w') as f:
            f.write('# empty\n')
        args = [a.exe, '--hidden', '--fast', '--settings=' + settings, '--input-log=' + os.path.join(out, side + '-inputs'),
                f'--netplay-pad={i + 1}', f'--netplay-host={port}' if i == 0 else f'--netplay-join=127.0.0.1:{port}']
        if a.iso:
            args.append(a.iso)
        with open(os.path.join(out, side + '-stderr.txt'), 'wb') as err:
            procs.append(subprocess.Popen(args, cwd=folder, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=err, **LOW))
        time.sleep(0.3)
    end = time.time() + a.timeout
    for p in procs:
        try:
            p.wait(max(1, end - time.time()))
        except subprocess.TimeoutExpired:
            for q in procs:
                if q.poll() is None:
                    q.kill()
                    q.wait()
            return 'timeout'
    host, join = (rows(os.path.join(out, side + '-hash.txt')) for side in ('host', 'join'))
    for h, j in zip(host, join):
        if h != j:
            return f'desync at frame {h[0]}'
    codes = [p.returncode for p in procs]
    if any(codes):
        return f'exit codes {codes}'
    # The first side to finish ends the session, so the other side can lack the last hash.
    if min(len(host), len(join)) < a.frames // 60 - 1:
        return f'{len(host)} and {len(join)} state hashes, not {a.frames // 60}'
    shutil.rmtree(out, ignore_errors=True)
    return ''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--starts', type=int, default=40)
    ap.add_argument('--pairs', type=int, default=4, help='sessions at the same time')
    ap.add_argument('--frames', type=int, default=1080)
    ap.add_argument('--exe', default=os.path.join(ROOT, 'build', 'sfassault.exe'))
    ap.add_argument('--folder', default=ROOT, help='where all sessions run')
    ap.add_argument('--own-folders', action='store_true', help='a folder for each of the --pairs, in --folder')
    ap.add_argument('--iso', default='', help='the disc image, when the build does not know it')
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', 'netplay-starts'))
    ap.add_argument('--timeout', type=int, default=240, help='seconds for one session')
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    a.exe, a.folder, a.out = (os.path.abspath(p) for p in (a.exe, a.folder, a.out))
    main_dir, presses, rng, lock = main_checkout(), script('vs-katina'), random.Random(a.seed), threading.Lock()
    todo, bad, done = iter(range(1, a.starts + 1)), [], [0]
    t0 = time.time()

    def worker(index):
        folder = os.path.join(a.folder, f'own-{index}') if a.own_folders else a.folder
        os.makedirs(folder, exist_ok=True)
        while True:
            with lock:
                number = next(todo, None)
                wait = rng.uniform(0, 3)  # so that the sessions meet at other points each time
            if number is None:
                return
            while quiet(main_dir) or someone_plays(main_dir):
                time.sleep(10)
            time.sleep(wait)
            why = start(a, number, presses, folder)
            with lock:
                done[0] += 1
                if why:
                    bad.append(why)
                    print(f'start {number}: {why}', flush=True)
                if done[0] % 20 == 0:
                    print(f'{done[0]} starts, {len(bad)} failed, {(time.time() - t0) / 60:.1f} min', flush=True)

    threads = [threading.Thread(target=worker, args=(i,)) for i in range(a.pairs)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    desyncs = sum(why.startswith('desync') for why in bad)
    print(f'{done[0]} starts, {a.pairs} at a time: {desyncs} desyncs, {len(bad) - desyncs} other failures')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
