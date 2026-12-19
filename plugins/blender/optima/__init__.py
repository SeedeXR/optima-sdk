# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
"""optima for Blender: reduce, make LODs of and remesh the selected meshes with the optima executable.

A run exports the evaluated meshes (modifiers applied, world space) to glTF in a temporary folder, runs
optima there one command at a time in a background process, and imports the results as new objects with
the transform and materials of their source. The sources are never changed. Nothing is added to the scene
until every command has succeeded, so a failed or cancelled run leaves the scene as it was. The temporary
folder is removed in every case. Guide: docs/blender.md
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
from bpy.props import BoolProperty, EnumProperty, FloatProperty, IntProperty, PointerProperty, StringProperty

# Where the install guide (docs/installation.md) puts the executable, after the PATH.
INSTALL_LOCATIONS = ("/usr/local/bin/optima", "/opt/homebrew/bin/optima", "~/.local/bin/optima",
                     r"C:\optima\bin\optima.exe")
SIZES = [(s, s, f"{s} x {s} pixels") for s in ("512", "1024", "2048", "4096")]


class OptimaError(Exception):
    """A problem the user can fix; its text is shown as it is."""


def find_optima():
    """Path of the optima executable: the preference if set, else the PATH, else the usual install locations."""
    path = bpy.context.preferences.addons[__package__].preferences.executable
    if path:
        found = shutil.which(bpy.path.abspath(path))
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
                       description="Unwrap the result and bake the source's detail into a normal map. "
                                   "Its materials become one new material with baked textures")
    remesh_bake: BoolProperty(name="Bake Normal Map",
                              description="Unwrap the result and bake the source's detail into a normal map. "
                                          "Its materials become one new material with baked textures")
    size: EnumProperty(name="Texture Size", items=SIZES, default="1024", description="Size of the baked textures")
    lod_levels: IntProperty(name="Levels", default=4, min=2, max=8,
                            description="Number of objects; LOD0 is the full mesh")
    lod_step: FloatProperty(name="Step", default=0.5, min=0.05, max=0.95,
                            description="Each level keeps this share of the triangles of the level before")
    screen_size: IntProperty(name="Screen Size", default=128, min=8, max=4096,
                             description="Height in pixels at which the result must look the same as the source")


def export_glb(context, obj, path, images):
    """Writes the evaluated mesh of `obj`, in world space, with its materials. Restores the selection."""
    selected, active = context.selected_objects, context.view_layer.objects.active
    for other in selected:
        other.select_set(False)
    obj.select_set(True)
    try:
        bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_apply=True,
                                  export_animations=False, export_skins=False, export_morph=False,
                                  export_image_format="AUTO" if images else "NONE")
    finally:
        obj.select_set(False)
        for other in selected:
            other.select_set(True)
        context.view_layer.objects.active = active


def glb_material_names(path):
    """Material name of each primitive, which is the order of the slots Blender's importer creates."""
    with open(path, "rb") as file:
        length = struct.unpack("<12xI4x", file.read(20))[0]
        gltf = json.loads(file.read(length))
    names = [material.get("name") for material in gltf.get("materials", [])]
    used = [p["material"] for p in gltf["meshes"][0]["primitives"] if "material" in p]
    return [names[i] for i in dict.fromkeys(used)]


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


