#!/usr/bin/env python3
"""Tests of tools/model_files.py with made-up models. They need no disc image.

  python tools/test_models.py

For the models of the disc: python tools/model_files.py check
"""
import json, math, struct, sys, unittest

import model_files as F


def grid(n, skin=False, shape=False, nrm=True, col=True, joints=(3, 7), uvs=1):
    """A bent sheet of n x n squares as a mesh of the game, one strip for each row."""
    x = F.Mesh()
    x.head = struct.pack(">4fII", 0, 0, 0, 0.5, 4, 0x80000083) + bytes(104)
    points = [(i / n, j / n) for j in range(n + 1) for i in range(n + 1)]
    x.pos = [F.single((u, v, u * v)) for u, v in points]
    x.nrm = [F.single((-v / (s := math.sqrt(1 + u * u + v * v)), -u / s, 1 / s)) for u, v in points] if nrm else []
    x.col = [(255, 255, 255, 255), (10, 20, 30, 40)] if col else []
    x.uvs = [[F.single((u, v)) for u, v in points] for _ in range(uvs)]
    x.uv_kinds = [b"\x04\x02"] * uvs
    x.materials = [struct.pack(">6I8s", 0x80000083, 0x10000001, 0, 0, 1, 0, b"\1\0\0\0\0\0\0\0")]
    x.extras = [bytes(4) + struct.pack(">2f", 2, 2) + bytes(12)]
    x.state = 320
    if skin:
        half = [((0.75, 0.25, 0, 0), (0, 1, 0, 0)) if u < 0.5 else ((1.0, 0, 0, 0), (1, 0, 0, 0)) for u, v in points]
        x.skin = (tuple(joints) + (255,) * (8 - len(joints)), [w for w, _ in half], [p for _, p in half])
        x.skin_tail = bytes(16)
    if shape:
        x.shape = [F.single((a, b - 1, c)) for a, b, c in x.pos], list(x.nrm)
    for j in range(n):
        row = []
        for i in range(n + 1):
            for k in ((j + 1) * (n + 1) + i, j * (n + 1) + i):
                row.append((k,) + (k,) * nrm + (k & 1,) * col + (k,) * uvs)
        x.strips.append(row)
    return x


def model(*meshes):
    m = F.Model()
    m.sphere, m.meshes = (0.5, 0.5, 0.5, 1.0), list(meshes)
    return m


def quiet(_):
    pass


def parts_of(m):
    return F.read_glb(F.write_glb(m, "test", {}))


def change(glb, f):
    """The .glb with f(its JSON) applied."""
    n = struct.unpack_from("<I", glb, 12)[0]
    g = json.loads(glb[20:20 + n])
    f(g)
    text = json.dumps(g).encode()
    text += b" " * (-len(text) % 4)
    return glb[:8] + struct.pack("<II", 20 + len(text) + len(glb) - 20 - n, len(text)) + b"JSON" + text + glb[20 + n:]


