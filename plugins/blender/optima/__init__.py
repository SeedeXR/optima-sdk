# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""optima for Blender: reduce, make LODs of and remesh the selected meshes with the optima executable.

A run exports the evaluated meshes (modifiers applied, world space) to glTF in a temporary folder, runs
optima there one command at a time in a background process, and imports the results as new objects with
the transform, parent, collections, material slots, UV map and colour names of their source. The sources
are never changed. Nothing is added to the scene until every command has succeeded, so a failed or
cancelled run leaves the scene as it was. The temporary folder is removed when the run ends, is cancelled
or fails, and when the extension is disabled during a run. Guide: docs/blender.md
"""
import json
import os
import shutil
import struct
import subprocess
import tempfile
import time
import traceback

import bpy
import numpy as np
from mathutils import Matrix
from bpy.props import BoolProperty, EnumProperty, FloatProperty, IntProperty, PointerProperty, StringProperty

# Where the install guide (docs/installation.md) puts the executable, after the PATH.
INSTALL_LOCATIONS = ("/usr/local/bin/optima", "/opt/homebrew/bin/optima", "~/.local/bin/optima",
                     r"C:\optima\bin\optima.exe")
SIZES = [(s, s, f"{s} x {s} pixels") for s in ("512", "1024", "2048", "4096")]
# Live jobs in the order they were made. They run one after another, so that a script calling an operator for many
# objects does not start as many processes at once; unregister() cancels them, as Blender frees modal operators
# without cancelling them.
jobs = []
handover = []  # a job made by execute() in the UI, for the invoke() that runs it in the background


class OptimaError(Exception):
    """A problem the user can fix; its text is shown as it is."""


def find_optima():
    """Path of the optima executable: the preference if set, else the PATH, else the usual install locations."""
    path = bpy.context.preferences.addons[__package__].preferences.executable
    if path:
        found = shutil.which(os.path.expanduser(bpy.path.abspath(path)))
        if not found:
            raise OptimaError(f"optima executable not found at {path}. Fix the path in Preferences > Add-ons > optima")
        return found
    for name in ("optima", *INSTALL_LOCATIONS):
        found = shutil.which(os.path.expanduser(name))
        if found:
            return found
    raise OptimaError("optima executable not found on the PATH or in the usual install locations. "
                      "Install optima, or set its path in Preferences > Add-ons > optima")


class OptimaPreferences(bpy.types.AddonPreferences):
    bl_idname = __package__

    executable: StringProperty(name="optima executable", subtype="FILE_PATH",
                               description="Leave empty to find it on the PATH and in the usual install locations")

    def draw(self, context):
        self.layout.prop(self, "executable")
        try:
            self.layout.label(text=f"Using {find_optima()}", icon="CHECKMARK")
        except OptimaError as error:
            self.layout.label(text=str(error), icon="ERROR")


class OptimaSettings(bpy.types.PropertyGroup):
    """The settings of the sidebar panel, stored in the scene. The operators read them."""
    target: EnumProperty(name="Target", items=[("RATIO", "Ratio", "Keep a share of the triangles"),
                                               ("TRIANGLES", "Triangles", "Keep this many triangles of each object")])
    ratio: FloatProperty(name="Ratio", default=0.25, min=0.001, max=1.0, description="Share of the triangles to keep")
    triangles: IntProperty(name="Triangles", default=5000, min=4, description="Triangles to keep of each object")
    bake: BoolProperty(name="Bake Normal Map",
                       description="Reduce and Remesh: unwrap the result and bake the source's detail into a normal "
                                   "map. Its materials become one new material with baked textures")
    size: EnumProperty(name="Texture Size", items=SIZES, default="1024", description="Size of the baked textures")
    lod_levels: IntProperty(name="Levels", default=4, min=2, max=8,
                            description="Number of objects; LOD0 is the full mesh")
    lod_step: FloatProperty(name="Step", default=0.5, min=0.05, max=0.95,
                            description="Each level keeps this share of the triangles of the level before")
    screen_size: IntProperty(name="Screen Size", default=128, min=8, max=4096,
                             description="Height in pixels at which the result must look the same as the source")


def export_glb(context, obj, path, images):
    """Writes the evaluated mesh of `obj`, in world space, with its materials, UV maps and render colour
    attribute (optima keeps one). Restores the selection.

    A glTF node holds location, rotation and scale but no shear, which a rotated parent with a non-uniform
    scale gives, and the exporter leaves out the deformation of an Armature parent. In these cases a copy of the
    evaluated mesh, already in world space, is written instead."""
    matrix = obj.matrix_world
    if obj.parent_type != "ARMATURE" and not differs(Matrix.LocRotScale(*matrix.decompose()), matrix):
        return export_selected(context, obj, path, images)
    depsgraph = context.evaluated_depsgraph_get()
    mesh = bpy.data.meshes.new_from_object(obj.evaluated_get(depsgraph), preserve_all_data_layers=True,
                                           depsgraph=depsgraph)
    copy = bpy.data.objects.new(obj.name, mesh)
    try:
        to_local(mesh, matrix.inverted())  # into world space
        context.scene.collection.objects.link(copy)
        for slot, original in zip(copy.material_slots, obj.material_slots):
            slot.link, slot.material = original.link, original.material
        export_selected(context, copy, path, images)
    finally:
        bpy.data.objects.remove(copy)
        bpy.data.meshes.remove(mesh)


def differs(a, b):
    """True if two 4x4 matrices differ by more than float rounding, relative to their largest element."""
    scale = max(1.0, *(abs(x) for row in b for x in row))
    return any(abs(x - y) > 1e-6 * scale for ra, rb in zip(a, b) for x, y in zip(ra, rb))


def export_selected(context, obj, path, images):
    selected, active = context.selected_objects, context.view_layer.objects.active
    for other in selected:
        other.select_set(False)
    obj.select_set(True)
    try:
        bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_apply=True,
                                  export_animations=False, export_skins=False, export_morph=False,
                                  export_vertex_color="ACTIVE", export_all_vertex_colors=False,
                                  export_image_format="AUTO" if images else "NONE")
    finally:
        obj.select_set(False)
        for other in selected:
            other.select_set(True)
        context.view_layer.objects.active = active


def key(block):
    """Name and library of a data-block, as bpy.data collections take them; None for none."""
    return (block.name, block.library.filepath if block.library else None) if block else None


def describe(obj, mesh):
    """What the result takes from its source, by name, so that it survives undo during a run.

    `gltf_slots`: the source slot of each glTF material, in the exporter's order (the order of the slots
    that faces use, each material once); `empty_slot`: the first used slot without a material."""
    uvs, colours = mesh.uv_layers, mesh.color_attributes
    materials = [slot.material for slot in obj.material_slots]
    indices = np.empty(len(mesh.polygons), np.int32)
    mesh.polygons.foreach_get("material_index", indices)
    used = [int(i) for i in np.unique(np.minimum(indices, max(len(materials) - 1, 0)))] if materials else []
    gltf_slots, seen = [], set()
    for i in used:
        if materials[i] and materials[i] not in seen:
            seen.add(materials[i])
            gltf_slots.append(i)
    return dict(matrix=obj.matrix_world.copy(), parent=key(obj.parent), parent_type=obj.parent_type,
                parent_bone=obj.parent_bone, parent_vertices=tuple(obj.parent_vertices),
                parent_inverse=obj.matrix_parent_inverse.copy(), basis=obj.matrix_basis.copy(),
                collections=[key(c) for c in obj.users_collection], slots=[key(m) for m in materials],
                gltf_slots=gltf_slots, empty_slot=next((i for i in used if not materials[i]), None),
                uvs=[u.name for u in uvs], uv_active=uvs.active_index,
                uv_render=next((i for i, u in enumerate(uvs) if u.active_render), 0),
                colour=colours[colours.render_color_index].name if 0 <= colours.render_color_index < len(colours)
                else None)


def glb_materials(path):
    """glTF material index of each slot Blender's importer creates, in its order; None for none."""
    with open(path, "rb") as file:
        length = struct.unpack("<12xI4x", file.read(20))[0]
        gltf = json.loads(file.read(length))
    return list(dict.fromkeys(p.get("material") for p in gltf["meshes"][0]["primitives"]))


