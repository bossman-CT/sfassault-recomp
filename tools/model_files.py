#!/usr/bin/env python3
"""Turn the game's 3D models into glTF files and back, from your own disc image (docs/models.md).

  python tools/model_files.py list nud_pack_24.pac           # the models of a pack
  python tools/model_files.py export nud_pack_24.pac/3       # one model, to build/models/ as .glb
  python tools/model_files.py build changed.glb --base nud_pack_24.pac/3
  python tools/model_files.py check                          # every model of the disc: read, write, compare

A .glb is one file with the model and its pictures; Blender opens and saves it. `build` takes the
game's own model as the base: a mesh that did not change stays as it is, byte for byte, and a new one
takes its material from the mesh of the base that its material's name gives ("mesh3").

The disc image is only read. What the tool writes is game data, or made from it: it goes below build/
and must never be committed or shared. The format is in docs/dev/models.md.
"""
import argparse, collections, copy, glob, json, math, pathlib, re, struct, sys, zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "models"
MAX_JOINTS, MAX_WEIGHTS, MAX_COUNT = 8, 4, 0xFFFF  # of a mesh; of a vertex; of an index's 16 bits
EXTRAS = (24, 24, 8, 8)  # a material's blocks: the size of the texture, its speed, and two more kinds


class Bad(Exception):
    pass


def u32(b, at):
    return struct.unpack_from(">I", b, at)[0]


def u16(b, at):
    return struct.unpack_from(">H", b, at)[0]


def pad(b, n=32):
    return b + bytes(-len(b) % n)


# ---- the game's model ----

class Mesh:
    """One mesh: its own 128 bytes, the vertex data by kind, and the triangle strips.

    A corner of a strip is a tuple of indices, one for each kind of data the mesh has: position,
    normal, colour, then each set of texture coordinates.
    """
    def __init__(self):
        self.head = bytes(128)
        self.pos, self.nrm, self.col, self.uvs = [], [], [], []
        self.uv_kinds = []         # the last two bytes of each set's entry
        self.materials = []        # 32 bytes each
        self.extras = []           # for each material, None or its blocks (EXTRAS)
        self.strips = []
        self.skin = None           # (8 joint numbers, [4 weights], [4 places in those 8])
        self.skin_tail = b""
        self.state = 0             # bytes of room for the game's commands
        self.shape = None          # (positions, normals) of its other shape, an open mouth

    @property
    def joints(self):
        return [j for j in self.skin[0] if j != 0xFF]

    def kinds(self):
        """Which data the corners index, in their order: (name, the data)."""
        out = [("pos", self.pos)]
        if self.nrm:
            out.append(("nrm", self.nrm))
        if self.col:
            out.append(("col", self.col))
        return out + [(f"uv{i}", uv) for i, uv in enumerate(self.uvs)]

    def triangles(self):
        """Each as three corners, anticlockwise when seen from the front, as glTF has them too.

        Without the ones that are a line or a point, which the strips have to get from one place to another.
        """
        places = {}
        rows = zip(self.pos, *(self.skin[1:] if self.skin else ()), *(self.shape[:1] if self.shape else ()))
        at = [places.setdefault(v, len(places)) for v in rows]
        for s in self.strips:
            for i in range(len(s) - 2):
                a, b, c = s[i:i + 3]
                if at[a[0]] != at[b[0]] and at[b[0]] != at[c[0]] and at[a[0]] != at[c[0]]:
                    yield (a, c, b) if i & 1 else (a, b, c)


class Model:
    def __init__(self):
        self.minor, self.sphere, self.meshes = 3, (0.0, 0.0, 0.0, 0.0), []


def floats(b, at, count, each):
    if at + 4 * count * each > len(b):
        raise Bad("vertex data past the end")
    v = struct.unpack_from(f">{count * each}f", b, at)
    return [v[i:i + each] for i in range(0, len(v), each)]


def read_strips(b, at, size, kinds):
    if at + size > len(b):
        raise Bad("strips past the end")
    end, out = at + size, []
    while at < end and b[at]:
        if b[at] != 0x98:
            raise Bad(f"a primitive of kind {b[at]:#x}")
        n = u16(b, at + 1)
        at += 3
        if at + 2 * n * len(kinds) > end:
            raise Bad("a strip past the end")
        v = struct.unpack_from(f">{n * len(kinds)}H", b, at)
        strip = [v[i:i + len(kinds)] for i in range(0, len(v), len(kinds))]
        for k, (name, data) in enumerate(kinds):
            if data and n and max(c[k] for c in strip) >= len(data):
                raise Bad(f"an index past the end of {name}")
        out.append(strip)
        at += 2 * n * len(kinds)
    if any(b[at:end]):
        raise Bad("data after the strips")
    return out


def read_model(b):
    if len(b) < 32 or b[:4] != b"NUDC" or b[8] != 4 or b[9] > 3:
        raise Bad("it is not a model of this game")
    if u32(b, 4) != len(b):
        raise Bad("its size is not the one in its header")
    model = Model()
    model.minor = b[9]
    model.sphere = struct.unpack_from(">4f", b, 16)
    if 32 + 128 * u16(b, 10) > len(b):
        raise Bad("meshes past the end")
    try:
        for i in range(u16(b, 10)):
            model.meshes.append(read_mesh(b, 32 + 128 * i, model.minor))
    except struct.error:
        raise Bad("data past the end")
    return model


def read_shape(b):
    """A model that is only another shape of the one before it: [(positions, normals)] for each mesh, or None.

    The disc has it without what comes after those, but with the size that it had.
    """
    if len(b) < 32 or b[:4] != b"NUDC" or b[8] != 4 or u32(b, 4) <= len(b):
        return None
    try:
        return [(floats(b, u32(b, m + 96), u16(b, m + 100), 3), floats(b, u32(b, m + 104), u16(b, m + 108), 3))
                for m in range(32, 32 + 128 * u16(b, 10), 128)]
    except (Bad, struct.error):
        return None


def add_shape(model, shape):
    """Give the model its other shape, if it is one of this model."""
    if shape is None or [(len(p), len(n)) for p, n in shape] != [(len(x.pos), len(x.nrm)) for x in model.meshes]:
        return False
    for x, s in zip(model.meshes, shape):
        x.shape = s
    return True


def shape_model(model):
    """The other shape as a model of its own, complete, which is what the game needs of it and more."""
    out = Model()
    out.minor, out.sphere = model.minor, model.sphere
    for x in model.meshes:
        y = copy.copy(x)
        y.pos, y.nrm = x.shape
        out.meshes.append(y)
    return out


