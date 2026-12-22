#!/usr/bin/env python3
"""Texts for a mod (docs/mods.md, "Change the text"), with your own disc image.

  python tools/text_files.py list                  # two files in build/text: the game's texts, and one to fill in
  python tools/text_files.py check "mods/My mod"   # what the game would refuse, or could not show

game-texts.txt has the game's own English texts, to read while you work. It is game data: never commit,
share or attach it. new-texts.txt has the keys only. Put your copy of it in the `text` folder of
your mod. A text mod is for your own use only: you must not share it. The disc image is only read.
"""
import argparse, collections, glob, pathlib, re, struct, sys

import pack_files
from test_mods import ROOT, Disc

OUT = ROOT / "build" / "text"
MARK = "# GAME DATA: the game's own texts. Never commit, share or attach this file."
NEW_ROW = 0xFFFFFFFF
ICONS = {"icon": (0x6018, {4, 5, 6, 9, 10, 11, 14, 15, 17, 18}), "wide icon": (0x6030, {0, 2, 7, 12})}
FONTS = {"Rounded": "rounded/font_western.bin", "Droid Sans": "font_western.bin"}
KEY = re.compile(r"[0-9A-Za-z_]{1,16}")
# What the game shows in each place: its name, and the rows (0: as many as its own text has). The same
# as in src/mod_packs.cpp.
Place = collections.namedtuple("Place", "name rows")
TALK, CUTSCENE, BRIEFING, FILM, RESULTS, MENUS = (Place(*p) for p in (
    ("the talk box", 3), ("a cutscene", 3), ("a briefing", 4), ("a film", 2), ("the results", 0), ("the menus", 0)))

Table = collections.namedtuple("Table", "file at place size rows")  # rows: [(key or "", codes of the English text)]


def u32(b, at):
    return struct.unpack_from(">I", b, at)[0]


# ---- the disc ----

def read_table(b):
    if b[:4] != b"SELT" or u32(b, 8) != 2:
        sys.exit("a text table is not as docs/dev/text.md describes it")
    rows = []
    for i in range(u32(b, 4)):
        at = 16 + 24 * i
        key = b[at:at + 16].split(b"\0")[0].decode("latin-1")
        text, codes = u32(b, at + 20), []
        while text and (v := u32(b, text)):
            codes.append(v)
            text += 4
        rows.append((key if KEY.fullmatch(key) else "", codes))
    return rows


def tables(disc):
    out = []

    def walk(file, b, at, in_pack):
        if b[:4] == b"SELT":
            place = (CUTSCENE if in_pack else TALK) if file.startswith("fpc/s_") else BRIEFING if file.startswith("fpc/b") \
                else FILM if file.startswith("movie/") else RESULTS if file.startswith("fpc/res") else MENUS
            out.append(Table(file, at, place, len(b), read_table(b)))
            return
        if len(b) < 32 or (b[:4] != b"NPAC" and u32(b, 0) > pack_files.MAX_ENTRIES):
            return
        try:
            datas = pack_files.split("", b)[0]
        except pack_files.Bad:
            return
        for i, d in enumerate(datas):
            walk(file, d, at + (i,), in_pack or b[:4] != b"NPAC")

    for file in sorted(disc.files):
        if file.endswith(".fpc"):
            for i, d in enumerate(pack_files.fpc(disc.file(file))):
                walk(file, d, (i,), False)
    return out


def split_speaker(codes):
    """(the codes before the text, the text)"""
    n = 0
    if codes and codes[0] >> 16 == 0xA000:
        n = 2 if codes[1:2] == [NEW_ROW] else 1
    return codes[:n], codes[n:]


# ---- texts as a person writes them ----

def to_text(codes):
    """The rows of codes in the form of a mod's file. A few that a mod cannot have become {letter ...}."""
    rows, row = [], ""
    for v in codes:
        if v == NEW_ROW:
            rows.append(row)
            row = ""
        elif v >> 16 == 0xC000:
            c = chr(v >> 8 & 255).encode("latin-1").decode("cp1252") if not v & 255 and v >> 8 & 255 >= 32 \
                else f"{{letter {v & 0xFFFF:04x}}}"
            row += "\\" + c if c in ("{", "\\") or (c in "[#" and not row) else c
        else:
            name = next((k for k, (kind, _) in ICONS.items() if kind == v >> 16), "code %x" % (v >> 16))
            row += f"{{{name} {v & 0xFFFF}}}"
    rows.append(row)
    return "".join((r if r.strip(" ") else r + "\\") + "\n" for r in rows)


