"""Cut a recording into a route that ends at a frame, for tests that play on from a point.

    python tools/cut_route.py <recording dir> <route dir> <frame>

The route gets the recording's input log up to that submitted frame (its pad lines, settings,
poses and clock jumps up to there) with an end marker at the next pad poll, and the recording's
memory card. Replaying it (`--replay=<route dir>`) is exact up to the frame; from there the input
is live, so GCN_INPUT presses at later frames land on the same moment every time.

The route holds your inputs and memory card: keep it under saves/ (ignored by git).
"""
import os
import re
import shutil
import sys


def cut(src_dir, dst_dir, frame):
    src = os.path.join(src_dir, 'inputs.txt')
    with open(src, encoding='ascii') as f:
        lines = f.read().splitlines()
    keep, after = [], None
    ticks = int(re.match(r'# gcn-recomp input log v(\d+)', lines[0]).group(1)) >= 6
    for line in lines:
        if line.startswith('# end'):
            continue
        if line.startswith('#'):
            keep.append(line)
            continue
        w = line.split()
        if w[0] == 'setting':
            if int(w[1]) <= frame:
                keep.append(line)
        elif w[0] in ('pose', 'jump'):
            # A log without clock ticks (before v6) has only its order to say what came later.
            if after is None or ticks:
                keep.append(line)
        elif int(w[1]) <= frame:
            keep.append(line)
        elif after is None:
            after = w
    if after is None:
        # No pad change after the frame: the recording's own end will do, if it is that far.
        w = lines[-1].split()
        if w[:2] != ['#', 'end'] or int(w[3]) != frame:
            last = f': its end is at frame {w[3]}' if w[:2] == ['#', 'end'] else ''
            raise SystemExit(f'no pad change after frame {frame} in the recording{last}')
        after = [int(w[2]) + 1, frame] + [int(x) + 1 for x in w[4:]]
    # The end is the poll (and the clock tick) before the first pad change after the frame.
    end = f'# end {int(after[0]) - 1} {frame}'
    if ticks:
        end_tick = int(after[-1]) - 1
        keep = [l for l in keep if not (l.startswith('jump') and int(l.split()[1]) > end_tick)]
        end += f' {end_tick}'
    out = keep + [end]
    os.makedirs(dst_dir, exist_ok=True)
    with open(os.path.join(dst_dir, 'inputs.txt'), 'w', encoding='ascii', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    card = os.path.join(src_dir, 'memcard_a.raw')
    if os.path.exists(card):
        shutil.copy(card, dst_dir)
    with open(os.path.join(dst_dir, 'route.txt'), 'w', encoding='ascii', newline='\n') as f:
        f.write(f'cut of {os.path.basename(os.path.normpath(src_dir))} at frame {frame}\n')
    return out[-1]


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    print(cut(sys.argv[1], sys.argv[2], int(sys.argv[3])))
