#!/usr/bin/env python3
"""Test the mod loader (docs/dev/mods.md) with mods made from your own disc.

  python tools/test_mods.py                 # every case; needs a build and the routes title-short and fortuna
  python tools/test_mods.py refused order   # some cases
  python tools/test_mods.py --exe build/sfassault.exe --iso "rom/my disc.iso"

Each case replays saves/routes/title-short hidden, silent and unpaced, in a folder of its own under
build/mods-test, and compares the frames and the hashes of the game's memory with a run without
mods. The runs go one after the other. The test mods are game data: they stay in build/, and must
never be committed or attached to anything.

A replay uses the mods of its log, and the route has none, so most runs name theirs on the command
line, which wins. The case `music` replays the start of fortuna, which plays music. The case
`textures` makes its pictures from a texture dump of the route, and needs Pillow. The case `packs`
changes entries of packed files, and the case `text` changes texts; both replay fortuna into the first mission.
The case `live` is a run
as a player makes it: no replay, mods from settings.txt.
"""
import argparse, glob, os, pathlib, re, shutil, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "mods-test"
LOGOS = "ns_logos.nut"        # the pictures of the logos, the first thing the route shows


class Disc:
    """The files of a plain .iso or a .ciso."""

    def __init__(self, path):
        self.f = open(path, "rb")
        head = self.f.read(0x8000)
        self.block = 0
        if head[:4] == b"CISO":
            self.block = struct.unpack("<I", head[4:8])[0]
            self.map, n = {}, 0
            for i, b in enumerate(head[8:]):
                if b == 1:
                    self.map[i] = n
                    n += 1
        at, size = struct.unpack(">II", self.read_at(0x424, 8))
        t = self.read_at(at, size)
        n = struct.unpack(">I", t[8:12])[0]
        self.files, folders = {}, [(n, "")]
        for i in range(1, n):
            while folders[-1][0] <= i:
                folders.pop()
            a, x, y = struct.unpack(">III", t[i * 12:i * 12 + 12])
            name = n * 12 + (a & 0xFFFFFF)
            path = folders[-1][1] + t[name:t.index(b"\0", name)].decode("latin-1")
            if a >> 24:
                folders.append((y, path + "/"))
            else:
                self.files[path] = (x, y)

    def read_at(self, at, n):
        if not self.block:
            self.f.seek(at)
            return self.f.read(n)
        out = b""
        while n:
            blk, off = divmod(at, self.block)
            k = min(n, self.block - off)
            if blk in self.map:
                self.f.seek(0x8000 + self.map[blk] * self.block + off)
                out += self.f.read(k)
            else:
                out += bytes(k)
            at += k
            n -= k
        return out

    def file(self, path):
        return self.read_at(*self.files[path])


def tinted(nut, mask):
    """The texture file with the bytes of its pictures changed, and its headers as they were."""
    b, at = bytearray(nut), 0x20
    for _ in range(struct.unpack(">H", nut[6:8])[0]):
        total, _pad, size, header = struct.unpack(">IIIH", nut[at:at + 14])
        for i in range(at + header, at + header + size):
            b[i] ^= mask
        at += total
    return bytes(b)


def make_mod(work, folder, files, about=None):
    d = work / "mods" / folder
    d.mkdir(parents=True)
    if about is None:
        about = f"name = {folder}\nversion = 1.0\ngame = GF7E01\n"
    if about:
        (d / "mod.txt").write_bytes(about.encode() if isinstance(about, str) else about)
    for rel, data in files.items():
        p = d / "files" / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
    return d


def stem(path):
    return pathlib.PurePosixPath(path).stem


def make_pictures(folder, dumped, tint):
    """Each picture of a dump, twice as large and in one colour's shades."""
    from PIL import Image
    folder.mkdir(parents=True)
    for p in dumped:
        im = Image.open(p).convert("RGBA")
        grey = im.convert("L")
        im = Image.merge("RGBA", [grey.point(lambda v, t=t: int((v * .6 + 90) * t)) for t in tint] + [im.getchannel("A")])
        im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(folder / p.name)