def to_codes(row):
    """The codes of one row, or a sentence that says what is wrong."""
    out, i = [], 0
    while i < len(row):
        c = row[i]
        if c == "{":
            m = re.compile(r"\{(icon|wide icon) ([0-9]{1,2})\}").match(row, i)
            if not m or int(m[2]) not in ICONS[m[1]][1]:
                return "after { it needs an icon that the game has, for example {icon 4}. For the character itself, write \\{"
            out.append(ICONS[m[1]][0] << 16 | int(m[2]))
            i = m.end()
            continue
        if c == "\\":
            i += 1
            if i == len(row):
                break
            c = row[i]
        try:
            b = c.encode("cp1252")[0] if ord(c) >= 32 and ord(c) != 127 else 0
        except UnicodeEncodeError:
            b = 0
        if not b:
            return "it has a tab" if c == "\t" else f"the game's font does not have the character U+{ord(c):04X}"
        out.append(0xC0000000 | b << 8)
        i += 1
    return out


Text = collections.namedtuple("Text", "file key line codes")


def parse(data):
    """([Text], [(line, problem)]) of a mod's file, by the rules of src/mod_text.cpp."""
    if len(data) > 4 << 20:
        return [], [(0, "it is larger than 4 MB")]
    try:
        s = data.decode("utf-8")
    except UnicodeDecodeError:
        s = "\0"
    if "\0" in s:
        return [], [(0, "it is not a UTF-8 text file")]
    texts, problems, now, orphan = [], [], None, False
    lines = s.removeprefix("\ufeff").split("\n")
    for n, line in enumerate(lines, 1):
        line = line.removesuffix("\r")
        if line.startswith("#"):
            continue
        if line.startswith("["):
            m = re.fullmatch(r"\[(?:([^:]*):)?([^:]*)\][ \t]*", line)
            file, key = ((m[1] or "").strip(" \t").lower(), m[2].strip(" \t")) if m else ("", "")
            now = {"file": file, "key": key, "line": n, "codes": None, "empty": 0, "bad": False}
            texts.append(now)
            if not KEY.fullmatch(key) or (m[1] is not None and not file):
                problems.append((n, "this is not a heading, for example [0000_0000001]. For a row that starts with [, write \\["))
                now["bad"] = True
            continue
        if not line.strip(" \t"):
            if now:
                now["empty"] += 1
            continue
        if not now:
            if not orphan:
                problems.append((n, "the text before the first heading has no key"))
            orphan = True
            continue
        if now["bad"]:
            continue
        got = to_codes(line)
        if isinstance(got, str):
            problems.append((n, got))
            now["bad"] = True
            continue
        now["codes"] = got if now["codes"] is None else now["codes"] + [NEW_ROW] * (now["empty"] + 1) + got
        now["empty"] = 0
        if len(now["codes"]) > 4000:
            problems.append((n, "the text is too long"))
            now["bad"] = True
    out, first = [], {}
    for t in texts:
        if t["bad"] or t["codes"] is None:
            continue
        at = first.setdefault((t["file"], t["key"]), t["line"])
        if at != t["line"]:
            problems.append((t["line"], f"the file has {t['key']} in line {at} too"))
        else:
            out.append(Text(t["file"], t["key"], t["line"], t["codes"]))
    return out, sorted(problems, key=lambda p: p[0])


# ---- widths ----

def font_widths(path):
    """The widths of 0x20 to 0xFF in one of the port's fonts, which are packed as the console's are."""
    b = path.read_bytes()
    size, links, chunks = struct.unpack(">3I", b[4:16])
    out, at, bits, left = bytearray(), 16, 0, 0
    while len(out) < size:
        if not left:
            bits, left = u32(b, at), 32
            at += 4
        if bits >> 31:
            out.append(b[chunks])
            chunks += 1
        else:
            v = b[links] << 8 | b[links + 1]
            links += 2
            n = (v >> 12) + 2
            if n == 2:
                n = b[chunks] + 18
                chunks += 1
            for _ in range(n):
                out.append(out[-(v & 0xFFF) - 1])
        bits, left = bits << 1 & 0xFFFFFFFF, left - 1
    table = out[34] << 8 | out[35]
    return out[table:table + 224]


def shape(text, widths):
    """(rows, the width of the widest)"""
    rows = [0]
    for v in text:
        if v == NEW_ROW:
            rows.append(0)
        else:
            rows[-1] += v >> 16 & 255 if v >> 16 != 0xC000 else 24 if v & 255 else widths[(v >> 8 & 255) - 32]
    return len(rows), max(rows)


# ---- the commands ----

def write(name, text):
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / name).write_text(text, encoding="utf-8", newline="\n")
    print(f"{(OUT / name).relative_to(ROOT)}: {len(text.encode())} bytes")


