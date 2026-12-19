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
from mathutils import Euler, Matrix, Vector, kdtree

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
    for data in (bpy.data.objects, bpy.data.meshes, bpy.data.materials, bpy.data.images, bpy.data.collections,
                 bpy.data.armatures, bpy.data.libraries):
        for block in list(data):
            data.remove(block)
    bpy.context.preferences.addons[MODULE].preferences.executable = OPTIMA
    settings = bpy.context.scene.optima
    for name in settings.bl_rna.properties.keys():
        settings.property_unset(name)
    collection = bpy.data.collections.new("Collection")
    bpy.context.scene.collection.children.link(collection)
    bpy.context.view_layer.active_layer_collection = bpy.context.view_layer.layer_collection.children[0]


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


def normal_error(obj, source):
    """Median and 90th percentile of the angle, in degrees, between each corner normal of `obj` and the normal
    of the nearest vertex of `source`, both in world space."""
    mesh = source.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
    to_world = source.matrix_world.to_3x3().inverted_safe().transposed()
    tree = kdtree.KDTree(len(mesh.vertices))
    for vertex in mesh.vertices:
        tree.insert(source.matrix_world @ vertex.co, vertex.index)
    tree.balance()
    normals = [(to_world @ v.normal).normalized() for v in mesh.vertices]
    result, to_world_result = obj.data, obj.matrix_world.to_3x3().inverted_safe().transposed()
    angles = sorted(math.degrees((to_world_result @ result.corner_normals[i].vector).normalized().angle(
        normals[tree.find(obj.matrix_world @ result.vertices[result.loops[i].vertex_index].co)[1]], 0))
        for i in range(len(result.loops)))
    return angles[len(angles) // 2], angles[len(angles) * 9 // 10]


def world_error(obj, source):
    """Largest difference between the world matrices, and the largest distance from a vertex of `obj` to the
    nearest vertex of `source`, as a share of the source's size; both in world space."""
    bpy.context.view_layer.update()
    matrix = max(abs(a - b) for ra, rb in zip(obj.matrix_world, source.matrix_world) for a, b in zip(ra, rb))
    mesh = source.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
    points = [source.matrix_world @ v.co for v in mesh.vertices]
    tree = kdtree.KDTree(len(points))
    for i, point in enumerate(points):
        tree.insert(point, i)
    tree.balance()
    size = (Vector([max(p[i] for p in points) for i in range(3)]) - Vector([min(p[i] for p in points) for i in range(3)]))
    return matrix, max(tree.find(obj.matrix_world @ v.co)[2] for v in obj.data.vertices) / size.length


def check_look(obj, source, materials_kept=True, limits=(8, 20)):
    """The result keeps the look of its source: transform, size, normals, UVs and materials. `limits`: median and
    90th percentile of the normal angle to the nearest source vertex; a remesh moves the vertices, so more."""
    name = obj.name
    check(all(abs(a - b) < 1e-5 for ra, rb in zip(obj.matrix_world, source.matrix_world) for a, b in zip(ra, rb)),
          f"{name}: transform of the source")
    want, got = evaluated(source)[1], size(obj.data)
    check((got - want).length < 0.02 * want.length, f"{name}: size {got.to_tuple(3)}, source {want.to_tuple(3)}")
    mesh = obj.data
    check(all(p.use_smooth for p in mesh.polygons), f"{name}: all faces smooth")
    median, p90 = normal_error(obj, source)
    check(median < limits[0] and p90 < limits[1],
          f"{name}: normals point as the source's (median {median:.1f}, 90% {p90:.1f} degrees)")
    check(len(mesh.uv_layers) > 0, f"{name}: has UVs")
    check(obj.visible_get(), f"{name}: visible")
    if materials_kept:
        check([m.name for m in mesh.materials] == ["Red", "Blue"] and
              all(m is bpy.data.materials[m.name] for m in mesh.materials),
              f"{name}: the source's own materials {[m.name for m in mesh.materials]}")
        sides = [(p.center.x < 0) == (mesh.materials[p.material_index].name == "Red")
                 for p in mesh.polygons if abs(p.center.x) > 0.05]
        check(sum(sides) >= 0.98 * len(sides), f"{name}: materials on the right faces ({sum(sides)}/{len(sides)})")
        check([u.name for u in mesh.uv_layers] == [u.name for u in source.data.uv_layers], f"{name}: UV map names kept")


def test_registration():
    for idname in ("optima_reduce", "optima_lods", "optima_remesh"):
        check(hasattr(bpy.types, f"OBJECT_OT_{idname}") and getattr(bpy.ops.object, idname).get_rna_type(),
              f"operator object.{idname} registered")
    check(hasattr(bpy.types, "VIEW3D_PT_optima") and bpy.types.VIEW3D_PT_optima.is_registered, "panel registered")
    check(bpy.types.VIEW3D_PT_optima.bl_category == "optima", "panel in the optima sidebar tab")
    check(any(getattr(f, "__module__", "") == MODULE for f in bpy.types.VIEW3D_MT_object.draw._draw_funcs),
          "Object menu entries registered")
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
    home = os.environ["HOME"]
    os.makedirs(os.path.join(SCRATCH, "home", "bin"), exist_ok=True)
    link = os.path.join(SCRATCH, "home", "bin", "optima")
    if not os.path.exists(link):
        os.symlink(OPTIMA, link)
    os.environ["HOME"] = os.path.join(SCRATCH, "home")
    prefs.executable = "~/bin/optima"
    try:
        check(module.find_optima() == link, "a preference with ~ is found")
    except module.OptimaError as error:
        check(False, f"a preference with ~ is found: {error}")
    os.environ["HOME"] = home

    # A failing command: a clear message, nothing added, no temporary files left.
    fake = os.path.join(SCRATCH, "failing_optima")
    with open(fake, "w") as file:
        file.write("#!/bin/sh\necho 'cannot open file for reading: x.glb' >&2\nexit 1\n")
    os.chmod(fake, os.stat(fake).st_mode | stat.S_IEXEC)
    prefs.executable = fake
    select(source)
    job = None
    try:
        job = module.Job(bpy.context, "REDUCE")
        while not job.poll():
            time.sleep(0.05)
        check(False, "failing command: error raised")
    except module.OptimaError as error:
        check(str(error) == "optima failed at Missing: reduce: cannot open file for reading: x.glb",
              f"failing command: message '{error}'")
    finally:
        if job:
            job.cancel()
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
    settings.bake, settings.size = True, "512"
    select(source)
    result, created = run(bpy.ops.object.optima_remesh)
    if created:
        check_look(created[0], source, materials_kept=False, limits=(12, 50))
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


def test_normals():
    """A non-uniform or mirroring scale: the result's normals point where the source's do. (Moving the mesh
    into local space with Mesh.transform alone bent them by 7 degrees on the median.)"""
    for scale in ((1, 3, 0.5), (-1, 2, 1)):
        new_scene()
        bpy.ops.mesh.primitive_monkey_add(rotation=(0.3, 0, 1))
        source = bpy.context.active_object
        source.scale = scale
        source.data.shade_smooth()
        bpy.context.scene.optima.ratio = 1.0
        result, created = run(bpy.ops.object.optima_reduce)
        if created:
            median, p90 = normal_error(created[0], source)
            check(median < 1 and p90 < 3, f"scale {scale}: normals as the source's (median {median:.2f}, "
                                          f"90% {p90:.2f} degrees)")
        else:
            check(False, f"scale {scale}: created")


def test_slots():
    """Empty material slots stay empty and in place; a material of the user named like optima's stand-in
    ('default') is not taken; no copies are left."""
    new_scene()
    user = material("default", (0, 1, 0, 1))
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    for mat in (material("Red", (1, 0, 0, 1)), None, material("Blue", (0, 0, 1, 1))):
        source.data.materials.append(mat)
    side = lambda x: 0 if x < -0.3 else 1 if x < 0.3 else 2
    for polygon in source.data.polygons:
        polygon.material_index = side(polygon.center.x)
    materials = len(bpy.data.materials)
    bpy.context.scene.optima.ratio = 0.5
    result, created = run(bpy.ops.object.optima_reduce)
    if not created:
        return check(False, "slots: created")
    mesh = created[0].data
    names = [m.name if m else None for m in mesh.materials]
    check(names == ["Red", None, "Blue"], f"slots: order and the empty slot kept {names}")
    right = sum(side(p.center.x) == p.material_index for p in mesh.polygons if abs(abs(p.center.x) - 0.3) > 0.05)
    total = sum(1 for p in mesh.polygons if abs(abs(p.center.x) - 0.3) > 0.05)
    check(right >= 0.98 * total, f"slots: faces on their slot ({right}/{total})")
    check(user.users == 0 and len(bpy.data.materials) == materials, "slots: the user's 'default' untouched, no copies")


def test_uvs_and_colours():
    """Both UV maps keep their names and coordinates, and the active one stays active; the colour
    attribute used for rendering keeps its name and colours. (optima keeps two UV maps and one colour attribute.)"""
    new_scene()
    bpy.ops.mesh.primitive_monkey_add(calc_uvs=False)
    source = bpy.context.active_object
    mesh = source.data
    mesh.uv_layers.new(name="First")
    mesh.uv_layers.new(name="Second")
    for layer, value in ((mesh.uv_layers["First"], 0.1), (mesh.uv_layers["Second"], 0.9)):
        for corner in layer.data:
            corner.uv = (value, value)
    mesh.uv_layers.active = mesh.uv_layers["Second"]
    mesh.color_attributes.new("Other", "FLOAT_COLOR", "POINT")
    colour = mesh.color_attributes.new("Col", "BYTE_COLOR", "CORNER")
    for corner in colour.data:
        corner.color = (1, 0, 0, 1)
    mesh.color_attributes.active_color = colour
    mesh.color_attributes.render_color_index = mesh.color_attributes.active_color_index
    bpy.context.scene.optima.ratio = 0.5
    result, created = run(bpy.ops.object.optima_reduce)
    if not created:
        return check(False, "UVs and colours: created")
    out = created[0].data
    names = [u.name for u in out.uv_layers]
    check(names == ["First", "Second"] and out.uv_layers.active.name == "Second",
          f"UV maps {names}, active {out.uv_layers.active.name}")
    for name, value in (("First", 0.1), ("Second", 0.9)):
        layer = out.uv_layers.get(name)
        check(layer and all(abs(c.uv[0] - value) < 1e-3 for c in layer.data), f"UV map {name} keeps its coordinates")
    colours = out.color_attributes
    check(colours.active_color and colours.active_color.name == "Col" and
          all(abs(c.color[0] - 1) < 0.02 and c.color[1] < 0.02 for c in colours.active_color.data),
          f"colour attribute 'Col' kept {[(c.name, tuple(round(v, 2) for v in c.data[0].color)) for c in colours]}")


def test_faceless():
    """A mesh without faces in the selection is skipped, not fatal."""
    new_scene()
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    faceless = bpy.data.objects.new("Points", bpy.data.meshes.new("Points"))
    faceless.data.vertices.add(3)
    bpy.context.collection.objects.link(faceless)
    bpy.context.view_layer.update()
    select(source, faceless)
    check(faceless.select_get(), "faceless mesh selected")
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and [o.name for o in created] == ["Suzanne_reduced"],
          f"faceless mesh skipped, the rest done {[o.name for o in created]}")
    check(not leftovers(), "faceless: temporary folders removed")