def link_folder(link, to):
    if os.name == "nt":
        subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(to)], check=True, stdout=subprocess.DEVNULL)
    else:
        os.symlink(to, link)


class Run:
    def __init__(self, work, name, args, on=None, set_on=None, route=None, live=False, end=1500, extra=(), pack=None):
        self.dir = work / name
        self.dir.mkdir(parents=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("GCN_", "SFASSAULT_"))}
        env.update(SDL_AUDIODRIVER="dummy", GCN_STATE_HASH=f"60:{name}/hash.txt", GCN_DUMP_RANGE=f"0-{end}",
                   GCN_TEXPACK_LOG="1")
        if route is None:
            route = work / "route"
            if not route.exists():
                shutil.copytree(args.route, route)
        settings = "# a test\n" + (f"mods.enabled = {on}\n" if on else "")
        settings += f"graphics.texture_pack = {pack}\n" if pack else ""
        (self.dir / "settings.txt").write_text(settings, encoding="utf-8")
        cmd = [str(args.exe), str(args.iso), "--hidden", "--fast", "--scale=1",
               f"--settings={name}/settings.txt", "--set=graphics.system_font=rounded_substitute",
               f"--input-log={name}/log", f"--dump-dir={name}/frames", "--dump-every=60", *extra]
        if not live:
            cmd.append(f"--replay={os.path.relpath(route, work)}")
        if set_on is not None:
            cmd.append(f"--set=mods.enabled={set_on}")
        flags = subprocess.BELOW_NORMAL_PRIORITY_CLASS if os.name == "nt" else 0
        last = self.dir / "frames" / f"frame_{end:05}.png"
        with open(self.dir / "stderr.txt", "wb") as err:
            p = subprocess.Popen(cmd, cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=err, stderr=err, creationflags=flags)
            try:
                for _ in range(600):
                    try:
                        p.wait(0.5)
                        break
                    except subprocess.TimeoutExpired:
                        if last.exists():
                            break
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait()
        self.finished = last.exists()
        self.text = (self.dir / "stderr.txt").read_text(encoding="utf-8", errors="replace")
        self.lines = [l for l in self.text.splitlines() if l.startswith("[mods]")]
        # The pictures drawn, by the texture's name: the folder each is from.
        self.pictures = {}
        for path in re.findall(r"^\[textures\] f\d+ (.+?): \d+x\d+ ", self.text, re.M):
            path = path.replace("\\", "/")
            self.pictures[stem(path)] = path.split("/textures/")[0] if "/textures/" in path else "the pack"
        log = self.dir / "log" / "inputs.txt"
        self.log = [l for l in log.read_text(encoding="utf-8").splitlines() if l.startswith("# mod")] if log.exists() else []
        h = self.dir / "hash.txt"
        self.hash = [l for l in h.read_text().splitlines() if l and l[0] != "#"] if h.exists() else []
        self.hash = [l.split() for l in self.hash if int(l.split()[0]) < end]
        # Without the last one, which the game may still have been writing.
        self.frames = {f.name: f.read_bytes() for f in sorted((self.dir / "frames").glob("frame_*.png"))
                       if f.name < last.name}

    def says(self, part):
        return any(part in l for l in self.lines)

    def digest(self):
        m = re.search(r"# mods ([0-9a-f]{16})", "\n".join(self.log))
        return m and m.group(1)


bad = 0


def check(case, what, ok):
    global bad
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {case}: {what}", flush=True)


def same(a, b):
    return bool(a.finished and b.finished and a.hash and a.hash == b.hash and a.frames == b.frames)


def changed_frames(a, b):
    return sum(a.frames[k] != b.frames.get(k) for k in a.frames)