def list_texts(disc):
    by_key = collections.defaultdict(list)
    found = tables(disc)
    for t in found:
        for key, codes in t.rows:
            if key and codes:
                by_key[key].append((t.file, codes))
    widths = font_widths(ROOT / "gcn-recomp" / "fonts" / FONTS["Rounded"])
    game = [MARK, "# To write your own, use new-texts.txt, and keep this file open beside it.", ""]
    new = ["# Write each new text below its key. A key with nothing below it keeps the game's text.",
           "# Do not copy the game's own texts into this file.", ""]
    done, keys = set(), 0
    for t in found:
        mine = []
        for key, codes in t.rows:
            if not key or not codes:
                continue
            same = all(c == codes for _, c in by_key[key])
            head = key if same else f"{t.file} : {key}"
            if head in done:
                continue
            done.add(head)
            mine.append((head, codes))
        if not mine:
            continue
        title = f"# ---- {t.file}, {t.place.name}"
        for f in game, new:
            f += [title, ""]
        for head, codes in mine:
            before, text = split_speaker(codes)
            rows, width = shape(text, widths)
            about = f"# rows: {rows}, width: {width}" + (f", speaker: {before[0] & 0xFFFF}" if before else "")
            game += [about, f"[{head}]", to_text(text)]
            new += [about, f"[{head}]", ""]
            keys += 1
    write("game-texts.txt", "\n".join(game))
    write("new-texts.txt", "\n".join(new))
    print(f"{len(found)} tables, {keys} texts. game-texts.txt is game data. Do not share it, or a mod with texts.")
    return 0


def check(disc, mod):
    folder = mod / "text"
    files = sorted(p for p in folder.rglob("*") if p.is_file()) if folder.is_dir() else []
    if not files:
        sys.exit(f"{folder} has no files")
    said = collections.Counter()

    def say(kind, path, line, what):
        said[kind] += 1
        print(f"{path.relative_to(folder)}{f', line {line}' if line else ''}: {what}")

    texts = {}
    for p in files:
        if p.suffix.lower() != ".txt":
            say("not used", p, 0, "it is not a .txt file")
            continue
        data = p.read_bytes()
        if MARK.encode() in data:
            say("the game's own", p, 0, "this is the file with the game's texts. Do not share it")
        got, problems = parse(data)
        for line, why in problems:
            say("not used", p, line, why)
        for t in got:
            if (t.file, t.key) in texts:
                say("not used", p, t.line, f"{texts[t.file, t.key][0].relative_to(folder)} has {t.key} too")
            else:
                texts[t.file, t.key] = p, t
    widths = {name: font_widths(ROOT / "gcn-recomp" / "fonts" / f) for name, f in FONTS.items()}
    found = tables(disc)
    widest = collections.Counter()
    for t in found:
        for _, codes in t.rows:
            if codes:
                for font, w in widths.items():
                    widest[t.place, font] = max(widest[t.place, font], shape(split_speaker(codes)[1], w)[1])
    seen, told, left = set(), set(), set()
    for t in found:
        size, changed = 16 + 24 * len(t.rows), False
        for key, codes in t.rows:
            hit = next((k for k in ((t.file.lower(), key), ("", key)) if k in texts), None) if key and codes else None
            before, own = split_speaker(codes)
            if codes:
                size += 4 * (len(before) + len(texts[hit][1].codes if hit else own) + 1)
            if not hit:
                left.add(key) if key and codes else None
                continue
            seen.add(hit)
            changed = True
            if hit in told:
                continue
            p, new = texts[hit]
            rows, most = shape(new.codes, widths["Rounded"])[0], max(t.place.rows, shape(own, widths["Rounded"])[0])
            wide = [f for f, w in widths.items() if shape(new.codes, w)[1] > widest[t.place, f]]
            if rows > most:
                say("too long", p, new.line, f"it has {rows} rows, and {t.place.name} shows {most}")
            if wide:
                over = max(shape(new.codes, widths[f])[1] / widest[t.place, f] for f in wide)
                say("too long", p, new.line, f"a row is {over * 100 - 100:.0f}% longer than the longest of the game in {t.place.name}")
            if new.codes == own and any(v >> 16 == 0xC000 and chr(v >> 8 & 255).isalpha() for v in own):
                say("the game's own", p, new.line, f"{new.key} is the same as the game's own text")
            if rows > most or wide or new.codes == own:
                told.add(hit)
        if changed and size > t.size:
            said["not used"] += 1
            print(f"{t.file}/{'/'.join(map(str, t.at))}: its texts are {size - t.size} bytes too large together, so none of them is used there")
    for k, (p, t) in texts.items():
        if k not in seen:
            say("not used", p, t.line, f"{t.file or 'the game'} has no text with the key {t.key}")
    print(f"{len(seen)} new texts. {len(left)} keys keep the game's text in one place or more.")
    print(", ".join(f"{k}: {v}" for k, v in sorted(said.items())) or "No problems.")
    return bool(said)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["list", "check"])
    ap.add_argument("mod", nargs="?", type=pathlib.Path, help="for check: the mod's folder, which has the folder text in it")
    ap.add_argument("--iso", type=pathlib.Path)
    args = ap.parse_args()
    if args.what == "check" and not args.mod:
        ap.error("give the mod's folder")
    if args.iso is None:
        images = [p for e in ("iso", "ciso") for p in glob.glob(str(ROOT / "rom" / f"*.{e}"))]
        if not images:
            sys.exit("no disc image in rom/: give one with --iso")
        args.iso = images[0]
    disc = Disc(args.iso)
    return list_texts(disc) if args.what == "list" else check(disc, args.mod)


if __name__ == "__main__":
    sys.exit(main())