def test_scene_place():
    """The result gets the source's parent and collections, so it is visible and stays with the source even
    when the active collection is hidden."""
    new_scene()
    bpy.ops.object.empty_add(location=(1, 0, 0), rotation=(0, 0, 0.5))
    parent = bpy.context.active_object
    bpy.ops.mesh.primitive_monkey_add(location=(0, 2, 0))
    source = bpy.context.active_object
    source.parent = parent
    hidden = bpy.data.collections.new("Hidden")
    bpy.context.scene.collection.children.link(hidden)
    hidden.hide_viewport = True
    bpy.context.view_layer.active_layer_collection = bpy.context.view_layer.layer_collection.children["Hidden"]
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and len(created) == 1, "parent and hidden collection: created")
    if created:
        obj = created[0]
        bpy.context.view_layer.update()
        check(obj.parent is parent, "result keeps the parent")
        check(all(abs(a - b) < 1e-5 for ra, rb in zip(obj.matrix_world, source.matrix_world) for a, b in zip(ra, rb)),
              "result keeps the world transform under the parent")
        check([c.name for c in obj.users_collection] == ["Collection"] and obj.visible_get(),
              f"result in the source's collection and visible {[c.name for c in obj.users_collection]}")


def test_parents():
    """A rotated parent with a non-uniform scale and a parent inverse (as Ctrl P makes) gives the child a
    sheared world matrix; a bone parent moves the child with the bone. The result must sit where the source
    does and follow its parent the same way."""
    for label, scale, inverse in (("non-uniform parent with inverse", (2, 1, 0.5), True),
                                  ("non-uniform parent without inverse", (2, 1, 0.5), False)):
        new_scene()
        bpy.ops.object.empty_add(location=(1, 2, 3), rotation=(0.5, 0.2, 0.1))
        parent = bpy.context.active_object
        parent.scale = scale
        bpy.ops.mesh.primitive_monkey_add()
        source = bpy.context.active_object
        source.data.shade_smooth()
        bpy.context.view_layer.update()
        source.parent = parent
        if inverse:
            source.matrix_parent_inverse = parent.matrix_world.inverted()
        source.location, source.rotation_euler = (0.3, 0.1, 0), (0, 0.4, 0)
        bpy.context.scene.optima.ratio = 1.0
        select(source)
        result, created = run(bpy.ops.object.optima_reduce)
        if not created:
            check(False, f"{label}: created")
            continue
        matrix, distance = world_error(created[0], source)
        median, p90 = normal_error(created[0], source)
        check(matrix < 1e-4 and distance < 1e-4 and median < 1,
              f"{label}: in place (matrix {matrix:.2g}, vertices {distance:.2g} of the size, normals {median:.2f} deg)")

    # Constraints are not copied: the result must still sit where the constrained source does.
    new_scene()
    bpy.ops.object.empty_add(location=(1, 2, 3))
    parent = bpy.context.active_object
    bpy.ops.object.empty_add(location=(-3, 0, 1))
    target = bpy.context.active_object
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    source.parent = parent
    source.constraints.new("COPY_LOCATION").target = target
    bpy.context.scene.optima.ratio = 1.0
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    if created:
        matrix, distance = world_error(created[0], source)
        check(matrix < 1e-4 and distance < 1e-4, f"parent and constraint: in place (matrix {matrix:.2g}, "
                                                 f"vertices {distance:.2g} of the size)")

    # A sheared parent deleted during the run: the result still sits where the source was.
    module = sys.modules[MODULE]
    new_scene()
    bpy.ops.object.empty_add(location=(1, 2, 3), rotation=(0.5, 0.2, 0.1))
    parent = bpy.context.active_object
    parent.scale = (2, 1, 0.5)
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    source.parent = parent
    source.location, source.rotation_euler = (0.3, 0.1, 0), (0, 0.4, 0)
    bpy.context.scene.optima.ratio = 1.0
    select(source)
    bpy.context.view_layer.update()
    world = source.matrix_world.copy()
    points = [world @ v.co for v in source.data.vertices]
    job = module.Job(bpy.context, "REDUCE")
    while not job.poll():
        time.sleep(0.05)
    bpy.data.objects.remove(parent)
    obj = job.finish(bpy.context)[0]
    bpy.context.view_layer.update()
    tree = kdtree.KDTree(len(points))
    for i, point in enumerate(points):
        tree.insert(point, i)
    tree.balance()
    distance = max(tree.find(obj.matrix_world @ v.co)[2] for v in obj.data.vertices)
    check(obj.parent is None and distance < 1e-4, f"parent deleted during the run: in place ({distance:.2g})")

    # An Armature parent deforms its child: the result has the posed shape already and gets a plain parent.
    new_scene()
    bpy.ops.object.armature_add()
    armature = bpy.context.active_object
    bpy.ops.mesh.primitive_monkey_add(location=(0, 0, 0.5), size=0.6)
    source = bpy.context.active_object
    source.parent, source.parent_type = armature, "ARMATURE"
    source.data.shade_smooth()
    bone = armature.pose.bones["Bone"]
    bone.rotation_mode, bone.rotation_euler = "XYZ", (0.8, 0, 0)
    bpy.context.scene.optima.ratio = 1.0
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    if created:
        matrix, distance = world_error(created[0], source)
        median = normal_error(created[0], source)[0]
        check(created[0].parent is armature and created[0].parent_type == "OBJECT" and distance < 1e-4 and median < 1,
              f"Armature parent: a plain parent, the posed shape ({created[0].parent_type}, vertices {distance:.2g}, "
              f"normals {median:.2f} deg)")

    new_scene()
    bpy.ops.object.armature_add()
    armature = bpy.context.active_object
    bpy.ops.mesh.primitive_monkey_add(location=(0, 0, 2))
    source = bpy.context.active_object
    source.parent, source.parent_type, source.parent_bone = armature, "BONE", "Bone"
    bpy.context.scene.optima.ratio = 1.0
    select(source)
    result, created = run(bpy.ops.object.optima_reduce)
    if not created:
        return check(False, "bone parent: created")
    obj = created[0]
    check(obj.parent is armature and obj.parent_type == "BONE" and obj.parent_bone == "Bone",
          f"bone parent kept ({obj.parent_type} {obj.parent_bone!r})")
    bone = armature.pose.bones["Bone"]
    bone.rotation_mode, bone.rotation_euler = "XYZ", (1, 0, 0)
    matrix = world_error(obj, source)[0]
    check(matrix < 1e-4, f"bone parent: follows the posed bone with the source (matrix {matrix:.2g})")