def corner_keys(mesh):
    """(polygon, vertex) of each face corner as one number: flip_normals() reorders the corners."""
    totals = np.empty(len(mesh.polygons), np.int32)
    mesh.polygons.foreach_get("loop_total", totals)
    verts = np.empty(len(mesh.loops), np.int32)
    mesh.loops.foreach_get("vertex_index", verts)
    return np.repeat(np.arange(len(totals), dtype=np.int64), totals) * len(mesh.vertices) + verts


def to_local(mesh, matrix):
    """Moves a mesh from world space into the local space of `matrix`, with its custom normals. Mesh.transform
    alone bends them under a non-uniform scale, and a mirroring matrix turns the faces inside out."""
    normals = np.empty((len(mesh.loops), 3), np.float32)
    mesh.corner_normals.foreach_get("vector", normals.ravel())
    keys = corner_keys(mesh)
    mesh.transform(matrix.inverted_safe())
    if matrix.determinant() < 0:
        mesh.flip_normals()
        moved = np.empty_like(normals)
        moved[np.argsort(corner_keys(mesh))] = normals[np.argsort(keys)]
        normals = moved
    normals = normals @ np.array(matrix.to_3x3(), np.float32)  # world to local: the transpose of the matrix
    normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-12)
    mesh.normals_split_custom_set(normals.tolist())  # a list: 6 times faster than the array on 3M corners