class Models(unittest.TestCase):
    def same(self, a, b):
        self.assertEqual(sum(map(F.shape, a.meshes), F.collections.Counter()), sum(map(F.shape, b.meshes), F.collections.Counter()))

    def test_file(self):
        for m in (model(grid(3)), model(grid(2, skin=True), grid(4, nrm=False)), model(grid(1, col=False, uvs=2))):
            b = F.write_model(m)
            self.assertEqual(len(b) % 32, 0)
            self.assertEqual(F.write_model(F.read_model(b)), b)

    def test_damaged_file(self):
        b = F.write_model(model(grid(3, skin=True)))
        for n in range(0, len(b), 7):
            with self.assertRaises(F.Bad):
                F.read_model(b[:n])
            for v in (0, 255):
                try:
                    F.read_model(b[:n] + bytes((v,)) + b[n + 1:])
                except F.Bad:
                    pass

    def test_faces_point_out(self):
        for p in parts_of(model(grid(3))):
            self.assertEqual(len(p.triangles), 18)
            for t in p.triangles:
                a, b, c = (q.pos for q in t)
                u, v = [y - x for x, y in zip(a, b)], [y - x for x, y in zip(a, c)]
                n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
                self.assertGreater(sum(x * y for x, y in zip(n, t[0].nrm)), 0)

    def test_round_trip(self):
        for m in (model(grid(5)), model(grid(3, skin=True), grid(2, shape=False)), model(grid(3, shape=True)),
                  model(grid(3, nrm=False, col=False, uvs=2))):
            F.round_trip(m, "test")

    def test_only_the_changed_mesh_is_new(self):
        m = model(grid(3), grid(4))
        parts = parts_of(m)
        parts[1].triangles = [tuple(q._replace(pos=(q.pos[0] + 1, *q.pos[1:])) for q in t) for t in parts[1].triangles]
        out, same = F.build_model(m, parts, quiet)
        self.assertFalse(same)
        self.assertIs(out.meshes[0], m.meshes[0])
        self.assertIsNot(out.meshes[1], m.meshes[1])
        self.assertGreaterEqual(out.sphere[3], math.dist(out.sphere[:3], (2, 1, 1)) - 1e-6)
        self.assertEqual(out.meshes[1].materials, m.meshes[1].materials)

    def test_a_mesh_left_out(self):
        m = model(grid(3), grid(4))
        out, same = F.build_model(m, parts_of(m)[:1], quiet)
        self.assertEqual((len(out.meshes), same), (1, False))

    def test_names(self):
        m = model(grid(2))
        parts = parts_of(m)
        parts[0].material = "mesh0.001"
        self.assertTrue(F.build_model(m, parts, quiet)[1])
        for name in ("mesh1", "Material", "", "mesh"):
            parts[0].material = name
            with self.assertRaisesRegex(F.Bad, "mesh0 to mesh0"):
                F.build_model(m, parts, quiet)

    def test_missing_data(self):
        m, said = model(grid(3)), []
        parts = parts_of(m)
        parts[0].triangles = [tuple(q._replace(nrm=None, col=None) for q in t) for t in parts[0].triangles]
        x = F.build_model(m, parts, said.append)[0].meshes[0]
        self.assertEqual(len(x.col), 1)
        for t in x.triangles():
            for c in t:
                self.assertAlmostEqual(math.hypot(*x.nrm[c[1]]), 1, 5)
                self.assertGreater(x.nrm[c[1]][2], 0.5)
        self.assertEqual(sum("normals" in s or "colours" in s for s in said), 2)
        parts[0].triangles = [tuple(q._replace(uvs=()) for q in t) for t in parts[0].triangles]
        with self.assertRaisesRegex(F.Bad, "UV maps"):
            F.build_model(m, parts, quiet)

    def test_shape(self):
        m = model(grid(3, shape=True))
        made = F.build_model(m, parts_of(m), quiet, rebuild=True)[0]
        a, b = F.read_model(F.write_model(made)), F.read_model(F.write_model(F.shape_model(made)))
        self.assertEqual([len(x.pos) for x in a.meshes], [len(x.pos) for x in b.meshes])
        self.assertEqual(a.meshes[0].strips, b.meshes[0].strips)
        for p, q in zip(a.meshes[0].pos, b.meshes[0].pos):
            self.assertEqual((p[0], round(p[1] - 1, 5), p[2]), (q[0], round(q[1], 5), q[2]))

    def test_shape_that_opens(self):
        """Two places that are one until the mouth opens must stay two."""
        m = model(grid(2, shape=True))
        x = m.meshes[0]
        x.pos[1] = x.pos[0]
        x.nrm[1] = x.nrm[0]
        F.round_trip(m, "test")
        self.assertEqual(len(F.build_model(m, parts_of(m), quiet, rebuild=True)[0].meshes[0].pos), 9)

    def test_many_joints(self):
        """Twelve joints: more than one mesh, each with 8 at most, and nothing lost."""
        m = model(grid(12, skin=True))
        parts = parts_of(m)
        parts[0].triangles = [tuple(q._replace(weights=((int(q.pos[0] * 11.99), 0.6), (int(t[0].pos[0] * 11.99), 0.4)))
                                    if int(q.pos[0] * 11.99) != int(t[0].pos[0] * 11.99) else
                                    q._replace(weights=((int(q.pos[0] * 11.99), 1.0),)) for q in t) for t in parts[0].triangles]
        out = F.read_model(F.write_model(F.build_model(m, parts, quiet)[0]))
        self.assertGreater(len(out.meshes), 1)
        self.assertEqual(sum(1 for x in out.meshes for _ in x.triangles()), 288)
        self.assertEqual({j for x in out.meshes for j in x.joints}, set(range(12)))
        for x in out.meshes:
            self.assertLessEqual(len(x.joints), 8)
            self.assertEqual(len(x.pos), len(x.nrm))
            for w in x.skin[1]:
                self.assertAlmostEqual(sum(w), 1, 5)
                self.assertEqual(list(w), sorted(w, reverse=True))

    def test_bad_joints(self):
        m = model(grid(2, skin=True))
        for w, text in ((None, "no weight"), ((("Bone", 1.0),), "wrong name")):
            parts = parts_of(m)
            parts[0].triangles = [tuple(q._replace(weights=w) for q in t) for t in parts[0].triangles]
            with self.assertRaisesRegex(F.Bad, text):
                F.build_model(m, parts, quiet)

    def test_place_of_a_node(self):
        def move(g):
            n = next(n for n in g["nodes"] if "mesh" in n)
            n["translation"], n["scale"], n["rotation"] = [1, 2, 3], [-2, 2, 2], [0, 0, math.sqrt(0.5), math.sqrt(0.5)]
        m = model(grid(2))
        plain, moved = parts_of(m)[0], F.read_glb(change(F.write_glb(m, "test", {}), move))[0]
        for a, b in zip(plain.triangles, moved.triangles):
            for q, r in zip(a, reversed(b)):  # a mirror turns the faces
                want = (1 - 2 * q.pos[1], 2 - 2 * q.pos[0], 3 + 2 * q.pos[2])
                self.assertTrue(all(abs(x - y) < 1e-5 for x, y in zip(want, r.pos)), (want, r.pos))
                want = (-q.nrm[1], -q.nrm[0], q.nrm[2])
                self.assertTrue(all(abs(x - y) < 1e-5 for x, y in zip(want, r.nrm)), (want, r.nrm))

    def test_other_files(self):
        glb = F.write_glb(model(grid(2)), "test", {})

        def lines(g):
            g["meshes"][0]["primitives"][0]["mode"] = 1

        def packed(g):
            g["extensionsRequired"] = ["KHR_draco_mesh_compression"]
        for f, text in ((lines, "lines"), (packed, "compression")):
            with self.assertRaisesRegex(F.Bad, text):
                F.read_glb(change(glb, f))
        with self.assertRaises(F.Bad):
            F.read_glb(glb[:-200])

    def test_strips(self):
        """A sheet in one mesh needs few strips, and each triangle is in them once."""
        t = [q for p in parts_of(model(grid(20))) for q in p.triangles]
        s = F.strips_of([tuple(q.pos for q in c) for c in t])
        self.assertEqual(sum(len(x) - 2 for x in s), 800)
        self.assertLess(len(s), 60)

    def test_pictures(self):
        self.assertEqual(F.xxh64(b""), 0xEF46DB3751D8E999)
        self.assertEqual(F.xxh64(b"abc"), 0x44BC2CF5AD770999)
        self.assertEqual(F.xxh64(bytes(range(101))), F.xxh64(bytearray(range(101))))
        self.assertEqual((F.rgb565(0xF800), F.rgb5a3(0x7F00), F.rgb5a3(0x801F)), ((255, 0, 0, 255), (255, 0, 0, 255), (0, 0, 255, 255)))
        tile = struct.pack(">HHI", 0xF800, 0x001F, 0x1B000000) + bytes(24)
        self.assertEqual(F.Picture.blocks(tile)[:4], [bytes(c) for c in ((255, 0, 0, 255), (0, 0, 255, 255), (159, 0, 95, 255), (95, 0, 159, 255))])
        self.assertEqual(F.png(1, 1, b"\1\2\3\4")[:8], b"\x89PNG\r\n\x1a\n")


if __name__ == "__main__":
    unittest.main()