def test_packs(args, disc):
    import pack_files as packs
    if not args.music_route.exists():
        sys.exit(f"the case packs needs a route into the first mission: there is no {args.music_route}")
    w = OUT / "packs"
    mission = "fpc/s_01_01.fpc"
    entries = packs.fpc(disc.file(mission))
    # A texture file and a model pack that the mission has a copy of, and that no other file is the same as.
    loose = {}
    for p in sorted(disc.files):
        if p.startswith(("tex_pack", "nud_pack")) and disc.files[p][1] > 100000:
            loose[disc.file(p)] = p
    copies = [(i, loose[e]) for i, e in enumerate(entries) if e in loose]
    tex_at, tex = max((c for c in copies if c[1].startswith("tex")), key=lambda c: len(entries[c[0]]))
    nud_at, nud = max((c for c in copies if c[1].startswith("nud")), key=lambda c: len(entries[c[0]]))
    models = packs.blocks(entries[nud_at])[0]
    one, two = [i for i, m in enumerate(models) if m][:2]
    print(f"  the mission's entry {tex_at} is {tex}, and {nud_at} is {nud}")

    def go(name, on=None, end=5400, route=None, extra=()):
        if not (w / name).parent.exists():
            (w / name).parent.mkdir(parents=True)
        if not (w / "route2").exists():
            shutil.copytree(args.music_route, w / "route2")
        return Run(w, name, args, set_on=on, route=route or w / "route2", end=end, extra=extra)

    base = go("none")
    check("packs", f"a run without mods, {len(base.frames)} frames", base.finished and not base.lines)
    make_mod(w, "Same", {f"{nud}/{one}.bin": models[one], f"{mission}/{tex_at}.nut": entries[tex_at]})
    r = go("same", "Same", extra=["--log=dvd"])
    check("packs", "entries replaced by themselves: the frames are the disc's", r.finished and r.frames == base.frames)
    reads = [int(x, 16) for x in re.findall(r"read off=([0-9A-F]+)", r.text)]
    old = any(disc.files[mission][0] <= x < sum(disc.files[mission]) for x in reads)
    check("packs", f"the game reads the mission's pack from the loader ({sum(x >= 0x57058000 for x in reads)} reads)",
          not old and any(x >= 0x57058000 for x in reads))

    make_mod(w, "Tint", {tex: tinted(entries[tex_at], 0x5A)})
    tint = go("tint", "Tint")
    n = changed_frames(base, tint)
    check("packs", f"a whole {tex} shows in the mission: {n} of {len(base.frames)} frames differ", tint.finished and n > 5)

    make_mod(w, "Larger", {f"{nud}/{one}.bin": models[one] + bytes(65536)})
    make_mod(w, "Other", {f"{nud}/{two}.bin": models[two] + bytes(32)})
    larger = go("larger", "Larger")
    check("packs", "a model 64 KB larger: the run gets to its end", larger.finished and larger.says("files of the disc replaced: "))
    both, back = go("both", "Larger | Other"), go("back", "Other | Larger", end=60)
    check("packs", "two mods with different entries of one pack: no conflict, and the order does not matter",
          both.finished and not both.says("replace it") and both.digest() == back.digest() != larger.digest()
          and len(both.log) == 3)
    make_mod(w, "Again", {f"{nud}/{one}.bin": models[one]})
    r = go("again", "Larger | Again", end=60)
    check("packs", "the same entry: the later mod wins", r.says(f"{nud}/{one}: both Larger and Again replace it; Again wins"))

    route = w / "route with mods"
    shutil.copytree(args.music_route, route)
    text = (route / "inputs.txt").read_text(encoding="utf-8").split("\n")
    (route / "inputs.txt").write_text("\n".join(text[:3] + both.log + text[3:]), encoding="utf-8", newline="\n")
    r = go("replay", route=route)
    check("packs", "a replay uses the mods of its log", same(both, r) and r.digest() == both.digest()
          and not r.says("recorded with other mods"))

    n = len(models)
    make_mod(w, "Bad", {f"{nud}/{n}.bin": models[one], f"{nud}/one.bin": models[one], f"{tex}/0.bin": b"x",
                        f"{nud}/{two}.bin": b"not a model", f"{mission}/{nud_at}/{one}.bin": models[one] + bytes(5 << 20)})
    r = go("bad", "Bad")
    for part in (f"the pack has no entry {n}", "its name is not the number of an entry", "is not a file with entries",
                 "it is not a model of this game", f"{mission} keeps the disc's data: with the mods, the models are"):
        check("packs", part, r.says(part))
    check("packs", "refused entries, and one that is too large: the game is as without mods", same(base, r) and not r.log)