def read_mesh(b, m, minor):
    x = Mesh()
    x.head = b[m:m + 128]
    x.pos = floats(b, u32(b, m + 96), u16(b, m + 100), 3)
    x.nrm = floats(b, u32(b, m + 104), u16(b, m + 108), 3)
    at, n = u32(b, m + 112), u16(b, m + 116)
    x.col = [tuple(b[at + 4 * k:at + 4 * k + 4]) for k in range(n)]
    if at + 4 * n > len(b) and n:
        raise Bad("colours past the end")
    for k in range(b[m + 26]):
        e = u32(b, m + 28) + 8 * k
        x.uvs.append(floats(b, u32(b, e), u16(b, e + 4), 2))
        x.uv_kinds.append(b[e + 6:e + 8])
    if minor == 3:
        for k in range(b[m + 27]):
            e = u32(b, m + 32) + 32 * k
            x.materials.append(b[e:e + 32])
            s = u32(b, e + 20)
            size = sum(n for i, n in enumerate(EXTRAS) if u32(b, e + 16) >> i & 1)
            if s and s + size > len(b):
                raise Bad("a material's extras past the end")
            x.extras.append(b[s:s + size] if s else None)
    if u32(b, m + 120):
        x.state = u16(b, m + 124)
    s = u32(b, m + 36)
    if s:
        n = u16(b, s + 532)
        if u16(b, s + 540) != n or n != len(x.pos):
            raise Bad("weights that do not fit the positions")
        at = u32(b, s + 536)
        v = struct.unpack_from(f">{4 * n}H", b, at)
        x.skin = (tuple(b[s:s + 8]), floats(b, u32(b, s + 528), n, 4), [v[i:i + 4] for i in range(0, len(v), 4)])
        x.skin_tail = b[s + 544:s + 560]
    x.strips = read_strips(b, u32(b, m + 88), u32(b, m + 92), [(k, d) for k, d in x.kinds()])
    return x


def pack_floats(rows):
    flat = [v for r in rows for v in r]
    return struct.pack(f">{len(flat)}f", *flat)


def write_model(model):
    """The file, laid out as the game's own files of version 4.3 are."""
    if model.minor != 3:
        raise Bad("this model has an older version: the tool can only read it")
    n = len(model.meshes)
    out = bytearray(pad(bytes(32 + 128 * n)))

    def put(data, align=32):
        out.extend(bytes(-len(out) % align))
        at = len(out)
        out.extend(data)
        return at

    for i, x in enumerate(model.meshes):
        head = bytearray(x.head)
        dl = b"".join(struct.pack(">BH", 0x98, len(s)) + struct.pack(f">{len(s) * len(s[0])}H", *[v for c in s for v in c])
                      for s in x.strips)
        dl = pad(dl)
        struct.pack_into(">II", head, 88, put(dl), len(dl))
        struct.pack_into(">IH", head, 96, put(pack_floats(x.pos)), len(x.pos))
        struct.pack_into(">IH", head, 104, put(pack_floats(x.nrm)), len(x.nrm))
        struct.pack_into(">IH", head, 112, put(bytes(v for c in x.col for v in c)), len(x.col))
        uvs = [(put(pack_floats(uv)), len(uv)) for uv in x.uvs]
        struct.pack_into(">IH", head, 120, put(bytes(x.state)) if x.state else 0, x.state)
        head[26], head[27] = len(x.uvs), len(x.materials)
        struct.pack_into(">I", head, 28, put(b"".join(struct.pack(">IH", *uv) + k for uv, k in zip(uvs, x.uv_kinds))) if uvs else 0)
        struct.pack_into(">I", head, 36, 0)
        if x.skin:
            names, weights, places = x.skin
            a = put(pack_floats(weights), 8)
            p = put(struct.pack(f">{4 * len(places)}H", *[v for q in places for v in q]), 8)
            struct.pack_into(">I", head, 36, put(bytes(names) + bytes(520) + struct.pack(">IHH", a, len(weights), 0x0404) +
                                                 struct.pack(">IHH", p, len(places), 0x0204) + x.skin_tail, 8))
        moves = [put(s, 8) if s else 0 for s in x.extras]
        struct.pack_into(">I", head, 32, put(b"".join(q[:20] + struct.pack(">I", s) + q[24:] for q, s in zip(x.materials, moves)), 8)
                         if x.materials else 0)
        out[32 + 128 * i:160 + 128 * i] = head
    out.extend(bytes(-len(out) % 32))
    out[:32] = struct.pack(">4sIBBHI4f", b"NUDC", len(out), 4, model.minor, n, 0, *model.sphere)
    return bytes(out)


# ---- pictures ----

P1, P2, P3, P4, P5 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9, 0x85EBCA77C2B2AE63, 0x27D4EB2F165667C5
M64 = (1 << 64) - 1


def xxh64(b):
    """The hash in a texture pack's file names."""
    def rol(x, r):
        return (x << r | x >> 64 - r) & M64

    def turn(a, i):
        return rol(a + i * P2 & M64, 31) * P1 & M64
    n, at = len(b), len(b) // 32 * 32
    if at:
        v = [P1 + P2 & M64, P2, 0, -P1 & M64]
        w = struct.unpack_from(f"<{at // 8}Q", b)
        for i in range(0, len(w), 4):
            v = [turn(v[0], w[i]), turn(v[1], w[i + 1]), turn(v[2], w[i + 2]), turn(v[3], w[i + 3])]
        x = sum(rol(a, r) for a, r in zip(v, (1, 7, 12, 18))) & M64
        for a in v:
            x = (x ^ turn(0, a)) * P1 + P4 & M64
    else:
        x = P5
    x = x + n & M64
    while at + 8 <= n:
        x, at = rol(x ^ turn(0, int.from_bytes(b[at:at + 8], "little")), 27) * P1 + P4 & M64, at + 8
    if at + 4 <= n:
        x, at = rol(x ^ int.from_bytes(b[at:at + 4], "little") * P1 & M64, 23) * P2 + P3 & M64, at + 4
    for c in b[at:]:
        x = rol(x ^ c * P5 & M64, 11) * P1 & M64
    x = (x ^ x >> 33) * P2 & M64
    x = (x ^ x >> 29) * P3 & M64
    return x ^ x >> 32


def rgb565(v):
    r, g, b = v >> 11, v >> 5 & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255)


def rgb5a3(v):
    if v & 0x8000:
        return tuple((c << 3 | c >> 2) for c in (v >> 10 & 31, v >> 5 & 31, v & 31)) + (255,)
    a = v >> 12 & 7
    return tuple(c * 17 for c in (v >> 8 & 15, v >> 4 & 15, v & 15)) + (a << 5 | a << 2 | a >> 1,)


def ia8(v):
    return (v & 255,) * 3 + (v >> 8,)


# The file's code: the GX format, the size of a tile, bits for each texel.
FORMATS = {1: (4, 4, 4, 16), 2: (5, 4, 4, 16), 3: (6, 4, 4, 32), 4: (14, 8, 8, 4), 5: (8, 8, 8, 4), 6: (9, 8, 4, 8),
           10: (1, 8, 4, 8), 11: (3, 4, 4, 16)}