def import_glb(context, path, name, source, baked):
    """Adds the mesh of an optima result as object `name` in the place of `source` (see describe()).

    `baked` False: the result gets the source's material slots, UV map names and colour name. True: the
    material optima baked is named after the object. A path: a new material gets the normal map there."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path, merge_vertices=True, import_scene_as_collection=False)
    new = [o for o in bpy.data.objects if o not in before]
    obj = next(o for o in new if o.type == "MESH")
    for other in new:
        if other is not obj:
            bpy.data.objects.remove(other)
    try:
        place(context, obj, name, source, baked, path)
    except BaseException:
        bpy.data.objects.remove(obj)
        raise
    return obj


def place(context, obj, name, source, baked, path):
    """Gives the imported `obj` its name, transform, parent, collections, materials, UV and colour names."""
    obj.name = obj.data.name = name
    mesh = obj.data
    to_local(mesh, source["matrix"])

    # The importer links to the active collection, which may be hidden: use the source's, if they are local.
    collections = [c for c in (bpy.data.collections.get(k) for k in source["collections"] if k) if c and not c.library]
    for collection in list(obj.users_collection):
        collection.objects.unlink(obj)
    for collection in collections or [context.scene.collection]:
        collection.objects.link(obj)
    # The same parent setup as the source: a world matrix alone cannot hold the shear that a non-uniformly scaled,
    # rotated parent gives, and a bone parent moves with its bone. An Armature parent becomes a plain one: the
    # mesh already has the posed shape and must not be deformed again.
    matrix = source["matrix"]
    parent = bpy.data.objects.get(source["parent"]) if source["parent"] else None
    if parent:
        obj.parent = parent
        obj.parent_type = "OBJECT" if source["parent_type"] == "ARMATURE" else source["parent_type"]
        obj.parent_bone = source["parent_bone"]
        if source["parent_type"] in ("VERTEX", "VERTEX_3"):
            obj.parent_vertices = source["parent_vertices"]
        obj.matrix_parent_inverse = source["parent_inverse"]
        obj.matrix_basis = source["basis"]
    else:
        obj.matrix_world = matrix
    # Constraints are not copied, and a parent may have been deleted during the run: put the result where the
    # source was, by the parent inverse (a full matrix, so a shear stays) or else by moving the mesh.
    context.view_layer.update()
    if parent and differs(obj.matrix_world, matrix):
        basis, inverse = source["basis"], source["parent_inverse"]
        obj.matrix_parent_inverse = inverse @ basis @ obj.matrix_world.inverted_safe() @ matrix @ basis.inverted_safe()
        context.view_layer.update()
    if differs(obj.matrix_world, matrix):
        to_local(mesh, matrix.inverted_safe() @ obj.matrix_world)

    if isinstance(baked, str):
        mesh.materials.append(normal_material(name, baked))
    elif baked:
        for slot in obj.material_slots:
            slot.material.name = name
        for image in {node.image for slot in obj.material_slots for node in slot.material.node_tree.nodes
                      if node.type == "TEX_IMAGE" and node.image}:
            image.name = f"{name}_{image.name}"
    else:
        restore_slots(mesh, glb_materials(path), source)
        uvs = mesh.uv_layers
        for i, layer in enumerate(uvs):  # two passes, so that no new name is taken while renaming
            layer.name = f"optima_{i}"
        for layer, uv_name in zip(uvs, source["uvs"]):
            layer.name = uv_name
        if source["uv_active"] < len(uvs):
            uvs.active_index = source["uv_active"]
        if source["uv_render"] < len(uvs):
            uvs[source["uv_render"]].active_render = True
    if source["colour"] and mesh.color_attributes:
        mesh.color_attributes[0].name = source["colour"]
        mesh.color_attributes.active_color_index = mesh.color_attributes.render_color_index = 0


def restore_slots(mesh, imported, source):
    """Gives `mesh` the source's material slots, in order and with the empty ones, and moves each face to
    the slot of its material: the first slot, if the source has the material in several. `imported` is the
    glTF material index of each imported slot. optima adds a material for faces without one, after the others."""
    gltf_slots, slots = source["gltf_slots"], source["slots"]
    empty = source["empty_slot"] if source["empty_slot"] is not None else 0
    target = [gltf_slots[i] if i is not None and i < len(gltf_slots) else empty for i in imported]
    indices = np.empty(len(mesh.polygons), np.int32)
    mesh.polygons.foreach_get("material_index", indices)
    copies = [m for m in mesh.materials if m]
    mesh.materials.clear()
    for slot in slots:
        mesh.materials.append(bpy.data.materials.get(slot) if slot else None)
    if target:
        mesh.polygons.foreach_set("material_index", np.array(target, np.int32)[np.minimum(indices, len(target) - 1)])
    for copy in copies:
        if not copy.users:
            bpy.data.materials.remove(copy)


def normal_material(name, path):
    """A new material with the normal map at `path`, packed into the .blend file."""
    image = bpy.data.images.load(path)
    image.name = f"{name}_normal"
    image.colorspace_settings.name = "Non-Color"
    image.pack()
    material = bpy.data.materials.new(name)
    nodes, links = material.node_tree.nodes, material.node_tree.links
    texture, normal_map = nodes.new("ShaderNodeTexImage"), nodes.new("ShaderNodeNormalMap")
    texture.image = image
    links.new(texture.outputs["Color"], normal_map.inputs["Color"])
    links.new(normal_map.outputs["Normal"], nodes["Principled BSDF"].inputs["Normal"])
    return material


class Job:
    """One run of optima over the selected meshes: poll() until it returns True, then finish(); or cancel()."""

    def __init__(self, context, kind):
        exe = find_optima()
        depsgraph = context.evaluated_depsgraph_get()  # also brings matrix_world up to date after script changes
        objects = [o for o in context.selected_objects if o.type == "MESH"]
        self.skipped = [o.name for o in objects if not o.evaluated_get(depsgraph).data.polygons]
        objects = [o for o in objects if o.name not in self.skipped]
        if not objects:
            raise OptimaError(f"No faces to work on in {', '.join(self.skipped)}" if self.skipped else
                              "Select one or more mesh objects")
        s = context.scene.optima
        bake = s.bake and kind != "LODS"
        self.work = tempfile.mkdtemp(prefix="optima_")
        self.commands = []  # (label, argv)
        self.results = []   # (path, object name, describe() of the source, baked as import_glb takes it)
        self.proc = self.log = self.timer = self.workspace = None
        self.done = 0
        jobs.append(self)
        try:
            for i, obj in enumerate(objects):
                work = lambda name: os.path.join(self.work, f"{i}_{name}")
                high, low, uv, out = work("high.glb"), work("low.glb"), work("uv.glb"), work("out.glb")
                source = describe(obj, obj.evaluated_get(depsgraph).data)
                export_glb(context, obj, high, images=bake)
                # bake -o combines the source's materials; without any there is only the normal map.
                combine = any(source["slots"])
                baked = bake and (True if combine else work("normal.png"))
                result = lambda path, name: self.results.append((path, name, source, baked))
                if kind == "LODS":
                    ratios = [s.lod_step ** level for level in range(s.lod_levels)]
                    self.add(obj, "make LODs", exe, "lod", high, "--ratios", ",".join(f"{r:.6g}" for r in ratios),
                             "--prefix", work("lod"))
                    for level in range(s.lod_levels):
                        result(work(f"lod_lod{level}.glb"), f"{obj.name}_LOD{level}")
                    continue
                if kind == "REDUCE":
                    target = ["--ratio", f"{s.ratio:.6g}"] if s.target == "RATIO" else ["--triangles", s.triangles]
                    self.add(obj, "reduce", exe, "simplify", high, "-o", low, *target)
                else:
                    self.add(obj, "remesh", exe, "remesh", high, "-o", low, "--on-screen-size", s.screen_size)
                if bake:
                    self.add(obj, "unwrap", exe, "atlas", low, "-o", uv, "--size", s.size)
                    self.add(obj, "bake", exe, "bake", high, uv, *(["-o", out] if combine else []),
                             "--size", s.size, "--normal", work("normal.png"))
                name = f"{obj.name}_{'reduced' if kind == 'REDUCE' else 'remeshed'}"
                result((out if combine else uv) if bake else low, name)
        except BaseException:
            self.cleanup()
            raise

    def add(self, obj, label, *argv):
        self.commands.append((f"{obj.name}: {label}", [str(a) for a in argv]))

    @property
    def status(self):
        if self.proc is None and self.earlier():
            return f"optima: waiting for {self.earlier()} earlier run(s). Esc to cancel"
        return f"optima: {self.commands[self.done][0]} (step {self.done + 1} of {len(self.commands)}). Esc to cancel"

    def earlier(self):
        """Earlier jobs whose commands are not all finished: this one waits for them."""
        return sum(job.done < len(job.commands) for job in jobs[:jobs.index(self)]) if self in jobs else 0

    def poll(self):
        """Advances the run without waiting. True when every command has finished; OptimaError if one failed."""
        if self.proc:
            if self.proc.poll() is None:
                return False
            self.log.close()
            with open(self.log.name, encoding="utf-8", errors="replace") as file:
                output = file.read().strip()
            print(output)
            label = self.commands[self.done][0]
            if self.proc.returncode != 0:
                last = output.splitlines()[-1] if output else f"exit code {self.proc.returncode}"
                raise OptimaError(f"optima failed at {label}: {last}")
            self.proc = None
            self.done += 1
        if self.done == len(self.commands):
            return True
        if self.earlier():
            return False
        argv = self.commands[self.done][1]
        self.log = open(os.path.join(self.work, "log.txt"), "w")
        try:
            self.proc = subprocess.Popen(argv, stdout=self.log, stderr=subprocess.STDOUT, cwd=self.work,
                                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError as error:
            raise OptimaError(f"cannot run {argv[0]}: {error.strerror}") from None
        return False

    def finish(self, context):
        """Adds the results to the scene, selects them and returns them."""
        created = []
        try:
            for path, name, source, baked in self.results:
                created.append(import_glb(context, path, name, source, baked))
        except BaseException:
            for obj in created:
                bpy.data.objects.remove(obj)
            raise
        finally:
            self.cleanup()
        for obj in context.selected_objects:
            obj.select_set(False)
        for obj in created:
            obj.select_set(True)
        context.view_layer.objects.active = created[0]
        return created

    def cancel(self):
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        self.cleanup()

    def cleanup(self):
        """Removes the temporary folder and, for a run in the background, its timer and status text."""
        if self in jobs:
            jobs.remove(self)
        if self.log:
            self.log.close()
        shutil.rmtree(self.work, ignore_errors=True)
        if self.timer:
            bpy.context.window_manager.event_timer_remove(self.timer)
            self.timer = None
        if self.workspace:
            try:
                self.workspace.status_text_set(None)
            except ReferenceError:  # the file was closed
                pass
            self.workspace = None


class OptimaOperator:
    """Shared by the operators. In the UI (a click, the menu, Repeat Last, a script) a run goes on in the
    background and Esc cancels it; in blender --background the call waits for the result."""
    bl_options = {"REGISTER", "UNDO"}
    kind = ""
    job = None

    @classmethod
    def poll(cls, context):
        return bool(handover) or context.mode == "OBJECT" and any(o.type == "MESH" for o in context.selected_objects)

    def invoke(self, context, event):
        try:
            job = handover.pop() if handover else Job(context, self.kind)
        except Exception as error:
            return self.failed(error)
        return self.start(context, job)

    def execute(self, context):
        try:
            job = Job(context, self.kind)  # exports now, with the selection and settings of this call
        except Exception as error:
            return self.failed(error)
        if context.window and not bpy.app.background:
            # Repeat Last or a script in the UI: the job goes on in the background, in an invoke() of the operator
            # made by a timer. (Going modal from execute() crashes Blender when Repeat Last ends the run.)
            override = dict(window=context.window, area=context.area, region=context.region)
            group, name = self.bl_rna.identifier.split("_OT_")  # OBJECT_OT_optima_reduce
            def invoke_later():
                if job not in jobs:  # cancelled meanwhile: the extension was disabled or a file was loaded
                    return
                handover.append(job)
                try:
                    with bpy.context.temp_override(**override):
                        getattr(getattr(bpy.ops, group.lower()), name)("INVOKE_DEFAULT")
                except Exception:
                    traceback.print_exc()
                finally:
                    if job in handover:  # invoke() did not take it
                        handover.remove(job)
                        job.cancel()
            bpy.app.timers.register(invoke_later)
            return {"CANCELLED"}
        try:
            while not job.poll():
                time.sleep(0.05)
            return self.finished(job, job.finish(context))
        except Exception as error:
            return self.failed(error)
        finally:
            job.cancel()

    def start(self, context, job):
        try:
            job.poll()
        except Exception as error:
            job.cancel()
            return self.failed(error)
        self.job = job
        job.timer = context.window_manager.event_timer_add(0.1, window=context.window)
        job.workspace = context.workspace
        job.workspace.status_text_set(job.status)
        context.window_manager.modal_handler_add(self)
        return {"RUNNING_MODAL"}

    def modal(self, context, event):
        if self.job not in jobs:  # Esc in another run's handler cancelled this one too
            return {"CANCELLED"}
        if event.type == "ESC" and event.value == "PRESS":  # only the newest handler sees it: stop every run
            for job in list(jobs):
                job.cancel()
            self.report({"WARNING"}, "optima: cancelled")
            return {"CANCELLED"}
        if event.type != "TIMER":
            return {"PASS_THROUGH"}
        try:
            if not self.job.poll():
                # The status bar is shared: it shows the run that is going, not one that waits for it.
                self.job.workspace.status_text_set(next((job.status for job in jobs if job.proc), self.job.status))
            elif context.mode != "OBJECT":  # adding objects would end Edit Mode or painting
                self.job.workspace.status_text_set("optima: finished. The results are added when you return to "
                                                   "Object Mode. Esc to cancel")
            else:
                return self.finished(self.job, self.job.finish(context))
            return {"PASS_THROUGH"}
        except Exception as error:
            self.job.cancel()
            return self.failed(error)

    def cancel(self, context):
        """Called by Blender when it ends the run itself, for example when a file is opened."""
        self.job.cancel()

    def finished(self, job, created):
        counts = ", ".join(f"{obj.name} {len(obj.data.polygons)}" for obj in created)
        skipped = f"; skipped {', '.join(job.skipped)}: no faces" if job.skipped else ""
        self.report({"WARNING" if skipped else "INFO"}, f"optima: {counts} triangles{skipped}")
        return {"FINISHED"}

    def failed(self, error):
        if not isinstance(error, OptimaError):
            traceback.print_exc()  # for a bug report; the user sees the message only
        self.report({"ERROR"}, str(error) if isinstance(error, OptimaError) else f"optima: unexpected error: {error}")
        return {"CANCELLED"}


class OBJECT_OT_optima_reduce(OptimaOperator, bpy.types.Operator):
    """Add a reduced copy of each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_reduce"
    bl_label = "Reduce with optima"
    kind = "REDUCE"


