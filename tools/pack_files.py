#!/usr/bin/env python3
"""Read the game's packed files (.fpc, .pac) from your own disc image (docs/dev/mods.md).

  python tools/pack_files.py check                                # every pack: is the format as described?
  python tools/pack_files.py list fpc/select.fpc                  # its entries: number, size, kind, copy of
  python tools/pack_files.py extract nud_pack_00.pac/3            # one entry, to build/packs/
  python tools/pack_files.py build nud_pack_00.pac --put 3=a.bin  # the pack with entry 3 replaced
  python tools/pack_files.py build fpc/s_01_01.fpc --grow 41=4096 # ... with entry 41 made 4096 bytes longer

An entry of a pack can be a pack too: 41/3 is entry 3 of entry 41. The disc image is only read. What
the tool writes is game data: it goes below build/ and nowhere else, and must never be committed,
shared or attached to anything.
"""
import argparse, collections, glob, hashlib, pathlib, struct, sys

from test_mods import ROOT, Disc

OUT = ROOT / "build" / "packs"
MAX_ENTRIES = 64  # of a .fpc: the size of the lists in the game's loader


def u32(b, at):
    return struct.unpack_from(">I", b, at)[0]


def pad(b, n=32):
    return b + bytes(-len(b) % n)


class Bad(Exception):
    pass


class Hole(bytes):
    """An entry that is not there: its header has 0xFFFFFFFF three times, and the next one follows."""


HOLE = struct.pack(">4s3I16x", b"NPAC", *[0xFFFFFFFF] * 3)


def blocks(b):
    """A chain of blocks as [data], or None: 32 bytes of header each, the last one empty."""
    out, at = [], 0
    while True:
        if b[at:at + 4] != b"NPAC" or at + 32 > len(b):
            return None
        if b[at:at + 32] == HOLE:
            out.append(Hole())
            at += 32
            continue
        step, size, number = u32(b, at + 4), u32(b, at + 8), u32(b, at + 12)
        if not step:
            return (out, number) if at + 32 == len(b) else None
        if number != len(out) or step != 32 + (size + 31 & ~31) or at + step > len(b) or any(b[at + 16:at + 32]):
            return None
        if any(b[at + 32 + size:at + step]):
            return None
        out.append(b[at + 32:at + 32 + size])
        at += step


def block(number, data):
    if isinstance(data, Hole):
        return HOLE
    return struct.pack(">4s3I16x", b"NPAC", 32 + len(pad(data)), len(data), number) + pad(data)


def chain(datas, last):
    return b"".join(block(i, d) for i, d in enumerate(datas)) + struct.pack(">4s3I16x", b"NPAC", 0, 0, last)


def fpc(b):
    """The entries of a .fpc: a count, the offset of each entry and of the end, then a chain."""
    n = u32(b, 0)
    first = 4 + 4 * (n + 1) + 31 & ~31
    if n > MAX_ENTRIES or first > len(b):
        raise Bad("its count is not possible")
    got = blocks(b[first:])
    if got is None or len(got[0]) != n or got[1] != 0xFFFFFFFF or any(isinstance(d, Hole) for d in got[0]):
        raise Bad("its entries are not a chain")
    if make_fpc(got[0]) != b:
        raise Bad("its table does not fit its entries")
    return got[0]


def make_fpc(datas):
    first = 4 + 4 * (len(datas) + 1) + 31 & ~31
    body, at = chain(datas, 0xFFFFFFFF), [first]
    for d in datas:
        at.append(at[-1] + 32 + len(pad(d)))
    return pad(struct.pack(f">{len(at) + 1}I", len(datas), *at)) + body


def pac(b):
    got = blocks(b)
    if got is None:
        raise Bad("it is not a chain")
    return got


def split(path, b):
    """(entries, a function that makes the file from entries). An entry can be made like a .fpc too."""
    if path.endswith(".fpc") or (not path and b[:4] != b"NPAC" and len(b) >= 32):
        return fpc(b), make_fpc
    datas, last = pac(b)
    return datas, lambda d: chain(d, last)