class Picture:
    """One texture of a .nut file."""
    def __init__(self, b, at):
        total, pal, size, head = u32(b, at), u32(b, at + 4), u32(b, at + 8), u16(b, at + 12)
        if total < 48 or at + total > len(b) or head + size + pal > total:
            raise Bad("a texture past the end")
        self.colours, self.levels, self.pal_kind, self.kind = u16(b, at + 14), b[at + 17], b[at + 18], b[at + 19]
        self.w, self.h = u16(b, at + 20), u16(b, at + 22)
        gidx = b.find(b"GIDX", at, at + head)
        self.id = u32(b, gidx + 8) if gidx >= 0 else 0
        self.texels, self.palette = b[at + head:at + head + size], b[at + head + size:at + head + size + pal]

    @property
    def readable(self):
        return self.w and self.h and self.texels and self.kind in FORMATS

    def top(self):
        _, tw, th, bits = FORMATS[self.kind]
        return self.texels[:((self.w + tw - 1) // tw) * ((self.h + th - 1) // th) * tw * th * bits // 8]

    def names(self):
        """The file names in a texture pack, without the ending: two for a palette of 32 bits."""
        top, gx = self.top(), FORMATS[self.kind][0]
        stem = f"tex1_{self.w}x{self.h}{'_m' if self.levels > 1 else ''}_{xxh64(top):016x}"
        if not self.palette:
            return [f"{stem}_{gx}"]
        used = top if self.kind == 6 else [v for c in set(top) for v in (c >> 4, c & 15)]
        lo, hi = 2 * min(used), 2 * max(used) + 2
        halves = [self.palette] if self.pal_kind != 3 else [self.palette[:2 * self.colours], self.palette[2 * self.colours:]]
        return [f"{stem}_{xxh64(p[lo:hi]):016x}_{gx}" for p in halves]

    def rgba(self):
        b, (_, tw, th, bits) = self.top(), FORMATS[self.kind]
        w, h = self.w, self.h
        out = bytearray(4 * w * h)
        if self.kind in (5, 6):
            n = len(self.palette) // (4 if self.pal_kind == 3 else 2)
            v = struct.unpack_from(f">{len(self.palette) // 2}H", self.palette)
            if self.pal_kind == 3:  # green and red, then alpha and blue
                table = [(v[i] & 255, v[i] >> 8, v[n + i] & 255, v[n + i] >> 8) for i in range(n)]
            else:
                table = [{1: rgb565, 2: rgb5a3, 11: ia8}[self.pal_kind](x) for x in v]
            table = [bytes(c) for c in table] + [bytes(4)] * (256 - n)
        at = 0
        for ty in range(0, h, th):
            for tx in range(0, w, tw):
                tile = b[at:at + tw * th * bits // 8]
                at += len(tile)
                if self.kind == 4:
                    texels = self.blocks(tile)
                elif self.kind == 5:
                    texels = [table[c >> s & 15] for c in tile for s in (4, 0)]
                elif self.kind == 6:
                    texels = [table[c] for c in tile]
                elif self.kind == 10:
                    texels = [bytes((c,) * 4) for c in tile]
                elif self.kind == 3:
                    texels = [bytes((tile[2 * i + 1], tile[32 + 2 * i], tile[33 + 2 * i], tile[2 * i])) for i in range(16)]
                else:
                    make = {1: rgb565, 2: rgb5a3, 11: ia8}[self.kind]
                    texels = [bytes(make(v)) for v in struct.unpack(f">{len(tile) // 2}H", tile)]
                wide = min(tw, w - tx)
                for y in range(min(th, h - ty)):
                    o = 4 * ((ty + y) * w + tx)
                    out[o:o + 4 * wide] = b"".join(texels[y * tw:y * tw + wide])
        return bytes(out)

    @staticmethod
    def blocks(tile):
        """8x8 texels from four compressed blocks of 4x4."""
        out = [b""] * 64
        for k in range(4):
            a, b, bits = struct.unpack_from(">HHI", tile, 8 * k)
            p, q = rgb565(a), rgb565(b)
            if a > b:
                c = [p, q, tuple((5 * x + 3 * y) >> 3 for x, y in zip(p, q)), tuple((3 * x + 5 * y) >> 3 for x, y in zip(p, q))]
            else:
                mid = tuple((x + y) >> 1 for x, y in zip(p, q))
                c = [p, q, mid, mid[:3] + (0,)]
            c = [bytes(v[:3] + ((255,) if a > b or i < 3 else (0,))) for i, v in enumerate(c)]
            for i in range(16):
                out[(k >> 1) * 32 + (i >> 2) * 8 + (k & 1) * 4 + (i & 3)] = c[bits >> 30 - 2 * i & 3]
        return out


def png(w, h, rgba):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + rgba[4 * w * y:4 * w * (y + 1)] for y in range(h))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b"")


def pictures(b):
    if b[:4] != b"NUTC":
        return
    at = 32
    for _ in range(u16(b, 6)):
        p = Picture(b, at)
        yield p
        at += u32(b, at)


# ---- glTF ----

FLOAT, USHORT, UINT, UBYTE = 5126, 5123, 5125, 5121
COMPONENTS = {5120: ("b", 1), UBYTE: ("B", 1), 5122: ("h", 2), USHORT: ("H", 2), UINT: ("I", 4), FLOAT: ("f", 4)}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def mesh_colour(x):
    """The colour for new parts without one: the most common of the mesh."""
    return collections.Counter(x.col).most_common(1)[0][0] if x.col else (255, 255, 255, 255)


def finite(v):
    """A few texture places on the disc are not numbers. glTF does not take those."""
    return tuple(x if math.isfinite(x) else 0.0 for x in v)


def write_glb(model, title, images):
    """images: {texture number: (file name, PNG bytes)}"""
    g = {"asset": {"version": "2.0", "generator": "sfassault model_files.py"}, "scene": 0, "scenes": [{"nodes": []}],
         "nodes": [], "meshes": [], "materials": [], "accessors": [], "bufferViews": [], "buffers": [{}]}
    data = bytearray()

    def view(b, target=None):
        data.extend(bytes(-len(data) % 4))
        g["bufferViews"].append({"buffer": 0, "byteOffset": len(data), "byteLength": len(b), **({"target": target} if target else {})})
        data.extend(b)
        return len(g["bufferViews"]) - 1

    def accessor(rows, kind, code, **more):
        flat = [v for r in rows for v in r]
        a = {"bufferView": view(struct.pack(f"<{len(flat)}{COMPONENTS[code][0]}", *flat), None if kind == "MAT4" else 34962),
             "componentType": code, "count": len(rows), "type": kind, **more}
        g["accessors"].append(a)
        return len(g["accessors"]) - 1

    textures = {}

    def texture(number):
        if number not in images:
            return None
        if number not in textures:
            name, b = images[number]
            g.setdefault("samplers", [{"magFilter": 9729, "minFilter": 9987}])
            g.setdefault("images", []).append({"name": name, "mimeType": "image/png", "bufferView": view(b)})
            g.setdefault("textures", []).append({"source": len(g["images"]) - 1, "sampler": 0})
            textures[number] = len(g["textures"]) - 1
        return textures[number]

    numbers = sorted({j for x in model.meshes if x.skin for j in x.joints})
    skin = None
    if numbers:
        # The disc's model has the joints' numbers, not their places. A joint is put in the middle of
        # what moves with it, so that a program shows it at a useful place; `build` does not read it.
        middle = {}
        for x in model.meshes:
            for p, w, q in zip(x.pos, *x.skin[1:]) if x.skin else ():
                for f, k in zip(w, q):
                    if f > 0:
                        t = middle.setdefault(x.skin[0][k], [0.0] * 4)
                        for i in range(3):
                            t[i] += f * p[i]
                        t[3] += f
        place = {j: [round(v / t[3], 4) for v in t[:3]] if (t := middle.get(j)) else [0.0] * 3 for j in numbers}
        first = len(g["nodes"])
        g["nodes"] += [{"name": f"joint{j}", "translation": place[j]} for j in numbers]
        root = len(g["nodes"])
        g["nodes"].append({"name": "joints", "children": list(range(first, root))})
        g["scenes"][0]["nodes"].append(root)
        back = [(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1) for p in place.values()]
        g["skins"] = [{"joints": list(range(first, root)), "skeleton": root, "inverseBindMatrices": accessor(back, "MAT4", FLOAT)}]
        skin = {j: i for i, j in enumerate(numbers)}

    for i, x in enumerate(model.meshes):
        kinds = [k for k, _ in x.kinds()]
        corners, index = {}, []
        for t in x.triangles():
            index += [corners.setdefault(c, len(corners)) for c in t]
        if not index:
            continue

        def take(kind, d):
            k = kinds.index(kind)
            return [d[c[k]] for c in corners]
        rows = take("pos", x.pos)
        at = {"POSITION": accessor(rows, "VEC3", FLOAT, min=[min(r[k] for r in rows) for k in range(3)],
                                   max=[max(r[k] for r in rows) for k in range(3)])}
        if x.nrm:
            # glTF wants a length of 1. The game's few empty normals become one that points up.
            unit = [tuple(v / n for v in r) if (n := math.hypot(*r)) > 1e-6 else (0.0, 1.0, 0.0) for r in take("nrm", x.nrm)]
            at["NORMAL"] = accessor(unit, "VEC3", FLOAT)
        targets = {}
        if x.shape:
            far = [tuple(q - p for p, q in zip(x.pos[c[0]], x.shape[0][c[0]])) for c in corners]
            targets = {"targets": [{"POSITION": accessor(far, "VEC3", FLOAT, min=[min(r[k] for r in far) for k in range(3)],
                                                         max=[max(r[k] for r in far) for k in range(3)])}]}
            if x.nrm:
                k = kinds.index("nrm")
                other = [[v / n for v in r] if (n := math.hypot(*r)) > 1e-6 else u for r, u in
                         zip((x.shape[1][c[k]] for c in corners), unit)]
                targets["targets"][0]["NORMAL"] = accessor([tuple(q - p for p, q in zip(u, o)) for u, o in zip(unit, other)],
                                                           "VEC3", FLOAT)
        if x.col:
            at["COLOR_0"] = accessor(take("col", x.col), "VEC4", UBYTE, normalized=True)
        for n, k in enumerate(k for k, uv in enumerate(x.uvs) if uv):
            at[f"TEXCOORD_{n}"] = accessor([finite(v) for v in take(f"uv{k}", x.uvs[k])], "VEC2", FLOAT)
        if x.skin:
            names, weights, places = x.skin
            at["JOINTS_0"] = accessor([tuple(skin[names[q]] if f > 0 else 0 for f, q in zip(weights[c[0]], places[c[0]]))
                                       for c in corners], "VEC4", USHORT)
            at["WEIGHTS_0"] = accessor([weights[c[0]] for c in corners], "VEC4", FLOAT)
        faces = {"bufferView": view(struct.pack(f"<{len(index)}I", *index), 34963), "componentType": UINT, "count": len(index),
                 "type": "SCALAR"}
        g["accessors"].append(faces)
        ids = [u32(q, 4) for q in x.materials]
        shade = {"name": f"mesh{i}", "doubleSided": True, "pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": 1},
                 "extras": {"textures": [f"{v:08x}" for v in ids]}}
        if ids and (t := texture(ids[0])) is not None:
            shade["pbrMetallicRoughness"]["baseColorTexture"] = {"index": t}
        g["materials"].append(shade)
        g["meshes"].append({"name": f"mesh{i}", "primitives": [{"attributes": at, "indices": len(g["accessors"]) - 1,
                                                                "material": len(g["materials"]) - 1, **targets}],
                            **({"weights": [0], "extras": {"targetNames": ["shape"]}} if targets else {})})
        g["nodes"].append({"name": f"mesh{i}", "mesh": len(g["meshes"]) - 1, **({"skin": 0} if x.skin else {})})
        g["scenes"][0]["nodes"].append(len(g["nodes"]) - 1)
    g["asset"]["extras"] = {"base": title}
    data.extend(bytes(-len(data) % 4))
    g["buffers"][0]["byteLength"] = len(data)
    text = json.dumps({k: v for k, v in g.items() if v}, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    return struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(data)) + struct.pack("<I4s", len(text), b"JSON") + text + \
        struct.pack("<I4s", len(data), b"BIN\0") + bytes(data)