def import_glb(path, name, matrix, baked, uv_name):
    """Adds the mesh of an optima result as object `name` with transform `matrix` and returns it.

    optima writes world coordinates; they are moved back into the source's local space. `baked` False: the
    importer's copies of the materials are replaced by the source's own materials of the same name. True: the
    material optima baked is named after the object. A path: a new material gets the normal map there."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path, merge_vertices=True, import_scene_as_collection=False)
    new = [o for o in bpy.data.objects if o not in before]
    obj = next(o for o in new if o.type == "MESH")
    for other in new:
        if other is not obj:
            bpy.data.objects.remove(other)
    obj.name = obj.data.name = name
    obj.data.transform(matrix.inverted_safe())
    if matrix.determinant() < 0:
        obj.data.flip_normals()  # a mirroring transform turned the faces inside out
    obj.matrix_world = matrix
    if isinstance(baked, str):
        obj.data.materials.append(normal_material(name, baked))
    elif baked:
        for slot in obj.material_slots:
            slot.material.name = name
        for image in {node.image for slot in obj.material_slots for node in slot.material.node_tree.nodes
                      if node.type == "TEX_IMAGE" and node.image}:
            image.name = f"{name}_{image.name}"
    else:
        for slot, material_name in zip(obj.material_slots, glb_material_names(path)):
            original = bpy.data.materials.get(material_name)
            if original and slot.material is not original:
                copy, slot.material = slot.material, original
                if not copy.users:
                    bpy.data.materials.remove(copy)
        if uv_name and obj.data.uv_layers:
            obj.data.uv_layers[0].name = uv_name
    return obj


class Job:
    """One run of optima over the selected meshes: poll() until it returns True, then finish(); or cancel()."""

    def __init__(self, context, kind):
        exe = find_optima()
        objects = [o for o in context.selected_objects if o.type == "MESH"]
        if not objects:
            raise OptimaError("Select one or more mesh objects")
        context.evaluated_depsgraph_get()  # brings matrix_world up to date after changes made by a script
        s = context.scene.optima
        bake = s.bake if kind == "REDUCE" else s.remesh_bake if kind == "REMESH" else False
        self.work = tempfile.mkdtemp(prefix="optima_")
        self.commands = []  # (label, argv)
        self.results = []   # (path, object name, matrix, baked as import_glb takes it, UV map name)
        self.proc = self.log = None
        self.done = 0
        try:
            for i, obj in enumerate(objects):
                work = lambda name: os.path.join(self.work, f"{i}_{name}")
                high, low, uv, out = work("high.glb"), work("low.glb"), work("uv.glb"), work("out.glb")
                export_glb(context, obj, high, images=bake)
                uv_name = obj.data.uv_layers.active.name if obj.data.uv_layers.active else None
                # bake -o combines the source's materials; without any there is only the normal map.
                combine = any(slot.material for slot in obj.material_slots)
                baked = bake and (True if combine else work("normal.png"))
                result = lambda path, name: self.results.append((path, name, obj.matrix_world.copy(), baked, uv_name))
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
        label = self.commands[min(self.done, len(self.commands) - 1)][0]
        return f"optima: {label} (step {min(self.done + 1, len(self.commands))} of {len(self.commands)})"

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
        argv = self.commands[self.done][1]
        self.log = open(os.path.join(self.work, "log.txt"), "w")
        try:
            self.proc = subprocess.Popen(argv, stdout=self.log, stderr=subprocess.STDOUT, cwd=self.work,
                                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError as error:
            raise OptimaError(f"cannot run {argv[0]}: {error.strerror}") from None
        return False

    def finish(self):
        """Adds the results to the scene, selects them and returns them."""
        created = []
        try:
            for path, name, matrix, baked, uv_name in self.results:
                created.append(import_glb(path, name, matrix, baked, uv_name))
        except BaseException:
            for obj in created:
                bpy.data.objects.remove(obj)
            raise
        finally:
            self.cleanup()
        for obj in bpy.context.selected_objects:
            obj.select_set(False)
        for obj in created:
            obj.select_set(True)
        bpy.context.view_layer.objects.active = created[0]
        return created

    def cancel(self):
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        self.cleanup()

    def cleanup(self):
        if self.log:
            self.log.close()
        shutil.rmtree(self.work, ignore_errors=True)


class OptimaOperator:
    """Shared by the operators. From the UI (invoke) a run goes on in the background and Esc cancels it;
    from a script (execute) the call waits for the result."""
    bl_options = {"REGISTER", "UNDO"}
    kind = ""
    job = timer = None

    @classmethod
    def poll(cls, context):
        return context.mode == "OBJECT" and any(o.type == "MESH" for o in context.selected_objects)

    def execute(self, context):
        try:
            job = Job(context, self.kind)
            try:
                while not job.poll():
                    time.sleep(0.05)
            except BaseException:
                job.cancel()
                raise
            return self.finished(job.finish())
        except Exception as error:
            return self.failed(error)

    def invoke(self, context, event):
        try:
            self.job = Job(context, self.kind)
            self.job.poll()
        except Exception as error:
            if self.job:
                self.job.cancel()
            return self.failed(error)
        self.timer = context.window_manager.event_timer_add(0.1, window=context.window)
        context.window_manager.modal_handler_add(self)
        context.workspace.status_text_set(f"{self.job.status}. Esc to cancel")
        return {"RUNNING_MODAL"}

    def modal(self, context, event):
        if event.type == "ESC" and event.value == "PRESS":
            self.cancel(context)
            self.report({"WARNING"}, "optima: cancelled")
            return {"CANCELLED"}
        if event.type != "TIMER":
            return {"PASS_THROUGH"}
        try:
            if not self.job.poll():
                context.workspace.status_text_set(f"{self.job.status}. Esc to cancel")
                return {"PASS_THROUGH"}
            self.stop(context)
            return self.finished(self.job.finish())
        except Exception as error:
            self.cancel(context)
            return self.failed(error)

    def cancel(self, context):
        """Also called by Blender when it ends the run itself, for example when a file is opened."""
        self.stop(context)
        self.job.cancel()

    def stop(self, context):
        if self.timer:
            context.window_manager.event_timer_remove(self.timer)
            self.timer = None
        if context.workspace:
            context.workspace.status_text_set(None)

    def finished(self, created):
        counts = ", ".join(f"{obj.name} {len(obj.data.polygons)}" for obj in created)
        self.report({"INFO"}, f"optima: {counts} triangles")
        return {"FINISHED"}

    def failed(self, error):
        if not isinstance(error, OptimaError):
            traceback.print_exc()  # for a bug report; the user sees the message only
        self.report({"ERROR"}, str(error) if isinstance(error, OptimaError) else f"optima: unexpected error: {error}")
        return {"CANCELLED"}


class OBJECT_OT_optima_reduce(OptimaOperator, bpy.types.Operator):
    """Add a reduced copy of each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_reduce"
    bl_label = "Reduce"
    kind = "REDUCE"


