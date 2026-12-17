#!/usr/bin/env python3
"""Headless Blender round-trip verification script for optima.

Usage:
  blender --background --python examples/blender_roundtrip.py -- <path/to/optima> <work_dir>
"""
import os
import subprocess
import sys
import bpy


def main():
    argv = sys.argv
    if "--" not in argv or len(argv) < argv.index("--") + 3:
        print("Usage: blender --background --python blender_roundtrip.py -- <optima_bin> <work_dir>")
        sys.exit(2)
    idx = argv.index("--")
    optima_bin = os.path.abspath(argv[idx + 1])
    work = os.path.abspath(argv[idx + 2])
    os.makedirs(work, exist_ok=True)

    # 1. Create and export a subdivided organic mesh (15,744 triangles)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.mesh.primitive_monkey_add(size=2.0, calc_uvs=True)
    obj = bpy.context.active_object
    mod = obj.modifiers.new("Subsurf", "SUBSURF")
    mod.levels = 2
    mod.render_levels = 2
    bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.object.mode_set(mode="OBJECT")

    high_glb = os.path.join(work, "suzanne_high.glb")
    high_obj = os.path.join(work, "suzanne_high.obj")
    bpy.ops.export_scene.gltf(filepath=high_glb, export_format="GLB")
    bpy.ops.wm.obj_export(filepath=high_obj, export_triangulated_mesh=True)

    # 2. Run optima CLI (LOD chain, remesh, UV atlas, normal + AO bake)
    subprocess.check_call([optima_bin, "lod", high_glb, "--ratios", "0.5,0.25,0.1",
                           "--prefix", os.path.join(work, "suzanne"), "--ext", ".glb"])
    subprocess.check_call([optima_bin, "remesh", high_glb, "-o", os.path.join(work, "suzanne_remesh.glb"),
                           "--on-screen-size", "64", "--hole-filling", "medium"])
    subprocess.check_call([optima_bin, "atlas", os.path.join(work, "suzanne_lod1.glb"),
                           "-o", os.path.join(work, "suzanne_lod1_atlas.glb"), "--size", "512", "--gutter", "4"])
    subprocess.check_call([optima_bin, "bake", high_glb, os.path.join(work, "suzanne_lod1_atlas.glb"),
                           "--size", "512",
                           "--normal", os.path.join(work, "suzanne_normal.png"),
                           "--ao", os.path.join(work, "suzanne_ao.png"),
                           "--ao-rays", "32",
                           "--displacement", os.path.join(work, "suzanne_height.png"), "--projection", "raycast"])

    # 3. Re-import and validate every output inside Blender
    for fn in ["suzanne_lod0.glb", "suzanne_lod1.glb", "suzanne_lod2.glb",
               "suzanne_remesh.glb", "suzanne_lod1_atlas.glb"]:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(work, fn))
        meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
        assert meshes, f"Failed to import {fn}"
        m = meshes[0].data
        assert not m.validate(verbose=False), f"Invalid mesh geometry in {fn}"
        print(f"OK {fn}: verts={len(m.vertices)} polys={len(m.polygons)} uvs={len(m.uv_layers)}")

    for png in ["suzanne_normal.png", "suzanne_ao.png", "suzanne_height.png"]:
        img = bpy.data.images.load(os.path.join(work, png))
        assert tuple(img.size) == (512, 512), f"Unexpected size for {png}: {img.size}"
        print(f"OK {png}: {img.size[0]}x{img.size[1]}x{img.channels}")


if __name__ == "__main__":
    main()