def times(a, b):
    """Two matrices as glTF writes them, by columns."""
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def node_matrix(n):
    if "matrix" in n:
        return n["matrix"]
    x, y, z, w = n.get("rotation", (0, 0, 0, 1))
    s, t = n.get("scale", (1, 1, 1)), n.get("translation", (0, 0, 0))
    r = (1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w), 1 - 2 * (x * x + z * z),
         2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y))
    return [r[0] * s[0], r[1] * s[0], r[2] * s[0], 0, r[3] * s[1], r[4] * s[1], r[5] * s[1], 0,
            r[6] * s[2], r[7] * s[2], r[8] * s[2], 0, *t, 1]


class Part:
    """The triangles of a .glb with one material: corners as tuples of values."""
    def __init__(self, material):
        self.material, self.triangles = material, []


# weights: ((joint, weight), ...); shape: (position, normal or None) in the other shape
Corner = collections.namedtuple("Corner", "pos nrm col uvs weights shape")


def read_glb(b, folder=None):
    """[Part], in the file's order, with every node's place applied."""
    if b[:4] == b"glTF":
        if struct.unpack_from("<I", b, 4)[0] != 2:
            raise Bad("it is not glTF 2.0")
        n = struct.unpack_from("<I", b, 12)[0]
        g, bin_at = json.loads(b[20:20 + n]), 20 + n
        chunk = b[bin_at + 8:bin_at + 8 + struct.unpack_from("<I", b, bin_at)[0]] if bin_at + 8 <= len(b) else b""
    else:
        g, chunk = json.loads(b), None
    extra = [e for e in g.get("extensionsRequired", ()) if e != "KHR_texture_transform"]
    if extra:
        raise Bad(f"it needs {', '.join(extra)}: export it without compression")
    buffers = []
    for x in g.get("buffers", ()):
        if "uri" not in x:
            buffers.append(chunk)
        elif x["uri"].startswith("data:") or folder is None:
            raise Bad("its data is inside a text file: export it as .glb")
        else:
            path = (folder / x["uri"]).resolve()
            if folder.resolve() not in path.parents:
                raise Bad("its data is outside its folder")
            buffers.append(path.read_bytes())

    def rows(i):
        a = g["accessors"][i]
        if "sparse" in a or "bufferView" not in a:
            raise Bad("it has sparse data, which this tool does not read")
        v = g["bufferViews"][a["bufferView"]]
        code, size = COMPONENTS[a["componentType"]]
        wide = WIDTH[a["type"]]
        step = v.get("byteStride", size * wide)
        at = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        src = buffers[v["buffer"]]
        if a["count"] and at + step * (a["count"] - 1) + size * wide > len(src):
            raise Bad("its data is not complete")
        out = [struct.unpack_from(f"<{wide}{code}", src, at + step * k) for k in range(a["count"])]
        if a.get("normalized") and code != "f":
            top = {"b": 127, "B": 255, "h": 32767, "H": 65535}[code]
            out = [tuple(v / top for v in r) for r in out]
        return out

    parts = []

    def visit(i, matrix, depth):
        n = g["nodes"][i]
        if depth > 100:
            raise Bad("its nodes are in a loop")
        matrix = times(matrix, node_matrix(n))
        if "mesh" in n:
            skinned = "skin" in n
            # A skinned mesh is where its joints put it, so its own node does not count.
            place = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] if skinned else matrix
            joints = [joint_number(g["nodes"][j].get("name", "")) for j in g["skins"][n["skin"]]["joints"]] if skinned else None
            for p in g["meshes"][n["mesh"]]["primitives"]:
                parts.append(read_part(g, p, rows, place, joints))
        for c in n.get("children", ()):
            visit(c, matrix, depth + 1)
    one = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    scenes = g.get("scenes") or [{"nodes": range(len(g.get("nodes", ())))}]
    for i in scenes[g.get("scene", 0)].get("nodes", ()):
        visit(i, one, 0)
    return parts