class OBJECT_OT_optima_lods(OptimaOperator, bpy.types.Operator):
    """Add a chain of LOD objects for each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_lods"
    bl_label = "Make LODs with optima"
    kind = "LODS"


class OBJECT_OT_optima_remesh(OptimaOperator, bpy.types.Operator):
    """Add a remeshed copy of each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_remesh"
    bl_label = "Remesh with optima"
    kind = "REMESH"


OPERATORS = (OBJECT_OT_optima_reduce, OBJECT_OT_optima_lods, OBJECT_OT_optima_remesh)


class VIEW3D_PT_optima(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "optima"
    bl_label = "optima"

    def draw(self, context):
        s = context.scene.optima
        layout = self.layout
        layout.use_property_split = True
        layout.use_property_decorate = False
        try:
            find_optima()
        except OptimaError:
            column = layout.column()
            column.alert = True
            column.label(text="optima executable not found", icon="ERROR")
            column.operator("preferences.addon_show", text="Set Its Path").module = __package__

        box = layout.box()
        box.label(text="Reduce", icon="MOD_DECIM")
        box.prop(s, "target")
        box.prop(s, "ratio" if s.target == "RATIO" else "triangles")
        box.operator(OBJECT_OT_optima_reduce.bl_idname, text="Reduce")

        box = layout.box()
        box.label(text="Remesh", icon="MOD_REMESH")
        box.prop(s, "screen_size")
        box.operator(OBJECT_OT_optima_remesh.bl_idname, text="Remesh")

        box = layout.box()
        box.label(text="Reduce and Remesh", icon="TEXTURE")
        box.prop(s, "bake")
        if s.bake:
            box.prop(s, "size")

        box = layout.box()
        box.label(text="LODs", icon="MOD_DECIM")
        box.prop(s, "lod_levels")
        box.prop(s, "lod_step")
        box.operator(OBJECT_OT_optima_lods.bl_idname, text="Make LODs")


def object_menu(self, context):
    self.layout.separator()
    for op in OPERATORS:
        self.layout.operator(op.bl_idname)


classes = (OptimaPreferences, OptimaSettings, *OPERATORS, VIEW3D_PT_optima)


@bpy.app.handlers.persistent
def cancel_unattached(*_):
    """Before a file loads: a job made by execute() whose invoke() has not come yet would be lost with its timer."""
    for job in list(jobs):
        if job.timer is None:
            job.cancel()


def register():
    bpy.app.handlers.load_pre.append(cancel_unattached)
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.Scene.optima = PointerProperty(type=OptimaSettings)
    bpy.types.VIEW3D_MT_object.append(object_menu)


def unregister():
    bpy.app.handlers.load_pre.remove(cancel_unattached)
    for job in list(jobs):
        job.cancel()
    bpy.types.VIEW3D_MT_object.remove(object_menu)
    del bpy.types.Scene.optima
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)