def test_linked():
    """A linked material and a local one of the same name each stay in their slot; a source in a linked
    collection gives a result in a local one, and a failure leaves no object behind."""
    new_scene()
    mat = material("Mat", (0, 0, 1, 1))
    collection = bpy.data.collections.new("LibCol")
    linked_obj = bpy.data.objects.new("LinkedObj", bpy.data.meshes.new("LinkedMesh"))
    bpy.ops.mesh.primitive_monkey_add()
    linked_obj.data = bpy.context.active_object.data
    bpy.data.objects.remove(bpy.context.active_object)
    linked_obj.data.materials.append(mat)
    collection.objects.link(linked_obj)
    library = os.path.join(SCRATCH, "library.blend")
    bpy.data.libraries.write(library, {mat, collection}, fake_user=True)
    new_scene()
    with bpy.data.libraries.load(library, link=True) as (_, into):
        into.materials, into.collections = ["Mat"], ["LibCol"]
    linked, local = into.materials[0], material("Mat", (1, 0, 0, 1))
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    source.data.materials.append(linked)
    source.data.materials.append(local)
    for polygon in source.data.polygons:
        polygon.material_index = 0 if polygon.center.x < 0 else 1
    bpy.context.scene.optima.ratio = 0.5
    result, created = run(bpy.ops.object.optima_reduce)
    if created:
        slots = list(created[0].data.materials)
        check(slots[0] is linked and slots[1] is local, f"linked and local 'Mat': each in its slot "
              f"{[(m.name, 'linked' if m.library else 'local') for m in slots]}")
        right = sum((p.center.x < 0) == (p.material_index == 0) for p in created[0].data.polygons
                    if abs(p.center.x) > 0.05)
        check(right >= 0.98 * sum(1 for p in created[0].data.polygons if abs(p.center.x) > 0.05),
              f"linked and local 'Mat': faces on their slot ({right})")
    else:
        check(False, "linked and local 'Mat': created")

    bpy.context.scene.collection.children.link(into.collections[0])
    bpy.context.view_layer.update()
    source = bpy.data.objects["LinkedObj"]
    select(source)
    objects = len(bpy.data.objects)
    result, created = run(bpy.ops.object.optima_reduce)
    check(result == {"FINISHED"} and len(created) == 1 and len(bpy.data.objects) == objects + 1,
          f"linked collection: one result, nothing leaked ({[o.name for o in created]})")
    if created:
        check([c.name for c in created[0].users_collection] == ["Scene Collection"] and created[0].visible_get(),
              f"linked collection: result in the scene's collection {[c.name for c in created[0].users_collection]}")
    check(not leftovers(), "linked: temporary folders removed")