def change(path, b, where, make):
    """`b` with the entry `where`, a list of numbers, replaced by make(entry)."""
    if not where:
        return make(b)
    datas, join = split(path, b)
    if not 0 <= where[0] < len(datas):
        raise Bad(f"it has {len(datas)} entries, 0 to {len(datas) - 1}")
    datas = list(datas)
    datas[where[0]] = change("", datas[where[0]], where[1:], make)
    return join(datas)


def parts(b):
    """How many entries an entry has, or 0 if it is not a pack."""
    try:
        return len(split("", b)[0])
    except Bad:
        return 0


def kind(b):
    if isinstance(b, Hole):
        return "not there"
    if not b:
        return "empty"
    if parts(b):
        return f"a {'chain' if b[:4] == b'NPAC' else 'pack'} of {parts(b)}"
    return b[:4].decode() if b[:4].isalnum() else "data"


def numbers(text):
    return [int(x) for x in text.split("/")]


def find(disc, path):
    """A path on the disc, and the numbers of the entry after it."""
    parts = path.split("/")
    for i in range(len(parts), 0, -1):
        if "/".join(parts[:i]) in disc.files:
            return "/".join(parts[:i]), [int(x) for x in parts[i:]]
    sys.exit(f"the disc has no file {path}")


def write(name, data):
    out = OUT / name
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"{out.relative_to(ROOT)}: {len(data)} bytes")


def check(disc):
    bad, seen = 0, collections.Counter()
    for path in sorted(disc.files):
        end = path[-4:]
        if end not in (".fpc", ".pac"):
            continue
        b = disc.file(path)
        try:
            datas, join = split(path, b)
            if join(datas) != b:
                raise Bad("built again, it differs")
            seen["packs" + end] += 1
            seen["entries" + end] += len(datas)
            seen["most entries" + end] = max(seen["most entries" + end], len(datas))
        except Bad as e:
            bad += 1
            print(f"{path}: {e}")
    print(", ".join(f"{k} {v}" for k, v in sorted(seen.items())))
    print("each one, built again from its entries, is the same" if not bad else f"{bad} are not as described")
    return bad != 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["check", "list", "extract", "build"])
    ap.add_argument("path", nargs="?", help="a file of the disc, and for list and extract an entry of it")
    ap.add_argument("--put", action="append", default=[], metavar="ENTRY=FILE")
    ap.add_argument("--grow", action="append", default=[], metavar="ENTRY=BYTES", help="add zeros to its end")
    ap.add_argument("--iso", type=pathlib.Path)
    args = ap.parse_args()
    if args.iso is None:
        images = [p for e in ("iso", "ciso") for p in glob.glob(str(ROOT / "rom" / f"*.{e}"))]
        if not images:
            sys.exit("no disc image in rom/: give one with --iso")
        args.iso = images[0]
    disc = Disc(args.iso)
    if args.what == "check":
        return check(disc)
    if not args.path:
        ap.error("give a file of the disc")
    path, where = find(disc, args.path)
    b = disc.file(path)
    if args.what == "build":
        for where, make in [(k, lambda _, f=v: pathlib.Path(f).read_bytes()) for k, v in (x.split("=", 1) for x in args.put)] + \
                           [(k, lambda d, n=v: d + bytes(int(n))) for k, v in (x.split("=", 1) for x in args.grow)]:
            b = change(path, b, numbers(where), make)
        write(path, b)
        return 0
    name = path
    for n in where:
        b, name = split(name, b)[0][n], ""
    if args.what == "extract":
        write("/".join([path + ".entries", *map(str, where)]) + ".bin" if where else path, b)
        return 0
    if not where or parts(b):
        loose = {hashlib.sha1(disc.file(p)).digest(): p for p, (_, size) in disc.files.items() if size < 1 << 23}
        for i, d in enumerate(split(name, b)[0]):
            copy = loose.get(hashlib.sha1(d).digest())
            print(f"{i:4} {len(d):8} {kind(d):16}{'the same as ' + copy if copy and d else ''}")
    else:
        print(len(b), kind(b))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Bad as e:
        sys.exit(str(e))