def joint_number(name):
    m = re.fullmatch(r"joint(\d+)", name)
    return int(m[1]) if m else name


def read_part(g, p, rows, m, joints):
    a = p["attributes"]
    pos = rows(a["POSITION"])
    n = len(pos)
    same = m == [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    c = [m[0:3], m[4:7], m[8:11]]
    cross = [[c[(k + 1) % 3][(r + 1) % 3] * c[(k + 2) % 3][(r + 2) % 3] - c[(k + 1) % 3][(r + 2) % 3] * c[(k + 2) % 3][(r + 1) % 3]
              for r in range(3)] for k in range(3)]
    mirror = sum(c[0][r] * cross[0][r] for r in range(3)) < 0
    nrm = rows(a["NORMAL"]) if "NORMAL" in a else None
    pos2 = nrm2 = None
    if p.get("targets"):
        t = p["targets"][0]
        pos2 = [tuple(x + y for x, y in zip(v, d)) for v, d in zip(pos, rows(t["POSITION"]))] if "POSITION" in t else pos
        if nrm and "NORMAL" in t:
            nrm2 = [tuple(x + y for x, y in zip(v, d)) for v, d in zip(nrm, rows(t["NORMAL"]))]
    if not same:
        pos, pos2 = ([tuple(m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r] for r in range(3)) for v in q] if q else None
                     for q in (pos, pos2))
        def turn(q):
            q = [tuple((-1 if mirror else 1) * sum(cross[k][r] * v[k] for k in range(3)) for r in range(3)) for v in q]
            return [tuple(x / s for x in v) if (s := math.hypot(*v)) else v for v in q]
        nrm, nrm2 = turn(nrm) if nrm else None, turn(nrm2) if nrm2 else None
    col = None
    if "COLOR_0" in a:
        col = [tuple(min(255, max(0, round(255 * x))) for x in v) + ((255,) if len(v) == 3 else ()) for v in rows(a["COLOR_0"])]
    sets = []
    while f"TEXCOORD_{len(sets)}" in a:
        sets.append(rows(a[f"TEXCOORD_{len(sets)}"]))
    weights = None
    if joints is not None and "JOINTS_0" in a:
        weights = [{} for _ in range(n)]
        k = 0
        while f"JOINTS_{k}" in a:
            for v, js, ws in zip(weights, rows(a[f"JOINTS_{k}"]), rows(a[f"WEIGHTS_{k}"])):
                for j, w in zip(js, ws):
                    if w > 0:
                        v[joints[j]] = v.get(joints[j], 0) + w
            k += 1
        weights = [tuple(sorted(v.items(), key=lambda q: (-q[1], str(q[0])))) for v in weights]
    corners = [Corner(pos[i], nrm[i] if nrm else None, col[i] if col else None, tuple(s[i] for s in sets),
                      weights[i] if weights else None, (pos2[i], nrm2[i] if nrm2 else None) if pos2 else None) for i in range(n)]
    index = [r[0] for r in rows(p["indices"])] if "indices" in p else list(range(n))
    if index and max(index) >= n:
        raise Bad("an index past the end of its vertices")
    mode = p.get("mode", 4)
    if mode == 4:
        t = [index[i:i + 3] for i in range(0, len(index) - 2, 3)]
    elif mode == 5:
        t = [(index[i], index[i + 1 + (i & 1)], index[i + 2 - (i & 1)]) for i in range(len(index) - 2)]
    elif mode == 6:
        t = [(index[0], index[i], index[i + 1]) for i in range(1, len(index) - 1)]
    else:
        raise Bad("it has points or lines, not only triangles")
    part = Part(g["materials"][p["material"]].get("name", "") if "material" in p else "")
    part.triangles = [tuple(corners[i] for i in (reversed(q) if mirror else q)) for q in t if len(set(q)) == 3]
    return part


# ---- a game model from triangles ----

def strips_of(triangles):
    """Triangle strips from triangles of any values that compare equal where they join."""
    edges = collections.defaultdict(list)
    for i, t in enumerate(triangles):
        for k in range(3):
            edges[t[k], t[(k + 1) % 3]].append(i)
    left, out = [True] * len(triangles), []

    def follow(a, b, take):
        """From the edge a->b of the last triangle: the one on its other side, and so on."""
        path, turn, used = [], False, set()
        while True:
            # The next triangle has this edge the other way round.
            e = (b, a) if not turn else (a, b)
            n = next((i for i in edges.get(e, ()) if left[i] and i not in used), None)
            if n is None:
                return path, used
            used.add(n)
            t = triangles[n]
            c = t[(t.index(e[0]) + 2) % 3]
            path.append(c)
            a, b, turn = b, c, not turn
            if len(path) >= take:
                return path, used

    for i in range(len(triangles)):
        if not left[i]:
            continue
        left[i] = False
        t, best = triangles[i], None
        for k in range(3):
            a, b, c = t[k], t[(k + 1) % 3], t[(k + 2) % 3]
            path, used = follow(b, c, MAX_COUNT - 3)
            if best is None or len(path) > len(best[1]):
                best = ([a, b, c], path, used)
        for n in best[2]:
            left[n] = False
        out.append(best[0] + best[1])
    return out


