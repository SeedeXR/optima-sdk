# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""optima from Python, through the C interface (include/optima/optima_c.h) and ctypes: no compiler, no dependencies.

    import optima
    mesh = optima.Mesh.load("high.glb")              # or optima.Mesh(positions, indices)
    report = mesh.run({"stages": [{"type": "simplify", "triangleRatio": 0.1}]})
    mesh.save("low.glb")
    positions, indices, uvs = mesh.positions(), mesh.indices(), mesh.attribute("uv")

Stages are those of a pipeline file (see the manual, PIPELINE FILES). Arrays go in as any sequence of numbers, flat or
not, and come out as flat array.array: positions x, y, z for each vertex, three indices for each triangle. The
library is found in OPTIMA_C_LIBRARY, next to this file, in the lib or bin folder of an installed optima, or where
the system looks for libraries.
"""
import array
import ctypes
import ctypes.util
import json
import os
import sys

__all__ = ["Mesh", "OptimaError", "version"]


class OptimaError(RuntimeError):
    pass


def _library():
    names = {"darwin": ["liboptima_c.dylib"], "win32": ["optima_c.dll"]}.get(sys.platform, ["liboptima_c.so"])
    here = os.path.dirname(os.path.abspath(__file__))
    installed = [os.path.join(here, "..", "..", "..", folder, n) for folder in ("lib", "bin") for n in names]  # share/optima/bindings
    for path in [os.environ.get("OPTIMA_C_LIBRARY", "")] + [os.path.join(here, n) for n in names] + installed:
        if path and os.path.exists(path):
            return ctypes.CDLL(path)
    found = ctypes.util.find_library("optima_c")
    if not found:
        raise OptimaError("liboptima_c not found: set OPTIMA_C_LIBRARY to its path")
    return ctypes.CDLL(found)


_lib = _library()
_P, _F, _U = ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.POINTER(ctypes.c_uint32)
for _name, _result, _arguments in [
    ("optima_version", ctypes.c_char_p, []),
    ("optima_last_error", ctypes.c_char_p, []),
    ("optima_free", None, [_P]),
    ("optima_mesh_create", _P, [_F, ctypes.c_uint32, _U, ctypes.c_uint32]),
    ("optima_mesh_load", _P, [ctypes.c_char_p]),
    ("optima_mesh_destroy", None, [_P]),
    ("optima_mesh_save", ctypes.c_int, [_P, ctypes.c_char_p]),
    ("optima_mesh_set_vertex_attribute", ctypes.c_int, [_P, ctypes.c_char_p, ctypes.c_uint32, _F]),
    ("optima_mesh_set_materials", ctypes.c_int, [_P, _U]),
    ("optima_mesh_run", ctypes.c_int, [_P, ctypes.c_char_p, ctypes.POINTER(_P)]),
    ("optima_mesh_vertex_count", ctypes.c_uint32, [_P]),
    ("optima_mesh_index_count", ctypes.c_uint32, [_P]),
    ("optima_mesh_attribute_dimension", ctypes.c_uint32, [_P, ctypes.c_char_p]),
    ("optima_mesh_get_positions", ctypes.c_int, [_P, _F]),
    ("optima_mesh_get_indices", ctypes.c_int, [_P, _U]),
    ("optima_mesh_get_vertex_attribute", ctypes.c_int, [_P, ctypes.c_char_p, _F]),
    ("optima_mesh_get_materials", ctypes.c_int, [_P, _U]),
]:
    getattr(_lib, _name).restype = _result
    getattr(_lib, _name).argtypes = _arguments


def version():
    return _lib.optima_version().decode()


def _flat(values, kind):
    out = array.array(kind)
    for v in values:
        if isinstance(v, (int, float)):
            out.append(v)
        else:
            out.extend(v)
    return out


def _pointer(values, kind):
    return ctypes.cast(values.buffer_info()[0], _F if kind == "f" else _U)


def _check(status):
    if status != 0:
        raise OptimaError(_lib.optima_last_error().decode())


class Mesh:
    """A triangle mesh with its materials, held by the library."""

    def __init__(self, positions, indices):
        p, i = _flat(positions, "f"), _flat(indices, "I")
        self._vertices = len(p) // 3  # attributes are given for these
        self._handle = _lib.optima_mesh_create(_pointer(p, "f"), len(p) // 3, _pointer(i, "I"), len(i))
        if not self._handle:
            raise OptimaError(_lib.optima_last_error().decode())

    @classmethod
    def load(cls, path):
        mesh = cls.__new__(cls)
        mesh._handle = _lib.optima_mesh_load(os.fsencode(path))
        if not mesh._handle:
            raise OptimaError(_lib.optima_last_error().decode())
        return mesh

    def __del__(self):
        if getattr(self, "_handle", None):
            _lib.optima_mesh_destroy(self._handle)
            self._handle = None

    def save(self, path):
        _check(_lib.optima_mesh_save(self._handle, os.fsencode(path)))

    def set_attribute(self, name, values, dimension):
        """One value of `dimension` numbers for each vertex the mesh was made with: "normal" (3), "uv" and "uv1" (2),
        "color" (4). Not for loaded meshes, which bring their own."""
        v = _flat(values, "f")
        expected = getattr(self, "_vertices", None)
        if expected is None or len(v) != dimension * expected:
            raise OptimaError(f"{name}: needs {dimension} numbers for each of the vertices the mesh was made with")
        _check(_lib.optima_mesh_set_vertex_attribute(self._handle, name.encode(), dimension, _pointer(v, "f")))

    def set_materials(self, materials):
        """One material number per triangle."""
        m = _flat(materials, "I")
        if len(m) != self.triangle_count():
            raise OptimaError(f"{len(m)} materials for {self.triangle_count()} triangles")
        _check(_lib.optima_mesh_set_materials(self._handle, _pointer(m, "I")))

    def run(self, stages):
        """Runs pipeline stages, a dict or JSON text, on the mesh, which becomes the result. Returns the report."""
        report = _P()
        _check(_lib.optima_mesh_run(self._handle, (stages if isinstance(stages, str) else json.dumps(stages)).encode(), ctypes.byref(report)))
        try:
            return json.loads(ctypes.cast(report, ctypes.c_char_p).value.decode())
        finally:
            _lib.optima_free(report)

    def vertex_count(self):
        """Vertices as engines take them: split where an attribute differs between corners."""
        return _lib.optima_mesh_vertex_count(self._handle)

    def triangle_count(self):
        return _lib.optima_mesh_index_count(self._handle) // 3

    def positions(self):
        out = array.array("f", bytes(4 * 3 * self.vertex_count()))
        _check(_lib.optima_mesh_get_positions(self._handle, _pointer(out, "f")))
        return out

    def indices(self):
        out = array.array("I", bytes(4 * 3 * self.triangle_count()))
        _check(_lib.optima_mesh_get_indices(self._handle, _pointer(out, "I")))
        return out

    def attribute(self, name):
        """The values of an attribute for each vertex, or None if the mesh has none of that name."""
        dimension = _lib.optima_mesh_attribute_dimension(self._handle, name.encode())
        if not dimension:
            return None
        out = array.array("f", bytes(4 * dimension * self.vertex_count()))
        _check(_lib.optima_mesh_get_vertex_attribute(self._handle, name.encode(), _pointer(out, "f")))
        return out

    def materials(self):
        out = array.array("I", bytes(4 * self.triangle_count()))
        _check(_lib.optima_mesh_get_materials(self._handle, _pointer(out, "I")))
        return out