def test_duplicate_slots():
    """A material in two slots: both slots stay, the faces of both go to the first."""
    new_scene()
    bpy.ops.mesh.primitive_monkey_add()
    source = bpy.context.active_object
    red, blue = material("Red", (1, 0, 0, 1)), material("Blue", (0, 0, 1, 1))
    for mat in (red, blue, red):
        source.data.materials.append(mat)
    for polygon in source.data.polygons:
        polygon.material_index = 0 if polygon.center.x < -0.3 else 1 if polygon.center.x < 0.3 else 2
    bpy.context.scene.optima.ratio = 1.0
    result, created = run(bpy.ops.object.optima_reduce)
    if created:
        mesh = created[0].data
        names = [m.name for m in mesh.materials]
        right = sum((mesh.materials[p.material_index] is red) == (abs(p.center.x) > 0.3) for p in mesh.polygons
                    if abs(abs(p.center.x) - 0.3) > 0.05)
        total = sum(1 for p in mesh.polygons if abs(abs(p.center.x) - 0.3) > 0.05)
        check(names == ["Red", "Blue", "Red"] and right >= 0.98 * total,
              f"duplicate slots: kept {names}, faces on their material ({right}/{total})")


def test_queue():
    """Runs go one after another: a script that calls an operator for many objects starts one optima at a time."""
    module = sys.modules[MODULE]
    new_scene()
    sources = [monkey(f"Queued{i}", levels=3, location=(3 * i, 0, 0)) for i in range(3)]
    bpy.context.scene.optima.ratio = 0.1
    queue = []
    for source in sources:
        select(source)
        queue.append(module.Job(bpy.context, "REDUCE"))
    peak, finished = 0, []
    try:
        while len(finished) < len(queue):
            for job in queue:
                if job not in finished and job.poll():
                    finished.append(job)
            peak = max(peak, sum(job.proc is not None and job.proc.poll() is None for job in queue))
            time.sleep(0.02)
        created = [job.finish(bpy.context)[0].name for job in queue]
    finally:
        for job in queue:
            job.cancel()
    check(peak == 1 and created == ["Queued0_reduced", "Queued1_reduced", "Queued2_reduced"],
          f"three jobs: at most {peak} optima at once, results {created}")