def split_by_joints(triangles):
    """Groups of triangles that need at most 8 joints each."""
    groups = []
    for t in triangles:
        need = {j for c in t for j, _ in c.weights}
        if len(need) > MAX_JOINTS:
            raise Bad(f"a triangle has {len(need)} joints, and the game takes {MAX_JOINTS}")
        g = next((g for g in groups if len(g[0] | need) <= MAX_JOINTS), None)
        if g is None:
            groups.append(g := (set(), []))
        g[0].update(need)
        g[1].append(t)
    return groups


def smooth(triangles):
    """A normal for each place, from the faces that meet at it."""
    total = collections.defaultdict(lambda: [0.0] * 3)
    for t in triangles:
        a, b, c = (q.pos for q in t)
        u, v = [y - x for x, y in zip(a, b)], [y - x for x, y in zip(a, c)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        for q in t:
            total[q.pos] = [x + y for x, y in zip(total[q.pos], n)]
    return {p: tuple(v / s for v in n) if (s := math.hypot(*n)) > 1e-12 else (0.0, 1.0, 0.0) for p, n in total.items()}


def single(v):
    """As the game holds it, so that equal numbers are found equal. No -0."""
    return tuple(x + 0.0 for x in struct.unpack(f">{len(v)}f", struct.pack(f">{len(v)}f", *v)))


def four(weights):
    """A vertex's four largest weights, with a sum of 1."""
    w = weights[:MAX_WEIGHTS]
    s = sum(x for _, x in w)
    return tuple((j, x / s) for j, x in w)


def make_mesh(base, triangles, say):
    """New meshes, more than one if the triangles need more joints or vertices than one can have."""
    if base.nrm and any(q.nrm is None for t in triangles for q in t):
        made = smooth(triangles)
        triangles = [tuple(q._replace(nrm=made[q.pos]) for q in t) for t in triangles]
        say("no normals: made smooth ones")
    if base.shape:
        if any(q.shape is None for t in triangles for q in t):
            say("no shape key: this mesh does not move with the voice")
            triangles = [tuple(q._replace(shape=(q.pos, q.nrm)) for q in t) for t in triangles]
        elif base.nrm and any(q.shape[1] is None for t in triangles for q in t):
            made = smooth([tuple(q._replace(pos=q.shape[0]) for q in t) for t in triangles])
            triangles = [tuple(q._replace(shape=(q.shape[0], made[q.shape[0]])) for q in t) for t in triangles]
    sets = min(len(q.uvs) for t in triangles for q in t)
    need = sum(1 for uv in base.uvs if uv)
    if sets < need:
        raise Bad(f"it has {sets} UV maps, and its material needs {need}")
    if base.col and any(q.col is None for t in triangles for q in t):
        say(f"no vertex colours: all get {mesh_colour(base)}, the most common one of the base")
    if base.skin:
        if any(not q.weights for t in triangles for q in t):
            raise Bad("a vertex has no weight: give every vertex a joint")
        names = {j for t in triangles for q in t for j, _ in q.weights}
        wrong = sorted(str(j) for j in names if not isinstance(j, int) or j > 254)
        if wrong:
            raise Bad(f"a joint has a wrong name: {', '.join(wrong[:3])}. The game's are named joint0, joint1, ...")
        if any(len(q.weights) > MAX_WEIGHTS for t in triangles for q in t):
            say("some vertices have more than 4 joints: the 4 largest weights count")
        triangles = [tuple(q._replace(weights=four(q.weights)) for q in t) for t in triangles]
        groups = [(sorted(j), t) for j, t in split_by_joints(triangles)]
    else:
        if any(q.weights for t in triangles for q in t):
            say("its material is of a mesh without joints: the weights do not count")
        groups = [(None, triangles)]
    out = []
    for joints, group in groups:
        while group:
            x, group = fill_mesh(base, joints, group)
            out.append(x)
    return out


def fill_mesh(base, joints, triangles):
    """One mesh of as many triangles as it can index, and the triangles that are left."""
    x = Mesh()
    x.head, x.materials, x.extras, x.uv_kinds = base.head, base.materials, base.extras, base.uv_kinds
    x.state, x.skin_tail = base.state, base.skin_tail
    tables = [{} for _ in range(3 + len(base.uvs))]
    plain, white = [], mesh_colour(base)
    for n, t in enumerate(triangles):
        if max(map(len, tables)) + 3 > MAX_COUNT:
            break
        corners = []
        for q in t:
            p, r = single(q.pos), single(q.nrm) if base.nrm else None
            p2, r2 = (single(q.shape[0]), single(q.shape[1]) if base.nrm else None) if base.shape else (None, None)
            # The game moves a position and its normal together, by one index.
            values = [(p, r, q.weights, p2, r2)] * 2 if joints else [(p, p2), (r, r2)]
            values.append(q.col or white)
            sets = iter(q.uvs)
            values += [single(next(sets)) if uv else (0.0, 0.0) for uv in base.uvs]
            corners.append([d.setdefault(v, len(d)) for d, v in zip(tables, values)])
        here = [True, bool(base.nrm), bool(base.col)] + [True] * len(base.uvs)
        plain.append(tuple(tuple(v for v, h in zip(c, here) if h) for c in corners))
    else:
        n = len(triangles)
    x.strips = strips_of(plain)
    if joints:
        rows = list(tables[0])
        # The game packs runs of vertices with the same joints, so those go together.
        order = sorted(range(len(rows)), key=lambda i: ([j for j, _ in rows[i][2]], i))
        new = {old: i for i, old in enumerate(order)}
        shared = 2 if base.nrm else 1
        x.strips = [[(new[c[0]],) * shared + c[shared:] for c in s] for s in x.strips]
        rows = [rows[i] for i in order]
        x.pos, x.nrm = [r[0] for r in rows], [r[1] for r in rows] if base.nrm else []
        if base.shape:
            x.shape = [r[3] for r in rows], [r[4] for r in rows] if base.nrm else []
        place = {j: i for i, j in enumerate(joints)}
        full = [r[2] + ((joints[0], 0.0),) * (4 - len(r[2])) for r in rows]
        x.skin = (tuple(joints) + (0xFF,) * (8 - len(joints)), [tuple(w for _, w in f) for f in full],
                  [tuple(place[j] if w else 0 for j, w in f) for f in full])
    else:
        x.pos, x.nrm = [p for p, _ in tables[0]], [r for r, _ in tables[1]] if base.nrm else []
        if base.shape:
            x.shape = [p for _, p in tables[0]], [r for _, r in tables[1]] if base.nrm else []
    x.col = list(tables[2]) if base.col else []
    x.uvs = [list(t) if uv else [] for t, uv in zip(tables[3:], base.uvs)]
    x.head = sphere_head(x.head, x.pos + (x.shape[0] if x.shape else []))
    return x, triangles[n:]


def grow(sphere, points):
    """The sphere, made larger if a point is outside it. The game does not draw what is outside its view."""
    far = max((math.dist(sphere[:3], p) for p in points), default=0.0)
    return sphere if far <= sphere[3] * 1.0001 else (*sphere[:3], far * 1.0001)


def sphere_head(head, points):
    old = struct.unpack_from(">4f", head)
    lo, hi = [min(p[k] for p in points) for k in range(3)], [max(p[k] for p in points) for k in range(3)]
    middle = tuple((a + b) / 2 for a, b in zip(lo, hi))
    new = grow((*middle, 0.0), points)
    # A mesh that moves can have a larger sphere on purpose. So the old one stays if it is enough.
    return head if grow(old, points) == old else struct.pack(">4f", *new) + head[16:]


def shape(mesh):
    """The triangles as values, to compare: each turned so that its smallest corner is first."""
    kinds = [(k, i, d) for i, (k, d) in enumerate(mesh.kinds()) if d]
    if mesh.shape:
        kinds += [(k, i, mesh.shape[i]) for k, i, _ in kinds if k in ("pos", "nrm")]
    out = collections.Counter()
    for t in mesh.triangles():
        out[turned([tuple(near(k, d[c[i]]) for k, i, d in kinds) + (weights_of(mesh, c[0]) if mesh.skin else ()) for c in t])] += 1
    return out


def weights_of(mesh, i):
    names, weights, places = mesh.skin
    w = {}
    for f, k in zip(weights[i], places[i]):
        if f > 0:
            w[names[k]] = w.get(names[k], 0) + f
    return tuple(sorted((j, round(f, 3)) for j, f in w.items() if round(f, 3)))


def turned(t):
    k = t.index(min(t))
    return tuple(t[k:] + t[:k])


def near(kind, v):
    """Values that a 3D program can change a little without a person's hand, rounded."""
    if kind == "nrm":
        s = math.hypot(*v)
        v = tuple(x / s for x in v) if s > 1e-6 else (0.0, 1.0, 0.0)
        return tuple(round(x, 2) + 0.0 for x in v)
    return v if kind == "col" else tuple(round(x, 4) + 0.0 for x in finite(v))


def number_of(name, count):
    m = re.fullmatch(r"mesh(\d+)(?:\.\d+)?", name)  # Blender adds .001 to a second one
    if not m or int(m[1]) >= count:
        raise Bad(f'a part has the material "{name}". Its name must be mesh0 to mesh{count - 1}, the mesh of the base to take it from')
    return int(m[1])


def build_model(base, parts, say=print, rebuild=False):
    """The base with its triangles replaced by those of the parts."""
    wanted = collections.defaultdict(list)
    for p in parts:
        if p.triangles:
            wanted[number_of(p.material, len(base.meshes))] += p.triangles
    if not wanted:
        raise Bad("it has no triangles")
    out = Model()
    out.minor, out.sphere = base.minor, base.sphere
    kept, new, gone = 0, 0, []
    for i, old in enumerate(base.meshes):
        if i not in wanted:
            if any(True for _ in old.triangles()):
                gone.append(str(i))
            else:
                out.meshes.append(old)
            continue
        made = make_mesh(old, wanted[i], lambda text, i=i: say(f"mesh{i}: {text}"))
        if not rebuild and sum((shape(x) for x in made), collections.Counter()) == shape(old):
            out.meshes.append(old)
            kept += 1
            continue
        out.meshes += made
        new += 1
        out.sphere = grow(out.sphere, [p for x in made for p in x.pos + (x.shape[0] if x.shape else [])])
        say(f"mesh{i}: new, {sum(len(x.pos) for x in made)} positions and {len(wanted[i])} triangles"
            + (f", in {len(made)} meshes" if len(made) > 1 else ""))
    if gone:
        say(f"not in the file, so left out: mesh{', mesh'.join(gone)}")
    say(f"{kept} meshes as in the base, {new} new")
    return out, not new and not gone


# ---- the disc ----

def models_in(name, b, packs, depth=0):
    """(path, data) of each model in a file."""
    if b[:4] == b"NUDC":
        yield name, b
    elif depth < 7 and (b[:4] == b"NPAC" or name.endswith(".fpc")):
        try:
            for i, e in enumerate(packs.split(name if not depth else "", b)[0]):
                yield from models_in(f"{name}/{i}", e, packs, depth + 1)
        except packs.Bad:
            return


def nuts_in(name, b, packs, depth=0):
    if b[:4] == b"NUTC":
        yield name, b
    elif depth < 7 and (b[:4] == b"NPAC" or name.endswith(".fpc")):
        try:
            for i, e in enumerate(packs.split(name if not depth else "", b)[0]):
                yield from nuts_in(f"{name}/{i}", e, packs, depth + 1)
        except packs.Bad:
            return


def entry(disc, packs, path):
    name, where = packs.find(disc, path)
    b = disc.file(name)
    for k, n in enumerate(where):
        datas = packs.split(name if not k else "", b)[0]
        if n >= len(datas):
            raise Bad(f"{path}: it has {len(datas)} entries")
        b = datas[n]
    return b


def with_shape(disc, packs, path):
    """(the model, its bytes, its other shape's path and bytes, or None)"""
    b = entry(disc, packs, path)
    if read_shape(b):
        raise Bad(f"{path} is only the other shape of the model before it. Take that one")
    model = read_model(b)
    pack, _, number = path.rpartition("/")
    for n in (1, 2) if pack else ():
        try:
            other = entry(disc, packs, f"{pack}/{int(number) + n}")
        except Bad:
            break
        if add_shape(model, read_shape(other)):
            return model, b, (f"{pack}/{int(number) + n}", other)
    return model, b, None


def copies(disc, packs, b):
    """Where the disc has this model: a game's pack for each mission or match has its own."""
    out = []
    for p in sorted(p for p in disc.files if p.endswith(".pac") and p.startswith("nud_")):
        whole = disc.file(p)
        if b in whole:
            out += [n for n, e in models_in(p, whole, packs) if e == b]
    return out


def find_pictures(disc, packs, path, ids):
    """The textures by number. The pack with the model's own number comes first: a few numbers are used twice."""
    m = re.match(r"nud_pack_(\d+)\.pac", path)
    own = f"tex_pack_{m[1]}.nut" if m else path.split("/")[0]
    files = sorted((p for p in disc.files if p.endswith((".nut", ".fpc", ".pac")) and not p.startswith(("nud_", "hit_"))),
                   key=lambda p: (p != own, p != "tex_pack_00.nut", p.endswith(".fpc"), p))
    out = {}
    for p in files:
        if len(out) == len(ids):
            break
        for _, b in nuts_in(p, disc.file(p), packs):
            for t in pictures(b):
                if t.id in ids and t.id not in out and t.readable:
                    out[t.id] = t
    return out


def below_build(path):
    path = pathlib.Path(path).resolve()
    if (ROOT / "build").resolve() not in path.parents:
        raise Bad(f"{path} is not below build/: a model from the disc is game data and stays there")
    return path


def write(path, b):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b)
    print(f"{path.relative_to(ROOT.resolve())}: {len(b)} bytes")


