# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Shared by the Unreal tests: the test mesh, the checks and the result marker. Run by run.sh."""
import math
import os

import unreal

import optima_unreal

WORK = os.environ["OPTIMA_TEST_WORK"]  # scratch folder outside git, made by run.sh
FOLDER = "/Game/OptimaTest"
failures = []


def check(name, condition, detail=""):
    if condition:
        unreal.log(f"OPTIMA_TEST ok   {name}")
    else:
        failures.append(name)
        unreal.log_error(f"OPTIMA_TEST FAIL {name}: {detail}")
    return condition


def finish():
    """The marker run.sh looks for: the commandlet's exit code does not reflect script errors."""
    if failures:
        unreal.log_error(f"OPTIMA_TEST FAILED {len(failures)}: {', '.join(failures)}")
    else:
        unreal.log("OPTIMA_TEST OK")


def write_test_obj(path, rings=48, segments=96):
    """A bumpy ball, radius about 50, with UVs and normals: material Top on +Y, Bottom on -Y. 9,024 triangles."""
    v, vt, vn = [], [], []
    for i in range(rings + 1):
        th = math.pi * i / rings
        for j in range(segments + 1):
            ph = 2 * math.pi * j / segments
            n = (math.sin(th) * math.cos(ph), math.cos(th), math.sin(th) * math.sin(ph))
            r = 50 * (1 + 0.08 * math.sin(5 * th) * math.cos(4 * ph))
            v.append(tuple(r * c for c in n))
            vn.append(n)
            vt.append((j / segments, 1 - i / rings))
    at = lambda i, j: i * (segments + 1) + j + 1
    faces = {"Top": [], "Bottom": []}
    for i in range(rings):
        for j in range(segments):
            a, b, c, d = at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)
            part = faces["Top" if i < rings // 2 else "Bottom"]
            if i > 0:
                part.append((a, d, b))  # counter-clockwise seen from outside, as OBJ wants
            if i < rings - 1:
                part.append((b, d, c))
    base = os.path.splitext(path)[0]
    with open(base + ".mtl", "w") as f:
        f.write("newmtl Top\nKd 0.8 0.15 0.1\nnewmtl Bottom\nKd 0.1 0.3 0.8\n")
    with open(path, "w") as f:
        f.write(f"mtllib {os.path.basename(base)}.mtl\n")
        f.writelines(f"v {x:.5f} {y:.5f} {z:.5f}\n" for x, y, z in v)
        f.writelines(f"vt {s:.5f} {t:.5f}\n" for s, t in vt)
        f.writelines(f"vn {x:.5f} {y:.5f} {z:.5f}\n" for x, y, z in vn)
        f.write("s 1\n")  # smooth: the importer computes normals and makes a hard edge wherever this is missing
        for name, part in faces.items():
            f.write(f"usemtl {name}\n")
            f.writelines("f " + " ".join(f"{k}/{k}/{k}" for k in t) + "\n" for t in part)


def import_test_mesh(name, nanite=True, edit=None):
    """Imports the test ball as /Game/OptimaTest/<name>, saved, with Nanite on as the importer sets it, or off.

    Its two sections show each other's slot, an edit users make, so slots must follow the sections, not the order.
    `edit(mesh)` changes it further before it is saved.
    """
    path = os.path.join(WORK, name + ".obj")
    write_test_obj(path)
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = path, FOLDER
    task.automated, task.replace_existing, task.save = True, True, False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = next(a for a in map(unreal.load_asset, task.imported_object_paths) if isinstance(a, unreal.StaticMesh))
    editor = optima_unreal._editor()
    editor.set_lod_material_slot(mesh, 1, 0, 0)
    editor.set_lod_material_slot(mesh, 0, 0, 1)
    settings = editor.get_nanite_settings(mesh)
    settings.enabled = nanite
    editor.set_nanite_settings(mesh, settings, apply_changes=True)
    if edit:
        edit(mesh)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    return mesh


def sections(mesh, lod):
    """For each section of a LOD: (slot, centre, UV box, share of normals that point outward, share of triangles
    that face the way their normals do)."""
    editor, result = optima_unreal._editor(), []
    for s in range(mesh.get_num_sections(lod)):
        verts, tris, normals, uvs, _ = unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh, lod, s)
        centre = [sum(getattr(p, a) for p in verts) / len(verts) for a in "xyz"]
        box = (min(u.x for u in uvs), min(u.y for u in uvs), max(u.x for u in uvs), max(u.y for u in uvs))
        dot = lambda p, q: p.x * q.x + p.y * q.y + p.z * q.z
        outward = sum(1 for p, n in zip(verts, normals) if dot(p, n) > 0) / len(verts)  # the bumps tilt them a lot
        facing = 0
        for i in range(0, len(tris), 3):
            a, b, c = (verts[k] for k in tris[i:i + 3])
            facing += dot((b - a).cross(c - a), normals[tris[i]]) < 0  # left-handed: this cross points backward
        result.append((editor.get_lod_material_slot(mesh, lod, s), centre, box, outward, facing / (len(tris) // 3)))
    return result


def check_like(name, mesh, lod, reference, reference_lod=0, size=108.0):
    """Every slot of the LOD covers the same part of the surface, with the same UVs, outward normals and triangles
    that face the way of their normals (else the renderer culls the front and shows the back)."""
    ref = {slot: (c, b) for slot, c, b, *_ in sections(reference, reference_lod)}
    got = sections(mesh, lod)
    check(f"{name}: slots of the sections", sorted(s for s, *_ in got) == sorted(ref), f"{[s for s, *_ in got]} vs {sorted(ref)}")
    for slot, centre, box, outward, facing in got:
        if slot not in ref:
            continue
        c, b = ref[slot]
        check(f"{name}: slot {slot} in place", math.dist(centre, c) < 0.05 * size, f"centre {centre} vs {c}")
        check(f"{name}: slot {slot} UVs", max(abs(x - y) for x, y in zip(box, b)) < 0.03, f"UV box {box} vs {b}")
        check(f"{name}: slot {slot} normals", outward > 0.99, f"{outward:.3f} of the normals point outward")
        check(f"{name}: slot {slot} winding", facing > 0.99, f"{facing:.3f} of the triangles face their normals")


def slots(mesh):
    return [(str(m.material_slot_name), m.material_interface.get_path_name() if m.material_interface else None)
            for m in mesh.static_materials]


def saved_file(mesh):
    return os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()),
                        mesh.get_path_name()[len("/Game/"):].split(".")[0] + ".uasset")


def build_settings(mesh, lod):
    return optima_unreal._editor().get_lod_build_settings(mesh, lod).to_tuple()