def test_shear_detection():
    """Only a real shear makes the export write a world-space copy: a large scale, a rotation and a place far
    from the origin give rounding of about 1e-5, not a shear."""
    module = sys.modules[MODULE]
    plain = Matrix.LocRotScale(Vector((1000, 2000, 3000)), Euler((-math.pi / 2, 0, 0)), Vector((100, 100, 100)))
    rounded = Matrix.LocRotScale(*plain.decompose())
    sheared = Matrix(((1, 0.3, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1)))
    check(not module.differs(rounded, plain), "scale 100, rotated, far away: no shear")
    check(module.differs(Matrix.LocRotScale(*sheared.decompose()), sheared), "a shear is found")


def test_normals_speed():
    """The step that carries the normals into local space must not freeze the window on a big mesh: 3M face
    corners in under 2.5 s on the test machine (passing the normals as an array took 4 s for that call
    alone). ponytail: an absolute ceiling for one machine; scale it if the tests run on slower ones."""
    module = sys.modules[MODULE]
    new_scene()
    bpy.ops.mesh.primitive_grid_add(x_subdivisions=867, y_subdivisions=867, rotation=(0.3, 0.2, 0))
    grid = bpy.context.active_object
    grid.scale = (1, 3, 0.5)
    bpy.context.view_layer.update()
    began = time.time()
    module.to_local(grid.data, grid.matrix_world)
    seconds = time.time() - began
    check(seconds < 2.5, f"normals of {len(grid.data.loops)} corners carried in {seconds:.2f} s")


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

    # Disabling, reloading or updating the extension frees a running operator without cancelling it.
    job = module.Job(bpy.context, "REDUCE")
    job.poll()
    addon_utils.disable(MODULE, default_set=True)
    time.sleep(0.2)
    check(job.proc.poll() is not None and not os.path.exists(job.work) and not leftovers(),
          "disabled while running: process stopped, folder removed")
    addon_utils.enable(MODULE, default_set=True)