def count(model):
    return (len(model.meshes), sum(len(x.pos) for x in model.meshes), sum(1 for x in model.meshes for _ in x.triangles()))


def do_list(disc, packs, path):
    print("model                      bytes  meshes  positions  triangles")
    for name, b in models_in(path, entry(disc, packs, path), packs):
        if read_shape(b):
            print(f"{name:24}{len(b):8}  another shape of the model before it")
            continue
        try:
            m = read_model(b)
            joints = len({j for x in m.meshes if x.skin for j in x.joints})
            print(f"{name:24}{len(b):8}{'%8d%11d%11d' % count(m)}{f'  {joints} joints' if joints else ''}")
        except Bad as e:
            print(f"{name:24}{len(b):8}  {e}")


def do_export(disc, packs, path, out):
    m, b, other = with_shape(disc, packs, path)
    ids = {u32(q, 4) for x in m.meshes for q in x.materials}
    found = find_pictures(disc, packs, path, ids)
    images = {i: (t.names()[0], png(t.w, t.h, t.rgba())) for i, t in found.items()}
    write(out, write_glb(m, path, images))
    print("%d meshes, %d positions, %d triangles, " % count(m) + f"{len(images)} pictures")
    if len(found) < len(ids):
        print(f"{len(ids) - len(found)} textures are not on the disc: the game makes them")
    if other:
        print(f"it has a shape key, from {other[0]}: the voice moves the mouth between the two")
    same = [n for n in copies(disc, packs, b) if n != path]
    if same:
        print(f"the same model is also {', '.join(same)}")


