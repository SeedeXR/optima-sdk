# optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
"""The Python binding against the shared library: python3 test_optima.py, with OPTIMA_C_LIBRARY set to its path."""
import math
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import optima  # noqa: E402


def sheet(n):
    positions, uvs, indices, materials = [], [], [], []
    for y in range(n + 1):
        for x in range(n + 1):
            u, v = x / n, y / n
            positions.append((u, v, 0.05 * math.sin(6 * u) * math.cos(5 * v)))
            uvs.append((u, 1 - v))
    for y in range(n):
        for x in range(n):
            a = y * (n + 1) + x
            indices += [a, a + 1, a + n + 2, a, a + n + 2, a + n + 1]
            materials += [int(x >= n // 2)] * 2
    return positions, uvs, indices, materials


class Binding(unittest.TestCase):
    def test_arrays_in_stages_arrays_out(self):
        self.assertRegex(optima.version(), r"^\d+\.\d+\.\d+")
        positions, uvs, indices, materials = sheet(40)
        mesh = optima.Mesh(positions, indices)
        mesh.set_attribute("uv", uvs, 2)
        mesh.set_materials(materials)
        report = mesh.run({"stages": [{"type": "simplify", "triangleRatio": 0.1}]})
        self.assertEqual(report["stages"][0]["type"], "simplify")
        self.assertTrue(250 <= mesh.triangle_count() <= 400)
        p, i, t, m = mesh.positions(), mesh.indices(), mesh.attribute("uv"), mesh.materials()
        self.assertEqual(len(p), 3 * mesh.vertex_count())
        self.assertEqual(len(i), 3 * mesh.triangle_count())
        self.assertIsNone(mesh.attribute("color"))
        for v in range(mesh.vertex_count()):  # the texture still follows the surface
            self.assertAlmostEqual(t[2 * v], p[3 * v], places=3)
            self.assertAlmostEqual(t[2 * v + 1], 1 - p[3 * v + 1], places=3)
        for k in range(mesh.triangle_count()):  # and each material stays on its side
            x = sum(p[3 * i[3 * k + c]] for c in range(3)) / 3
            self.assertEqual(m[k], int(x >= 0.5))

    def test_numpy_arrays(self):
        try:
            import numpy
        except ImportError:
            self.skipTest("no numpy")
        positions, _, indices, _ = sheet(8)
        mesh = optima.Mesh(numpy.array(positions, dtype=numpy.float32).ravel(), numpy.array(indices, dtype=numpy.uint32))
        self.assertEqual(mesh.triangle_count(), 128)
        self.assertEqual(numpy.frombuffer(mesh.positions(), dtype=numpy.float32).reshape(-1, 3).shape[1], 3)

    def test_files_and_errors(self):
        positions, _, indices, _ = sheet(8)
        mesh = optima.Mesh(positions, indices)
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "sheet.glb")
            mesh.save(path)
            self.assertEqual(optima.Mesh.load(path).triangle_count(), 128)
        with self.assertRaisesRegex(optima.OptimaError, "fly"):
            mesh.run({"stages": [{"type": "fly"}]})
        with self.assertRaises(optima.OptimaError):
            optima.Mesh.load("/no/such/file.glb")
        with self.assertRaises(optima.OptimaError):
            optima.Mesh(positions, [0, 1, 999])
        with self.assertRaises(optima.OptimaError):
            mesh.set_attribute("uv", [0, 0], 2)
        mesh.run({"stages": [{"type": "simplify", "triangleRatio": 0.5}]})
        with self.assertRaisesRegex(optima.OptimaError, "before it is run"):  # its vertices are others now
            mesh.set_attribute("uv", [0, 0] * 81, 2)


if __name__ == "__main__":
    unittest.main()
