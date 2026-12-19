# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""Headless tests of the installed optima extension. Run by run.sh:

    blender --background --factory-startup --python-exit-code 1 --python test_headless.py -- <optima> <scratch dir>

Exits non-zero if any check fails."""
import math
import os
import stat
import sys
import tempfile
import time

import addon_utils
import bpy
from mathutils import Vector

MODULE = "bl_ext.user_default.optima"
OPTIMA, SCRATCH = sys.argv[sys.argv.index("--") + 1:][:2]
failures = []


def check(condition, message):
    print(("ok    " if condition else "FAIL  ") + message)
    if not condition:
        failures.append(message)


def near(value, target, tolerance):
    return abs(value - target) <= tolerance * target


def leftovers():
    """Temporary folders of runs that were not removed."""
    return [name for name in os.listdir(tempfile.gettempdir()) if name.startswith("optima_")]


def new_scene():
    """An empty scene. (read_factory_settings would also disable the extension.)"""
    for data in (bpy.data.objects, bpy.data.meshes, bpy.data.materials, bpy.data.images):
        for block in list(data):
            data.remove(block)
    bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
    settings = bpy.context.scene.optima
    for name in settings.bl_rna.properties.keys():
        settings.property_unset(name)


def material(name, color):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = color
    return mat


def monkey(name, levels=2, location=(0, 0, 0)):
    """Suzanne with a Subdivision Surface modifier (not applied), UVs, smooth shading and two materials:
    Red on the faces left of x = 0, Blue on the right. Rotated and scaled, so the transform matters."""
    bpy.ops.mesh.primitive_monkey_add(size=2, calc_uvs=True, location=location, rotation=(0.3, 0, 1),
                                      scale=(1, 1.5, 1))
    obj = bpy.context.active_object
    obj.name = name
    obj.modifiers.new("Subdivision", "SUBSURF").levels = levels
    obj.data.shade_smooth()
    obj.data.materials.append(bpy.data.materials.get("Red") or material("Red", (0.8, 0.1, 0.1, 1)))
    obj.data.materials.append(bpy.data.materials.get("Blue") or material("Blue", (0.1, 0.1, 0.8, 1)))
    for polygon in obj.data.polygons:
        polygon.material_index = 0 if polygon.center.x < 0 else 1
    return obj


def evaluated(obj):
    """Triangles and local size of the mesh with its modifiers."""
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = evaluated.to_mesh()
    result = sum(len(p.vertices) - 2 for p in mesh.polygons), size(mesh)
    evaluated.to_mesh_clear()
    return result


def size(mesh):
    return Vector([max(v.co[i] for v in mesh.vertices) - min(v.co[i] for v in mesh.vertices) for i in range(3)])


def snapshot(obj):
    """What must not change on a source object."""
    mesh = obj.data
    return (len(mesh.vertices), len(mesh.polygons), tuple(round(c, 6) for v in mesh.vertices for c in v.co),
            tuple(m.name for m in mesh.materials), tuple(m.type for m in obj.modifiers),
            tuple(tuple(row) for row in obj.matrix_world), tuple(u.name for u in mesh.uv_layers), obj.name)


def select(*objects):
    for obj in bpy.context.view_layer.objects:
        obj.select_set(obj in objects)
    bpy.context.view_layer.objects.active = objects[0]


def run(operator):
    """Result of the operator and the objects it added. From Python, an error report raises RuntimeError."""
    before = set(bpy.data.objects)
    try:
        result = operator()
    except RuntimeError as error:
        print(f"      reported: {error}".strip())
        result = {"CANCELLED"}
    return result, [o for o in bpy.data.objects if o not in before]


def check_look(obj, source, materials_kept=True):
    """The result keeps the look of its source: transform, size, smooth shading, UVs and materials."""
    name = obj.name
    check(all(abs(a - b) < 1e-5 for ra, rb in zip(obj.matrix_world, source.matrix_world) for a, b in zip(ra, rb)),
          f"{name}: transform of the source")
    want, got = evaluated(source)[1], size(obj.data)
    check((got - want).length < 0.02 * want.length, f"{name}: size {got.to_tuple(3)}, source {want.to_tuple(3)}")
    mesh = obj.data
    check(all(p.use_smooth for p in mesh.polygons), f"{name}: all faces smooth")
    # Smooth shading shows as corner normals that differ from their face normal; flat ones would not.
    bend = [math.degrees(mesh.corner_normals[i].vector.angle(p.normal, 0))
            for p in mesh.polygons for i in p.loop_indices]
    check(sum(bend) / len(bend) > 1, f"{name}: normals smooth (mean {sum(bend) / len(bend):.1f} degrees off the faces)")
    check(len(mesh.uv_layers) > 0, f"{name}: has UVs")
    if materials_kept:
        check([m.name for m in mesh.materials] == ["Red", "Blue"] and
              all(m is bpy.data.materials[m.name] for m in mesh.materials),
              f"{name}: the source's own materials {[m.name for m in mesh.materials]}")
        sides = [(p.center.x < 0) == (mesh.materials[p.material_index].name == "Red")
                 for p in mesh.polygons if abs(p.center.x) > 0.05]
        check(sum(sides) >= 0.98 * len(sides), f"{name}: materials on the right faces ({sum(sides)}/{len(sides)})")
        check(mesh.uv_layers[0].name == source.data.uv_layers.active.name, f"{name}: UV map name kept")


def test_registration():
    for idname in ("optima_reduce", "optima_lods", "optima_remesh"):
        check(hasattr(bpy.ops.object, idname) and getattr(bpy.ops.object, idname).get_rna_type() is not None,
              f"operator object.{idname} registered")
    check(hasattr(bpy.types, "VIEW3D_PT_optima") and bpy.types.VIEW3D_PT_optima.is_registered, "panel registered")
    check(bpy.types.VIEW3D_PT_optima.bl_category == "optima", "panel in the optima sidebar tab")
    check(hasattr(bpy.types, "VIEW3D_MT_optima"), "Object menu entries registered")
    check("optima" in bpy.types.Scene.bl_rna.properties, "scene settings registered")


def test_executable():
    module = sys.modules[MODULE]
    prefs = bpy.context.preferences.addons[MODULE].preferences
    new_scene()
    source = monkey("Missing", levels=0)
    prefs.executable = os.path.join(SCRATCH, "no_such_optima")
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"CANCELLED"} and not created, "missing executable: operator cancelled, nothing added")
    try:
        module.find_optima()
        check(False, "missing executable: error raised")
    except module.OptimaError as error:
        check("not found" in str(error) and "Preferences" in str(error), f"missing executable: message '{error}'")
    prefs.executable = ""
    path = os.environ["PATH"]
    os.environ["PATH"] = os.path.dirname(OPTIMA)
    check(module.find_optima() == OPTIMA, "found on the PATH when the preference is empty")
    os.environ["PATH"] = ""
    if not any(os.path.exists(os.path.expanduser(p)) for p in module.INSTALL_LOCATIONS):
        try:
            module.find_optima()
            check(False, "not on the PATH: error raised")
        except module.OptimaError as error:
            check("Install optima" in str(error), f"not on the PATH: message '{error}'")
    os.environ["PATH"] = path

    # A failing command: a clear message, nothing added, no temporary files left.
    fake = os.path.join(SCRATCH, "failing_optima")
    with open(fake, "w") as file:
        file.write("#!/bin/sh\necho 'cannot open file for reading: x.glb' >&2\nexit 1\n")
    os.chmod(fake, os.stat(fake).st_mode | stat.S_IEXEC)
    prefs.executable = fake
    select(source)
    try:
        job = module.Job(bpy.context, "REDUCE")
        while not job.poll():
            time.sleep(0.05)
        check(False, "failing command: error raised")
    except module.OptimaError as error:
        job.cancel()
        check(str(error) == "optima failed at Missing: reduce: cannot open file for reading: x.glb",
              f"failing command: message '{error}'")
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"CANCELLED"} and not created and not leftovers(),
          "failing command: operator cancelled, nothing added, folder removed")


def test_reduce():
    new_scene()
    source = monkey("Suzanne")
    other = monkey("Other", location=(4, 0, 0))
    before = snapshot(source), snapshot(other)
    materials = len(bpy.data.materials)
    triangles = evaluated(source)[0]
    settings = bpy.context.scene.optima

    settings.ratio = 0.1
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and [o.name for o in created] == ["Suzanne_reduced"],
          f"reduce by ratio: created {[o.name for o in created]}")
    if created:
        count = len(created[0].data.polygons)
        check(near(count, 0.1 * triangles, 0.05), f"reduce by ratio: {count} triangles of {triangles}, target 10%")
        check_look(created[0], source)
    check(len(bpy.data.materials) == materials, "reduce: no copies of the materials left")

    settings.target, settings.triangles = "TRIANGLES", 2000
    select(source, other)
    result, created = run(bpy.ops.object.optima_reduce)
    names = sorted(o.name for o in created)
    check(result == {"FINISHED"} and names == ["Other_reduced", "Suzanne_reduced.001"],
          f"reduce two objects by count: created {names}")
    for obj in created:
        check(near(len(obj.data.polygons), 2000, 0.05), f"{obj.name}: {len(obj.data.polygons)} triangles, target 2000")
    check((snapshot(source), snapshot(other)) == before, "reduce: sources untouched")
    check(not leftovers(), "reduce: temporary folders removed")


def test_reduce_bake():
    new_scene()
    source = monkey("Baked")
    settings = bpy.context.scene.optima
    settings.ratio, settings.bake, settings.size = 0.05, True, "512"
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and [o.name for o in created] == ["Baked_reduced"], "reduce and bake: created")
    if not created:
        return
    obj = created[0]
    check_look(obj, source, materials_kept=False)
    mats = obj.data.materials
    check(len(mats) == 1 and mats[0].name == "Baked_reduced",
          f"reduce and bake: one new material {[m.name for m in mats]}")
    nodes = mats[0].node_tree.nodes if mats else []
    images = [n.image for n in nodes if n.type == "TEX_IMAGE" and n.image]
    normal_map = next((n for n in nodes if n.type == "NORMAL_MAP"), None)
    check(normal_map is not None and normal_map.inputs["Color"].is_linked, "reduce and bake: normal map connected")
    check(len(images) >= 1 and all(i.packed_file and tuple(i.size) == (512, 512) for i in images),
          f"reduce and bake: textures packed, 512 x 512 {[(i.name, tuple(i.size)) for i in images]}")
    check([m.name for m in source.data.materials] == ["Red", "Blue"], "reduce and bake: source untouched")
    check(not leftovers(), "reduce and bake: temporary folders removed")


def test_lods():
    new_scene()
    source = monkey("Tree")
    before = snapshot(source)
    triangles = evaluated(source)[0]
    settings = bpy.context.scene.optima
    settings.lod_levels, settings.lod_step = 3, 0.5
    select(source)
    result, created = run(bpy.ops.object.optima_lods)
    names = [o.name for o in created]
    check(result == {"FINISHED"} and sorted(names) == ["Tree_LOD0", "Tree_LOD1", "Tree_LOD2"], f"LODs: created {names}")
    for level, obj in enumerate(sorted(created, key=lambda o: o.name)):
        count = len(obj.data.polygons)
        check(near(count, triangles * 0.5 ** level, 0.05),
              f"{obj.name}: {count} triangles, target {0.5 ** level:g} of {triangles}")
        check_look(obj, source)
    check(snapshot(source) == before, "LODs: source untouched")
    check(not leftovers(), "LODs: temporary folders removed")


def test_remesh():
    new_scene()
    source = monkey("Rock")
    before = snapshot(source)
    settings = bpy.context.scene.optima
    settings.screen_size = 64
    select(source)
    result, created = run(bpy.ops.object.optima_remesh)
    check(result == {"FINISHED"} and [o.name for o in created] == ["Rock_remeshed"], "remesh: created")
    if created:
        obj = created[0]
        count = len(obj.data.polygons)
        check(0 < count < evaluated(source)[0], f"remesh: {count} triangles")
        check({m.name for m in obj.data.materials} <= {"Red", "Blue"} and len(obj.data.materials) > 0,
              f"remesh: source's materials {[m.name for m in obj.data.materials]}")
    settings.remesh_bake, settings.size = True, "512"
    select(source)
    result, created = run(bpy.ops.object.optima_remesh)
    if created:
        check_look(created[0], source, materials_kept=False)
    check(result == {"FINISHED"} and snapshot(source) == before and not leftovers(),
          "remesh and bake: finished, source untouched, folders removed")


def test_mirrored():
    """A negative scale mirrors the mesh: the result must still face outwards, as its source does.
    The source has no material, so the bake makes a new one for the normal map."""
    new_scene()
    bpy.ops.mesh.primitive_uv_sphere_add(location=(1, 2, 3))
    source = bpy.context.active_object
    source.scale = (-1, 2, 1)
    source.data.shade_smooth()
    settings = bpy.context.scene.optima
    settings.ratio, settings.bake, settings.size = 0.5, True, "512"
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and len(created) == 1, "mirrored, no material, baked: created")
    if created:
        mesh = created[0].data
        faces = sum(p.center.dot(p.normal) > 0 for p in mesh.polygons)
        corners = sum(p.center.dot(mesh.corner_normals[i].vector) > 0 for p in mesh.polygons for i in p.loop_indices)
        check(faces == len(mesh.polygons) and corners == len(mesh.loops),
              f"mirrored: faces and normals outwards ({faces}/{len(mesh.polygons)}, {corners}/{len(mesh.loops)})")
        nodes = mesh.materials[0].node_tree.nodes if len(mesh.materials) == 1 else []
        image = next((n.image for n in nodes if n.type == "TEX_IMAGE"), None)
        check(any(n.type == "NORMAL_MAP" and n.inputs["Color"].is_linked for n in nodes) and image and
              image.packed_file and image.colorspace_settings.name == "Non-Color",
              "no material: a new material with the packed normal map")


def test_cancel():
    """Esc in the UI calls Job.cancel() while optima runs: the process ends, nothing is added, the folder goes."""
    module = sys.modules[MODULE]
    new_scene()
    source = monkey("Heavy", levels=5)
    bpy.context.scene.optima.ratio = 0.01
    select(source)
    objects = set(bpy.data.objects)
    job = module.Job(bpy.context, "REDUCE")
    check(os.path.isdir(job.work), "cancel: work folder made")
    job.poll()
    time.sleep(0.2)
    running = job.proc.poll() is None
    job.cancel()
    check(running and job.proc.returncode != 0, f"cancel: process stopped while running (exit {job.proc.returncode})")
    check(not os.path.exists(job.work) and not leftovers(), "cancel: temporary folder removed")
    check(set(bpy.data.objects) == objects, "cancel: nothing added")


def test_unregister():
    addon_utils.disable(MODULE, default_set=True)
    check(not hasattr(bpy.ops.object, "optima_reduce") or not hasattr(bpy.types, "OBJECT_OT_optima_reduce"),
          "disabled: operators removed")
    check(not hasattr(bpy.types, "VIEW3D_PT_optima") and not hasattr(bpy.types, "VIEW3D_MT_optima"),
          "disabled: panel and menu removed")
    check("optima" not in bpy.types.Scene.bl_rna.properties, "disabled: scene settings removed")
    check(not any(getattr(f, "__module__", "") == MODULE for f in bpy.types.VIEW3D_MT_object.draw._draw_funcs),
          "disabled: Object menu entry removed")


addon_utils.enable(MODULE, default_set=True)
check(MODULE in bpy.context.preferences.addons, f"extension {MODULE} enabled")
for test in (test_registration, test_executable, test_reduce, test_reduce_bake, test_lods, test_remesh, test_mirrored,
             test_cancel, test_unregister):
    print(f"-- {test.__name__}")
    try:
        test()
    except Exception as error:  # a crash in one test must not hide the others
        import traceback
        traceback.print_exc()
        check(False, f"{test.__name__} raised {error!r}")

print(f"\n{len(failures)} failure(s)" if failures else "\nall headless checks passed")
sys.exit(1 if failures else 0)