def test_unregister():
    addon_utils.disable(MODULE, default_set=True)
    check(not any(hasattr(bpy.types, f"OBJECT_OT_optima_{n}") for n in ("reduce", "lods", "remesh")),
          "disabled: operators removed")
    check(not hasattr(bpy.types, "VIEW3D_PT_optima"), "disabled: panel removed")
    check("optima" not in bpy.types.Scene.bl_rna.properties, "disabled: scene settings removed")
    check(not any(getattr(f, "__module__", "") == MODULE for f in bpy.types.VIEW3D_MT_object.draw._draw_funcs),
          "disabled: Object menu entry removed")


addon_utils.enable(MODULE, default_set=True)
check(MODULE in bpy.context.preferences.addons, f"extension {MODULE} enabled")
for test in (test_registration, test_executable, test_reduce, test_reduce_bake, test_lods, test_remesh, test_mirrored,
             test_normals, test_slots, test_uvs_and_colours, test_faceless, test_scene_place, test_parents,
             test_linked, test_duplicate_slots, test_queue, test_shear_detection, test_normals_speed, test_cancel,
             test_unregister):
    print(f"-- {test.__name__}")
    try:
        test()
    except Exception as error:  # a crash in one test must not hide the others
        import traceback
        traceback.print_exc()
        check(False, f"{test.__name__} raised {error!r}")

print(f"\n{len(failures)} failure(s)" if failures else "\nall headless checks passed")
sys.exit(1 if failures else 0)