def test_text(args, disc):
    import text_files as texts
    if not args.music_route.exists():
        sys.exit(f"the case text needs a route into the first mission: there is no {args.music_route}")
    w = OUT / "text"
    w.mkdir(parents=True)
    shutil.copytree(args.music_route, w / "route2")
    tables = texts.tables(disc)

    def go(name, on=None, end=5400, route=None):
        return Run(w, name, args, set_on=on, route=route or w / "route2", end=end)

    def text_mod(folder, files):
        d = make_mod(w, folder, {}) / "text"
        for name, s in files.items():
            (d / name).parent.mkdir(parents=True, exist_ok=True)
            (d / name).write_text(s, encoding="utf-8", newline="\n")

    def every(change):
        """A text for each key of the disc, made from the game's own."""
        out = {}
        for t in tables:
            for key, codes in t.rows:
                s = texts.to_text(change(texts.split_speaker(codes)[1]))
                if key and codes and "{letter" not in s:
                    out[f"{t.file} : {key}"] = s
        return "\n".join(f"[{k}]\n{s}" for k, s in out.items()), len(out)

    def made_up(codes):
        # The same number of letters, so that it fits, and each one with an accent or another sign.
        new = "ÀÉÎÕÜßçñøÿŠžŒæ¿¡€".encode("cp1252")
        return [0xC0000000 | new[(i * 7 + v) % len(new)] << 8 if v >> 16 == 0xC000 and v >> 8 & 255 > 32 else v
                for i, v in enumerate(codes)]

    base = go("none")
    check("text", f"a run without mods, {len(base.frames)} frames", base.finished and not base.lines)
    own, n = every(lambda codes: codes)
    text_mod("Own", {"all.txt": own})
    r = go("own", "Own")
    files = len({t.file for t in tables})
    check("text", f"{n} texts, the same as the game's own: {files} files of the disc change, and nothing is refused",
          r.says(f"files of the disc replaced: {files} ") and not r.says("not used") and not r.says("note:"))
    check("text", "and the frames are the disc's", r.finished and r.frames == base.frames)

    new, n = every(made_up)
    text_mod("New", {"a/all.txt": new})
    r = go("new", "New")
    d = changed_frames(base, r)
    check("text", f"{n} made-up texts: {d} of {len(base.frames)} frames differ", r.finished and d > 5 and not r.says("not used"))
    check("text", "the input log names the mod", r.log[1:] == ["# mod New"])
    route = w / "route with mods"
    shutil.copytree(args.music_route, route)
    text = (route / "inputs.txt").read_text(encoding="utf-8").split("\n")
    (route / "inputs.txt").write_text("\n".join(text[:3] + r.log + text[3:]), encoding="utf-8", newline="\n")
    again = go("replay", route=route)
    check("text", "a replay uses the mods of its log", same(r, again) and again.digest() == r.digest())

    key = next(k for k, codes in tables[-1].rows if k and codes)
    text_mod("One", {"one.txt": f"[{key}]\nOne"})
    text_mod("Two", {"two.txt": f"[{key}]\nTwo"})
    a, b = go("one two", "One | Two", end=60), go("two", "Two", end=60)
    check("text", "two mods with one text: the later one wins", a.says("Two wins") and a.log == b.log and a.digest())
    text_mod("Bad", {"bad.txt": f"[no_such_key]\nx\n[{key}]\n\u0119", "picture.png": "x", "long.txt": f"[{tables[0].file} : {tables[0].rows[0][0]}]\n" + "x" * 3999})
    r = go("bad", "Bad")
    for part in ("bad.txt: line 1: the game has no text with the key", "does not have the character U+0119", "it is not a .txt file",
                 "too large together"):
        check("text", part, r.says(part))
    check("text", "refused texts: the game is as without mods", same(base, r) and not r.log)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cases", nargs="*", help="off, live, replace, music, order, refused, textures, packs, text (default: all)")
    ap.add_argument("--exe", type=pathlib.Path, default=ROOT / "build" / "sfassault.exe")
    ap.add_argument("--iso", type=pathlib.Path)
    ap.add_argument("--route", type=pathlib.Path, default=ROOT / "saves" / "routes" / "title-short")
    ap.add_argument("--music-route", type=pathlib.Path, default=ROOT / "saves" / "routes" / "fortuna")
    args = ap.parse_args()
    every = ["off", "live", "replace", "music", "order", "refused", "textures", "packs", "text"]
    cases = args.cases or every
    if set(cases) - set(every):
        sys.exit(f"the cases are: {', '.join(every)}")
    if args.iso is None:
        images = [p for e in ("iso", "ciso") for p in glob.glob(str(ROOT / "rom" / f"*.{e}"))]
        if not images:
            sys.exit("no disc image in rom/: give one with --iso")
        args.iso = pathlib.Path(images[0])
    args.exe, args.iso, args.route = args.exe.resolve(), args.iso.resolve(), args.route.resolve()
    for p in (args.exe, args.iso, args.route):
        if not p.exists():
            sys.exit(f"there is no {p}")
    disc = Disc(args.iso)
    logos = disc.file(LOGOS)
    music = sorted((p for p in disc.files if p.startswith("bgm/")), key=lambda p: disc.files[p][1])

    # Only what this script makes itself, by name.
    for name in ["base"] + cases:
        if (OUT / name).exists():
            shutil.rmtree(OUT / name)

    base = Run(OUT / "base", "run", args)
    check("base", f"a run without mods, {len(base.frames)} frames", base.finished and len(base.hash) > 20)
    check("base", "no line about mods, in the console or in the input log", not base.lines and not base.log)

    if "off" in cases:
        w = OUT / "off"
        make_mod(w, "Red logos", {LOGOS: tinted(logos, 0x55)})
        r = Run(w, "run", args)
        check("off", "a mod that is off changes nothing", same(base, r) and not r.lines and not r.log)

    if "replace" in cases:
        w = OUT / "replace"
        # Larger than the disc's file.
        make_mod(w, "Red logos", {LOGOS.upper(): tinted(logos, 0x55) + bytes(100000)})
        r = Run(w, "logos", args, set_on="Red logos")
        n = changed_frames(base, r)
        check("replace", f"a larger file is used: {n} of {len(base.frames)} frames differ", r.finished and n > 0)
        check("replace", "the log says so", r.says("files of the disc replaced: 1 "))
        check("replace", "the input log names the mod", r.log[1:] == ["# mod Red logos"] and r.digest())
        # The route as if it was recorded with the mod: with the lines that the run above wrote.
        route = w / "route with mods"
        shutil.copytree(args.route, route)
        text = (route / "inputs.txt").read_text(encoding="utf-8").split("\n")
        (route / "inputs.txt").write_text("\n".join(text[:3] + r.log + text[3:]), encoding="utf-8", newline="\n")
        again = Run(w, "again", args, route=route)
        check("replace", "a replay uses the mods of its log", same(r, again) and again.digest() == r.digest())
        check("replace", "and says nothing about a difference", not again.says("recorded with other mods"))
        none = Run(w, "none", args, route=route, set_on="", end=60)
        check("replace", "a replay without its mods says so", none.says("recorded with other mods"))
        (w / "mods" / "Red logos" / "files" / LOGOS.upper()).write_bytes(tinted(logos, 0xAA))
        other = Run(w, "changed", args, route=route, end=60)
        check("replace", "and so does one whose mod has changed", other.says("recorded with other mods"))

    if "music" in cases:
        if not args.music_route.exists():
            sys.exit(f"the case music needs a route that plays music: there is no {args.music_route}")
        w = OUT / "music"
        # Every track is another one: shorter for most, longer for one.
        swapped = {p: disc.file(music[0]) for p in music[1:]}
        swapped[music[0]] = disc.file(music[1])
        make_mod(w, "One track", swapped)
        shutil.copytree(args.music_route, w / "music route")
        r = Run(w, "swapped", args, set_on="One track", route=w / "music route", end=4980, extra=["--log=dvd"])
        check("music", "files of other sizes: the run gets to its end",
              r.finished and r.says(f"files of the disc replaced: {len(swapped)} "))
        reads = [int(x, 16) for x in re.findall(r"read off=([0-9A-F]+)", r.text)]
        ours = sum(x >= 0x57058000 for x in reads)  # past the end of the disc
        old = [p for p in music if any(disc.files[p][0] <= x < sum(disc.files[p]) for x in reads)]
        check("music", f"the game reads the mod's tracks ({ours} reads), and none of the disc's", ours > 20 and not old)

    if "live" in cases:
        w = OUT / "live"
        make_mod(w, "Red logos", {LOGOS: tinted(logos, 0x55)})
        a = Run(w, "on", args, on="red LOGOS", live=True, end=240)
        check("live", "a mod in settings.txt is used", a.finished and a.says("files of the disc replaced: 1 "))
        check("live", "the input log names it", a.log[1:] == ["# mod Red logos"])

    if "order" in cases:
        w = OUT / "order"
        make_mod(w, "A", {LOGOS: tinted(logos, 0x55)})
        make_mod(w, "B", {LOGOS: tinted(logos, 0xAA)})
        a = Run(w, "a", args, set_on="A")
        ba = Run(w, "ba", args, set_on="B | A")
        ab = Run(w, "ab", args, set_on="A | B")
        check("order", "with B then A, A wins", ba.says("A wins") and same(a, ba) and a.digest() == ba.digest())
        check("order", "with A then B, B wins", ab.says("B wins") and changed_frames(a, ab) > 0 and ab.digest() != a.digest())

    if "refused" in cases:
        w = OUT / "refused"
        red = tinted(logos, 0x55)
        make_mod(w, "Bad files", {"nothing/here.bin": b"x", "m0.rel": disc.file("m0.rel"), "bgm/A00001.dsp": b""})
        outside = w / "outside"
        outside.mkdir()
        (outside / LOGOS).write_bytes(red)
        linked = make_mod(w, "Links", {})
        (linked / "files").mkdir()
        try:
            os.symlink(outside / LOGOS, linked / "files" / LOGOS)
            link = True
        except OSError:
            link = False
            print("  note: this PC does not let the script make a symbolic link; that case is left out")
        folder = make_mod(w, "Linked folder", {})
        link_folder(folder / "files", outside)
        make_mod(w, "No description", {LOGOS: red}, about="")
        make_mod(w, "Damaged", {LOGOS: red}, about=b"name = x\n\xff\xfe\x00")
        make_mod(w, "Other game", {LOGOS: red}, about="name = Other\ngame = GF7P01\n")
        on = "Bad files | Links | Linked folder | No description | Damaged | Other game | ..\\outside | Not there"
        r = Run(w, "run", args, set_on=on)
        for part in ("nothing/here.bin: the disc has no file", "m0.rel: it is the game's code", "A00001.dsp: it is empty",
                     "Linked folder: not used: files", "No description cannot be used: it has no mod.txt",
                     "Damaged cannot be used", "Other game cannot be used: it is for another game",
                     "..\\outside is on, but the mods folder does not have it", "Not there is on, but"):
            check("refused", part, r.says(part))
        if link:
            check("refused", "a link to a file", r.says(f"{LOGOS}: it is a link"))
        check("refused", "the game is as without mods", same(base, r) and not r.log)

    if "textures" in cases:
        w = OUT / "textures"
        d = Run(w, "dump", args, extra=["--set=dev.dump_textures=on"])
        check("textures", "a texture dump changes nothing", same(base, d))
        dumped = sorted(p for p in (w / "saves" / "texture-dump" / "GF7E01").glob("tex1_*.png") if "_mip" not in p.name)
        half = dumped[::2]
        red, green = (1, .2, .2), (.2, 1, .2)
        a = make_mod(w, "A", {})
        make_pictures(a / "textures" / "a folder", dumped, red)
        b = make_mod(w, "B", {})
        make_pictures(b / "textures", half, green)
        make_pictures(w / "textures" / "Base", dumped, (.2, .2, 1))
        halves = {p.stem for p in half}

        def unchanged(what, r):
            check("textures", f"{what}: the game's memory and the input log are as without mods",
                  r.finished and r.hash == base.hash and not r.log)

        off = Run(w, "off", args)
        check("textures", "mods that are off change nothing", same(base, off) and not off.pictures)
        r = Run(w, "one", args, set_on="A")
        check("textures", f"one mod: {len(r.pictures)} pictures drawn, all its own, {changed_frames(base, r)} frames differ",
              len(r.pictures) > 5 and set(r.pictures.values()) == {"A"} and changed_frames(base, r) > 0)
        unchanged("one mod", r)
        r = Run(w, "replay", args, on="A")
        check("textures", "a replay draws the ones that settings.txt has on", set(r.pictures.values()) == {"A"})
        for name, on, pack, under in (("order", "A | B", None, "A"), ("pack", "B", "base", "the pack")):
            r = Run(w, name, args, set_on=on, pack=pack)
            wrong = {k: v for k, v in r.pictures.items() if v != ("B" if k in halves else under)}
            check("textures", f"{'the later mod' if name == 'order' else 'a mod'} wins over {under}: "
                  f"{sum(v == 'B' for v in r.pictures.values())} of {len(r.pictures)} pictures are B's",
                  len(set(r.pictures.values())) == 2 and not wrong)
            unchanged(name, r)
        r = Run(w, "order2", args, set_on="B | A")
        check("textures", "with B then A, all are A's", set(r.pictures.values()) == {"A"}
              and "mod B: a later mod has" in r.text)
        indexed = [p for p in half if len([x for x in p.stem.split("_") if len(x) == 16]) == 2]
        if indexed:
            c = make_mod(w, "Any palette", {}) / "textures"
            c.mkdir()
            for p in indexed:
                part = p.stem.split("_")
                part[-2] = "$"
                shutil.copy(b / "textures" / p.name, c / ("_".join(part) + ".png"))
            r = Run(w, "any", args, set_on="Any palette", pack="base")
            check("textures", 'a "$" in a mod wins over an exact name in the pack',
                  "Any palette" in r.pictures.values() and "the pack" in r.pictures.values())
        both = make_mod(w, "Both", {LOGOS: tinted(logos, 0x55)})
        only = Run(w, "files", args, set_on="Both", end=240)
        shutil.copytree(a / "textures", both / "textures")
        r = Run(w, "both", args, set_on="Both | A", end=240)
        check("textures", "textures are not in the digest or the log of a mod with files",
              only.digest() and r.digest() == only.digest() and r.log == only.log)

        e = make_mod(w, "Damaged", {}) / "textures"
        shutil.copytree(a / "textures" / "a folder", e)
        for i, p in enumerate(sorted(e.iterdir())):
            data = p.read_bytes()
            p.write_bytes([data[:len(data) // 2], b"", b"not a picture", data[:16] + b"\0\0\xff\xff" + data[20:]][i % 4])
        (e / "my picture.png").write_bytes(b"x")
        make_pictures(w / "outside", dumped, green)
        link_folder(e / "linked", w / "outside")
        link_folder(make_mod(w, "Linked textures", {}) / "textures", w / "outside")
        r = Run(w, "damaged", args, set_on="Damaged | Linked textures")
        why = re.findall(r"^\[textures\] Damaged/textures/.+: (.+)\. The game's own texture is drawn\.", r.text, re.M)
        check("textures", f"damaged pictures: {len(why)} lines, and every frame is the game's own", same(base, r) and len(why) > 5)
        check("textures", "a link in the textures folder is not used", "Damaged: not used: linked: it is a link" in r.text)
        check("textures", "a textures folder that is a link is not used", r.says("Linked textures: not used: textures"))
        check("textures", "a name that is not a texture's is left out", "(my picture.png)" in r.text)
        check("textures", "nothing from outside the mod is drawn", not r.pictures)

    if "packs" in cases:
        test_packs(args, disc)
    if "text" in cases:
        test_text(args, disc)

    print("all passed" if not bad else f"{bad} FAILED")
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