class OBJECT_OT_optima_lods(OptimaOperator, bpy.types.Operator):
    """Add a chain of LOD objects for each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_lods"
    bl_label = "Make LODs"
    kind = "LODS"


class OBJECT_OT_optima_remesh(OptimaOperator, bpy.types.Operator):
    """Add a remeshed copy of each selected mesh, with the settings of the optima sidebar tab"""
    bl_idname = "object.optima_remesh"
    bl_label = "Remesh"
    kind = "REMESH"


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
        box.prop(s, "bake")
        if s.bake:
            box.prop(s, "size")
        box.operator(OBJECT_OT_optima_reduce.bl_idname)

        box = layout.box()
        box.label(text="LODs", icon="MOD_DECIM")
        box.prop(s, "lod_levels")
        box.prop(s, "lod_step")
        box.operator(OBJECT_OT_optima_lods.bl_idname)

        box = layout.box()
        box.label(text="Remesh", icon="MOD_REMESH")
        box.prop(s, "screen_size")
        box.prop(s, "remesh_bake")
        if s.remesh_bake:
            box.prop(s, "size")
        box.operator(OBJECT_OT_optima_remesh.bl_idname)


class VIEW3D_MT_optima(bpy.types.Menu):
    bl_label = "optima"

    def draw(self, context):
        for op in (OBJECT_OT_optima_reduce, OBJECT_OT_optima_lods, OBJECT_OT_optima_remesh):
            self.layout.operator(op.bl_idname)


def object_menu(self, context):
    self.layout.menu(VIEW3D_MT_optima.__name__)


classes = (OptimaPreferences, OptimaSettings, OBJECT_OT_optima_reduce, OBJECT_OT_optima_lods,
           OBJECT_OT_optima_remesh, VIEW3D_PT_optima, VIEW3D_MT_optima)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.Scene.optima = PointerProperty(type=OptimaSettings)
    bpy.types.VIEW3D_MT_object.append(object_menu)


def unregister():
    bpy.types.VIEW3D_MT_object.remove(object_menu)
    del bpy.types.Scene.optima
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)
