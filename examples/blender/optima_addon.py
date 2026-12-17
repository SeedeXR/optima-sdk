# optima for Blender: reduce the selected mesh, optionally with new UVs and a baked normal map.
# MIT license. Guide: docs/blender.md
#
# Install: Edit > Preferences > Add-ons > Install from Disk, choose this file, enable it and set the
# path of the optima executable. Use: Object > Reduce with optima.
bl_info = {
    "name": "optima",
    "author": "Seede XR & Contributors",
    "version": (0, 1, 0),
    "blender": (4, 2, 0),
    "location": "Object > Reduce with optima",
    "description": "Reduce, unwrap and bake meshes with the optima command-line tool",
    "category": "Object",
}

import json
import os
import shutil
import struct
import subprocess
import tempfile

import bpy
from bpy.props import BoolProperty, EnumProperty, FloatProperty, StringProperty


class OptimaPreferences(bpy.types.AddonPreferences):
    bl_idname = __name__

    executable: StringProperty(name="optima executable", subtype="FILE_PATH",
                               description="Leave empty to use the one on the PATH")

    def draw(self, context):
        self.layout.prop(self, "executable")


def find_optima():
    addon = bpy.context.preferences.addons.get(__name__)
    path = bpy.path.abspath(addon.preferences.executable) if addon and addon.preferences.executable else "optima"
    found = shutil.which(path)
    if not found:
        raise RuntimeError(f"optima executable not found: {path} (set it in the add-on preferences)")
    return found


def run(*args):
    result = subprocess.run([find_optima(), *map(str, args)], capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or f"optima exited with code {result.returncode}")
    return result.stdout.strip()


def glb_material_names(path):
    """Material name of each primitive, which is the order of the slots Blender creates."""
    with open(path, "rb") as file:
        length = struct.unpack("<12xI4x", file.read(20))[0]
        gltf = json.loads(file.read(length))
    names = [material.get("name") for material in gltf.get("materials", [])]
    used = [p["material"] for p in gltf["meshes"][0]["primitives"] if "material" in p]
    return [names[i] for i in dict.fromkeys(used)]


def baked_material(name, normal_path):
    image = bpy.data.images.load(normal_path)
    image.colorspace_settings.name = "Non-Color"
    image.pack()  # the file is temporary
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    nodes, links = material.node_tree.nodes, material.node_tree.links
    texture = nodes.new("ShaderNodeTexImage")
    texture.image = image
    normal_map = nodes.new("ShaderNodeNormalMap")
    shader = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    links.new(texture.outputs["Color"], normal_map.inputs["Color"])
    links.new(normal_map.outputs["Normal"], shader.inputs["Normal"])
    return material


def reduce_object(context, source, ratio, bake, size):
    """Adds a reduced copy of `source` to the scene and returns it."""
    with tempfile.TemporaryDirectory(prefix="optima_") as work:
        high, low, normal = (os.path.join(work, f) for f in ("high.glb", "low.glb", "normal.png"))
        bpy.ops.object.select_all(action="DESELECT")
        source.select_set(True)
        context.view_layer.objects.active = source
        bpy.ops.export_scene.gltf(filepath=high, export_format="GLB", use_selection=True, export_apply=True,
                                  export_animations=False)
        print(run("simplify", high, "-o", low, "--ratio", ratio))
        if bake:
            print(run("atlas", low, "-o", low, "--size", size))
            print(run("bake", high, low, "--size", size, "--normal", normal))

        bpy.ops.import_scene.gltf(filepath=low)
        reduced = next(o for o in context.selected_objects if o.type == "MESH")
        reduced.name = f"{source.name}_optima"
        if bake:
            reduced.data.materials.clear()
            reduced.data.materials.append(baked_material(reduced.name, normal))
        else:
            # The importer made copies under new names: put the originals back.
            originals = {slot.material.name: slot.material for slot in source.material_slots if slot.material}
            for slot, name in zip(reduced.material_slots, glb_material_names(low)):
                if name in originals:
                    copy, slot.material = slot.material, originals[name]
                    bpy.data.materials.remove(copy)
        return reduced


class OBJECT_OT_optima_reduce(bpy.types.Operator):
    """Create a reduced copy of the active mesh with optima"""
    bl_idname = "object.optima_reduce"
    bl_label = "Reduce with optima"
    bl_options = {"REGISTER", "UNDO"}

    ratio: FloatProperty(name="Triangle ratio", default=0.25, min=0.001, max=1.0)
    bake: BoolProperty(name="New UVs and normal map", default=False,
                       description="Unwrap the result and bake the original's detail. Replaces its materials")
    size: EnumProperty(name="Texture size", default="1024",
                       items=[(s, s, "") for s in ("512", "1024", "2048", "4096")])

    @classmethod
    def poll(cls, context):
        return context.mode == "OBJECT" and context.active_object and context.active_object.type == "MESH"

    def invoke(self, context, event):
        return context.window_manager.invoke_props_dialog(self)

    def execute(self, context):
        try:
            reduced = reduce_object(context, context.active_object, self.ratio, self.bake, self.size)
        except RuntimeError as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}
        self.report({"INFO"}, f"{reduced.name}: {len(reduced.data.polygons)} triangles")
        return {"FINISHED"}


def menu(self, context):
    self.layout.operator(OBJECT_OT_optima_reduce.bl_idname)


classes = (OptimaPreferences, OBJECT_OT_optima_reduce)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.VIEW3D_MT_object.append(menu)


def unregister():
    bpy.types.VIEW3D_MT_object.remove(menu)
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)


if __name__ == "__main__":
    register()