def do_build(disc, packs, args):
    src = pathlib.Path(args.path)
    base, old, other = with_shape(disc, packs, args.base)
    try:
        parts = read_glb(src.read_bytes(), src.parent)
    except OSError as e:
        raise Bad(f"{src}: {e.strerror}")
    except (ValueError, KeyError, IndexError, TypeError, struct.error):
        raise Bad(f"{src} is not a glTF file, or it is damaged")
    model, same = build_model(base, parts, rebuild=args.rebuild)
    new = [(args.base, old, old if same else write_model(model))]
    if other:
        new.append((*other, other[1] if same else write_model(shape_model(model))))
    out = below_build(args.out) if args.out else OUT / "mods" / src.stem
    for path, before, b in new:
        if b is not before:
            read_model(b)
        for name in [path] if args.only else sorted({path, *copies(disc, packs, before)}):
            write(out / "files" / (name + ".bin"), b)
        print(f"{path}: {len(b)} bytes, and the disc's has {len(before)}" + (". They are the same" if b == before else ""))
    if not (out / "mod.txt").exists():
        (out / "mod.txt").write_text(f"name = {src.stem}\ngame = GF7E01\n", encoding="utf-8")
    print("%d meshes, %d positions, %d triangles" % count(model))
    print(f"the mod is {out.relative_to(ROOT.resolve())}. Do not share a mod with a model from the game's files")


def round_trip(m, name):
    """To glTF and back. The same model, and the same triangles if every mesh is made again."""
    parts = read_glb(write_glb(m, name, {}))
    if not build_model(m, parts, lambda _: None)[1]:
        raise Bad("a mesh is not as in the base")
    made = build_model(m, parts, lambda _: None, rebuild=True)[0]
    b = write_model(made)
    again = read_model(b)
    if any(x.shape for x in m.meshes):
        other = read_model(write_model(shape_model(made)))
        add_shape(again, [(x.pos, x.nrm) for x in other.meshes])
    if sum(map(shape, again.meshes), collections.Counter()) != sum(map(shape, m.meshes), collections.Counter()):
        raise Bad("built again, its triangles differ")
    return len(b)


def do_check(disc, packs, every):
    """Each different model: read and written, the same bytes; to glTF and back, the same triangles."""
    seen, tally, bad = set(), collections.Counter(), 0
    for path in sorted(disc.files, key=lambda p: (p.endswith(".fpc"), p)):
        if not path.endswith((".pac", ".fpc")):
            continue
        found = list(models_in(path, disc.file(path), packs))
        for i, (name, b) in enumerate(found):
            if b in seen:
                continue
            seen.add(b)
            tally["models"] += 1
            if read_shape(b):
                tally["only another shape of the model before it"] += 1
                continue
            try:
                m = read_model(b)
            except Bad as e:
                tally[f"not read: {e}"] += 1
                continue
            if m.minor != 3:
                tally["of an older version, only read"] += 1
                continue
            if write_model(m) == b:
                tally["written again: the same bytes"] += 1
            else:
                bad += 1
                print(f"{name}: written again, it differs")
            if tally["models"] % every or not any(x.strips for x in m.meshes):
                continue
            tally["with another shape"] += any(add_shape(m, read_shape(e)) for _, e in found[i + 1:i + 3])
            try:
                tally["bytes built again"] += round_trip(m, name)
                tally["bytes of these"] += len(b)
                tally["to glTF and back: the same model"] += 1
            except Bad as e:
                bad += 1
                print(f"{name}: {e}")
    for k, v in sorted(tally.items()):
        print(f"{v:9} {k}")
    print("all passed" if not bad else f"{bad} FAILED")
    return bad != 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["list", "export", "build", "check"])
    ap.add_argument("path", nargs="?", help="a pack or a model of the disc; for build, the .glb file")
    ap.add_argument("--base", help="for build: the disc's model that the new one replaces")
    ap.add_argument("--out", help="the .glb, or the mod's folder, below build/")
    ap.add_argument("--only", action="store_true", help="for build: not in the other packs that have the same model")
    ap.add_argument("--rebuild", action="store_true", help="for build: make unchanged meshes new too, as a test")
    ap.add_argument("--every", type=int, default=1, help="for check: glTF only for every Nth model")
    ap.add_argument("--iso", type=pathlib.Path)
    args = ap.parse_args()
    import pack_files as packs
    if args.iso is None:
        images = [p for e in ("iso", "ciso") for p in glob.glob(str(ROOT / "rom" / f"*.{e}"))]
        if not images:
            sys.exit("no disc image in rom/: give one with --iso")
        args.iso = images[0]
    disc = packs.Disc(args.iso)
    try:
        if args.what == "check":
            return do_check(disc, packs, args.every)
        if not args.path:
            ap.error("give a pack, a model or a file")
        if args.what == "list":
            do_list(disc, packs, args.path)
        elif args.what == "export":
            do_export(disc, packs, args.path, below_build(args.out) if args.out else OUT / (args.path + ".glb"))
        else:
            if not args.base:
                ap.error("give the model to replace with --base")
            do_build(disc, packs, args)
    except packs.Bad as e:
        raise Bad(str(e))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Bad as e:
        sys.exit(str(e))
